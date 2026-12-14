#!/usr/bin/env node
// SPELL AND MAGIC EFFECTS (2026-11-28, docs/atmosphere.md ▸ Spell and magic effects) under a real
// browser, real WebGPU.
//
//   BLISS_PORT=8312 BLISS_CHROMIUM=<edge> node tests/e2e_spellfx.js [--shots dir]
//
// A dim room: a pale back wall lit by one lamp, a glowing ember emitter in the middle, a heat
// shimmer over a crate. Then, measured on the picture:
//   1. a FLASH (world_light_flash) swells: the wall by it brightens, then dies away by itself;
//   2. the lamp GUTTERS (world_light_gutter): the wall it lights dips, then steadies at full;
//   3. a DIRECTED BURST (world_particles_burst_toward): thrown to the right, the sparks are on the
//      right of the emitter; thrown to the left (the negative control), on the left;
//   4. HEAT SHIMMER: on, the crate behind it wavers (the picture inside its circle moves); off,
//      nothing changes; outside its circle, nothing changes either;
//   5. no WebGPU validation error; and published, in /game.html, the shimmer through the compiled
//      scene.
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');
const { projectOpened } = require('./lib/open_project.js');

const GPU_ARGS = ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'];
const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const SHOTS = arg('shots', null);
let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };

// entity fields: 1-based document order
const SCENE = `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="Spell FX" speed_milli="1000">
  <o name="Environment" pos="0 0 0" rot="-423 0 0 906" scale="1000">
    <c n="Environment" sky_r="5" sky_g="5" sky_b="8" sky_texture="" sky_tint_r="1000" sky_tint_g="1000" sky_tint_b="1000" ambient_r="300" ambient_g="300" ambient_b="300" ground_r="300" ground_g="300" ground_b="300" ambient="120" fog_r="0" fog_g="0" fog_b="0" fog_density="0" fog_start="0" exposure="1000" shafts="0"/>
    <c n="Light" on="1000" intensity="0" col_r="1000" col_g="1000" col_b="1000" shadows="0" shadow_distance="30000"/>
  </o>
  <o name="Wall" pos="0 1500 -5000" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="crate" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="3000" visible="1000" material="pale" cast_shadows="0" variant="0"/>
  </o>
  <o name="Lamp" pos="2200 1500 -1700" rot="0 0 0 1000" scale="1000">
    <c n="PointLight" on="1000" intensity="6000" col_r="1000" col_g="850" col_b="620" range="6000" flicker="0" flicker_speed="6000" shadows="0" bounce="0"/>
  </o>
  <o name="Embers" pos="0 1500 -1500" rot="0 0 0 1000" scale="1000">
    <c n="ParticleEmitter" on="0" rate="0" lifetime="1200" speed="1800" spread="8000" gravity="0" drag="0" turbulence="0" size="90" size_end="60" col_r="1000" col_g="600" col_b="200" col_end_r="1000" col_end_g="400" col_end_b="100" alpha="1000" alpha_end="1000" shape="0" extent="0" blend="1000" lit="0" max="256000" emissive="4000"/>
  </o>
  <o name="Hot book" pos="-2200 900 -1800" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="lit_crate" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="500" visible="1000" material="" cast_shadows="0" variant="0"/>
    <c n="HeatShimmer" on="0" radius="900" rise="0" strength="3000" speed="1000"/>
  </o>
</scene>
`;

// the canvas, read in the frame callback that drew it: mean luminance of named boxes (pixels)
const READ = `(({ canvasId, boxes }) => new Promise(res => requestAnimationFrame(() => {
  const src = document.getElementById(canvasId), c = document.createElement('canvas'); c.width = src.width; c.height = src.height;
  const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(src, 0, 0);
  const out = {};
  for (const [k, [x0, y0, x1, y1]] of Object.entries(boxes)) {
    const d = g.getImageData(x0, y0, x1 - x0, y1 - y0).data; let s = 0;
    for (let i = 0; i < d.length; i += 4) s += 0.2126 * d[i] + 0.7152 * d[i + 1] + 0.0722 * d[i + 2];
    out[k] = s / (d.length / 4);
  }
  // the raw pixels of the shimmer box, to compare two frames
  if (boxes.shim) { const [x0, y0, x1, y1] = boxes.shim; out.shimPx = Array.from(g.getImageData(x0, y0, x1 - x0, y1 - y0).data.filter((_, i) => i % 4 === 1)); }
  if (boxes.calm) { const [x0, y0, x1, y1] = boxes.calm; out.calmPx = Array.from(g.getImageData(x0, y0, x1 - x0, y1 - y0).data.filter((_, i) => i % 4 === 1)); }
  res(out);
})))`;
const readIn = (pg, o) => pg.evaluate(([src, o]) => (new Function('return ' + src))()(o), [READ, o]);
const mad = (a, b) => { let s = 0; for (let i = 0; i < a.length; i++) s += Math.abs(a[i] - b[i]); return s / a.length; };

async function boxesFor(pg) {
  // project the world points the checks watch to canvas pixels
  return pg.evaluate(async () => {
    // the camera again (a scene finishing its load may have reset it), and a few frames under it
    Module._bliss_camera_look_at(0, 1.4, -2, Math.PI, 0.02, 5.5);
    await new Promise(r => setTimeout(r, 400));
    refreshCamera();
    const src = document.getElementById(window.__canvasId);
    const px = p => { const cx = VP[0] * p[0] + VP[4] * p[1] + VP[8] * p[2] + VP[12], cy = VP[1] * p[0] + VP[5] * p[1] + VP[9] * p[2] + VP[13];
      const w = VP[3] * p[0] + VP[7] * p[1] + VP[11] * p[2] + VP[15]; return [(cx / w * 0.5 + 0.5) * src.width, (0.5 - cy / w * 0.5) * src.height]; };
    const box = (p, hw, hh) => { const c = px(p); return [Math.round(c[0] - hw), Math.round(c[1] - hh), Math.round(c[0] + hw), Math.round(c[1] + hh)]; };
    return { flashWall: box([-1.2, 2.4, -3.45], 40, 30), lampWall: box([1.6, 1.5, -3.45], 40, 30),
             right: box([1.1, 1.5, -1.5], 60, 40), left: box([-1.1, 1.5, -1.5], 60, 40),
             shim: box([-2.2, 0.9, -1.8], 40, 40), calm: box([0.0, 0.6, -3.45], 40, 30) };
  });
}

async function checks(label, pg, full) {
  const B = await boxesFor(pg);
  // the emitter must be near the middle of the picture, or the camera is not where the checks think
  const mid = (B.right[0] + B.left[2]) / 2, w = await pg.evaluate(() => document.getElementById(window.__canvasId).width);
  if (Math.abs(mid - w / 2) > w * 0.1) { bad(`${label}: the camera is not on the scene (the emitter at x ${mid.toFixed(0)} of ${w})`); return; }
  const R = o => readIn(pg, { canvasId: pg.__canvasId, boxes: B });
  // settled first: maps streamed in, two pictures in a row alike
  for (let i = 0; i < 40; i++) { const a = await R(); await pg.waitForTimeout(150); const b = await R(); if (mad(a.calmPx, b.calmPx) < 0.2 && mad(a.shimPx, b.shimPx) < 0.2) break; }
  // 4. HEAT SHIMMER first (no wall clock): off, off again; on, on again
  await pg.evaluate(() => { const T = Module.ccall('bliss_comp_find', 'number', ['string'], ['HeatShimmer']);
    Module._bliss_comp_set(T, Module._bliss_comp_instance_entity(T, 0), 0, 0); });
  await pg.waitForTimeout(250);
  const off1 = await R(); await pg.waitForTimeout(120); const off2 = await R();
  await pg.evaluate(() => { const T = Module.ccall('bliss_comp_find', 'number', ['string'], ['HeatShimmer']);
    Module._bliss_comp_set(T, Module._bliss_comp_instance_entity(T, 0), 0, 1000); });
  await pg.waitForTimeout(250);
  const on1 = await R(); await pg.waitForTimeout(120); const on2 = await R();
  const still = mad(off1.shimPx, off2.shimPx), moved = Math.max(mad(on1.shimPx, off2.shimPx), mad(on2.shimPx, on1.shimPx));
  const calm = mad(on1.calmPx, off1.calmPx);
  if (!(still < 0.5 && moved > 3 && calm < 0.5)) bad(`${label}: heat shimmer: off ${still.toFixed(2)}, on ${moved.toFixed(2)} in its circle, ${calm.toFixed(2)} outside — want still, wavering, still`);
  else ok(`${label}: heat shimmer wavers the crate in its circle (${moved.toFixed(1)} grey levels a pixel) and nothing outside it (${calm.toFixed(2)}); off it is still (${still.toFixed(2)})`);
  if (!full) return;
  // 1. a FLASH by the wall's upper left: up, then gone
  const base = await R();
  await pg.evaluate(() => Module._bliss_light_flash(-1, -1.2, 2.4, -2.6, 0.75, 0.85, 1.0, 5, 4, 120, 900));
  await pg.waitForTimeout(170);
  const peak = await R();
  await pg.waitForTimeout(1400);
  const after = await R();
  if (!(peak.flashWall > base.flashWall + 15 && Math.abs(after.flashWall - base.flashWall) < 2))
    bad(`${label}: a flash: the wall by it reads ${base.flashWall.toFixed(1)}, ${peak.flashWall.toFixed(1)} at its height, ${after.flashWall.toFixed(1)} after`);
  else ok(`${label}: a flash swells (the wall by it ${base.flashWall.toFixed(0)} → ${peak.flashWall.toFixed(0)}) and dies by itself (${after.flashWall.toFixed(0)})`);
  // 2. the lamp GUTTERS: down, then steady
  const lb = await R();
  await pg.evaluate(() => { const T = Module.ccall('bliss_comp_find', 'number', ['string'], ['PointLight']);
    Module._bliss_light_gutter(Module._bliss_comp_instance_entity(T, 0), 0.9, 1600); });
  await pg.waitForTimeout(260);
  const ld = await R();
  await pg.waitForTimeout(1700);
  const la = await R();
  if (!(ld.lampWall < 0.75 * lb.lampWall && Math.abs(la.lampWall - lb.lampWall) < 0.03 * lb.lampWall + 1))
    bad(`${label}: a guttered lamp: its wall ${lb.lampWall.toFixed(1)}, ${ld.lampWall.toFixed(1)} while guttering, ${la.lampWall.toFixed(1)} after`);
  else ok(`${label}: the lamp gutters (its wall ${lb.lampWall.toFixed(0)} → ${ld.lampWall.toFixed(0)}) and steadies (${la.lampWall.toFixed(0)})`);
  // 3. DIRECTED BURSTS: right, then left (the control)
  const side = async dx => {
    await pg.evaluate(dx => { const T = Module.ccall('bliss_comp_find', 'number', ['string'], ['ParticleEmitter']);
      Module._bliss_particles_burst_toward(Module._bliss_comp_instance_entity(T, 0), 60, dx, 0, 0, 6); }, dx);
    await pg.waitForTimeout(450);
    const r = await R();
    if (SHOTS && full) { fs.mkdirSync(SHOTS, { recursive: true }); await pg.screenshot({ path: path.join(SHOTS, `spellfx-burst-${dx > 0 ? 'right' : 'left'}.png`) }); }
    await pg.waitForTimeout(1300);                                        // they die before the next
    return r;
  };
  const q = await R();
  const toR = await side(1), toL = await side(-1);
  // each side against its own quiet picture (the lamp lights the right side more)
  const dRr = toR.right - q.right, dRl = toR.left - q.left, dLr = toL.right - q.right, dLl = toL.left - q.left;
  if (!(dRr > 8 && dRr > dRl + 8 && dLl > 8 && dLl > dLr + 8))
    bad(`${label}: bursts: thrown right, right ${toR.right.toFixed(1)} / left ${toR.left.toFixed(1)}; thrown left, right ${toL.right.toFixed(1)} / left ${toL.left.toFixed(1)} (quiet ${q.right.toFixed(1)} / ${q.left.toFixed(1)})`);
  else ok(`${label}: a burst thrown right brightens the right (+${dRr.toFixed(0)}, the left +${dRl.toFixed(0)}); thrown left, the left (+${dLl.toFixed(0)}, the right +${dLr.toFixed(0)})`);
}

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'spellfx');
  const browsers = [];
  const done = code => { proj.cleanup(); Promise.all(browsers.map(b => b.close().catch(() => {}))).then(() => process.exit(code)); };
  try {
    fs.writeFileSync(path.join(proj.dir, 'assets', 'pale.bmat'), JSON.stringify({ bmat: 1, base_color: [0.85, 0.85, 0.85],
      base_map: 'cover_0.png', roughness: 1, metallic: 0 }, null, 2) + '\n');
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'fx.bscene'), SCENE);
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['fx.bscene']; pj.default_scene = 'fx.bscene';
    fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');

    const browser = await chromium.launch({ executablePath: require('./chromium_path.js'), args: GPU_ARGS });
    browsers.push(browser);
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 }, deviceScaleFactor: 1 });
    await login(ctx.request);
    const page = await ctx.newPage();
    const errors = [];
    page.on('pageerror', e => errors.push('pageerror: ' + e.message));
    page.on('console', m => { if (m.type() === 'error' && !/Failed to load resource/.test(m.text())) errors.push('console: ' + m.text()); });
    await page.goto(BASE + '/editor.html');
    await page.waitForSelector(`[data-open="${proj.name}"]`, { timeout: 30000 });
    await page.click(`[data-open="${proj.name}"]`);
    await projectOpened(page, 'Spell FX');
    await page.waitForFunction(() => GL.backend === 'webgpu' || GL.backend === 'webgl2', null, { timeout: 30000 });
    if (await page.evaluate(() => GL.backend) !== 'webgpu') { console.log('[spellfx] no WebGPU here; SKIP'); return done(0); }
    await page.waitForFunction(() => meshIds.crate !== undefined && meshIds.lit_crate !== undefined && BlissWebGPU.material('pale'), null, { timeout: 30000 });
    await page.evaluate(() => {
      document.body.classList.add('gamemode'); Module._bliss_select_clear(); pollSelection(true);
      Module._bliss_set_authoring(0); resize();
      window.__gpuErr = [];
      BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 200)));
      Module._bliss_camera_look_at(0, 1.4, -2, Math.PI, 0.02, 5.5);
      window.__canvasId = 'glview';
    });
    page.__canvasId = 'glview';
    await page.waitForTimeout(800);
    await checks('editor', page, true);
    if (SHOTS) { fs.mkdirSync(SHOTS, { recursive: true }); await page.screenshot({ path: path.join(SHOTS, 'spellfx-editor.png') }); }
    const gpuErr = await page.evaluate(() => window.__gpuErr);
    if (gpuErr.length) bad('WebGPU errors: ' + gpuErr.slice(0, 3).join(' | '));
    else ok('no WebGPU validation error in any frame');
    if (errors.length) bad('page errors: ' + errors.slice(0, 3).join(' | '));
    await page.close();

    const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: proj.name }, timeout: 300000 });
    if (!pub.ok()) { bad('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300)); return done(1); }
    const g = await ctx.newPage();
    const gErrors = [];
    g.on('pageerror', e => gErrors.push(e.message));
    await g.goto(BASE + '/game.html');
    await g.waitForFunction(() => typeof Module !== 'undefined' && Module._bliss_current_tick && Module._bliss_current_tick() > 2
      && typeof BlissWebGPU !== 'undefined' && BlissWebGPU.ready && BlissWebGPU.material('pale'), null, { timeout: 60000, polling: 100 }).catch(() => {});
    await g.evaluate(() => Module._bliss_camera_look_at(0, 1.4, -2, Math.PI, 0.02, 5.5));
    const canvasId = await g.evaluate(() => { const c = document.querySelector('canvas'); if (!c.id) c.id = 'bliss_game_canvas'; window.__canvasId = c.id; return c.id; });
    g.__canvasId = canvasId;
    await g.waitForTimeout(600);
    await checks('player page', g, false);
    if (gErrors.length) bad('player page errors: ' + gErrors.slice(0, 3).join(' | '));
  } catch (e) {
    bad(e.stack || String(e));
  }
  console.log(failures ? `e2e_spellfx: ${failures} FAILED` : 'e2e_spellfx: all passed');
  done(failures ? 1 : 0);
})();
