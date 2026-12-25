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
SM_Landing_Bridge_Iron_1p8m, _2p25m, _3p25m  a spiral's landing and the short bridge on from it to a gallery ring, one
                  piece: 1.3 m wide, 0.15 m deep, the spiral's 4 cm tread plate on two channel stringers and cross ribs. Origin: the
                  middle of the near end (by the spiral's post), on the top face; it runs out along the game's +X (Blender -X), its far end square, laid
                  about 0.3 m onto the ring's deck. No rail: kit SM_Railing pieces go along both sides
SM_Stair_Spiral_Rail  the stone spiral's handrail and baluster over one tread (22.5 degrees), with a collision that stops a body;
                  origin at the spiral's axis, laid for tread 0: piece k at height 0.1875 k, turned 22.5 k degrees
SM_Stair_Straight_Rail  a balustrade for one side of SM_Stair_Straight, on its string. Origin: the stair's foot, on the rail's own line,
                  0.64 m to the side of the stair's middle (either side: it's the same both ways round); climbs +Y as the stair does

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

IRON, WOOD = bb.IRON_WORN, bb.WOOD                  # the spiral's worn iron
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


# (0.5 m shorter than the first cut, 2.3/2.75/3.75: each starts 0.7 m from the spiral's post, clear of its top treads' headroom)
BRIDGES = {'SM_Landing_Bridge_Iron_1p8m': 1.80, 'SM_Landing_Bridge_Iron_2p25m': 2.25, 'SM_Landing_Bridge_Iron_3p25m': 3.25}


def landing_bridge(coll, name, L, W=1.3, D=0.15):
    """The tread plate, a channel stringer down each side, an end plate at each end, cross ribs under it about every 0.6 m."""
    bm = bmesh.new()
    t, sw, h = 0.04, 0.06, W / 2
    mm.add_box(bm, (0, -h, -t), (L, h, 0), IRON)                                   # the plate, its top the walking face
    for y0, y1 in ((-h, -h + sw), (h - sw, h)):
        mm.add_box(bm, (0, y0, -D), (L, y1, -t), IRON)                             # stringer web
        mm.add_box(bm, (0, y0 - 0.012 if y0 < 0 else y0, -D), (L, y1 if y0 < 0 else y1 + 0.012, -D + 0.012), IRON)   # its flange, out
    for x0, x1 in ((0, 0.03), (L - 0.03, L)):
        mm.add_box(bm, (x0, -h + sw, -D + 0.02), (x1, h - sw, -t), IRON)          # end plates
    n = max(1, round(L / 0.6))
    for k in range(1, n):
        x = L * k / n
        mm.add_box(bm, (x - 0.02, -h + sw, -D + 0.04), (x + 0.02, h - sw, -t), IRON)   # cross ribs
    for x in [L * (k + 0.5) / n for k in range(n)]:
        for y in (-h + 0.03, h - 0.03):
            mm.add_cylinder_between(bm, (x, y, 0), (x, y, 0.004), 0.012, 6, IRON)    # rivet heads along the edges
    bmesh.ops.scale(bm, vec=(-1, 1, 1), verts=bm.verts)                                  # Blender -X is the game's +X
    bmesh.ops.reverse_faces(bm, faces=bm.faces)
    ob = bb.finish(name, bm, coll, smooth_angle=30)
    mm.collider_box('COL_' + name[3:], (-L, -h, -D), (0, h, 0), coll)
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


PIECES = (('SM_Lamp_Chain_1m', lamp_chain),) + tuple((n, lambda c, n=n, k=k: lamp_chain(c, k, n)) for n, k in SHORT.items()) + (('SM_Lamp_Rose', lamp_rose), ('SM_Landing_Iron', landing_iron),
          ('SM_Stair_Straight_Rail', stair_rail), ('SM_Stair_Spiral_Rail', spiral_rail))
PIECES += tuple((n, lambda c, n=n, L=L: landing_bridge(c, n, L)) for n, L in BRIDGES.items())


def main():
    mm.reset_scene()
    root = mm.collection('HouseFittings')
    out = {}
    only = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []     # build just these pieces (and keep the .blend)
    pieces = [(n, f) for n, f in PIECES if not only or n in only]
    for name, fn in pieces:
        out[name] = mm.tri_count(fn(mm.collection(name, root)))
    names = [n for n, _ in pieces]
    mm.export_tiled(names)
    for n in names:
        ob = bpy.data.objects[n]
        mm.bake_prop(ob, n, 512)
        mm.export_glb(ob.users_collection[0], n)
    if not only:
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_house_fittings.blend'))
    print('TRIS', out)
    return out


if __name__ == '__main__':
    main()
