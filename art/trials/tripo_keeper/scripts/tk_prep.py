# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Tripo keeper trial, stage 1: import the raw Tripo glb, face it -Y (Blender), feet at z=0, scale to SK_Keeper's
1.835 m, and save work/tk_high.blend. Prints arm and leg landmark samples for fitting the rigs.
blender -b --python tk_prep.py -- <repo>"""
import bpy, sys, os, json, math
import numpy as np
from mathutils import Matrix, Vector
REPO = sys.argv[sys.argv.index('--') + 1]
T = os.path.join(REPO, 'art', 'trials', 'tripo_keeper', os.environ.get('TK_PASS', ''))
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=os.path.join(T, 'source', 'tripo_keeper_raw.glb'))
ob = [o for o in bpy.context.scene.objects if o.type == 'MESH'][0]
bpy.context.view_layer.objects.active = ob; ob.select_set(True)
if ob.parent:
    mw = ob.matrix_world.copy(); ob.parent = None; ob.matrix_world = mw
for o in [o for o in bpy.context.scene.objects if o is not ob]:
    bpy.data.objects.remove(o)
ob.rotation_mode = 'XYZ'
ob.matrix_world = Matrix.Rotation(math.radians(-90), 4, 'Z') @ ob.matrix_world
bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
me = ob.data
co = np.array([v.co[:] for v in me.vertices])
lo, hi = co.min(0), co.max(0)
s = 1.835 / (hi[2] - lo[2])
# centre on the feet/legs in x and y
legs = co[co[:, 2] < lo[2] + 0.3 * (hi[2] - lo[2])]
off = np.array([legs[:, 0].mean(), legs[:, 1].mean(), lo[2]])
co = (co - off) * s
me.vertices.foreach_set('co', co.ravel())
me.update()
ob.name = me.name = 'TK_High'
bpy.ops.wm.save_as_mainfile(filepath=os.path.join(T, 'work', 'tk_high.blend'))
out = {'tris': sum(len(p.vertices) - 2 for p in me.polygons), 'verts': len(me.vertices), 'lo': co.min(0).round(3).tolist(), 'hi': co.max(0).round(3).tolist()}
# arm centreline: bins along -x (the right arm), vertices above z 0.9
arm = []
for x0 in np.arange(0.10, abs(co[:, 0].min()) + 0.001, 0.02):
    m = (co[:, 0] < -x0) & (co[:, 0] >= -x0 - 0.02) & (co[:, 2] > 0.85)
    if m.sum():
        p = co[m]
        arm.append([round(-x0 - 0.01, 3), round(p[:, 1].mean(), 3), round(p[:, 2].mean(), 3), round(p[:, 2].min(), 3), round(p[:, 2].max(), 3), int(m.sum())])
out['arm_R'] = arm
# torso half-width by height, legs centres by height
rows = []
for z0 in np.arange(0.0, 1.85, 0.05):
    m = (co[:, 2] >= z0) & (co[:, 2] < z0 + 0.05)
    p = co[m]
    if len(p):
        r = p[p[:, 0] < 0]
        rows.append([round(z0, 2), round(p[:, 0].min(), 3), round(p[:, 0].max(), 3), round(p[:, 1].min(), 3), round(p[:, 1].max(), 3),
                     round(float(r[:, 0].mean()) if len(r) else 0, 3)])
out['rows'] = rows
print('JSON:' + json.dumps(out))
