#!/usr/bin/env node
// Bliss — COLLISION PROXIES, end to end (docs/physics.md ▸ Collision proxies from art files).
//
// No browser: tools/mesh_compiler.py turns a .glb into a .bmesh and <mesh>.colliders.json, the
// collider.from_mesh op (tools/scene_ops.js, the one the editor, REST and MCP run) turns the
// proxies into child Collider objects in a headless engine, and the ADVANCED physics model drops
// a book on the surface they make. Proves, for each model:
//   * the colliders line up with the drawing, in BOTH placements the importer offers
//     (--origin authored --length 0, and --origin center with a rescale and a turn);
//   * the op makes one child per proxy, replaces them when run again, and undoes as one step;
//   * a book dropped on the chosen surface comes to rest ON it, asleep.
//
// A built-in synthetic model is always checked EXACTLY (each box proxy's eight corners must be
// vertices of its visual twin — a rotated part, a capsule, a scaled part, a convex tag). Real art
// is added on the command line, each with the proxy to drop a book on:
//
//   node tests/mesh_colliders.js [--engine build/web/bliss.js] [model.glb=SurfaceRegex ...]
//   node tests/mesh_colliders.js art/SM_Bookcase_Standard.glb=Shelf1 art/SM_ReadingDesk.glb=Top
//
// Needs a web build (bliss.js runs under node) and a python with Pillow ($BLISS_PYTHON or python).
'use strict';
const fs = require('fs');
const os = require('os');
const path = require('path');
const { spawnSync } = require('child_process');
const { bootEngine } = require('../tools/scene_compiler.js');
const BlissOps = require('../tools/scene_ops.js');

const REPO = path.join(__dirname, '..');
const PY = process.env.BLISS_PYTHON || 'python';
let failures = 0;
const fail = m => { ++failures; console.log('  FAIL ' + m); };
const ok = m => console.log('  ok   ' + m);

// ---- a synthetic .glb: visual boxes and their COL_ twins, every interesting transform ----
function boxMesh(hx, hy, hz) {
  const p = [];
  for (const z of [-hz, hz]) for (const y of [-hy, hy]) for (const x of [-hx, hx]) p.push(x, y, z);
  const t = [0,1,3, 0,3,2, 4,6,7, 4,7,5, 0,4,5, 0,5,1, 2,3,7, 2,7,6, 0,2,6, 0,6,4, 1,5,7, 1,7,3];
  return { p, t };
}
function writeGlb(file, parts) {
  // parts: [{name, half:[x,y,z], t:[...], r:[x,y,z,w], s:[...], extras}]
  const bin = [], gl = { asset: { version: '2.0' }, scene: 0, scenes: [{ nodes: [] }], nodes: [],
                         meshes: [], accessors: [], bufferViews: [], buffers: [] };
  let off = 0;
  const view = (buf, target) => {
    while (off % 4) { bin.push(Buffer.alloc(1)); ++off; }
    gl.bufferViews.push({ buffer: 0, byteOffset: off, byteLength: buf.length, target });
    bin.push(buf); off += buf.length;
    return gl.bufferViews.length - 1;
  };
  for (const pt of parts) {
    const m = boxMesh(...pt.half);
    const pv = view(Buffer.from(new Float32Array(m.p).buffer), 34962);
    const iv = view(Buffer.from(new Uint16Array(m.t).buffer), 34963);
    gl.accessors.push({ bufferView: pv, componentType: 5126, count: 8, type: 'VEC3',
                        min: pt.half.map(v => -v), max: pt.half });
    gl.accessors.push({ bufferView: iv, componentType: 5123, count: 36, type: 'SCALAR' });
    gl.meshes.push({ name: pt.name, primitives: [{ attributes: { POSITION: gl.accessors.length - 2 },
                                                   indices: gl.accessors.length - 1 }] });
    const node = { name: pt.name, mesh: gl.meshes.length - 1 };
    if (pt.t) node.translation = pt.t;
    if (pt.r) node.rotation = pt.r;
    if (pt.s) node.scale = pt.s;
    if (pt.extras) node.extras = pt.extras;
    gl.nodes.push(node); gl.scenes[0].nodes.push(gl.nodes.length - 1);
  }
  while (off % 4) { bin.push(Buffer.alloc(1)); ++off; }
  const B = Buffer.concat(bin);
  gl.buffers.push({ byteLength: B.length });
  let J = Buffer.from(JSON.stringify(gl));
  if (J.length % 4) J = Buffer.concat([J, Buffer.alloc(4 - J.length % 4, 0x20)]);
  const head = Buffer.alloc(12);
  head.writeUInt32LE(0x46546C67, 0); head.writeUInt32LE(2, 4);
  head.writeUInt32LE(12 + 8 + J.length + 8 + B.length, 8);
  const ch = (len, type) => { const b = Buffer.alloc(8); b.writeUInt32LE(len, 0); b.writeUInt32LE(type, 4); return b; };
  fs.writeFileSync(file, Buffer.concat([head, ch(J.length, 0x4E4F534A), J, ch(B.length, 0x004E4942), B]));
}
const yaw30 = [0, Math.sin(Math.PI / 12), 0, Math.cos(Math.PI / 12)];
const roll90 = [0, 0, Math.SQRT1_2, Math.SQRT1_2];
const SYNTH = [
  { key: 'Base', half: [0.5, 0.05, 0.3], t: [0, 0.05, 0] },
  { key: 'Post', half: [0.05, 0.3, 0.05], t: [0.3, 0.4, 0], r: yaw30, extras: { collider: 'box' } },
  { key: 'Rod', half: [0.04, 0.25, 0.04], t: [-0.3, 0.4, 0.1], r: roll90, extras: { collider: 'capsule' } },
  { key: 'Plate', half: [0.5, 0.5, 0.5], t: [0, 0.5, -0.2], s: [0.4, 0.1, 0.1], extras: { collider: 'convex' } },
];

// ---- reading the compiler's output ----
function bmeshVerts(file) {
  const b = fs.readFileSync(file);
  const n = b.readUInt32LE(8), out = [];
  for (let i = 0; i < n; ++i) out.push([0, 1, 2].map(a => b.readFloatLE(20 + i * 32 + a * 4)));
  return out;
}
function qrot(q, v) {
  const [x, y, z, w] = q, [vx, vy, vz] = v;
  const tx = 2 * (y * vz - z * vy), ty = 2 * (z * vx - x * vz), tz = 2 * (x * vy - y * vx);
  return [vx + w * tx + (y * tz - z * ty), vy + w * ty + (z * tx - x * tz), vz + w * tz + (x * ty - y * tx)];
}
function corners(c) {
  const out = [];
  for (const sx of [-1, 1]) for (const sy of [-1, 1]) for (const sz of [-1, 1]) {
    const l = qrot(c.rot, [sx * c.half[0], sy * c.half[1], sz * c.half[2]]);
    out.push([c.pos[0] + l[0], c.pos[1] + l[1], c.pos[2] + l[2]]);
  }
  return out;
}
function bounds(c) {           // world AABB of one collider record
  if (c.shape === 'convex' && c.hull) return hullBounds(c);
  if (c.shape === 'capsule') {
    const a = qrot(c.rot, [0, c.half_segment, 0]);
    return [0, 1, 2].map(i => [c.pos[i] - Math.abs(a[i]) - c.radius, c.pos[i] + Math.abs(a[i]) + c.radius]);
  }
  const cs = corners(c);
  return [0, 1, 2].map(i => [Math.min(...cs.map(p => p[i])), Math.max(...cs.map(p => p[i]))]);
}
const unionB = bs => [0, 1, 2].map(i => [Math.min(...bs.map(b => b[i][0])), Math.max(...bs.map(b => b[i][1]))]);
const vertsB = vs => [0, 1, 2].map(i => [Math.min(...vs.map(p => p[i])), Math.max(...vs.map(p => p[i]))]);
const maxDiff = (a, b) => Math.max(...[0, 1, 2].flatMap(i => [Math.abs(a[i][0] - b[i][0]), Math.abs(a[i][1] - b[i][1])]));

function compile(glb, outDir, stem, args) {
  fs.mkdirSync(outDir, { recursive: true });
  const r = spawnSync(PY, ['-I', path.join(REPO, 'tools', 'mesh_compiler.py'), glb,
                           path.join(outDir, stem + '.bmesh'), '--no-material', ...args], { encoding: 'utf8' });
  if (r.status !== 0) throw new Error('mesh_compiler failed: ' + (r.stderr || r.stdout));
  const cj = path.join(outDir, stem + '.colliders.json');
  return { verts: bmeshVerts(path.join(outDir, stem + '.bmesh')), idx: bmeshTris(path.join(outDir, stem + '.bmesh')),
           cols: fs.existsSync(cj) ? JSON.parse(fs.readFileSync(cj, 'utf8')) : null };
}

// ---- the physics proof, in a headless engine ----
async function physicsProof(M, outDir, stem, mode, label, drawing) {
  const loadColliders = mesh => {
    const f = path.join(outDir, mesh + '.colliders.json');
    return fs.existsSync(f) ? JSON.parse(fs.readFileSync(f, 'utf8')) : null;
  };
  const s = BlissOps.createSession(M, { loadColliders });
  s.apply([{ op: 'scene.new', name: 'Collider Proof' }]);
  const [{ id: furn }] = s.apply([{ op: 'object.create', name: stem, components: { MeshRenderer: { mesh: stem } } }]);
  const data = loadColliders(stem);
  const nProxies = data.list.length;
  const kids = () => {
    const out = [];
    for (let c = M._bliss_object_first_child(furn); c >= 0; c = M._bliss_object_next_sibling(c)) out.push(c);
    return out;
  };
  // run (N children), run again (still N: replaced), undo the second (N), undo the first (0),
  // run once more for real
  const rA = s.applyUndoable([{ op: 'collider.from_mesh', id: furn }]);
  const n1 = kids().length;
  const rB = s.applyUndoable([{ op: 'collider.from_mesh', id: furn }]);
  const n2 = kids().length;
  s.apply(rB.inverse);
  const n3 = kids().length;
  s.apply(rA.inverse);
  const n4 = kids().length;
  s.apply([{ op: 'collider.from_mesh', id: furn }, { op: 'scene.finish' }]);
  if (n1 === nProxies && n2 === nProxies && n3 === nProxies && n4 === 0 && kids().length === nProxies)
    ok(`${label}: collider.from_mesh made ${nProxies} children, a second run replaced them, each undoes as one step`);
  else fail(`${label}: from_mesh child counts ${n1}/${n2}/${n3}/${n4}/${kids().length}, want ${nProxies}/${nProxies}/${nProxies}/0/${nProxies}`);
  // RAYS: the drawing and the colliders, hit by the same rays from above, the front and the side
  if (drawing) rayAgreement(M, drawing, data, label, label === 'synthetic');
  // physics, at the game's 30 Hz
  const HZ = 30, DT = 1000 / HZ;
  M._bliss_set_sim_hz(HZ);
  M._bliss_set_physics_model(1);
  const settle = maxTicks => {
    let at = -1;
    for (let t = 0; t < maxTicks; ++t) { M._bliss_frame(DT); if (at < 0 && t > 2 && M._bliss_physics_stat(1) === 0) at = t + 1; }
    return at;
  };
  const done = () => { M._bliss_set_physics_model(0); M._bliss_set_sim_hz(10); };
  if (mode === '@dynamic') {
    // the model itself becomes a body (its colliders a compound) and is dropped 5 cm onto a floor
    s.apply([{ op: 'object.create', name: 'Floor', pos: [0, -0.05, 0], components: { Collider: { shape: 1, half_x: 5, half_y: 0.05, half_z: 5 } } },
             { op: 'component.attach', id: furn, type: 'RigidBody', fields: { mass: 8 } },
             { op: 'object.set', id: furn, pos: [0, 0.05, 0] }]);
    M._bliss_sim_reset && M._bliss_sim_reset();
    const at = settle(8 * HZ);
    const fq = [0, 1, 2, 3].map(a => M._bliss_object_get_rot_milli(furn, a) / 1000);
    const fpos = [0, 1, 2].map(a => M._bliss_object_get_pos_milli(furn, a) / 1000);
    let lowest = Infinity;                       // the lowest collider centre, in the world
    for (const c of kids()) {
      const l = qrot(fq, [0, 1, 2].map(a => M._bliss_object_get_pos_milli(c, a) / 1000));
      lowest = Math.min(lowest, fpos[1] + l[1]);
    }
    const upY = qrot(fq, [0, 1, 0])[1];
    const y = fpos[1];
    done();
    if (at > 0 && lowest > -0.005 && y > -0.01)
      ok(`${label}: dropped as one body (${nProxies}-collider compound, hulls and all), it came to rest on the floor ` +
         `(origin y ${y.toFixed(4)}, up.y ${upY.toFixed(3)}, lowest collider centre ${lowest.toFixed(3)}), asleep after ${at} ticks at ${HZ} Hz`);
    else fail(`${label}: as a body: asleep ${at}, origin y ${y}, lowest collider centre ${lowest}`);
    return;
  }
  // a book dropped on a surface: '=Name' is a flat box top (it must rest at exactly its height);
  // '~Name' a hull, sloping or not (it must stay on it)
  const onHull = mode.startsWith('~');
  const re = new RegExp(onHull ? mode.slice(1) : mode);
  const target = data.list.find(c => re.test(c.name));
  if (!target) { fail(`${label}: no proxy matches /${re.source}/`); done(); return; }
  const tb = target.shape === 'convex' ? hullBounds(target) : bounds(target);
  const top = tb[1][1], cx = (tb[0][0] + tb[0][1]) / 2, cz = (tb[2][0] + tb[2][1]) / 2;
  const hy = onHull ? 0.02 : 0.115;              // a book lying flat on a hull, standing on a shelf
  s.apply([{ op: 'object.create', name: 'Book', pos: [cx, top + hy + 0.03, cz],
             components: { RigidBody: { mass: 0.4, friction: onHull ? 1 : 0.5 },
                           Collider: { shape: 1, half_x: onHull ? 0.075 : 0.02, half_y: hy, half_z: onHull ? 0.105 : 0.075 } } }]);
  const book = s.find('Book')[0];
  M._bliss_sim_reset && M._bliss_sim_reset();
  const asleepAt = settle(6 * HZ);
  const y = M._bliss_object_get_pos_milli(book, 1) / 1000;
  const dx = M._bliss_object_get_pos_milli(book, 0) / 1000 - cx, dz = M._bliss_object_get_pos_milli(book, 2) / 1000 - cz;
  done();
  if (onHull) {
    if (asleepAt > 0 && y > tb[0][1] && y < top + 0.1 && Math.hypot(dx, dz) < 0.15)
      ok(`${label}: a book dropped on the hull ${target.name} came to rest on it (centre y ${y.toFixed(4)}, ` +
         `hull spans y ${tb[0][1].toFixed(3)}..${top.toFixed(3)}), asleep after ${asleepAt} ticks at ${HZ} Hz`);
    else fail(`${label}: book on hull ${target.name}: y ${y.toFixed(4)} (hull y ${tb[0][1].toFixed(3)}..${top.toFixed(3)}), drift ${Math.hypot(dx, dz).toFixed(3)}, asleep ${asleepAt}`);
    return;
  }
  const err = Math.abs(y - (top + hy));
  if (err < 0.003 && asleepAt > 0 && Math.hypot(dx, dz) < 0.01)
    ok(`${label}: a book dropped on ${target.name} rests on it (centre y ${y.toFixed(4)}, surface ${top.toFixed(4)} + ${hy}; ` +
       `off by ${(err * 1000).toFixed(2)} mm), asleep after ${asleepAt} ticks at ${HZ} Hz`);
  else fail(`${label}: book at y=${y.toFixed(4)} (want ${(top + hy).toFixed(4)}), drift ${Math.hypot(dx, dz).toFixed(4)}, asleep ${asleepAt}`);
}

// ---- rays: where the drawing is hit against where the colliders are ----
function hullPoints(c) {          // a convex record's vertices, in the model frame
  const v = c.hull.split('|')[0].trim().split(/\s+/).map(Number);
  const out = [];
  for (let i = 0; i + 2 < v.length; i += 3) {
    const l = qrot(c.rot, [v[i] / 1e6, v[i + 1] / 1e6, v[i + 2] / 1e6]);
    out.push([c.pos[0] + l[0], c.pos[1] + l[1], c.pos[2] + l[2]]);
  }
  return out;
}
const hullBounds = c => vertsB(hullPoints(c));
function bmeshTris(file) {
  const b = fs.readFileSync(file);
  const nv = b.readUInt32LE(8), ni = b.readUInt32LE(12), base = 20 + nv * 32, out = [];
  for (let i = 0; i < ni; ++i) out.push(b.readUInt16LE(base + i * 2));
  return out;
}
function rayTri(o, d, a, b, c) {
  const e1 = [b[0] - a[0], b[1] - a[1], b[2] - a[2]], e2 = [c[0] - a[0], c[1] - a[1], c[2] - a[2]];
  const p = [d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]];
  const det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
  if (Math.abs(det) < 1e-12) return -1;
  const inv = 1 / det, t0 = [o[0] - a[0], o[1] - a[1], o[2] - a[2]];
  const u = (t0[0] * p[0] + t0[1] * p[1] + t0[2] * p[2]) * inv;
  if (u < 0 || u > 1) return -1;
  const q = [t0[1] * e1[2] - t0[2] * e1[1], t0[2] * e1[0] - t0[0] * e1[2], t0[0] * e1[1] - t0[1] * e1[0]];
  const v = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) * inv;
  if (v < 0 || u + v > 1) return -1;
  const t = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv;
  return t >= 0 ? t : -1;
}
function rayAgreement(M, drawing, data, label, strict) {
  const { verts, idx } = drawing;
  const B = vertsB(verts);
  const hullNames = new Set(data.list.filter(c => c.shape === 'convex').map(c => c.name));
  const all = [], hulls = [];
  let holes = 0, proud = 0, rays = 0;
  const N = 14;
  // from above (down), from the front (along -Z from +Z), from the side (along +X from -X)
  const dirs = [[0, -1, 0, 1, 0, 2], [0, 0, -1, 2, 0, 1], [1, 0, 0, 0, 2, 1]];
  for (const [dx, dy, dz, ax, u, v] of dirs) {
    for (let i = 0; i < N; ++i) for (let j = 0; j < N; ++j) {
      const o = [0, 0, 0];
      o[u] = B[u][0] + (B[u][1] - B[u][0]) * (i + 0.5) / N;
      o[v] = B[v][0] + (B[v][1] - B[v][0]) * (j + 0.5) / N;
      o[ax] = (dx + dy + dz) > 0 ? B[ax][0] - 1 : B[ax][1] + 1;
      const d = [dx, dy, dz];
      let td = Infinity;
      for (let k = 0; k + 2 < idx.length; k += 3) {
        const t = rayTri(o, d, verts[idx[k]], verts[idx[k + 1]], verts[idx[k + 2]]);
        if (t >= 0 && t < td) td = t;
      }
      const tc = M._bliss_phys_raycast_milli(Math.round(o[0] * 1000), Math.round(o[1] * 1000), Math.round(o[2] * 1000),
                                             dx * 1000, dy * 1000, dz * 1000, 10000);
      ++rays;
      if (td === Infinity && tc < 0) continue;
      if (tc < 0) { ++holes; continue; }
      if (td === Infinity) { ++proud; continue; }
      const err = Math.abs(td - tc / 1000);
      all.push(err);
      const hit = M._bliss_phys_ray_collider();
      if (hit >= 0 && hullNames.has(M.UTF8ToString(M._bliss_object_name(hit)))) hulls.push(err);
    }
  }
  const q = (a, f) => a.length ? a.slice().sort((x, y) => x - y)[Math.min(a.length - 1, Math.floor(a.length * f))] : 0;
  const mm = x => (x * 1000).toFixed(1);
  const msg = `${label}: ${rays} rays — ${all.length} hit both the drawing and a collider (median ${mm(q(all, 0.5))} mm apart, ` +
              `90% within ${mm(q(all, 0.9))} mm)` + (hulls.length ? `, ${hulls.length} on a HULL (median ${mm(q(hulls, 0.5))} mm, ` +
              `90% within ${mm(q(hulls, 0.9))} mm)` : '') + `; ${holes} drawing-only, ${proud} collider-only`;
  // proxies are simplified on purpose (a carved chair back is one slab): the bulk must agree
  // a synthetic model's proxies ARE its drawing: they must agree. Real art's proxies are simplified
  // on purpose (a carved chair back is one slab), so for art this is a report for the artist.
  if (!strict) console.log('  info ' + msg);
  else if (q(all, 0.5) < 0.001 && q(all, 0.9) < 0.002 && (!hulls.length || q(hulls, 0.9) < 0.002)) ok(msg); else fail(msg);
}

async function main() {
  const args = process.argv.slice(2);
  let engine = null;
  const models = [];
  for (let i = 0; i < args.length; ++i) {
    if (args[i] === '--engine') engine = args[++i];
    else { const [f, re] = args[i].split('='); models.push({ file: path.resolve(f), surface: re || '.' }); }
  }
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'bliss-colliders-'));
  // 1. the synthetic model, checked exactly
  console.log('[synthetic] visual boxes and their COL_ twins');
  const parts = [];
  for (const p of SYNTH) {
    parts.push({ name: 'SM_Synth_' + p.key, half: p.half, t: p.t, r: p.r, s: p.s });
    parts.push({ name: 'COL_Synth_' + p.key, half: p.half, t: p.t, r: p.r, s: p.s, extras: p.extras });
  }
  const glb = path.join(tmp, 'SM_Synth.glb');
  let synthDrawing = null;
  writeGlb(glb, parts);
  for (const mode of [['--origin', 'authored', '--length', '0'], ['--origin', 'center', '--length', '2', '--forward=+x']]) {
    const out = compile(glb, path.join(tmp, 'synth_' + mode[1]), 'SM_Synth', mode);
    if (mode[1] === 'authored') synthDrawing = out;
    const list = out.cols ? out.cols.list : [];
    if (list.length !== 4) { fail(`synthetic ${mode[1]}: ${list.length} colliders, want 4`); continue; }
    const plate = list.find(c => c.shape === 'convex');
    if (plate) {
      let hw = 0;
      for (const p of hullPoints(plate))
        hw = Math.max(hw, Math.min(...out.verts.map(v => Math.hypot(v[0] - p[0], v[1] - p[1], v[2] - p[2]))));
      if (hw < 1e-5 && plate.hull_vertices === 8 && plate.hull_faces === 6)
        ok(`synthetic ${mode[1]}: the convex proxy became a real hull (8 vertices, 6 faces), every vertex on the drawing (worst ${hw.toExponential(1)} m)`);
      else fail(`synthetic ${mode[1]}: convex hull ${plate.hull_vertices}v/${plate.hull_faces}f, worst vertex ${hw}`);
    } else fail(`synthetic ${mode[1]}: the convex proxy did not become a hull`);
    // every box proxy's corners are vertices of the drawing
    let worst = 0;
    for (const c of list.filter(c => c.shape === 'box'))
      for (const p of corners(c))
        worst = Math.max(worst, Math.min(...out.verts.map(v => Math.hypot(v[0] - p[0], v[1] - p[1], v[2] - p[2]))));
    const cap = list.find(c => c.shape === 'capsule');
    const rodV = maxDiff(unionB(list.map(bounds)), vertsB(out.verts));
    if (worst < 1e-4) ok(`synthetic ${mode[1]}: every box proxy's corners are vertices of the drawing (worst ${worst.toExponential(1)} m; a turned part, a scaled part, a convex tag)`);
    else fail(`synthetic ${mode[1]}: a box proxy corner is ${worst} m from the drawing`);
    if (cap && rodV < 1e-4) ok(`synthetic ${mode[1]}: the capsule lies along its part (r ${cap.radius}, half segment ${cap.half_segment}), all colliders bound the drawing exactly`);
    else fail(`synthetic ${mode[1]}: capsule or bounds off by ${rodV}`);
  }
  // 2. the models given, both placements: the colliders bound the drawing
  const M = await bootEngine(engine, true);
  if (!M._bliss_init()) throw new Error('engine init failed');
  await physicsProof(M, path.join(tmp, 'synth_authored'), 'SM_Synth', 'Base', 'synthetic', synthDrawing);
  for (const m of models) {
    const stem = path.basename(m.file, '.glb');
    console.log(`[${stem}]`);
    let outA = null, drawA = null;
    for (const mode of [['--origin', 'authored', '--length', '0'], ['--origin', 'center', '--length', '2', '--forward=+x']]) {
      const dir = path.join(tmp, stem + '_' + mode[1]);
      const out = compile(m.file, dir, stem, mode);
      if (!out.cols) { fail(`${stem} ${mode[1]}: no colliders.json (no COL_ nodes?)`); continue; }
      // PLACEMENT, exactly: each collider is its proxy (tests/proxy_check.py re-walks the .glb)
      const r = spawnSync(PY, ['-I', path.join(__dirname, 'proxy_check.py'), m.file, path.join(dir, stem + '.colliders.json'),
                               ...mode], { encoding: 'utf8' });
      let pc = null;
      try { pc = JSON.parse(r.stdout.trim().split(String.fromCharCode(10)).pop().trim()); } catch (e) { pc = null; }
      const kinds = out.cols.list.reduce((k, c) => (k[c.shape] = (k[c.shape] || 0) + 1, k), {});
      const ks = Object.entries(kinds).map(([k, n]) => `${n} ${k}`).join(', ');
      if (pc && pc.ok) ok(`${stem} ${mode[1]}: all ${pc.checked} colliders (${ks}) are exactly their proxies, placed as drawn (worst ${pc.worst_mm} mm)`);
      else fail(`${stem} ${mode[1]}: colliders vs proxies: ${pc ? pc.bad.join('; ') : (r.stderr || r.stdout)}`);
      // RESEMBLANCE, reported: how far the artist's proxies stand from the drawing
      const d = maxDiff(unionB(out.cols.list.map(bounds)), vertsB(out.verts));
      console.log(`  info ${stem} ${mode[1]}: proxies' bounds and the drawing's differ by up to ${(d * 1000).toFixed(1)} mm (scale ${out.cols.scale})`);
      if (mode[1] === 'authored') { outA = dir; drawA = out; }
    }
    if (outA) await physicsProof(M, outA, stem, m.surface, stem, drawA);
  }
  console.log(failures ? `\n${failures} FAILURE(S)` : '\nall collider checks passed');
  process.exit(failures ? 1 : 0);
}
main().catch(e => { console.error(e); process.exit(1); });
