# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Volumes of works (art/books/BINDINGS.md; art/tools/bindings.py): the meshes a shelf of 1000 is
drawn from. Every volume of a work wears the work's binding layer (MeshRenderer.material
bind_<room>, variant = the work), so the meshes only differ by format and thickness.

  SM_Vol_<Format>_<T>     a codex body: boards, rounded spine, text block. Formats Duodecimo,
                          Octavo, Quarto, Folio; T = thickness class in mm (15 20 28 36 45 55).
                          About 90 triangles. Origin at the base centre, spine toward -Y (as the
                          SM_Book_* blanks). UVs into a binding layer: the spine strip is drawn for
                          the thickest class (bindings.SPINE_REF_M) and a thinner volume samples its
                          middle, so lettering never stretches; boards share one region; the text
                          block's fore-edge, head and tail share the edges region.
                          Sockets: SOCKET_Spine (the spine's crown at the base: numeral and band are
                          placed up the spine from here, at binding_variants.json numeral_at /
                          band_at x height), SOCKET_Band (band_at), SOCKET_Grip.
  SM_VolNumeral_<T>       the volume-number plate: a thin label curved to the spine's round, square,
                          clamp(0.8 T, 12, 26) mm. Origin at the spine's crown (place it at
                          SOCKET_Spine + numeral_at x height). Material bind_numerals_<scheme>.
  SM_VolBand_<T>          the stratum band strip, 0.9 T wide, 12 mm tall, same origin rule
                          (band_at). Material bind_bands. Its UV crops the band texture like the spine.

    import build_volumes as bv; bv.main()      # builds, exports glbs (models/ and tiled/), saves kit_volumes.blend
"""
import math
import os

import bmesh
import bpy
from mathutils import Vector

import mm_common as mm

FORMATS = {'Duodecimo': (0.17, 0.105), 'Octavo': (0.23, 0.15), 'Quarto': (0.30, 0.235), 'Folio': (0.42, 0.29)}
THICK = [0.015, 0.02, 0.028, 0.036, 0.045, 0.055]
SPINE_REF_M = 0.055
LW, LH = 128, 512
SPINE, BOARD, EDGES = (0, 64), (64, 112), (112, 128)   # as bindings.py: the spine half the layer (playtest 2026-11-27b)
R_SPINE = 0.004                      # the spine's round (one value for every format, so plates fit all)
BOARD_T, SQUARE = 0.003, 0.003
BAND_AT = 0.10
BAND_H = 0.020                       # the stratum band's height (design ruling, 2026-12-02: 20 mm, read from 2-3 m; was 12)


def reg(px0, px1):
    return (px0 / LW, 0.0, px1 / LW, 1.0)


def uv_in(region, fx, fy):
    x0, y0, x1, y1 = region
    return (x0 + fx * (x1 - x0), 1.0 - (y0 + fy * (y1 - y0)))


def clamp01(v):
    return min(max(v, 0.0), 1.0)


def placeholder_material():
    m = bpy.data.materials.get('MM_binding_placeholder') or bpy.data.materials.new('MM_binding_placeholder')
    m.use_nodes = True
    m.node_tree.nodes['Principled BSDF'].inputs['Base Color'].default_value = (0.35, 0.2, 0.12, 1)
    return m


def build_body(fmt, T, coll):
    H, Wd = FORMATS[fmt]
    b, s, r = BOARD_T, SQUARE, R_SPINE
    bm = bmesh.new()
    k = 4
    arc = [(-T / 2 + T * i / k, -Wd / 2 - r * math.sin(math.pi * i / k)) for i in range(k + 1)]
    A, F = (-T / 2, Wd / 2), (T / 2, Wd / 2)
    Fi, I1, I2, Ai = (T / 2 - b, Wd / 2), (T / 2 - b, -Wd / 2 + b), (-T / 2 + b, -Wd / 2 + b), (-T / 2 + b, Wd / 2)
    ring = [A] + arc + [F, Fi, I1, I2, Ai]
    lo = [bm.verts.new((x, y, 0.0)) for x, y in ring]
    hi = [bm.verts.new((x, y, H)) for x, y in ring]
    n = len(ring)
    roles = []
    for i in range(n):
        j = (i + 1) % n
        a, c = ring[i], ring[j]
        if a == I1 and c == I2:
            continue
        f = bm.faces.new((lo[i], lo[j], hi[j], hi[i]))
        role = 'back' if i == 0 else 'spine' if 1 <= i <= k else 'front' if a == arc[-1] else 'edge'
        roles.append((f, role))
    ia, i_arc0, i_arck, iF, iFi, iI1, iI2, iAi = 0, 1, 1 + k, k + 2, k + 3, k + 4, k + 5, k + 6
    for verts, flip in ((lo, True), (hi, False)):
        for idx in ((ia, i_arc0, iI2, iAi), tuple(range(i_arc0, i_arck + 1)) + (iI1, iI2), (i_arck, iF, iFi, iI1)):
            vs = [verts[t] for t in idx]
            roles.append((bm.faces.new(list(reversed(vs)) if not flip else vs), 'edge'))
    bx0, bx1 = -T / 2 + b, T / 2 - b
    by0, by1 = -Wd / 2 + b, Wd / 2 - s
    bz0, bz1 = s, H - s
    for f in mm.add_box(bm, (bx0, by0, bz0), (bx1, by1, bz1), skip=('-x', '+x', '-y')):
        roles.append((f, 'block'))
    bm.normal_update()
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    uvl = bm.loops.layers.uv.verify()
    sp, bd, ed = reg(*SPINE), reg(*BOARD), reg(*EDGES)
    half = 0.5 * T / SPINE_REF_M                        # the spine strip's middle this thickness samples
    for f, role in roles:
        for l in f.loops:
            x, y, z = l.vert.co
            if role == 'spine':
                uv = uv_in(sp, 0.5 - half + 2 * half * clamp01((x + T / 2) / T), 1 - z / H)
            elif role == 'back':
                uv = uv_in(bd, clamp01((Wd / 2 - y) / Wd), 1 - z / H)
            elif role == 'front':
                uv = uv_in(bd, clamp01((y + Wd / 2) / Wd), 1 - z / H)
            elif role == 'block':
                nrm = f.normal
                if nrm.y > 0.5:                              # fore-edge
                    uv = uv_in(ed, clamp01((x - bx0) / (bx1 - bx0)), 1 - (z - bz0) / (bz1 - bz0))
                else:                                        # head / tail
                    uv = uv_in(ed, clamp01((x - bx0) / (bx1 - bx0)), clamp01((y - by0) / (by1 - by0)))
            else:                                            # board edges, turn-ins: the board's plain margin
                uv = uv_in((BOARD[0] / LW, 0.0, (BOARD[0] + 4) / LW, 1.0), 0.5, 1 - z / H if abs(f.normal.z) < 0.5 else 0.5)
            l[uvl].uv = uv
    tmm = int(round(T * 1000))
    name = f'SM_Vol_{fmt}_{tmm}'
    ob = mm.new_object(name, bm, coll, [placeholder_material()])
    for p in ob.data.polygons:
        p.use_smooth = False
    mm.collider_box(f'COL_Vol_{fmt}_{tmm}', (-T / 2, -Wd / 2 - r, 0), (T / 2, Wd / 2, H), coll)
    mm.socket('SOCKET_Spine', (0, -Wd / 2 - r, 0), coll, note='the spine crown at the base: numeral / band go up from here')
    mm.socket('SOCKET_Band', (0, -Wd / 2 - r, BAND_AT * H), coll, holds=f'SM_VolBand_{tmm}')
    mm.socket('SOCKET_Grip', (0, 0, H * 0.6), coll, held=True)
    return ob


def curved_plate(name, T, w, h, coll, crop=False):
    """A thin plate following the spine's round, its outer face toward -Y; origin at the crown (x 0)."""
    bm = bmesh.new()
    n = 6
    th = 0.0006
    xs = [-w / 2 + w * i / n for i in range(n + 1)]
    # the spine's surface relative to its crown: y = -r (sin(pi (x + T/2) / T) - 1)
    ys = [R_SPINE * (1 - math.sin(math.pi * (x + T / 2) / T)) for x in xs]
    front = [[bm.verts.new((x, y - th, z)) for z in (-h / 2, h / 2)] for x, y in zip(xs, ys)]
    back = [[bm.verts.new((x, y, z)) for z in (-h / 2, h / 2)] for x, y in zip(xs, ys)]
    uvl = bm.loops.layers.uv.verify()
    fs = []
    for i in range(n):
        f = bm.faces.new((front[i][0], front[i + 1][0], front[i + 1][1], front[i][1]))
        fs.append(f)
    for side in ((front[0], back[0]), (front[-1], back[-1])):
        bm.faces.new((side[0][0], side[0][1], side[1][1], side[1][0]))
    for i in range(n):
        bm.faces.new((front[i][1], front[i + 1][1], back[i + 1][1], back[i][1]))
        bm.faces.new((front[i][0], back[i][0], back[i + 1][0], front[i + 1][0]))
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    span = (0.9 * T / SPINE_REF_M) if crop else 1.0         # the band texture is drawn for the widest spine
    for f in bm.faces:
        for l in f.loops:
            x, y, z = l.vert.co
            u = (x + w / 2) / w
            if crop:
                u = 0.5 - span / 2 + span * u
            l[uvl].uv = (u, (z + h / 2) / h)
    ob = mm.new_object(name, bm, coll, [placeholder_material()])
    for p in ob.data.polygons:
        p.use_smooth = False
    return ob


TABLET = (0.03, 0.14, 0.20)          # T, D, H: SM_Book_Tablet's size (game core seats the blank's size)
SCROLL = (0.032, 0.30, 0.03, 0.014)  # radius, body length, knob length, knob radius: SM_Book_Scroll's
TAG = (0.064, 0.024)                 # the sillybos: width, height


def build_tablet(coll):
    """SM_Vol_Tablet_30: a tablet standing on its long edge, the aisle edge (-Y) lettered like a spine, the faces on
    the board region, the top, bottom and back edge on the edges region. As the book convention: thickness X,
    depth Y (aisle edge -Y), height Z, origin at the base centre."""
    T, D, H = TABLET
    bm = bmesh.new()
    faces = mm.add_box(bm, (-T / 2, -D / 2, 0), (T / 2, D / 2, H))
    bm.normal_update()
    uvl = bm.loops.layers.uv.verify()
    sp, bd, ed = reg(*SPINE), reg(*BOARD), reg(*EDGES)
    half = 0.5 * T / SPINE_REF_M
    for f in bm.faces:
        n = f.normal
        for l in f.loops:
            x, y, z = l.vert.co
            if n.y < -0.5:                                   # the aisle edge: the label
                uv = uv_in(sp, 0.5 - half + 2 * half * clamp01((x + T / 2) / T), 1 - z / H)
            elif abs(n.x) > 0.5:                             # the faces: the writing surface
                uv = uv_in(bd, clamp01((y + D / 2) / D), 1 - z / H)
            elif n.y > 0.5:
                uv = uv_in(ed, clamp01((x + T / 2) / T), 1 - z / H)
            else:                                            # top and bottom
                uv = uv_in(ed, clamp01((x + T / 2) / T), clamp01((y + D / 2) / D))
            l[uvl].uv = uv
    ob = mm.new_object('SM_Vol_Tablet_30', bm, coll, [placeholder_material()])
    mm.collider_box('COL_Vol_Tablet_30', (-T / 2, -D / 2, 0), (T / 2, D / 2, H), coll)
    mm.socket('SOCKET_Spine', (0, -D / 2, 0), coll, note='the aisle edge at the base')
    mm.socket('SOCKET_Grip', (0, 0, H * 0.6), coll, held=True)
    return ob


def build_scroll(coll):
    """SM_Vol_Scroll_64: a roll lying along Y (end to the aisle, -Y), rollers' knobs at both ends, and a sillybos (the
    title tag) hanging from the aisle end, facing the aisle. The roll on the board region (round x length), its
    ends and knobs on the edges region, the tag on the spine strip: the tag's width runs down the strip (the
    painter letters a roll's word across it, bindings.paint for form s). Origin at the base centre."""
    R, L, KL, KR = SCROLL
    TW, TH = TAG
    bm = bmesh.new()
    uvl = bm.loops.layers.uv.verify()
    sp, bd, ed = reg(*SPINE), reg(*BOARD), reg(*EDGES)
    n = 12

    def ring(y, r):
        return [bm.verts.new((r * math.cos(2 * math.pi * i / n), y, R + r * math.sin(2 * math.pi * i / n))) for i in range(n)]

    def tube(a, b, region, ya, yb, span=1.0):
        for i in range(n):
            j = (i + 1) % n
            f = bm.faces.new((a[i], a[j], b[j], b[i]))
            for l, (ui, yy) in zip(f.loops, ((i, ya), (i + 1, ya), (i + 1, yb), (i, yb))):
                l[uvl].uv = uv_in(region, ui / n, clamp01((yy - ya) / (yb - ya)) * span)

    def cap(rg, outward):
        c = bm.verts.new((0, rg[0].co.y, R))
        for i in range(n):
            j = (i + 1) % n
            vs = (c, rg[j], rg[i]) if outward < 0 else (c, rg[i], rg[j])
            f = bm.faces.new(vs)
            for l in f.loops:
                x, y, z = l.vert.co
                l[uvl].uv = uv_in(ed, 0.5 + x / (2 * R), 0.5 + (z - R) / (2 * R))

    a, b = ring(-L / 2, R), ring(L / 2, R)
    tube(a, b, bd, -L / 2, L / 2)
    cap(a, -1)
    cap(b, +1)
    for s in (-1, 1):                                        # the roller's knobs
        k0, k1 = ring(s * L / 2, KR), ring(s * (L / 2 + KL), KR)
        tube(k0, k1, ed, s * L / 2, s * (L / 2 + KL)) if s > 0 else tube(k1, k0, ed, s * (L / 2 + KL), s * L / 2)
        cap(k1, s)
    # the sillybos: a thin tag hanging from the aisle knob, its face toward -Y; u across it runs down the spine strip
    y0 = -(L / 2 + KL) - 0.002
    zt = R + KR * 0.3
    tag = [bm.verts.new((x, y0, z)) for x, z in ((-TW / 2, zt - TH), (TW / 2, zt - TH), (TW / 2, zt), (-TW / 2, zt))]
    back = [bm.verts.new((v.co.x, y0 + 0.0008, v.co.z)) for v in tag]
    f = bm.faces.new(tag)
    w = 0.5 * TH / SPINE_REF_M                               # the tag's height samples the strip's middle, like a spine
    for l in f.loops:
        x, y, z = l.vert.co
        l[uvl].uv = uv_in(sp, 0.5 - w + 2 * w * clamp01((z - (zt - TH)) / TH), clamp01((x + TW / 2) / TW))   # letters' tops up
    fb = bm.faces.new(list(reversed(back)))
    for l in fb.loops:
        l[uvl].uv = uv_in(ed, 0.5, 0.5)
    bm.normal_update()
    bmesh.ops.recalc_face_normals(bm, faces=[ff for ff in bm.faces if ff is not f and ff is not fb])
    ob = mm.new_object('SM_Vol_Scroll_64', bm, coll, [placeholder_material()])
    for p in ob.data.polygons:
        p.use_smooth = False
    mm.collider_box('COL_Vol_Scroll_64', (-R, -(L / 2 + KL), 0), (R, L / 2 + KL, 2 * R), coll)
    mm.socket('SOCKET_Spine', (0, -(L / 2 + KL), 0), coll, note='the aisle end at the base')
    mm.socket('SOCKET_Grip', (0, 0, R), coll, held=True)
    return ob


NUMERAL_AT = 0.28                    # bindings.NUMERAL_AT: every numeral plate's centre, from the base


def build_merged(fmt, T, coll):
    """One renderer per volume (lighting's mm/book-scale, 2026-11-28; game core): SM_Vol_<F>_<T> with its band strip
    and numeral plate merged in, the region told by UV0's integer part: body U in [0,1), band U in [1,2) (drawn with
    bind_bands at MeshRenderer.variant2, the band state), numeral plate U in [2,3) (bind_numerals at variant3, the
    numeral cell; -1 draws the body's look). Each region stays inside its own unit square. bind_<room>.bmat names them:
    "regions": ["bind_bands", "bind_numerals"]. Written to models/vol_merged/ until the engine branch lands."""
    H, D = FORMATS[fmt]
    body = build_body(fmt, T, coll)
    me = body.data
    for loop_uv in me.uv_layers[0].data:                         # the body's U up to 1.0 would read as the band region
        loop_uv.uv = (loop_uv.uv[0] * 0.999, loop_uv.uv[1])
    tmm = int(round(T * 1000))
    r = R_SPINE
    w = min(max(0.8 * T, 0.012), 0.026)
    parts = [(curved_plate(f'_band_{tmm}', T, 0.9 * T, BAND_H, coll, crop=True), 1.0, BAND_AT),
             (curved_plate(f'_num_{tmm}', T, w, w, coll), 2.0, NUMERAL_AT)]
    spine = (0.0, -D / 2 - r)
    for ob, shift, at in parts:
        for loop_uv in ob.data.uv_layers[0].data:
            u, v = loop_uv.uv
            loop_uv.uv = (shift + 0.001 + 0.998 * min(max(u, 0.0), 1.0), 0.001 + 0.998 * min(max(v, 0.0), 1.0))
        ob.location = (spine[0], spine[1], at * H)
    bpy.context.view_layer.update()
    for ob, _, _ in parts:
        ob.data.transform(ob.matrix_world)
        ob.matrix_world.identity()
    with bpy.context.temp_override(active_object=body, selected_editable_objects=[body] + [p[0] for p in parts]):
        bpy.ops.object.join()
    body['regions'] = 'bind_bands bind_numerals'
    return body


def modules_merged():
    return [(f'SM_Vol_{fmt}_{int(round(t * 1000))}', (lambda fmt, t: lambda c: build_merged(fmt, t, c))(fmt, t))
            for fmt in FORMATS for t in THICK]


def main_merged():
    """The merged volumes into project/assets/models/vol_merged/ (not imported until the engine branch lands)."""
    mm.reset_scene()
    root = mm.collection('VolumesMerged')
    out = {}
    for name, fn in modules_merged():
        coll = mm.collection(name, root)
        ob = fn(coll)
        out[name] = mm.tri_count(ob)
        mm.export_glb(coll, name, subdir='vol_merged', reorder=False)
    return out


def modules():
    m = [(f'SM_Vol_{fmt}_{int(round(t * 1000))}', (lambda fmt, t: lambda c: build_body(fmt, t, c))(fmt, t))
         for fmt in FORMATS for t in THICK]
    m += [('SM_Vol_Tablet_30', build_tablet), ('SM_Vol_Scroll_64', build_scroll)]   # the name's number: its thickness (mm), as game core reads it
    for t in THICK:
        tmm = int(round(t * 1000))
        w = min(max(0.8 * t, 0.012), 0.026)
        m.append((f'SM_VolNumeral_{tmm}', (lambda t, w, tmm: lambda c: curved_plate(f'SM_VolNumeral_{tmm}', t, w, w, c))(t, w, tmm)))
        m.append((f'SM_VolBand_{tmm}', (lambda t, tmm: lambda c: curved_plate(f'SM_VolBand_{tmm}', t, 0.9 * t, BAND_H, c, crop=True))(t, tmm)))
    return m


def main(save_blend=True):
    mm.reset_scene()
    root = mm.collection('Volumes')
    out = {}
    for name, fn in modules():
        coll = mm.collection(name, root)
        ob = fn(coll)
        out[name] = mm.tri_count(ob)
        mm.export_glb(coll, name)
        mm.export_glb(coll, name, subdir='tiled', reorder=False)
    if save_blend:
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_volumes.blend'))
    return out
