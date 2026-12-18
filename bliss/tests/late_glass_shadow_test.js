#!/usr/bin/env node
// A LAMP'S SHADOW WHEN ITS GLASS COMES LATE (shell/rhi_lighting.js > loadMaterial; Node only, no GPU). Glass, a flame: their
// .bmat says they cast no shadow. A mesh is drawn as soon as it is in, its .bmat a moment later or sooner, so a lamp's
// shadow map can be drawn with the glass as a solid shade. It has to be drawn again once the .bmat says otherwise.
// The whole module runs here, on a device that only counts what is drawn into each pass.
//   node bliss/tests/late_glass_shadow_test.js [--lighting <another rhi_lighting.js>]
'use strict';
const fs = require('fs');
const path = require('path');
const arg = process.argv.indexOf('--lighting');
const file = arg > 0 ? process.argv[arg + 1] : path.join(__dirname, '..', 'shell', 'rhi_lighting.js');

// ---- the device: every call answers something, and a pass into a lamp's map keeps its instances ----
const any = () => new Proxy(function () {}, { get: (t, k) => k === 'then' ? undefined : k === Symbol.toPrimitive ? () => 0 : k in t ? t[k] : any(), apply: () => any() });
let cubeMap = null, mapDraws = null;                       // the cube shadow array; null, or the instances drawn into it this frame
const device = new Proxy({}, { get: (t, k) => ({
  createTexture: d => { const tex = { d, width: 4, height: 4, createView: () => ({ tex }), destroy() {} };
                        if (d.format === 'depth32float' && d.size[2] % 6 === 0) cubeMap = tex; return tex; },
  createBuffer: d => ({ size: d.size, destroy() {}, getMappedRange: () => new ArrayBuffer(d.size), unmap() {}, mapAsync: async () => {} }),
  createRenderPipelineAsync: async () => ({ getBindGroupLayout: any }),
  createComputePipelineAsync: async () => ({ getBindGroupLayout: any }),
  createCommandEncoder: () => new Proxy({}, { get: (e, m) => m !== 'beginRenderPass' ? (m === 'finish' ? () => ({}) : any()) : d => {
    const into = d.depthStencilAttachment && d.depthStencilAttachment.view && d.depthStencilAttachment.view.tex === cubeMap;
    if (into && !mapDraws) mapDraws = 0;
    return new Proxy({}, { get: (p, f) => f === 'draw' ? (v, n) => { if (into) mapDraws += n; } : () => {} });
  } }),
  queue: { writeBuffer() {}, writeTexture() {}, submit() {}, copyExternalImageToTexture() {}, onSubmittedWorkDone: async () => {} },
  limits: {}, features: new Set(),
})[k] || (() => ({})) });
const flags = new Proxy({}, { get: () => 1 });
Object.assign(globalThis, { GPUBufferUsage: flags, GPUTextureUsage: flags, GPUShaderStage: flags, GPUMapMode: flags });

// ---- the materials, as rhi_webgpu.js keeps them ----
const MATS = new Map();
globalThis.BlissWebGPU = { material: n => MATS.get(n) || null, setMaterial: (name, def) => { const m = { name, def, tex: {}, version: 1 }; MATS.set(name, m); return m; },
                           materialReady: () => true };

// ---- the engine: one lamp, and 1 m round it a shade ("Glass") and a wall ("Wall"), one of each ----
const NAMES = ['', 'Glass', 'Wall'], buf = new ArrayBuffer(65536), I32 = new Int32Array(buf), F32 = new Float32Array(buf);
const AT = { draw: 16, mats: 64, lights: 128, env: 256, basis: 320, inst: 512 };            // in 4-byte steps
const INST = 16, LIGHT = 24;
I32.set([2, /* mesh, first, count */ 1, 0, 1, 2, 1, 1], AT.draw);
for (const [k, x] of [[0, 0.5], [1, 1]]) {
  const o = AT.inst + k * INST;
  F32.set([x, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0], o);                             // pose, scale, tint, casts, scale by axis
}
F32.set([0, 0, 1, 1, 0, 0, 0, 1, 0], AT.basis);
// render_lights.inc's rule: a map is dirty until drawn, then only if something in its hash changed (a mesh, its material's
// NUMBER, a pose, a size; none does here) or after bliss_render_lights_invalidate
let drawn = false;
const Module = { HEAPF32: F32, HEAP32: I32,
  _bliss_render_lights: () => { F32.set([1, 0, 0, 0, 5, 1, 1, 1, 0, 0, 0, 0, 0, /* slot */ 0, 0, 7, drawn ? 0 : 1, 0, 1, 1, 0, 0, 0, 0], AT.lights); drawn = true; return AT.lights * 4; },
  _bliss_render_lights_invalidate: () => { drawn = false; },
  _bliss_render_light_count: () => 1, _bliss_render_light_stride: () => LIGHT, _bliss_render_env: () => AT.env * 4,
  _bliss_camera_basis: () => AT.basis * 4, _bliss_camera_fov_y: () => 1,
  _bliss_render_draw_list: () => AT.draw * 4, _bliss_render_draw_materials: () => AT.mats * 4 };
const mesh = { vb: {}, count: 3, bc: [0, 0, 0], br: 0.5, bh: [0.5, 0.5, 0.5], tris: 1 };
const S = { device, width: 64, height: 64, canvas: { width: 64, height: 64 }, ctx: any(), format: 'rgba8unorm', meshes: [mesh, mesh, mesh], hasTimestamps: false };
const ID = Float32Array.from({ length: 16 }, (_, i) => i % 5 ? 0 : 1);

(async () => {
  let bad = 0;
  const check = (ok, what) => { if (!ok) bad++; console.log(`  ${ok ? 'ok  ' : 'FAIL'} ${what}`); };
  const BlissLighting = new Function('module', fs.readFileSync(file, 'utf8') + '\nreturn BlissLighting;')({});
  BlissLighting.setModel('advanced', Module, { shadow_lights: 1 });
  BlissLighting.init(S);
  for (let i = 0; i < 50 && !BlissLighting.ready; i++) await new Promise(r => setTimeout(r, 5));
  if (!BlissLighting.ready) throw new Error('the lighting did not start on the pretend device');
  // one frame: null when the lamp's map was not drawn, else how many meshes it holds a face of
  const frame = () => {
    mapDraws = null;
    const X = BlissLighting.frameInputs(Module, 'webgpu', i => NAMES[i], null);
    BlissLighting.render(S, ID, [0, 0, 0], { sky: [0, 0, 0] }, F32.subarray(AT.inst, AT.inst + 2 * INST), I32.subarray(AT.draw, AT.draw + 7), i => i, null, X, () => 0, () => false);
    return mapDraws;
  };
  const url = () => null;
  BlissLighting.loadMaterial('Wall', { base_color: [1, 1, 1] }, url, { lazy: true });
  const solid = frame();
  check(solid > 0, `the lamp's map is drawn with the shade solid, its .bmat not in yet (${solid} draws)`);
  check(frame() === null, 'nothing new: not drawn again');
  BlissLighting.loadMaterial('Glass', { base_color: [1, 1, 1], cast_shadows: false }, url, { lazy: true });
  const clear = frame();
  check(clear !== null && clear > 0 && clear < solid, `the .bmat says it casts none: drawn again without it (${clear === null ? 'NOT drawn again' : clear + ' draws'})`);
  check(frame() === null, '...once');
  BlissLighting.loadMaterial('Glass', { base_color: [1, 0, 0], opacity: 0.2 }, url, { lazy: true });
  check(frame() === null, 'changed, and still casting none: not drawn again');
  BlissLighting.loadMaterial('Glass', { base_color: [1, 0, 0] }, url, { lazy: true });
  check(frame() === solid, 'made solid: drawn again with it');
  BlissLighting.loadMaterial('Other', { base_color: [1, 1, 1] }, url, { lazy: true });
  check(frame() === null, 'a material that casts, as was taken for granted: not drawn again');
  // the cost: one redraw for all that land between two frames, one each when they land a frame apart, none for what casts
  const glass = n => BlissLighting.loadMaterial(n, { base_color: [1, 1, 1], cast_shadows: false }, url, { lazy: true });
  const redraws = n => { let k = 0; for (let i = 0; i < n; i++) if (frame() !== null) k++; return k; };
  for (let i = 0; i < 10; i++) glass('Together ' + i);
  const together = redraws(5);
  check(together === 1, `ten land between two frames: drawn again ${together} time(s), want 1`);
  let apart = 0;
  for (let i = 0; i < 10; i++) { glass('Apart ' + i); apart += redraws(1); }
  check(apart === 10 && redraws(5) === 0, `ten land a frame apart: drawn again ${apart} times, want 10 and then none`);
  let casting = 0;
  for (let i = 0; i < 100; i++) { BlissLighting.loadMaterial('Casts ' + i, { base_color: [1, 1, 1] }, url, { lazy: true }); casting += redraws(1); }
  check(casting === 0, `a hundred that cast, a frame apart: drawn again ${casting} times, want 0`);
  console.log(bad ? `LATE GLASS: ${bad} FAILED` : 'LATE GLASS: PASS');
  process.exit(bad ? 1 : 0);
})().catch(e => { console.error('LATE GLASS: the test did not run: ' + e.stack); process.exit(2); });
