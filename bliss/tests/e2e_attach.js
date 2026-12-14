#!/usr/bin/env node
// ATTACHING TO A SOCKET (2026-11-26, docs/animation.md ▸ Attaching) under a real browser, real WebGPU.
//
//   BLISS_PORT=8312 BLISS_CHROMIUM=<edge> node tests/e2e_attach.js [--shots dir]
//
// The skinned probe of e2e_skinning (tests/fixtures/make_skinned_glb.py: a column on a
// three-joint chain playing "bend", a SOCKET_Tip 0.5 m above its top joint) carries a small blue
// crate (glowing blue: its own .bmat) on its SOCKET_Tip through an Attach. The crate's own transform sits off to the side.
//   1. the editor: the shell told the engine the mesh's sockets (the Attach resolves SOCKET_Tip);
//      the engine lists the attachment with the probe's pose; with "bend" restarted and stepped
//      (one frame callback, as e2e_skinning), the crate is DRAWN at the posed tip at 0.25 s and
//      at 0.75 s (the tip worked out here from the clip's own keys, not read from the renderer),
//      the engine's own placement is the BIND tip, the crate's object never moves, and the blue
//      pixels sit where the tip projects; negative control: the Attach off, the crate is drawn at
//      its own place and does not move;
//   2. published, in /game.html: the same, through the compiled scene (the entity reference).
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

const GPU_ARGS = ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'];
const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const SHOTS = arg('shots', null);
let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };

// entity fields carry the 1-based document-order serial of the target <o>: the probe is 2
const PROBE_X = -0.7, RIDER = [2.2, 0.3, 0.0];
const SCENE = `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="Attach Probe" speed_milli="1000">
  <o name="Environment" pos="0 0 0" rot="-423 0 0 906" scale="1000">
    <c n="Environment" sky_r="60" sky_g="70" sky_b="90" sky_texture="" sky_tint_r="1000" sky_tint_g="1000" sky_tint_b="1000" ambient_r="420" ambient_g="440" ambient_b="520" ground_r="260" ground_g="230" ground_b="200" ambient="350" fog_r="120" fog_g="110" fog_b="100" fog_density="0" fog_start="0" exposure="1000" shafts="0"/>
    <c n="Light" on="1000" intensity="1300" col_r="1000" col_g="960" col_b="900" shadows="1000" shadow_distance="30000"/>
  </o>
  <o name="Probe" pos="${PROBE_X * 1000} 0 0" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="SK_Probe" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="1000" visible="1000" material="" cast_shadows="1000" variant="0"/>
    <c n="Animator" on="1000" clip="bend" speed="1000" loop="1000" crossfade="200" restart="0"/>
  </o>
  <o name="Rider" pos="${RIDER.map(v => v * 1000).join(' ')}" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="crate" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="140" visible="1000" material="rider_blue" cast_shadows="1000" variant="0"/>
    <c n="Attach" on="1000" target="2" socket="SOCKET_Tip" offset_x="0" offset_y="0" offset_z="0" rot_x="0" rot_y="0" rot_z="0"/>
  </o>
</scene>
`;

// THE TIP, from the clip's own keys: "bend" turns mid and top about Z through 0, 35, 0, -35, 0
// degrees at 0, .25, .5, .75, 1 s; the importer bakes it at 30 frames a second and the renderer
// blends neighbouring frames' quaternions (nlerp). Joints at 0, 0.5 and 1.0 m; the tip 0.5 above.
// The importer turns a model's front (glTF +Z) onto the engine's -Z, a half turn about Y: glTF's
// +X is the mesh's -X, so a bend toward glTF -X leans the column toward the mesh's +X.
const KEYS = [[0, 0], [0.25, 35], [0.5, 0], [0.75, -35], [1, 0]];
const keyAt = t => { for (let i = 0; i + 1 < KEYS.length; i++) { const [t0, a0] = KEYS[i], [t1, a1] = KEYS[i + 1];
  if (t <= t1) return a0 + (a1 - a0) * (t - t0) / (t1 - t0); } return 0; };
function bentAngle(t) {
  const x = t * 30, f0 = Math.floor(x), u = x - f0;
  const h0 = keyAt(f0 / 30) * Math.PI / 360, h1 = keyAt(Math.min(1, (f0 + 1) / 30)) * Math.PI / 360;
  const s = Math.sin(h0) + (Math.sin(h1) - Math.sin(h0)) * u, c = Math.cos(h0) + (Math.cos(h1) - Math.cos(h0)) * u;
  return 2 * Math.atan2(s, c);
}
function tipAt(t) {
  const a = bentAngle(t);
  return [PROBE_X + 0.5 * Math.sin(a) + 0.5 * Math.sin(2 * a), 0.5 + 0.5 * Math.cos(a) + 0.5 * Math.cos(2 * a), 0];
}
const dist = (a, b) => Math.hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
const fmt = p => p ? p.map(v => v.toFixed(3)).join(' ') : 'none';

// in the page, in one frame callback: restart the probe's clip, step `lead` frames, draw, read the
// rider's drawn place and the blue pixels, step `gap`, again; then the engine's own placement
// (the instance list rebuilt, no renderer pass over it)
const PAIR = `(({ canvasId, render, lead, gap, restart }) => {
  const draw = render === 'renderGL' ? () => renderGL() : () => renderViewport();
  const T = Module.ccall('bliss_comp_find', 'number', ['string'], ['Animator']);
  const e = Module._bliss_comp_instance_entity(T, 0);
  if (restart) Module._bliss_comp_set(T, e, 5, Module._bliss_comp_get(T, e, 5) + 1);
  const inst = Module._bliss_render_instances() >> 2;
  const riderMesh = Module.ccall('bliss_table_add_str', 'number', ['string'], ['crate']);
  // the rider's instance: from the attach record when attached, else its mesh's draw command
  const where = () => {
    let slot = -1;
    const n = Module._bliss_render_attach_count();
    const rec = n ? Array.from(Module.HEAPF32.subarray(Module._bliss_render_attaches() >> 2, (Module._bliss_render_attaches() >> 2) + 12)) : null;
    if (rec) slot = rec[0] | 0;
    else { const dl = Module._bliss_render_draw_list() >> 2, H = Module.HEAP32;
      for (let c = 0; c < H[dl]; c++) if (H[dl + 1 + c * 3] === riderMesh) slot = H[dl + 2 + c * 3]; }
    return { rec, pos: slot >= 0 ? Array.from(Module.HEAPF32.subarray(inst + slot * Module._bliss_render_instance_floats(), inst + slot * Module._bliss_render_instance_floats() + 3)) : null };
  };
  // the blue pixels' centre, in canvas pixels
  const blue = () => {
    const src = document.getElementById(canvasId), W = 192, H = 108, c = document.createElement('canvas');
    c.width = W; c.height = H;
    const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(src, 0, 0, W, H);
    const d = g.getImageData(0, 0, W, H).data;
    let n = 0, sx = 0, sy = 0;
    for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) { const i = (y * W + x) * 4;
      if (d[i + 2] > 70 && d[i + 2] > 2.2 * d[i] && d[i + 2] > 1.3 * d[i + 1]) { n++; sx += x; sy += y; } }
    return n ? { n, x: sx / n * src.width / W, y: sy / n * src.height / H, w: src.width, h: src.height } : { n: 0 };
  };
  const vp = () => { refreshCamera(); return Array.from(VP); };
  const run = n => { for (let i = 0; i < n; i++) Module._bliss_frame(1000 / 60); draw(); };
  run(lead); const a = Object.assign(where(), { px: blue(), vp: vp() });
  run(gap);  const b = Object.assign(where(), { px: blue(), vp: vp() });
  Module._bliss_render_instances();
  const engine = where();
  const R = Module.ccall('bliss_comp_find', 'number', ['string'], ['Attach']);
  const rider = Module._bliss_comp_instance_entity(R, 0);
  const own = [0, 1, 2].map(k => Module._bliss_object_get_pos_milli(rider, k) / 1000);
  return { a, b, engine, own };
})`;
const pairIn = (pg, o) => pg.evaluate(([src, o]) => new Promise(r =>
  requestAnimationFrame(() => r((new Function('return ' + src))()(o)))), [PAIR, o]);
const project = (vp, p) => {
  const x = vp[0] * p[0] + vp[4] * p[1] + vp[8] * p[2] + vp[12], y = vp[1] * p[0] + vp[5] * p[1] + vp[9] * p[2] + vp[13];
  const w = vp[3] * p[0] + vp[7] * p[1] + vp[11] * p[2] + vp[15];
  return [x / w, y / w];
};

function checkPair(label, P, want) {
  const [ta, tb] = want;
  const ea = tipAt(ta), eb = tipAt(tb), bind = [PROBE_X, 1.5, 0];
  if (!P.a.rec || !(P.a.rec[2] >= 0) || P.a.rec[10] !== 0)
    bad(`${label}: the attachment's record ${JSON.stringify(P.a.rec)} — want SOCKET_Tip resolved (k >= 0) and the probe's pose (0)`);
  else ok(`${label}: the engine resolved SOCKET_Tip (socket ${P.a.rec[2]}) and lists the attachment with the probe's pose`);
  if (!(P.a.pos && dist(P.a.pos, ea) < 0.02 && P.b.pos && dist(P.b.pos, eb) < 0.02))
    bad(`${label}: the crate is drawn at ${fmt(P.a.pos)} and ${fmt(P.b.pos)} — want the posed tip ${fmt(ea)} (${ta} s) and ${fmt(eb)} (${tb} s)`);
  else ok(`${label}: the crate is drawn at the posed tip: ${fmt(P.a.pos)} at ${ta} s, ${fmt(P.b.pos)} at ${tb} s (from the clip's keys: ${fmt(ea)}, ${fmt(eb)})`);
  if (!(P.engine.pos && dist(P.engine.pos, bind) < 0.01))
    bad(`${label}: the engine's own placement is ${fmt(P.engine.pos)} — want the BIND tip ${fmt(bind)}`);
  else ok(`${label}: the engine's own placement (culling, shadows, the simple model) is the bind tip ${fmt(P.engine.pos)}`);
  if (dist(P.own, RIDER) > 1e-3) bad(`${label}: the crate's own transform moved to ${fmt(P.own)}`);
  else ok(`${label}: the crate's own (simulated) transform stays at ${fmt(P.own)}`);
  // the blue pixels: where each tip projects, in canvas pixels
  for (const [s, e, t] of [[P.a, ea, ta], [P.b, eb, tb]]) {
    const [nx, ny] = project(s.vp, e), px = (nx * 0.5 + 0.5) * s.px.w, py = (0.5 - ny * 0.5) * s.px.h;
    const off = s.px.n ? Math.hypot(s.px.x - px, s.px.y - py) : Infinity;
    if (!(s.px.n >= 3 && off < s.px.w * 0.045))   // the crate's origin is not its middle; the bind tip is ~150 px away
      bad(`${label}: at ${t} s the blue pixels (${s.px.n}) centre at ${s.px.n ? s.px.x.toFixed(0) + ',' + s.px.y.toFixed(0) : '-'}, the tip projects to ${px.toFixed(0)},${py.toFixed(0)}`);
    else ok(`${label}: at ${t} s the blue crate is on screen where the tip projects (${off.toFixed(1)} px off, ${s.px.n} pixels)`);
  }
}

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'attach');
  const browsers = [];
  const done = code => { proj.cleanup(); Promise.all(browsers.map(b => b.close().catch(() => {}))).then(() => process.exit(code)); };
  try {
    const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'bliss-attach-'));
    const glb = path.join(tmp, 'SK_Probe.glb');
    const py = process.env.PYTHON || 'python';
    execFileSync(py, [path.join(__dirname, 'fixtures', 'make_skinned_glb.py'), glb], { stdio: 'ignore' });
    execFileSync(py, [path.join(__dirname, '..', 'tools', 'mesh_compiler.py'), glb,
      path.join(proj.dir, 'assets', 'SK_Probe.bmesh'), '--origin', 'authored', '--length', '0'], { encoding: 'utf8' });
    fs.rmSync(tmp, { recursive: true, force: true });
    // the rider glows blue (lit or not), so its pixels are easy to find
    fs.writeFileSync(path.join(proj.dir, 'assets', 'rider_blue.bmat'), JSON.stringify({ bmat: 1, base_color: [0.05, 0.2, 0.9],
      roughness: 0.5, metallic: 0, emissive: [0.1, 0.35, 1.0], emissive_strength: 2.5 }, null, 2) + '\n');
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'attach.bscene'), SCENE);
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['attach.bscene']; pj.default_scene = 'attach.bscene';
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
    await projectOpened(page, 'Attach Probe');
    await page.waitForFunction(() => GL.backend === 'webgpu' || GL.backend === 'webgl2', null, { timeout: 30000 });
    if (await page.evaluate(() => GL.backend) !== 'webgpu') { console.log('[attach] no WebGPU here; SKIP'); return done(0); }
    await page.waitForFunction(() => meshIds.SK_Probe !== undefined && meshIds.crate !== undefined, null, { timeout: 30000 });
    await page.evaluate(() => {
      document.body.classList.add('gamemode'); Module._bliss_select_clear(); pollSelection(true);
      Module._bliss_set_authoring(0); resize();
      window.__gpuErr = [];
      BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 200)));
      Module._bliss_camera_look_at(0, 0.8, 0, Math.PI, 0.12, 4.2);
    });
    await page.evaluate(() => { for (let i = 0; i < 30; i++) { Module._bliss_frame(16.7); renderGL(); } });
    const sockets = await page.evaluate(() => Module._bliss_render_mesh_socket_count());
    if (!(sockets >= 4)) bad(`the shell described ${sockets} sockets — want SOCKET_Tip and the three joints`);
    else ok(`the shell described the skinned mesh's ${sockets} sockets and joints to the engine`);
    const P = await pairIn(page, { canvasId: 'glview', render: 'renderGL', lead: 15, gap: 30, restart: true });
    if (SHOTS) { fs.mkdirSync(SHOTS, { recursive: true }); await page.screenshot({ path: path.join(SHOTS, 'attach-editor.png') }); }
    checkPair('editor', P, [0.25, 0.75]);
    // negative control: the Attach off — drawn at its own place, still between the frames
    await page.evaluate(() => { const T = Module.ccall('bliss_comp_find', 'number', ['string'], ['Attach']);
      Module._bliss_comp_set(T, Module._bliss_comp_instance_entity(T, 0), 0, 0); });
    const N = await pairIn(page, { canvasId: 'glview', render: 'renderGL', lead: 15, gap: 30, restart: true });
    if (N.a.rec || !N.a.pos || dist(N.a.pos, RIDER) > 1e-3 || dist(N.b.pos, RIDER) > 1e-3)
      bad(`with the Attach off the crate is drawn at ${fmt(N.a.pos)} / ${fmt(N.b.pos)} (listed ${!!N.a.rec}) — want its own place ${fmt(RIDER)}`);
    else ok(`with the Attach off the crate is drawn at its own place ${fmt(N.a.pos)} and does not move`);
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
    await g.goto(BASE + '/game.html');
    await g.waitForFunction(() => typeof Module !== 'undefined' && Module._bliss_current_tick && Module._bliss_current_tick() > 2
      && typeof BlissWebGPU !== 'undefined' && BlissWebGPU.ready && BlissLighting.stats && BlissLighting.stats.attached === 1,
      null, { timeout: 60000, polling: 100 }).catch(() => {});
    await g.evaluate(() => Module._bliss_camera_look_at(0, 0.8, 0, Math.PI, 0.12, 4.2));
    await g.waitForTimeout(300);
    const canvasId = await g.evaluate(() => { const c = document.querySelector('canvas'); if (!c.id) c.id = 'bliss_game_canvas'; return c.id; });
    const G = await pairIn(g, { canvasId, render: 'renderViewport', lead: 15, gap: 30, restart: true });
    if (SHOTS) await g.screenshot({ path: path.join(SHOTS, 'attach-game.png') });
    checkPair('player page', G, [0.25, 0.75]);
    if (gErrors.length) bad('player page errors: ' + gErrors.slice(0, 3).join(' | '));
  } catch (e) {
    bad(e.stack || String(e));
  }
  console.log(failures ? `e2e_attach: ${failures} FAILED` : 'e2e_attach: all passed');
  done(failures ? 1 : 0);
})();
