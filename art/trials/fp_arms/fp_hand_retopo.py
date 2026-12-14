# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Retopologise the hand sculpt (fp_hand_sdf.py) for the game: a voxel copy of the sculpt (a clean manifold), lightly
smoothed, then QuadriFlow to clean quads (default 8,000 faces, ~15k tris); the sculpt is kept beside it for the normal
bake. QuadriFlow refuses some voxel copies ("manifold, consistent normals"), so it tries a few voxel sizes and
smoothings in turn. blender -b --python fp_hand_retopo.py -- <sculpt.blend> <out.blend> [quads]"""
import bpy, sys, json
a = sys.argv[sys.argv.index('--') + 1:]
SRC, OUT = a[0], a[1]
QUADS = int(a[2]) if len(a) > 2 else 8000
bpy.ops.wm.open_mainfile(filepath=SRC)
hi = bpy.data.objects['FP_Hand_R_hi']
out = {'hi_tris': sum(len(p.vertices) - 2 for p in hi.data.polygons), 'tries': []}
lo = None
for vox, sm, seed in ((0.0011, 4, 3), (0.0012, 6, 5), (0.0010, 8, 7), (0.0013, 8, 11), (0.0012, 12, 13)):
    o = hi.copy(); o.data = hi.data.copy(); bpy.context.scene.collection.objects.link(o)
    for x in bpy.context.scene.objects: x.select_set(False)
    bpy.context.view_layer.objects.active = o; o.select_set(True)
    o.data.remesh_voxel_size = vox; bpy.ops.object.voxel_remesh()
    bpy.ops.object.mode_set(mode='EDIT'); bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.mesh.normals_make_consistent(inside=False); bpy.ops.object.mode_set(mode='OBJECT')
    m = o.modifiers.new('s', 'SMOOTH'); m.factor = 0.5; m.iterations = sm
    bpy.ops.object.modifier_apply(modifier='s')
    r = bpy.ops.object.quadriflow_remesh(target_faces=QUADS, use_mesh_symmetry=False, seed=seed, use_preserve_sharp=False, use_preserve_boundary=False)
    out['tries'].append([vox, sm, list(r)])
    if 'FINISHED' in r and len(o.data.polygons) < 2 * QUADS:
        lo = o; break
    bpy.data.objects.remove(o)
if lo is None:
    raise SystemExit('QuadriFlow refused every try: ' + json.dumps(out))
lo.name = lo.data.name = 'FP_Hand_R'
for p in lo.data.polygons: p.use_smooth = True
out['lo_tris'] = sum(len(p.vertices) - 2 for p in lo.data.polygons)
bpy.ops.wm.save_as_mainfile(filepath=OUT)
print('JSON:' + json.dumps(out))
