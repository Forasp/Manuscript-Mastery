# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Render a whole themed bookcase with book-shaped stand-ins on its rows (from art/layouts/bookcases/<Name>.json),
warm light, camera at eye height about 3 m out, square-ish to the front.

    blender -b --factory-startup -P art/blender/scripts/render_whole_bookcase.py -- <Name> <out.png> [--empty] [--back]
"""
import json
import math
import os
import random
import sys

import bmesh
import bpy
from mathutils import Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mm_common as mm  # noqa: E402

argv = sys.argv[sys.argv.index('--') + 1:]
NAME, OUT = argv[0], argv[1]
mm.reset_scene()
bpy.ops.import_scene.gltf(filepath=os.path.join(mm.MODELS_OUT, f'SM_Bookcase_{NAME}.glb'))
for o in bpy.data.objects:
    if o.type == 'MESH' and (o.name.startswith('COL_') or o.name.endswith('_LOD1')):
        o.hide_render = True
info = json.load(open(os.path.join(mm.ART, 'layouts', 'bookcases', f'{NAME}.json'), encoding='utf-8'))
SIZES = {'o': (0.23, 0.15, 0.04), 'q': (0.30, 0.235, 0.05), 'f': (0.42, 0.29, 0.065), 't': (0.20, 0.14, 0.03)}
cols = ['#5E2A22', '#2F4A3A', '#2A3A5A', '#7A4A26', '#3B2618', '#6B5A3A', '#4A2A3A', '#8C5A3C']
mats = [mm.flat_material(f'bk{i}', mm.srgb_to_linear(c), rough=0.7) for i, c in enumerate(cols)]
rng = random.Random(3)
if '--empty' not in argv:
    for r in info['rows']:
        if r.get('form') == 's' and r['kind'] == 'cubby':      # scrolls lying front to back, side by side per cubby
            cw = r['cubby_width']
            m = max(1, int((cw - 0.01) // 0.0775))
            for c in range(r['cubbies']):
                for j in range(m):
                    if rng.random() < 0.15:
                        continue
                    x = r['x0'] + c * cw + (j + 0.5) * cw / m
                    rad = rng.uniform(0.022, 0.03)
                    ln = rng.uniform(0.26, 0.34)
                    bpy.ops.mesh.primitive_cylinder_add(vertices=12, radius=rad, depth=ln, rotation=(math.radians(90), 0, 0),
                                                        location=(x, r['y'] + 0.02 + ln / 2, r['z'] + rad))
                    bpy.context.object.data.materials.append(mats[5 + j % 2] if rng.random() < 0.5 else
                                                             mm.flat_material('parch', mm.srgb_to_linear('#C9B48A'), rough=0.8))
            continue
        if not r.get('form') or r['form'] not in SIZES or r['kind'] != 'shelf':
            continue
        h, d, t = SIZES[r['form']]
        x = r['x0'] + 0.005
        x1 = r['x0'] + r['width'] - 0.005
        while x + t < x1:
            hh = h * rng.uniform(0.85, 1.0)
            tt = t * rng.uniform(0.7, 1.3)
            bm = bmesh.new()
            y0 = r['y'] + 0.005                     # spines 5 mm behind the board's front edge (game core)
            mm.add_box(bm, (x, y0, r['z']), (x + tt, y0 + d, r['z'] + hh))
            me = bpy.data.meshes.new('b'); bm.to_mesh(me)
            ob = bpy.data.objects.new('b', me); bpy.context.scene.collection.objects.link(ob)
            ob.data.materials.append(rng.choice(mats))
            x += tt + 0.002
sc = bpy.context.scene
sc.render.engine = 'BLENDER_EEVEE'
sc.render.resolution_x, sc.render.resolution_y = 1000, 1250
sc.view_settings.view_transform = 'AgX'
w = bpy.data.worlds.new('W'); sc.world = w; w.use_nodes = True
w.node_tree.nodes['Background'].inputs['Color'].default_value = (0.03, 0.028, 0.03, 1)
bpy.ops.mesh.primitive_plane_add(size=12, location=(0, -2, 0))
bpy.context.object.data.materials.append(mm.flat_material('floor', mm.srgb_to_linear('#5A4A3A'), rough=0.9))
BACK = '--back' in argv                  # the back view (islands): camera behind the case, no wall
if not BACK:
    bpy.ops.mesh.primitive_plane_add(size=12, location=(0, 0.02, 3), rotation=(math.radians(90), 0, 0))
    bpy.context.object.data.materials.append(mm.flat_material('wall', mm.srgb_to_linear('#B8A98C'), rough=0.95))
for loc, en, col, size in (((-1.4, -2.4, 2.6), 220, (1.0, 0.72, 0.42), 2.0), ((1.8, -2.8, 1.8), 80, (0.55, 0.62, 0.85), 3.0),
                            ((0.0, -1.3, 2.9), 60, (1.0, 0.8, 0.55), 1.5)):
    if BACK:
        loc = (loc[0], -loc[1] + 0.6, loc[2])
    ld = bpy.data.lights.new('L', 'AREA'); ld.energy = en; ld.color = col; ld.size = size
    lo = bpy.data.objects.new('L', ld); sc.collection.objects.link(lo); lo.location = loc
    lo.rotation_euler = (Vector((0, -0.3, 1.2)) - Vector(loc)).to_track_quat('-Z', 'Y').to_euler()
cd = bpy.data.cameras.new('C'); cd.lens = 32
cam = bpy.data.objects.new('C', cd); sc.collection.objects.link(cam); sc.camera = cam
cam.location = (0.6, 3.4, 1.65) if BACK else (0.6, -3.2, 1.65)
cam.rotation_euler = (Vector((0.0, -0.3, info['height'] * 0.5)) - cam.location).to_track_quat('-Z', 'Y').to_euler()
sc.render.filepath = OUT
bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
print('WHOLE_RENDER', OUT)
