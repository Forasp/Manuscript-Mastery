#!/usr/bin/env node
// A MESH THAT IS NOT HERE (missing, or still loading) IS NOT DRAWN, AND CASTS NO SHADOW (Node only, no GPU): the player's page
// says "nothing", the editor's says the placeholder cube, and the lighting model's cull leaves "nothing" out of the view, the
// shadows and the room's box.
//   node bliss/tests/missing_mesh_test.js [--shell <a folder with another game.html, editor.html, rhi_lighting.js, rhi_webgpu.js>]
'use strict';
const fs = require('fs');
const path = require('path');
const k = process.argv.indexOf('--shell');
const dir = k > 0 ? process.argv[k + 1] : path.join(__dirname, '..', 'shell');
const read = f => fs.readFileSync(path.join(dir, f), 'utf8').replace(/\r\n/g, '\n');
const cut = (src, from, to) => { const a = src.indexOf(from), b = src.indexOf(to, a + from.length); if (a < 0 || b < 0) throw new Error('not found: ' + from); return src.slice(a, b); };
let bad = 0;
const check = (ok, what) => { if (!ok) bad++; console.log(`  ${ok ? 'ok  ' : 'FAIL'} ${what}`); };

// ---- what each page says of a name: here, not here, and none given ----
const meshFor = file => new Function('names', 'meshIds', `const tableMeshCache = {}, tableStr = i => names[i];
  ${cut(read(file), 'function glMeshFor(tableIdx) {', '\n}\n')}\n}\nreturn glMeshFor;`)(['', 'Here', 'Not here'], { Here: 7 });
const game = meshFor('game.html'), editor = meshFor('editor.html');
check(game(1) === 7 && editor(1) === 7, 'a mesh that is here: itself, in both pages');
check(game(2) === -1, 'one that is not: nothing in the player');
check(editor(2) === 0, '...and the cube in the editor');
check(game(0) === 0 && editor(0) === 0, 'an object with no mesh name: the cube, in both');

// ---- the cull, on three boxes: here, not here, here ----
const rl = read('rhi_lighting.js');
const run = new Function(`
  const INST_FLOATS = 16, CFG = { cullPixels: 0, lodBias: 1, smallCaster: 0 }, LOD_COVER = [Infinity, 0.1], A = { stats: {}, fpl: new Float32Array(24), noLod: true };
  const ensureCull = n => { A.sph = new Float32Array(n * 4); for (const f of ['lodOf', 'castOf', 'inView', 'cmdOf']) A[f] = new Uint8Array(n).fill(9); };
  ${cut(rl, '  function prepCull(', "  // the view frustum's planes")}
  ${cut(rl, '  function mapCommands(', "  // ---- the shells' side")}
  const box = n => ({ name: n, vb: {}, bc: [0, 0, 0], br: 1, bh: [0.5, 0.5, 0.5] });
  const meshes = [box('the cube'), box('a table')], inst = new Float32Array(3 * INST_FLOATS);
  [[0, 0, 5], [40, 0, 5], [2, 0, 5]].forEach((p, i) => { const o = i * INST_FLOATS; inst.set(p, o); inst[o + 6] = 1; inst[o + 7] = 1; inst[o + 11] = 1; inst[o + 12] = inst[o + 13] = inst[o + 14] = 1; });
  const list = [3, 1, 0, 1, 2, 1, 1, 1, 2, 1], at = t => t === 1 ? 1 : -1;
  mapCommands(list, meshes, at);
  prepCull(inst, list, meshes, at, {}, [0, 0, 0], [0, 0, 0], 1, 720);
  return { cast: [...A.castOf], seen: [...A.inView], cmd: [...A.cmdOf], chain: A.chains.map(c => c[0] && c[0].name), base: A.baseOf.map(b => b && b.name), room: A.room };`)();
const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
check(same(run.seen, [1, 0, 1]), 'the one not here is not in the view');
check(same(run.cast, [1, 0, 1]), '...and casts no shadow');
check(same(run.chain, ['a table', null, 'a table']) && same(run.base, ['a table', null, 'a table']), '...and nothing stands in for it');
check(same(run.cmd, [0, 1, 2]), 'every instance keeps its draw command');
check(run.room && run.room[0] === 1 && run.room[3] < 3, "the room's box is of what is there");

// ---- the simple model and the outlines ask the same way ----
check(!/\|\|\s*(S\.)?meshes\[0\]/.test(rl + read('rhi_webgpu.js')), 'neither renderer puts the cube in by itself');
console.log(bad ? `MISSING MESH: ${bad} FAILED` : 'MISSING MESH: PASS');
process.exit(bad ? 1 : 0);
