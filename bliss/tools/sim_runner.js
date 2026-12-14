#!/usr/bin/env node
// Bliss Engine headless simulation runner — the agent interface's "simulate"
// primitive, and a determinism workhorse: same scene + same command script =
// same state hash, every time, anywhere.
//
// Boots the SAME bliss.wasm the browser runs, loads a scene (.bscene XML or
// .bsb binary; default scene when omitted), injects scripted commands at
// exact ticks, runs N ticks, and reports a JSON summary on stdout.
//
// Usage:
//   node tools/sim_runner.js --ticks 100
//       [--scene scenes/foo.bscene | scenes/foo.bsb]
//       [--commands cmds.json]              # or --commands-json '<inline>'
//       [--engine build/web/bliss.js]
//
// Command script format (JSON array, ticks are 1-based sim ticks): game commands, the
// same channel a game's own input uses (bliss_cmd_game: an op the game registered,
// an entity, up to four integer args):
//   [{ "tick": 10, "cmd": "game", "op": 3, "entity": 19, "args": [100, 0, 50] }]
'use strict';
const fs = require('fs');
const { bootEngine, loadSceneXml } = require('./scene_compiler.js');

function arg(name, dflt) {
  const i = process.argv.indexOf('--' + name);
  return i >= 0 ? process.argv[i + 1] : dflt;
}

(async () => {
  const ticks = Math.max(1, Math.min(36000, parseInt(arg('ticks', '100'), 10) || 100));
  const scenePath = arg('scene', null);
  let commands = [];
  const cmdPath = arg('commands', null);
  const cmdInline = arg('commands-json', null);
  if (cmdPath) commands = JSON.parse(fs.readFileSync(cmdPath, 'utf8'));
  else if (cmdInline) commands = JSON.parse(cmdInline);
  if (!Array.isArray(commands)) throw new Error('commands must be a JSON array');
  commands.sort((a, b) => (a.tick | 0) - (b.tick | 0));   // stable script order

  // Engine printf goes through console.log bound at script-eval time —
  // silence it for the run so stdout is pure JSON, restore for the report.
  const realLog = console.log;
  console.log = () => {};
  const M = await bootEngine(arg('engine', null), /*quiet=*/true);
  { // the scene's project (<project>/scenes/<x>) boots the engine with its own heaps and caps
    const pb = require('./project_boot.js');
    pb.applyProjectBoot(M, pb.projectJsonForScene(scenePath), { heaps: 'sim' });
  }
  if (!M._bliss_init()) throw new Error('engine init failed');

  if (scenePath) {
    if (scenePath.endsWith('.bsb')) {
      const bytes = fs.readFileSync(scenePath);
      if (bytes.length > M._bliss_bsb_capacity()) throw new Error('.bsb too large');
      M.HEAPU8.set(bytes, M._bliss_bsb_buffer());
      if (!M._bliss_bsb_load(bytes.length)) throw new Error('invalid .bsb');
    } else {
      loadSceneXml(M, fs.readFileSync(scenePath, 'utf8'));
    }
  }

  let ci = 0;
  for (let t = 1; t <= ticks; ++t) {
    while (ci < commands.length && (commands[ci].tick | 0) <= t) {
      const c = commands[ci++];
      if (c.cmd !== 'game') throw new Error('unknown cmd: ' + c.cmd);
      const a = Array.isArray(c.args) ? c.args : [];
      M._bliss_cmd_game(c.op | 0, c.entity | 0, a[0] | 0, a[1] | 0, a[2] | 0, a[3] | 0);
    }
    M._bliss_frame(100.0);                     // exactly one 10 Hz tick
  }

  const n = M._bliss_high_index();
  let active = 0;
  const live = [];
  for (let e = 0; e < n; ++e)
    if (M._bliss_object_alive(e)) {
      live.push(e);
      if (M._bliss_object_active_world(e)) ++active;
    }
  const v = M._bliss_entity_view() >> 2;
  const sample = live.slice(0, 8).map(e => ({
    entity: e,
    name: M.UTF8ToString(M._bliss_object_name(e)),
    active: !!M._bliss_object_active_world(e),
    pos: [0, 1, 2].map(a => +(M.HEAPF32[v + e * 10 + a]).toFixed(2)),
  }));
  const hi = (M._bliss_state_hash_hi() >>> 0).toString(16).padStart(8, '0');
  const lo = (M._bliss_state_hash_lo() >>> 0).toString(16).padStart(8, '0');

  console.log = realLog;
  console.log(JSON.stringify({
    ok: true,
    scene: M.UTF8ToString(M._bliss_scene_name()),
    ticks_run: ticks,
    state_hash: hi + lo,
    entities: M._bliss_object_count(),
    entities_active: active,
    commands_injected: ci,
    sample,
  }));
  process.exit(0);
})().catch(e => {
  console.log(JSON.stringify({ ok: false, error: e.message }));
  process.exit(1);
});
