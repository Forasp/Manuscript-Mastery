// PROBE: how fast one page runs the house's sim, alone (no lockstep), and where a frame's time goes.
// A lone host (title skipped) plays for --secs; the engine's profiler (bliss_set_profiling) keeps
// every frame. Prints ticks per second against sim_hz, wall time per frame (rAF), the engine's own
// cost per frame, and the zones that cost most (bliss_capture_*).
//   node tests/probe_tick_rate.js [--secs 10] [--web build/web/bliss] [--no-publish] [--host room|--solo]
'use strict';
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game } = L;
const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SECS = +L.arg('secs', '10');
const r = L.reporter();
(async () => {
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const b = await L.launch(L.edge());
  try {
    const ctx = await b.newContext({ viewport: { width: 960, height: 540 } });
    await ctx.addInitScript(() => { try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {} });
    const p = await ctx.newPage();
    const q = L.flag('solo') ? '?nolock=1' : '?host=tickprobe' + Math.floor(Math.random() * 1e6) + '&nolock=1';
    await p.goto(srv.base + '/game.html' + q);
    await p.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 60, null, { timeout: 240000 });
    await game.frames(p, 60);
    const out = await p.evaluate(async secs => {
      Module._bliss_set_profiling(1);
      Module._bliss_capture_clear();
      let raf = 0; const count = () => { raf++; if (!stop) requestAnimationFrame(count); }; let stop = false; requestAnimationFrame(count);
      const t0 = performance.now(), k0 = Module._bliss_current_tick();
      await new Promise(res => setTimeout(res, secs * 1000));
      stop = true;
      const dt = (performance.now() - t0) / 1000, ticks = Module._bliss_current_tick() - k0;
      const n = Module._bliss_capture_read(0), st = Module._bliss_capture_stride(), zn = Module._bliss_capture_zone_count();
      const B = Module._bliss_capture_buffer() / 4, F = Module.HEAPF32;
      const zones = [];
      for (let z = 0; z < zn; z++) zones.push({ name: UTF8ToString(Module._bliss_capture_zone_name(z)), ms: 0, calls: 0, max: 0 });
      const cost = [];
      for (let i = 0; i < n; i++) {
        const o = B + i * st;
        cost.push(F[o + 3]);
        for (let z = 0; z < zn; z++) { const c = F[o + 5 + z * 2], m = F[o + 5 + z * 2 + 1]; zones[z].calls += c; zones[z].ms += m; if (m > zones[z].max) zones[z].max = m; }
      }
      cost.sort((a, b) => a - b);
      const pc = q => cost.length ? cost[Math.min(cost.length - 1, Math.floor(cost.length * q))] : 0;
      zones.sort((a, b) => b.ms - a.ms);
      return { secs: dt, ticks, tps: ticks / dt, hz: Module._bliss_sim_hz(), raf, rafps: raf / dt, frames: n,
               cost: { p50: pc(0.5), p95: pc(0.95), max: cost[cost.length - 1] || 0, sum: cost.reduce((a, b) => a + b, 0) },
               top: zones.slice(0, 18).map(z => ({ name: z.name, msPerSec: +(z.ms / dt).toFixed(1), calls: z.calls, max: +z.max.toFixed(1) })),
               objects: Module._bliss_object_count ? Module._bliss_object_count() : -1 };
    }, SECS);
    console.log(`ticks: ${out.ticks} in ${out.secs.toFixed(1)} s = ${out.tps.toFixed(1)} /s (sim_hz ${out.hz}); rAF ${out.rafps.toFixed(1)} /s; ` +
                `engine frames captured ${out.frames}; engine cost per frame p50 ${out.cost.p50.toFixed(1)} ms, p95 ${out.cost.p95.toFixed(1)}, max ${out.cost.max.toFixed(1)}; ` +
                `engine busy ${(out.cost.sum / out.secs / 10).toFixed(0)}% of wall; objects ${out.objects}`);
    for (const z of out.top) console.log(`  ${String(z.msPerSec).padStart(7)} ms/s  ${String(z.calls).padStart(6)} calls  max ${String(z.max).padStart(6)} ms  ${z.name}`);
  } finally { await b.close(); }
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
