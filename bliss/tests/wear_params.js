#!/usr/bin/env node
// THE WEAR LAYER'S .bmat BLOCK (docs/lighting.md ▸ Wear), read the way the advanced model reads it (rhi_lighting.js
// wearParams), with no browser:
//   1. no "wear" block, a block with no map, or not an object: the layer is off (every value 0), so a material from before
//      draws exactly as it did (the shader's branch is skipped on amount 0);
//   2. a block naming only its map: every default, in the uniform's order, the colours in linear light;
//   3. every key: taken, and clamped where it is out of range; projection, seed and drips' words;
//   4. by_variant: the amounts, clamped, capped at 4096;
//   5. every .bmat in the project folder given (default: project/assets): one with no wear block is off.
//   node bliss/tests/wear_params.js [assets folder]
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');

let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };
const near = (a, b, e = 1e-4) => Math.abs(a - b) <= e;

const src = fs.readFileSync(path.join(__dirname, '..', 'shell', 'rhi_lighting.js'), 'utf8');
const ctx = { console, performance: { now: () => 0 }, setTimeout, clearTimeout, navigator: {}, self: {} };
vm.createContext(ctx);
vm.runInContext(src + '\n;this.BL = BlissLighting;', ctx);
const wear = ctx.BL.wearParams;
const U = def => Array.from(wear(def).u);
const lin = x => Math.pow(x, 2.2);

// 1. off
const off = [undefined, {}, { wear: null }, { wear: 3 }, { wear: [] }, { wear: {} }, { wear: { amount: 1 } }, { wear: { map: '' } }];
if (off.every(d => U(d).every(x => x === 0) && wear(d).map === '')) ok('no block, no map, or not an object: the layer is off (all 0)');
else bad('a material with no usable wear block is not off: ' + JSON.stringify(off.map(U)));

// 2. the defaults
{
  const u = U({ wear: { map: 'wear_mask.png' } });
  const want = [0.6, 1 / 3, 1 / 0.5, 0, lin(0.11), lin(0.095), lin(0.075), 0.7, lin(0.32), lin(0.17), lin(0.08), 0.5,
                lin(0.62), lin(0.62), lin(0.6), 0.4, 0.95, 0.35, 1, 0.6, 0.5, 0.3, 1, 0, 0, 0, 1, 0];
  const diff = want.map((w, k) => near(u[k], w) ? -1 : k).filter(k => k >= 0);
  if (!diff.length && wear({ wear: { map: 'wear_mask.png' } }).map === 'wear_mask.png') ok('a block with only its map: every default, colours linear');
  else bad('the defaults differ at ' + diff.map(k => `[${k}] ${u[k]} want ${want[k]}`).join('; '));
}

// 3. every key, and the clamps
{
  const u = U({ wear: { map: 'm.png', amount: 2, scale: 0.001, detail_scale: 4, projection: 'triplanar', grime: -1, grime_color: [1, 0, 0.5],
                        stains: 0.25, stain_color: [0, 1, 0], scratches: 0.9, scratch_color: [1, 1, 1], grime_rough: 0, scratch_rough: 2,
                        scratch_metal: 0.5, drips: false, cavity: 0.2, edges: 1.5, seed: 'none' } });
  const checks = [[0, 1], [1, 1 / 0.05], [2, 0.25], [3, 1], [4, 1], [5, 0], [6, lin(0.5)], [7, 0], [9, 1], [11, 0.25], [15, 0.9],
                  [16, 0.05], [17, 1], [18, 0.5], [19, 0], [20, 0.2], [21, 1], [22, 0]];
  const wrong = checks.filter(([k, w]) => !near(u[k], w));
  if (!wrong.length) ok('every key taken; amount, scale, roughness and edges clamped; triplanar, drips false and seed none read');
  else bad('keys or clamps: ' + wrong.map(([k, w]) => `[${k}] ${u[k]} want ${w}`).join('; '));
  const d2 = U({ wear: { map: 'm.png', drips: 0.3, projection: 'planar', seed: 'object' } });
  if (near(d2[19], 0.3) && d2[3] === 0 && d2[22] === 1) ok('drips as a number, planar and seed by object');
  else bad('drips / projection / seed words: ' + JSON.stringify([d2[19], d2[3], d2[22]]));
}

// 4. by_variant
{
  const p = wear({ wear: { map: 'm.png', by_variant: [0, 0.5, 2, -1, 'x'] } });
  const big = wear({ wear: { map: 'm.png', by_variant: new Array(5000).fill(0.5) } });
  if (JSON.stringify(p.byVariant) === JSON.stringify([0, 0.5, 1, 0, 1]) && p.u[24] === 5 && big.byVariant.length === 4096 && big.u[24] === 4096)
    ok('by_variant: amounts clamped to 0..1 (a non-number is 1), its count in the uniform, at most 4096');
  else bad('by_variant: ' + JSON.stringify({ v: p.byVariant, n: p.u[24], big: big.byVariant.length }));
}

// 4b. along: two ends [x, y, z] and their amounts, clamped; a bad or zero-length line is none
{
  const a = wear({ wear: { map: 'm.png', along: { from: [8015, 0, -5], to: [7985, 0, -5], amount: [1, 0.25] } } });
  const c = wear({ wear: { map: 'm.png', along: { from: [1, 2, 3], to: [4, 5, 6], amount: [2, -1] } } });
  const none = [wear({ wear: { map: 'm.png', along: { from: [1, 2, 3], to: [1, 2, 3] } } }),
                wear({ wear: { map: 'm.png', along: { from: [1, 2], to: [4, 5, 6] } } }),
                wear({ wear: { map: 'm.png', along: { from: [1, 'x', 3], to: [4, 5, 6] } } }),
                wear({ wear: { map: 'm.png' } })];
  const nd = wear({ wear: { map: 'm.png', along: { from: [0, 0, 0], to: [1, 0, 0] } } });
  if (JSON.stringify(a.along) === JSON.stringify([8015, 0, -5, 1, 7985, 0, -5, 0.25]) && a.u[25] === 1
      && c.along[3] === 1 && c.along[7] === 0 && nd.along[3] === 1 && nd.along[7] === 1
      && none.every(n => n.along === null && n.u[25] === 0))
    ok('along: its ends and amounts (clamped, 1 if unset), the flag in the uniform; a bad or zero-length line is none');
  else bad('along: ' + JSON.stringify({ a: a.along, f: a.u[25], c: c.along, nd: nd.along, none: none.map(n => n.along) }));
}

// 4c. scuffs: off by default; strength clamped, height taken
{
  const d0 = wear({ wear: { map: 'm.png' } }).u, d1 = wear({ wear: { map: 'm.png', scuffs: 3, scuff_height: 1.2 } }).u;
  if (d0[27] === 0 && d0[26] === 1 && d1[27] === 1 && near(d1[26], 1.2)) ok('scuffs: off unless set, strength clamped to 1, its height');
  else bad('scuffs: ' + JSON.stringify([d0[26], d0[27], d1[26], d1[27]]));
}

// 5. the project's materials: those without a wear block are off
{
  const dir = process.argv[2] || path.join(__dirname, '..', '..', 'project', 'assets');
  if (!fs.existsSync(dir)) ok(`(no folder ${dir}: the project's materials not checked)`);
  else {
    let n = 0, withWear = 0;
    const wrong = [];
    for (const f of fs.readdirSync(dir).filter(f => f.endsWith('.bmat'))) {
      let def;
      try { def = JSON.parse(fs.readFileSync(path.join(dir, f), 'utf8')); } catch (e) { continue; }
      n++;
      if (def && def.wear) { withWear++; continue; }
      if (!U(def).every(x => x === 0)) wrong.push(f);
    }
    if (!wrong.length) ok(`${n - withWear} of the project's ${n} materials have no wear block, and every one of them is off (unchanged)`);
    else bad('materials with no wear block that are not off: ' + wrong.slice(0, 10).join(', '));
  }
}

console.log(failures ? `\nWEAR PARAMS: FAIL (${failures})` : '\nWEAR PARAMS: PASS');
process.exit(failures ? 1 : 0);
