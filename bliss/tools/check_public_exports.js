#!/usr/bin/env node
// THE PUBLIC RUNTIME HAS NO STATE-WRITING EXPORTS (2026-12-14; docs/shipping.md > The public build).
//
// A public runtime (CMake BLISS_PUBLIC: <build>/public/bliss.wasm) leaves out the exports that write
// the game's state from the page (shell/main.cpp BLISS_DEV_EXPORT). This reads the wasm's export
// section and fails when any of them is there, or when the runtime does not say it is public.
//
//   node tools/check_public_exports.js <public bliss.wasm>
'use strict';
const fs = require('fs');
const path = require('path');

// shell/main.cpp's BLISS_DEV_EXPORT functions: keep the two lists in step
const DEV_ONLY = ['bliss_comp_set', 'bliss_cmd_game', 'bliss_set_sim_paused', 'bliss_set_predict_local',
                  'bliss_scene_new', 'bliss_scene_finish', 'bliss_scene_unload', 'bliss_select_single'];

// The exports by name: the wasm's own (a debug build) and, since a Release link shortens them ("a", "q"),
// the names bliss.js beside it maps them to (Module["_bliss_x"] = wasmExports["q"])
function check(file) {
  const names = WebAssembly.Module.exports(new WebAssembly.Module(fs.readFileSync(file))).map(e => e.name);
  const js = path.join(path.dirname(file), 'bliss.js');
  if (fs.existsSync(js)) for (const m of fs.readFileSync(js, 'utf8').matchAll(/\b(_bliss_[A-Za-z0-9_]+)\b/g)) names.push(m[1]);
  const has = n => names.includes(n) || names.includes('_' + n);
  const problems = DEV_ONLY.filter(has).map(n => `${n} is exported`);
  // test code (BLISS_TEST_FIXTURES: bliss_test_*) is in no shipped runtime
  for (const n of new Set(names)) if (/^_?bliss_test_/.test(n)) problems.push(`${n.replace(/^_/, '')} is exported (test code)`);
  if (!has('bliss_public_build')) problems.push('bliss_public_build is not exported (not a bliss runtime?)');
  return { problems, exports: new Set(names.filter(n => n.startsWith('_bliss_'))).size };
}

module.exports = { DEV_ONLY, check };

if (require.main === module) {
  const file = process.argv[2];
  if (!file) { console.error('usage: node tools/check_public_exports.js <public bliss.wasm>'); process.exit(2); }
  const { problems, exports } = check(file);
  if (problems.length) {
    for (const p of problems) console.error('  ' + p);
    console.error(`check_public_exports: ${file} is not a public runtime (${problems.length} problem(s))`);
    process.exit(1);
  }
  console.log(`check_public_exports: ${exports} exports, none of the ${DEV_ONLY.length} state-writing ones and no test code (${file})`);
}
