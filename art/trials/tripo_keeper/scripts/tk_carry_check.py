# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Third-person carry check: the body in `carry` with books on SOCKET_Carry as the contract places them (zero rotation,
book k at glTF (t_below + t/2, -h/2, 0) = Blender local (t_below + t/2, 0, -h/2)).
blender -b <tk_body_rigged.blend> --python tk_carry_check.py -- <repo> <out.png>"""
import bpy, bmesh, sys, math
from mathutils import Vector, Matrix
a = sys.argv[sys.argv.index('--') + 1:]
out = a[1]
sc = bpy.context.scene
rig = next(o for o in sc.objects if o.type == 'ARMATURE')
mesh = next(o for o in sc.objects if o.type == 'MESH' and o.parent is rig and 'LOD1' not in o.name)
for o in sc.objects: o.hide_render = o is not mesh
sc.render.engine = 'BLENDER_WORKBENCH'; sh = sc.display.shading; sh.light = 'STUDIO'; sh.color_type = 'TEXTURE'
sh.show_specular_highlight = False
sc.render.resolution_x, sc.render.resolution_y = 1200, 800
mat = bpy.data.materials.new('book'); mat.diffuse_color = (0.55, 0.12, 0.08, 1)
def box(lo, hi):
    bm = bmesh.new(); bmesh.ops.create_cube(bm, size=1.0)
    for v in bm.verts: v.co = Vector([(l + h) / 2 + c * (h - l) for c, l, h in zip(v.co, lo, hi)])
    me = bpy.data.meshes.new('b'); bm.to_mesh(me); bm.free()
    o = bpy.data.objects.new('b', me); sc.collection.objects.link(o); o.active_material = mat; return o
rig.animation_data_create()
for t in rig.animation_data.nla_tracks: t.mute = True
rig.animation_data.action = bpy.data.actions['carry']
if getattr(rig.animation_data.action, 'slots', None): rig.animation_data.action_slot = rig.animation_data.action.slots[0]
sc.frame_set(1); bpy.context.view_layer.update()
sk = bpy.data.objects['SOCKET_Carry']            # (Blender -b leaves bone-parented empties at rest: pose it by hand)
S = rig.matrix_world @ rig.pose.bones[sk.parent_bone].matrix @ rig.data.bones[sk.parent_bone].matrix_local.inverted() @ sk.matrix_world
for k, (t, w, h) in enumerate([(0.028, 0.154, 0.23), (0.028, 0.154, 0.23), (0.04, 0.29, 0.42)]):
    b = box((-t / 2, -w / 2, 0), (t / 2, w / 2, h))
    b.matrix_world = S @ Matrix.Translation(Vector((0.028 * k + t / 2, 0, -h / 2)))
cd = bpy.data.cameras.new('c'); cd.lens = 50
cam = bpy.data.objects.new('c', cd); sc.collection.objects.link(cam); sc.camera = cam
for i, (pos, tgt) in enumerate([((0.9, -1.9, 1.6), (0, -0.2, 1.2)), ((-1.9, -0.6, 1.4), (0, -0.2, 1.2))]):
    cam.location = pos; cam.rotation_euler = (Vector(tgt) - Vector(pos)).to_track_quat('-Z', 'Y').to_euler()
    sc.render.filepath = out.replace('.png', f'_{i}.png'); bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
