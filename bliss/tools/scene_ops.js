// Bliss Engine — THE authoring protocol.
//
// One JSON op vocabulary for building and editing scenes, and one executor
// for it. Everything that authors a scene speaks this: the REST API, the
// MCP server, the headless session (tools/scene_api.js), and the browser
// editor itself. There is no side channel — if an agent can do it, the
// editor can do it, and vice versa, because it is the same code running
// against the same engine exports.
//
// Transport-neutral BY CONSTRUCTION: this file touches nothing but a
// Module-like object (the emscripten instance). Node requires it; the
// editor loads it with a <script> tag and hands it `Module`. That is what
// lets an agent drive a headless session or a live editor with one batch.
//
// ---- the vocabulary ---------------------------------------------------------
//   scene.new     {name}                     start an empty scene
//   scene.set     {name?, speed?}            scene properties
//   scene.finish  {}                         commit (world pass + hooks)
//   object.create {parent?, name?, pos?, rot?, scale?, active?, as?}
//   object.set    {id, name?, pos?, rot?, scale?, active?}
//   object.destroy{id}
//   object.reparent {id, parent, index?}    index = sibling position
//   object.instantiate {src, parent?, as?}   deep copy (the prefab primitive)
//   component.attach {id, type, fields?}
//   component.detach {id, type}
//   component.set    {id, type, fields}
//   ui.add   {parent?, type, fields?, text?, event?, image?, font?, as?}
//   ui.set   {id, fields?, text?, event?, image?, font?}
//            font: a UiText's font family ("" = the UI font); also accepted as fields.font
//   ui.remove{id}
//   query.schema {}                          component types + field defs
//   query.tree   {}                          the whole hierarchy as JSON
//   query.find   {name}                      object ids by exact name
//   debug.profiler {on}                      profiler + capture ring on/off
//   debug.capture  {frames?, run?, dt?}      read back the frame-capture ring
//   collider.from_mesh {id, colliders?, mesh?, replace?}
//                                            one child Collider object per collision
//                                            proxy of the object's mesh (docs/physics.md);
//                                            a convex proxy also gets its ConvexHull
//   region.fit {id, pad?}                    the Region's occupancy box fitted to every
//                                            Collider at or under the object, grown by pad
//                                            metres (0.25); attaches the Region if missing
//
// collider.from_mesh is a MACRO: when it runs it becomes the primitive ops it means —
// object.destroy for the proxy children it made before (children named COL_*/UBX_*/UCX_*
// carrying a Collider), then object.create for each proxy — expanded IN PLACE, so undo,
// rollback and the history need nothing new. Its data is the mesh's <mesh>.colliders.json
// (tools/mesh_compiler.py writes it on import): passed inline as `colliders` (the file's
// object or its `list`), or read through the session's `loadColliders(meshName)` hook (the
// headless session reads the project's assets; the editor fetches first). The mesh is the
// object's MeshRenderer.mesh unless `mesh` names one; MeshRenderer.vis_scale scales the
// proxies with the drawing. No RigidBody is added: furniture or room is the designer's call.
//
// The debug.* pair OBSERVES; it changes nothing in the scene and has no
// inverse, exactly like query.*. It lives in this vocabulary rather than in a
// channel of its own so an agent diagnosing a slow frame uses the same door
// it uses to fix one — and so the editor's own Performance panel and an
// agent's capture are, once again, the same code reading the same ring.
//
// ---- the two things that make batches usable --------------------------------
// SYMBOLIC REFS: any op may carry `as: "$door"`, and any id/parent/src
// (and any ENTITY-kind field value) may be that string. So one batch can
// build a hierarchy and wire references inside itself, without a round trip
// per object.
//
// TYPED FIELDS: component fields are addressed BY NAME and take natural
// values — a number in engine units (converted to the sim's milli ints), a
// STRING for string fields (interned into the scene's DataTable), or an id
// / $ref for ENTITY fields. Callers never deal with field indices or milli.
//
// ---- UNDO IS PART OF THE PROTOCOL -------------------------------------------
// applyUndoable(ops) returns the INVERSE batch alongside the results: the ops
// that put the scene back exactly as it was. Undo therefore works the same
// for a designer nudging an object and for an agent's hundred-op batch (which
// undoes as ONE step), because both go through this executor. Building it
// here rather than in the editor is what keeps that true — an editor-only
// undo stack would silently not cover agent edits, and vice versa.
//
// Inverses are captured BEFORE the op runs, from live engine state:
//   create/ui.add   → destroy
//   destroy         → a full re-creation batch for the subtree (snapshot)
//   set/component.* → the same op carrying the previous values
//   reparent        → reparent back to the old parent AT THE OLD INDEX
// Ops that cannot be meaningfully reversed (scene.new, queries) yield none,
// and mark the batch as a history barrier.
'use strict';

(function (root, factory) {
  if (typeof module === 'object' && module.exports) module.exports = factory();
  else root.BlissOps = factory();
}(typeof self !== 'undefined' ? self : this, function () {

// APPENDED (input). The numbers are the engine's UiType and a snapshot
// round-trips through them, so a new widget goes on the end.
const UI_TYPES = { canvas: 0, panel: 1, text: 2, button: 3, input: 4,
                   scroll: 5, rich: 6, text_area: 7 };

// ---- the frame-capture ring, read back ---------------------------------------
// Engine-side half of a capture: per-frame cost and per-zone timings, walked
// out of the flat float buffer bliss_capture_read() fills. Module-only, like
// everything else in this file, so the browser editor and a headless node
// session decode the ring with the SAME code — a number an agent reads is
// then the number the Performance panel shows, by construction.
//
// Buffer layout is documented at bliss_capture_read in shell/main.cpp.
function readCaptureRing(M, maxFrames) {
  const n = M._bliss_capture_read(maxFrames === undefined ? 240 : maxFrames | 0);
  const stride = M._bliss_capture_stride();
  const base = M._bliss_capture_buffer() >> 2;
  const F = M.HEAPF32;
  const zoneCount = M._bliss_capture_zone_count();
  const zones = [];
  for (let i = 0; i < zoneCount; i++)
    zones.push(M.UTF8ToString(M._bliss_capture_zone_name(i)));

  const records = [];
  for (let k = 0; k < n; k++) {
    const o = base + k * stride;
    const rec = { frame: F[o], tick: F[o + 1], dt_ms: F[o + 2],
                  cost_ms: F[o + 3], t_ms: F[o + 4], zones: {} };
    for (let z = 0; z < zoneCount; z++) {
      const calls = F[o + 5 + z * 2];
      if (calls > 0) rec.zones[zones[z]] = { calls, ms: F[o + 5 + z * 2 + 1] };
    }
    records.push(rec);
  }
  return { zones, records };
}

// ---- the capture document ----------------------------------------------------
// The shape every door returns: the editor panel, POST /api/capture and the
// MCP tool all hand back THIS. Records may carry extra blocks the engine knows
// nothing about — `phases` (JS stages), `gpu` (per-pass GPU time) and
// `counters` — and the summary picks them up automatically when present, so
// the headless document is the same document minus the halves headless does
// not have.
const capPct = (sorted, p) =>
  sorted.length ? sorted[Math.min(sorted.length - 1,
                                  Math.floor(p * (sorted.length - 1)))] : 0;
const cap4 = v => Math.round(v * 10000) / 10000;

function capDist(values) {
  if (!values.length) return null;
  const s = [...values].sort((a, b) => a - b);
  return { mean: cap4(s.reduce((a, b) => a + b, 0) / s.length),
           p50: cap4(capPct(s, 0.5)), p95: cap4(capPct(s, 0.95)),
           p99: cap4(capPct(s, 0.99)), max: cap4(s[s.length - 1]), min: cap4(s[0]) };
}

// Ranked mean cost per zone / phase / GPU pass. Deliberately just arithmetic:
// the tool reports where the time went and leaves the diagnosis to whoever
// reads it. The mean divides by EVERY frame, not by the frames the entry
// appeared in — a zone that costs 8 ms every tenth frame is a 0.8 ms/frame
// tax, and hiding that behind "8 ms when it runs" is how sim work at 10 Hz
// gets mistaken for the thing making a 60 Hz frame late.
function capRank(records, keys, pick) {
  const out = [];
  for (const k of keys) {
    let sum = 0, worst = 0, seen = 0;
    for (const r of records) {
      const v = pick(r, k);
      if (v === undefined || v === null) continue;
      sum += v; seen++; if (v > worst) worst = v;
    }
    if (!seen) continue;
    out.push({ name: k, mean_ms: cap4(sum / records.length),
               max_ms: cap4(worst), frames: seen });
  }
  return out.sort((a, b) => b.mean_ms - a.mean_ms);
}

function capCounters(records) {
  const out = {};
  const withC = records.filter(r => r.counters);
  if (!withC.length) return out;
  const keys = new Set();
  for (const r of withC) for (const k in r.counters) keys.add(k);
  for (const k of keys) {
    const vals = withC.map(r => r.counters[k] || 0);
    out[k] = { mean: Math.round(vals.reduce((a, b) => a + b, 0) / vals.length * 10) / 10,
               max: Math.max(...vals) };
  }
  return out;
}

function capSummary(records, zones, phases, gpuPasses) {
  if (!records.length) return { frames: 0 };
  let worst = records[0];
  for (const r of records) if (r.dt_ms > worst.dt_ms) worst = r;
  const js = records.filter(r => r.js_ms !== undefined).map(r => r.js_ms);
  const gpu = records.filter(r => r.gpu_ms !== undefined).map(r => r.gpu_ms);
  const span = records[records.length - 1].t_ms - records[0].t_ms;
  return {
    frames: records.length,
    span_ms: Math.round(span * 100) / 100,
    // Display fps in a real frame loop; uncapped throughput in a tight one —
    // see `realtime` on the capture document.
    fps_mean: span > 0 ? Math.round((records.length - 1) * 1000 / span * 10) / 10 : 0,
    frame_ms: capDist(records.map(r => r.dt_ms)),   // vsync cadence — what the eye sees
    engine_ms: capDist(records.map(r => r.cost_ms)),
    js_ms: js.length ? capDist(js) : null,
    gpu_ms: gpu.length ? capDist(gpu) : null,
    worst_frame: { frame: worst.frame, dt_ms: cap4(worst.dt_ms),
                   cost_ms: cap4(worst.cost_ms) },
    top_zones: capRank(records, zones, (r, k) => r.zones[k] && r.zones[k].ms),
    top_phases: capRank(records, phases, (r, k) => r.phases && r.phases[k]),
    top_gpu: capRank(records, gpuPasses, (r, k) => r.gpu && r.gpu[k]),
    counters: capCounters(records),
  };
}

function buildCapture(records, zones, source, extra = {}) {
  const phases = new Set(), gpuPasses = new Set(), counters = new Set();
  for (const r of records) {
    for (const k in (r.phases || {})) phases.add(k);
    for (const k in (r.gpu || {})) gpuPasses.add(k);
    for (const k in (r.counters || {})) counters.add(k);
  }
  return {
    format: 'bliss-frame-capture', version: 1, source,
    frames: records.length, zones,
    phases: [...phases], gpu_passes: gpuPasses.size ? [...gpuPasses] : null,
    counters: [...counters],
    ...extra,
    summary: capSummary(records, zones, [...phases], [...gpuPasses]),
    records,
  };
}

// Engine-only capture: what a headless session can honestly report. No JS
// phases and no GPU passes, because there is no page and no GPU.
function readCapture(M, maxFrames, source = 'headless') {
  const { zones, records } = readCaptureRing(M, maxFrames);
  return buildCapture(records, zones, source,
                      { scene: M.UTF8ToString(M._bliss_scene_name()) });
}

// Fields are declared in engine units; the sim stores milli ints.
const toMilli = v => Math.round((+v || 0) * 1000);

function createSession(M, opts = {}) {
  const cstr = (fn, args, types) => M.ccall(fn, 'number', types, args);
  const str = p => M.UTF8ToString(p);

  // ---- component schema (cached; ids are stable for the process) ----------
  let schema = null;
  const getSchema = () => {
    if (!schema) {
      const raw = JSON.parse(str(M._bliss_components_json())).components;
      schema = {};
      for (const c of raw) {
        schema[c.name] = {
          id: c.id, name: c.name, unique: !!c.unique,
          fields: c.fields, was: (c.was || '').split(/[ ,]+/).filter(Boolean),
          index: Object.fromEntries(c.fields.map((f, i) => [f.name, i])),
        };
      }
    }
    return schema;
  };
  const compOrThrow = name => {
    const c = getSchema()[name] || Object.values(getSchema()).find(x => x.was.includes(name));   // (an old name too)
    if (!c) throw new Error(`unknown component "${name}" (have: ` +
      Object.keys(getSchema()).join(', ') + ')');
    return c;
  };

  // ---- symbolic refs -------------------------------------------------------
  const refs = new Map();
  const resolve = v => {
    if (typeof v === 'string' && v.startsWith('$')) {
      if (!refs.has(v)) throw new Error(`unresolved ref ${v}`);
      return refs.get(v);
    }
    if (v === null || v === undefined) return -1;
    return v | 0;
  };
  const bind = (op, id) => { if (op.as) refs.set(op.as, id); return id; };

  const alive = id => M._bliss_object_alive(id) === 1;
  const needObject = id => {
    if (!alive(id)) throw new Error(`no such object: ${id}`);
    return id;
  };

  // ---- object helpers ------------------------------------------------------
  const setName = (id, name) =>
    M.ccall('bliss_object_set_name', null, ['string', 'number'], [String(name), id]);
  const applyTransform = (id, op) => {
    if (op.pos) M._bliss_object_set_pos_milli(id, toMilli(op.pos[0]), toMilli(op.pos[1]), toMilli(op.pos[2]));
    if (op.rot) M._bliss_object_set_rot_milli(id, toMilli(op.rot[0]), toMilli(op.rot[1]), toMilli(op.rot[2]), toMilli(op.rot[3]));
    if (op.scale !== undefined) M._bliss_object_set_scale_milli(id, toMilli(op.scale));
    if (op.active !== undefined) M._bliss_object_set_active(id, op.active ? 1 : 0);
    if (op.name !== undefined) setName(id, op.name);
  };

  // ---- component field writes (the typed part) -----------------------------
  const setFields = (id, comp, fields) => {
    for (const [fname, raw] of Object.entries(fields || {})) {
      const fi = comp.index[fname];
      if (fi === undefined)
        throw new Error(`component ${comp.name} has no field "${fname}" (have: ` +
          comp.fields.map(f => f.name).join(', ') + ')');
      const kind = comp.fields[fi].kind | 0;
      let value;
      if (kind === 1) {                     // STRING → DataTable index
        value = cstr('bliss_table_add_str', [String(raw)], ['string']);
      } else if (kind === 2) {              // ENTITY → object id (or $ref)
        value = raw === null || raw === undefined ? -1 : resolve(raw);
      } else {                              // number in engine units
        value = toMilli(raw);
      }
      M._bliss_comp_set(comp.id, id, fi, value);
    }
  };
  const readFields = (id, comp) => {
    const out = {};
    comp.fields.forEach((f, fi) => {
      const v = M._bliss_comp_get(comp.id, id, fi);
      out[f.name] = (f.kind | 0) === 1 ? str(M._bliss_table_str(v))
                  : (f.kind | 0) === 2 ? v
                  : v / 1000;
    });
    return out;
  };

  // ---- queries -------------------------------------------------------------
  const childIds = id => {
    const out = [];
    for (let c = M._bliss_object_first_child(id); c >= 0;
         c = M._bliss_object_next_sibling(c)) out.push(c);
    return out;
  };
  const describe = id => {
    const node = {
      id,
      name: str(M._bliss_object_name(id)),
      active: M._bliss_object_active(id) === 1,
      pos: [0, 1, 2].map(a => M._bliss_object_get_pos_milli(id, a) / 1000),
      components: {},
    };
    for (const c of Object.values(getSchema()))
      if (M._bliss_comp_has(c.id, id) === 1) node.components[c.name] = readFields(id, c);
    const kids = childIds(id).map(describe);
    if (kids.length) node.children = kids;
    return node;
  };
  // Live UI labels sit in component runtime buffers until a write interns
  // them; publish first so a query shows what the screen shows.
  const syncUi = () => { if (M._bliss_ui_sync_strings) M._bliss_ui_sync_strings(); };
  const tree = () => (syncUi(), {
    scene: str(M._bliss_scene_name()),
    objects: M._bliss_object_count(),
    roots: childIds(-1).map(describe),
  });
  // A subtree as the ops that would rebuild it — the inverse of a destroy.
  // Sibling position is preserved so an undone delete comes back where it
  // was, not at the end of its parent's children.
  const snapshotOps = (id, parentRef) => {
    const ops = [];
    const rt = M._bliss_comp_has ? null : null;   // (no special casing)
    const uiType = M._bliss_ui_type ? M._bliss_ui_type(id) : -1;
    const tag = `$restore${id}`;
    const components = {};
    for (const c of Object.values(getSchema()))
      if (M._bliss_comp_has(c.id, id) === 1) components[c.name] = readFields(id, c);
    // A UI object must be recreated through ui.add so it lands in the
    // presentation band with the right widget composition; everything else
    // is a plain object.
    if (uiType >= 0) {
      const names = Object.keys(UI_TYPES);
      ops.push({ op: 'ui.add', parent: parentRef, as: tag,
                 type: names[uiType] || 'panel',
                 text: str(M._bliss_ui_text(id)), event: str(M._bliss_ui_event(id)),
                 image: str(M._bliss_ui_image(id)) });
      // restore every authored field value on top of the preset
      for (const [type, fields] of Object.entries(components))
        ops.push({ op: 'component.set', id: tag, type, fields });
    } else {
      ops.push({ op: 'object.create', parent: parentRef, as: tag,
                 name: str(M._bliss_object_name(id)),
                 pos: [0, 1, 2].map(a => M._bliss_object_get_pos_milli(id, a) / 1000),
                 rot: [0, 1, 2, 3].map(a => M._bliss_object_get_rot_milli(id, a) / 1000),
                 scale: M._bliss_object_get_scale_milli(id) / 1000,
                 active: M._bliss_object_active(id) === 1,
                 components });
    }
    for (const c of childIds(id)) ops.push(...snapshotOps(c, tag));
    const idx = M._bliss_object_child_index ? M._bliss_object_child_index(id) : -1;
    if (idx >= 0) ops.push({ op: 'object.reparent', id: tag, parent: parentRef, index: idx });
    return ops;
  };

  const findByName = name => {
    const hits = [];
    const walk = id => {
      if (str(M._bliss_object_name(id)) === name) hits.push(id);
      childIds(id).forEach(walk);
    };
    childIds(-1).forEach(walk);
    return hits;
  };

  // ---- macros: ops that expand, at the moment they run, into primitive ops ----
  const PROXY_NAME = /^(COL_|UBX_|UCX_)/i;
  const MACROS = {
    'collider.from_mesh'(op) {
      const id = needObject(resolve(op.id));
      const S = getSchema();
      const mr = S.MeshRenderer, col = compOrThrow('Collider');
      const hasMr = mr && M._bliss_comp_has(mr.id, id) === 1;
      const meshName = op.mesh || (hasMr ? readFields(id, mr).mesh : '');
      let data = op.colliders;
      if (!data) {
        if (!meshName) throw new Error(`object ${id} has no MeshRenderer mesh to read colliders from (pass mesh or colliders)`);
        if (!opts.loadColliders) throw new Error('no colliders given, and this session cannot read asset files (pass colliders)');
        data = opts.loadColliders(String(meshName));
        if (!data) throw new Error(`no collision proxies for mesh "${meshName}" (${meshName}.colliders.json: re-import the model)`);
      }
      const list = Array.isArray(data) ? data : (data.list || []);
      const vs = hasMr ? (readFields(id, mr).vis_scale || 1) : 1;
      const ops = [];
      if (op.replace !== false)
        for (const c of childIds(id))
          if (PROXY_NAME.test(str(M._bliss_object_name(c))) && M._bliss_comp_has(col.id, c) === 1)
            ops.push({ op: 'object.destroy', id: c });
      // a convex hull's text is integer micrometres before the '|': scaled with the drawing
      const scaleHull = (text, k) => k === 1 ? text : (([v, f]) =>
        v.trim().split(/\s+/).map(n => Math.round(+n * k)).join(' ') + ' |' + f)(text.split('|'));
      const hasHull = !!S.ConvexHull;
      for (const c of list) {
        const box = c.half ? { half_x: c.half[0] * vs, half_y: c.half[1] * vs, half_z: c.half[2] * vs } : {};
        const components = {};
        if (c.shape === 'capsule')
          components.Collider = { shape: 2, radius: c.radius * vs, half_y: (c.half_segment || 0) * vs };
        else if (c.shape === 'convex' && c.hull && hasHull) {
          // shape 3000: the hull, with its box beside it for the simple model and the gizmo
          components.Collider = { shape: 3, ...box };
          components.ConvexHull = { points: scaleHull(c.hull, vs) };
        } else components.Collider = { shape: 1, ...box };
        ops.push({ op: 'object.create', parent: id, name: c.name,
                   pos: c.pos.map(v => v * vs), rot: c.rot || [0, 0, 0, 1], components });
      }
      return ops;
    },
    // region.fit {id, pad?}: the Region's occupancy box made to hold every Collider at or under
    // the object (the room as built), grown by `pad` metres (default 0.25) — attaching the Region
    // first if the object has none. Expands to component.attach? + component.set, so it undoes.
    'region.fit'(op) {
      const id = needObject(resolve(op.id));
      const rg = compOrThrow('Region');
      if (typeof M._bliss_region_fit !== 'function') throw new Error('this engine build has no region.fit (rebuild the wasm)');
      const pad = Math.round((op.pad === undefined ? 0.25 : +op.pad) * 1000);
      const n = M._bliss_region_fit(id, pad);
      if (!n) throw new Error(`object ${id} has no Collider at or under it to fit a room box to`);
      const v = [0, 1, 2, 3, 4, 5].map(k => M._bliss_region_fit_value(k) / 1000);
      const ops = [];
      if (M._bliss_comp_has(rg.id, id) !== 1) ops.push({ op: 'component.attach', id, type: 'Region' });
      ops.push({ op: 'component.set', id, type: 'Region', fields: {
        center_x: v[0], center_y: v[1], center_z: v[2], half_x: v[3], half_y: v[4], half_z: v[5] } });
      return ops;
    },
  };

  // ---- inverses (captured from live state, BEFORE the op runs) -------------
  const IRREVERSIBLE = new Set(['scene.new']);
  const readTransform = id => ({
    pos: [0, 1, 2].map(a => M._bliss_object_get_pos_milli(id, a) / 1000),
    rot: [0, 1, 2, 3].map(a => M._bliss_object_get_rot_milli(id, a) / 1000),
    scale: M._bliss_object_get_scale_milli(id) / 1000,
    active: M._bliss_object_active(id) === 1,
    name: str(M._bliss_object_name(id)),
  });

  function inverseOf(op) {
    switch (op.op) {
      case 'object.create':
      case 'object.instantiate':
      case 'ui.add':
        // the id only exists after the op; patched in by applyUndoable
        return { op: 'object.destroy', id: null, __needsResult: true };

      case 'object.set': {
        const id = resolve(op.id);
        if (!alive(id)) return null;
        return { op: 'object.set', id, ...readTransform(id) };
      }

      case 'object.destroy':
      case 'ui.remove': {
        const id = resolve(op.id);
        if (!alive(id)) return null;
        const p = M._bliss_object_parent(id);
        return { __batch: snapshotOps(id, p < 0 ? undefined : p) };
      }

      case 'object.reparent': {
        const id = resolve(op.id);
        if (!alive(id)) return null;
        const p = M._bliss_object_parent(id);
        return { op: 'object.reparent', id, parent: p < 0 ? undefined : p,
                 index: M._bliss_object_child_index(id) };
      }

      case 'component.set': {
        const id = resolve(op.id);
        const c = getSchema()[op.type];
        if (!alive(id) || !c || M._bliss_comp_has(c.id, id) !== 1) return null;
        const prev = {};
        for (const k of Object.keys(op.fields || {}))
          if (c.index[k] !== undefined) prev[k] = readFields(id, c)[k];
        return { op: 'component.set', id, type: op.type, fields: prev };
      }

      case 'component.attach': {
        const id = resolve(op.id);
        const c = getSchema()[op.type];
        if (!alive(id) || !c) return null;
        // already present? then the attach is really a field write
        return M._bliss_comp_has(c.id, id) === 1
          ? { op: 'component.set', id, type: op.type, fields: readFields(id, c) }
          : { op: 'component.detach', id, type: op.type };
      }

      case 'component.detach': {
        const id = resolve(op.id);
        const c = getSchema()[op.type];
        if (!alive(id) || !c || M._bliss_comp_has(c.id, id) !== 1) return null;
        return { op: 'component.attach', id, type: op.type, fields: readFields(id, c) };
      }

      case 'ui.set': {
        const id = resolve(op.id);
        if (!alive(id)) return null;
        const inv = { op: 'ui.set', id };
        if (op.fields) {
          inv.fields = {};
          for (const k of Object.keys(op.fields)) inv.fields[k] = uiGet(id, k);
        }
        if (op.text !== undefined) inv.text = str(M._bliss_ui_text(id));
        if (op.event !== undefined) inv.event = str(M._bliss_ui_event(id));
        if (op.image !== undefined) inv.image = str(M._bliss_ui_image(id));
        if (op.font !== undefined || (op.fields && typeof op.fields.font === 'string'))
          inv.font = str(M._bliss_ui_font(id));
        return inv;
      }

      case 'scene.set':
        return { op: 'scene.set', name: str(M._bliss_scene_name()),
                 speed: M._bliss_get_speed_milli() / 1000 };

      default:
        return null;                 // queries and scene.finish: nothing to undo
    }
  }

  // Apply a batch and return the ops that put the scene back. The inverse is
  // REVERSED so undoing replays it in the opposite order.
  // WHAT A BATCH DOES TO THE HIERARCHY (the editor's undo, 2026-12-11: every Ctrl+Z rebuilt the whole tree -- 128,309
  // objects in Manuscript Mastery's slice, seconds a press -- to undo one object.set). A batch of field writes alone
  // (object.set, component.set, ui.set, scene.set) leaves the tree as it was unless an object.set renamed an object or
  // turned it on or off; anything else (create, destroy, re-parent, instantiate, attach, detach, a macro) is structural.
  // applyUndoableScoped is applyUndoable plus `structural`: the editor rebuilds its tree only when it is true
  const FIELD_OPS = new Set(['object.set', 'component.set', 'ui.set', 'scene.set']);
  function treeMarks(ops) {
    const marks = [];
    for (const op of ops) {
      if (!op || !FIELD_OPS.has(op.op)) return null;
      if (op.op === 'object.set') {
        let id = -1;
        try { id = resolve(op.id); } catch { return null; }
        marks.push([id, alive(id) ? str(M._bliss_object_name(id)) : null, alive(id) ? M._bliss_object_active(id) : -1]);
      }
    }
    return marks;
  }
  function applyUndoableScoped(ops) {
    ops = Array.isArray(ops) ? ops : [ops];
    const before = treeMarks(ops);
    const r = applyUndoable(ops);
    let structural = before === null;
    if (!structural)
      for (const [id, name, act] of before)
        if (!alive(id) || str(M._bliss_object_name(id)) !== name || M._bliss_object_active(id) !== act) { structural = true; break; }
    return Object.assign({}, r, { structural });
  }

  function applyUndoable(ops) {
    ops = Array.isArray(ops) ? ops : [ops];
    const results = [];
    const inverse = [];
    let reversible = true;
    for (let i = 0; i < ops.length; ++i) {
      const op = ops[i];
      if (MACROS[op.op]) {                    // expand in place, then undo the pieces
        ops = ops.slice(0, i).concat(MACROS[op.op](op), ops.slice(i + 1));
        --i; continue;
      }
      if (IRREVERSIBLE.has(op.op)) reversible = false;
      let inv = null;
      try {
        inv = reversible ? inverseOf(op) : null;
      } catch { inv = null; }
      let res;
      try {
        res = applyOne(op);
      } catch (e) {
        e.message = `op ${i} (${op && op.op}): ${e.message}`;
        // roll back what already applied, so a failed batch leaves no debris
        try { apply(inverse.slice().reverse().flatMap(x => x.__batch || [x])); } catch {}
        throw e;
      }
      results.push(res);
      if (inv && inv.__needsResult) inv.id = res.id;
      if (inv) inverse.push(inv);
    }
    const flat = [];
    for (let i = inverse.length - 1; i >= 0; --i) {
      const inv = inverse[i];
      if (inv.__batch) flat.push(...inv.__batch);
      else { delete inv.__needsResult; flat.push(inv); }
    }
    return { results, inverse: flat, reversible };
  }

  // ---- the executor --------------------------------------------------------
  function apply(ops) {
    const results = [];
    ops = Array.isArray(ops) ? ops : [ops];
    for (let i = 0; i < ops.length; ++i) {
      const op = ops[i];
      if (MACROS[op.op]) {
        ops = ops.slice(0, i).concat(MACROS[op.op](op), ops.slice(i + 1));
        --i; continue;
      }
      try {
        results.push(applyOne(op));
      } catch (e) {
        e.message = `op ${i} (${op && op.op}): ${e.message}`;
        throw e;
      }
    }
    return results;
  }

  function applyOne(op) {
    switch (op.op) {
      case 'scene.new':
        M.ccall('bliss_scene_new', null, ['string'], [op.name || 'Untitled']);
        refs.clear();
        return { ok: true, scene: op.name || 'Untitled' };

      case 'scene.set':
        if (op.name !== undefined)
          M.ccall('bliss_set_scene_name', null, ['string'], [String(op.name)]);
        if (op.speed !== undefined) M._bliss_set_speed_milli(toMilli(op.speed));
        return { ok: true };

      case 'scene.finish':
        M._bliss_scene_finish();
        return { ok: true, objects: M._bliss_object_count() };

      case 'object.create': {
        const parent = op.parent === undefined ? -1 : resolve(op.parent);
        // ui: true makes it in the presentation band (a HUD object, kept out of the sim)
        const id = op.ui ? M._bliss_object_new_ui(parent) : M._bliss_object_new(parent);
        if (id < 0) throw new Error('object pool exhausted');
        if (op.name !== undefined) setName(id, op.name);
        applyTransform(id, op);
        for (const [type, fields] of Object.entries(op.components || {})) {
          const c = compOrThrow(type);
          M._bliss_attach(c.id, id);
          setFields(id, c, fields);
        }
        return { id: bind(op, id) };
      }

      case 'object.set':
        applyTransform(needObject(resolve(op.id)), op);
        return { ok: true };

      case 'object.destroy':
        M._bliss_object_destroy(needObject(resolve(op.id)));
        return { ok: true };

      case 'object.reparent': {
        const id = needObject(resolve(op.id));
        const parent = op.parent === undefined ? -1 : resolve(op.parent);
        // sibling position is scene data: place exactly when asked
        const ok = op.index === undefined || op.index === null
          ? M._bliss_object_reparent(id, parent)
          : M._bliss_object_reparent_at(id, parent, op.index | 0);
        if (!ok) throw new Error('reparent refused (cycle?)');
        return { ok: true };
      }

      case 'object.instantiate': {
        const src = needObject(resolve(op.src));
        const parent = op.parent === undefined ? M._bliss_object_parent(src) : resolve(op.parent);
        const id = M._bliss_instantiate(src, parent);
        if (id < 0) throw new Error('instantiate failed');
        if (op.name !== undefined) setName(id, op.name);
        applyTransform(id, op);
        return { id: bind(op, id) };
      }

      case 'component.attach': {
        const id = needObject(resolve(op.id));
        const c = compOrThrow(op.type);
        const inst = M._bliss_attach(c.id, id);
        if (inst < 0 && M._bliss_comp_has(c.id, id) !== 1)
          throw new Error(`attach ${op.type} refused (unique per scene, or at capacity)`);
        setFields(id, c, op.fields);
        return { ok: true };
      }

      case 'component.detach':
        M._bliss_detach(compOrThrow(op.type).id, needObject(resolve(op.id)));
        return { ok: true };

      case 'component.set': {
        const id = needObject(resolve(op.id));
        const c = compOrThrow(op.type);
        if (M._bliss_comp_has(c.id, id) !== 1)
          throw new Error(`object ${id} has no ${op.type} component`);
        setFields(id, c, op.fields);
        return { ok: true };
      }

      case 'ui.add': {
        const t = UI_TYPES[String(op.type).toLowerCase()];
        if (t === undefined) throw new Error(`ui type must be one of ` +
          Object.keys(UI_TYPES).join('/'));
        const parent = op.parent === undefined ? -1 : resolve(op.parent);
        const id = M._bliss_ui_add(parent, t);
        if (id < 0) throw new Error('ui.add refused (canvases are roots; widgets need a UI parent)');
        uiApply(id, op);
        return { id: bind(op, id) };
      }

      case 'ui.set':
        uiApply(needObject(resolve(op.id)), op);
        return { ok: true };

      case 'ui.remove':
        M._bliss_ui_remove(needObject(resolve(op.id)));
        return { ok: true };

      case 'query.schema':
        return getSchema();

      case 'query.tree':
        return tree();

      case 'query.object':
        syncUi();
        return describe(needObject(resolve(op.id)));

      case 'query.find':
        return { ids: findByName(op.name) };

      case 'debug.profiler': {
        const on = op.on === undefined ? true : !!op.on;
        M._bliss_set_profiling(on ? 1 : 0);
        if (on) M._bliss_capture_clear();
        if (opts.onProfiler) opts.onProfiler(on);
        return { ok: true, enabled: !!M._bliss_profiling() };
      }

      case 'debug.capture': {
        if (!M._bliss_profiling())
          throw new Error('profiler is off — apply {"op":"debug.profiler",'
                        + '"on":true} first, then let frames run');
        // `run` advances the engine synchronously before reading. A headless
        // session has no frame loop of its own, so without it there is
        // nothing in the ring; a live editor is already running and must
        // NOT be stepped from under the human, so callers there omit it.
        const run = Math.max(0, Math.min(2000, op.run | 0));
        const dt = op.dt === undefined ? 1000 / 60 : +op.dt;
        for (let i = 0; i < run; ++i) M._bliss_frame(dt);
        const frames = op.frames === undefined ? 240 : Math.max(1, op.frames | 0);
        // The editor supplies its JS-phase and GPU-pass halves through this
        // hook; headless has neither and returns the engine half alone.
        const doc = opts.capture ? opts.capture(frames) : readCapture(M, frames);
        // `realtime` decides how to read summary.fps_mean. Frames driven by a
        // display loop give DISPLAY fps; frames pushed through a tight loop
        // give uncapped throughput, the bliss_benchmark number. Same field,
        // two meanings, so the capture says which one it is.
        if (doc) doc.realtime = run === 0;
        return doc;
      }

      default:
        throw new Error(`unknown op "${op.op}"`);
    }
  }

  // UI fields are the flat float surface (engine/ui schema names).
  let uiFieldIndex = null;
  const uiApply = (id, op) => {
    if (op.fields) {
      if (!uiFieldIndex) {
        uiFieldIndex = {};
        JSON.parse(str(M._bliss_ui_schema_json())).fields
          .forEach(f => { uiFieldIndex[f.name] = f.id; });
      }
      for (const [k, v] of Object.entries(op.fields)) {
        // the font FAMILY is a string, not part of the flat float surface (as op.font)
        if (k === 'font' && typeof v === 'string') {
          M.ccall('bliss_ui_set_font', null, ['string', 'number'], [v, id]);
          continue;
        }
        const f = uiFieldIndex[k];
        if (f === undefined) throw new Error(`unknown ui field "${k}"`);
        M._bliss_ui_set(id, f, +v);
      }
    }
    // a UiText's font family ("" = the UI font): project fonts (docs/project-json.md ▸ Fonts)
    if (op.font !== undefined)
      M.ccall('bliss_ui_set_font', null, ['string', 'number'], [String(op.font), id]);
    if (op.text !== undefined)
      M.ccall('bliss_ui_set_text', null, ['string', 'number'], [String(op.text), id]);
    if (op.event !== undefined)
      M.ccall('bliss_ui_set_event', null, ['string', 'number'], [String(op.event), id]);
    // The UiImage texture, by name. Same shape as text and event: a string
    // that is not part of the flat float surface, so it needs its own key.
    if (op.image !== undefined)
      M.ccall('bliss_ui_set_image', null, ['string', 'number'], [String(op.image), id]);
  };

  const uiGet = (id, fieldName) => {
    if (!uiFieldIndex) {
      uiFieldIndex = {};
      JSON.parse(str(M._bliss_ui_schema_json())).fields
        .forEach(f => { uiFieldIndex[f.name] = f.id; });
    }
    const f = uiFieldIndex[fieldName];
    return f === undefined ? 0 : M._bliss_ui_get(id, f);
  };

  return { apply, applyUndoable, applyUndoableScoped, tree, schema: getSchema, find: findByName,
           refs, describe, snapshotOps };
}

return { createSession, UI_TYPES, readCaptureRing, buildCapture, readCapture };
}));
