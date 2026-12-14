// stall_probe.js <bliss_audio.js> <audio dir> <clip.ogg>: a streamed voice in a REAL-TIME AudioContext while the main
// thread is blocked for 6 s; the main-thread player and the worklet player, their underruns. Headless Edge, 127.0.0.1.
const http = require('http'), fs = require('fs'), path = require('path');
const { chromium } = require('playwright');
const [, , shellJs, audioDir, clipName] = process.argv;
const srv = http.createServer((q, r) => {
  const u = decodeURIComponent(q.url.split('?')[0]);
  if (u === '/') { r.writeHead(200, { 'content-type': 'text/html' }); r.end('<!doctype html><title>stall probe</title>'); return; }
  if (u === '/bliss_audio.js') { r.writeHead(200, { 'content-type': 'text/javascript' }); r.end(fs.readFileSync(shellJs)); return; }
  const f = path.join(audioDir, path.basename(u));
  if (u.startsWith('/audio/') && fs.existsSync(f)) { r.writeHead(200, { 'content-type': 'audio/ogg' }); r.end(fs.readFileSync(f)); return; }
  r.writeHead(404); r.end();
});
srv.listen(0, '127.0.0.1', async () => {
  const base = `http://127.0.0.1:${srv.address().port}/`;
  const browser = await chromium.launch({ executablePath: process.env.BLISS_CHROMIUM, headless: true, args: ['--autoplay-policy=no-user-gesture-required'] });
  try {
    const page = await browser.newPage();
    page.on('pageerror', e => console.log('  pageerror', e.message));
    await page.goto(base);
    await page.addScriptTag({ url: base + 'bliss_audio.js' });
    for (const mode of ['main', 'worklet']) {
      const r = await page.evaluate(async ({ name, mode }) => {
        const ctx = new AudioContext();
        await ctx.resume();
        if (mode === 'worklet') await audioStreamWorkletInit(ctx);
        const bytes = await (await fetch('audio/' + name)).arrayBuffer();
        const clip = await audioStreamClip(name, bytes);
        AUDIO.streamStats.underruns = 0; AUDIO.streamStats.underrunMs = 0;
        const v = mode === 'worklet' ? new AudioStreamWorkletVoice(ctx, clip) : new AudioStreamVoice(ctx, clip);
        v.connect(ctx.destination);
        let ended = false; v.onended = () => { ended = true; };
        v.start(ctx.currentTime + 0.1);
        await new Promise(res => setTimeout(res, 500));
        const t = performance.now(); while (performance.now() - t < 6000) {}     // the main thread, blocked 6 s
        await new Promise(res => setTimeout(res, 3000));
        v.stop(ctx.currentTime);
        await new Promise(res => setTimeout(res, 300));
        const out = { mode, underruns: AUDIO.streamStats.underruns, lost_ms: AUDIO.streamStats.underrunMs || 0, ended };
        await ctx.close();
        return out;
      }, { name: clipName, mode });
      console.log(JSON.stringify(r));
    }
  } finally { await browser.close(); srv.close(); }
});
