# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Big-room architecture (the design ruling 2026-11-26, GDD §4.1): rooms of 186 m²
and more, several floors, rooms within rooms, joined by PORTAL doors.

Same conventions as build_architecture.py (1 m grid, 3 m storey, walls 0.30
thick centred on their grid line, origin at the base centre, room side -Y,
floors' top at z = 0) and the same materials, so the two kits mix. New
modules are 4 m wide and 3 / 6 / 9 m tall (kit_spec.json architecture.big_rooms):

Walls      SM_Wall_{Plaster,Panelled}_4m_{6,9}, SM_Wall_Lancet_W4_4m_9,
           SM_Wall_Clerestory_W3_4m_9, SM_Wall_Arch_A2_4m_6, SM_Wall_Door_D1_4m_6,
           SM_Window_W3, SM_Window_W4
Floors     SM_Floor_{Stone,Marble,Planks}_4m, SM_Ceiling_Coffered_4m,
           SM_Ceiling_Skylight_4m (a glazed lantern: long light shafts)
Upper      SM_Mezzanine_4m (deck, walk at its origin height), SM_Gallery_4m
floors     (1.5 m walkway on brackets), SM_Railing_4m, SM_Railing_Post,
           SM_Post_3m (timber post under deck corners)
Stairs     SM_Stair_Grand_3m (2.4 m wide, balustraded), SM_Stair_Spiral_Iron
           (r 0.9 m, one storey), SM_Ladder_Fixed_3m
Colonnade  SM_Column_6m, SM_Arch_Span_4m (springs between two columns 4 m apart)
Rooms in   SM_Carrel (study booth), SM_Alcove_4m (vaulted recess behind an A2
rooms      arch), SM_Screen_Lattice_2m, SM_VaultDoor (+ frame)
Portals    SM_Wall_Portal_P1_4m (4 x 6 m wall with a stone surround and name
           plate), SM_PortalDoor_Leaf_L / _R, SM_Portal_Threshold (inlaid
           floor slab), SM_Portal_Veil (the dim glow filling an open portal)

Output: art/blender/kit_bigrooms.blend, project/assets/models/SM_*.glb
(baked) and models/tiled/SM_*.glb (export_tiled).
"""
import math
import os

import bmesh
import bpy
from mathutils import Matrix, Vector

import mm_common as mm
import build_architecture as ba

PLASTER, WOOD, OAK, STONE, MARBLE, BRASS, IRON, GLASS, VEIL, INLAY, PLATE, IRON_WORN = range(12)   # IRON_WORN: finish() adds it


def materials():
    return ba.materials() + [
        mm.flat_material('portal_veil', mm.srgb_to_linear('#2A2620'), rough=1.0,
                         emission=mm.srgb_to_linear('#E9E4D6'), strength=0.35),
        mm.flat_material('portal_inlay', mm.srgb_to_linear('#C9A23A'), rough=0.3, metal=1.0,
                         emission=mm.srgb_to_linear('#E8C872'), strength=0.6)]


def plate_material():
    """The portal's name plate: plain polished brass (playtest 2026-11-27b: in the tiled brass it read as a dark,
    gritty patch on the lintel). Kept out of materials(): other kits extend that list by index."""
    return mm.flat_material('plate_brass', mm.srgb_to_linear('#C9A24C'), rough=0.38, metal=0.35)   # full metal read black


def big():
    return mm.spec()['architecture']['big_rooms']


def finish(name, bm, coll, smooth_angle=35):
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-5)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    ob = mm.new_object(name, bm, coll, materials() + [plate_material(), mm.tiling_material('iron_worn')])
    mm.box_uv(ob, grain={WOOD: 'long', OAK: 'long'})
    with bpy.context.temp_override(object=ob, active_object=ob, selected_objects=[ob], selected_editable_objects=[ob]):
        bpy.ops.object.shade_smooth_by_angle(angle=math.radians(smooth_angle))
    return ob


def new_verts(bm, before):
    return [v for v in bm.verts if v not in before]


def xf(bm, before, mtx):
    bmesh.ops.transform(bm, matrix=mtx, verts=new_verts(bm, before))


def hull(bm, pts, mat):
    res = bmesh.ops.convex_hull(bm, input=[bm.verts.new(p) for p in pts])
    for f in [g for g in res['geom'] if isinstance(g, bmesh.types.BMFace)]:
        f.material_index = mat


# ---------------------------------------------------------------- walls --
def build_wall(name, W, H, holes=(), panelled=False, coll=None, cornice=False):
    """ba.wall + wainscot. The string courses and cornice are not baked in (#252: they crossed the lancets' glass, were
    missing over the portals, and a 6 m piece under a 3 m top-up put its cornice at 5.65 m): each room's trim is one piece
    of its own, from its layout (tools/trim_plan.py, build_trim.py). cornice=True makes the old baked bands."""
    bm = bmesh.new()
    ba.wall(bm, W, H, holes)
    if panelled:
        ba.wainscot(bm, W, holes, height=2.4)
    t = ba.spec()['wall_thickness']
    if cornice and H > 3.01:
        mm.add_box(bm, (-W / 2, -t / 2 - 0.12, H - 0.35), (W / 2, -t / 2, H - 0.2), PLASTER, skip=('+y',))
        mm.add_box(bm, (-W / 2, -t / 2 - 0.06, H - 0.2), (W / 2, -t / 2, H - 0.1), PLASTER, skip=('+y',))
        for z in [3.0 * k for k in range(1, int(H / 3.0)) if 3.0 * k < H - 0.5]:          # string course per storey
            mm.add_box(bm, (-W / 2, -t / 2 - 0.05, z - 0.08), (W / 2, -t / 2, z), STONE, skip=('+y',))
    ob = finish(name, bm, coll)
    ba.wall_colliders(name, W, H, holes, coll)
    for o, cx in holes:
        kind = 'Window' if o['cls'].startswith('W') else 'Doorway'
        mm.socket(f'SOCKET_{kind}_{o["cls"]}', (cx, 0, o['sill']), coll, opening=o['cls'], width=o['width'],
                  height=o['height'], wall_thickness=t)
    return ob


def build_portal_wall(coll):
    """4 x 6 m wall with the P1 portal opening: a stone surround (jambs, a
    lintel with a keystone), a brass name plate for the destination, and solid
    wall behind the leaves (there is no other side: the door is a portal)."""
    o = ba.opening('P1')
    W, H = 4.0, 6.0
    t = ba.spec()['wall_thickness']
    w, h = o['width'], o['height']
    bm = bmesh.new()
    ba.wall(bm, W, H, [(o, 0)])
    ba.wainscot(bm, W, [(o, 0)], height=2.4)
    y = -t / 2
    for sx in (-1, 1):                                                                     # jambs
        x0, x1 = (-w / 2 - 0.35, -w / 2) if sx < 0 else (w / 2, w / 2 + 0.35)
        mm.add_box(bm, (x0, y - 0.12, 0), (x1, y + 0.02, h), STONE, skip=('+y',))
        mm.add_box(bm, (x0 - 0.04 * (sx < 0), y - 0.16, 0), (x1 + 0.04 * (sx > 0), y + 0.02, 0.3), STONE, skip=('+y',))
    mm.add_box(bm, (-w / 2 - 0.45, y - 0.16, h), (w / 2 + 0.45, y + 0.02, h + 0.55), STONE, skip=('+y',))   # lintel
    mm.add_box(bm, (-w / 2 - 0.55, y - 0.22, h + 0.55), (w / 2 + 0.55, y + 0.02, h + 0.7), STONE, skip=('+y',))
    hull(bm, [Vector((x, yy, z)) for x, z in ((-0.22, h + 0.7), (0.22, h + 0.7), (-0.15, h + 0.1), (0.15, h + 0.1))
              for yy in (y - 0.24, y + 0.0)], STONE)                                      # keystone
    mm.add_box(bm, (-0.6, y - 0.28, h + 0.17), (0.6, y - 0.25, h + 0.42), PLATE)                          # name plate, over the keystone
    for z0, z1 in ((h + 0.17, h + 0.19), (h + 0.40, h + 0.42)):                                           # its raised rim
        mm.add_box(bm, (-0.6, y - 0.29, z0), (0.6, y - 0.28, z1), PLATE, skip=('+y',))
    for x0, x1 in ((-0.6, -0.58), (0.58, 0.6)):
        mm.add_box(bm, (x0, y - 0.29, h + 0.19), (x1, y - 0.28, h + 0.40), PLATE, skip=('+y',))
    mm.add_box(bm, (-w / 2, -t / 2 + 0.02, 0), (w / 2, -t / 2 + 0.06, h), PLASTER)            # blind back of the opening
    for sx in (-1, 1):                                                                     # iron pintles
        for z in (0.4, h - 0.5):
            mm.add_cylinder_between(bm, (sx * w / 2, y - 0.03, z), (sx * w / 2, y - 0.03, z + 0.18), 0.025, 6, IRON)
    ob = finish('SM_Wall_Portal_P1_4m', bm, coll)
    ba.wall_colliders('SM_Wall_Portal_P1_4m', W, H, [], coll)                              # solid: you go THROUGH, not past
    sp = big()['portal']['spawn_m']
    mm.socket('SOCKET_Portal', (0, y - 0.8, 0), coll, portal='', to='', spawn=sp, facing='-y', opening='P1')
    mm.socket('SOCKET_HingeL', (-w / 2, y - 0.04, 0), coll, holds='SM_PortalDoor_Leaf_L', axis='z', swing_deg=100)
    mm.socket('SOCKET_HingeR', (w / 2, y - 0.04, 0), coll, holds='SM_PortalDoor_Leaf_R', axis='z', swing_deg=-100)
    mm.socket('SOCKET_Label', (0, y - 0.29, h + 0.3), coll, size=[1.2, 0.25], text='destination')
    mm.socket('SOCKET_PortalLight', (0, y - 0.5, h * 0.6), coll, light='destination', note='a frame of the far room\'s light')
    mm.socket('SOCKET_Veil', (0, -t / 2 + 0.01, 0), coll, holds='SM_Portal_Veil')
    return ob


def build_portal_leaf(name, side, coll):
    """One leaf of the paired portal door: oak with a carved border and a
    brass ring; origin at the hinge edge, closing along +X (L) or -X (R)."""
    o = ba.opening('P1')
    w, h, th = o['width'] / 2 - 0.01, o['height'] - 0.01, 0.08
    s = 1 if side == 'L' else -1
    bm = bmesh.new()
    x0, x1 = (0, w) if s > 0 else (-w, 0)
    mm.add_box(bm, (x0, -th / 2, 0), (x1, th / 2, h), OAK)
    for z0, z1 in ((0.25, h * 0.45), (h * 0.5, h - 0.25)):                                 # raised panels
        mm.add_box(bm, (x0 + 0.15, -th / 2 - 0.025, z0), (x1 - 0.15, -th / 2, z1), WOOD, skip=('+y',))
    for z in (0.3, h - 0.35):                                                              # strap hinges
        mm.add_box(bm, (min(0, s * w * 0.7), -th / 2 - 0.035, z - 0.04), (max(0, s * w * 0.7), -th / 2 - 0.025, z + 0.04), IRON)
    cx = s * (w - 0.18)
    ring = Matrix.Translation((cx, -th / 2 - 0.05, 1.05)) @ Matrix.Rotation(math.radians(90), 4, 'X')
    before = set(bm.verts)
    mm.add_lathe(bm, [(0.07, -0.008), (0.08, 0.0), (0.07, 0.008)], 14, BRASS, cap_top=False, cap_bottom=False)
    bmesh.ops.transform(bm, matrix=ring, verts=new_verts(bm, before))
    mm.add_box(bm, (cx - 0.04, -th / 2 - 0.04, 1.08), (cx + 0.04, -th / 2, 1.16), BRASS)
    ob = finish(name, bm, coll, smooth_angle=30)
    mm.collider_box(f'COL_{name}', (x0, -th / 2, 0), (x1, th / 2, h), coll)
    mm.socket('SOCKET_Hinge', (0, 0, 0), coll, axis='z', swing_deg=100 * s, opening='P1')
    return ob


def build_portal_threshold(coll):
    """The inlaid slab in front of a portal: dark stone with a brass line
    along the door and a half-ring opening into the room, faintly lit. Its top
    stands 1 cm proud of the floor (z = 0.01): flush, it fought the floor or deck
    it lies on and the ring drew dashed (playtest 2026-11-27). Origin at the wall line."""
    L, D = big()['portal']['threshold']
    top = 0.01
    bm = bmesh.new()
    mm.add_box(bm, (-L / 2, -D, -0.1), (L / 2, -0.15, top), STONE, skip=('-z',))
    mm.add_box(bm, (-L / 2 + 0.1, -0.32, top - 0.004), (L / 2 - 0.1, -0.26, top + 0.003), INLAY, skip=('-z',))
    n, R = 20, 1.05
    for i in range(n):
        a0, a1 = math.pi * i / n, math.pi * (i + 1) / n
        p0 = Vector((R * math.cos(a0), -0.3 - R * math.sin(a0), top))
        p1 = Vector((R * math.cos(a1), -0.3 - R * math.sin(a1), top))
        mm.add_cylinder_between(bm, p0, p1, 0.012, 6, INLAY, caps=False)
    ob = finish('SM_Portal_Threshold', bm, coll, smooth_angle=20)
    mm.collider_box('COL_Portal_Threshold', (-L / 2, -D, -0.1), (L / 2, -0.15, top), coll)
    return ob


def build_portal_veil(coll):
    """Fills the portal opening behind the leaves with a dim paper-light, for
    the moment the doors part (the game fades it up during the transition)."""
    o = ba.opening('P1')
    bm = bmesh.new()
    mm.add_box(bm, (-o['width'] / 2, -0.005, 0), (o['width'] / 2, 0.005, o['height']), VEIL,
               skip=('-x', '+x', '-z', '+z', '+y'))
    ob = finish('SM_Portal_Veil', bm, coll)
    return ob


# ------------------------------------------------------ floors, ceilings --
def _floor(name, mat, coll, size=4.0):
    bm = bmesh.new()
    th = ba.spec()['floor_thickness']
    mm.add_box(bm, (-size / 2, -size / 2, -th), (size / 2, size / 2, 0), mat, skip=('-z',))
    ob = finish(name, bm, coll)
    mm.collider_box(f'COL_{name}', (-size / 2, -size / 2, -th), (size / 2, size / 2, 0), coll)
    return ob


def build_ceiling_coffered(coll, size=4.0):
    bm = bmesh.new()
    th = ba.spec()['floor_thickness']
    mm.add_box(bm, (-size / 2, -size / 2, 0), (size / 2, size / 2, th), PLASTER, skip=('+z',))
    for k in (-1, 0, 1):                                                                   # a 2 x 2 coffer grid
        a = k * size / 2
        mm.add_box(bm, (-size / 2, a - 0.12, -0.3), (size / 2, a + 0.12, 0), WOOD, skip=('+z',))
        mm.add_box(bm, (a - 0.12, -size / 2, -0.3), (a + 0.12, size / 2, 0), WOOD, skip=('+z',))
    ob = finish('SM_Ceiling_Coffered_4m', bm, coll)
    mm.collider_box('COL_Ceiling_Coffered_4m', (-size / 2, -size / 2, -0.3), (size / 2, size / 2, th), coll)
    return ob


def build_ceiling_skylight(coll, size=4.0):
    """A glazed lantern 2.8 m square rising 1.2 m above the ceiling: the light
    shaft source for tall rooms (SOCKET_Skylight carries the light spec)."""
    bm = bmesh.new()
    th = ba.spec()['floor_thickness']
    hole, up = 1.4, 1.2
    for (x0, x1, y0, y1) in ((-2, 2, -2, -hole), (-2, 2, hole, 2), (-2, -hole, -hole, hole), (hole, 2, -hole, hole)):
        mm.add_box(bm, (x0, y0, 0), (x1, y1, th), PLASTER, skip=('+z',))
    for sx in (-1, 1):                                                                     # lantern upstands
        mm.add_box(bm, (sx * hole - 0.06 * (sx > 0), -hole, th), (sx * hole + 0.06 * (sx < 0), hole, th + 0.3), OAK)
        mm.add_box(bm, (-hole, sx * hole - 0.06 * (sx > 0), th), (hole, sx * hole + 0.06 * (sx < 0), th + 0.3), OAK)
    top = th + 0.3
    for sx in (-1, 1):                                                                     # four hipped glass panes
        hull(bm, [Vector(p) for p in ((-hole, sx * hole, top), (hole, sx * hole, top), (-0.3, sx * 0.3, top + up),
                                       (0.3, sx * 0.3, top + up))], GLASS)
        hull(bm, [Vector(p) for p in ((sx * hole, -hole, top), (sx * hole, hole, top), (sx * 0.3, -0.3, top + up),
                                       (sx * 0.3, 0.3, top + up))], GLASS)
    for cx, cy in ((-1, -1), (1, -1), (-1, 1), (1, 1)):                                    # hip rafters
        mm.add_cylinder_between(bm, (cx * hole, cy * hole, top), (cx * 0.3, cy * 0.3, top + up), 0.04, 6, OAK)
    mm.add_box(bm, (-0.32, -0.32, top + up - 0.02), (0.32, 0.32, top + up + 0.06), OAK)
    ob = finish('SM_Ceiling_Skylight_4m', bm, coll, smooth_angle=20)
    mm.collider_box('COL_Ceiling_Skylight_4m', (-size / 2, -size / 2, 0), (size / 2, size / 2, th), coll)
    mm.socket('SOCKET_Skylight', (0, 0, 0), coll, light='paper-light', area_m=7.84, shaft=True,
              colour='#E9E4D6', note='a long shaft to the floor: directional or spot, dust motes in it')
    return ob


# ---------------------------------------------------- galleries, decks --
def build_mezzanine(coll, size=4.0):
    """A 4 x 4 m deck: oak boards on joists, walking surface at the origin
    (place at z = 3 or 6). Edges are bare: add SM_Railing_4m where open and
    SM_Post_3m under the corners that don't meet a wall."""
    d = big()['deck']
    bm = bmesh.new()
    mm.add_box(bm, (-size / 2, -size / 2, -0.06), (size / 2, size / 2, 0), OAK)
    for k in range(5):                                                                     # joists every 1 m
        x = -size / 2 + 0.1 + (size - 0.2) * k / 4
        mm.add_box(bm, (x - 0.08, -size / 2, -d), (x + 0.08, size / 2, -0.06), WOOD, skip=('+z',))
    for sy in (-1, 1):                                                                     # edge beams
        mm.add_box(bm, (-size / 2, sy * size / 2 - 0.12 * (sy > 0), -d - 0.05), (size / 2, sy * size / 2 + 0.12 * (sy < 0), -0.06), WOOD)
    ob = finish('SM_Mezzanine_4m', bm, coll)
    mm.collider_box('COL_Mezzanine_4m', (-size / 2, -size / 2, -d - 0.05), (size / 2, size / 2, 0), coll)
    for sx in (-1, 1):
        for sy in (-1, 1):
            mm.socket(f'SOCKET_Post_{"L" if sx < 0 else "R"}{"F" if sy < 0 else "B"}', (sx * (size / 2 - 0.12), sy * (size / 2 - 0.12), -d - 0.05),
                      coll, holds='SM_Post_3m', optional=True)
    return ob


def build_gallery(coll, length=4.0, D=None, name='SM_Gallery_4m', brackets=None):
    """A 4 m run of wall gallery (1.5 m deep; _D2 / _D25 variants 2 and 2.5 m)
    on carved brackets; origin at the wall edge, walking surface at z = 0
    (place at 3 or 6 m). The open edge takes SM_Railing_4m at y = -D.
    brackets: the brackets' x (default: 0.35 m in from each end and the middle). Over an opening a bracket
    would hang in front of its head (playtest 2026-11-27b), so _Arch has none in the middle."""
    D = D or big()['gallery_depth']
    bm = bmesh.new()
    mm.add_box(bm, (-length / 2, -D, -0.16), (length / 2, 0, 0), OAK)
    mm.add_box(bm, (-length / 2, -D - 0.04, -0.3), (length / 2, -D + 0.08, -0.12), WOOD)   # fascia
    for x in ((-length / 2 + 0.35, 0, length / 2 - 0.35) if brackets is None else brackets):
        vs = [Vector(p) for p in ((x - 0.05, 0, -0.16), (x - 0.05, 0, -1.1), (x - 0.05, -D * 0.85, -0.16))]
        hull(bm, vs + [Vector((x + 0.05, v.y, v.z)) for v in vs], WOOD)
    ob = finish(name, bm, coll)
    mm.collider_box(f'COL_{name[3:]}', (-length / 2, -D - 0.04, -0.3), (length / 2, 0, 0), coll)
    mm.socket('SOCKET_Railing', (0, -D + 0.04, 0), coll, holds='SM_Railing_4m')
    return ob


def build_railing(coll, length=4.0):
    """Balustrade run: handrail, base rail and turned balusters. Origin at the
    base centre, the rail line along X; place along an open deck edge."""
    h, pitch = big()['rail_height'], big()['baluster_pitch']
    bm = bmesh.new()
    mm.add_box(bm, (-length / 2, -0.04, h - 0.06), (length / 2, 0.04, h), WOOD)
    mm.add_box(bm, (-length / 2, -0.035, 0), (length / 2, 0.035, 0.07), WOOD)
    prof = [(0.02, 0.07), (0.03, 0.14), (0.017, 0.34), (0.032, 0.54), (0.017, 0.76), (0.024, h - 0.06)]
    n = int(round(length / pitch))
    for i in range(n):
        mm.add_lathe(bm, prof, 6, WOOD, axis_origin=(-length / 2 + pitch * (i + 0.5), 0, 0), cap_top=False, cap_bottom=False)
    ob = finish('SM_Railing_4m', bm, coll)
    mm.collider_box('COL_Railing_4m', (-length / 2, -0.05, 0), (length / 2, 0.05, h + 0.1), coll)
    return ob


def build_railing_post(coll):
    h = big()['rail_height']
    bm = bmesh.new()
    mm.add_box(bm, (-0.07, -0.07, 0), (0.07, 0.07, h + 0.15), WOOD)
    mm.add_lathe(bm, [(0.08, h + 0.15), (0.06, h + 0.22), (0.035, h + 0.27), (0.001, h + 0.3)], 8, WOOD)
    ob = finish('SM_Railing_Post', bm, coll)
    mm.collider_box('COL_Railing_Post', (-0.07, -0.07, 0), (0.07, 0.07, h + 0.3), coll)
    return ob


def build_post(coll):
    """Timber post with a plain base and a bolster, 3 m (floor to deck underside)."""
    bm = bmesh.new()
    mm.add_box(bm, (-0.16, -0.16, 0), (0.16, 0.16, 0.2), STONE)
    mm.add_box(bm, (-0.12, -0.12, 0.2), (0.12, 0.12, 2.65), WOOD)
    mm.add_box(bm, (-0.3, -0.12, 2.65), (0.3, 0.12, 3.0 - big()['deck'] - 0.05), WOOD)
    ob = finish('SM_Post_3m', bm, coll)
    mm.collider_box('COL_Post_3m', (-0.16, -0.16, 0), (0.16, 0.16, 2.7), coll)
    return ob


# ------------------------------------------------------------- stairs --
def build_grand_stair(coll):
    """One storey of grand stair: 2.4 m wide stone flight with oak strings,
    balustrades both sides and newel posts. Origin at the foot, centre; climbs
    +Y to SOCKET_StairTop at (0, run, 3)."""
    g = big()['grand_stair']
    W, R, n, go = g['width'], g['rise'], g['steps'], g['going']
    r, L = R / n, n * go
    bm = bmesh.new()
    for i in range(n):
        mm.add_box(bm, (-W / 2, i * go, 0), (W / 2, (i + 1) * go + 0.03, (i + 1) * r), STONE, skip=('-z',))
        # nosing in oak, like the strings (playtest 2026-11-27b: in the marble floor's material its checker tiles
        # ran along every nosing edge)
        mm.add_box(bm, (-W / 2, i * go - 0.02, (i + 1) * r - 0.02), (W / 2, i * go + 0.03, (i + 1) * r + 0.015), OAK)
    h = big()['rail_height']
    for sx in (-1, 1):
        x = sx * (W / 2 + 0.04)
        hull(bm, [Vector(p) for p in ((x - 0.07, -0.05, 0), (x + 0.07, -0.05, 0), (x - 0.07, L, R - 0.25), (x + 0.07, L, R - 0.25),
                                       (x - 0.07, -0.05, 0.35), (x + 0.07, -0.05, 0.35), (x - 0.07, L, R + 0.25), (x + 0.07, L, R + 0.25))], OAK)
        mm.add_cylinder_between(bm, (x, 0.1, 0.35 + h), (x, L - 0.1, R + 0.25 + h - 0.1), 0.04, 8, WOOD)       # handrail
        for i in range(0, n, 1):
            y = (i + 0.5) * go
            z0 = 0.35 + (R - 0.0) * y / L
            mm.add_cylinder_between(bm, (x, y, z0), (x, y, z0 + h - 0.08), 0.018, 6, WOOD, caps=False)
        for y, z in ((0.0, 0.0), (L, R)):                                                   # newels
            mm.add_box(bm, (x - 0.1, y - 0.1, z), (x + 0.1, y + 0.1, z + h + 0.3), WOOD)
            mm.add_lathe(bm, [(0.1, z + h + 0.3), (0.07, z + h + 0.38), (0.001, z + h + 0.5)], 8, WOOD, axis_origin=(x, y, 0))
    ob = finish('SM_Stair_Grand_3m', bm, coll, smooth_angle=10)
    mm.collider_hull('COL_Stair_Grand_Ramp', [Vector((x, y, z)) for x in (-W / 2, W / 2)
                                              for y, z in ((0, 0), (L, R), (L, 0), (0, r))], coll)
    for sx in (-1, 1):
        mm.collider_hull(f'COL_Stair_Grand_Rail_{"L" if sx < 0 else "R"}',
                         [Vector((sx * (W / 2 + 0.04) + dx, y, z)) for dx in (-0.08, 0.08) for y, z in ((0, 0), (L, R), (0, 0.35 + h), (L, R + h))], coll)
    mm.socket('SOCKET_StairTop', (0, L, R), coll, rise=R, run=L)
    return ob


def build_spiral_iron(coll, hatch=False, name='SM_Stair_Spiral_Iron'):
    """Small cast-iron spiral to a mezzanine: r 0.9 m, one 3 m storey, 14
    treads, climbs counter-clockwise from +X; origin at the column foot.
    hatch: up through a floor that a trapdoor closes (_Hatch, the Vestibule's undercroft stair, playtest
    2026-11-27b): no top tread (the floor's edge is the last step) and the column and rail stop 11 cm under
    the floor, so the leaf and its battens close over them."""
    s = big()['spiral_stair']
    R, H, n = s['radius'], s['rise'], s['steps']
    rise = H / n
    OPEN = 2                    # the top treads with no rail (below)
    bm = bmesh.new()
    mm.add_cylinder_between(bm, (0, 0, 0), (0, 0, H - 0.11 if hatch else H + 1.0), 0.07, 10, IRON_WORN)
    rail = []
    for i in range(n - 1 if hatch else n):
        a0, a1 = 2 * math.pi * 0.85 * i / n, 2 * math.pi * 0.85 * (i + 1.1) / n
        z = (i + 1) * rise
        hull(bm, [Vector((rr * math.cos(a), rr * math.sin(a), zz)) for rr in (0.07, R) for a in (a0, a1) for zz in (z - 0.04, z)], IRON_WORN)
        am = (a0 + a1) / 2
        base = Vector(((R - 0.04) * math.cos(am), (R - 0.04) * math.sin(am), z))
        post = min(0.95, H - 0.11 - z) if hatch else 0.95                                 # under the hatch: cut short
        if post > 0.05 and (hatch or i < n - OPEN):                       # the rail ends where the top treads are stepped off
            mm.add_cylinder_between(bm, base, base + Vector((0, 0, post)), 0.012, 5, IRON_WORN, caps=False)
            rail.append(base + Vector((0, 0, post)))
    for a, b in zip(rail, rail[1:]):
        mm.add_cylinder_between(bm, a, b, 0.022, 6, IRON_WORN, caps=False)
    ob = finish(name, bm, coll, smooth_angle=30)
    # one collider per tread, cut to its own share of the turn and solid down to the tread below's top, and the column
    # (physics' walk audit, 2026-11-28: a single solid column the full height can't be walked by the advanced
    # controller, and the Catalogue Hall's 6 m gallery was out of reach)
    for i in range(n - 1 if hatch else n):
        a = [2 * math.pi * 0.85 * (i + f) / n for f in (0.0, 0.5, 1.0)]
        pts = [Vector((rr * math.cos(t), rr * math.sin(t), z)) for rr in (0.0, R) for t in a for z in (i * rise, (i + 1) * rise)]
        mm.collider_hull(f'COL_{name[3:]}_{i}', pts, coll)
    mm.collider_box(f'COL_{name[3:]}_Column', (-0.07, -0.07, 0), (0.07, 0.07, H - 0.11 if hatch else H + 1.0), coll)
    # the rail stops a body (it was only to look at, and where the treads stand out over a gallery's edge, as in Flett's
    # Shelves, their outer side dropped 4 to 10 m): a slab along each tread's outer edge, from its top to the rail's;
    # the way on at the first tread's front and off over the last's back stays open. The slab stands just outside the
    # treads (R to R + 0.06), not on them: on them it left 0.76 m between it and the column for a 0.6 m body, and the
    # walk pinched. The top OPEN treads have none: there the treads are
    # within 0.45 m of the floor they reach, and a body steps off them sideways (the Catalogue Hall's spirals face their
    # decks with the top treads' outer side; Flett's wells leave their rail open there, WELL_RAIL_OPEN)
    for i in range(n - 1 if hatch else n - OPEN):
        z = (i + 1) * rise
        post = min(0.95, H - 0.11 - z) if hatch else 0.95
        if post <= 0.05:
            continue
        a = [2 * math.pi * 0.85 * (i + f) / n for f in (0.0, 0.5, 1.0)]
        mm.collider_hull(f'COL_{name[3:]}_Rail_{i}', [Vector((rr * math.cos(t) / math.cos(math.pi * 0.85 / (2 * n)), rr * math.sin(t) / math.cos(math.pi * 0.85 / (2 * n)), zz))
                                                        for rr in (R, R + 0.06) for t in a for zz in (z, z + post + 0.02)], coll)
    ta = 2 * math.pi * 0.85
    mm.socket('SOCKET_StairTop', (R * 0.6 * math.cos(ta), R * 0.6 * math.sin(ta), H), coll, rise=H,
              note='walkable: one collider per tread (a climb volume is no longer needed)')
    return ob


def build_spiral_iron_lip(coll, name='SM_Stair_Spiral_Iron_Lip', edge=1.35):
    """An iron landing plate from SM_Stair_Spiral_Iron's top tread to a deck whose edge runs square to the top tread's end,
    `edge` m from the column (the Catalogue Hall's 6 m decks: 1.35, where the top tread stops 0.45 m short and a walk
    dropped through). Placed with the spiral's own position and yaw; its top flush with the deck (the spiral's H), 4 cm
    thick, from 0.75 m out to 5 cm under the deck, 1.6 m across (0.6 back past the column's line, 1.0 forward)."""
    s = big()['spiral_stair']
    H = s['rise']
    ta = math.radians(0.85 * 360)                                     # the top tread's end: the deck lies this way
    u = Vector((math.cos(ta), math.sin(ta), 0.0))
    v = Vector((math.cos(ta - math.pi / 2), math.sin(ta - math.pi / 2), 0.0))   # across, toward the climb's start
    pts = [u * a + v * b + Vector((0, 0, z)) for a in (0.75, edge + 0.05) for b in (-0.6, 1.0) for z in (H - 0.04, H)]
    bm = bmesh.new()
    hull(bm, pts, IRON_WORN)
    ob = finish(name, bm, coll, smooth_angle=10)
    mm.collider_hull('COL_' + name[3:], pts, coll)
    return ob


def build_ladder_fixed(coll, H=3.0, name='SM_Ladder_Fixed_3m'):
    """A fixed oak ladder to a gallery or hatch: H m (3, or 2.6 for the Memory Theatre's tiers), 0.55 m wide,
    leaning 10 degrees; origin at the foot, top at the gallery edge (+Y)."""
    W = 0.55
    lean = math.tan(math.radians(10)) * H
    bm = bmesh.new()
    for sx in (-1, 1):
        mm.add_cylinder_between(bm, (sx * W / 2, 0, 0), (sx * W / 2, lean, H + 0.9), 0.035, 6, OAK)
    for k in range(1, 11):
        z = H * k / 11
        y = lean * z / (H + 0.9)
        mm.add_cylinder_between(bm, (-W / 2, y, z), (W / 2, y, z), 0.02, 6, OAK, caps=False)
    ob = finish(name, bm, coll)
    mm.collider_hull('COL_' + name[3:], [Vector((x, y, z)) for x in (-W / 2, W / 2) for y, z in ((0, 0), (lean, H + 0.9), (0.1, 0), (lean + 0.1, H + 0.9))], coll)
    mm.socket('SOCKET_Climb', (0, lean * 0.5, H * 0.5), coll, climb=True, top=[0, lean, H])
    return ob


def build_ladder_head(coll, H=3.0, name='SM_Ladder_Head'):
    """The head of SM_Ladder_Fixed_3m at a loft: its stiles (which already stand 0.9 m over the loft floor) carried on to
    1.05 m as grab posts, a bar across between them at 1.0 m, and a collision slab over the ladder's width from the loft
    floor to the bar, so nobody walks off the loft into the ladder's hole. Origin and yaw as the ladder's own (its foot);
    the loft floor is at z = H. The ladder is still aimed at over it (a portal: the keeper does not climb)."""
    W = 0.55
    lean = math.tan(math.radians(10)) * H
    yt = lambda z: lean * z / (H + 0.9)                     # the stiles' line (they lean on to H + 0.9)
    bm = bmesh.new()
    top = H + 1.05
    for sx in (-1, 1):
        mm.add_cylinder_between(bm, (sx * W / 2, lean, H + 0.9), (sx * W / 2, lean, top), 0.035, 6, OAK)
        mm.add_box(bm, (sx * W / 2 - 0.045, lean - 0.045, top), (sx * W / 2 + 0.045, lean + 0.045, top + 0.03), OAK)   # caps
    mm.add_cylinder_between(bm, (-W / 2, lean, H + 1.0), (W / 2, lean, H + 1.0), 0.028, 6, OAK, caps=False)  # the bar
    ob = finish(name, bm, coll)
    mm.collider_hull('COL_' + name[3:], [Vector((x, y, z)) for x in (-W / 2 - 0.035, W / 2 + 0.035)
                                          for y, z in ((yt(H) - 0.035, H), (yt(H) + 0.035, H), (lean - 0.035, top), (lean + 0.035, top))], coll)
    return ob


# ----------------------------------------------------------- colonnade --
def build_column(coll, H=6.0):
    """Stone column: square plinth, torus base, a 16-sided shaft with entasis,
    a moulded capital and abacus. Origin at the base centre."""
    bm = bmesh.new()
    mm.add_box(bm, (-0.42, -0.42, 0), (0.42, 0.42, 0.3), STONE)
    prof = [(0.38, 0.3), (0.38, 0.38), (0.33, 0.46), (0.3, 0.52), (0.31, H * 0.35), (0.28, H - 0.7),
            (0.3, H - 0.62), (0.36, H - 0.48), (0.42, H - 0.36)]
    mm.add_lathe(bm, prof, 16, STONE, cap_bottom=False)
    mm.add_box(bm, (-0.48, -0.48, H - 0.36), (0.48, 0.48, H), STONE)
    ob = finish('SM_Column_6m', bm, coll, smooth_angle=40)
    mm.collider_box('COL_Column_6m', (-0.36, -0.36, 0), (0.36, 0.36, H), coll, shape='capsule')
    mm.socket('SOCKET_Top', (0, 0, H), coll, holds='SM_Arch_Span_4m')
    return ob


def build_arch_span(coll, span=4.0, H=6.0):
    """Arched stone span between two columns `span` apart: a flat entablature
    on top (H - 0.6 .. H) and a round-arch soffit springing at H - 1.8.
    Origin at floor level midway between the columns; extends along X."""
    bm = bmesh.new()
    d = 0.4
    mm.add_box(bm, (-span / 2 + 0.48, -d, H - 0.6), (span / 2 - 0.48, d, H), STONE)
    r = span / 2 - 0.48
    spring = H - 0.6 - r
    n = 14
    for i in range(n):
        a0, a1 = math.pi * i / n, math.pi * (i + 1) / n
        pts = []
        for a in (a0, a1):
            x, z = r * math.cos(a), spring + r * math.sin(a)
            pts += [Vector((x, yy, z)) for yy in (-d * 0.8, d * 0.8)]
            pts += [Vector((x, yy, H - 0.6)) for yy in (-d * 0.8, d * 0.8)]
        hull(bm, pts, STONE)
    ob = finish('SM_Arch_Span_4m', bm, coll, smooth_angle=20)
    mm.collider_box('COL_Arch_Span_4m', (-span / 2 + 0.48, -d, H - 0.6 - 0.6), (span / 2 - 0.48, d, H), coll)
    return ob


# ------------------------------------------------------- rooms in rooms --
def build_carrel(coll):
    """A study carrel: oak side partitions and back, a desk, a book shelf
    above, and a lamp socket. 1.6 w x 1.2 d x 2.2 h; open side -Y."""
    W, D, H = 1.6, 1.2, 2.2
    bm = bmesh.new()
    for sx in (-1, 1):
        mm.add_box(bm, (sx * W / 2 - 0.04 * (sx > 0), -D, 0), (sx * W / 2 + 0.04 * (sx < 0), 0, H), OAK)
    mm.add_box(bm, (-W / 2, -0.04, 0), (W / 2, 0, H), OAK)
    mm.add_box(bm, (-W / 2 + 0.04, -0.75, 0.74), (W / 2 - 0.04, -0.04, 0.78), WOOD)             # desk
    mm.add_box(bm, (-W / 2 + 0.04, -0.3, 1.25), (W / 2 - 0.04, -0.04, 1.28), WOOD)               # shelf
    mm.add_box(bm, (-W / 2, -D, H - 0.12), (W / 2, 0, H), WOOD)                                  # cornice / canopy
    ob = finish('SM_Carrel', bm, coll)
    for sx in (-1, 1):
        mm.collider_box(f'COL_Carrel_{"L" if sx < 0 else "R"}', (sx * W / 2 - 0.04, -D, 0), (sx * W / 2 + 0.04, 0, H), coll)
    mm.collider_box('COL_Carrel_Back', (-W / 2, -0.04, 0), (W / 2, 0, H), coll)
    mm.collider_box('COL_Carrel_Desk', (-W / 2, -0.75, 0.7), (W / 2, -0.04, 0.78), coll)
    mm.socket('SOCKET_Seat', (0, -0.9, 0), coll, holds='SM_Chair', yaw=180)
    mm.socket('SOCKET_Lamp', (W / 2 - 0.25, -0.2, 0.78), coll, holds='SM_OilLamp_Desk')
    mm.socket('SOCKET_Shelf', (0, -0.17, 1.28), coll, holds='book', run_m=W - 0.1)
    return ob


def build_alcove(coll):
    """The recess behind an SM_Wall_Arch_A2_4m_6 arch: side walls, back wall
    and a barrel vault, 2.4 wide x 1.8 deep x 3.4 to the crown. Origin at the
    wall line (place it at the wall's position: it extends +Y, behind it)."""
    o = ba.opening('A2')
    w, D, h = o['width'], 1.8, o['height']
    t = ba.spec()['wall_thickness']
    y0 = t / 2
    bm = bmesh.new()
    spring = h - w / 2
    for sx in (-1, 1):
        mm.add_box(bm, (sx * w / 2 - 0.2 * (sx < 0), y0, 0), (sx * w / 2 + 0.2 * (sx > 0), y0 + D, spring), PLASTER)
    mm.add_box(bm, (-w / 2 - 0.2, y0 + D, 0), (w / 2 + 0.2, y0 + D + 0.2, h + 0.2), PLASTER)
    n = 10
    for i in range(n):
        a0, a1 = math.pi * i / n, math.pi * (i + 1) / n
        pts = []
        for a in (a0, a1):
            for rr in (w / 2, w / 2 + 0.2):
                pts += [Vector((rr * math.cos(a), yy, spring + rr * math.sin(a))) for yy in (y0, y0 + D)]
        hull(bm, pts, PLASTER)
    mm.add_box(bm, (-w / 2, y0, -0.1), (w / 2, y0 + D, 0), MARBLE, skip=('-z',))
    ob = finish('SM_Alcove_4m', bm, coll, smooth_angle=25)
    for sx in (-1, 1):
        mm.collider_box(f'COL_Alcove_{"L" if sx < 0 else "R"}', (sx * w / 2 - 0.2 * (sx < 0), y0, 0), (sx * w / 2 + 0.2 * (sx > 0), y0 + D, h), coll)
    mm.collider_box('COL_Alcove_Back', (-w / 2, y0 + D, 0), (w / 2, y0 + D + 0.2, h), coll)
    mm.collider_box('COL_Alcove_Floor', (-w / 2, y0, -0.1), (w / 2, y0 + D, 0), coll)
    mm.socket('SOCKET_Inside', (0, y0 + D / 2, 0), coll, kind='alcove', fits='SM_Bookcase_Standard or a carrel')
    return ob


def build_screen(coll, W=2.0, H=2.6):
    """Timber lattice screen to make side chambers and corners; origin at the base centre."""
    bm = bmesh.new()
    for sx in (-1, 1):
        mm.add_box(bm, (sx * W / 2 - 0.06 * (sx > 0), -0.04, 0), (sx * W / 2 + 0.06 * (sx < 0), 0.04, H), WOOD)
    for z in (0.0, 0.9, H - 0.08):
        mm.add_box(bm, (-W / 2, -0.04, z), (W / 2, 0.04, z + 0.08), WOOD)
    mm.add_box(bm, (-W / 2 + 0.06, -0.015, 0.08), (W / 2 - 0.06, 0.015, 0.9), OAK)
    k = 8
    for i in range(1, k):
        x = -W / 2 + W * i / k
        mm.add_box(bm, (x - 0.012, -0.02, 0.98), (x + 0.012, 0.02, H - 0.08), WOOD)
    for j in range(1, 7):
        z = 0.98 + (H - 1.06) * j / 7
        mm.add_box(bm, (-W / 2 + 0.06, -0.02, z - 0.012), (W / 2 - 0.06, 0.02, z + 0.012), WOOD)
    ob = finish('SM_Screen_Lattice_2m', bm, coll)
    mm.collider_box('COL_Screen_Lattice_2m', (-W / 2, -0.04, 0), (W / 2, 0.04, H), coll)   # the frame's own 8 cm
    return ob


def build_vault_door(coll):
    """An iron vault door in a riveted frame for a D1 opening: round lock
    wheel (SOCKET_LockWheel), heavy hinges. Origin at the hinge edge, base."""
    o = ba.opening('D1')
    w, h, th = o['width'] - 0.02, o['height'] - 0.02, 0.14
    bm = bmesh.new()
    mm.add_box(bm, (0, -th / 2, 0), (w, th / 2, h), IRON)
    for z in (0.15, h / 2, h - 0.15):
        mm.add_box(bm, (0, -th / 2 - 0.02, z - 0.06), (w, -th / 2, z + 0.06), IRON)
    for x in (0.08, w - 0.08):
        for z in [0.15 + (h - 0.3) * k / 9 for k in range(10)]:
            mm.add_box(bm, (x - 0.018, -th / 2 - 0.035, z - 0.018), (x + 0.018, -th / 2 - 0.02, z + 0.018), BRASS)
    ring = Matrix.Translation((w * 0.6, -th / 2 - 0.08, 1.2)) @ Matrix.Rotation(math.radians(90), 4, 'X')
    before = set(bm.verts)
    mm.add_lathe(bm, [(0.2, -0.02), (0.23, 0.0), (0.2, 0.02)], 18, BRASS, cap_top=False, cap_bottom=False)
    bmesh.ops.transform(bm, matrix=ring, verts=new_verts(bm, before))
    for a in range(4):
        aa = math.radians(45 * a)
        p = Vector((w * 0.6, -th / 2 - 0.08, 1.2))
        mm.add_cylinder_between(bm, p + Vector((0.21 * math.cos(aa), 0, 0.21 * math.sin(aa))),
                                p - Vector((0.21 * math.cos(aa), 0, 0.21 * math.sin(aa))), 0.015, 5, BRASS, caps=False)
    mm.add_cylinder_between(bm, (w * 0.6, -th / 2, 1.2), (w * 0.6, -th / 2 - 0.08, 1.2), 0.04, 8, BRASS)
    ob = finish('SM_VaultDoor', bm, coll, smooth_angle=30)
    mm.collider_box('COL_VaultDoor', (0, -th / 2, 0), (w, th / 2, h), coll)
    mm.socket('SOCKET_Hinge', (0, 0, 0), coll, axis='z', swing_deg=95, opening='D1', locked=True)
    mm.socket('SOCKET_LockWheel', (w * 0.6, -th / 2 - 0.08, 1.2), coll, axis='y', spins=True)
    return ob


def build_library_table(coll, L=4.0, W=1.2):
    """A long reading table for big rooms: oak top on turned legs with a
    stretcher, 0.76 m high; lamps at SOCKET_Lamp_1..2, chairs at SOCKET_Seat_n."""
    H = 0.76
    bm = bmesh.new()
    mm.add_box(bm, (-L / 2, -W / 2, H - 0.05), (L / 2, W / 2, H), OAK)
    mm.add_box(bm, (-L / 2 + 0.08, -W / 2 + 0.08, H - 0.14), (L / 2 - 0.08, W / 2 - 0.08, H - 0.05), WOOD, skip=('+z',))
    prof = [(0.06, 0.0), (0.05, 0.08), (0.035, 0.2), (0.055, 0.35), (0.035, 0.5), (0.045, H - 0.14)]
    for x in (-L / 2 + 0.2, 0.0, L / 2 - 0.2):
        for y in (-W / 2 + 0.15, W / 2 - 0.15):
            mm.add_lathe(bm, prof, 8, WOOD, axis_origin=(x, y, 0))
    mm.add_box(bm, (-L / 2 + 0.2, -0.03, 0.16), (L / 2 - 0.2, 0.03, 0.22), WOOD)
    ob = finish('SM_LibraryTable_4m', bm, coll)
    mm.collider_box('COL_LibraryTable_4m', (-L / 2, -W / 2, H - 0.14), (L / 2, W / 2, H), coll)
    for i, x in enumerate((-L / 2 + 0.2, 0.0, L / 2 - 0.2)):
        mm.collider_box(f'COL_LibraryTable_4m_Leg{i}', (x - 0.06, -W / 2 + 0.09, 0), (x + 0.06, W / 2 - 0.09, H - 0.14), coll)
    for i, x in enumerate((-L / 4, L / 4)):
        mm.socket(f'SOCKET_Lamp_{i + 1}', (x, 0, H), coll, holds='SM_OilLamp_Desk')
    k = 0
    for sy in (-1, 1):
        for x in (-1.2, 0.0, 1.2):
            k += 1
            mm.socket(f'SOCKET_Seat_{k}', (x, sy * (W / 2 + 0.35), 0), coll, holds='SM_Chair', yaw=0 if sy < 0 else 180)
    return ob


def build_cot(coll):
    """The porter's cot: a narrow oak bed with a straw mattress and a folded
    blanket. Sleeping on it jumps to dawn (SOCKET_Sleep)."""
    L, W = 1.95, 0.85
    bm = bmesh.new()
    for x in (-L / 2, L / 2 - 0.06):
        mm.add_box(bm, (x, -W / 2, 0), (x + 0.06, W / 2, 0.75 if x < 0 else 0.55), OAK)
    for sy in (-1, 1):
        mm.add_box(bm, (-L / 2, sy * W / 2 - 0.05 * (sy > 0), 0.25), (L / 2, sy * W / 2 + 0.05 * (sy < 0), 0.38), OAK)
    mm.add_box(bm, (-L / 2 + 0.06, -W / 2 + 0.05, 0.3), (L / 2 - 0.06, W / 2 - 0.05, 0.48), WOOD)       # straw tick
    mm.add_box(bm, (L / 2 - 0.6, -W / 2 + 0.06, 0.48), (L / 2 - 0.1, W / 2 - 0.06, 0.56), WOOD)       # folded blanket
    ob = finish('SM_Cot', bm, coll)
    mm.collider_box('COL_Cot', (-L / 2, -W / 2, 0), (L / 2, W / 2, 0.56), coll)
    mm.socket('SOCKET_Sleep', (0, 0, 0.5), coll, action='sleep', note='jumps to dawn (rooms.md vestibule)')
    return ob


# --------------------------------------------------------- the wing's skin --
# Your timeline's wing (the lead, 2026-11-28: "its own look ... distinct from the house's invented strata"): the
# house's own pieces, re-skinned. Limewash for the plaster, pale scrubbed deal for the boards and the dado, the stone
# trims left as they are: the house's newest and plainest work, in daylight. Same geometry and UVs as the source.
WING = {PLASTER: 'limewash', WOOD: 'deal_pale', OAK: 'deal_pale'}


def wing(name, fn):
    def run(c):
        ob = fn(c)
        ob.name = name
        ob.data.name = name
        for i, mat in WING.items():
            if i < len(ob.data.materials):
                ob.data.materials[i] = mm.tiling_material(mat)
        return ob
    return run


def wing_modules():
    W3 = ba.opening('W3')
    return [
        ('SM_Wall_Limewash_4m_3', wing('SM_Wall_Limewash_4m_3', lambda c: build_wall('SM_Wall_Limewash_4m_3', 4.0, 3.0, coll=c))),
        ('SM_Wall_Limewash_4m_9', wing('SM_Wall_Limewash_4m_9', lambda c: build_wall('SM_Wall_Limewash_4m_9', 4.0, 9.0, coll=c))),
        ('SM_Wall_Limewash_Clerestory_W3_4m_9', wing('SM_Wall_Limewash_Clerestory_W3_4m_9',
            lambda c: build_wall('SM_Wall_Limewash_Clerestory_W3_4m_9', 4.0, 9.0, [(W3, 0)], True, c))),
        ('SM_Floor_Deal_4m', wing('SM_Floor_Deal_4m', lambda c: _floor('SM_Floor_Deal_4m', OAK, c))),
        ('SM_Floor_Deal_2m', wing('SM_Floor_Deal_2m', lambda c: ba.build_floor('SM_Floor_Deal_2m', ba.OAK, c))),
        ('SM_Ceiling_Limewash_2m', wing('SM_Ceiling_Limewash_2m', lambda c: ba.build_ceiling('SM_Ceiling_Limewash_2m', c))),
        ('SM_Ceiling_Limewash_4m', wing('SM_Ceiling_Limewash_4m', lambda c: ba.build_ceiling('SM_Ceiling_Limewash_4m', c, size=4.0))),
        ('SM_Ceiling_Skylight_Limewash_4m', wing('SM_Ceiling_Skylight_Limewash_4m', build_ceiling_skylight)),
    ]


# ------------------------------------------------------------------ list --
def modules():
    W3, W4, A2, D1, A2G = (ba.opening(c) for c in ('W3', 'W4', 'A2', 'D1', 'A2G'))
    return [
        ('SM_Wall_Plaster_4m_3', lambda c: build_wall('SM_Wall_Plaster_4m_3', 4.0, 3.0, coll=c)),      # tops up a 6 m piece to 9
        ('SM_Wall_Plaster_4m_6', lambda c: build_wall('SM_Wall_Plaster_4m_6', 4.0, 6.0, coll=c)),
        ('SM_Wall_Plaster_4m_9', lambda c: build_wall('SM_Wall_Plaster_4m_9', 4.0, 9.0, coll=c)),
        ('SM_Wall_Panelled_4m_6', lambda c: build_wall('SM_Wall_Panelled_4m_6', 4.0, 6.0, panelled=True, coll=c)),
        ('SM_Wall_Panelled_4m_9', lambda c: build_wall('SM_Wall_Panelled_4m_9', 4.0, 9.0, panelled=True, coll=c)),
        ('SM_Wall_Lancet_W4_4m_9', lambda c: build_wall('SM_Wall_Lancet_W4_4m_9', 4.0, 9.0, [(W4, 0)], coll=c)),
        ('SM_Wall_Clerestory_W3_4m_9', lambda c: build_wall('SM_Wall_Clerestory_W3_4m_9', 4.0, 9.0, [(W3, 0)], True, c)),
        ('SM_Wall_Arch_A2_4m_6', lambda c: build_wall('SM_Wall_Arch_A2_4m_6', 4.0, 6.0, [(A2, 0)], True, c)),
        # under a 3 m gallery (playtest 2026-11-27b: the 3.4 m arch came up through the deck): crown at 2.75
        ('SM_Wall_Arch_A2G_4m_6', lambda c: build_wall('SM_Wall_Arch_A2G_4m_6', 4.0, 6.0, [(A2G, 0)], True, c)),
        ('SM_Wall_Door_D1_4m_6', lambda c: build_wall('SM_Wall_Door_D1_4m_6', 4.0, 6.0, [(D1, 0)], True, c)),
        # a 9 m panelled bay with a D1 door through it (#251: the bedroom's door from the Vestibule, its leaf had stood in a
        # solid wall); its bands as its neighbours' until the trim is the room's own (#252)
        ('SM_Wall_Door_D1_Panelled_4m_9', lambda c: build_wall('SM_Wall_Door_D1_Panelled_4m_9', 4.0, 9.0, [(D1, 0)], True, c)),
        ('SM_Window_W3', lambda c: ba.build_window('SM_Window_W3', 'W3', c)),
        ('SM_Window_W4', lambda c: ba.build_window('SM_Window_W4', 'W4', c)),
        ('SM_Floor_Stone_4m', lambda c: _floor('SM_Floor_Stone_4m', STONE, c)),
        ('SM_Floor_Marble_4m', lambda c: _floor('SM_Floor_Marble_4m', MARBLE, c)),
        ('SM_Floor_Planks_4m', lambda c: _floor('SM_Floor_Planks_4m', OAK, c)),
        ('SM_Ceiling_Coffered_4m', build_ceiling_coffered),
        ('SM_Ceiling_Skylight_4m', build_ceiling_skylight),
        ('SM_Mezzanine_4m', build_mezzanine),
        ('SM_Gallery_4m', build_gallery),
        ('SM_Gallery_4m_D2', lambda c: build_gallery(c, D=2.0, name='SM_Gallery_4m_D2')),
        ('SM_Gallery_4m_D25', lambda c: build_gallery(c, D=2.5, name='SM_Gallery_4m_D25')),
        ('SM_Gallery_4m_D25_Arch', lambda c: build_gallery(c, D=2.5, name='SM_Gallery_4m_D25_Arch', brackets=(-1.65, 1.65))),
        # bracketless, over a case run (the gallery rests on the cases): blockout.py unbracket() picks them
        ('SM_Gallery_4m_NB', lambda c: build_gallery(c, name='SM_Gallery_4m_NB', brackets=())),
        ('SM_Gallery_4m_D2_NB', lambda c: build_gallery(c, D=2.0, name='SM_Gallery_4m_D2_NB', brackets=())),
        ('SM_Gallery_4m_D25_NB', lambda c: build_gallery(c, D=2.5, name='SM_Gallery_4m_D25_NB', brackets=())),
        ('SM_Railing_4m', build_railing),
        ('SM_Railing_Post', build_railing_post),
        ('SM_Post_3m', build_post),
        ('SM_Stair_Spiral_Iron_Hatch', lambda c: build_spiral_iron(c, hatch=True, name='SM_Stair_Spiral_Iron_Hatch')),
        ('SM_Stair_Grand_3m', build_grand_stair),
        ('SM_Stair_Spiral_Iron', build_spiral_iron),
        ('SM_Stair_Spiral_Iron_Lip', build_spiral_iron_lip),
        ('SM_Ladder_Fixed_3m', build_ladder_fixed),
        ('SM_Ladder_Head', build_ladder_head),
        ('SM_Ladder_Fixed_2p6m', lambda c: build_ladder_fixed(c, H=2.6, name='SM_Ladder_Fixed_2p6m')),
        ('SM_Column_6m', build_column),
        ('SM_Arch_Span_4m', build_arch_span),
        ('SM_Carrel', build_carrel),
        ('SM_LibraryTable_4m', build_library_table),
        ('SM_Cot', build_cot),
        ('SM_Alcove_4m', build_alcove),
        ('SM_Screen_Lattice_2m', build_screen),
        ('SM_VaultDoor', build_vault_door),
        ('SM_Wall_Portal_P1_4m', build_portal_wall),
        ('SM_PortalDoor_Leaf_L', lambda c: build_portal_leaf('SM_PortalDoor_Leaf_L', 'L', c)),
        ('SM_PortalDoor_Leaf_R', lambda c: build_portal_leaf('SM_PortalDoor_Leaf_R', 'R', c)),
        ('SM_Portal_Threshold', build_portal_threshold),
        ('SM_Portal_Veil', build_portal_veil),
    ] + wing_modules()


def main(only=None, save_blend=True):
    mm.reset_scene()
    root = mm.collection('BigRooms')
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
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_bigrooms.blend'))


def bake_export(name, size=None):
    ob = bpy.data.objects[name]
    bpy.context.view_layer.objects.active = ob
    coll = ob.users_collection[0]
    if not ob.data.materials[0].name.endswith('_Baked'):
        mm.bake_prop(ob, name, size or (1024 if max(ob.dimensions) > 1.5 else 512))
    return mm.glb_mesh_names(mm.export_glb(coll, name))[0][0]
