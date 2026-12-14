# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Review renders of first-person arms, lit as the library (EEVEE: a warm candle key #FFB347 from the upper right, a
cool low window fill #6F7FA8, umber ambient), through the game's lens (50 deg vertical, 16:9, the eye at the rig's
origin looking -Y), with book boxes (SM_Vol proportions, leather) on the stack sockets as the game attaches them.
Also a turntable of the right forearm and hand in a clip pose.

blender -b <blend> --python fp_review.py -- <out_prefix> <rig> <mesh> <clip:frame:books,...> [turntable clip:frame]
"""
import bpy, bmesh, sys, math
from mathutils import Vector, Matrix
a = sys.argv[sys.argv.index('--') + 1:]
out, rig, mesh = a[0], bpy.data.objects[a[1]], bpy.data.objects[a[2]]
shots = [s.split(':') for s in a[3].split(',')] if a[3] else []
turn = a[4] if len(a) > 4 else None
sc = bpy.context.scene
for o in sc.objects:
    if o.type == 'MESH' and o is not mesh: o.hide_render = True
sc.render.engine = 'BLENDER_EEVEE'
sc.render.resolution_x, sc.render.resolution_y = 1280, 720
sc.view_settings.view_transform = 'Standard'
w = sc.world or bpy.data.worlds.new('w'); sc.world = w; w.use_nodes = True
bg = w.node_tree.nodes.get('Background'); bg.inputs['Color'].default_value = (0.045, 0.035, 0.028, 1); bg.inputs['Strength'].default_value = 1.0
def light(name, kind, col, energy, loc, target=(0, -0.4, -0.2), size=0.5):
    ld = bpy.data.lights.new(name, kind); ld.color = col; ld.energy = energy
    if kind == 'AREA': ld.size = size
    o = bpy.data.objects.new(name, ld); sc.collection.objects.link(o); o.location = loc
    o.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat('-Z', 'Y').to_euler()
light('key', 'AREA', (1.0, 0.70, 0.28), 38, (-0.9, -0.2, 0.7), size=0.6)
light('fill', 'AREA', (0.44, 0.50, 0.66), 18, (0.9, -0.6, 0.1), size=1.2)
light('rim', 'AREA', (1.0, 0.82, 0.55), 12, (0.0, -1.4, 0.6), size=0.8)
cd = bpy.data.cameras.new('c'); cd.sensor_fit = 'VERTICAL'; cd.angle_y = math.radians(50); cd.clip_start = 0.02
cam = bpy.data.objects.new('c', cd); sc.collection.objects.link(cam); sc.camera = cam
cam.matrix_world = rig.matrix_world @ Vector((0, -1, 0)).to_track_quat('-Z', 'Y').to_matrix().to_4x4()
leather = bpy.data.materials.new('leather'); leather.use_nodes = True
pb = leather.node_tree.nodes.get('Principled BSDF'); pb.inputs['Base Color'].default_value = (0.11, 0.025, 0.018, 1); pb.inputs['Roughness'].default_value = 0.6
paper = bpy.data.materials.new('paper'); paper.use_nodes = True
paper.node_tree.nodes.get('Principled BSDF').inputs['Base Color'].default_value = (0.70, 0.62, 0.45, 1)
def box(lo, hi, m):
    bm = bmesh.new(); bmesh.ops.create_cube(bm, size=1.0)
    for v in bm.verts: v.co = Vector([(l + h) / 2 + c * (h - l) for c, l, h in zip(v.co, lo, hi)])
    me = bpy.data.meshes.new('b'); bm.to_mesh(me); bm.free()
    o = bpy.data.objects.new('b', me); sc.collection.objects.link(o); o.active_material = m; return o
books = [box((-0.014, -0.077, 0), (0.014, 0.077, 0.23), leather) for _ in range(4)]
letter = box((-0.05, -0.075, 0), (0.05, 0.075, 0.002), paper)
rig.animation_data_create()
for t in rig.animation_data.nla_tracks: t.mute = True
def pose(clip, f):
    rig.animation_data.action = bpy.data.actions[clip]
    if getattr(rig.animation_data.action, 'slots', None): rig.animation_data.action_slot = rig.animation_data.action.slots[0]
    sc.frame_set(int(f)); bpy.context.view_layer.update()
def sock(name):
    s = bpy.data.objects[name]
    return rig.matrix_world @ rig.pose.bones[s.parent_bone].matrix @ rig.data.bones[s.parent_bone].matrix_local.inverted() @ s.matrix_basis if s.parent_type == 'BONE' and False else s.matrix_world.copy()
for clip, f, n, *kind in shots:
    pose(clip, f)
    for b in books: b.hide_render = True
    letter.hide_render = True
    k = kind[0] if kind else 's'
    if k == 'letter':
        letter.hide_render = False; letter.matrix_world = sock('SOCKET_Letter')
    else:
        S = sock('SOCKET_Stack_L' if k == 'l' else 'SOCKET_Stack')
        for i, b in enumerate(books):
            b.hide_render = i >= int(n)
            b.matrix_world = S @ Matrix.Translation(Vector((0.028 * i + 0.014, 0, -0.115)))
    sc.render.filepath = f'{out}_{clip}_{f}.png'; bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
if turn:
    for b in books + [letter]: b.hide_render = True
    clip, f = turn.split(':'); pose(clip, f)
    hb = rig.pose.bones['hand_R']
    c = rig.matrix_world @ (hb.head + (hb.tail - hb.head) * 0.3)
    cd.lens_unit = 'FOV'; cd.sensor_fit = 'VERTICAL'; cd.angle_y = math.radians(30)
    for i in range(8):
        t = 2 * math.pi * i / 8
        cam.location = c + Vector((math.sin(t), -math.cos(t), 0.45)).normalized() * 0.42
        cam.rotation_euler = (c - cam.location).to_track_quat('-Z', 'Z').to_euler()
        sc.render.resolution_x, sc.render.resolution_y = 640, 640
        sc.render.filepath = f'{out}_turn_{i:02d}.png'; bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
