#!/usr/bin/env node
// MATERIAL REGIONS (2026-11-28, docs/lighting.md ▸ Material regions), on the published player page in Edge.
// One mesh, a card of three strips: U 0..1 (the body), 1..2 (region 1), 2..3 (region 2). The body
// material names two region materials; each region's look is chosen per object by MeshRenderer.variant2 /
// variant3 (here: per-variant emissive colours, so the strips read as clean colours).
//   1. card A (variant2 0, variant3 1): the body draws the body's green, region 1 its variant 0 (red),
//      region 2 its variant 1 (cyan);
//   2. card B (variant2 1, variant3 -1): region 1 draws its variant 1 (blue); region 2, with none, keeps
//      the body's look;
//   3. card C, a material with no regions: all three strips draw the body (U past 1 means nothing);
//   4. A and B share one draw bucket (the regions ride the instance record, not the material);
//   5. the fields are on MeshRenderer (variant2 / variant3, -1 by default);
//   6. no WebGPU error, no page error;
//   7. on WebGL2 (the simple model) the region faces are left out, and card C keeps all of its own.
//   BLISS_PORT=8312 node tests/e2e_regions.js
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

const DARK = [0.03, 0.03, 0.03];
const MATS = {
  r_body: { base_color: [0.15, 0.6, 0.15], roughness: 1, regions: ['r_band', 'r_plate'] },
  r_plain: { base_color: [0.15, 0.6, 0.15], roughness: 1 },
  r_band: { base_color: DARK, roughness: 1, emissive_variants: [[1, 0, 0, 1.5], [0, 0, 1, 1.5]] },
  r_plate: { base_color: DARK, roughness: 1, emissive_variants: [[1, 1, 0, 1.5], [0, 1, 1, 1.5]] },
};
// a card 3 wide, 1 high, facing +Z (drawn double-sided): strip k has U in [k, k + 1)
function cardMesh() {
  const v = [], idx = [];
  for (let k = 0; k < 3; k++) {
    const x0 = -1.5 + k, x1 = x0 + 1, u0 = k + 0.02, u1 = k + 0.98, b = v.length / 8;
    v.push(x0, 0, 0, 0, 0, 1, u0, 1, x1, 0, 0, 0, 0, 1, u1, 1, x1, 1, 0, 0, 0, 1, u1, 0, x0, 1, 0, 0, 0, 1, u0, 0);
    idx.push(b, b + 1, b + 2, b, b + 2, b + 3);
  }
  const vc = v.length / 8, ic = idx.length;
  const buf = Buffer.alloc(20 + vc * 32 + ic * 2 + (ic % 2 ? 2 : 0));
  buf.write('BMSH', 0, 'latin1'); buf.writeUInt32LE(1, 4); buf.writeUInt32LE(vc, 8); buf.writeUInt32LE(ic, 12); buf.writeUInt32LE(0, 16);
  v.forEach((f, i) => buf.writeFloatLE(f, 20 + i * 4));
  idx.forEach((n, i) => buf.writeUInt16LE(n, 20 + vc * 32 + i * 2));
  return buf;
}
const CARDS = { A: [-4, 'r_body', 0, 1000], B: [0, 'r_body', 1000, -1000], C: [4, 'r_plain', 0, 1000] };
const card = (n, [x, mat, v2, v3]) => `  <o name="Card ${n}" pos="${x * 1000} 600 0" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="regioncard" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="1000" visible="1000" material="${mat}" cast_shadows="0" variant="0" variant2="${v2}" variant3="${v3}"/>
  </o>`;
const SCENE = `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="Regions Probe" speed_milli="1000">
  <o name="Environment" pos="0 0 0" rot="-423 0 0 906" scale="1000">
    <c n="Environment" sky_r="80" sky_g="100" sky_b="140" sky_texture="" sky_tint_r="1000" sky_tint_g="1000" sky_tint_b="1000" ambient_r="600" ambient_g="600" ambient_b="600" ground_r="400" ground_g="400" ground_b="400" ambient="800" fog_r="0" fog_g="0" fog_b="0" fog_density="0" fog_start="0" exposure="1000" shafts="0"/>
  </o>
${Object.entries(CARDS).map(([n, c]) => card(n, c)).join('\n')}
</scene>
`;
// each strip's mean colour (0..255) at its centre: card x + (-1, 0, 1), height 0.5 above the card's foot
const MEASURE = `(CX => { Module._bliss_camera_look_at(0, 1.1, 0, Math.PI, 0, 9); refreshCamera(); renderViewport();
  const src = document.querySelector('canvas'), W = 640, H = 360, c = document.createElement('canvas'); c.width = W; c.height = H;
  const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(src, 0, 0, W, H);
  const d = g.getImageData(0, 0, W, H).data, o = [0, 0, 0], out = {};
  for (const [n, x] of Object.entries(CX)) for (let s = 0; s < 3; s++) {
    if (!project(x - 1 + s, 1.1, 0, o)) { out[n + s] = null; continue; }
    const cx = o[0] / canvas.width * W, cy = o[1] / canvas.height * H, r = 4, m = [0, 0, 0]; let k = 0;
    for (let y = Math.round(cy - r); y <= cy + r; y++) for (let xx = Math.round(cx - r); xx <= cx + r; xx++) {
      const i = (y * W + xx) * 4; m[0] += d[i]; m[1] += d[i + 1]; m[2] += d[i + 2]; k++; }
    out[n + s] = m.map(v => Math.round(v / k));
  }
  return out; })`;

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'regions');
  const browsers = [];
  const done = code => { proj.cleanup(); Promise.all(browsers.map(b => b.close().catch(() => {}))).then(() => process.exit(code)); };
  try {
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'regions.bscene'), SCENE);
    fs.writeFileSync(path.join(proj.dir, 'assets', 'regioncard.bmesh'), cardMesh());
    for (const [n, d] of Object.entries(MATS)) fs.writeFileSync(path.join(proj.dir, 'assets', n + '.bmat'), JSON.stringify({ bmat: 1, ...d }) + '\n');
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['regions.bscene']; pj.default_scene = 'regions.bscene'; pj.lighting_model = 'advanced';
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
    if (await g.evaluate(() => GL.backend) !== 'webgpu') { console.log('[regions] no WebGPU here; SKIP'); return done(0); }
    await g.waitForFunction(n => BlissLighting.ready && n.every(k => BlissWebGPU.material(k)) && meshIds.regioncard !== undefined,
      Object.keys(MATS), { timeout: 30000 });
    await g.evaluate(() => { window.__gpuErr = []; BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 200))); });
    // the camera square on to the cards, 9 m back (the scene has no Camera of its own)
    await g.evaluate(() => { Module._bliss_set_camera_clip(0.05, 100); Module._bliss_camera_look_at(0, 1.1, 0, Math.PI, 0, 9); });
    await g.waitForTimeout(1500);
    const CX = Object.fromEntries(Object.entries(CARDS).map(([n, c]) => [n, c[0]]));
    const m = await g.evaluate(([src, cx]) => new Promise(r => requestAnimationFrame(() => r((new Function('return ' + src))()(cx)))), [MEASURE, CX]);
    console.log('[regions] ' + JSON.stringify(m));
    if (Object.values(m).some(v => !v)) { bad('a strip is off screen: ' + JSON.stringify(m)); return done(1); }
    const red = c => c[0] > 2 * c[1] && c[0] > 2 * c[2], blue = c => c[2] > 2 * c[0] && c[2] > 2 * c[1];
    const green = c => c[1] > 1.6 * c[0] && c[1] > 1.6 * c[2];
    const cyan = c => c[1] > 2 * c[0] && c[2] > 2 * c[0];
    const near = (a, b) => a.every((v, k) => Math.abs(v - b[k]) <= Math.max(10, 0.12 * Math.max(v, b[k])));
    // 1
    if (!(green(m.A0) && red(m.A1) && cyan(m.A2))) bad(`card A: body ${m.A0}, region 1 ${m.A1}, region 2 ${m.A2}; want green, red, cyan`);
    else ok(`card A: the body green ${m.A0}, region 1 at variant 0 red ${m.A1}, region 2 at variant 1 cyan ${m.A2}`);
    // 2
    if (!(green(m.B0) && blue(m.B1) && near(m.B2, m.B0))) bad(`card B: body ${m.B0}, region 1 ${m.B1}, region 2 ${m.B2}; want green, blue, the body`);
    else ok(`card B: region 1 at variant 1 blue ${m.B1}; region 2 with none keeps the body's look (${m.B2} ≈ ${m.B0})`);
    // 3
    if (!(green(m.C0) && near(m.C1, m.C0) && near(m.C2, m.C0))) bad(`card C (no regions): ${m.C0} ${m.C1} ${m.C2}; want the body on all three`);
    else ok(`a material with no regions draws the body across U 0..3 (${m.C0} ${m.C1} ${m.C2})`);
    // 4 and 5
    const S = await g.evaluate(() => {
      const MR = Module.ccall('bliss_comp_find', 'number', ['string'], ['MeshRenderer']);
      const schema = JSON.parse(UTF8ToString(Module._bliss_components_json()));
      const list = schema.components || schema;
      const def = list.find(t => t.name === 'MeshRenderer');
      const fields = def ? def.fields.map(f => f.name || f) : [];
      Module._bliss_render_instances();
      const dl = Module._bliss_render_draw_list() >> 2, H = Module.HEAP32, n = H[dl], mats = Module._bliss_render_draw_materials() >> 2;
      const str = i => UTF8ToString(Module._bliss_table_str(i));
      const buckets = [];
      for (let c = 0; c < n; c++) buckets.push({ mesh: str(H[dl + 1 + c * 3]), mat: str(H[mats + c]), count: H[dl + 3 + c * 3] });
      return { fields, buckets, gpuErr: window.__gpuErr };
    });
    const body = S.buckets.filter(b => b.mesh === 'regioncard' && b.mat === 'r_body');
    if (!(body.length === 1 && body[0].count === 2)) bad('cards A and B: ' + JSON.stringify(body) + '; want one bucket of two');
    else ok('cards A and B (different region variants) are one bucket, one instanced draw');
    if (!(S.fields.includes('variant2') && S.fields.includes('variant3'))) bad('MeshRenderer fields: ' + S.fields.join(', '));
    else ok('MeshRenderer carries variant2 and variant3');
    // 6
    if (S.gpuErr.length) bad('WebGPU errors: ' + S.gpuErr.slice(0, 3).join(' | '));
    else ok('no WebGPU validation error');
    if (errors.length) bad('page errors: ' + errors.slice(0, 3).join(' | '));
    else ok('no page error');
    // 7. WebGL2 (the simple model): the region faces are left out, and a material without regions keeps all its faces
    {
      const w = await ctx.newPage();
      const errs = [];
      w.on('pageerror', e => errs.push(e.message));
      await w.goto(BASE + '/game.html?gfxbench=0&nolock=1&gpu=webgl2');
      await w.waitForFunction(() => typeof Module !== 'undefined' && Module._bliss_current_tick && Module._bliss_current_tick() > 2 &&
        typeof GL !== 'undefined' && GL.backend === 'webgl2' && meshIds.regioncard !== undefined && STREAM.defs.has('r_body') && STREAM.defs.has('r_plain'),
        null, { timeout: 60000, polling: 100 });
      await w.evaluate(() => { Module._bliss_set_camera_clip(0.05, 100); });
      // read from the scene itself, before bloom: a bright strip's glow lies over its neighbours in the finished picture
      const look = () => w.evaluate(cx => new Promise(r => requestAnimationFrame(() => {
        Module._bliss_camera_look_at(0, 1.1, 0, Math.PI, 0, 9); refreshCamera(); renderViewport();
        const gl = GL.gl, o = [0, 0, 0], px = new Uint8Array(4), out = {};
        gl.bindFramebuffer(gl.FRAMEBUFFER, GL.scene.fbo);
        for (const [n, x] of Object.entries(cx)) for (let k = 0; k < 3; k++) {
          project(x - 1 + k, 1.1, 0, o);
          gl.readPixels(Math.round(o[0] / canvas.width * GL.scene.w), Math.round((1 - o[1] / canvas.height) * GL.scene.h), 1, 1, gl.RGBA, gl.UNSIGNED_BYTE, px);
          out[n + k] = [px[0], px[1], px[2]];
        }
        gl.bindFramebuffer(gl.FRAMEBUFFER, null);
        r(out);
      })), CX);
      const s = await look();
      // the same view with no cards: what is behind each strip
      await w.evaluate(() => { GL.meshes[meshIds.regioncard].count = 0; });
      const sky = await look();
      console.log('[regions] webgl2 ' + JSON.stringify(s) + ', behind them ' + JSON.stringify(sky));
      const seen = k => !s[k].every((v, i) => Math.abs(v - sky[k][i]) <= 2);
      const drawn = Object.keys(s).filter(seen).join(' ');
      if (drawn !== 'A0 B0 C0 C1 C2') bad(`WebGL2: the strips drawn are ${drawn}; want the bodies of A and B, and all of C (no regions)`);
      else ok(`WebGL2: the strips drawn are ${drawn}: region faces are left out, and a material without regions keeps all of its own`);
      if (errs.length) bad('WebGL2 page errors: ' + errs.slice(0, 3).join(' | '));
      await w.close();
    }
    if (process.argv.includes('--shot')) await g.screenshot({ path: path.join(__dirname, '..', 'build', 'e2e-img', 'regions.png') });
  } catch (e) { bad(e.stack || String(e)); }
  console.log(failures ? `e2e_regions: ${failures} FAILED` : 'e2e_regions: all passed');
  done(failures ? 1 : 0);
})();
