#!/usr/bin/env node
// THE FRAME CAP IS EVEN (docs/lighting.md > Graphics quality), on the published player page in Edge.
//   1. on simulated displays (the page's own capPacer fed their timestamps): under a cap every picture stays up for the
//      same number of refreshes, the rate is the nearest even one not far above the cap, and no frame is skipped by a
//      display that runs a hair fast; a display changed for another, frames that take too long, and timestamps with no
//      rhythm are all taken as they come;
//   2. on this machine's display: no picture is replaced early, and the time given to the game is the time between the
//      pictures, skipped callbacks included.
//   BLISS_PORT=8312 node tests/e2e_frame_pace.js [--print]      --print: the live intervals at caps 60, 55, 82.5 and none
'use strict';
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };
// display Hz, cap, the refreshes each picture should stay up
const EVEN = [[165, 60, 3], [165, 30, 5], [165, 90, 2], [165, 144, 1], [144, 60, 2], [144, 30, 4], [120, 60, 2], [120, 30, 4], [240, 60, 4], [240, 144, 2],
              [100, 60, 2], [75, 60, 1], [75, 30, 2], [60, 60, 1], [60.02, 60, 1], [60.3, 60, 1], [59.94, 60, 1], [60, 30, 2], [60, 120, 1], [164.8, 60, 3]];

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'framepace');
  let browser;
  const done = async code => { proj.cleanup(); if (browser) await browser.close().catch(() => {}); process.exit(code); };
  try {
    browser = await chromium.launch({ executablePath: require('./chromium_path.js'), args: ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'] });
    const ctx = await browser.newContext({ viewport: { width: 960, height: 540 }, deviceScaleFactor: 1 });
    await login(ctx.request);
    const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: proj.name }, timeout: 300000 });
    if (!pub.ok()) { bad('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300)); return done(1); }
    const g = await ctx.newPage(), errors = [];
    g.on('pageerror', e => errors.push(e.message));
    await g.goto(BASE + '/game.html?gfxbench=0&nolock=1');
    await g.waitForFunction(() => typeof Module !== 'undefined' && Module._bliss_current_tick && Module._bliss_current_tick() > 2 && typeof GL !== 'undefined' && GL.backend, null, { timeout: 60000, polling: 100 });
    await g.waitForTimeout(2500);

    if (await g.evaluate(() => typeof capPacer === 'function')) {
      // 1. steps: the callback times, as [ms between callbacks, how many]; from: callbacks let pass first (it is learning the display)
      const sim = (steps, cap, from, round) => g.evaluate(([steps, cap, from, round]) => {
        const p = capPacer(), gaps = {}; let t = 5000, i = 0, last = -1, shown = 0;
        for (const [ms, n] of steps) for (let k = 0; k < n; k++, i++) {
          t += Array.isArray(ms) ? ms[k % ms.length] : ms;
          if (p.skip(round ? Math.round(t) : t, cap)) continue;
          if (last >= from) { const r = i - last; gaps[r] = (gaps[r] || 0) + 1; shown++; }
          last = i;
        }
        return { gaps, shown, refresh: p.refresh, interval: p.interval(cap) };
      }, [steps, cap, from, round]);
      const wrong = [];
      for (const [hz, cap, want] of EVEN) {
        const r = await sim([[1000 / hz, Math.round(hz * 120)]], cap, 60), keys = Object.keys(r.gaps);
        if (keys.length !== 1 || +keys[0] !== want || Math.abs(r.interval - want * 1000 / hz) > 0.05) wrong.push(`${hz} Hz capped at ${cap}: ${JSON.stringify(r.gaps)}, wanted every ${want}; interval ${r.interval.toFixed(2)}`);
      }
      wrong.length ? bad('uneven: ' + wrong.join(' | ')) : ok(`${EVEN.length} displays and caps for two minutes each: every picture up for the same number of refreshes`);
      const whole = await sim([[1000 / 165, 6000]], 60, 60, true);                    // a browser that gives whole milliseconds
      Object.keys(whole.gaps).join() === '3' ? ok('the same with timestamps in whole milliseconds') : bad('whole milliseconds: ' + JSON.stringify(whole.gaps));
      const moved = await sim([[1000 / 165, 3000], [1000 / 60, 1200]], 60, 3200);     // the window dragged to a 60 Hz screen, and back
      const back = await sim([[1000 / 60, 1200], [1000 / 165, 3000]], 60, 1400);
      Object.keys(moved.gaps).join() === '1' && Object.keys(back.gaps).join() === '3' ? ok('moved to another screen, it follows') : bad('moved: ' + JSON.stringify([moved.gaps, back.gaps]));
      // 165 Hz, the page too slow for it: callbacks come every second refresh for a while, then every one again
      const load = await sim([[1000 / 165, 1000], [2000 / 165, 2000], [1000 / 165, 2000]], 60, 3200);
      Object.keys(load.gaps).join() === '3' ? ok('after a slow stretch it is even again, at the same rate') : bad('after a slow stretch: ' + JSON.stringify(load.gaps));
      // no rhythm (a browser with no display to wait for): the cap still holds as a rate
      const noise = await sim([[[1.1, 2.9, 4.2, 0.8, 3.3, 2.2, 5.1], 30000]], 60, 60), fps = noise.shown / (30000 * 2.8 / 1000);
      Math.abs(fps - 60) < 3 ? ok(`callbacks with no rhythm: ${fps.toFixed(1)} frames a second`) : bad(`callbacks with no rhythm: ${fps.toFixed(1)} frames a second`);
    } else bad('the page has no capPacer (the rule before 2026-12-16)');

    // 2. this display: every drawn frame's time and the time step the game got
    await g.evaluate(() => {
      window.PACE = null; let rafAt = 0;
      const st = streamTick, bf = Module._bliss_frame, raf = t => { if (window.PACE && rafAt) window.PACE.raf.push(t - rafAt); rafAt = t; requestAnimationFrame(raf); };
      requestAnimationFrame(raf);
      streamTick = function (now) { window.NOW = now; return st.apply(this, arguments); };
      Module._bliss_frame = dt => { if (window.PACE) window.PACE.drawn.push([window.NOW, dt]); return bf(dt); };
    });
    for (const cap of [60, 55, 82.5, 0]) {
      await g.evaluate(c => { GFX.cap = c; GFX.due = 0; }, cap);
      await g.waitForTimeout(700);
      await g.evaluate(() => { window.PACE = { raf: [], drawn: [] }; });
      await g.waitForTimeout(4000);
      const r = await g.evaluate(() => { const p = window.PACE; window.PACE = null; p.every = typeof GFX.pacer === 'object' ? GFX.pacer.every(GFX.cap) : 0; return p; });
      const raf = r.raf.slice().sort((a, b) => a - b), R = raf[Math.floor(raf.length * 0.2)], gaps = {}, n = r.drawn.length - 1;
      let off = 0, early = 0;
      for (let i = 1; i <= n; i++) { const d = r.drawn[i][0] - r.drawn[i - 1][0], k = Math.round(d / R); gaps[k] = (gaps[k] || 0) + 1; if (d < 100) off = Math.max(off, Math.abs(d - r.drawn[i][1])); if (r.every && k < r.every) early++; }
      const line = `this display (${(1000 / R).toFixed(1)} Hz), cap ${cap || 'none'}: ` + Object.entries(gaps).map(([k, v]) => `${(k * R).toFixed(1)} ms ${(100 * v / n).toFixed(0)} %`).join(', ');
      if (process.argv.includes('--print')) console.log('      ' + line);
      if (n < 60) bad(`cap ${cap}: only ${n} frames`);
      else if (off > 0.01) bad(`cap ${cap}: the game's time step is off from the pictures' by ${off.toFixed(2)} ms`);
      else if (early) bad(`cap ${cap}: ${early} of ${n} pictures replaced early; ${line}`);
      else ok(`cap ${cap || 'none'}: ${n} frames, none early, and the game is given the time between them`);
    }
    // a page slow from its first frame (30 a second on a 60 Hz display, capped at 60): the target is the cap's, not the page's own pace
    const want = await g.evaluate(() => {
      const p = GFX.pacer, r = GFX.refresh, c = GFX.cap;
      GFX.pacer = capPacer(); GFX.cap = 60; GFX.refresh = 1000 / 60;
      for (let i = 0, t = 5000; i < 600; i++, t += 2000 / 60) GFX.pacer.skip(t, 60);
      const w = gfxWant(); GFX.pacer = p; GFX.refresh = r; GFX.cap = c; return w;
    });
    Math.abs(want - 1000 / 60) < 0.1 ? ok('a page slow from the start is still measured against its cap') : bad(`a page slow from the start is measured against ${want.toFixed(1)} ms`);
    errors.length ? bad('page errors: ' + errors.slice(0, 3).join(' | ')) : ok('no page error');
  } catch (e) { bad(e.stack || e); }
  console.log(failures ? `[frame pace] FAIL (${failures})` : '[frame pace] PASS');
  return done(failures ? 1 : 0);
})();
