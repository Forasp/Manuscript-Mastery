#!/usr/bin/env node
// BIG ROOMS (2026-11-26, docs/lighting.md ▸ Big rooms) — the perf scene, measured.
//
//   BLISS_PORT=8312 BLISS_CHROMIUM=<edge> node tests/e2e_bigroom.js [--out results.json] [--frames 120]
//
// Opens tests/fixtures/projects/bighall (a 190 m² two-floor hall: 3,000 books in 16 cover
// variants on 18 bookcases, 60 lights, the evening sun through five windows with light shafts)
// in the editor on the advanced model, and from four viewpoints records what a frame costs and
// what it drew, with per-instance culling and levels of detail ON and then OFF (everything in
// every pass, level 0 — the renderer before this branch) on the same frames.
//
// It proves, not just measures:
//   1. the project's big-room settings reach the engine (24 shadow slots, 4 updates a frame);
//   2. the importer's levels of detail are loaded but not listed as assets;
//   3. culling: looking at the windows draws a fraction of the books; LOD: most books far
//      from the eye draw level 1; the shadow passes draw far fewer instances than before;
//   4. the sun's cascades fit the room (fewer cascade passes, the room's radius reported);
//   5. a still hall redraws no cube shadow once every slot has had its turn, and never more
//      than `shadow_updates` cubes in one frame while settling;
//   6. no froxel hits the light cap.
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');
const { BASE, shotPath } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { projectOpened } = require('./lib/open_project.js');

const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const FRAMES = +arg('frames', 90);
const OUTFILE = arg('out', null);
const SHOTS = arg('shots', null);              // a directory for full-size frames, or none

sweepScratch();
const scratch = cloneProject('bighall', 'bigroom');
const PROJECT = scratch.name;
process.on('exit', () => scratch.cleanup());

const GPU_ARGS = ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11',
                  '--disable-gpu-vsync', '--disable-frame-rate-limit',
                  // WebGPU timestamp queries read back as zero in Edge without these three
                  '--enable-dawn-features=allow_unsafe_apis', '--enable-webgpu-developer-features',
                  '--disable-dawn-features=timestamp_quantization'];
let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };
const die = m => { console.error('FAIL: ' + m); process.exit(1); };

// eye and target in metres -> the orbit camera's target, yaw, pitch, distance
const VIEWS = {
  hall:    { eye: [-8.6, 1.7, 4.2], at: [2, 2.6, -3.2], what: 'the length of the hall from the west door' },
  gallery: { eye: [-7.2, 5.2, -3.4], at: [6, 4.7, -3.9], what: 'along the gallery, shelves to the left' },
  windows: { eye: [0, 1.7, -1.5], at: [0, 4.5, 5], what: 'at the windows: the shelves behind' },
  overview:{ eye: [8.9, 7.0, 4.6], at: [-3, 1.8, -3], what: 'the whole hall from the high south-east corner' },
};
function orbit(eye, at) {
  const d = [at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]];
  const dist = Math.hypot(...d), f = d.map(x => x / dist);
  return { target: at, yaw: Math.atan2(f[0], f[2]), pitch: Math.asin(-f[1]), dist };
}

async function openProject(page, name, sceneTitle) {
  await page.goto(BASE + '/editor.html');
  await page.waitForSelector(`[data-open="${name}"]`, { timeout: 30000 });
  await page.click(`[data-open="${name}"]`);
  await projectOpened(page, sceneTitle);
  await page.waitForFunction(n => PROJ.name === n, name, { timeout: 30000 });
}

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js'), args: GPU_ARGS });
  const ctx = await browser.newContext({ viewport: { width: 1920, height: 1080 }, deviceScaleFactor: 1 });
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  page.on('console', m => { if (m.type() === 'error' && !/Failed to load resource/.test(m.text())) errors.push('console: ' + m.text()); });
  await login(ctx.request);
  await openProject(page, PROJECT, 'Hall');
  await page.waitForFunction(() => GL.backend === 'webgpu' || GL.backend === 'webgl2', null, { timeout: 30000 });
  if (await page.evaluate(() => GL.backend) !== 'webgpu') {
    console.log('[bigroom] no WebGPU here — the advanced model does not run; SKIP');
    await browser.close(); process.exit(0);
  }
  // everything loaded: the cover array, every mesh and its levels
  await page.waitForFunction(() => { const m = BlissWebGPU.material('hall_covers');
    return m && m.layers && m.layers.base === 16 && meshIds.SM_Book_Octavo_LOD1 !== undefined && meshIds.SM_Bookcase_LOD1 !== undefined; },
    null, { timeout: 60000 }).catch(() => {});
  const S0 = await page.evaluate(() => ({
    model: BlissLighting.model, budget: Module._bliss_shadow_budget(), updates: Module._bliss_shadow_updates(),
    near: Module._bliss_camera_clip(0), instances: Module._bliss_rendered_instances(),
    lods: Object.keys(meshIds).filter(n => /_LOD\d+$/.test(n)).sort(),
    listed: assetItems.filter(a => a.type === 'model3d' && /_LOD\d+$/.test(a.name)).map(a => a.name),
    layers: BlissWebGPU.material('hall_covers') && BlissWebGPU.material('hall_covers').layers,
    adapter: GL.adapterInfo || null }));
  console.log(`[bigroom] ${JSON.stringify(S0)}`);
  if (S0.model !== 'advanced') die('the hall did not open on the advanced model');
  if (S0.budget !== 24 || S0.updates !== 4) bad(`shadow budget ${S0.budget} / updates ${S0.updates}, project.json says 24 / 4`);
  else ok('lighting.shadow_lights 24 and shadow_updates 4 reached the engine');
  if (S0.lods.length < 4 || S0.listed.length) bad(`LOD meshes ${S0.lods}, listed as assets: ${S0.listed}`);
  else ok(`${S0.lods.length} level-of-detail meshes loaded (${S0.lods.join(', ')}), none listed as an asset`);
  if (!(S0.instances >= 3000)) bad(`${S0.instances} mesh instances, want 3,000 books and the kit`);

  // a play view: no gizmos, no selection, the authoring camera
  await page.evaluate(() => { document.body.classList.add('gamemode'); Module._bliss_select_clear(); pollSelection(true);
    Module._bliss_set_authoring(0); resize(); });
  // the JS cost of the advanced frame: the C++ light list (frameInputs) and the render (culling + encode)
  await page.evaluate(() => {
    window.__cpu = []; window.__fi = []; window.__gpu = []; window.__gpuErr = [];
    // a WebGPU validation error drops the whole frame silently (and makes it look cheap)
    BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 160)));
    BlissWebGPU.setGpuTiming((tag, t) => { let s = 0; for (const k in t) s += t[k]; window.__gpu.push({ total: s, ...t }); });
    const fi = BlissLighting.frameInputs;
    BlissLighting.frameInputs = function (...a) { const t = performance.now(); const r = fi.apply(this, a); window.__fi.push(performance.now() - t); return r; };
    const rr = BlissWebGPU.render;
    BlissWebGPU.render = function (...a) { BlissWebGPU.beginGpuFrame(1); const t = performance.now(); const r = rr.apply(this, a); window.__cpu.push(performance.now() - t);
      window.__faces = (window.__faces || 0) + (BlissLighting.stats.cubeFaces || 0); window.__sunp = (window.__sunp || 0) + (BlissLighting.stats.sunPasses || 0); return r; };
  });
  const frames = n => page.evaluate(k => new Promise(r => {
    const ts = []; const f = t => { ts.push(t); if (ts.length > k) r(ts); else requestAnimationFrame(f); }; requestAnimationFrame(f); }), n);
  const med = a => { const s = [...a].sort((x, y) => x - y); return s.length ? s[Math.floor(s.length / 2)] : 0; };
  const p95 = a => { const s = [...a].sort((x, y) => x - y); return s.length ? s[Math.floor(s.length * 0.95)] : 0; };

  // mode 'before': every instance in every pass at level 0, no room fit (the renderer before
  // this branch); 'after': as shipped. cfg: lighting settings over the project's.
  async function measure(view, mode, cfg = {}) {
    const o = orbit(VIEWS[view].eye, VIEWS[view].at);
    await page.evaluate(([o, mode, cfg]) => {
      BlissLighting.setDebug(mode === 'before' ? { noCull: true, noLod: true } : (cfg.debug || null));
      BlissLighting.setModel('advanced', Module, { shadow_lights: 24, cube_size: 256, cascade_size: 2048, shaft_steps: 24,
                                                  shadow_updates: 4, region_fit: mode !== 'before', ...cfg });
      Module._bliss_set_camera_clip(0.05, 300);
      Module._bliss_camera_look_at(o.target[0], o.target[1], o.target[2], o.yaw, o.pitch, o.dist);
      BlissLighting.invalidate();
    }, [o, mode, cfg]);
    // FRAME COST = frames rendered back to back, then the GPU drained: CPU and GPU overlap as
    // in a game, so this is what a frame costs whichever side is slower. (WebGPU timestamp
    // queries read back zero in this Edge, so there is no per-pass GPU split here.)
    const R = await page.evaluate(async N => {
      const d = BlissWebGPU.device;
      const settle = [];
      // settle: every one of the 24 slots gets its turn (4 a frame), the shadow maps are drawn
      for (let i = 0; i < 14; i++) { Module._bliss_frame(16.7); renderGL(); settle.push(BlissLighting.stats.cubeFaces); }
      await d.queue.onSubmittedWorkDone();
      const sim = [], rgl = [];
      const run = async () => {
        const t0 = performance.now();
        for (let f = 0; f < N; f++) {
          const a = performance.now(); Module._bliss_frame(16.7);
          const b = performance.now(); renderGL(); sim.push(b - a); rgl.push(performance.now() - b);
        }
        await d.queue.onSubmittedWorkDone();
        return (performance.now() - t0) / N;
      };
      window.__cpu.length = 0; window.__fi.length = 0; window.__faces = 0; window.__sunp = 0; window.__gpu.length = 0;
      const runs = [await run(), await run(), await run()];
      const st = BlissLighting.stats, cl = await BlissLighting.probeClusters();
      await new Promise(r => setTimeout(r, 200));                 // the last GPU timings map back
      const G = k => window.__gpu.map(g => g[k] || 0);
      return { frame: Math.min(...runs), settle, sim, rgl, gpu: G('total'), gsun: G('gpu.shadow_sun'), gcube: G('gpu.shadow_cube'),
               gscene: G('gpu.scene'), gclus: G('gpu.cluster'), facesDuring: window.__faces, sunPassesDuring: window.__sunp,
               cpu: window.__cpu.slice(), fi: window.__fi.slice(),
               st: { instances: st.instances, visible: st.visible, viewTris: st.viewTris, shadowInstances: st.shadowInstances,
                     cascades: st.cascades, room: st.room, clusterFar: st.clusterFar, cubeFaces: st.cubeFaces,
                     cubeSkipped: st.cubeSkipped, lights: st.lights, cubes: st.cubes, draws: st.draws,
                     lod: st.lodInstances, cullMs: st.cullMs, compacted: st.compacted, sunPasses: st.sunPasses },
               clusters: cl };
    }, FRAMES);
    const r = {
      view, mode, frame_ms: +R.frame.toFixed(3), fps: +(1000 / R.frame).toFixed(0),
      gpu_ms: +med(R.gpu).toFixed(3), gpu_sun_ms: +med(R.gsun).toFixed(3), gpu_cube_ms: +med(R.gcube).toFixed(3),
      gpu_scene_ms: +med(R.gscene).toFixed(3), gpu_cluster_ms: +med(R.gclus).toFixed(3),
      cpu_sim_ms: +med(R.sim).toFixed(3), cpu_rendergl_ms: +med(R.rgl).toFixed(3),
      js_render_ms: +med(R.cpu).toFixed(3), js_render_p95_ms: +p95(R.cpu).toFixed(3), js_lightlist_ms: +med(R.fi).toFixed(3),
      settle_cube_faces: R.settle, cube_faces_measured: R.facesDuring, sun_passes_measured: R.sunPassesDuring, ...R.st, clusters: R.clusters };
    return r;
  }

  const results = [];
  const VIEWLIST = arg('views', null) !== null ? arg('views').split(',').filter(Boolean) : Object.keys(VIEWS);
  for (const view of VIEWLIST) {
    for (const mode of ['before', 'after']) {
      const r = await measure(view, mode);
      results.push(r);
      console.log(`[bigroom] ${view.padEnd(8)} ${mode.padEnd(6)} frame ${r.frame_ms} ms (${r.fps} fps) | GPU ${r.gpu_ms} (scene ${r.gpu_scene_ms} sun ${r.gpu_sun_ms}) | ` +
        `CPU sim ${r.cpu_sim_ms} renderGL ${r.cpu_rendergl_ms} of which advanced ${r.js_render_ms} (cull ${r.cullMs && r.cullMs.toFixed(3)}) + light list ${r.js_lightlist_ms} ms | ` +
        `drew ${r.visible}/${r.instances} inst, ${r.viewTris} tris, lod ${JSON.stringify(r.lod)}, shadow inst ${r.shadowInstances}, ` +
        `cascades ${r.cascades} room ${r.room} m, froxel max ${r.clusters && r.clusters.max}, lights ${r.lights}, cubes ${r.cubes}, faces ${JSON.stringify(r.settle_cube_faces)}`);
    }
    if (SHOTS) {
      await frames(3);
      fs.mkdirSync(SHOTS, { recursive: true });
      await page.locator('#viewwrap').screenshot({ path: path.join(SHOTS, `bighall-${view}.png`) });
    }
  }
  // ---- where a frame goes (--breakdown): the hall view, one setting changed at a time ----
  const breakdown = [];
  if (process.argv.includes('--breakdown')) {
    const line = (tag, r) => console.log(`[bigroom] breakdown ${tag.padEnd(26)} frame ${r.frame_ms} ms | GPU ${r.gpu_ms} (scene ${r.gpu_scene_ms}) | CPU sim ${r.cpu_sim_ms} renderGL ${r.cpu_rendergl_ms} adv ${r.js_render_ms} | ` +
      `lights ${r.lights}, cubes ${r.cubes}, froxel max ${r.clusters && r.clusters.max} mean ${r.clusters && r.clusters.mean.toFixed(1)}`);
    const ALT = process.argv.includes('--alternate') ? [['culling off', { debug: { noCull: true } }], ['as shipped', {}],
      ['culling off', { debug: { noCull: true } }], ['as shipped', {}], ['pixel cull off', { cull_pixels: 0 }], ['as shipped', {}]] : null;
    for (const [tag, cfg] of ALT || [['as shipped', {}], ['region fit off', { region_fit: false }], ['LOD off', { debug: { noLod: true } }],
                              ['culling off', { debug: { noCull: true } }], ['no light shafts', { shaft_steps: 0 }], ['shafts 12 steps', { shaft_steps: 12 }],
                              ['8 shadowed lights', { shadow_lights: 8 }], ['no shadowed lights', { shadow_lights: 0 }],
                              ['cube shadows 512', { cube_size: 512 }]]) {
      const r = await measure(arg('bview', 'hall'), 'after', cfg); r.tag = tag; breakdown.push(r); line(tag, r);
    }
    // 100 LIGHTS: forty more candles, every one asking for a shadow — on the low south shelves
    // and the gallery's ends
    await page.evaluate(() => {
      const ops = [];
      for (let i = 0; i < 20; i++) ops.push({ op: 'object.create', name: 'Extra Candle ' + i, pos: [-9 + 0.95 * i, 1.0, 4.5],
        components: { PointLight: { intensity: 1.4, col_r: 1, col_g: 0.68, col_b: 0.4, range: 4.5, flicker: 0.15, flicker_speed: 6, shadows: 1, bounce: 0.25 } } });
      for (let i = 0; i < 20; i++) ops.push({ op: 'object.create', name: 'Extra Gallery Candle ' + i,
        pos: [i < 10 ? -8.5 : 8.5, 4.6, -2 + 0.65 * (i % 10)],
        components: { PointLight: { intensity: 1.4, col_r: 1, col_g: 0.68, col_b: 0.4, range: 4.5, flicker: 0.15, flicker_speed: 6, shadows: 1, bounce: 0.25 } } });
      editOpsOrThrow('forty more candles', ops, 'all');
    });
    for (const view of ['hall', 'overview']) {
      const r = await measure(view, 'after'); r.tag = '100 lights ' + view; breakdown.push(r); line(r.tag, r);
    }
    const r = await measure('hall', 'after', { shadow_lights: 32 }); r.tag = '100 lights, 32 shadowed'; breakdown.push(r); line(r.tag, r);
  }
  if (VIEWLIST.length === Object.keys(VIEWS).length) {
    const by = (v, m) => results.find(r => r.view === v && r.mode === m);
    // ---- the claims ----
    const w = by('windows', 'after');
    if (!(w.visible < 0.3 * w.instances)) bad(`looking at the windows drew ${w.visible} of ${w.instances} instances`);
    else ok(`culling: looking at the windows draws ${w.visible} of ${w.instances} instances`);
    const h = by('hall', 'after'), hb = by('hall', 'before');
    if (!(h.lod && h.lod[1] > h.lod[0])) bad(`LOD: levels drawn ${JSON.stringify(h.lod)} from the hall view`);
    else ok(`LOD: from the door ${h.lod[1]} instances draw level 1, ${h.lod[0]} level 0`);
    if (!(h.viewTris < hb.viewTris * 0.6)) bad(`LOD and culling: ${h.viewTris} triangles vs ${hb.viewTris} before`);
    else ok(`the view draws ${h.viewTris} triangles where it drew ${hb.viewTris}`);
    if (!(h.shadowInstances < hb.shadowInstances * 0.6)) bad(`shadow passes drew ${h.shadowInstances} instances vs ${hb.shadowInstances} before`);
    else ok(`the shadow passes draw ${h.shadowInstances} instances where they drew ${hb.shadowInstances}`);
    if (!(h.cascades < 3 && h.room > 8 && h.room < 16)) bad(`cascades ${h.cascades}, room radius ${h.room}`);
    else ok(`the sun's cascades fit the room: ${h.cascades} drawn, room radius ${h.room} m`);
    for (const r of results.filter(x => x.mode === 'after')) {
      const tail = r.settle_cube_faces.slice(-3);
      if (tail.some(f => f !== 0)) bad(`${r.view}: a still hall still redraws cube faces ${JSON.stringify(r.settle_cube_faces)}`);
      if (r.settle_cube_faces.some(f => f > 24)) bad(`${r.view}: more than 4 cubes (24 faces) redrawn in a frame ${JSON.stringify(r.settle_cube_faces)}`);
      if (r.clusters && r.clusters.full) bad(`${r.view}: ${r.clusters.full} froxels hit the ${r.clusters.cap}-light cap`);
    }
    ok('a still hall settles to no cube redraws, never more than 4 cubes a frame; no froxel at the cap');
  }
  const gpuErr = await page.evaluate(() => window.__gpuErr);
  if (gpuErr.length) bad(`${gpuErr.length} WebGPU validation error(s), frames dropped: ${gpuErr.slice(0, 3).join(' | ')}`);
  else ok('no WebGPU validation errors in any measured frame');
  if (OUTFILE) fs.writeFileSync(OUTFILE, JSON.stringify({ when: new Date().toISOString(), setup: S0, results, breakdown }, null, 2));
  if (errors.length) bad('page errors: ' + errors.slice(0, 5).join(' | '));
  await browser.close();
  if (failures) { console.error(`e2e_bigroom: ${failures} failure(s)`); process.exit(1); }
  console.log('e2e_bigroom: all checks passed');
})().catch(e => { console.error(e); process.exit(1); });
