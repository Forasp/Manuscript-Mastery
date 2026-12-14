# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Modular architecture kit: walls (plain, panelled, with standard openings),
floors, ceilings, stairs, gallery, pilaster, doors and windows.

the design ruling: the library is one scene with rooms streamed in, so rooms are
built from these modules and joined at doorways of standard sizes
(kit_spec.json `architecture.openings`). Every opening carries a
SOCKET_Doorway / SOCKET_Window empty with its class, so two rooms mate
wherever their sockets share a class and position.

Conventions: 1 m grid, 3 m storey, walls 0.30 thick centred on their grid
line, origin at the wall's base centre, the room-facing side is -Y.
Floors: top at z = 0. Ceilings: underside at z = 0 (place at the storey
height). Everything is baked to a per-module atlas (mm.bake_prop).
Output: art/blender/kit_architecture.blend, project/assets/models/SM_*.glb
"""
import math
import os

import bmesh
import bpy
from mathutils import Matrix, Vector

import mm_common as mm

PLASTER, WOOD, OAK, STONE, MARBLE, BRASS, IRON, GLASS = range(8)


def materials():
    return [mm.tiling_material('plaster'), mm.tiling_material('wood_dark'), mm.tiling_material('oak_shelf'),
            mm.tiling_material('stone_floor'), mm.tiling_material('marble_chequer'), mm.tiling_material('brass'),
            mm.flat_material('iron', mm.srgb_to_linear('#2C2A28'), rough=0.55, metal=0.85),
            glass_light()]


def glass_light():
    """The windows' and skylights' paper-light panes. Their glow follows the sky (the lighting session, 2026-11-28,
    engine mm/room-mood): emissive_sky 1 multiplies the glow by the sky's colour. Strength 2 in the .bmat (lighting's
    glass review, 2026-11-28: at 6 the noon panes blew out to white slabs with a bloom halo and no glazing bars, and
    auto-exposure clipped 9% of the Scriptorium; at 2 the bars read and nothing clips at any hour). 2.454 here: the
    exporter folds the emission colour's brightest channel (0.815) into the strength. emissive_sky rides the glTF
    material's extras. Windows and skylights only: a prop's glass is clear_glass()."""
    m = mm.flat_material('glass_light', mm.srgb_to_linear('#D8D4C6'), rough=0.15,
                         emission=mm.srgb_to_linear('#E9E4D6'), strength=2.454)
    m['emissive_sky'] = 1
    return m


def clear_glass():
    """A prop's glass (a lens, the alembic's receiver, a lamp shade): clear, never lit (lighting's glass review: they
    took the panes' glow and shone like lamps at every hour). A lit lamp's shade is game core's to switch."""
    return mm.flat_material('glass_clear', mm.srgb_to_linear('#B9C4C0'), rough=0.08)


def spec():
    return mm.spec()['architecture']


def opening(cls):
    return dict(spec()['openings'][cls], cls=cls)


# ---------------------------------------------------------------- walls --
def hole_outline(o, cx, segments=12):
    """Opening outline in the wall plane (x, z), counter-clockwise."""
    w, h, s = o['width'], o['height'], o['sill']
    x0, x1 = cx - w / 2, cx + w / 2
    if not o.get('round_top'):
        return [(x0, s), (x1, s), (x1, s + h), (x0, s + h)]
    r = w / 2
    spring = s + h - r
    pts = [(x0, s), (x1, s)]
    for i in range(segments + 1):
        a = math.pi * i / segments
        pts.append((cx + r * math.cos(a), spring + r * math.sin(a)))
    pts.append((x0, s))
    return pts[:-1]


def wall(bm, W, H, holes=(), mat=PLASTER, t=None):
    """A wall slab with holes. holes: [(opening dict, cx)]. The face with
    holes is triangle-filled, then extruded through the thickness, so the
    openings get reveals for free."""
    t = t if t is not None else spec()['wall_thickness']
    y0 = -t / 2
    loops = [[(-W / 2, 0), (W / 2, 0), (W / 2, H), (-W / 2, H)]]
    for o, cx in holes:
        loops.append(hole_outline(o, cx))
    edges = []
    for loop in loops:
        vs = [bm.verts.new((x, y0, z)) for x, z in loop]
        for a, b in zip(vs, vs[1:] + vs[:1]):
            edges.append(bm.edges.new((a, b)))
    res = bmesh.ops.triangle_fill(bm, use_beauty=True, use_dissolve=False, edges=edges, normal=(0, -1, 0))
    faces = [f for f in res['geom'] if isinstance(f, bmesh.types.BMFace)]
    ext = bmesh.ops.extrude_face_region(bm, geom=faces)
    moved = [v for v in ext['geom'] if isinstance(v, bmesh.types.BMVert)]
    bmesh.ops.translate(bm, vec=(0, t, 0), verts=moved)
    for f in bm.faces:
        f.material_index = mat if f.material_index == 0 else f.material_index
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    # the wall's foot 3 mm under the floor: a doorway's reveal floor at z = 0 lay in the floor tiles' plane and
    # z-fought with them (playtest 2026-11-27b). Sunk, the floor wins where it reaches, and the reveal still fills
    # the strip past the floor's edge (deleted, that strip showed the sky)
    for v in bm.verts:
        if abs(v.co.z) < 1e-5:
            v.co.z = -0.003
    return faces


def wall_colliders(name, W, H, holes, coll, t=None):
    """Solid wall pieces as boxes: one box per span between and above
    openings (round tops collide as their bounding rectangle)."""
    t = t if t is not None else spec()['wall_thickness']
    xs = sorted((cx - o['width'] / 2, cx + o['width'] / 2, o) for o, cx in holes)
    x = -W / 2
    n = 0
    for a, b, o in xs:
        if a > x + 1e-4:
            mm.collider_box(f'COL_{name}_{n}', (x, -t / 2, 0), (a, t / 2, H), coll); n += 1
        top = o['sill'] + o['height']
        if top < H - 1e-4:
            mm.collider_box(f'COL_{name}_{n}', (a, -t / 2, top), (b, t / 2, H), coll); n += 1
        if o['sill'] > 1e-4:
            mm.collider_box(f'COL_{name}_{n}', (a, -t / 2, 0), (b, t / 2, o['sill']), coll); n += 1
        x = b
    if x < W / 2 - 1e-4:
        mm.collider_box(f'COL_{name}_{n}', (x, -t / 2, 0), (W / 2, t / 2, H), coll)


def wainscot(bm, W, holes, height=1.2, t=None):
    """Dark-wood panelling on the room side: a back board, base, top rail and
    stiles, skipping door openings and stopping under window sills."""
    t = t if t is not None else spec()['wall_thickness']
    y = -t / 2
    spans = [(-W / 2, W / 2, height)]
    for o, cx in holes:
        a, b = cx - o['width'] / 2 - 0.08, cx + o['width'] / 2 + 0.08
        out = []
        for s0, s1, h in spans:
            if b <= s0 or a >= s1:
                out.append((s0, s1, h)); continue
            if a > s0:
                out.append((s0, a, h))
            if o['sill'] > 0.3:
                out.append((max(a, s0), min(b, s1), min(h, o['sill'] - 0.05)))
            if b < s1:
                out.append((b, s1, h))
        spans = out
    for s0, s1, h in spans:
        if s1 - s0 < 0.05:
            continue
        mm.add_box(bm, (s0, y - 0.012, 0), (s1, y, h), WOOD, skip=('+y',))                    # panel board
        mm.add_box(bm, (s0, y - 0.03, 0), (s1, y - 0.012, 0.16), WOOD, skip=('+y',))          # skirting
        mm.add_box(bm, (s0, y - 0.035, h - 0.06), (s1, y - 0.012, h), WOOD, skip=('+y',))     # top rail
        n = max(1, int(round((s1 - s0) / 0.5)))
        for i in range(n + 1):                                                                 # stiles
            x = s0 + (s1 - s0) * i / n
            xa, xb = max(s0, x - 0.03), min(s1, x + 0.03)
            mm.add_box(bm, (xa, y - 0.025, 0.16), (xb, y - 0.012, h - 0.06), WOOD, skip=('+y', '-z', '+z'))


def build_wall(name, W, H, holes=(), panelled=False, coll=None):
    bm = bmesh.new()
    wall(bm, W, H, holes)
    if panelled:
        wainscot(bm, W, holes, height=1.2 if H <= 3.01 else 2.4)
    ob = finish(name, bm, coll)
    wall_colliders(name, W, H, holes, coll)
    for o, cx in holes:
        kind = 'Window' if o['cls'].startswith('W') else 'Doorway'
        mm.socket(f'SOCKET_{kind}_{o["cls"]}', (cx, 0, o['sill']), coll, opening=o['cls'], width=o['width'],
                  height=o['height'], wall_thickness=spec()['wall_thickness'])
    return ob


# ----------------------------------------------------- floors, ceilings --
def build_floor(name, mat, coll, size=2.0):
    bm = bmesh.new()
    th = spec()['floor_thickness']
    mm.add_box(bm, (-size / 2, -size / 2, -th), (size / 2, size / 2, 0), mat, skip=('-z',))
    ob = finish(name, bm, coll)
    mm.collider_box(f'COL_{name}', (-size / 2, -size / 2, -th), (size / 2, size / 2, 0), coll)
    return ob


def build_ceiling(name, coll, beams=False, skylight=False, size=2.0):
    bm = bmesh.new()
    th = spec()['floor_thickness']
    if skylight:
        hole = 0.6
        for (x0, x1, y0, y1) in ((-1, 1, -1, -hole), (-1, 1, hole, 1), (-1, -hole, -hole, hole), (hole, 1, -hole, hole)):
            mm.add_box(bm, (x0, y0, 0), (x1, y1, th), PLASTER, skip=('+z',))
        for x in (-hole, hole):                                              # oak frame and glazing bars
            mm.add_box(bm, (x - 0.04, -hole, 0), (x + 0.04, hole, th + 0.04), OAK)
            mm.add_box(bm, (-hole, x - 0.04, 0), (hole, x + 0.04, th + 0.04), OAK)
        mm.add_box(bm, (-0.02, -hole, th - 0.02), (0.02, hole, th + 0.02), OAK)
        mm.add_box(bm, (-hole, -0.02, th - 0.02), (hole, 0.02, th + 0.02), OAK)
        mm.add_box(bm, (-hole, -hole, th - 0.005), (hole, hole, th), GLASS, skip=('+z',))
    else:
        mm.add_box(bm, (-size / 2, -size / 2, 0), (size / 2, size / 2, th), PLASTER, skip=('+z',))
    if beams:
        for y in (-0.5, 0.5):
            mm.add_box(bm, (-size / 2, y - 0.1, -0.25), (size / 2, y + 0.1, 0), WOOD, skip=('+z',))
    ob = finish(name, bm, coll)
    mm.collider_box(f'COL_{name}', (-size / 2, -size / 2, -0.25 if beams else 0), (size / 2, size / 2, th), coll)
    if skylight:
        mm.socket('SOCKET_Skylight', (0, 0, 0), coll, light='paper-light', area_m=1.44)
    return ob


# ------------------------------------------------------- stair, gallery --
def build_stair(coll):
    st = spec()['stair']
    W, R, n, g = st['width'], st['rise'], st['steps'], st['going']
    r = R / n
    bm = bmesh.new()
    for i in range(n):
        mm.add_box(bm, (-W / 2, i * g, 0), (W / 2, (i + 1) * g + 0.02, (i + 1) * r), STONE, skip=('-z',))
    L = n * g
    for sx in (-1, 1):                                                       # oak stringers on both sides
        x0, x1 = (-W / 2 - 0.06, -W / 2) if sx < 0 else (W / 2, W / 2 + 0.06)
        vs = [bm.verts.new(p) for p in ((x0, -0.05, 0), (x0, L, R - 0.2), (x0, L, R + 0.15), (x0, -0.05, 0.3))]
        ws = [bm.verts.new((x1, v.co.y, v.co.z)) for v in vs]
        bm.faces.new(vs if sx > 0 else vs[::-1]).material_index = OAK
        bm.faces.new(ws[::-1] if sx > 0 else ws).material_index = OAK
        for a, b in zip(range(4), [1, 2, 3, 0]):
            bm.faces.new((vs[a], vs[b], ws[b], ws[a])).material_index = OAK
    ob = finish('SM_Stair_Straight', bm, coll, smooth_angle=10)
    mm.collider_hull('COL_Stair_Straight_Ramp', [Vector((x, y, z)) for x in (-W / 2, W / 2)
                                                 for y, z in ((0, 0), (L, R), (L, 0), (0, r))], coll)
    mm.socket('SOCKET_StairTop', (0, L, R), coll, rise=R)
    return ob


def build_gallery(coll, length=2.0):
    """A 2 m run of gallery walkway with its balustrade. Origin at the back
    (wall) edge, deck top at z = 0: place at the storey height."""
    gs = spec()['gallery']
    D = gs['depth']
    bm = bmesh.new()
    mm.add_box(bm, (-length / 2, -D, -0.14), (length / 2, 0, 0), OAK)                  # deck
    for x in (-length / 2 + 0.25, length / 2 - 0.25):                                   # carved brackets
        vs = [Vector(p) for p in ((x - 0.04, 0, -0.14), (x - 0.04, 0, -0.75), (x - 0.04, -D * 0.8, -0.14))]
        hull = [bm.verts.new(p) for p in vs + [Vector((x + 0.04, v.y, v.z)) for v in vs]]
        res = bmesh.ops.convex_hull(bm, input=hull)
        for f in [g for g in res['geom'] if isinstance(g, bmesh.types.BMFace)]:
            f.material_index = WOOD
    h = gs['rail_height']
    mm.add_box(bm, (-length / 2, -D, h - 0.05), (length / 2, -D + 0.07, h), WOOD)      # handrail
    mm.add_box(bm, (-length / 2, -D, 0), (length / 2, -D + 0.06, 0.06), WOOD)          # base rail
    prof = [(0.018, 0.06), (0.028, 0.12), (0.016, 0.3), (0.03, 0.5), (0.016, 0.72), (0.022, h - 0.05)]
    n = int(length / gs['baluster_pitch'])
    for i in range(n):
        x = -length / 2 + gs['baluster_pitch'] * (i + 0.5)
        mm.add_lathe(bm, prof, 6, WOOD, axis_origin=(x, -D + 0.035, 0), cap_top=False, cap_bottom=False)
    ob = finish('SM_Gallery_2m', bm, coll)
    mm.collider_box('COL_Gallery_2m_Deck', (-length / 2, -D, -0.14), (length / 2, 0, 0), coll)
    mm.collider_box('COL_Gallery_2m_Rail', (-length / 2, -D, 0), (length / 2, -D + 0.07, h), coll)
    return ob


def build_pilaster(coll):
    S = spec()['storey']
    bm = bmesh.new()
    mm.add_box(bm, (-0.22, -0.22, 0), (0.22, 0.22, 0.25), STONE)
    mm.add_box(bm, (-0.18, -0.18, 0.25), (0.18, 0.18, S - 0.25), PLASTER)
    mm.add_box(bm, (-0.24, -0.24, S - 0.25), (0.24, 0.24, S), STONE)
    ob = finish('SM_Pilaster', bm, coll)
    mm.collider_box('COL_Pilaster', (-0.24, -0.24, 0), (0.24, 0.24, S), coll)
    return ob


# -------------------------------------------------------- doors, windows --
def build_door_leaf(name, cls, coll, hand='left'):
    """A plank door leaf for an opening class. Origin at the hinge edge,
    base; the leaf closes along +X. SOCKET_Hinge gives the hinge axis."""
    o = opening(cls)
    w, h, th = o['width'] / (2 if cls == 'D2' else 1) - 0.01, o['height'] - 0.01, 0.06
    bm = bmesh.new()
    planks = 5 if w > 1 else 4
    for i in range(planks):
        x0, x1 = w * i / planks + 0.004, w * (i + 1) / planks - 0.004
        mm.add_box(bm, (x0, -th / 2, 0), (x1, th / 2, h), OAK)
    for z in (0.25, h - 0.3):                                                # iron strap hinges
        mm.add_box(bm, (0, -th / 2 - 0.008, z - 0.03), (w * 0.75, -th / 2, z + 0.03), IRON, skip=('+y',))
        mm.add_box(bm, (0, th / 2, z - 0.03), (w * 0.75, th / 2 + 0.008, z + 0.03), IRON, skip=('-y',))
    ring = Matrix.Translation((w - 0.12, -th / 2 - 0.02, 1.0)) @ Matrix.Rotation(math.radians(90), 4, 'X')
    before = set(bm.verts)
    mm.add_lathe(bm, [(0.05, -0.006), (0.058, 0.0), (0.05, 0.006)], 12, IRON, cap_top=False, cap_bottom=False)
    bmesh.ops.transform(bm, matrix=ring, verts=[v for v in bm.verts if v not in before])
    mm.add_box(bm, (w - 0.14, -th / 2 - 0.015, 1.04), (w - 0.10, -th / 2, 1.1), IRON)    # ring boss
    ob = finish(name, bm, coll, smooth_angle=30)
    mm.collider_box(f'COL_{name}', (0, -th / 2, 0), (w, th / 2, h), coll)
    mm.socket('SOCKET_Hinge', (0, 0, 0), coll, axis='z', opening=cls, swing_deg=100)
    return ob


def build_window(name, cls, coll):
    """Frame, mullion and transoms with leaded panes of pale paper-light (the
    library has no outside, only light). Sits in the wall's window opening;
    origin at the sill centre."""
    o = opening(cls)
    w, h = o['width'], o['height']
    bm = bmesh.new()
    f = 0.06
    mm.add_box(bm, (-w / 2, -0.05, 0), (w / 2, 0.05, f), OAK)
    mm.add_box(bm, (-w / 2, -0.05, h - f), (w / 2, 0.05, h), OAK)
    for x in (-w / 2, w / 2 - f):
        mm.add_box(bm, (x, -0.05, f), (x + f, 0.05, h - f), OAK)
    mm.add_box(bm, (-0.025, -0.04, f), (0.025, 0.04, h - f), OAK)                       # mullion
    n = max(2, int(round(h / 0.6)))
    for i in range(1, n):
        z = h * i / n
        mm.add_box(bm, (-w / 2 + f, -0.035, z - 0.02), (w / 2 - f, 0.035, z + 0.02), OAK)
    mm.add_box(bm, (-w / 2 + f, -0.006, f), (w / 2 - f, 0.006, h - f), GLASS, skip=('-z', '+z', '-x', '+x'))
    for i in range(1, 6):                                                                # lead cames, diagonal
        for sgn in (-1, 1):
            pts = [(-w / 2 + f, -0.008, f + (h - 2 * f) * i / 6), (w / 2 - f, -0.008, f + (h - 2 * f) * (i / 6 + sgn * 0.12))]
            a, b = Vector(pts[0]), Vector(pts[1])
            b.z = min(max(b.z, f), h - f)
            mm.add_cylinder_between(bm, a, b, 0.004, 4, IRON, caps=False)
    ob = finish(name, bm, coll, smooth_angle=20)
    mm.collider_box(f'COL_{name}', (-w / 2, -0.05, 0), (w / 2, 0.05, h), coll)
    mm.socket('SOCKET_WindowLight', (0, 0.1, h / 2), coll, light='paper-light', colour='#E9E4D6')
    return ob


# -------------------------------------------------------------- common --
def finish(name, bm, coll, smooth_angle=35):
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-5)
    ob = mm.new_object(name, bm, coll, materials())
    mm.box_uv(ob, grain={WOOD: 'long', OAK: 'long'})
    with bpy.context.temp_override(object=ob, active_object=ob, selected_objects=[ob], selected_editable_objects=[ob]):
        bpy.ops.object.shade_smooth_by_angle(angle=math.radians(smooth_angle))
    return ob


def modules():
    D1, D2, W1, W2, A1, H1 = (opening(c) for c in ('D1', 'D2', 'W1', 'W2', 'A1', 'H1'))
    S = spec()['storey']
    return [
        ('SM_Wall_Plaster_1m', lambda c: build_wall('SM_Wall_Plaster_1m', 1.0, S, coll=c)),
        ('SM_Wall_Plaster_2m', lambda c: build_wall('SM_Wall_Plaster_2m', 2.0, S, coll=c)),
        ('SM_Wall_Plaster_2m_Tall', lambda c: build_wall('SM_Wall_Plaster_2m_Tall', 2.0, 2 * S, coll=c)),
        ('SM_Wall_Panelled_2m', lambda c: build_wall('SM_Wall_Panelled_2m', 2.0, S, panelled=True, coll=c)),
        ('SM_Wall_Panelled_2m_Tall', lambda c: build_wall('SM_Wall_Panelled_2m_Tall', 2.0, 2 * S, panelled=True, coll=c)),
        ('SM_Wall_Door_D1_2m', lambda c: build_wall('SM_Wall_Door_D1_2m', 2.0, S, [(D1, 0)], coll=c)),
        ('SM_Wall_Door_D1_Panelled_2m', lambda c: build_wall('SM_Wall_Door_D1_Panelled_2m', 2.0, S, [(D1, 0)], True, c)),
        ('SM_Wall_Door_D2_4m', lambda c: build_wall('SM_Wall_Door_D2_4m', 4.0, S, [(D2, 0)], True, c)),
        ('SM_Wall_Window_W1_2m', lambda c: build_wall('SM_Wall_Window_W1_2m', 2.0, S, [(W1, 0)], coll=c)),
        ('SM_Wall_Window_W2_2m_Tall', lambda c: build_wall('SM_Wall_Window_W2_2m_Tall', 2.0, 2 * S, [(W2, 0)], coll=c)),
        ('SM_Wall_Arch_A1_2m', lambda c: build_wall('SM_Wall_Arch_A1_2m', 2.0, S, [(A1, 0)], coll=c)),
        ('SM_Wall_BookDrop_2m', lambda c: build_wall('SM_Wall_BookDrop_2m', 2.0, S, [(H1, 0)], True, c)),
        ('SM_Floor_Stone_2m', lambda c: build_floor('SM_Floor_Stone_2m', STONE, c)),
        ('SM_Floor_Marble_2m', lambda c: build_floor('SM_Floor_Marble_2m', MARBLE, c)),
        ('SM_Floor_Planks_2m', lambda c: build_floor('SM_Floor_Planks_2m', OAK, c)),
        ('SM_Ceiling_Plaster_2m', lambda c: build_ceiling('SM_Ceiling_Plaster_2m', c)),
        ('SM_Ceiling_Beamed_2m', lambda c: build_ceiling('SM_Ceiling_Beamed_2m', c, beams=True)),
        ('SM_Ceiling_Skylight_2m', lambda c: build_ceiling('SM_Ceiling_Skylight_2m', c, skylight=True)),
        ('SM_Stair_Straight', build_stair),
        ('SM_Gallery_2m', build_gallery),
        ('SM_Pilaster', build_pilaster),
        ('SM_Door_D1', lambda c: build_door_leaf('SM_Door_D1', 'D1', c)),
        ('SM_Door_D2_Leaf', lambda c: build_door_leaf('SM_Door_D2_Leaf', 'D2', c)),
        ('SM_Window_W1', lambda c: build_window('SM_Window_W1', 'W1', c)),
        ('SM_Window_W2', lambda c: build_window('SM_Window_W2', 'W2', c)),
    ]


def main(bake=False, export=False, only=None, save_blend=True):
    """Build every module (unbaked). Then call bake_export(name) per module."""
    mm.reset_scene()
    root = mm.collection('Architecture')
    out = {}
    for name, fn in modules():
        if only and name not in only:
            continue
        coll = mm.collection(name, root)
        ob = fn(coll)
        out[name] = {'tris': mm.tri_count(ob), 'dims': [round(d, 3) for d in ob.dimensions]}
    if save_blend:
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_architecture.blend'))
    return out


def bake_export(name, size=1024):
    ob = bpy.data.objects[name]
    coll = ob.users_collection[0]
    info = {}
    if not ob.data.materials[0].name.endswith('_Baked'):
        mm.bake_prop(ob, name, size)
    p = mm.export_glb(coll, name)
    info['meshes0'] = mm.glb_mesh_names(p)[0][0]
    return info


def save():
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_architecture.blend'))


def layout_for_review():
    """A corner of a room: floor, walls with each opening, a gallery, a stair."""
    place = {
        'SM_Floor_Marble_2m': [(x, y, 0, 0) for x in (-1, 1, 3) for y in (-1, -3)],
        'SM_Wall_Panelled_2m': [(-1, 0, 0, 0)],
        'SM_Wall_Door_D1_Panelled_2m': [(1, 0, 0, 0)],
        'SM_Wall_Window_W1_2m': [(3, 0, 0, 0)],
        'SM_Wall_Arch_A1_2m': [(-2, -2, 0, 90)],
        'SM_Wall_Door_D2_4m': [(4, -2, 0, -90)],
        'SM_Door_D1': [(0.4, -0.05, 0, -70)],
        'SM_Window_W1': [(3, 0, 0.9, 0)],
        'SM_Gallery_2m': [(-1, 0, 3.0, 0)],
        'SM_Pilaster': [(0, -0.15, 0, 0)],
    }
    shown = []
    for name, spots in place.items():
        ob = bpy.data.objects[name]
        for i, (x, y, z, rot) in enumerate(spots):
            o = ob if i == 0 else ob.copy()
            if o is not ob:
                mm.collection('_ReviewProps').objects.link(o)
            o.location = (x, y, z)
            o.rotation_euler = (0, 0, math.radians(rot))
            shown.append(o)
    for o in bpy.data.objects:
        if o.type == 'MESH' and o not in shown and not o.name.startswith('_'):
            o.hide_render = True
    return shown
