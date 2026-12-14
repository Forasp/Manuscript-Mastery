#!/usr/bin/env node
// AUTO-EXPOSURE (2026-11-28, docs/lighting.md ▸ Auto-exposure) on the player page, in Edge with
// real WebGPU.
//
//   BLISS_PORT=8312 BLISS_CHROMIUM=<edge> node tests/e2e_autoexposure.js
//
// A dim published room and a bright lamp we switch on and off:
//   1. off (the default): the exposure is 1 and the room is dim;
//   2. on: it adapts at once (the first frame) and the dim room is brighter;
//   3. ae_max holds: with max 1.5 the exposure stops there (night stays lamp-lit);
//   4. the eye adapts gradually: the bright lamp on, the exposure falls toward its target over
//      time, not at once, and faster closing down (ae_down_s) than opening up (ae_up_s) after;
//   5. world_grade still multiplies: exposure 0 is black with auto-exposure on, 2 is brighter;
//   6. the simple model adapts too;
//   7. no WebGPU error, no page error.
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
<scene format="3" name="Exposure Probe" speed_milli="1000">
  <o name="Environment" pos="0 0 0" rot="-423 0 0 906" scale="1000">
    <c n="Environment" sky_r="10" sky_g="12" sky_b="16" sky_texture="" sky_tint_r="1000" sky_tint_g="1000" sky_tint_b="1000" ambient_r="300" ambient_g="300" ambient_b="320" ground_r="150" ground_g="130" ground_b="110" ambient="40" fog_r="0" fog_g="0" fog_b="0" fog_density="0" fog_start="0" exposure="1000" shafts="0"/>
  </o>
  <o name="Floor" pos="0 -10000 0" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="crate" tint_r="700" tint_g="650" tint_b="600" vis_scale="10000" visible="1000" material="" cast_shadows="0" variant="0"/>
  </o>
  <o name="Crate" pos="0 500 0" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="crate" tint_r="900" tint_g="700" tint_b="500" vis_scale="500" visible="1000" material="" cast_shadows="0" variant="0"/>
  </o>
  <o name="Candle" pos="1500 1200 1500" rot="0 0 0 1000" scale="1000">
    <c n="PointLight" on="1000" intensity="600" col_r="1000" col_g="800" col_b="550" range="5000" flicker="0" flicker_speed="6000" shadows="0" bounce="0"/>
  </o>
  <o name="Flood" pos="0 3000 2000" rot="0 0 0 1000" scale="1000">
    <c n="PointLight" on="0" intensity="60000" col_r="1000" col_g="1000" col_b="1000" range="20000" flicker="0" flicker_speed="6000" shadows="0" bounce="0"/>
  </o>
</scene>
`;
const LUM = `(() => { refreshCamera(); renderViewport();
  const src = document.querySelector('canvas'), W = 160, H = 90, c = document.createElement('canvas'); c.width = W; c.height = H;
  const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(src, 0, 0, W, H);
  const d = g.getImageData(0, 0, W, H).data; let s = 0;
  for (let i = 0; i < d.length; i += 4) s += 0.2126 * d[i] + 0.7152 * d[i + 1] + 0.0722 * d[i + 2];
  return s / (W * H); })`;

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'autoexp');
  const browsers = [];
  const done = code => { proj.cleanup(); Promise.all(browsers.map(b => b.close().catch(() => {}))).then(() => process.exit(code)); };
  try {
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'exposure.bscene'), SCENE);
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['exposure.bscene']; pj.default_scene = 'exposure.bscene'; pj.lighting_model = 'advanced';
    pj.camera = { ...(pj.camera || {}), near: 0.05, far: 500 };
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
    g.on('console', m => { if (m.type() === 'error' && !/Failed to load resource/.test(m.text())) errors.push('console: ' + m.text().slice(0, 200)); });
    await g.goto(BASE + '/game.html?gfxbench=0&nolock=1');
    await g.waitForFunction(() => typeof Module !== 'undefined' && Module._bliss_current_tick && Module._bliss_current_tick() > 2 &&
      typeof GL !== 'undefined' && (GL.backend === 'webgpu' || GL.backend === 'webgl2'), null, { timeout: 60000, polling: 100 });
    if (await g.evaluate(() => GL.backend) !== 'webgpu') { console.log('[autoexp] no WebGPU here; SKIP'); return done(0); }
    await g.waitForFunction(() => BlissLighting.ready, null, { timeout: 30000 });
    await g.evaluate(() => {
      window.__gpuErr = [];
      BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 200)));
      Module._bliss_graphics_preset(2);
      Module._bliss_camera_follow(-1); Module._bliss_camera_look_at(0, 0.8, 0, 0, 0.25, 6);
    });
    await g.waitForTimeout(800);
    const lum = () => g.evaluate(src => new Promise(r => requestAnimationFrame(() => r((new Function('return ' + src))()()))), LUM);
    const ae = () => g.evaluate(() => BlissWebGPU.autoExposure());
    const setAE = cfg => g.evaluate(c => BlissLighting.setModel(BlissLighting.model, Module, Object.assign({}, c)), cfg);
    const flood = on => g.evaluate(on => { const T = Module.ccall('bliss_comp_find', 'number', ['string'], ['PointLight']);
      for (let i = 0; i < Module._bliss_comp_count(T); i++) { const e = Module._bliss_comp_instance_entity(T, i);
        if (UTF8ToString(Module._bliss_object_name(e)) === 'Flood') Module._bliss_comp_set(T, e, 0, on ? 1000 : 0); } }, on);

    // 1. off
    const off = await ae(), L0 = await lum();
    if (!(off && !off.on && Math.abs(off.exposure - 1) < 1e-6)) bad('off: ' + JSON.stringify(off));
    else ok(`off (the default): exposure 1, the dim room at ${L0.toFixed(1)}`);
    // 2. on: at once
    const CFG = { auto_exposure: true, ae_key: 0.18, ae_min: 0.5, ae_max: 8, ae_up_s: 1.0, ae_down_s: 0.3 };
    await setAE(CFG); await g.waitForTimeout(250);
    const on = await ae(), L1 = await lum();
    if (!(on.on && on.exposure > 1.5 && L1 > L0 * 1.3)) bad(`on: ${JSON.stringify(on)}, brightness ${L0.toFixed(1)} -> ${L1.toFixed(1)}`);
    else ok(`on: it adapts at once to the dim room, exposure ${on.exposure.toFixed(2)} (mean log2 ${on.meanLog2.toFixed(2)}), brightness ${L0.toFixed(1)} -> ${L1.toFixed(1)}`);
    // 2b. partial adaptation: strength 0.5 adapts half the stops
    // (a small key and a high max, so neither target is clamped: the stops it adapts are compared)
    const UNCLAMPED = { ...CFG, ae_key: 0.002, ae_max: 64, ae_min: 0.05 };
    await setAE({ ...UNCLAMPED, ae_strength: 1 }); await g.waitForTimeout(250);
    const s1 = await ae();
    await setAE({ ...UNCLAMPED, ae_strength: 0.5 }); await g.waitForTimeout(250);
    const s05 = await ae();
    const full = Math.log2(s1.target), got = Math.log2(s05.target);
    if (!(Math.abs(full) > 1 && Math.abs(got - full / 2) < 0.3)) bad(`ae_strength 0.5: target ${s05.target.toFixed(2)} against ${s1.target.toFixed(2)} at 1`);
    else ok(`ae_strength 0.5 adapts half as far: ${got.toFixed(2)} stops against ${full.toFixed(2)} at strength 1`);
    await setAE(CFG); await g.waitForTimeout(250);
    // 3. the max holds
    await setAE({ ...CFG, ae_max: 1.5 }); await g.waitForTimeout(1500);
    const capped = await ae();
    if (!(capped.exposure <= 1.5 * 1.03 && capped.target <= 1.5 + 1e-3)) bad('ae_max 1.5: ' + JSON.stringify(capped));
    else ok(`ae_max holds: exposure ${capped.exposure.toFixed(2)} (the room would want ${(0.18 / Math.pow(2, capped.meanLog2)).toFixed(2)})`);
    await setAE(CFG); await g.waitForTimeout(1500);
    // 4. gradual, faster down than up
    const timeTo = async (cond, ms) => { const t0 = Date.now(); while (Date.now() - t0 < ms) { const a = await ae(); if (cond(a)) return Date.now() - t0; await g.waitForTimeout(30); } return null; };
    // from the moment the target moves to two thirds of the way there (in stops)
    const adapt = async (moved, ms) => {
      const from = await ae();
      let t0 = null, start = null;
      const T = Date.now();
      while (Date.now() - T < ms) {
        const a = await ae(), now = Date.now();
        if (t0 === null) { if (moved(a, from)) { t0 = now; start = a; } }
        else if (Math.abs(Math.log2(a.exposure / a.target)) < 0.37 * Math.abs(Math.log2(from.exposure / a.target))) return { ms: now - t0, start };
        await g.waitForTimeout(20);
      }
      return { ms: null, start };
    };
    await flood(true);
    const down = await adapt((a, f) => a.target < f.exposure * 0.8, 5000);
    const early = down.start || await ae();
    const tDown = down.ms;
    await g.waitForTimeout(1500);
    await flood(false);
    const up = await adapt((a, f) => a.target > f.exposure * 1.25, 8000);
    const tUp = up.ms;
    if (!(early.exposure > early.target * 1.2)) bad(`the flood on: as metered, exposure ${early.exposure.toFixed(2)}, target ${early.target.toFixed(2)}: not gradual`);
    else ok(`gradual: as the flood lamp's light is metered the exposure is ${early.exposure.toFixed(2)}, heading for ${early.target.toFixed(2)}`);
    if (!(tDown !== null && tUp !== null && tDown < tUp)) bad(`adapting: to bright ${tDown} ms, to dark ${tUp} ms (want bright faster)`);
    else ok(`adapting two thirds of the way: to the bright in ${tDown} ms (ae_down_s 0.3), back to the dark in ${tUp} ms (ae_up_s 1.0)`);
    // 5. the grade still multiplies
    await g.waitForTimeout(3000);
    const La = await lum();
    await g.evaluate(() => Module.ccall('bliss_grade', null, ['string', 'number', 'number'], ['exposure', 0, 0])); await g.waitForTimeout(100);
    const Lb = await lum();
    await g.evaluate(() => Module.ccall('bliss_grade', null, ['string', 'number', 'number'], ['exposure', 2, 0])); await g.waitForTimeout(100);
    const Lc = await lum();
    await g.evaluate(() => Module._bliss_grade_reset(0));
    if (!(Lb < 1 && Lc > La * 1.2)) bad(`the grade with auto-exposure: ${La.toFixed(1)}, grade 0 -> ${Lb.toFixed(1)}, grade 2 -> ${Lc.toFixed(1)}`);
    else ok(`world_grade still multiplies: exposure 0 is black (${Lb.toFixed(1)}), 2 is brighter (${La.toFixed(1)} -> ${Lc.toFixed(1)})`);
    // 6. the simple model
    await g.evaluate(c => { Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['lighting_model', 0]); }, CFG);
    await g.waitForTimeout(400);
    await setAE(CFG); await g.waitForTimeout(1500);
    const simple = await ae();
    if (!(await g.evaluate(() => BlissLighting.model) === 'simple' && simple.on && Math.abs(simple.exposure - 1) > 0.05 && simple.frames > on.frames))
      bad('the simple model: ' + JSON.stringify(simple));
    else ok(`the simple model adapts too: exposure ${simple.exposure.toFixed(2)}`);
    const gpuErr = await g.evaluate(() => window.__gpuErr);
    if (gpuErr.length) bad('WebGPU errors: ' + gpuErr.slice(0, 3).join(' | '));
    else ok('no WebGPU validation error');
    if (errors.length) bad('page errors: ' + errors.slice(0, 3).join(' | '));
  } catch (e) { bad(e.stack || String(e)); }
  console.log(failures ? `e2e_autoexposure: ${failures} FAILED` : 'e2e_autoexposure: all passed');
  done(failures ? 1 : 0);
})();
