#!/usr/bin/env node
// PER-AXIS DRAW SCALE (2026-11-27; docs/lighting.md ▸ Per-axis scale), in Edge.
//
//   BLISS_PORT=8318 BLISS_CHROMIUM=<edge> node tests/e2e_mesh_axis_scale.js [--shots dir]
//
// MeshRenderer.scale_x / scale_y / scale_z draw ONE mesh at any proportions: a unit box at 1 x 3 x
// 0.2, a unit sphere as an ellipsoid, each copy its own shape and still one instanced draw. The
// proof is a comparison: the same scene drawn twice from the same camera, once with unit meshes
// SCALED PER AXIS and once with meshes BAKED to those shapes (their vertices scaled, their normals
// worked out analytically) and drawn at scale 1. Geometry and lighting must agree pixel for pixel
// (within rasterisation noise). A negative control bakes the ellipsoid with the unit sphere's
// normals, the classic mistake (normals not inverse-transposed): that one must NOT agree, or the
// comparison proves nothing.
//
// Every render path: the ADVANCED model (WebGPU), the simple model on WebGPU, and WebGL2
// (game.html?gpu=webgl2), each from the published player page. Also: the instance records carry
// the axes, and the four boxes and the two spheres are one draw command each.
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');
const { settle, pinGraphics } = require('./lib/settle.js');

const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const SHOTS = arg('shots', null);
const GPU_ARGS = ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'];
let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };

// ---- meshes (.bmesh v1: 'BMSH', version, vertex count, index count, texture bytes; then
// pos3 nrm3 uv2 per vertex, u16 indices, no texture) ------------------------------------------
function bmesh(verts, idx) {
  const vc = verts.length / 8, ic = idx.length, pad = ic % 2 ? 2 : 0;
  const buf = Buffer.alloc(20 + vc * 32 + ic * 2 + pad);
  buf.writeUInt32LE(0x48534D42, 0); buf.writeUInt32LE(1, 4); buf.writeUInt32LE(vc, 8); buf.writeUInt32LE(ic, 12); buf.writeUInt32LE(0, 16);
  for (let i = 0; i < verts.length; i++) buf.writeFloatLE(verts[i], 20 + i * 4);
  for (let i = 0; i < ic; i++) buf.writeUInt16LE(idx[i], 20 + vc * 32 + i * 2);
  return buf;
}
// a box of side 1 at the origin, scaled to s (its faces' normals stay the axes)
function box(s = [1, 1, 1]) {
  const v = [], idx = [];
  const faces = [[0, 1], [0, -1], [1, 1], [1, -1], [2, 1], [2, -1]];
  for (const [ax, sg] of faces) {
    const u = (ax + 1) % 3, w = (ax + 2) % 3, base = v.length / 8;
    for (const [a, b] of [[-1, -1], [1, -1], [1, 1], [-1, 1]]) {
      const p = [0, 0, 0], n = [0, 0, 0];
      p[ax] = 0.5 * sg; p[u] = 0.5 * a * sg; p[w] = 0.5 * b; n[ax] = sg;
      v.push(p[0] * s[0], p[1] * s[1], p[2] * s[2], n[0], n[1], n[2], (a + 1) / 2, (b + 1) / 2);
    }
    idx.push(base, base + 1, base + 2, base, base + 2, base + 3);
  }
  return bmesh(v, idx);
}
// a UV sphere of diameter 1 scaled to s: with `rightNormals`, the ellipsoid's own normals
// (the unit sphere's divided by s, normalised); without, the unit sphere's (the mistake)
function sphere(s = [1, 1, 1], rightNormals = true) {
  const v = [], idx = [], R = 32, C = 48;
  for (let i = 0; i <= R; i++) {
    const th = Math.PI * i / R;
    for (let j = 0; j <= C; j++) {
      const ph = 2 * Math.PI * j / C;
      const u = [Math.sin(th) * Math.cos(ph), Math.cos(th), Math.sin(th) * Math.sin(ph)];
      let n = rightNormals ? [u[0] / s[0], u[1] / s[1], u[2] / s[2]] : u.slice();
      const l = Math.hypot(...n) || 1; n = n.map(x => x / l);
      v.push(0.5 * u[0] * s[0], 0.5 * u[1] * s[1], 0.5 * u[2] * s[2], n[0], n[1], n[2], j / C, i / R);
    }
  }
  for (let i = 0; i < R; i++) for (let j = 0; j < C; j++) {
    const a = i * (C + 1) + j, b = a + C + 1;
    idx.push(a, b, a + 1, a + 1, b, b + 1);
  }
  return bmesh(v, idx);
}

// what is drawn: unit meshes scaled per axis (phase "scaled"), the same shapes baked ("baked"),
// and the ellipsoid baked with the wrong normals ("wrong", the negative control)
const BOXES = [[-3.3, [1, 3, 0.2]], [-1.1, [0.5, 1, 1]], [1.1, [2, 0.5, 1]], [3.3, [1, 1, 1]]];
const SPHERES = [[-1.6, [1, 3, 0.2]], [1.6, [2, 1, 1.2]]];
const ROT = '-122 259 32 958';            // turned about two axes: the per-axis scale is in the mesh's frame
const milli = a => a.map(x => Math.round(x * 1000));
function scene() {
  const c = (n, f) => `<c n="${n}" ${Object.entries(f).map(([k, x]) => `${k}="${x}"`).join(' ')}/>`;
  const mr = (mesh, vis, axes) => c('MeshRenderer', { mesh, tint_r: 1000, tint_g: 1000, tint_b: 1000, vis_scale: 1000,
    visible: vis ? 1000 : 0, material: '', cast_shadows: 0, variant: 0, scale_x: axes[0], scale_y: axes[1], scale_z: axes[2] });
  const o = (name, x, y, comp) => `  <o name="${name}" pos="${Math.round(x * 1000)} ${Math.round(y * 1000)} 0" rot="${ROT}" scale="1000">${comp}</o>`;
  const out = ['<?xml version="1.0" encoding="UTF-8"?>', '<scene format="3" name="Axis Scale" speed_milli="1000">',
    '  <o name="Environment" pos="0 0 0" rot="-259 0 0 966" scale="1000">' +
    c('Environment', { sky_r: 10, sky_g: 10, sky_b: 14, sky_texture: '', sky_tint_r: 1000, sky_tint_g: 1000, sky_tint_b: 1000,
      ambient_r: 1000, ambient_g: 1000, ambient_b: 1000, ground_r: 600, ground_g: 600, ground_b: 600, ambient: 250,
      fog_r: 0, fog_g: 0, fog_b: 0, fog_density: 0, fog_start: 0, exposure: 1000, shafts: 0 }) +
    c('Light', { on: 1000, intensity: 1400, col_r: 1000, col_g: 1000, col_b: 1000, shadows: 0, shadow_distance: 30000 }) + '</o>'];
  BOXES.forEach(([x, s], k) => {
    out.push(o(`scaled box ${k}`, x, 0, mr('ax_box', true, milli(s))));
    out.push(o(`baked box ${k}`, x, 0, mr(`ax_box_${k}`, false, [1000, 1000, 1000])));
  });
  SPHERES.forEach(([x, s], k) => {
    out.push(o(`scaled sphere ${k}`, x, 3.6, mr('ax_sphere', true, milli(s))));
    out.push(o(`baked sphere ${k}`, x, 3.6, mr(`ax_sphere_${k}`, false, [1000, 1000, 1000])));
  });
  out.push(o('wrong sphere 0', SPHERES[0][0], 3.6, mr('ax_sphere_wrong', false, [1000, 1000, 1000])));
  out.push('</scene>', '');
  return out.join('\n');
}

// in the page: show one phase, draw a few frames, return its instance records and draw list (the picture is
// captured once it has settled: shoot below)
const SHOOT = `(async ({ phase, render }) => {
  const MR = Module.ccall('bliss_comp_find', 'number', ['string'], ['MeshRenderer']);
  for (let i = 0; i < Module._bliss_comp_count(MR); i++) {
    const e = Module._bliss_comp_instance_entity(MR, i);
    const nm = Module.UTF8ToString(Module._bliss_object_name(e));
    const on = phase === 'scaled' ? nm.startsWith('scaled')
             : phase === 'baked' ? nm.startsWith('baked')
             : (nm.startsWith('baked') && nm !== 'baked sphere 0') || nm === 'wrong sphere 0';
    Module._bliss_comp_set(MR, e, 5, on ? 1000 : 0);          // visible (and so shown)
  }
  // the page's own loop draws it: wait for a few of its frames
  for (let i = 0; i < 6; i++) await new Promise(r => requestAnimationFrame(r));
  // the instance records and the draw list, as drawn
  const n = Module._bliss_rendered_instances(), F = Module._bliss_render_instance_floats();
  const ip = Module._bliss_render_instances() >> 2, inst = [];
  for (let k = 0; k < n; k++) inst.push([12, 13, 14].map(q => +Module.HEAPF32[ip + k * F + q].toFixed(3)));
  const dl = Module._bliss_render_draw_list() >> 2, cmds = [];
  for (let k = 0; k < Module.HEAP32[dl]; k++) cmds.push(Module.HEAP32[dl + 3 + k * 3]);
  return { inst, cmds, floats: F };
})`;
// the frame as the page shows it: a screenshot of the canvas (every backend, WebGL2 included,
// whose drawing buffer is gone once composited), decoded in the page. Taken once the picture has SETTLED
// (tests/lib/settle.js): showing a phase dirties the cube shadows, which redraw a few a frame, and a fixed
// six frames was not enough under load (the comparison read 2-42% apart run to run).
async function shoot(pg, phase, render) {
  const info = await pg.evaluate(([src, o]) => (new Function('return ' + src))()(o), [SHOOT, { phase, render }]);
  const st = await settle(pg, { min: 6, timeout: 20000 });
  if (!st.settled) bad(`${phase}: the picture did not settle in ${st.ms} ms (${st.frames} frames, still moving by ${st.diff})`);
  const b64 = (await pg.locator('#glcanvas').screenshot()).toString('base64');
  const img = await pg.evaluate(async b => {
    const bmp = await createImageBitmap(await (await fetch('data:image/png;base64,' + b)).blob());
    const c = document.createElement('canvas'); c.width = bmp.width; c.height = bmp.height;
    const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(bmp, 0, 0);
    return { W: bmp.width, H: bmp.height, px: Array.from(g.getImageData(0, 0, bmp.width, bmp.height).data) };
  }, b64);
  if (SHOTS) { fs.mkdirSync(SHOTS, { recursive: true }); fs.writeFileSync(path.join(SHOTS, `axis-${await pg.evaluate(() => GL.backend + '-' + (typeof BlissLighting !== 'undefined' ? BlissLighting.model : 'simple'))}-${phase}.png`), Buffer.from(b64, 'base64')); }
  return { ...info, ...img, settle: st, drawCalls: await pg.evaluate(() => typeof drawCalls !== 'undefined' ? drawCalls : -1) };
}

// how alike two frames are: pixels where any channel differs by more than 24, of the pixels that
// are not background in either, in the rectangle [x0, x1) x [y0, y1) (fractions of the frame)
function compare(a, b, x0 = 0, x1 = 1, y0 = 0, y1 = 1) {
  const W = a.W, H = a.H;
  let fg = 0, differ = 0, sum = 0;
  for (let y = Math.floor(y0 * H); y < Math.floor(y1 * H); y++)
    for (let x = Math.floor(x0 * W); x < Math.floor(x1 * W); x++) {
      const o = (y * W + x) * 4;
      const bgA = a.px[o] < 24 && a.px[o + 1] < 24 && a.px[o + 2] < 30, bgB = b.px[o] < 24 && b.px[o + 1] < 24 && b.px[o + 2] < 30;
      if (bgA && bgB) continue;
      ++fg;
      const d = Math.max(Math.abs(a.px[o] - b.px[o]), Math.abs(a.px[o + 1] - b.px[o + 1]), Math.abs(a.px[o + 2] - b.px[o + 2]));
      sum += d;
      if (d > 24) ++differ;
    }
  return { fg, differ, frac: fg ? differ / fg : 1, mean: fg ? sum / fg : 0 };
}
function png(frame, file) {   // a quick look for a human (--shots): written as a PPM, no dependency
  const { W, H, px } = frame, head = Buffer.from(`P6 ${W} ${H} 255\n`), body = Buffer.alloc(W * H * 3);
  for (let i = 0; i < W * H; i++) { body[i * 3] = px[i * 4]; body[i * 3 + 1] = px[i * 4 + 1]; body[i * 3 + 2] = px[i * 4 + 2]; }
  fs.writeFileSync(file, Buffer.concat([head, body]));
}

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'axisscale');
  const browsers = [];
  const done = code => { proj.cleanup(); Promise.all(browsers.map(b => b.close().catch(() => {}))).then(() => process.exit(code)); };
  try {
    const A = path.join(proj.dir, 'assets');
    fs.writeFileSync(path.join(A, 'ax_box.bmesh'), box());
    BOXES.forEach(([, s], k) => fs.writeFileSync(path.join(A, `ax_box_${k}.bmesh`), box(s)));
    fs.writeFileSync(path.join(A, 'ax_sphere.bmesh'), sphere());
    SPHERES.forEach(([, s], k) => fs.writeFileSync(path.join(A, `ax_sphere_${k}.bmesh`), sphere(s)));
    fs.writeFileSync(path.join(A, 'ax_sphere_wrong.bmesh'), sphere(SPHERES[0][1], false));
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'axis.bscene'), scene());
    const pjPath = path.join(proj.dir, 'project.json');
    const pj0 = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj0.scenes = ['axis.bscene']; pj0.default_scene = 'axis.bscene';

    const browser = await chromium.launch({ executablePath: require('./chromium_path.js'), args: GPU_ARGS });
    browsers.push(browser);
    const ctx = await browser.newContext({ viewport: { width: 960, height: 640 }, deviceScaleFactor: 1 });
    await login(ctx.request);

    const RUNS = [
      // ?gfxbench=0: no first-run benchmark stepping the presets mid-test; nolock: never a real pointer lock
      { label: 'advanced model, WebGPU', model: 'advanced', query: '?gfxbench=0&nolock=1', want: 'webgpu' },
      { label: 'simple model, WebGPU', model: 'simple', query: '?gfxbench=0&nolock=1', want: 'webgpu' },
      { label: 'simple model, WebGL2', model: 'simple', query: '?gpu=webgl2&gfxbench=0&nolock=1', want: 'webgl2' },
    ];
    let lastModel = null;
    for (const run of RUNS) {
      if (run.model !== lastModel) {
        fs.writeFileSync(pjPath, JSON.stringify({ ...pj0, lighting_model: run.model }, null, 2) + '\n');
        const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: proj.name }, timeout: 300000 });
        if (!pub.ok()) { bad(`publish (${run.model}): ${pub.status()} ${(await pub.text()).slice(0, 300)}`); return done(1); }
        lastModel = run.model;
      }
      const g = await ctx.newPage();
      const errs = [];
      g.on('pageerror', e => errs.push(e.message));
      g.on('console', m => { if (m.type() === 'error' && !/Failed to load resource|favicon/.test(m.text())) errs.push(m.text()); });
      await g.goto(BASE + '/game.html' + run.query);
      try {
        await g.waitForFunction(() => typeof Module !== 'undefined' && Module._bliss_current_tick && Module._bliss_current_tick() > 2 &&
          typeof GL !== 'undefined' && (GL.backend === 'webgpu' || GL.backend === 'webgl2') && typeof meshIds !== 'undefined' &&
          ['ax_box', 'ax_sphere', 'ax_box_0', 'ax_box_1', 'ax_box_2', 'ax_box_3', 'ax_sphere_0', 'ax_sphere_1', 'ax_sphere_wrong']
            .every(m => meshIds[m] !== undefined), null, { timeout: 60000, polling: 100 });
      } catch (e) { bad(`${run.label}: the page and its meshes did not load`); await g.close(); continue; }
      const backend = await g.evaluate(() => GL.backend);
      if (backend !== run.want) { console.log(`  skip — ${run.label}: the page is on ${backend}`); await g.close(); continue; }
      if (run.model === 'advanced' && await g.evaluate(() => typeof BlissLighting !== 'undefined' && BlissLighting.model) !== 'advanced') {
        bad(`${run.label}: the advanced model is not drawing`); await g.close(); continue;
      }
      // one preset, dynamic resolution off: both pictures at the same render scale (tests/lib/settle.js)
      await pinGraphics(g);
      await g.evaluate(() => Module._bliss_camera_look_at(0, 1.6, 0, Math.PI, 0.18, 11.5));
      const render = 'renderViewport';
      const S = await shoot(g, 'scaled', render), B = await shoot(g, 'baked', render), X = await shoot(g, 'wrong', render);
      if (!(S.drawCalls > 0)) bad(`${run.label}: the page drew ${S.drawCalls} draw calls`);
      // the records carry the axes; the boxes and the spheres are one draw command each
      const want = [...BOXES.map(b => b[1]), ...SPHERES.map(s => s[1])].map(a => a.join(',')).sort();
      const got = S.inst.map(a => a.join(',')).sort();
      if (S.floats !== 16 || JSON.stringify(got) !== JSON.stringify(want)) bad(`${run.label}: the records' axes are ${JSON.stringify(got)}, want ${JSON.stringify(want)}`);
      else ok(`${run.label}: six instance records carry their axes (${S.floats} floats a record)`);
      if (JSON.stringify([...S.cmds].sort()) !== JSON.stringify([2, 4])) bad(`${run.label}: draw commands ${JSON.stringify(S.cmds)}, want the 4 boxes and the 2 spheres as one each`);
      else ok(`${run.label}: the four boxes are one instanced draw and the two spheres another`);
      // scaled per axis == baked, everywhere
      const all = compare(S, B), boxes = compare(S, B, 0, 1, 0.5, 1), spheres = compare(S, B, 0, 1, 0, 0.5);
      if (!(all.fg > 2000 && all.frac < 0.02 && all.mean < 4))
        bad(`${run.label}: scaled and baked differ: ${(all.frac * 100).toFixed(2)}% of ${all.fg} pixels, mean ${all.mean.toFixed(2)}`);
      else ok(`${run.label}: scaled per axis = baked (boxes ${(boxes.frac * 100).toFixed(2)}%, spheres ${(spheres.frac * 100).toFixed(2)}% of pixels apart, mean ${all.mean.toFixed(2)}, of ${all.fg}; settled after ${S.settle.frames} / ${B.settle.frames} frames)`);
      // the negative control: the ellipsoid with the unit sphere's normals must stand out
      const left = compare(S, X, 0, 0.5, 0, 0.5), same = compare(S, B, 0, 0.5, 0, 0.5);
      if (!(left.frac > 0.01 && left.frac > 10 * same.frac)) bad(`${run.label}: the wrong-normal ellipsoid is not told apart (${(left.frac * 100).toFixed(2)}% apart): the comparison proves nothing`);
      else ok(`${run.label}: the same ellipsoid with uncorrected normals is ${(left.frac * 100).toFixed(0)}% different (the comparison sees lighting)`);
      if (errs.length) bad(`${run.label}: page errors: ${errs.slice(0, 3).join(' | ')}`);
      await g.close();
    }
  } catch (e) { bad(e.stack || String(e)); }
  if (failures) { console.error(`E2E AXIS SCALE: ${failures} FAILED`); return done(1); }
  console.log('E2E AXIS SCALE: ALL PASS');
  done(0);
})();
