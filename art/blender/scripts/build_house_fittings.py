# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Small pieces that join things to the house, in build_bigrooms' iron and wood.

SM_Lamp_Chain_1m  a metre of chain for a hanging lamp: its foot at the origin (the lamp's hook, SM_HangingLamp's own origin), up to
                  z 1.0; the next metre stands on it, a quarter turn on. The last one runs up into the ceiling, out of sight
SM_Lamp_Rose      the iron boss the chain comes out of: origin on the ceiling's face, hanging down from it
SM_Landing_Iron   the last step of the spiral up through the Vestibule's trapdoor: a plate from the top tread to the floor's edge.
                  Origin: the middle of the floor's edge at floor height; it runs out toward +Y, its top 11 cm under the floor, where
                  the spiral and its rail stop too, so the leaf closes over it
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

IRON, WOOD = bb.IRON, bb.WOOD
LINK, PITCH, WIDE, WIRE = 0.062, 0.050, 0.013, 0.0032       # a link: its length, the next one's step, half its width, its wire's radius


def link(bm, z, turn):
    """One long link, its middle at height z: four bars of three-sided wire. 24 triangles: there are 77 lamps, metres over one's head."""
    h = LINK / 2 - WIRE
    ring = [Vector((0, 0, -h)), Vector((WIDE, 0, 0)), Vector((0, 0, h)), Vector((-WIDE, 0, 0))]
    rot = Matrix.Rotation(turn, 3, 'Z')
    loops = []
    for p in ring:
        out = p.normalized()
        side = Vector((0, 1, 0))
        loops.append([bm.verts.new(rot @ (p + (out * math.cos(a) + side * math.sin(a)) * WIRE) + Vector((0, 0, z)))
                      for a in (0, 2 * math.pi / 3, 4 * math.pi / 3)])
    for k in range(4):
        a, b = loops[k], loops[(k + 1) % 4]
        for j in range(3):
            bm.faces.new((a[j], a[(j + 1) % 3], b[(j + 1) % 3], b[j])).material_index = IRON


def lamp_chain(coll, length=1.0):
    bm = bmesh.new()
    n = round(length / PITCH)
    for i in range(n):
        link(bm, (i + 0.5) * PITCH, math.pi / 2 * (i % 2) + 0.35)
    return bb.finish('SM_Lamp_Chain_1m', bm, coll, smooth_angle=60)


def lamp_rose(coll):
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.075, 0.002), (0.078, -0.008), (0.060, -0.018), (0.030, -0.030), (0.016, -0.046), (0.0005, -0.050)], 10, IRON)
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


PIECES = (('SM_Lamp_Chain_1m', lamp_chain), ('SM_Lamp_Rose', lamp_rose), ('SM_Landing_Iron', landing_iron),
          ('SM_Stair_Straight_Rail', stair_rail))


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
