# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Set dressing for the volume rooms (design ruling, round 34: "barren as heck"). A light pass that makes a room look lived in
and left in a hurry, without blocking a path: small, low pieces that lie on the floor or a table, plus two chairs.
Used with the existing kit (rugs, tea chests, the rolling ladder, candlesticks, the coat stand, letter bundles,
ledger stacks, cups and mugs). New here:

  SM_Papers_Scatter_A, _B   loose sheets dropped on the floor, a few with ink lines, overlapping (about 0.9 x 0.7 m)
  SM_Chair_Toppled          the house chair (build_furniture.chair) on its back, front legs up
  SM_Chair_Coat             the house chair with a coat thrown over its back (cloth-simulated, dark wool)
  SM_BookBundle_Tied_A, _B  four or five books stacked and tied crosswise with string, a knot on top
  SM_CandleStubs            three burnt-down stubs in their own wax on a tin saucer
  SM_Book_Open              an octavo lying open, pages curving up from the gutter: for a lectern, a desk or the floor

All origins at the base centre; z = 0 is the floor or table top they stand on. Papers and stubs have no colliders
(walk through them); the bundles and chairs keep boxes. Tiled export (multi-material) plus the baked fallback.

    import build_dressing as dr; dr.main()
"""
import math
import os
import random

import bmesh
import bpy
from mathutils import Matrix, Vector

import mm_common as mm
import build_furniture as bf

WOOD, CLOTH, BRASS, LEATHER, WAX, FLAME, OAK = range(7)
PAPER, PAPER_OLD, INK, TWINE, WOOL, B_RED, B_GREEN, B_BROWN, B_BLUE, TIN = range(7, 17)


def materials():
    f = lambda n, c, r=0.8, m=0.0: mm.flat_material(n, mm.srgb_to_linear(c), rough=r, metal=m)
    return bf.materials() + [f('dress_paper', '#E9E1CC', 0.9), f('dress_paper_old', '#D6C7A0', 0.9),
                             f('dress_ink', '#2A2420', 0.6), f('dress_twine', '#B49A6A', 0.95),
                             f('dress_wool', '#3A4434', 1.0), f('dress_cloth_red', '#7E2A24', 0.85),
                             f('dress_cloth_green', '#2F4A36', 0.85), f('dress_cloth_brown', '#6A4A2C', 0.8),
                             f('dress_cloth_blue', '#2A3550', 0.85), f('dress_tin', '#8E8E86', 0.45, 0.8)]


def finish(name, bm, coll):
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-5)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    ob = mm.new_object(name, bm, coll, materials())
    mm.box_uv(ob, grain={WOOD: 'long', OAK: 'long'})
    return ob


def sheet(bm, cx, cy, z, yaw, w, h, mat, curl, rng, lines=0):
    """One sheet: a 4 x 4 grid, edges lifted a little (curl), turned by yaw; ink lines just above it."""
    c, s = math.cos(yaw), math.sin(yaw)
    n = 4
    vs = {}
    for i in range(n + 1):
        for j in range(n + 1):
            u, v = (i / n - 0.5) * w, (j / n - 0.5) * h
            lift = curl * ((2 * i / n - 1) ** 2 + 0.6 * (2 * j / n - 1) ** 2) * rng.uniform(0.6, 1.0)
            vs[i, j] = bm.verts.new((cx + u * c - v * s, cy + u * s + v * c, z + lift))
    for i in range(n):
        for j in range(n):
            bm.faces.new((vs[i, j], vs[i + 1, j], vs[i + 1, j + 1], vs[i, j + 1])).material_index = mat
    for k in range(lines):                                   # a few lines of writing, short of the edges
        v = (0.3 - 0.07 * k) * h
        u0, u1 = -0.38 * w, (0.38 - rng.uniform(0, 0.25)) * w
        pts = [(u0, v - 0.002), (u1, v - 0.002), (u1, v + 0.002), (u0, v + 0.002)]
        q = [bm.verts.new((cx + u * c - vv * s, cy + u * s + vv * c, z + 0.0008 + curl * 0.15)) for u, vv in pts]
        bm.faces.new(q).material_index = INK


def build_papers(name, seed, coll):
    rng = random.Random(seed)
    bm = bmesh.new()
    for k in range(9):
        w, h = rng.choice([(0.21, 0.30), (0.19, 0.24), (0.15, 0.21)])
        sheet(bm, rng.uniform(-0.33, 0.33), rng.uniform(-0.24, 0.24), 0.002 + 0.0016 * k, rng.uniform(0, math.pi),
              w, h, PAPER if rng.random() < 0.6 else PAPER_OLD, rng.uniform(0.004, 0.014), rng,
              lines=rng.choice([0, 0, 3, 5]))
    return finish(name, bm, coll)


def build_chair_variant(name, coll, coat=False):
    sp = mm.spec()['furniture']['chair']
    ob = bf.chair(coll, sp)
    for o in list(coll.objects):                             # the builder's colliders, renamed for this piece
        if o.name.startswith('COL_'):
            o.name = o.name.replace('COL_Chair', 'COL_' + name[3:])
    ob.name = name; ob.data.name = name
    if not coat:                                             # on its back: the back on the floor, front legs up
        a = math.radians(-82)
        R = Matrix.Rotation(a, 4, 'X')
        if (R @ Vector((0, 0.25, 0.95))).y < 0:
            R = Matrix.Rotation(-a, 4, 'X')
        ob.data.transform(R)
        zmin = min(v.co.z for v in ob.data.vertices)
        T = Matrix.Translation((0, 0, -zmin))
        ob.data.transform(T)
        # the upright chair's own proxies (seat, back, four legs), turned with it as hulls: the gaps between the legs
        # and under the seat stay open (physics' curse stress run, 2026-11-28: one box round it all buried books)
        for o in [o for o in coll.objects if o.name.startswith('COL_')]:
            o.data.transform(T @ R)
            o['collider'] = 'convex'
        return ob
    # a coat thrown over the back: a wool sheet that runs up the front of the back, over the top rail and down
    # behind it, with soft folds and a flared hem (procedural: a cloth simulation proved unreliable headless)
    bh, hd, sh = sp['back_height'], sp['depth'] / 2, sp['seat_height']
    back_y = lambda z: hd - 0.0425 + 0.06 * (z / bh)
    path = []                                                # (y, z, outward normal y, normal z) along the drape
    for k in range(10):                                      # the front fall, seat + 0.14 up to the rail
        z = sh + 0.14 + (bh - 0.02 - sh - 0.14) * k / 9
        path.append((back_y(z) - 0.035, z, -1.0, 0.0))
    for k in range(1, 8):                                    # over the rail
        a = math.pi * k / 8
        cy, cz = back_y(bh), bh - 0.02
        path.append((cy - 0.035 * math.cos(a), cz + 0.035 * math.sin(a), -math.cos(a), math.sin(a)))
    for k in range(13):                                      # the back fall, longer, down to 0.30 m
        z = bh - 0.02 - (bh - 0.32) * k / 12
        path.append((back_y(z) + 0.035 + 0.02 * k / 12, z, 1.0, 0.0))
    n_u = 14
    W0 = sp['width'] + 0.06
    bmc = bmesh.new()
    grid = {}
    L = len(path)
    for j, (py, pz, ny, nz) in enumerate(path):
        hang = min(abs(pz - (bh - 0.02)) / 0.5, 1.0)         # 0 at the rail, 1 low down: folds and flare grow
        W = W0 * (1 + 0.18 * hang)
        for i in range(n_u + 1):
            u = i / n_u - 0.5
            fold = 0.018 * hang * math.sin(2 * math.pi * (3 * u + 0.17 * j / L)) + 0.006 * math.sin(2 * math.pi * 7 * u)
            grid[i, j] = bmc.verts.new((u * W, py + ny * fold, pz + nz * fold))
    for i in range(n_u):
        for j in range(L - 1):
            bmc.faces.new((grid[i, j], grid[i + 1, j], grid[i + 1, j + 1], grid[i, j + 1]))
    me = bpy.data.meshes.new('coat'); bmc.to_mesh(me)
    cl = bpy.data.objects.new('coat', me); coll.objects.link(cl)
    sol = cl.modifiers.new('sol', 'SOLIDIFY'); sol.thickness = 0.014; sol.offset = 0
    with bpy.context.temp_override(object=cl, active_object=cl, selected_objects=[cl]):
        bpy.ops.object.modifier_apply(modifier='sol')
    cl.data.materials.clear()
    for mat in materials():
        cl.data.materials.append(mat)
    for p in cl.data.polygons:
        p.material_index = WOOL
        p.use_smooth = True
    with bpy.context.temp_override(object=ob, active_object=ob, selected_objects=[ob, cl], selected_editable_objects=[ob, cl]):
        bpy.ops.object.join()
    mm.box_uv(ob, grain={WOOD: 'long', OAK: 'long'})
    return ob


def build_bundle(name, seed, coll, n=3, sizes_from=((0.24, 0.31), (0.26, 0.34), (0.29, 0.42))):
    """A low, wide pile of books lying flat, tied crosswise (design ruling, round 35: the first bundles, five octavos 20 cm
    high on a 22 x 28 cm footprint, read from across the room as one thick book standing on end). Now three or four
    quartos and folios, at most about 13 cm high, each turned and offset so the layers read, largest at the bottom."""
    rng = random.Random(seed)
    bm = bmesh.new()
    z = 0.0
    sizes = []
    picks = sorted((rng.choice(sizes_from) for _ in range(n)), key=lambda s: -s[0] * s[1])
    for k in range(n):
        w, d, t = picks[k] + (rng.uniform(0.028, 0.04),)
        dx, dy, rot = rng.uniform(-0.02, 0.02), rng.uniform(-0.02, 0.02), rng.uniform(-0.12, 0.12)
        cov = rng.choice([B_RED, B_GREEN, B_BROWN, B_BLUE, LEATHER])
        before = set(bm.verts)
        mm.add_box(bm, (-w / 2, -d / 2, z), (w / 2, d / 2, z + 0.004), cov)                          # boards
        mm.add_box(bm, (-w / 2, -d / 2, z + t - 0.004), (w / 2, d / 2, z + t), cov)
        mm.add_box(bm, (-w / 2, -d / 2, z), (-w / 2 + 0.006, d / 2, z + t), cov)                     # spine
        mm.add_box(bm, (-w / 2 + 0.006, -d / 2 + 0.004, z + 0.004), (w / 2 - 0.004, d / 2 - 0.004, z + t - 0.004),
                   PAPER_OLD)                                                                            # page block
        bmesh.ops.transform(bm, matrix=Matrix.Translation((dx, dy, 0)) @ Matrix.Rotation(rot, 4, 'Z'),
                            verts=[v for v in bm.verts if v not in before])
        sizes.append((w, d))
        z += t
    W = min(s[0] for s in sizes) / 2 + 0.004
    D = min(s[1] for s in sizes) / 2 + 0.004
    for along_x in (True, False):                            # the string, crosswise, over the top and under
        if along_x:
            pts = [(-W, 0, 0.0), (-W, 0, z), (W, 0, z), (W, 0, 0.0)]
        else:
            pts = [(0, -D, 0.0), (0, -D, z), (0, D, z), (0, D, 0.0)]
        for a, b in zip(pts, pts[1:]):
            mm.add_cylinder_between(bm, Vector(a) + Vector((0, 0, 0.002)), Vector(b) + Vector((0, 0, 0.002)), 0.0025, 5, TWINE,
                                    caps=False)
    for a in (0.6, 2.2):                                     # the knot and its two loose ends
        mm.add_cylinder_between(bm, (0, 0, z + 0.003), (0.05 * math.cos(a), 0.05 * math.sin(a), z + 0.006), 0.0025, 5, TWINE)
    ob = finish(name, bm, coll)
    mm.collider_box('COL_' + name[3:], (-W - 0.02, -D - 0.02, 0), (W + 0.02, D + 0.02, z), coll)
    return ob


def build_stubs(coll):
    rng = random.Random(7)
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.0, 0.0), (0.085, 0.0), (0.09, 0.012), (0.095, 0.016), (0.088, 0.016), (0.075, 0.006), (0.0, 0.006)],
                 18, TIN)
    for x, y, r, h in ((-0.03, 0.01, 0.019, 0.055), (0.03, 0.025, 0.017, 0.035), (0.01, -0.035, 0.021, 0.025)):
        mm.add_lathe(bm, [(0.0, 0.006), (r * 1.6, 0.006), (r * 1.15, 0.012), (r, 0.02), (r * 0.98, h), (r * 0.7, h + 0.004),
                          (0.0, h + 0.002)], 10, WAX, axis_origin=(x, y, 0))
        for k in range(3):                                   # drips down the side
            a = rng.uniform(0, 2 * math.pi)
            px, py = x + r * math.cos(a), y + r * math.sin(a)
            mm.add_cylinder_between(bm, (px, py, h - 0.002), (px, py, h - rng.uniform(0.012, 0.03)), 0.004, 5, WAX)
        mm.add_cylinder_between(bm, (x, y, h), (x + 0.002, y, h + 0.008), 0.0012, 4, INK)            # the burnt wick
    return finish('SM_CandleStubs', bm, coll)


def build_open_book(coll):
    """An octavo open at its middle: boards flat, the two page blocks rising from the gutter in a curve."""
    w, d, b = 0.15, 0.23, 0.003
    bm = bmesh.new()
    for sx in (-1, 1):
        mm.add_box(bm, (min(0, sx * (w + 0.004)), -d / 2 - 0.004, 0), (max(0, sx * (w + 0.004)), d / 2 + 0.004, b), LEATHER)
        n = 8
        for k in range(n):                                   # the page block: thick at the gutter, curving down outward
            x0, x1 = sx * w * k / n, sx * w * (k + 1) / n
            h0 = 0.012 + 0.022 * math.sin(math.pi / 2 * (1 - k / n)) ** 0.6
            h1 = 0.012 + 0.022 * math.sin(math.pi / 2 * (1 - (k + 1) / n)) ** 0.6
            vs = [bm.verts.new(p) for p in ((x0, -d / 2 + 0.003, b), (x1, -d / 2 + 0.003, b), (x1, d / 2 - 0.003, b),
                                            (x0, d / 2 - 0.003, b), (x0, -d / 2 + 0.003, b + h0), (x1, -d / 2 + 0.003, b + h1),
                                            (x1, d / 2 - 0.003, b + h1), (x0, d / 2 - 0.003, b + h0))]
            for q in ((4, 5, 6, 7), (0, 1, 5, 4), (2, 3, 7, 6), (1, 2, 6, 5)):
                bm.faces.new([vs[i] for i in q]).material_index = PAPER
        for j in range(9):                                   # lines of text on the open page
            v = d / 2 - 0.03 - j * 0.018
            for k0, k1 in ((1, 7),):
                xa, xb = sx * w * (k0 + 0.2) / 8, sx * w * (k1 - 0.1) / 8
                za = b + 0.012 + 0.022 * math.sin(math.pi / 2 * (1 - (k0 + 0.2) / 8)) ** 0.6 + 0.0008
                zb = b + 0.012 + 0.022 * math.sin(math.pi / 2 * (1 - (k1 - 0.1) / 8)) ** 0.6 + 0.0008
                q = [bm.verts.new(p) for p in ((xa, v - 0.0015, za), (xb, v - 0.0015, zb), (xb, v + 0.0015, zb), (xa, v + 0.0015, za))]
                bm.faces.new(q if sx > 0 else list(reversed(q))).material_index = INK
    ob = finish('SM_Book_Open', bm, coll)
    mm.collider_box('COL_Book_Open', (-w - 0.004, -d / 2, 0), (w + 0.004, d / 2, 0.04), coll)
    return ob


def modules():
    return [('SM_Papers_Scatter_A', lambda c: build_papers('SM_Papers_Scatter_A', 3, c)),
            ('SM_Papers_Scatter_B', lambda c: build_papers('SM_Papers_Scatter_B', 11, c)),
            ('SM_Chair_Toppled', lambda c: build_chair_variant('SM_Chair_Toppled', c)),
            ('SM_Chair_Coat', lambda c: build_chair_variant('SM_Chair_Coat', c, coat=True)),
            ('SM_BookBundle_Tied_A', lambda c: build_bundle('SM_BookBundle_Tied_A', 5, c)),
            ('SM_BookBundle_Tied_B', lambda c: build_bundle('SM_BookBundle_Tied_B', 23, c, n=4,
                                                             sizes_from=((0.2, 0.26), (0.24, 0.31), (0.26, 0.34)))),
            ('SM_CandleStubs', build_stubs),
            ('SM_Book_Open', build_open_book)]


def names():
    return [n for n, _ in modules()]


def main(save_blend=True):
    mm.reset_scene()
    root = mm.collection('Dressing')
    out = {}
    for name, fn in modules():
        c = mm.collection(name, root)
        ob = fn(c)
        out[name] = {'tris': mm.tri_count(ob), 'dims': [round(v, 3) for v in ob.dimensions]}
    mm.export_tiled(names())
    for name in names():
        ob = bpy.data.objects[name]
        mm.bake_prop(ob, name, 512)
        mm.export_glb(ob.users_collection[0], name)
    if save_blend:
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_dressing.blend'))
    return out
