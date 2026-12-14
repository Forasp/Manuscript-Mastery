#!/usr/bin/env node
// SKELETAL ANIMATION (2026-11-26, docs/animation.md) under a real browser, real WebGPU.
//
//   BLISS_PORT=8312 BLISS_CHROMIUM=<edge> node tests/e2e_skinning.js [--shots dir]
//
// A scratch copy of the candlelit fixture gets a skinned model made from scratch
// (tests/fixtures/make_skinned_glb.py: a column on a three-joint chain, clips "bend" and "sway"),
// compiled by tools/mesh_compiler.py into one .bmesh (skin, skeleton, clips). A scene stands two
// of them side by side under the sun: the LEFT plays "bend" through an Animator, the RIGHT has
// none (its bind pose). Then:
//   1. the editor: the mesh loads skinned (skeleton, 2 clips); one animated instance is posed a
//      frame; the frame is LIT (the left column's orange, well above black); a quarter-second
//      of clip later the left column has moved and the right one has not; a crossfade to "sway" and
//      a held pose (speed 0) behave; no WebGPU validation error in any frame (the skinned scene
//      and shadow pipelines both ran);
//   2. published, in /game.html: the player page loads the same mesh skinned, poses it, draws it
//      in its own material (through the compiled scene), and the left column moves between frames.
// A plain (unskinned) crate stands behind them: the two kinds of mesh draw side by side.
// Every "before / after" pair is taken in ONE page task (PAIR below): the clip restarted, a known
// number of frames stepped, a snapshot, more frames, another. The phase covered is exact, and
// nothing asynchronous (a map streaming in, the page's own frame loop) lands between the two.
// The engine's own clip clock is read at each snapshot and must say 0.25 s and 0.50 s. Negative
// controls: the still column (no Animator) must not change in the same pair, nor the animated one
// held (speed 0) or with its Animator switched off; a column that does not bend fails the first.
'use strict';
const fs = require('fs');
const os = require('os');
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

const SCENE = `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="Skin Probe" speed_milli="1000">
  <o name="Environment" pos="0 0 0" rot="-423 0 0 906" scale="1000">
    <c n="Environment" sky_r="60" sky_g="70" sky_b="90" sky_texture="" sky_tint_r="1000" sky_tint_g="1000" sky_tint_b="1000" ambient_r="420" ambient_g="440" ambient_b="520" ground_r="260" ground_g="230" ground_b="200" ambient="350" fog_r="120" fog_g="110" fog_b="100" fog_density="0" fog_start="0" exposure="1000" shafts="0"/>
    <c n="Light" on="1000" intensity="1300" col_r="1000" col_g="960" col_b="900" shadows="1000" shadow_distance="30000"/>
  </o>
  <o name="Probe animated" pos="-700 0 0" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="SK_Probe" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="1000" visible="1000" material="" cast_shadows="1000" variant="0"/>
    <c n="Animator" on="1000" clip="bend" speed="1000" loop="1000" crossfade="200" restart="0"/>
  </o>
  <o name="Crate" pos="-2400 -2600 -2500" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="lit_crate" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="1000" visible="1000" material="" cast_shadows="1000" variant="0"/>
  </o>
  <o name="Probe still" pos="700 0 0" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="SK_Probe" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="1000" visible="1000" material="" cast_shadows="1000" variant="0"/>
  </o>
</scene>
`;

// the canvas's pixels right after a frame: mean colour and a luminance grid of each half
const SNAP = `(() => {
  const src = document.getElementById(arguments_0);
  const W = 96, H = 54, c = document.createElement('canvas'); c.width = W; c.height = H;
  const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(src, 0, 0, W, H);
  const d = g.getImageData(0, 0, W, H).data;
  // per half: the luminance grid, and the mean colour of its brightest 5% (the column, not the sky)
  const half = (x0, x1) => { const lum = [], px = [];
    for (let y = 0; y < H; y++) for (let x = x0; x < x1; x++) { const i = (y * W + x) * 4;
      const l = 0.2126 * d[i] + 0.7152 * d[i + 1] + 0.0722 * d[i + 2]; lum.push(l); px.push([l, d[i], d[i + 1], d[i + 2]]); }
    px.sort((a, b) => b[0] - a[0]);
    const top = px.slice(0, Math.max(1, Math.floor(px.length * 0.05)));
    const m = k => top.reduce((s, p) => s + p[k], 0) / top.length;
    return { r: m(1), g: m(2), b: m(3), lum }; };
  // the still column's side starts past 55%: at full swing the bending column's tip crosses the middle
  return { left: half(0, Math.round(W * 0.48)), right: half(Math.round(W * 0.55), W) };
})()`;
const snapFn = canvasId => new Function(`const arguments_0 = ${JSON.stringify(canvasId)}; return ${SNAP};`);
const diff = (a, b) => { let s = 0; for (let i = 0; i < a.length; i++) s += Math.abs(a[i] - b[i]); return s / a.length; };
const maxOf = a => a.reduce((m, x) => Math.max(m, x), 0);
// in the page: restart the Animator's clip (optional), step `lead` frames, draw, snapshot, step
// `gap` frames, draw, snapshot, all in one task (a WebGPU canvas reads back only in the task that
// drew it, and no other task runs in between). `render` names the page's draw call.
const PAIR = `(({ canvasId, render, restart, lead, gap, snapSrc }) => {
  const snap = (new Function('return ' + snapSrc))();
  const draw = render === 'renderGL' ? () => renderGL() : () => renderViewport();
  const T = Module.ccall('bliss_comp_find', 'number', ['string'], ['Animator']);
  const e = Module._bliss_comp_instance_entity(T, 0);
  if (restart) Module._bliss_comp_set(T, e, 5, Module._bliss_comp_get(T, e, 5) + 1);
  const run = n => { for (let i = 0; i < n; i++) Module._bliss_frame(1000 / 60); draw(); };
  // the engine's clip clock and blend for the one animated instance (null: none listed)
  const clock = () => { if (Module._bliss_render_anim_count() < 1) return null;
    const p = Module._bliss_render_anims() >> 2;
    return { t: Module.HEAPF32[p + 2], prev: Module.HEAPF32[p + 3], w: Module.HEAPF32[p + 5] }; };
  run(lead); const a = snap(); a.clock = clock();
  run(gap);  const b = snap(); b.clock = clock();
  return { a, b };
})`;
// run inside a frame callback (queued behind the page's own, which draws first): the editor's
// canvas reads back only there
const pairIn = (pg, o) => pg.evaluate(([src, o]) => new Promise(r =>
  requestAnimationFrame(() => r((new Function('return ' + src))()(o)))), [PAIR, o]);

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'skinning');
  const browsers = [];
  const done = code => { proj.cleanup(); Promise.all(browsers.map(b => b.close().catch(() => {}))).then(() => process.exit(code)); };
  try {
    // the model: written, compiled into the project
    const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'bliss-skin-'));
    const glb = path.join(tmp, 'SK_Probe.glb');
    const py = process.env.PYTHON || 'python';
    execFileSync(py, [path.join(__dirname, 'fixtures', 'make_skinned_glb.py'), glb], { stdio: 'inherit' });
    const out = execFileSync(py, [path.join(__dirname, '..', 'tools', 'mesh_compiler.py'), glb,
      path.join(proj.dir, 'assets', 'SK_Probe.bmesh'), '--origin', 'authored', '--length', '0'], { encoding: 'utf8' });
    fs.rmSync(tmp, { recursive: true, force: true });
    if (!/skinned: 3 joints, clips bend 1\.00s, sway 2\.00s/.test(out)) bad('mesh_compiler did not report the skin: ' + out.trim());
    else ok('mesh_compiler: SK_Probe.bmesh skinned, 3 joints, clips bend and sway');
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'skin.bscene'), SCENE);
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['skin.bscene']; pj.default_scene = 'skin.bscene';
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
    await projectOpened(page, 'Skin Probe');
    await page.waitForFunction(() => GL.backend === 'webgpu' || GL.backend === 'webgl2', null, { timeout: 30000 });
    if (await page.evaluate(() => GL.backend) !== 'webgpu') { console.log('[skinning] no WebGPU here; SKIP'); return done(0); }
    await page.waitForFunction(() => meshIds.SK_Probe !== undefined, null, { timeout: 30000 });
    if (await page.evaluate(() => BlissLighting.model) !== 'advanced') bad('the project did not open on the advanced model');
    await page.evaluate(() => {
      document.body.classList.add('gamemode'); Module._bliss_select_clear(); pollSelection(true);
      Module._bliss_set_authoring(0); resize();
      window.__gpuErr = [];
      BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 200)));
      Module._bliss_camera_look_at(0, 0.8, 0, Math.PI, 0.12, 3.6);
    });
    const step = (n, dt) => page.evaluate(([n, dt]) => { for (let i = 0; i < n; i++) { Module._bliss_frame(dt); renderGL(); } }, [n, dt]);
    await step(30, 16.7);                     // settle: shadow maps, materials
    const st = await page.evaluate(() => ({ animated: BlissLighting.stats.animated, count: Module._bliss_render_anim_count() }));
    if (st.count !== 1 || st.animated !== 1) bad(`animated instances: engine ${st.count}, posed ${st.animated} — want 1 and 1`);
    else ok('one animated instance listed by the engine and posed by the renderer (the other draws its bind pose)');
    // "bend" restarted, 0.25 s in (past the restart's 0.2 s blend) and then 0.25 s later
    const { a, b } = await pairIn(page, { canvasId: 'glview', render: 'renderGL', restart: true, lead: 15, gap: 15,
      snapSrc: snapFn('glview').toString() });
    if (SHOTS) { fs.mkdirSync(SHOTS, { recursive: true }); await page.screenshot({ path: path.join(SHOTS, 'skinning-editor.png') }); }
    const lit = a.left.r > 120 && a.left.r > a.left.b * 1.5;
    if (!lit) bad(`the animated column is not lit orange: its brightest pixels rgb ${a.left.r.toFixed(0)} ${a.left.g.toFixed(0)} ${a.left.b.toFixed(0)}`);
    else ok(`a lit frame: the animated column's brightest pixels read rgb ${a.left.r.toFixed(0)} ${a.left.g.toFixed(0)} ${a.left.b.toFixed(0)}`);
    const near = (x, v) => x && Math.abs(x.t - v) < 0.02 && x.prev < 0;
    if (!near(a.clock, 0.25) || !near(b.clock, 0.5))
      bad(`the clip clock at the two snapshots: ${JSON.stringify(a.clock)} ${JSON.stringify(b.clock)} — want "bend" at 0.25 s and 0.50 s, no blend`);
    else ok(`the engine's clip clock reads ${a.clock.t.toFixed(3)} s and ${b.clock.t.toFixed(3)} s at the two snapshots (stepped, not timed)`);
    const dl = diff(a.left.lum, b.left.lum), dr = diff(a.right.lum, b.right.lum);
    if (!(dl > 1.0) || !(dr < 0.35 * dl)) bad(`a quarter-second of "bend": the animated half changed ${dl.toFixed(2)}, the still half ${dr.toFixed(2)}`);
    else ok(`a quarter-second of "bend" moves the animated column (mean change ${dl.toFixed(2)}) and not the still one (${dr.toFixed(2)})`);
    // a crossfade to "sway": the Animator's clip field set the way a game sets it; the engine
    // blends the clocks, the renderer the poses
    const fade = await page.evaluate(() => {
      const T = Module.ccall('bliss_comp_find', 'number', ['string'], ['Animator']), e = Module._bliss_comp_instance_entity(T, 0);
      Module._bliss_comp_set(T, e, 1, Module.ccall('bliss_table_add_str', 'number', ['string'], ['sway']));
      for (let i = 0; i < 6; i++) { Module._bliss_frame(16.7); renderGL(); }
      const p = Module._bliss_render_anims() >> 2;
      return { n: Module._bliss_render_anim_count(), w: Module.HEAPF32[p + 5], from: Module.HEAPF32[p + 3],
               posed: BlissLighting.stats.animated };
    });
    if (fade.n === 1 && fade.from > 0 && fade.w > 0.2 && fade.w < 0.8 && fade.posed === 1)
      ok(`switching to "sway" crossfades from "bend" (weight ${fade.w.toFixed(2)} 0.1 s into 0.2 s), still posed`);
    else bad(`the crossfade: ${JSON.stringify(fade)}`);
    // held: speed 0 stops the pose (two frames 0.25 s of clock apart are the same picture)
    await page.evaluate(() => { const T = Module.ccall('bliss_comp_find', 'number', ['string'], ['Animator']);
      Module._bliss_comp_set(T, Module._bliss_comp_instance_entity(T, 0), 2, 0); });
    const { a: h1, b: h2 } = await pairIn(page, { canvasId: 'glview', render: 'renderGL', restart: false, lead: 20, gap: 15,
      snapSrc: snapFn('glview').toString() });
    const dh = diff(h1.left.lum, h2.left.lum);
    if (dh > 0.35 * dl) bad(`held at speed 0, the column still changed ${dh.toFixed(2)}`);
    else ok(`speed 0 holds the pose (change ${dh.toFixed(2)})`);
    // negative control: the Animator off (on = 0) — not listed, the bind pose, no change
    await page.evaluate(() => { const T = Module.ccall('bliss_comp_find', 'number', ['string'], ['Animator']);
      Module._bliss_comp_set(T, Module._bliss_comp_instance_entity(T, 0), 0, 0); });
    const { a: o1, b: o2 } = await pairIn(page, { canvasId: 'glview', render: 'renderGL', restart: false, lead: 20, gap: 15,
      snapSrc: snapFn('glview').toString() });
    const doff = diff(o1.left.lum, o2.left.lum);
    if (o2.clock !== null || doff > 0.35 * dl) bad(`with the Animator off: listed ${JSON.stringify(o2.clock)}, the column changed ${doff.toFixed(2)}`);
    else ok(`with the Animator off the column is not listed and does not change (${doff.toFixed(2)})`);
    const gpuErr = await page.evaluate(() => window.__gpuErr);
    if (gpuErr.length) bad('WebGPU errors: ' + gpuErr.slice(0, 3).join(' | '));
    else ok('no WebGPU validation error in any frame (skinned scene, sun-cascade and cube passes)');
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
      && typeof BlissWebGPU !== 'undefined' && BlissWebGPU.ready && BlissLighting.stats && BlissLighting.stats.animated === 1,
      null, { timeout: 60000, polling: 100 }).catch(() => {});
    const gs = await g.evaluate(() => ({ animated: BlissLighting.stats && BlissLighting.stats.animated,
      count: Module._bliss_render_anim_count && Module._bliss_render_anim_count() }));
    if (gs.animated !== 1 || gs.count !== 1) bad(`the player page: engine ${gs.count}, posed ${gs.animated} — want 1 and 1`);
    else ok('the published game loads the skinned mesh and poses its animated instance');
    await pinGraphics(g);                                               // one preset, dynamic resolution off (lib/settle.js)
    await g.evaluate(() => Module._bliss_camera_look_at(0, 0.8, 0, Math.PI, 0.12, 3.6));
    await g.waitForTimeout(300);
    const canvasId = await g.evaluate(() => { const c = document.querySelector('canvas'); if (!c.id) c.id = 'bliss_game_canvas'; return c.id; });
    // the same pair as the editor's, through the player page's own draw call
    const { a: ga, b: gb } = await pairIn(g, { canvasId, render: 'renderViewport', restart: true, lead: 15, gap: 15,
      snapSrc: snapFn(canvasId).toString() });
    const gl = diff(ga.left.lum, gb.left.lum);
    if (!(maxOf(ga.left.lum) > 20)) bad(`the player page's frame read back black (max ${maxOf(ga.left.lum).toFixed(0)})`);
    // the mesh's OWN material (.bmat beside it, MeshRenderer.material "") through a compiled scene:
    // the published .bsb's string table need not keep "" at index 0
    else if (!(ga.left.r > 120 && ga.left.r > ga.left.b * 1.5))
      bad(`the player page draws the column without its own material: brightest rgb ${ga.left.r.toFixed(0)} ${ga.left.g.toFixed(0)} ${ga.left.b.toFixed(0)}`);
    else ok(`the player page draws it in its own material (brightest rgb ${ga.left.r.toFixed(0)} ${ga.left.g.toFixed(0)} ${ga.left.b.toFixed(0)})`);
    if (!(gl > 0.5)) bad(`the player page: the animated half did not change in 0.25 s (${gl.toFixed(2)})`);
    else ok(`the player page animates it (mean change ${gl.toFixed(2)} in 0.25 s; the still half ${diff(ga.right.lum, gb.right.lum).toFixed(2)})`);
    if (SHOTS) await g.screenshot({ path: path.join(SHOTS, 'skinning-game.png') });
    if (gErrors.length) bad('player page errors: ' + gErrors.slice(0, 3).join(' | '));
  } catch (e) {
    bad(e.stack || String(e));
  }
  console.log(failures ? `e2e_skinning: ${failures} FAILED` : 'e2e_skinning: all passed');
  done(failures ? 1 : 0);
})();
