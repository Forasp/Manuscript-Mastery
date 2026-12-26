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
        --legs W[,D]    the source is one leg frame (a trestle): the old piece keeps its top (everything above its leg
                        colliders), and a copy of the frame stands in each COL_*_Leg* box, W m long, its width across
                        the piece (D m of it, centred; the collider's whole depth if none); all baked as one set (SM_LibraryTable_4m: three trestles under the old top)
        --cut X0,X1,Z1  keep only the source's faces between X0 and X1 of its length and under Z1 of its height
                        (fractions): one end frame cut from a whole table, its top left behind
        --box W,D,H     a new box in place of the old one: W wide (about the old middle), D deep from the back, H tall from
                        the floor; the old colliders are clamped into it (SM_Carrel: lower side screens, so it never reads as a
                        bookcase); the sockets stay where they were
        --leather R,G,B a desk's writing surface (its up faces at the top of its COL_*Desk) in that leather colour: the grey
                        texels there take it, keeping their own light and shade (SM_Carrel: the reading chair's green)
        --widen         a stair: the treads (and the balustrades on their edges) spread across the whole width of the
                        COL_*Ramp collider, so nobody walks on air beside them; a model that tapers or sits off-centre
                        is straightened, and what stands outside the balustrades (newels, a curled first step) moves out
                        with them unscaled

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
LEGS, LEGD = ([float(v) for v in opt('--legs', '0').split(',')] + [0.0])[:2]
CUT = [float(v) for v in opt('--cut').split(',')] if opt('--cut') else None
WIDEN = '--widen' in argv
BOX = [float(v) for v in opt('--box').split(',')] if opt('--box') else None
LEATHER = [float(v) for v in opt('--leather').split(',')] if opt('--leather') else None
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


def slab(me, x0, x1):
    """A copy of mesh me cut to x0..x1 (bisected clean at both planes)."""
    m = me.copy(); bm = bmesh.new(); bm.from_mesh(m)
    g = bm.verts[:] + bm.edges[:] + bm.faces[:]
    r = bmesh.ops.bisect_plane(bm, geom=g, plane_co=(x0, 0, 0), plane_no=(1, 0, 0), clear_inner=True)
    g = bm.verts[:] + bm.edges[:] + bm.faces[:]
    bmesh.ops.bisect_plane(bm, geom=g, plane_co=(x1, 0, 0), plane_no=(1, 0, 0), clear_outer=True)
    bm.to_mesh(m); bm.free()
    return m


def into(ob, lo, hi):
    """Scale and move ob's mesh to fill the box lo..hi exactly."""
    a, b = box_of([ob])
    s = [(hi[i] - lo[i]) / max(b[i] - a[i], 1e-6) for i in range(3)]
    ob.data.transform(Matrix.Translation(-a))
    ob.data.transform(Matrix.Diagonal((s[0], s[1], s[2], 1.0)))
    ob.data.transform(Matrix.Translation(lo))
    ob.data.update()


def widen(ob, ramp):
    """Spread a stair's treads over the ramp collider's width: each tread's edges are measured (the verts within 35 cm of
    the ramp's slope, between a quarter and nine tenths of its run), fitted as straight lines along the run, and every
    vert moved so those lines land 2 cm outside the collider's sides; outside them, verts keep their distance."""
    ra, rb = box_of([ramp])
    run, rise = rb.y - ra.y, rb.z - ra.z
    vs = ob.data.vertices
    ys, l, r = [], [], []
    k = 0.25
    while k < 0.9:
        y0 = ra.y + run * k; z0 = ra.z + rise * k
        near = [v.co.x for v in vs if abs(v.co.y - y0) < 0.2 and abs(v.co.z - z0) < 0.35]
        if near:
            ys.append(y0); l.append(min(near)); r.append(max(near))
        k += 0.05
    def fit(xs):
        n = len(ys); my, mx = sum(ys) / n, sum(xs) / n
        sl = sum((y - my) * (x - mx) for y, x in zip(ys, xs)) / max(sum((y - my) ** 2 for y in ys), 1e-9)
        return lambda y: mx + sl * (min(max(y, ys[0]), ys[-1]) - my)
    fl, fr = fit(l), fit(r)
    ct, ht = (ra.x + rb.x) / 2, (rb.x - ra.x) / 2 + 0.02
    for v in vs:
        xl, xr = fl(v.co.y), fr(v.co.y); c, h = (xl + xr) / 2, (xr - xl) / 2
        d = v.co.x - c
        v.co.x = ct + (d * ht / h if abs(d) <= h else math.copysign(ht + abs(d) - h, d))
    ob.data.update()
    print('KIT_WIDEN', PIECE, {'treads_were': [round(fl(ys[0]), 3), round(fr(ys[0]), 3), round(fl(ys[-1]), 3), round(fr(ys[-1]), 3)],
                               'now': [round(ct - ht, 3), round(ct + ht, 3)], 'box_x': [round(c, 3) for c in (box_of([ob])[0].x, box_of([ob])[1].x)]}, flush=True)


def main():
    mm.reset_scene()
    coll = mm.collection(PIECE)
    old = load(kit_path(PIECE))
    keep = [o for o in old if o.name.startswith(('COL_', 'SOCKET_'))]
    vis = [o for o in old if o.type == 'MESH' and o not in keep and 'LOD' not in o.name]
    lo, hi = box_of(vis)
    if BOX:                                             # a new box: the colliders clamped into it, the sockets kept
        cx = (lo.x + hi.x) / 2
        lo, hi = Vector((cx - BOX[0] / 2, hi.y - BOX[1], lo.z)), Vector((cx + BOX[0] / 2, hi.y, lo.z + BOX[2]))
        for o in keep:
            if o.name.startswith('COL_') and o.type == 'MESH':
                for v in o.data.vertices:
                    w = o.matrix_world @ v.co
                    w = Vector((min(max(w.x, lo.x), hi.x), min(max(w.y, lo.y), hi.y), min(max(w.z, lo.z), hi.z)))
                    v.co = o.matrix_world.inverted() @ w
                o.data.update()
    glass = None
    for o in vis:                                       # the old glass, kept as a part of its own
        gi = [i for i, m in enumerate(o.data.materials) if m and 'glass' in m.name.lower()]
        if gi:
            g = o.copy(); g.data = o.data.copy(); bpy.context.scene.collection.objects.link(g)
            bm = bmesh.new(); bm.from_mesh(g.data)
            bmesh.ops.delete(bm, geom=[f for f in bm.faces if f.material_index not in gi], context='FACES')
            bm.to_mesh(g.data); bm.free()
            glass = g if glass is None else glass
    top = None
    if LEGS:                                            # the old top and apron: every face above the legs' colliders
        ltop = max(box_of([o])[1].z for o in keep if 'Leg' in o.name)
        top = []                                        # each old part with its own materials
        for o in vis:
            me = o.data.copy(); me.transform(o.matrix_world)
            bm = bmesh.new(); bm.from_mesh(me)
            bmesh.ops.delete(bm, geom=[f for f in bm.faces if min(v.co.z for v in f.verts) < ltop - 0.005], context='FACES')
            bm.to_mesh(me); bm.free()
            if me.polygons:
                t = bpy.data.objects.new('_OldTop', me); bpy.context.scene.collection.objects.link(t); top.append(t)
            else:
                bpy.data.meshes.remove(me)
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
        if SECTION:                                     # one section of the sibling, rebuilt to this length from whole bays
            a, b = box_of([low]); w = (b.x - a.x) / SECTION
            sec = slab(low.data, a.x - 1, a.x + w)
            # the balusters: clusters of vertices across the section's middle height, split by gaps (the end posts are
            # the first and last); bays are cut halfway between, so each bay holds one whole baluster, never scaled
            z0, z1 = a.z + (b.z - a.z) * 0.4, a.z + (b.z - a.z) * 0.6
            cov = set()                                     # 5 mm columns any face covers across the band
            for pg in sec.polygons:
                vz = [sec.vertices[i].co.z for i in pg.vertices]
                if max(vz) > z0 and min(vz) < z1:
                    vx = [sec.vertices[i].co.x for i in pg.vertices]
                    cov.update(range(int(min(vx) // 0.005), int(max(vx) // 0.005) + 1))
            groups = []
            for c in sorted(cov):
                if groups and c - groups[-1][1] <= 4:           # gaps under 2 cm are one piece
                    groups[-1][1] = c
                else:
                    groups.append([c, c])
            groups = [[g0 * 0.005, (g1 + 1) * 0.005] for g0, g1 in groups]
            cuts = [(groups[i][1] + groups[i + 1][0]) / 2 for i in range(len(groups) - 1)]
            left, right = cuts[0] - a.x, (a.x + w) - cuts[-1]
            mid = len(cuts) // 2
            bay = cuts[mid] - cuts[mid - 1]
            L = hi.x - lo.x
            n = max(1, round((L - left - right) / bay))
            f = (L - left - right) / (n * bay)               # the bays' small stretch to land the length exactly
            parts = [(slab(sec, a.x - 1, cuts[0]), 0.0, 1.0)]
            x = left
            for k in range(n):
                parts.append((slab(sec, cuts[mid - 1], cuts[mid]), x - (cuts[mid - 1] - a.x), f)); x += bay * f
            parts.append((slab(sec, cuts[-1], a.x + w + 1), x - (cuts[-1] - a.x), 1.0))
            bm = bmesh.new()
            for me, dx, sx in parts:
                if sx != 1.0:
                    x0 = a.x + dx + (cuts[mid - 1] - a.x)
                    me.transform(Matrix.Translation((-(a.x + (cuts[mid - 1] - a.x)), 0, 0)))
                    me.transform(Matrix.Diagonal((sx, 1, 1, 1)))
                    me.transform(Matrix.Translation((x0, 0, 0)))
                else:
                    me.transform(Matrix.Translation((dx, 0, 0)))
                bm.from_mesh(me); bpy.data.meshes.remove(me)
            bm.to_mesh(low.data); bm.free(); bpy.data.meshes.remove(sec)
            print('KIT_BAYS', PIECE, {'balusters': len(groups) - 2, 'bay': round(bay, 3), 'ends': [round(left, 3), round(right, 3)],
                                      'bays': n, 'stretch': round(f, 3)}, flush=True)
        if MIRROR:
            low.data.transform(Matrix.Diagonal((-1, 1, 1, 1))); low.data.flip_normals()
        into(low, lo, hi)
    else:
        src = F.import_src()
        F.orient(src)
        weld(src)
        if CUT:                                         # one part of the source: a frame cut out of a whole piece
            a, b = box_of([src]); bm = bmesh.new(); bm.from_mesh(src.data)
            x0, x1, z1 = a.x + (b.x - a.x) * CUT[0], a.x + (b.x - a.x) * CUT[1], a.z + (b.z - a.z) * CUT[2]
            bmesh.ops.delete(bm, geom=[f for f in bm.faces if not all(x0 <= v.co.x <= x1 and v.co.z <= z1 for v in f.verts)],
                             context='FACES')
            bm.to_mesh(src.data); bm.free()
        if LEGS:                                        # a frame in each leg's box, turned so its width runs across
            if not CUT:                                 # a lone frame's width is its length; one cut from a table is across already
                src.data.transform(Matrix.Rotation(math.pi / 2, 4, 'Z'))
            parts = []
            for c in sorted((o for o in keep if 'Leg' in o.name), key=lambda o: box_of([o])[0].x):
                a, b = box_of([c]); m = (a.x + b.x) / 2
                if LEGD:
                    my = (a.y + b.y) / 2; a, b = Vector((a.x, my - LEGD / 2, a.z)), Vector((b.x, my + LEGD / 2, b.z))
                g = src.copy(); g.data = src.data.copy(); bpy.context.scene.collection.objects.link(g)
                into(g, Vector((m - LEGS / 2, a.y, lo.z)), Vector((m + LEGS / 2, b.y, b.z)))
                parts.append(g)
            bpy.ops.object.select_all(action='DESELECT')
            for g in parts + top:
                g.select_set(True)
            bpy.data.objects.remove(src, do_unlink=True)
            bpy.context.view_layer.objects.active = parts[0]
            bpy.ops.object.join()
            src = parts[0]
        elif TILE > 1:                                    # N sections end to end along x
            a, b = box_of([src]); w = b.x - a.x
            bm = bmesh.new(); bm.from_mesh(src.data); geom = bm.verts[:] + bm.edges[:] + bm.faces[:]
            for k in range(1, TILE):
                d = bmesh.ops.duplicate(bm, geom=geom)
                bmesh.ops.translate(bm, verts=[g for g in d['geom'] if isinstance(g, bmesh.types.BMVert)], vec=(w * k, 0, 0))
            bm.to_mesh(src.data); bm.free()
        if not LEGS:
            into(src, lo, hi)
        if WIDEN:
            widen(src, next(o for o in keep if o.name.startswith('COL_') and 'Ramp' in o.name))
        low = src.copy(); low.data = src.data.copy(); bpy.context.scene.collection.objects.link(low)
        F.decimate(low, TRIS)
        low.data.materials.clear(); low.data.materials.append(bpy.data.materials.new('_ShellSlot'))
        for p in low.data.polygons:
            p.material_index = 0
        F.bake_from(src, low, PIECE)
        if GRADE != [1.0, 1.0]:                         # the palette: saturation and value scaled, the hue kept
            import colorsys
            import numpy as np
            im = bpy.data.images[f'{PIECE}_basecolor']   # (the bake's; the source's own image ends the same way)
            a = np.empty(len(im.pixels), np.float32); im.pixels.foreach_get(a); a = a.reshape(-1, 4)
            mx, mn = a[:, :3].max(1), a[:, :3].min(1); g = (mx + mn) / 2
            a[:, :3] = (g[:, None] + (a[:, :3] - g[:, None]) * GRADE[0]) * GRADE[1]
            im.pixels.foreach_set(a.clip(0, 1).ravel()); im.update(); im.save()
        if LEATHER:
            import numpy as np
            dz = max(box_of([o])[1].z for o in keep if o.name.startswith('COL_') and 'Desk' in o.name)
            polys = {p.index for p in low.data.polygons if p.normal.z > 0.95 and abs(p.center.z - dz) < 0.03}
            im, om = bpy.data.images[f'{PIECE}_basecolor'], bpy.data.images[f'{PIECE}_orm']   # (the bake's, not the source's)
            n = im.size[0]
            mask = F.raster_mask(low, n, polys)
            a = np.empty(len(im.pixels), np.float32); im.pixels.foreach_get(a); a = a.reshape(n, n, 4)
            o = np.empty(len(om.pixels), np.float32); om.pixels.foreach_get(o); o = o.reshape(n, n, 4)
            rgb = a[..., :3]                            # (the bake's float pixels are linear: the grey is judged against its own
            mx = rgb.max(-1)                            #  brightness, the colour given in display terms is made linear)
            grey = mask & (mx > 0.004) & ((mx - rgb.min(-1)) < 0.25 * mx)
            # the face raster stops short of the leather's own edge texels (a pale grey rim, widest at the right end, and the
            # gutter beyond it): grow out from the leather through grey texels, stopping at the wood, which is red
            cand = (mx > 0.004) & ((mx - rgb.min(-1)) < 0.3 * mx)
            for _ in range(16 if grey.any() else 0):
                g = grey.copy()
                g[1:] |= grey[:-1]; g[:-1] |= grey[1:]; g[:, 1:] |= grey[:, :-1]; g[:, :-1] |= grey[:, 1:]
                grey = g & cand
            if grey.any():
                lum = rgb[grey].mean(-1)
                lin = np.array(LEATHER) ** 2.2
                rel = np.clip(lum / np.median(lum[mask[grey]] if mask[grey].any() else lum), 0.6, 1.3)   # (the rim is paler)
                rgb[grey] = np.clip(lin[None, :] * rel[:, None], 0, 1)
                a[..., :3] = rgb
                im.pixels.foreach_set(a.ravel()); im.update(); im.save()
                o[grey, 1] = 0.6                        # leather, not a polished top: matt enough not to mirror the room
                om.pixels.foreach_set(o.ravel()); om.update(); om.save()
            print('KIT_LEATHER', PIECE, {'faces': len(polys), 'mask': int(mask.sum()), 'texels': int(grey.sum()), 'desk_z': round(dz, 3)}, flush=True)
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
        # the corners between an arch and the wall's square opening: wooden spandrels, part of the frame (the lancet walls'
        # holes are rectangles), just in front of the glass, their wood taken from the nearest point of the frame's own map
        spans = [(z, gx0, x0, x1, gx1) for z, x0, x1 in rows if x0 - gx0 > 0.08 or gx1 - x1 > 0.08]
        if spans:
            from mathutils.kdtree import KDTree
            uvl = low.data.uv_layers.active.data
            kd = KDTree(len(low.data.loops))
            for li, lp in enumerate(low.data.loops):
                kd.insert(low.data.vertices[lp.vertex_index].co, li)
            kd.balance()
            bm = bmesh.new(); bm.from_mesh(low.data); uv = bm.loops.layers.uv.active
            sy = gyy - 0.003
            zs = sorted(set(z for z, *_ in rows)); top = zs[-1] + dz
            for side in (0, 1):
                prev = None
                for z, a0, x0, x1, a1 in spans + [(top, gx0, (gx0 + gx1) / 2, (gx0 + gx1) / 2, gx1)]:
                    xa, xb = (a0, x0 + 0.06) if side == 0 else (x1 - 0.06, a1)
                    cur = (bm.verts.new((xa, sy, z)), bm.verts.new((xb, sy, z)))
                    if prev and prev[2] == z - dz or (prev and abs(prev[2] - (z - dz)) < 1e-4):
                        f = bm.faces.new((prev[0], prev[1], cur[1], cur[0]) if side == 0 else (prev[1], prev[0], cur[0], cur[1]))
                        f.material_index = 0
                        for lp in f.loops:
                            lp[uv].uv = uvl[kd.find(lp.vert.co)[1]].uv
                    prev = (cur[0], cur[1], z)
            bm.to_mesh(low.data); bm.free()
            print('KIT_SPANDREL', PIECE, len(spans), 'rows', flush=True)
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
