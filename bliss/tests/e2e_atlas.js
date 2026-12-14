#!/usr/bin/env node
// MATERIAL ATLASES (2026-11-26, docs/lighting.md ▸ Atlases) under a real browser, real WebGPU.
//
//   BLISS_PORT=8312 BLISS_CHROMIUM=<edge> node tests/e2e_atlas.js [--shots dir]
//
// A material whose two base layers are each a 4 x 4 atlas (tests/fixtures/make_atlas_pngs.py:
// every tile one solid colour) and `"atlas": [4, 4], "atlas_pad": 8`. Seven crates share it, each
// with its own MeshRenderer.variant, in one row; variant v must draw tile v % 16 of layer v / 16.
//   1. the editor: every crate shows its tile's colour (variants 0, 5, 10, 15 in layer 0 and 16,
//      21, 31 in layer 1); the seven are ONE draw command; the material editor shows the atlas
//      (columns, rows, padding); BLEED: two more crates show variant 5 (red, its neighbours
//      green) with the UVs tiled 64 times, so the sampler wants a coarse mip: with the padding
//      the mip is capped and the crate stays red; the negative control, the same atlas with no
//      padding, turns toward green;
//   2. published, in /game.html: the same colours.
'use strict';
const fs = require('fs');
const path = require('path');
const { execFileSync } = require('child_process');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');
const { projectOpened } = require('./lib/open_project.js');
const { settle, pinGraphics } = require('./lib/settle.js');

const GPU_ARGS = ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'];
const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const SHOTS = arg('shots', null);
let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };

// the variants in the row and the colour each must show (chromaticity: r g b over their sum)
const ROW = [[0, 'white', [1, 1, 1]], [5, 'red', [1, 0, 0]], [10, 'green', [0, 1, 0]], [15, 'blue', [0, 0, 1]],
             [16, 'yellow', [1, 1, 0]], [21, 'cyan', [0, 1, 1]], [31, 'magenta', [1, 0, 1]]];
const X0 = -2.7, DX = 0.9;
const crate = (name, x, y, mat, v, scale = 350) => `  <o name="${name}" pos="${Math.round(x * 1000)} ${Math.round(y * 1000)} 0" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="crate" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="${scale}" visible="1000" material="${mat}" cast_shadows="0" variant="${v * 1000}"/>
  </o>`;
const SCENE = `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="Atlas Probe" speed_milli="1000">
  <o name="Environment" pos="0 0 0" rot="-259 0 0 966" scale="1000">
    <c n="Environment" sky_r="10" sky_g="10" sky_b="14" sky_texture="" sky_tint_r="1000" sky_tint_g="1000" sky_tint_b="1000" ambient_r="1000" ambient_g="1000" ambient_b="1000" ground_r="1000" ground_g="1000" ground_b="1000" ambient="900" fog_r="0" fog_g="0" fog_b="0" fog_density="0" fog_start="0" exposure="1000" shafts="0"/>
    <c n="Light" on="1000" intensity="1200" col_r="1000" col_g="1000" col_b="1000" shadows="0" shadow_distance="30000"/>
  </o>
${ROW.map(([v], k) => crate('Book ' + v, X0 + k * DX, 0.6, 'atlas_covers', v)).join('\n')}
${crate('Far padded', -0.9, 1.75, 'atlas_tiled_pad', 5, 450)}
${crate('Far unpadded', 0.9, 1.75, 'atlas_tiled_nopad', 5, 450)}
</scene>
`;
const MATS = {
  atlas_covers: { base_maps: ['atlas_l0.png', 'atlas_l1.png'], atlas: [4, 4], atlas_pad: 8 },
  atlas_tiled_pad: { base_maps: ['atlas_l0.png', 'atlas_l1.png'], atlas: [4, 4], atlas_pad: 8, uv_scale: [64, 64] },
  atlas_tiled_nopad: { base_maps: ['atlas_l0.png', 'atlas_l1.png'], atlas: [4, 4], atlas_pad: 0, uv_scale: [64, 64] },
};

// in the page: draw, then each named object's colour (the mean of a small box at its centre)
const READ = `(({ canvasId, render, names }) => {
  const draw = render === 'renderGL' ? () => renderGL() : () => renderViewport();
  for (let i = 0; i < 4; i++) { Module._bliss_frame(1000 / 60); draw(); }
  refreshCamera();
  const src = document.getElementById(canvasId), W = src.width, H = src.height, c = document.createElement('canvas');
  c.width = W; c.height = H;
  const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(src, 0, 0);
  const out = {};
  const MR = Module.ccall('bliss_comp_find', 'number', ['string'], ['MeshRenderer']);
  for (let i = 0; i < Module._bliss_comp_count(MR); i++) {
    const e = Module._bliss_comp_instance_entity(MR, i);
    const nm = Module.UTF8ToString(Module._bliss_object_name(e));
    if (!names.includes(nm)) continue;
    const p = [0, 1, 2].map(k => Module._bliss_object_get_pos_milli(e, k) / 1000);
    const cx = VP[0] * p[0] + VP[4] * p[1] + VP[8] * p[2] + VP[12], cy = VP[1] * p[0] + VP[5] * p[1] + VP[9] * p[2] + VP[13];
    const w = VP[3] * p[0] + VP[7] * p[1] + VP[11] * p[2] + VP[15];
    const x = Math.round((cx / w * 0.5 + 0.5) * W), y = Math.round((0.5 - cy / w * 0.5) * H);
    const d = g.getImageData(x - 4, y - 4, 9, 9).data;
    let r = 0, gg = 0, b = 0;
    for (let k = 0; k < d.length; k += 4) { r += d[k]; gg += d[k + 1]; b += d[k + 2]; }
    const n = d.length / 4;
    out[nm] = [r / n, gg / n, b / n];
  }
  return out;
})`;
const readIn = (pg, o) => pg.evaluate(([src, o]) => new Promise(r =>
  requestAnimationFrame(() => r((new Function('return ' + src))()(o)))), [READ, o]);
const fmt = c => c ? c.map(v => v.toFixed(0)).join(' ') : 'none';
function checkRow(label, C) {
  for (const [v, name, want] of ROW) {
    const got = C['Book ' + v];
    // its "on" channels well above its "off" ones (lighting adds some white); white: all close
    const on = got ? got.filter((_, k) => want[k]) : [], off = got ? got.filter((_, k) => !want[k]) : [];
    const good = got && Math.min(...on) > 120 && (off.length ? Math.min(...on) > 2.5 * Math.max(...off)
                                                              : Math.max(...on) < 1.15 * Math.min(...on));
    if (!good)
      bad(`${label}: variant ${v} (layer ${v >> 4}, tile ${v % 16}) reads rgb ${fmt(got)} — want ${name}`);
    else ok(`${label}: variant ${v} (layer ${v >> 4}, tile ${v % 16}) is ${name} (rgb ${fmt(got)})`);
  }
}
const redness = c => c[0] / Math.max(1, c[1] + c[2]);

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'atlas');
  const browsers = [];
  const done = code => { proj.cleanup(); Promise.all(browsers.map(b => b.close().catch(() => {}))).then(() => process.exit(code)); };
  try {
    const assets = path.join(proj.dir, 'assets');
    execFileSync(process.env.PYTHON || 'python', [path.join(__dirname, 'fixtures', 'make_atlas_pngs.py'), assets], { stdio: 'ignore' });
    for (const [n, m] of Object.entries(MATS))
      fs.writeFileSync(path.join(assets, n + '.bmat'), JSON.stringify({ bmat: 1, base_color: [1, 1, 1], roughness: 0.9, metallic: 0, ...m }, null, 2) + '\n');
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'atlas.bscene'), SCENE);
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['atlas.bscene']; pj.default_scene = 'atlas.bscene';
    fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');

    const browser = await chromium.launch({ executablePath: require('./chromium_path.js'), args: GPU_ARGS });
    browsers.push(browser);
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 }, deviceScaleFactor: 1 });
    await login(ctx.request);
    const page = await ctx.newPage();
    const errors = [];
    page.on('pageerror', e => errors.push('pageerror: ' + e.message));
    page.on('console', m => { if (m.type() === 'error' && !/Failed to load resource/.test(m.text())) errors.push('console: ' + m.text()); });

    // ---- 1. the editor ----
    await page.goto(BASE + '/editor.html');
    await page.waitForSelector(`[data-open="${proj.name}"]`, { timeout: 30000 });
    await page.click(`[data-open="${proj.name}"]`);
    await projectOpened(page, 'Atlas Probe');
    await page.waitForFunction(() => GL.backend === 'webgpu' || GL.backend === 'webgl2', null, { timeout: 30000 });
    if (await page.evaluate(() => GL.backend) !== 'webgpu') { console.log('[atlas] no WebGPU here; SKIP'); return done(0); }
    if (await page.evaluate(() => BlissLighting.model) !== 'advanced') bad('the project did not open on the advanced model');
    const names = [...ROW.map(([v]) => 'Book ' + v), 'Far padded', 'Far unpadded'];
    await page.evaluate(() => {
      document.body.classList.add('gamemode'); Module._bliss_select_clear(); pollSelection(true);
      Module._bliss_set_authoring(0); resize();
      window.__gpuErr = [];
      BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 200)));
      Module._bliss_camera_look_at(0, 1.0, 0, Math.PI, 0.05, 5.2);
    });
    // every material's two layers in
    await page.waitForFunction(() => ['atlas_covers', 'atlas_tiled_pad', 'atlas_tiled_nopad'].every(n => {
      const m = BlissWebGPU.material(n); return m && m.layers && m.layers.base === 2 && m.tex && m.tex.base; }),
      null, { timeout: 30000, polling: 100 }).catch(() => {});
    const C = await readIn(page, { canvasId: 'glview', render: 'renderGL', names });
    if (SHOTS) { fs.mkdirSync(SHOTS, { recursive: true }); await page.screenshot({ path: path.join(SHOTS, 'atlas-editor.png') }); }
    checkRow('editor', C);
    // ONE draw: the seven share one (mesh, material) command
    const cmd = await page.evaluate(() => {
      const dl = Module._bliss_render_draw_list() >> 2, dm = Module._bliss_render_draw_materials() >> 2, H = Module.HEAP32;
      const want = Module.ccall('bliss_table_add_str', 'number', ['string'], ['atlas_covers']);
      const cmds = []; for (let c = 0; c < H[dl]; c++) if (H[dm + c] === want) cmds.push(H[dl + 3 + c * 3]);
      return cmds;
    });
    if (cmd.length !== 1 || cmd[0] !== ROW.length) bad(`the atlas material draws as ${cmd.length} commands (${cmd}) — want one of ${ROW.length}`);
    else ok(`the seven crates are one draw command (${cmd[0]} instances, one material)`);
    // BLEED: the UVs tiled 64 times want a coarse mip
    const fp = C['Far padded'], fn = C['Far unpadded'];
    if (!(fp && redness(fp) > 2.5)) bad(`with 8 texels of padding the tiled crate reads rgb ${fmt(fp)} — want it red (its tile)`);
    else ok(`with 8 texels of padding the tiled crate stays red (rgb ${fmt(fp)}): the mip is capped inside the tile`);
    if (!(fn && redness(fn) < 0.6 * redness(fp))) bad(`the unpadded control reads rgb ${fmt(fn)} — want its red pulled toward the green neighbours`);
    else ok(`negative control: with no padding the same crate bleeds toward its neighbours (rgb ${fmt(fn)})`);
    // the material editor shows the atlas
    const ed = await page.evaluate(() => {
      const a = assetItems.find(x => x.type === 'material' && x.name === 'atlas_covers');
      if (!a) return null;
      openMaterialEditor(a);
      const v = Array.from(document.querySelectorAll('#mat-body .matatlas')).map(i => +i.value);
      $('mat-backdrop').hidden = true;
      return v;
    });
    if (!ed || ed.join() !== '4,4,8') bad(`the material editor's atlas fields read ${JSON.stringify(ed)} — want 4, 4, 8`);
    else ok('the material editor shows the atlas: 4 columns, 4 rows, 8 texels of padding');
    const gpuErr = await page.evaluate(() => window.__gpuErr);
    if (gpuErr.length) bad('WebGPU errors: ' + gpuErr.slice(0, 3).join(' | '));
    else ok('no WebGPU validation error in any frame');
    if (errors.length) bad('page errors: ' + errors.slice(0, 3).join(' | '));
    await page.close();

    // ---- 2. published, the player page ----
    const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: proj.name }, timeout: 300000 });
    if (!pub.ok()) { bad('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300)); return done(1); }
    const g = await ctx.newPage();
    const gErrors = [];
    g.on('pageerror', e => gErrors.push(e.message));
    await g.goto(BASE + '/game.html?gfxbench=0&nolock=1');            // no benchmark mid-test, no real pointer lock
    await g.waitForFunction(() => typeof Module !== 'undefined' && Module._bliss_current_tick && Module._bliss_current_tick() > 2
      && typeof BlissWebGPU !== 'undefined' && BlissWebGPU.ready && BlissWebGPU.material('atlas_covers')
      && BlissWebGPU.material('atlas_covers').layers && BlissWebGPU.material('atlas_covers').layers.base === 2,
      null, { timeout: 60000, polling: 100 }).catch(() => {});
    await pinGraphics(g);                                               // one preset, dynamic resolution off (lib/settle.js)
    await g.evaluate(() => Module._bliss_camera_look_at(0, 1.0, 0, Math.PI, 0.05, 5.2));
    const gst = await settle(g, { min: 6 });                           // shadows and exposure caught up, not a fixed wait
    if (!gst.settled) bad(`the player page's picture did not settle (${gst.frames} frames, still moving by ${gst.diff})`);
    const canvasId = await g.evaluate(() => { const c = document.querySelector('canvas'); if (!c.id) c.id = 'bliss_game_canvas'; return c.id; });
    const G = await readIn(g, { canvasId, render: 'renderViewport', names });
    if (SHOTS) await g.screenshot({ path: path.join(SHOTS, 'atlas-game.png') });
    checkRow('player page', G);
    if (gErrors.length) bad('player page errors: ' + gErrors.slice(0, 3).join(' | '));
  } catch (e) {
    bad(e.stack || String(e));
  }
  console.log(failures ? `e2e_atlas: ${failures} FAILED` : 'e2e_atlas: all passed');
  done(failures ? 1 : 0);
})();
