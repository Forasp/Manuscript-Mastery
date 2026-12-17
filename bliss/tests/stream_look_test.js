#!/usr/bin/env node
// HOW OFTEN THE MATERIAL STREAM LOOKS AT WHAT THE ROOMS WANT (shell/rhi_lighting.js > stream; Node only, no GPU): every 8
// frames, or every 150 ms when frames are slow.
//   node bliss/tests/stream_look_test.js [--lighting <another rhi_lighting.js>]
'use strict';
const fs = require('fs');
const path = require('path');
const k = process.argv.indexOf('--lighting');
const src = fs.readFileSync(k > 0 ? process.argv[k + 1] : path.join(__dirname, '..', 'shell', 'rhi_lighting.js'), 'utf8').replace(/\r\n/g, '\n');
const cut = (from, to) => { const a = src.indexOf(from), b = src.indexOf(to, a); if (a < 0 || b < 0) throw new Error('not found: ' + from); return src.slice(a, b); };

// stream() itself with its own settings, no materials, and a clock the test moves; a look is one call for the rooms' list
const make = new Function('performance', `
  ${cut('  const ST = {', '  // MIP RESIDENCY (2026-12-06')}
  const MS = new Map(), TQ = { stats: { requested: 0 }, active: 0, queue: [] }, BOOT = { stage: 2 };
  const bootScan = () => {}, tqPump = () => {}, budgetPass = () => {}, meshTexBytes = () => 0;
  const BlissWebGPU = { texBytes: () => 0, materialReady: () => true };
  ${cut('  function stream(Module, tableStr) {', '  // over the budget: what no drawn room used')}
  return stream;`);
const looks = (fps, seconds) => {
  let now = 1000; const at = [];
  const stream = make({ now: () => now });
  const M = { _bliss_render_material_wants: () => { at.push(now); return 0; }, HEAP32: new Int32Array(4), HEAPF32: new Float32Array(4) };
  for (let i = 0; i < fps * seconds; i++) { stream(M, () => ''); now += 1000 / fps; }
  return { n: at.length, gap: Math.max(...at.slice(1).map((t, i) => t - at[i])), first: at[0] - 1000 };
};
let bad = 0;
const check = (ok, what) => { if (!ok) bad++; console.log(`  ${ok ? 'ok  ' : 'FAIL'} ${what}`); };
for (const fps of [144, 60]) {
  const l = looks(fps, 10);
  check(Math.abs(l.gap - 8000 / fps) < 1, `${fps} frames a second: every 8 frames, ${l.gap.toFixed(0)} ms apart`);
}
for (const fps of [30, 8, 3]) {
  const l = looks(fps, 10), most = 150 + 1000 / fps;                       // (a look waits for a frame)
  check(l.gap <= most + 1, `${fps} frames a second: at most ${most.toFixed(0)} ms apart (${l.gap.toFixed(0)})`);
}
check(looks(60, 1).first === 0, 'the first frame looks at once');
console.log(bad ? `STREAM LOOK: ${bad} FAILED` : 'STREAM LOOK: PASS');
process.exit(bad ? 1 : 0);
