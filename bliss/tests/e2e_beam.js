#!/usr/bin/env node
// A LAMP'S BEAM (2026-11-26, docs/lighting.md ▸ Beams) under a real browser, real WebGPU.
//
//   BLISS_PORT=8312 BLISS_CHROMIUM=<edge> node tests/e2e_beam.js [--shots dir]
//
// A SpotLight hangs 3.2 m up, pointing down, its `beam` up; a small crate sits in the right half
// of its cone a metre below it; a big crate is the floor. Each measurement is a pair drawn in ONE
// frame callback (as e2e_skinning): the same frames with the beam on and with it off, so the
// difference is the beam and nothing else (the lamp lights the floor the same in both).
//   1. the editor: the beam shows in its cone (over the floor and against the sky); the air below
//      the crate is darker than the mirror place on the other side (the beam is shadowed by the
//      lamp's own cube map); negative controls: beside the cone nothing changes, and with the crate
//      hidden the two sides match again; the renderer lists one beam, none when it is off;
//   2. published, in /game.html: the beam shows (SpotLight.beam through the compiled scene).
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

const BEAM = 2500;
const SCENE = `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="Beam Probe" speed_milli="1000">
  <o name="Environment" pos="0 0 0" rot="-423 0 0 906" scale="1000">
    <c n="Environment" sky_r="8" sky_g="9" sky_b="14" sky_texture="" sky_tint_r="1000" sky_tint_g="1000" sky_tint_b="1000" ambient_r="420" ambient_g="440" ambient_b="520" ground_r="260" ground_g="230" ground_b="200" ambient="60" fog_r="120" fog_g="110" fog_b="100" fog_density="0" fog_start="0" exposure="1000" shafts="0"/>
    <c n="Light" on="1000" intensity="100" col_r="1000" col_g="960" col_b="900" shadows="1000" shadow_distance="30000"/>
  </o>
  <o name="Floor" pos="0 -4000 0" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="crate" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="4000" visible="1000" material="" cast_shadows="1000" variant="0"/>
  </o>
  <o name="Lamp" pos="0 3200 0" rot="-707 0 0 707" scale="1000">
    <c n="SpotLight" on="1000" intensity="4000" col_r="1000" col_g="850" col_b="620" range="8000" flicker="0" flicker_speed="6000" shadows="1000" bounce="0" inner_angle="12000" outer_angle="24000" beam="${BEAM}"/>
  </o>
  <o name="Blocker" pos="350 2150 0" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="crate" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="250" visible="1000" material="" cast_shadows="1000" variant="0"/>
  </o>
</scene>
`;
// the places measured, in the plane z = 0 (world x0 y0 x1 y1): the cone below the blocker on
// its side and on the other, the cone between the lamp and the blocker, and the air well beside it
const BOXES = { right: [0.3, 0.7, 0.65, 1.3], left: [-0.65, 0.7, -0.3, 1.3], top: [-0.12, 2.55, 0.12, 2.95],
                beside: [2.4, 0.6, 3.4, 2.6] };

// in the page, in one frame callback: the beam on, `n` frames, measure; the beam off, `n`, measure
const PAIR = `(({ canvasId, render, n, beam, boxes, blocker }) => {
  const draw = render === 'renderGL' ? () => renderGL() : () => renderViewport();
  const ST = Module.ccall('bliss_comp_find', 'number', ['string'], ['SpotLight']);
  const lamp = Module._bliss_comp_instance_entity(ST, 0);
  const MR = Module.ccall('bliss_comp_find', 'number', ['string'], ['MeshRenderer']);
  if (blocker !== undefined) for (let i = 0; i < Module._bliss_comp_count(MR); i++) {
    const e = Module._bliss_comp_instance_entity(MR, i);
    if (Module._bliss_comp_get(MR, e, 4) === 250) Module._bliss_comp_set(MR, e, 5, blocker ? 1000 : 0);   // the small crate
  }
  const run = k => { for (let i = 0; i < k; i++) { Module._bliss_frame(1000 / 60); draw(); } };
  const measure = () => {
    refreshCamera();
    const src = document.getElementById(canvasId), W = 192, H = 108, c = document.createElement('canvas');
    c.width = W; c.height = H;
    const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(src, 0, 0, W, H);
    const d = g.getImageData(0, 0, W, H).data;
    const px = (x, y) => { const cx = VP[0] * x + VP[4] * y + VP[12], cy = VP[1] * x + VP[5] * y + VP[13], w = VP[3] * x + VP[7] * y + VP[15];
      return [(cx / w * 0.5 + 0.5) * W, (0.5 - cy / w * 0.5) * H]; };
    const out = {};
    for (const [k, [x0, y0, x1, y1]] of Object.entries(boxes)) {
      const a = px(x0, y0), b = px(x1, y1);
      const X0 = Math.max(0, Math.floor(Math.min(a[0], b[0]))), X1 = Math.min(W - 1, Math.ceil(Math.max(a[0], b[0])));
      const Y0 = Math.max(0, Math.floor(Math.min(a[1], b[1]))), Y1 = Math.min(H - 1, Math.ceil(Math.max(a[1], b[1])));
      let s = 0, m = 0;
      for (let y = Y0; y <= Y1; y++) for (let x = X0; x <= X1; x++) { const i = (y * W + x) * 4;
        s += 0.2126 * d[i] + 0.7152 * d[i + 1] + 0.0722 * d[i + 2]; m++; }
      out[k] = m ? s / m : -1;
    }
    out.beams = BlissLighting.stats.beams;
    return out;
  };
  Module._bliss_comp_set(ST, lamp, 12, beam); run(n); const on = measure();
  Module._bliss_comp_set(ST, lamp, 12, 0);    run(n); const off = measure();
  Module._bliss_comp_set(ST, lamp, 12, beam);
  const diff = {};
  for (const k of Object.keys(boxes)) diff[k] = on[k] - off[k];
  return { on, off, diff };
})`;
const pairIn = (pg, o) => pg.evaluate(([src, o]) => new Promise(r =>
  requestAnimationFrame(() => r((new Function('return ' + src))()(o)))), [PAIR, o]);
const f2 = v => v.toFixed(2);

function checkBeam(label, P, withBlocker) {
  const D = P.diff;
  if (!(D.left > 4 && D.top > 4))
    bad(`${label}: the beam does not show: it adds ${f2(D.left)} (in its cone, below) and ${f2(D.top)} (near the lamp) to the luminance`);
  else ok(`${label}: the beam shows in its cone: +${f2(D.left)} below, +${f2(D.top)} near the lamp (0-255 luminance, beam on minus off)`);
  if (!(Math.abs(D.beside) < 0.6)) bad(`${label}: beside the cone the picture changed by ${f2(D.beside)}`);
  else ok(`${label}: beside the cone nothing changes (${f2(D.beside)})`);
  if (P.on.beams !== 1 || P.off.beams !== 0) bad(`${label}: the renderer listed ${P.on.beams} beams on, ${P.off.beams} off — want 1 and 0`);
  if (withBlocker === true) {
    if (!(D.right < 0.6 * D.left)) bad(`${label}: the air below the crate (+${f2(D.right)}) is not darker than the other side (+${f2(D.left)})`);
    else ok(`${label}: the air below the crate is in its shadow (+${f2(D.right)} against +${f2(D.left)} on the other side)`);
  } else if (withBlocker === false) {
    if (!(D.right > 0.75 * D.left)) bad(`${label}: with the crate hidden the two sides still differ (+${f2(D.right)} / +${f2(D.left)})`);
    else ok(`${label}: with the crate hidden the two sides match again (+${f2(D.right)} / +${f2(D.left)}): the dark side was its shadow`);
  }
}

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'beam');
  const browsers = [];
  const done = code => { proj.cleanup(); Promise.all(browsers.map(b => b.close().catch(() => {}))).then(() => process.exit(code)); };
  try {
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'beam.bscene'), SCENE);
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['beam.bscene']; pj.default_scene = 'beam.bscene';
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
    await projectOpened(page, 'Beam Probe');
    await page.waitForFunction(() => GL.backend === 'webgpu' || GL.backend === 'webgl2', null, { timeout: 30000 });
    if (await page.evaluate(() => GL.backend) !== 'webgpu') { console.log('[beam] no WebGPU here; SKIP'); return done(0); }
    if (await page.evaluate(() => BlissLighting.model) !== 'advanced') bad('the project did not open on the advanced model');
    await page.waitForFunction(() => meshIds.crate !== undefined, null, { timeout: 30000 });
    await page.evaluate(() => {
      document.body.classList.add('gamemode'); Module._bliss_select_clear(); pollSelection(true);
      Module._bliss_set_authoring(0); resize();
      window.__gpuErr = [];
      BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 200)));
      Module._bliss_camera_look_at(0, 1.6, 0, Math.PI, 0.05, 6.5);
    });
    await page.evaluate(() => { for (let i = 0; i < 30; i++) { Module._bliss_frame(16.7); renderGL(); } });
    const P = await pairIn(page, { canvasId: 'glview', render: 'renderGL', n: 8, beam: BEAM, boxes: BOXES, blocker: true });
    if (SHOTS) { fs.mkdirSync(SHOTS, { recursive: true }); await page.screenshot({ path: path.join(SHOTS, 'beam-editor.png') }); }
    checkBeam('editor', P, true);
    const Q = await pairIn(page, { canvasId: 'glview', render: 'renderGL', n: 8, beam: BEAM, boxes: BOXES, blocker: false });
    checkBeam('editor, crate hidden', Q, false);
    const gpuErr = await page.evaluate(() => window.__gpuErr);
    if (gpuErr.length) bad('WebGPU errors: ' + gpuErr.slice(0, 3).join(' | '));
    else ok('no WebGPU validation error in any frame');
    // authoring: the asset browser's "Lamp Beam" preset makes a spot light with a beam, and the
    // inspector shows the field
    await page.evaluate(() => { document.body.classList.remove('gamemode'); Module._bliss_set_authoring(1); resize();
      Module._bliss_select_clear(); pollSelection(true);
      const a = assetItems.find(x => x.type === 'light' && x.name === 'Lamp Beam');
      currentFolder = a.folder; buildAssets(); });
    const presetId = await page.evaluate(() => assetItems.find(x => x.type === 'light' && x.name === 'Lamp Beam').id);
    await page.click(`[data-asset="${presetId}"]`);
    const made = await page.evaluate(() => {
      const t = COMPID.SpotLight[0], n = Module._bliss_comp_count(t), e = Module._bliss_comp_instance_entity(t, n - 1);
      Module._bliss_select_single(e); pollSelection(true); buildInspector();
      return { n, name: names[e], beam: Module._bliss_comp_get(t, e, COMPID.SpotLight[1].beam),
               shadows: Module._bliss_comp_get(t, e, COMPID.SpotLight[1].shadows),
               field: !!document.querySelector(`#inspector .compfield[data-c="${t}"][data-f="${COMPID.SpotLight[1].beam}"]`) };
    });
    if (made.n !== 2 || made.name !== 'Lamp Beam' || made.beam !== 1500 || made.shadows !== 1000 || !made.field)
      bad(`the Lamp Beam preset made ${JSON.stringify(made)}`);
    else ok('the asset browser\'s "Lamp Beam" preset makes a shadowed spot light with beam 1.5, and the inspector shows "beam"');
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
      && typeof BlissWebGPU !== 'undefined' && BlissWebGPU.ready && BlissLighting.stats && BlissLighting.stats.beams === 1,
      null, { timeout: 60000, polling: 100 }).catch(() => {});
    await pinGraphics(g);                                               // one preset, dynamic resolution off (lib/settle.js)
    await g.evaluate(() => Module._bliss_camera_look_at(0, 1.6, 0, Math.PI, 0.05, 6.5));
    await g.waitForTimeout(300);
    const canvasId = await g.evaluate(() => { const c = document.querySelector('canvas'); if (!c.id) c.id = 'bliss_game_canvas'; return c.id; });
    const G = await pairIn(g, { canvasId, render: 'renderViewport', n: 8, beam: BEAM, boxes: BOXES });
    if (SHOTS) await g.screenshot({ path: path.join(SHOTS, 'beam-game.png') });
    checkBeam('player page', G, true);
    if (gErrors.length) bad('player page errors: ' + gErrors.slice(0, 3).join(' | '));
  } catch (e) {
    bad(e.stack || String(e));
  }
  console.log(failures ? `e2e_beam: ${failures} FAILED` : 'e2e_beam: all passed');
  done(failures ? 1 : 0);
})();
