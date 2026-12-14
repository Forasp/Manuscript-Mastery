# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Close-ups of the right (or left) arm at given clip frames, from the eye, from above and from the thumb side, so wrist,
forearm and thumb faults read. blender -b <arms blend> --python diag.py -- <out_dir> clip:frame[:side],...
writes <out_dir>/<clip>_<frame>_<side>_<view>.png
(round 4) env BOOKS=n draws the held stack's n books on SOCKET_Stack (fp_rig GAME_BOOK small), GRIP=1 the book on
SOCKET_Grip_R, so contact reads."""
import bpy, sys, os, math
from mathutils import Vector
a = sys.argv[sys.argv.index('--') + 1:]; out, specs = a[0], a[1].split(','); os.makedirs(out, exist_ok=True)
sc = bpy.context.scene; rig = bpy.data.objects['SK_KeeperHands']; mesh = bpy.data.objects['FP_Arms_Mesh']
for o in sc.objects:
    if o.type == 'MESH' and o is not mesh: o.hide_render = True
sc.render.engine = 'BLENDER_EEVEE'; sc.render.resolution_x = sc.render.resolution_y = 360
sc.view_settings.view_transform = 'Standard'
w = sc.world or bpy.data.worlds.new('w'); sc.world = w; w.use_nodes = True
bg = w.node_tree.nodes.get('Background'); bg.inputs['Color'].default_value = (0.25, 0.25, 0.27, 1); bg.inputs['Strength'].default_value = 1.0
ld = bpy.data.lights.new('sun', 'SUN'); ld.energy = 3.5; so = bpy.data.objects.new('sun', ld); sc.collection.objects.link(so)
so.rotation_euler = (0.6, 0.3, 0.8)
cd = bpy.data.cameras.new('c'); cd.lens = 50; cd.clip_start = 0.01
cam = bpy.data.objects.new('c', cd); sc.collection.objects.link(cam); sc.camera = cam
import bmesh
from mathutils import Matrix
NB = int(os.environ.get('BOOKS', '0')); GRIP = os.environ.get('GRIP') == '1'
leather = bpy.data.materials.new('leather'); leather.use_nodes = True
leather.node_tree.nodes.get('Principled BSDF').inputs['Base Color'].default_value = (0.35, 0.08, 0.05, 1)
def box(lo, hi):
    bm = bmesh.new(); bmesh.ops.create_cube(bm, size=1.0)
    for v in bm.verts: v.co = Vector([(l + h) / 2 + c * (h - l) for c, l, h in zip(v.co, lo, hi)])
    me = bpy.data.meshes.new('b'); bm.to_mesh(me); bm.free()
    o = bpy.data.objects.new('b', me); sc.collection.objects.link(o); o.active_material = leather; return o
T_, W_, A_ = 0.028, 0.15, 0.23
stack = [box((T_ * k, -W_ / 2, -A_ / 2), (T_ * k + T_, W_ / 2, A_ / 2)) for k in range(NB)]
grip = box((-T_ / 2, -W_ / 2, 0), (T_ / 2, W_ / 2, A_)) if GRIP else None
rig.animation_data_create()
for t in rig.animation_data.nla_tracks: t.mute = True
for spec in specs:
    p = spec.split(':'); name, f = p[0], int(p[1]); side = p[2] if len(p) > 2 else 'R'
    act = bpy.data.actions[name]; rig.animation_data.action = act
    if getattr(act, 'slots', None): rig.animation_data.action_slot = act.slots[0]
    sc.frame_set(f); bpy.context.view_layer.update()
    for o in stack: o.matrix_world = bpy.data.objects['SOCKET_Stack'].matrix_world
    if grip: grip.matrix_world = bpy.data.objects['SOCKET_Grip_R'].matrix_world
    mw = rig.matrix_world
    hb = rig.pose.bones[f'hand_{side}']; fb = rig.pose.bones[f'forearm_{side}']
    tgt = mw @ ((hb.head + fb.head) * 0.5 * 0.35 + hb.head * 0.65)
    views = {'eye': Vector((0, 1, 0.05)), 'top': Vector((0.05, 0.1, 1)), 'side': Vector((-1 if side == 'R' else 1, 0.2, 0.2)),
             'under': Vector((0, -0.3, -1))}
    for vn, dv in views.items():
        loc = tgt + dv.normalized() * 0.55
        cam.location = loc; cam.rotation_euler = (tgt - loc).to_track_quat('-Z', 'Y').to_euler()
        sc.render.filepath = os.path.join(out, f'{name}_{f:03d}_{side}_{vn}.png'); bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
