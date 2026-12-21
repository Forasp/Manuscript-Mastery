// probe_far_depth.js: how often two faces a few millimetres apart swap their depth order, far from the origin, with
// the projection the shaders used before (the view-projection times the world position, all float32) and with the
// camera-relative one (rhi_lighting.js ▸ Far from the origin: vp × translate(org) made in float64, the vertex as
// (iPos − org) + its offset). No browser: the GPU's float32 arithmetic is emulated with Math.fround, once with every
// product and sum rounded (no fused multiply-add) and once with each dot product rounded once (as a fused one would),
// so either kind of GPU is covered. The depth goes into a 24-bit buffer, as the passes' depth24plus may.
//
//   node bliss/tests/probe_far_depth.js [--views N] [--gap mm] [--out file.json]
//
// A room's wall at x = D (D = 0, 250, 1000, 2000, 7750 m), a panel `gap` mm proud of it; the eye 0.5 to 6 m in front of it,
// at 1.2 to 1.9 m high, looking at a random point of the wall; near 0.05, far 500 (project.json "camera"). A flip is a
// sample where the panel's depth is not less than the plaster's behind it (the plaster would show through).
'use strict';
const args = process.argv.slice(2);
const arg = (k, d) => { const i = args.indexOf(k); return i >= 0 ? args[i + 1] : d; };
const VIEWS = +arg('--views', 4000), GAP = +arg('--gap', 12) / 1000, OUT = arg('--out', '');
const SAMPLES = 16, NEAR = 0.05, FAR = 500, FOV = 70 * Math.PI / 180, ASPECT = 16 / 9, SNAP = 64;
const f = Math.fround;

// a seeded generator, so a run is the same every time
let seed = 12345;
const rnd = () => { seed = (seed * 1664525 + 1013904223) >>> 0; return seed / 4294967296; };

// the engine's view-projection, as bliss/game/player.cpp makes it: float32 throughout, column-major
function engineVP(eye, target) {
  const e = eye.map(f);
  let fw = [target[0] - eye[0], target[1] - eye[1], target[2] - eye[2]];
  const fl = Math.hypot(...fw); fw = fw.map(v => f(v / fl));
  let r = [-fw[2], 0, fw[0]];                                         // right: forward × up (0, 1, 0)
  const rl = Math.hypot(...r); r = r.map(v => f(v / rl));
  const u = [f(r[1] * fw[2] - r[2] * fw[1]), f(r[2] * fw[0] - r[0] * fw[2]), f(r[0] * fw[1] - r[1] * fw[0])];
  const pf = f(1 / Math.tan(FOV / 2)), pa = f(pf / ASPECT), pb = pf;
  const pc = f((FAR + NEAR) / (NEAR - FAR)), pd = f((2 * FAR * NEAR) / (NEAR - FAR));
  const dot3 = (a, b) => f(f(f(a[0] * b[0]) + f(a[1] * b[1])) + f(a[2] * b[2]));
  const vr = [r[0], r[1], r[2], f(-dot3(r, e))];
  const vu = [u[0], u[1], u[2], f(-dot3(u, e))];
  const vf = [f(-fw[0]), f(-fw[1]), f(-fw[2]), dot3(fw, e)];
  const M = new Float32Array(16);
  for (let c = 0; c < 4; c++) {
    M[c * 4] = f(pa * vr[c]); M[c * 4 + 1] = f(pb * vu[c]);
    M[c * 4 + 2] = f(f(pc * vf[c]) + f(pd * (c === 3 ? 1 : 0))); M[c * 4 + 3] = f(-vf[c]);
  }
  return M;
}
// the shift, in float64 then stored as float32 (rhi_lighting.js shiftM)
function shiftM(M, O) {
  const out = new Float32Array(16);
  for (let r = 0; r < 4; r++) {
    out[r] = M[r]; out[4 + r] = M[4 + r]; out[8 + r] = M[8 + r];
    out[12 + r] = M[r] * O[0] + M[4 + r] * O[1] + M[8 + r] * O[2] + M[12 + r];
  }
  return out;
}
// clip = M × (v, 1) in float32: every op rounded (fma 0), or each row's dot product rounded once (fma 1)
function clip(M, v, fma) {
  const o = [0, 0, 0, 0];
  for (let r = 0; r < 4; r++) {
    if (fma) o[r] = f(M[r] * v[0] + M[4 + r] * v[1] + M[8 + r] * v[2] + M[12 + r]);
    else o[r] = f(f(f(f(M[r] * v[0]) + f(M[4 + r] * v[1])) + f(M[8 + r] * v[2])) + M[12 + r]);
  }
  return o;
}
// the depth written: WebGPU's 0..1 (z' = (z + w) / 2), divided, in a 24-bit buffer
const depthOf = c => Math.round(f(f(0.5 * c[2] + 0.5 * c[3]) / c[3]) * 16777215);

function run(D, mode, fma) {
  seed = 12345 + Math.round(D);            // the same views for both projections at a distance
  let flips = 0, total = 0, views = 0;
  for (let k = 0; k < VIEWS; k++) {
    // the wall: x = D, facing -x; its mesh's origin a few metres from the sample
    const wallX = D;
    const objPos = [wallX, f(1.4 + rnd()), f((rnd() - 0.5) * 8)];
    const eye = [wallX - (0.5 + rnd() * 5.5), 1.2 + rnd() * 0.7, (rnd() - 0.5) * 8];
    const target = [wallX, 0.3 + rnd() * 2.2, eye[2] + (rnd() - 0.5) * 6];
    const VP = engineVP(eye, target);
    const O = [0, 1, 2].map(i => Math.round(f(eye[i]) / SNAP) * SNAP);
    const VPO = shiftM(VP, O);
    let viewFlips = 0;
    for (let s = 0; s < SAMPLES; s++) {
      // a point of the wall near the target, as an offset from the mesh's origin (the mesh's own float32 vertex)
      const p = [wallX, target[1] + (rnd() - 0.5) * 0.6, target[2] + (rnd() - 0.5) * 0.6];
      const aPl = [f(p[0] - objPos[0]), f(p[1] - objPos[1]), f(p[2] - objPos[2])];
      const aPn = [f(aPl[0] - GAP), aPl[1], aPl[2]];                   // the panel: GAP nearer the eye (toward -x)
      const pos = a => mode === 'world'
        ? clip(VP, [f(objPos[0] + a[0]), f(objPos[1] + a[1]), f(objPos[2] + a[2])], fma)
        : clip(VPO, [f(f(objPos[0] - O[0]) + a[0]), f(f(objPos[1] - O[1]) + a[1]), f(f(objPos[2] - O[2]) + a[2])], fma);
      const cPl = pos(aPl), cPn = pos(aPn);
      if (cPl[3] < NEAR || cPn[3] < NEAR) continue;                     // behind the eye
      const ndcX = cPl[0] / cPl[3], ndcY = cPl[1] / cPl[3];
      if (Math.abs(ndcX) > 1 || Math.abs(ndcY) > 1) continue;          // off screen
      total++;
      if (depthOf(cPn) >= depthOf(cPl)) { flips++; viewFlips++; }
    }
    if (viewFlips) views++;
  }
  return { distance_m: D, projection: mode, fma: !!fma, samples: total, flips, flip_pct: +(100 * flips / Math.max(1, total)).toFixed(3),
           views_with_a_flip: views, views_pct: +(100 * views / VIEWS).toFixed(2) };
}

const rows = [];
for (const D of [0, 250, 1000, 2000, 7750])
  for (const fma of [0, 1])
    for (const mode of ['world', 'relative']) rows.push(run(D, mode, fma));
console.log(`gap ${GAP * 1000} mm, ${VIEWS} views x ${SAMPLES} samples, near ${NEAR} far ${FAR}`);
console.log('distance  fma  projection  samples   flips   flip %   views with a flip');
for (const r of rows)
  console.log(`${String(r.distance_m).padStart(8)}  ${r.fma ? 'yes' : 'no '}  ${r.projection.padEnd(10)}  ${String(r.samples).padStart(7)}  ${String(r.flips).padStart(6)}  ${String(r.flip_pct).padStart(7)}  ${r.views_with_a_flip} (${r.views_pct}%)`);
if (OUT) require('fs').writeFileSync(OUT, JSON.stringify({ gap_mm: GAP * 1000, views: VIEWS, samples_per_view: SAMPLES, rows }, null, 1));
const bad = rows.filter(r => r.projection === 'relative' && r.flips > 0);
console.log(bad.length ? `FAR DEPTH: FAIL (${bad.length} relative rows flip)` : 'FAR DEPTH: PASS (the camera-relative projection never flips)');
process.exit(bad.length ? 1 : 0);
