# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Rig visualisation of the right hand: (a) the skeleton inside a see-through hand, (b) each skin vertex coloured by
the bone that moves it most (blended where weights share), from the back, the palm and the thumb side, at rest.
blender -b <arms.blend> --python rigviz.py -- <out_prefix>"""
import bpy, bmesh, sys, math, colorsys
import numpy as np
from mathutils import Vector, Matrix
out = sys.argv[sys.argv.index('--') + 1]
sc = bpy.context.scene; rig = bpy.data.objects['SK_KeeperHands']; mesh = bpy.data.objects['FP_Arms_Mesh']
rig.data.pose_position = 'REST'; bpy.context.view_layer.update()
for o in sc.objects:
    if o.type == 'MESH' and o is not mesh: o.hide_render = True
# bone colours: forearm grey, hand white, each digit its own hue, joints darker toward the tip
digits = ['thumb', 'index', 'middle', 'ring', 'pinky']
hues = {'thumb': 0.0, 'index': 0.13, 'middle': 0.33, 'ring': 0.55, 'pinky': 0.78}
def bcol(n):
    if n.startswith('forearm'): return (0.35, 0.35, 0.38)
    if n.startswith('hand'): return (0.95, 0.95, 0.92)
    d = n.split('_')[0]; j = int(n.split('_')[1])
    if j == 0: return colorsys.hsv_to_rgb(hues[d], 0.25, 0.95)    # palm bones: pale tints of their digit's colour
    return colorsys.hsv_to_rgb(hues[d], 0.85, (1.0, 0.75, 0.5)[j - 1])
names = ['forearm_R', 'hand_R'] + [f'{d}_0{j}_R' for d in digits for j in (0, 1, 2, 3) if f'{d}_0{j}_R' in rig.data.bones]
# (b) dominant-bone colour per vertex (weights blend the colours)
me = mesh.data; gi = {g.name: g.index for g in mesh.vertex_groups}
cols = np.zeros((len(me.vertices), 3)); tot = np.zeros(len(me.vertices))
ix = {gi[n]: n for n in names if n in gi}
for v in me.vertices:
    for g in v.groups:
        if g.group in ix:
            cols[v.index] += np.array(bcol(ix[g.group])) * g.weight; tot[v.index] += g.weight
cols /= np.maximum(tot, 1e-6)[:, None]
att = me.color_attributes.new('bonecol', 'FLOAT_COLOR', 'POINT')
for i, c in enumerate(cols): att.data[i].color = (*[x ** 2.2 for x in c], 1)
me.color_attributes.active_color = att
# (a) bone meshes: an octahedron head->tail and a ball at each head
bm = bmesh.new(); bcol_layer = []
def octa(h, t, roll_x, r):
    y = (t - h); L = y.length; y.normalize()
    x = roll_x - y * roll_x.dot(y); x.normalize(); z = y.cross(x)
    m = h + y * L * 0.2
    vs = [bm.verts.new(h), bm.verts.new(m + x * r), bm.verts.new(m + z * r), bm.verts.new(m - x * r), bm.verts.new(m - z * r), bm.verts.new(t)]
    for a, b in ((1, 2), (2, 3), (3, 4), (4, 1)):
        bm.faces.new((vs[0], vs[a], vs[b])); bm.faces.new((vs[5], vs[b], vs[a]))
objs = []
for n in names:
    b = rig.data.bones[n]
    bm = bmesh.new()
    h = rig.matrix_world @ b.head_local; t = rig.matrix_world @ b.tail_local
    octa(h, t, rig.matrix_world.to_3x3() @ b.matrix_local.to_3x3().col[0], min(0.004, (t - h).length * 0.12))
    bmesh.ops.create_uvsphere(bm, u_segments=12, v_segments=6, radius=0.0022, matrix=Matrix.Translation(h))
    md = bpy.data.meshes.new('b_' + n); bm.to_mesh(md); bm.free()
    o = bpy.data.objects.new('b_' + n, md); sc.collection.objects.link(o); o.color = (*bcol(n), 1); objs.append(o)
sc.render.engine = 'BLENDER_WORKBENCH'; sh = sc.display.shading
sh.light = 'STUDIO'; sc.render.resolution_x = sc.render.resolution_y = 560
sc.world = sc.world or bpy.data.worlds.new('w'); sc.world.color = (0.2, 0.2, 0.22)
cd = bpy.data.cameras.new('c'); cd.type = 'ORTHO'; cd.ortho_scale = 0.235
cam = bpy.data.objects.new('c', cd); sc.collection.objects.link(cam); sc.camera = cam
hb = rig.data.bones['hand_R']; M = rig.matrix_world @ hb.matrix_local
c = M @ Vector((0, hb.length * 1.05, 0))
# hand_R frame: y along the hand, z the back of the hand (up), x across
views = {'back': Vector((0, 0, 1)), 'palm': Vector((0, 0, -1)), 'thumbside': Vector((0.75, -0.15, 0.65))}
X = M.to_3x3()
def thumbside_sign():
    t = rig.data.bones['thumb_01_R'].head_local - hb.head_local
    return 1 if (X.inverted() @ t).x > 0 else -1
ts = thumbside_sign()
for vn, d in views.items():
    d = d.copy(); d.x *= ts
    dw = (X @ d).normalized(); cam.location = c + dw * 0.6
    upv = (X @ Vector((0, 1, 0))).normalized()
    cam.rotation_euler = (-dw).to_track_quat('-Z', 'Y').to_euler()
    # make the hand's length point up in frame
    q = (-dw).to_track_quat('-Z', 'Y'); cm = q.to_matrix()
    ang = math.atan2(cm.col[0].dot(upv), cm.col[1].dot(upv))
    cam.rotation_euler = (q @ Matrix.Rotation(-ang, 4, 'Z').to_quaternion()).to_euler()
    for mode in ('bones', 'weights'):
        if mode == 'bones':
            sh.color_type = 'OBJECT'; sh.show_xray = True; sh.xray_alpha = 0.35
            mesh.color = (0.85, 0.72, 0.62, 1)
            for o in objs: o.hide_render = False
        else:
            sh.color_type = 'VERTEX'; sh.show_xray = False
            for o in objs: o.hide_render = True
        sc.render.filepath = f'{out}_{mode}_{vn}.png'; bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
