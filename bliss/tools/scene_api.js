#!/usr/bin/env node
// Bliss Engine — headless authoring session over the ONE op protocol.
//
// This is the batch-mode face of the editor: it boots the same wasm the
// browser runs, opens a project scene, applies op batches
// (tools/scene_ops.js — the same executor the editor itself uses), and
// saves the result as the same artifacts the editor reads: a .bscene
// (format 3, human-readable, versioned) plus its compiled .bsb.
//
// The point is that there is no private authoring path. An agent building
// a game does it through these ops, the files land in projects/<name>/,
// and a human opens exactly those files in the editor.
//
// Usage:
//   node tools/scene_api.js --project mygame --scene level_1 \
//        --ops ops.json [--new "Level 1"] [--engine build/web/bliss.js]
//   node tools/scene_api.js --project mygame --scene level_1 --tree
//   node tools/scene_api.js --schema
'use strict';
const fs = require('fs');
const path = require('path');
const { bootEngine, loadSceneXml } = require('./scene_compiler.js');
const BlissOps = require('./scene_ops.js');

const projects = require('./projects_dir.js');

// ---- project layout ---------------------------------------------------------
// <project>/{project.json, scenes/*.bscene + *.bsb, collections, assets}, wherever the
// project lives: tools/projects_dir.js (BLISS_PROJECTS_DIR, then <engine>/projects).
function projectDir(name, sub) {
  if (!/^[A-Za-z0-9_-]+$/.test(name || '')) throw new Error('bad project name');
  return sub ? projects.projectDir(name, sub) : projects.projectDir(name);
}
function ensureProject(name, meta = {}) {
  const base = projectDir(name);
  for (const sub of ['scenes', 'collections', 'dist', 'assets'])
    fs.mkdirSync(path.join(base, sub), { recursive: true });
  const pj = path.join(base, 'project.json');
  if (!fs.existsSync(pj))
    fs.writeFileSync(pj, JSON.stringify({ name, default_scene: '', ...meta }, null, 2) + '\n');
  return base;
}

// ---- .bscene format 3 writer (mirrors the editor's, same output) ------------
// Newlines, CRs and tabs as character references: an XML parser normalises a literal one in an
// attribute value to a space (the editor's DOMParser does), and a paragraph break is a newline.
const xesc = s => String(s).replace(/&/g, '&amp;').replace(/</g, '&lt;')
                           .replace(/"/g, '&quot;').replace(/\n/g, '&#10;')
                           .replace(/\r/g, '&#13;').replace(/\t/g, '&#9;');

// The ONE object serializer. A scene and a collection are the same <o> dialect
// under different roots — the editor writes both from its objectXml for exactly
// this reason, and a second copy here would be the side channel again, one
// component field behind the day someone adds a field.
function sceneWriter(M, session) {
  M._bliss_ui_sync_strings();     // publish live labels into string fields
  const str = p => M.UTF8ToString(p);
  const comps = Object.values(session.schema());
  const childIds = e => {
    const out = [];
    for (let c = M._bliss_object_first_child(e); c >= 0;
         c = M._bliss_object_next_sibling(c)) out.push(c);
    return out;
  };
  // document-order serials for ENTITY-kind fields
  const serial = new Map();
  let sn = 0;
  const number = e => { serial.set(e, ++sn); childIds(e).forEach(number); };
  childIds(-1).forEach(number);
  const serialOf = e => serial.get(e) ?? -1;

  const compXml = (e, indent) => {
    let xml = '';
    for (const c of comps) {
      if (!M._bliss_comp_has(c.id, e)) continue;
      xml += `${indent}<c n="${c.name}"`;
      c.fields.forEach((fld, fi) => {
        const raw = M._bliss_comp_get(c.id, e, fi);
        const v = (fld.kind | 0) === 1 ? xesc(str(M._bliss_table_str(raw)))
                : (fld.kind | 0) === 2 ? serialOf(raw) : raw;
        xml += ` ${fld.name}="${v}"`;
      });
      xml += '/>\n';
    }
    return xml;
  };
  const objectXml = (e, indent) => {
    const pos = [0, 1, 2].map(a => M._bliss_object_get_pos_milli(e, a));
    const rot = [0, 1, 2, 3].map(a => M._bliss_object_get_rot_milli(e, a));
    let xml = `${indent}<o name="${xesc(str(M._bliss_object_name(e)))}" ` +
      `pos="${pos.join(' ')}" rot="${rot.join(' ')}" ` +
      `scale="${M._bliss_object_get_scale_milli(e)}"` +
      `${M._bliss_object_active(e) ? '' : ' active="0"'}` +
      `${M._bliss_object_is_ui && M._bliss_object_is_ui(e) ? ' ui="1"' : ''}>\n`;
    xml += compXml(e, indent + '  ');
    for (const c of childIds(e)) xml += objectXml(c, indent + '  ');
    return xml + `${indent}</o>\n`;
  };
  return { objectXml, roots: () => childIds(-1) };
}

function buildSceneXml(M, session) {
  const w = sceneWriter(M, session);
  let xml = '<?xml version="1.0" encoding="UTF-8"?>\n' +
    `<scene format="3" name="${xesc(M.UTF8ToString(M._bliss_scene_name()))}" ` +
    `speed_milli="${M._bliss_get_speed_milli()}">\n`;
  for (const r of w.roots()) xml += w.objectXml(r, '  ');
  return xml + '</scene>\n';
}

// A Collection (.bcol) is a reusable subtree — the same fragment the editor's
// "Save as Collection" writes, so one produced headlessly drops into the asset
// browser and instantiates like any other.
function buildCollectionXml(M, session, roots, name) {
  const w = sceneWriter(M, session);
  let xml = `<collection format="3" name="${xesc(name)}">\n`;
  for (const r of roots) xml += w.objectXml(r, '  ');
  return xml + '</collection>\n';
}

// ---- the session ------------------------------------------------------------
// ONE engine instance per process: node caches the wasm module, and a second
// boot would wait forever on an init callback that already fired. Scenes are
// opened into that instance (scene_new resets the world), so a tool can walk
// a whole project in one run.
let cachedM = null;
async function bootOnce(engine, project) {
  if (!cachedM) {
    cachedM = await bootEngine(engine || null, /*quiet=*/true);
    // the PROJECT's heaps and caps, as the game shell boots it (project.json "heaps",
    // "caps"): a big project's components outgrow the engine's dev_small default sim
    // heap, and its scene the default pools
    try {
      const pj = project && JSON.parse(fs.readFileSync(path.join(projectDir(project), 'project.json'), 'utf8'));
      require('./project_boot.js').applyProjectBoot(cachedM, pj, { heaps: true });
    } catch (e) { /* no project file: the default heaps and caps */ }
    if (!cachedM._bliss_init()) throw new Error('engine init failed');
  }
  return cachedM;
}

async function openSession({ engine, project, scene, create } = {}) {
  const M = await bootOnce(engine, project);
  // collider.from_mesh reads a mesh's collision proxies from the project's assets
  // (<mesh>.colliders.json, written by tools/mesh_compiler.py on import)
  const loadColliders = mesh => {
    if (!project || !/^[\w\-. ]{1,64}$/.test(mesh)) return null;
    const f = path.join(projectDir(project, 'assets'), mesh + '.colliders.json');
    return fs.existsSync(f) ? JSON.parse(fs.readFileSync(f, 'utf8')) : null;
  };
  const session = BlissOps.createSession(M, { loadColliders });
  let scenePath = null;

  if (project && scene) {
    ensureProject(project);
    scenePath = path.join(projectDir(project, 'scenes'), scene + '.bscene');
    if (fs.existsSync(scenePath)) loadSceneXml(M, fs.readFileSync(scenePath, 'utf8'));
    else if (create) M.ccall('bliss_scene_new', null, ['string'], [create]);
    else throw new Error(`scene not found: ${scenePath} (pass --new to create)`);
  }

  return {
    M, session, project, scene, scenePath,
    apply: ops => session.apply(ops),
    tree: () => session.tree(),
    // Save BOTH artifacts: the editable .bscene (source of truth, versioned)
    // and the compiled .bsb the runtime loads.
    save() {
      if (!scenePath) throw new Error('no project scene bound to this session');
      M._bliss_scene_finish();
      const xml = buildSceneXml(M, session);
      fs.writeFileSync(scenePath, xml);
      const len = M._bliss_bsb_write();
      if (len <= 0) throw new Error('.bsb write failed');
      const bsb = scenePath.replace(/\.bscene$/, '.bsb');
      const ptr = M._bliss_bsb_buffer();
      fs.writeFileSync(bsb, Buffer.from(M.HEAPU8.subarray(ptr, ptr + len)));
      return { scene: scenePath, bsb, bytes: len, objects: M._bliss_object_count() };
    },
  };
}

module.exports = { openSession, ensureProject, projectDir, buildSceneXml,
                   buildCollectionXml };

// ---- CLI --------------------------------------------------------------------
if (require.main === module) {
  const arg = (n, d) => {
    const i = process.argv.indexOf('--' + n);
    return i >= 0 ? (process.argv[i + 1] ?? true) : d;
  };
  (async () => {
    const s = await openSession({
      engine: arg('engine', null), project: arg('project', null),
      scene: arg('scene', null), create: arg('new', null),
    });
    if (arg('schema', false)) {
      console.log(JSON.stringify(s.session.schema(), null, 2));
      process.exit(0);
    }
    if (arg('tree', false)) {
      console.log(JSON.stringify(s.tree(), null, 2));
      process.exit(0);
    }
    const opsFile = arg('ops', null);
    const ops = opsFile ? JSON.parse(fs.readFileSync(opsFile, 'utf8')) : [];
    const results = s.apply(ops);
    const saved = s.scenePath ? s.save() : null;
    console.log(JSON.stringify({ ok: true, applied: ops.length, results, saved }, null, 2));
    process.exit(0);
  })().catch(e => {
    console.error(JSON.stringify({ ok: false, error: e.message }));
    process.exit(1);
  });
}
