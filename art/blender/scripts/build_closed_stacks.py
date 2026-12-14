# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""The Closed Stacks kit (rooms.md 25-27, 29; art/concepts/closed_stacks/lookdev.json):
the four Stratum IV rooms at the big-room scale and their dressing.

design ruling 2026-11-27 (writing 559bb4e): no anterooms, and handling is by spell (Douse, Levitate, Fasten,
Quell). The ward pieces are no longer keys: SM_WardNiche stands empty inside the Ash door as its
tong rack, and SM_RibbonStand bare inside the Loop door (dressing only). SM_AshTongs, SM_EndRibbon
and SM_DeadChain are cut from the layouts; their builders stay, frozen. Same conventions as build_bigrooms.py (origin at the base
centre, room side -Y, floors' top at z = 0) and its materials, plus the four
signature tiling materials and a few flat ones.

Shared     SM_IronDoor_Leaf_L / _R (iron-banded leaves for the P1 portal frame:
           the Cellar Archive's iron doors and each stack's own door),
           SM_WardNiche (stone niche with an iron hook: SOCKET_Ward holds the
           room's handling key)
Ash        SM_AshTrench_4m (ember bed between stone kerbs, SOCKET_TrenchLight),
           SM_StackHood_Charred (charred-leather hood over a 1 m bookcase, ember
           edges), SM_SaltBin, SM_AshTongs (ward)
Lead       SM_Floor_Bowed_4m (sags 7 cm at the centre), SM_LedgerBay_Bowed (2 m
           lead-sheeted bay, five bowed shelves with SOCKET_Shelf_n), SM_LedgerStack
Loop       SM_SnowSill_W2 (snow on a W2 window's reveal and a drift below it),
           SM_StackHood_Frost (frost-oak hood with icicles), SM_RibbonStand,
           SM_EndRibbon (ward)
Lodestone  SM_CompassFloor_8m (stone slab, brass compass rose, lead ring),
           SM_StackHood_Lodestone (navy valance with a brass compass rose),
           SM_BayLamp_Shaded (SOCKET_Light), SM_DeadChain (ward)

Hoods sit on top of an SM_Bookcase_Standard (1 m bay, 2.25 m tall, 0.36 deep)
at the same position and yaw, so stack capacity stays the bookcase kit's.

Output: art/blender/kit_closed_stacks.blend, project/assets/models/SM_*.glb
(baked) and models/tiled/SM_*.glb (export_tiled).
"""
import math
import os

import bmesh
import bpy
from mathutils import Matrix, Vector

import mm_common as mm
import build_architecture as ba
import build_bigrooms as bb

PLASTER, WOOD, OAK, STONE, MARBLE, BRASS, IRON, GLASS = range(8)
CHAR, LEAD, FROST, LODE, EMBER, SNOW, SILK, SALT, ASH, LABEL, SHADE, INLAY_GOLD = range(8, 20)
CASE = dict(w=1.0, d=0.36, h=2.25)            # SM_Bookcase_Standard


def materials():
    base = ba.materials()
    base[GLASS] = ba.clear_glass()                     # props' glass is clear, never the panes' glow
    return base + [
        mm.tiling_material('charred_leather'), mm.tiling_material('lead_sheet'),
        mm.tiling_material('frost_oak'), mm.tiling_material('lodestone_cloth'),
        mm.ember_material(),            # glowing seams between crusted coals (was a flat glowing plane)
        mm.flat_material('snow', mm.srgb_to_linear('#EEF2F6'), rough=0.85),
        mm.flat_material('silk_black', mm.srgb_to_linear('#141414'), rough=0.35),
        mm.flat_material('salt', mm.srgb_to_linear('#ECE8DE'), rough=0.95),
        mm.flat_material('ash', mm.srgb_to_linear('#8C8580'), rough=1.0),
        mm.flat_material('ledger_label', mm.srgb_to_linear('#7A2E26'), rough=0.6),
        mm.flat_material('lamp_shade', mm.srgb_to_linear('#1F2A22'), rough=0.5),
        # floor inlay: brass that reads under point lights alone (full metal goes black without reflections)
        mm.flat_material('compass_brass', mm.srgb_to_linear('#C9A23A'), rough=0.4, metal=0.35)]


def finish(name, bm, coll, smooth_angle=35):
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-5)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    ob = mm.new_object(name, bm, coll, materials())
    mm.box_uv(ob, grain={WOOD: 'long', OAK: 'long', FROST: 'long'})
    with bpy.context.temp_override(object=ob, active_object=ob, selected_objects=[ob], selected_editable_objects=[ob]):
        bpy.ops.object.shade_smooth_by_angle(angle=math.radians(smooth_angle))
    return ob


def ring_xz(bm, centre, r, tube, mat, segs=10, axis='y'):
    """A torus-ish ring of short cylinders (chain links, handles)."""
    c = Vector(centre)
    pts = []
    for k in range(segs):
        a = 2 * math.pi * k / segs
        d = Vector((math.cos(a) * r, 0, math.sin(a) * r)) if axis == 'y' else Vector((0, math.cos(a) * r, math.sin(a) * r))
        pts.append(c + d)
    for k in range(segs):
        mm.add_cylinder_between(bm, pts[k], pts[(k + 1) % segs], tube, 5, mat, caps=False)


# ---------------------------------------------------------------- shared --
def build_iron_leaf(name, side, coll):
    """An iron-banded leaf for the P1 portal: plate, riveted straps, a
    stratum IV oxblood ward plate and a heavy ring. Origin at the hinge edge."""
    o = ba.opening('P1')
    w, h, th = o['width'] / 2 - 0.01, o['height'] - 0.01, 0.1
    s = 1 if side == 'L' else -1
    x0, x1 = (0, w) if s > 0 else (-w, 0)
    bm = bmesh.new()
    mm.add_box(bm, (x0, -th / 2, 0), (x1, th / 2, h), IRON)
    for z in [0.25 + (h - 0.5) * k / 4 for k in range(5)]:                                 # straps + rivets
        mm.add_box(bm, (x0, -th / 2 - 0.02, z - 0.06), (x1, -th / 2, z + 0.06), IRON, skip=('+y',))
        for x in [x0 + 0.1 + (w - 0.2) * k / 5 for k in range(6)]:
            mm.add_box(bm, (x - 0.02, -th / 2 - 0.035, z - 0.02), (x + 0.02, -th / 2 - 0.02, z + 0.02), BRASS)
    cx = s * (w - 0.25)
    mm.add_box(bm, (cx - 0.16, -th / 2 - 0.03, 1.45), (cx + 0.16, -th / 2, 1.85), LABEL, skip=('+y',))   # the ward plate
    ring = Matrix.Translation((cx, -th / 2 - 0.06, 1.1)) @ Matrix.Rotation(math.radians(90), 4, 'X')
    before = set(bm.verts)
    mm.add_lathe(bm, [(0.09, -0.012), (0.105, 0.0), (0.09, 0.012)], 14, IRON, cap_top=False, cap_bottom=False)
    bmesh.ops.transform(bm, matrix=ring, verts=bb.new_verts(bm, before))
    ob = finish(name, bm, coll, smooth_angle=30)
    mm.collider_box(f'COL_{name}', (x0, -th / 2, 0), (x1, th / 2, h), coll)
    mm.socket('SOCKET_Hinge', (0, 0, 0), coll, axis='z', swing_deg=95 * s, opening='P1')
    return ob


def build_ward_niche(coll):
    """A stone niche set against a wall (back at y = 0, room side -Y) with an
    iron hook and a little shelf: where an anteroom keeps its handling key."""
    W, D, H = 1.2, 0.4, 2.2
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2, -D, 0), (-W / 2 + 0.15, 0, H), STONE)
    mm.add_box(bm, (W / 2 - 0.15, -D, 0), (W / 2, 0, H), STONE)
    mm.add_box(bm, (-W / 2, -D, H - 0.2), (W / 2, 0, H), STONE)
    mm.add_box(bm, (-W / 2, -D, 0), (W / 2, 0, 0.9), STONE)                                # the sill
    mm.add_box(bm, (-W / 2 + 0.15, -0.04, 0.9), (W / 2 - 0.15, 0, H - 0.2), PLASTER)       # back
    mm.add_box(bm, (-W / 2 + 0.1, -D - 0.04, 0.88), (W / 2 - 0.1, -D + 0.02, 0.94), STONE)  # sill lip
    mm.add_cylinder_between(bm, (0, -0.04, 1.75), (0, -0.2, 1.75), 0.014, 6, IRON)          # hook
    mm.add_cylinder_between(bm, (0, -0.2, 1.75), (0, -0.2, 1.84), 0.014, 6, IRON)
    ob = finish('SM_WardNiche', bm, coll)
    mm.collider_box('COL_WardNiche', (-W / 2, -D, 0), (W / 2, 0, H), coll)
    mm.socket('SOCKET_Ward', (0, -0.22, 0.94), coll, holds='ward', hook=[0, -0.2, 1.8])
    return ob


# ------------------------------------------------------------------- ash --
def build_ash_trench(coll, L=4.0):
    """A 4 m trench run: stone kerbs 0.8 m apart, a bed of embers just below
    their top, ash flecks. Lies on the floor along X (the stacks stand either
    side). SOCKET_TrenchLight at the centre."""
    bm = bmesh.new()
    for sy in (-1, 1):
        mm.add_box(bm, (-L / 2, sy * 0.4 - 0.08, 0), (L / 2, sy * 0.4 + 0.08, 0.16), STONE)
    mm.add_box(bm, (-L / 2, -0.32, 0), (L / 2, 0.32, 0.09), EMBER)
    k = 0
    for i in range(14):
        x = -L / 2 + 0.2 + (L - 0.4) * ((i * 0.618) % 1.0)
        y = -0.25 + 0.5 * ((i * 0.377) % 1.0)
        s = 0.05 + 0.04 * ((i * 0.53) % 1.0)
        mm.add_box(bm, (x - s, y - s * 0.7, 0.09), (x + s, y + s * 0.7, 0.11), ASH)
        k += 1
    ob = finish('SM_AshTrench_4m', bm, coll)
    mm.collider_box('COL_AshTrench_4m', (-L / 2, -0.48, 0), (L / 2, 0.48, 0.16), coll)
    mm.socket('SOCKET_TrenchLight', (0, 0, 0.3), coll, colour='#FF5A1F', intensity=2.5, range=6, flicker=0.35)
    return ob


def build_stack_hood(name, mat, coll, kind):
    """A hood over one SM_Bookcase_Standard (same origin and yaw): side cheeks
    and a top canopy in the stack's material, with kind-specific trim."""
    w, d, h = CASE['w'], CASE['d'], CASE['h']
    bm = bmesh.new()
    t = 0.04
    for sx in (-1, 1):
        mm.add_box(bm, (sx * (w / 2 + t / 2) - t / 2, -d - 0.04, 0), (sx * (w / 2 + t / 2) + t / 2, 0.02, h + 0.1), mat)
    mm.add_box(bm, (-w / 2 - t - 0.04, -d - 0.12, h + 0.1), (w / 2 + t + 0.04, 0.04, h + 0.18), mat)
    if kind == 'charred':                                                                   # a scorched, sagging lip
        for i in range(6):
            x = -w / 2 + 0.08 + i * 0.17
            mm.add_box(bm, (x - 0.07, -d - 0.13, h + 0.04 - 0.03 * (i % 2)), (x + 0.07, -d - 0.1, h + 0.1), mat)
    elif kind == 'frost':                                                                   # icicles under the canopy
        for i in range(9):
            x = -w / 2 + 0.05 + i * 0.112
            L = 0.06 + 0.1 * ((i * 0.618) % 1.0)
            bb.hull(bm, [Vector(p) for p in ((x - 0.015, -d - 0.11, h + 0.1), (x + 0.015, -d - 0.11, h + 0.1),
                                              (x, -d - 0.08, h + 0.1), (x, -d - 0.1, h + 0.1 - L))], SNOW)
        mm.add_box(bm, (-w / 2 - t - 0.04, -d - 0.12, h + 0.18), (w / 2 + t + 0.04, 0.04, h + 0.22), SNOW)
    elif kind == 'lodestone':                                                               # valance + brass compass rose
        mm.add_box(bm, (-w / 2 - t, -d - 0.13, h - 0.08), (w / 2 + t, -d - 0.1, h + 0.1), LODE)
        c = Vector((0, -d - 0.135, h + 0.01))
        for a in range(8):
            ang = math.radians(45 * a)
            r = 0.075 if a % 2 == 0 else 0.045
            tip = c + Vector((math.sin(ang) * r, 0, math.cos(ang) * r))
            side = Vector((math.cos(ang) * 0.012, 0, -math.sin(ang) * 0.012))
            bb.hull(bm, [c + side, c - side, tip, c + side + Vector((0, -0.006, 0)), tip + Vector((0, -0.006, 0))], BRASS)
    ob = finish(name, bm, coll)
    mm.collider_box(f'COL_{name}', (-w / 2 - t, -d - 0.12, h + 0.1), (w / 2 + t, 0.04, h + 0.18), coll)
    return ob


def build_salt_bin(coll):
    bm = bmesh.new()
    W, D, H = 0.8, 0.5, 0.7
    mm.add_box(bm, (-W / 2, -D / 2, 0), (W / 2, D / 2, 0.05), OAK)
    for sx in (-1, 1):
        mm.add_box(bm, (sx * W / 2 - (0.04 if sx > 0 else 0), -D / 2, 0), (sx * W / 2 + (0.04 if sx < 0 else 0), D / 2, H), OAK)
    for sy in (-1, 1):
        mm.add_box(bm, (-W / 2, sy * D / 2 - (0.04 if sy > 0 else 0), 0), (W / 2, sy * D / 2 + (0.04 if sy < 0 else 0), H), OAK)
    mm.add_box(bm, (-W / 2 + 0.04, -D / 2 + 0.04, 0.05), (W / 2 - 0.04, D / 2 - 0.04, H - 0.12), SALT)
    bb.hull(bm, [Vector(p) for p in ((-0.25, -0.15, H - 0.12), (0.25, -0.15, H - 0.12), (-0.25, 0.15, H - 0.12),
                                      (0.25, 0.15, H - 0.12), (0.0, 0.0, H - 0.04))], SALT)
    mm.add_box(bm, (0.1, -0.05, H - 0.1), (0.26, 0.05, H - 0.06), BRASS)                   # the scoop
    mm.add_cylinder_between(bm, (0.18, 0, H - 0.08), (0.18, 0, H + 0.12), 0.012, 6, WOOD)
    ob = finish('SM_SaltBin', bm, coll)
    mm.collider_box('COL_SaltBin', (-W / 2, -D / 2, 0), (W / 2, D / 2, H), coll)
    mm.socket('SOCKET_Salt', (0, 0, H - 0.05), coll, use='salt')
    return ob


def build_ash_tongs(coll):
    """The Ash Stack's handling key: long iron book-tongs, 0.75 m, a pivot
    near the handles, flat jaws lined with charred leather. Origin at the
    pivot; jaws toward +Y."""
    bm = bmesh.new()
    for s in (-1, 1):
        mm.add_cylinder_between(bm, (s * 0.06, -0.22, 0), (s * 0.012, 0, 0), 0.011, 6, IRON)   # handles
        mm.add_cylinder_between(bm, (s * 0.012, 0, 0), (s * 0.03, 0.48, 0), 0.01, 6, IRON)     # arms
        mm.add_box(bm, (s * 0.03 - 0.008, 0.46, -0.05), (s * 0.03 + 0.008, 0.56, 0.05), IRON)  # jaw plates
        mm.add_box(bm, (s * 0.03 - (0.012 if s > 0 else -0.004), 0.47, -0.045), (s * 0.03 - (0.004 if s > 0 else -0.012), 0.55, 0.045), CHAR)
        ring_xz(bm, (s * 0.07, -0.25, 0), 0.03, 0.006, IRON, segs=8, axis='x')                # finger loops
    mm.add_cylinder_between(bm, (0, 0, -0.015), (0, 0, 0.015), 0.018, 8, BRASS)               # pivot
    ob = finish('SM_AshTongs', bm, coll, smooth_angle=40)
    mm.collider_box('COL_AshTongs', (-0.1, -0.28, -0.05), (0.1, 0.56, 0.05), coll)
    mm.socket('SOCKET_Grip', (0, -0.2, 0), coll, held=True, ward='ash-tongs')
    mm.socket('SOCKET_Jaws', (0, 0.52, 0), coll)
    return ob


# ------------------------------------------------------------------ lead --
def build_floor_bowed(coll, size=4.0, sag=0.07, n=8):
    """A stone floor cell that sags at the centre (the Lead Stack's bowed bays)."""
    th = ba.spec()['floor_thickness']
    bm = bmesh.new()
    vs = {}
    for i in range(n + 1):
        for j in range(n + 1):
            x, y = -size / 2 + size * i / n, -size / 2 + size * j / n
            r2 = min(1.0, (x * x + y * y) / (size / 2) ** 2)
            vs[i, j] = bm.verts.new((x, y, -sag * (1 - r2) ** 2))
    for i in range(n):
        for j in range(n):
            f = bm.faces.new((vs[i, j], vs[i + 1, j], vs[i + 1, j + 1], vs[i, j + 1]))
            f.material_index = STONE
    mm.add_box(bm, (-size / 2, -size / 2, -th), (size / 2, size / 2, -sag - 0.01), STONE, skip=('+z',))
    ob = finish('SM_Floor_Bowed_4m', bm, coll, smooth_angle=20)
    mm.collider_box('COL_Floor_Bowed_4m', (-size / 2, -size / 2, -th), (size / 2, size / 2, -sag / 2), coll)
    return ob


def build_ledger_bay(coll, W=2.0, D=0.5, H=2.2, rows=5):
    """A 2 m bay of oak sheeted in lead, five shelves bowed 4 cm at mid-span
    under lead-cased ledgers lying flat (dressing; SOCKET_Shelf_n mark where
    the game shelves the real ones). Back at y = 0, room side -Y."""
    bm = bmesh.new()
    for sx in (-1, 1):
        mm.add_box(bm, (sx * W / 2 - 0.04 * (sx > 0), -D, 0), (sx * W / 2 + 0.04 * (sx < 0), 0, H), OAK)
    mm.add_box(bm, (-W / 2, -0.02, 0), (W / 2, 0, H), LEAD)
    mm.add_box(bm, (-W / 2 - 0.02, -D - 0.02, H), (W / 2 + 0.02, 0.01, H + 0.06), LEAD)
    for r in range(rows):
        z = 0.12 + r * (H - 0.2) / rows
        n = 8
        for k in range(n):                                                                 # a bowed board in 8 pieces
            xa, xb = -W / 2 + 0.04 + (W - 0.08) * k / n, -W / 2 + 0.04 + (W - 0.08) * (k + 1) / n
            m = (xa + xb) / 2
            dz = -0.04 * (1 - (2 * m / W) ** 2)
            mm.add_box(bm, (xa, -D + 0.02, z + dz - 0.03), (xb, -0.02, z + dz), OAK)
        for k in range(5):                                                                 # flat ledgers
            x = -W / 2 + 0.2 + k * 0.38
            dz = -0.04 * (1 - (2 * x / W) ** 2)
            hgt = 0.05 + 0.04 * ((k * r * 0.37 + k * 0.61) % 1.0)
            mm.add_box(bm, (x - 0.15, -D + 0.06, z + dz), (x + 0.15, -0.06, z + dz + hgt), LEAD)
            mm.add_box(bm, (x - 0.05, -D + 0.055, z + dz + 0.01), (x + 0.05, -D + 0.06, z + dz + hgt - 0.01), LABEL, skip=('+y',))
        mm.socket(f'SOCKET_Shelf_{r + 1}', (0, -D / 2, z), coll, form='f', lies_flat=True, slots=5, bowed_cm=4)
    ob = finish('SM_LedgerBay_Bowed', bm, coll)
    # the carcass and a board under each shelf, so the shelves stay open from the front (game core's reach audit,
    # 2026-11-28: one box round the whole bay held every SOCKET_Shelf_n inside it)
    for sx in (-1, 1):
        mm.collider_box(f'COL_LedgerBay_Bowed_Side{"L" if sx < 0 else "R"}',
                        (sx * W / 2 - 0.04 * (sx > 0), -D, 0), (sx * W / 2 + 0.04 * (sx < 0), 0, H), coll)
    mm.collider_box('COL_LedgerBay_Bowed_Back', (-W / 2, -0.02, 0), (W / 2, 0, H), coll)
    mm.collider_box('COL_LedgerBay_Bowed_Top', (-W / 2 - 0.02, -D - 0.02, H), (W / 2 + 0.02, 0.01, H + 0.06), coll)
    for r in range(rows):
        z = 0.12 + r * (H - 0.2) / rows
        mm.collider_box(f'COL_LedgerBay_Bowed_Shelf{r + 1}', (-W / 2 + 0.04, -D + 0.02, z - 0.07), (W / 2 - 0.04, -0.02, z - 0.04), coll)
    return ob


def build_ledger_stack(coll):
    bm = bmesh.new()
    z = 0.0
    for k in range(6):
        h = 0.05 + 0.02 * (k % 3)
        a = math.radians((k * 37) % 13 - 6)
        before = set(bm.verts)
        mm.add_box(bm, (-0.2, -0.15, 0), (0.2, 0.15, h), LEAD)
        mm.add_box(bm, (-0.06, -0.155, 0.01), (0.06, -0.15, h - 0.01), LABEL)
        bmesh.ops.transform(bm, matrix=Matrix.Translation((0, 0, z)) @ Matrix.Rotation(a, 4, 'Z'), verts=bb.new_verts(bm, before))
        z += h
    ob = finish('SM_LedgerStack', bm, coll)
    mm.collider_box('COL_LedgerStack', (-0.22, -0.18, 0), (0.22, 0.18, z), coll)
    return ob


# ------------------------------------------------------------------ loop --
def build_snow_sill(coll):
    """Snow lying in a W2 window's inner reveal (the 2 m wall piece's window,
    sill at 0.9 m) and a drift spilt on the floor below. Origin on the wall
    line at the base; room side -Y. The Loop Stack leaves one window bare."""
    o = ba.opening('W2')
    w, s = o['width'], o['sill']
    t = ba.spec()['wall_thickness']
    bm = bmesh.new()
    pts = []
    for k in range(9):
        x = -w / 2 + 0.03 + (w - 0.06) * k / 8
        hump = 0.05 + 0.04 * math.sin(math.pi * k / 8) + 0.015 * ((k * 0.618) % 1.0)
        pts += [(x, -t / 2 - 0.08, s), (x, t / 2 - 0.05, s), (x, -0.02, s + hump)]
    bb.hull(bm, [Vector(p) for p in pts], SNOW)
    drift = [(x, y, 0.0) for x in (-0.6, 0.6) for y in (-t / 2 - 0.02, -t / 2 - 0.55)]
    drift += [(-0.3, -t / 2 - 0.08, 0.12), (0.3, -t / 2 - 0.08, 0.1), (0.0, -t / 2 - 0.25, 0.08)]
    bb.hull(bm, [Vector(p) for p in drift], SNOW)
    ob = finish('SM_SnowSill_W2', bm, coll, smooth_angle=60)
    return ob


def build_ribbon_stand(coll):
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.001, 0), (0.06, 0), (0.06, 0.015), (0.02, 0.03), (0.012, 0.03), (0.012, 0.24), (0.025, 0.25), (0.001, 0.26)], 12, BRASS)
    mm.add_cylinder_between(bm, (-0.08, 0, 0.245), (0.08, 0, 0.245), 0.006, 6, BRASS)
    ob = finish('SM_RibbonStand', bm, coll, smooth_angle=50)
    mm.collider_box('COL_RibbonStand', (-0.08, -0.06, 0), (0.08, 0.06, 0.26), coll)
    mm.socket('SOCKET_Ward', (0, 0, 0.25), coll, holds='end-ribbon')
    return ob


def build_end_ribbon(coll):
    """The Loop Stack's handling key: a black silk bookmark, 60 cm, draped
    over a bar (both tails hang), with a swallow-tail cut. Origin at the fold."""
    bm = bmesh.new()
    w = 0.014
    for s, L in ((-1, 0.26), (1, 0.3)):
        prev = None
        for k in range(8):
            a = math.radians(90 * min(1, k / 2))
            y = s * 0.012 * math.sin(a) + s * 0.004 * k
            z = -L * k / 7
            cur = (Vector((-w / 2, y, z)), Vector((w / 2, y, z)))
            if prev:
                f = bm.faces.new([bm.verts.new(v) for v in (prev[0], prev[1], cur[1], cur[0])])
                f.material_index = SILK
            prev = cur
        tip = Vector((0, s * 0.04, -L - 0.03))
        f = bm.faces.new([bm.verts.new(v) for v in (prev[0], prev[1], tip)])
        f.material_index = SILK
    ob = finish('SM_EndRibbon', bm, coll, smooth_angle=60)
    mm.collider_box('COL_EndRibbon', (-0.01, -0.05, -0.33), (0.01, 0.05, 0.01), coll)
    mm.socket('SOCKET_Grip', (0, 0, 0), coll, held=True, ward='end-ribbon')
    return ob


# ------------------------------------------------------------- lodestone --
def build_compass_floor(coll, size=8.0):
    """An 8 x 8 m floor slab (replaces four 4 m cells): stone, a lead ring and
    a 16-point brass compass rose, raised 3 mm so the light catches it."""
    th = ba.spec()['floor_thickness']
    bm = bmesh.new()
    mm.add_box(bm, (-size / 2, -size / 2, -th), (size / 2, size / 2, 0), STONE, skip=('-z',))
    segs = 48
    for r0, r1, mat in ((3.2, 3.35, LEAD), (2.6, 2.66, INLAY_GOLD)):
        for k in range(segs):
            a0, a1 = 2 * math.pi * k / segs, 2 * math.pi * (k + 1) / segs
            q = [Vector((math.cos(a) * r, math.sin(a) * r, z)) for a, r in ((a0, r0), (a1, r0), (a1, r1), (a0, r1)) for z in (0, 0.003)]
            bb.hull(bm, q, mat)
    for k in range(16):
        ang = 2 * math.pi * k / 16
        L = 3.0 if k % 4 == 0 else 1.9 if k % 2 == 0 else 1.2
        side = 0.16 if k % 4 == 0 else 0.1
        d = Vector((math.cos(ang), math.sin(ang), 0))
        n = Vector((-d.y, d.x, 0))
        pts = [n * side, -n * side, d * L]
        bb.hull(bm, [p + Vector((0, 0, z)) for p in pts for z in (0.0, 0.003 + 0.002 * (k % 2 == 0))], INLAY_GOLD)
    ob = finish('SM_CompassFloor_8m', bm, coll)
    mm.collider_box('COL_CompassFloor_8m', (-size / 2, -size / 2, -th), (size / 2, size / 2, 0), coll)
    mm.socket('SOCKET_North', (0, 3.0, 0.01), coll, note='the rose points the Directed Order; on S it is turned back')
    return ob


def build_bay_lamp(coll):
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.001, 0), (0.16, 0), (0.16, 0.03), (0.05, 0.06), (0.02, 0.08)], 14, BRASS)
    mm.add_cylinder_between(bm, (0, 0, 0.08), (0, 0, 1.45), 0.015, 8, BRASS)
    mm.add_lathe(bm, [(0.08, 1.38), (0.22, 1.5), (0.22, 1.52), (0.07, 1.62), (0.06, 1.62)], 16, SHADE, cap_top=False, cap_bottom=False)
    mm.add_lathe(bm, [(0.001, 1.43), (0.04, 1.45), (0.03, 1.52), (0.001, 1.54)], 10, GLASS)
    ob = finish('SM_BayLamp_Shaded', bm, coll, smooth_angle=50)
    mm.collider_box('COL_BayLamp_Shaded', (-0.16, -0.16, 0), (0.16, 0.16, 1.62), coll)
    mm.socket('SOCKET_Light', (0, 0, 1.46), coll, colour='#FFB347', intensity=1.6, range=4, flicker=0)
    return ob


def build_dead_chain(coll):
    """The Lodestone Stack's handling key: a length of demagnetised iron chain
    (22 links), coiled on itself with one end hanging. Origin at the coil base."""
    bm = bmesh.new()
    k = 0
    for i in range(16):                                                                    # the coil
        a = 2 * math.pi * i / 8
        r = 0.11 + 0.03 * (i // 8)
        c = Vector((math.cos(a) * r, math.sin(a) * r, 0.02 + 0.035 * (i // 8)))
        before = set(bm.verts)
        ring_xz(bm, (0, 0, 0), 0.03, 0.007, IRON, segs=8, axis='y' if i % 2 else 'x')
        bmesh.ops.transform(bm, matrix=Matrix.Translation(c) @ Matrix.Rotation(a, 4, 'Z') @ Matrix.Rotation(math.radians(90), 4, 'X'),
                            verts=bb.new_verts(bm, before))
    for i in range(6):                                                                     # the tail, off the coil
        c = Vector((0.15 + 0.05 * i, 0.0, 0.02))
        before = set(bm.verts)
        ring_xz(bm, (0, 0, 0), 0.03, 0.007, IRON, segs=8, axis='y' if i % 2 else 'x')
        bmesh.ops.transform(bm, matrix=Matrix.Translation(c) @ Matrix.Rotation(math.radians(90), 4, 'Y'), verts=bb.new_verts(bm, before))
    ob = finish('SM_DeadChain', bm, coll, smooth_angle=50)
    mm.collider_box('COL_DeadChain', (-0.17, -0.17, 0), (0.45, 0.17, 0.12), coll)
    mm.socket('SOCKET_Grip', (0.4, 0, 0.02), coll, held=True, ward='dead-chain')
    return ob


def modules():
    return [
        ('SM_IronDoor_Leaf_L', lambda c: build_iron_leaf('SM_IronDoor_Leaf_L', 'L', c)),
        ('SM_IronDoor_Leaf_R', lambda c: build_iron_leaf('SM_IronDoor_Leaf_R', 'R', c)),
        ('SM_WardNiche', build_ward_niche),
        ('SM_AshTrench_4m', build_ash_trench),
        ('SM_StackHood_Charred', lambda c: build_stack_hood('SM_StackHood_Charred', CHAR, c, 'charred')),
        ('SM_SaltBin', build_salt_bin),
        ('SM_AshTongs', build_ash_tongs),
        ('SM_Floor_Bowed_4m', build_floor_bowed),
        ('SM_LedgerBay_Bowed', build_ledger_bay),
        ('SM_LedgerStack', build_ledger_stack),
        ('SM_SnowSill_W2', build_snow_sill),
        ('SM_StackHood_Frost', lambda c: build_stack_hood('SM_StackHood_Frost', FROST, c, 'frost')),
        ('SM_RibbonStand', build_ribbon_stand),
        ('SM_EndRibbon', build_end_ribbon),
        ('SM_CompassFloor_8m', build_compass_floor),
        ('SM_StackHood_Lodestone', lambda c: build_stack_hood('SM_StackHood_Lodestone', LODE, c, 'lodestone')),
        ('SM_BayLamp_Shaded', build_bay_lamp),
        ('SM_DeadChain', build_dead_chain),
    ]


def main(only=None, save_blend=True):
    mm.reset_scene()
    root = mm.collection('ClosedStacks')
    out = {}
    for name, fn in modules():
        if only and name not in only:
            continue
        ob = fn(mm.collection(name, root))
        out[name] = {'tris': mm.tri_count(ob), 'dims': [round(d, 2) for d in ob.dimensions]}
    if save_blend:
        save()
    return out


def save():
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_closed_stacks.blend'))


def bake_export(name, size=None):
    ob = bpy.data.objects[name]
    bpy.context.view_layer.objects.active = ob
    coll = ob.users_collection[0]
    if not ob.data.materials[0].name.endswith('_Baked'):
        mm.bake_prop(ob, name, size or (1024 if max(ob.dimensions) > 1.5 else 512))
    return mm.glb_mesh_names(mm.export_glb(coll, name))[0][0]
