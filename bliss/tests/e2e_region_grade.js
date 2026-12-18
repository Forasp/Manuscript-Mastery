#!/usr/bin/env node
// A REGION'S GRADE (2026-11-28, docs/lighting.md ▸ A region's grade) under a real browser, real WebGPU.
//
//   BLISS_PORT=8312 BLISS_CHROMIUM=<edge> node tests/e2e_region_grade.js [--shots dir]
//
// Two rooms (Regions held awake), each with a pale crate lit only by the ambient: the WEST room
// carries a RegionGrade (a violet tint and floor, a little more exposure), the EAST room none. Each
// measurement is drawn in ONE frame callback, the grade on and then off, so the difference is the
// grade and nothing else.
//   1. the editor: with the eye in the west room the engine names its grade, and the crate turns
//      violet (blue and red up against green) and brighter; with the grade off it is the plain
//      ambient on the crate's own colours again; the inspector shows RegionGrade with its colour swatches;
//   2. negative control: with the eye in the EAST room no grade grades it (the west one does not
//      leak), and switching the west grade on and off changes nothing there;
//   3. published, in /game.html: the same grade through the compiled scene.
// The scene file says `RoomMood`, the component's name until 2026-12: the editor and the compiler read it as a RegionGrade.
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

// entity fields: 1-based document order. Rooms 20 m apart; each crate 3 m north of its room's middle
const room = (name, x, grade) => `  <o name="${name}" pos="${x * 1000} 0 0" rot="0 0 0 1000" scale="1000">
    <c n="Region" control="1000" half_x="8000" half_y="5000" half_z="8000"/>
    <o name="${name} crate" pos="0 1000 -3000" rot="0 0 0 1000" scale="1000">
      <c n="MeshRenderer" mesh="crate" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="600" visible="1000" material="pale" cast_shadows="0" variant="0"/>
    </o>${grade ? `
    <o name="${name} grade" pos="0 1000 0" rot="0 0 0 1000" scale="1000">
      <c n="RoomMood" on="1000" grade_r="1300" grade_g="700" grade_b="1600" ambient="1000" floor_r="120" floor_g="40" floor_b="180" exposure="1300" fog_r="120" fog_g="110" fog_b="100" fog_density="-1"/>
    </o>` : ''}
  </o>`;
const SCENE = `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="Grade Probe" speed_milli="1000">
  <o name="Environment" pos="0 0 0" rot="-423 0 0 906" scale="1000">
    <c n="Environment" sky_r="10" sky_g="10" sky_b="12" sky_texture="" sky_tint_r="1000" sky_tint_g="1000" sky_tint_b="1000" ambient_r="600" ambient_g="600" ambient_b="600" ground_r="600" ground_g="600" ground_b="600" ambient="500" fog_r="0" fog_g="0" fog_b="0" fog_density="0" fog_start="0" exposure="1000" shafts="0"/>
    <c n="Light" on="0" intensity="0" col_r="1000" col_g="1000" col_b="1000" shadows="0" shadow_distance="30000"/>
  </o>
${room('West', 0, true)}
${room('East', 20, false)}
</scene>
`;

// in the page, one frame callback: the west grade on, draw, read the crate's colour (where it
// projects) and the engine's grade; the grade off, again
const PAIR = `(({ canvasId, render, crate }) => {
  const draw = render === 'renderGL' ? () => renderGL() : () => renderViewport();
  const T = Module.ccall('bliss_comp_find', 'number', ['string'], ['RegionGrade']);
  const grade = Module._bliss_comp_instance_entity(T, 0);
  const read = () => {
    refreshCamera();
    const p = crate;
    const cx = VP[0] * p[0] + VP[4] * p[1] + VP[8] * p[2] + VP[12], cy = VP[1] * p[0] + VP[5] * p[1] + VP[9] * p[2] + VP[13];
    const w = VP[3] * p[0] + VP[7] * p[1] + VP[11] * p[2] + VP[15];
    const src = document.getElementById(canvasId), W = src.width, H = src.height;
    const x = Math.round((cx / w * 0.5 + 0.5) * W), y = Math.round((0.5 - cy / w * 0.5) * H);
    const c = document.createElement('canvas'); c.width = W; c.height = H;
    const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(src, 0, 0);
    const d = g.getImageData(x - 6, y - 6, 13, 13).data;
    let r = 0, gg = 0, b = 0; for (let k = 0; k < d.length; k += 4) { r += d[k]; gg += d[k + 1]; b += d[k + 2]; }
    const n = d.length / 4;
    return { rgb: [r / n, gg / n, b / n], grade: Module._bliss_render_region_grade() };
  };
  const run = k => { for (let i = 0; i < k; i++) { Module._bliss_frame(1000 / 60); draw(); } };
  Module._bliss_comp_set(T, grade, 0, 1000); run(4); const on = read();
  Module._bliss_comp_set(T, grade, 0, 0);    run(4); const off = read();
  Module._bliss_comp_set(T, grade, 0, 1000);
  return { on, off, moodEntity: grade };
})`;
const pairIn = (pg, o) => pg.evaluate(([src, o]) => new Promise(r =>
  requestAnimationFrame(() => r((new Function('return ' + src))()(o)))), [PAIR, o]);
const fmt = c => c.map(v => v.toFixed(0)).join(' ');
const violetness = c => (c[0] + c[2]) / 2 - c[1];

function checkWest(label, P) {
  if (P.on.grade !== P.moodEntity) bad(`${label}: with the eye in the west room the engine names grade ${P.on.grade}, want ${P.moodEntity}`);
  else ok(`${label}: with the eye in the west room the engine grades with its RegionGrade`);
  if (P.off.grade !== -1) bad(`${label}: with the grade off the engine still names ${P.off.grade}`);
  const von = violetness(P.on.rgb), voff = violetness(P.off.rgb);
  const lum = c => 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
  if (!(von > voff + 25 && P.on.rgb[2] > P.off.rgb[2] + 20)) bad(`${label}: the crate reads rgb ${fmt(P.on.rgb)} with the grade, ${fmt(P.off.rgb)} without — want it violet`);
  else ok(`${label}: the grade turns the crate violet: rgb ${fmt(P.on.rgb)} against ${fmt(P.off.rgb)} without it`);
  // without it: the crate's own (brown) texture under the plain ambient, not violet
  if (!(voff < 5 && lum(P.off.rgb) > 10)) bad(`${label}: without the grade the crate reads rgb ${fmt(P.off.rgb)} — want the plain ambient`);
  else ok(`${label}: without it, the plain ambient on the crate's own colours (rgb ${fmt(P.off.rgb)})`);
}

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'grade');
  const browsers = [];
  const done = code => { proj.cleanup(); Promise.all(browsers.map(b => b.close().catch(() => {}))).then(() => process.exit(code)); };
  try {
    fs.writeFileSync(path.join(proj.dir, 'assets', 'pale.bmat'), JSON.stringify({ bmat: 1, base_color: [0.8, 0.8, 0.8],
      roughness: 1, metallic: 0 }, null, 2) + '\n');
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'grade.bscene'), SCENE);
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['grade.bscene']; pj.default_scene = 'grade.bscene';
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
    await projectOpened(page, 'Grade Probe');
    await page.waitForFunction(() => GL.backend === 'webgpu' || GL.backend === 'webgl2', null, { timeout: 30000 });
    if (await page.evaluate(() => GL.backend) !== 'webgpu') { console.log('[grade] no WebGPU here; SKIP'); return done(0); }
    if (await page.evaluate(() => BlissLighting.model) !== 'advanced') bad('the project did not open on the advanced model');
    await page.waitForFunction(() => meshIds.crate !== undefined && BlissWebGPU.material('pale'), null, { timeout: 30000 });
    await page.evaluate(() => {
      document.body.classList.add('gamemode'); Module._bliss_select_clear(); pollSelection(true);
      Module._bliss_set_authoring(0); resize();
      window.__gpuErr = [];
      BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 200)));
    });
    // the eye in the west room, 3 m from its crate
    const look = (pg, x) => pg.evaluate(x => Module._bliss_camera_look_at(x, 1, -3, Math.PI, 0.05, 3), x);
    await look(page, 0);
    const W = await pairIn(page, { canvasId: 'glview', render: 'renderGL', crate: [0, 1, -3] });
    if (SHOTS) { fs.mkdirSync(SHOTS, { recursive: true }); await page.screenshot({ path: path.join(SHOTS, 'grade-editor-west.png') }); }
    checkWest('editor', W);
    // negative control: the east room (no grade of its own)
    await look(page, 20);
    const E = await pairIn(page, { canvasId: 'glview', render: 'renderGL', crate: [20, 1, -3] });
    const dE = Math.max(...E.on.rgb.map((v, k) => Math.abs(v - E.off.rgb[k])));
    if (E.on.grade !== -1 || dE > 1.5) bad(`east room: grade ${E.on.grade}, the west grade on/off changed its crate by ${dE.toFixed(1)}`);
    else ok(`negative control: in the east room no grade grades (the west one does not leak; on/off changes ${dE.toFixed(1)})`);
    // the inspector shows it, with swatches for its colour triples
    const insp = await page.evaluate(() => {
      document.body.classList.remove('gamemode'); Module._bliss_set_authoring(1); resize();
      const T = Module.ccall('bliss_comp_find', 'number', ['string'], ['RegionGrade']);
      const e = Module._bliss_comp_instance_entity(T, 0);
      Module._bliss_select_single(e); pollSelection(true); buildInspector();
      return { fields: document.querySelectorAll(`#inspector .compfield[data-c="${T}"]`).length,
               swatches: Array.from(document.querySelectorAll('#inspector .compcolor')).map(x => x.dataset.p) };
    });
    if (!(insp.fields >= 13 && insp.swatches.includes('grade') && insp.swatches.includes('floor')))
      bad(`the inspector shows RegionGrade as ${JSON.stringify(insp)}`);
    else ok(`the inspector shows RegionGrade (${insp.fields} field inputs, colour swatches for grade and floor)`);
    const gpuErr = await page.evaluate(() => window.__gpuErr);
    if (gpuErr.length) bad('WebGPU errors: ' + gpuErr.slice(0, 3).join(' | '));
    if (errors.length) bad('page errors: ' + errors.slice(0, 3).join(' | '));
    // a scene read by the old name is written with the new one; the lighting setting's old name still works
    const names = await page.evaluate(() => {
      const fit = o => { BlissLighting.configure(o); return BlissLighting.config.regionFit; };
      return { xml: buildSceneXml(), fit: [fit({ room_fit: false }), fit({ region_fit: false }), fit({ room_fit: false, region_fit: true }), fit({})] };
    });
    if (/RoomMood/.test(names.xml) || !/n="RegionGrade"/.test(names.xml)) bad('the editor writes the old name'); else ok('the scene file said RoomMood: it loads, and is written as RegionGrade');
    if (JSON.stringify(names.fit) !== '[false,false,true,true]') bad('lighting.region_fit: ' + JSON.stringify(names.fit)); else ok('lighting.room_fit is read as region_fit, which wins when both are there');
    await page.close();

    // ---- 2. published ----
    const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: proj.name }, timeout: 300000 });
    if (!pub.ok()) { bad('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300)); return done(1); }
    const g = await ctx.newPage();
    const gErrors = [];
    g.on('pageerror', e => gErrors.push(e.message));
    await g.goto(BASE + '/game.html?gfxbench=0&nolock=1');            // no benchmark mid-test, no real pointer lock
    await g.waitForFunction(() => typeof Module !== 'undefined' && Module._bliss_current_tick && Module._bliss_current_tick() > 2
      && typeof BlissWebGPU !== 'undefined' && BlissWebGPU.ready && BlissWebGPU.material('pale'), null, { timeout: 60000, polling: 100 }).catch(() => {});
    await pinGraphics(g);                                               // one preset, dynamic resolution off (lib/settle.js)
    await look(g, 0);
    const gst = await settle(g, { min: 6 });                           // shadows and exposure caught up, not a fixed wait
    if (!gst.settled) bad(`the player page's picture did not settle (${gst.frames} frames, still moving by ${gst.diff})`);
    const canvasId = await g.evaluate(() => { const c = document.querySelector('canvas'); if (!c.id) c.id = 'bliss_game_canvas'; return c.id; });
    const G = await pairIn(g, { canvasId, render: 'renderViewport', crate: [0, 1, -3] });
    if (SHOTS) await g.screenshot({ path: path.join(SHOTS, 'grade-game-west.png') });
    checkWest('player page', G);
    if (gErrors.length) bad('player page errors: ' + gErrors.slice(0, 3).join(' | '));
  } catch (e) {
    bad(e.stack || String(e));
  }
  console.log(failures ? `e2e_region_grade: ${failures} FAILED` : 'e2e_region_grade: all passed');
  done(failures ? 1 : 0);
})();
