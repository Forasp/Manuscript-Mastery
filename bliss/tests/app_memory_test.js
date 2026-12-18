#!/usr/bin/env node
// THE APP'S MEMORY (shell/bliss_diag.js > appMemory, shell/static_fetch.js > heldBytes; Node only, no GPU): what this
// app holds, by category, counted by its own code, with a total against a cap. Never the browser's own figures.
//   node bliss/tests/app_memory_test.js [--shell <a folder with another bliss_diag.js and static_fetch.js>]
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');
const k = process.argv.indexOf('--shell');
const shell = k > 0 ? process.argv[k + 1] : path.join(__dirname, '..', 'shell');
const diagSrc = fs.readFileSync(path.join(shell, 'bliss_diag.js'), 'utf8').replace(/\r\n/g, '\n');
const staticSrc = fs.readFileSync(path.join(shell, 'static_fetch.js'), 'utf8').replace(/\r\n/g, '\n');

let bad = 0;
const check = (ok, what) => { if (!ok) bad++; console.log(`  ${ok ? 'ok  ' : 'FAIL'} ${what}`); };
const MB = 1048576;

function page(extra) {
  const g = { console, performance: { now: () => 0, memory: { usedJSHeapSize: 999 * MB, totalJSHeapSize: 999 * MB } },
              setTimeout, clearTimeout, setInterval: () => 0, Map, Set, WeakSet, WeakMap, Promise, JSON, Math, Object, Array,
              String, Number, Error, ArrayBuffer, Uint8Array, addEventListener: () => {}, location: { search: '', href: '' },
              navigator: { userAgent: 'node' },
              document: { addEventListener: () => {}, createElement: () => ({ style: {} }), readyState: 'complete', body: null, head: null } };
  g.window = g; g.globalThis = g; g.self = g;
  vm.createContext(g);
  vm.runInContext(diagSrc, g);
  Object.assign(g, extra);
  return g;
}

const g = page({
  Module: { HEAPU8: { length: 256 * MB } },
  AUDIO: { clipBytes: 30 * MB, clipInflight: 2 * MB, clipBudget: 64 * MB },
  BLISS_STATIC_API: { heldBytes: () => ({ packs: 40 * MB, spans: 8 * MB, spanBudget: 96 * MB }) },
  BlissLighting: { streamStats: () => ({ texMB: 120, budgetMB: 960, resident: [], loading: [] }) },
});
const m = g.BlissDiag.appMemory(500);
const c = m.categories_mb;
check(m.counted_by === 'app', 'counted by the app itself');
check(c.wasm === 256 && c.audio === 32 && c.packs === 48 && c.gpu_textures === 120, `each category (${JSON.stringify(c)})`);
check(m.total_mb === 456 && m.cap_mb === 500 && m.over_cap === false, `the total against the cap (${m.total_mb} of ${m.cap_mb} MB)`);
check(m.budgets_mb.gpu_textures === 960 && m.budgets_mb.audio === 64 && m.budgets_mb.pack_spans === 96, "each category's own budget listed");
check(m.complete === false && m.uncounted.length === 2, 'without the hooks: says what it could not count');
check(!JSON.stringify(m).includes('999'), "the browser's JS heap (performance.memory) is no part of it");
check(g.BlissDiag.appMemory(400).over_cap === true, 'over the cap: said so');
check(g.BlissDiag.appMemory().cap_mb === null && g.BlissDiag.appMemory().over_cap === null, 'no cap given: no verdict');
g.BLISS_APP_MEM_CAP_MB = 1000;
check(g.BlissDiag.appMemory().cap_mb === 1000, 'the cap from window.BLISS_APP_MEM_CAP_MB');

// a cache whose memory the page cannot reach (a worker's) gives { offHeapBytes }, as its owner counts it
const before = g.BlissDiag.appMemory().categories_mb.caches;
g.BlissDiag.cache('test.worker', () => ({ offHeapBytes: 24 * MB }));
check(g.BlissDiag.appMemory().categories_mb.caches === before + 24, `a worker's memory counted among the caches (${before} -> ${g.BlissDiag.appMemory().categories_mb.caches} MB)`);
g.BlissDiag.cache('test.worker', () => null);
check(g.BlissDiag.appMemory().categories_mb.caches === before, 'and nothing once it is gone');

const body = diagSrc.slice(diagSrc.indexOf('function appMemory('), diagSrc.indexOf('global.BlissDiag = {'));
check(body.length > 100 && !/performance\.memory|PrivatePage|WorkingSet|process/i.test(body.replace(/\/\/.*$/gm, '')),
      'appMemory reads no browser or process figure');

// static_fetch: whole packs count once in, and are let go of with a failure
check(/held\.set\(p, b\.byteLength\)/.test(staticSrc) && /whole\.delete\(p\); held\.delete\(p\)/.test(staticSrc) &&
      /function heldBytes\(\)/.test(staticSrc) && /BLISS_STATIC_API = \{[^}]*heldBytes/.test(staticSrc),
      'static_fetch counts the packs it holds (heldBytes)');

console.log(bad ? `APP MEMORY: ${bad} FAILED` : 'APP MEMORY: PASS');
process.exit(bad ? 1 : 0);
