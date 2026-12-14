#!/usr/bin/env node
// PAPER-LIGHT (2026-11-28, docs/lighting.md ▸ Emissive from the sky) under a real browser, real WebGPU.
//
//   BLISS_PORT=8312 BLISS_CHROMIUM=<edge> node tests/e2e_paperlight.js [--shots dir]
//
// Two glowing panes (crates with an emissive material) under an Atmosphere with a pale noon sky,
// a warm dusk and a dark midnight. The WINDOW pane's .bmat says "emissive_sky": 1, the LAMP pane's
// nothing. The same frame callback draws the scene at noon, at dusk and at midnight (the hour set
// the way a game sets it, bliss_atmosphere_set):
//   1. the window pane follows the sky: bright at noon, warm (red over blue) at dusk, a faint
//      glimmer at midnight;
//   2. negative control: the lamp pane glows the same at every hour;
//   3. published, in /game.html: the same.
'use strict';
const fs = require('fs');
const path = require('path');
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

const key = (name, t, sky) => `    <o name="${name}" pos="0 0 0" rot="0 0 0 1000" scale="1000">
      <c n="AtmosphereKey" time="${t * 1000}" season="-1000" sun_r="1000" sun_g="1000" sun_b="1000" sun_intensity="0" sun_elevation="45000" sun_azimuth="0" sky_r="${sky[0]}" sky_g="${sky[1]}" sky_b="${sky[2]}" ambient_r="300" ambient_g="300" ambient_b="300" ground_r="300" ground_g="300" ground_b="300" ambient="100" fog_r="0" fog_g="0" fog_b="0" fog_density="0" exposure="1000" shafts="0"/>
    </o>`;
const pane = (name, x, mat) => `  <o name="${name}" pos="${x * 1000} 1000 -3000" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="crate" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="500" visible="1000" material="${mat}" cast_shadows="0" variant="0"/>
  </o>`;
const SCENE = `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="Paper Light" speed_milli="1000">
  <o name="Environment" pos="0 0 0" rot="-423 0 0 906" scale="1000">
    <c n="Environment" sky_r="10" sky_g="10" sky_b="12" sky_texture="" sky_tint_r="1000" sky_tint_g="1000" sky_tint_b="1000" ambient_r="300" ambient_g="300" ambient_b="300" ground_r="300" ground_g="300" ground_b="300" ambient="100" fog_r="0" fog_g="0" fog_b="0" fog_density="0" fog_start="0" exposure="1000" shafts="0"/>
    <c n="Light" on="1000" intensity="0" col_r="1000" col_g="1000" col_b="1000" shadows="0" shadow_distance="30000"/>
  </o>
  <o name="Day" pos="0 0 0" rot="0 0 0 1000" scale="1000">
    <c n="Atmosphere" on="1000" time="12000" season="0" sun="-1" drive_sun_dir="0"/>
${key('Midnight', 0, [20, 25, 50])}
${key('Noon', 12, [900, 920, 950])}
${key('Dusk', 18, [900, 450, 200])}
  </o>
${pane('Window pane', -0.9, 'pane_sky')}
${pane('Lamp pane', 0.9, 'pane_fixed')}
</scene>
`;

const READ = `(({ canvasId, render }) => {
  const draw = render === 'renderGL' ? () => renderGL() : () => renderViewport();
  const at = (p) => { refreshCamera();
    const cx = VP[0] * p[0] + VP[4] * p[1] + VP[8] * p[2] + VP[12], cy = VP[1] * p[0] + VP[5] * p[1] + VP[9] * p[2] + VP[13];
    const w = VP[3] * p[0] + VP[7] * p[1] + VP[11] * p[2] + VP[15];
    const src = document.getElementById(canvasId);
    return [Math.round((cx / w * 0.5 + 0.5) * src.width), Math.round((0.5 - cy / w * 0.5) * src.height)]; };
  const read = () => {
    const src = document.getElementById(canvasId), c = document.createElement('canvas'); c.width = src.width; c.height = src.height;
    const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(src, 0, 0);
    const box = p => { const [x, y] = at(p); const d = g.getImageData(x - 5, y - 5, 11, 11).data;
      let r = 0, gg = 0, b = 0; for (let k = 0; k < d.length; k += 4) { r += d[k]; gg += d[k + 1]; b += d[k + 2]; }
      const n = d.length / 4; return [r / n, gg / n, b / n]; };
    return { win: box([-0.9, 1, -3]), lamp: box([0.9, 1, -3]) };
  };
  const out = {};
  for (const [name, h] of [['noon', 12000], ['dusk', 18000], ['midnight', 0]]) {
    for (let i = 0; i < 3; i++) { Module._bliss_frame(1000 / 60); Module._bliss_atmosphere_set(h, 0); draw(); }
    out[name] = read();
  }
  return out;
})`;
const readIn = (pg, o) => pg.evaluate(([src, o]) => new Promise(r =>
  requestAnimationFrame(() => r((new Function('return ' + src))()(o)))), [READ, o]);
const fmt = c => c.map(v => v.toFixed(0)).join(' ');
const lum = c => 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];

function check(label, R) {
  const wn = lum(R.noon.win), wd = R.dusk.win, wm = lum(R.midnight.win);
  if (!(wn > 150 && wm < 0.35 * wn)) bad(`${label}: the window pane reads ${wn.toFixed(0)} at noon and ${wm.toFixed(0)} at midnight — want bright, then a glimmer`);
  else ok(`${label}: the window pane follows the sky: luminance ${wn.toFixed(0)} at noon, ${wm.toFixed(0)} at midnight`);
  if (!(wd[0] > wd[2] + 40)) bad(`${label}: at dusk the window pane reads rgb ${fmt(wd)} — want it warm`);
  else ok(`${label}: at dusk it is warm (rgb ${fmt(wd)})`);
  const ls = ['noon', 'dusk', 'midnight'].map(h => lum(R[h].lamp));
  if (!(Math.max(...ls) - Math.min(...ls) < 6 && ls[0] > 150)) bad(`${label}: the lamp pane (no emissive_sky) reads ${ls.map(v => v.toFixed(0)).join(' / ')} — want one steady glow`);
  else ok(`${label}: negative control: the lamp pane glows the same at every hour (${ls.map(v => v.toFixed(0)).join(' / ')})`);
}

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'paperlight');
  const browsers = [];
  const done = code => { proj.cleanup(); Promise.all(browsers.map(b => b.close().catch(() => {}))).then(() => process.exit(code)); };
  try {
    const glow = sky => JSON.stringify({ bmat: 1, base_color: [0.05, 0.05, 0.05], roughness: 1, metallic: 0,
      emissive: [1, 1, 1], emissive_strength: 4, ...(sky ? { emissive_sky: 1 } : {}) }, null, 2) + '\n';
    fs.writeFileSync(path.join(proj.dir, 'assets', 'pane_sky.bmat'), glow(true));
    fs.writeFileSync(path.join(proj.dir, 'assets', 'pane_fixed.bmat'), glow(false));
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'paper.bscene'), SCENE);
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['paper.bscene']; pj.default_scene = 'paper.bscene';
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
    await projectOpened(page, 'Paper Light');
    await page.waitForFunction(() => GL.backend === 'webgpu' || GL.backend === 'webgl2', null, { timeout: 30000 });
    if (await page.evaluate(() => GL.backend) !== 'webgpu') { console.log('[paperlight] no WebGPU here; SKIP'); return done(0); }
    await page.waitForFunction(() => meshIds.crate !== undefined && BlissWebGPU.material('pane_sky') && BlissWebGPU.material('pane_fixed'),
      null, { timeout: 30000 });
    await page.evaluate(() => {
      document.body.classList.add('gamemode'); Module._bliss_select_clear(); pollSelection(true);
      Module._bliss_set_authoring(0); resize();
      window.__gpuErr = [];
      BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 200)));
      Module._bliss_camera_look_at(0, 1, -3, Math.PI, 0.02, 4);
    });
    const R = await readIn(page, { canvasId: 'glview', render: 'renderGL' });
    if (SHOTS) { fs.mkdirSync(SHOTS, { recursive: true }); await page.screenshot({ path: path.join(SHOTS, 'paperlight-editor.png') }); }
    check('editor', R);
    const gpuErr = await page.evaluate(() => window.__gpuErr);
    if (gpuErr.length) bad('WebGPU errors: ' + gpuErr.slice(0, 3).join(' | '));
    if (errors.length) bad('page errors: ' + errors.slice(0, 3).join(' | '));
    await page.close();

    const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: proj.name }, timeout: 300000 });
    if (!pub.ok()) { bad('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300)); return done(1); }
    const g = await ctx.newPage();
    const gErrors = [];
    g.on('pageerror', e => gErrors.push(e.message));
    await g.goto(BASE + '/game.html?gfxbench=0&nolock=1');            // no benchmark mid-test, no real pointer lock
    await g.waitForFunction(() => typeof Module !== 'undefined' && Module._bliss_current_tick && Module._bliss_current_tick() > 2
      && typeof BlissWebGPU !== 'undefined' && BlissWebGPU.ready && BlissWebGPU.material('pane_sky'), null, { timeout: 60000, polling: 100 }).catch(() => {});
    await pinGraphics(g);                                               // one preset, dynamic resolution off (lib/settle.js)
    await g.evaluate(() => Module._bliss_camera_look_at(0, 1, -3, Math.PI, 0.02, 4));
    const gst = await settle(g, { min: 6 });                           // shadows and exposure caught up, not a fixed wait
    if (!gst.settled) bad(`the player page's picture did not settle (${gst.frames} frames, still moving by ${gst.diff})`);
    const canvasId = await g.evaluate(() => { const c = document.querySelector('canvas'); if (!c.id) c.id = 'bliss_game_canvas'; return c.id; });
    check('player page', await readIn(g, { canvasId, render: 'renderViewport' }));
    if (gErrors.length) bad('player page errors: ' + gErrors.slice(0, 3).join(' | '));
  } catch (e) {
    bad(e.stack || String(e));
  }
  console.log(failures ? `e2e_paperlight: ${failures} FAILED` : 'e2e_paperlight: all passed');
  done(failures ? 1 : 0);
})();
