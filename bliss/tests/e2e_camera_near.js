// E2E: THE CAMERA'S CLIP PLANES, on both render paths.
//
// project.json "camera": {"near", "far"} reaches the engine before the first scene, and a surface
// a known distance in front of the eye is drawn or cut exactly where the near plane says, on
// WebGPU and on WebGL2 (game.html?gpu=webgl2). The maths is bliss_smoke's ("camera clip OK");
// what only a browser can answer is whether each RENDERER honours it:
//   1. near 0.05 (the project's): a cube 0.1 from its centre to a face, 15..35 cm from the eye,
//      is drawn;
//   2. near 1: the same cube 1.5..1.7 from the eye is drawn. This is the WebGPU regression:
//      the GL-convention matrix used to be fed to WebGPU unchanged, which clips z to 0..w, so
//      everything nearer than ~2x the near plane was cut;
//   3. near 1: at 0.6..0.8 it is cut, as it should be.
// The surface is a red cube (TestCam, tests/fixtures/game, owns the camera and looks along +Z at
// it); "drawn" is the centre pixel of a page screenshot being red. Run against a fixture build
// (-DBLISS_TEST_FIXTURES=ON). Every wait is on a condition, never on a clock.
'use strict';
const { chromium } = require('playwright');
const fs = require('fs');
const path = require('path');
const { BASE, shotPath } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

sweepScratch();
const scratch = cloneProject('sample', 'camnear');
process.on('exit', () => scratch.cleanup());
const PROJECT = scratch.name;
const pjPath = path.join(scratch.dir, 'project.json');
const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
pj.default_scene = 'camtest.bscene';
pj.scenes = ['camtest.bscene'];
pj.camera = { near: 0.05, far: 500 };
fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const errors = [];
  let cur = null;
  const fail = async msg => {
    console.error('FAIL: ' + msg);
    try { if (cur) await cur.screenshot({ path: shotPath('camera-near-FAIL.png') }); } catch (e) { /**/ }
    try { await browser.close(); } catch (e) { /**/ }
    process.exit(1);
  };
  const ok = msg => console.log('  ok — ' + msg);
  const until = async (p, fn, arg, what, timeout = 30000) => {
    try { await p.waitForFunction(fn, arg, { timeout }); } catch (e) { await fail('timed out waiting for ' + what); }
  };

  // ---- the scene: a small red cube at the origin, and the fixture camera ----------------
  const page0 = await browser.newPage();
  const api = page0.context().request;
  await login(api);
  const r = await api.post(BASE + '/api/author', { data: {
    project: PROJECT, scene: 'camtest', new: 'Cam Test',
    ops: [{ op: 'object.create', name: 'Box', components: { MeshRenderer: { mesh: '' } } },
          { op: 'object.create', name: 'Cam', components: { TestCam: {} } }] } });
  const a = await r.json().catch(() => ({}));
  if (!r.ok() || !a.ok) await fail('authoring: ' + JSON.stringify(a).slice(0, 300));
  const pub = await api.post(BASE + '/api/publish', { data: { project: PROJECT } });
  if (!pub.ok()) await fail('publish: ' + pub.status());
  await page0.close();

  for (const backend of ['webgpu', 'webgl2']) {
    const page = await browser.newPage({ viewport: { width: 800, height: 600 } });
    cur = page;
    page.on('pageerror', e => errors.push(backend + ' pageerror: ' + e.message));
    await page.goto(BASE + '/game.html' + (backend === 'webgl2' ? '?gpu=webgl2' : ''));
    await until(page, () => typeof inGame !== 'undefined' && inGame && (GL.backend === 'webgpu' || GL.backend === 'webgl2'), null, 'the game (' + backend + ')');
    const got = await page.evaluate(() => GL.backend);
    if (got !== backend) await fail(`asked for ${backend}, the page runs ${got}`);
    // the project's planes arrived
    await until(page, () => Math.abs(Module._bliss_camera_clip(0) - 0.05) < 1e-6 && Math.abs(Module._bliss_camera_clip(1) - 500) < 1e-3, null, 'project.json camera near/far');
    // red, over-bright, so lighting cannot make it anything else
    await page.evaluate(() => {
      const comps = JSON.parse(UTF8ToString(Module._bliss_components_json())).components;
      const id = n => comps.find(c => c.name === n);
      const find = name => { for (let e = 0; e < Module._bliss_high_index(); e++)
        if (Module._bliss_object_alive(e) && UTF8ToString(Module._bliss_object_name(e)) === name) return e; return -1; };
      const mr = id('MeshRenderer'), box = find('Box');
      const fi = (c, f) => c.fields.findIndex(x => x.name === f);
      Module._bliss_comp_set(mr.id, box, fi(mr, 'tint_r'), 2000);
      Module._bliss_comp_set(mr.id, box, fi(mr, 'tint_g'), 0);
      Module._bliss_comp_set(mr.id, box, fi(mr, 'tint_b'), 0);
      // 0.1 a side from the centre: the renderer sizes a mesh by vis_scale (it does not apply the
      // object's own scale — a separate issue, see the branch notes)
      Module._bliss_comp_set(mr.id, box, fi(mr, 'vis_scale'), 100);
      const tc = id('TestCam');
      window.__cam = (dist, near, far) => {
        const cam = find('Cam');
        Module._bliss_comp_set(tc.id, cam, fi(tc, 'dist'), dist);
        Module._bliss_comp_set(tc.id, cam, fi(tc, 'near'), near);
        Module._bliss_comp_set(tc.id, cam, fi(tc, 'far'), far);
        window.__f = Module._bliss_frame_number();
      };
    });
    const centre = async () => {
      const png = (await page.screenshot({ clip: { x: 395, y: 295, width: 10, height: 10 } })).toString('base64');
      return page.evaluate(async b64 => {
        const img = new Image();
        await new Promise((res, rej) => { img.onload = res; img.onerror = rej; img.src = 'data:image/png;base64,' + b64; });
        const c = document.createElement('canvas'); c.width = img.width; c.height = img.height;
        const x = c.getContext('2d'); x.drawImage(img, 0, 0);
        const d = x.getImageData(img.width >> 1, img.height >> 1, 1, 1).data;
        return [d[0], d[1], d[2]];
      }, png);
    };
    const red = px => px[0] > 60 && px[0] > px[1] + 40 && px[0] > px[2] + 40;   // lit red; the background is ~(10, 12, 20)
    // set the camera, let frames run, read the centre
    const shot = async (dist, near, far, label) => {
      await page.evaluate(([d, n, f]) => window.__cam(d, n, f), [dist, near, far]);
      await until(page, () => Module._bliss_frame_number() > window.__f + 6, null, 'frames after ' + label);
      return centre();
    };

    // 1. the project's 5 cm near plane: the cube 15..35 cm away is drawn
    let px = await shot(250, 0, 0, 'near 0.05');
    if (!red(px)) await fail(`${backend}: the cube 15-35 cm from the eye is not drawn at near 0.05 (centre ${px})`);
    ok(`${backend}: near 0.05 from project.json draws a surface 15 cm from the eye`);
    // 2. near 1: 1.5 away is drawn (WebGPU used to cut anything under ~2)
    px = await shot(1600, 1000, 9000000, 'near 1, 1.6 away');
    if (!red(px)) await fail(`${backend}: at near 1 a surface 1.5 away is cut (centre ${px}) — the clip z range`);
    ok(`${backend}: near 1 draws a surface 1.5 from the eye (no more cut under ~2x the near plane)`);
    // 3. near 1: 0.6..0.8 away is cut
    px = await shot(700, 1000, 9000000, 'near 1, 0.7 away');
    if (red(px)) await fail(`${backend}: at near 1 a cube 0.6-0.8 away is still drawn (centre ${px}): ` + JSON.stringify(await page.evaluate(() => {
      let box = -1; for (let e = 0; e < Module._bliss_high_index(); e++) if (Module._bliss_object_alive(e) && UTF8ToString(Module._bliss_object_name(e)) === 'Box') box = e;
      const eye = Module._bliss_camera_eye() >> 2;
      return { scale: Module._bliss_object_get_scale_milli(box), near: Module._bliss_camera_clip(0), far: Module._bliss_camera_clip(1),
               eye: [0, 1, 2].map(k => Module.HEAPF32[eye + k]), objects: Module._bliss_object_count() }; })));
    ok(`${backend}: near 1 cuts a cube 0.6-0.8 from the eye`);
    await page.close();
  }

  if (errors.length) await fail('page errors:\n  ' + errors.join('\n  '));
  ok('no page errors');
  await browser.close();
  console.log('e2e_camera_near: PASS — the clip planes are the project\'s, on WebGPU and WebGL2');
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + (e.stack || e.message)); process.exit(1); });
