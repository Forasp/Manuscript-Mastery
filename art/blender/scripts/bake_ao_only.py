# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Bake AO alone on shipped glbs' visual meshes (art-themed, 2026-12-07): the AO re-bake for the source-occlusion fault.

    blender -b --factory-startup -P art/blender/scripts/bake_ao_only.py -- <out_dir> <a.glb> [<b.glb> ...]

Until 2026-12-07 bake_from (fit_tripo_bookcase.py) baked AO with the Tripo source still in the scene; its shell, a
millimetre off the low surface, blacked out the AO in camouflage patches. This bakes AO on each glb's own visual mesh
(the node named after the file), with every other object out of the render, at the ORM's size, through the mesh's own
TEXCOORD_0, 48 samples, margin 16 (the settings bake_from uses), and saves <out_dir>/<stem>_ao.png (8-bit, Non-Color).
art/tools/rebake_ao.py then recomposes the glb's basecolor and ORM from it. Nothing is written into the glb here.
"""
import os
import sys

import bpy

argv = sys.argv[sys.argv.index('--') + 1:]
OUT, GLBS = argv[0], argv[1:]
os.makedirs(OUT, exist_ok=True)

for path in GLBS:
    stem = os.path.splitext(os.path.basename(path))[0]
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=path)
    low = bpy.data.objects.get(stem)
    if low is None or low.type != 'MESH':
        print('AO_SKIP', stem, 'no visual mesh named', stem)
        continue
    for o in bpy.data.objects:
        o.hide_render = o is not low
    size = 1024
    for im in bpy.data.images:
        if im.name.endswith('_orm') or 'orm' in im.name.lower():
            size = im.size[0]
    sc = bpy.context.scene
    sc.render.engine = 'CYCLES'
    sc.cycles.device = 'CPU'
    sc.cycles.samples = 48
    sc.render.bake.use_selected_to_active = False
    sc.render.bake.margin = 16
    img = bpy.data.images.new(f'{stem}_ao', size, size, alpha=False, float_buffer=False)
    img.colorspace_settings.name = 'Non-Color'
    mat = low.data.materials[0]
    n = mat.node_tree.nodes.new('ShaderNodeTexImage')
    n.image = img
    mat.node_tree.nodes.active = n
    bpy.ops.object.select_all(action='DESELECT')
    low.select_set(True)
    bpy.context.view_layer.objects.active = low
    bpy.ops.object.bake(type='AO', use_selected_to_active=False, margin=16, use_clear=True)
    img.filepath_raw = os.path.join(OUT, f'{stem}_ao.png')
    img.file_format = 'PNG'
    img.save()
    print('AO_DONE', stem, size)
