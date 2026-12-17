#!/usr/bin/env node
// THE SLOW-FRAME SPLIT NAMES THE RIGHT CAUSE (tests/lib/frame_split.js; docs/lighting.md > Where a slow frame's time goes),
// on a published player page in Edge. Stalls of a known kind are planted among ordinary frames, one kind at a time, and
// each must come out as the leading part:
//   a stage of the page that takes long; a task between two frames; garbage collection; textures made and filled.
// Then: the parts of a frame add up to it, the engine's zones and the GPU's passes are there, dynamic resolution still
// gets its own GPU times, and no page error.
//   BLISS_PORT=8312 node tests/e2e_frame_split.js [--print]
'use strict';
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');
const FS = require('./lib/frame_split.js');

let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'framesplit');
  let browser;
  const done = async code => { proj.cleanup(); if (browser) await browser.close().catch(() => {}); process.exit(code); };
  try {
    browser = await chromium.launch({ executablePath: require('./chromium_path.js'),
      args: ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11', '--enable-precise-memory-info', '--js-flags=--expose-gc'] });
    const ctx = await browser.newContext({ viewport: { width: 960, height: 540 }, deviceScaleFactor: 1 });
    await login(ctx.request);
    const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: proj.name }, timeout: 300000 });
    if (!pub.ok()) { bad('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300)); return done(1); }
    const g = await ctx.newPage(), errors = [];
    g.on('pageerror', e => errors.push(e.message));
    await g.addInitScript(FS.install);
    // the stalls are planted under the tool's own wrappers: in the page before it arms
    await g.addInitScript(() => {
      window.PLANT = null; window.PLANTED = [];
      const busy = ms => { const t = performance.now(); while (performance.now() - t < ms); };
      const t = setInterval(() => {
        if (typeof audioDrain !== 'function' || typeof pumpUiEvents !== 'function') return;
        clearInterval(t);
        let n = 0;
        const a = audioDrain, p = pumpUiEvents;
        audioDrain = function () {
          const k = ++n % 12 === 0 ? window.PLANT : null;
          if (k) window.PLANTED.push(__fs.n);                      // the record this callback will be
          if (k === 'stage') busy(60);
          if (k === 'between') setTimeout(() => busy(60), 0);
          if (k === 'textures') {
            const D = BlissWebGPU.device, px = new Uint8Array(4096 * 4096 * 4);
            for (let i = 0; i < 3; i++) { const x = D.createTexture({ size: [4096, 4096], format: 'rgba8unorm', usage: 6 }); D.queue.writeTexture({ texture: x }, px, { bytesPerRow: 4096 * 4 }, [4096, 4096]); x.destroy(); }
          }
          return a.apply(this, arguments);
        };
        pumpUiEvents = function () {
          if (window.PLANT === 'garbage' && n % 12 === 0) { window.KEEP = []; for (let i = 0; i < 1500000; i++) window.KEEP.push({ i }); gc(); }
          return p.apply(this, arguments);
        };
      }, 5);
    });
    await g.goto(BASE + '/game.html?gfxbench=0&nolock=1');
    await g.waitForFunction(() => typeof Module !== 'undefined' && Module._bliss_current_tick && Module._bliss_current_tick() > 2 && typeof GL !== 'undefined' && GL.backend, null, { timeout: 60000, polling: 100 });
    if (await g.evaluate(() => GL.backend) !== 'webgpu') { console.log('[frame split] no WebGPU here: SKIPPED'); return done(0); }
    await g.waitForTimeout(3000);

    const run = async plant => {
      await g.evaluate(p => { window.PLANT = null; window.KEEP = null; window.PLANTED = []; }, plant);
      await FS.traceStart(browser, g); await FS.start(g);
      await g.evaluate(p => { window.PLANT = p; }, plant);
      await g.waitForTimeout(4000);
      const rec = await FS.stop(g);
      rec.planted = await g.evaluate(() => { window.PLANT = null; return window.PLANTED; });
      await FS.traceStop(browser, rec);
      return rec;
    };
    const want = { stage: /^sound$/, between: /^other browser tasks$/, garbage: /^garbage collection$/, textures: /^GPU: texture|GPU process/ };
    for (const plant in want) {
      const rec = await run(plant), s = FS.split(rec);
      if (process.argv.includes('--print')) console.log(FS.text(s, plant) + '\n');
      // judged on the planted frames alone: a busy machine's own slow frames are not the test's. A stall on the
      // GPU's side shows up to three frames later.
      const late = plant === 'textures' ? 3 : 0, hit = [], miss = [];
      for (const n of rec.planted.slice(0, -1)) {
        const near = s.slow.filter(r => r.i - 1 >= n && r.i - 1 <= n + late);
        (near.some(r => want[plant].test(r.lead)) ? hit : miss).push(near.map(r => r.lead + ' ' + r.gap.toFixed(0)).join(', ') || 'not slow');
      }
      hit.length >= 5 && hit.length >= 0.8 * (hit.length + miss.length) ? ok(`${plant}: ${hit.length} of ${hit.length + miss.length} planted stalls put down to it`)
        : bad(`${plant}: ${hit.length} of ${hit.length + miss.length} planted stalls put down to it; the others: ${miss.slice(0, 8).join(' | ')}`);
      if (plant === 'stage') {
        const off = rec.frames.map((f, i) => Math.abs(f[3] - f[2] - rec.inside[i].reduce((a, v) => a + v, 0)));
        const worst = Math.max(...off);
        worst < 0.5 ? ok(`the parts add up to the frame (off by ${worst.toFixed(2)} ms at most)`) : bad(`the parts miss the frame by ${worst.toFixed(2)} ms`);
        const tick = rec.zones.indexOf('sim.tick');
        tick >= 0 && rec.zone.some(z => z[tick] > 0) ? ok(`${rec.zones.length} engine zones read`) : bad('no engine zones');
        rec.gpu.filter(p => p.some(v => v > 0)).length > rec.frames.length / 2 ? ok('the GPU\'s passes are timed: ' + rec.passes.join(', ')) : bad('GPU passes timed on few frames');
        rec.skipped.length < 6 ? ok('not found on the page: ' + (rec.skipped.join(', ') || 'nothing')) : bad('not found on the page: ' + rec.skipped.join(', '));
      }
    }
    {   // under the page's frame cap only the frames drawn are frames
      await g.evaluate(() => { GFX.cap = 30; GFX.due = 0; });
      const rec = await run(null), q = FS.split(rec);
      await g.evaluate(() => { GFX.cap = 0; GFX.due = 0; });
      q.cap === 30 && rec.frames.length > 70 && rec.frames.length < 140 && q.ordinary > 28 ? ok(`capped at 30: ${rec.frames.length} frames in 4 s, the ordinary one ${q.ordinary.toFixed(1)} ms`)
        : bad(`capped at 30: ${rec.frames.length} frames in 4 s, the ordinary one ${q.ordinary.toFixed(1)} ms, cap read as ${q.cap}`);
    }
    await g.evaluate(() => { GFX.gpuT.length = 0; });
    await g.waitForTimeout(1500);
    const theirs = await g.evaluate(() => GFX.gpuT.length);
    theirs > 3 ? ok('dynamic resolution still gets its GPU times') : bad(`dynamic resolution got ${theirs} GPU times in 1.5 s`);
    errors.length ? bad('page errors: ' + errors.slice(0, 3).join(' | ')) : ok('no page error');
  } catch (e) { bad(e.stack || e); }
  console.log(failures ? `[frame split] FAIL (${failures})` : '[frame split] PASS');
  return done(failures ? 1 : 0);
})();
