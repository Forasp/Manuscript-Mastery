# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Clip review: blender -b <file> --python tk_pose_render.py -- <repo> <out_prefix> <rig> <mesh> <mode tex|solid> <clip:frame,...> [yaw]
Renders the mesh, three-quarter front, one image per clip:frame (and 'rest')."""
import bpy, sys, math
from mathutils import Vector
a = sys.argv[sys.argv.index('--') + 1:]
out, rig, mesh, mode, shots = a[1], bpy.data.objects[a[2]], bpy.data.objects[a[3]], a[4], a[5].split(',')
yaw = math.radians(float(a[6])) if len(a) > 6 else math.radians(-35)
sc = bpy.context.scene
for o in sc.objects:
    o.hide_render = o is not mesh
sc.render.engine = 'BLENDER_WORKBENCH'; sh = sc.display.shading; sh.light = 'STUDIO'
sh.color_type = 'TEXTURE' if mode == 'tex' else 'SINGLE'; sh.single_color = (0.65, 0.65, 0.62); sh.show_specular_highlight = False
sc.render.resolution_x, sc.render.resolution_y = 420, 600
sc.world = sc.world or bpy.data.worlds.new('w'); sc.world.color = (0.72, 0.72, 0.72)
cd = bpy.data.cameras.new('c'); cd.type = 'ORTHO'; cd.ortho_scale = 2.3
cam = bpy.data.objects.new('c', cd); sc.collection.objects.link(cam); sc.camera = cam
d = Vector((math.sin(yaw), -math.cos(yaw), 0.12)).normalized()
cam.location = Vector((0, 0, 0.98)) + d * 6; cam.rotation_euler = (-d).to_track_quat('-Z', 'Y').to_euler()
rig.animation_data_create()
for t in rig.animation_data.nla_tracks: t.mute = True
for s in shots:
    if s == 'rest':
        rig.animation_data.action = None
        for pb in rig.pose.bones: pb.matrix_basis.identity()
        sc.frame_set(1)
    else:
        clip, f = s.split(':')
        rig.animation_data.action = bpy.data.actions[clip]
        if hasattr(rig.animation_data, 'action_slot') and rig.animation_data.action.slots:
            rig.animation_data.action_slot = rig.animation_data.action.slots[0]
        sc.frame_set(int(f))
    sc.render.filepath = f'{out}_{s.replace(":", "_")}.png'
    bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
