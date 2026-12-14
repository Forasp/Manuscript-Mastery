# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Close-ups of the body's hands in its clips: blender -b <tk_body_rigged.blend> --python tk_body_hands.py -- <repo>
<out_prefix> <clip:frame,...>. One image per clip:frame, the two hands side by side, each framed on its posed hand bone."""
import bpy, sys, math
from mathutils import Vector
a = sys.argv[sys.argv.index('--') + 1:]
out, shots = a[1], a[2].split(',')
sc = bpy.context.scene
rig = next(o for o in sc.objects if o.type == 'ARMATURE')
mesh = next(o for o in sc.objects if o.type == 'MESH' and o.parent is rig and 'LOD1' not in o.name)
for o in sc.objects: o.hide_render = o is not mesh
sc.render.engine = 'BLENDER_WORKBENCH'; sh = sc.display.shading; sh.light = 'STUDIO'; sh.color_type = 'TEXTURE'
sh.show_specular_highlight = False
sc.render.resolution_x, sc.render.resolution_y = 400, 400
sc.world = sc.world or bpy.data.worlds.new('w'); sc.world.color = (0.5, 0.5, 0.5)
cd = bpy.data.cameras.new('c'); cd.type = 'ORTHO'; cd.ortho_scale = 0.32
cam = bpy.data.objects.new('c', cd); sc.collection.objects.link(cam); sc.camera = cam
rig.animation_data_create()
for t in rig.animation_data.nla_tracks: t.mute = True
for s in shots:
    clip, f = s.split(':')
    rig.animation_data.action = bpy.data.actions[clip]
    if getattr(rig.animation_data.action, 'slots', None): rig.animation_data.action_slot = rig.animation_data.action.slots[0]
    sc.frame_set(int(f)); bpy.context.view_layer.update()
    for side in ('R', 'L'):
        pb = rig.pose.bones[f'hand_{side}']
        c = rig.matrix_world @ ((pb.head + pb.tail) / 2)
        d = Vector((-0.6 if side == 'R' else 0.6, -1.0, 0.25)).normalized()
        cam.location = c + d * 2.0
        cam.rotation_euler = (c - cam.location).to_track_quat('-Z', 'Y').to_euler()
        sc.render.filepath = f'{out}_{clip}_{f}_{side}.png'; bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
