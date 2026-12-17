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
const SECS = +L.arg('secs', '20'), OUT = path.resolve(L.arg('out', path.join(L.ROOT, 'build', 'slow-frames'))), ROOM = L.arg('room', 'Reading Room');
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
    await p.goto(srv.base + '/game.html?nolock=1&gfxbench=0');
    await p.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 60, null, { timeout: 240000 });
    await p.waitForTimeout(6000);
    const pl = (await game.ids(p, ['Librarian'])).Librarian;
    const gpu = await p.evaluate(async () => { const a = await navigator.gpu.requestAdapter(), i = a.info || {}; return [i.vendor, i.architecture].join(' ') + (BlissWebGPU.hasTimestamps ? '' : ', NO GPU TIMESTAMPS'); });
    const gfx = await p.evaluate(() => JSON.stringify(blissGraphics.get()));
    console.log(`GPU ${gpu}; graphics ${gfx}`);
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
    const rows = [];
    const run = async (name, secs, o) => {
      await lock(!!o.turn); await p.mouse.move(x, 360); await p.waitForTimeout(o.cold ? 0 : 500);
      const c0 = cpuNow(), w0 = await game.where(p, pl);
      if (!o.untimed) { await FS.traceStart(b, p); await FS.start(p); }
      else await p.evaluate(() => { const g = window.__g = []; let last = 0; const f = t => { if (last) g.push(t - last); last = t; if (window.__g) requestAnimationFrame(f); }; requestAnimationFrame(f); });
      if (o.before) await o.before();
      await play(secs, o.walk, o.mouse || o.turn);
      const cpu = busy(c0, cpuNow());
      if (o.untimed) {
        const g = (await p.evaluate(() => { const g = window.__g; window.__g = null; return g; })).sort((a, b) => a - b);
        console.log(`${name}: ${g.length} frames, middle ${g[g.length >> 1].toFixed(1)} ms, over 15 / 20 / 33 ms: ${[15, 20, 33.5].map(v => (100 * g.filter(q => q > v).length / g.length).toFixed(1) + ' %').join(' / ')}, longest ${g[g.length - 1].toFixed(1)} ms; machine ${cpu.toFixed(0)} % busy\n`);
        return;
      }
      const rec = await FS.stop(p); await FS.traceStop(b, rec);
      const w1 = await game.where(p, pl), s = FS.split(rec), say = FS.text(s, name) + `\n  machine ${cpu.toFixed(0)} % busy; the keeper ${w0.map(v => v.toFixed(1)).join(' ')} -> ${w1.map(v => v.toFixed(1)).join(' ')}; ${rec.events.length} one-off events`;
      const gaps = rec.frames.slice(1).map(f => f[1]);
      const over = [15, 20, 33.5].map(v => (100 * gaps.filter(q => q > v).length / gaps.length).toFixed(1) + ' %').join(' / ');
      const file = name.replace(/[^a-z0-9]+/gi, '-').toLowerCase();
      fs.writeFileSync(path.join(OUT, file + '.txt'), say + `\n  displayed gaps over 15 / 20 / 33 ms: ${over}\n`); fs.writeFileSync(path.join(OUT, file + '.json'), JSON.stringify(rec));
      console.log(say + `\n  displayed gaps over 15 / 20 / 33 ms: ${over}\n`);
      rows.push([name, s, over]);
      // the leg did what its name says (frame_split's columns: the eye at 12..14, where it looks at 15)
      let walked = 0, turned = 0;
      for (let i = 1; i < rec.frames.length; i++) { const u = rec.frames[i - 1], v = rec.frames[i], d = Math.abs(v[15] - u[15]); const m = Math.hypot(v[12] - u[12], v[14] - u[14]); if (m < 1) walked += m; turned += Math.min(d, Math.abs(d - 2 * Math.PI)); }
      (walked > 0.3 * secs) === !!o.walk && (turned > 0.05 * secs) === !!o.turn ? r.ok(`${name}: walked ${walked.toFixed(1)} m, turned ${turned.toFixed(1)} rad`) : r.fail(`${name}: walked ${walked.toFixed(1)} m, turned ${turned.toFixed(1)} rad: not this leg's play`);
      rec.frames.length > 100 ? r.ok(`${name}: ${rec.frames.length} frames timed`) : r.fail(`${name}: only ${rec.frames.length} frames timed`);
    };
    const short = Math.min(10, SECS);
    await run('still', short, {});
    await run('mouse, still', short, { mouse: true });
    await run('turning', short, { turn: true });
    await run('walking', short, { walk: true });
    await run('Vestibule lap 1', SECS, { walk: true, turn: true });
    await run('Vestibule lap 2', SECS, { walk: true, turn: true });
    await run('Vestibule lap 2 untimed', SECS, { walk: true, turn: true, untimed: true });
    // the second room, cold: the timing runs from before the keeper is there
    const c = (await game.ids(p, ['Room: ' + ROOM]))['Room: ' + ROOM];
    if (!(c > 0)) r.fail(`no room "${ROOM}"`);
    else {
      const at = await game.where(p, c);
      await run(`${ROOM} lap 1`, SECS, { walk: true, turn: true, cold: true, before: () => game.cmd(p, OP.GOTO, pl, Math.round(at[0] * 1000), Math.round((at[1] > 2 ? at[1] : 0) * 1000) + 50, Math.round(at[2] * 1000)) });
      await run(`${ROOM} lap 2`, SECS, { walk: true, turn: true });
    }
    await lock(false);
    fs.writeFileSync(path.join(OUT, 'end.png'), await p.screenshot());
    console.log('ALL LEGS, slow frames and the three largest shares of their extra time');
    for (const [n, s] of rows) console.log(`  ${n.padEnd(24)} ${(100 * s.slowCount / s.frames).toFixed(1).padStart(5)} %  longest ${s.longest.toFixed(0).padStart(3)} ms   ${s.parts.slice(0, 3).map(q => `${q.name} ${(100 * q.share).toFixed(0)} %`).join(', ')}`);
  } finally { await b.close().catch(() => {}); srv.stop(); }
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
