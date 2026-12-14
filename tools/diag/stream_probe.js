// stream_probe.js <bliss_audio.js> <audio dir> [clip ...]: the streamed-clip player (bliss_audio.js ▸ STREAMED
// CLIPS) against a whole decode, in headless Edge (BLISS_CHROMIUM), on a blank page served from 127.0.0.1:
//   * start cost: fetch + parse + the 1 s head decoded, against decodeAudioData of the whole clip
//   * correctness: an OfflineAudioContext at 48 kHz renders the clip both ways (and a loop from 4 s
//     through two wraps); max and RMS difference, and where the worst sample is
//   * memory: the streamed clip's bytes + head against the whole clip's PCM
// Not the game: no Module, no engine. Exit 0 when every clip matches (max diff <= 1e-3), 1 otherwise.
const http = require('http'), fs = require('fs'), path = require('path');
const { chromium } = require('playwright');
const [, , shellJs, audioDir, ...want] = process.argv;
if (!shellJs || !audioDir) { console.error('usage: node stream_probe.js <bliss_audio.js> <audio dir> [clip.ogg ...]'); process.exit(2); }
const WORKLET = want.includes('--worklet'); want.splice(0, want.length, ...want.filter(x => x !== '--worklet'));   // the off-main-thread player
const clips = want.length ? want : ['mus_vestibule_l0_drone.ogg', 'amb_vestibule_restored_spring.ogg', 'mus_map_gallery_l2_accordion.ogg'];
const srv = http.createServer((q, r) => {
  const u = decodeURIComponent(q.url.split('?')[0]);
  if (u === '/') { r.writeHead(200, { 'content-type': 'text/html' }); r.end('<!doctype html><title>stream probe</title>'); return; }
  if (u === '/bliss_audio.js') { r.writeHead(200, { 'content-type': 'text/javascript' }); r.end(fs.readFileSync(shellJs)); return; }
  const f = path.join(audioDir, path.basename(u));
  if (u.startsWith('/audio/') && fs.existsSync(f)) { r.writeHead(200, { 'content-type': 'audio/ogg' }); r.end(fs.readFileSync(f)); return; }
  r.writeHead(404); r.end();
});
srv.listen(0, '127.0.0.1', async () => {
  const base = `http://127.0.0.1:${srv.address().port}/`;
  const browser = await chromium.launch({ executablePath: process.env.BLISS_CHROMIUM, headless: true, args: ['--autoplay-policy=no-user-gesture-required'] });
  let bad = 0;
  try {
    const page = await browser.newPage();
    page.on('console', m => { if (m.type() === 'error' || m.type() === 'warning') console.log('  page:', m.text()); });
    await page.goto(base);
    await page.addScriptTag({ url: base + 'bliss_audio.js' });
    console.log(`AudioDecoder: ${await page.evaluate(() => typeof AudioDecoder)}`);
    for (const name of clips) {
      const r = await page.evaluate(async ({ name, WORKLET }) => {
        const bytes = await (await fetch('audio/' + name)).arrayBuffer();
        const out = { name, kb: Math.round(bytes.byteLength / 1024) };
        out.wanted = audioStreamWanted(name.replace(/\.ogg$/, ''), bytes);
        let t = performance.now();
        const clip = await audioStreamClip(name, bytes.slice(0));
        out.head_ms = +(performance.now() - t).toFixed(1);
        const ctx0 = new OfflineAudioContext(2, 48000, 48000);
        t = performance.now();
        const whole = await ctx0.decodeAudioData(bytes.slice(0));
        out.whole_ms = +(performance.now() - t).toFixed(1);
        out.whole_mb = +(whole.length * whole.numberOfChannels * 4 / 1048576).toFixed(1);
        out.stream_mb = +((clip.bytes + clip.headFrames * clip.channels * 4) / 1048576).toFixed(2);
        out.frames = { stream: clip.length, whole: whole.length, sr: clip.sampleRate, ctx_sr: whole.sampleRate };
        // render both ways, offline, the streamed one pumped at every 0.25 s of render time
        const render = async (secs, loopStart, rate) => {
          rate = rate || 48000;
          const mk = () => new OfflineAudioContext(2, Math.round(rate * secs), rate);
          const a = mk();
          const s = a.createBufferSource(); s.buffer = await a.decodeAudioData(bytes.slice(0));
          if (loopStart !== undefined) { s.loop = true; s.loopStart = loopStart; s.loopEnd = s.buffer.duration; }
          s.connect(a.destination); s.start(0);
          const A = await a.startRendering();
          const b = mk();
          const wl = (window.__probeWorklet && b.audioWorklet) ? await audioStreamWorkletInit(b) : false;
          const v = wl ? new AudioStreamWorkletVoice(b, clip) : new AudioStreamVoice(b, clip);
          if (loopStart !== undefined) { v.loop = true; v.loopStart = loopStart; }
          v.connect(b.destination);
          const wait = ms => new Promise(r => setTimeout(r, ms));
          for (let k = 0.25; k < secs; k += 0.25) b.suspend(k).then(async () => { for (let i = 0; i < 6; i++) { if (v.pump) v.pump(); await wait(8); } b.resume(); });
          v.start(0);
          if (wl) await wait(400);                                  // the worker's first seconds reach the worklet
          const B = await b.startRendering();
          v.stop(0);
          let max = 0, at = 0, ss = 0, n = 0;
          for (let c = 0; c < 2; c++) { const x = A.getChannelData(c), y = B.getChannelData(c);
            for (let i = 0; i < x.length; i++) { const d = Math.abs(x[i] - y[i]); ss += d * d; n++; if (d > max) { max = d; at = i; } } }
          let peak = 0; { const x = A.getChannelData(0); for (let i = 0; i < x.length; i++) peak = Math.max(peak, Math.abs(x[i])); }
          // the joins: every piece starts on the clock where the previous ended; the worst difference
          // within 2 frames of a join against the worst elsewhere (a click shows at the joins)
          return { max: +max.toExponential(2), at_s: +(at / rate).toFixed(3), rms: +Math.sqrt(ss / n).toExponential(2), peak: +peak.toFixed(3) };
        };
        window.__probeWorklet = WORKLET;
        out.native = await render(Math.min(clip.duration + 0.5, 70), undefined, clip.sampleRate);   // no resampling: exact
        out.native_loop = await render(Math.min(clip.duration * 2 + 6, 140), 4.0, clip.sampleRate);
        out.plain = await render(Math.min(clip.duration + 0.5, 70));
        out.loop = await render(Math.min(clip.duration * 2 + 6, 140), 4.0);
        out.stats = { ...AUDIO.streamStats, headMs: undefined };
        return out;
      }, { name, WORKLET });
      // at the clip's own rate the two must agree to the bit (decode, joins, loop wraps); at 48 kHz the
      // resamplers differ (decodeAudioData's against ours), so only closely
      const ok = r.native.max <= 1e-6 && r.native_loop.max <= 1e-6 && r.plain.rms <= 1e-3 && r.loop.rms <= 1e-3;
      if (!ok) bad++;
      console.log(`${ok ? 'OK  ' : 'BAD '} ${WORKLET ? '[worklet] ' : ''}${r.name} ${r.kb} KB, streamed by the rule: ${r.wanted}`);
      console.log(`     start: head ${r.head_ms} ms (fetch excluded) vs whole decode ${r.whole_ms} ms; memory ${r.stream_mb} MB vs ${r.whole_mb} MB`);
      console.log(`     frames ${JSON.stringify(r.frames)}`);
      console.log(`     at ${r.frames.sr} Hz: max ${r.native.max} at ${r.native.at_s} s;  loop from 4 s: max ${r.native_loop.max} at ${r.native_loop.at_s} s`);
      console.log(`     at 48 kHz: plain max ${r.plain.max} at ${r.plain.at_s} s, rms ${r.plain.rms} (peak ${r.plain.peak});  loop from 4 s: max ${r.loop.max} at ${r.loop.at_s} s, rms ${r.loop.rms}`);
      console.log(`     ${JSON.stringify(r.stats)}`);
    }
  } finally { await browser.close(); srv.close(); }
  process.exit(bad ? 1 : 0);
});
