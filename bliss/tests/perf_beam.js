#!/usr/bin/env node
// WHAT A LAMP'S BEAM COSTS (2026-11-26, docs/atmosphere.md ▸ Beams), measured. Not a pass/fail suite.
//
//   BLISS_PORT=8312 BLISS_CHROMIUM=<edge> node tests/perf_beam.js [--frames 90] [--out results.json]
//
// The furnished hall of tests/e2e_bigroom.js (tests/fixtures/projects/bighall: 3,000 books, 60
// lights, the evening sun's shafts through five windows), at 1920 x 1080, from its "hall"
// viewpoint, with eight SpotLights hung down the length of the view at 3.6 m, pointing down and
// shadowed. The lamps are there in every row; only how many have `beam` 2000 changes (0, 1, 4,
// 8), so the difference is the beams and nothing else. Two series: the hall as shipped (its sun
// shafts on, the pass already runs) and with the sun's shafts off (the first beam starts the pass).
// Frame cost as e2e_bigroom takes it: frames back to back, the GPU drained, the best of three runs.
'use strict';
const fs = require('fs');
const { chromium } = require('playwright');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { projectOpened } = require('./lib/open_project.js');

const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const FRAMES = +arg('frames', 90);
const OUTFILE = arg('out', null);
const GPU_ARGS = ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11',
                  '--disable-gpu-vsync', '--disable-frame-rate-limit',
                  '--enable-dawn-features=allow_unsafe_apis', '--enable-webgpu-developer-features',
                  '--disable-dawn-features=timestamp_quantization'];
const EYE = [-8.6, 1.7, 4.2], AT = [2, 2.6, -3.2];

sweepScratch();
const scratch = cloneProject('bighall', 'perfbeam');
process.on('exit', () => scratch.cleanup());

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js'), args: GPU_ARGS });
  const ctx = await browser.newContext({ viewport: { width: 1920, height: 1080 }, deviceScaleFactor: 1 });
  const page = await ctx.newPage();
  await login(ctx.request);
  await page.goto(BASE + '/editor.html');
  await page.waitForSelector(`[data-open="${scratch.name}"]`, { timeout: 30000 });
  await page.click(`[data-open="${scratch.name}"]`);
  await projectOpened(page, 'Hall');
  await page.waitForFunction(() => GL.backend === 'webgpu' || GL.backend === 'webgl2', null, { timeout: 30000 });
  if (await page.evaluate(() => GL.backend) !== 'webgpu') { console.log('[perf_beam] no WebGPU; SKIP'); await browser.close(); process.exit(0); }
  await page.waitForFunction(() => { const m = BlissWebGPU.material('hall_covers');
    return m && m.layers && m.layers.base === 16 && meshIds.SM_Book_Octavo_LOD1 !== undefined; }, null, { timeout: 60000 }).catch(() => {});
  const adapter = await page.evaluate(() => GL.adapterInfo || null);
  const d = AT.map((v, k) => v - EYE[k]), dist = Math.hypot(...d), f = d.map(x => x / dist);
  const cam = { target: AT, yaw: Math.atan2(f[0], f[2]), pitch: Math.asin(-f[1]), dist };
  // the eight lamps, down the view
  const lamps = [...Array(8).keys()].map(k => { const u = 0.25 + 0.075 * k;
    return [EYE[0] + d[0] * u + (k % 2 ? 0.6 : -0.6), 3.6, EYE[2] + d[2] * u]; });
  await page.evaluate(([cam, lamps]) => {
    document.body.classList.add('gamemode'); Module._bliss_select_clear(); pollSelection(true);
    Module._bliss_set_authoring(0); resize();
    window.__gpu = []; window.__gpuErr = [];
    BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 160)));
    BlissWebGPU.setGpuTiming((tag, t) => { let s = 0; for (const k in t) s += t[k]; window.__gpu.push({ total: s, ...t }); });
    const rr = BlissWebGPU.render;
    BlissWebGPU.render = function (...a) { BlissWebGPU.beginGpuFrame(1); return rr.apply(this, a); };
    BlissLighting.setModel('advanced', Module, { shadow_lights: 24, cube_size: 256, cascade_size: 2048, shaft_steps: 24,
                                                shadow_updates: 4, region_fit: true });
    Module._bliss_set_camera_clip(0.05, 300);
    Module._bliss_camera_look_at(cam.target[0], cam.target[1], cam.target[2], cam.yaw, cam.pitch, cam.dist);
    const ST = Module.ccall('bliss_comp_find', 'number', ['string'], ['SpotLight']);
    window.__lamps = lamps.map(p => {
      const e = Module._bliss_object_new(-1);
      Module._bliss_object_set_pos_milli(e, Math.round(p[0] * 1000), Math.round(p[1] * 1000), Math.round(p[2] * 1000));
      Module._bliss_object_set_rot_milli(e, -707, 0, 0, 707);
      Module._bliss_attach(ST, e);
      const set = (fi, v) => Module._bliss_comp_set(ST, e, fi, v);
      set(1, 3000); set(2, 1000); set(3, 850); set(4, 620); set(5, 7000); set(8, 1000); set(9, 0);
      set(10, 12000); set(11, 24000); set(12, 0);
      return e;
    });
    window.__ST = ST;
  }, [cam, lamps]);

  // the sun's shafts: on as shipped, or off (the Environment's and every AtmosphereKey's)
  const sunShafts = on => page.evaluate(on => {
    window.__shaftSave = window.__shaftSave || [];
    for (const name of ['Environment', 'AtmosphereKey']) {
      const T = Module.ccall('bliss_comp_find', 'number', ['string'], [name]);
      if (T < 0) continue;
      const fi = COMPID[name] && COMPID[name][1].shafts;
      if (fi === undefined) continue;
      for (let i = 0; i < Module._bliss_comp_count(T); i++) {
        const e = Module._bliss_comp_instance_entity(T, i);
        if (!on) { window.__shaftSave.push([T, e, fi, Module._bliss_comp_get(T, e, fi)]); Module._bliss_comp_set(T, e, fi, 0); }
      }
    }
    if (on) { for (const [T, e, fi, v] of window.__shaftSave) Module._bliss_comp_set(T, e, fi, v); window.__shaftSave = []; }
    const E = Module.HEAPF32, ep = Module._bliss_render_env() >> 2;
    return E[ep + 19];
  }, on);

  const med = a => { const s = [...a].sort((x, y) => x - y); return s.length ? s[Math.floor(s.length / 2)] : 0; };
  async function measure(nBeams) {
    const R = await page.evaluate(async ([N, nb]) => {
      window.__lamps.forEach((e, k) => Module._bliss_comp_set(window.__ST, e, 12, k < nb ? 2000 : 0));
      const dv = BlissWebGPU.device;
      for (let i = 0; i < 20; i++) { Module._bliss_frame(16.7); renderGL(); }   // settle: cube maps, the list
      await dv.queue.onSubmittedWorkDone();
      const run = async () => {
        const t0 = performance.now();
        for (let k = 0; k < N; k++) { Module._bliss_frame(16.7); renderGL(); }
        await dv.queue.onSubmittedWorkDone();
        return (performance.now() - t0) / N;
      };
      window.__gpu.length = 0;
      const runs = [await run(), await run(), await run()];
      await new Promise(r => setTimeout(r, 200));
      return { frame: Math.min(...runs), gpu: window.__gpu.map(g => g.total || 0), shafts: window.__gpu.map(g => g['gpu.shafts'] || 0),
               beams: BlissLighting.stats.beams, shaftPx: BlissLighting.stats.shafts };
    }, [FRAMES, nBeams]);
    return { beams: nBeams, listed: R.beams, frame_ms: +R.frame.toFixed(3), gpu_ms: +med(R.gpu).toFixed(3),
             gpu_shafts_ms: +med(R.shafts).toFixed(3), shaft_px: R.shaftPx };
  }

  const out = { adapter, frames: FRAMES, size: '1920x1080', rows: [] };
  for (const series of ['sun shafts on (as shipped)', 'sun shafts off']) {
    const envShafts = await sunShafts(series.startsWith('sun shafts on'));
    for (const n of [0, 1, 4, 8]) {
      const r = { series, env_shafts: +envShafts.toFixed(2), ...(await measure(n)) };
      out.rows.push(r);
      console.log(JSON.stringify(r));
    }
  }
  out.gpuErrors = await page.evaluate(() => window.__gpuErr.slice(0, 3));
  if (out.gpuErrors.length) console.log('WebGPU errors: ' + out.gpuErrors.join(' | '));
  console.log('[perf_beam] adapter ' + JSON.stringify(adapter));
  if (OUTFILE) fs.writeFileSync(OUTFILE, JSON.stringify(out, null, 2) + '\n');
  await browser.close();
})().catch(e => { console.error(e); process.exit(1); });
