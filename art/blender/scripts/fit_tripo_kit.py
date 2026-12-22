# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""A house kit piece remodelled from a Tripo model, in place of the Blender-built one (2026-12-22).

    blender -b --factory-startup -P art/blender/scripts/fit_tripo_kit.py -- <src.glb> <Piece> [options]
        --tris N        triangle budget (default 3000)
        --tile N        the source is one of N equal sections along x (a railing: a 1 m section, 4 for SM_Railing_4m)
        --mirror        mirror the result in x (a left door leaf from a right one)
        --from <Piece>  no bake: reuse <Piece>'s fitted mesh and maps, re-fitted to this piece's box (one texture set for
                        a family: SM_Window_W2 from SM_Window_W4, SM_PortalDoor_Leaf_L from _R)
        --section N     with --from: cut the sibling into N equal sections along x and lay as many as fit this
                        piece's length (a railing family from one section, one texture set)
        --grade S,V     bring the colour into the house palette: saturation x S, value x V (Tripo's reds run hot)
        --flip / --rot90  turn the source further, as fit_tripo_bookcase.py's

The old piece (project/assets/models[/tiled]/<Piece>.glb) is the contract: its box, its colliders (COL_*), its sockets
(SOCKET_*) and any glass it has (faces of a material named *glass*) are kept as they are, so the scene, the doors' hinges
and the windows' light need no change. The Tripo model (front +X, turned to face -Y as the kit does) is scaled to fill
the old box exactly, its seams welded before it is simplified (no torn slits), re-UVed and baked to one 1024 set
(basecolor / normal / ORM, no AO; fit_tripo_bookcase.bake_from). Writes the piece back over the old .glb, and its bake
to art/textures/baked/<Piece>_*. A window frame model should have open panes: the old glass sits in them."""
import math
import os
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mm_common as mm               # noqa: E402

argv = sys.argv[sys.argv.index('--') + 1:]
SRC, PIECE = argv[0], argv[1]
opt = lambda k, d=None: argv[argv.index(k) + 1] if k in argv else d
TRIS = int(opt('--tris', 3000))
TILE = int(opt('--tile', 1))
MIRROR = '--mirror' in argv
FROM = opt('--from')
SECTION = int(opt('--section', '0'))
GRADE = [float(v) for v in opt('--grade', '1,1').split(',')]
sys.argv = [sys.argv[0], '--', SRC, PIECE] + [a for a in ('--flip', '--rot90') if a in argv]
import fit_tripo_bookcase as F       # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
MODELS = os.path.join(ROOT, 'project', 'assets', 'models')


def kit_path(name):
    for d in (os.path.join(MODELS, 'tiled'), MODELS):
        p = os.path.join(d, name + '.glb')
        if os.path.exists(p):
            return p
    raise SystemExit(f'{name}: no kit piece to remodel')


def load(path):
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=path)
    new = [o for o in bpy.data.objects if o not in before]
    bpy.context.view_layer.update()
    for o in new:
        if o.type == 'MESH':
            o.data.transform(o.matrix_world)
        mw = o.matrix_world.copy(); o.parent = None; o.matrix_world = mw
        if o.type == 'MESH':
            o.matrix_world = Matrix()
    return new


def box_of(obs):
    vs = [o.matrix_world @ v.co for o in obs for v in o.data.vertices]
    return Vector([min(v[i] for v in vs) for i in range(3)]), Vector([max(v[i] for v in vs) for i in range(3)])


def weld(ob):
    bm = bmesh.new(); bm.from_mesh(ob.data)
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-5)
    bmesh.ops.dissolve_degenerate(bm, edges=bm.edges[:], dist=1e-6)
    bm.to_mesh(ob.data); bm.free()
    if ob.data.has_custom_normals:
        bpy.context.view_layer.objects.active = ob
        bpy.ops.mesh.customdata_custom_splitnormals_clear()


def into(ob, lo, hi):
    """Scale and move ob's mesh to fill the box lo..hi exactly."""
    a, b = box_of([ob])
    s = [(hi[i] - lo[i]) / max(b[i] - a[i], 1e-6) for i in range(3)]
    ob.data.transform(Matrix.Translation(-a))
    ob.data.transform(Matrix.Diagonal((s[0], s[1], s[2], 1.0)))
    ob.data.transform(Matrix.Translation(lo))
    ob.data.update()


def main():
    mm.reset_scene()
    coll = mm.collection(PIECE)
    old = load(kit_path(PIECE))
    keep = [o for o in old if o.name.startswith(('COL_', 'SOCKET_'))]
    vis = [o for o in old if o.type == 'MESH' and o not in keep and 'LOD' not in o.name]
    lo, hi = box_of(vis)
    glass = None
    for o in vis:                                       # the old glass, kept as a part of its own
        gi = [i for i, m in enumerate(o.data.materials) if m and 'glass' in m.name.lower()]
        if gi:
            g = o.copy(); g.data = o.data.copy(); bpy.context.scene.collection.objects.link(g)
            bm = bmesh.new(); bm.from_mesh(g.data)
            bmesh.ops.delete(bm, geom=[f for f in bm.faces if f.material_index not in gi], context='FACES')
            bm.to_mesh(g.data); bm.free()
            glass = g if glass is None else glass
    for o in vis:
        bpy.data.objects.remove(o, do_unlink=True)
    for o in keep:
        for c in list(o.users_collection):
            c.objects.unlink(o)
        coll.objects.link(o)
    if FROM:                                            # one texture set for a family: the fitted sibling, re-fitted
        sib = [o for o in load(kit_path(FROM)) if o.type == 'MESH' and not o.name.startswith(('COL_', 'SOCKET_'))
               and 'LOD' not in o.name]
        low = sib[0]
        for o in sib[1:]:
            bpy.data.objects.remove(o, do_unlink=True)
        gi = [i for i, m in enumerate(low.data.materials) if m and 'glass' in m.name.lower()]
        if gi:                                          # its own glass stays this piece's; the sibling's goes
            bm = bmesh.new(); bm.from_mesh(low.data)
            bmesh.ops.delete(bm, geom=[f for f in bm.faces if f.material_index in gi], context='FACES')
            bm.to_mesh(low.data); bm.free()
            for i in sorted(gi, reverse=True):
                low.data.materials.pop(index=i)
        if SECTION:                                     # one section of the sibling, repeated to this length
            a, b = box_of([low]); w = (b.x - a.x) / SECTION
            bm = bmesh.new(); bm.from_mesh(low.data)
            bmesh.ops.delete(bm, geom=[f for f in bm.faces if f.calc_center_median().x > a.x + w], context='FACES')
            n = max(1, round((hi.x - lo.x) / w)); geom = bm.verts[:] + bm.edges[:] + bm.faces[:]
            for k in range(1, n):
                d = bmesh.ops.duplicate(bm, geom=geom)
                bmesh.ops.translate(bm, verts=[g for g in d['geom'] if isinstance(g, bmesh.types.BMVert)], vec=(w * k, 0, 0))
            bm.to_mesh(low.data); bm.free()
        if MIRROR:
            low.data.transform(Matrix.Diagonal((-1, 1, 1, 1))); low.data.flip_normals()
        into(low, lo, hi)
    else:
        src = F.import_src()
        F.orient(src)
        weld(src)
        if TILE > 1:                                    # N sections end to end along x
            a, b = box_of([src]); w = b.x - a.x
            bm = bmesh.new(); bm.from_mesh(src.data); geom = bm.verts[:] + bm.edges[:] + bm.faces[:]
            for k in range(1, TILE):
                d = bmesh.ops.duplicate(bm, geom=geom)
                bmesh.ops.translate(bm, verts=[g for g in d['geom'] if isinstance(g, bmesh.types.BMVert)], vec=(w * k, 0, 0))
            bm.to_mesh(src.data); bm.free()
        into(src, lo, hi)
        low = src.copy(); low.data = src.data.copy(); bpy.context.scene.collection.objects.link(low)
        F.decimate(low, TRIS)
        low.data.materials.clear(); low.data.materials.append(bpy.data.materials.new('_ShellSlot'))
        for p in low.data.polygons:
            p.material_index = 0
        F.bake_from(src, low, PIECE)
        if GRADE != [1.0, 1.0]:                         # the palette: saturation and value scaled, the hue kept
            import colorsys
            import numpy as np
            im = next(i for i in bpy.data.images if i.name.endswith('_basecolor'))
            a = np.empty(len(im.pixels), np.float32); im.pixels.foreach_get(a); a = a.reshape(-1, 4)
            mx, mn = a[:, :3].max(1), a[:, :3].min(1); g = (mx + mn) / 2
            a[:, :3] = (g[:, None] + (a[:, :3] - g[:, None]) * GRADE[0]) * GRADE[1]
            im.pixels.foreach_set(a.clip(0, 1).ravel()); im.update(); im.save()
        bpy.data.objects.remove(src, do_unlink=True)
        if MIRROR:
            low.data.transform(Matrix.Diagonal((-1, 1, 1, 1))); low.data.flip_normals()
            c = (lo.x + hi.x) / 2; low.data.transform(Matrix.Translation((2 * c, 0, 0)))
    low.name = low.data.name = PIECE
    for c in list(low.users_collection):
        c.objects.unlink(low)
    coll.objects.link(low)
    for p in low.data.polygons:
        p.use_smooth = True
    if glass is not None:                               # the glass joins as its own material (a part of its own), moved to
        gy = max(v.co.y for v in glass.data.vertices)   # the frame's back, the outside face, so it never hides the new
        glass.data.transform(Matrix.Translation((0, hi.y - 0.004 - gy, 0)))      # model's bars (it stood mid-depth)
        # the glass cut to the new frame's outline (a lancet's pointed top: the old glass was a rectangle): rebuilt as a
        # strip of rows, each as wide as the frame is at that height, less a 6 cm lap
        gv = [v.co for v in glass.data.vertices]
        gx0, gx1 = min(v.x for v in gv), max(v.x for v in gv); gz0, gz1 = min(v.z for v in gv), max(v.z for v in gv)
        gyy = gv[0].y; dz = 0.03; bins = {}
        for v in low.data.vertices:
            k = int((v.co.z - gz0) // dz); x0, x1 = bins.get(k, (1e9, -1e9)); bins[k] = (min(x0, v.co.x), max(x1, v.co.x))
        rows = []
        z = gz0
        while z < gz1 + 1e-6:
            k = int((min(z, gz1 - 1e-4) - gz0) // dz)       # the frame's extent over +-12 cm (sparse rows read narrow)
            ex = [bins[j] for j in range(k - 4, k + 5) if j in bins]
            x0, x1 = (min(e[0] for e in ex), max(e[1] for e in ex)) if ex else (gx0, gx1)
            x0, x1 = max(gx0, x0 + 0.06), min(gx1, x1 - 0.06)
            if x1 > x0:
                rows.append((z, x0, x1))
            z += dz
        bm = bmesh.new()
        prev = None
        for z, x0, x1 in rows:
            cur = (bm.verts.new((x0, gyy, z)), bm.verts.new((x1, gyy, z)))
            if prev:
                bm.faces.new((prev[0], prev[1], cur[1], cur[0]))
            prev = cur
        bm.to_mesh(glass.data); bm.free()
        gm = next(i for i, m in enumerate(glass.data.materials) if m and 'glass' in m.name.lower())
        for p in glass.data.polygons:                   # (the copy keeps every material of its old mesh: the glass's index)
            p.material_index = gm
        for c in list(glass.users_collection):
            c.objects.unlink(glass)
        coll.objects.link(glass)
        bpy.ops.object.select_all(action='DESELECT'); low.select_set(True); glass.select_set(True)
        bpy.context.view_layer.objects.active = low
        bpy.ops.object.join()
    out = mm.export_glb(coll, PIECE, subdir='tiled' if os.sep + 'tiled' + os.sep in kit_path(PIECE) else None)
    a, b = box_of([low])
    print('KIT_FIT', PIECE, {'tris': mm.tri_count(low), 'box': [round(b[i] - a[i], 3) for i in range(3)],
                             'kept': sorted(o.name for o in keep), 'glass': glass is not None, 'glb': out}, flush=True)


main()
