#!/usr/bin/env node
// Bliss Engine — COLLECTIONS (.bcol) as an authoring primitive, headlessly.
//
// WHY THIS FILE EXISTS
//
// A collection is this engine's prefab: a reusable subtree, saved as the same
// format-3 <o> dialect a scene uses, under a <collection> root. The editor has
// had both halves of the loop for a while — "Save as Collection" writes one
// (shell/editor.html ▸ collectionXmlFromSelection) and dropping one out of the
// asset browser instantiates it (▸ instantiateCollection).
//
// The HEADLESS side had only half. tools/scene_api.js ▸ buildCollectionXml can
// WRITE a .bcol. Nothing could read one back. So a generator that wanted a
// repeated structure had no choice but to re-emit the structure inline, once
// per instance, in JavaScript — the repetition was in the TOOL rather than in
// the data, so opening the project in the editor showed no prefabs at all.
//
// This file is the missing half, and it is deliberately NOT a new op.
// instantiateCollection in the editor is DOM code that can never run in node;
// a `collection.instantiate` op in tools/scene_ops.js would have to be, since
// that file is loaded by the browser editor with a <script> tag and may touch
// nothing but the Module object — no fs, no DOMParser. So the expansion lives
// one level up, in the authoring TOOL layer, and what it produces is an
// ORDINARY OP BATCH: object.create + component.attach, the same ops the
// generator was writing by hand. Nothing new enters the protocol, the executor
// is untouched, and the result is byte-identical to the inline version — which
// is exactly the property that let a project's restructure be verified by
// `git diff` on the generated .bscene rather than by eye.
//
// WHAT A PREFAB INSTANCE IS, HONESTLY
//
// A .bcol instance is a COPY, not a live link. That is already true of the
// editor's drag-and-drop, and it is true here: the collection is the source of
// truth at BUILD time, so editing one and re-running the generator updates
// every instance, but a scene already on disk does not follow a later edit to
// the .bcol. This engine has no instance-override/linked-prefab machinery and
// this file does not invent one. What it buys is real all the same: the
// structure exists ONCE, in a file a designer can open, and every scene that
// uses it is generated from that file.
//
// Usage (from a build tool):
//   const CO = require('./collection_ops.js');
//   CO.save(session, roots, file, 'Tile Palette');          // author it
//   const inst = CO.instantiate(xml, schema, { parent: '$x', prefix: '$tp' });
//   push(...inst.ops);   inst.ref('Tile Palette/grape')     // use it
'use strict';
const fs = require('fs');
const path = require('path');
const { parseXml } = require('./scene_compiler.js');
const { buildCollectionXml } = require('./scene_api.js');

// Field kinds, as in scene_compiler.js: 0 milli number, 1 string, 2 entity.
const KIND_MILLI = 0, KIND_STRING = 1, KIND_ENTITY = 2;

// ---- writing ----------------------------------------------------------------

// Save the subtrees `roots` (entity ids) as a .bcol. Thin, but it is the one
// place the directory convention and the .bcol extension are spelled, so a
// tool never builds that path itself.
function save(sessionHolder, roots, file, name) {
  fs.mkdirSync(path.dirname(file), { recursive: true });
  const xml = buildCollectionXml(sessionHolder.M, sessionHolder.session, roots, name);
  fs.writeFileSync(file, xml);
  return { file, name, roots: roots.length, bytes: xml.length };
}

// ---- reading ----------------------------------------------------------------

// Parse a .bcol into { name, roots: [node] }. Hard-errors on anything that is
// not a format-3 collection, for the same reason scene_compiler does: a silent
// skip here becomes an empty screen three steps later.
function parse(xml) {
  const doc = parseXml(xml);
  const cn = doc.children.find(c => c.tag === 'collection');
  if (!cn) throw new Error('not a .bcol: no <collection> element');
  if (cn.attrs.format !== '3')
    throw new Error(`unsupported .bcol format "${cn.attrs.format}" — this reads format 3`);
  return { name: cn.attrs.name || 'Collection',
           roots: cn.children.filter(c => c.tag === 'o') };
}

// Expand a collection into the op batch that reproduces it under `parent`.
//
// TWO PASSES, and it is the same two the .bsb loader makes (scene_compiler.js
// ▸ buildScene): every object first, then every component. An ENTITY-kind
// field inside a collection is a document-order serial that may point FORWARD
// — a rules object naming a HUD banner declared after it — and a one-pass
// walk would resolve it to nothing without saying so.
//
// opts:
//   parent   ref or id the roots are created under (undefined = scene root)
//   prefix   ref namespace; every object gets `${prefix}:${n}` so two
//            instances of the same collection in one batch cannot collide
//   name     rename the FIRST root (an instance may be called something else)
//   pos      position the FIRST root (the drop point, as the editor's does)
//   alias    { 'name/path': '$ref' } — bind chosen objects to refs the CALLER
//            chooses. Without it every ref is generated, and a batch that has
//            to point a component at something inside the instance would have
//            to go through inst.ref() at the call site. With it the scene
//            builder keeps the ref names it already used, which is what made
//            this restructure a provable no-op rather than a rewrite.
//
// Returns { ops, refs, ref(path), rootRef }, where a path is the object's
// NAME PATH inside the collection — 'Tile Prefabs/grape' — because a name is
// what game code keys its lookups on (templates and widgets are found by name)
// and a generated ref would be a second, private name for the same thing.
function instantiate(xml, schema, opts = {}) {
  const col = parse(xml);
  const prefix = opts.prefix || '$c';
  const byName = schema;                       // { CompName: {id, fields, ...} }

  const alias = opts.alias || {};
  const ops = [], attach = [], refs = new Map();
  const serialRef = [null];                    // 1-based, mirrors the writer's
  const seenAlias = new Set();
  let n = 0;

  const walk = (node, parentRef, pathPrefix, isFirstRoot) => {
    const name = node.attrs.name || '';
    const p = pathPrefix ? `${pathPrefix}/${name}` : name;
    // An aliased path that matches twice would bind ONE ref to two objects and
    // the second would silently win, so it is refused rather than resolved.
    if (alias[p] && seenAlias.has(p))
      throw new Error(`collection "${col.name}": "${p}" names more than one ` +
        `object, so it cannot be aliased`);
    const ref = alias[p] || `${prefix}:${n}`;
    if (alias[p]) seenAlias.add(p);
    n++;
    serialRef.push(ref);
    // First writer wins: if a collection has two children of one name, the
    // path is ambiguous and silently picking the last would be the worse of
    // the two failures.
    if (!refs.has(p)) refs.set(p, ref);

    const pos = (node.attrs.pos || '0 0 0').split(/\s+/).map(v => (+v || 0) / 1000);
    const rot = (node.attrs.rot || '0 0 0 1000').split(/\s+/).map(v => (+v || 0) / 1000);
    const op = {
      op: 'object.create', as: ref,
      name: (isFirstRoot && opts.name !== undefined) ? opts.name : name,
      pos: (isFirstRoot && opts.pos) ? opts.pos : pos,
      rot, scale: (+(node.attrs.scale ?? 1000) || 0) / 1000,
      active: node.attrs.active !== '0',
    };
    if (node.attrs.ui === '1') op.ui = true;          // the presentation band (scene_ops object.create)
    if (parentRef !== undefined) op.parent = parentRef;
    ops.push(op);

    for (const cn of node.children) {
      if (cn.tag !== 'c') continue;
      const comp = byName[cn.attrs.n];
      // An unknown component is a BUILD error here, unlike in the .bsb loader
      // which skips it: a generator quietly dropping a component produces a
      // scene that loads and misbehaves, and this runs against the same wasm
      // that wrote the file moments ago, so there is no forward-compat case.
      if (!comp) throw new Error(`collection "${col.name}" names unknown component "${cn.attrs.n}"`);
      const fields = {};
      comp.fields.forEach(fld => {
        if (!(fld.name in cn.attrs)) return;   // absent: keep the default
        const raw = cn.attrs[fld.name];
        const kind = fld.kind | 0;
        // The op layer takes ENGINE UNITS and multiplies by 1000
        // (scene_ops.js ▸ toMilli); the file holds the milli int. Dividing
        // here is exact for every integer this format can hold, and it means
        // a field written by ops and a field read back from a .bcol travel
        // the same code path.
        fields[fld.name] = kind === KIND_STRING ? raw
                         : kind === KIND_ENTITY ? { serial: Math.round(+raw) }
                         : (+raw || 0) / 1000;
      });
      attach.push({ op: 'component.attach', id: ref, type: comp.name, fields });
    }
    for (const kid of node.children)
      if (kid.tag === 'o') walk(kid, ref, p, false);
  };

  col.roots.forEach((r, i) => walk(r, opts.parent, '', i === 0));

  // An alias that matched nothing is a typo that would otherwise surface as an
  // "unresolved ref" a hundred ops later, pointing at the wrong file.
  for (const k of Object.keys(alias))
    if (!seenAlias.has(k))
      throw new Error(`collection "${col.name}" has no object at "${k}" to alias ` +
        `(have: ${[...refs.keys()].join(', ')})`);

  // Pass 2: entity serials, now that every ref exists.
  for (const a of attach) {
    for (const [k, v] of Object.entries(a.fields)) {
      if (v === null || typeof v !== 'object' || !('serial' in v)) continue;
      const s = v.serial;
      if (s >= 1 && s < serialRef.length) a.fields[k] = serialRef[s];
      else if (s === -1) a.fields[k] = null;
      // A serial pointing OUTSIDE the collection is a dangling reference the
      // writer could not have produced from a self-contained subtree. Saying
      // so is the whole value of noticing.
      else throw new Error(
        `collection "${col.name}": ${a.type}.${k} references serial ${s}, ` +
        `outside the collection (${serialRef.length - 1} objects)`);
    }
    ops.push(a);
  }

  const ref = p => {
    const r = refs.get(p);
    if (!r) throw new Error(`collection "${col.name}" has no object at "${p}" ` +
      `(have: ${[...refs.keys()].join(', ')})`);
    return r;
  };
  return { ops, refs, ref, rootRef: serialRef[1], name: col.name,
           count: n };
}

// Read a .bcol off disk and expand it. The two-liner every caller wants.
function load(file, schema, opts) {
  return instantiate(fs.readFileSync(file, 'utf8'), schema, opts);
}

module.exports = { save, parse, instantiate, load };
