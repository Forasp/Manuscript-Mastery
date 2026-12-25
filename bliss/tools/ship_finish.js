#!/usr/bin/env node
// THE SHIPPING BUILD'S LAST STEP (2026-11-28; docs/shipping.md ▸ The release build). Run by the
// build (CMake BLISS_SHIP=ON) after bliss.js / bliss.wasm and the pages are in place:
//
//   node tools/ship_finish.js --dir <build>/bliss [--maps <dir>]
//
//   1. the SHELL'S JS is minified with terser: rhi_webgpu.js, rhi_lighting.js, bliss_audio.js,
//      bliss_net.js, photon_adapter.js, static_fetch.js and the inline <script>s of game.html
//      (top-level names are kept: the files share globals; only locals are mangled);
//   2. SOURCE MAPS ARE KEPT, NOT SHIPPED: each minified file's map, and bliss.wasm.map (emcc
//      -gsource-map), go to --maps (default <dir>/../maps), outside the directory a bundle is
//      exported from; no file in <dir> points at them (DevTools ▸ Sources ▸ "Add source map" loads
//      one by hand);
//   3. it prints the sizes, raw and gzipped.
// The originals are what the dev server serves from a dev build; the editor (editor.html,
// scene_ops.js) is not minified: it is not shipped.
'use strict';
const fs = require('fs');
const path = require('path');
const zlib = require('zlib');

const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const DIR = path.resolve(arg('dir', '.'));
const MAPS = path.resolve(arg('maps', path.join(DIR, '..', 'maps')));

// terser: the engine's node_modules, NODE_PATH, else the copy emscripten ships with
function findTerser() {
  const tries = [path.join(__dirname, '..', 'node_modules'), ...(process.env.NODE_PATH || '').split(path.delimiter).filter(Boolean)];
  if (process.env.EMSDK) tries.push(path.join(process.env.EMSDK, 'upstream', 'emscripten', 'node_modules'));
  if (process.env.EM_CONFIG) tries.push(path.join(path.dirname(process.env.EM_CONFIG), 'upstream', 'emscripten', 'node_modules'));
  for (const t of tries) { try { return require(require.resolve('terser', { paths: [t] })); } catch (e) { /* next */ } }
  return null;
}

(async () => {
  const terser = findTerser();
  if (!terser) { console.error('ship_finish: terser not found (npm install in bliss/, or NODE_PATH, or EMSDK)'); process.exit(1); }
  fs.mkdirSync(MAPS, { recursive: true });
  const opts = name => ({ ecma: 2020, module: false, toplevel: false, compress: { passes: 2, keep_fargs: true },
                          mangle: { toplevel: false }, format: { comments: false },
                          sourceMap: { filename: name, url: undefined } });
  const rows = [];
  const note = (name, raw, shipped) => rows.push({ name, raw, shipped, gz: zlib.gzipSync(fs.readFileSync(path.join(DIR, name)), { level: 9 }).length });
  // 1. the shell's JS files
  for (const name of ['rhi_webgpu.js', 'rhi_lighting.js', 'bliss_audio.js', 'bliss_net.js', 'photon_adapter.js', 'static_fetch.js', 'bliss_downloads.js']) {
    const f = path.join(DIR, name);
    if (!fs.existsSync(f)) continue;
    const src = fs.readFileSync(f, 'utf8');
    if (/^\/\* bliss:minified \*\//.test(src)) { note(name, src.length, src.length); continue; }   // already done
    const r = await terser.minify({ [name]: src }, opts(name));
    if (!r.code) throw new Error('ship_finish: terser produced nothing for ' + name);
    fs.writeFileSync(f, '/* bliss:minified */' + r.code);
    fs.writeFileSync(path.join(MAPS, name + '.map'), r.map);
    note(name, src.length, r.code.length);
  }
  // 1b. game.html's inline scripts (a <script> with no src)
  const page = path.join(DIR, 'game.html');
  if (fs.existsSync(page)) {
    let html = fs.readFileSync(page, 'utf8');
    if (!html.includes('<!-- bliss:minified -->')) {
      const raw = html.length;
      let k = 0;
      const parts = [];
      const re = /<script(\s[^>]*)?>([\s\S]*?)<\/script>/gi;
      let m, last = 0;
      while ((m = re.exec(html))) {
        parts.push(html.slice(last, m.index));
        const attrs = m[1] || '';
        if (/\bsrc\s*=/.test(attrs) || /type\s*=\s*["'](?!text\/javascript|module)/i.test(attrs) || !m[2].trim()) parts.push(m[0]);
        else {
          const name = `game.html.inline${k++}.js`;
          const r = await terser.minify({ [name]: m[2] }, opts(name));
          if (!r.code) throw new Error('ship_finish: terser produced nothing for ' + name);
          fs.writeFileSync(path.join(MAPS, name + '.map'), r.map);
          parts.push(`<script${attrs}>${r.code}</script>`);
        }
        last = re.lastIndex;
      }
      parts.push(html.slice(last));
      html = parts.join('').replace(/<head>/i, '<head><!-- bliss:minified -->');
      fs.writeFileSync(page, html);
      note('game.html', raw, html.length);
    } else note('game.html', html.length, html.length);
  }
  // 2. the wasm's map, out of the shipped directory
  for (const f of fs.readdirSync(DIR)) if (f.endsWith('.wasm.map')) fs.renameSync(path.join(DIR, f), path.join(MAPS, f));
  // 3. the sizes
  for (const name of ['bliss.wasm', 'bliss.js']) if (fs.existsSync(path.join(DIR, name))) { const n = fs.statSync(path.join(DIR, name)).size; note(name, n, n); }
  const kb = n => (n / 1024).toFixed(1).padStart(9);
  console.log('ship_finish: ' + DIR + '  (maps in ' + MAPS + ')');
  console.log('  file                       raw KB   shipped KB   gzip KB');
  for (const r of rows) console.log(`  ${r.name.padEnd(22)} ${kb(r.raw)} ${kb(r.shipped)} ${kb(r.gz)}`);
})().catch(e => { console.error(e.stack || String(e)); process.exit(1); });
