# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Severed strays: the marks ON a cursed volume (docs/art-pipeline.md section 4m, design ruling 2026-11-27: a mark on the
book, a fixed mark where it rests (art/tools/stray_marks.py, engine Decals), an ambient spark or flake; nothing
at rest behaves).

One mesh per curse, format and thickness class, fitted to SM_Vol_<Format>_<T> (build_volumes.py) and sharing
its origin (the base centre, spine toward -Y): place it at the SAME transform as the volume's body.

  SM_VolEmber_<Format>_<T>     hot (Ash): the head and fore-edge charred, a steady ember hairline at their rim
  SM_VolLead_<Format>_<T>      immovable (Lead): lead corner caps on both boards, lead strips down the joints
  SM_VolRime_<Format>_<T>      recursive (Loop): frost on the board corners and heads, an empty black silk stub
  SM_VolCompass_<Format>_<T>   possession (Lodestone): a brass compass-rose plate on the front board, faintly lit

Flat materials only (no bake, no texture): the engine's importer keeps base colour, roughness, metal and the
emissive colour and strength. Exports to project/assets/models/strays/.
    import build_strays as bs; bs.main()
"""
import math
import os
import random

import bmesh
import bpy
from mathutils import Vector

import mm_common as mm
from build_volumes import FORMATS, THICK, R_SPINE, BOARD_T, SQUARE

OUT = os.path.join(os.path.dirname(mm.ART), 'project', 'assets', 'models', 'strays')
PROUD = 0.0006                                  # how far a piece stands off the surface it lies on


def flat(name, hexc, rough=0.7, metal=0.0, emit=None, strength=1.0):
    m = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    m.use_nodes = True
    b = m.node_tree.nodes['Principled BSDF']
    b.inputs['Base Color'].default_value = (*mm.srgb_to_linear(hexc), 1)
    b.inputs['Roughness'].default_value = rough
    b.inputs['Metallic'].default_value = metal
    if emit:
        b.inputs['Emission Color'].default_value = (*mm.srgb_to_linear(emit), 1)
        b.inputs['Emission Strength'].default_value = strength
    else:
        b.inputs['Emission Strength'].default_value = 0.0
    return m


def mats():
    return {'char': flat('MM_stray_char', '#17100C', 0.95),
            'ember': flat('MM_stray_ember', '#3A1206', 0.9, emit='#FF5A1F', strength=2.2),
            'lead': flat('MM_stray_lead', '#6B6E72', 0.55, 0.7),
            'rime': flat('MM_stray_rime', '#CDD9E3', 0.5),
            'silk': flat('MM_stray_silk', '#141116', 0.35),
            'brass': flat('MM_stray_brass', '#B8924A', 0.32, 0.9, emit='#E8C872', strength=0.12),
            'brass_dark': flat('MM_stray_brass_dark', '#5C4622', 0.5, 0.8)}


# --------------------------------------------------------------- helpers --
def poly_on_plane(bm, pts2, to3, mi):
    """A filled polygon from 2D points (in order) mapped to 3D by to3(u, v); one face, triangulated later."""
    vs = [bm.verts.new(to3(u, v)) for u, v in pts2]
    f = bm.faces.new(vs)
    f.material_index = mi
    return f


def slab(bm, pts2, to3, normal, depth, mi):
    """A thin prism: the polygon on the plane, extruded `depth` along `normal` (outward)."""
    lo = [bm.verts.new(to3(u, v)) for u, v in pts2]
    hi = [bm.verts.new(Vector(to3(u, v)) + normal * depth) for u, v in pts2]
    n = len(pts2)
    faces = [bm.faces.new(hi), bm.faces.new(list(reversed(lo)))]
    for i in range(n):
        j = (i + 1) % n
        faces.append(bm.faces.new((lo[i], lo[j], hi[j], hi[i])))
    for f in faces:
        f.material_index = mi
    return faces


def ragged(rng, pts, amp):
    """Jitter a polyline's points (2D) by up to amp."""
    return [(u + rng.uniform(-amp, amp), v + rng.uniform(-amp, amp)) for u, v in pts]


def strip(bm, path, width, to3, normal, mi, depth=0.0004):
    """A thin band along a 2D path (its own little quads), lifted along normal."""
    for (u0, v0), (u1, v1) in zip(path, path[1:]):
        du, dv = u1 - u0, v1 - v0
        L = math.hypot(du, dv) or 1e-6
        nu, nv = -dv / L * width / 2, du / L * width / 2
        quad = [(u0 - nu, v0 - nv), (u1 - nu, v1 - nv), (u1 + nu, v1 + nv), (u0 + nu, v0 + nv)]
        slab(bm, quad, to3, normal, depth, mi)


def text_block(fmt, T):
    H, Wd = FORMATS[fmt]
    b, s = BOARD_T, SQUARE
    return dict(H=H, Wd=Wd, bx0=-T / 2 + b, bx1=T / 2 - b, by0=-Wd / 2 + b, by1=Wd / 2 - s, bz0=s, bz1=H - s)


# ---------------------------------------------------------------- pieces --
def ember(fmt, T, M, rng):
    """hot: the fore-edge and the head charred (proud of the text block), a jagged ember hairline at their rims."""
    t = text_block(fmt, T)
    bm = bmesh.new()
    fy = t['by1'] + PROUD                       # the fore-edge face (normal +Y): u = x, v = z
    to_fore = lambda u, v: (u, fy, v)
    xs, zs = (t['bx0'], t['bx1']), (t['bz0'], t['bz1'])
    poly_on_plane(bm, [(xs[0], zs[0]), (xs[1], zs[0]), (xs[1], zs[1]), (xs[0], zs[1])], to_fore, 0)
    hz = t['bz1'] + PROUD                       # the head (normal +Z): u = x, v = y
    to_head = lambda u, v: (u, v, hz)
    poly_on_plane(bm, [(xs[0], t['by0'] + 0.004), (xs[1], t['by0'] + 0.004), (xs[1], t['by1']), (xs[0], t['by1'])], to_head, 0)
    w = 0.0011
    inset = 0.0012
    n_z = max(6, int((zs[1] - zs[0]) / 0.012))
    for x in (xs[0] + inset, xs[1] - inset):    # the fore-edge's two long rims (the boards' sides), smouldering
        path = [(x, zs[0] + (zs[1] - zs[0]) * i / n_z) for i in range(n_z + 1)]
        strip(bm, ragged(rng, path, 0.0005), w, lambda u, v: (u, fy + 0.0002, v), Vector((0, 1, 0)), 1)
    n_x = max(2, int((xs[1] - xs[0]) / 0.006))
    for z in (zs[1] - inset,):                   # across the fore-edge at the head
        path = [(xs[0] + (xs[1] - xs[0]) * i / n_x, z) for i in range(n_x + 1)]
        strip(bm, ragged(rng, path, 0.0004), w, lambda u, v: (u, fy + 0.0002, v), Vector((0, 1, 0)), 1)
    n_y = max(6, int((t['by1'] - t['by0']) / 0.012))
    for x in (xs[0] + inset, xs[1] - inset):    # along the head's two rims
        path = [(x, t['by0'] + 0.006 + (t['by1'] - t['by0'] - 0.006) * i / n_y) for i in range(n_y + 1)]
        strip(bm, ragged(rng, path, 0.0005), w, lambda u, v: (u, v, hz + 0.0002), Vector((0, 0, 1)), 1)
    return bm, [M['char'], M['ember']]


def lead(fmt, T, M, rng):
    """immovable: lead caps over the four fore-edge corners of each board, a lead strip down each joint."""
    H, Wd = FORMATS[fmt]
    bm = bmesh.new()
    leg = min(0.035, 0.16 * Wd)
    for sx in (-1, 1):
        x = sx * (T / 2 + PROUD)
        nrm = Vector((sx, 0, 0))
        to3 = lambda u, v, x=x: (x, u, v)       # u = y, v = z on the board's outer face
        for zc, dz in ((0.0, 1), (H, -1)):       # the cap: a triangle at the fore-edge corner
            tri = [(Wd / 2 + 0.0008, zc - dz * 0.0008), (Wd / 2 + 0.0008, zc + dz * leg), (Wd / 2 - leg, zc - dz * 0.0008)]
            if dz < 0:
                tri = list(reversed(tri))
            if sx < 0:
                tri = list(reversed(tri))
            slab(bm, tri, to3, nrm, 0.0009, 0)
        # the joint strip: 6 mm of lead along the spine side of the board, full height
        y0 = -Wd / 2 + 0.001
        rect = [(y0, -0.0005), (y0 + 0.006, -0.0005), (y0 + 0.006, H + 0.0005), (y0, H + 0.0005)]
        if sx < 0:
            rect = list(reversed(rect))
        slab(bm, rect, to3, nrm, 0.0007, 0)
    # the caps wrap the fore-edge: a lead lip over the boards' edges at each corner (on the +Y face)
    for zc, dz in ((0.0, 1), (H, -1)):
        for sx in (-1, 1):
            xa, xb = sx * (T / 2 - BOARD_T), sx * (T / 2 + 0.0015)
            rect = [(min(xa, xb), zc), (max(xa, xb), zc), (max(xa, xb), zc + dz * leg * 0.8), (min(xa, xb), zc + dz * leg * 0.8)]
            if dz < 0:
                rect = list(reversed(rect))
            slab(bm, rect, lambda u, v: (u, Wd / 2 + 0.0004, v), Vector((0, 1, 0)), 0.0008, 0)
    return bm, [M['lead']]


def rime(fmt, T, M, rng):
    """recursive: frost on the boards' corners and along their heads; an empty black silk stub at the head."""
    H, Wd = FORMATS[fmt]
    bm = bmesh.new()
    r0 = 0.11 * min(Wd, H)
    for sx in (-1, 1):
        x = sx * (T / 2 + PROUD)
        nrm = Vector((sx, 0, 0))
        to3 = lambda u, v, x=x: (x, u, v)
        for (yc, zc) in ((Wd / 2, H), (Wd / 2, 0.0), (-Wd / 2 + 0.004, H)):   # corners: fore-edge head and tail, spine head
            pts = []
            n = 22
            for i in range(n + 1):                   # a quarter-disc of fine crystals in the corner
                a = (math.pi / 2) * i / n
                rr = r0 * ((0.85 + 0.15 * rng.random()) if i % 2 else (0.45 + 0.2 * rng.random())) * (0.6 if yc < 0 else 1.0)
                du = -math.cos(a) * rr if yc > 0 else math.cos(a) * rr
                dv = -math.sin(a) * rr if zc > 0 else math.sin(a) * rr
                pts.append((yc + du, zc + dv))
            pts.append((yc, zc))
            if (sx < 0) ^ ((yc > 0) ^ (zc > 0)):
                pts = list(reversed(pts))
            slab(bm, pts, to3, nrm, 0.0005, 0)
        # along the head: a ragged frost line on the board's face
        n = max(8, int(Wd / 0.01))
        path = [(-Wd / 2 + 0.01 + (Wd - 0.02) * i / n, H - 0.0025 - abs(rng.gauss(0, 0.0008))) for i in range(n + 1)]
        strip(bm, path, 0.0022, to3, nrm, 0, depth=0.0005)
    # the silk stub: a flat black ribbon out of the head near the spine, flopped toward the spine, frayed
    t = text_block(fmt, T)
    y0, z0 = t['by0'] + 0.012, t['bz1']
    wdt = min(0.006, T * 0.6)
    pts = [(y0, z0), (y0 - 0.002, z0 + 0.008), (y0 - 0.009, z0 + 0.013), (y0 - 0.016, z0 + 0.012)]
    for (ya, za), (yb, zb) in zip(pts, pts[1:]):
        quad = [(-wdt / 2, ya, za), (wdt / 2, ya, za), (wdt / 2, yb, zb), (-wdt / 2, yb, zb)]
        lo = [bm.verts.new(p) for p in quad]
        hi = [bm.verts.new(Vector(p) + Vector((0, 0, 0.0005))) for p in quad]
        fs = [bm.faces.new(hi), bm.faces.new(list(reversed(lo)))] + [bm.faces.new((lo[i], lo[(i + 1) % 4], hi[(i + 1) % 4], hi[i])) for i in range(4)]
        for f in fs:
            f.material_index = 1
    ye, ze = pts[-1]                                 # the frayed end: three short threads
    for k in (-1, 0, 1):
        a = (k * wdt / 3, ye, ze)
        b = (k * wdt / 3 + rng.uniform(-0.001, 0.001), ye - 0.004, ze - 0.002)
        v = [bm.verts.new(a), bm.verts.new((a[0] + 0.0006, a[1], a[2])), bm.verts.new((b[0] + 0.0004, b[1], b[2])), bm.verts.new(b)]
        f = bm.faces.new(v); f.material_index = 1
        f2 = bm.faces.new(list(reversed([bm.verts.new(p.co) for p in v]))); f2.material_index = 1
    return bm, [M['rime'], M['silk']]


def compass(fmt, T, M, rng):
    """possession: a brass compass-rose plate on the front board (+X): a dark disc, a raised eight-point star."""
    H, Wd = FORMATS[fmt]
    bm = bmesh.new()
    R = max(0.012, min(0.03, 0.16 * min(Wd, H)))
    x = T / 2 + PROUD
    yc, zc = 0.04 * Wd, 0.52 * H
    to3 = lambda u, v: (x, yc + u, zc + v)
    disc = [(R * math.cos(2 * math.pi * i / 32), R * math.sin(2 * math.pi * i / 32)) for i in range(32)]
    slab(bm, disc, to3, Vector((1, 0, 0)), 0.0007, 1)
    star = []
    for i in range(16):                              # eight points: four long (N E S W), four short
        a = 2 * math.pi * i / 16 + math.pi / 2
        r = (0.92 if i % 4 == 0 else 0.55 if i % 2 == 0 else 0.2) * R
        star.append((r * math.cos(a), r * math.sin(a)))
    to3s = lambda u, v: (x + 0.0007, yc + u, zc + v)
    slab(bm, star, to3s, Vector((1, 0, 0)), 0.0005, 0)
    ring = [(0.08 * R * math.cos(2 * math.pi * i / 12), 0.08 * R * math.sin(2 * math.pi * i / 12)) for i in range(12)]
    slab(bm, ring, lambda u, v: (x + 0.0012, yc + u, zc + v), Vector((1, 0, 0)), 0.0004, 1)
    return bm, [M['brass'], M['brass_dark']]


PIECES = {'Ember': ember, 'Lead': lead, 'Rime': rime, 'Compass': compass}


def main(export=True):
    mm.reset_scene()
    root = mm.collection('Strays')
    M = mats()
    os.makedirs(OUT, exist_ok=True)
    made = []
    for kind, fn in PIECES.items():
        for fmt in FORMATS:
            for T in THICK:
                tmm = int(round(T * 1000))
                name = f'SM_Vol{kind}_{fmt}_{tmm}'
                rng = random.Random(f'{name}')
                bm, ms = fn(fmt, T, M, rng)
                bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
                bmesh.ops.triangulate(bm, faces=bm.faces[:])
                c = mm.collection(name, root)
                ob = mm.new_object(name, bm, c, ms)
                for p in ob.data.polygons:
                    p.use_smooth = False
                if export:
                    mm.export_glb(c, name, subdir='strays')
                made.append((name, mm.tri_count(ob)))
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_strays.blend'))
    return made
