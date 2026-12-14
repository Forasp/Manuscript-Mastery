#!/usr/bin/env node
// THE HOST'S PER-FILE CAP (2026-12-14; docs/shipping.md > Hosting it yourself).
//
// A static host may refuse a file past a size: Cloudflare's static assets take files of at most
// 25 MiB (26,214,400 bytes), and a deploy with one larger fails, so a publish or an export fails
// HERE first, naming the files, instead of at the host. Everything a page can fetch is checked;
// what a build directory holds beside it that is never served (CMake's own files, objects and
// archives, source maps kept apart) is passed over.
//
//   node tools/check_file_cap.js <dir> [<dir> ...] [--cap-mb 25]
//   exit 0: every served file is under the cap; 1: the ones at or past it are listed
//
// As a module: checkFileCap(dir, { cap }) -> [{ rel, bytes }] (the files at or past the cap).
'use strict';
const fs = require('fs');
const path = require('path');

const CAP = 25 * 1048576;                            // 26,214,400 bytes: a file must be SMALLER
const SKIP_DIRS = new Set(['CMakeFiles', 'maps', '.git', 'node_modules']);
const SKIP_EXTS = new Set(['.a', '.o', '.obj', '.lib', '.pdb', '.ninja', '.cmake', '.map', '.tlog', '.ilk']);
const SKIP_FILES = new Set(['CMakeCache.txt', '.ninja_log', '.ninja_deps']);

function checkFileCap(dir, { cap = CAP } = {}) {
  const over = [];
  const walk = rel => {
    for (const e of fs.readdirSync(path.join(dir, rel), { withFileTypes: true })) {
      const r = rel ? rel + '/' + e.name : e.name;
      if (e.isDirectory()) { if (!SKIP_DIRS.has(e.name)) walk(r); continue; }
      if (SKIP_FILES.has(e.name) || SKIP_EXTS.has(path.extname(e.name).toLowerCase())) continue;
      const bytes = fs.statSync(path.join(dir, r)).size;
      if (bytes >= cap) over.push({ rel: r, bytes });
    }
  };
  walk('');
  return over.sort((a, b) => b.bytes - a.bytes);
}

// the lines a tool prints for what checkFileCap found (empty: nothing over)
function capReport(dir, over, cap = CAP) {
  return over.map(o => `  ${o.rel}: ${o.bytes} bytes (${(o.bytes / 1048576).toFixed(1)} MiB), ` +
                       `at or past the host's ${(cap / 1048576).toFixed(0)} MiB cap — ${dir}`);
}

module.exports = { checkFileCap, capReport, CAP };

if (require.main === module) {
  const args = process.argv.slice(2);
  let cap = CAP;
  const dirs = [];
  for (let i = 0; i < args.length; i++) {
    if (args[i] === '--cap-mb') { cap = Math.round(+args[++i] * 1048576); continue; }
    dirs.push(args[i]);
  }
  if (!dirs.length || !(cap > 0)) { console.error('usage: node tools/check_file_cap.js <dir> [<dir> ...] [--cap-mb 25]'); process.exit(2); }
  let bad = 0;
  for (const d of dirs) {
    const over = checkFileCap(d, { cap });
    for (const l of capReport(d, over, cap)) console.error(l);
    bad += over.length;
  }
  if (bad) { console.error(`check_file_cap: ${bad} file(s) at or past ${(cap / 1048576).toFixed(0)} MiB`); process.exit(1); }
  console.log(`check_file_cap: every served file is under ${(cap / 1048576).toFixed(0)} MiB (${dirs.join(', ')})`);
}
