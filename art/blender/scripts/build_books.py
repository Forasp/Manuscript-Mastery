# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Book blanks: octavo, quarto, folio (codex), scroll and tablet.

Each blank is a few dozen triangles, origin at the base centre, spine (or
the scroll's tag end, or the tablet's face) toward -Y so it reads from the
aisle when shelved. UVs follow the shared layouts in kit_spec.json, so any
cover from art/tools/book_covers.py fits any blank of that kind.
Output: art/blender/kit_books.blend and project/assets/models/SM_Book_*.glb
"""
import math
import os

import bmesh
import bpy

import mm_common as mm

ROLE = {}   # role name -> int stored in a face layer


def _role_layer(bm):
    return bm.faces.layers.int.get('role') or bm.faces.layers.int.new('role')


def _set_role(bm, faces, role):
    lay = _role_layer(bm)
    rid = ROLE.setdefault(role, len(ROLE) + 1)
    for f in faces:
        f[lay] = rid


def _region_uv(region, fx, fy):
    """fx, fy in 0..1 within an image-space region (origin top-left) -> UV."""
    x0, y0, x1, y1 = region
    return (x0 + fx * (x1 - x0), 1.0 - (y0 + fy * (y1 - y0)))


def _clamp01(v):
    return min(max(v, 0.0), 1.0)


# ---------------------------------------------------------------- codex --
def build_codex(key, fs, coll, mat):
    H, W, T = fs['height'], fs['width'], fs['thickness']
    b, s, r = fs['board'], fs['square'], fs['spine_round']
    bm = bmesh.new()
    k = 4
    arc = [(-T / 2 + T * i / k, -W / 2 - r * math.sin(math.pi * i / k)) for i in range(k + 1)]
    A, F = (-T / 2, W / 2), (T / 2, W / 2)
    Fi, I1, I2, Ai = (T / 2 - b, W / 2), (T / 2 - b, -W / 2 + b), (-T / 2 + b, -W / 2 + b), (-T / 2 + b, W / 2)
    ring = [A] + arc + [F, Fi, I1, I2, Ai]
    lo = [bm.verts.new((x, y, 0.0)) for x, y in ring]
    hi = [bm.verts.new((x, y, H)) for x, y in ring]
    n = len(ring)
    roles = []
    for i in range(n):
        j = (i + 1) % n
        a, c = ring[i], ring[j]
        if a == I1 and c == I2:          # inner spine: hidden behind the text block
            continue
        f = bm.faces.new((lo[i], lo[j], hi[j], hi[i]))
        if i == 0:
            role = 'back'
        elif 1 <= i <= k:
            role = 'spine'
        elif a == arc[-1]:
            role = 'front'
        else:
            role = 'edge'
        roles.append((f, role))
    # caps: back board strip, spine block, front board strip (all convex)
    ia = 0; i_arc0 = 1; i_arck = 1 + k; iF = k + 2; iFi = k + 3; iI1 = k + 4; iI2 = k + 5; iAi = k + 6
    for verts, flip in ((lo, True), (hi, False)):
        for idx in ((ia, i_arc0, iI2, iAi), tuple(range(i_arc0, i_arck + 1)) + (iI1, iI2), (i_arck, iF, iFi, iI1)):
            vs = [verts[t] for t in idx]
            f = bm.faces.new(list(reversed(vs)) if not flip else vs)
            roles.append((f, 'edge'))
    # text block: fore-edge, head, tail
    bx0, bx1 = -T / 2 + b, T / 2 - b
    by0, by1 = -W / 2 + b, W / 2 - s
    bz0, bz1 = s, H - s
    fs_ = mm.add_box(bm, (bx0, by0, bz0), (bx1, by1, bz1), skip=('-x', '+x', '-y'))
    for f in fs_:
        nrm = f.normal
        roles.append((f, 'fore_edge' if nrm.y > 0.5 else ('head' if nrm.z > 0.5 else 'tail')))
    bm.normal_update()
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])

    R = mm.spec()['uv_layouts']['codex']['regions']
    uvl = bm.loops.layers.uv.verify()
    for f, role in roles:
        for l in f.loops:
            x, y, z = l.vert.co
            if role == 'back':
                uv = _region_uv(R['back'], _clamp01((W / 2 - y) / W), 1 - z / H)
            elif role == 'front':
                uv = _region_uv(R['front'], _clamp01((y + W / 2) / W), 1 - z / H)
            elif role == 'spine':
                uv = _region_uv(R['spine'], _clamp01((x + T / 2) / T), 1 - z / H)
            elif role == 'fore_edge':
                uv = _region_uv(R['fore_edge'], (z - bz0) / (bz1 - bz0), (x - bx0) / (bx1 - bx0))
            elif role in ('head', 'tail'):
                uv = _region_uv(R[role], (y - by0) / (by1 - by0), (x - bx0) / (bx1 - bx0))
            else:   # board edges and turn-ins: plain cover material swatch
                nrm = f.normal
                if abs(nrm.z) > 0.5:
                    u, v = (x + T / 2) / T, (y + W / 2 + r) / (W + r)
                elif abs(nrm.x) > 0.5:
                    u, v = (y + W / 2) / W, z / H
                else:
                    u, v = (x + T / 2) / T, z / H
                uv = _region_uv(R['edge'], _clamp01(u), _clamp01(v))
            l[uvl].uv = uv
    ob = mm.new_object(f'SM_Book_{fs["name"].capitalize()}', bm, coll, [mat])
    for p in ob.data.polygons:
        p.use_smooth = False
    mm.collider_box(f'COL_Book_{fs["name"].capitalize()}', (-T / 2, -W / 2 - r, 0), (T / 2, W / 2, H), coll)
    return ob


# --------------------------------------------------------------- scroll --
def build_scroll(fs, coll, mat):
    L, Rr = fs['length'], fs['radius']
    rod, kr, kl = fs['rod_radius'], fs['knob_radius'], fs['knob_length']
    seg = 16
    R = mm.spec()['uv_layouts']['scroll']['regions']
    bm = bmesh.new()
    uvl = bm.loops.layers.uv.verify()
    zc = Rr                                       # lies on its base

    def cyl_y(radius, y0, y1, region, segs, caps_region=None):
        """Cylinder along Y with cylindrical UVs into region (u around, v along)."""
        r0 = [bm.verts.new((radius * math.cos(2 * math.pi * i / segs), y0, zc + radius * math.sin(2 * math.pi * i / segs))) for i in range(segs)]
        r1 = [bm.verts.new((radius * math.cos(2 * math.pi * i / segs), y1, zc + radius * math.sin(2 * math.pi * i / segs))) for i in range(segs)]
        for i in range(segs):
            j = (i + 1) % segs
            f = bm.faces.new((r0[i], r0[j], r1[j], r1[i]))
            us = [i / segs, (i + 1) / segs, (i + 1) / segs, i / segs]
            vs = [1, 1, 0, 0]
            for l, u, v in zip(f.loops, us, vs):
                l[uvl].uv = _region_uv(region, u, v)
        if caps_region:
            for ring_, rev in ((r0, False), (r1, True)):
                f = bm.faces.new(list(reversed(ring_)) if rev else ring_)
                for l in f.loops:
                    x, _, z = l.vert.co
                    l[uvl].uv = _region_uv(caps_region, 0.5 + 0.5 * x / radius, 0.5 - 0.5 * (z - zc) / radius)
        return r0, r1

    cyl_y(Rr, -L / 2, L / 2, R['roll'], seg, caps_region=R['ends'])
    cyl_y(Rr + 0.0015, -0.008, 0.008, R['band'], seg)
    # rods and knobs (lathe profile along Y), both ends
    prof = [(rod, 0.0), (rod, kl * 0.35), (kr * 0.85, kl * 0.45), (kr, kl * 0.65), (kr * 0.7, kl * 0.9), (0.002, kl)]
    for sgn in (-1, 1):
        y_start = sgn * L / 2
        rings = []
        for rad, d in prof:
            y = y_start + sgn * d
            rings.append([bm.verts.new((rad * math.cos(2 * math.pi * i / 8), y, zc + rad * math.sin(2 * math.pi * i / 8))) for i in range(8)])
        for ri, (a, c) in enumerate(zip(rings, rings[1:])):
            for i in range(8):
                j = (i + 1) % 8
                quad = (a[i], a[j], c[j], c[i]) if sgn > 0 else (a[i], c[i], c[j], a[j])
                f = bm.faces.new(quad)
                for l in f.loops:
                    vi = [v for v in quad].index(l.vert)
                    u = (i + (1 if l.vert in (a[j], c[j]) else 0)) / 8
                    v = (ri + (1 if l.vert in c else 0)) / (len(prof) - 1)
                    l[uvl].uv = _region_uv(R['knobs'], u, v)
        cap = rings[-1]
        f = bm.faces.new(cap if sgn > 0 else list(reversed(cap)))
        for l in f.loops:
            l[uvl].uv = _region_uv(R['knobs'], 0.5, 0.95)
    # titulus tag hanging at the front (-Y) end, readable from the aisle
    yf = -L / 2 - kl - 0.003
    tag = mm.add_box(bm, (-0.025, yf - 0.002, 0.001), (0.025, yf, 0.031))
    for f in tag:
        for l in f.loops:
            x, y, z = l.vert.co
            if f.normal.y < -0.5:
                l[uvl].uv = _region_uv(R['tag'], (x + 0.025) / 0.05, 1 - (z - 0.001) / 0.03)
            else:
                l[uvl].uv = _region_uv(R['tag'], 0.02 + 0.01 * ((x + 0.025) / 0.05), 0.98)
    bm.normal_update()
    ob = mm.new_object('SM_Book_Scroll', bm, coll, [mat])
    ext = L / 2 + kl
    mm.collider_box('COL_Book_Scroll', (-Rr, -ext - 0.006, 0), (Rr, ext, 2 * Rr), coll, shape='capsule')
    return ob


# --------------------------------------------------------------- tablet --
def build_tablet(fs, coll, mat):
    """Stands like a codex: faces toward +X (front) and -X (back), the narrow
    aisle edge toward -Y carries the stratum band and call label."""
    H, W, T, bev = fs['height'], fs['width'], fs['thickness'], fs['bevel']
    R = mm.spec()['uv_layouts']['tablet']['regions']
    bm = bmesh.new()
    mm.add_box(bm, (-T / 2, -W / 2, 0), (T / 2, W / 2, H))
    bmesh.ops.bevel(bm, geom=bm.edges[:], offset=bev, segments=2, profile=0.5, affect='EDGES')
    bm.normal_update()
    uvl = bm.loops.layers.uv.verify()
    per = 2 * (W + H)

    def perim(y, z):
        """Round the outline as seen from the front (+X; -Y is on the left):
        top edge left->right, right side down, bottom right->left, then the
        aisle edge (-Y) bottom->top."""
        d = [abs(z - H), abs(y - W / 2), abs(z), abs(y + W / 2)]
        side = min(range(4), key=lambda i: d[i])
        if side == 0:
            return y + W / 2
        if side == 1:
            return W + (H - z)
        if side == 2:
            return W + H + (W / 2 - y)
        return 2 * W + H + z

    for f in bm.faces:
        nx = f.normal.x
        if nx > 0.9:
            for l in f.loops:
                x, y, z = l.vert.co
                l[uvl].uv = _region_uv(R['front'], (y + W / 2) / W, 1 - z / H)
        elif nx < -0.9:
            for l in f.loops:
                x, y, z = l.vert.co
                l[uvl].uv = _region_uv(R['back'], (W / 2 - y) / W, 1 - z / H)
        else:
            ps = [perim(l.vert.co.y, l.vert.co.z) for l in f.loops]
            if max(ps) - min(ps) > per / 2:              # closes the loop: unwrap
                ps = [p + per if p < per / 2 else p for p in ps]
            for l, p in zip(f.loops, ps):
                l[uvl].uv = _region_uv(R['edges'], _clamp01(p / per), (l.vert.co.x + T / 2) / T)
    ob = mm.new_object('SM_Book_Tablet', bm, coll, [mat])
    mm.collider_box('COL_Book_Tablet', (-T / 2, -W / 2, 0), (T / 2, W / 2, H), coll)
    return ob


def book_material(key):
    """Material on the blank's cover maps (book_covers.py --blanks)."""
    name = f'MM_Book_blank_{key}'
    if name in bpy.data.materials:
        return bpy.data.materials[name]
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    bsdf = nt.nodes.get('Principled BSDF')
    d = os.path.join(mm.ART, 'textures', 'books')

    def img(kind, cs):
        n = nt.nodes.new('ShaderNodeTexImage')
        n.image = bpy.data.images.load(os.path.join(d, f'blank_{key}_{kind}.png'), check_existing=True)
        n.image.colorspace_settings.name = cs
        return n
    base = img('basecolor', 'sRGB'); base.location = (-500, 300)
    nt.links.new(base.outputs['Color'], bsdf.inputs['Base Color'])
    orm = img('orm', 'Non-Color'); orm.location = (-500, 0)
    sep = nt.nodes.new('ShaderNodeSeparateColor'); sep.location = (-200, 0)
    nt.links.new(orm.outputs['Color'], sep.inputs['Color'])
    nt.links.new(sep.outputs['Green'], bsdf.inputs['Roughness'])
    nt.links.new(sep.outputs['Blue'], bsdf.inputs['Metallic'])
    nrm = img('normal', 'Non-Color'); nrm.location = (-500, -300)
    nm = nt.nodes.new('ShaderNodeNormalMap'); nm.location = (-200, -300)
    nt.links.new(nrm.outputs['Color'], nm.inputs['Color'])
    nt.links.new(nm.outputs['Normal'], bsdf.inputs['Normal'])
    return m


def main(export=True):
    mm.reset_scene()
    spec = mm.spec()
    root = mm.collection('Books')
    made = {}
    x = 0.0
    for key in ('o', 'q', 'f', 's', 't'):
        fs = spec['book_forms'][key]
        coll = mm.collection(f'Book_{fs["name"].capitalize()}', root)
        mat = book_material(key)
        if fs['kind'] == 'codex':
            ob = build_codex(key, fs, coll, mat)
        elif fs['kind'] == 'scroll':
            ob = build_scroll(fs, coll, mat)
        else:
            ob = build_tablet(fs, coll, mat)
        made[key] = (coll, ob)
    out = {}
    for key, (coll, ob) in made.items():
        info = {'tris': mm.tri_count(ob), 'dims': [round(v, 4) for v in ob.dimensions]}
        if export:
            path = mm.export_glb(coll, ob.name)
            info['glb'] = os.path.relpath(path, mm.REPO)
            info['meshes'] = mm.glb_mesh_names(path)[0]
        out[ob.name] = info
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_books.blend'))
    return out


def layout_for_review():
    """Spread the blanks out for a render (not saved: sources stay at the origin)."""
    x = 0.0
    for coll in mm.collection('Books').children:
        obs = [o for o in coll.objects if o.name.startswith('SM_')]
        w = max(obs[0].dimensions.x, 0.08)
        for o in coll.objects:
            o.location.x = x
        x += w + 0.08
