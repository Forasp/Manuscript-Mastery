#!/usr/bin/env node
// Bliss Engine — the server's door into tools/publish_project.js.
//
// Same shape as server/author_runner.js: one argv in, exactly ONE JSON line
// out. It adds nothing to publishing — it just keeps the engine's boot banner
// off stdout so serve.py can hand the editor a clean result (and the error
// verbatim when a scene fails to compile).
//
// Usage:  node server/publish_runner.js <project> [out]
'use strict';
const path = require('path');
const { publish } = require(path.join(__dirname, '..', 'tools', 'publish_project.js'));

const emit = obj => process.stdout.write(JSON.stringify(obj) + '\n');
const realLog = console.log;
console.log = () => {};

publish({ project: process.argv[2], out: process.argv[3] || null })
  .then(r => emit({ ok: true, ...r }))
  .catch(e => {
    console.log = realLog;
    emit({ ok: false, error: (e && e.stack) || String(e) });
    process.exit(1);
  });
