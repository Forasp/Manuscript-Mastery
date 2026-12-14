// boot_probe.js [--web DIR] [--runs plain,memdiag,plain] [--wait 90]: the game's boot, timed in headless Edge, once per run
// in a fresh context (fp-memory, 2026-12-11). GH3f's walk saw ONE 29 s long task from 3.6 s, inside _bliss_frame (the
// game's frame loop), with 0 maps decoded until it ended; every GH3 run since 12-09 shows the same ~30 s. The walk runs
// with ?memdiag=1 (allocation hooks, bliss_diag.js): this sets runs with and without it side by side.
// Per run: BlissLighting's boot timeline (popIn.boot: first view / start room textured, the long tasks, BLISS_BOOT's
// marks), the frames drawn in the first 10 s after the loading screen, and the page's longest task.
// EDGE ONLY, the pointer-lock stub loaded (tests/lib/e2e_game.js launch) and ?nolock=1; its own server, 127.0.0.1.
'use strict';
const path = require('path');
const L = require(path.join(__dirname, '..', '..', 'tests', 'lib', 'e2e_game.js'));
const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const RUNS = L.arg('runs', 'plain,memdiag,plain').split(',').filter(Boolean);
const WAIT = +L.arg('wait', 90) * 1000;
const EDGE = L.edge();

(async () => {
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  const rows = [];
  try {
    for (const run of RUNS) {
      const memdiag = run === 'memdiag';
      const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 } });
      await ctx.addInitScript(md => {
        try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {}
        if (md) window.BLISS_MEMDIAG = 1;
        // frames drawn, by time (rAF), from the page's start
        window.__bp = { frames: [] };
        const f = t => { window.__bp.frames.push(Math.round(t)); if (window.__bp.frames.length < 100000) requestAnimationFrame(f); };
        requestAnimationFrame(f);
      }, memdiag);
      const page = await ctx.newPage();
      const errs = [];
      page.on('pageerror', e => errs.push(e.message));
      const t0 = Date.now();
      await page.goto(`${srv.base}/game.html?nolock=1${memdiag ? '&memdiag=1' : ''}`);
      let b = null;
      while (Date.now() - t0 < WAIT) {
        await new Promise(r => setTimeout(r, 2000));
        b = await page.evaluate(() => { try { return BlissLighting.streamStats().popIn.boot; } catch (e) { return null; } }).catch(() => null);
        if (b && b.stage >= 2 && (b.start_room_ms != null || b.room_timed_out)) break;
      }
      const fr = await page.evaluate(() => window.__bp.frames).catch(() => []);
      const ready = b && b.ready_at_ms || 0;
      const in10 = fr.filter(t => t >= ready && t < ready + 10000).length;
      let gap = 0, gapAt = 0; for (let i = 1; i < fr.length; i++) if (fr[i] - fr[i - 1] > gap) { gap = fr[i] - fr[i - 1]; gapAt = fr[i - 1]; }
      const row = { run, wall_s: Math.round((Date.now() - t0) / 100) / 10, ready_at_ms: ready, first_view_ms: b && b.first_view_ms, start_room_ms: b && b.start_room_ms,
                    view_n: b && b.view_n, room_n: b && b.room_n, timed_out: b ? [b.view_timed_out, b.room_timed_out] : null,
                    long_tasks_ms: b && b.long_tasks_ms, long_tasks: b && b.long_tasks, frames_10s_after_ready: in10,
                    longest_frame_gap_ms: gap, gap_from_ms: gapAt, marks: b && b.marks, errors: errs.slice(0, 3) };
      rows.push(row);
      console.log(`${run}: first view ${row.first_view_ms} ms, start room ${row.start_room_ms} ms (from the first streamed frame at ${ready} ms); ` +
                  `long tasks ${row.long_tasks_ms} ms; longest frame gap ${gap} ms from ${gapAt} ms; ${in10} frames in the 10 s after ready`);
      console.log('  long tasks [start, ms]: ' + JSON.stringify(row.long_tasks));
      console.log('  boot marks: ' + JSON.stringify(row.marks));
      if (errs.length) console.log('  page errors: ' + errs.slice(0, 3).join(' | '));
      await ctx.close();
    }
  } finally { await browser.close(); srv.stop(); }
  console.log('\n' + JSON.stringify(rows));
  process.exit(0);
})().catch(e => { console.error(e); process.exit(1); });
