#!/usr/bin/env node
// Bliss Engine — the servers' door into the headless authoring session.
//
// server/serve.py (REST) and server/mcp_server.py (MCP) both drive scene
// authoring through here: one process, one JSON request in, one JSON line
// out. It adds nothing to the protocol — it just wraps tools/scene_api.js
// (which wraps tools/scene_ops.js, THE op vocabulary) so a server can:
//   * pass a large op batch by file instead of argv,
//   * apply WITHOUT saving (dry run) — the scene_api CLI always saves,
//   * get stdout that is exactly one JSON object, with the engine's own
//     printf banner kept off it.
//
// Usage:  node server/author_runner.js <request.json>
//
// Request: { "mode": "apply" | "tree" | "schema" | "capture",
//            "project": "apitest", "scene": "arena",
//            "new": "Arena"?,            // create the scene if missing
//            "ops": [ ... ],             // mode=apply
//            "save": true,               // mode=apply; false = dry run
//            "tree": false,              // mode=apply; include the tree
//            "run": 240, "frames": 240, "dt": 16.6667 }   // mode=capture
// Reply:   { "ok": true, ... }  or  { "ok": false, "error": "<verbatim>" }
'use strict';
const fs = require('fs');
const path = require('path');
const { openSession } = require(path.join(__dirname, '..', 'tools', 'scene_api.js'));

// The engine prints its boot banner through console.log; keep stdout pure.
const emit = obj => process.stdout.write(JSON.stringify(obj) + '\n');
const realLog = console.log;
console.log = () => {};

(async () => {
  const req = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'));
  const mode = req.mode || 'apply';
  const s = await openSession({
    engine: req.engine || null,
    project: mode === 'schema' ? null : req.project || null,
    scene: mode === 'schema' ? null : req.scene || null,
    create: req.new || null,
  });

  if (mode === 'schema') {
    // components (component.attach/set) AND the flat UI field surface (ui.add/ui.set)
    const ui = JSON.parse(s.M.UTF8ToString(s.M._bliss_ui_schema_json()));
    return emit({ ok: true, components: s.session.schema(), ui });
  }
  if (mode === 'tree') return emit({ ok: true, tree: s.tree() });

  // Headless frame capture: run the scene for `run` frames with the profiler
  // on, then read the ring back. This is CPU-side only and honest about it —
  // there is no page and no GPU here, so a capture from this door carries
  // engine zones and nothing else. To find out whether the GPU is the
  // bottleneck, the same ops have to go to a live editor.
  if (mode === 'capture') {
    const run = Math.max(1, Math.min(2000, req.run | 0 || 240));
    const frames = Math.max(1, Math.min(240, req.frames | 0 || 240));
    const dt = req.dt === undefined ? 1000 / 60 : +req.dt;
    const [, capture] = s.apply([
      { op: 'debug.profiler', on: true },
      { op: 'debug.capture', run, frames, dt },
    ]);
    return emit({ ok: true, capture, ran: run });
  }

  const ops = Array.isArray(req.ops) ? req.ops : [];
  const results = s.apply(ops);
  const saved = req.save === false ? null : s.save();
  emit({
    ok: true, applied: ops.length, results, saved,
    tree: req.tree ? s.tree() : undefined,
  });
})().catch(e => {
  console.log = realLog;
  emit({ ok: false, error: e && e.message ? e.message : String(e) });
  process.exit(1);
});
