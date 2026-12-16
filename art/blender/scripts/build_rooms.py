# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Room-specific props for the vertical slice (writing/rooms.md, rooms 1-3),
plus the codex-case blanks (form `c`).

Vestibule:    circulation desk, Book Drop plate + hopper + lid, register case
              + door, coat stand, desk oil lamp, letter rack, card drawer, card
Reading Room: great lectern + glass lid + word-wheels 1-3, lamp bracket, fireplace,
              portrait frame, broken library ladder (in build_furniture)
Bindery:      workbench, standing press + platen, sewing frame, thread cabinet
              + drawer, five-slot shelf, glue pot, cutting board, binder's knife,
              thread spool, leather offcut
Shared:       small flame (shown/hidden by the game for Kindle), fire flames
Cases:        SM_Book_CaseBox, SM_Book_CaseRound (UV layout `case`)

Parts that move are separate meshes with a SOCKET_Hinge / SOCKET_Slider at
their pivot, so physics can joint them (PLAN §5.1 hinges and sliders).
Same conventions as the rest of the kit: Z up, front -Y, origin at the base.
"""
import json
import math
import os

import bmesh
import bpy
from mathutils import Matrix, Vector

import mm_common as mm
import container_colliders

WOOD, OAK, BRASS, IRON, LEATHER, CLOTH, PAPER, GLASS, FLAME, WAX, STONE, CANVAS = range(12)


def materials():
    return [mm.tiling_material('wood_dark'), mm.tiling_material('oak_shelf'), mm.tiling_material('brass'),
            mm.flat_material('iron', mm.srgb_to_linear('#2C2A28'), rough=0.55, metal=0.85),
            mm.tiling_material('leather'), mm.tiling_material('cloth'), mm.tiling_material('vellum'),
            mm.flat_material('glass_clear', mm.srgb_to_linear('#B9C4C0'), rough=0.08),
            mm.flat_material('flame', mm.srgb_to_linear('#FFC46B'), rough=1.0,
                             emission=mm.srgb_to_linear('#FFB347'), strength=8.0),
            mm.flat_material('wax', mm.srgb_to_linear('#E6DCC2'), rough=0.45),
            mm.tiling_material('stone_floor'), portrait_material()]


def portrait_material():
    """The portrait canvas: generated art if present, else a dark varnish."""
    p = os.path.join(mm.ART, 'textures', 'cover_art', 'portrait-yusuf-al-warraq.jpg')
    key = 'MM_portrait'
    if key in bpy.data.materials:
        return bpy.data.materials[key]
    if not os.path.exists(p):
        return mm.flat_material('portrait', mm.srgb_to_linear('#3A2C20'), rough=0.6)
    m = bpy.data.materials.new(key)
    m.use_nodes = True
    nt = m.node_tree
    n = nt.nodes.new('ShaderNodeTexImage')
    n.image = bpy.data.images.load(p, check_existing=True)
    uv = nt.nodes.new('ShaderNodeUVMap'); uv.uv_map = 'UVMap'
    nt.links.new(uv.outputs['UV'], n.inputs['Vector'])
    nt.links.new(n.outputs['Color'], nt.nodes['Principled BSDF'].inputs['Base Color'])
    nt.nodes['Principled BSDF'].inputs['Roughness'].default_value = 0.55
    m['mm_tile_m'] = 1.0
    m['mm_planar'] = True
    return m


def finish(name, bm, coll, smooth_angle=35):
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-5)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    ob = mm.new_object(name, bm, coll, materials())
    mm.box_uv(ob, grain={WOOD: 'long', OAK: 'long'})
    with bpy.context.temp_override(object=ob, active_object=ob, selected_objects=[ob], selected_editable_objects=[ob]):
        bpy.ops.object.shade_smooth_by_angle(angle=math.radians(smooth_angle))
    return ob


def xform(bm, verts, mtx):
    bmesh.ops.transform(bm, matrix=mtx, verts=list(verts))


def new_verts(bm, before):
    return [v for v in bm.verts if v not in before]


def knob(bm, at, r=0.012, mat=BRASS, axis='-y'):
    before = set(bm.verts)
    mm.add_lathe(bm, [(r * 0.45, 0.0), (r * 0.5, r * 0.6), (r, r * 1.1), (r * 0.8, r * 1.7), (0.001, r * 1.9)], 8, mat)
    rot = {'-y': Matrix.Rotation(math.radians(90), 4, 'X'), '+z': Matrix.Identity(4)}[axis]
    xform(bm, new_verts(bm, before), Matrix.Translation(at) @ rot)


def flame_shape(bm, at, scale=1.0):
    x, y, z = at
    s = scale
    mm.add_lathe(bm, [(0.0005, 0), (0.008 * s, 0.008 * s), (0.007 * s, 0.022 * s), (0.0005, 0.045 * s)], 8, FLAME,
                 axis_origin=(x, y, z))


# --------------------------------------------------------------- vestibule --
def circulation_desk(coll):
    """A horseshoe of dark oak, open toward +Y (the librarian's side), brass
    foot rail round the front, card drawers on the inner face, a locked
    centre drawer."""
    R0, R1, H = 1.30, 0.78, 1.02
    legs = 0.7
    seg = 14
    bm = bmesh.new()

    def ring(r, n_extra=True):
        pts = [(r * math.cos(math.pi + math.pi * i / seg), r * math.sin(math.pi + math.pi * i / seg)) for i in range(seg + 1)]
        return [(pts[0][0], legs)] + pts + [(pts[-1][0], legs)] if n_extra else pts
    outer, inner = ring(R0), ring(R1)
    poly = outer + inner[::-1]
    vs = [bm.verts.new((x, y, 0.08)) for x, y in poly]
    f = bm.faces.new(vs[::-1])
    res = bmesh.ops.triangulate(bm, faces=[f])
    tris = [t for t in res['faces']]
    ext = bmesh.ops.extrude_face_region(bm, geom=tris)
    bmesh.ops.translate(bm, vec=(0, 0, H - 0.12), verts=[v for v in ext['geom'] if isinstance(v, bmesh.types.BMVert)])
    for fc in bm.faces:
        fc.material_index = WOOD
    # plinth and top, slightly proud
    for (r_out, r_in, z0, z1, mat, grow) in ((R0, R1, 0, 0.08, WOOD, -0.02), (R0, R1, H - 0.04, H, OAK, 0.04)):
        o2, i2 = ring(r_out + grow), ring(max(r_in - grow, 0.2))
        vv = [bm.verts.new((x, y, z0)) for x, y in o2 + i2[::-1]]
        fb = bm.faces.new(vv[::-1])
        rr = bmesh.ops.triangulate(bm, faces=[fb])
        e2 = bmesh.ops.extrude_face_region(bm, geom=rr['faces'])
        bmesh.ops.translate(bm, vec=(0, 0, z1 - z0), verts=[v for v in e2['geom'] if isinstance(v, bmesh.types.BMVert)])
        for fc in rr['faces'] + [g for g in e2['geom'] if isinstance(g, bmesh.types.BMFace)]:
            fc.material_index = mat
    # brass foot rail on posts round the front
    rr_ = R0 + 0.09
    pts = [Vector((rr_ * math.cos(math.pi + math.pi * i / seg), rr_ * math.sin(math.pi + math.pi * i / seg), 0.22)) for i in range(seg + 1)]
    for a, b in zip(pts, pts[1:]):
        mm.add_cylinder_between(bm, a, b, 0.016, 8, BRASS, caps=False)
    for i in range(0, seg + 1, 3):
        p = pts[i]
        q = Vector((p.x * R0 / rr_, p.y * R0 / rr_, 0.22))
        mm.add_cylinder_between(bm, q, p, 0.012, 6, BRASS)
    # card drawers on the inner face: 3 rows along the arc; the centre one is the locked drawer
    for i in range(1, seg):
        a = math.pi + math.pi * (i + 0.5) / seg
        if abs(a - 1.5 * math.pi) < 0.12:
            rows = [(0.35, 0.62, 'centre')]
        else:
            rows = [(0.18, 0.40, ''), (0.44, 0.66, ''), (0.70, 0.92, '')]
        w = 2 * math.pi * R1 / (2 * seg) * 0.86
        for z0, z1, tag in rows:
            before = set(bm.verts)
            mm.add_box(bm, (-w / 2, -0.012, z0), (w / 2, 0.0, z1), OAK, skip=('+y',))
            knob(bm, (0, -0.012, (z0 + z1) / 2), 0.008 if not tag else 0.012)
            m = Matrix.Translation((R1 * math.cos(a), R1 * math.sin(a), 0)) @ Matrix.Rotation(a - math.pi / 2, 4, 'Z') \
                @ Matrix.Rotation(math.pi, 4, 'Z')
            xform(bm, new_verts(bm, before), m)
    ob = finish('SM_CirculationDesk', bm, coll, smooth_angle=40)
    for i in range(seg):                                        # one convex hull per arc segment
        a0, a1 = math.pi + math.pi * i / seg, math.pi + math.pi * (i + 1) / seg
        pts = [Vector((r * math.cos(a), r * math.sin(a), z)) for r in (R0 + 0.04, R1 - 0.04) for a in (a0, a1) for z in (0, H)]
        mm.collider_hull(f'COL_CirculationDesk_{i}', pts, coll)
    for sx in (-1, 1):
        mm.collider_box(f'COL_CirculationDesk_Leg{"L" if sx < 0 else "R"}',
                        (min(sx * R0, sx * R1) - 0.04 * (sx < 0), 0, 0), (max(sx * R0, sx * R1) + 0.04 * (sx > 0), legs, H), coll)
    mm.socket('SOCKET_DeskLamp', (-0.7, -0.5, H), coll, holds='SM_OilLamp_Desk', slot='vestibule.desk-lamp')
    mm.socket('SOCKET_CentreDrawer', (0, -R1, 0.48), coll, locked=True, holds=['bindery-key', 'candle', 'candle', 'card'])
    return ob


def book_drop_plate(coll):
    """Brass-lipped plate round the H1 slot (wall SM_Wall_BookDrop_2m). Its
    origin is the slot's bottom centre on the wall face."""
    bm = bmesh.new()
    W, H = 0.70, 0.30
    sw, sh = 0.45, 0.08
    for (x0, x1, z0, z1) in ((-W / 2, -sw / 2, -0.1, H - 0.1), (sw / 2, W / 2, -0.1, H - 0.1),
                             (-sw / 2, sw / 2, -0.1, 0), (-sw / 2, sw / 2, sh, H - 0.1)):
        mm.add_box(bm, (x0, -0.012, z0), (x1, 0, z1), BRASS, skip=('+y',))
    mm.add_box(bm, (-sw / 2 - 0.01, -0.06, -0.012), (sw / 2 + 0.01, 0, 0.0), BRASS)             # the lip
    for x in (-W / 2 + 0.04, W / 2 - 0.04):
        for z in (-0.06, H - 0.14):
            knob(bm, (x, -0.012, z), 0.007)
    ob = finish('SM_BookDrop_Plate', bm, coll)
    mm.socket('SOCKET_Slot', (0, 0, 0.04), coll, opening='H1', label='RETURNS & ARRIVALS')
    return ob


def hopper(coll):
    """The wooden hopper under the Book Drop; its lid is SM_BookDrop_HopperLid."""
    bm = bmesh.new()
    W, D, H = 0.75, 0.55, 0.85
    t = 0.03
    for sx in (-1, 1):
        mm.add_box(bm, (sx * W / 2 - (t if sx > 0 else 0), -D / 2, 0.12), (sx * W / 2 + (0 if sx > 0 else t), D / 2, H), OAK)
    for sy in (-1, 1):
        mm.add_box(bm, (-W / 2 + t, sy * D / 2 - (t if sy > 0 else 0), 0.12), (W / 2 - t, sy * D / 2 + (0 if sy > 0 else t), H), OAK)
    mm.add_box(bm, (-W / 2 + t, -D / 2 + t, 0.12), (W / 2 - t, D / 2 - t, 0.15), OAK)
    for sx in (-1, 1):
        for sy in (-1, 1):
            mm.add_box(bm, (sx * W / 2 - 0.04 - 0.02 * sx, sy * D / 2 - 0.04 - 0.02 * sy, 0),
                       (sx * W / 2 + 0.04 - 0.02 * sx, sy * D / 2 + 0.04 - 0.02 * sy, 0.12), WOOD)
    # two iron hoops round the outside, four strips each (whole boxes, they lay across the inside like lids)
    for z in (0.3, 0.7):
        for sy in (-1, 1):
            mm.add_box(bm, (-W / 2 - 0.006, min(sy * D / 2, sy * (D / 2 + 0.006)), z),
                       (W / 2 + 0.006, max(sy * D / 2, sy * (D / 2 + 0.006)), z + 0.04), IRON)
        for sx in (-1, 1):
            mm.add_box(bm, (min(sx * W / 2, sx * (W / 2 + 0.006)), -D / 2, z),
                       (max(sx * W / 2, sx * (W / 2 + 0.006)), D / 2, z + 0.04), IRON)
    ob = finish('SM_BookDrop_Hopper', bm, coll)
    for name, lo, hi in (('Floor', (-W / 2, -D / 2, 0), (W / 2, D / 2, 0.15)), ('L', (-W / 2, -D / 2, 0), (-W / 2 + t, D / 2, H)),
                         ('R', (W / 2 - t, -D / 2, 0), (W / 2, D / 2, H)), ('F', (-W / 2, -D / 2, 0), (W / 2, -D / 2 + t, H)),
                         ('B', (-W / 2, D / 2 - t, 0), (W / 2, D / 2, H))):
        mm.collider_box(f'COL_BookDrop_Hopper_{name}', lo, hi, coll)
    mm.socket('SOCKET_LidHinge', (0, D / 2, H), coll, holds='SM_BookDrop_HopperLid', axis='x', swing_deg=110)
    mm.socket('SOCKET_Arrivals', (0, 0, 0.16), coll, slot='vestibule.hopper')
    return ob


def hopper_lid(coll):
    bm = bmesh.new()
    W, D = 0.79, 0.59
    mm.add_box(bm, (-W / 2, -D, 0), (W / 2, 0, 0.03), OAK)
    for x in (-0.25, 0.25):
        mm.add_box(bm, (x - 0.02, -0.12, 0.03), (x + 0.02, 0, 0.036), IRON)
    knob(bm, (0, -D + 0.05, 0.03), 0.014, IRON, axis='+z')
    ob = finish('SM_BookDrop_HopperLid', bm, coll)
    mm.collider_box('COL_BookDrop_HopperLid', (-W / 2, -D, 0), (W / 2, 0, 0.03), coll)
    mm.socket('SOCKET_Hinge', (0, 0, 0), coll, axis='x', swing_deg=110)
    return ob


# What each register's volumes take on the shelf, I to XI (m), as game core seats them (2026-11-28: the 27
# volumes at their real thickness, 5 mm apart: I four 0.10 boxes, II, III and VI two each, X and XI four 0.05
# codices). the director's third playtest (2026-11-27d, #4): eleven equal 13 cm bays could not hold 1.84 m, and the boxes cut
# the dividers. So the registers keep their order on two rows: I-V on the middle shelf, VI-XI on the lower.
REGISTER_NEED = (0.415, 0.205, 0.205, 0.085, 0.085, 0.205, 0.040, 0.085, 0.085, 0.215, 0.215)
REGISTER_ROWS = ((0, 5), (5, 11))                       # [i0, i1) of the registers on the middle and lower shelves
REGISTER_DIV = 0.012                                    # a divider's thickness


def register_bays(inner, needs):
    """[(centre x, clear width)] of one row's bays across `inner` m: each register's need plus an even share of what
    is left (at least 2 cm to spare in every bay), dividers between."""
    spare = (inner - sum(needs) - REGISTER_DIV * (len(needs) - 1)) / len(needs)
    assert spare >= 0.02, spare
    out, x = [], -inner / 2
    for n in needs:
        w = n + spare
        out.append((x + w / 2, w))
        x += w + REGISTER_DIV
    return out


def register_case(coll):
    """Glass-fronted case, eleven numbered slots on two rows, each sized to its own register's volumes
    (REGISTER_NEED: the director's third playtest found the boxes clipping eleven equal bays): I-V on the middle shelf
    (0.645 m, 0.42 dividers), VI-XI on the lower (0.125 m, 0.36 dividers). Doors are SM_RegisterCase_Door (two,
    hinged at the outer edges)."""
    W, D, H = 1.62, 0.42, 1.95
    t = 0.03
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2, -D / 2, 0), (-W / 2 + t, D / 2, H), WOOD)
    mm.add_box(bm, (W / 2 - t, -D / 2, 0), (W / 2, D / 2, H), WOOD)
    mm.add_box(bm, (-W / 2 + t, D / 2 - 0.012, 0.1), (W / 2 - t, D / 2, H - 0.06), WOOD)
    mm.add_box(bm, (-W / 2, -D / 2 - 0.02, 0), (W / 2, D / 2, 0.1), WOOD)                         # base
    mm.add_box(bm, (-W / 2 - 0.03, -D / 2 - 0.04, H - 0.06), (W / 2 + 0.03, D / 2, H), WOOD)      # cornice
    shelf_z = [0.1, 0.62, 1.34]
    for z in shelf_z + [H - 0.09]:
        mm.add_box(bm, (-W / 2 + t, -D / 2, z), (W / 2 - t, D / 2 - 0.012, z + 0.025), OAK)
    # the middle and lower shelves: the eleven register slots, in order on two rows, with dividers and brass number
    # plates (the lower row's plates on the base's front, which stands 2 cm proud of the shelf)
    slots = []
    for (i0, i1), zs, dh, plate in ((REGISTER_ROWS[0], shelf_z[1] + 0.025, 0.42, (-D / 2, shelf_z[1] + 0.021)),
                                    (REGISTER_ROWS[1], shelf_z[0] + 0.025, 0.36, (-D / 2 - 0.02, 0.086))):
        bays = register_bays(W - 2 * t, REGISTER_NEED[i0:i1])
        for (x0, w0), (x1, w1) in zip(bays, bays[1:]):
            x = (x0 + w0 / 2 + x1 - w1 / 2) / 2
            mm.add_box(bm, (x - REGISTER_DIV / 2, -D / 2 + 0.02, zs), (x + REGISTER_DIV / 2, D / 2 - 0.012, zs + dh), OAK,
                       skip=('-z',))
        py, pz = plate
        for x, w in bays:
            pw = min(0.05, w - 0.006)
            mm.add_box(bm, (x - pw / 2, py - 0.004, pz - 0.026), (x + pw / 2, py, pz), BRASS, skip=('+y',))
        slots += [(x, w, zs, dh) for x, w in bays]
    ob = finish('SM_RegisterCase', bm, coll)
    mm.collider_box('COL_RegisterCase_Body', (-W / 2, -D / 2, 0), (W / 2, D / 2, H), coll)
    for i, (x, w, zs, dh) in enumerate(slots):
        mm.socket(f'SOCKET_Register_{i + 1}', (x, -D / 2 + 0.03, zs), coll,
                  slot=f'vestibule.register-{i + 1}', width=round(w, 3), height=dh, depth=round(D - 0.05, 3),
                  row='middle' if i < REGISTER_ROWS[0][1] else 'lower',
                  label=['I', 'II', 'III', 'IV', 'V', 'VI', 'VII', 'VIII', 'IX', 'X', 'XI'][i])
    for sx in (-1, 1):
        mm.socket(f'SOCKET_DoorHinge{"L" if sx < 0 else "R"}', (sx * (W / 2 - t), -D / 2, 0.1), coll,
                  holds='SM_RegisterCase_Door', mirror=sx > 0, axis='z', swing_deg=105)
    return ob


def register_case_door(coll):
    W, H = 0.78, 1.77
    bm = bmesh.new()
    f = 0.05
    mm.add_box(bm, (0, -0.012, 0), (W, 0.012, f), WOOD)
    mm.add_box(bm, (0, -0.012, H - f), (W, 0.012, H), WOOD)
    mm.add_box(bm, (0, -0.012, f), (f, 0.012, H - f), WOOD)
    mm.add_box(bm, (W - f, -0.012, f), (W, 0.012, H - f), WOOD)
    for z in (H / 3, 2 * H / 3):
        mm.add_box(bm, (f, -0.008, z - 0.012), (W - f, 0.008, z + 0.012), WOOD)
    mm.add_box(bm, (f, -0.003, f), (W - f, 0.003, H - f), GLASS, skip=('-x', '+x', '-z', '+z'))
    knob(bm, (W - 0.05, -0.012, H / 2), 0.01)
    mm.add_box(bm, (W - 0.07, -0.016, H / 2 - 0.08), (W - 0.03, -0.012, H / 2 - 0.03), BRASS)   # keyhole escutcheon
    ob = finish('SM_RegisterCase_Door', bm, coll)
    mm.collider_box('COL_RegisterCase_Door', (0, -0.012, 0), (W, 0.012, H), coll)
    mm.socket('SOCKET_Hinge', (0, 0, 0), coll, axis='z', swing_deg=105)
    return ob


def coat_stand(coll):
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.03, 0.05), (0.026, 0.3), (0.034, 0.34), (0.022, 0.4), (0.02, 1.62), (0.032, 1.66),
                      (0.028, 1.74), (0.004, 1.80)], 10, WOOD)
    for i in range(4):
        a = i * math.pi / 2 + math.pi / 4
        d = Vector((math.cos(a), math.sin(a), 0))
        mm.add_cylinder_between(bm, d * 0.02 + Vector((0, 0, 0.12)), d * 0.32 + Vector((0, 0, 0.0)), 0.02, 6, WOOD)
        for z, r in ((1.55, 0.13), (1.32, 0.11)):
            ang = a + (math.pi / 4 if z < 1.5 else 0)
            dd = Vector((math.cos(ang), math.sin(ang), 0))
            mm.add_cylinder_between(bm, dd * 0.02 + Vector((0, 0, z)), dd * r + Vector((0, 0, z + 0.07)), 0.011, 6, BRASS)
            before = set(bm.verts)
            mm.add_lathe(bm, [(0.0005, -0.012), (0.016, 0), (0.0005, 0.012)], 6, BRASS)
            xform(bm, new_verts(bm, before), Matrix.Translation(dd * r + Vector((0, 0, z + 0.07))))
    ob = finish('SM_CoatStand', bm, coll, smooth_angle=50)
    mm.collider_box('COL_CoatStand_Post', (-0.035, -0.035, 0), (0.035, 0.035, 1.8), coll, shape='capsule')
    mm.collider_hull('COL_CoatStand_Feet', [Vector((0.32 * math.cos(a), 0.32 * math.sin(a), z)) for a in
                                            [i * math.pi / 2 + math.pi / 4 for i in range(4)] for z in (0, 0.13)], coll)
    mm.socket('SOCKET_Hook_Coat', (0.13 * math.cos(math.pi / 4), 0.13 * math.sin(math.pi / 4), 1.62), coll,
              slot='vestibule.coat-stand', holds='coat')
    return ob


def oil_lamp(coll):
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.0005, 0), (0.075, 0), (0.075, 0.012), (0.05, 0.03), (0.022, 0.06), (0.02, 0.12),
                      (0.06, 0.15), (0.065, 0.2), (0.04, 0.23), (0.026, 0.24)], 14, BRASS)
    mm.add_lathe(bm, [(0.026, 0.24), (0.034, 0.27), (0.045, 0.31), (0.034, 0.37), (0.024, 0.45), (0.025, 0.46)],
                 14, GLASS, cap_bottom=False, cap_top=False)
    ob = finish('SM_OilLamp_Desk', bm, coll, smooth_angle=60)
    mm.collider_hull('COL_OilLamp_Desk', [Vector((r * math.cos(a), r * math.sin(a), z)) for a in
                                          [i * math.pi / 4 for i in range(8)] for r, z in ((0.075, 0), (0.06, 0.2), (0.03, 0.46))], coll)
    mm.socket('SOCKET_Flame', (0, 0, 0.27), coll, holds='SM_Flame_Small', light='oil lamp', radius_m=4.5, colour='#FFB347')
    return ob


def flame_small(coll):
    bm = bmesh.new()
    flame_shape(bm, (0, 0, 0), 1.0)
    ob = finish('SM_Flame_Small', bm, coll, smooth_angle=80)
    return ob


def letter_rack(coll):
    bm = bmesh.new()
    W = 0.34
    mm.add_box(bm, (-W / 2, 0, 0), (W / 2, 0.015, 0.36), OAK)                      # back board (wall side +Y)
    mm.add_box(bm, (-W / 2, -0.1, 0), (W / 2, 0, 0.015), OAK)
    for i, (y, z) in enumerate(((-0.1, 0.12), (-0.065, 0.22), (-0.032, 0.31))):
        mm.add_box(bm, (-W / 2, y, 0), (W / 2, y + 0.01, z), OAK, skip=('-z',))
    for sx in (-1, 1):
        mm.add_box(bm, (sx * W / 2 - 0.006 * (sx > 0), -0.1, 0), (sx * W / 2 + 0.006 * (sx < 0), 0.015, 0.3), OAK)
    ob = finish('SM_LetterRack', bm, coll)
    mm.collider_box('COL_LetterRack', (-W / 2, -0.1, 0), (W / 2, 0.015, 0.36), coll)
    mm.socket('SOCKET_Letter', (0, -0.08, 0.02), coll, slot='vestibule.letter-rack')
    return ob


def card_drawer(coll):
    bm = bmesh.new()
    W, D, H = 0.13, 0.42, 0.11
    mm.add_box(bm, (-W / 2, -D, 0), (W / 2, 0, 0.006), OAK)
    for sx in (-1, 1):
        mm.add_box(bm, (sx * W / 2 - 0.006 * (sx > 0), -D, 0), (sx * W / 2 + 0.006 * (sx < 0), 0, H * 0.8), OAK)
    mm.add_box(bm, (-W / 2, -0.006, 0), (W / 2, 0, H * 0.8), OAK)
    mm.add_box(bm, (-W / 2 - 0.006, -D - 0.018, -0.004), (W / 2 + 0.006, -D, H), OAK)              # front
    mm.add_box(bm, (-0.025, -D - 0.022, H * 0.62), (0.025, -D - 0.018, H * 0.8), BRASS)             # label holder
    knob(bm, (0, -D - 0.018, H * 0.42), 0.009)
    mm.add_cylinder_between(bm, (0, -D + 0.01, 0.025), (0, -0.01, 0.025), 0.003, 6, BRASS)          # card rod
    ob = finish('SM_CardDrawer', bm, coll)
    mm.collider_box('COL_CardDrawer', (-W / 2, -D - 0.02, 0), (W / 2, 0, H), coll)
    return ob


def catalogue_card(coll):
    bm = bmesh.new()
    mm.add_box(bm, (-0.0625, -0.0003, 0), (0.0625, 0.0003, 0.075), PAPER)
    ob = finish('SM_CatalogueCard', bm, coll)
    mm.collider_box('COL_CatalogueCard', (-0.0625, -0.001, 0), (0.0625, 0.001, 0.075), coll)
    return ob


# ------------------------------------------------------------ reading room --
def great_lectern(coll):
    """Lectern with the locked glass case on top. The three word-wheels
    (SM_WordWheel_1..3) sit in the case's front rail at SOCKET_Wheel_1..3; the
    glass lid (SM_GreatLectern_Lid) hinges at the back."""
    bm = bmesh.new()
    mm.add_box(bm, (-0.38, -0.38, 0), (0.38, 0.38, 0.08), WOOD)
    mm.add_box(bm, (-0.32, -0.32, 0.08), (0.32, 0.32, 0.14), WOOD)
    mm.add_lathe(bm, [(0.12, 0.14), (0.09, 0.2), (0.07, 0.3), (0.1, 0.42), (0.065, 0.55), (0.06, 0.8),
                      (0.09, 0.86), (0.12, 0.9)], 12, WOOD)
    tilt = math.radians(18)
    W, D, T = 0.70, 0.52, 0.16
    zc = 0.9 + math.sin(tilt) * D / 2 + 0.02
    before = set(bm.verts)
    mm.add_box(bm, (-W / 2, -D / 2, 0), (W / 2, D / 2, 0.025), WOOD)                     # case floor
    # front rail: solid between the wheels; at each wheel a pocket (the drum
    # sits in it) behind a thin front plate with a window onto one face
    fy, ry = -D / 2, -D / 2 + 0.07
    pockets = [(-0.15 + 0.15 * i - 0.032, -0.15 + 0.15 * i + 0.032) for i in range(3)]
    edges = [-W / 2] + [e for p in pockets for e in p] + [W / 2]
    for x0, x1 in zip(edges[0::2], edges[1::2]):
        mm.add_box(bm, (x0, fy, 0.025), (x1, ry, T), WOOD)
    for x0, x1 in pockets:
        mm.add_box(bm, (x0, fy, 0.025), (x1, ry, 0.052), WOOD)                         # under the drum
        mm.add_box(bm, (x0, fy, 0.128), (x1, ry, T), WOOD)                             # over it
        mm.add_box(bm, (x0, fy, 0.052), (x1, fy + 0.004, 0.078), WOOD)                 # plate below the window
        mm.add_box(bm, (x0, fy, 0.102), (x1, fy + 0.004, 0.128), WOOD)                 # plate above it
        mm.add_box(bm, (x0, ry - 0.004, 0.052), (x1, ry, 0.128), WOOD)                 # pocket back
    mm.add_box(bm, (-W / 2, D / 2 - 0.03, 0.025), (W / 2, D / 2, T), WOOD)
    for sx in (-1, 1):
        mm.add_box(bm, (sx * W / 2 - 0.03 * (sx > 0), -D / 2, 0.025), (sx * W / 2 + 0.03 * (sx < 0), D / 2, T), WOOD)
    mm.add_box(bm, (-W / 2 + 0.03, -D / 2 + 0.07, 0.025), (W / 2 - 0.03, D / 2 - 0.03, 0.04), CLOTH)   # baize bed
    for x0, x1 in pockets:                                                                # brass bezels
        mm.add_box(bm, (x0 - 0.008, fy - 0.004, 0.068), (x1 + 0.008, fy, 0.078), BRASS)
        mm.add_box(bm, (x0 - 0.008, fy - 0.004, 0.102), (x1 + 0.008, fy, 0.112), BRASS)
        for xa, xb in ((x0 - 0.008, x0 + 0.002), (x1 - 0.002, x1 + 0.008)):
            mm.add_box(bm, (xa, fy - 0.004, 0.078), (xb, fy, 0.102), BRASS)
    case = new_verts(bm, before)
    m = Matrix.Translation((0, 0, zc)) @ Matrix.Rotation(tilt, 4, 'X') @ Matrix.Translation((0, 0, -T / 2))
    xform(bm, case, m)
    wedge = [Vector((x, y, 0.9)) for x in (-0.12, 0.12) for y in (-0.12, 0.12)]
    wedge += [m @ Vector((x, y, 0)) for x in (-0.25, 0.25) for y in (-0.2, 0.2)]
    wv = [bm.verts.new(p) for p in wedge]
    rs = bmesh.ops.convex_hull(bm, input=wv)
    for fc in [g for g in rs['geom'] if isinstance(g, bmesh.types.BMFace)]:
        fc.material_index = WOOD
    ob = finish('SM_GreatLectern', bm, coll)
    # base, column and a hollow case (round 41, game core e759d72d: a book lay inside the solid case hull)
    for cn, lo, hi in container_colliders.great_lectern():
        mm.collider_box(cn, lo, hi, coll)
    for i in range(3):
        mm.socket(f'SOCKET_Wheel_{i + 1}', m @ Vector((-0.15 + 0.15 * i, -D / 2 + 0.035, 0.09)), coll,
                  holds=f'SM_WordWheel_{i + 1}', axis='x', faces=8, wheel=i + 1, face0_deg=157.5,
                  answer_face=0, slot='reading-room.lectern-case')
    mm.socket('SOCKET_LidHinge', m @ Vector((0, D / 2, T)), coll, holds='SM_GreatLectern_Lid', axis='x', swing_deg=80,
              locked=True, slot='reading-room.lectern-case')
    mm.socket('SOCKET_CaseBed', m @ Vector((0, 0.03, 0.045)), coll, holds='book')
    return ob


def lectern_lid(coll):
    W, D = 0.70, 0.52
    bm = bmesh.new()
    f = 0.035
    mm.add_box(bm, (-W / 2, -D, 0), (W / 2, -D + f, 0.03), WOOD)
    mm.add_box(bm, (-W / 2, -f, 0), (W / 2, 0, 0.03), WOOD)
    for sx in (-1, 1):
        mm.add_box(bm, (sx * W / 2 - f * (sx > 0), -D, 0), (sx * W / 2 + f * (sx < 0), 0, 0.03), WOOD)
    mm.add_box(bm, (-W / 2 + f, -D + f, 0.012), (W / 2 - f, -f, 0.018), GLASS, skip=('-x', '+x', '-y', '+y'))
    mm.add_box(bm, (-0.04, -D - 0.012, 0.0), (0.04, -D, 0.03), BRASS)                               # hasp
    ob = finish('SM_GreatLectern_Lid', bm, coll)
    mm.collider_box('COL_GreatLectern_Lid', (-W / 2, -D, 0), (W / 2, 0, 0.03), coll)
    mm.socket('SOCKET_Hinge', (0, 0, 0), coll, axis='x', swing_deg=80)
    return ob


def wheel_material(i):
    """The lettered strip of wheel i (art/tools/prop_textures.py word_wheels,
    from writing/word_wheels.json)."""
    key = f'MM_word_wheel_{i}'
    if key in bpy.data.materials:
        return bpy.data.materials[key]
    m = bpy.data.materials.new(key)
    m.use_nodes = True
    nt = m.node_tree
    n = nt.nodes.new('ShaderNodeTexImage')
    n.image = bpy.data.images.load(os.path.join(mm.ART, 'textures', 'props', f'word_wheel_{i}.png'), check_existing=True)
    uv = nt.nodes.new('ShaderNodeUVMap'); uv.uv_map = 'UVMap'
    nt.links.new(uv.outputs['UV'], n.inputs['Vector'])
    bsdf = nt.nodes['Principled BSDF']
    nt.links.new(n.outputs['Color'], bsdf.inputs['Base Color'])
    bsdf.inputs['Roughness'].default_value = 0.35
    bsdf.inputs['Metallic'].default_value = 0.9
    m['mm_tile_m'] = 1.0
    m['mm_planar'] = True
    return m


def word_wheel(coll, i):
    """Wheel i (1..3) of the lectern case: an 8-faced brass drum on an iron
    axle along X. Face k is centred at 45k + 22.5 deg about +X from +Y
    (toward +Z) and carries word k of writing/word_wheels.json wheel i
    (face 0 = the answer); text reads left to right along +X, upright when
    the face points -Y. Rotating the wheel by face0_deg - 45k shows face k
    in the case window."""
    n, r, w = 8, 0.034, 0.06
    bm = bmesh.new()
    ring0 = [bm.verts.new((-w / 2, r * math.cos(2 * math.pi * k / n), r * math.sin(2 * math.pi * k / n))) for k in range(n)]
    ring1 = [bm.verts.new((w / 2, v.co.y, v.co.z)) for v in ring0]
    for k in range(n):
        j = (k + 1) % n
        f = bm.faces.new((ring0[k], ring1[k], ring1[j], ring0[j]))
        f.material_index = CANVAS                       # the lettered slot (image set below)
    for ring, rev in ((ring0, True), (ring1, False)):
        f = bm.faces.new(ring[::-1] if rev else ring)
        f.material_index = BRASS
    mm.add_cylinder_between(bm, (-w / 2 - 0.012, 0, 0), (w / 2 + 0.012, 0, 0), 0.005, 6, IRON)
    name = f'SM_WordWheel_{i}'
    ob = finish(name, bm, coll, smooth_angle=10)
    ob.data.materials[CANVAS] = wheel_material(i)
    me, step = ob.data, 2 * math.pi / n
    for p in me.polygons:                               # band k of the strip on face k
        if p.material_index != CANVAS:
            continue
        c = p.center
        k = int((math.atan2(c.z, c.y) % (2 * math.pi)) // step)
        for li in p.loop_indices:
            v = me.vertices[me.loops[li].vertex_index].co
            a = (math.atan2(v.z, v.y) - k * step) % (2 * math.pi)
            far = a > step / 2 and a < math.pi            # the face's second edge
            me.uv_layers[0].data[li].uv = ((v.x + w / 2) / w, 1 - (k + far) / n)
    ob['faces'] = n
    ob['wheel'] = i
    ob['face0_deg'] = 157.5
    mm.collider_box(f'COL_{name}', (-w / 2, -r, -r), (w / 2, r, r), coll, shape='capsule')
    return ob


def lamp_bracket(coll):
    """Wall bracket (wall at +Y) carrying a glass-chimney lamp; the flame is
    SM_Flame_Small at SOCKET_Flame, shown when Kindled."""
    bm = bmesh.new()
    mm.add_box(bm, (-0.06, 0, 0), (0.06, 0.015, 0.22), BRASS)                                    # back plate
    pts = [Vector((0, 0.0, 0.11)), Vector((0, -0.12, 0.13)), Vector((0, -0.2, 0.1)), Vector((0, -0.24, 0.02))]
    for a, b in zip(pts, pts[1:]):
        mm.add_cylinder_between(bm, a, b, 0.009, 6, IRON)
    mm.add_lathe(bm, [(0.0005, 0), (0.05, 0.0), (0.055, 0.015), (0.03, 0.04), (0.02, 0.06)], 10, BRASS,
                 axis_origin=(0, -0.24, 0.0))
    mm.add_lathe(bm, [(0.02, 0.06), (0.03, 0.09), (0.038, 0.12), (0.026, 0.18), (0.02, 0.24)], 10, GLASS,
                 axis_origin=(0, -0.24, 0.0), cap_top=False, cap_bottom=False)
    ob = finish('SM_LampBracket', bm, coll, smooth_angle=60)
    mm.collider_box('COL_LampBracket', (-0.06, -0.3, -0.01), (0.06, 0.015, 0.24), coll)
    mm.socket('SOCKET_Flame', (0, -0.24, 0.075), coll, holds='SM_Flame_Small', light='oil lamp', radius_m=4.0,
              colour='#FFB347', kindle=True)
    return ob


def fireplace(coll):
    """Stone surround against a wall (wall at +Y), mantel shelf, iron grate.
    The fire (SM_FireFlames) sits at SOCKET_Fire and lights at 100%."""
    W, H, D = 1.9, 1.45, 0.5
    bm = bmesh.new()
    ow, oh = 1.0, 0.9
    mm.add_box(bm, (-W / 2, -D, 0), (-ow / 2, 0, H), STONE)
    mm.add_box(bm, (ow / 2, -D, 0), (W / 2, 0, H), STONE)
    mm.add_box(bm, (-ow / 2, -D, oh), (ow / 2, 0, H), STONE)
    mm.add_box(bm, (-ow / 2, -D * 0.3, 0), (ow / 2, 0, oh), STONE, skip=('-y',))                # firebox back
    mm.add_box(bm, (-W / 2 - 0.08, -D - 0.1, H), (W / 2 + 0.08, 0, H + 0.08), WOOD)              # mantel
    mm.add_box(bm, (-W / 2 - 0.1, -D - 0.45, 0), (W / 2 + 0.1, 0, 0.05), STONE)                 # hearth
    for x in (-0.3, 0.3):                                                                        # grate
        mm.add_box(bm, (x - 0.015, -D * 0.85, 0.05), (x + 0.015, -D * 0.4, 0.22), IRON)
    for z, y in ((0.12, -D * 0.82), (0.2, -D * 0.82)):
        mm.add_cylinder_between(bm, (-0.32, y, z), (0.32, y, z), 0.01, 6, IRON)
    for i in range(7):
        x = -0.27 + 0.09 * i
        mm.add_cylinder_between(bm, (x, -D * 0.82, 0.08), (x, -D * 0.45, 0.08), 0.008, 5, IRON)
    for x in (-0.15, 0.05, 0.2):                                                                 # unlit logs
        mm.add_cylinder_between(bm, (x - 0.1, -D * 0.7, 0.13), (x + 0.12, -D * 0.5, 0.11), 0.045, 7, WOOD)
    ob = finish('SM_Fireplace', bm, coll)
    mm.collider_box('COL_Fireplace_L', (-W / 2, -D, 0), (-ow / 2, 0, H), coll)
    mm.collider_box('COL_Fireplace_R', (ow / 2, -D, 0), (W / 2, 0, H), coll)
    mm.collider_box('COL_Fireplace_Top', (-W / 2 - 0.08, -D - 0.1, oh), (W / 2 + 0.08, 0, H + 0.08), coll)
    mm.collider_box('COL_Fireplace_Hearth', (-W / 2 - 0.1, -D - 0.45, 0), (W / 2 + 0.1, 0, 0.05), coll)
    mm.socket('SOCKET_Fire', (0, -D * 0.62, 0.12), coll, holds='SM_FireFlames', light='hearth', radius_m=7,
              colour='#FF9A3C', lights_at='room_restored:reading-room:100')
    mm.socket('SOCKET_Portrait', (0, 0, H + 0.35), coll, holds='SM_PortraitFrame')
    return ob


def fire_flames(coll):
    bm = bmesh.new()
    for x, s in ((-0.16, 2.2), (0.0, 3.2), (0.15, 2.5), (-0.07, 1.8), (0.08, 2.0)):
        flame_shape(bm, (x, 0.02 * (x > 0), 0), s)
    return finish('SM_FireFlames', bm, coll, smooth_angle=80)


def portrait_frame(coll):
    """Gilt frame; the canvas is the generated portrait of Yusuf al-Warraq
    (the Fifth Keeper) if present. Hangs on a wall at +Y; origin bottom centre."""
    W, H, f = 0.78, 1.0, 0.09
    bm = bmesh.new()
    uvl = bm.loops.layers.uv.verify()
    for (x0, x1, z0, z1) in ((-W / 2, W / 2, 0, f), (-W / 2, W / 2, H - f, H), (-W / 2, -W / 2 + f, f, H - f), (W / 2 - f, W / 2, f, H - f)):
        mm.add_box(bm, (x0, -0.05, z0), (x1, 0, z1), BRASS)
        mm.add_box(bm, (x0 + 0.015, -0.065, z0 + 0.015), (x1 - 0.015, -0.05, z1 - 0.015), BRASS, skip=('+y',))
    canvas = mm.add_box(bm, (-W / 2 + f, -0.02, f), (W / 2 - f, -0.01, H - f), CANVAS, skip=('+y', '-x', '+x', '-z', '+z'))
    ob = finish('SM_PortraitFrame', bm, coll)
    # planar UV for the canvas face onto the whole portrait image (box_uv tiled it)
    me = ob.data
    bm2 = bmesh.new(); bm2.from_mesh(me)
    uv = bm2.loops.layers.uv.active
    for fc in bm2.faces:
        if fc.material_index == CANVAS:
            for l in fc.loops:
                x, y, z = l.vert.co
                l[uv].uv = ((x + W / 2 - f) / (W - 2 * f), (z - f) / (H - 2 * f))
    bm2.to_mesh(me); bm2.free()
    mm.collider_box('COL_PortraitFrame', (-W / 2, -0.065, 0), (W / 2, 0, H), coll)
    return ob


def broken_ladder(coll):
    """The Reading Room's ladder: its upper treads snapped off (rooms.md)."""
    import build_furniture as bf
    sp = mm.spec()
    return bf.ladder(coll, sp['furniture']['ladder'], sp['bookcase']['rail_height'], missing_top=3,
                     name='SM_RollingLadder_Broken')


# ----------------------------------------------------------------- bindery --
def workbench(coll):
    W, D, H = 2.4, 0.8, 0.9
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2, -D / 2, H - 0.07), (W / 2, D / 2, H), OAK)
    for sx in (-1, 1):
        x = sx * (W / 2 - 0.2)
        for sy in (-1, 1):
            mm.add_box(bm, (x - 0.05, sy * (D / 2 - 0.08) - 0.05, 0), (x + 0.05, sy * (D / 2 - 0.08) + 0.05, H - 0.07), WOOD)
        mm.add_box(bm, (x - 0.05, -D / 2 + 0.03, 0.15), (x + 0.05, D / 2 - 0.03, 0.22), WOOD)
    mm.add_box(bm, (-W / 2 + 0.2, -0.05, 0.15), (W / 2 - 0.2, 0.05, 0.22), WOOD)                 # stretcher
    mm.add_box(bm, (-W / 2 + 0.25, -D / 2 + 0.1, 0.22), (W / 2 - 0.25, D / 2 - 0.1, 0.25), OAK)   # under-shelf
    ob = finish('SM_Workbench', bm, coll)
    mm.collider_box('COL_Workbench_Top', (-W / 2, -D / 2, H - 0.07), (W / 2, D / 2, H), coll)
    for sx in (-1, 1):
        x = sx * (W / 2 - 0.2)
        mm.collider_box(f'COL_Workbench_Trestle{"L" if sx < 0 else "R"}', (x - 0.05, -D / 2 + 0.03, 0), (x + 0.05, D / 2 - 0.03, H - 0.07), coll)
    mm.socket('SOCKET_Bench', (0, 0, H), coll, surface=True)
    return ob


def standing_press(coll):
    """Iron screw, oak platens. The moving platen is SM_PressPlaten on
    SOCKET_Slider (z axis). The platen bed is the bindery station input."""
    W, D = 0.95, 0.6
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2, -D / 2, 0), (W / 2, D / 2, 0.12), OAK)                               # sole
    for sx in (-1, 1):
        mm.add_box(bm, (sx * W / 2 - 0.12 * (sx > 0), -0.09, 0.12), (sx * W / 2 + 0.12 * (sx < 0), 0.09, 1.55), OAK)
    mm.add_box(bm, (-W / 2, -0.11, 1.55), (W / 2, 0.11, 1.72), OAK)                              # head
    mm.add_box(bm, (-W / 2 + 0.12, -D / 2 + 0.05, 0.55), (W / 2 - 0.12, D / 2 - 0.05, 0.65), OAK)   # bed (fixed platen)
    mm.add_cylinder_between(bm, (0, 0, 0.9), (0, 0, 1.95), 0.035, 12, IRON)                      # screw
    for i in range(16):                                                                           # thread ridges
        z = 1.0 + 0.04 * i
        mm.add_lathe(bm, [(0.035, z), (0.045, z + 0.01), (0.035, z + 0.02)], 10, IRON, cap_top=False, cap_bottom=False)
    mm.add_lathe(bm, [(0.06, 1.95), (0.07, 1.98), (0.05, 2.02)], 10, IRON)
    mm.add_cylinder_between(bm, (-0.45, 0, 1.99), (0.45, 0, 1.99), 0.018, 8, IRON)               # tommy bar
    for x in (-0.45, 0.45):
        mm.add_lathe(bm, [(0.0005, -0.03), (0.03, -0.02), (0.03, 0.02), (0.0005, 0.03)], 8, IRON, axis_origin=(x, 0, 1.99))
    ob = finish('SM_StandingPress', bm, coll)
    mm.collider_box('COL_StandingPress_Sole', (-W / 2, -D / 2, 0), (W / 2, D / 2, 0.12), coll)
    for sx in (-1, 1):
        mm.collider_box(f'COL_StandingPress_Cheek{"L" if sx < 0 else "R"}', (sx * W / 2 - 0.12 * (sx > 0), -0.09, 0.12),
                        (sx * W / 2 + 0.12 * (sx < 0), 0.09, 1.55), coll)
    mm.collider_box('COL_StandingPress_Head', (-W / 2, -0.11, 1.55), (W / 2, 0.11, 1.72), coll)
    mm.collider_box('COL_StandingPress_Bed', (-W / 2 + 0.12, -D / 2 + 0.05, 0.55), (W / 2 - 0.12, D / 2 - 0.05, 0.65), coll)
    mm.socket('SOCKET_Slider', (0, 0, 0.9), coll, holds='SM_PressPlaten', axis='z', travel_m=-0.22)
    mm.socket('SOCKET_Station', (0, 0, 0.65), coll, station='bindery-press', inputs=3)
    mm.socket('SOCKET_ServiceHatch', (0, 0.45, 0.0), coll, reveals='bindery.hidden-niche', push_m=0.8)
    return ob


def press_platen(coll):
    bm = bmesh.new()
    mm.add_box(bm, (-0.33, -0.25, 0), (0.33, 0.25, 0.09), OAK)
    mm.add_lathe(bm, [(0.06, 0.09), (0.05, 0.13), (0.045, 0.15)], 10, IRON)
    ob = finish('SM_PressPlaten', bm, coll)
    mm.collider_box('COL_PressPlaten', (-0.33, -0.25, 0), (0.33, 0.25, 0.09), coll)
    mm.socket('SOCKET_Slider', (0, 0, 0), coll, axis='z')
    return ob


def sewing_frame(coll):
    bm = bmesh.new()
    mm.add_box(bm, (-0.35, -0.18, 0), (0.35, 0.18, 0.04), OAK)
    for x in (-0.28, 0.28):
        mm.add_lathe(bm, [(0.04, 0.04), (0.04, 0.07), (0.03, 0.08)], 8, WOOD, axis_origin=(x, 0, 0))
        mm.add_cylinder_between(bm, (x, 0, 0.04), (x, 0, 0.48), 0.016, 8, WOOD)
    mm.add_box(bm, (-0.33, -0.03, 0.46), (0.33, 0.03, 0.52), OAK)
    for x in (-0.12, -0.04, 0.04, 0.12):                                                         # sewing cords
        mm.add_cylinder_between(bm, (x, 0, 0.04), (x, 0, 0.46), 0.002, 4, CLOTH, caps=False)
    ob = finish('SM_SewingFrame', bm, coll)
    mm.collider_box('COL_SewingFrame', (-0.35, -0.18, 0), (0.35, 0.18, 0.52), coll)
    return ob


def thread_cabinet(coll):
    """Forty labelled drawers (5 x 8); each opening has SOCKET_Drawer_<r>_<c>
    for an SM_ThreadDrawer; the bottom-right one is locked (five-threads)."""
    W, D, H = 0.9, 0.42, 1.8
    cols, rows = 5, 8
    bm = bmesh.new()
    t = 0.025
    mm.add_box(bm, (-W / 2, -D / 2, 0), (-W / 2 + t, D / 2, H), WOOD)
    mm.add_box(bm, (W / 2 - t, -D / 2, 0), (W / 2, D / 2, H), WOOD)
    mm.add_box(bm, (-W / 2 + t, D / 2 - 0.01, 0.1), (W / 2 - t, D / 2, H - 0.03), WOOD)
    mm.add_box(bm, (-W / 2, -D / 2, 0), (W / 2, D / 2, 0.1), WOOD)
    mm.add_box(bm, (-W / 2 - 0.02, -D / 2 - 0.03, H - 0.05), (W / 2 + 0.02, D / 2, H), WOOD)
    cw = (W - 2 * t) / cols
    rh = (H - 0.15) / rows
    for r in range(rows + 1):
        z = 0.1 + r * rh
        mm.add_box(bm, (-W / 2 + t, -D / 2, z - 0.006), (W / 2 - t, D / 2 - 0.01, z + 0.006), WOOD, skip=('-x', '+x'))
    for c in range(1, cols):
        x = -W / 2 + t + c * cw
        mm.add_box(bm, (x - 0.006, -D / 2, 0.1), (x + 0.006, D / 2 - 0.01, H - 0.05), WOOD, skip=('-z', '+z'))
    ob = finish('SM_ThreadCabinet', bm, coll)
    mm.collider_box('COL_ThreadCabinet', (-W / 2, -D / 2, 0), (W / 2, D / 2, H), coll)
    for r in range(rows):
        for c in range(cols):
            locked = (r == 0 and c == cols - 1)
            mm.socket(f'SOCKET_Drawer_{r}_{c}', (-W / 2 + t + (c + 0.5) * cw, -D / 2, 0.1 + r * rh + 0.006), coll,
                      holds='SM_ThreadDrawer', axis='y', travel_m=-0.3, locked=locked,
                      **({'unlocks_on': 'set:five-threads'} if locked else {}))
    return ob


def thread_drawer(coll):
    w, h, d = 0.164, 0.199, 0.38
    bm = bmesh.new()
    mm.add_box(bm, (-w / 2, 0, 0), (w / 2, d, 0.006), OAK)
    for sx in (-1, 1):
        mm.add_box(bm, (sx * w / 2 - 0.006 * (sx > 0), 0, 0), (sx * w / 2 + 0.006 * (sx < 0), d, h * 0.7), OAK)
    mm.add_box(bm, (-w / 2, d - 0.006, 0), (w / 2, d, h * 0.7), OAK)
    mm.add_box(bm, (-w / 2, -0.016, 0), (w / 2, 0, h), OAK)                                      # front
    mm.add_box(bm, (-0.03, -0.02, h * 0.62), (0.03, -0.016, h * 0.82), BRASS)                    # label frame
    knob(bm, (0, -0.016, h * 0.38), 0.009)
    ob = finish('SM_ThreadDrawer', bm, coll)
    mm.collider_box('COL_ThreadDrawer', (-w / 2, -0.016, 0), (w / 2, d, h), coll)
    return ob


def five_slot_shelf(coll):
    """Wen's shelf: five bays for the Five Threads volumes, with a title
    board for the brush-written label (五線)."""
    W = 0.42
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2, -0.24, 0), (W / 2, 0, 0.02), WOOD)
    mm.add_box(bm, (-W / 2, -0.012, 0.02), (W / 2, 0, 0.3), WOOD)
    pitch = (W - 0.02) / 5
    for i in range(6):
        x = -W / 2 + 0.01 + pitch * i
        mm.add_box(bm, (x - 0.006, -0.22, 0.02), (x + 0.006, -0.012, 0.26), WOOD)
    mm.add_box(bm, (-0.09, -0.245, -0.06), (0.09, -0.235, 0.0), PAPER)                           # title board
    ob = finish('SM_FiveSlotShelf', bm, coll)
    mm.collider_box('COL_FiveSlotShelf', (-W / 2, -0.24, 0), (W / 2, 0, 0.3), coll)
    for i in range(5):
        mm.socket(f'SOCKET_Wen_{i + 1}', (-W / 2 + 0.01 + pitch * (i + 0.5), -0.12, 0.02), coll, slot=f'bindery.wen-{i + 1}')
    mm.socket('SOCKET_Label', (0, -0.246, -0.03), coll, text='五線', font='cjk')
    return ob


def glue_pot(coll):
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.0005, 0), (0.06, 0), (0.065, 0.02), (0.06, 0.11), (0.067, 0.12), (0.055, 0.125)], 12, IRON)
    mm.add_lathe(bm, [(0.0005, 0.1), (0.054, 0.1)], 12, PAPER, cap_bottom=False)                  # paste surface
    mm.add_cylinder_between(bm, (0.0, 0.0, 0.06), (0.05, 0.02, 0.22), 0.008, 6, WOOD)           # brush
    mm.add_lathe(bm, [(0.0005, 0.0), (0.014, 0.01), (0.012, 0.04), (0.0005, 0.05)], 6, CLOTH, axis_origin=(0, 0, 0.03))
    ob = finish('SM_GluePot', bm, coll)
    mm.collider_hull('COL_GluePot', [Vector((0.067 * math.cos(a), 0.067 * math.sin(a), z)) for a in
                                     [i * math.pi / 4 for i in range(8)] for z in (0, 0.125)], coll)
    return ob


def cutting_board(coll):
    bm = bmesh.new()
    mm.add_box(bm, (-0.3, -0.22, 0), (0.3, 0.22, 0.02), OAK)
    ob = finish('SM_CuttingBoard', bm, coll)
    mm.collider_box('COL_CuttingBoard', (-0.3, -0.22, 0), (0.3, 0.22, 0.02), coll)
    return ob


def binders_knife(coll):
    bm = bmesh.new()
    mm.add_box(bm, (-0.11, -0.012, 0), (0.0, 0.012, 0.018), WOOD)                                # handle
    vs = [bm.verts.new(p) for p in ((0, -0.014, 0.002), (0.09, -0.006, 0.002), (0.1, 0.0, 0.002), (0.0, 0.014, 0.002),
                                    (0, -0.014, 0.005), (0.09, -0.006, 0.005), (0.1, 0.0, 0.005), (0.0, 0.014, 0.005))]
    res = bmesh.ops.convex_hull(bm, input=vs)
    for fc in [g for g in res['geom'] if isinstance(g, bmesh.types.BMFace)]:
        fc.material_index = IRON
    ob = finish('SM_BindersKnife', bm, coll, smooth_angle=20)
    mm.collider_box('COL_BindersKnife', (-0.11, -0.014, 0), (0.1, 0.014, 0.018), coll)
    return ob


def thread_spool(coll):
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.0005, 0), (0.022, 0), (0.022, 0.006), (0.012, 0.008), (0.012, 0.042), (0.022, 0.044),
                      (0.022, 0.05), (0.0005, 0.05)], 10, WOOD)
    mm.add_lathe(bm, [(0.017, 0.008), (0.018, 0.012), (0.018, 0.038), (0.017, 0.042)], 10, CLOTH, cap_top=False, cap_bottom=False)
    ob = finish('SM_ThreadSpool', bm, coll)
    mm.collider_box('COL_ThreadSpool', (-0.022, -0.022, 0), (0.022, 0.022, 0.05), coll, shape='capsule')
    return ob


def leather_offcut(coll):
    bm = bmesh.new()
    pts = [(0, 0), (0.14, 0.01), (0.17, 0.07), (0.12, 0.11), (0.03, 0.1), (-0.02, 0.05)]
    lo = [bm.verts.new((x - 0.07, y - 0.05, 0)) for x, y in pts]
    hi = [bm.verts.new((x - 0.07, y - 0.05, 0.003)) for x, y in pts]
    bm.faces.new(lo[::-1]).material_index = LEATHER
    bm.faces.new(hi).material_index = LEATHER
    for i in range(len(pts)):
        j = (i + 1) % len(pts)
        bm.faces.new((lo[i], lo[j], hi[j], hi[i])).material_index = LEATHER
    ob = finish('SM_LeatherOffcut', bm, coll)
    mm.collider_box('COL_LeatherOffcut', (-0.09, -0.05, 0), (0.1, 0.06, 0.003), coll)
    return ob


# ------------------------------------------------------------------ cases --
def case_regions():
    return mm.spec()['uv_layouts']['case']['regions']


def region_uv(region, fx, fy):
    x0, y0, x1, y1 = region
    return (x0 + fx * (x1 - x0), 1.0 - (y0 + fy * (y1 - y0)))


LABEL_OUT = 0.0006          # a label's paper stands this proud of its case
WOOD_END = 0.5              # the edges region's first half is the case's own stuff; its other half carries a painted tag no case shows


def label_face(bm, uvl, region, at, right, down, w, h):
    """A flat label face: `region` 1 is the title, 2 the numeral (art/tools/case_labels.py; bliss/docs/lighting.md, Material
    regions: UV0's integer part). at: its top left corner as it is read; right, down: the way its lettering runs and its lines go."""
    at, right, down = Vector(at), Vector(right), Vector(down)
    corners = ((0, 1), (1, 1), (1, 0), (0, 0))
    f = bm.faces.new([bm.verts.new(at + right * (w * u) + down * (h * v)) for u, v in corners])
    for l, (u, v) in zip(f.loops, corners):
        l[uvl].uv = (region + 0.002 + 0.996 * u, 1.0 - v)


def case_box(coll):
    """Lidded box case for a codex (form c), standing like a book in the book
    convention (art/books/BINDINGS.md, "The book mesh convention"): 0.10 thick
    along X, 0.24 deep along Y, 0.32 tall; its face (the generated art) is the
    front cover, toward +X, and its narrow end toward -Y (the aisle) carries the
    label, like a spine: the numeral upright at the head, the title running down under it. Both covers carry them too, lying
    flat: large on the back, in a strip along the foot of the front (its art stays in view). Until 2026-11-28 it stood face-out (broad face toward
    -Y), so in a spine-out slot it stood sideways (design ruling: the Register Case).
    Scaled per book by physical.dimensions_cm. UV layout `case`."""
    H, W, T = 0.32, 0.24, 0.10
    R = case_regions()
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2, -T / 2, 0), (W / 2, T / 2, H))
    bmesh.ops.bevel(bm, geom=bm.edges[:], offset=0.004, segments=1, affect='EDGES')
    bm.normal_update()
    uvl = bm.loops.layers.uv.verify()
    for f in bm.faces:
        n = f.normal
        for l in f.loops:
            x, y, z = l.vert.co
            if n.y < -0.9:
                l[uvl].uv = region_uv(R['front'], (x + W / 2) / W, 1 - z / H)
            elif n.y > 0.9:
                l[uvl].uv = region_uv(R['back'], (W / 2 - x) / W, 1 - z / H)
            else:
                u = ((x + W / 2) / W if abs(n.z) > 0.5 else (z / H)) * WOOD_END
                # (turned over on the label's end, n.x < 0, and on the top: mapped one way on all four, its text read backwards there)
                v = (T / 2 - y) / T if n.x < -0.5 or n.z > 0.5 else (y + T / 2) / T
                l[uvl].uv = region_uv(R['edges'], min(max(u, 0), 1), min(max(v, 0), 1))
    # into the book convention: a quarter turn about Z (UVs ride along), the face to +X, the left end to -Y
    bmesh.ops.rotate(bm, verts=bm.verts[:], cent=(0, 0, 0), matrix=Matrix.Rotation(math.radians(90), 3, 'Z'))
    X, Y, Z, out = Vector((1, 0, 0)), Vector((0, 1, 0)), Vector((0, 0, 1)), LABEL_OUT
    end = -W / 2 - out                                                                    # the spine end, seen from -Y
    label_face(bm, uvl, 2, (-0.042, end, 0.302), X, -Z, 0.084, 0.063)
    label_face(bm, uvl, 1, (0.042, end, 0.237), -Z, -X, 0.18, 0.084)
    back = -T / 2 - out                                                                   # the back cover, seen from -X
    label_face(bm, uvl, 1, (back, 0.09, 0.27), -Y, -Z, 0.18, 0.084)
    label_face(bm, uvl, 2, (back, 0.042, 0.184), -Y, -Z, 0.084, 0.063)
    front = T / 2 + out                                                                   # the front cover, seen from +X
    label_face(bm, uvl, 2, (front, -0.1105, 0.078), Y, -Z, 0.0853, 0.064)
    label_face(bm, uvl, 1, (front, -0.0262, 0.078), Y, -Z, 0.1365, 0.064)
    ob = mm.new_object('SM_Book_CaseBox', bm, coll, [case_material('box')])
    mm.collider_box('COL_Book_CaseBox', (-T / 2, -W / 2, 0), (T / 2, W / 2, H), coll)
    mm.socket('SOCKET_Spine', (0, -W / 2, 0), coll, note='the narrow end toward the aisle, as a codex spine')
    mm.socket('SOCKET_Label', (0, -W / 2, H * 0.12), coll, carries='call-number tag')
    return ob


def case_round(coll):
    """Cylindrical case with a lid (a cedar roll case, a leather capsa);
    stands on its base; nominal Ø0.14 x 0.34, scaled per book. The side
    wraps the generated art (regions front+back as one band), its front toward the
    aisle (-Y) and its seam behind. The lid's band carries the label there: title, then numeral."""
    r, H, seg = 0.07, 0.34, 20
    R = case_regions()
    bm = bmesh.new()
    uvl = bm.loops.layers.uv.verify()
    side = [R['front'][0], R['front'][1], R['back'][2], R['back'][3]]
    a0 = math.pi / 2                                          # the band starts at the back: its middle, where the art is, faces the aisle
    rings = [[bm.verts.new((r * math.cos(2 * math.pi * i / seg + a0), r * math.sin(2 * math.pi * i / seg + a0), z))
              for i in range(seg)] for z in (0.0, H)]
    for i in range(seg):
        j = (i + 1) % seg
        f = bm.faces.new((rings[0][i], rings[0][j], rings[1][j], rings[1][i]))
        for l, (u, v) in zip(f.loops, ((i / seg, 1), ((i + 1) / seg, 1), ((i + 1) / seg, 0), (i / seg, 0))):
            l[uvl].uv = region_uv(side, u, v)
    for ring, top in ((rings[0], False), (rings[1], True)):
        f = bm.faces.new(ring if top else ring[::-1])
        for l in f.loops:
            x, y, _ = l.vert.co
            l[uvl].uv = region_uv(R['edges'], 0.15 + 0.12 * x / r, 0.5 - 0.45 * y / r)
    lid_r = r * 1.06
    ring2 = [[bm.verts.new((lid_r * math.cos(2 * math.pi * i / seg), lid_r * math.sin(2 * math.pi * i / seg), z))
              for i in range(seg)] for z in (H - 0.05, H + 0.008)]
    for i in range(seg):
        j = (i + 1) % seg
        f = bm.faces.new((ring2[0][i], ring2[0][j], ring2[1][j], ring2[1][i]))
        for l in f.loops:
            l[uvl].uv = region_uv(R['edges'], 0.02 + (WOOD_END - 0.04) * i / seg, 0.5)
    f = bm.faces.new(ring2[1])
    for l in f.loops:
        x, y, _ = l.vert.co
        l[uvl].uv = region_uv(R['edges'], 0.15 + 0.12 * x / lid_r, 0.5 - 0.45 * y / lid_r)
    rl, hl, top = lid_r + LABEL_OUT, 0.037, H - 0.0045  # the label round the lid's front: 3.7 cm high, 100 degrees of it: all of it
    # shows from the front, and in the hands from a little above
    tw, nw = hl * 180 / 84, hl * 84 / 63
    start = -math.pi / 2 - (tw + nw) / rl / 2
    for region, w, at, n in ((1, tw, 0.0, 8), (2, nw, tw, 5)):
        for k in range(n):
            a, b = start + (at + w * k / n) / rl, start + (at + w * (k + 1) / n) / rl
            f = bm.faces.new([bm.verts.new((rl * math.cos(t), rl * math.sin(t), z)) for t, z in ((a, top - hl), (b, top - hl), (b, top), (a, top))])
            for l, (u, v) in zip(f.loops, ((k / n, 0), ((k + 1) / n, 0), ((k + 1) / n, 1), (k / n, 1))):
                l[uvl].uv = (region + 0.002 + 0.996 * u, v)
    bm.normal_update()
    ob = mm.new_object('SM_Book_CaseRound', bm, coll, [case_material('round')])
    mm.collider_box('COL_Book_CaseRound', (-lid_r, -lid_r, 0), (lid_r, lid_r, H + 0.008), coll, shape='capsule')
    mm.socket('SOCKET_Label', (0, -lid_r, H), coll, carries='call-number tag')
    return ob


def case_material(kind):
    key = f'MM_Book_case_{kind}'
    if key in bpy.data.materials:
        return bpy.data.materials[key]
    p = os.path.join(mm.ART, 'textures', 'books', f'blank_c{kind[0]}_basecolor.png')
    m = bpy.data.materials.new(key)
    m.use_nodes = True
    if os.path.exists(p):
        nt = m.node_tree
        n = nt.nodes.new('ShaderNodeTexImage')
        n.image = bpy.data.images.load(p, check_existing=True)
        nt.links.new(n.outputs['Color'], nt.nodes['Principled BSDF'].inputs['Base Color'])
    return m


# ------------------------------------------------------------------- main --
PROPS = [
    ('SM_CirculationDesk', circulation_desk), ('SM_BookDrop_Plate', book_drop_plate),
    ('SM_BookDrop_Hopper', hopper), ('SM_BookDrop_HopperLid', hopper_lid),
    ('SM_RegisterCase', register_case), ('SM_RegisterCase_Door', register_case_door),
    ('SM_CoatStand', coat_stand), ('SM_OilLamp_Desk', oil_lamp), ('SM_Flame_Small', flame_small),
    ('SM_LetterRack', letter_rack), ('SM_CardDrawer', card_drawer), ('SM_CatalogueCard', catalogue_card),
    ('SM_GreatLectern', great_lectern), ('SM_GreatLectern_Lid', lectern_lid), ('SM_WordWheel_1', lambda c: word_wheel(c, 1)),
    ('SM_WordWheel_2', lambda c: word_wheel(c, 2)), ('SM_WordWheel_3', lambda c: word_wheel(c, 3)),
    ('SM_LampBracket', lamp_bracket), ('SM_Fireplace', fireplace), ('SM_FireFlames', fire_flames),
    ('SM_PortraitFrame', portrait_frame), ('SM_RollingLadder_Broken', broken_ladder),
    ('SM_Workbench', workbench), ('SM_StandingPress', standing_press), ('SM_PressPlaten', press_platen),
    ('SM_SewingFrame', sewing_frame), ('SM_ThreadCabinet', thread_cabinet), ('SM_ThreadDrawer', thread_drawer),
    ('SM_FiveSlotShelf', five_slot_shelf), ('SM_GluePot', glue_pot), ('SM_CuttingBoard', cutting_board),
    ('SM_BindersKnife', binders_knife), ('SM_ThreadSpool', thread_spool), ('SM_LeatherOffcut', leather_offcut),
]
CASES = [('SM_Book_CaseBox', case_box), ('SM_Book_CaseRound', case_round)]


def main(only=None, save_blend=True):
    mm.reset_scene()
    root = mm.collection('Rooms')
    out = {}
    for name, fn in PROPS + CASES:
        if only and name not in only:
            continue
        coll = mm.collection(name, root)
        ob = fn(coll)
        out[name] = mm.tri_count(ob)
    if save_blend:
        save()
    return out


def save():
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_rooms.blend'))


def bake_export(name, size=None):
    ob = bpy.data.objects[name]
    coll = ob.users_collection[0]
    if name.startswith('SM_Book_Case'):
        return {'meshes0': mm.glb_mesh_names(mm.export_glb(coll, name))[0][0]}
    if not ob.data.materials[0].name.endswith('_Baked'):
        small = max(ob.dimensions) < 0.3
        mm.bake_prop(ob, name, size or (512 if small else 1024))
    return {'meshes0': mm.glb_mesh_names(mm.export_glb(coll, name))[0][0]}
