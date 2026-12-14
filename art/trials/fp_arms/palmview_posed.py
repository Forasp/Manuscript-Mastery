# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Palm-on renders of the SKINNED right hand in the rig's stored photo pose (fp_rig.py 'photo_pose', posed like the director's
reference photo), for compare.py: a silhouette, a clay render and the joint positions (JSON).
blender -b <fp_arms_vN.blend> --python palmview_posed.py -- <out_prefix>"""
import bpy, sys, json, math
from mathutils import Vector, Matrix
from bpy_extras.object_utils import world_to_camera_view
out = sys.argv[sys.argv.index('--') + 1]
sc = bpy.context.scene; rig = bpy.data.objects['SK_KeeperHands']; ob = bpy.data.objects['FP_Arms_Mesh']
for o in sc.objects:
    if o.type == 'MESH': o.hide_render = o is not ob
if rig.animation_data: rig.animation_data.action = None
PM = json.loads(rig['photo_pose'])
for b in rig.pose.bones:                                   # parents first: BONES order is parents-first, pose bones too
    pass
order = [b.name for b in rig.data.bones]
def depth(n):
    k = 0; b = rig.data.bones[n]
    while b.parent: b = b.parent; k += 1
    return k
for n in sorted(PM, key=depth):
    rig.pose.bones[n].matrix = Matrix(PM[n]); bpy.context.view_layer.update()
mat = mat_used = None
P = lambda n: rig.matrix_world @ rig.pose.bones[n].head
W = P('hand_R'); Y = (P('middle_01_R') - W).normalized()
nrm = (rig.matrix_world.to_3x3() @ rig.pose.bones['hand_R'].matrix.to_3x3().col[2]).normalized()   # the back of the hand
c = W + Y * 0.09
cd = bpy.data.cameras.new('c'); cd.type = 'ORTHO'; cd.ortho_scale = 0.26
cam = bpy.data.objects.new('c', cd); sc.collection.objects.link(cam); sc.camera = cam
cam.location = c - nrm * 1.0                               # from the palm side
q = nrm.to_track_quat('-Z', 'Y'); cam.rotation_euler = q.to_euler(); bpy.context.view_layer.update()
cm = cam.matrix_world.to_3x3(); ang = math.atan2(cm.col[0].dot(Y), cm.col[1].dot(Y)); cam.rotation_euler.rotate_axis('Z', -ang)
sc.render.resolution_x = sc.render.resolution_y = 800
sc.render.engine = 'BLENDER_WORKBENCH'; sh = sc.display.shading; sc.world = sc.world or bpy.data.worlds.new('w')
bpy.context.view_layer.update()
pts = {'wrist': W}
for f in ('thumb', 'index', 'middle', 'ring', 'pinky'):
    for j in (1, 2, 3): pts[f'{f}{j}'] = P(f'{f}_0{j}_R')
    pb = rig.pose.bones[f'{f}_03_R']; pts[f'{f}_tip'] = rig.matrix_world @ pb.tail
Pp = {k: [round(v * 800, 1) for v in world_to_camera_view(sc, cam, p)[:2]] for k, p in pts.items()}
for k in Pp: Pp[k][1] = 800 - Pp[k][1]
print('JSON:' + json.dumps({'px_per_m': 800 / 0.26, 'pts': Pp}))
for m in ob.data.materials: pass
sh.light = 'FLAT'; sh.color_type = 'SINGLE'; sh.single_color = (1, 1, 1); sc.world.color = (0, 0, 0); sc.view_settings.view_transform = 'Standard'
sc.render.filepath = out + '_sil.png'; bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
sh.light = 'STUDIO'; sh.single_color = (0.85, 0.72, 0.62); sc.world.color = (0.93, 0.93, 0.93); sh.show_cavity = True
sc.render.filepath = out + '_clay.png'; bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
