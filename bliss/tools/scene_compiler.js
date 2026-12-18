#!/usr/bin/env node
// Bliss Engine scene compiler: .bscene (editor XML, format 3) → .bsb (compact
// binary runtime scene).
//
// The trick that keeps this honest: it does NOT reimplement the scene format.
// It boots the SAME bliss.js/bliss.wasm the browser editor runs (headless,
// under node), rebuilds the scene through the same C++ construction API, and
// asks C++ to emit the .bsb. There is exactly one schema, and it lives in
// game_components.cpp + shell/main.cpp.
//
// Usage: node tools/scene_compiler.js <in.bscene> <out.bsb> [engine.js]
'use strict';
const fs = require('fs');
const path = require('path');


// ---- minimal XML reader for OUR format only (attrs + nesting, no entities
// beyond the escapes buildSceneXml emits). Malformed input → hard error.
function parseXml(text) {
  const unesc = s => s.replace(/&quot;/g, '"').replace(/&lt;/g, '<').replace(/&gt;/g, '>')
    .replace(/&#(\d+);/g, (_, n) => String.fromCodePoint(+n)).replace(/&amp;/g, '&');
  const root = { tag: null, attrs: {}, children: [], text: '' };
  const stack = [root];
  const re = /<\?[^?]*\?>|<!--[\s\S]*?-->|<!\[CDATA\[([\s\S]*?)\]\]>|<\/([\w:-]+)\s*>|<([\w:-]+)((?:\s+[\w:-]+="[^"]*")*)\s*(\/?)>|([^<]+)/g;
  let m;
  while ((m = re.exec(text)) !== null) {
    const top = stack[stack.length - 1];
    if (m[1] !== undefined) top.text += m[1];                       // CDATA
    else if (m[2]) {                                                // close tag
      if (top.tag !== m[2]) throw new Error(`mismatched </${m[2]}>`);
      stack.pop();
    } else if (m[3]) {                                              // open tag
      const attrs = {};
      const ar = /([\w:-]+)="([^"]*)"/g;
      let a;
      while ((a = ar.exec(m[4] || '')) !== null) attrs[a[1]] = unesc(a[2]);
      const node = { tag: m[3], attrs, children: [], text: '' };
      top.children.push(node);
      if (!m[5]) stack.push(node);                                  // not self-closing
    } else if (m[6] && m[6].trim()) top.text += m[6];
  }
  if (stack.length !== 1) throw new Error(`unclosed <${stack[stack.length - 1].tag}>`);
  return root;
}

// ---- headless engine boot ---------------------------------------------------
// Two node-isms for this emscripten vintage: (1) its `var Module` hoists over
// any global we set, so we configure the module object require() RETURNS,
// before async wasm instantiation completes; (2) node's global fetch() makes
// it try to fetch a filesystem path — remove it so it falls back to fs.
function bootEngine(enginePath, quiet) {
  delete globalThis.fetch;
  // the engine to run: the caller's, else $BLISS_ENGINE (the dev server sets it to the
  // engine it serves, so its tools compile with the same component set), else build/web
  const js = path.resolve(enginePath || process.env.BLISS_ENGINE ||
    path.join(__dirname, '..', 'build', 'web', 'bliss.js'));
  const M = require(js);
  M.print = t => { if (!quiet) console.log('[engine] ' + t); };
  M.printErr = t => console.error('[engine] ' + t);
  return new Promise(res => { M.onRuntimeInitialized = () => { loadDataPackNode(M, path.dirname(js)); res(M); }; });
}
// THE GAME'S DATA PACK, in node (docs/shipping.md > The data pack): a build that ships one
// (bliss_data_pack_expected) reads its catalogue from it inside bliss_init, so every tool that boots
// the engine hands it over first, as the shells do: game_data.bdp beside bliss.js, gunzipped when it
// is gzipped (tools/data_pack.py --gzip). A missing or refused pack is said; the boot goes on.
function loadDataPackNode(M, dir) {
  if (!M._bliss_data_pack_expected || !M._bliss_data_pack_expected()) return 0;
  try {
    let bytes = fs.readFileSync(path.join(dir, 'game_data.bdp'));
    if (bytes.length > 2 && bytes[0] === 0x1f && bytes[1] === 0x8b) bytes = require('zlib').gunzipSync(bytes);
    const p = M._bliss_data_pack_begin(bytes.length);
    if (!p) throw new Error('it does not fit (' + bytes.length + ' bytes)');
    M.HEAPU8.set(bytes, p);
    const n = M._bliss_data_pack_commit();
    if (n < 0) throw new Error(M.UTF8ToString(M._bliss_data_pack_error()));
    return n;
  } catch (e) { console.error('[engine] the data pack did not load: ' + (e.message || e)); return 0; }
}

// Parse a .bscene text and rebuild the C++ scene through the SAME
// construction API the editor and the .bsb loader use. Returns counts.
function loadSceneXml(M, xmlText) {
  const doc = parseXml(xmlText);
  const scene = doc.children.find(c => c.tag === 'scene');
  if (!scene) throw new Error('no <scene> element');
  if (scene.attrs.format !== '3')
    throw new Error(`unsupported .bscene format "${scene.attrs.format}" — ` +
                    'this compiler reads format 3 (re-save from the editor)');
  return buildScene(M, scene);
}

// Field kinds (bliss_components_json schema): 0 = milli number,
// 1 = string (data-table index), 2 = entity reference. In the XML, string
// fields carry the string itself; entity fields carry the 1-based
// document-order serial of the target <o> (-1 = none).
const KIND_MILLI = 0, KIND_STRING = 1, KIND_ENTITY = 2;

function buildScene(M, scene) {
  const comps = JSON.parse(M.UTF8ToString(M._bliss_components_json())).components;
  const byName = Object.fromEntries(comps.map(c => [c.name, c]));
  // a component's old names (the schema's "was"): a scene written before a rename compiles as it did
  for (const c of comps) for (const old of (c.was || '').split(/[ ,]+/)) if (old && !byName[old]) byName[old] = c;
  const strIdx = s => M.ccall('bliss_table_add_str', 'number', ['string'], [s]);

  M.ccall('bliss_scene_new', null, ['string'], [scene.attrs.name || 'Untitled']);
  M._bliss_set_speed_milli(Math.round(+(scene.attrs.speed_milli || 1000)));

  // Pass 1: create the object tree depth-first. serialEnt[k] = entity of the
  // k-th <o> in document order (1-based) — the target space of ENTITY-kind
  // component fields.
  const serialEnt = [null];                     // 1-based
  const created = [];                           // [node, entity] for pass 2
  const makeObjects = (parentNode, parentEnt) => {
    for (const on of parentNode.children) {
      if (on.tag !== 'o') continue;
      // ui="1": the presentation band, as the .bsb's is_ui byte keeps it
      const ui = on.attrs.ui === '1';
      if (ui && !M._bliss_object_new_ui) throw new Error('this engine has no bliss_object_new_ui (a ui="1" object)');
      const e = ui ? M._bliss_object_new_ui(parentEnt) : M._bliss_object_new(parentEnt);
      if (e < 0) throw new Error('object cap exceeded');
      serialEnt.push(e);
      created.push([on, e]);
      if (on.attrs.name)
        M.ccall('bliss_object_set_name', null, ['string', 'number'],
                [on.attrs.name, e]);
      if (on.attrs.pos) {
        const p = on.attrs.pos.split(/\s+/).map(Number);
        M._bliss_object_set_pos_milli(e, p[0] | 0, p[1] | 0, p[2] | 0);
      }
      if (on.attrs.rot) {
        const q = on.attrs.rot.split(/\s+/).map(Number);
        M._bliss_object_set_rot_milli(e, q[0] | 0, q[1] | 0, q[2] | 0, q[3] | 0);
      }
      if (on.attrs.scale !== undefined)
        M._bliss_object_set_scale_milli(e, Math.round(+on.attrs.scale));
      if (on.attrs.active === '0') M._bliss_object_set_active(e, 0);
      makeObjects(on, e);
    }
  };
  makeObjects(scene, -1);

  // Pass 2: attach + fill components (after all objects exist, so
  // ENTITY-kind serials can resolve forward references too).
  let components = 0, cameras = 0;
  for (const [on, e] of created) {
    for (const cn of on.children) {
      if (cn.tag !== 'c') continue;
      const comp = byName[cn.attrs.n];
      if (!comp) continue;                      // unknown component: skip
      if (M._bliss_attach(comp.id, e) < 0)
        throw new Error(`attach ${comp.name} failed (component cap?)`);
      ++components;
      if (comp.name === 'Camera') ++cameras;
      comp.fields.forEach((fld, fi) => {
        if (!(fld.name in cn.attrs)) return;    // absent field: keep default
        const raw = cn.attrs[fld.name];
        let v;
        if (fld.kind === KIND_STRING) v = strIdx(raw);
        else if (fld.kind === KIND_ENTITY) {
          const serial = Math.round(+raw);
          v = serial >= 1 && serial < serialEnt.length ? serialEnt[serial] : -1;
        } else v = Math.round(+raw);
        M._bliss_comp_set(comp.id, e, fi, v);
      });
    }
  }
  if (cameras === 0)
    console.error('warning: scene has no Camera components — nothing to view');

  // Interface objects need no special case: Canvas/RectTransform/UiImage/
  // UiText/UiButton are ordinary components on ordinary <o> objects.
  const uiNodes = 0;
  M._bliss_scene_finish();
  return { objects: created.length, components, cameras, uiNodes };
}

function writeBsb(M, outPath) {
  const len = M._bliss_bsb_write();
  if (len <= 0) throw new Error('.bsb write failed (scene too large?)');
  const buf = M._bliss_bsb_buffer();
  fs.writeFileSync(outPath, Buffer.from(M.HEAPU8.slice(buf, buf + len)));
  return len;
}

module.exports = { parseXml, bootEngine, loadSceneXml, buildScene, writeBsb };

// ---- CLI --------------------------------------------------------------------
if (require.main === module) {
  const [, , IN, OUT, ENGINE] = process.argv;
  if (!IN || !OUT) {
    console.error('usage: node tools/scene_compiler.js <in.bscene> <out.bsb> [bliss.js]');
    process.exit(2);
  }
  const xmlText = fs.readFileSync(IN, 'utf8');
  bootEngine(ENGINE).then(M => {
    try {
      // the scene's project (<project>/scenes/<x>.bscene) boots the engine with its own heaps and caps
      const pb = require('./project_boot.js');
      pb.applyProjectBoot(M, pb.projectJsonForScene(IN), { heaps: 'sim' });
      if (!M._bliss_init()) throw new Error('engine init failed');
      const c = loadSceneXml(M, xmlText);
      const len = writeBsb(M, OUT);
      console.log(`compiled ${path.basename(IN)} → ${path.basename(OUT)}: ` +
                  `${len} bytes (${c.objects} objects, ${c.components} components, ` +
                  `${c.cameras} cameras, ${c.uiNodes} ui nodes; ` +
                  `XML was ${xmlText.length} bytes)`);
      // exitCode, not exit(): Node 24 on Windows can abort in libuv when exit()
      // races a closing handle, which turned a successful compile into a failure
      process.exitCode = 0;
    } catch (e) { console.error('error: ' + e.message); process.exitCode = 1; }
  });
}
