#!/usr/bin/env node
// heap_advice.js <walk.acct> [--headroom 0.15] — the engine heaps' sizes from a walk's measured use.
// wasm memory never shrinks, and each heap is carved from it whole at boot, so a heap's unused MB are
// committed for the session (culprit 4 in the web-textures note: sim 439 of 512 in walk E).
// Reads mem.wasm.heaps ([name, used, high_water, capacity] MB) from every sample of a mem_walk .acct,
// takes each heap's highest high-water mark, and proposes project.json "heaps": high-water x (1 +
// headroom), rounded up to 16 MB (sim) or 4 MB (the small ones), never below 4. Prints what it saves.
'use strict';
const fs = require('fs');
const args = process.argv.slice(2);
const file = args.find(a => !a.startsWith('--'));
const hi = args.indexOf('--headroom');
const headroom = hi >= 0 ? +args[hi + 1] : 0.15;
if (!file) { console.error('usage: heap_advice.js <walk.acct> [--headroom 0.15]'); process.exit(2); }
const peak = {}, cap = {};
let n = 0;
for (const line of fs.readFileSync(file, 'utf8').split('\n')) {
  let r; try { r = JSON.parse(line); } catch (e) { continue; }
  const hs = r && r.mem && r.mem.wasm && r.mem.wasm.heaps;
  if (!Array.isArray(hs)) continue;
  n++;
  for (const [name, used, hw, capacity] of hs) {
    peak[name] = Math.max(peak[name] || 0, +hw || 0, +used || 0);
    cap[name] = capacity;
  }
}
if (!n) { console.error('no mem.wasm.heaps in ' + file); process.exit(1); }
const out = {};
let now = 0, then = 0;
for (const name of Object.keys(peak)) {
  const step = peak[name] > 64 ? 16 : 4;
  out[name] = Math.max(4, Math.ceil(peak[name] * (1 + headroom) / step) * step);
  now += cap[name]; then += out[name] * (name === 'frame' ? 2 : 1);
  if (name === 'frame') now += cap[name];
  console.log(`${name.padEnd(11)} high-water ${peak[name].toFixed(1).padStart(7)} MB of ${String(cap[name]).padStart(5)} -> ${out[name]}`);
}
console.log(`samples ${n}; arena ${now} MB -> ${then} MB (saves ${now - then} MB of committed wasm memory)`);
console.log('"heaps": ' + JSON.stringify(out));
console.log('Check before taking it: a pool that does not fit says so at boot and holds nothing, and a walk is one');
console.log('player in one session: co-op, the editor and the slice tests may allocate more (net hashes, scripts).');
