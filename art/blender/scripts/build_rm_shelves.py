# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""The Reaction Mass chapter cases' shelf inserts (2026-12-21): SM_RM_Shelves_2 .. _6.

    blender -b --factory-startup -P art/blender/scripts/build_rm_shelves.py

A chapter case (SM_RM_Bookcase_<Letter>[_Worn|_Clean], fit_tripo_rm_case.py) is a hollow shell: sides, back, bottom and
top boards (kit_spec's rm_hollow bay). Its rows are one of these inserts, placed at the case's own transform: the kit
bay rm2 .. rm6 (2 to 6 equal rows of form x, clear 0.98 / 0.645 / 0.478 / 0.377 / 0.31 m: a chapter takes as many as
its volumes fill, never an empty shelf) with only the boards between the
rows kept (and their front lips), in dark grimy steel (rm_darkmetal, world-scale UVs, as the shells' interiors), the
lips in the lighter worn gunmetal (rm_gunmetal) so the rows read.
Sockets SOCKET_Row<i> (form x, slots, clear, the kit's) and one collider per board, as build_bookcase.build_bay gives
any bay. Writes project/assets/models/SM_RM_Shelves_<n>.glb."""
import os
import sys

import bmesh
import bpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mm_common as mm               # noqa: E402
import build_bookcase as bkc         # noqa: E402


def world_uv(ob):
    me = ob.data
    if not me.uv_layers:
        me.uv_layers.new(name='UVMap')
    uv = me.uv_layers.active.data
    for p in me.polygons:
        ax = max(range(3), key=lambda k: abs(p.normal[k]))
        for li in p.loop_indices:
            co = me.vertices[me.loops[li].vertex_index].co
            uv[li].uv = tuple(co[k] for k in range(3) if k != ax)


def build(n):
    bc = mm.spec()['bookcase']
    pl, sh, Hc = bc['plinth_height'], bc['shelf_thickness'], bc['carcass_height']
    name = f'SM_RM_Shelves_{n}'
    coll = mm.collection(name)
    ob = bkc.build_bay(f'rm{n}', coll)
    # keep the boards between the rows (and their lips): faces wholly above the bottom board and below the top one,
    # not the sides (x at the bay's edge) or the back (y at 0)
    ix, bt = bc['inner_width'] / 2, bc['back_thickness']
    bm = bmesh.new(); bm.from_mesh(ob.data)
    keep = set()
    for f in bm.faces:
        zs = [v.co.z for v in f.verts]; ys = [v.co.y for v in f.verts]; xs = [v.co.x for v in f.verts]
        if min(zs) > pl + sh + 1e-4 and max(zs) < Hc - sh - 1e-4 and max(abs(x) for x in xs) <= ix + 1e-4 and min(ys) < -bt - 1e-4:
            keep.add(f)
    bmesh.ops.delete(bm, geom=[f for f in bm.faces if f not in keep], context='FACES')
    bm.to_mesh(ob.data); bm.free()
    ob.data.materials.clear()
    ob.data.materials.append(mm.tiling_material('rm_darkmetal'))
    ob.data.materials.append(mm.tiling_material('rm_gunmetal'))     # the boards' front lips, so the rows read in the dark
    D = bc['variants'][f'rm{n}']['depth']
    for p in ob.data.polygons:
        ys = [ob.data.vertices[v].co.y for v in p.vertices]
        p.material_index = 1 if max(ys) <= -D + 1e-4 else 0
    world_uv(ob)
    ob.name = ob.data.name = name
    # colliders: the boards between the rows only (Shelf1 .. Shelf<n-1>); the sockets as the kit's
    for o in list(coll.objects):
        if o.name.startswith('COL_'):
            part = o.name.split('_')[-1]
            if not (part.startswith('Shelf') and 0 < int(part[5:]) < n):
                bpy.data.objects.remove(o, do_unlink=True)
            else:
                o.name = f'COL_RM_Shelves_{n}_{part}'
        elif o.name == 'SOCKET_Rail':
            bpy.data.objects.remove(o, do_unlink=True)
    p = mm.export_glb(coll, name)
    print('RM_SHELVES', name, mm.tri_count(ob), sorted(o.name for o in coll.objects if o.type == 'EMPTY'), p, flush=True)


def main():
    mm.reset_scene()
    for n in (2, 3, 4, 5, 6):
        build(n)


main()
