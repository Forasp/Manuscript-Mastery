#!/usr/bin/env node
// SPECULAR ANTI-ALIASING (2026-11-28, docs/lighting.md ▸ Specular anti-aliasing), on the published player page.
// A glossy metal floor (roughness 0.06) with a fine normal map tiled 30 times, under a lamp, seen at a low
// grazing angle: far off, each pixel covers many bumps, and without anti-aliasing the highlights sparkle.
//   1. with lighting.specular_aa on (the default) the far floor shimmers less: moving the camera a fraction of
//      a pixel changes it at least 25% less than with it off (aliased highlights flicker), it has fewer
//      fireflies (hot pixels), and its mean brightness stays within 30%;
//   2. near the camera, where a pixel covers less than a bump, the floor reads much the same either way;
//   3. no WebGPU error, no page error.
//   BLISS_PORT=8312 node tests/e2e_specaa.js [--shot]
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

function box() {
  const F = [[[1, 0, 0], [0, 1, 0], [0, 0, 1]], [[-1, 0, 0], [0, 1, 0], [0, 0, -1]], [[0, 1, 0], [0, 0, 1], [1, 0, 0]],
             [[0, -1, 0], [0, 0, -1], [1, 0, 0]], [[0, 0, 1], [1, 0, 0], [0, 1, 0]], [[0, 0, -1], [-1, 0, 0], [0, 1, 0]]];
  const v = [], idx = [];
  for (const [n, a, b] of F) {
    const base = v.length / 8;
    for (const [s, t] of [[-1, -1], [1, -1], [1, 1], [-1, 1]]) {
      const p = [0, 1, 2].map(k => 0.5 * n[k] + 0.5 * s * a[k] + 0.5 * t * b[k]);
      v.push(...p, ...n, (s + 1) / 2, (t + 1) / 2);
    }
    idx.push(base, base + 1, base + 2, base, base + 2, base + 3);
  }
  const vc = v.length / 8, ic = idx.length;
  const buf = Buffer.alloc(20 + vc * 32 + ic * 2 + (ic % 2 ? 2 : 0));
  buf.write('BMSH', 0, 'latin1'); buf.writeUInt32LE(1, 4); buf.writeUInt32LE(vc, 8); buf.writeUInt32LE(ic, 12); buf.writeUInt32LE(0, 16);
  v.forEach((f, i) => buf.writeFloatLE(f, 20 + i * 4));
  idx.forEach((n, i) => buf.writeUInt16LE(n, 20 + vc * 32 + i * 2));
  return buf;
}
const SCENE = `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="Spec AA" speed_milli="1000">
  <o name="Environment" pos="0 0 0" rot="0 0 0 1000" scale="1000">
    <c n="Environment" sky_r="30" sky_g="30" sky_b="40" sky_texture="" sky_tint_r="1000" sky_tint_g="1000" sky_tint_b="1000" ambient_r="300" ambient_g="300" ambient_b="300" ground_r="200" ground_g="200" ground_b="200" ambient="200" fog_r="0" fog_g="0" fog_b="0" fog_density="0" fog_start="0" exposure="1000" shafts="0"/>
  </o>
  <o name="Floor" pos="0 -500 -15000" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="aabox" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="1000" visible="1000" material="aa_metal" cast_shadows="0" variant="0" scale_x="40000" scale_y="1000" scale_z="40000"/>
  </o>
  <o name="Lamp" pos="0 3000 -14000" rot="0 0 0 1000" scale="1000">
    <c n="PointLight" on="1000" intensity="30000" col_r="1000" col_g="950" col_b="850" range="40000" flicker="0" flicker_speed="6000" shadows="0" bounce="0"/>
  </o>
</scene>
`;
// the far floor's band and a near one: mean brightness and the mean step between horizontal neighbours
const MEASURE = `(() => { refreshCamera(); renderViewport();
  const src = document.querySelector('canvas'), W = 1280, H = 720, c = document.createElement('canvas'); c.width = W; c.height = H;
  const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(src, 0, 0, W, H);
  const d = g.getImageData(0, 0, W, H).data;
  const L = (x, y) => { const i = (y * W + x) * 4; return 0.2126 * d[i] + 0.7152 * d[i + 1] + 0.0722 * d[i + 2]; };
  const band = (y0, y1) => { let s = 0, hf = 0, k = 0;
    for (let y = y0; y < y1; y++) for (let x = 320; x < 960; x++) { const a = L(x, y), b = L(x + 1, y); s += a; hf += Math.abs(a - b); k++; }
    return { mean: +(s / k).toFixed(2), hf: +(hf / k).toFixed(3) }; };
  const lum = []; let hot = 0;
  for (let y = Math.round(H * 0.36); y < Math.round(H * 0.5); y++) for (let x = 320; x < 960; x++) { const v = L(x, y); lum.push(v); if (v > 200) hot++; }
  return { far: band(Math.round(H * 0.36), Math.round(H * 0.46)), near: band(Math.round(H * 0.85), Math.round(H * 0.95)), lum, hot }; })`;

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'specaa');
  let browser;
  try {
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'aa.bscene'), SCENE);
    fs.writeFileSync(path.join(proj.dir, 'assets', 'aabox.bmesh'), box());
    fs.writeFileSync(path.join(proj.dir, 'assets', 'aa_metal.bmat'), JSON.stringify({ bmat: 1, base_color: [0.9, 0.8, 0.6], metallic: 1,
      roughness: 0.06, normal_map: 'stone_normal.png', normal_scale: 1.5, uv_scale: [30, 30] }) + '\n');
    if (!fs.existsSync(path.join(proj.dir, 'assets', 'stone_normal.png'))) throw new Error('the fixture has no stone_normal.png');
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['aa.bscene']; pj.default_scene = 'aa.bscene'; pj.lighting_model = 'advanced';
    fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
    browser = await chromium.launch({ executablePath: require('./chromium_path.js'),
      args: ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'] });
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 }, deviceScaleFactor: 1 });
    await login(ctx.request);
    const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: proj.name }, timeout: 300000 });
    if (!pub.ok()) throw new Error('publish ' + pub.status());
    const g = await ctx.newPage();
    const errors = [];
    g.on('pageerror', e => errors.push(e.message));
    g.on('console', m => { if (m.type() === 'error' && !/Failed to load resource/.test(m.text())) errors.push(m.text().slice(0, 200)); });
    await g.goto(BASE + '/game.html?gfxbench=0&nolock=1');
    await g.waitForFunction(() => typeof Module !== 'undefined' && Module._bliss_current_tick && Module._bliss_current_tick() > 2 &&
      typeof GL !== 'undefined' && (GL.backend === 'webgpu' || GL.backend === 'webgl2'), null, { timeout: 60000, polling: 100 });
    if (await g.evaluate(() => GL.backend) !== 'webgpu') { console.log('[specaa] no WebGPU here; SKIP'); process.exit(0); }
    await g.waitForFunction(() => { const m = BlissWebGPU.material('aa_metal'); return BlissLighting.ready && m && m.tex && m.tex.normal; }, null, { timeout: 30000 });
    await g.evaluate(() => { window.__gpuErr = []; BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 200)));
      Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['dynamic_res', 0]);
      Module._bliss_set_camera_clip(0.05, 200); Module._bliss_camera_look_at(0, 0.0, -10, Math.PI, 0.12, 11); });
    await g.waitForTimeout(800);
    const at = async on => {
      await g.evaluate(on => { const L = Object.assign({}, projectCfg('lighting') || {}, { specular_aa: on });
        (window.BLISS_PROJECT && window.BLISS_PROJECT.lighting ? window.BLISS_PROJECT : INDEX).lighting = L; gfxApply(); }, on);
      await g.waitForTimeout(600);
      // the camera takes a frame to land: set it, let two frames pass, then read
      const shot = async yaw => { await g.evaluate(yaw => Module._bliss_camera_look_at(0, 0.0, -10, Math.PI + yaw, 0.12, 11), yaw);
        await g.waitForTimeout(250);
        return g.evaluate(src => new Promise(r => requestAnimationFrame(() => r((new Function('return ' + src))()()))), MEASURE); };
      const a = await shot(0), b = await shot(0.0006);              // a fraction of a pixel's turn
      let flick = 0; for (let i = 0; i < a.lum.length; i++) flick += Math.abs(a.lum[i] - b.lum[i]);
      return { far: a.far, near: a.near, hot: a.hot, flicker: +(flick / a.lum.length).toFixed(3) };
    };
    const on = await at(true), off = await at(false);
    console.log('[specaa] on ' + JSON.stringify(on) + ' off ' + JSON.stringify(off));
    if (process.argv.includes('--shot')) {
      await at(false); await g.evaluate(() => Module._bliss_camera_look_at(0, 0.0, -10, Math.PI, 0.12, 11)); await g.screenshot({ path: path.join(__dirname, '..', 'build', 'e2e-img', 'specaa_off.png') });
      await at(true); await g.evaluate(() => Module._bliss_camera_look_at(0, 0.0, -10, Math.PI, 0.12, 11)); await g.screenshot({ path: path.join(__dirname, '..', 'build', 'e2e-img', 'specaa_on.png') });
    }
    // 1
    if (!(on.flicker < off.flicker * 0.75 && on.hot <= off.hot && Math.abs(on.far.mean - off.far.mean) <= 0.3 * Math.max(off.far.mean, 1)))
      bad(`the far floor: shimmer ${on.flicker} on, ${off.flicker} off; hot pixels ${on.hot} / ${off.hot}; mean ${on.far.mean} / ${off.far.mean}`);
    else ok(`the far floor shimmers less with specular anti-aliasing: a sub-pixel turn changes it ${off.flicker} -> ${on.flicker}, hot pixels ${off.hot} -> ${on.hot} (mean ${off.far.mean} -> ${on.far.mean})`);
    // 2
    if (!(Math.abs(on.near.mean - off.near.mean) <= 0.2 * Math.max(off.near.mean, 1))) bad(`near: mean ${on.near.mean} on, ${off.near.mean} off`);
    else ok(`near the camera the floor reads much the same (mean ${on.near.mean} / ${off.near.mean})`);
    // 3
    const gpuErr = await g.evaluate(() => window.__gpuErr);
    if (gpuErr.length || errors.length) bad('errors: ' + gpuErr.concat(errors).slice(0, 3).join(' | ')); else ok('no WebGPU validation error, no page error');
  } catch (e) { bad(e.stack || String(e)); }
  finally { if (browser) await browser.close(); proj.cleanup(); }
  console.log(failures ? `e2e_specaa: ${failures} FAILED` : 'e2e_specaa: all passed');
  process.exit(failures ? 1 : 0);
})();
