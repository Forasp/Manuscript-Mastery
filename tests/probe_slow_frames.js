#!/usr/bin/env node
// PROBE: WHERE DO THE SLOW FRAMES OF A WALK COME FROM? (bliss/tests/lib/frame_split.js does the timing.)
//
// One page, one play, in legs of a known kind, each reported on its own:
//   still         the keeper stands; nothing is pressed                       the machine and the page at rest
//   mouse, still  the mouse moves and the view does not turn                  what the input alone costs (the driver's too)
//   turning       the view turns, the keeper stands
//   walking       the keeper walks to and fro, the view holds
//   lap 1, lap 2  walking to and fro while turning, twice over the same ground: what only lap 1 has is loading
// ... in the Vestibule, then lap 1 and lap 2 in the second room (--room "Reading Room"), entered cold.
// The last leg, "untimed", is lap 2 again with the tool switched off: its frame times say what the timing itself costs.
//   node tests/probe_slow_frames.js --web build/web/bliss [--no-publish] [--secs 20; 3 for a quick check] [--out dir]
// BLISS_HIGH_PERF_GPU=1 asks for the discrete GPU; without it the browser chooses, as for a player.
//   cap 60, 55, 82.5, none   the same walk in the Vestibule at each frame cap (--caps)
//   after a book  a book taken, read 2 s and closed, then 10 s standing, timed from the closing (the lead, 12-17: from
//                 about 6 s after a closing, slow frames come with nothing on the page's side). Four cases, to tell
//                 the suspects apart: the book with the pointer let go (as a player reading does), the book with it
//                 held, a message card with nothing else (a toast leaves 6-8 s after it came: mm_debug_message, in
//                 builds that have it), and the pointer let go with nothing else. Each says how many messages came
//                 with the book and in the timed 10 s. The split is given for the whole leg and for 5.5 s on;
//                 pictures at 1, 4, 7 and 9 s (book-*.png) show what is on the screen then. Each case also says, in code
//                 and not by frame times, what the main thread did: per frame, the ms of each part (the engine, the
//                 layout read back, the pointer lock asked for and let go, handlers, timers, uploads, garbage, the
//                 browser's other tasks) and the counts (messages, lock asks, layout reads, uploads), for 0-1 s,
//                 1-5.5 s and 5.5-10 s after the closing, beside the still leg's.
// --only book: the still leg (the comparison) and the book's cases, nothing else.
// --bench: a fresh player's start, the first-run benchmark with it (else it is skipped, and the preset is the detected one).
// --preset 1: Medium, set by hand (0 Low, 1 Medium, 2 High, 3 Ultra). Only Low and Medium change their resolution as they go.
// Works on any build from v0.1.7 on: --web <build> --no-publish.
// Each leg also says how EVENLY things moved, which a frame's length does not tell: the view's speed from frame to frame,
// how long each picture stayed up, and how far the hands were drawn from the eye they hang at.
// Writes dir/<leg>.txt (the split) and dir/<leg>.json (every frame, every part); prints the splits.
'use strict';
const fs = require('fs');
const os = require('os');
const path = require('path');
const L = require('./lib/e2e_game.js');
const FS = require('../bliss/tests/lib/frame_split.js');
const { game, OP } = L;
{
  const c = require('playwright').chromium, ch = c._channel, EXTRA = ['--enable-precise-memory-info'].concat(process.env.BLISS_HIGH_PERF_GPU === '1' ? ['--force_high_performance_gpu'] : []);
  c._channel = new Proxy(ch, { get(t, k) { const v = Reflect.get(t, k); return k === 'launch' ? (q, ...rest) => v.call(t, Object.assign({}, q, { args: [...((q && q.args) || []), ...EXTRA] }), ...rest) : v; } });
}
const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const ONLY = L.arg('only', ''), SECS = +L.arg('secs', '20'), OUT = path.resolve(L.arg('out', path.join(L.ROOT, 'build', 'slow-frames'))), ROOM = L.arg('room', 'Reading Room');
const r = L.reporter();

// how busy the whole machine was over a stretch: another program's work is a cause too
const cpuNow = () => os.cpus().reduce((a, c) => { const t = c.times; a[0] += t.idle; a[1] += t.idle + t.user + t.sys + t.irq + t.nice; return a; }, [0, 0]);
const busy = (a, b) => 100 * (1 - (b[0] - a[0]) / Math.max(1, b[1] - a[1]));

(async () => {
  fs.mkdirSync(OUT, { recursive: true });
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB), b = await L.launch(L.edge());
  try {
    const ctx = await b.newContext({ viewport: { width: 1280, height: 720 } });
    await ctx.addInitScript(() => { try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {} });
    // a lock the page believes in, and nothing else does (the mouse is the driver's): the view turns with it
    await ctx.addInitScript(() => { Object.defineProperty(Document.prototype, 'pointerLockElement', { get() { return window.__lk ? document.querySelector('canvas') : null; }, configurable: true }); });
    await ctx.addInitScript(FS.install);
    const p = await ctx.newPage();
    p.on('pageerror', e => r.fail('page error: ' + e.message.slice(0, 200)));
    await p.goto(srv.base + '/game.html?nolock=1' + (L.flag('bench') ? '' : '&gfxbench=0'));
    await p.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 60, null, { timeout: 240000 });
    await p.waitForTimeout(6000);
    if (L.flag('bench')) {                                                 // the first run's benchmark, to its end: up to three rounds
      await p.waitForFunction(() => blissGraphics.bench && blissGraphics.bench.to !== undefined, null, { timeout: 60000 });
      await p.waitForTimeout(2000);
    }
    const preset = L.arg('preset', null);                                   // 0 Low, 1 Medium, 2 High, 3 Ultra: by hand, whatever was picked
    if (preset !== null) { await p.evaluate(n => Module._bliss_graphics_preset(n), +preset); await p.waitForTimeout(4000); }
    const pl = (await game.ids(p, ['Librarian'])).Librarian;
    const gpu = await p.evaluate(async () => { const a = await navigator.gpu.requestAdapter(), i = a.info || {}; return [i.vendor, i.architecture].join(' ') + (BlissWebGPU.hasTimestamps ? '' : ', NO GPU TIMESTAMPS'); });
    const gfx = await p.evaluate(() => JSON.stringify(blissGraphics.get()));
    const pick = await p.evaluate(() => JSON.stringify({ detected: blissGraphics.detect && blissGraphics.detect.preset, bench: blissGraphics.bench }));
    console.log(`GPU ${gpu}; graphics ${gfx}; picked ${pick}`);
    await game.cmd(p, OP.PLACE, pl, -1); await p.waitForTimeout(800);      // the letter in hand at the start, set down

    const lock = v => p.evaluate(v => { window.__lk = v; document.dispatchEvent(new Event('pointerlockchange')); }, v);
    let x = 640, dir = 4, leg = 0;
    // to and fro as a player does: 1.8 s a leg, the mouse 4 px every 50 ms
    const play = async (secs, walk, mouse) => {
      const end = Date.now() + secs * 1000;
      while (Date.now() < end) {
        const k = walk ? (leg++ % 2 ? 'KeyS' : 'KeyW') : null, t = Math.min(end, Date.now() + 1800);
        if (k) await p.keyboard.down(k);
        while (Date.now() < t) { if (mouse) { x += dir; if (x > 940 || x < 340) dir = -dir; await p.mouse.move(x, 360); } await p.waitForTimeout(50); }
        if (k) await p.keyboard.up(k);
      }
    };
    const hands = (await game.ids(p, ['Keeper Hands']))['Keeper Hands'];
    if (!(hands > 0)) r.fail('no Keeper Hands');
    // frame_split's columns: 0 the frame's time, 1 the gap, 12..14 the eye, 15 where it looks; watched: the hands' x y z, rotation
    const even = rec => {
      const F = rec.frames, sp = [], off = [], ang = [], up = {}, mean = a => a.reduce((s, v) => s + v, 0) / (a.length || 1), sd = a => { const m = mean(a); return Math.sqrt(mean(a.map(v => (v - m) * (v - m)))); };
      for (let i = 1; i < F.length; i++) {
        const a = F[i - 1], b = F[i], k = Math.round(b[1] / rec.refresh);
        up[k] = (up[k] || 0) + 1;
        if (b[1] > 0) sp.push(Math.hypot(b[12] - a[12], b[14] - a[14]) / b[1] * 1000);
        const h = rec.watched[i];
        if (h && Number.isFinite(h[0]) && h.some(v => v)) { off.push(1000 * Math.hypot(h[0] - b[12], h[1] - b[13], h[2] - b[14])); let q = 2 * Math.atan2(h[4], h[6]) - b[15]; q = Math.atan2(Math.sin(q), Math.cos(q)); ang.push(q); }
      }
      // (the angle between the hands and the look is a constant of the model: its spread is what shows)
      const a0 = ang.length ? Math.atan2(mean(ang.map(Math.sin)), mean(ang.map(Math.cos))) : 0, da = ang.map(q => Math.abs(Math.atan2(Math.sin(q - a0), Math.cos(q - a0))) * 57.29578).sort((x, y) => x - y);
      const at = sp.filter(v => v > 0.5), m = mean(at), so = off.slice().sort((x, y) => x - y);
      return `  evenness: the view's speed ${m.toFixed(2)} m/s, spread ${at.length > 20 ? (sd(at) / m).toFixed(2) : '-'}; a picture stays up ${Object.keys(up).map(Number).sort((x, y) => x - y).slice(0, 6).map(k => `${(k * rec.refresh).toFixed(0)} ms ${(100 * up[k] / (F.length - 1)).toFixed(0)} %`).join(', ')}\n` +
        (so.length ? `  the hands from the eye: ${mean(off).toFixed(1)} mm (spread ${sd(off).toFixed(1)}, 95 % under ${so[Math.floor(so.length * 0.95)].toFixed(1)}); turned from the look by 95 % under ${da[Math.floor(da.length * 0.95)].toFixed(2)} degrees` : '  the hands: not drawn');
    };
    const rows = [], home = await game.where(p, pl);
    // counted once a frame in every leg (frame_split's own counters): the game's messages, the page's pointer-lock asks
    const COUNTERS = [['messages', 'Module._mm_debug_message_serial ? Module._mm_debug_message_serial() : 0'],
                      ['pointer-lock asks', "typeof PLOCK !== 'undefined' ? PLOCK.requests + PLOCK.refused : 0"]];
    let stillRec = null;
    const run = async (name, secs, o) => {
      if (o.pre) await o.pre();
      await lock(o.lock !== undefined ? !!o.lock : !!o.turn); await p.mouse.move(x, 360); await p.waitForTimeout(o.cold || o.pre ? 0 : 500);
      const c0 = cpuNow(), w0 = await game.where(p, pl);
      if (!o.untimed) { await FS.traceStart(b, p); await FS.start(p, hands > 0 ? [hands] : [], COUNTERS); }
      else await p.evaluate(() => { const g = window.__g = []; let last = 0; const f = t => { if (last) g.push(t - last); last = t; if (window.__g) requestAnimationFrame(f); }; requestAnimationFrame(f); });
      if (o.before) await o.before();
      if (o.shots) {      // pictures at those seconds from the start of the timing, while it runs
        const t0 = Date.now();
        for (const s of o.shots) { await p.waitForTimeout(Math.max(0, t0 + s * 1000 - Date.now())); fs.writeFileSync(path.join(OUT, `${o.shotName}-${s}s.png`), await p.screenshot()); }
        await p.waitForTimeout(Math.max(0, t0 + secs * 1000 - Date.now()));
      } else await play(secs, o.walk, o.mouse || o.turn);
      const cpu = busy(c0, cpuNow());
      if (o.untimed) {
        const g = (await p.evaluate(() => { const g = window.__g; window.__g = null; return g; })).sort((a, b) => a - b);
        console.log(`${name}: ${g.length} frames, middle ${g[g.length >> 1].toFixed(1)} ms, over 15 / 20 / 33 ms: ${[15, 20, 33.5].map(v => (100 * g.filter(q => q > v).length / g.length).toFixed(1) + ' %').join(' / ')}, longest ${g[g.length - 1].toFixed(1)} ms; machine ${cpu.toFixed(0)} % busy\n`);
        return;
      }
      const rec = await FS.stop(p); await FS.traceStop(b, rec);
      const w1 = await game.where(p, pl), s = FS.split(rec); let say = FS.text(s, name) + '\n' + even(rec) + `\n  machine ${cpu.toFixed(0)} % busy; the keeper ${w0.map(v => v.toFixed(1)).join(' ')} -> ${w1.map(v => v.toFixed(1)).join(' ')}; ${rec.events.length} one-off events`;
      const gaps = rec.frames.slice(1).map(f => f[1]);
      {   // the resolution's steps: the step is taken at the end of a frame, the new render targets are made in the next
        const F = rec.frames, near = new Set(); let steps = 0;
        for (let i = 1; i < F.length; i++) if (F[i][11] !== F[i - 1][11]) { steps++; for (let k = 0; k <= 3; k++) near.add(i + k); }
        const on = s.slow.filter(q => near.has(q.i - 1)).length, all = [...near].filter(i => i < F.length - 1).length;
        say += `\n  the resolution: ${F[0][11].toFixed(2)} -> ${F[F.length - 1][11].toFixed(2)}, ${steps} steps; ${on} of ${s.slowCount} slow frames are on one or within the 3 frames after it (${(100 * all / Math.max(1, s.frames)).toFixed(1)} % of all frames are)`;
      }
      if (o.late) {       // the split from o.late seconds on, and the slow frames second by second
        const F = rec.frames, k = F.findIndex(f => f[0] - F[0][0] >= o.late * 1000);
        if (k > 0) say += '\n' + FS.text(FS.split(rec, { range: [k, F.length], over: s.limit }), `${name}, from ${o.late} s on`);
        const per = []; for (const q of s.slow) { const sec = Math.floor((q.t - F[0][0]) / 1000); per[sec] = (per[sec] || 0) + 1; }
        say += `\n  slow frames by second from the start: ${Array.from({ length: Math.ceil(secs) }, (_, i) => per[i] || 0).join(' ')}`;
      }
      {   // the display's rhythm, second by second: the share of gaps on one step of the display (or the cap's). A second
          // well under the rest is the machine's (another window drawing, the display), not the page's: flagged
        const F = rec.frames, step = Math.max(rec.refresh, rec.cap ? 1000 / rec.cap : 0), sec = [];
        for (let i = 1; i < F.length; i++) { const k = Math.floor((F[i][0] - F[0][0]) / 1000); (sec[k] = sec[k] || [0, 0])[1]++; if (Math.abs(F[i][1] - Math.round(F[i][1] / rec.refresh) * rec.refresh) < 1.5 && F[i][1] < step * 1.6) sec[k][0]++; }
        const share = sec.filter(Boolean).map(v => v[0] / v[1]), med = share.slice().sort((a, b) => a - b)[share.length >> 1] || 0;
        const off = share.map((v, i) => [i, v]).filter(([, v]) => v < med * 0.6);
        if (off.length) say += `\n  RHYTHM BROKEN in ${off.length} second(s) (${off.map(([i, v]) => i + ': ' + (100 * v).toFixed(0) + ' %').join(', ')} on one step, against ${(100 * med).toFixed(0)} % in the middle second): the machine, not the page?`;
      }
      if (o.after) say += '\n' + await o.after();
      if (name === 'still') stillRec = rec;
      if (o.windows) {    // what the main thread did, counted and attributed, beside the still leg
        const st = stillRec ? [['still leg', 1, stillRec.frames.length, stillRec]] : [];
        const w = o.windows.map(([u, v]) => { const [a, z] = FS.after(rec, 0, u, v); return [`${u}-${v} s`, a, z]; });
        say += '\n' + FS.attributeText(FS.attribute(rec, [...st, ...w]), `  ${name}: the main thread, from the timing's start`);
      }
      const over = [15, 20, 33.5].map(v => (100 * gaps.filter(q => q > v).length / gaps.length).toFixed(1) + ' %').join(' / ');
      const file = name.replace(/[^a-z0-9]+/gi, '-').toLowerCase();
      fs.writeFileSync(path.join(OUT, file + '.txt'), say + `\n  displayed gaps over 15 / 20 / 33 ms: ${over}\n`); fs.writeFileSync(path.join(OUT, file + '.json'), JSON.stringify(rec));
      console.log(say + `\n  displayed gaps over 15 / 20 / 33 ms: ${over}\n`);
      rows.push([name, s, over]);
      // the leg did what its name says (frame_split's columns: the eye at 12..14, where it looks at 15)
      let walked = 0, turned = 0;
      for (let i = 1; i < rec.frames.length; i++) { const u = rec.frames[i - 1], v = rec.frames[i], d = Math.abs(v[15] - u[15]); const m = Math.hypot(v[12] - u[12], v[14] - u[14]); if (m < 1) walked += m; turned += Math.min(d, Math.abs(d - 2 * Math.PI)); }
      // (a moved mouse may turn the view: the "mouse, still" leg's turning is not judged)
      (walked > 0.3 * secs) === !!o.walk && (o.mouse || (turned > 0.05 * secs) === !!o.turn) ? r.ok(`${name}: walked ${walked.toFixed(1)} m, turned ${turned.toFixed(1)} rad`) : r.fail(`${name}: walked ${walked.toFixed(1)} m, turned ${turned.toFixed(1)} rad: not this leg's play`);
      rec.frames.length > 100 ? r.ok(`${name}: ${rec.frames.length} frames timed`) : r.fail(`${name}: only ${rec.frames.length} frames timed`);
    };
    const short = Math.min(10, SECS);
    await run('still', short, {});
    if (ONLY !== 'book') {
    await run('mouse, still', short, { mouse: true });
    await run('turning', short, { turn: true });
    await run('walking', short, { walk: true });
    await run('Vestibule lap 1', SECS, { walk: true, turn: true });
    await run('Vestibule lap 2', SECS, { walk: true, turn: true });
    await run('Vestibule lap 2 untimed', SECS, { walk: true, turn: true, untimed: true });
    }
    // the second room, cold: the timing runs from before the keeper is there
    const c = ONLY === 'book' ? -1 : (await game.ids(p, ['Room: ' + ROOM]))['Room: ' + ROOM];
    if (ONLY === 'book') {}
    else if (!(c > 0)) r.fail(`no room "${ROOM}"`);
    else {
      const at = await game.where(p, c);
      await run(`${ROOM} lap 1`, SECS, { walk: true, turn: true, cold: true, before: () => game.cmd(p, OP.GOTO, pl, Math.round(at[0] * 1000), Math.round((at[1] > 2 ? at[1] : 0) * 1000) + 50, Math.round(at[2] * 1000)) });
      await run(`${ROOM} lap 2`, SECS, { walk: true, turn: true });
    }
    // after a book, and its suspects one at a time: each timed 10 s standing, from the closing (or the message)
    if (!L.flag('no-book')) {
      const reg = await game.byField0(p, 'MMItem', 'register-of-keepers-second');
      const serial = () => p.evaluate(() => Module._mm_debug_message_serial ? Module._mm_debug_message_serial() : -1);
      const canSay = await p.evaluate(() => !!Module._mm_debug_message);
      const read = async () => {
        await lock(false); await game.standBy(p, pl, reg, [0, 0, 0]); await game.cmd(p, OP.GRAB, pl, reg); await p.waitForTimeout(1200);
        await p.keyboard.press('KeyF'); await p.waitForTimeout(2000); await p.keyboard.press('KeyF');
      };
      const cases = [
        { name: 'after a book, pointer let go', tag: 'book-let-go', book: true, lock: false },
        { name: 'after a book, pointer held', tag: 'book-held', book: true, lock: true },
        { name: 'a message, nothing else', tag: 'message', say: true, lock: true },
        { name: 'pointer let go, nothing else', tag: 'let-go', lock: false },
      ];
      if (!(reg > 0)) r.fail('no register-of-keepers-second to read');
      for (const c of cases) {
        if (c.book && !(reg > 0)) continue;
        if (c.say && !canSay) { console.log(`${c.name}: this build has no mm_debug_message; left out`); continue; }
        await game.cmd(p, OP.GOTO, pl, ...home.map((v, k) => Math.round(v * 1000) + (k === 1 ? 50 : 0)));
        await lock(true); await p.waitForTimeout(9000);      // past any message of the last case
        const n = [await serial(), 0, 0];
        await run(c.name, 10, { lock: c.lock, late: 5.5, shots: [1, 4, 7, 9], shotName: c.tag, windows: [[0, 1], [1, 5.5], [5.5, 10]],
          pre: async () => { if (c.book) await read(); n[1] = await serial(); },
          before: async () => { if (c.say) await p.evaluate(() => { Module.ccall('mm_debug_message', null, ['string'], ['A message for the probe, as long as a usual one.']); }); },
          after: async () => { n[2] = await serial(); return n[0] < 0 ? '  messages: not counted in this build' : `  messages: ${n[1] - n[0]} with the book, ${n[2] - n[1]} in the timed 10 s`; } });
        if (c.book) { await game.cmd(p, OP.PLACE, pl, -1); await p.waitForTimeout(800); }
      }
    }
    // the frame cap: how even the same walk is at each (the page's own cap again afterwards)
    const own = await p.evaluate(() => GFX.cap);
    await game.cmd(p, OP.GOTO, pl, ...home.map((v, k) => Math.round(v * 1000) + (k === 1 ? 50 : 0)));
    await p.waitForTimeout(1500);
    for (const cap of (ONLY === 'book' ? '' : L.arg('caps', '60,55,82.5,0')).split(',').filter(Boolean).map(Number)) {
      await p.evaluate(c => { GFX.cap = c; GFX.due = 0; }, cap);
      await p.waitForTimeout(700);
      await run(`Vestibule cap ${cap || 'none'}`, short, { walk: true, turn: true });
    }
    await p.evaluate(c => { GFX.cap = c; GFX.due = 0; }, own);
    await lock(false);
    fs.writeFileSync(path.join(OUT, 'end.png'), await p.screenshot());
    console.log('ALL LEGS, slow frames and the three largest shares of their extra time');
    for (const [n, s] of rows) console.log(`  ${n.padEnd(24)} ${(100 * s.slowCount / s.frames).toFixed(1).padStart(5)} %  longest ${s.longest.toFixed(0).padStart(3)} ms   ${s.parts.slice(0, 3).map(q => `${q.name} ${(100 * q.share).toFixed(0)} %`).join(', ')}`);
  } finally { await b.close().catch(() => {}); srv.stop(); }
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
