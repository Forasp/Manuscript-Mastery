# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Small pieces that join things to the house, in build_bigrooms' iron and wood.

SM_Lamp_Chain_1m  a metre of chain for a hanging lamp: its foot at the origin (the lamp's hook, SM_HangingLamp's own origin), up to
                  z 1.0; the next metre stands on it, a quarter turn on. The last one runs up into the ceiling, out of sight
SM_Lamp_Chain_R8, _R4, _R2, _R1  8, 4, 2 and 1 rings of the same chain (13 rings make the metre), to stop the chain under the ceiling
SM_Lamp_Rose      the iron boss the chain comes out of: origin on the ceiling's face, hanging down from it, with a 10 cm stem the
                  chain's top ring meets
SM_Landing_Iron   the last step of the spiral up through the Vestibule's trapdoor: a plate from the top tread to the floor's edge.
                  Origin: the middle of the floor's edge at floor height; it runs out toward +Y, its top 11 cm under the floor, where
                  the spiral and its rail stop too, so the leaf closes over it
SM_Stair_Spiral_Rail  the stone spiral's handrail and baluster over one tread (22.5 degrees), with a collision that stops a body;
                  origin at the spiral's axis, laid for tread 0: piece k at height 0.1875 k, turned 22.5 k degrees
SM_Stair_Straight_Rail  a balustrade for one side of SM_Stair_Straight, on its string. Origin: the stair's foot, on the rail's own line,
                  0.64 m to the side of the stair's middle (either side: it's the same both ways round); climbs +Y as the stair does
SM_Stair_Straight_Wood  SM_Stair_Straight in the galleries' timber, for a flight that hangs clear of the floor: the same footprint,
                  treads and walking ramp (origin at the foot's middle, climbing +Y), open oak treads housed in two deep strings, on
                  two trestles of posts standing on the floor a storey (3 m) below the foot
SM_Stair_Straight_Wood_Rail  its balustrade in the gallery railing's pattern (turned balusters, square handrail, newels), on the
                  same line as SM_Stair_Straight_Rail: 0.64 m to either side of the stair's middle

    blender -b --factory-startup -P art/blender/scripts/build_house_fittings.py
"""
import math
import os
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build_architecture as ba  # noqa: E402
import build_bigrooms as bb      # noqa: E402
import mm_common as mm           # noqa: E402

IRON, WOOD = bb.IRON, bb.WOOD
RINGS = 13                       # rings to a metre: SM_HangingLamp's own chain is 3 cm rings of 6 mm iron every 7.5 cm (build_rooms2.py);
PITCH = 1.0 / RINGS              # 13 to the metre is 7.7 cm, near enough, and an odd count keeps the turns alternating across pieces
FIRST = 0.060                    # the lamp's top ring sits 1.5 cm under its origin, so the next one up is 7.5 cm above that


def link(bm, z, turn):
    """One round link, its middle at height z, made as the lamp's own (8 sides, 32 triangles), standing in the XZ plane turned by `turn`."""
    before = set(bm.verts)
    mm.add_lathe(bm, [(0.012, -0.003), (0.015, 0), (0.012, 0.003)], 8, IRON, cap_top=False, cap_bottom=False)
    bmesh.ops.transform(bm, matrix=Matrix.Translation((0, 0, z)) @ Matrix.Rotation(turn, 4, 'Z') @ Matrix.Rotation(math.radians(90), 4, 'X'),
                        verts=[v for v in bm.verts if v not in before])


def lamp_chain(coll, rings=RINGS, name='SM_Lamp_Chain_1m'):
    """The lamp's chain carried on up: its foot at the lamp's origin, first ring a quarter turn from the lamp's top one. The next piece
    stands `rings` x PITCH higher, turned a further quarter turn for each ring below it, and the rings keep alternating."""
    bm = bmesh.new()
    for i in range(rings):
        link(bm, FIRST + i * PITCH, math.pi / 2 * ((i + 1) % 2))
    return bb.finish(name, bm, coll, smooth_angle=60)


# short pieces to stop under the ceiling: 8, 4, 2 and 1 rings make up any count under a metre
SHORT = {'SM_Lamp_Chain_R%d' % n: n for n in (8, 4, 2, 1)}


def lamp_rose(coll):
    bm = bmesh.new()
    # a stem 10 cm down for the chain's top ring to hang on: wherever the last ring stops (up to one ring short), it meets the stem
    mm.add_lathe(bm, [(0.075, 0.002), (0.078, -0.008), (0.060, -0.018), (0.030, -0.030), (0.016, -0.046), (0.009, -0.058),
                      (0.008, -0.092), (0.011, -0.097), (0.0005, -0.101)], 10, IRON)
    return bb.finish('SM_Lamp_Rose', bm, coll, smooth_angle=50)


def landing_iron(coll, W=0.9, D=0.4):
    """The plate, a lip along its free edge, and two brackets back under the floor's edge."""
    bm = bmesh.new()
    top, t = -0.11, 0.03
    mm.add_box(bm, (-W / 2, 0, top - t), (W / 2, D, top), IRON)
    mm.add_box(bm, (-W / 2, D - 0.02, top - 0.06), (W / 2, D, top - t), IRON)
    for x in (-W / 2 + 0.08, W / 2 - 0.08):
        mm.add_box(bm, (x - 0.02, 0, top - 0.26), (x + 0.02, 0.025, top - t), IRON)
        mm.add_cylinder_between(bm, (x, 0.012, top - 0.24), (x, D - 0.04, top - t), 0.012, 6, IRON)
    ob = bb.finish('SM_Landing_Iron', bm, coll, smooth_angle=30)
    mm.collider_box('COL_Landing_Iron', (-W / 2, 0, top - t), (W / 2, D, top), coll)
    return ob


def stair_rail(coll):
    """The grand stair's balustrade, made for the straight one: a handrail, a baluster a step, a newel at each end. 0.64 m off the
    stair's middle its handrails leave 1.2 m between them, the treads' full width."""
    st = ba.spec()['stair']
    R, n, go, h = st['rise'], st['steps'], st['going'], bb.big()['rail_height']
    L = n * go
    string = lambda y: 0.3 + (R + 0.15 - 0.3) * (y + 0.05) / (L + 0.05)         # the top of the stair's string
    bm = bmesh.new()
    a, b = Vector((0, 0.0, string(0) + h - 0.10)), Vector((0, L, string(L) + h - 0.10))
    mm.add_cylinder_between(bm, a, b, 0.035, 8, WOOD)
    for i in range(n):
        y = (i + 0.5) * go
        mm.add_cylinder_between(bm, (0, y, string(y) - 0.02), (0, y, string(y) + h - 0.12), 0.016, 6, WOOD, caps=False)
    for y, z in ((0.0, 0.0), (L - 0.06, R)):
        top = string(y) + h + 0.06
        mm.add_box(bm, (-0.04, y - 0.06, z), (0.04, y + 0.06, top), WOOD)
        mm.add_lathe(bm, [(0.05, top), (0.04, top + 0.05), (0.001, top + 0.10)], 8, WOOD, axis_origin=(0, y, 0))
    ob = bb.finish('SM_Stair_Straight_Rail', bm, coll, smooth_angle=30)
    mm.collider_hull('COL_Stair_Straight_Rail', [Vector((x, y, z)) for x in (-0.035, 0.035)
                                                 for y, z in ((0, 0), (L, R), (0, string(0) + h), (L, string(L) + h))], coll)
    return ob


# THE STONE SPIRAL'S RAIL, one tread at a time (build_rooms2.py stair_spiral: r 1.60, 16 treads a 3 m turn, tread i from yaw
# 22.5*i climbing counter-clockwise from +X, its top at 0.1875*(i + 1)). Its own rail was only to look at and ran across every join;
# this one stops a body and is left out where a landing or a flight meets the stair
SPIRAL_R, SPIRAL_RISE, SPIRAL_STEP = 1.60, 3.0 / 16, math.radians(22.5)


def spiral_rail(coll):
    """SM_Stair_Spiral_Rail: the handrail and baluster over one tread. Origin at the spiral's axis at the storey's base, laid for
    tread 0 (yaw 0 to 22.5 degrees, its top at 0.1875): place piece k at height 0.1875*k, turned 22.5*k degrees about the axis."""
    bm = bmesh.new()
    rb = SPIRAL_R - 0.06                                           # where the spiral's own balusters stood
    top = SPIRAL_RISE
    at = lambda a, z: Vector((rb * math.cos(a), rb * math.sin(a), z))
    mid = SPIRAL_STEP / 2
    mm.add_cylinder_between(bm, at(mid, top), at(mid, top + 0.9), 0.016, 6, WOOD)                  # the baluster, on its tread
    rail_z = lambda a: top + 0.9 + SPIRAL_RISE * (a / SPIRAL_STEP - 0.5)                         # the handrail, at the stair's pitch
    seg = 3
    pts = [at(SPIRAL_STEP * j / seg, rail_z(SPIRAL_STEP * j / seg)) for j in range(seg + 1)]
    for p0, p1 in zip(pts, pts[1:]):
        mm.add_cylinder_between(bm, p0, p1, 0.026, 6, WOOD)
    ob = bb.finish('SM_Stair_Spiral_Rail', bm, coll, smooth_angle=50)
    # its collision: a sloped band from r 1.50 to 1.60, from the tread's top to a metre above the rail's line
    hull = [Vector((r * math.cos(a), r * math.sin(a), z)) for r in (1.50, SPIRAL_R) for a in (0.0, mid, SPIRAL_STEP)
            for z in (top, rail_z(a) + 0.1)]
    mm.collider_hull('COL_Stair_Spiral_Rail', hull, coll)
    return ob


# THE TIMBER FLIGHT: SM_Stair_Straight's own numbers, so it walks as the stone one did and its rails stand on the same line
STRING_W = 0.06                  # the strings' thickness, outside the treads' 1.2 m
TREAD_T, NOSING = 0.045, 0.03    # oak treads 4.5 cm thick, each running 3 cm forward over the gap below it (open risers)
TRESTLES = (1.5, 3.4)            # where the posts stand, along the flight from its foot
POST_X = 0.58                    # the posts' line, under the strings and clear of a gallery's fascia beside the flight


def beam(bm, a, b, w, d, mat):
    """A square-cut timber from a to b, w wide (across, in the XY plane) and d deep (in the vertical plane through a and b)."""
    a, b = Vector(a), Vector(b)
    t = (b - a).normalized()
    across = t.cross(Vector((0, 0, 1)))
    across = across.normalized() if across.length > 1e-6 else Vector((1, 0, 0))
    up = across.cross(t).normalized()
    bb.hull(bm, [p + across * sx * w / 2 + up * sz * d / 2 for p in (a, b) for sx in (-1, 1) for sz in (-1, 1)], mat)


def stair_wood(coll):
    st = ba.spec()['stair']
    W, R, n, g = st['width'], st['rise'], st['steps'], st['going']
    r, L = R / n, n * g
    bm = bmesh.new()
    for i in range(n):                                                          # open oak treads, nosed over the gap below
        mm.add_box(bm, (-W / 2, i * g - NOSING * (i > 0), (i + 1) * r - TREAD_T), (W / 2, (i + 1) * g, (i + 1) * r), bb.OAK)
    lo = lambda y: max(0.0, (R - 0.32) * (y - 0.3) / (L - 0.3))                # the strings' soffit: on the gallery at the foot, under the treads
    for sx in (-1, 1):                                                          # the strings, their top line the stone stair's (its rail stands there)
        x0, x1 = (-W / 2 - STRING_W, -W / 2) if sx < 0 else (W / 2, W / 2 + STRING_W)
        prof = ((-0.05, 0.0), (0.3, 0.0), (L, R - 0.32), (L, R + 0.15), (-0.05, 0.3))
        vs = [bm.verts.new((x0, y, z)) for y, z in prof]
        ws = [bm.verts.new((x1, y, z)) for y, z in prof]
        bm.faces.new(vs if sx > 0 else vs[::-1]).material_index = bb.WOOD
        bm.faces.new(ws[::-1] if sx > 0 else ws).material_index = bb.WOOD
        for a in range(len(prof)):
            b = (a + 1) % len(prof)
            bm.faces.new((vs[a], vs[b], ws[b], ws[a])).material_index = bb.WOOD
    floor = -3.0
    posts = []
    for y in TRESTLES:                                                          # a bearer under both strings on two posts, braced back
        top = lo(y - 0.07)
        mm.add_box(bm, (-W / 2 - STRING_W, y - 0.07, top - 0.16), (W / 2 + STRING_W, y + 0.07, top), bb.WOOD)
        for sx in (-1, 1):
            x = sx * POST_X
            mm.add_box(bm, (x - 0.12, y - 0.12, floor), (x + 0.12, y + 0.12, floor + 0.18), bb.STONE, skip=('-z',))
            mm.add_box(bm, (x - 0.05, y - 0.05, floor + 0.18), (x + 0.05, y + 0.05, top - 0.16), bb.WOOD, skip=('+z',))
            posts.append(((x - 0.05, y - 0.05, floor), (x + 0.05, y + 0.05, top - 0.16)))
            kb = y - 0.9 if y == TRESTLES[0] else y + 0.9                       # a knee brace from the post up to the string
            beam(bm, (x, y + (0.04 if kb > y else -0.04), top - 1.0), (x, kb, lo(kb) + 0.04), 0.07, 0.07, bb.WOOD)
        beam(bm, (-POST_X, y, floor + 0.5), (POST_X, y, top - 0.22), 0.06, 0.08, bb.WOOD)   # and a diagonal across the trestle
    ob = bb.finish('SM_Stair_Straight_Wood', bm, coll, smooth_angle=10)
    mm.collider_hull('COL_Stair_Straight_Wood_Ramp', [Vector((x, y, z)) for x in (-W / 2, W / 2)          # the stone stair's ramp
                                                      for y, z in ((0, 0), (L, R), (L, 0), (0, r))], coll)
    for k, (a, b) in enumerate(posts):
        mm.collider_box(f'COL_Stair_Straight_Wood_Post_{k}', a, b, coll)
    mm.socket('SOCKET_StairTop', (0, L, R), coll, rise=R)
    return ob


def stair_wood_rail(coll):
    """The gallery railing (build_bigrooms build_railing) raked to the stair: a base rail on the string, turned balusters 0.2 m
    apart, a square handrail 0.9 m above the string, a newel at each end."""
    st = ba.spec()['stair']
    R, n, go = st['rise'], st['steps'], st['going']
    pitch = bb.big()['baluster_pitch']
    L = n * go
    string = lambda y: 0.3 + (R + 0.15 - 0.3) * (y + 0.05) / (L + 0.05)
    H = 0.9                                                                     # the handrail's top over the string: ~1.05 m over the nosings
    bm = bmesh.new()
    y0, y1 = 0.07, L - 0.14                                                     # between the newels
    for lo_, hi_, hw in ((0.0, 0.07, 0.035), (H - 0.06, H, 0.04)):              # base rail and handrail
        bb.hull(bm, [Vector((sx * hw, y, string(y) + z)) for sx in (-1, 1) for y in (y0, y1) for z in (lo_, hi_)], bb.WOOD)
    prof = [(0.02, 0.0), (0.03, 0.08), (0.017, 0.31), (0.032, 0.54), (0.017, 0.78), (0.024, 1.0)]   # the gallery's, made 0..1
    k = int((y1 - y0) / pitch)
    for i in range(k):
        y = y0 + (y1 - y0) * (i + 0.5) / k
        b, t = string(y) + 0.07, string(y) + H - 0.06
        mm.add_lathe(bm, [(rr, b + (t - b) * zz) for rr, zz in prof], 6, bb.WOOD, axis_origin=(0, y, 0), cap_top=False, cap_bottom=False)
    for y, z in ((0.0, 0.0), (L - 0.07, R)):                                    # newels, the gallery's SM_Railing_Post
        top = string(y) + H + 0.12
        mm.add_box(bm, (-0.06, y - 0.06, z), (0.06, y + 0.06, top), bb.WOOD)
        mm.add_lathe(bm, [(0.07, top), (0.055, top + 0.06), (0.03, top + 0.11), (0.001, top + 0.14)], 8, bb.WOOD, axis_origin=(0, y, 0))
    ob = bb.finish('SM_Stair_Straight_Wood_Rail', bm, coll, smooth_angle=30)
    mm.collider_hull('COL_Stair_Straight_Wood_Rail', [Vector((x, y, z)) for x in (-0.04, 0.04)
                                                      for y, z in ((0, 0), (L, R), (0, string(0) + H + 0.1), (L, string(L) + H + 0.1))], coll)
    return ob


PIECES = (('SM_Lamp_Chain_1m', lamp_chain),) + tuple((n, lambda c, n=n, k=k: lamp_chain(c, k, n)) for n, k in SHORT.items()) + (('SM_Lamp_Rose', lamp_rose), ('SM_Landing_Iron', landing_iron),
          ('SM_Stair_Straight_Rail', stair_rail), ('SM_Stair_Spiral_Rail', spiral_rail),
          ('SM_Stair_Straight_Wood', stair_wood), ('SM_Stair_Straight_Wood_Rail', stair_wood_rail))


def main():
    mm.reset_scene()
    root = mm.collection('HouseFittings')
    out = {}
    for name, fn in PIECES:
        out[name] = mm.tri_count(fn(mm.collection(name, root)))
    names = [n for n, _ in PIECES]
    mm.export_tiled(names)
    for n in names:
        ob = bpy.data.objects[n]
        mm.bake_prop(ob, n, 512)
        mm.export_glb(ob.users_collection[0], n)
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_house_fittings.blend'))
    print('TRIS', out)
    return out


if __name__ == '__main__':
    main()
