# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""The keeper's bedroom (writing/rooms.md § 32, `bedroom`): a lived-in room,
a mess but less of one, with the bed where sleeping passes eight hours, the
keeper's own shelf, and the box room's swappable furnishings.

Swappable pieces are separate meshes sharing a socket, one glb per variant,
listed in art/layouts/bedroom_variants.json (slot -> variants -> default);
game core decides how many slots the player may change. Variants follow
writing's `the-box-room-list`:

  bedspread   SM_Bedspread_Patchwork (default), SM_Bedspread_Honeycomb
  blanket     SM_Bed_Blanket_Blue, SM_Bed_Blanket_Grey (on the bed); folded
              in the chest: SM_Blanket_Folded_Blue / _Grey
  curtains    SM_WindowCurtains_Blue (default), _Chintz, _Linen; SM_WindowCurtains_Heap (down, the mess)
  rug         SM_Rug_Rag, SM_Rug_Turkey (none by default)
  jug         SM_JugBasin_White (default), SM_JugBasin_Willow
  lamp        SM_Lamp_PaperShade (default; keepsake lamps join later)
  picture     SM_Picture_Harbour, SM_Picture_Owl (two wall decor slots)
  footstool / bed-steps: SM_Footstool, SM_BedSteps (optional pieces)

Fixed pieces: SM_Bed_Keeper (+ SM_Bed_Sheet, SM_Pillow), SM_Bedclothes_Tumbled
(the mess), SM_BlanketChest (+ _Lid), SM_Washstand (+ SM_Washstand_Drawer),
SM_Grate_Small, SM_ReadingChair, SM_SideTable, SM_WindowSeat, SM_KeeperShelf_4m
(14 slots; three make the 42), SM_Door_Low (the box room), SM_DoorPlate_Keeper,
SM_Ceiling_Slope_4m, SM_BoxRoom_Heap.

The room is one floor now (writing's rooms.md § 32, 2026-11-26; blockout.bedroom()): no box
room, alcove or long shelf, so the layout uses SM_KeepsakeShelf (four places), SM_BedsideShelf
(the documents), SM_Nightstand (SOCKET_Candle) and SM_Wardrobe (the peg rail beside it). The
box-room, slope and keeper's-shelf pieces stay in the kit unused.

    import build_bedroom as bd; bd.main()
"""
import json
import math
import os

import bmesh
import bpy
from mathutils import Matrix, Vector

import mm_common as mm
import build_bigrooms as bb
import build_portal_classes as pc

TEX = os.path.join(mm.ART, 'textures', 'props')
# material slots
(WOOD, OAK, PLASTER, BRASS, IRON, STONE, LINEN, TICKING, CLOTH, PAPER, MARBLE, CERAMIC,
 PATCH, HONEY, BLUEVEL, CHINTZ, LINENC, TURKEY, RAG, WILLOW, BLBLUE, BLGREY, EMBER, GLASSW, PICT_H, PICT_O, PLATE,
 Q_INDIGO, Q_TARTAN, Q_LINEN, V_MOSS, V_RUST, V_STORM, R_INDIGO, R_RUSH) = range(35)
# the keeper's things (game core's items: nightshirt, cardigan, slippers, candlestick, hearth brush, sea-glass)
(KNIT, FELT, SOLE, BRISTLE, SEAGLASS, WAX) = range(35, 41)


def img_material(key, file, tile_m, rough=0.9):
    k = f'MM_{key}'
    if k in bpy.data.materials:
        return bpy.data.materials[k]
    m = bpy.data.materials.new(k)
    m.use_nodes = True
    nt = m.node_tree
    n = nt.nodes.new('ShaderNodeTexImage')
    n.image = bpy.data.images.load(os.path.join(TEX, file), check_existing=True)
    uv = nt.nodes.new('ShaderNodeUVMap'); uv.uv_map = 'UVMap'
    nt.links.new(uv.outputs['UV'], n.inputs['Vector'])
    b = nt.nodes['Principled BSDF']
    nt.links.new(n.outputs['Color'], b.inputs['Base Color'])
    b.inputs['Roughness'].default_value = rough
    m['mm_tile_m'] = tile_m
    return m


def materials():
    f = lambda n, c, r=0.8, me=0.0, **kw: mm.flat_material(n, mm.srgb_to_linear(c), rough=r, metal=me, **kw)
    return [mm.tiling_material('wood_dark'), mm.tiling_material('oak_shelf'), mm.tiling_material('plaster'),
            mm.tiling_material('brass'), f('iron_black', '#2A2826', 0.6, 0.7), mm.tiling_material('stone_floor'),
            mm.tiling_material('linen_weave'), f('mattress_ticking', '#CFC6B2', 0.95), mm.tiling_material('cloth'),
            f('paper_shade', '#EADFC4', 0.9, emission=mm.srgb_to_linear('#F2C27A'), strength=0.0),
            f('marble_white', '#E4E0D8', 0.35), f('ceramic_white', '#F2F0EA', 0.25),
            img_material('bedroom_patchwork', 'bedroom_patchwork.png', 1.2),
            img_material('bedroom_honeycomb', 'bedroom_honeycomb.png', 0.5),
            img_material('bedroom_bluevelvet', 'bedroom_bluevelvet.png', 1.0),
            img_material('bedroom_chintz', 'bedroom_chintz.png', 0.6),
            img_material('bedroom_linen', 'bedroom_linen.png', 0.5),
            img_material('bedroom_turkey', 'bedroom_turkey.png', 1.0),
            img_material('bedroom_ragrug', 'bedroom_ragrug.png', 1.0),
            img_material('bedroom_willow', 'bedroom_willow.png', 0.4, rough=0.25),
            img_material('bedroom_blanket_blue', 'bedroom_blanket_blue.png', 1.0),
            img_material('bedroom_blanket_grey', 'bedroom_blanket_grey.png', 1.0),
            f('ember_low', '#3A1E12', 0.9, emission=mm.srgb_to_linear('#FF6A2A'), strength=0.0),
            f('glass_window', '#9DB4BE', 0.1),
            img_material('bedroom_picture_harbour', 'bedroom_picture_harbour.png', 1.0, rough=0.6),
            img_material('bedroom_picture_owl', 'bedroom_picture_owl.png', 1.0, rough=0.6),
            img_material('bedroom_doorplate', 'bedroom_doorplate.png', 1.0, rough=0.35),
            # writing's furnishings list (rooms.md § 32): quilts, curtains, rugs
            img_material('bedroom_quilt_indigo', 'bedroom_quilt_indigo.png', 0.6),
            img_material('bedroom_quilt_tartan', 'bedroom_quilt_tartan.png', 0.7),
            img_material('bedroom_quilt_linen', 'bedroom_quilt_linen.png', 0.6),
            img_material('bedroom_velvet_moss', 'bedroom_velvet_moss.png', 1.0),
            img_material('bedroom_velvet_rust', 'bedroom_velvet_rust.png', 1.0),
            img_material('bedroom_velvet_storm', 'bedroom_velvet_storm.png', 1.0),
            img_material('bedroom_rug_indigo', 'bedroom_rug_indigo.png', 1.0),
            img_material('bedroom_rug_rush', 'bedroom_rug_rush.png', 1.0),
            f('knit_heather', '#8C7A68', 0.98), f('felt_maroon', '#6B2A2E', 0.95), f('sole_leather', '#3A2A22', 0.7),
            f('bristle', '#5A4632', 0.9), f('sea_glass', '#8FC4A6', 0.55), f('wax_candle', '#EFE6CF', 0.6)]


def finish(name, bm, coll, smooth_angle=35, planar=()):
    """planar: material slots whose faces get a 0..1 planar UV over the piece's
    XY (rugs, pictures, the door plate) instead of world tiling."""
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-5)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    ob = mm.new_object(name, bm, coll, materials())
    mm.box_uv(ob, grain={WOOD: 'long', OAK: 'long'})
    if planar:
        me = ob.data
        uvl = me.uv_layers['UVMap']
        for slot, (ax_u, ax_v) in planar:
            vs = [me.vertices[i].co for p in me.polygons if p.material_index == slot for i in p.vertices]
            if not vs:
                continue
            lo = [min(v[k] for v in vs) for k in range(3)]
            hi = [max(v[k] for v in vs) for k in range(3)]
            for p in me.polygons:
                if p.material_index != slot:
                    continue
                for li in p.loop_indices:
                    v = me.vertices[me.loops[li].vertex_index].co
                    uvl.data[li].uv = ((v[ax_u] - lo[ax_u]) / max(1e-6, hi[ax_u] - lo[ax_u]),
                                       (v[ax_v] - lo[ax_v]) / max(1e-6, hi[ax_v] - lo[ax_v]))
    with bpy.context.temp_override(object=ob, active_object=ob, selected_objects=[ob], selected_editable_objects=[ob]):
        bpy.ops.object.shade_smooth_by_angle(angle=math.radians(smooth_angle))
    return ob


def lathe_at(bm, prof, seg, mat, at, rot=None):
    before = set(bm.verts)
    mm.add_lathe(bm, prof, seg, mat)
    m = Matrix.Translation(at) @ (rot or Matrix())
    bb.xf(bm, before, m)


def soft_box(bm, lo, hi, mat, r=0.03):
    """A box with chamfered vertical edges (cushions, mattress, pillow)."""
    mm.add_box(bm, (lo[0] + r, lo[1], lo[2]), (hi[0] - r, hi[1], hi[2]), mat)
    mm.add_box(bm, (lo[0], lo[1] + r, lo[2] + r * 0.5), (hi[0], hi[1] - r, hi[2] - r * 0.5), mat)


# ----------------------------------------------------------------- bed --
BW, BL, BH = 1.45, 2.05, 0.78         # bed width, length, mattress top (a high old bed)


def build_bed(coll):
    """High old bed: carved headboard (an arched crest with a rosette), turned
    posts, footboard, slatted frame, a thick mattress in ticking. Origin at the
    floor centre under the mattress; head at +Y."""
    bm = bmesh.new()
    for sx in (-1, 1):
        for sy, top in ((1, 1.75), (-1, 1.15)):                                   # posts
            x, y = sx * (BW / 2 + 0.03), sy * (BL / 2 + 0.03)
            lathe_at(bm, [(0.05, 0.0), (0.045, 0.2), (0.035, 0.35), (0.05, 0.5), (0.035, top - 0.12),
                          (0.05, top - 0.08), (0.02, top)], 10, WOOD, (x, y, 0))
    mm.add_box(bm, (-BW / 2, BL / 2 - 0.01, 0.45), (BW / 2, BL / 2 + 0.05, 1.45), WOOD)                   # headboard
    bb.hull(bm, [Vector((x, y, z)) for x, z in ((-BW / 2, 1.45), (BW / 2, 1.45), (-0.4, 1.66), (0.4, 1.66), (0, 1.7))
                 for y in (BL / 2 - 0.01, BL / 2 + 0.05)], WOOD)                                        # arched crest
    lathe_at(bm, [(0.001, 0.0), (0.11, 0.0), (0.12, 0.02), (0.08, 0.05), (0.001, 0.06)], 16, OAK,
             (0, BL / 2 - 0.012, 1.25), Matrix.Rotation(math.radians(90), 4, 'X'))                     # rosette
    for k in range(5):                                                                                  # panel mouldings
        x = -BW / 2 + 0.15 + (BW - 0.3) * k / 4
        mm.add_box(bm, (x - 0.02, BL / 2 - 0.03, 0.55), (x + 0.02, BL / 2 - 0.01, 1.35), OAK)
    mm.add_box(bm, (-BW / 2, -BL / 2 - 0.05, 0.4), (BW / 2, -BL / 2 + 0.01, 1.0), WOOD)                   # footboard
    for sx in (-1, 1):                                                                                  # rails
        mm.add_box(bm, (sx * BW / 2 - 0.03, -BL / 2, 0.38), (sx * BW / 2 + 0.03, BL / 2, 0.55), WOOD)
    soft_box(bm, (-BW / 2 + 0.03, -BL / 2 + 0.03, 0.55), (BW / 2 - 0.03, BL / 2 - 0.06, BH), TICKING, r=0.06)
    ob = finish('SM_Bed_Keeper', bm, coll)
    mm.collider_box('COL_Bed_Keeper', (-BW / 2 - 0.08, -BL / 2 - 0.08, 0), (BW / 2 + 0.08, BL / 2 + 0.08, BH), coll)
    mm.collider_box('COL_Bed_Keeper_Head', (-BW / 2, BL / 2 - 0.01, BH), (BW / 2, BL / 2 + 0.05, 1.7), coll)
    mm.socket('SOCKET_Sheet', (0, 0, BH), coll, holds='SM_Bed_Sheet', step=1, puzzle='keepers-bedroom.made')
    mm.socket('SOCKET_Blanket', (0, 0, BH), coll, holds='SM_Bed_Blanket_Blue|SM_Bed_Blanket_Grey', step=2)
    mm.socket('SOCKET_Pillow', (0, BL / 2 - 0.35, BH), coll, holds='SM_Pillow', step=3)
    mm.socket('SOCKET_Bedspread', (0, 0, BH), coll, holds='SM_Bedspread_*', slot='bedspread', cosmetic=True)
    mm.socket('SOCKET_CatPillow', (0.18, BL / 2 - 0.35, BH + 0.14), coll, holds='SM_Plush_Calico', step=4,
              note='the cat back on the pillow, where it was; Novel wakes here')
    mm.socket('SOCKET_CatFoot', (0, -BL / 2 + 0.3, BH + 0.05), coll, use='novel_sleeps', note='a woken one sleeps at the foot of the bed')
    mm.socket('SOCKET_Sleep', (0, 0.1, BH + 0.1), coll, use='sleep', hours=8, facing='+y')
    return ob


# The bedding fits the four-poster, SM_KeepersBedroomFourPosterBed (art-themed's Tripo bed of abf2a59d), which takes the
# old bed's place in round 43. fit_four_poster.py turns it head to +Y like SM_Bed_Keeper and gives it the old bed's
# sockets. Its mattress, measured by raycast after the turn: x +-0.65, y -0.75 (foot) to +0.72 (the headboard's carving; its rails are at 0.79), the top
# 0.78 at the foot rising to 0.84 at the head (z here is its crown, over the lumps). The side rails stand out to x +-0.72 below z 0.55, the foot rail to
# y -0.84 below z 0.6, and the corner posts and their tied drapes take the mattress' four corners (|x| > 0.5 beyond |y| 0.58; the posts' feet reach in to |y| 0.5), so
# the covers are notched there, the skirts stop above the rails, the side skirts run between the posts and the foot
# skirt between the foot posts. Modelled in the bed's own space (origin
# on the floor under the bed), as before: game core draws them from the bed's origin.
MAT = dict(hx=0.65, y0=-0.75, y1=0.72, z=0.812, rise=0.04, yc=0.02, rail_z=0.62, foot_rail_z=0.69, post_y=0.58, post_x=0.5, skirt_y=0.48)


def mattress_z(y):
    """The four-poster's mattress top at y (it rises toward the head)."""
    return MAT['z'] + MAT['rise'] * (y - MAT['yc'])


def bedding_cover(bm, hx, y0, y1, lift, hang_to, mat, folds=4.0, thick=0.025):
    """A cover on the four-poster's mattress: a top from y0 (the foot) to y1, half-width hx, `lift` above the mattress
    and following its rise; soft-folded skirts down the long sides and across the foot, hanging to `hang_to` (never
    below the rails), the side skirts short of the corner posts and the foot skirt between the foot posts."""
    before = set(bm.verts)
    ztop = MAT['z'] + lift                       # built level, then sheared onto the mattress' rise
    py, fx = MAT['post_y'], min(hx, MAT['post_x'])
    mm.add_box(bm, (-hx, max(y0, -py), ztop), (hx, min(y1, py), ztop + thick), mat)       # full width between the posts
    if y0 < -py:
        mm.add_box(bm, (-fx, y0, ztop), (fx, -py, ztop + thick), mat)                     # between the foot posts
    if y1 > py:
        mm.add_box(bm, (-fx, py, ztop), (fx, y1, ztop + thick), mat)                      # between the head posts
    sy0, sy1 = max(y0, -MAT['skirt_y']), min(y1, MAT['skirt_y'])
    zs = max(hang_to, MAT['rail_z'])
    for sx in (-1, 1):                                                         # the long sides
        b = set(bm.verts)
        pc.folded_sheet(bm, sy0, sy1, zs, ztop + thick, 0.0, 0.02, folds * (sy1 - sy0) / 1.5, mat, cols=20, rows=3, thick=thick)
        bb.xf(bm, b, Matrix.Translation((sx * (hx + 0.03), 0, 0)) @ Matrix.Rotation(math.radians(90), 4, 'Z'))
    b = set(bm.verts)                                                          # the foot
    pc.folded_sheet(bm, -fx, fx, max(hang_to, MAT['foot_rail_z']), ztop + thick, 0.0, 0.02, folds * 0.7 * fx / 0.65, mat,
                    cols=16, rows=3, thick=thick)
    bb.xf(bm, b, Matrix.Translation((0, y0 - 0.035, 0)))
    for v in bb.new_verts(bm, before):
        v.co.z += MAT['rise'] * (v.co.y - MAT['yc'])


def build_sheet(coll):
    bm = bmesh.new()
    bedding_cover(bm, MAT['hx'] + 0.005, MAT['y0'] - 0.01, MAT['y1'] - 0.02, 0.012, 0.68, LINEN, folds=3)
    b = set(bm.verts)                                                          # turned down, below the pillows
    mm.add_box(bm, (-MAT['hx'] + 0.01, MAT['y1'] - 0.62, MAT['z'] + 0.04), (MAT['hx'] - 0.01, MAT['y1'] - 0.4, MAT['z'] + 0.06), LINEN)
    for v in bb.new_verts(bm, b):
        v.co.z += MAT['rise'] * (v.co.y - MAT['yc'])
    ob = finish('SM_Bed_Sheet', bm, coll, smooth_angle=60)
    return ob


def build_blanket(coll, colour):
    mat = BLBLUE if colour == 'Blue' else BLGREY
    bm = bmesh.new()
    bedding_cover(bm, MAT['hx'] + 0.015, MAT['y0'] - 0.02, MAT['y1'] - 0.54, 0.035, 0.62, mat, folds=3.5)
    ob = finish(f'SM_Bed_Blanket_{colour}', bm, coll, smooth_angle=60)
    return ob


def build_bedspread(coll, kind):
    mat = {'Patchwork': PATCH, 'Honeycomb': HONEY, 'Indigo': Q_INDIGO, 'Tartan': Q_TARTAN, 'Linen': Q_LINEN}[kind]
    bm = bmesh.new()
    bedding_cover(bm, MAT['hx'] + 0.025, MAT['y0'] - 0.03, MAT['y1'] - 0.45, 0.06, 0.56, mat, folds=4.5)
    ob = finish(f'SM_Bedspread_{kind}', bm, coll, smooth_angle=60)
    mm.socket('SOCKET_Variant', (0, 0, 0), coll, slot='bedspread', variant=kind.lower())
    return ob


def build_pillow(coll):
    """A plump pillow in woven linen: a squared-off cushion shape (a superellipsoid, soft at the
    corners and puffed in the middle) with a piped seam round its edge. Origin on the floor at its
    middle; 0.7 x 0.44 x 0.15."""
    A, B, C, e, ez = 0.35, 0.22, 0.075, 0.3, 0.75
    bm = bmesh.new()
    before = set(bm.verts)
    bmesh.ops.create_uvsphere(bm, u_segments=40, v_segments=20, radius=1.0)
    sgn = lambda v: 1.0 if v >= 0 else -1.0
    for v in bb.new_verts(bm, before):
        x, y, z = v.co
        r = math.hypot(x, y)
        px, py = sgn(x) * abs(x) ** e, sgn(y) * abs(y) ** e
        pz = sgn(z) * abs(z) ** ez * (0.55 + 0.45 * (1 - min(1.0, r)) ** 0.5)       # flatter toward the edge
        v.co = Vector((px * A, py * B, pz * C + C))
    for f in bm.faces:
        f.material_index = LINEN
    pts = []
    for k in range(65):                                                               # the piping round the edge
        t = math.tau * k / 64
        c, s_ = math.cos(t), math.sin(t)
        pts.append(Vector((sgn(c) * abs(c) ** e * A, sgn(s_) * abs(s_) ** e * B, C)))
    for p0, p1 in zip(pts, pts[1:]):
        mm.add_cylinder_between(bm, p0, p1, 0.004, 6, LINEN, caps=False)
    ob = finish('SM_Pillow', bm, coll, smooth_angle=80)
    mm.collider_box('COL_Pillow', (-A, -B, 0), (A, B, 2 * C), coll)
    mm.socket('SOCKET_Grip', (0, 0, 2 * C), coll, held=True)
    return ob


def build_tumbled(coll):
    """The mess: the bedclothes pulled off onto the floor in a heap (sheet and
    the patchwork), origin on the floor at the heap's centre."""
    bm = bmesh.new()
    import random
    rng = random.Random(32)
    for k in range(9):
        mat = (LINEN, PATCH, BLBLUE)[k % 3]
        cx, cy = rng.uniform(-0.5, 0.5), rng.uniform(-0.35, 0.35)
        sx, sy, sz = rng.uniform(0.35, 0.7), rng.uniform(0.25, 0.5), rng.uniform(0.08, 0.2)
        before = set(bm.verts)
        bmesh.ops.create_icosphere(bm, subdivisions=2, radius=1.0)
        for v in [v for v in bm.verts if v not in before]:
            v.co = Vector((cx + v.co.x * sx, cy + v.co.y * sy, max(0.0, v.co.z * sz + sz * 0.6)))
        for f in bm.faces:
            if all(v not in before for v in f.verts):
                f.material_index = mat
    ob = finish('SM_Bedclothes_Tumbled', bm, coll, smooth_angle=80)
    mm.collider_box('COL_Bedclothes_Tumbled', (-1.0, -0.7, 0), (1.0, 0.7, 0.3), coll, shape='box')
    mm.socket('SOCKET_Grip', (0, 0, 0.2), coll, held=False, use='take_bedclothes', puzzle='keepers-bedroom.made')
    return ob


# --------------------------------------------------------------- chest --
def build_chest(coll):
    W, D, H = 1.1, 0.5, 0.48
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2, -D / 2, 0.06), (W / 2, D / 2, H), WOOD)
    mm.add_box(bm, (-W / 2 - 0.02, -D / 2 - 0.02, 0), (W / 2 + 0.02, D / 2 + 0.02, 0.06), OAK)
    for x in (-W / 2 + 0.1, W / 2 - 0.1):                                       # iron bands
        mm.add_box(bm, (x - 0.025, -D / 2 - 0.006, 0.06), (x + 0.025, D / 2 + 0.006, H), IRON)
    mm.add_box(bm, (-0.05, -D / 2 - 0.01, H - 0.12), (0.05, -D / 2, H - 0.03), BRASS)
    ob = finish('SM_BlanketChest', bm, coll)
    mm.collider_box('COL_BlanketChest', (-W / 2, -D / 2, 0), (W / 2, D / 2, H), coll)
    mm.socket('SOCKET_Lid', (0, D / 2, H), coll, holds='SM_BlanketChest_Lid', axis='x', swing_deg=-100)
    mm.socket('SOCKET_Inside', (0, 0, 0.1), coll, holds='SM_Blanket_Folded_Blue,SM_Blanket_Folded_Grey', note='the blankets')
    return ob


def build_chest_lid(coll):
    W, D = 1.1, 0.5
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2 - 0.015, -D - 0.015, 0), (W / 2 + 0.015, 0.0, 0.05), WOOD)
    for x in (-W / 2 + 0.1, W / 2 - 0.1):
        mm.add_box(bm, (x - 0.025, -D - 0.02, 0.05), (x + 0.025, 0.0, 0.056), IRON)
    ob = finish('SM_BlanketChest_Lid', bm, coll)
    mm.collider_box('COL_BlanketChest_Lid', (-W / 2, -D, 0), (W / 2, 0, 0.05), coll)
    mm.socket('SOCKET_Hinge', (0, 0, 0), coll, axis='x')
    return ob


def build_folded_blanket(coll, colour):
    mat = BLBLUE if colour == 'Blue' else BLGREY
    bm = bmesh.new()
    for k in range(4):
        soft_box(bm, (-0.42 + k * 0.004, -0.2, k * 0.035), (0.42 - k * 0.004, 0.2, k * 0.035 + 0.034), mat, r=0.02)
    ob = finish(f'SM_Blanket_Folded_{colour}', bm, coll, smooth_angle=70)
    mm.collider_box(f'COL_Blanket_Folded_{colour}', (-0.42, -0.2, 0), (0.42, 0.2, 0.14), coll)
    mm.socket('SOCKET_Grip', (0, 0, 0.14), coll, held=True, item=f'blanket-{colour.lower()}')
    return ob


# ----------------------------------------------------------- washstand --
def build_washstand(coll):
    W, D, H = 0.9, 0.48, 0.8
    bm = bmesh.new()
    for sx in (-1, 1):
        for sy in (-1, 1):
            mm.add_box(bm, (sx * (W / 2 - 0.02) - 0.025, sy * (D / 2 - 0.02) - 0.025, 0), (sx * (W / 2 - 0.02) + 0.025, sy * (D / 2 - 0.02) + 0.025, H - 0.03), WOOD)
    mm.add_box(bm, (-W / 2, -D / 2 + 0.02, H - 0.25), (W / 2, D / 2, H - 0.03), WOOD)          # drawer carcase
    mm.add_box(bm, (-W / 2, -D / 2 + 0.02, 0.12), (W / 2, D / 2, 0.15), WOOD)                   # pot shelf
    mm.add_box(bm, (-W / 2 - 0.02, -D / 2 - 0.02, H - 0.03), (W / 2 + 0.02, D / 2 + 0.02, H), MARBLE)
    mm.add_box(bm, (-W / 2 - 0.02, D / 2 - 0.02, H), (W / 2 + 0.02, D / 2 + 0.02, H + 0.2), MARBLE)   # splashback
    ob = finish('SM_Washstand', bm, coll)
    mm.collider_box('COL_Washstand', (-W / 2, -D / 2, 0), (W / 2, D / 2, H), coll)
    for i, x in enumerate((-W / 4, W / 4)):
        mm.socket(f'SOCKET_Drawer_{i + 1}', (x, -D / 2 + 0.02, H - 0.245), coll, holds='SM_Washstand_Drawer', axis='y',
                  slide_m=0.3, mess_open_m=0.22)
    mm.socket('SOCKET_JugBasin', (0, 0.02, H), coll, holds='SM_JugBasin_*', slot='jug', note='legacy: the pair as one')
    mm.socket('SOCKET_Basin', (-0.08, 0.02, H), coll, holds='SM_Basin_*', item='keepers-bedroom.basin')
    mm.socket('SOCKET_Jug', (0.24, 0.04, H), coll, holds='SM_Jug_*', item='keepers-bedroom.jug')
    mm.socket('SOCKET_Card', (0.3, 0.12, H), coll, holds='SM_Doc_AiredOnTheSecond', home_slot='bedroom.washstand',
              note='propped against the jug')
    return ob


def build_drawer(coll):
    w, d, h = 0.4, 0.42, 0.2
    bm = bmesh.new()
    mm.add_box(bm, (-w / 2, 0, 0), (w / 2, d, 0.012), WOOD)
    for x0, x1, y0, y1 in ((-w / 2, w / 2, 0, 0.02), (-w / 2, w / 2, d - 0.012, d), (-w / 2, -w / 2 + 0.012, 0, d), (w / 2 - 0.012, w / 2, 0, d)):
        mm.add_box(bm, (x0, y0, 0), (x1, y1, h), WOOD)
    lathe_at(bm, [(0.001, 0.0), (0.016, 0.0), (0.02, 0.015), (0.001, 0.025)], 8, BRASS, (0, 0, h / 2),
             Matrix.Rotation(math.radians(90), 4, 'X'))
    ob = finish('SM_Washstand_Drawer', bm, coll)
    mm.collider_box('COL_Washstand_Drawer', (-w / 2, 0, 0), (w / 2, d, h), coll)
    mm.socket('SOCKET_Pull', (0, -0.02, h / 2), coll, use='grab')
    return ob


def build_jugbasin(coll, kind):
    mat = CERAMIC if kind == 'White' else WILLOW
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.001, 0.0), (0.1, 0.0), (0.18, 0.06), (0.2, 0.1), (0.19, 0.1), (0.16, 0.06), (0.001, 0.02)], 24, mat)
    jug = [(0.001, 0.0), (0.07, 0.0), (0.1, 0.06), (0.105, 0.14), (0.07, 0.22), (0.06, 0.28), (0.075, 0.31), (0.07, 0.31), (0.055, 0.28)]
    lathe_at(bm, jug, 20, mat, (0, 0, 0.02))
    for k in range(8):                                                                    # handle
        a0, a1 = math.pi * k / 8 - math.pi / 2, math.pi * (k + 1) / 8 - math.pi / 2
        p0 = (-0.1 - 0.07 * math.cos(a0) + 0.02, 0, 0.17 + 0.08 * math.sin(a0))
        p1 = (-0.1 - 0.07 * math.cos(a1) + 0.02, 0, 0.17 + 0.08 * math.sin(a1))
        mm.add_cylinder_between(bm, p0, p1, 0.012, 6, mat, caps=False)
    ob = finish(f'SM_JugBasin_{kind}', bm, coll, smooth_angle=50)
    mm.collider_box(f'COL_JugBasin_{kind}', (-0.2, -0.2, 0), (0.2, 0.2, 0.33), coll)
    mm.socket('SOCKET_Variant', (0, 0, 0), coll, slot='jug', variant=kind.lower())
    return ob


JUG = [(0.001, 0.0), (0.07, 0.0), (0.1, 0.06), (0.105, 0.14), (0.07, 0.22), (0.06, 0.28), (0.075, 0.31), (0.07, 0.31), (0.055, 0.28)]


def build_jug(coll, kind):
    """The water jug alone (an item: keepers-bedroom.jug). Origin at its foot."""
    mat = CERAMIC if kind == 'White' else WILLOW
    bm = bmesh.new()
    mm.add_lathe(bm, JUG, 20, mat)
    for k in range(8):                                                                    # handle
        a0, a1 = math.pi * k / 8 - math.pi / 2, math.pi * (k + 1) / 8 - math.pi / 2
        p0 = (-0.1 - 0.07 * math.cos(a0) + 0.02, 0, 0.15 + 0.08 * math.sin(a0))
        p1 = (-0.1 - 0.07 * math.cos(a1) + 0.02, 0, 0.15 + 0.08 * math.sin(a1))
        mm.add_cylinder_between(bm, p0, p1, 0.012, 6, mat, caps=False)
    ob = finish(f'SM_Jug_{kind}', bm, coll, smooth_angle=50)
    mm.collider_box(f'COL_Jug_{kind}', (-0.16, -0.1, 0), (0.1, 0.1, 0.31), coll)
    mm.socket('SOCKET_Grip', (-0.15, 0, 0.16), coll, held=True)
    mm.socket('SOCKET_Variant', (0, 0, 0), coll, slot='jug', variant=kind.lower())
    return ob


def build_basin(coll, kind):
    """The wash basin alone (an item: keepers-bedroom.basin). Origin at its foot."""
    mat = CERAMIC if kind == 'White' else WILLOW
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.001, 0.0), (0.1, 0.0), (0.18, 0.06), (0.2, 0.1), (0.19, 0.1), (0.16, 0.06), (0.001, 0.02)], 24, mat)
    ob = finish(f'SM_Basin_{kind}', bm, coll, smooth_angle=50)
    mm.collider_box(f'COL_Basin_{kind}', (-0.2, -0.2, 0), (0.2, 0.2, 0.1), coll)
    mm.socket('SOCKET_Grip', (0.19, 0, 0.09), coll, held=True)
    mm.socket('SOCKET_Variant', (0, 0, 0), coll, slot='basin', variant=kind.lower())
    return ob


def build_peg_rail(coll):
    """The wardrobe pegs: an oak rail with three turned pegs, screwed to the wall by the door.
    Origin at the rail's back centre, on the wall; the pegs stand out along -Y. Hang it with
    its origin at 1.6 m."""
    L = 0.9
    bm = bmesh.new()
    mm.add_box(bm, (-L / 2, -0.03, -0.05), (L / 2, 0.0, 0.05), OAK)
    for i, x in enumerate((-0.3, 0.0, 0.3)):
        lathe_at(bm, [(0.001, 0.0), (0.018, 0.0), (0.014, 0.05), (0.012, 0.08), (0.022, 0.095), (0.016, 0.11), (0.001, 0.11)], 10, OAK,
                 (x, -0.03, 0.0), Matrix.Rotation(math.radians(90 - 12), 4, 'X'))
        mm.socket(f'SOCKET_Peg_{i + 1}', (x, -0.13, 0.025), coll, hangs='clothes')
    ob = finish('SM_PegRail', bm, coll, smooth_angle=50)
    mm.collider_box('COL_PegRail', (-L / 2, -0.03, -0.05), (L / 2, 0.0, 0.05), coll)
    return ob


# --------------------------------------------------------------- hearth --
def build_grate(coll):
    """A small iron grate with a fender, in a plain stone surround with a
    narrow mantel shelf; against a wall (back on +Y)."""
    bm = bmesh.new()
    W = 1.3
    mm.add_box(bm, (-W / 2, 0.0, 0), (-W / 2 + 0.22, 0.25, 1.1), STONE)
    mm.add_box(bm, (W / 2 - 0.22, 0.0, 0), (W / 2, 0.25, 1.1), STONE)
    mm.add_box(bm, (-W / 2, 0.0, 0.85), (W / 2, 0.25, 1.1), STONE)
    mm.add_box(bm, (-W / 2 - 0.06, -0.05, 1.1), (W / 2 + 0.06, 0.25, 1.15), WOOD)              # mantel
    mm.add_box(bm, (-W / 2 + 0.22, 0.2, 0), (W / 2 - 0.22, 0.25, 0.85), IRON)                   # fireback
    mm.add_box(bm, (-W / 2 - 0.1, -0.45, 0), (W / 2 + 0.1, 0.0, 0.02), STONE)                   # hearthstone
    for k in range(5):                                                                          # grate bars
        z = 0.16 + k * 0.05
        mm.add_box(bm, (-0.3, -0.02 - k * 0.0, z), (0.3, 0.0, z + 0.015), IRON)
    mm.add_box(bm, (-0.3, -0.02, 0.12), (0.3, 0.2, 0.15), IRON)
    mm.add_box(bm, (-0.28, 0.0, 0.15), (0.28, 0.18, 0.2), EMBER)                                # coals (glow when lit)
    for x in (-0.3, 0.3):
        mm.add_box(bm, (x - 0.02, -0.04, 0), (x + 0.02, 0.0, 0.42), IRON)
    for k in range(9):                                                                          # the fender, a low brass rail
        x0, x1 = -0.62 + 1.24 * k / 9, -0.62 + 1.24 * (k + 1) / 9
        mm.add_cylinder_between(bm, (x0, -0.42, 0.14), (x1, -0.42, 0.14), 0.012, 6, BRASS, caps=False)
    for x in (-0.62, 0.62):
        mm.add_cylinder_between(bm, (x, -0.42, 0.14), (x, -0.02, 0.14), 0.012, 6, BRASS)
    mm.add_box(bm, (-0.62, -0.43, 0.0), (0.62, -0.41, 0.12), IRON)
    ob = finish('SM_Grate_Small', bm, coll)
    mm.collider_box('COL_Grate_Small', (-W / 2 - 0.06, -0.45, 0), (W / 2 + 0.06, 0.25, 1.15), coll)
    mm.socket('SOCKET_Fire', (0, 0.08, 0.2), coll, use='kindle', glow_material='ember_low', light='hearth')
    mm.socket('SOCKET_Mantel', (0, 0.1, 1.15), coll, slot='decor_mantel', holds='decor or keepsake')
    mm.socket('SOCKET_CatWarm', (0.2, -0.3, 0.02), coll, use='novel_warm_spot')
    return ob


def build_chair(coll):
    """A wing reading chair in worn cloth on short legs; seat 0.44. Origin under
    the seat centre, facing -Y."""
    bm = bmesh.new()
    W, D = 0.82, 0.8
    soft_box(bm, (-W / 2 + 0.1, -D / 2, 0.24), (W / 2 - 0.1, D / 2 - 0.15, 0.44), CLOTH, r=0.05)          # seat
    soft_box(bm, (-W / 2 + 0.08, D / 2 - 0.2, 0.24), (W / 2 - 0.08, D / 2, 1.12), CLOTH, r=0.05)          # back
    for sx in (-1, 1):
        soft_box(bm, (sx * (W / 2 - 0.05) - 0.06, -D / 2 + 0.02, 0.24), (sx * (W / 2 - 0.05) + 0.06, D / 2 - 0.1, 0.64), CLOTH, r=0.04)   # arms
        bb.hull(bm, [Vector((sx * (W / 2 - 0.02) + dx, y, z)) for dx in (-0.04, 0.04)
                     for y, z in ((D / 2 - 0.05, 0.64), (D / 2 - 0.05, 1.08), (D / 2 - 0.4, 0.66), (D / 2 - 0.3, 1.0))], CLOTH)  # wings
    for sx in (-1, 1):
        for sy in (-1, 1):
            lathe_at(bm, [(0.03, 0.0), (0.025, 0.12), (0.035, 0.24)], 8, WOOD, (sx * (W / 2 - 0.08), sy * (D / 2 - 0.08), 0))
    ob = finish('SM_ReadingChair', bm, coll, smooth_angle=55)
    # the body from the seat's underside up, and the four short legs: the 0.24 m under the seat stays open (physics'
    # curse stress run, 2026-11-28: a block to the floor buried books drawn under the chair)
    mm.collider_box('COL_ReadingChair', (-W / 2, -D / 2, 0.24), (W / 2, D / 2, 1.12), coll)
    for i, (sx, sy) in enumerate(((-1, -1), (1, -1), (-1, 1), (1, 1)), 1):
        x, y = sx * (W / 2 - 0.08), sy * (D / 2 - 0.08)
        mm.collider_box(f'COL_ReadingChair_Leg_{i}', (x - 0.035, y - 0.035, 0), (x + 0.035, y + 0.035, 0.24), coll)
    mm.socket('SOCKET_Seat', (0, -0.05, 0.44), coll, use='sit', facing='-y')
    mm.socket('SOCKET_Upright', (0, 0, 0), coll, use='right_it', note='the mess has it on its back: rotate -90 about X at the back legs')
    return ob


def build_side_table(coll):
    bm = bmesh.new()
    lathe_at(bm, [(0.001, 0.62), (0.24, 0.62), (0.24, 0.65), (0.001, 0.65)], 20, WOOD, (0, 0, 0))
    lathe_at(bm, [(0.04, 0.0), (0.03, 0.2), (0.045, 0.35), (0.03, 0.62)], 10, WOOD, (0, 0, 0))
    for k in range(3):
        a = k * math.tau / 3
        mm.add_cylinder_between(bm, (0, 0, 0.12), (0.22 * math.cos(a), 0.22 * math.sin(a), 0.0), 0.018, 6, WOOD)
    ob = finish('SM_SideTable', bm, coll)
    mm.collider_box('COL_SideTable', (-0.24, -0.24, 0), (0.24, 0.24, 0.65), coll)
    mm.socket('SOCKET_Lamp', (0, 0, 0.65), coll, holds='SM_Lamp_PaperShade', slot='lamp')
    mm.socket('SOCKET_Book', (0.12, -0.08, 0.65), coll, holds='a book', use='set_down')
    return ob


def build_lamp(coll):
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.001, 0.0), (0.08, 0.0), (0.085, 0.02), (0.03, 0.05), (0.02, 0.3), (0.03, 0.32), (0.001, 0.33)], 14, BRASS)
    mm.add_lathe(bm, [(0.11, 0.28), (0.18, 0.28), (0.18, 0.285), (0.1, 0.5), (0.095, 0.5)], 18, PAPER, cap_top=False, cap_bottom=False)
    ob = finish('SM_Lamp_PaperShade', bm, coll, smooth_angle=50)
    mm.collider_box('COL_Lamp_PaperShade', (-0.18, -0.18, 0), (0.18, 0.18, 0.5), coll)
    mm.socket('SOCKET_Light', (0, 0, 0.36), coll, light='lamp', colour='#F2C27A', range_m=5, glow_material='paper_shade')
    mm.socket('SOCKET_Variant', (0, 0, 0), coll, slot='lamp', variant='paper-shade')
    return ob


# -------------------------------------------------------------- window --
def build_window_seat(coll):
    """A deep window seat (box with a panelled front and a cushion), 1.4 x 0.6,
    seat at 0.46; sits in the bed alcove under the W1 window."""
    W, D = 1.4, 0.62
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2, -D / 2, 0), (W / 2, D / 2, 0.4), WOOD)
    for k in range(3):
        x0 = -W / 2 + 0.08 + (W - 0.16) * k / 3
        mm.add_box(bm, (x0 + 0.03, -D / 2 - 0.015, 0.07), (x0 + (W - 0.16) / 3 - 0.03, -D / 2, 0.33), OAK)
    soft_box(bm, (-W / 2 + 0.02, -D / 2 + 0.02, 0.4), (W / 2 - 0.02, D / 2 - 0.02, 0.48), BLUEVEL, r=0.04)
    ob = finish('SM_WindowSeat', bm, coll, smooth_angle=45)
    mm.collider_box('COL_WindowSeat', (-W / 2, -D / 2, 0), (W / 2, D / 2, 0.48), coll)
    mm.socket('SOCKET_Seat', (0, -0.05, 0.48), coll, use='sit', facing='-y')
    mm.socket('SOCKET_CatSill', (0.45, 0.1, 0.48), coll, use='novel_window_spot')
    mm.socket('SOCKET_CurtainHeap', (-0.2, 0.0, 0.48), coll, holds='SM_WindowCurtains_Heap', note='the mess: the curtains down')
    return ob


CW = 1.6           # the window curtains' rod (over a W1 window, 1.0 wide)


def build_window_curtains(coll, kind):
    mat = {'Blue': BLUEVEL, 'Chintz': CHINTZ, 'Linen': LINENC, 'Moss': V_MOSS, 'Rust': V_RUST, 'Storm': V_STORM}[kind]
    H = 2.05
    bm = bmesh.new()
    mm.add_cylinder_between(bm, (-CW / 2 - 0.08, 0, H + 0.04), (CW / 2 + 0.08, 0, H + 0.04), 0.014, 8, BRASS)
    for sx in (-1, 1):
        lathe_at(bm, [(0.001, 0.0), (0.025, 0.01), (0.03, 0.04), (0.001, 0.07)], 8, BRASS,
                 (sx * (CW / 2 + 0.08), 0, H + 0.04), Matrix.Rotation(math.radians(-90 * sx), 4, 'Y'))
        x0, x1 = sx * CW / 2, sx * (CW / 2 - 0.42)                                    # drawn back, each side
        before = set(bm.verts)
        pc.folded_sheet(bm, x0, x1, 0.0, H, 0.0, 0.04, 4.5, mat, cols=18, rows=6, thick=0.015)
        bb.xf(bm, before, Matrix.Translation((0, -0.03, 0)))
    ob = finish(f'SM_WindowCurtains_{kind}', bm, coll, smooth_angle=70)
    mm.collider_box(f'COL_WindowCurtains_{kind}', (-CW / 2, -0.08, 0), (CW / 2, 0.02, H), coll)
    mm.socket('SOCKET_Variant', (0, 0, 0), coll, slot='curtains', variant=kind.lower(),
              note='origin = rod centre at the floor line: place 0.9 m below the window sill line, 0.12 off the wall')
    mm.socket('SOCKET_Draw', (0, -0.05, 1.2), coll, use='draw', open=True)
    return ob


def build_curtain_heap(coll):
    bm = bmesh.new()
    import random
    rng = random.Random(7)
    for k in range(6):
        before = set(bm.verts)
        bmesh.ops.create_icosphere(bm, subdivisions=2, radius=1.0)
        sx, sy, sz = rng.uniform(0.2, 0.35), rng.uniform(0.15, 0.25), rng.uniform(0.04, 0.09)
        cx, cy = rng.uniform(-0.3, 0.3), rng.uniform(-0.12, 0.12)
        for v in [v for v in bm.verts if v not in before]:
            v.co = Vector((cx + v.co.x * sx, cy + v.co.y * sy, max(0.0, v.co.z * sz + sz * 0.6)))
        for f in bm.faces:
            if all(v not in before for v in f.verts):
                f.material_index = BLUEVEL
    mm.add_cylinder_between(bm, (-0.7, 0.05, 0.05), (0.7, 0.15, 0.03), 0.014, 8, BRASS)               # the rod, down too
    ob = finish('SM_WindowCurtains_Heap', bm, coll, smooth_angle=80)
    mm.collider_box('COL_WindowCurtains_Heap', (-0.6, -0.3, 0), (0.6, 0.3, 0.2), coll)
    mm.socket('SOCKET_Grip', (0, 0, 0.15), coll, held=False, use='hang_curtains', puzzle='bedroom.window')
    return ob


# -------------------------------------------------------- rugs, pictures --
def build_rug(coll, kind):
    bm = bmesh.new()
    if kind == 'Rag':
        mm.add_lathe(bm, [(0.001, 0.0), (0.8, 0.0), (0.8, 0.012), (0.001, 0.012)], 40, RAG)
        planar = ((RAG, (0, 1)),)
        lo, hi = (-0.8, -0.8), (0.8, 0.8)
    else:
        mat = {'Turkey': TURKEY, 'Indigo': R_INDIGO, 'Rush': R_RUSH}[kind]
        mm.add_box(bm, (-0.9, -0.6, 0), (0.9, 0.6, 0.01 if kind != 'Rush' else 0.008), mat)
        planar = ((mat, (0, 1)),)
        lo, hi = (-0.9, -0.6), (0.9, 0.6)
    ob = finish(f'SM_Rug_{kind}', bm, coll, planar=planar)
    mm.socket('SOCKET_Variant', (0, 0, 0), coll, slot='rug', variant=kind.lower())
    return ob


def build_picture(coll, kind):
    mat = PICT_H if kind == 'Harbour' else PICT_O
    W, H = (0.5, 0.36) if kind == 'Harbour' else (0.32, 0.42)
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2, -0.01, -H / 2), (W / 2, 0.0, H / 2), mat)
    f = 0.035
    for x0, z0, x1, z1 in ((-W / 2 - f, -H / 2 - f, W / 2 + f, -H / 2), (-W / 2 - f, H / 2, W / 2 + f, H / 2 + f),
                           (-W / 2 - f, -H / 2, -W / 2, H / 2), (W / 2, -H / 2, W / 2 + f, H / 2)):
        mm.add_box(bm, (x0, -0.025, z0), (x1, 0.01, z1), OAK)
    ob = finish(f'SM_Picture_{kind}', bm, coll, planar=((mat, (0, 2)),))
    mm.socket('SOCKET_Variant', (0, 0, 0), coll, slot='picture', variant=kind.lower(), note='origin on the wall face, centre')
    return ob


def build_footstool(coll):
    bm = bmesh.new()
    soft_box(bm, (-0.25, -0.18, 0.12), (0.25, 0.18, 0.3), CLOTH, r=0.04)
    for sx in (-1, 1):
        for sy in (-1, 1):
            lathe_at(bm, [(0.022, 0.0), (0.018, 0.06), (0.025, 0.12)], 8, WOOD, (sx * 0.2, sy * 0.13, 0))
    ob = finish('SM_Footstool', bm, coll, smooth_angle=55)
    mm.collider_box('COL_Footstool', (-0.25, -0.18, 0), (0.25, 0.18, 0.3), coll)
    mm.socket('SOCKET_Variant', (0, 0, 0), coll, slot='footstool', variant='footstool')
    return ob


def build_bed_steps(coll):
    bm = bmesh.new()
    for k, (z, y) in enumerate(((0.22, 0.0), (0.44, 0.18))):
        mm.add_box(bm, (-0.25, y - 0.1, z - 0.03), (0.25, 0.27, z), WOOD)
        soft_box(bm, (-0.23, y - 0.08, z), (0.23, y + 0.1, z + 0.025), CLOTH, r=0.01)
    for sx in (-1, 1):
        mm.add_box(bm, (sx * 0.25 - 0.02, -0.1, 0), (sx * 0.25, 0.27, 0.44), WOOD)
    ob = finish('SM_BedSteps', bm, coll)
    mm.collider_box('COL_BedSteps', (-0.27, -0.1, 0), (0.27, 0.27, 0.44), coll)
    mm.socket('SOCKET_Variant', (0, 0, 0), coll, slot='bed_steps', variant='bed-steps')
    return ob


# ------------------------------------------------------- shelf, doors --
def build_keeper_shelf(coll):
    """One long oak shelf at hand height (1.15 m), 4 m, on iron brackets, with
    a lip; fourteen upright book slots (SOCKET_Slot_1..14). Three make the
    keeper's own shelf (42). Against a wall, back on +Y."""
    L, D, Z = 4.0, 0.3, 1.15
    bm = bmesh.new()
    mm.add_box(bm, (-L / 2, 0.0, Z - 0.035), (L / 2, D, Z), OAK)
    mm.add_box(bm, (-L / 2, -0.005, Z - 0.06), (L / 2, 0.02, Z - 0.035), OAK)
    mm.add_box(bm, (-L / 2, D - 0.02, Z), (L / 2, D, Z + 0.06), OAK)                         # back rail
    for x in (-L / 2 + 0.3, -0.65, 0.65, L / 2 - 0.3):
        bb.hull(bm, [Vector((x + dx, y, z)) for dx in (-0.012, 0.012)
                     for y, z in ((D, Z - 0.04), (0.04, Z - 0.04), (D, Z - 0.3))], IRON)
    ob = finish('SM_KeeperShelf_4m', bm, coll)
    mm.collider_box('COL_KeeperShelf_4m', (-L / 2, 0.0, Z - 0.06), (L / 2, D, Z + 0.06), coll)
    for i in range(14):
        x = -L / 2 + 0.2 + (L - 0.4) * i / 13
        mm.socket(f'SOCKET_Slot_{i + 1}', (x, D / 2, Z), coll, shelf='keepers-own', upright=True,
                  note='the one shelf the Order does not keep')
    return ob


def build_keepsake_shelf(coll):
    """writing's keepsake shelf by the window (rooms.md § 32): a short oak wall shelf with a
    scalloped back board, four places (SOCKET_Slot_1..4, not upright: a keepsake stands on it).
    Origin at the floor, back on +Y like SM_KeeperShelf_4m (origin y = wall face - 0.22);
    the shelf top at 1.2 m."""
    L, D, Z = 1.3, 0.22, 1.2
    bm = bmesh.new()
    mm.add_box(bm, (-L / 2, 0.0, Z - 0.03), (L / 2, D, Z), OAK)                               # the board
    mm.add_box(bm, (-L / 2, -0.004, Z - 0.05), (L / 2, 0.016, Z - 0.03), OAK)                  # nosing
    mm.add_box(bm, (-L / 2 - 0.02, D - 0.02, Z - 0.12), (L / 2 + 0.02, D, Z + 0.3), WOOD)     # back board
    for k in range(5):                                                                        # its scalloped top
        x = -L / 2 + L * (k + 0.5) / 5
        lathe_at(bm, [(0.001, 0.0), (0.11, 0.0), (0.11, 0.02), (0.001, 0.02)], 16, WOOD,
                 (x, D - 0.02, Z + 0.3), Matrix.Rotation(math.radians(-90), 4, 'X'))
    for x in (-L / 2 + 0.12, L / 2 - 0.12):                                                   # brackets
        bb.hull(bm, [Vector((x + dx, y, z)) for dx in (-0.015, 0.015)
                     for y, z in ((D - 0.02, Z - 0.03), (0.03, Z - 0.03), (D - 0.02, Z - 0.22))], OAK)
    ob = finish('SM_KeepsakeShelf', bm, coll)
    mm.collider_box('COL_KeepsakeShelf', (-L / 2, 0.0, Z - 0.05), (L / 2, D, Z + 0.3), coll)
    for i in range(4):
        x = -L / 2 + L * (i + 0.5) / 4
        mm.socket(f'SOCKET_Slot_{i + 1}', (x, D * 0.45, Z), coll, holds='a keepsake', shelf='keepsakes',
                  note="the shelf by the window; the Order does not keep it")
    return ob


def build_bedside_shelf(coll):
    """The small bedside shelf for the room's documents (rooms.md § 32): a plain oak wall shelf
    over the nightstand, 0.6 m, with a low front rail so a card leans on it. Three places
    (SOCKET_Slot_1..3). Origin at the floor, back on +Y; the board at 1.15 m."""
    L, D, Z = 0.6, 0.16, 1.15
    bm = bmesh.new()
    mm.add_box(bm, (-L / 2, 0.0, Z - 0.025), (L / 2, D, Z), OAK)
    mm.add_box(bm, (-L / 2, 0.0, Z), (L / 2, 0.012, Z + 0.035), OAK)                           # the front rail
    for sx in (-1, 1):                                                                        # the ends
        mm.add_box(bm, (sx * L / 2 - 0.012, 0.0, Z - 0.1), (sx * L / 2 + 0.012, D, Z + 0.14), OAK)
    mm.add_box(bm, (-L / 2, D - 0.012, Z + 0.1), (L / 2, D, Z + 0.14), OAK)                    # the hanging rail
    ob = finish('SM_BedsideShelf', bm, coll)
    mm.collider_box('COL_BedsideShelf', (-L / 2 - 0.012, 0.0, Z - 0.1), (L / 2 + 0.012, D, Z + 0.14), coll)
    for i in range(3):
        mm.socket(f'SOCKET_Slot_{i + 1}', (-L / 2 + L * (i + 0.5) / 3, D * 0.6, Z), coll, holds='a document', lean='+y')
    return ob


def build_nightstand(coll):
    """The nightstand by the bed's head (rooms.md § 32): a small oak cupboard on turned feet,
    one drawer over a door, a brass knob each. SOCKET_Candle (the candlestick's home) and
    SOCKET_Lamp on the top; SOCKET_Drawer for the drawer's open state. Origin at the floor
    centre, front -Y."""
    W, Dp, H = 0.46, 0.4, 0.64
    bm = bmesh.new()
    for sx in (-1, 1):
        for sy in (-1, 1):
            lathe_at(bm, [(0.025, 0.0), (0.03, 0.04), (0.02, 0.08), (0.028, 0.1)], 10, WOOD,
                     (sx * (W / 2 - 0.04), sy * (Dp / 2 - 0.04), 0))
    mm.add_box(bm, (-W / 2, -Dp / 2, 0.1), (W / 2, Dp / 2, H - 0.03), WOOD)                   # carcass
    mm.add_box(bm, (-W / 2 - 0.015, -Dp / 2 - 0.015, H - 0.03), (W / 2 + 0.015, Dp / 2 + 0.01, H), OAK)   # top
    mm.add_box(bm, (-W / 2 + 0.03, -Dp / 2 - 0.012, H - 0.16), (W / 2 - 0.03, -Dp / 2, H - 0.05), OAK)    # drawer front
    mm.add_box(bm, (-W / 2 + 0.03, -Dp / 2 - 0.012, 0.14), (W / 2 - 0.03, -Dp / 2, H - 0.19), OAK)        # door
    for z in (H - 0.105, H - 0.3):
        lathe_at(bm, [(0.001, 0.0), (0.012, 0.0), (0.016, 0.012), (0.012, 0.022), (0.001, 0.024)], 10, BRASS,
                 (0 if z > 0.4 else W / 2 - 0.08, -Dp / 2 - 0.012, z), Matrix.Rotation(math.radians(90), 4, 'X'))
    ob = finish('SM_Nightstand', bm, coll)
    mm.collider_box('COL_Nightstand', (-W / 2 - 0.015, -Dp / 2 - 0.015, 0), (W / 2 + 0.015, Dp / 2 + 0.01, H), coll)
    mm.socket('SOCKET_Candle', (0.1, -0.05, H), coll, holds='the bedside candlestick', note='Nightstand: Candlestick')
    mm.socket('SOCKET_Lamp', (-0.1, 0.06, H), coll, holds='SM_OilLamp_Desk')
    mm.socket('SOCKET_Drawer', (0, -Dp / 2, H - 0.105), coll, opens='-y', travel_m=0.22)
    return ob


def build_wardrobe(coll):
    """The wardrobe (rooms.md § 32): a tall plain oak press, two panelled doors under a
    cornice, on a plinth; brass escutcheon. The pegs are SM_PegRail on the wall beside it.
    Origin at the floor centre, front -Y; 1.1 x 0.58 x 2.05 m. SOCKET_DoorL/_R: the doors'
    hinge lines (they open about Z)."""
    W, Dp, H = 1.1, 0.58, 2.05
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2, -Dp / 2, 0.0), (W / 2, Dp / 2, 0.1), WOOD)                         # plinth
    mm.add_box(bm, (-W / 2 + 0.02, -Dp / 2 + 0.02, 0.1), (W / 2 - 0.02, Dp / 2, H - 0.12), WOOD)   # carcass
    mm.add_box(bm, (-W / 2 - 0.03, -Dp / 2 - 0.03, H - 0.12), (W / 2 + 0.03, Dp / 2 + 0.01, H - 0.05), OAK)  # cornice
    mm.add_box(bm, (-W / 2 - 0.05, -Dp / 2 - 0.05, H - 0.05), (W / 2 + 0.05, Dp / 2 + 0.02, H), OAK)
    for sx in (-1, 1):                                                                        # the doors
        x0, x1 = (-W / 2 + 0.03, -0.006) if sx < 0 else (0.006, W / 2 - 0.03)
        y = -Dp / 2 + 0.02
        mm.add_box(bm, (x0, y - 0.02, 0.13), (x1, y, H - 0.15), OAK)
        for z0, z1 in ((0.22, 0.95), (1.05, H - 0.25)):                                       # raised panels
            mm.add_box(bm, (x0 + 0.07, y - 0.032, z0), (x1 - 0.07, y - 0.02, z1), WOOD)
    lathe_at(bm, [(0.001, 0.0), (0.012, 0.0), (0.015, 0.012), (0.001, 0.016)], 10, BRASS,
             (0.03, -Dp / 2 - 0.02, 1.1), Matrix.Rotation(math.radians(90), 4, 'X'))
    mm.add_box(bm, (-0.016, -Dp / 2 - 0.006, 1.06), (0.016, -Dp / 2, 1.14), BRASS)              # escutcheon
    ob = finish('SM_Wardrobe', bm, coll)
    mm.collider_box('COL_Wardrobe', (-W / 2 - 0.05, -Dp / 2 - 0.05, 0), (W / 2 + 0.05, Dp / 2 + 0.02, H), coll)
    mm.socket('SOCKET_DoorL', (-W / 2 + 0.03, -Dp / 2, 0.13), coll, hinge='z', opens_deg=-100)
    mm.socket('SOCKET_DoorR', (W / 2 - 0.03, -Dp / 2, 0.13), coll, hinge='z', opens_deg=100)
    return ob


def rounded_box(bm, lo, hi, mat, r, seg=3):
    """A box with every edge rounded (bevelled), for soft things: folded cloth, a slipper."""
    before = set(bm.verts)
    mm.add_box(bm, lo, hi, mat)
    nv = [v for v in bm.verts if v not in before]
    edges = list({e for v in nv for e in v.link_edges})
    bmesh.ops.bevel(bm, geom=nv + edges, offset=r, segments=seg, affect='EDGES', profile=0.5, material=mat)
    return [v for v in bm.verts if v not in before]


def folded_cloth(bm, w, d, layers, th, mat, r=None):
    """A folded garment: stacked layers with round folded edges, each a touch narrower, the top one domed."""
    for k in range(layers):
        vs = rounded_box(bm, (-w / 2 + k * 0.006, -d / 2 + k * 0.004, k * th), (w / 2 - k * 0.006, d / 2 - k * 0.004, (k + 1) * th),
                         mat, th * 0.45)
        if k == layers - 1:
            for v in vs:
                if v.co.z > (k + 0.6) * th:
                    v.co.z += 0.012 * (1 - (2 * v.co.x / w) ** 2) * (1 - (2 * v.co.y / d) ** 2)


def build_nightshirt(coll):
    """The nightshirt, folded: plain linen, the collar band and two buttons showing on top.
    Origin on the floor at its middle."""
    bm = bmesh.new()
    folded_cloth(bm, 0.34, 0.27, 3, 0.018, LINEN)
    mm.add_box(bm, (-0.09, 0.075, 0.058), (0.09, 0.105, 0.066), LINEN)                                # the collar band
    for y in (0.02, -0.05):
        lathe_at(bm, [(0.001, 0.0), (0.007, 0.0), (0.007, 0.002), (0.001, 0.003)], 8, CERAMIC, (0, y, 0.059))
    ob = finish('SM_Nightshirt_Folded', bm, coll, smooth_angle=60)
    mm.collider_box('COL_Nightshirt_Folded', (-0.17, -0.135, 0), (0.17, 0.135, 0.066), coll)
    mm.socket('SOCKET_Grip', (0, 0, 0.06), coll, held=True, hangs='peg')
    mm.socket('SOCKET_Hang', (0, 0.12, 0.06), coll, note='where a peg takes it')
    return ob


def build_cardigan(coll):
    """The cardigan, folded: heather wool, a ribbed hem, wooden buttons down the front."""
    bm = bmesh.new()
    folded_cloth(bm, 0.34, 0.28, 3, 0.024, KNIT)
    for k in range(4):
        y = -0.11 + k * 0.022
        mm.add_box(bm, (-0.15, y, 0.07), (0.15, y + 0.012, 0.078), KNIT)                          # the rib
    for y in (-0.06, 0.0, 0.06, 0.12):
        lathe_at(bm, [(0.001, 0.0), (0.008, 0.0), (0.008, 0.003), (0.001, 0.004)], 8, OAK, (0.03, y, 0.08))
    ob = finish('SM_Cardigan_Folded', bm, coll, smooth_angle=60)
    mm.collider_box('COL_Cardigan_Folded', (-0.17, -0.14, 0), (0.17, 0.14, 0.085), coll)
    mm.socket('SOCKET_Grip', (0, 0, 0.08), coll, held=True, hangs='peg')
    mm.socket('SOCKET_Hang', (0, 0.12, 0.08), coll, note='where a peg takes it')
    return ob


def build_slipper(coll, side):
    """A carpet slipper: maroon felt upper over a leather sole, the heel trodden down. Toe toward -Y;
    the toe turns a little outward. Origin on the floor at its middle."""
    sx = 1 if side == 'L' else -1
    bm = bmesh.new()
    before = set(bm.verts)
    rounded_box(bm, (-0.045, -0.13, 0), (0.045, 0.13, 0.014), SOLE, 0.006)                         # the sole
    rounded_box(bm, (-0.042, -0.125, 0.01), (0.042, 0.02, 0.062), FELT, 0.022)                      # the toe box
    rounded_box(bm, (-0.042, 0.0, 0.01), (0.042, 0.125, 0.032), FELT, 0.01)                         # the trodden heel
    for v in bb.new_verts(bm, before):                                                               # round the toe
        t = max(0.0, -v.co.y - 0.04) / 0.09
        v.co.x = v.co.x * (1 - 0.35 * t) - sx * 0.012 * t
    ob = finish('SM_Slipper' if side == 'L' else 'SM_Slipper_R', bm, coll, smooth_angle=60)
    mm.collider_box('COL_Slipper' if side == 'L' else 'COL_Slipper_R', (-0.045, -0.13, 0), (0.045, 0.13, 0.06), coll)
    mm.socket('SOCKET_Grip', (0, 0.05, 0.03), coll, held=True)
    return ob


def build_candlestick(coll):
    """The bedside candlestick: a brass chamberstick (a dish with a ring handle) and a half-burnt
    candle. Origin at its foot; 0.2 m to the wick."""
    bm = bmesh.new()
    lathe_at(bm, [(0.001, 0.0), (0.065, 0.0), (0.07, 0.008), (0.066, 0.016), (0.02, 0.02), (0.016, 0.03), (0.022, 0.05),
                  (0.016, 0.06), (0.016, 0.075), (0.022, 0.078), (0.001, 0.08)], 16, BRASS, (0, 0, 0))
    lathe_at(bm, [(0.001, 0.078), (0.011, 0.078), (0.011, 0.19), (0.009, 0.196), (0.001, 0.197)], 12, WAX, (0, 0, 0))
    mm.add_cylinder_between(bm, (0, 0, 0.197), (0, 0.002, 0.207), 0.0015, 4, IRON)                   # the wick
    ring = [Vector((0.086 + 0.02 * math.sin(a), 0, 0.03 - 0.02 * math.cos(a))) for a in
            [math.radians(d) for d in range(-90, 271, 45)]]
    for p, q in zip(ring, ring[1:]):
        mm.add_cylinder_between(bm, p, q, 0.004, 6, BRASS)                                          # the ring handle
    ob = finish('SM_Candlestick', bm, coll, smooth_angle=45)
    mm.collider_box('COL_Candlestick', (-0.07, -0.07, 0), (0.11, 0.07, 0.2), coll)
    mm.socket('SOCKET_Flame', (0, 0, 0.21), coll, light='candle')
    mm.socket('SOCKET_Grip', (0.09, 0, 0.03), coll, held=True)
    return ob


def build_hearth_brush(coll):
    """The hearth brush: a turned oak handle and a fan of dark bristles bound in brass, lying on its
    side. Origin on the floor at its middle, the bristles toward -Y."""
    bm = bmesh.new()
    lathe_at(bm, [(0.001, 0.0), (0.012, 0.0), (0.016, 0.03), (0.012, 0.12), (0.014, 0.2), (0.008, 0.21), (0.001, 0.215)], 10, OAK,
             (0, -0.03, 0.016), Matrix.Rotation(math.radians(-90), 4, 'X'))
    lathe_at(bm, [(0.001, 0.0), (0.02, 0.0), (0.022, 0.025), (0.001, 0.026)], 10, BRASS,
             (0, -0.03, 0.016), Matrix.Rotation(math.radians(90), 4, 'X'))
    bb.hull(bm, [Vector((x, y, z)) for x, y in ((-0.022, -0.055), (0.022, -0.055), (-0.06, -0.17), (0.06, -0.17))
                 for z in (0.004, 0.028)], BRISTLE)
    ob = finish('SM_HearthBrush', bm, coll, smooth_angle=40)
    mm.collider_box('COL_HearthBrush', (-0.06, -0.17, 0), (0.06, 0.19, 0.032), coll)
    mm.socket('SOCKET_Grip', (0, 0.1, 0.016), coll, held=True)
    return ob


def build_sea_glass(coll):
    """A piece of green sea-glass, frosted, worn round. Origin on the floor under it."""
    bm = bmesh.new()
    before = set(bm.verts)
    bmesh.ops.create_icosphere(bm, subdivisions=2, radius=1.0)
    for v in bb.new_verts(bm, before):
        v.co = Vector((v.co.x * 0.028 * (1 + 0.15 * v.co.y), v.co.y * 0.021, v.co.z * 0.009 + 0.009))
    for f in bm.faces:
        f.material_index = SEAGLASS
    ob = finish('SM_SeaGlass', bm, coll, smooth_angle=80)
    mm.collider_box('COL_SeaGlass', (-0.032, -0.021, 0), (0.032, 0.021, 0.018), coll)
    mm.socket('SOCKET_Grip', (0, 0, 0.018), coll, held=True, kind='keepsake')
    return ob


def build_door_low(coll):
    """The low plank door under the eaves to the box room: 0.9 x 1.45, ledged
    and braced; origin at the hinge edge on the floor; closes along +X."""
    w, h, th = 0.9, 1.45, 0.05
    bm = bmesh.new()
    for i in range(5):
        x0, x1 = w * i / 5 + 0.002, w * (i + 1) / 5 - 0.002
        mm.add_box(bm, (x0, -th / 2, 0), (x1, th / 2, h), WOOD)
    for z in (0.2, h - 0.2):
        mm.add_box(bm, (0.04, th / 2, z - 0.05), (w - 0.04, th / 2 + 0.025, z + 0.05), WOOD)
    bb.hull(bm, [Vector((x, y, z)) for x, z in ((0.06, 0.25), (0.14, 0.25), (w - 0.14, h - 0.25), (w - 0.06, h - 0.25))
                 for y in (th / 2, th / 2 + 0.025)], WOOD)
    for z in (0.2, h - 0.2):
        mm.add_box(bm, (0.0, -th / 2 - 0.006, z - 0.025), (w * 0.45, -th / 2, z + 0.025), IRON)
    mm.add_box(bm, (w - 0.12, -th / 2 - 0.03, 0.72), (w - 0.08, -th / 2, 0.8), IRON)
    ob = finish('SM_Door_Low', bm, coll)
    mm.collider_box('COL_Door_Low', (0, -th / 2, 0), (w, th / 2, h), coll)
    mm.socket('SOCKET_Hinge', (0, 0, 0), coll, axis='z', swing_deg=95)
    mm.socket('SOCKET_Pull', (w - 0.1, -th / 2 - 0.03, 0.76), coll, use='grab')
    return ob


def build_door_plate(coll):
    """KEEPER over a name the house has blotted (C-07): a small brass plate for
    the outside of the bedroom door, origin on the door face."""
    bm = bmesh.new()
    mm.add_box(bm, (-0.11, -0.004, -0.035), (0.11, 0.0, 0.035), PLATE)
    ob = finish('SM_DoorPlate_Keeper', bm, coll, planar=((PLATE, (0, 2)),))
    return ob


def build_slope_ceiling(coll):
    """A 4 x 4 m sloped plaster ceiling under the eaves, from 2.2 m at the
    low side (-Y) to 4.6 m at the high side (+Y), with two purlins; the room's
    own wall closes the low side. Origin on the floor under the panel's centre
    (lift it with z to set the eave height)."""
    L, D, z0, z1 = 4.0, 4.0, 2.2, 4.6
    bm = bmesh.new()
    v = [bm.verts.new(p) for p in ((-L / 2, -D / 2, z0), (L / 2, -D / 2, z0), (L / 2, D / 2, z1), (-L / 2, D / 2, z1))]
    f = bm.faces.new(v[::-1]); f.material_index = PLASTER
    v2 = [bm.verts.new((p.co.x, p.co.y, p.co.z + 0.08)) for p in v]
    f = bm.faces.new(v2); f.material_index = PLASTER
    for k in (1, 2):                                                                        # purlins
        y = -D / 2 + D * k / 3
        z = z0 + (z1 - z0) * k / 3
        mm.add_box(bm, (-L / 2, y - 0.08, z - 0.16), (L / 2, y + 0.08, z), WOOD)
    ob = finish('SM_Ceiling_Slope_4m', bm, coll)
    return ob


def build_boxroom_heap(coll):
    """The box room's furnishings slid into a heap against its door: rolled
    rugs, folded curtains, a picture frame face-down, a footstool on its side."""
    bm = bmesh.new()
    mm.add_cylinder_between(bm, (-0.6, -0.2, 0.08), (0.5, -0.1, 0.08), 0.08, 10, RAG)
    mm.add_cylinder_between(bm, (-0.5, 0.05, 0.08), (0.6, 0.1, 0.1), 0.07, 10, TURKEY)
    soft_box(bm, (-0.4, -0.25, 0.16), (0.2, 0.15, 0.3), CHINTZ, r=0.03)
    soft_box(bm, (-0.2, -0.1, 0.3), (0.3, 0.25, 0.4), LINENC, r=0.03)
    mm.add_box(bm, (0.2, -0.3, 0.16), (0.65, 0.05, 0.19), OAK)
    soft_box(bm, (-0.7, 0.1, 0.0), (-0.4, 0.45, 0.4), CLOTH, r=0.03)
    ob = finish('SM_BoxRoom_Heap', bm, coll, smooth_angle=60)
    mm.collider_box('COL_BoxRoom_Heap', (-0.75, -0.35, 0), (0.7, 0.45, 0.42), coll)
    mm.socket('SOCKET_Grip', (0, 0, 0.3), coll, held=False, use='sort_box_room')
    return ob


# ---------------------------------------------------------------- data --
VARIANTS = {
    'bedspread': {'socket': 'SM_KeepersBedroomFourPosterBed/SOCKET_Bedspread', 'default': 'SM_Bedspread_Patchwork',
                  'variants': ['SM_Bedspread_Patchwork', 'SM_Bedspread_Indigo', 'SM_Bedspread_Tartan', 'SM_Bedspread_Linen'],
                  'names': {'SM_Bedspread_Patchwork': 'patchwork', 'SM_Bedspread_Indigo': 'indigo',
                            'SM_Bedspread_Tartan': 'Selvar tartan', 'SM_Bedspread_Linen': 'undyed linen'},
                  'extra': ['SM_Bedspread_Honeycomb'],
                  'note': "writing's four quilts (rooms.md § 32, the-furnishings-list)"},
    'blanket': {'socket': 'SM_KeepersBedroomFourPosterBed/SOCKET_Blanket', 'default': 'SM_Bed_Blanket_Blue',
                'variants': ['SM_Bed_Blanket_Blue', 'SM_Bed_Blanket_Grey'],
                'folded': {'SM_Bed_Blanket_Blue': 'SM_Blanket_Folded_Blue', 'SM_Bed_Blanket_Grey': 'SM_Blanket_Folded_Grey'},
                'note': 'make-the-bed step 2; the blue one in winter (aired-on-the-second)'},
    'curtains': {'socket': 'layout marker bedroom.curtain-rail', 'default': 'SM_WindowCurtains_Blue',
                 'variants': ['SM_WindowCurtains_Moss', 'SM_WindowCurtains_Rust', 'SM_WindowCurtains_Storm'],
                 'names': {'SM_WindowCurtains_Moss': 'moss green', 'SM_WindowCurtains_Rust': 'rust',
                           'SM_WindowCurtains_Storm': 'storm grey'},
                 'extra': ['SM_WindowCurtains_Blue', 'SM_WindowCurtains_Chintz', 'SM_WindowCurtains_Linen'],
                 'mess': 'SM_WindowCurtains_Heap', 'note': "writing's three curtains"},
    'rug': {'socket': 'layout marker bedroom.rug', 'default': 'SM_Rug_Turkey', 'variants': ['SM_Rug_Turkey', 'SM_Rug_Indigo', 'SM_Rug_Rush'],
            'names': {'SM_Rug_Turkey': 'Turkey red', 'SM_Rug_Indigo': 'indigo', 'SM_Rug_Rush': 'plain rush'},
            'extra': ['SM_Rug_Rag'], 'note': "writing's three rugs"},
    'jug': {'socket': 'SM_Washstand/SOCKET_Jug', 'default': 'SM_Jug_White', 'variants': ['SM_Jug_White', 'SM_Jug_Willow'],
            'note': 'an item the keeper puts back (keepers-bedroom.jug); SM_JugBasin_* is the pair as one, kept for scenery'},
    'basin': {'socket': 'SM_Washstand/SOCKET_Basin', 'default': 'SM_Basin_White', 'variants': ['SM_Basin_White', 'SM_Basin_Willow'],
              'note': 'an item the keeper puts back (keepers-bedroom.basin)'},
    'pegs': {'socket': 'layout marker bedroom.pegs', 'default': 'SM_PegRail', 'variants': ['SM_PegRail'],
             'note': 'the wardrobe pegs: SOCKET_Peg_1..3 hold the nightshirt and cardigan'},
    'lamp': {'socket': 'SM_SideTable/SOCKET_Lamp', 'default': 'SM_Lamp_PaperShade', 'variants': ['SM_Lamp_PaperShade'],
             'note': 'keepsake lamps (the Reading Room\'s green-shaded one) join this slot later'},
    'picture_1': {'socket': 'layout marker bedroom.decor-wall-1', 'default': None, 'variants': ['SM_Picture_Harbour', 'SM_Picture_Owl']},
    'picture_2': {'socket': 'layout marker bedroom.decor-wall-2', 'default': None, 'variants': ['SM_Picture_Harbour', 'SM_Picture_Owl']},
    'decor_mantel': {'socket': 'SM_Grate_Small/SOCKET_Mantel', 'default': None, 'variants': [],
                     'note': 'for keepsakes (the music box, the money box, the globe)'},
    'footstool': {'socket': 'layout marker bedroom.footstool', 'default': None, 'variants': ['SM_Footstool']},
    'bed_steps': {'socket': 'layout marker bedroom.bed-steps', 'default': None, 'variants': ['SM_BedSteps']},
}


def modules():
    m = [('SM_Bed_Keeper', build_bed), ('SM_Bed_Sheet', build_sheet), ('SM_Pillow', build_pillow),
         ('SM_Bedclothes_Tumbled', build_tumbled)]
    m += [(f'SM_Bed_Blanket_{c}', (lambda c: lambda co: build_blanket(co, c))(c)) for c in ('Blue', 'Grey')]
    m += [(f'SM_Bedspread_{k}', (lambda k: lambda co: build_bedspread(co, k))(k)) for k in ('Patchwork', 'Honeycomb', 'Indigo', 'Tartan', 'Linen')]
    m += [('SM_BlanketChest', build_chest), ('SM_BlanketChest_Lid', build_chest_lid)]
    m += [(f'SM_Blanket_Folded_{c}', (lambda c: lambda co: build_folded_blanket(co, c))(c)) for c in ('Blue', 'Grey')]
    m += [('SM_Washstand', build_washstand), ('SM_Washstand_Drawer', build_drawer)]
    m += [(f'SM_JugBasin_{k}', (lambda k: lambda co: build_jugbasin(co, k))(k)) for k in ('White', 'Willow')]
    m += [(f'SM_Jug_{k}', (lambda k: lambda co: build_jug(co, k))(k)) for k in ('White', 'Willow')]
    m += [(f'SM_Basin_{k}', (lambda k: lambda co: build_basin(co, k))(k)) for k in ('White', 'Willow')]
    m += [('SM_PegRail', build_peg_rail)]
    m += [('SM_Grate_Small', build_grate), ('SM_ReadingChair', build_chair), ('SM_SideTable', build_side_table),
          ('SM_Lamp_PaperShade', build_lamp), ('SM_WindowSeat', build_window_seat)]
    m += [(f'SM_WindowCurtains_{k}', (lambda k: lambda co: build_window_curtains(co, k))(k)) for k in ('Blue', 'Chintz', 'Linen', 'Moss', 'Rust', 'Storm')]
    m += [('SM_WindowCurtains_Heap', build_curtain_heap)]
    m += [(f'SM_Rug_{k}', (lambda k: lambda co: build_rug(co, k))(k)) for k in ('Rag', 'Turkey', 'Indigo', 'Rush')]
    m += [(f'SM_Picture_{k}', (lambda k: lambda co: build_picture(co, k))(k)) for k in ('Harbour', 'Owl')]
    m += [('SM_Footstool', build_footstool), ('SM_BedSteps', build_bed_steps), ('SM_KeeperShelf_4m', build_keeper_shelf),
          ('SM_Door_Low', build_door_low), ('SM_DoorPlate_Keeper', build_door_plate), ('SM_Ceiling_Slope_4m', build_slope_ceiling),
          ('SM_BoxRoom_Heap', build_boxroom_heap)]
    m += [('SM_KeepsakeShelf', build_keepsake_shelf), ('SM_BedsideShelf', build_bedside_shelf),
          ('SM_Nightstand', build_nightstand), ('SM_Wardrobe', build_wardrobe)]
    m += [('SM_Nightshirt_Folded', build_nightshirt), ('SM_Cardigan_Folded', build_cardigan), ('SM_Slipper', lambda c: build_slipper(c, 'L')),
          ('SM_Slipper_R', lambda c: build_slipper(c, 'R')), ('SM_Candlestick', build_candlestick),
          ('SM_HearthBrush', build_hearth_brush), ('SM_SeaGlass', build_sea_glass)]
    return m


def names():
    return [n for n, _ in modules()]


def write_variants():
    p = os.path.join(mm.ART, 'layouts', 'bedroom_variants.json')
    with open(p, 'w', encoding='utf-8', newline='\n') as f:
        json.dump({'_doc': 'The keeper\'s bedroom: swappable furnishings (writing\'s the-box-room-list). slot -> where it goes, '
                           'the default (null = empty), the variants (one glb each). Cosmetic; gates nothing. Game core sets how '
                           'many slots the player may change. Written by art/blender/scripts/build_bedroom.py.',
                   'slots': VARIANTS}, f, indent=1)
    return p


def main(save_blend=True):
    mm.reset_scene()
    root = mm.collection('Bedroom')
    out = {}
    for name, fn in modules():
        ob = fn(mm.collection(name, root))
        out[name] = {'tris': mm.tri_count(ob), 'dims': [round(d, 2) for d in ob.dimensions]}
    write_variants()
    if save_blend:
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_bedroom.blend'))
    return out
