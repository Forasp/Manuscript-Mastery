// IN-PAGE FIXTURE SCENES — content a suite builds for itself, through the editor's own op
// protocol, because the engine boots empty and carries no game to borrow content from.
//
//   await gridScene(page, { name, groups, perGroup, mesh, mover })
//
// builds a fresh scene: two player cameras (what File ▸ New Scene makes), then `groups`
// empty parent objects ("Group 1".."Group n") each holding `perGroup` mesh objects
// ("Group 1-01"...). `mesh` names the model ('' = the placeholder cube, which needs no
// project open), or `meshes` gives one per group, round robin. `collider: true` adds a
// Collider to every child; `mover: true` attaches the fixture game's TestMover to every child (an
// engine built with -DBLISS_TEST_FIXTURES=ON). Returns { roots, kids } — the group ids and,
// per group, its children's ids.
'use strict';

async function gridScene(page, opts = {}) {
  return page.evaluate(o => {
    const { name = 'Fixture', groups = 2, perGroup = 4, mesh = '', meshes = null, mover = false,
            collider = false, spacing = 9, groupSpacing = 60 } = o;
    const ops = [{ op: 'scene.new', name }];
    for (let p = 0; p < 2; p++)
      ops.push({ op: 'object.create', name: `Camera P${p + 1}`,
                 pos: [p ? -420 : 420, 300, p ? -420 : 420],
                 components: { Camera: { enabled: 1, player: p } } });
    for (let g = 0; g < groups; g++) {
      const ref = '$g' + g;
      ops.push({ op: 'object.create', name: `Group ${g + 1}`, as: ref,
                 pos: [g * groupSpacing, 0, g * groupSpacing] });
      for (let j = 0; j < perGroup; j++) {
        const components = { MeshRenderer: { mesh: meshes ? meshes[g % meshes.length] : mesh } };
        if (mover) components.TestMover = { speed: 20 };
        if (collider) components.Collider = { radius: 1.5 };
        ops.push({ op: 'object.create', parent: ref,
                   name: `Group ${g + 1}-${String(j + 1).padStart(2, '0')}`,
                   pos: [(j % 4) * spacing - 13, 0, Math.floor(j / 4) * spacing - 13], components });
      }
    }
    ops.push({ op: 'scene.finish' });
    const r = editOps(`Fixture "${name}"`, ops, 'none');
    if (!r) throw new Error('fixture scene failed to build');
    afterSceneRebuild();
    const roots = [], kids = [];
    for (let e = 0; e < Module._bliss_high_index(); e++) {
      if (!Module._bliss_object_alive(e) || Module._bliss_object_parent(e) !== -1) continue;
      if (!/^Group /.test(UTF8ToString(Module._bliss_object_name(e)))) continue;
      roots.push(e);
      const k = [];
      for (let c = Module._bliss_object_first_child(e); c >= 0; c = Module._bliss_object_next_sibling(c)) k.push(c);
      kids.push(k);
    }
    return { roots, kids };
  }, opts);
}

module.exports = { gridScene };
