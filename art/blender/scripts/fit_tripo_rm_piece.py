# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""A Reaction Mass hero piece from a Tripo model: the portrait frame or the hub's pedestal (2026-12-21).

    blender -b --factory-startup -P art/blender/scripts/fit_tripo_rm_piece.py -- <src.glb> frame|pedestal [tris]

As fit_tripo_bookcase.py's steps (orient: Tripo's front is +X, turned to -Y; decimate; the bake from the Tripo high
mesh to one 1024² basecolor / normal / ORM set, no AO), scaled uniformly:
- frame: 2.4 m tall, hung on a +Y wall (back at y = 0), origin bottom centre of the back. Its canvas is its own part
  (SM_RM_PortraitFrame_T-1), a 3:4 plane in front of the design's empty middle panel, UV 0-1, for the per-character
  RM_Portrait_<Name> materials. SOCKET_Light over its top.
- pedestal: its top at 1.12 m, origin floor centre, the reader on -Y. SOCKET_Top where a ray down the middle meets its
  reading plate (the engraved note's slot).
Colliders: boxes round three horizontal bands. Writes project/assets/models/SM_RM_PortraitFrame_T.glb or
SM_RM_Pedestal_T.glb."""
import os
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mm_common as mm               # noqa: E402

argv = sys.argv[sys.argv.index('--') + 1:]
sys.argv = [sys.argv[0], '--', argv[0], 'RM']          # fit_tripo_bookcase reads src from its own argv
import fit_tripo_bookcase as F        # noqa: E402

KIND = argv[1]
TRIS = int(argv[2]) if len(argv) > 2 else (6000 if KIND == 'frame' else 8000)
NAME = {'frame': 'SM_RM_PortraitFrame_T', 'pedestal': 'SM_RM_Pedestal_T'}[KIND]


def band_colliders(ob, coll, n=3):
    vs = [ob.matrix_world @ v.co for v in ob.data.vertices]
    lo_z, hi_z = min(v.z for v in vs), max(v.z for v in vs)
    for k in range(n):
        z0, z1 = lo_z + (hi_z - lo_z) * k / n, lo_z + (hi_z - lo_z) * (k + 1) / n
        b = [v for v in vs if z0 - 1e-4 <= v.z <= z1 + 1e-4]
        if b:
            mm.collider_box(f'COL_{NAME[3:]}_{k}', (min(v.x for v in b), min(v.y for v in b), z0),
                            (max(v.x for v in b), max(v.y for v in b), z1), coll)


def main():
    mm.reset_scene()
    coll = mm.collection(NAME)
    src = F.import_src()
    F.orient(src)
    lo, hi, _ = F.bounds(src)
    if KIND == 'frame':
        s = 2.4 / (hi.z - lo.z)
        src.data.transform(Matrix.Translation(-Vector(((lo.x + hi.x) / 2, hi.y, lo.z))))   # back at y = 0
    else:
        s = 1.12 / (hi.z - lo.z)
        src.data.transform(Matrix.Translation(-Vector(((lo.x + hi.x) / 2, (lo.y + hi.y) / 2, lo.z))))
    src.data.transform(Matrix.Scale(s, 4))
    src.data.update()
    low = src.copy(); low.data = src.data.copy(); low.name = NAME
    coll.objects.link(low)
    F.decimate(low, TRIS)
    low.data.materials.clear()
    low.data.materials.append(bpy.data.materials.new('_ShellSlot'))
    for p in low.data.polygons:
        p.material_index = 0
    F.bake_from(src, low, NAME)
    bpy.context.view_layer.update()
    dg = bpy.context.evaluated_depsgraph_get()
    lo, hi, _ = F.bounds(low)
    extra = {}
    if KIND == 'frame':
        # the canvas: 3:4, 78 % of the height, in front of the design's middle panel (a ray in from the front finds it)
        H = hi.z - lo.z
        ch = 0.78 * H; cw = ch * 0.75; zc = lo.z + H / 2
        hit, loc, *_ = bpy.context.scene.ray_cast(dg, Vector((0, lo.y - 1.0, zc)), Vector((0, 1, 0)), distance=3.0)
        y = (loc.y if hit else -0.03) - 0.004                   # an open frame: the canvas just off the wall, the frame round it
        m = mm.flat_material('rm_canvas', mm.srgb_to_linear('#2B2622'), rough=0.6)
        me = low.data; me.materials.append(m); slot = len(me.materials) - 1
        bm = bmesh.new(); bm.from_mesh(me)
        uv = bm.loops.layers.uv.active
        vs = [bm.verts.new(c) for c in ((-cw / 2, y, zc - ch / 2), (cw / 2, y, zc - ch / 2), (cw / 2, y, zc + ch / 2), (-cw / 2, y, zc + ch / 2))]
        f = bm.faces.new(vs); f.material_index = slot
        f.normal_update()
        if f.normal.y > 0:
            f.normal_flip()
        for lp in f.loops:
            x, _, z = lp.vert.co
            lp[uv].uv = ((x + cw / 2) / cw, (z - (zc - ch / 2)) / ch)
        bm.to_mesh(me); bm.free()
        mm.socket('SOCKET_Light', (0, lo.y - 0.4, hi.z), coll, aims='down')
        extra = {'canvas': [round(cw, 3), round(ch, 3)], 'canvas_y': round(y, 3), 'canvas_hit': bool(hit)}
    else:
        hit, loc, *_ = bpy.context.scene.ray_cast(dg, Vector((0, 0, hi.z + 1.0)), Vector((0, 0, -1)), distance=3.0)
        top = loc if hit else Vector((0, 0, hi.z))
        mm.socket('SOCKET_Top', tuple(top), coll, holds='document')
        extra = {'top': [round(v, 3) for v in top]}
    band_colliders(low, coll)
    bpy.data.objects.remove(src, do_unlink=True)
    p = mm.export_glb(coll, NAME)
    print('RM_PIECE', NAME, {'tris': mm.tri_count(low), 'dims': [round(hi[i] - lo[i], 3) for i in range(3)], **extra, 'glb': p}, flush=True)


main()
