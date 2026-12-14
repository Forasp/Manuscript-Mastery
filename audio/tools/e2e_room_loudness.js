// E2E: EVERY ROOM'S LOUDNESS IN THE GAME — the published game (/game.html?nolock=1) in headless MICROSOFT
// EDGE, the keeper walked into each room ("Room: <name>") with the game's own OP_GOTO, and each bus measured
// as the player hears it: after the bus gain, the player's mix and the duck, K-weighted (BS.1770: the
// high shelf +4 dB at 1681 Hz, the high-pass at 38 Hz), both channels, in 400 ms blocks, gated (-70 LUFS
// absolute, -10 LU relative) into an integrated loudness.
//
// Per room, twice: as a New Game finds it (ruined; the stems unlocked at 0 %), then shelved to 100 % with
// the debug door (OP_DEBUG_SHELVE: the restored bed, all four stems) once its stingers have passed.
// What it checks (docs/audio-bible.md §3, the files normalised: beds -30, each stem -26):
//
//   * the AMBIENCE bus: each room within ±TOL LU of the rooms' median, ruined and restored, and present
//   * the MUSIC bus: the same, for the rooms with stems (restored: the four together)
//   * nothing on any bus past -14 LUFS (a stuck stinger, a doubled bed)
//
// EDGE ONLY, the pointer-lock stub loaded (tests/lib/e2e_game.js launch) and ?nolock=1 (watchedPage):
//
//   $env:BLISS_CHROMIUM = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
//   $env:NODE_PATH = "<a bliss checkout>\node_modules"
//   node audio/tools/e2e_room_loudness.js [--no-publish] [--base URL] [--tol 3] [--rooms a,b] [--sources a,b] [--json out.json]
//
// Exit code 0 = every room within tolerance; 1 = an outlier or a failure (each printed).
'use strict';
const fs = require('fs');
const path = require('path');
const L = require(path.join(__dirname, '..', '..', 'tests', 'lib', 'e2e_game.js'));
const { game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const TOL = +L.arg('tol', 3);
const ONLY = (L.arg('rooms', '') || '').split(',').filter(Boolean);
const JSON_OUT = L.arg('json', null);
// --sources "Cipher Cabinet,Lens Room": for those rooms, every voice sounding in the window, each its own row
// (the lead, 2026-12-11: causes found, not covered). See SOURCES below.
const SOURCES = (L.arg('sources', '') || '').split(',').filter(Boolean);
const OP_DEBUG_SHELVE = 121;
const EDGE = L.edge();
const r = L.reporter();

// The page side: per bus, a K-weighting chain into a splitter and two analysers; a sampler that reads
// both every 100 ms (an fftSize of 4096 at 48 kHz is 85 ms: windows barely overlap) into mean squares.
const INSTALL = () => {
  if (window.__lk) return true;
  if (typeof AUDIO === 'undefined' || !AUDIO.ctx || !AUDIO.ducks.length) return false;
  const ctx = AUDIO.ctx;
  const taps = AUDIO.ducks.map(g => {
    const shelf = ctx.createBiquadFilter(); shelf.type = 'highshelf'; shelf.frequency.value = 1681; shelf.gain.value = 4;
    const hp = ctx.createBiquadFilter(); hp.type = 'highpass'; hp.frequency.value = 38; hp.Q.value = 0.5;
    const sp = ctx.createChannelSplitter(2);
    const an = [0, 1].map(() => { const a = ctx.createAnalyser(); a.fftSize = 4096; return a; });
    g.connect(shelf); shelf.connect(hp); hp.connect(sp); sp.connect(an[0], 0); sp.connect(an[1], 1);
    return an;
  });
  const buf = new Float32Array(4096);
  window.__lk = { taps, names: AUDIO.BUS_NAMES.slice(), blocks: null };
  window.__lkSample = async ms => {          // a list per bus of ~100 ms mean squares (L + R summed, BS.1770)
    const out = taps.map(() => []);
    const end = performance.now() + ms;
    while (performance.now() < end) {
      taps.forEach((an, b) => {
        let s = 0;
        for (const a of an) { a.getFloatTimeDomainData(buf); let q = 0; for (const v of buf) q += v * v; s += q / buf.length; }
        out[b].push(s);
      });
      await new Promise(res => setTimeout(res, 100));
    }
    return out;
  };
  return true;
};

// SOURCES (--sources): the same window, and beside each bus every live voice (AUDIO.live, plus any started
// in the window) tapped where it enters its bus (after its own gain, its distance and its room gate), through
// the same K-weighting, upmixed to two channels as the bus hears a mono voice. Each sample also reads the
// voice's gain, gate, the bus gain and the duck, so a voice's contribution AT THE BUS TAP is its mean square
// x (bus gain x duck)^2. What the bus measured beyond the voices' sum is the UNACCOUNTED remainder (a voice
// that is not in AUDIO.live: a streamed piece, a reverb return, a node no voice owns).
// And per looping voice, the FILE ALONE: its buffer over the same stretch of the loop (from where it was
// when the window opened), rendered offline through the same filters, at gain 1 -- so in-game minus file
// is the whole chain's gain, and nothing else.
const SRC_INSTALL = () => {
  if (window.__lkSrc) return true;
  if (!window.__lk) return false;
  const ctx = AUDIO.ctx;
  const kchain = (c, from) => {
    const shelf = c.createBiquadFilter(); shelf.type = 'highshelf'; shelf.frequency.value = 1681; shelf.gain.value = 4;
    shelf.channelCount = 2; shelf.channelCountMode = 'explicit'; shelf.channelInterpretation = 'speakers';
    const hp = c.createBiquadFilter(); hp.type = 'highpass'; hp.frequency.value = 38; hp.Q.value = 0.5;
    from.connect(shelf); shelf.connect(hp);
    return hp;
  };
  const tapped = new Map();                 // src -> { an: [L, R], row }
  const buf = new Float32Array(4096);
  const tap = src => {
    if (tapped.has(src) || !src.__gate) return;
    const sp = ctx.createChannelSplitter(2);
    kchain(ctx, src.__gate).connect(sp);
    const an = [0, 1].map(() => { const a = ctx.createAnalyser(); a.fftSize = 4096; return a; });
    sp.connect(an[0], 0); sp.connect(an[1], 1);
    tapped.set(src, { an });
  };
  const listener = () => {
    const l = ctx.listener;
    return l.positionX ? [l.positionX.value, l.positionY.value, l.positionZ.value] : [0, 0, 0];
  };
  const distOf = src => {
    const p = src.__panner;
    if (!p) return { d: null, g: 1 };
    const L_ = listener(), q = [p.positionX.value, p.positionY.value, p.positionZ.value];
    const d = Math.hypot(q[0] - L_[0], q[1] - L_[1], q[2] - L_[2]);
    const ref = p.refDistance, roll = p.rolloffFactor;          // 'inverse', as the shell sets it
    return { d, g: ref / (ref + roll * (Math.max(Math.min(d, p.maxDistance), ref) - ref)) };
  };
  // the file alone, the window's stretch of the loop, through the same filters (gain 1, no panner)
  const fileAlone = async (src, secs) => {
    const b = src.buffer;
    if (!b) return null;
    const rate = src.playbackRate.value || 1;
    const off = ((ctx.currentTime - (src.__startAt || 0)) * rate) % b.duration;
    const oc = new OfflineAudioContext(2, Math.ceil(secs * b.sampleRate), b.sampleRate);
    const s = oc.createBufferSource(); s.buffer = b; s.loop = true; s.playbackRate.value = rate;
    if (src.loopEnd > src.loopStart) { s.loopStart = src.loopStart; s.loopEnd = src.loopEnd; }
    kchain(oc, s).connect(oc.destination);
    s.start(0, off);
    const out = await oc.startRendering();
    const ch = [out.getChannelData(0), out.getChannelData(1)];
    const step = Math.round(b.sampleRate * 0.1), ms = [];
    for (let i = 0; i + step <= ch[0].length; i += step) {
      let q = 0; for (const c of ch) for (let k = i; k < i + step; k++) q += c[k] * c[k];
      ms.push(q / step);
    }
    return { offset_s: +off.toFixed(2), ms };
  };
  window.__lkSrc = true;
  window.__lkSampleSrc = async ms => {
    for (const set of AUDIO.live.values()) for (const s of set) tap(s);
    const files = new Map();
    for (const s of tapped.keys()) if (s.__loop) files.set(s, fileAlone(s, ms / 1000));
    const bus = __lk.taps.map(() => []);
    const rows = new Map();
    const end = performance.now() + ms;
    while (performance.now() < end) {
      for (const set of AUDIO.live.values()) for (const s of set) tap(s);       // one started in the window
      __lk.taps.forEach((an, b) => {
        let s = 0;
        for (const a of an) { a.getFloatTimeDomainData(buf); let q = 0; for (const v of buf) q += v * v; s += q / buf.length; }
        bus[b].push(s);
      });
      for (const [src, t] of tapped) {
        let s = 0;
        for (const a of t.an) { a.getFloatTimeDomainData(buf); let q = 0; for (const v of buf) q += v * v; s += q / buf.length; }
        const b = Math.max(0, Math.min(AUDIO.buses.length - 1, src.__bus | 0));
        const bg = AUDIO.buses[b].gain.value * (AUDIO.ducks[b] ? AUDIO.ducks[b].gain.value : 1);
        let row = rows.get(src);
        if (!row) rows.set(src, row = { clip: src.__clip, bus: AUDIO.BUS_NAMES[b], ent: src.__ent, loop: !!src.__loop,
                                        vol: src.__vol, region: src.__region, ms: [], gain: [], gate: [], busGain: [], dist: [] });
        const dg = distOf(src);
        row.ms.push(s * bg * bg);
        row.gain.push(src.__gain ? src.__gain.gain.value : null);
        row.gate.push(src.__gate ? src.__gate.gain.value : null);
        row.busGain.push(bg);
        row.dist.push(dg);
      }
      await new Promise(res => setTimeout(res, 100));
    }
    const out = [];
    for (const [src, row] of rows) {
      const f = files.get(src);
      row.file = f ? await f : null;
      out.push(row);
    }
    return { bus, rows: out, live: [...AUDIO.live.values()].reduce((n, s) => n + s.size, 0) };
  };
  return true;
};

// BREATHING MUSIC (the lead, 2026-12-11): music phrased with long rests reads by where a 16 s window lands, not
// by its level. So each room's music AS IT IS HEARD in each state -- ruined: the stems that enter at 0 %; restored:
// all four mixed -- is read first from the published files with ffmpeg's EBU R128 loudness range (LRA). Over
// LRA_MAX, that state is measured over a whole loop of its longest stem. As heard, not stem by stem: 14 rooms
// have one melodic stem over 15 LU, yet every restored mix sits at 1.5-6.6 LU; only the Map Gallery's ruined
// ground (22.8) breathes (2026-12-11). From the files, not the page: a streamed stem's voice holds a piece.
const LRA_MAX = 15;
const { spawnSync } = require('child_process');
const ROOM_ALIAS = { 'keepers-study': 'keepers-quarters', 'the-returns': 'returns', 'fletts-shelves': 'flett-shelves',
                     'your-timelines-wing': 'own-timeline-wing' };
const roomId = name => { const k = name.toLowerCase().replace(/'/g, '').replace(/[^a-z0-9]+/g, '-').replace(/^-|-$/g, ''); return ROOM_ALIAS[k] || k; };
function lraOf(files) {
  const args = ['-hide_banner', '-nostats'];
  for (const f of files) args.push('-i', f);
  if (files.length > 1) args.push('-filter_complex', `amix=inputs=${files.length}:normalize=0:duration=longest,ebur128`);
  else args.push('-af', 'ebur128');
  args.push('-f', 'null', '-');
  const run = spawnSync('ffmpeg', args, { encoding: 'utf8' });
  const txt = String(run.stderr || '') + String(run.stdout || '');      // ffmpeg reports on stderr
  const m = txt.match(/LRA:\s+(-?[\d.]+) LU/g);
  const secs = [...txt.matchAll(/Duration: (\d+):(\d+):([\d.]+)/g)].map(d => (+d[1]) * 3600 + (+d[2]) * 60 + parseFloat(d[3]));
  return m ? { lra: parseFloat(m[m.length - 1].replace(/[^\d.-]/g, '')), secs: Math.max(0, ...secs) } : null;
}
function breathing(web) {
  const out = new Map();                    // "<room id>/<state>" -> { lra, secs, clips }
  let cues;
  try { cues = JSON.parse(fs.readFileSync(path.join(L.ROOT, 'project', 'data', 'audio_cues.json'), 'utf8')); } catch (e) { return out; }
  const find = clip => ['audio', 'assets/audio', 'project/assets/audio'].map(d => path.join(web, d, clip + '.ogg'))
    .concat([path.join(L.ROOT, 'project', 'assets', 'audio', clip + '.ogg')]).find(f => fs.existsSync(f));
  for (const [id, room] of Object.entries(cues.rooms || {})) {
    const layers = (room.layers || []).map(l => ({ ...l, f: find(l.clip) })).filter(l => l.f);
    for (const [state, pick] of [['ruined', l => (l.enter_at_restoration | 0) === 0], ['restored', () => true]]) {
      const ls = layers.filter(pick);
      if (!ls.length) continue;
      const got = lraOf(ls.map(l => l.f));
      if (got) out.set(`${id}/${state}`, { ...got, clips: ls.map(l => l.clip) });
    }
  }
  return out;
}

// 400 ms blocks (four samples, 75 % overlap as BS.1770 asks, near enough), gated: the integrated loudness
function lufs(ms) {
  const blocks = [];
  for (let i = 0; i + 4 <= ms.length; i++) blocks.push((ms[i] + ms[i + 1] + ms[i + 2] + ms[i + 3]) / 4);
  const L_ = z => -0.691 + 10 * Math.log10(z);
  const abs = blocks.filter(z => z > 0 && L_(z) > -70);
  if (!abs.length) return -Infinity;
  const rel = L_(abs.reduce((a, b) => a + b, 0) / abs.length) - 10;
  const g = abs.filter(z => L_(z) > rel);
  return L_(g.reduce((a, b) => a + b, 0) / g.length);
}
const f1 = v => (Number.isFinite(v) ? v.toFixed(1) : ' -inf');
const median = a => { const s = a.filter(Number.isFinite).sort((x, y) => x - y); return s.length ? s[s.length >> 1] : NaN; };

(async () => {
  const writing = L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  void writing;
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  const rows = [];
  try {
    // audio's failures fail the walk; any other (a texture Edge refused in a burst) is counted and named, not ours
    const others = new Map();
    const pr = { ok: r.ok, fail: m => {
      if (/\.(ogg|wav|mp3|flac)\b|audio/i.test(m)) return r.fail(m);
      const k = m.replace(/\s*\(net::[A-Z_]+\)$/, '').replace(/^request failed: .*\/(assets\/)?/, 'request failed: ');
      others.set(k, (others.get(k) || 0) + 1);
    } };
    process.on('exit', () => { if (others.size) console.log(`  (not audio, not counted: ${[...others.values()].reduce((a, b) => a + b, 0)} page/network errors, e.g. ${[...others.keys()].slice(0, 3).join('; ')})`); });
    const page = await L.watchedPage(browser, srv.base, '', '', pr);
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 180000 });
    if (!await game.waitHud(page, /teja/, 60)) r.fail('no HUD after 60 s');
    await page.keyboard.press('Shift');                         // a user gesture: the context may run
    await page.evaluate(() => AUDIO.ctx && AUDIO.ctx.resume());
    await page.waitForFunction(INSTALL, null, { timeout: 30000, polling: 250 });
    const names = await page.evaluate(() => window.__lk.names);
    const AMB = names.indexOf('ambience'), MUS = names.indexOf('music');
    const pl = (await game.ids(page, ['Librarian'])).Librarian;
    // every room's marker, in authoring order
    const rooms = await page.evaluate(() => {
      const out = [];
      for (let e = 0; e <= Module._bliss_high_index(); e++) {
        const n = UTF8ToString(Module._bliss_object_name(e));
        if (n.startsWith('Room: ')) out.push({ e, name: n.slice(6) });
      }
      return out;
    });
    console.log(`  ${rooms.length} rooms; buses ${names.join(', ')}; tolerance ±${TOL} LU of the median`);
    const BREATH = breathing(WEB);
    const nb = [...BREATH].filter(([, v]) => v.lra > LRA_MAX);
    console.log(`  breathing music (as heard, loudness range over ${LRA_MAX} LU; a whole loop is measured there): ` +
                (nb.length ? nb.map(([k, v]) => `${k} ${v.lra.toFixed(1)} LU, ${v.secs.toFixed(0)} s`).join('; ') : 'none') +
                ` (${BREATH.size} room states read)`);
    const WINDOW_MS = 16000;                                     // 16 s: a stem that breathes (Map Gallery's) averages out
    const sourcesLog = [];
    const measure = async (room, state) => {
      let windowMs = WINDOW_MS;
      const br = BREATH.get(`${roomId(room.name)}/${state}`);
      if (br && br.lra > LRA_MAX && br.secs * 1000 > windowMs) {
        windowMs = Math.ceil(br.secs * 1000);
        console.log(`    ${room.name}, ${state}: its music breathes (loudness range ${br.lra.toFixed(1)} LU > ${LRA_MAX}: ` +
                    `${br.clips.join(' + ')}): measured over a whole loop, ${(windowMs / 1000).toFixed(0)} s`);
      }
      if (!SOURCES.some(o => room.name.toLowerCase().includes(o.toLowerCase()))) {
        const ms = await page.evaluate(w => window.__lkSample(w), windowMs);
        return ms.map(lufs);
      }
      await page.waitForFunction(SRC_INSTALL, null, { timeout: 30000, polling: 250 });
      const got = await page.evaluate(w => window.__lkSampleSrc(w), windowMs);
      const mean = a => a.reduce((x, y) => x + y, 0) / (a.length || 1);
      const db = v => (v > 0 ? 10 * Math.log10(v) : -Infinity);
      const busL = got.bus.map(lufs);
      console.log(`    SOURCES ${room.name}, ${state} (${got.rows.length} voices tapped, ${got.live} live at the end)`);
      const entry = { room: room.name, state, bus: {}, rows: [] };
      names.forEach((bn, b) => {
        const mine = got.rows.filter(x => x.bus === bn);
        const busE = mean(got.bus[b]);
        if (!(busE > 0) && !mine.length) return;
        const sumE = got.bus[b].map((_, i) => mine.reduce((s, x) => s + (x.ms[i] || 0), 0));
        const rem = db(busE) - db(mean(sumE));
        console.log(`      ${bn}: bus ${f1(busL[b])} LUFS; its voices together ${f1(lufs(sumE))}; ` +
                    `unaccounted ${Number.isFinite(rem) ? (rem >= 0 ? '+' : '') + rem.toFixed(2) : 'n/a'} dB of the bus's energy over the voices'`);
        entry.bus[bn] = { lufs: busL[b], voices_lufs: lufs(sumE), remainder_db: rem };
        for (const x of mine) {
          const e = mean(x.ms), g = mean(x.gain.filter(v => v != null)), gate = mean(x.gate.filter(v => v != null));
          const bg = mean(x.busGain), d = x.dist.filter(v => v.d != null), dist = d.length ? mean(d.map(v => v.d)) : null;
          const dg = mean(x.dist.map(v => v.g));
          const own = lufs(x.ms), file = x.file ? lufs(x.file.ms) : NaN;
          const want = 20 * Math.log10(Math.max(1e-9, g * dg * gate * bg));            // what the chain should do
          const got_ = own - file;                                                    // what it did
          console.log(`        ${String(x.clip).padEnd(40)} ent ${String(x.ent).padStart(5)} ${x.loop ? 'loop' : 'shot'} vol ${x.vol} ` +
                      `gain ${g.toFixed(3)} gate ${gate.toFixed(2)} bus*duck ${bg.toFixed(3)} dist ${dist == null ? '2D' : dist.toFixed(1)} (x${dg.toFixed(3)}) | ` +
                      `${f1(own)} LUFS, ${(100 * e / busE).toFixed(1)} % of the bus | file alone ${f1(file)}` +
                      (x.file ? ` from ${x.file.offset_s} s; chain ${got_.toFixed(2)} dB, expected ${want.toFixed(2)}, unexplained ${(got_ - want).toFixed(2)}` : ''));
          entry.rows.push({ clip: x.clip, ent: x.ent, bus: bn, loop: x.loop, vol: x.vol, gain: g, gate, bus_duck: bg, dist_m: dist,
                            dist_gain: dg, lufs: own, share: e / busE, file_lufs: file, file_offset_s: x.file && x.file.offset_s,
                            chain_db: got_, chain_expected_db: want });
        }
      });
      sourcesLog.push(entry);
      return busL;
    };
    for (const room of rooms) {
      if (ONLY.length && !ONLY.some(o => room.name.toLowerCase().includes(o.toLowerCase()))) continue;
      const p = await game.where(page, room.e);
      const y = p[1] > 2.6 ? 3 * Math.floor((p[1] + 0.4) / 3) : 0;
      await game.cmd(page, L.OP.GOTO, pl, Math.round(p[0] * 1000), Math.round(y * 1000), Math.round(p[2] * 1000));
      await game.frames(page, 10);
      await page.waitForTimeout(7500);                           // the room's enter fade (3 s), its layers' (4 s)
      const ruined = await measure(room, "ruined");
      await game.cmd(page, OP_DEBUG_SHELVE, pl, 0, 100);         // the room restored: its bed and all four stems
      await game.frames(page, 10);
      await page.waitForTimeout(14000);                          // the stingers (up to 8 s ducked) gone, the layers in
      const restored = await measure(room, "restored");
      const row = { room: room.name, x: +p[0].toFixed(1), ruined, restored };
      rows.push(row);
      console.log(`  ${room.name.padEnd(28)} ruined: amb ${f1(ruined[AMB])} mus ${f1(ruined[MUS])}   ` +
                  `restored: amb ${f1(restored[AMB])} mus ${f1(restored[MUS])}`);
    }
    // the rooms against each other
    const check = (label, pick, need) => {
      const vals = rows.map(pick), med = median(vals);
      console.log(`  ${label}: median ${f1(med)} LUFS`);
      rows.forEach((row, i) => {
        const v = vals[i];
        if (!Number.isFinite(v)) { if (need(row)) r.fail(`${row.room}: ${label} silent`); return; }
        if (Math.abs(v - med) > TOL) r.fail(`${row.room}: ${label} ${f1(v)} LUFS, ${f1(v - med)} LU from the median`);
      });
      return med;
    };
    const summary = {
      amb_ruined: check('ambience, ruined', x => x.ruined[AMB], () => true),
      amb_restored: check('ambience, restored', x => x.restored[AMB], () => true),
      mus_restored: check('music, restored', x => x.restored[MUS], () => false),
    };
    for (const row of rows) for (const [k, v] of [['ruined', row.ruined], ['restored', row.restored]])
      v.forEach((l, b) => { if (l > -14) r.fail(`${row.room} ${k}: the ${names[b]} bus at ${f1(l)} LUFS (over -14)`); });
    if (JSON_OUT) fs.writeFileSync(JSON_OUT, JSON.stringify({ buses: names, tol: TOL, summary, rooms: rows, sources: sourcesLog }, null, 1));
  } catch (e) {
    r.fail('error: ' + (e.stack || e));
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `ROOM LOUDNESS: ${r.failures.length} FAILURE(S)` : 'ROOM LOUDNESS: ALL WITHIN TOLERANCE');
  process.exit(r.failures.length ? 1 : 0);
})();
