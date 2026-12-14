# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Key art from a real room (the lead, 2026-11-28: the title screen's backdrop "from a real in-game view"; no spend):
a room built from its layout (blockout.ROOMS + the free-floor dressing), its cases filled with its own works'
volumes in their own bindings (binding_variants.json: each work's mesh per volume and its atlas tile), lit by the
layout's own lights (skylight shafts, hanging lamps, reading lamps) in a faint haze. Renders a clean plate, no text:
the title and the menu are game core's UI nodes over it (docs/ui/title-and-menus.md).

    blender -b --python render_keyart.py -- <room> <out.png> [cam x y z] [look x y z] [lens]
"""
import json
import math
import os
import random
import sys

import bpy
from mathutils import Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import blockout as bo                                       # noqa: E402
import mm_common as mm                                      # noqa: E402

ROOT = os.path.dirname(mm.ART)
ASSETS = os.path.join(ROOT, 'project', 'assets')
ROW_TOPS = [0.125, 0.51, 0.895, 1.205, 1.515, 1.825]       # kit_spec bookcase rows: the boards' tops
ROW_FORM = ['Quarto', 'Quarto', 'Octavo', 'Octavo', 'Octavo', 'Octavo']


def link_volumes():
    path = os.path.join(mm.ART, 'blender', 'kit_volumes.blend')
    with bpy.data.libraries.load(path, link=False) as (src, dst):
        dst.meshes = [m for m in src.meshes if m.startswith('SM_Vol_')]
    return {m.name: m for m in dst.meshes if m}


def tile_material(bv, wid, cache):
    w = bv['works'][wid]
    key = (w['material'], w['variant'])
    if key in cache:
        return cache[key]
    lay = bv['layout']
    tw, th = lay['tile_px']
    pad = lay['atlas_pad']
    cols, rows = lay['atlas']
    bmat = json.load(open(os.path.join(ASSETS, w['material'] + '.bmat'), encoding='utf-8'))
    page = w['variant'] // (cols * rows)
    slot = w['variant'] % (cols * rows)
    r, c = divmod(slot, cols)
    img_path = os.path.join(ASSETS, bmat['base_maps'][page])
    img = bpy.data.images.get(os.path.basename(img_path)) or bpy.data.images.load(img_path)
    W, H = img.size
    m = bpy.data.materials.new(f'bind_{wid}')
    m.use_nodes = True
    nt = m.node_tree
    bsdf = nt.nodes['Principled BSDF']
    bsdf.inputs['Roughness'].default_value = 0.7
    uv = nt.nodes.new('ShaderNodeTexCoord')
    mp = nt.nodes.new('ShaderNodeMapping')
    mp.inputs['Scale'].default_value = (tw / W, th / H, 1)
    mp.inputs['Location'].default_value = ((c * (tw + 2 * pad) + pad) / W, 1 - (r * (th + 2 * pad) + pad + th) / H, 0)
    tex = nt.nodes.new('ShaderNodeTexImage'); tex.image = img; tex.interpolation = 'Linear'; tex.extension = 'EXTEND'
    nt.links.new(uv.outputs['UV'], mp.inputs['Vector'])
    nt.links.new(mp.outputs['Vector'], tex.inputs['Vector'])
    nt.links.new(tex.outputs['Color'], bsdf.inputs['Base Color'])
    cache[key] = m
    return m


def fill_cases(room, coll, vols, bv, rng):
    """Every standard case's six rows filled with the room's own works, a few gaps and leaners for life."""
    works = [k for k, w in bv['works'].items() if w['room'] == room.id and w['format'] in ('octavo', 'quarto', 'duodecimo', 'folio')]
    by_form = {'Octavo': [k for k in works if bv['works'][k]['format'] in ('octavo', 'duodecimo')],
               'Quarto': [k for k in works if bv['works'][k]['format'] in ('quarto', 'folio')] or works}
    cache, n = {}, 0
    for p in room.pieces:
        if p['mesh'] != 'SM_Bookcase_Standard' or p['pos'][2] > 0.5 and rng.random() < 0.0:
            continue
        cx, cy, cz = p['pos']
        yaw = math.radians(p['yaw'])
        cs, sn = math.cos(yaw), math.sin(yaw)
        for row, (top, form) in enumerate(zip(ROW_TOPS, ROW_FORM)):
            x = -0.465
            pool = by_form[form]
            full = False
            tries = 0
            while x < 0.44 and pool and not full and tries < 400:
                tries += 1
                wid = rng.choice(pool)
                w = bv['works'][wid]
                vlist = w['volumes'][:rng.randint(1, max(1, min(6, len(w['volumes']))))]
                for vol in vlist:
                    mesh = vol['mesh'].replace(w['format'].capitalize(), form) if form not in vol['mesh'] else vol['mesh']
                    me = vols.get(mesh)
                    if me is None:
                        continue
                    t = int(mesh.rsplit('_', 1)[1]) / 1000
                    if x + t > 0.465:
                        full = True                                # the row is full: the next row
                        break
                    if rng.random() < 0.06:                        # a gap where a book is out
                        x += t + 0.004
                        continue
                    ob = bpy.data.objects.new('vol', me)
                    ob.data = me
                    ob.material_slots and None
                    lx, ly = x + t / 2, -0.36 + 0.115 + (0.03 if form == 'Quarto' else 0.0)
                    ob.location = (cx + lx * cs - ly * sn, cy + lx * sn + ly * cs, cz + top)
                    ob.rotation_euler = (0, 0, yaw)
                    ob.active_material = None
                    coll.objects.link(ob)
                    ob.material_slots[0].link = 'OBJECT'
                    ob.material_slots[0].material = tile_material(bv, wid, cache)
                    n += 1
                    x += t + 0.0025
            # a leaner at the end of some rows
    return n


def lights(room, coll, haze):
    for L in room.lights:
        x, y, z = L['pos']
        col = L.get('colour', '#FFB347').lstrip('#')
        rgb = tuple(int(col[i:i + 2], 16) / 255 for i in (0, 2, 4))
        kind = L.get('kind', 'point')
        if kind in ('skylight', 'window'):
            ld = bpy.data.lights.new('sky', 'SPOT')
            ld.energy = 2500 * L.get('strength', 1.0)
            ld.spot_size = math.radians(40); ld.spot_blend = 0.6
            ob = bpy.data.objects.new('sky', ld)
            ob.location = (x, y, z) if kind == 'skylight' else (x, y, z + 2)
            ob.rotation_euler = (0, 0, 0) if kind == 'skylight' else (math.radians(55), 0, math.radians(L.get('yaw', 0)))
            if kind == 'skylight':
                ob.rotation_euler = (math.radians(12), 0, math.radians(20))
        else:
            ld = bpy.data.lights.new('lamp', 'POINT')
            ld.energy = 120 * L.get('intensity', 2.5)
            ld.shadow_soft_size = 0.15
            ob = bpy.data.objects.new('lamp', ld)
            ob.location = (x, y, z)
        ld.color = rgb
        coll.objects.link(ob)
    w = bpy.context.scene.world or bpy.data.worlds.new('w')
    bpy.context.scene.world = w
    w.use_nodes = True
    w.node_tree.nodes['Background'].inputs['Color'].default_value = (0.02, 0.018, 0.016, 1)
    w.node_tree.nodes['Background'].inputs['Strength'].default_value = 1.0
    if haze:
        vol = w.node_tree.nodes.new('ShaderNodeVolumePrincipled')
        vol.inputs['Density'].default_value = haze
        vol.inputs['Color'].default_value = (0.9, 0.85, 0.75, 1)
        w.node_tree.links.new(vol.outputs['Volume'], w.node_tree.nodes['World Output'].inputs['Volume'])


def main(room_id, out, cam=(-15.5, -1.2, 1.55), look=(10.0, 0.6, 3.2), lens=20.0, haze=0.006, res=(1920, 1080), seed=7):
    mm.reset_scene()
    room = bo.ROOMS[room_id]()
    bo.unbracket(room)
    bo.auto_dress(room)
    kit = bo.link_kit()
    coll, missing = bo.build(room, kit)
    for o in list(coll.objects):                        # the portals' threshold gizmos (the game's door arcs) stay out of the art
        if o.name.startswith('SM_Portal_Threshold'):
            bpy.data.objects.remove(o)
    vols = link_volumes()
    bv = json.load(open(os.path.join(ASSETS, 'binding_variants.json'), encoding='utf-8'))
    n = fill_cases(room, coll, vols, bv, random.Random(seed))
    lights(room, coll, haze)
    sc = bpy.context.scene
    camd = bpy.data.cameras.new('cam'); camd.lens = lens; camd.clip_start = 0.05
    co = bpy.data.objects.new('cam', camd); sc.collection.objects.link(co)
    co.location = cam
    co.rotation_euler = (Vector(look) - Vector(cam)).to_track_quat('-Z', 'Y').to_euler()
    sc.camera = co
    eng = [e.identifier for e in bpy.types.RenderSettings.bl_rna.properties['engine'].enum_items]
    sc.render.engine = 'BLENDER_EEVEE_NEXT' if 'BLENDER_EEVEE_NEXT' in eng else 'BLENDER_EEVEE'
    try:
        sc.eevee.taa_render_samples = 48
        sc.eevee.use_shadows = True
        sc.eevee.volumetric_tile_size = '4'
    except Exception:
        pass
    sc.view_settings.view_transform = 'AgX' if 'AgX' in [v.identifier for v in bpy.types.ColorManagedViewSettings.bl_rna.properties['view_transform'].enum_items] else 'Filmic'
    sc.view_settings.exposure = 0.6
    sc.render.resolution_x, sc.render.resolution_y = res
    sc.render.filepath = out
    bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
    return {'volumes': n, 'missing': missing}


if __name__ == '__main__':
    a = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    kw = {}
    if len(a) >= 8:
        kw['cam'] = tuple(float(x) for x in a[2:5]); kw['look'] = tuple(float(x) for x in a[5:8])
    if len(a) >= 9:
        kw['lens'] = float(a[8])
    if len(a) >= 10:
        kw['res'] = (int(a[9].split('x')[0]), int(a[9].split('x')[1]))
    print('RESULT ' + json.dumps(main(a[0], a[1], **kw)))
