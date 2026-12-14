#!/usr/bin/env node
// HEAP SNAPSHOT DIFF (2026-12-06, the web memory accounting): what grows between V8 heap snapshots
// (.heapsnapshot, as the DevTools protocol's HeapProfiler.takeHeapSnapshot writes them) and what holds it.
//
//   node --max-old-space-size=8192 tools/heap_diff.js a.heapsnapshot b.heapsnapshot [c.heapsnapshot ...] [--top 25]
//
// For each snapshot: objects grouped by class (node type + constructor name), count and self size.
// Then the classes that grew most from the first snapshot to the last, and for each of the top ten
// in the last snapshot, its RETAINERS two levels up: which class, through which property, holds how
// many of them and how many bytes. Native (off-heap) sizes appear where the embedder reports them
// (e.g. "system / JSArrayBufferData", Blink's native objects).
'use strict';
const fs = require('fs');
const args = process.argv.slice(2);
const topI = args.indexOf('--top');
const TOP = topI >= 0 ? +args.splice(topI, 2)[1] : 25;
const files = args;
if (files.length < 2) { console.error('usage: heap_diff.js a.heapsnapshot b.heapsnapshot [...] [--top N]'); process.exit(2); }

function load(file) {
  const j = JSON.parse(fs.readFileSync(file, 'utf8'));
  const m = j.snapshot.meta, nf = m.node_fields, ef = m.edge_fields;
  const NF = nf.length, EF = ef.length;
  const iType = nf.indexOf('type'), iName = nf.indexOf('name'), iSize = nf.indexOf('self_size'), iEdges = nf.indexOf('edge_count');
  const eType = ef.indexOf('type'), eName = ef.indexOf('name_or_index'), eTo = ef.indexOf('to_node');
  const nTypes = m.node_types[iType], eTypes = m.edge_types[eType];
  const N = j.nodes, E = j.edges, S = j.strings;
  const count = N.length / NF;
  const cls = new Array(count);
  const firstEdge = new Uint32Array(count + 1);
  for (let i = 0, e = 0; i < count; i++) { firstEdge[i] = e; e += N[i * NF + iEdges] * EF; if (i === count - 1) firstEdge[count] = e; }
  const nameOf = i => {
    const t = nTypes[N[i * NF + iType]], n = S[N[i * NF + iName]];
    if (t === 'object' || t === 'native' || t === 'closure') return (t === 'object' ? '' : t + ' ') + n;
    if (t === 'string' || t === 'concatenated string' || t === 'sliced string') return '(string)';
    if (t === 'array') return '(array) ' + n; if (t === 'code') return '(code)'; if (t === 'hidden') return '(hidden) ' + n;
    return '(' + t + ') ' + n;
  };
  const by = new Map();
  for (let i = 0; i < count; i++) {
    const c = cls[i] = nameOf(i);
    const r = by.get(c) || { n: 0, size: 0 }; r.n++; r.size += N[i * NF + iSize]; by.set(c, r);
  }
  return { file, N, E, S, NF, EF, iSize, eType, eName, eTo, eTypes, count, cls, firstEdge, by };
}

// retainers of every node of class c: parent class + edge name, two levels
function retainers(h, c) {
  const want = new Uint8Array(h.count);
  for (let i = 0; i < h.count; i++) if (h.cls[i] === c) want[i] = 1;
  const lvl1 = new Map(), parentsOf = new Map();
  for (let p = 0; p < h.count; p++) {
    for (let e = h.firstEdge[p]; e < h.firstEdge[p + 1]; e += h.EF) {
      const to = h.E[e + h.eTo] / h.NF;
      if (!want[to]) continue;
      const et = h.eTypes[h.E[e + h.eType]];
      if (et === 'weak' || et === 'shortcut') continue;
      let en = et === 'element' || et === 'hidden' ? '[' + et + ']' : String(h.S[h.E[e + h.eName]]);
      if (/^\d+$/.test(en)) en = '[i]';                 // a slot of a table: one row for all of them
      const k = h.cls[p] + ' .' + en;
      const r = lvl1.get(k) || { n: 0, size: 0 }; r.n++; r.size += h.N[to * h.NF + h.iSize]; lvl1.set(k, r);
      parentsOf.set(p, k);
    }
  }
  return [...lvl1.entries()].sort((a, b) => b[1].size - a[1].size).slice(0, 6);
}

const mbs = b => (b / 1048576).toFixed(1).padStart(8) + ' MB';
const snaps = files.map(f => { const t = Date.now(); const h = load(f); console.error(`loaded ${f}: ${h.count} nodes in ${((Date.now() - t) / 1000).toFixed(1)} s`); return h; });
for (const h of snaps) {
  let tot = 0; for (const r of h.by.values()) tot += r.size;
  console.log(`\n== ${h.file}: ${h.count} objects, ${mbs(tot)} self size`);
  for (const [c, r] of [...h.by.entries()].sort((a, b) => b[1].size - a[1].size).slice(0, 12))
    console.log(`  ${mbs(r.size)} ${String(r.n).padStart(9)}  ${c.slice(0, 90)}`);
}
const first = snaps[0], last = snaps[snaps.length - 1];
const grow = [];
for (const [c, r] of last.by) { const a = first.by.get(c) || { n: 0, size: 0 }; grow.push([c, r.size - a.size, r.n - a.n, r.size, r.n]); }
grow.sort((a, b) => b[1] - a[1]);
console.log(`\n== grew most, ${first.file} -> ${last.file}` + (snaps.length > 2 ? ' (middle: ' + snaps.slice(1, -1).map(h => h.file).join(', ') + ')' : ''));
for (const [c, dB, dN, sz, n] of grow.slice(0, TOP)) {
  const mid = snaps.slice(1, -1).map(h => mbs((h.by.get(c) || { size: 0 }).size).trim()).join(' -> ');
  console.log(`  ${mbs(dB)} ${(dN >= 0 ? '+' : '') + dN}`.padEnd(28) + ` now ${mbs(sz).trim()} x${n}  ${mid ? '(' + mbs((first.by.get(c) || { size: 0 }).size).trim() + ' -> ' + mid + ' -> ' + mbs(sz).trim() + ')  ' : ''}${c.slice(0, 80)}`);
}
console.log(`\n== who holds the top ten growers (in ${last.file})`);
for (const [c] of grow.slice(0, 10)) {
  console.log(`  ${c.slice(0, 90)}`);
  retainers(last, c).forEach(([k, r], j) => {
    console.log(`      ${mbs(r.size)} x${r.n}  held by ${k.slice(0, 100)}`);
    if (j < 3) for (const [k2, r2] of retainers(last, k.slice(0, k.lastIndexOf(' .'))).slice(0, 2))   // ...and what holds that
      console.log(`          ${''.padStart(11)} x${r2.n}  which is held by ${k2.slice(0, 96)}`);
  });
}
