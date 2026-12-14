#!/usr/bin/env node
// PARTICLES FADE NEAR THE EYE (2026-11-28, docs/atmosphere.md ▸ Particles). The bug, from the
// game: a dust mote drifting a hand's length from the camera drew a 40-100 px blob over the held
// book's cover. On the player page in Edge, a dense, bright cluster of additive motes is looked at
// from 1.5 m and 0.22 m (and 0.5 m) (the project's near plane at 5 cm, as the game's). Each distance is measured against the same view with the cluster
// gone (the emitter off and its motes dead):
//   - at 1.5 m the motes show (the fade costs nothing at a normal distance);
//   - at 0.22 m nothing shows.
// Control (the shader before the fade, 2026-11-28): +6.4 at 1.5 m, +65 at 0.22 m; with it, +6.4 and 0.
// (0.5 m is measured and printed, not judged: the bright additive cluster saturates the middle
// of the view, so half-faded can read as bright as whole.)
//
//   BLISS_PORT=8312 BLISS_CHROMIUM=<edge> node tests/e2e_particle_near.js
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };

const SCENE = `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="Near Motes" speed_milli="1000">
  <o name="Environment" pos="0 0 0" rot="-423 0 0 906" scale="1000">
    <c n="Environment" sky_r="20" sky_g="22" sky_b="30" sky_texture="" sky_tint_r="1000" sky_tint_g="1000" sky_tint_b="1000" ambient_r="200" ambient_g="200" ambient_b="220" ground_r="100" ground_g="90" ground_b="80" ambient="100" fog_r="0" fog_g="0" fog_b="0" fog_density="0" fog_start="0" exposure="1000" shafts="0"/>
  </o>
  <o name="Floor" pos="0 -4000 0" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="crate" tint_r="400" tint_g="400" tint_b="400" vis_scale="3000" visible="1000" material="" cast_shadows="0" variant="0"/>
  </o>
  <o name="Motes" pos="0 1500 0" rot="0 0 0 1000" scale="1000">
    <c n="ParticleEmitter" on="1000" rate="600000" lifetime="3000" speed="0" spread="0" gravity="0" drag="0" turbulence="0" size="50" size_end="50" col_r="1000" col_g="1000" col_b="1000" col_end_r="1000" col_end_g="1000" col_end_b="1000" alpha="1000" alpha_end="1000" shape="1" extent="50" blend="1000" lit="0" max="2048000" emissive="3000"/>
  </o>
</scene>
`;

// in the page, in one frame callback: draw, and the mean luminance of the middle of the canvas
const MEASURE = `(() => {
  refreshCamera(); renderViewport();
  const src = document.querySelector('canvas'), W = 160, H = 90, c = document.createElement('canvas');
  c.width = W; c.height = H;
  const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(src, 0, 0, W, H);
  const d = g.getImageData(W * 0.3, H * 0.3, W * 0.4, H * 0.4).data;
  let s = 0; for (let i = 0; i < d.length; i += 4) s += 0.2126 * d[i] + 0.7152 * d[i + 1] + 0.0722 * d[i + 2];
  return s / (d.length / 4);
})`;
const measure = pg => pg.evaluate(src => new Promise(r => requestAnimationFrame(() => r((new Function('return ' + src))()()))), MEASURE);

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'pnear');
  const browsers = [];
  const done = code => { proj.cleanup(); Promise.all(browsers.map(b => b.close().catch(() => {}))).then(() => process.exit(code)); };
  try {
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'near.bscene'), SCENE);
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['near.bscene']; pj.default_scene = 'near.bscene'; pj.lighting_model = 'advanced';
    pj.camera = { ...(pj.camera || {}), near: 0.05, far: 500 };   // first person in metres, as the game has it
    fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
    const browser = await chromium.launch({ executablePath: require('./chromium_path.js'),
      args: ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'] });
    browsers.push(browser);
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 }, deviceScaleFactor: 1 });
    await login(ctx.request);
    const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: proj.name }, timeout: 300000 });
    if (!pub.ok()) { bad('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300)); return done(1); }
    const g = await ctx.newPage();
    const errors = [];
    g.on('pageerror', e => errors.push(e.message));
    await g.goto(BASE + '/game.html?gfxbench=0&nolock=1');
    await g.waitForFunction(() => typeof Module !== 'undefined' && Module._bliss_current_tick && Module._bliss_current_tick() > 2 &&
      typeof GL !== 'undefined' && (GL.backend === 'webgpu' || GL.backend === 'webgl2'), null, { timeout: 60000, polling: 100 });
    if (await g.evaluate(() => GL.backend) !== 'webgpu') { console.log('[pnear] no WebGPU here; SKIP'); return done(0); }
    await g.waitForFunction(() => BlissLighting.ready && BlissLighting.stats && BlissLighting.stats.particles > 0, null, { timeout: 30000 });
    await g.evaluate(() => Module._bliss_graphics_preset(2));
    const at = async d => { await g.evaluate(d => { Module._bliss_camera_follow(-1); Module._bliss_camera_look_at(0, 1.5, 0, 0, 0, d); }, d);
                            await g.waitForTimeout(400); return measure(g); };
    await g.waitForTimeout(3500);                         // the cluster fills (3 s of motes)
    const D = [1.5, 0.5, 0.22], on = {}, off = {};
    for (const d of D) on[d] = await at(d);
    // the cluster gone: the emitter off, its motes dead
    await g.evaluate(() => { const T = Module.ccall('bliss_comp_find', 'number', ['string'], ['ParticleEmitter']);
      Module._bliss_comp_set(T, Module._bliss_comp_instance_entity(T, 0), 0, 0); });
    await g.waitForTimeout(3500);
    for (const d of D) off[d] = await at(d);
    const add = Object.fromEntries(D.map(d => [d, +(on[d] - off[d]).toFixed(2)]));
    console.log(`[pnear] the motes add (0-255 luminance, the middle of the view): ${JSON.stringify(add)}`);
    if (!(add[1.5] > 3)) bad(`at 1.5 m the motes add only ${add[1.5]}: they should show`);
    else ok(`at 1.5 m the motes show (+${add[1.5]})`);
    if (!(Math.abs(add[0.22]) < 1)) bad(`at 0.22 m they still add ${add[0.22]}: a mote at the eye must not show`);
    else ok(`at 0.22 m nothing shows (+${add[0.22]})`);
    if (errors.length) bad('page errors: ' + errors.slice(0, 3).join(' | '));
  } catch (e) { bad(e.stack || String(e)); }
  console.log(failures ? `e2e_particle_near: ${failures} FAILED` : 'e2e_particle_near: all passed');
  done(failures ? 1 : 0);
})();
