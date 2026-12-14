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

// shell/main.cpp's BLISS_DEV_EXPORT functions: keep the two lists in step
const DEV_ONLY = ['bliss_comp_set', 'bliss_cmd_game', 'bliss_set_sim_paused', 'bliss_set_predict_local',
                  'bliss_scene_new', 'bliss_scene_finish', 'bliss_scene_unload', 'bliss_select_single'];

function check(file) {
  const names = WebAssembly.Module.exports(new WebAssembly.Module(fs.readFileSync(file))).map(e => e.name);
  const has = n => names.includes(n) || names.includes('_' + n);
  const problems = DEV_ONLY.filter(has).map(n => `${n} is exported`);
  if (!has('bliss_public_build')) problems.push('bliss_public_build is not exported (not a bliss runtime?)');
  return { problems, exports: names.length };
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
  console.log(`check_public_exports: ${exports} exports, none of the ${DEV_ONLY.length} state-writing ones (${file})`);
}
