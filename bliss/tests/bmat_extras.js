#!/usr/bin/env node
// THE SOURCE'S OWN .bmat KEYS (2026-11-28, docs/lighting.md ▸ The material asset ▸ Import). No
// browser: three one-triangle .glb files through tools/mesh_compiler.py, the .bmat it writes read
// back.
//   1. a material NAMED as glass with extras {emissive_sky 1, cast_shadows true, wrap "clamp",
//      uv_scale [2, 2], atlas [4, 4], atlas_pad 8, and an unknown key}: every known key lands in
//      the .bmat, cast_shadows true overriding the glass rule; the unknown key does not;
//   2. negative control: the same material with no extras: no emissive_sky, no atlas, the glass
//      rule's cast_shadows false, wrap the glTF default;
//   3. bad values (emissive_sky 3, atlas [0, 4], cast_shadows "yes"): none taken, each reported.
//   node tests/bmat_extras.js
'use strict';
const fs = require('fs');
const os = require('os');
const path = require('path');
const { spawnSync } = require('child_process');

let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };

function glb(material) {
  const pos = [0, 0, 0, 1, 0, 0, 0, 1, 0], nrm = [0, 0, 1, 0, 0, 1, 0, 0, 1], uv = [0, 0, 1, 0, 0, 1];
  const f32 = a => Buffer.from(new Float32Array(a).buffer);
  const parts = [f32(pos), f32(nrm), f32(uv), Buffer.from(new Uint16Array([0, 1, 2, 0]).buffer)];
  let off = 0; const views = parts.map(p => { const v = { buffer: 0, byteOffset: off, byteLength: p.length }; off += p.length; return v; });
  const bin = Buffer.concat(parts);
  const json = {
    asset: { version: '2.0' }, scene: 0, scenes: [{ nodes: [0] }], nodes: [{ name: 'Pane', mesh: 0 }],
    meshes: [{ name: 'Pane', primitives: [{ attributes: { POSITION: 0, NORMAL: 1, TEXCOORD_0: 2 }, indices: 3, material: 0 }] }],
    materials: [material],
    accessors: [
      { bufferView: 0, componentType: 5126, count: 3, type: 'VEC3', min: [0, 0, 0], max: [1, 1, 0] },
      { bufferView: 1, componentType: 5126, count: 3, type: 'VEC3' },
      { bufferView: 2, componentType: 5126, count: 3, type: 'VEC2' },
      { bufferView: 3, componentType: 5123, count: 3, type: 'SCALAR' }],
    bufferViews: views, buffers: [{ byteLength: bin.length }],
  };
  let js = Buffer.from(JSON.stringify(json)); while (js.length % 4) js = Buffer.concat([js, Buffer.from(' ')]);
  const head = Buffer.alloc(12); head.writeUInt32LE(0x46546C67, 0); head.writeUInt32LE(2, 4); head.writeUInt32LE(12 + 8 + js.length + 8 + bin.length, 8);
  const c0 = Buffer.alloc(8); c0.writeUInt32LE(js.length, 0); c0.writeUInt32LE(0x4E4F534A, 4);
  const c1 = Buffer.alloc(8); c1.writeUInt32LE(bin.length, 0); c1.writeUInt32LE(0x004E4942, 4);
  return Buffer.concat([head, c0, js, c1, bin]);
}

const glass = extras => Object.assign({ name: 'MM_glass_light', emissiveFactor: [1, 0.98, 0.92],
  extensions: { KHR_materials_emissive_strength: { emissiveStrength: 6 } },
  pbrMetallicRoughness: { baseColorFactor: [1, 1, 1, 1], metallicFactor: 0, roughnessFactor: 0.9 } }, extras ? { extras } : {});

function compile(name, material) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'bliss-bmat-'));
  const src = path.join(dir, name + '.glb');
  fs.writeFileSync(src, glb(material));
  const r = spawnSync(process.env.PYTHON || 'python', ['-I', path.join(__dirname, '..', 'tools', 'mesh_compiler.py'), src,
    path.join(dir, name + '.bmesh'), '--origin', 'authored', '--length', '0'], { encoding: 'utf8' });
  const bmat = path.join(dir, name + '.bmat');
  const out = { log: (r.stdout || '') + (r.stderr || ''), status: r.status,
                d: fs.existsSync(bmat) ? JSON.parse(fs.readFileSync(bmat, 'utf8')) : null };
  fs.rmSync(dir, { recursive: true, force: true });
  return out;
}

const A = compile('PaneA', glass({ emissive_sky: 1, cast_shadows: true, wrap: 'clamp', uv_scale: [2, 2], atlas: [4, 4], atlas_pad: 8, colour_note: 'hi',
  sheen: 0.55, sheen_tint: 0.6, clearcoat: 0.35, clearcoat_roughness: 0.22 }));
if (!A.d) bad('case 1: no .bmat written: ' + A.log.slice(-300));
else {
  const d = A.d;
  const want = d.emissive_sky === 1 && d.cast_shadows === true && d.wrap === 'clamp' && JSON.stringify(d.uv_scale) === '[2,2]'
    && JSON.stringify(d.atlas) === '[4,4]' && d.atlas_pad === 8 && !('colour_note' in d) && d.emissive_strength === 6
    && d.sheen === 0.55 && d.sheen_tint === 0.6 && d.clearcoat === 0.35 && d.clearcoat_roughness === 0.22;
  if (!want) bad('case 1: the .bmat reads ' + JSON.stringify(d));
  else ok('a material\'s extras land in its .bmat: emissive_sky 1, cast_shadows true (over the glass rule), wrap, uv_scale, atlas, atlas_pad, sheen, sheen_tint, clearcoat, clearcoat_roughness; an unknown key does not');
}
const B = compile('PaneB', glass(null));
if (!B.d) bad('case 2: no .bmat written');
else if ('emissive_sky' in B.d || 'atlas' in B.d || 'sheen' in B.d || 'clearcoat' in B.d || B.d.cast_shadows !== false || B.d.wrap !== 'repeat')
  bad('case 2 (no extras): the .bmat reads ' + JSON.stringify(B.d));
else ok('negative control: with no extras there is no emissive_sky or atlas, the glass rule turns shadows off, wrap is glTF\'s default');
const C = compile('PaneC', glass({ emissive_sky: 3, atlas: [0, 4], cast_shadows: 'yes', sheen: 2, clearcoat_roughness: 0 }));
if (!C.d) bad('case 3: no .bmat written');
else if ('emissive_sky' in C.d || 'atlas' in C.d || 'sheen' in C.d || 'clearcoat_roughness' in C.d || C.d.cast_shadows !== false ||
         (C.log.match(/is not a valid value; ignored/g) || []).length !== 5)
  bad('case 3 (bad values): the .bmat reads ' + JSON.stringify(C.d) + ' log ' + C.log.slice(-400));
else ok('bad values (emissive_sky 3, atlas [0, 4], cast_shadows "yes", sheen 2, clearcoat_roughness 0) are not taken, and each is reported');
console.log(failures ? `bmat_extras: ${failures} FAILED` : 'bmat_extras: all passed');
process.exit(failures ? 1 : 0);
