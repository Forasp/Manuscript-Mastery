// PROBE: the house's tick rate in a session of --peers pages (host + joiners, each its own Edge), idle,
// and why. Per page over --secs: ticks per second against sim_hz; rAF per second; the share of frames
// lockstep spent WAITING on another peer's input (bliss_net_waiting_tick != 0); the engine's own cost
// (bliss_set_profiling). A page that is busy and rarely waits is the bottleneck; pages that wait while
// none is busy point at the network path.
//   node tests/probe_coop_rate.js [--peers 4] [--secs 15] [--web build/web/bliss] [--no-publish]
'use strict';
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game } = L;
const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const PEERS = +L.arg('peers', '4');
const SECS = +L.arg('secs', '15');
const DELAY = +L.arg('delay', '0');   // > 0: the host opens its session with this input delay (else the project's)
const r = L.reporter();
(async () => {
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const room = 'rate' + Math.floor(Math.random() * 1e6);
  const browsers = [];
  const open = async q => {
    const b = await L.launch(L.edge()); browsers.push(b);
    const ctx = await b.newContext({ viewport: { width: 960, height: 540 } });
    await ctx.addInitScript(() => { try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {} });
    if (DELAY > 0) await ctx.addInitScript(d => {
      const t = setInterval(() => { try { if (typeof engineReady !== 'undefined' && engineReady && !Module._bliss_net_active()) Module._bliss_set_net_input_delay(d); else if (Module._bliss_net_active()) clearInterval(t); } catch (e) {} }, 5);
    }, DELAY);
    const p = await ctx.newPage();
    await p.goto(srv.base + '/game.html' + q + '&nolock=1');
    return p;
  };
  try {
    const pages = [await open('?host=' + room)];
    await pages[0].waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 60, null, { timeout: 240000 });
    for (let i = 1; i < PEERS; i++) {
      const J = await open('?join=' + room);
      await J.waitForFunction(() => window.netInfo && netInfo().phase === 'playing', null, { timeout: 240000 });
      pages.push(J);
    }
    for (const p of pages) await game.frames(p, 60);
    const measure = p => p.evaluate(async secs => {
      Module._bliss_set_profiling(1); Module._bliss_capture_clear();
      let raf = 0, wait = 0, stop = false;
      const f = () => { raf++; if (Module._bliss_net_waiting_tick && Module._bliss_net_waiting_tick() !== 0) wait++; if (!stop) requestAnimationFrame(f); };
      requestAnimationFrame(f);
      const t0 = performance.now(), k0 = Module._bliss_current_tick();
      await new Promise(res => setTimeout(res, secs * 1000));
      stop = true;
      const dt = (performance.now() - t0) / 1000;
      const n = Module._bliss_capture_read(0), st = Module._bliss_capture_stride(), B = Module._bliss_capture_buffer() / 4, F = Module.HEAPF32;
      let cost = 0; for (let i = 0; i < n; i++) cost += F[B + i * st + 3];
      return { delay: Module._bliss_net_delay(), tps: (Module._bliss_current_tick() - k0) / dt, hz: Module._bliss_sim_hz(), rafps: raf / dt, waitPct: raf ? 100 * wait / raf : 0, busyPct: cost / dt / 10 };
    }, SECS);
    const res = await Promise.all(pages.map(measure));
    console.log(`${PEERS} peer(s), idle, ${SECS} s:`);
    res.forEach((x, i) => console.log(`  ${i ? 'j' + i : 'host'}: ${x.tps.toFixed(1)} ticks/s (sim_hz ${x.hz}, input delay ${x.delay}); rAF ${x.rafps.toFixed(1)}/s; waiting on input ${x.waitPct.toFixed(0)}% of frames; engine busy ${x.busyPct.toFixed(0)}%`));
  } finally { for (const b of browsers) await b.close().catch(() => {}); }
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
