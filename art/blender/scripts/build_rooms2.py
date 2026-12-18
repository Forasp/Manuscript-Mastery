# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Rooms 4-8 (writing/rooms.md, Act I continued and the start of Act II):
props plus the architecture the Long Stair needs. Same conventions and
pipeline as build_rooms.py: Z up, front -Y, origin at the base, moving
parts separate with SOCKET_Hinge / SOCKET_Slider, slot sockets for
puzzles, baked fallback + tiled export.

Architecture (Long Stair, a tower): SM_Stair_Spiral (one 3 m storey per
turn, radius 1.6 m, newel at the origin), SM_Wall_Curved_R2 (one 45° arc
of the tower wall; 8 make the round, all placed at the tower centre),
SM_Landing_Quarter (a 90° landing slab at storey height).
Long Stair:      SM_Spectacles (Tull's), SM_Bookmark
Map Gallery:     SM_GlobeStand, SM_Globe, SM_DateWheel, SM_MapChest, SM_MapDrawer,
                 SM_ChartRail, SM_Chart_1..5 (one coastline in five sheets), SM_AtlasStand
Chandlery:       SM_DippingRack, SM_WaxVat (station), SM_CandleMould, SM_Candle,
                 SM_CandleBundle, SM_OilJar, SM_Lantern
Scriptorium:     SM_ScribeDesk, SM_ScribeDesk_Four (station), SM_Stool, SM_InkRack,
                 SM_Inkwell, SM_Quill, SM_ExemplarStand
Chronicle Stacks: SM_CageBay, SM_CageDoor, SM_ArmChair, SM_ChairDrawer, SM_HangingLamp,
                 SM_LetterBundle (Flett's letter 1), SM_DocumentBox
"""
import math
import os

import bmesh
import bpy
from mathutils import Matrix, Vector

import mm_common as mm
import container_colliders
import build_rooms as br

(WOOD, OAK, BRASS, IRON, LEATHER, CLOTH, PAPER, GLASS, FLAME, WAX, STONE, CANVAS,
 CERAMIC, GLOBE, CHART, DATEW, PLASTER, SUGAR, THREAD) = range(19)
PROPS_TEX = os.path.join(mm.ART, 'textures', 'props')


def image_material(key, path, rough=0.6, metal=0.0):
    if key in bpy.data.materials:
        return bpy.data.materials[key]
    m = bpy.data.materials.new(key)
    m.use_nodes = True
    nt = m.node_tree
    n = nt.nodes.new('ShaderNodeTexImage')
    n.image = bpy.data.images.load(path, check_existing=True)
    uv = nt.nodes.new('ShaderNodeUVMap'); uv.uv_map = 'UVMap'
    nt.links.new(uv.outputs['UV'], n.inputs['Vector'])
    b = nt.nodes['Principled BSDF']
    nt.links.new(n.outputs['Color'], b.inputs['Base Color'])
    b.inputs['Roughness'].default_value = rough
    b.inputs['Metallic'].default_value = metal
    m['mm_tile_m'] = 1.0
    m['mm_planar'] = True
    return m


def materials():
    return br.materials() + [
        mm.flat_material('ceramic', mm.srgb_to_linear('#B9A27E'), rough=0.45),
        image_material('MM_globe', os.path.join(PROPS_TEX, 'globe_map.jpg'), rough=0.35),
        image_material('MM_charts', os.path.join(PROPS_TEX, 'chart_1.jpg'), rough=0.85),   # per-chart image set below
        image_material('MM_date_wheel', os.path.join(PROPS_TEX, 'date_wheel.png'), rough=0.35, metal=0.9),
        mm.tiling_material('plaster'),
        mm.flat_material('sugar_paper', mm.srgb_to_linear('#7F9BB5'), rough=0.9),      # Flett's faded blue wrapper
        mm.flat_material('green_thread', mm.srgb_to_linear('#3F8A3A'), rough=0.7)]


def finish(name, bm, coll, smooth_angle=35, planar=()):
    """As build_rooms.finish, with this module's material list; faces whose
    material is in `planar` keep the UVs the builder gave them."""
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-5)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    ob = mm.new_object(name, bm, coll, materials())
    if planar:
        keep = {p.index: [tuple(ob.data.uv_layers[0].data[li].uv) for li in p.loop_indices]
                for p in ob.data.polygons if p.material_index in planar}
    mm.box_uv(ob, grain={WOOD: 'long', OAK: 'long'})
    if planar:
        for pi, uvs in keep.items():
            p = ob.data.polygons[pi]
            for li, uv in zip(p.loop_indices, uvs):
                ob.data.uv_layers[0].data[li].uv = uv
    with bpy.context.temp_override(object=ob, active_object=ob, selected_objects=[ob], selected_editable_objects=[ob]):
        bpy.ops.object.shade_smooth_by_angle(angle=math.radians(smooth_angle))
    return ob


def xf(bm, before, mtx):
    bmesh.ops.transform(bm, matrix=mtx, verts=[v for v in bm.verts if v not in before])


def hull(bm, pts, mat):
    res = bmesh.ops.convex_hull(bm, input=[bm.verts.new(p) for p in pts])
    for f in [g for g in res['geom'] if isinstance(g, bmesh.types.BMFace)]:
        f.material_index = mat


# ------------------------------------------------------------ architecture --
def stair_spiral(coll):
    """One storey (3 m) of spiral stair: 16 wedge treads round a newel,
    outer handrail on balusters. Origin at the newel base; climbs counter-
    clockwise from +X. Stack per storey with the next turn on top."""
    R, H, n = 1.6, 3.0, 16
    rise = H / n
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.14, 0), (0.11, 0.12), (0.1, H - 0.05), (0.13, H)], 12, OAK)
    rail = []
    for i in range(n):
        a0, a1 = 2 * math.pi * i / n, 2 * math.pi * (i + 1.08) / n
        z = (i + 1) * rise
        pts = [Vector((r * math.cos(a), r * math.sin(a), zz)) for r in (0.1, R) for a in (a0, a1) for zz in (z - 0.07, z)]
        hull(bm, pts, OAK)
        am = (a0 + a1) / 2
        base = Vector(((R - 0.06) * math.cos(am), (R - 0.06) * math.sin(am), z))
        mm.add_cylinder_between(bm, base, base + Vector((0, 0, 0.9)), 0.016, 6, WOOD)
        rail.append(base + Vector((0, 0, 0.9)))
    for a, b in zip(rail, rail[1:]):
        mm.add_cylinder_between(bm, a, b, 0.026, 6, WOOD)
    ob = finish('SM_Stair_Spiral', bm, coll, smooth_angle=30)
    # one collider per tread, cut to its own 22.5 deg and solid down to the tread below's top (physics' walk audit,
    # 2026-11-28: the old hulls took two treads each at the higher one's height, a 0.375 m step, and overhung the next
    # sector, so a body on tread N met the underside of N+2 before it could step onto N+1). A full turn (3 m) of
    # headroom is left above every tread.
    for i in range(n):
        a = [2 * math.pi * (i + f) / n for f in (0.0, 0.5, 1.0)]
        pts = [Vector((r * math.cos(t), r * math.sin(t), z)) for r in (0.0, R) for t in a for z in (i * rise, (i + 1) * rise)]
        mm.collider_hull(f'COL_Stair_Spiral_{i}', pts, coll)
    mm.socket('SOCKET_StairTop', (R * 0.7, 0, H), coll, rise=H, turns=1)
    return ob


def wall_curved(coll):
    """One 45° arc of a round tower wall, inner radius 2.0 m, 0.30 thick,
    3 m tall. Origin at the tower centre: place 8 at the same point,
    turned 0, 45, 90 ... degrees."""
    r0, r1, H, seg = 2.0, 2.3, 3.0, 6
    bm = bmesh.new()
    angs = [math.radians(45) * i / seg for i in range(seg + 1)]
    ring = lambda r, z: [bm.verts.new((r * math.cos(a), r * math.sin(a), z)) for a in angs]
    i0, i1, o0, o1 = ring(r0, 0), ring(r0, H), ring(r1, 0), ring(r1, H)
    for k in range(seg):
        bm.faces.new((i0[k], i1[k], i1[k + 1], i0[k + 1])).material_index = PLASTER     # inner face
        bm.faces.new((o0[k], o0[k + 1], o1[k + 1], o1[k])).material_index = STONE       # outer face
        bm.faces.new((i1[k], o1[k], o1[k + 1], i1[k + 1])).material_index = STONE       # top
    for e in (0, seg):
        bm.faces.new((i0[e], o0[e], o1[e], i1[e]) if e == 0 else (i0[e], i1[e], o1[e], o0[e])).material_index = STONE
    ob = finish('SM_Wall_Curved_R2', bm, coll, smooth_angle=50)
    mm.collider_hull('COL_Wall_Curved_R2', [Vector((r * math.cos(a), r * math.sin(a), z)) for r in (r0, r1)
                                            for a in (angs[0], angs[-1]) for z in (0, H)] +
                     [Vector((r1 * math.cos(angs[seg // 2]), r1 * math.sin(angs[seg // 2]), z)) for z in (0, H)], coll)
    mm.socket('SOCKET_TowerCentre', (0, 0, 0), coll, arc_deg=45, inner_radius=r0)
    return ob


def landing_quarter(coll):
    r0, r1, seg = 0.1, 2.0, 8
    bm = bmesh.new()
    angs = [math.radians(90) * i / seg for i in range(seg + 1)]
    pts = [Vector((r * math.cos(a), r * math.sin(a), z)) for a in angs for r in (r0, r1) for z in (-0.14, 0)]
    hull(bm, pts, OAK)
    ob = finish('SM_Landing_Quarter', bm, coll)
    mm.collider_hull('COL_Landing_Quarter', pts, coll)
    mm.socket('SOCKET_LandingShelf', (1.2 * math.cos(math.radians(45)), 1.2 * math.sin(math.radians(45)), 0), coll,
              holds='SM_Bookcase_Standard', note='landing bookcase (long-stair puzzle)')
    return ob


# -------------------------------------------------------------- long stair --
def spectacles(coll):
    bm = bmesh.new()
    for sx in (-1, 1):
        before = set(bm.verts)
        mm.add_lathe(bm, [(0.019, -0.002), (0.021, 0.0), (0.019, 0.002)], 14, IRON, cap_top=False, cap_bottom=False)
        mm.add_lathe(bm, [(0.0005, -0.0005), (0.019, 0.0), (0.0005, 0.0005)], 14, GLASS)
        xf(bm, before, Matrix.Translation((sx * 0.026, 0, 0.02)) @ Matrix.Rotation(math.radians(90), 4, 'X'))
        mm.add_cylinder_between(bm, (sx * 0.046, 0, 0.022), (sx * 0.05, 0.11, 0.02), 0.0015, 4, IRON)
    mm.add_cylinder_between(bm, (-0.007, 0, 0.03), (0.007, 0, 0.03), 0.0018, 4, IRON)
    ob = finish('SM_Spectacles', bm, coll, smooth_angle=60)
    mm.collider_box('COL_Spectacles', (-0.05, -0.003, 0), (0.05, 0.11, 0.042), coll)
    return ob


def bookmark(coll):
    bm = bmesh.new()
    mm.add_box(bm, (-0.012, -0.0004, 0), (0.012, 0.0004, 0.2), CLOTH)
    mm.add_lathe(bm, [(0.0005, -0.03), (0.006, -0.02), (0.003, -0.002), (0.0005, 0)], 6, CLOTH)
    ob = finish('SM_Bookmark', bm, coll)
    mm.collider_box('COL_Bookmark', (-0.012, -0.002, -0.03), (0.012, 0.002, 0.2), coll)
    return ob


# ------------------------------------------------------------- map gallery --
def globe_stand(coll):
    """Floor globe stand: tripod, horizon ring carrying three date wheels
    (SOCKET_DateWheel_1..3, the divergence year), brass meridian. The
    sphere is SM_Globe at SOCKET_Globe (axis tilted 23.5°)."""
    R = 0.32
    bm = bmesh.new()
    for i in range(3):
        a = 2 * math.pi * i / 3
        mm.add_cylinder_between(bm, (0.04 * math.cos(a), 0.04 * math.sin(a), 0.55),
                                (0.38 * math.cos(a), 0.38 * math.sin(a), 0.0), 0.025, 8, WOOD)
        mm.add_cylinder_between(bm, (0.4 * math.cos(a), 0.4 * math.sin(a), 0.0),
                                (0.0, 0.0, 0.22), 0.012, 6, WOOD)
    mm.add_lathe(bm, [(0.05, 0.5), (0.06, 0.55), (0.04, 0.62)], 10, WOOD)
    zc = 0.62 + R + 0.04
    ring = [(R + 0.05, zc - 0.02), (R + 0.12, zc - 0.02), (R + 0.12, zc + 0.02), (R + 0.05, zc + 0.02)]
    rings = [[bm.verts.new((r * math.cos(2 * math.pi * k / 32), r * math.sin(2 * math.pi * k / 32), z)) for k in range(32)] for r, z in ring]
    for a, b in zip(rings, rings[1:] + rings[:1]):
        for k in range(32):
            l = (k + 1) % 32
            bm.faces.new((a[k], a[l], b[l], b[k])).material_index = OAK
    for i in range(4):                                         # ring supports
        a = 2 * math.pi * i / 4 + math.pi / 4
        mm.add_cylinder_between(bm, (0.04 * math.cos(a), 0.04 * math.sin(a), 0.6),
                                ((R + 0.08) * math.cos(a), (R + 0.08) * math.sin(a), zc - 0.02), 0.012, 6, WOOD)
    t = math.radians(23.5)
    mer = []
    for k in range(25):                                        # brass half-meridian
        a = math.pi * k / 24 - math.pi / 2
        p = Vector(((R + 0.03) * math.cos(a), 0, (R + 0.03) * math.sin(a)))
        mer.append(Matrix.Rotation(t, 3, 'Y') @ p + Vector((0, 0, zc)))
    for a, b in zip(mer, mer[1:]):
        mm.add_cylinder_between(bm, a, b, 0.008, 6, BRASS)
    ob = finish('SM_GlobeStand', bm, coll)
    mm.collider_hull('COL_GlobeStand', [Vector((r * math.cos(a), r * math.sin(a), z)) for a in
                                        [k * math.pi / 4 for k in range(8)] for r, z in ((0.42, 0), (R + 0.12, zc + 0.02))], coll)
    mm.socket('SOCKET_Globe', (0, 0, zc), coll, holds='SM_Globe', axis_tilt_deg=23.5, spin='z')
    for i in range(3):
        a = -math.pi / 2 + (i - 1) * 0.16
        mm.socket(f'SOCKET_DateWheel_{i + 1}', ((R + 0.12) * math.cos(a), (R + 0.12) * math.sin(a), zc), coll,
                  holds='SM_DateWheel', faces=10, digit=i + 1, puzzle='map-gallery.globe-year', face0_deg=162.0, step_deg=36.0)
    return ob


def globe(coll):
    """UV sphere carrying the generated globe map (equirectangular)."""
    R, segs, rings = 0.32, 32, 16
    bm = bmesh.new()
    uvl = bm.loops.layers.uv.verify()
    verts = [[bm.verts.new((R * math.sin(math.pi * j / rings) * math.cos(2 * math.pi * i / segs),
                            R * math.sin(math.pi * j / rings) * math.sin(2 * math.pi * i / segs),
                            R * math.cos(math.pi * j / rings))) for i in range(segs)] for j in range(rings + 1)]
    for j in range(rings):
        for i in range(segs):
            k = (i + 1) % segs
            f = bm.faces.new((verts[j][i], verts[j + 1][i], verts[j + 1][k], verts[j][k]))
            f.material_index = GLOBE
            for l, (u, v) in zip(f.loops, ((i / segs, 1 - j / rings), (i / segs, 1 - (j + 1) / rings),
                                           ((i + 1) / segs, 1 - (j + 1) / rings), ((i + 1) / segs, 1 - j / rings))):
                l[uvl].uv = (u, v)
    bmesh.ops.remove_doubles(bm, verts=[v for row in (verts[0], verts[-1]) for v in row], dist=1e-6)
    ob = finish('SM_Globe', bm, coll, smooth_angle=80, planar=(GLOBE,))
    mm.collider_box('COL_Globe', (-R, -R, -R), (R, R, R), coll, shape='sphere')
    return ob


def date_wheel(coll):
    """10-faced brass drum on an axle along X; face i shows digit i (texture
    art/textures/props/date_wheel.png). Face i is centred at 36i + 18 deg about
    +X from +Y toward +Z, so turning the drum by face0_deg - 36k (face0_deg =
    162) brings face k to -Y, the side that faces the viewer."""
    n, r, w = 10, 0.03, 0.035
    bm = bmesh.new()
    uvl = bm.loops.layers.uv.verify()
    r0 = [bm.verts.new((-w / 2, r * math.cos(2 * math.pi * i / n), r * math.sin(2 * math.pi * i / n))) for i in range(n)]
    r1 = [bm.verts.new((w / 2, v.co.y, v.co.z)) for v in r0]
    for i in range(n):
        j = (i + 1) % n
        f = bm.faces.new((r0[i], r1[i], r1[j], r0[j]))
        f.material_index = DATEW
        top, bot = 1 - i / n, 1 - (i + 1) / n
        for l, uv in zip(f.loops, ((0, top), (1, top), (1, bot), (0, bot))):
            l[uvl].uv = uv
    for ring, rev in ((r0, True), (r1, False)):
        f = bm.faces.new(ring[::-1] if rev else ring)
        f.material_index = BRASS
    ob = finish('SM_DateWheel', bm, coll, smooth_angle=10, planar=(DATEW,))
    ob['faces'] = n
    ob['face0_deg'] = 162.0
    ob['step_deg'] = 36.0
    mm.collider_box('COL_DateWheel', (-w / 2, -r, -r), (w / 2, r, r), coll, shape='capsule')
    return ob


def map_chest(coll):
    """Plan chest: six wide shallow drawers (SM_MapDrawer at SOCKET_Drawer_n);
    drawer 4 is the one that won't close (map-gallery hinted puzzle)."""
    W, D, H = 1.3, 0.95, 0.9
    bm = bmesh.new()
    t = 0.025                                                  # open-fronted carcass: the drawers fill it
    for sx in (-1, 1):
        mm.add_box(bm, (sx * W / 2 - t * (sx > 0), -D / 2, 0.08), (sx * W / 2 + t * (sx < 0), D / 2, H), WOOD)
    mm.add_box(bm, (-W / 2, D / 2 - t, 0.08), (W / 2, D / 2, H), WOOD)
    for i in range(7):                                         # runners between drawers
        z = 0.08 + i * (H - 0.08 - t) / 6
        mm.add_box(bm, (-W / 2 + t, -D / 2, z), (W / 2 - t, D / 2 - t, z + t * (0.6 if 0 < i < 6 else 1)), WOOD)
    mm.add_box(bm, (-W / 2 - 0.02, -D / 2 - 0.02, H), (W / 2 + 0.02, D / 2 + 0.02, H + 0.04), OAK)
    mm.add_box(bm, (-W / 2 + 0.03, -D / 2 + 0.03, 0), (W / 2 - 0.03, D / 2 - 0.03, 0.08), WOOD)
    ob = finish('SM_MapChest', bm, coll)
    mm.collider_box('COL_MapChest', (-W / 2 - 0.02, -D / 2 - 0.02, 0), (W / 2 + 0.02, D / 2 + 0.02, H + 0.04), coll)
    for i in range(6):
        z = 0.08 + t * 0.6 + i * (H - 0.08 - t) / 6
        mm.socket(f'SOCKET_Drawer_{i + 1}', (0, -D / 2 + 0.02, z), coll, holds='SM_MapDrawer', axis='y', travel_m=-0.7,
                  **({'stuck': True, 'puzzle': 'map-gallery.drawer'} if i == 3 else {}))
    mm.socket('SOCKET_Top', (0, 0, H + 0.04), coll, surface=True)
    return ob


def map_drawer(coll):
    W, D, h = 1.24, 0.86, 0.11
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2, 0, 0), (W / 2, D, 0.008), OAK)
    for sx in (-1, 1):
        mm.add_box(bm, (sx * W / 2 - 0.01 * (sx > 0), 0, 0), (sx * W / 2 + 0.01 * (sx < 0), D, h * 0.6), OAK)
    mm.add_box(bm, (-W / 2, D - 0.01, 0), (W / 2, D, h * 0.6), OAK)
    mm.add_box(bm, (-W / 2 - 0.01, -0.02, -0.004), (W / 2 + 0.01, 0, h), OAK)
    for x in (-0.35, 0.35):
        br.knob(bm, (x, -0.02, h / 2), 0.01)
    mm.add_box(bm, (-0.05, -0.024, h * 0.6), (0.05, -0.02, h * 0.9), BRASS)
    ob = finish('SM_MapDrawer', bm, coll)
    for cn, lo, hi in container_colliders.map_drawer(W, D, h):                       # hollow: a chart lies in the tray
        mm.collider_box(cn, lo, hi, coll)
    return ob


def chart_rail(coll):
    """Wall rail (wall at +Y) with five clips: SOCKET_Chart_1..5 take the
    charts; in order they make one coastline (map-gallery silent puzzle)."""
    L = 3.0
    bm = bmesh.new()
    mm.add_cylinder_between(bm, (-L / 2, -0.06, 0), (L / 2, -0.06, 0), 0.012, 8, BRASS)
    for x in (-L / 2 + 0.05, 0, L / 2 - 0.05):
        mm.add_box(bm, (x - 0.02, -0.06, -0.02), (x + 0.02, 0, 0.02), BRASS)
    for i in range(5):
        x = -L / 2 + L * (i + 0.5) / 5
        mm.add_box(bm, (x - 0.03, -0.075, -0.05), (x + 0.03, -0.045, 0.0), BRASS)
    ob = finish('SM_ChartRail', bm, coll)
    mm.collider_box('COL_ChartRail', (-L / 2, -0.08, -0.05), (L / 2, 0, 0.02), coll)
    for i in range(5):
        mm.socket(f'SOCKET_Chart_{i + 1}', (-L / 2 + L * (i + 0.5) / 5, -0.06, -0.04), coll, holds=f'SM_Chart_{i + 1}',
                  order=i + 1, puzzle='map-gallery.one-coast')
    return ob


def chart(coll, i):
    """One sheet of the coastline (art/textures/props/chart_<i>.jpg),
    hangs from its top edge; 0.6 x 0.8 m."""
    W, H = 0.6, 0.8
    bm = bmesh.new()
    uvl = bm.loops.layers.uv.verify()
    for face in mm.add_box(bm, (-W / 2, -0.001, -H), (W / 2, 0.001, 0), CHART):
        for l in face.loops:
            x, y, z = l.vert.co
            l[uvl].uv = ((x + W / 2) / W, (z + H) / H)
    name = f'SM_Chart_{i}'
    ob = finish(name, bm, coll, planar=(CHART,))
    m = image_material(f'MM_chart_{i}', os.path.join(PROPS_TEX, f'chart_{i}.jpg'), rough=0.85)
    ob.data.materials[CHART] = m
    mm.collider_box(f'COL_{name}', (-W / 2, -0.002, -H), (W / 2, 0.002, 0), coll)
    return ob


def atlas_stand(coll):
    """Sloped atlas table for folio atlases (the heavy atlas rests here)."""
    W, D = 1.0, 0.7
    tilt = math.radians(14)
    bm = bmesh.new()
    for sx in (-1, 1):
        for sy in (-1, 1):
            h = 0.86 + sy * math.sin(tilt) * D / 2
            mm.add_lathe(bm, [(0.025, 0), (0.035, 0.05), (0.025, 0.12), (0.025, h - 0.06), (0.03, h - 0.04)], 8, WOOD,
                         axis_origin=(sx * (W / 2 - 0.06), sy * (D / 2 - 0.06), 0))
    mm.add_box(bm, (-W / 2 + 0.06, -0.02, 0.15), (W / 2 - 0.06, 0.02, 0.2), WOOD)
    before = set(bm.verts)
    mm.add_box(bm, (-W / 2, -D / 2, 0), (W / 2, D / 2, 0.035), OAK)
    mm.add_box(bm, (-W / 2 + 0.04, -D / 2 - 0.02, 0.035), (W / 2 - 0.04, -D / 2, 0.07), OAK)       # book ledge
    xf(bm, before, Matrix.Translation((0, 0, 0.86)) @ Matrix.Rotation(tilt, 4, 'X'))
    ob = finish('SM_AtlasStand', bm, coll)
    mm.collider_hull('COL_AtlasStand', [Vector((x, y, z)) for x in (-W / 2, W / 2) for y in (-D / 2, D / 2) for z in (0, 0.86 + math.sin(tilt) * y + 0.04)], coll)
    mm.socket('SOCKET_Atlas', (0, 0, 0.9), coll, holds='book', form='f')
    return ob


# --------------------------------------------------------------- chandlery --
def candle_shape(bm, at, h=0.25, r=0.012, wick=True):
    x, y, z = at
    mm.add_lathe(bm, [(0.0005, 0), (r, 0.002), (r * 0.92, h - 0.01), (r * 0.6, h), (0.0005, h + 0.002)], 8, WAX,
                 axis_origin=(x, y, z))
    if wick:
        mm.add_cylinder_between(bm, (x, y, z + h), (x, y, z + h + 0.012), 0.0012, 4, IRON)


def dipping_rack(coll):
    """Wooden dipping frame: a rotating cross of rods (SOCKET_Hinge, axis z)
    hung with rows of half-dipped candles."""
    bm = bmesh.new()
    mm.add_box(bm, (-0.3, -0.3, 0), (0.3, 0.3, 0.06), WOOD)
    mm.add_lathe(bm, [(0.04, 0.06), (0.03, 0.1), (0.025, 1.6), (0.035, 1.64)], 10, WOOD)
    for i in range(4):
        a = math.pi * i / 2
        d = Vector((math.cos(a), math.sin(a), 0))
        mm.add_cylinder_between(bm, Vector((0, 0, 1.55)), d * 0.6 + Vector((0, 0, 1.55)), 0.016, 6, WOOD)
        for k in range(4):
            p = d * (0.18 + 0.12 * k) + Vector((0, 0, 1.55))
            mm.add_cylinder_between(bm, p, p - Vector((0, 0, 0.12)), 0.002, 4, CLOTH, caps=False)
            candle_shape(bm, (p.x, p.y, p.z - 0.42), 0.3, 0.011 if k % 2 else 0.009, wick=False)
    ob = finish('SM_DippingRack', bm, coll)
    mm.collider_box('COL_DippingRack_Post', (-0.3, -0.3, 0), (0.3, 0.3, 1.64), coll)
    mm.socket('SOCKET_Hinge', (0, 0, 1.55), coll, axis='z', free_spin=True, puzzle='chandlery.dipping-rack')
    return ob


def wax_vat(coll):
    """The chandlery station: an iron wax pot on a stone brazier with glowing coals."""
    bm = bmesh.new()
    mm.add_box(bm, (-0.35, -0.35, 0), (0.35, 0.35, 0.45), STONE)
    mm.add_box(bm, (-0.22, -0.36, 0.08), (0.22, -0.35, 0.3), IRON)                               # fire door
    for k in range(9):
        x, y = -0.12 + 0.12 * (k % 3), -0.2 + 0.05 * (k // 3)
        mm.add_lathe(bm, [(0.0005, 0), (0.03, 0.01), (0.02, 0.03), (0.0005, 0.035)], 6, FLAME,
                     axis_origin=(x, y - 0.155, 0.1))
    mm.add_lathe(bm, [(0.0005, 0.45), (0.28, 0.45), (0.3, 0.47), (0.3, 0.78), (0.32, 0.8), (0.29, 0.8), (0.28, 0.73)],
                 16, IRON, cap_top=False)
    mm.add_lathe(bm, [(0.0005, 0.74), (0.285, 0.74)], 16, WAX, cap_bottom=False)                   # molten wax
    for sx in (-1, 1):
        mm.add_box(bm, (sx * 0.31 - 0.03 * (sx > 0), -0.03, 0.7), (sx * 0.31 + 0.03 * (sx < 0), 0.03, 0.76), IRON)
    ob = finish('SM_WaxVat', bm, coll)
    mm.collider_box('COL_WaxVat_Base', (-0.35, -0.35, 0), (0.35, 0.35, 0.45), coll)
    mm.collider_hull('COL_WaxVat_Pot', [Vector((0.32 * math.cos(a), 0.32 * math.sin(a), z)) for a in
                                        [k * math.pi / 4 for k in range(8)] for z in (0.45, 0.8)], coll)
    mm.socket('SOCKET_Station', (0, 0, 0.8), coll, station='chandlery', inputs=3)
    mm.socket('SOCKET_Fire', (0, -0.2, 0.15), coll, light='brazier', radius_m=3, colour='#FF8A3C')
    return ob


def candle_mould(coll):
    """Tin candle mould: a rack of twelve tubes ("O.'s spares, don't")."""
    bm = bmesh.new()
    mm.add_box(bm, (-0.16, -0.06, 0.26), (0.16, 0.06, 0.28), IRON)
    mm.add_box(bm, (-0.16, -0.06, 0.0), (0.16, 0.06, 0.02), IRON)
    for i in range(12):
        x, y = -0.125 + 0.05 * (i % 6), -0.025 + 0.05 * (i // 6)
        mm.add_lathe(bm, [(0.008, 0.02), (0.011, 0.26), (0.016, 0.28)], 8, IRON, axis_origin=(x, y, 0), cap_top=False)
    mm.add_box(bm, (-0.05, -0.064, 0.13), (0.05, -0.06, 0.18), PAPER)                              # the green-ink label
    ob = finish('SM_CandleMould', bm, coll)
    mm.collider_box('COL_CandleMould', (-0.16, -0.06, 0), (0.16, 0.06, 0.28), coll)
    mm.socket('SOCKET_Label', (0, -0.064, 0.155), coll, text="O.'s spares — don't", ink='#2E6B3A', puzzle='chandlery.mould')
    return ob


def candle(coll):
    bm = bmesh.new()
    candle_shape(bm, (0, 0, 0), 0.22, 0.012)
    ob = finish('SM_Candle', bm, coll, smooth_angle=60)
    mm.collider_box('COL_Candle', (-0.012, -0.012, 0), (0.012, 0.012, 0.23), coll, shape='capsule')
    mm.socket('SOCKET_Flame', (0, 0, 0.232), coll, holds='SM_Flame_Small', light='candle', radius_m=3, colour='#FFB347')
    return ob


def candle_bundle(coll):
    bm = bmesh.new()
    for i in range(6):
        a = 2 * math.pi * i / 6
        before = set(bm.verts)
        candle_shape(bm, (0, 0, 0), 0.22, 0.012)
        xf(bm, before, Matrix.Translation((0.026 * math.cos(a), 0.026 * math.sin(a), 0.012)) @ Matrix.Rotation(math.radians(90), 4, 'Y'))
    for x in (-0.06, 0.06):
        mm.add_lathe(bm, [(0.041, -0.004), (0.042, 0.0), (0.041, 0.004)], 10, CLOTH, cap_top=False, cap_bottom=False)
        bmesh.ops.transform(bm, matrix=Matrix.Translation((x + 0.11, 0, 0.012)) @ Matrix.Rotation(math.radians(90), 4, 'Y'),
                            verts=bm.verts[-20:])
    ob = finish('SM_CandleBundle', bm, coll, smooth_angle=60)
    mm.collider_box('COL_CandleBundle', (-0.012, -0.04, -0.03), (0.24, 0.04, 0.05), coll)
    return ob


def oil_jar(coll):
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.0005, 0), (0.06, 0), (0.08, 0.05), (0.085, 0.14), (0.06, 0.22), (0.03, 0.25), (0.032, 0.28),
                      (0.024, 0.285)], 14, CERAMIC)
    mm.add_lathe(bm, [(0.0005, 0.282), (0.025, 0.282), (0.026, 0.3), (0.0005, 0.305)], 8, WOOD)       # cork
    ob = finish('SM_OilJar', bm, coll, smooth_angle=60)
    mm.collider_hull('COL_OilJar', [Vector((r * math.cos(a), r * math.sin(a), z)) for a in [k * math.pi / 4 for k in range(8)]
                                    for r, z in ((0.06, 0), (0.085, 0.14), (0.03, 0.3))], coll)
    return ob


def lantern(coll):
    """Carryable iron lantern with glass panes; flame at SOCKET_Flame."""
    bm = bmesh.new()
    mm.add_box(bm, (-0.08, -0.08, 0), (0.08, 0.08, 0.02), IRON)
    mm.add_box(bm, (-0.085, -0.085, 0.24), (0.085, 0.085, 0.26), IRON)
    for sx in (-1, 1):
        for sy in (-1, 1):
            mm.add_box(bm, (sx * 0.08 - 0.008, sy * 0.08 - 0.008, 0.02), (sx * 0.08 + 0.008, sy * 0.08 + 0.008, 0.24), IRON)
    for face in ((-0.075, -0.081, 0.075, -0.077), (-0.075, 0.077, 0.075, 0.081)):
        mm.add_box(bm, (face[0], face[1], 0.03), (face[2], face[3], 0.23), GLASS, skip=('-z', '+z'))
    for face in ((-0.081, -0.075, -0.077, 0.075), (0.077, -0.075, 0.081, 0.075)):
        mm.add_box(bm, (face[0], face[1], 0.03), (face[2], face[3], 0.23), GLASS, skip=('-z', '+z'))
    mm.add_lathe(bm, [(0.06, 0.26), (0.03, 0.32), (0.006, 0.34)], 8, IRON)
    mm.add_lathe(bm, [(0.034, -0.003), (0.036, 0.0), (0.034, 0.003)], 10, IRON, cap_top=False, cap_bottom=False)
    bmesh.ops.transform(bm, matrix=Matrix.Translation((0, 0, 0.37)) @ Matrix.Rotation(math.radians(90), 4, 'X'), verts=bm.verts[-30:])
    candle_shape(bm, (0, 0, 0.02), 0.1, 0.014)
    ob = finish('SM_Lantern', bm, coll, smooth_angle=30)
    mm.collider_box('COL_Lantern', (-0.085, -0.085, 0), (0.085, 0.085, 0.34), coll)
    mm.socket('SOCKET_Flame', (0, 0, 0.13), coll, holds='SM_Flame_Small', light='lantern', radius_m=4, colour='#FFB347', no_shadows_on=['glass'])
    mm.socket('SOCKET_Handle', (0, 0, 0.4), coll, grip=True)
    return ob


# ------------------------------------------------------------- scriptorium --
def scribe_desk_top(bm, x0, w, d=0.55, h=0.78, tilt_deg=30):
    """One sloped writing station starting at x0, width w; ink-horn hole
    and a pen rest on the flat back ledge."""
    tilt = math.radians(tilt_deg)
    before = set(bm.verts)
    mm.add_box(bm, (x0, -d / 2, 0), (x0 + w, d / 2, 0.03), OAK)
    mm.add_box(bm, (x0 + 0.02, -d / 2 - 0.02, 0.03), (x0 + w - 0.02, -d / 2, 0.05), OAK)
    xf(bm, before, Matrix.Translation((0, 0, h)) @ Matrix.Rotation(tilt, 4, 'X'))
    yb = d / 2 * math.cos(tilt)
    zb = h + d / 2 * math.sin(tilt)
    mm.add_box(bm, (x0, yb - 0.02, zb - 0.02), (x0 + w, yb + 0.14, zb + 0.01), OAK)              # back ledge
    mm.add_lathe(bm, [(0.022, 0), (0.026, 0.05), (0.018, 0.07)], 8, CERAMIC, axis_origin=(x0 + w - 0.08, yb + 0.07, zb + 0.01))
    mm.add_box(bm, (x0 + 0.05, yb + 0.02, zb + 0.01), (x0 + 0.25, yb + 0.05, zb + 0.025), WOOD)    # pen rest
    return zb


def scribe_desk(coll, name='SM_ScribeDesk', seats=1):
    w = 0.9
    W = w * seats
    bm = bmesh.new()
    for i in range(seats):
        zb = scribe_desk_top(bm, -W / 2 + w * i, w)
    for x in [-W / 2 + 0.05 + (W - 0.1) * k / max(seats, 1) for k in range(seats + 1)]:
        mm.add_box(bm, (x - 0.04, -0.22, 0), (x + 0.04, 0.3, 0.06), WOOD)
        mm.add_box(bm, (x - 0.03, -0.05, 0.06), (x + 0.03, 0.05, 0.76), WOOD)
    mm.add_box(bm, (-W / 2 + 0.05, -0.04, 0.2), (W / 2 - 0.05, 0.04, 0.26), WOOD)
    top = [v.co.copy() for v in bm.verts if v.co.z > 0.6]       # the sloped tops, the ledge, the uprights' heads
    ob = finish(name, bm, coll)
    # the top, the trestles and the stretcher: the floor between the trestles stays open (physics' curse stress run,
    # 2026-11-28: one hull to the floor buried books drawn under the desk)
    mm.collider_hull(f'COL_{name}', top, coll)
    for k, x in enumerate([-W / 2 + 0.05 + (W - 0.1) * k / max(seats, 1) for k in range(seats + 1)], 1):
        mm.collider_box(f'COL_{name}_Foot_{k}', (x - 0.04, -0.22, 0), (x + 0.04, 0.3, 0.06), coll)
        mm.collider_box(f'COL_{name}_Leg_{k}', (x - 0.03, -0.05, 0.06), (x + 0.03, 0.05, 0.76), coll)
    mm.collider_box(f'COL_{name}_Stretcher', (-W / 2 + 0.05, -0.04, 0.2), (W / 2 - 0.05, 0.04, 0.26), coll)
    for i in range(seats):
        mm.socket(f'SOCKET_Seat_{i + 1}', (-W / 2 + w * (i + 0.5), -0.6, 0), coll, holds='SM_Stool',
                  **({'pushed_back': i > 0, 'puzzle': 'scriptorium.desk-for-four'} if seats == 4 else {}))
        mm.socket(f'SOCKET_Exemplar_{i + 1}', (-W / 2 + w * (i + 0.5), 0.0, 0.8), coll, holds='book')
    if seats == 4:
        mm.socket('SOCKET_Station', (0, 0, 0.8), coll, station='scriptorium', inputs=3)
    return ob


def stool(coll):
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.0005, 0.6), (0.17, 0.6), (0.18, 0.62), (0.17, 0.65), (0.0005, 0.65)], 14, OAK)
    for i in range(3):
        a = 2 * math.pi * i / 3
        mm.add_cylinder_between(bm, (0.12 * math.cos(a), 0.12 * math.sin(a), 0.6), (0.2 * math.cos(a), 0.2 * math.sin(a), 0), 0.018, 6, WOOD)
    ob = finish('SM_Stool', bm, coll)
    mm.collider_hull('COL_Stool', [Vector((r * math.cos(a), r * math.sin(a), z)) for a in [k * math.pi / 3 for k in range(6)]
                                   for r, z in ((0.2, 0), (0.18, 0.65))], coll)
    return ob


def ink_rack(coll):
    """A rack for four inks, one per stratum's well (SOCKET_Ink_0..III);
    with all four on it the never-drying well (scriptorium silent puzzle)."""
    bm = bmesh.new()
    mm.add_box(bm, (-0.25, -0.07, 0), (0.25, 0.07, 0.02), OAK)
    mm.add_box(bm, (-0.25, 0.05, 0.02), (0.25, 0.07, 0.2), OAK)
    mm.add_box(bm, (-0.25, -0.07, 0.06), (0.25, 0.05, 0.075), OAK)
    for i in range(4):
        x = -0.18 + 0.12 * i
        mm.add_lathe(bm, [(0.034, 0.06), (0.034, 0.075)], 10, OAK, axis_origin=(x, -0.01, 0), cap_top=False, cap_bottom=False)
    ob = finish('SM_InkRack', bm, coll)
    mm.collider_box('COL_InkRack', (-0.25, -0.07, 0), (0.25, 0.07, 0.2), coll)
    for i, s in enumerate(('0', 'I', 'II', 'III')):
        mm.socket(f'SOCKET_Ink_{s}', (-0.18 + 0.12 * i, -0.01, 0.02), coll, holds='SM_Inkwell', stratum=s,
                  puzzle='scriptorium.never-dry')
    return ob


def inkwell(coll):
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.0005, 0), (0.03, 0), (0.032, 0.035), (0.02, 0.05), (0.012, 0.055), (0.014, 0.06)], 10, GLASS)
    mm.add_lathe(bm, [(0.0005, 0.03), (0.027, 0.03)], 10, IRON, cap_bottom=False)                      # the ink
    ob = finish('SM_Inkwell', bm, coll, smooth_angle=60)
    mm.collider_box('COL_Inkwell', (-0.032, -0.032, 0), (0.032, 0.032, 0.06), coll)
    return ob


def quill(coll):
    bm = bmesh.new()
    mm.add_cylinder_between(bm, (0, 0, 0), (0, 0.3, 0.004), 0.0025, 5, PAPER)
    vs = [bm.verts.new(p) for p in ((0, 0.08, 0.004), (0.022, 0.16, 0.004), (0.018, 0.27, 0.004), (0, 0.3, 0.004),
                                    (-0.008, 0.22, 0.004), (-0.006, 0.12, 0.004))]
    f = bm.faces.new(vs); f.material_index = PAPER
    ob = finish('SM_Quill', bm, coll, smooth_angle=10)
    mm.collider_box('COL_Quill', (-0.01, 0, -0.002), (0.022, 0.3, 0.008), coll)
    return ob


def exemplar_stand(coll):
    bm = bmesh.new()
    mm.add_box(bm, (-0.18, -0.12, 0), (0.18, 0.12, 0.02), OAK)
    before = set(bm.verts)
    mm.add_box(bm, (-0.18, -0.005, 0), (0.18, 0.005, 0.26), OAK)
    mm.add_box(bm, (-0.16, -0.04, 0), (0.16, -0.005, 0.025), OAK)
    xf(bm, before, Matrix.Translation((0, 0.02, 0.02)) @ Matrix.Rotation(math.radians(-25), 4, 'X'))
    mm.add_box(bm, (-0.02, 0.0, 0.02), (0.02, 0.12, 0.2), OAK)
    ob = finish('SM_ExemplarStand', bm, coll)
    mm.collider_box('COL_ExemplarStand', (-0.18, -0.12, 0), (0.18, 0.15, 0.26), coll)
    mm.socket('SOCKET_Book', (0, -0.02, 0.05), coll, holds='book')
    return ob


# ------------------------------------------------------- chronicle stacks --
def cage_bay(coll):
    """Iron grille front for a standard bay (the diaries cage), with a
    call-number lock of four wheels (SOCKET_LockWheel_1..4, faces 10: the
    reading-room-style lock). The grille door is SM_CageDoor."""
    sp = mm.spec()['bookcase']
    W, H, D = sp['bay_width'], sp['total_height'], sp['variants']['standard']['depth']
    bm = bmesh.new()
    y = -D - 0.04
    for x in (-W / 2, W / 2):
        mm.add_box(bm, (x - 0.025, y - 0.02, 0), (x + 0.025, y + 0.02, H), IRON)
    for z in (0.02, H - 0.04):
        mm.add_box(bm, (-W / 2, y - 0.02, z), (W / 2, y + 0.02, z + 0.04), IRON)
    # the lock (art's puzzle pass, 2026-11-28): the four wheels were stacked 45 mm apart, closer than the drums' 60 mm,
    # and there was no plate. Now a brass lock box with the four drums in a row, read left to right like the call
    # number, in windows between brass cheeks, and the engraved plate above them (writing: "four lock wheels and a
    # brass plate: OPENS TO ITS OWN CALL NUMBER")
    lx0, lx1 = W / 2 - 0.29, W / 2 - 0.02
    lc = (lx0 + lx1) / 2
    mm.add_box(bm, (lx0, y - 0.06, 0.98), (lx1, y - 0.02, 1.23), BRASS)                            # lock box
    wx = [lc + 0.055 * (i - 1.5) for i in range(4)]
    for x in [wx[0] - 0.0275] + [v + 0.0275 for v in wx]:                                          # the drums' cheeks
        mm.add_box(bm, (x - 0.003, y - 0.1, 1.016), (x + 0.003, y - 0.06, 1.084), BRASS)
    mm.add_box(bm, (wx[0] - 0.031, y - 0.1, 1.086), (wx[3] + 0.031, y - 0.06, 1.092), BRASS)       # the hood over them
    px0, px1, pz0, pz1 = lc - 0.12, lc + 0.12, 1.11, 1.19
    mm.add_box(bm, (px0, y - 0.064, pz0), (px1, y - 0.06, pz1), PLASTER)                           # the plate (its slot)
    ob = finish('SM_CageBay', bm, coll)
    me = ob.data
    me.materials.append(image_material('MM_cage_plate', os.path.join(PROPS_TEX, 'cage_plate.png'), rough=0.35, metal=0.9))
    for p in me.polygons:
        if p.material_index != PLASTER:
            continue
        p.material_index = len(me.materials) - 1
        for li in p.loop_indices:
            v = me.vertices[me.loops[li].vertex_index].co
            me.uv_layers[0].data[li].uv = ((v.x - px0) / (px1 - px0), (v.z - pz0) / (pz1 - pz0)) if p.normal.y < -0.5 else (0.02, 0.5)
    mm.collider_box('COL_CageBay_Frame', (-W / 2 - 0.025, y - 0.06, 0), (W / 2 + 0.025, y + 0.02, H), coll)
    for i in range(4):
        mm.socket(f'SOCKET_LockWheel_{i + 1}', (wx[i], y - 0.065, 1.05), coll, holds='SM_DateWheel', axis='x',
                  faces=10, puzzle='chronicle-stacks.cage', face0_deg=162.0, step_deg=36.0,
                  note='left to right, the call number 9.47 as 0 9 4 7; each drum turns about +X, 36 deg a digit')
    mm.socket('SOCKET_DoorHinge', (-W / 2 + 0.03, y, 0.06), coll, holds='SM_CageDoor', axis='z', swing_deg=100, locked=True)
    mm.socket('SOCKET_CageLamp', (0, -D / 2, H + 0.4), coll, holds='SM_HangingLamp', lights_on='set:flett-letters')
    return ob


def cage_door(coll):
    W, H = 0.9, 2.12
    bm = bmesh.new()
    for z in (0, H - 0.03):
        mm.add_box(bm, (0, -0.01, z), (W, 0.01, z + 0.03), IRON)
    for x in (0, W - 0.02):
        mm.add_box(bm, (x, -0.01, 0), (x + 0.02, 0.01, H), IRON)
    for i in range(1, 12):
        x = W * i / 12
        mm.add_box(bm, (x - 0.006, -0.006, 0.03), (x + 0.006, 0.006, H - 0.03), IRON)
    for z in (H / 3, 2 * H / 3):
        mm.add_box(bm, (0, -0.008, z - 0.01), (W, 0.008, z + 0.01), IRON)
    ob = finish('SM_CageDoor', bm, coll)
    mm.collider_box('COL_CageDoor', (0, -0.01, 0), (W, 0.01, H), coll)
    mm.socket('SOCKET_Hinge', (0, 0, 0), coll, axis='z', swing_deg=100)
    return ob


def arm_chair(coll):
    """The Eleventh Keeper's chair: a worn leather wingback."""
    bm = bmesh.new()
    W, D = 0.78, 0.8
    mm.add_box(bm, (-W / 2, -D / 2, 0.12), (W / 2, D / 2, 0.42), LEATHER)                          # base
    cush = mm.add_box(bm, (-W / 2 + 0.12, -D / 2 + 0.02, 0.42), (W / 2 - 0.12, D / 2 - 0.15, 0.52), LEATHER, skip=('-z',))
    bmesh.ops.bevel(bm, geom=list({e for f in cush for e in f.edges}), offset=0.03, segments=2, profile=0.6, affect='EDGES')
    mm.add_box(bm, (-W / 2 + 0.06, D / 2 - 0.16, 0.42), (W / 2 - 0.06, D / 2, 1.15), LEATHER)          # back
    for sx in (-1, 1):
        mm.add_box(bm, (sx * W / 2 - 0.12 * (sx > 0), -D / 2, 0.42), (sx * W / 2 + 0.12 * (sx < 0), D / 2 - 0.16, 0.66), LEATHER)   # arms
        hull(bm, [Vector((sx * W / 2 + dx, y, z)) for dx in (0, -0.1 * sx) for y, z in ((0.05, 0.66), (D / 2, 0.66), (D / 2, 1.12), (0.12, 1.02))], LEATHER)  # wings
        for sy in (-1, 1):
            mm.add_lathe(bm, [(0.03, 0), (0.035, 0.06), (0.025, 0.12)], 8, WOOD, axis_origin=(sx * (W / 2 - 0.06), sy * (D / 2 - 0.06), 0))
    ob = finish('SM_ArmChair', bm, coll, smooth_angle=40)
    mm.collider_box('COL_ArmChair_Seat', (-W / 2 + 0.12, -D / 2, 0), (W / 2 - 0.12, D / 2, 0.52), coll)     # the cushion's top
    for sx, side in ((-1, 'L'), (1, 'R')):
        mm.collider_box(f'COL_ArmChair_Arm_{side}', (min(sx * W / 2, sx * (W / 2 - 0.12)), -D / 2, 0), (max(sx * W / 2, sx * (W / 2 - 0.12)), D / 2, 0.66), coll)
    mm.collider_box('COL_ArmChair_Back', (-W / 2, D / 2 - 0.16, 0.42), (W / 2, D / 2, 1.15), coll)
    mm.socket('SOCKET_Seat', (0, -0.05, 0.52), coll, sit=True, owner='the Eleventh Keeper')
    return ob


def chair_drawer(coll):
    """The shallow drawer in the front of the reading chair, under its cushion. A piece of its own: SM_ArmChair has none.
    Its origin is the foot of its front, on the plane the front lies against: the chair's, at (0, -0.40, 0.19). It slides out along
    -Y, 0.2 at most: its tray is 0.34 deep, and the chair's base behind it is solid."""
    W, h, D, t = 0.54, 0.14, 0.34, 0.018
    bm = bmesh.new()
    front = mm.add_box(bm, (-W / 2, -t, 0), (W / 2, 0, h), WOOD)
    bmesh.ops.bevel(bm, geom=list({e for f in front for e in f.edges if all(v.co.y < -t / 2 for v in e.verts)}), offset=0.005,
                    segments=2, profile=0.6, affect='EDGES')
    mm.add_box(bm, (-W / 2 + 0.022, -t - 0.003, 0.02), (W / 2 - 0.022, -t + 0.002, h - 0.02), LEATHER, skip=('+y',))      # its leather field
    x1, z0, z1 = W / 2 - 0.025, 0.012, 0.1                                                    # the tray: floor, sides and back
    mm.add_box(bm, (-x1, 0, z0), (x1, D, z0 + 0.008), LEATHER)
    for sx in (-1, 1):
        mm.add_box(bm, (min(sx * x1, sx * (x1 - 0.012)), 0, z0), (max(sx * x1, sx * (x1 - 0.012)), D, z1), WOOD)
    mm.add_box(bm, (-x1 + 0.012, D - 0.012, z0), (x1 - 0.012, D, z1), WOOD)
    y = -t - 0.003                                                                            # the pull: a plate, two posts, a bar
    plate = mm.add_box(bm, (-0.055, y - 0.003, h / 2 - 0.018), (0.055, y + 0.001, h / 2 + 0.018), BRASS, skip=('+y',))
    bmesh.ops.bevel(bm, geom=list({e for f in plate for e in f.edges if abs(e.verts[0].co.y - e.verts[1].co.y) > 0.002}), offset=0.006,
                    segments=2, profile=0.5, affect='EDGES')
    for sx in (-1, 1):
        mm.add_cylinder_between(bm, (sx * 0.034, y, h / 2), (sx * 0.034, y - 0.02, h / 2), 0.0045, 8, BRASS)
    mm.add_cylinder_between(bm, (-0.04, y - 0.02, h / 2), (0.04, y - 0.02, h / 2), 0.0055, 10, BRASS)
    ob = finish('SM_ChairDrawer', bm, coll)
    mm.box_uv(ob, grain={WOOD: 'cross'})                         # (this wood's grain runs up its picture: along the boards so)
    for cn, lo, hi in container_colliders.chair_drawer(W, h, D, t, x1, z0, z1):               # hollow: something can lie in it
        mm.collider_box(cn, lo, hi, coll)
    return ob


def hanging_lamp(coll):
    """Lamp on a chain from the ceiling; origin at the ceiling hook (top)."""
    bm = bmesh.new()
    L = 0.6
    for i in range(8):                                                                            # chain links
        z0 = -i * L / 8
        before = set(bm.verts)
        mm.add_lathe(bm, [(0.012, -0.003), (0.015, 0), (0.012, 0.003)], 8, IRON, cap_top=False, cap_bottom=False)
        xf(bm, before, Matrix.Translation((0, 0, z0 - 0.03)) @ Matrix.Rotation(math.radians(90 if i % 2 else 0), 4, 'Z')
           @ Matrix.Rotation(math.radians(90), 4, 'X'))
    z = -L
    mm.add_lathe(bm, [(0.005, z), (0.09, z - 0.04), (0.1, z - 0.06), (0.04, z - 0.07)], 12, BRASS)
    mm.add_lathe(bm, [(0.05, z - 0.07), (0.07, z - 0.12), (0.05, z - 0.2), (0.045, z - 0.22)], 12, GLASS, cap_top=False)
    mm.add_lathe(bm, [(0.045, z - 0.22), (0.06, z - 0.24), (0.0005, z - 0.27)], 12, BRASS)
    ob = finish('SM_HangingLamp', bm, coll, smooth_angle=60)
    ob.data.materials[IRON] = mm.tiling_material('iron_worn')     # its chain in the worn iron of its ceiling chain (same slot: same parts)
    mm.collider_box('COL_HangingLamp', (-0.1, -0.1, z - 0.27), (0.1, 0.1, z), coll)
    mm.socket('SOCKET_Flame', (0, 0, z - 0.16), coll, holds='SM_Flame_Small', light='lamp', radius_m=5, colour='#FFB347', no_shadows_on=['glass'])
    return ob


def letter_bundle(coll):
    """Flett's first letter, left on the reading chair (rooms.md: a letter in
    a blue wrapper, tied with green thread): one flat wrapper of faded blue
    sugar paper, the cream sheets showing at one edge, green thread tied
    round twice each way with a small bow on top."""
    W, D, T = 0.16, 0.11, 0.006
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2 + 0.004, -D / 2 + 0.006, 0.0005), (W / 2 - 0.002, D / 2 - 0.004, T - 0.0005), PAPER)
    mm.add_box(bm, (-W / 2, -D / 2, 0), (W / 2 - 0.006, D / 2, T), SUGAR)          # wrapper, sheets peep at +x
    r = 0.0012
    for y in (-0.008, 0.008):                                                       # twice round, along x
        mm.add_box(bm, (-W / 2 - r, y - r, -r), (W / 2 - 0.006 + r, y + r, T + r), THREAD)
    for x in (-0.006, 0.006):                                                       # and across
        mm.add_box(bm, (x - r, -D / 2 - r, -r), (x + r, D / 2 + r, T + r), THREAD)
    for sgn in (-1, 1):                                                             # the bow: two loops, two tails
        before = set(bm.verts)
        mm.add_box(bm, (0, -0.0015, T), (0.018, 0.0015, T + 0.006), THREAD)
        xf(bm, before, Matrix.Rotation(math.radians(90 - sgn * 70), 4, 'Z'))
        before = set(bm.verts)
        mm.add_box(bm, (0, -r, T), (0.026, r, T + 2 * r), THREAD)
        xf(bm, before, Matrix.Rotation(math.radians(-90 + sgn * 30), 4, 'Z'))
    ob = finish('SM_LetterBundle', bm, coll)
    mm.collider_box('COL_LetterBundle', (-W / 2, -D / 2, 0), (W / 2, D / 2, T + 0.004), coll)
    mm.socket('SOCKET_Thread', (0, 0, T), coll, thread='green', puzzle='chronicle-stacks.letters-in-order',
              book='flett-letters-1')
    return ob


def document_box(coll):
    bm = bmesh.new()
    mm.add_box(bm, (-0.13, -0.17, 0), (0.13, 0.17, 0.11), CLOTH)
    mm.add_box(bm, (-0.135, -0.175, 0.09), (0.135, 0.175, 0.115), CLOTH)
    mm.add_box(bm, (-0.05, -0.176, 0.03), (0.05, -0.17, 0.07), PAPER)
    ob = finish('SM_DocumentBox', bm, coll)
    mm.collider_box('COL_DocumentBox', (-0.135, -0.175, 0), (0.135, 0.175, 0.115), coll)
    mm.socket('SOCKET_Label', (0, -0.177, 0.05), coll, carries='call-number label')
    return ob


ARCH = [('SM_Stair_Spiral', stair_spiral), ('SM_Wall_Curved_R2', wall_curved), ('SM_Landing_Quarter', landing_quarter)]
PROPS = [
    ('SM_Spectacles', spectacles), ('SM_Bookmark', bookmark),
    ('SM_GlobeStand', globe_stand), ('SM_Globe', globe), ('SM_DateWheel', date_wheel),
    ('SM_MapChest', map_chest), ('SM_MapDrawer', map_drawer), ('SM_ChartRail', chart_rail),
    ('SM_Chart_1', lambda c: chart(c, 1)), ('SM_Chart_2', lambda c: chart(c, 2)), ('SM_Chart_3', lambda c: chart(c, 3)),
    ('SM_Chart_4', lambda c: chart(c, 4)), ('SM_Chart_5', lambda c: chart(c, 5)), ('SM_AtlasStand', atlas_stand),
    ('SM_DippingRack', dipping_rack), ('SM_WaxVat', wax_vat), ('SM_CandleMould', candle_mould), ('SM_Candle', candle),
    ('SM_CandleBundle', candle_bundle), ('SM_OilJar', oil_jar), ('SM_Lantern', lantern),
    ('SM_ScribeDesk', lambda c: scribe_desk(c)), ('SM_ScribeDesk_Four', lambda c: scribe_desk(c, 'SM_ScribeDesk_Four', 4)),
    ('SM_Stool', stool), ('SM_InkRack', ink_rack), ('SM_Inkwell', inkwell), ('SM_Quill', quill),
    ('SM_ExemplarStand', exemplar_stand),
    ('SM_CageBay', cage_bay), ('SM_CageDoor', cage_door), ('SM_ArmChair', arm_chair), ('SM_ChairDrawer', chair_drawer), ('SM_HangingLamp', hanging_lamp),
    ('SM_LetterBundle', letter_bundle), ('SM_DocumentBox', document_box),
]


def main(only=None, save_blend=True):
    mm.reset_scene()
    root = mm.collection('Rooms4to8')
    out = {}
    for name, fn in ARCH + PROPS:
        if only and name not in only:
            continue
        ob = fn(mm.collection(name, root))
        out[name] = mm.tri_count(ob)
    if save_blend:
        save()
    return out


ROOMS = {
    'long_stair': ['SM_Stair_Spiral', 'SM_Landing_Quarter', 'SM_Wall_Curved_R2', 'SM_Spectacles', 'SM_Bookmark'],
    'map_gallery': ['SM_GlobeStand', 'SM_Globe', 'SM_MapChest', 'SM_MapDrawer', 'SM_AtlasStand', 'SM_ChartRail',
                    'SM_Chart_1', 'SM_Chart_2', 'SM_Chart_3', 'SM_Chart_4', 'SM_Chart_5', 'SM_DateWheel'],
    'chandlery': ['SM_WaxVat', 'SM_DippingRack', 'SM_CandleMould', 'SM_Candle', 'SM_CandleBundle', 'SM_OilJar', 'SM_Lantern'],
    'scriptorium': ['SM_ScribeDesk_Four', 'SM_ScribeDesk', 'SM_Stool', 'SM_InkRack', 'SM_Inkwell', 'SM_Quill', 'SM_ExemplarStand'],
    'chronicle_stacks': ['SM_CageBay', 'SM_CageDoor', 'SM_ArmChair', 'SM_ChairDrawer', 'SM_HangingLamp', 'SM_LetterBundle', 'SM_DocumentBox'],
}


def review(room, **kw):
    """Lay one room's pieces out in a row (moving each piece's whole
    collection) and render art/renders/blender_rooms48_<room>.png. Moves
    objects: rebuild before baking/exporting."""
    x = 0.0
    shown = []
    for name in ROOMS[room]:
        bpy.context.view_layer.update()
        ob = bpy.data.objects[name]
        coll = ob.users_collection[0]
        pts = [ob.matrix_world @ Vector(c) for c in ob.bound_box]
        lo, hi = min(p.x for p in pts), max(p.x for p in pts)
        zlo = min(p.z for p in pts)
        off = Vector((x - lo, 0, 1.0 if name == 'SM_ChartRail' else -zlo))
        if name == 'SM_Globe':                       # sit the globe in its stand
            st = bpy.data.objects['SOCKET_Globe']
            off = st.matrix_world.translation - ob.matrix_world.translation
        elif name.startswith('SM_Chart_'):           # hang the charts on the rail
            st = bpy.data.objects[f'SOCKET_Chart_{name[-1]}']
            off = st.matrix_world.translation - ob.matrix_world.translation
        else:
            x += (hi - lo) + 0.25
        for o in coll.objects:
            o.location += off
        if name == 'SM_Globe':
            ob.rotation_euler = (0, math.radians(23.5), 0)
        shown.append(ob)
    for o in bpy.data.objects:
        o.hide_render = o.users_collection[0].name not in ROOMS[room] and not o.name.startswith('_Review')
    return mm.review_render(shown, f'blender_rooms48_{room}.png', **kw)


def save():
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_rooms_4_8.blend'))


def bake_export(name, size=None):
    ob = bpy.data.objects[name]
    coll = ob.users_collection[0]
    if not ob.data.materials[0].name.endswith('_Baked'):
        small = max(ob.dimensions) < 0.3
        mm.bake_prop(ob, name, size or (512 if small else 1024))
    return mm.glb_mesh_names(mm.export_glb(coll, name))[0][0]
