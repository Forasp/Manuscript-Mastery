# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""A Reaction Mass chapter case from a Tripo model (the author, 2026-12-21: "were they not generated with Tripo?").

    blender -b --factory-startup -P art/blender/scripts/fit_tripo_rm_case.py -- <src.glb> <Letter> [tris=6000]

As fit_tripo_bookcase.py (whose steps it uses: orient, fit, the kit interior, the bake from the Tripo high mesh), with
two differences for this room:
- the design's own frame is kept, out to 0.64 m each side of the middle (the room's cases stand 1.6 m apart with a
  0.3 m buttress between, so it may reach 0.14 m past the 1 m pitch; colliders of its own there); only the 0.94 m
  opening is cut and filled with the kit's boards, back and nosings, in dark grimy steel (part -2);
- the chapter plaque is its own part (SM_RM_Bookcase_<Letter>-1, UV 0-1 over its face, 0.62 x 0.13 m) on the front of
  the design's top housing, for the RM_Plaque_<Part>_<n> images.
The case is a hollow shell (kit_spec's rm_hollow bay: sides, back, bottom and top boards); its rows are an insert of their
own, SM_RM_Shelves_2..6 (build_rm_shelves.py), placed at the case's transform, so any chapter case can be any letter
and take any row count. (RM_BAY=standard gives the kit's octavo/quarto rows instead.)
Writes project/assets/models/SM_RM_Bookcase_<Letter>.glb, the bake in art/textures/baked/. No books: the source is empty."""
import math
import os
import sys

import bmesh
import bpy
from mathutils import Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mm_common as mm               # noqa: E402
import fit_tripo_bookcase as F        # noqa: E402  (reads the same argv: src, name, tris)

argv = sys.argv[sys.argv.index('--') + 1:]
LETTER = argv[1]
TRIS = int(argv[2]) if len(argv) > 2 and argv[2].isdigit() else 6000
BAY = os.environ.get('RM_BAY', 'rm_hollow')  # the kit bay inside: rm_hollow (bottom and top boards; SM_RM_Shelves_2..6 add the rows)
NAME = f'SM_RM_Bookcase_{LETTER}'
HALF = {'E': 0.525}.get(LETTER[0], 0.64)   # the frame's half width at most (E: flush with its stiles, its hinge arms off)
SIDES = LETTER[0] == 'E'             # E's hinge arms run back along its sides outside the kit's (1.7-1.9 m up) and read as
                                     # floating pale bars through a hollow case: its sides behind the front are the kit's alone


def carve(shell, D):
    bc = mm.spec()['bookcase']
    ix, pl, Hc = bc['inner_width'] / 2, bc['plinth_height'], bc['carcass_height']
    cutters = [F.box_cutter('CUT_Back', (-3.0, 0.0, -1.0), (3.0, 2.0, 6.0)),
               F.box_cutter('CUT_Open', (-ix, -4.0, pl), (ix, 1.0, Hc)),                 # the opening: the kit's rows
               # the room's cases stand 1.6 m apart with a 0.3 m buttress between: the frame may reach 0.14 m past the
               # 1 m pitch each side (its own colliders below), no further
               F.box_cutter('CUT_L', (-3.0, -4.0, -1.0), (-HALF, 1.0, 6.0)),
               F.box_cutter('CUT_R', (HALF, -4.0, -1.0), (3.0, 1.0, 6.0)),
               F.box_cutter('CUT_Proud', (-ix, -4.0, pl), (ix, -D - 0.03, Hc))]           # at most 3 cm proud of the rows
    if SIDES:
        cutters += [F.box_cutter('CUT_SideL', (-HALF, -D + 0.02, -1.0), (-ix, 1.0, 6.0)),
                    F.box_cutter('CUT_SideR', (ix, -D + 0.02, -1.0), (HALF, 1.0, 6.0))]
    for c in cutters:
        mod = shell.modifiers.new(c.name, 'BOOLEAN')
        mod.operation = 'DIFFERENCE'
        mod.solver = 'EXACT'
        mod.object = c
    bpy.context.view_layer.objects.active = shell
    for c in cutters:
        bpy.ops.object.modifier_apply(modifier=c.name)
        bpy.data.objects.remove(c, do_unlink=True)


def trim_opening(shell):
    """The opening cut again once the shell is simplified: simplifying spans the first cut's corners with slivers, which
    stuck through the side boards in among the books (a pale wedge in B, spikes in C and D). 4 mm wider than the opening,
    so what the cut leaves ends inside the kit's boards, never level with their faces."""
    bc = mm.spec()['bookcase']
    ix, pl, Hc = bc['inner_width'] / 2 + 0.004, bc['plinth_height'] + 0.004, bc['carcass_height'] - 0.004
    bm = bmesh.new(); bm.from_mesh(shell.data)
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-5)
    bmesh.ops.dissolve_degenerate(bm, edges=bm.edges[:], dist=1e-5)
    bm.to_mesh(shell.data); bm.free()
    c = F.box_cutter('CUT_Again', (-ix, -4.0, pl), (ix, 1.0, Hc))
    mod = shell.modifiers.new('again', 'BOOLEAN'); mod.operation = 'DIFFERENCE'; mod.solver = 'EXACT'; mod.object = c
    bpy.context.view_layer.objects.active = shell
    bpy.ops.object.modifier_apply(modifier='again')
    bpy.data.objects.remove(c, do_unlink=True)
    left = [v.co for v in shell.data.vertices if abs(v.co.x) < ix - 1e-3 and pl + 1e-3 < v.co.z < Hc - 1e-3]
    print('RM_TRIM', NAME, 'vertices left in the opening', len(left), flush=True)


def plaque(vis):
    """The chapter plaque on the front of the top housing, its own material and part, UV 0-1 over its face."""
    bc = mm.spec()['bookcase']
    Hc = bc['carcass_height']
    vs = [vis.matrix_world @ v.co for v in vis.data.vertices]
    top = max(v.z for v in vs)
    band = [v for v in vs if Hc + 0.03 < v.z < top - 0.03 and abs(v.x) < 0.31]
    front = min(v.y for v in band) if band else -0.4
    zc = (Hc + top) / 2 if top > Hc + 0.2 else Hc + 0.12
    z0, z1, y0, y1 = zc - 0.065, zc + 0.065, front - 0.006, front + 0.004
    m = mm.flat_material('rm_plaque', mm.srgb_to_linear('#2A1A08'), emission=mm.srgb_to_linear('#C8822F'), strength=1.6)
    me = vis.data
    me.materials.append(m)
    slot = len(me.materials) - 1
    bm = bmesh.new(); bm.from_mesh(me)
    before = set(bm.faces)
    mm.add_box(bm, (-0.31, y0, z0), (0.31, y1, z1), slot)
    uv = bm.loops.layers.uv.active
    for f in set(bm.faces) - before:
        f.material_index = slot
        for lp in f.loops:
            x, y, z = lp.vert.co
            lp[uv].uv = ((x + 0.31) / 0.62, (z - z0) / 0.13)
    bm.to_mesh(me); bm.free()
    return round(zc, 3), round(front, 3)


def interior_metal(vis, faces):
    """The kit's boards and back in dark grimy steel (rm_darkmetal: tiled, world-scale UVs on those faces only), part -2."""
    me = vis.data
    me.materials.append(mm.tiling_material('rm_darkmetal'))
    slot = len(me.materials) - 1
    uv = me.uv_layers.active.data
    for i in faces:
        p = me.polygons[i]
        p.material_index = slot
        n = p.normal
        ax = max(range(3), key=lambda k: abs(n[k]))
        for li in p.loop_indices:
            co = me.vertices[me.loops[li].vertex_index].co
            a, b = [co[k] for k in range(3) if k != ax]
            uv[li].uv = (a, b)


def side_colliders(vis, coll):
    lo, hi, _ = F.bounds(vis)
    out = []
    for sx, edge in ((-1, lo.x), (1, hi.x)):
        if abs(edge) > 0.505:
            x0, x1 = sorted((sx * 0.5, edge))
            mm.collider_box(f'COL_RM_Bookcase_{LETTER}_Frame{"L" if sx < 0 else "R"}', (x0, lo.y, 0.0), (x1, 0.0, hi.z), coll)
            out.append(round(abs(edge), 3))
    return out


def main():
    bc = mm.spec()['bookcase']
    D = bc['variants'][BAY]['depth']
    mm.reset_scene()
    coll = mm.collection(f'RM_Bookcase_{LETTER}')
    src = F.import_src()
    F.orient(src)
    F.fit(src, D)
    shell = src.copy()
    shell.data = src.data.copy()
    shell.name = 'SHELL'
    bpy.context.scene.collection.objects.link(shell)
    carve(shell, D)
    interior = F.kit_interior(BAY, coll)
    if BAY == 'rm_hollow':                   # the rows' sockets are the insert's (SM_RM_Shelves_<n>), not the shell's
        for o in [o for o in coll.objects if o.name.startswith('SOCKET_Row')]:
            bpy.data.objects.remove(o, do_unlink=True)
    F.decimate(shell, max(TRIS - mm.tri_count(interior), 800))
    trim_opening(shell)
    shell.data.materials.clear()
    shell.data.materials.append(bpy.data.materials['_ShellSlot'])
    for p in shell.data.polygons:
        p.material_index = 0
    bpy.ops.object.select_all(action='DESELECT')
    interior.select_set(True)
    shell.select_set(True)
    bpy.context.view_layer.objects.active = interior
    bpy.ops.object.join()
    vis = interior
    vis.name = vis.data.name = NAME
    for o in list(coll.objects):
        if o.name.startswith('COL_Bookcase_'):
            o.name = f'COL_RM_Bookcase_{LETTER}_' + o.name.split('_', 3)[-1]
    inner = [p.index for p in vis.data.polygons if p.material_index == 1]
    F.bake_from(src, vis, NAME)
    zc, front = plaque(vis)                  # part -1: the chapter plaque
    interior_metal(vis, inner)               # part -2: the kit's boards in worn gunmetal
    frame = side_colliders(vis, coll)
    lo, hi, _ = F.bounds(vis)
    bpy.data.objects.remove(src, do_unlink=True)
    p = mm.export_glb(coll, NAME)
    print('RM_CASE', NAME, {'tris': mm.tri_count(vis), 'dims': [round(hi[i] - lo[i], 3) for i in range(3)],
                            'plaque_z': zc, 'plaque_front': front, 'frame_half': frame, 'glb': p}, flush=True)


main()
