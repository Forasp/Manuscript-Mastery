# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Every frame of the named clips through the game's lens (clipsheet.py's set-up), for animated comparisons.
blender -b <arms.blend> --python clipgif.py -- <out_dir> clip1,clip2,..."""

import bpy, bmesh, sys, os, math
from mathutils import Vector, Matrix
_a = sys.argv[sys.argv.index('--') + 1:]; out, names = _a[0], _a[1].split(','); os.makedirs(out, exist_ok=True)
sc = bpy.context.scene; rig = bpy.data.objects['SK_KeeperHands']; mesh = bpy.data.objects['FP_Arms_Mesh']
for o in sc.objects:
    if o.type == 'MESH' and o is not mesh: o.hide_render = True
sc.render.engine = 'BLENDER_EEVEE'; sc.render.resolution_x, sc.render.resolution_y = 480, 270
sc.view_settings.view_transform = 'Standard'
w = sc.world or bpy.data.worlds.new('w'); sc.world = w; w.use_nodes = True
bg = w.node_tree.nodes.get('Background'); bg.inputs['Color'].default_value = (0.045, 0.035, 0.028, 1)
def light(name, col, energy, loc, size):
    ld = bpy.data.lights.new(name, 'AREA'); ld.color = col; ld.energy = energy; ld.size = size
    o = bpy.data.objects.new(name, ld); sc.collection.objects.link(o); o.location = loc
    o.rotation_euler = (Vector((0, -0.4, -0.2)) - Vector(loc)).to_track_quat('-Z', 'Y').to_euler()
light('key', (1.0, 0.70, 0.28), 38, (-0.9, -0.2, 0.7), 0.6); light('fill', (0.44, 0.50, 0.66), 18, (0.9, -0.6, 0.1), 1.2)
light('rim', (1.0, 0.82, 0.55), 12, (0.0, -1.4, 0.6), 0.8)
cd = bpy.data.cameras.new('c'); cd.sensor_fit = 'VERTICAL'; cd.angle_y = math.radians(50); cd.clip_start = 0.02
cam = bpy.data.objects.new('c', cd); sc.collection.objects.link(cam); sc.camera = cam
cam.matrix_world = rig.matrix_world @ Vector((0, -1, 0)).to_track_quat('-Z', 'Y').to_matrix().to_4x4()
leather = bpy.data.materials.new('leather'); leather.use_nodes = True
leather.node_tree.nodes.get('Principled BSDF').inputs['Base Color'].default_value = (0.11, 0.025, 0.018, 1)
def box(lo, hi):
    bm = bmesh.new(); bmesh.ops.create_cube(bm, size=1.0)
    for v in bm.verts: v.co = Vector([(l + h) / 2 + c * (h - l) for c, l, h in zip(v.co, lo, hi)])
    me = bpy.data.meshes.new('b'); bm.to_mesh(me); bm.free()
    o = bpy.data.objects.new('b', me); sc.collection.objects.link(o); o.active_material = leather; return o
books = {sz: [box((-t / 2, -w / 2, 0), (t / 2, w / 2, a)) for _ in range(4)] for sz, (t, w, a) in {'s': (0.028, 0.15, 0.23), 'l': (0.028, 0.26, 0.36)}.items()}   # fp_rig GAME_BOOK
grip = box((-0.014, -0.075, 0), (0.014, 0.075, 0.23))          # a small book standing on SOCKET_Grip_R (SM_Vol_*)
GRIP = {'reach_shelve': (4, 18, 'dec'), 'throw': (4, 12, 'dec'), 'bag_in': (4, 16, 'dec'),
        'pickup_shelf': (14, 30, 1), 'bag_out': (12, 26, 1)}   # clip: (from, to, stack after: 'dec' = one less from the grab)
rig.animation_data_create()
for t in rig.animation_data.nla_tracks: t.mute = True
for act in [bpy.data.actions[n] for n in names if n in bpy.data.actions]:
    rig.animation_data.action = act
    if getattr(act, 'slots', None): rig.animation_data.action_slot = act.slots[0]
    f0, f1 = int(act.frame_range[0]), int(act.frame_range[1])
    n = int(act.name[-1]) if act.name[:-1] in ('hold_s', 'hold_l') else (2 if act.name.startswith(('walk_s', 'walk_l', 'sprint_s', 'sprint_l')) else (1 if act.name in ('reach_shelve', 'recoil_hot', 'throw', 'bag_in') or act.name.startswith('recoil') else 0))
    big = act.name.endswith('_l') or act.name.startswith('hold_l')
    sock = bpy.data.objects['SOCKET_Stack_L' if big else 'SOCKET_Stack']
    sz = 'l' if big else 's'; t_, a_ = (0.028, 0.36) if big else (0.028, 0.23)
    for f in range(f0, f1 + 1):
        sc.frame_set(f); bpy.context.view_layer.update()
        # the book in the right hand rides SOCKET_Grip_R between these frames; the stack holds one less meanwhile
        g0, g1, after = GRIP.get(act.name, (0, -1, n))
        n_now = (n - 1 if g0 <= f else n) if after == 'dec' else (after if f >= g1 else 0) if after != n else n
        for z_, bl in books.items():
            for k, b in enumerate(bl):
                b.hide_render = k >= n_now or z_ != sz
                b.matrix_world = sock.matrix_world @ Matrix.Translation(Vector((t_ * k + t_ / 2, 0, -a_ / 2)))
        grip.hide_render = not (g0 <= f <= g1)
        grip.matrix_world = bpy.data.objects['SOCKET_Grip_R'].matrix_world
        sc.render.filepath = os.path.join(out, f'{act.name}_{f:03d}.png'); bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
