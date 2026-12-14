// THE EDITOR'S UNDO REFRESHES ITS TREE ONLY WHEN THE TREE CHANGED (node, no browser).
//
//   node tests/undo_refresh_scope.js [bliss.js]
//
// 2026-12-11, the editor-rooms test on Manuscript Mastery's slice: every Ctrl+Z rebuilt the hierarchy (readStructure +
// buildTree over 128,309 objects, seconds a press) even to undo one move. tools/scene_ops.js applyUndoableScoped applies a
// batch as applyUndoable does and says whether it was STRUCTURAL; shell/editor.html's historyStep rebuilds the tree only
// then, the inspector alone otherwise. Checks, each batch applied and then its inverse (the undo itself):
//   not structural: a move (object.set pos/rot/scale), a component field, an object.set that carries the name and the
//                   active flag unchanged (every object.set inverse does: readTransform);
//   structural:     a rename, turning an object off, create, destroy, re-parent, attach -- and each one's undo.
'use strict';
const BlissOps = require('../tools/scene_ops.js');
const { bootEngine } = require('../tools/scene_compiler.js');

const engine = process.argv[2] && !process.argv[2].startsWith('--') ? process.argv[2] : null;
let failed = 0;
const fail = m => { console.error('FAIL: ' + m); failed++; };
const ok = m => console.log('  ok - ' + m);

bootEngine(engine, true).then(M => {
  if (!M._bliss_init()) { fail('engine init failed'); process.exit(1); }
  M.ccall('bliss_scene_new', null, ['string'], ['undo']);
  const s = BlissOps.createSession(M, {});
  const made = s.applyUndoable([{ op: 'object.create', name: 'Box' }, { op: 'object.create', name: 'Lid' }, { op: 'object.create', name: 'Lamp' }]);
  M._bliss_scene_finish();
  const [box, lid, lamp] = made.results.map(x => x.id);
  if (!(box >= 0 && lid >= 0 && lamp >= 0)) { fail('could not make the three objects: ' + JSON.stringify(made.results)); process.exit(1); }
  const schema = s.schema();
  // (a numeric field is kind 0 in the components' schema: MeshRenderer's tint_r, for one)
  const isNum = f => f && f.kind === 0;
  const comp = schema.MeshRenderer ? 'MeshRenderer' : Object.keys(schema).find(n => (schema[n].fields || []).some(isNum));

  // each case: the batch, whether it is structural, and whether its undo is
  const step = (label, ops, want) => {
    let r;
    try { r = s.applyUndoableScoped(ops); } catch (e) { fail(`${label}: ${e.message}`); return; }
    if (r.structural !== want) fail(`${label}: structural ${r.structural}, want ${want}`);
    let u;
    try { u = s.applyUndoableScoped(r.inverse); } catch (e) { fail(`${label} (its undo): ${e.message}`); return; }
    if (u.structural !== want) fail(`${label} (its undo): structural ${u.structural}, want ${want}`);
    else if (r.structural === want) ok(`${label}: ${want ? 'structural, the tree rebuilt' : 'the inspector only'} (and its undo)`);
  };
  step('a move', [{ op: 'object.set', id: box, pos: [1, 2, 3], rot: [0, 0.7071, 0, 0.7071], scale: 2 }], false);
  step('an object.set carrying the same name and active flag', [{ op: 'object.set', id: lid, name: 'Lid', active: true, pos: [0, 1, 0] }], false);
  step('a rename', [{ op: 'object.set', id: lamp, name: 'Lantern' }], true);
  step('turning an object off', [{ op: 'object.set', id: lamp, active: false }], true);
  step('a re-parent', [{ op: 'object.reparent', id: lid, parent: box }], true);
  step('a create', [{ op: 'object.create', name: 'New' }], true);
  step('a destroy', [{ op: 'object.destroy', id: lamp }], true);
  if (comp) {
    step('an attach', [{ op: 'component.attach', id: box, type: comp }], true);
    s.applyUndoable([{ op: 'component.attach', id: box, type: comp }]);
    const f = (schema[comp].fields || []).find(isNum);
    if (f) step(`a component field (${comp}.${f.name})`, [{ op: 'component.set', id: box, type: comp, fields: { [f.name]: 0.5 } }], false);
    else console.log(`  skip a component field: ${comp} has no numeric field`);
  } else console.log('  skip attach / component field: no component types');
  console.log(failed ? `FAILED: ${failed}` : 'PASS');
  process.exit(failed ? 1 : 0);
}).catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
