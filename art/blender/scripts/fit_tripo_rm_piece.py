# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""A Reaction Mass hero piece from a Tripo model: the portrait frame, the hub's pedestal, the alcove's door leaf or a
wall buttress (2026-12-21).

    blender -b --factory-startup -P art/blender/scripts/fit_tripo_rm_piece.py -- <src.glb> frame|pedestal|door|rib [tris] [suffix]

As fit_tripo_bookcase.py's steps (orient: Tripo's front is +X, turned to -Y; decimate; the bake from the Tripo high
mesh to one 1024² basecolor / normal / ORM set, no AO), scaled uniformly:
- frame: 3.0 m tall (the end wall's focal point), hung on a +Y wall (back at y = 0), origin bottom centre of the back. Its canvas is its own part
  (SM_RM_PortraitFrame_T-1), a 3:4 plane in front of the design's empty middle panel, UV 0-1, for the per-character
  RM_Portrait_<Name> materials. SOCKET_Light over its top.
- pedestal: its top at 1.12 m, origin floor centre, the reader on -Y. SOCKET_Top where a ray down the middle meets its
  reading plate (the engraved note's slot).
- door: as SM_Door_D1 (1.19 x 2.39, flattened to 0.08), the hinge edge at x = 0, closing along +X; SOCKET_Hinge.
- rib: Tripo's pilaster segment fitted to 0.3 x 0.36 x 1.5 and stacked four high (6 m), its back on a +Y wall.
Colliders: boxes round three horizontal bands (frame, pedestal), one box (door; the rib's lower 2.6 m). Writes project/assets/models/SM_RM_PortraitFrame_T.glb or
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
TRIS = (int(argv[2]) if len(argv) > 2 else 0) or {'frame': 6000, 'pedestal': 8000, 'door': 3000, 'rib': 2500}[KIND]
FRAME_D = 0.26                       # its depth off the wall, the lamp hood's; the frame's body about half that
FRAME_H = 3.0                        # the end wall's focal point (the lead, sheet 2: "big and spotlit"): 3 m tall
NAME = {'frame': 'SM_RM_PortraitFrame_T', 'pedestal': 'SM_RM_Pedestal_T', 'door': 'SM_RM_Door_D1_T', 'rib': 'SM_RM_WallRib_T'}[KIND]
if len(argv) > 3:
    NAME += argv[3]                 # a texture pass: _Worn, _Clean


def band_colliders(ob, coll, n=3):
    vs = [ob.matrix_world @ v.co for v in ob.data.vertices]
    lo_z, hi_z = min(v.z for v in vs), max(v.z for v in vs)
    for k in range(n):
        z0, z1 = lo_z + (hi_z - lo_z) * k / n, lo_z + (hi_z - lo_z) * (k + 1) / n
        b = [v for v in vs if z0 - 1e-4 <= v.z <= z1 + 1e-4]
        if b:
            mm.collider_box(f'COL_{NAME[3:]}_{k}', (min(v.x for v in b), min(v.y for v in b), z0),
                            (max(v.x for v in b), max(v.y for v in b), z1), coll)


def weld(ob):
    """Tripo's GLB splits its vertices at every UV seam; decimated like that, each seam tears into see-through slits
    (2026-12-21: over half the edges of the first door, pedestal, buttress and frame stood open)."""
    bpy.ops.object.select_all(action='DESELECT'); ob.select_set(True)
    bpy.context.view_layer.objects.active = ob
    if ob.data.has_custom_normals:
        bpy.ops.mesh.customdata_custom_splitnormals_clear()
    bm = bmesh.new(); bm.from_mesh(ob.data)
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-5)
    bmesh.ops.dissolve_degenerate(bm, edges=bm.edges[:], dist=1e-6)
    for f in bm.faces:
        f.smooth = True
    bm.to_mesh(ob.data); bm.free()


def main():
    mm.reset_scene()
    coll = mm.collection(NAME)
    src = F.import_src()
    F.orient(src)
    lo, hi, _ = F.bounds(src)
    if KIND == 'frame':
        s = FRAME_H / (hi.z - lo.z)
        src.data.transform(Matrix.Translation(-Vector(((lo.x + hi.x) / 2, hi.y, lo.z))))   # back at y = 0
    elif KIND == 'pedestal':
        s = 1.12 / (hi.z - lo.z)
        src.data.transform(Matrix.Translation(-Vector(((lo.x + hi.x) / 2, (lo.y + hi.y) / 2, lo.z))))
    if KIND in ('frame', 'pedestal'):
        src.data.transform(Matrix.Scale(s, 4))
    elif KIND == 'door':
        # as SM_Door_D1: 1.19 x 2.39, 0.08 thick (the design flattened), the hinge edge at x = 0, closing along +X
        src.data.transform(Matrix.Translation(-Vector((lo.x, (lo.y + hi.y) / 2, lo.z))))
        src.data.transform(Matrix.Diagonal((1.19 / (hi.x - lo.x), 0.08 / (hi.y - lo.y), 2.39 / (hi.z - lo.z), 1.0)))
    else:
        # a pilaster segment, 0.3 wide x 0.36 out x 1.5 tall, its back on the wall (y = 0); four stack to 6 m below
        src.data.transform(Matrix.Translation(-Vector(((lo.x + hi.x) / 2, hi.y, lo.z))))
        src.data.transform(Matrix.Diagonal((0.3 / (hi.x - lo.x), 0.36 / (hi.y - lo.y), 1.5 / (hi.z - lo.z), 1.0)))
    src.data.update()
    low = src.copy(); low.data = src.data.copy(); low.name = NAME
    coll.objects.link(low)
    weld(low)
    F.decimate(low, TRIS)
    low.data.materials.clear()
    low.data.materials.append(bpy.data.materials.new('_ShellSlot'))
    for p in low.data.polygons:
        p.material_index = 0
    F.bake_from(src, low, NAME)
    if KIND == 'frame':                  # flattened against the wall once baked (Tripo's frame stood 0.4-0.8 m out, a cabinet's
        lo2, hi2, _ = F.bounds(low)      # depth: fp-tests, 2026-12-21, its colliders cost the walk 31 places in Reaction Mass;
        low.data.transform(Matrix.Diagonal((1.0, FRAME_D / (hi2.y - lo2.y), 1.0, 1.0)))   # flattened before, the bake smeared)
        low.data.update()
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
        mm.socket('SOCKET_Light', (0, lo.y - 0.4, hi.z), coll, aims='down', colour='#FFC27A', note='a warm spot from above')
        extra = {'canvas': [round(cw, 3), round(ch, 3)], 'canvas_y': round(y, 3), 'canvas_hit': bool(hit)}
    elif KIND == 'door':
        mm.collider_box(f'COL_{NAME[3:]}', (0, lo.y, 0), (hi.x, hi.y, hi.z), coll)
        mm.socket('SOCKET_Hinge', (0, 0, 0), coll, axis='z', opening='D1', swing_deg=100)
    elif KIND == 'rib':
        bm = bmesh.new(); bm.from_mesh(low.data)                # stack the baked segment four high (same UVs)
        seg = bm.verts[:] + bm.edges[:] + bm.faces[:]
        for k in range(1, 4):
            dup = bmesh.ops.duplicate(bm, geom=seg)
            bmesh.ops.translate(bm, verts=[g for g in dup['geom'] if isinstance(g, bmesh.types.BMVert)], vec=(0, 0, 1.5 * k))
        bm.to_mesh(low.data); bm.free()
        lo, hi, _ = F.bounds(low)
        mm.collider_box(f'COL_{NAME[3:]}', (lo.x, lo.y, 0), (hi.x, 0, 2.6), coll)
        for k in range(4):                                       # the amber lamp near each segment's top: a warm sconce
            mm.socket(f'SOCKET_Lamp{k}', (0, lo.y - 0.05, 1.5 * k + 1.3), coll, colour='#FFA64D', note='warm sconce')
    else:
        hit, loc, *_ = bpy.context.scene.ray_cast(dg, Vector((0, 0, hi.z + 1.0)), Vector((0, 0, -1)), distance=3.0)
        top = loc if hit else Vector((0, 0, hi.z))
        mm.socket('SOCKET_Top', tuple(top), coll, holds='document')
        extra = {'top': [round(v, 3) for v in top]}
    if KIND in ('frame', 'pedestal'):
        band_colliders(low, coll)
    bpy.data.objects.remove(src, do_unlink=True)
    p = mm.export_glb(coll, NAME)
    print('RM_PIECE', NAME, {'tris': mm.tri_count(low), 'dims': [round(hi[i] - lo[i], 3) for i in range(3)], **extra, 'glb': p}, flush=True)


main()
