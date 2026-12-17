#!/usr/bin/env node
// A GLOW WAITS FOR ITS MAP (shell/rhi_lighting.js > glowWaits; Node only, no GPU): what the material's numbers on the GPU
// say about its glow, with its glow map in, not in, and not named.
//   node bliss/tests/glow_wait_test.js [--lighting <another rhi_lighting.js>]
'use strict';
const fs = require('fs');
const path = require('path');
const k = process.argv.indexOf('--lighting');
const file = k > 0 ? process.argv[k + 1] : path.join(__dirname, '..', 'shell', 'rhi_lighting.js');
let src = fs.readFileSync(file, 'utf8').replace(/\r\n/g, '\n');

// the function that fills the numbers, taken out with what it calls, on a device that only keeps what is written to it
const cut = (from, to) => { const a = src.indexOf(from), b = src.indexOf(to, a); if (a < 0 || b < 0) throw new Error('not found: ' + from); return src.slice(a, b); };
const body = (src.includes('const glowWaits') ? cut('  const glowWaits', '  function materialBindGroup(mat) {') : '') +
             cut('  function materialBindGroup(mat) {', '  // GLASS (docs/lighting.md');
const read = new Function('mat', 'regions', `
  const wrote = [];
  const A = { samplers: {}, dev: { createBuffer: () => ({}), createBindGroup: () => ({}), queue: { writeBuffer: (b, at, data) => wrote.push(data) } } };
  const GPUBufferUsage = {}, SRGB_ARRAY = {}, ARRAY_2D = {}, vw = () => ({}), glassOpacity = () => 1;
  const regionMats = () => [regions[0] || null, regions[1] || null];
  ${body}
  materialBindGroup(mat);
  return { u: wrote[0], ve: wrote[1] };`);

let bad = 0;
const check = (ok, what) => { if (!ok) bad++; console.log(`  ${ok ? 'ok  ' : 'FAIL'} ${what}`); };
const glow = { emissive: [1, 1, 1], emissive_strength: 4 }, named = { ...glow, emissive_map: 'a.png' }, map = { emissive: {} };
const own = (def, tex) => read({ def, tex }, []).u[7];                                   // struct Mat: emissive.w
check(own(named, {}) === 0, 'names a glow map that is not in: no glow');
check(own({ ...glow, emissive_maps: ['a.png', 'b.png'] }, {}) === 0, '...the same with a map for each variant');
check(own(named, map) === 4, 'its map in: its glow');
check(own(glow, {}) === 4 && own({ ...glow, emissive_map: '', emissive_maps: [] }, {}) === 4, 'names none: its plain glow');
const V = { emissive_variants: [[1, 1, 1, 3]] };
const lit = ve => ve[0] * ve[3];
check(lit(read({ def: { ...named, ...V }, tex: {} }, []).ve) === 0, "a variant's own glow waits too");
check(lit(read({ def: { ...named, ...V }, tex: map }, []).ve) === 3, '...and comes with the map');
check(lit(read({ def: { ...glow, ...V }, tex: {} }, []).ve) === 3, '...and with no map named is as it was');
for (const j of [0, 1]) {
  const at = 36 + 24 * j + 19;                                                           // struct Mat: r1e.w, r2e.w
  const reg = (def, tex) => { const R = [null, null]; R[j] = { def, tex }; return read({ def: {}, tex: {} }, R).u[at]; };
  check(reg(named, {}) === 0 && reg(named, map) === 4 && reg(glow, {}) === 4, `region ${j + 1}: the same three`);
}
console.log(bad ? `GLOW WAITS: ${bad} FAILED` : 'GLOW WAITS: PASS');
process.exit(bad ? 1 : 0);
