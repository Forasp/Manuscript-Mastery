#!/usr/bin/env node
// The web build's pages must PARSE together: every classic <script> of a page shares one global
// scope, so a global the engine's bliss.js declares (`var ENV`, which emscripten emits as soon as
// anything calls getenv) and a top-level `const`/`let`/`class` of the same name in game.html make
// the page's script fail with "Identifier 'ENV' has already been declared", and no game boots.
// That shipped once (2026-12-08, engine r17-r19: BLISS_TRACE_THAW / BLISS_TRACE_UNPACK).
//
//   node tools/check_web_globals.js <dir with bliss.js and the pages> [page.html ...]
//
// For each page (default game.html, editor.html, index.html), its classic scripts are compiled in
// document order into ONE fresh global scope, exactly as a browser instantiates them: a script's
// declarations are bound before any of its code runs, so each is run as "throw 0;" + its source
// and nothing executes. A redeclaration is the SyntaxError the browser would throw. Module scripts
// have their own scope and are skipped; a src outside <dir> (a CDN) is skipped. Exit 1 on a clash.
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const dir = process.argv[2];
if (!dir) { console.error('usage: node tools/check_web_globals.js <build dir> [page.html ...]'); process.exit(2); }
const pages = process.argv.length > 3 ? process.argv.slice(3) : ['game.html', 'editor.html', 'index.html'];

let bad = 0, checked = 0;
for (const page of pages) {
  const file = path.join(dir, page);
  if (!fs.existsSync(file)) continue;
  const html = fs.readFileSync(file, 'utf8');
  const scripts = [];
  const re = /<script\b([^>]*)>([\s\S]*?)<\/script\s*>/gi;
  let m;
  while ((m = re.exec(html))) {
    const attrs = m[1];
    const type = (/\btype\s*=\s*["']?([^"'\s>]+)/i.exec(attrs) || [])[1];
    if (type && !/^(text|application)\/(java|ecma)script$/i.test(type)) continue;   // module, json, templates
    const src = (/\bsrc\s*=\s*["']?([^"'\s>]+)/i.exec(attrs) || [])[1];
    if (src) {
      const local = src.split(/[?#]/)[0];
      if (/^[a-z]+:|^\/\//i.test(local)) continue;                                   // another host
      const f = path.join(dir, local.replace(/^\/+/, ''));
      if (!fs.existsSync(f)) continue;                                               // served by another target
      scripts.push({ name: local, code: fs.readFileSync(f, 'utf8') });
    } else if (m[2].trim()) {
      scripts.push({ name: `${page} inline #${scripts.length + 1} (line ${html.slice(0, m.index).split('\n').length})`, code: m[2] });
    }
  }
  const ctx = vm.createContext({});
  const before = bad;
  for (const s of scripts) {
    try {
      vm.runInContext('throw 0;' + s.code, ctx, { filename: s.name });
    } catch (e) {
      if (e === 0) continue;                                // bound, never ran: as it should be
      ++bad;
      console.error(`check_web_globals: ${page}: ${s.name}: ${e && e.name}: ${e && e.message}`);
      if (/already been declared/.test(String(e && e.message)))
        console.error('  (a global another of the page\'s scripts declares: an engine getenv makes bliss.js declare `var ENV`; guard it with #ifndef __EMSCRIPTEN__)');
    }
  }
  ++checked;
  console.log(`check_web_globals: ${page}: ${scripts.length} classic scripts share one scope ${bad > before ? 'WITH ERRORS' : 'cleanly'}`);
}
if (!checked) console.log('check_web_globals: no pages found in ' + dir);
process.exit(bad ? 1 : 0);
