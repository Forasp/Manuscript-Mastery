#!/usr/bin/env node
// GLASS (2026-11-28, docs/lighting.md ▸ Glass), on the published player page in Edge.
// Four green cards (emissive: a fixed colour), each behind something, the camera square on:
//   1. card A behind a CLEAR pane (opacity 0.12) reads as the bare card D does: you see through it;
//   2. card B behind the same pane with no opacity (an opaque material): hidden, as before;
//   3. card C behind two half-opacity panes, a red one in front of a blue one, listed near-first
//      (the order a naive draw would take): sorted far to near, the red one composes over the blue;
//   4. on Low (simple shading) the clear pane is left out (card A reads exactly as card D) while the
//      half-opacity panes still draw; the renderer counts its glass instances;
//   5. particles and glass: a cloud of white motes BEHIND a dark pane (0.85) is veiled by it, the same
//      emitter IN FRONT of one is not (particles behind the nearest pane draw before the glass);
//   6. no WebGPU error, no page error.
//   BLISS_PORT=8312 node tests/e2e_glass.js [--shot]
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
  g_card: { base_color: [0.02, 0.02, 0.02], emissive: [0.2, 1, 0.2], emissive_strength: 1, roughness: 1 },
  g_clear: { base_color: [1, 1, 1], roughness: 0.08, opacity: 0.12, cast_shadows: false },
  g_opaque: { base_color: [1, 1, 1], roughness: 0.08, cast_shadows: false },
  g_red: { base_color: [1, 0.08, 0.08], roughness: 0.6, opacity: 0.5, cast_shadows: false },
  g_blue: { base_color: [0.08, 0.08, 1], roughness: 0.6, opacity: 0.5, cast_shadows: false },
  g_dark: { base_color: [0.02, 0.02, 0.02], roughness: 1, opacity: 0.85, cast_shadows: false },
};
// a unit quad, 1.2 m square, centred, facing +Z (drawn double-sided)
function quad() {
  const h = 0.6, v = [-h, -h, 0, 0, 0, 1, 0, 1, h, -h, 0, 0, 0, 1, 1, 1, h, h, 0, 0, 0, 1, 1, 0, -h, h, 0, 0, 0, 1, 0, 0];
  const idx = [0, 1, 2, 0, 2, 3];
  const buf = Buffer.alloc(20 + 4 * 32 + 12 + 0);
  buf.write('BMSH', 0, 'latin1'); buf.writeUInt32LE(1, 4); buf.writeUInt32LE(4, 8); buf.writeUInt32LE(6, 12); buf.writeUInt32LE(0, 16);
  v.forEach((f, i) => buf.writeFloatLE(f, 20 + i * 4));
  idx.forEach((n, i) => buf.writeUInt16LE(n, 20 + 128 + i * 2));
  return buf;
}
const X = { A: -4.5, B: -1.5, C: 1.5, D: 4.5 };
const o = (name, x, z, mat) => `  <o name="${name}" pos="${x * 1000} 1100 ${z * 1000}" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="glassquad" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="1000" visible="1000" material="${mat}" cast_shadows="0" variant="0"/>
  </o>`;
const glow = (name, x, z) => `  <o name="${name}" pos="${x * 1000} 2600 ${z * 1000}" rot="0 0 0 1000" scale="1000">
    <c n="ParticleEmitter" on="1000" rate="6000000" lifetime="1500" speed="60" spread="180000" gravity="0" drag="0" turbulence="0" size="120" size_end="120" col_r="1000" col_g="1000" col_b="1000" col_end_r="1000" col_end_g="1000" col_end_b="1000" alpha="1000" alpha_end="1000" shape="0" extent="0" blend="0" lit="0" max="4096000" emissive="0"/>
  </o>`;
const SCENE = `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="Glass Probe" speed_milli="1000">
  <o name="Environment" pos="0 0 0" rot="-423 0 0 906" scale="1000">
    <c n="Environment" sky_r="80" sky_g="100" sky_b="140" sky_texture="" sky_tint_r="1000" sky_tint_g="1000" sky_tint_b="1000" ambient_r="600" ambient_g="600" ambient_b="600" ground_r="400" ground_g="400" ground_b="400" ambient="800" fog_r="0" fog_g="0" fog_b="0" fog_density="0" fog_start="0" exposure="1000" shafts="0"/>
  </o>
${Object.entries(X).map(([n, x]) => o('Card ' + n, x, 0, 'g_card')).join('\n')}
${o('Clear Pane', X.A, 1, 'g_clear')}
${o('Opaque Pane', X.B, 1, 'g_opaque')}
${o('Red Pane (near)', X.C, 2, 'g_red')}
${o('Blue Pane (far)', X.C, 1, 'g_blue')}
${o('Dark Pane E', -3, 1.2, 'g_dark').replace('1100 1200', '2600 1200')}
${o('Dark Pane F', 3, 1.2, 'g_dark').replace('1100 1200', '2600 1200')}
${glow('Glow E (behind)', -3, 0.5)}
${glow('Glow F (in front)', 3, 1.9)}
</scene>
`;
const MEASURE = `(XS => { refreshCamera(); renderViewport();
  const src = document.querySelector('canvas'), W = 640, H = 360, c = document.createElement('canvas'); c.width = W; c.height = H;
  const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(src, 0, 0, W, H);
  const d = g.getImageData(0, 0, W, H).data, p = [0, 0, 0], out = {};
  for (const [n, x] of Object.entries(XS)) {
    if (!project(x, 1.1, 0, p)) { out[n] = null; continue; }
    const cx = p[0] / canvas.width * W, cy = p[1] / canvas.height * H, r = 4, m = [0, 0, 0]; let k = 0;
    for (let y = Math.round(cy - r); y <= cy + r; y++) for (let xx = Math.round(cx - r); xx <= cx + r; xx++) {
      const i = (y * W + xx) * 4; m[0] += d[i]; m[1] += d[i + 1]; m[2] += d[i + 2]; k++; }
    out[n] = m.map(v => Math.round(v / k));
  }
  for (const [n, x, z] of [['E', -3, 0.5], ['F', 3, 1.9]]) {          // each cloud where it is
    if (!project(x, 2.6, z, p)) { out[n] = null; continue; }
    const cx = p[0] / canvas.width * W, cy = p[1] / canvas.height * H, r = 3, m = [0, 0, 0]; let k = 0;
    for (let y = Math.round(cy - r); y <= cy + r; y++) for (let xx = Math.round(cx - r); xx <= cx + r; xx++) {
      const i = (y * W + xx) * 4; m[0] += d[i]; m[1] += d[i + 1]; m[2] += d[i + 2]; k++; }
    out[n] = m.map(v => Math.round(v / k));
  }
  return { px: out, glass: BlissLighting.stats.glass }; })`;

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'glass');
  const browsers = [];
  const done = code => { proj.cleanup(); Promise.all(browsers.map(b => b.close().catch(() => {}))).then(() => process.exit(code)); };
  try {
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'glass.bscene'), SCENE);
    fs.writeFileSync(path.join(proj.dir, 'assets', 'glassquad.bmesh'), quad());
    for (const [n, d] of Object.entries(MATS)) fs.writeFileSync(path.join(proj.dir, 'assets', n + '.bmat'), JSON.stringify({ bmat: 1, ...d }) + '\n');
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['glass.bscene']; pj.default_scene = 'glass.bscene'; pj.lighting_model = 'advanced';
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
    if (await g.evaluate(() => GL.backend) !== 'webgpu') { console.log('[glass] no WebGPU here; SKIP'); return done(0); }
    await g.waitForFunction(n => BlissLighting.ready && n.every(k => BlissWebGPU.material(k)) && meshIds.glassquad !== undefined,
      Object.keys(MATS), { timeout: 30000 });
    await g.evaluate(() => { window.__gpuErr = []; BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 200)));
      Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['shading', 1]);
      Module._bliss_set_camera_clip(0.05, 100); Module._bliss_camera_look_at(0, 1.1, 0, Math.PI, 0, 9); });
    await g.waitForTimeout(2500);                                   // the glows fill
    const shoot = () => g.evaluate(([src, xs]) => new Promise(r => requestAnimationFrame(() => {
      Module._bliss_camera_look_at(0, 1.1, 0, Math.PI, 0, 9); r((new Function('return ' + src))()(xs)); })), [MEASURE, X]);
    const m = await shoot();
    console.log('[glass] full: ' + JSON.stringify(m));
    const P = m.px;
    if (Object.values(P).some(v => !v)) { bad('a card is off screen: ' + JSON.stringify(P)); return done(1); }
    const near = (a, b, t) => a.every((v, k) => Math.abs(v - b[k]) <= Math.max(14, t * Math.max(v, b[k])));
    // 1
    if (!(near(P.A, P.D, 0.3) && P.A[1] > 1.5 * P.A[0])) bad(`through the clear pane ${P.A}, bare card ${P.D}: want about the same green`);
    else ok(`through a clear pane (opacity 0.12) the card reads green ${P.A}, the bare card ${P.D}`);
    // 2
    if (!(Math.abs(P.B[0] - P.B[1]) < 40 && P.B[1] < P.D[1] * 0.9)) bad(`behind the opaque pane ${P.B}: want the pane's own grey, not the card's green`);
    else ok(`an opaque pane hides its card (${P.B})`);
    // 3
    if (!(P.C[0] > P.C[2] * 1.2)) bad(`the red pane in front of the blue one reads ${P.C}: want red over blue (sorted far to near)`);
    else ok(`two half-opacity panes compose far to near: the near red one over the far blue one (${P.C})`);
    if (m.glass !== 5) bad(`${m.glass} glass instances drawn, want 5`); else ok('the renderer drew 5 glass instances');
    // 5. particles and glass
    const lum = c => 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
    // 15% of the light through a 0.85 pane is about half the brightness on screen (the display's gamma)
    if (!(lum(P.F) > 150 && lum(P.E) < 0.7 * lum(P.F))) bad(`a glow behind a dark pane ${P.E}, in front of one ${P.F}: want the one behind veiled`);
    else ok(`a glow behind a dark pane is veiled by it (${P.E}), the one in front is not (${P.F})`);
    // 4. Low: simple shading leaves the clear pane out
    await g.evaluate(() => Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['shading', 0]));
    await g.waitForTimeout(800);
    const lo = await shoot();
    console.log('[glass] low: ' + JSON.stringify(lo));
    if (!(near(lo.px.A, lo.px.D, 0.04) && lo.glass === 4 && lo.px.C[0] > lo.px.C[2] * 1.2))
      bad(`Low: clear pane card ${lo.px.A} vs bare ${lo.px.D}, ${lo.glass} glass drawn, panes ${lo.px.C}`);
    else ok(`Low (simple shading) leaves the clear pane out (${lo.px.A} = ${lo.px.D}) and draws the two tinted panes`);
    await g.evaluate(() => Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['shading', 1]));
    // 5
    const gpuErr = await g.evaluate(() => window.__gpuErr);
    if (gpuErr.length) bad('WebGPU errors: ' + gpuErr.slice(0, 3).join(' | ')); else ok('no WebGPU validation error');
    if (errors.length) bad('page errors: ' + errors.slice(0, 3).join(' | ')); else ok('no page error');
    if (process.argv.includes('--shot')) await g.screenshot({ path: path.join(__dirname, '..', 'build', 'e2e-img', 'glass.png') });
  } catch (e) { bad(e.stack || String(e)); }
  console.log(failures ? `e2e_glass: ${failures} FAILED` : 'e2e_glass: all passed');
  done(failures ? 1 : 0);
})();
