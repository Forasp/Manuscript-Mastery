# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""First-person check with the held items: renders clips through the game lens (50 deg vertical, 16:9, eye at the rig
origin looking -Y) with book boxes (SM_Vol_* proportions) on SOCKET_Stack / SOCKET_Stack_L as the contract places them
(docs/hands-spec.md: zero rotation, book k at glTF (t_below + t/2, -h/2, 0)), or a letter on SOCKET_Letter, plus
small markers on every socket. blender -b <hands.blend> --python tk_fp_sockets.py -- <repo> <out_prefix> <rig> <mesh>
<clip:frame:books[:s|l|f|letter],...>"""
import bpy, sys, math, bmesh
from mathutils import Vector, Euler, Matrix
a = sys.argv[sys.argv.index('--') + 1:]
out, rig, mesh = a[1], bpy.data.objects[a[2]], bpy.data.objects[a[3]]
shots = [s.split(':') for s in a[4].split(',')]
sc = bpy.context.scene
for o in sc.objects: o.hide_render = o is not mesh
sc.render.engine = 'BLENDER_WORKBENCH'; sh = sc.display.shading; sh.light = 'STUDIO'; sh.color_type = 'TEXTURE'
sh.show_specular_highlight = False
sc.render.resolution_x, sc.render.resolution_y = 1280, 720
sc.world = sc.world or bpy.data.worlds.new('w'); sc.world.color = (0.35, 0.32, 0.28)
cd = bpy.data.cameras.new('c'); cd.sensor_fit = 'VERTICAL'; cd.angle_y = math.radians(50); cd.clip_start = 0.02
cam = bpy.data.objects.new('c', cd); sc.collection.objects.link(cam); sc.camera = cam
cam.matrix_world = rig.matrix_world @ Vector((0, -1, 0)).to_track_quat('-Z', 'Y').to_matrix().to_4x4()
mat = bpy.data.materials.new('book'); mat.diffuse_color = (0.55, 0.12, 0.08, 1)
mk = bpy.data.materials.new('mark'); mk.diffuse_color = (0.1, 0.9, 0.2, 1)
# SM_Vol_* shapes in their own frame (origin at the base centre, thickness X, spine -Y, height Z): (t, w, h) by kind
KIND = {'s': (0.028, 0.154, 0.23), 'l': (0.028, 0.24, 0.30), 'f': (0.028, 0.29, 0.42), 'letter': (0.10, 0.15, 0.002)}
def box(name, lo, hi):
    bm = bmesh.new(); bmesh.ops.create_cube(bm, size=1.0)
    for v in bm.verts: v.co = Vector([(l + h) / 2 + c * (h - l) for c, l, h in zip(v.co, lo, hi)])
    me = bpy.data.meshes.new(name); bm.to_mesh(me); bm.free()
    o = bpy.data.objects.new(name, me); sc.collection.objects.link(o); o.active_material = mat; return o
books = {k: [box(f'{k}{i}', (-t / 2, -w / 2, 0), (t / 2, w / 2, h)) for i in range(4)] for k, (t, w, h) in KIND.items() if k != 'letter'}
pmat = bpy.data.materials.new('paper'); pmat.diffuse_color = (0.85, 0.80, 0.68, 1)
letter = box('letter', (-0.05, -0.075, 0), (0.05, 0.075, 0.002)); letter.active_material = pmat
marks = []
for s in [o for o in bpy.data.objects if o.name.startswith('SOCKET_')]:
    bm = bmesh.new(); bmesh.ops.create_uvsphere(bm, u_segments=8, v_segments=6, radius=0.006)
    me = bpy.data.meshes.new('m'); bm.to_mesh(me); bm.free()
    m = bpy.data.objects.new('mk_' + s.name, me); sc.collection.objects.link(m); m.active_material = mk; marks.append((m, s))
rig.animation_data_create()
for t in rig.animation_data.nla_tracks: t.mute = True
for shot in shots:
    clip, f, n = shot[:3]; kind = shot[3] if len(shot) > 3 else ('l' if 'hold_l' in clip else 's')
    rig.animation_data.action = bpy.data.actions[clip]
    if getattr(rig.animation_data.action, 'slots', None): rig.animation_data.action_slot = rig.animation_data.action.slots[0]
    sc.frame_set(int(f)); bpy.context.view_layer.update()
    for bs in books.values():
        for b in bs: b.hide_render = True
    letter.hide_render = True
    if kind == 'grip':                          # the book being shelved: zero offset on SOCKET_Grip_R
        b = books['s'][0]; b.hide_render = False
        b.matrix_world = bpy.data.objects['SOCKET_Grip_R'].matrix_world.copy()
        for k, b in enumerate(books['s'][1:]):   # and the rest of the stack still on SOCKET_Stack
            b.hide_render = k + 1 >= int(n)
            b.matrix_world = bpy.data.objects['SOCKET_Stack'].matrix_world @ Matrix.Translation(Vector((0.028 * k + 0.014, 0, -0.115)))
    elif kind == 'letter':
        letter.hide_render = False; letter.matrix_world = bpy.data.objects['SOCKET_Letter'].matrix_world.copy()
    else:
        # the contract (docs/hands-spec.md): zero rotation; book k at glTF (t_below + t/2, -h/2, 0) in the socket
        # frame = Blender local (t_below + t/2, 0, -h/2)
        S = bpy.data.objects['SOCKET_Stack_L' if kind in ('l', 'f') else 'SOCKET_Stack'].matrix_world.copy()
        t, w, h = KIND[kind]
        for k, b in enumerate(books[kind]):
            b.hide_render = k >= int(n)
            b.matrix_world = S @ Matrix.Translation(Vector((t * k + t / 2, 0, -h / 2)))
    for m, s in marks: m.location = s.matrix_world.translation
    sc.render.filepath = f'{out}_{clip}_{f}_{n}{kind}.png'
    bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
