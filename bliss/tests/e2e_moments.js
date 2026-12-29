#!/usr/bin/env node
// MOMENTS (2026-11-28, docs/lighting.md ▸ Moments) on the player page, in Edge with real WebGPU:
// the screen grade and the light wave a game's endings are built from.
//
//   BLISS_PORT=8312 BLISS_CHROMIUM=<edge> node tests/e2e_moments.js [--shots dir]
//
// A published room: a floor, a red crate, three lamps 3, 9 and 15 m out, a smoke emitter.
//   1. saturation 0.35: the picture's colour falls to about a third, its brightness stays;
//   2. exposure 2: brighter; exposure 0: black (a fade to black);
//   3. edge 1: the corners darken against the middle (a soft rectangle);
//   4. ghost: a fainter second image, offset: the bright area grows;
//   5. particle_time 0: the smoke stops where it is (two frames apart match); 1 moves it again;
//   6. the light wave, far to near: the far lamp is out while the near one still burns, then all
//      are out; cleared, they come back;
//   7. eased: half way through a 1 s change the grade is between;
//   8. the simple model takes the grade too (a player on the Simple setting sees the endings);
//   9. no WebGPU error, no page error.
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const SHOTS = arg('shots', null);
let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };

const lamp = (name, z) => `  <o name="${name}" pos="0 2200 ${z}" rot="0 0 0 1000" scale="1000">
    <c n="PointLight" on="1000" intensity="5000" col_r="1000" col_g="820" col_b="560" range="7000" flicker="0" flicker_speed="6000" shadows="0" bounce="0"/>
  </o>`;
const SCENE = `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="Moments Probe" speed_milli="1000">
  <o name="Environment" pos="0 0 0" rot="-423 0 0 906" scale="1000">
    <c n="Environment" sky_r="30" sky_g="34" sky_b="44" sky_texture="" sky_tint_r="1000" sky_tint_g="1000" sky_tint_b="1000" ambient_r="300" ambient_g="300" ambient_b="320" ground_r="150" ground_g="130" ground_b="110" ambient="120" fog_r="0" fog_g="0" fog_b="0" fog_density="0" fog_start="0" exposure="1000" shafts="0"/>
  </o>
  <o name="Floor" pos="0 -10000 -8000" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="crate" tint_r="700" tint_g="650" tint_b="600" vis_scale="10000" visible="1000" material="" cast_shadows="0" variant="0"/>
  </o>
  <o name="Red" pos="0 500 0" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="crate" tint_r="1000" tint_g="150" tint_b="120" vis_scale="500" visible="1000" material="" cast_shadows="0" variant="0"/>
  </o>
${lamp('Near', -3000)}
${lamp('Mid', -9000)}
${lamp('Far', -15000)}
  <o name="Smoke" pos="1500 300 -1000" rot="0 0 0 1000" scale="1000">
    <c n="ParticleEmitter" on="1000" rate="80000" lifetime="4000" speed="300" spread="25000" gravity="0" drag="0" turbulence="300" size="120" size_end="200" col_r="900" col_g="900" col_b="900" col_end_r="700" col_end_g="700" col_end_b="700" alpha="900" alpha_end="0" shape="0" extent="0" blend="1000" lit="0" max="512000" emissive="1500"/>
  </o>
</scene>
`;

// in one frame callback: draw, read the canvas back small, and the statistics
const STATS = `(() => {
  refreshCamera(); renderViewport();
  const src = document.querySelector('canvas'), W = 160, H = 90, c = document.createElement('canvas');
  c.width = W; c.height = H;
  const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(src, 0, 0, W, H);
  const d = g.getImageData(0, 0, W, H).data;
  let lum = 0, chroma = 0, bright = 0, mid = 0, nm = 0, corner = 0, nc = 0;
  const px = [];
  for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) {
    const i = (y * W + x) * 4, r = d[i], gg = d[i + 1], b = d[i + 2];
    const l = 0.2126 * r + 0.7152 * gg + 0.0722 * b;
    lum += l; chroma += Math.max(r, gg, b) - Math.min(r, gg, b); if (l > 60) bright++;
    px.push(l);
    if (Math.abs(x - W / 2) < W * 0.15 && Math.abs(y - H / 2) < H * 0.15) { mid += l; nm++; }
    if ((x < W * 0.08 || x > W * 0.92) && (y < H * 0.1 || y > H * 0.9)) { corner += l; nc++; }
  }
  const n = W * H;
  return { lum: lum / n, chroma: chroma / n, bright, mid: mid / nm, corner: corner / nc, px };
})`;
const stats = pg => pg.evaluate(src => new Promise(r => requestAnimationFrame(() => r((new Function('return ' + src))()()))), STATS);
const f1 = v => v.toFixed(1);

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'moments');
  const browsers = [];
  const done = code => { proj.cleanup(); Promise.all(browsers.map(b => b.close().catch(() => {}))).then(() => process.exit(code)); };
  try {
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'moments.bscene'), SCENE);
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['moments.bscene']; pj.default_scene = 'moments.bscene'; pj.lighting_model = 'advanced';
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
    if (await g.evaluate(() => GL.backend) !== 'webgpu') { console.log('[moments] no WebGPU here; SKIP'); return done(0); }
    await g.waitForFunction(() => BlissLighting.ready, null, { timeout: 30000 });
    await g.evaluate(() => {
      window.__gpuErr = [];
      BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 200)));
      Module._bliss_graphics_preset(2);
      Module._bliss_camera_follow(-1); Module._bliss_camera_look_at(0, 1.2, -4, 0, 0.12, 9);
    });
    await g.waitForTimeout(1500);
    const grade = (k, v, ms) => g.evaluate(([k, v, ms]) => Module.ccall('bliss_grade', null, ['string', 'number', 'number'], [k, v, ms]), [k, v, ms]);
    // the static checks compare still pictures: the smoke frozen (particle_time 0) for them
    const reset = () => g.evaluate(() => { Module._bliss_grade_reset(0); Module.ccall('bliss_grade', null, ['string', 'number', 'number'], ['particle_time', 0, 0]); });
    const shot = async name => { if (SHOTS) { fs.mkdirSync(SHOTS, { recursive: true }); await g.screenshot({ path: path.join(SHOTS, name + '.png') }); } };
    await reset(); await g.waitForTimeout(150);
    const base = await stats(g);
    await shot('moments-base');

    // 1. saturation
    await grade('saturation', 0.35, 0); await g.waitForTimeout(100);
    const s35 = await stats(g);
    if (!(s35.chroma < base.chroma * 0.5 && s35.chroma > base.chroma * 0.15 && Math.abs(s35.lum - base.lum) < base.lum * 0.25))
      bad(`saturation 0.35: colour ${f1(base.chroma)} -> ${f1(s35.chroma)}, brightness ${f1(base.lum)} -> ${f1(s35.lum)}`);
    else ok(`saturation 0.35: the colour falls to ${(s35.chroma / base.chroma * 100).toFixed(0)}% (${f1(base.chroma)} -> ${f1(s35.chroma)}), the brightness stays (${f1(base.lum)} -> ${f1(s35.lum)})`);
    await reset();

    // 7. eased: half way through a 1 s change
    await grade('saturation', 0, 1000); await g.waitForTimeout(500);
    const half = await g.evaluate(() => Module.ccall('bliss_grade_get', 'number', ['string'], ['saturation']));
    if (!(half > 0.15 && half < 0.85)) bad(`half way through a 1 s change the saturation is ${half.toFixed(2)}`);
    else ok(`eased: half way through a 1 s change the saturation is ${half.toFixed(2)}`);
    await reset();

    // 2. exposure
    await grade('exposure', 2, 0); await g.waitForTimeout(100);
    const e2 = await stats(g);
    await grade('exposure', 0, 0); await g.waitForTimeout(100);
    const e0 = await stats(g);
    if (!(e2.lum > base.lum * 1.3)) bad(`exposure 2: brightness ${f1(base.lum)} -> ${f1(e2.lum)}`);
    else ok(`exposure 2: the light doubled, brightness ${f1(base.lum)} -> ${f1(e2.lum)} (after the tone curve)`);
    if (!(e0.lum < 1)) bad(`exposure 0: brightness ${f1(e0.lum)}, want black`);
    else ok(`exposure 0: black (${f1(e0.lum)}), the fade to black`);
    await reset();

    // 3. edge
    await grade('edge', 1, 0); await g.waitForTimeout(100);
    const ed = await stats(g);
    const r0 = base.corner / Math.max(1, base.mid), r1 = ed.corner / Math.max(1, ed.mid);
    if (!(r1 < r0 * 0.6 && Math.abs(ed.mid - base.mid) < base.mid * 0.1)) bad(`edge 1: corners/middle ${r0.toFixed(2)} -> ${r1.toFixed(2)}, middle ${f1(base.mid)} -> ${f1(ed.mid)}`);
    else ok(`edge 1: the corners darken (corners/middle ${r0.toFixed(2)} -> ${r1.toFixed(2)}), the middle untouched`);
    await reset();

    // 4. ghost
    await grade('ghost', 1, 0); await grade('ghost_dx', 0.06, 0); await grade('ghost_dy', 0.03, 0); await g.waitForTimeout(100);
    const gh = await stats(g);
    await reset(); await g.waitForTimeout(100);
    const still = await stats(g);                       // the control: the same still picture, no ghost
    const diff = (a, b) => { let m = 0; for (let i = 0; i < a.px.length; i++) m += Math.abs(a.px[i] - b.px[i]); return m / a.px.length; };
    const moved = diff(gh, base), ctrl = diff(still, base);
    if (!(moved > 0.5 && moved > ctrl * 10)) bad(`ghost: the picture changed by ${moved.toFixed(2)} on average (control ${ctrl.toFixed(2)})`);
    else ok(`ghost: a fainter second image, offset (the picture changes by ${moved.toFixed(2)} a pixel on average, ${ctrl.toFixed(2)} without it)`);
    await reset();

    // 5. particle_time 0: the smoke stops
    const smokeDiff = async () => { const a = await stats(g); await g.waitForTimeout(400); const b = await stats(g);
      let s = 0; for (let i = 0; i < a.px.length; i++) s += Math.abs(a.px[i] - b.px[i]); return s / a.px.length; };
    await grade('particle_time', 1, 0); await g.waitForTimeout(150);
    const moving = await smokeDiff();
    await grade('particle_time', 0, 0); await g.waitForTimeout(150);
    const frozen = await smokeDiff();
    await grade('particle_time', 1, 0); await g.waitForTimeout(150);
    const again = await smokeDiff();
    if (!(moving > 0.05 && frozen < moving * 0.1 && again > moving * 0.3)) bad(`particle_time: frame-to-frame change ${moving.toFixed(3)} moving, ${frozen.toFixed(3)} frozen, ${again.toFixed(3)} again`);
    else ok(`particle_time 0 freezes the smoke where it is (frame-to-frame change ${moving.toFixed(3)} -> ${frozen.toFixed(3)}), 1 moves it again (${again.toFixed(3)})`);

    // 6. the light wave, far to near
    const ids = await g.evaluate(() => { const m = {};
      for (let e = 0; e < Module._bliss_high_index(); e++) if (Module._bliss_object_alive(e)) m[UTF8ToString(Module._bliss_object_name(e))] = e; return m; });
    const levels = () => g.evaluate(L => L.map(e => +Module._bliss_light_wave_level(e).toFixed(2)), [ids.Near, ids.Mid, ids.Far]);
    await g.evaluate(() => Module._bliss_light_wave(0, 1.2, 0, 15, 3, 3000, 300, 0));
    const lit = await stats(g);
    await g.waitForTimeout(700);
    const w1 = await levels();
    await shot('moments-wave-far-out');
    await g.waitForTimeout(3000);
    const w2 = await levels();
    const dark = await stats(g);
    if (!(w1[2] < 0.1 && w1[0] > 0.9)) bad(`the wave 0.7 s in: near ${w1[0]} mid ${w1[1]} far ${w1[2]}, want the far one out and the near one lit`);
    else ok(`the light wave, 0.7 s in: the far lamp out (${w1[2]}), the middle ${w1[1]}, the near one still lit (${w1[0]})`);
    if (!(w2.every(v => v < 0.05) && dark.lum < lit.lum * 0.8)) bad(`after 3.7 s levels ${w2} and brightness ${f1(lit.lum)} -> ${f1(dark.lum)}`);
    else ok(`3.7 s in every lamp is out (${w2}), the room darker (${f1(lit.lum)} -> ${f1(dark.lum)})`);
    await g.evaluate(() => Module._bliss_light_wave_clear(500));
    await g.waitForTimeout(800);
    const w3 = await levels();
    if (!w3.every(v => v > 0.95)) bad(`cleared: levels ${w3}`);
    else ok('cleared: every lamp back');

    // 8. the simple model takes the grade too
    await g.evaluate(() => Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['lighting_model', 0]));
    await g.waitForTimeout(300);
    const sb = await stats(g);
    await grade('saturation', 0, 0); await g.waitForTimeout(100);
    const s0 = await stats(g);
    if (!(await g.evaluate(() => BlissLighting.model)) === 'simple') bad('the simple model did not take over');
    if (!(s0.chroma < sb.chroma * 0.15 + 0.5)) bad(`the simple model, saturation 0: colour ${f1(sb.chroma)} -> ${f1(s0.chroma)}`);
    else ok(`the simple model takes the grade too: saturation 0, colour ${f1(sb.chroma)} -> ${f1(s0.chroma)}`);
    await reset();
    await g.evaluate(() => Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['lighting_model', -1]));

    const gpuErr = await g.evaluate(() => window.__gpuErr);
    if (gpuErr.length) bad('WebGPU errors: ' + gpuErr.slice(0, 3).join(' | '));
    else ok('no WebGPU validation error');
    if (errors.length) bad('page errors: ' + errors.slice(0, 3).join(' | '));
  } catch (e) { bad(e.stack || String(e)); }
  console.log(failures ? `e2e_moments: ${failures} FAILED` : 'e2e_moments: all passed');
  done(failures ? 1 : 0);
})();
