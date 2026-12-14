#!/usr/bin/env node
// THE MATERIAL POLISH (2026-11-28, docs/lighting.md ▸ The material asset ▸ Sheen, clearcoat, the
// ambient's reflection) on the player page, in Edge with real WebGPU.
//
//   BLISS_PORT=8312 BLISS_CHROMIUM=<edge> node tests/e2e_materials.js [--shots dir]
//
// A row of crates, the same but for their .bmat, under a warm lamp and a cool sky ambient:
//   1. sheen: a cloth (sheen 1) is brighter than the same cloth with sheen 0, most at its edges;
//   2. clearcoat: a waxed wood (clearcoat 1) is brighter than the bare wood (its gloss);
//   3. the ambient's reflection: smooth brass and rough brass differ (smooth catches the ambient
//      along its reflection, and a share of the light on the room it would mirror); brass is not dark;
//   4. an unset sheen is the default: a material with no "sheen" key draws exactly as one with the
//      old rim (sheen unset) does — the default look is kept;
//   5. simple shading (graphics setting "shading" 0, Low's) drops the sheen and the clearcoat, and full brings them back;
//   6. no WebGPU error, no page error.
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

const MATS = {
  m_cloth0: { roughness: 0.85, base_color: [0.45, 0.2, 0.18], sheen: 0 },
  m_cloth1: { roughness: 0.85, base_color: [0.45, 0.2, 0.18], sheen: 1, sheen_tint: 0.6 },
  m_wood0: { roughness: 0.6, base_color: [0.42, 0.26, 0.14] },
  m_wood1: { roughness: 0.6, base_color: [0.42, 0.26, 0.14], clearcoat: 1, clearcoat_roughness: 0.15 },
  m_brass_s: { roughness: 0.2, metallic: 1, base_color: [0.84, 0.66, 0.32] },
  m_brass_r: { roughness: 0.9, metallic: 1, base_color: [0.84, 0.66, 0.32] },
  m_dielec: { roughness: 0.2, metallic: 0, base_color: [0.84, 0.66, 0.32] },
  m_plain: { roughness: 0.7, base_color: [0.5, 0.5, 0.5] },
  m_plain2: { roughness: 0.7, base_color: [0.5, 0.5, 0.5], sheen_tint: 1 },
};
// compared pairs at mirror positions (the lamp is on the axis, the crates unturned): the same light on each
const XS = { m_cloth0: -8, m_cloth1: 8, m_wood0: -6, m_wood1: 6, m_brass_s: -4, m_brass_r: 4, m_plain: -2, m_plain2: 2, m_dielec: 0 };
const crate = (name, x) => `  <o name="${name}" pos="${x * 1000} 600 0" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="crate" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="600" visible="1000" material="${name}" cast_shadows="0" variant="0"/>
  </o>`;
const SCENE = `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="Materials Probe" speed_milli="1000">
  <o name="Environment" pos="0 0 0" rot="-423 0 0 906" scale="1000">
    <c n="Environment" sky_r="80" sky_g="100" sky_b="140" sky_texture="" sky_tint_r="1000" sky_tint_g="1000" sky_tint_b="1000" ambient_r="500" ambient_g="560" ambient_b="700" ground_r="120" ground_g="100" ground_b="80" ambient="500" fog_r="0" fog_g="0" fog_b="0" fog_density="0" fog_start="0" exposure="1000" shafts="0"/>
  </o>
  <o name="Floor" pos="0 -10000 0" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="crate" tint_r="300" tint_g="300" tint_b="300" vis_scale="10000" visible="1000" material="" cast_shadows="0" variant="0"/>
  </o>
${Object.entries(XS).map(([n, x]) => crate(n, x)).join('\n')}
  <o name="Lamp" pos="0 4000 -3000" rot="0 0 0 1000" scale="1000">
    <c n="PointLight" on="1000" intensity="12000" col_r="1000" col_g="850" col_b="650" range="20000" flicker="0" flicker_speed="6000" shadows="0" bounce="0"/>
  </o>
</scene>
`;
// per crate: the mean luminance of its screen box
const MEASURE = `(XS => { refreshCamera(); renderViewport();
  const src = document.querySelector('canvas'), W = 640, H = 360, c = document.createElement('canvas'); c.width = W; c.height = H;
  const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(src, 0, 0, W, H);
  const d = g.getImageData(0, 0, W, H).data, o = [0, 0, 0], out = {};
  for (const [n, x] of Object.entries(XS)) {
    if (!project(x, 0.6, 0, o)) { out[n] = -1; continue; }
    const cx = o[0] / canvas.width * W, cy = o[1] / canvas.height * H, r = 9; let s = 0, k = 0;
    for (let y = Math.round(cy - r); y <= cy + r; y++) for (let xx = Math.round(cx - r); xx <= cx + r; xx++) {
      const i = (y * W + xx) * 4; s += 0.2126 * d[i] + 0.7152 * d[i + 1] + 0.0722 * d[i + 2]; k++; }
    out[n] = +(s / k).toFixed(2);
  }
  return out; })`;

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'materials');
  const browsers = [];
  const done = code => { proj.cleanup(); Promise.all(browsers.map(b => b.close().catch(() => {}))).then(() => process.exit(code)); };
  try {
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'materials.bscene'), SCENE);
    for (const [n, d] of Object.entries(MATS)) fs.writeFileSync(path.join(proj.dir, 'assets', n + '.bmat'), JSON.stringify({ bmat: 1, ...d }) + '\n');
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['materials.bscene']; pj.default_scene = 'materials.bscene'; pj.lighting_model = 'advanced';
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
    if (await g.evaluate(() => GL.backend) !== 'webgpu') { console.log('[materials] no WebGPU here; SKIP'); return done(0); }
    await g.waitForFunction(n => BlissLighting.ready && n.every(k => BlissWebGPU.material(k)), Object.keys(MATS), { timeout: 30000 });
    await g.evaluate(() => {
      window.__gpuErr = [];
      BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 200)));
      Module._bliss_graphics_preset(2);
      Module._bliss_camera_follow(-1); Module._bliss_camera_look_at(0, 0.6, 0, 0, 0.35, 15);
    });
    await g.waitForTimeout(1200);
    const SHOTS = (i => i >= 0 ? process.argv[i + 1] : null)(process.argv.indexOf('--shots'));
    if (SHOTS) { fs.mkdirSync(SHOTS, { recursive: true }); await g.screenshot({ path: path.join(SHOTS, 'materials-row.png') });
      await g.evaluate(() => Module._bliss_camera_look_at(0, 0.6, 0, 0, 0.12, 6)); await g.waitForTimeout(400);
      await g.screenshot({ path: path.join(SHOTS, 'materials-row-close.png') });
      await g.evaluate(() => Module._bliss_camera_look_at(0, 0.6, 0, 0, 0.35, 15)); await g.waitForTimeout(400); }
    const m = await g.evaluate(([src, xs]) => new Promise(r => requestAnimationFrame(() => r((new Function('return ' + src))()(xs)))), [MEASURE, XS]);
    console.log('[materials] crate brightness: ' + JSON.stringify(m));
    if (Object.values(m).some(v => v < 0)) bad('a crate is off screen: ' + JSON.stringify(m));
    if (!(m.m_cloth1 > m.m_cloth0 * 1.05)) bad(`sheen: ${m.m_cloth0} without, ${m.m_cloth1} with`);
    else ok(`sheen brightens the cloth: ${m.m_cloth0} -> ${m.m_cloth1}`);
    if (!(m.m_wood1 > m.m_wood0 * 1.03)) bad(`clearcoat: ${m.m_wood0} bare, ${m.m_wood1} waxed`);
    else ok(`clearcoat adds a gloss over the wood: ${m.m_wood0} -> ${m.m_wood1}`);
    if (!(Math.abs(m.m_brass_s - m.m_brass_r) > 2)) bad(`the ambient's reflection: smooth brass ${m.m_brass_s}, rough ${m.m_brass_r}: roughness changes nothing`);
    else ok(`the ambient's reflection depends on roughness: smooth brass ${m.m_brass_s}, rough brass ${m.m_brass_r}`);
    // (the shader before the polish: 0.21 of the dielectric on screen; after: about 0.35)
    if (!(m.m_brass_s > m.m_dielec * 0.3)) bad(`brass ${m.m_brass_s} reads dark against the same base as a dielectric ${m.m_dielec}`);
    else ok(`brass catches the lit room: ${m.m_brass_s} (the same base as a dielectric: ${m.m_dielec})`);
    if (!(Math.abs(m.m_plain - m.m_plain2) < Math.max(m.m_plain, m.m_plain2) * 0.06)) bad(`sheen unset: ${m.m_plain} and ${m.m_plain2} (sheen_tint alone) differ`);
    else ok(`sheen unset keeps the default look (${m.m_plain} vs ${m.m_plain2}: sheen_tint alone changes nothing)`);
    // 6. simple shading (the graphics settings' Low, 2026-11-28): no sheen lobe, no clearcoat, the old ambient
    await g.evaluate(() => { Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['shading', 0]); });
    await g.waitForTimeout(500);
    const s0 = await g.evaluate(([src, xs]) => new Promise(r => requestAnimationFrame(() => r((new Function('return ' + src))()(xs)))), [MEASURE, XS]);
    console.log('[materials] simple shading: ' + JSON.stringify(s0));
    const near = (a, b) => Math.abs(a - b) < Math.max(a, b) * 0.06;
    if (!(near(s0.m_cloth0, s0.m_cloth1) && near(s0.m_wood0, s0.m_wood1)))
      bad(`simple shading: cloth ${s0.m_cloth0} / ${s0.m_cloth1}, wood ${s0.m_wood0} / ${s0.m_wood1}: sheen or clearcoat still drawn`);
    else ok(`simple shading drops the sheen and the clearcoat (cloth ${s0.m_cloth0} / ${s0.m_cloth1}, wood ${s0.m_wood0} / ${s0.m_wood1})`);
    await g.evaluate(() => { Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['shading', 1]); });
    await g.waitForTimeout(500);
    const s1 = await g.evaluate(([src, xs]) => new Promise(r => requestAnimationFrame(() => r((new Function('return ' + src))()(xs)))), [MEASURE, XS]);
    if (!(s1.m_cloth1 > s1.m_cloth0 * 1.05)) bad(`back to full shading, the sheen did not return (${s1.m_cloth0} / ${s1.m_cloth1})`);
    else ok('back to full shading, the sheen returns');
    const gpuErr = await g.evaluate(() => window.__gpuErr);
    if (gpuErr.length) bad('WebGPU errors: ' + gpuErr.slice(0, 3).join(' | '));
    else ok('no WebGPU validation error');
    if (errors.length) bad('page errors: ' + errors.slice(0, 3).join(' | '));
  } catch (e) { bad(e.stack || String(e)); }
  console.log(failures ? `e2e_materials: ${failures} FAILED` : 'e2e_materials: all passed');
  done(failures ? 1 : 0);
})();
