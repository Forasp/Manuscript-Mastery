#!/usr/bin/env node
// NO ONE-TIME HITCHES (2026-11-28, docs/lighting.md ▸ No one-time hitches), on the player page in
// Edge with real WebGPU.
//
//   BLISS_PORT=8312 BLISS_CHROMIUM=<edge> node tests/e2e_hitches.js [--out result.json]
//
// A published level of ROOMS rooms 250 m apart, no portals between them, so every visit is cold.
// Each room is a Region with:
//   - BOOKS books on its own cover material (VARIANTS variants x 3 maps of SIZE px);
//   - PROPS props, each with its own mesh;
//   - four shadowed lamps;
//   - from room 1 on, a smoke emitter (the first particles anywhere).
// The occupant starts in room 0. Then a first visit to each room in turn (the region control
// wakes it, as a door would), and for the seconds after each:
//   1. no frame over 50 ms (the frame interval, vsync on);
//   2. no pipeline or shader module is created after the boot. They were all asked for,
//      asynchronously, at device start, and were ready by the first frame in the game;
//   3. the landed images run through the upload queue: no frame spent more than the budget on
//      them, beyond one job; the room's covers are in place;
//   4. cube shadow redraws stay within the work budget (unless a frame drew only one);
//   5. no WebGPU error, no page error.
// Frame intervals are the machine's as much as the page's: on a machine loaded by other work
// (builds, other browsers) a run can fail on frames that are not this page's. Rerun it alone.
// A control repeats one visit with the upload budget lifted (every landed image in the frame it
// lands), to show what the queue keeps out of a frame.
'use strict';
const fs = require('fs');
const path = require('path');
const { execFileSync } = require('child_process');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

const ROOMS = 6, BOOKS = 40, VARIANTS = 30, SIZE = 512, PROPS = 20, WATCH_MS = 5000, HITCH_MS = 50;
const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const OUT = arg('out', null);
let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };
const propName = (r, k) => `hprop_r${r}_${k}`;

function scene() {
  let serial = 0;
  const ids = {};
  const o = (name, pos, comps, kids) => ({ name, pos, comps, kids: kids || [] });
  const rooms = [];
  for (let r = 0; r < ROOMS; r++) {
    const kids = [];
    kids.push(o(`R${r} floor`, [0, -500, 0], { MeshRenderer: { mesh: 'SM_Book_Octavo', tint_r: 600, tint_g: 600, tint_b: 600,
      vis_scale: 12000, visible: 1000, material: '', cast_shadows: 1000, variant: 0 } }));
    for (let k = 0; k < BOOKS; k++)
      kids.push(o(`R${r} book ${k}`, [-4000 + (k % 20) * 400, 1000 + Math.floor(k / 20) * 400, -3000],
        { MeshRenderer: { mesh: 'SM_Book_Octavo', tint_r: 1000, tint_g: 1000, tint_b: 1000, vis_scale: 1000, visible: 1000,
                          material: `cover_r${r}`, cast_shadows: 1000, variant: (k % VARIANTS) * 1000 } }));
    for (let k = 0; k < PROPS; k++)
      kids.push(o(`R${r} prop ${k}`, [-4000 + (k % 10) * 800, 0, 1000 + Math.floor(k / 10) * 800],
        { MeshRenderer: { mesh: propName(r, k), tint_r: 1000, tint_g: 1000, tint_b: 1000, vis_scale: 1000, visible: 1000,
                          material: '', cast_shadows: 1000, variant: 0 } }));
    for (let k = 0; k < 4; k++)
      kids.push(o(`R${r} lamp ${k}`, [-3000 + k * 2000, 2500, -1000], { PointLight: { on: 1000, intensity: 3000, col_r: 1000, col_g: 850,
        col_b: 620, range: 6000, flicker: 0, flicker_speed: 6000, shadows: 1000, bounce: 0 } }));
    if (r > 0)
      kids.push(o(`R${r} smoke`, [2000, 500, 0], { ParticleEmitter: { on: 1000, rate: 60000, lifetime: 1500, speed: 400, spread: 30000,
        gravity: 0, drag: 0, turbulence: 200, size: 80, size_end: 160, col_r: 800, col_g: 800, col_b: 800, col_end_r: 500, col_end_g: 500,
        col_end_b: 500, alpha: 600, alpha_end: 0, shape: 0, extent: 0, blend: 0, lit: 0, max: 256000, emissive: 0 } }));
    rooms.push(o(`Room ${r}`, [250000 * r, 0, 0], { Region: { half_x: 12000, half_y: 5000, half_z: 12000 } }, kids));
  }
  const top = [
    o('Environment', [0, 0, 0], { Environment: { sky_r: 300, sky_g: 300, sky_b: 340, ambient_r: 800, ambient_g: 800, ambient_b: 800,
      ground_r: 400, ground_g: 400, ground_b: 400, ambient: 500, exposure: 1000 } }),
    o('Sun', [0, 10000, 0], { Light: { on: 1000, intensity: 800, col_r: 1000, col_g: 1000, col_b: 1000, shadows: 1000 } }),
    o('Avatar', [0, 1600, 0], { RegionOccupant: { enabled: 1000 } }),
    ...rooms,
  ];
  const number = n => { ids[n.name] = ++serial; n.kids.forEach(number); };
  top.forEach(number);
  const out = ['<?xml version="1.0" encoding="UTF-8"?>', '<scene format="3" name="Cold Rooms" speed_milli="1000">'];
  const emit = (n, ind) => {
    out.push(`${ind}<o name="${n.name}" pos="${n.pos.join(' ')}" rot="0 0 0 1000" scale="1000">`);
    for (const [cn, f] of Object.entries(n.comps))
      out.push(`${ind}  <c n="${cn}" ${Object.entries(f).map(([k, v]) => `${k}="${v}"`).join(' ')}/>`);
    n.kids.forEach(k => emit(k, ind + '  '));
    out.push(`${ind}</o>`);
  };
  top.forEach(n => emit(n, '  '));
  out.push('</scene>', '');
  return out.join('\n');
}

// before any page script: the frame intervals, and every pipeline or shader module the page makes
const INIT = () => {
  const H = window.__H = { frames: [], made: [], firstInGame: null };
  const wrap = (proto, name) => {
    const f = proto[name]; if (!f) return;
    proto[name] = function (...a) { H.made.push([performance.now(), name]); return f.apply(this, a); };
  };
  if (typeof GPUDevice !== 'undefined')
    for (const n of ['createRenderPipeline', 'createComputePipeline', 'createRenderPipelineAsync', 'createComputePipelineAsync', 'createShaderModule'])
      wrap(GPUDevice.prototype, n);
  let last = 0;
  const raf = now => {
    if (last) H.frames.push([now, now - last]);
    last = now;
    if (H.firstInGame === null && typeof inGame !== 'undefined' && inGame && typeof BOOT_HOLD !== 'undefined' && !BOOT_HOLD)
      H.firstInGame = { t: now, ready: typeof BlissLighting !== 'undefined' && BlissLighting.ready };
    // the cube redraws this frame, and the work the engine handed them
    if (typeof BlissLighting !== 'undefined' && BlissLighting.stats && typeof Module !== 'undefined' && Module._bliss_shadow_work_last) {
      const f = BlissLighting.stats.cubeFaces || 0;
      if (f) (H.cubes = H.cubes || []).push([now, f, Module._bliss_shadow_work_last()]);
    }
    requestAnimationFrame(raf);
  };
  requestAnimationFrame(raf);
};

(async () => {
  sweepScratch();
  const proj = cloneProject('bighall', 'hitches');
  const browsers = [];
  const done = code => { proj.cleanup(); Promise.all(browsers.map(b => b.close().catch(() => {}))).then(() => process.exit(code)); };
  const result = { visits: [] };
  try {
    const A = path.join(proj.dir, 'assets');
    execFileSync(process.env.PYTHON || 'python', [path.join(__dirname, 'fixtures', 'make_streaming_assets.py'), A,
      String(ROOMS), String(VARIANTS), String(SIZE)], { stdio: 'inherit' });
    for (let r = 0; r < ROOMS; r++) for (let k = 0; k < PROPS; k++) {
      fs.copyFileSync(path.join(A, 'SM_Book_Octavo.bmesh'), path.join(A, propName(r, k) + '.bmesh'));
      fs.writeFileSync(path.join(A, propName(r, k) + '.bmat'), JSON.stringify({ bmat: 1,
        base_color: [0.3 + 0.05 * (k % 10), 0.4, 0.3 + 0.05 * r], roughness: 0.7, metallic: 0 }) + '\n');
    }
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'rooms.bscene'), scene());
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['rooms.bscene']; pj.default_scene = 'rooms.bscene';
    pj.lighting_model = 'advanced';
    pj.lighting = { ...(pj.lighting || {}), shadow_lights: 8, cube_size: 512, shadow_updates: 4 };
    fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');

    const browser = await chromium.launch({ executablePath: require('./chromium_path.js'),
      args: ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'] });
    browsers.push(browser);
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 }, deviceScaleFactor: 1 });
    await login(ctx.request);
    const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: proj.name }, timeout: 300000 });
    if (!pub.ok()) { bad('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300)); return done(1); }
    ok(`published ${ROOMS} cold rooms: ${BOOKS} books on ${VARIANTS} x 3 cover layers of ${SIZE} px, ${PROPS} props, 4 shadowed lamps each`);

    await ctx.addInitScript(INIT);
    const page = await ctx.newPage();
    const errors = [];
    page.on('pageerror', e => errors.push('pageerror: ' + e.message));
    page.on('console', m => { if (m.type() === 'error' && !/Failed to load resource/.test(m.text())) errors.push('console: ' + m.text().slice(0, 200)); });
    await page.goto(BASE + '/game.html?gfxbench=0');
    await page.waitForFunction(() => window.__H.firstInGame && Module._bliss_current_tick() > 2, null, { timeout: 120000, polling: 100 });
    if (await page.evaluate(() => GL.backend) !== 'webgpu') { console.log('[hitches] no WebGPU here; SKIP'); return done(0); }
    await page.evaluate(() => {
      window.__gpuErr = [];
      BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 200)));
      Module._bliss_graphics_preset(2);                 // High, no cap, no dynamic resolution: the frames as they come
    });
    // the boot settles: room 0's covers, its meshes, its first shadows
    const inPlace = r => page.evaluate(([r, V]) => { const m = BlissWebGPU.material('cover_r' + r);
      return !!(m && m.layers && m.layers.base === V && m.layers.normal === V && m.layers.orm === V); }, [r, VARIANTS]);
    await page.waitForFunction(V => { const m = BlissWebGPU.material('cover_r0'); return !!(m && m.layers && m.layers.orm === V) &&
      BlissWebGPU.uploads.queued === 0; }, VARIANTS, { timeout: 60000, polling: 100 }).catch(() => {});
    await page.waitForTimeout(1500);
    const boot = await page.evaluate(() => ({ first: __H.firstInGame, pipelines: BlissLighting.pipelines,
      made: __H.made.length, lastMade: __H.made.length ? __H.made[__H.made.length - 1][0] : 0 }));
    result.boot = boot;
    if (!boot.first.ready) bad(`the advanced pipelines were not ready by the first frame in the game (${JSON.stringify(boot.pipelines)})`);
    else ok(`all ${boot.pipelines.asked} advanced pipelines (the particles' and decals' among them) were compiled asynchronously ` +
            `at device start, in ${boot.pipelines.ms} ms, and ready by the first frame in the game`);
    if (!(await inPlace(0))) bad('room 0\'s covers are not in place after the boot');

    const ids = await page.evaluate(() => { const m = {};
      for (let e = 0; e < Module._bliss_high_index(); e++) if (Module._bliss_object_alive(e)) m[UTF8ToString(Module._bliss_object_name(e))] = e;
      return m; });
    const R = [...Array(ROOMS).keys()].map(r => ids['Room ' + r]);
    const visit = async (from, to, label) => {
      const done0 = await page.evaluate(() => { BlissWebGPU.resetUploadStats(); return BlissWebGPU.uploads.done; });
      const t0 = await page.evaluate(([a, b, x]) => {
        Module._bliss_region_set_control(b, 1000); Module._bliss_region_set_control(a, 2000);
        Module._bliss_camera_follow(-1); Module._bliss_camera_look_at(x, 1.4, 0, 0, 0.15, 8);
        return performance.now(); }, [R[from], R[to], 250 * to]);
      await page.waitForTimeout(WATCH_MS);
      const v = await page.evaluate(t0 => {
        const H = window.__H;
        const fr = H.frames.filter(f => f[0] > t0);
        const iv = fr.map(f => f[1]).sort((a, b) => a - b);
        const cubes = (H.cubes || []).filter(c => c[0] > t0);
        return { frames: fr.length, max: +iv[iv.length - 1].toFixed(1), p50: +iv[iv.length >> 1].toFixed(1),
                 over50: fr.filter(f => f[1] > 50).map(f => +f[1].toFixed(0)),
                 made: H.made.filter(m => m[0] > t0).map(m => m[1]),
                 uploads: BlissWebGPU.uploads,
                 cubeFrames: cubes.length, cubeFacesMax: Math.max(0, ...cubes.map(c => c[1])),
                 overWork: cubes.filter(c => c[1] > 6 && c[2] > Module._bliss_shadow_work()).length,
                 particles: (BlissLighting.stats || {}).particles || 0 };
      }, t0);
      v.covers = await inPlace(to);
      v.uploadsDone = v.uploads.done - done0;
      v.room = to; v.label = label;
      result.visits.push(v);
      return v;
    };
    let from = 0;
    for (let r = 1; r < ROOMS - 1; r++) {
      const v = await visit(from, r, 'first visit');
      from = r;
      const what = `room ${r}'s first visit: ${v.frames} frames, the longest ${v.max} ms (median ${v.p50}); ` +
        `${v.uploadsDone} uploads, at most ${v.uploads.maxFrameJobs} (${v.uploads.maxFrameMs.toFixed(1)} ms) in a frame; ` +
        `cube redraws in ${v.cubeFrames} frames, at most ${v.cubeFacesMax / 6} maps`;
      if (v.over50.length) bad(what + ` — ${v.over50.length} frames over ${HITCH_MS} ms: ${v.over50.join(', ')}`);
      else ok(what);
      if (v.made.length) bad(`room ${r}: ${v.made.length} pipelines or shader modules were created on the visit: ${[...new Set(v.made)].join(', ')}`);
      if (!v.covers) bad(`room ${r}'s covers were not in place within ${WATCH_MS} ms`);
      if (v.uploads.maxFrameMs > v.uploads.frameMs + 15) bad(`room ${r}: a frame spent ${v.uploads.maxFrameMs.toFixed(1)} ms on uploads (budget ${v.uploads.frameMs})`);
      if (v.overWork) bad(`room ${r}: ${v.overWork} frames redrew more than one cube over the work budget`);
      if (r === 1 && !(v.particles > 0)) bad('room 1\'s smoke did not draw (the first particles)');
    }
    const noneMade = result.visits.every(v => !v.made.length);
    if (noneMade) ok('no pipeline or shader module was created after the boot, on any visit (the first particles included)');

    // ---- the control: the last room's first visit with the upload budget lifted ----
    await page.evaluate(() => BlissWebGPU.setUploadBudget(1e9));
    const c = await visit(from, ROOMS - 1, 'control');
    await page.evaluate(() => BlissWebGPU.setUploadBudget(3));
    console.log(`[hitches] control (room ${ROOMS - 1}, no upload budget): longest frame ${c.max} ms, ` +
                `${c.uploadsDone} uploads, at most ${c.uploads.maxFrameJobs} (${c.uploads.maxFrameMs.toFixed(1)} ms) in one frame`);
    result.control = c;

    const gpuErr = await page.evaluate(() => window.__gpuErr);
    if (gpuErr.length) bad('WebGPU errors: ' + gpuErr.slice(0, 3).join(' | '));
    else ok('no WebGPU validation error');
    if (errors.length) bad('page errors: ' + errors.slice(0, 3).join(' | '));
  } catch (e) {
    bad(e.stack || String(e));
  }
  if (OUT) fs.writeFileSync(OUT, JSON.stringify(result, null, 1));
  console.log(failures ? `e2e_hitches: ${failures} FAILED` : 'e2e_hitches: all passed');
  done(failures ? 1 : 0);
})();
