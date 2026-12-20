# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Novel (writing/novel.md): the stuffed calico cat on the pillow in your room,
the wakeful collar that wakes it, and the living calico it wakes into.

  SM_Plush_Calico   the toy: plush, seamed, button eyes, the left ear mended in
                    green thread, and a pale band round its neck where a collar was (writing;
                    the NOVEL ribbon is gone: the name is on the collar's tag);
                    sits (on the pillow, or fallen behind the bed). SOCKET_Collar
                    is where the collar is fastened (bedroom.wake-novel).
  SM_WakefulCollar  the item: plaited cord in three soft colours, a brass bell
                    no bigger than a pea (found in the Hearth Hall's warm ash).
  SK_Novel          the living cat: one skinned mesh on the small-quadruped rig
                    (art/rigs/small_quadruped.json), with the collar (and its
                    NOVEL tag) on the neck, and its clips: idle, walk, trot, sit,
                    petted, fetch, loaf. Faces -Y; in place (the game moves it).
  SM_Novel_<Pose>   the same cat baked into static poses for an engine without
                    skinning: Stand, Sit, Petted, Fetch, Loaf, Walk_0..3.

The toy and the cat share one calico layout (bedroom_calico.png on the same
world mapping), so the patches on the cat are the patches on the toy.

The rig is reused by Novel's other kinds (hare, Boston terrier, red fox: build_novel_kinds.py),
with the same bone, socket and clip names (see the json).

    import build_novel as bn; bn.main()
"""
import json
import math
import os

import bmesh
import bpy
from mathutils import Matrix, Vector

import mm_common as mm

TEX = os.path.join(mm.ART, 'textures', 'props')
FPS = 30
(CALICO, THREAD, BUTTON, EYE, NOSE, GREEN, RIBBON, CORD_A, CORD_B, CORD_C, BRASS, INNER_EAR, PALE, TAG) = range(14)
(EYE_IMG, RIBBON_COLLAR, MOUTH, WHISKER, INNER_FUR) = range(14, 19)  # the art pass (2026-11-26)
KEEP_UV = (RIBBON, EYE_IMG, RIBBON_COLLAR)                            # faces with their own UVs (not world tiling; tag_uv does the tag)


def img_material(key, file, tile_m, rough=0.9, normal=None):
    k = f'MM_{key}'
    if k in bpy.data.materials:
        return bpy.data.materials[k]
    m = bpy.data.materials.new(k)
    m.use_nodes = True
    nt = m.node_tree
    n = nt.nodes.new('ShaderNodeTexImage')
    n.image = bpy.data.images.load(os.path.join(TEX, file), check_existing=True)
    uv = nt.nodes.new('ShaderNodeUVMap'); uv.uv_map = 'UVMap'
    nt.links.new(uv.outputs['UV'], n.inputs['Vector'])
    b = nt.nodes['Principled BSDF']
    nt.links.new(n.outputs['Color'], b.inputs['Base Color'])
    b.inputs['Roughness'].default_value = rough
    if normal:                                                      # fur strands (art/tools/novel_textures.py)
        nn = nt.nodes.new('ShaderNodeTexImage')
        nn.image = bpy.data.images.load(os.path.join(TEX, normal), check_existing=True)
        nn.image.colorspace_settings.name = 'Non-Color'
        nt.links.new(uv.outputs['UV'], nn.inputs['Vector'])
        nm_ = nt.nodes.new('ShaderNodeNormalMap'); nm_.inputs['Strength'].default_value = 0.6
        nt.links.new(nn.outputs['Color'], nm_.inputs['Color'])
        nt.links.new(nm_.outputs['Normal'], b.inputs['Normal'])
    m['mm_tile_m'] = tile_m
    return m


def materials():
    f = lambda n, c, r=0.8, me=0.0: mm.flat_material(n, mm.srgb_to_linear(c), rough=r, metal=me)
    return [img_material('calico', 'bedroom_calico.png', 0.42, 0.95, normal='novel_calico_normal.png'),
            f('plush_thread', '#3A2E28', 0.9), f('button_black', '#151312', 0.3), f('cat_eye', '#C99A2E', 0.15),
            f('cat_nose', '#C98A86', 0.6), f('green_thread', '#2F6A3A', 0.85),
            img_material('ribbon_novel', 'bedroom_ribbon.png', 1.0, 0.6),
            f('cord_straw', '#C9B27A', 0.9), f('cord_madder', '#9C5B4A', 0.9), f('cord_woad', '#5E7A8C', 0.9),
            mm.tiling_material('brass'), f('inner_ear', '#D9A9A0', 0.8),
            f('calico_pale', '#F4EFE4', 0.7),                       # where a collar was (writing: rooms.md § 32)
            img_material('collar_tag', 'bedroom_collartag.png', 1.0, 0.4),
            img_material('eye_cat', 'novel_eye_cat.png', 1.0, 0.08), img_material('collar_ribbon', 'novel_collar_ribbon.png', 1.0, 0.8),
            f('mouth_dark', '#2A1A18', 0.6), f('whisker', '#E8E2D6', 0.5),
            f('inner_fur', '#EADBCB', 0.95)]


# ------------------------------------------------------------- the body --
def skin_body(name, nodes, edges, coll, subsurf=1):
    """A body grown from a graph: nodes {key: (pos, radius)}, edges [(a, b)];
    skin modifier + subdivision, applied."""
    keys = list(nodes)
    me = bpy.data.meshes.new(name + '_skin')
    me.from_pydata([nodes[k][0] for k in keys], [(keys.index(a), keys.index(b)) for a, b in edges], [])
    ob = bpy.data.objects.new(name, me)
    coll.objects.link(ob)
    mod = ob.modifiers.new('skin', 'SKIN')
    mod.use_smooth_shade = True
    for i, k in enumerate(keys):
        r = nodes[k][1]
        me.skin_vertices[0].data[i].radius = (r[0], r[1]) if isinstance(r, tuple) else (r, r)
    me.skin_vertices[0].data[0].use_root = True
    sub = ob.modifiers.new('sub', 'SUBSURF'); sub.levels = subsurf; sub.render_levels = subsurf
    dg = bpy.context.evaluated_depsgraph_get()
    ev = ob.evaluated_get(dg)
    m2 = bpy.data.meshes.new_from_object(ev)
    ob.modifiers.clear()
    ob.data = m2
    bpy.data.meshes.remove(me)
    return ob


GROUND = -0.009        # the skin graph's paws sit 9 mm up: the living cat is moved down by this


def cat_graph(toy=False, grounded=True):
    """The calico as a graph: standing (the living cat) or sitting (the toy).
    Faces -Y. Metres."""
    if not toy:
        n = {
            'hip': ((0, 0.12, 0.215), (0.064, 0.068)), 'mid': ((0, 0.0, 0.225), (0.07, 0.072)),
            'chest': ((0, -0.12, 0.22), (0.068, 0.078)), 'neck': ((0, -0.185, 0.265), 0.05),
            'head': ((0, -0.235, 0.305), (0.04, 0.036)), 'muzzle': ((0, -0.29, 0.29), (0.012, 0.01)),
            'tail1': ((0, 0.175, 0.235), 0.022), 'tail2': ((0, 0.24, 0.27), 0.019), 'tail3': ((0, 0.303, 0.345), 0.017),
            'tail4': ((0, 0.334, 0.432), 0.016), 'tail5': ((0, 0.34, 0.507), 0.014),      # a long tail: it wraps the paws
        }
        for s, sx in (('L', -1), ('R', 1)):
            x = sx * 0.042
            n.update({f'sh{s}': ((x, -0.125, 0.19), 0.035), f'el{s}': ((x, -0.135, 0.115), 0.026),
                      f'wr{s}': ((x, -0.13, 0.035), 0.02), f'pa{s}': ((x, -0.15, 0.011), (0.025, 0.017)),
                      f'hp{s}': ((sx * 0.05, 0.12, 0.185), 0.054), f'kn{s}': ((sx * 0.052, 0.08, 0.115), 0.035),   # haunches
                      f'ho{s}': ((sx * 0.05, 0.145, 0.06), 0.02), f'hf{s}': ((sx * 0.05, 0.12, 0.011), (0.025, 0.017))})
    else:   # the toy, sitting: big head, chunky, stubby legs forward
        n = {
            'hip': ((0, 0.04, 0.07), (0.085, 0.075)), 'mid': ((0, 0.01, 0.13), 0.08),
            'chest': ((0, -0.02, 0.19), 0.07), 'neck': ((0, -0.03, 0.235), 0.05),
            'head': ((0, -0.04, 0.3), (0.085, 0.075)), 'muzzle': ((0, -0.11, 0.285), (0.04, 0.03)),
            'tail1': ((0, 0.11, 0.06), 0.03), 'tail2': ((0.06, 0.13, 0.04), 0.027), 'tail3': ((0.11, 0.08, 0.03), 0.025),
            'tail4': ((0.12, 0.01, 0.03), 0.022),
        }
        for s, sx in (('L', -1), ('R', 1)):
            n.update({f'sh{s}': ((sx * 0.045, -0.05, 0.17), 0.035), f'el{s}': ((sx * 0.05, -0.07, 0.09), 0.03),
                      f'pa{s}': ((sx * 0.05, -0.085, 0.022), (0.033, 0.024)),
                      f'hp{s}': ((sx * 0.07, 0.0, 0.06), 0.05), f'kn{s}': ((sx * 0.075, -0.08, 0.04), 0.038),
                      f'hf{s}': ((sx * 0.075, -0.13, 0.03), (0.035, 0.027))})
    if not toy and grounded:
        n = {k: ((p[0], p[1], p[2] + GROUND), r) for k, (p, r) in n.items()}
    e = [('hip', 'mid'), ('mid', 'chest'), ('chest', 'neck'), ('neck', 'head'), ('head', 'muzzle'),
         ('hip', 'tail1'), ('tail1', 'tail2'), ('tail2', 'tail3'), ('tail3', 'tail4')]
    if 'tail5' in n:
        e.append(('tail4', 'tail5'))
    for s in 'LR':
        if toy:
            e += [('chest', f'sh{s}'), (f'sh{s}', f'el{s}'), (f'el{s}', f'pa{s}'),
                  ('hip', f'hp{s}'), (f'hp{s}', f'kn{s}'), (f'kn{s}', f'hf{s}')]
        else:
            e += [('chest', f'sh{s}'), (f'sh{s}', f'el{s}'), (f'el{s}', f'wr{s}'), (f'wr{s}', f'pa{s}'),
                  ('hip', f'hp{s}'), (f'hp{s}', f'kn{s}'), (f'kn{s}', f'ho{s}'), (f'ho{s}', f'hf{s}')]
    return n, e


def ear(bm, base, up, size, mat, inner=None, mended=False):
    """A cat's ear: a triangular wedge leaning out, a paler inside; the toy's
    left ear has a green running stitch across it (mended)."""
    b = Vector(base)
    out = Vector((math.copysign(1, b.x), 0, 0))
    tip = b + Vector(up) * size + out * size * 0.25
    fwd = Vector((0, -1, 0))
    l, r = b - out * size * 0.45, b + out * size * 0.45
    pts = [l, r, tip, l + fwd * size * 0.25 + Vector((0, 0, 0)), r + fwd * size * 0.25]
    th = Vector((0, size * 0.18, 0))
    v = [bm.verts.new(p) for p in (l, r, tip, l + th, r + th, tip + th * 0.6)]
    for idx, m in (((0, 2, 1), inner if inner is not None else mat), ((3, 4, 5), mat), ((0, 1, 4, 3), mat),
                   ((1, 2, 5, 4), mat), ((2, 0, 3, 5), mat)):
        f = bm.faces.new([v[i] for i in idx]); f.material_index = m
    if mended:
        a, c = l + (tip - l) * 0.4, r + (tip - r) * 0.4
        for k in range(4):
            p0 = a + (c - a) * (k / 4) + Vector((0, -0.003, 0))
            p1 = a + (c - a) * ((k + 0.6) / 4) + Vector((0, -0.003, 0.004))
            mm.add_cylinder_between(bm, p0, p1, 0.0018, 4, GREEN)


def seam_ring(bm, centre, radius, axis='z', mat=None):
    """A sewn seam: a ring of thread just proud of the surface."""
    c = Vector(centre)
    n = 14
    prev = None
    for k in range(n + 1):
        a = math.tau * k / n
        d = Vector((math.cos(a), math.sin(a), 0)) if axis == 'z' else Vector((math.cos(a), 0, math.sin(a)))
        p = c + d * radius
        if prev is not None:
            mm.add_cylinder_between(bm, prev, p, 0.0013, 4, THREAD if mat is None else mat, caps=False)
        prev = p


def ribbon_band(bm, centre, radius, width, mat, bow=True):
    """A flat band round the neck (u runs round it; u = 0.5 at the front, -Y),
    with a small bow at the front. UVs are set here, not by world tiling."""
    n = 24
    c = Vector(centre)
    rows = []
    for k in range(n + 1):
        a = -math.pi / 2 + math.tau * (k / n) + math.pi       # k = n/2 at the front
        d = Vector((math.cos(a), math.sin(a), 0))
        rows.append([bm.verts.new(c + d * radius + Vector((0, 0, z))) for z in (-width / 2, width / 2)])
    uv = bm.loops.layers.uv.verify()
    for k in range(n):
        f = bm.faces.new([rows[k][0], rows[k + 1][0], rows[k + 1][1], rows[k][1]])
        f.material_index = mat
        for l, (u, vv) in zip(f.loops, ((k / n, 0), ((k + 1) / n, 0), ((k + 1) / n, 1), (k / n, 1))):
            l[uv].uv = (u, vv)
    if bow:
        front = c + Vector((0, -radius - 0.004, 0))
        for sx in (-1, 1):
            v = [bm.verts.new(front + Vector(p)) for p in ((0, 0, 0), (sx * 0.03, -0.004, 0.014), (sx * 0.03, -0.004, -0.014))]
            f = bm.faces.new(v if sx > 0 else v[::-1]); f.material_index = mat
            for l in f.loops:
                l[uv].uv = (0.08, 0.5)                             # plain ribbon, not the lettering


def collar_geom(bm, centre, radius, bell=True):
    """The wakeful collar: three cords plaited round, a pea-sized brass bell
    hung at the front."""
    c = Vector(centre)
    n = 36
    for s, mat in enumerate((CORD_A, CORD_B, CORD_C)):
        prev = None
        for k in range(n + 1):
            a = math.tau * k / n
            ph = a * 6 + s * math.tau / 3                          # the plait
            r = radius + 0.0035 * math.cos(ph)
            p = c + Vector((math.cos(a) * r, math.sin(a) * r, 0.0035 * math.sin(ph)))
            if prev is not None:
                mm.add_cylinder_between(bm, prev, p, 0.0026, 5, mat, caps=False)
            prev = p
    if bell:
        b = c + Vector((0, -radius - 0.006, -0.008))
        before = set(bm.verts)
        bmesh.ops.create_uvsphere(bm, u_segments=10, v_segments=6, radius=0.0045)
        for v in [v for v in bm.verts if v not in before]:
            v.co += b
        for f in bm.faces:
            if all(v not in before for v in f.verts):
                f.material_index = BRASS
        mm.add_cylinder_between(bm, b + Vector((0, 0, 0.004)), b + Vector((0, 0.004, 0.008)), 0.0012, 4, BRASS)
        # the tag, stamped NOVEL, beside the bell (writing: the wake line names the cat from it)
        t = c + Vector((0.011, -radius - 0.004, -0.009))
        mm.add_box(bm, (t.x - 0.007, t.y - 0.0006, t.z - 0.0045), (t.x + 0.007, t.y + 0.0006, t.z + 0.0045), TAG)
        mm.add_cylinder_between(bm, t + Vector((0, 0.0, 0.0045)), t + Vector((-0.002, 0.003, 0.009)), 0.0008, 4, BRASS)


# ------------------------------------------------------ the art pass (2026-11-26) --
# A sculpted head over the skin graph's head (eye sockets and lids, eyes with pupils and a wet highlight,
# a muzzle with whisker pads, a nose bridge and chin), cupped ears with thickness and inner fur, a woven
# ribbon collar with a buckle, the bell and the tag. Shared by the living calico and its other kinds
# (build_novel_kinds.py). Every part is an island the rig carries whole on its nearest bone (the head, the
# ears, the neck), so the skeleton, sockets and clips are unchanged.

def _sphere_verts(bm, segs=(32, 20)):
    before = set(bm.verts)
    bmesh.ops.create_uvsphere(bm, u_segments=segs[0], v_segments=segs[1], radius=1.0)
    return [v for v in bm.verts if v not in before], before


def _faces_of(bm, before, mat):
    fs = [f for f in bm.faces if all(v not in before for v in f.verts)]
    for f in fs:
        f.material_index = mat
    return fs


def head_shell(bm, c, dims, mat, muzzle=0.45, muzzle_len=0.55, socket=(0.42, 0.18), socket_depth=0.16,
               snout_narrow=0.35, ear_flat=0.0):
    """A head from a sphere: c the centre, dims (half width, half depth, half height). Faces -Y.
    muzzle: how far forward the muzzle reaches (x depth); socket (x, z) of the eye sockets in unit
    coordinates; snout_narrow: how much the muzzle narrows. Returns the sockets' surface points."""
    c = Vector(c)
    rx, ry, rz = dims
    vs, before = _sphere_verts(bm)
    sx, sz = socket
    sock_dirs = [Vector((s * sx, -0.82, sz)).normalized() for s in (-1, 1)]
    for v in vs:
        x, y, z = v.co
        front = max(0.0, -y)
        # the muzzle: the front of the lower head drawn forward and narrowed, with two whisker pads
        g = math.exp(-((x / 0.5) ** 2) - ((z + 0.32) / 0.38) ** 2) * front ** 1.5
        y2 = y - muzzle_len * g * muzzle / 0.45
        x2 = x * (1 - snout_narrow * g)
        for s in (-1, 1):                                            # whisker pads
            gp = math.exp(-(((x - s * 0.3) / 0.22) ** 2) - ((z + 0.38) / 0.2) ** 2) * front
            x2 += s * 0.06 * gp
            y2 -= 0.05 * gp
        gb = math.exp(-((x / 0.18) ** 2) - ((z - 0.05) / 0.3) ** 2) * front    # the nose bridge
        y2 -= 0.06 * gb
        gc = math.exp(-((x / 0.3) ** 2) - ((z + 0.75) / 0.2) ** 2) * front     # the chin
        y2 -= 0.05 * gc
        x2 *= 1 + 0.12 * max(0.0, 0.1 - z)                         # full cheeks
        if y2 < 0 and z > -0.15:                                     # the face is a plane, not a ball
            y2 *= 1 - 0.22 * min(1.0, (z + 0.15) / 0.5) * min(1.0, -y2 / 0.6)
        p = Vector((x2, y2, z))
        for sd in sock_dirs:                                         # the eye sockets, and the brow over them
            d = p.normalized().dot(sd)
            if d > 0.86:
                p -= sd * socket_depth * ((d - 0.86) / 0.14) ** 1.5
            above = Vector((sd.x, sd.y, sd.z + 0.28)).normalized()
            db = p.normalized().dot(above)
            if db > 0.93:
                p += above * 0.05 * ((db - 0.93) / 0.07)
        if ear_flat and z > 0.6:
            p.z = 0.6 + (z - 0.6) * (1 - ear_flat)
        v.co = c + Vector((p.x * rx, p.y * ry, p.z * rz))
    _faces_of(bm, before, mat)
    socks = [c + Vector((sd.x * rx * (1 - socket_depth * 0.6), sd.y * ry * (1 - socket_depth * 0.6), sd.z * rz * (1 - socket_depth * 0.6)))
             for sd in sock_dirs]
    front = [v.co for v in vs if abs(v.co.x - c.x) < 0.2 * rx and -0.45 * rz < v.co.z - c.z < 0.0]
    nose = min(front, key=lambda q: q.y).copy() if front else c + Vector((0, -ry, -0.2 * rz))
    return socks, nose


def eye_with_lids(bm, centre, r, eye_mat, lid_mat, look=Vector((0, -1, 0)), lid=0.18):
    """An eyeball (front planar-mapped to its eye texture: iris, pupil, highlight) seated in its socket, with a
    fur rim of lids round it (the upper lid a little heavier). UVs are written to the bmesh's UV layer."""
    uvl = bm.loops.layers.uv.verify()
    c = Vector(centre)
    vs, before = _sphere_verts(bm, (16, 12))
    q = Vector((0, -1, 0)).rotation_difference(look.normalized()).to_matrix().to_4x4()
    for v in vs:
        v.co = c + q @ Vector((v.co.x * r, v.co.y * r * 0.75, v.co.z * r))
    for f in _faces_of(bm, before, eye_mat):
        for l in f.loops:
            loc = q.inverted() @ (l.vert.co - c)
            l[uvl].uv = (0.5 + loc.x / (2 * r), 0.5 + loc.z / (2 * r))
    # the lids: a torus round the eye's front, heavier above
    n, m = 20, 6
    ring = []
    for i in range(n):
        a = math.tau * i / n
        rr = r * (0.96 + lid * max(0.0, math.sin(a)) * 0.6)
        ring.append((a, rr))
    tor = []
    for i, (a, rr) in enumerate(ring):
        col = []
        for j in range(m):
            b = math.tau * j / m
            mr = r * 0.11 * (1.4 if math.sin(a) > 0 else 1.0)
            p = Vector((math.cos(a) * (rr + mr * math.cos(b)), -r * 0.3 + mr * math.sin(b), math.sin(a) * (rr + mr * math.cos(b))))
            col.append(bm.verts.new(c + q @ p))
        tor.append(col)
    for i in range(n):
        for j in range(m):
            f = bm.faces.new((tor[i][j], tor[(i + 1) % n][j], tor[(i + 1) % n][(j + 1) % m], tor[i][(j + 1) % m]))
            f.material_index = lid_mat


def ear_cup(bm, base, up, face, size, width, outer_mat, inner_mat, tuft_mat, th=0.0025, arc=110, mended=False):
    """A cupped ear: a half-cone shell from base to tip, open toward `face`, with thickness (outer fur,
    inner skin), and three pale tufts of inner fur. base the root's centre; up the ear's axis."""
    U = Vector(up).normalized()
    F = (Vector(face) - U * Vector(face).dot(U)).normalized()
    S = U.cross(F)
    b = Vector(base)
    rows, cols = 8, 10
    outer, inner = [], []
    for i in range(rows + 1):
        t = i / rows
        rad = width * (1 - t) ** 0.85
        cc = b + U * size * t - F * width * 0.15 * t
        ro, ri = [], []
        for j in range(cols + 1):
            a = math.radians(-arc + 2 * arc * j / cols)
            d = S * math.sin(a) - F * math.cos(a)
            ro.append(bm.verts.new(cc + d * rad))
            ri.append(bm.verts.new(cc + d * max(0.0, rad - th) + F * th * 0.5))
        outer.append(ro); inner.append(ri)
    for i in range(rows):
        for j in range(cols):
            f = bm.faces.new((outer[i][j], outer[i][j + 1], outer[i + 1][j + 1], outer[i + 1][j])); f.material_index = outer_mat
            f = bm.faces.new((inner[i][j], inner[i + 1][j], inner[i + 1][j + 1], inner[i][j + 1])); f.material_index = inner_mat
    for i in range(rows):                                            # the rims (the ear's cut edges)
        for j in (0, cols):
            f = bm.faces.new((outer[i][j], outer[i + 1][j], inner[i + 1][j], inner[i][j])); f.material_index = outer_mat
    fur = []                                                         # inner fur: a soft pale fringe in the cup's lower half
    for i in range(5):
        t = 0.6 * i / 4
        rad = width * (1 - t) ** 0.85 - th * 2.2
        cc = b + U * size * t - F * width * 0.15 * t
        row = []
        for j in range(7):
            a = math.radians(-70 + 140 * j / 6)
            d = S * math.sin(a) - F * math.cos(a)
            row.append(bm.verts.new(cc + d * max(0.0, rad * 0.92) + F * (th * 1.2 + width * 0.07 * (1 - i / 4) * math.cos(a) ** 2)))
        fur.append(row)
    for i in range(4):
        for j in range(6):
            f = bm.faces.new((fur[i][j], fur[i + 1][j], fur[i + 1][j + 1], fur[i][j + 1])); f.material_index = tuft_mat
    if mended:                                                       # the left ear mended in green thread
        for k in range(4):
            t = 0.35 + 0.08 * k
            p0 = b + U * size * t + S * width * (0.5 - 0.1 * k) * (1 - t) - F * width * 0.9 * (1 - t)
            p1 = p0 + U * size * 0.05 + S * width * 0.15
            mm.add_cylinder_between(bm, p0, p1, 0.0011, 4, GREEN)


def nose_mouth(bm, tip, w, nose_mat, mouth_mat, whisker_mat, pad_x, whiskers=4, mouth_drop=0.0035):
    """A rounded triangular nose pad at the muzzle's tip, the mouth's line under it, whiskers from the pads."""
    t = Vector(tip)
    vs, before = _sphere_verts(bm, (12, 8))
    for v in vs:
        x, y, z = v.co
        v.co = t + Vector((x * w * (1 + 0.35 * max(0.0, z)), y * w * 0.55, z * w * 0.7))
    _faces_of(bm, before, nose_mat)
    a = t + Vector((0, w * 0.15, -w * 0.55))
    m0 = a + Vector((0, 0.0005, -mouth_drop))
    mm.add_cylinder_between(bm, a, m0, 0.0009, 4, mouth_mat)
    for s in (-1, 1):
        prev = m0
        for k in range(1, 4):
            p = m0 + Vector((s * 0.0028 * k, 0.0012 * k * k * 0.5, 0.0004 * k))
            mm.add_cylinder_between(bm, prev, p, 0.0008, 4, mouth_mat)
            prev = p
    for s in (-1, 1):                                                # whiskers
        for k in range(whiskers):
            root = t + Vector((s * pad_x, w * 0.6, -w * (0.4 + 0.35 * k)))
            d = Vector((s * 1.0, 0.25, 0.15 - 0.15 * k)).normalized()
            mm.add_cylinder_between(bm, root, root + d * (0.05 - 0.005 * k), 0.00035, 3, whisker_mat, caps=False)


def ribbon_collar(bm, centre, radius, bell=True, width=0.011, th=0.0025, buckle_side=1):
    """The wakeful collar: a woven ribbon of straw, madder and woad (writing's three colours), lying flat round
    the neck, a brass buckle at the side, a pea-sized bell at the front and the NOVEL tag beside it."""
    uvl = bm.loops.layers.uv.verify()
    c = Vector(centre)
    n = 40
    rings = []
    for k in range(n + 1):
        a = math.tau * k / n
        dr = Vector((math.cos(a), math.sin(a), 0))
        ro, ri = radius + th, radius
        rings.append([bm.verts.new(c + dr * ro + Vector((0, 0, -width / 2))), bm.verts.new(c + dr * ro + Vector((0, 0, width / 2))),
                      bm.verts.new(c + dr * ri + Vector((0, 0, width / 2))), bm.verts.new(c + dr * ri + Vector((0, 0, -width / 2)))])
    reps = 3.0
    for k in range(n):
        for s in range(4):
            f = bm.faces.new((rings[k][s], rings[k + 1][s], rings[k + 1][(s + 1) % 4], rings[k][(s + 1) % 4]))
            f.material_index = RIBBON_COLLAR
            for l in f.loops:
                kk = k if l.vert in rings[k] else k + 1
                vz = (l.vert.co.z - c.z + width / 2) / width
                l[uvl].uv = (reps * kk / n, vz)
    # the buckle: a brass frame on the ribbon at the side
    a = math.radians(90 * buckle_side)
    bc = c + Vector((math.cos(a), math.sin(a), 0)) * (radius + th + 0.0012)
    tang = Vector((-math.sin(a), math.cos(a), 0))
    out = Vector((math.cos(a), math.sin(a), 0))
    for dz in (-1, 1):
        mm.add_box(bm, tuple(bc - tang * 0.007 + Vector((0, 0, dz * width * 0.55)) - out * 0.0008 - Vector((0, 0, 0.0009))),
                   tuple(bc + tang * 0.007 + Vector((0, 0, dz * width * 0.55)) + out * 0.0008 + Vector((0, 0, 0.0009))), BRASS)
    for dt in (-1, 1):
        mm.add_box(bm, tuple(bc + tang * dt * 0.007 - tang * 0.0009 - out * 0.0008 - Vector((0, 0, width * 0.6))),
                   tuple(bc + tang * dt * 0.007 + tang * 0.0009 + out * 0.0008 + Vector((0, 0, width * 0.6))), BRASS)
    mm.add_cylinder_between(bm, bc - Vector((0, 0, width * 0.5)), bc + Vector((0, 0, width * 0.5)), 0.0007, 4, BRASS)   # the tongue
    if bell:
        bpos = c + Vector((0, -radius - th - 0.0055, -width * 0.6))
        vs, before = _sphere_verts(bm, (12, 8))
        for v in vs:
            v.co = bpos + v.co * 0.0048
        _faces_of(bm, before, BRASS)
        mm.add_cylinder_between(bm, bpos + Vector((0, 0, 0.004)), bpos + Vector((0, 0.003, 0.0085)), 0.0011, 4, BRASS)
        mm.add_box(bm, (bpos.x - 0.0035, bpos.y - 0.0002, bpos.z - 0.0012), (bpos.x + 0.0035, bpos.y + 0.0002, bpos.z - 0.0006), BUTTON)   # its slit
        t = c + Vector((0.012, -radius - th - 0.0035, -width * 0.75))                       # the tag, stamped NOVEL
        mm.add_box(bm, (t.x - 0.0075, t.y - 0.0006, t.z - 0.0048), (t.x + 0.0075, t.y + 0.0006, t.z + 0.0048), TAG)
        mm.add_cylinder_between(bm, t + Vector((0, 0.0, 0.0048)), t + Vector((-0.002, 0.003, 0.009)), 0.0008, 4, BRASS)


def box_uv_keep(ob, keep=KEEP_UV):
    """mm.box_uv for an object whose eye, ribbon and tag faces keep their own UVs."""
    me = ob.data
    saved = {}
    if me.uv_layers:
        for p in me.polygons:
            if p.material_index in keep:
                for li in p.loop_indices:
                    saved[li] = tuple(me.uv_layers[0].data[li].uv)
    mm.box_uv(ob)
    for li, uvv in saved.items():
        me.uv_layers['UVMap'].data[li].uv = uvv


def join_parts(body, extra_bm, name, coll, keep_uv_mats=KEEP_UV):
    """body (object from the skin graph, all CALICO) + extra bmesh (ears, eyes,
    ribbon...) -> one object with box UVs on everything but the ribbon."""
    me = body.data
    me.materials.clear()
    for m in materials():
        me.materials.append(m)
    for p in me.polygons:
        p.material_index = CALICO
    bm = bmesh.new()
    bm.from_mesh(me)
    uv = bm.loops.layers.uv.verify()
    tmp = bpy.data.meshes.new('_tmp')
    extra_bm.to_mesh(tmp)
    extra_bm.free()
    bm.from_mesh(tmp)
    bpy.data.meshes.remove(tmp)
    bm.to_mesh(me)
    bm.free()
    body.name = name
    me.name = name
    # remember the ribbon's own UVs, tile the rest at world scale, put them back
    keep = {}
    if me.uv_layers:
        for p in me.polygons:
            if p.material_index in keep_uv_mats:
                for li in p.loop_indices:
                    keep[li] = tuple(me.uv_layers[0].data[li].uv)
    mm.box_uv(body)
    for li, uvv in keep.items():
        me.uv_layers['UVMap'].data[li].uv = uvv
    for p in me.polygons:
        p.use_smooth = p.material_index in (CALICO, RIBBON, INNER_EAR, EYE, BUTTON, EYE_IMG, NOSE, PALE)
    return body


def surface(bvh, origin, direction, inset=0.0):
    """Where a ray from inside the body meets its skin (or None)."""
    hit = bvh.ray_cast(Vector(origin), Vector(direction).normalized(), 1.0)
    if hit[0] is None:
        return None
    return hit[0] - hit[1] * inset


def head_top(bvh, x, y, z_above):
    p = surface(bvh, (x, y, z_above), (0, 0, -1))
    return p


def sewn(bm, bvh, centre, axis, radius_guess, n=16):
    """A seam round a limb, its stitches lying on the skin: rays out from the
    limb's centre, thread a hair proud of the surface."""
    c = Vector(centre)
    pts = []
    for k in range(n):
        a = math.tau * k / n
        d = Vector((math.cos(a), math.sin(a), 0)) if axis == 'z' else Vector((math.cos(a), 0, math.sin(a)))
        p = surface(bvh, c, d, inset=-0.0008)
        pts.append(p if p is not None else c + d * radius_guess)
    for k in range(0, n, 1):                       # running stitch: every other segment
        if k % 2 == 0:
            mm.add_cylinder_between(bm, pts[k], pts[(k + 1) % n], 0.0012, 4, THREAD, caps=False)


def sewn_line(bm, bvh, centre, pts_dirs):
    c = Vector(centre)
    pts = [surface(bvh, c, d, inset=-0.0008) for d in pts_dirs]
    pts = [p for p in pts if p is not None]
    for k in range(0, len(pts) - 1, 2):
        mm.add_cylinder_between(bm, pts[k], pts[k + 1], 0.0012, 4, THREAD, caps=False)


def head_parts(bm, toy, bvh=None):
    """Ears, eyes, nose (and for the toy: seams, button eyes, the mended ear)."""
    if toy:
        h, s = Vector((0, -0.04, 0.3)), 0.075
        for sx, mended in ((-1, True), (1, False)):
            top = head_top(bvh, sx * 0.045, -0.035, 0.6) if bvh else None
            z = (top.z - 0.012) if top is not None else 0.335
            ear(bm, (sx * 0.045, -0.035, z), (sx * 0.25, 0.05, 1.0), 0.06, CALICO, INNER_EAR, mended=mended)
        for sx in (-1, 1):                                          # button eyes, sewn on
            c = Vector((sx * 0.032, -0.118, 0.315))
            mm.add_cylinder_between(bm, c, c + Vector((0, -0.006, 0)), 0.012, 12, BUTTON)
            for hx, hz in ((-0.004, -0.004), (0.004, 0.004)):
                mm.add_cylinder_between(bm, c + Vector((hx, -0.0062, hz)), c + Vector((-hx, -0.0062, -hz)), 0.0012, 4, THREAD)
        n = Vector((0, -0.152, 0.29))
        v = [bm.verts.new(n + Vector(p)) for p in ((-0.012, 0, 0.006), (0.012, 0, 0.006), (0, -0.004, -0.008))]
        f = bm.faces.new(v); f.material_index = NOSE
        mm.add_cylinder_between(bm, n + Vector((0, -0.004, -0.008)), n + Vector((0, -0.002, -0.022)), 0.0015, 4, THREAD)
        # seams lying on the skin: where each paw was joined on, and down the face and chest
        if bvh:
            for c, ax in (((-0.05, -0.08, 0.05), 'z'), ((0.05, -0.08, 0.05), 'z'),
                          ((-0.075, -0.11, 0.032), 'y'), ((0.075, -0.11, 0.032), 'y')):
                sewn(bm, bvh, c, ax, 0.03)
            sewn_line(bm, bvh, (0, -0.04, 0.3), [(0, -math.cos(math.radians(a)), math.sin(math.radians(a)))
                                                for a in range(80, 20, -6)])
            sewn_line(bm, bvh, (0, 0.0, 0.16), [(0, -1, math.tan(math.radians(a))) for a in range(-40, 20, 6)])
    else:
        cat_head(bm)
        # no ribbon (writing ruled the NOVEL ribbon out): the collar alone, the name on its tag


def cat_head(bm, c=None, dims=(0.054, 0.047, 0.043), eye_mat=EYE_IMG, coat=CALICO, nose_mat=NOSE):
    """The living calico's head (the art pass): the sculpted shell over the skin's head, eyes in their sockets
    with lids, cupped ears (the left one mended in green thread), the nose, mouth and whiskers."""
    c = Vector(c) if c is not None else Vector((0, -0.24, 0.302 + GROUND))
    socks, nose = head_shell(bm, c, dims, coat, muzzle=0.45, muzzle_len=0.75, socket=(0.42, 0.2), socket_depth=0.15, snout_narrow=0.38)
    for s, sp in zip((-1, 1), socks):
        eye_with_lids(bm, sp + Vector((-s * 0.001, 0.0045, 0)), 0.0098, eye_mat, coat, look=Vector((s * 0.28, -1, 0.04)))
        ear_cup(bm, c + Vector((s * 0.03, 0.006, dims[2] * 0.78)), Vector((s * 0.32, 0.08, 1.0)), Vector((s * 0.4, -1, 0.1)),
                0.047, 0.022, coat, INNER_EAR, INNER_FUR, mended=(s < 0))
    nose_mouth(bm, nose + Vector((0, -0.002, 0.003)), 0.0065, nose_mat, MOUTH, WHISKER, pad_x=0.014)


def bvh_of(ob):
    from mathutils.bvhtree import BVHTree
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    t = BVHTree.FromBMesh(bm)
    bm.free()
    return t


def build_plush(coll):
    nodes, edges = cat_graph(toy=True)
    body = skin_body('SM_Plush_Calico', nodes, edges, coll, subsurf=2)
    bm = bmesh.new()
    head_parts(bm, toy=True, bvh=bvh_of(body))
    ob = join_parts(body, bm, 'SM_Plush_Calico', coll)
    # the pale band round the neck where a collar was: the fur in a thin ring there, worn flat and paler
    for p in ob.data.polygons:
        c = p.center
        if p.material_index == CALICO and 0.229 <= c.z <= 0.247 and abs(c.y + 0.03) < 0.085 and abs(c.x) < 0.085:
            p.material_index = PALE
    mm.collider_box('COL_Plush_Calico', (-0.13, -0.15, 0), (0.13, 0.17, 0.42), coll)
    mm.socket('SOCKET_Grip', (0, 0.0, 0.2), coll, held=True, item='calico-cat')
    mm.socket('SOCKET_Collar', (0, -0.03, 0.238), coll, holds='SM_WakefulCollar', puzzle='bedroom.wake-novel',
              note='fasten the collar here: the toy is swapped for SK_Novel, which wakes on this spot')
    return ob


def tag_uv(ob):
    """The tag's faces get the whole collartag image (planar over X/Z), not world tiling."""
    me = ob.data
    uvl = me.uv_layers['UVMap']
    vs = [me.vertices[i].co for p in me.polygons if p.material_index == TAG for i in p.vertices]
    if not vs:
        return
    lo = [min(v[k] for v in vs) for k in range(3)]
    hi = [max(v[k] for v in vs) for k in range(3)]
    up = 2 if hi[2] - lo[2] >= hi[1] - lo[1] else 1          # a standing tag reads over X/Z, one lying flat over X/Y
    for p in me.polygons:
        if p.material_index != TAG:
            continue
        for li in p.loop_indices:
            v = me.vertices[me.loops[li].vertex_index].co
            uvl.data[li].uv = ((v.x - lo[0]) / max(1e-6, hi[0] - lo[0]), (v[up] - lo[up]) / max(1e-6, hi[up] - lo[up]))


def lay_down(bm, verts, centre, radius, angle):
    """Roll a collar's band over, about the circle it runs round, by `angle` (radians): its woven face turns up toward the
    eye, as a collar dropped on the floor lies. The band keeps its size, and comes to rest on z = 0."""
    c = Vector(centre)
    ca, sa = math.cos(angle), math.sin(angle)
    for v in verts:
        d = v.co - c
        r = math.hypot(d.x, d.y)
        u = Vector((d.x / r, d.y / r, 0)) if r > 1e-9 else Vector((1, 0, 0))
        dr, dz = r - radius, d.z
        r2, z2 = radius + dr * ca + dz * sa, -dr * sa + dz * ca
        v.co = c + u * r2 + Vector((0, 0, z2))
    low = min(v.co.z for v in verts)
    for v in verts:
        v.co.z -= low


def build_collar(coll):
    """The wakeful collar as an item: the woven ribbon, its buckle, the bell and the NOVEL tag (the art pass). Lying on the
    floor the band is rolled 70 degrees over, so its three colours face up rather than only its thin edge (issue 159); the bell
    and tag lie beside it in the open, where they catch the light."""
    bm = bmesh.new()
    r = 0.038 + 0.00125                                        # the middle of the band's thickness
    ribbon_collar(bm, (0, 0, 0.0065), 0.038, bell=False)
    lay_down(bm, list(bm.verts), (0, 0, 0.0065), r, math.radians(70))
    out = max(math.hypot(v.co.x, v.co.y) for v in bm.verts)
    bpos = Vector((0, -out - 0.0035, 0.0048))                  # the bell rests on the floor in front of the band
    vs, b2 = _sphere_verts(bm, (12, 8))
    for v in vs:
        v.co = bpos + v.co * 0.0048
    _faces_of(bm, b2, BRASS)
    mm.add_cylinder_between(bm, bpos + Vector((0, 0.003, 0.002)), bpos + Vector((0, 0.0075, 0.0015)), 0.0011, 4, BRASS)
    mm.add_box(bm, (bpos.x - 0.0035, bpos.y - 0.0049, bpos.z - 0.0012), (bpos.x + 0.0035, bpos.y - 0.0044, bpos.z - 0.0006), BUTTON)
    t = Vector((0.0145, -out - 0.002, 0.0007))                 # the NOVEL tag, lying flat, face up
    mm.add_box(bm, (t.x - 0.0075, t.y - 0.0048, 0.0001), (t.x + 0.0075, t.y + 0.0048, 0.0013), TAG)
    mm.add_cylinder_between(bm, t + Vector((-0.004, 0.0048, 0.0007)), t + Vector((-0.006, 0.0085, 0.0012)), 0.0008, 4, BRASS)
    ob = mm.new_object('SM_WakefulCollar', bm, coll, materials())
    box_uv_keep(ob)
    tag_uv(ob)
    mm.collider_box('COL_WakefulCollar', (-0.045, -0.052, 0), (0.045, 0.045, 0.024), coll)
    mm.socket('SOCKET_Grip', (0, 0.038, 0.0065), coll, held=True, item='wakeful-collar')
    mm.socket('SOCKET_Bell', (0, -0.047, 0.0), coll, audio='collar.bell', note='silent until worn')
    return ob


def coat_material(name, base, patches=(), fur=0.15, rough=0.9):
    """A seamless coat for a living animal (the art pass): colours from noise in the model's own space, so no
    projection seam cuts a patch into rectangles, and fur from a bump stretched along the body's height. The
    bake folds it into the mesh's atlas (base colour and normal). patches: [(colour, scale, threshold, offset)]
    laid in order over the base."""
    k = f'MM_coat_{name}'
    if k in bpy.data.materials:
        return bpy.data.materials[k]
    m = bpy.data.materials.new(k)
    m.use_nodes = True
    nt = m.node_tree
    b = nt.nodes['Principled BSDF']
    tc = nt.nodes.new('ShaderNodeTexCoord')
    col = nt.nodes.new('ShaderNodeRGB'); col.outputs[0].default_value = (*mm.srgb_to_linear(base), 1)
    last = col.outputs[0]
    for i, (c, scale, thr, off) in enumerate(patches):
        mp = nt.nodes.new('ShaderNodeMapping'); mp.inputs['Location'].default_value = off
        nt.links.new(tc.outputs['Object'], mp.inputs['Vector'])
        nz = nt.nodes.new('ShaderNodeTexNoise'); nz.inputs['Scale'].default_value = scale
        nz.inputs['Detail'].default_value = 1.5; nz.inputs['Roughness'].default_value = 0.45
        nt.links.new(mp.outputs['Vector'], nz.inputs['Vector'])
        mr = nt.nodes.new('ShaderNodeMapRange')
        mr.inputs['From Min'].default_value = thr - 0.015; mr.inputs['From Max'].default_value = thr + 0.015
        nt.links.new(nz.outputs['Fac'], mr.inputs['Value'])
        pc = nt.nodes.new('ShaderNodeRGB'); pc.outputs[0].default_value = (*mm.srgb_to_linear(c), 1)
        mix = nt.nodes.new('ShaderNodeMix'); mix.data_type = 'RGBA'
        nt.links.new(mr.outputs['Result'], mix.inputs['Factor'])
        nt.links.new(last, mix.inputs[6]); nt.links.new(pc.outputs[0], mix.inputs[7])
        last = mix.outputs[2]
    # fine fur: a little tone variation, and strands as a bump stretched along z
    mpf = nt.nodes.new('ShaderNodeMapping'); mpf.inputs['Scale'].default_value = (1.0, 1.0, 0.18)
    nt.links.new(tc.outputs['Object'], mpf.inputs['Vector'])
    nf = nt.nodes.new('ShaderNodeTexNoise'); nf.inputs['Scale'].default_value = 420; nf.inputs['Detail'].default_value = 2
    nt.links.new(mpf.outputs['Vector'], nf.inputs['Vector'])
    tone = nt.nodes.new('ShaderNodeMix'); tone.data_type = 'RGBA'; tone.blend_type = 'MULTIPLY'
    tone.inputs['Factor'].default_value = 0.18
    nt.links.new(last, tone.inputs[6]); nt.links.new(nf.outputs['Color'], tone.inputs[7])
    nt.links.new(tone.outputs[2], b.inputs['Base Color'])
    bump = nt.nodes.new('ShaderNodeBump'); bump.inputs['Strength'].default_value = fur; bump.inputs['Distance'].default_value = 0.0006
    nt.links.new(nf.outputs['Fac'], bump.inputs['Height'])
    nt.links.new(bump.outputs['Normal'], b.inputs['Normal'])
    b.inputs['Roughness'].default_value = rough
    m['mm_tile_m'] = 1.0
    return m


CALICO_PATCHES = [('#C9772F', 5.0, 0.57, (0, 0, 0)), ('#2A2420', 6.0, 0.6, (11.3, 4.1, 7.7))]


def build_cat_mesh(coll):
    nodes, edges = cat_graph(toy=False)
    body = skin_body('SK_Novel_Mesh', nodes, edges, coll, subsurf=1)
    bm = bmesh.new()
    head_parts(bm, toy=False, bvh=bvh_of(body))
    ribbon_collar(bm, (0, -0.19, 0.252 + GROUND), 0.049)
    ob = join_parts(body, bm, 'SK_Novel_Mesh', coll)
    tag_uv(ob)                                                      # the NOVEL tag's own UVs (it was one texel before)
    ob.data.materials[CALICO] = coat_material('calico', '#F1E9DC', CALICO_PATCHES)   # seamless patches (the art pass)
    return ob, nodes


# ------------------------------------------------------------------ rig --
# Small-quadruped bone names (art/rigs/small_quadruped.json): reuse for any
# Guise kind on four legs; birds keep the socket and clip names.
def rig_bones(n):
    P = lambda k: Vector(n[k][0])
    B = [('root', None, Vector((0, 0.0, 0.0)), Vector((0, -0.12, 0.0))),
         ('pelvis', 'root', P('hip'), P('mid')),
         ('spine', 'pelvis', P('mid'), P('chest')),
         ('chest', 'spine', P('chest'), P('neck')),
         ('neck', 'chest', P('neck'), P('head')),
         ('head', 'neck', P('head'), P('muzzle')),
         ('ear_L', 'head', P('head') + Vector((-0.033, 0.01, 0.04)), P('head') + Vector((-0.04, 0.02, 0.085))),
         ('ear_R', 'head', P('head') + Vector((0.033, 0.01, 0.04)), P('head') + Vector((0.04, 0.02, 0.085))),
         ('tail_01', 'pelvis', P('hip'), P('tail2')), ('tail_02', 'tail_01', P('tail2'), P('tail3')),
         ('tail_03', 'tail_02', P('tail3'), P('tail4')), ('tail_04', 'tail_03', P('tail4'), P('tail5')),
         ('tail_05', 'tail_04', P('tail5'), P('tail5') + Vector((0, 0.005, 0.062)))]
    for s in 'LR':
        B += [(f'upperarm_{s}', 'chest', P(f'sh{s}'), P(f'el{s}')), (f'forearm_{s}', f'upperarm_{s}', P(f'el{s}'), P(f'wr{s}')),
              (f'paw_front_{s}', f'forearm_{s}', P(f'wr{s}'), P(f'pa{s}')),
              (f'thigh_{s}', 'pelvis', P(f'hp{s}'), P(f'kn{s}')), (f'shin_{s}', f'thigh_{s}', P(f'kn{s}'), P(f'ho{s}')),
              (f'paw_hind_{s}', f'shin_{s}', P(f'ho{s}'), P(f'hf{s}'))]
    return B


def build_rig(mesh_ob, nodes, coll):
    arm = bpy.data.armatures.new('SK_Novel_Rig')
    rig = bpy.data.objects.new('SK_Novel', arm)
    coll.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    for o in bpy.context.view_layer.objects: o.select_set(False)
    rig.select_set(True)
    bpy.ops.object.mode_set(mode='EDIT')
    eb = {}
    X = Vector((1, 0, 0))
    for name, parent, h, t in rig_bones(nodes):
        b = arm.edit_bones.new(name)
        b.head, b.tail = h, t
        d = (t - h).normalized()
        b.align_roll(d.cross(X) if abs(d.dot(X)) < 0.95 else Vector((0, 0, 1)))
        if parent:
            b.parent = eb[parent]
            b.use_connect = False
        eb[name] = b
    bpy.ops.object.mode_set(mode='OBJECT')
    # weights: by distance to each bone segment (robust for the ears, eyes, collar islands)
    segs = [(b.name, b.head_local.copy(), b.tail_local.copy()) for b in arm.bones if b.name != 'root']
    me = mesh_ob.data
    groups = {n: mesh_ob.vertex_groups.new(name=n) for n, _, _ in segs}
    # the groin: midline vertices between the hind legs, above the knees, follow the pelvis, not both thighs
    # (pulled equally by two thighs folding forward they drew a fin between the legs when sitting)
    hx = abs(arm.bones['thigh_L'].head_local.x)
    knee_z = arm.bones['shin_L'].head_local.z
    for v in me.vertices:
        p = v.co
        ds = []
        for n, a, b in segs:
            ab = b - a
            t = max(0.0, min(1.0, (p - a).dot(ab) / max(1e-9, ab.dot(ab))))
            ds.append((((a + ab * t) - p).length, n, t))
        ds.sort()
        top = [(d, n) for d, n, _ in ds[:3]]
        ws = [1.0 / (d ** 4 + 1e-10) for d, _ in top]
        # the tail's first bone starts in the middle of the hips: the rump round it follows the pelvis, and
        # the tail takes over along its first third (it dragged the rump's underside through the floor when sitting)
        tt = {n: t for _, n, t in ds[:3]}
        ws = [w * min(1.0, max(0.0, (tt[n] - 0.3) / 0.3)) if n == 'tail_01' else w for w, (_, n) in zip(ws, top)]
        if sum(ws) < 1e-9:
            top, ws = [(0.0, 'pelvis')], [1.0]
        medial = max(0.0, 1.0 - abs(p.x) / (0.4 * hx)) if p.z > knee_z else 0.0
        if medial > 0 and any(n.startswith(('thigh_', 'shin_')) for _, n in top):
            ws = [w * (1.0 - medial) if n.startswith(('thigh_', 'shin_')) else w for w, (_, n) in zip(ws, top)]
            if 'pelvis' not in [n for _, n in top]:
                top = top + [(0.0, 'pelvis')]
                ws = ws + [medial * max(ws + [1e-6]) + 1e-6]
        s = sum(ws)
        for (d, n), w in zip(top, ws):
            if w / s > 0.02:
                groups[n].add([v.index], w / s, 'REPLACE')
    # rigid islands (everything but the body: ears, eyes, nose, ribbon, collar cords, bell) go
    # wholly with one bone: the collar and ribbon with the neck, the rest with the nearest bone
    bm = bmesh.new(); bm.from_mesh(me); bm.verts.ensure_lookup_table()
    seen, islands = set(), []
    for v0 in bm.verts:
        if v0.index in seen:
            continue
        stack, isl = [v0], []
        seen.add(v0.index)
        while stack:
            v = stack.pop(); isl.append(v.index)
            for e in v.link_edges:
                o = e.other_vert(v)
                if o.index not in seen:
                    seen.add(o.index); stack.append(o)
        islands.append(isl)
    bm.free()
    islands.sort(key=len, reverse=True)
    neck_c = Vector((0, -0.19, 0.26 + GROUND))
    for isl in islands[1:]:
        cen = sum((me.vertices[i].co for i in isl), Vector()) / len(isl)
        if (cen - neck_c).length < 0.065:
            g = 'neck'
        else:
            best = None
            for n, a_, b_ in segs:
                ab = b_ - a_
                t = max(0.0, min(1.0, (cen - a_).dot(ab) / max(1e-9, ab.dot(ab))))
                d = ((a_ + ab * t) - cen).length
                if best is None or d < best[0]:
                    best = (d, n)
            g = best[1]
        for vi in isl:
            for gg in mesh_ob.vertex_groups:
                gg.remove([vi])
            groups[g].add([vi], 1.0, 'REPLACE')
    mesh_ob.parent = rig
    mod = mesh_ob.modifiers.new('rig', 'ARMATURE')
    mod.object = rig
    # sockets on bones (empties parented to bones)
    def bone_socket(name, bone, loc, **props):
        e = bpy.data.objects.new(name, None)
        e.empty_display_size = 0.02
        coll.objects.link(e)
        e.parent = rig
        e.parent_type = 'BONE'
        e.parent_bone = bone
        bm_ = arm.bones[bone]
        e.matrix_world = rig.matrix_world @ Matrix.Translation(Vector(loc))
        for k, v in props.items():
            e[k] = v
        return e
    bone_socket('SOCKET_Collar', 'neck', (0, -0.19, 0.252 + GROUND), note='the wakeful collar (worn)')
    bone_socket('SOCKET_Bell', 'neck', (0, -0.242, 0.244 + GROUND), audio='collar.bell', note='rings very quietly when Novel moves')
    bone_socket('SOCKET_Mouth', 'head', (0, -0.31, 0.28 + GROUND), holds='a book, spine in the teeth', use='fetch')
    bone_socket('SOCKET_PetHead', 'head', (0, -0.235, 0.36 + GROUND), use='pet', note='where the hand goes')
    bone_socket('SOCKET_PetBack', 'spine', (0, 0.0, 0.3 + GROUND), use='pet')
    bone_socket('SOCKET_Ground', 'root', (0, 0.0, 0.0), note='feet on the floor; the game moves this')
    return rig


# ----------------------------------------------------------- animation --
# PITCH: poses below are written so that a positive first angle pitches a
# forward-pointing bone's tip DOWN (key() flips the sign onto the bone's local
# X, which is the cat's lateral axis). Z is the bone's own lateral swing.
def key(rig, frame, pose):
    """pose: {bone: (rx, ry, rz) degrees} or {bone: {'rot': (...), 'loc': (...)}}"""
    for name, v in pose.items():
        pb = rig.pose.bones[name]
        pb.rotation_mode = 'XYZ'
        if isinstance(v, dict):
            if 'loc' in v:
                pb.location = Vector(v['loc'])
                pb.keyframe_insert('location', frame=frame)
            v = v.get('rot', (0, 0, 0))
        pb.rotation_euler = (-math.radians(v[0]), math.radians(v[1]), math.radians(v[2]))   # see PITCH below
        pb.keyframe_insert('rotation_euler', frame=frame)


def all_bones(rig):
    return [b.name for b in rig.pose.bones]


def new_action(rig, name):
    act = bpy.data.actions.new(name)
    act.use_fake_user = True
    rig.animation_data_create()
    rig.animation_data.action = act
    for pb in rig.pose.bones:
        pb.rotation_mode = 'XYZ'
        pb.rotation_euler = (0, 0, 0)
        pb.location = (0, 0, 0)
    return act


def rest(rig):
    r = {b: (0, 0, 0) for b in all_bones(rig)}
    r['root'] = {'loc': (0, 0, 0), 'rot': (0, 0, 0)}           # keyed in every clip
    return r


# ---- a planar two-bone solver: every leg bends in the cat's YZ plane, so a pose
# is a set of pitches. phi = a bone's direction angle in (-Y, Z): 0 = forward,
# 90 = up. A pose value v (degrees, positive = tip down) lowers phi by v for the
# bone and everything below it.
def _phi(d):
    return math.degrees(math.atan2(d[1], -d[0]))


def _rot(v, deg):
    """rotate a (y, z) vector's phi by deg"""
    a = math.radians(deg)
    u = (-v[0], v[1])
    u = (u[0] * math.cos(a) - u[1] * math.sin(a), u[0] * math.sin(a) + u[1] * math.cos(a))
    return (-u[0], u[1])


def fk(nodes, pose, root_dz=0.0):
    """World (y, z) head/tail and accumulated pitch per bone, for pitch-only poses."""
    out = {}
    for name, parent, h, t in rig_bones(nodes):
        hv, tv = (h.y, h.z), (t.y, t.z)
        v = pose.get(name, (0, 0, 0))
        v = v['rot'][0] if isinstance(v, dict) else v[0]
        if parent is None:
            head = (hv[0], hv[1] + root_dz)
            acc = v
        else:
            ph, pacc, prest = out[parent]['head'], out[parent]['acc'], out[parent]['rest_head']
            d = _rot((hv[0] - prest[0], hv[1] - prest[1]), -pacc)
            head = (ph[0] + d[0], ph[1] + d[1])
            acc = pacc + v
        d = _rot((tv[0] - hv[0], tv[1] - hv[1]), -acc)
        out[name] = dict(head=head, tail=(head[0] + d[0], head[1] + d[1]), acc=acc, rest_head=hv,
                         rest_phi=_phi((tv[0] - hv[0], tv[1] - hv[1])), parent=parent,
                         length=math.hypot(tv[0] - hv[0], tv[1] - hv[1]))
    return out


def solve_leg(nodes, pose, root_dz, upper, lower, foot, target, foot_phi, bend):
    """Set upper/lower so lower's tail reaches target (y, z); foot to world foot_phi.
    bend: 'back' (an elbow) or 'fwd' (a knee) picks the joint side."""
    f = fk(nodes, pose, root_dz)
    J = f[upper]['head']
    L1, L2 = f[upper]['length'], f[lower]['length']
    dy, dz = target[0] - J[0], target[1] - J[1]
    D = max(1e-6, min(L1 + L2 - 1e-5, math.hypot(dy, dz)))
    base = _phi((dy, dz))
    c = max(-1.0, min(1.0, (L1 * L1 + D * D - L2 * L2) / (2 * L1 * D)))
    best = None
    for sgn in (1, -1):
        p1 = base + sgn * math.degrees(math.acos(c))
        k = _rot((-L1, 0.0), p1)                            # phi 0 is (-1, 0) in (y, z)
        knee = (J[0] + k[0], J[1] + k[1])
        score = knee[0] if bend == 'back' else -knee[0]
        if best is None or score > best[0]:
            best = (score, p1, knee)
    _, p1, knee = best
    p2 = _phi((target[0] - knee[0], target[1] - knee[1]))
    acc_parent = f[f[upper]['parent']]['acc']
    acc1 = f[upper]['rest_phi'] - p1
    acc2 = f[lower]['rest_phi'] - p2
    acc3 = f[foot]['rest_phi'] - foot_phi
    pose[upper] = (acc1 - acc_parent, 0, 0)
    pose[lower] = (acc2 - acc1, 0, 0)
    pose[foot] = (acc3 - acc2, 0, 0)
    return pose


def planted(nodes, body, root_dz, front, hind):
    """A pose from a body (root drop + spine pitches) with all four paws placed:
    front/hind = (dy from the shoulder / hip joint, z, foot phi, bend)."""
    pose = dict(body)
    for s in 'LR':
        f = fk(nodes, pose, root_dz)
        J = f[f'upperarm_{s}']['head']
        solve_leg(nodes, pose, root_dz, f'upperarm_{s}', f'forearm_{s}', f'paw_front_{s}',
                  (J[0] + front[0], front[1]), front[2], front[3])
        f = fk(nodes, pose, root_dz)
        J = f[f'thigh_{s}']['head']
        solve_leg(nodes, pose, root_dz, f'thigh_{s}', f'shin_{s}', f'paw_hind_{s}',
                  (J[0] + hind[0], hind[1]), hind[2], hind[3])
    pose['root'] = {'loc': (0, 0, root_dz), 'rot': (0, 0, 0)}
    return pose


# tails point back: a NEGATIVE pitch lowers them
TAIL_ROUND = {'tail_01': (-45, 0, 0), 'tail_02': (-8, 0, 40), 'tail_03': (0, 0, 45), 'tail_04': (0, 0, 40), 'tail_05': (0, 0, 30)}
# sitting upright on the haunches (the round of 2026-11-26): the torso stands at about 60 degrees, the hips on the
# floor, the thighs folded flat along the flanks with the knees forward, the front legs straight and apart from the
# chest, and the tail laid on the floor round the near side to the front paws (fitted to the floor, off the body)
SIT_BODY = {'pelvis': (-52, 0, 0), 'spine': (14, 0, 0), 'chest': (18, 0, 0), 'neck': (14, 0, 0), 'head': (2, 0, 0)}
SIT_TAIL = {'tail_01': (-10.1, 0, 48.6), 'tail_02': (-19.6, 0, 102.6), 'tail_03': (-13.4, 0, 43.9),
            'tail_04': (-11.5, 0, 17.7), 'tail_05': (4.2, 0, 13.9)}
LOAF_BODY = dict({'pelvis': (0, 0, 0), 'neck': (30, 0, 0), 'head': (16, 0, 0)},
                 **dict(TAIL_ROUND, tail_01=(-30, 0, 0), tail_02=(-18, 0, 45)))


SIT_HIP_Z = 0.081           # where the hip node sits when sitting: the haunches on the floor (sets each kind's drop)
# the first, hunched sit (the hare keeps it: a hare sits low and round, not upright)
SIT_HUNCHED = dict(body=dict({'pelvis': (-36, 0, 0), 'spine': (0, 0, 0), 'chest': (12, 0, 0), 'neck': (14, 0, 0),
                              'head': (6, 0, 0)}, **dict(TAIL_ROUND, tail_01=(6, 0, 0))),
                   root=-0.106, front=(0.0, 0.036, -40, 'back'), hind=(0.03, 0.02, -4, 'fwd'))


def sit_pose(nodes, tail=None, body=None, root=None, front=(-0.01, 0.036, -40, 'back'), hind=(0.0, 0.02, -4, 'fwd')):
    if body is not None:                                    # a kind's own whole sit (its tail included)
        return planted(nodes, body, root, front=front, hind=hind)
    root = SIT_HIP_Z - nodes['hip'][0][2] if root is None else root
    return planted(nodes, dict(SIT_BODY, **(tail or SIT_TAIL)), root, front=front, hind=hind)


def loaf_pose(nodes):
    return planted(nodes, LOAF_BODY, -0.128, front=(0.06, 0.03, 175, 'back'), hind=(-0.04, 0.022, -4, 'fwd'))


def scaled(pose, k):
    out = {}
    for b, v in pose.items():
        if isinstance(v, dict):
            out[b] = {'loc': tuple(x * k for x in v.get('loc', (0, 0, 0))), 'rot': tuple(x * k for x in v.get('rot', (0, 0, 0)))}
        else:
            out[b] = tuple(x * k for x in v)
    return out


def with_(base, **over):
    p = dict(base)
    p.update(over)
    return p


def make_clips(rig, sit_tail=None, sit=None):
    """The clips; frame ranges are stored on the actions (frame_range). sit_tail: a kind's own wrapped tail;
    sit: a kind's own sit_pose() arguments (the hare's hunched sit)."""
    clips = {}
    R = rest(rig)
    nodes, _ = cat_graph(toy=False)
    SIT = sit_pose(nodes, sit_tail, **(sit or {}))
    CB = SIT['chest'][0]

    def clip(name, frames, fn, loop=True):
        act = new_action(rig, name)
        for f in frames:
            key(rig, f, fn(f))
        act.use_frame_range = True
        act.frame_start, act.frame_end = frames[0], frames[-1]
        act['loop'] = loop
        clips[name] = act
        rig.animation_data.action = None
        return act

    # idle: standing, breathing, the tail's slow swing, an ear flick (3 s)
    def idle(f):
        t = f / 90 * math.tau
        p = dict(R)
        p.update({'chest': (1.5 * math.sin(t * 2), 0, 0), 'neck': (-4 + 2 * math.sin(t), 0, 3 * math.sin(t * 0.5)),
                  'tail_01': (-10, 0, 12 * math.sin(t)), 'tail_02': (0, 0, 14 * math.sin(t - 0.6)),
                  'tail_03': (0, 0, 16 * math.sin(t - 1.2)), 'tail_04': (8, 0, 18 * math.sin(t - 1.8)),
                  'tail_05': (20, 0, 18 * math.sin(t - 2.4)),
                  'ear_L': (0, 0, 25 if 60 <= f <= 64 else 0)})
        return p
    clip('idle', list(range(0, 91, 6)), idle)

    # walk / trot: diagonal pairs (front-left with hind-right); in place
    def gait(period, amp, lift, bob):
        def fn(f):
            ph = f / period * math.tau
            p = dict(R)
            for s, off in (('L', 0.0), ('R', math.pi)):
                fph = ph + off
                hph = ph + off + math.pi                      # the diagonal: hind of the other side
                p[f'upperarm_{s}'] = (amp * math.sin(fph), 0, 0)
                p[f'forearm_{s}'] = (-lift * max(0.0, math.cos(fph)), 0, 0)
                p[f'paw_front_{s}'] = (lift * 0.6 * max(0.0, math.cos(fph)), 0, 0)
                p[f'thigh_{s}'] = (amp * math.sin(hph), 0, 0)
                p[f'shin_{s}'] = (lift * max(0.0, math.cos(hph)), 0, 0)
                p[f'paw_hind_{s}'] = (-lift * 0.5 * max(0.0, math.cos(hph)), 0, 0)
            p['root'] = {'loc': (0, 0, bob * abs(math.sin(ph))), 'rot': (0, 0, 0)}
            p['spine'] = (0, 0, 2.5 * math.sin(ph))
            p['neck'] = (-6 + 2 * math.sin(ph * 2), 0, 0)
            p['tail_01'] = (-25, 0, 6 * math.sin(ph))
            p['tail_02'] = (-5, 0, 8 * math.sin(ph - 0.7))
            p['tail_03'] = (5, 0, 10 * math.sin(ph - 1.4))
            p['tail_04'] = (15, 0, 10 * math.sin(ph - 2.1))
            p['tail_05'] = (25, 0, 8 * math.sin(ph - 2.8))
            return p
        return fn
    clip('walk', list(range(0, 33, 2)), gait(32, 22, 40, 0.004))
    clip('trot', list(range(0, 21, 2)), gait(20, 30, 55, 0.008))

    # sit: settle down over 0.5 s then hold, breathing
    def sit(f):
        if f <= 15:
            return scaled(with_(R, **SIT), f / 15)
        t = (f - 15) / 60 * math.tau
        return with_(with_(R, **SIT), chest=(CB + 1.5 * math.sin(t * 2), 0, 0))
    clip('sit', [0, 5, 10, 15, 30, 45, 60, 75], sit)

    # petted: sitting, the whole weight of a small head into the hand, tail up with a hook, purring (fast breath)
    def petted(f):
        t = f / 60 * math.tau
        lean = 0.5 - 0.5 * math.cos(t)
        return with_(with_(R, **SIT), neck=(18 - 10 * lean, -8 * lean, 0), head=(4, 22 * lean, -10 * lean),
                     chest=(CB + 1.0 * math.sin(t * 6), 0, 0), ear_L=(0, 0, -20 * lean), ear_R=(0, 0, 20 * lean),
                     tail_01=(60, 0, 0), tail_02=(-20, 0, 0), tail_03=(0, 0, 0), tail_04=(10, 0, 0), tail_05=(60, 0, 0))
    clip('petted', list(range(0, 61, 6)), petted)

    # fetch: walking with a book in the teeth: head high, chin level, tail up
    g = gait(32, 20, 36, 0.004)
    def fetch(f):
        p = g(f)
        p.update({'neck': (-18, 0, 0), 'head': (12, 0, 0), 'tail_01': (30, 0, p['tail_01'][2]),
                  'tail_04': (25, 0, p['tail_04'][2]), 'tail_05': (45, 0, p['tail_05'][2])})
        return p
    clip('fetch', list(range(0, 33, 2)), fetch)

    # loaf: asleep at the foot of the bed, paws tucked, tail round
    LOAF = with_(R, **loaf_pose(nodes))
    def loaf(f):
        t = f / 120 * math.tau
        return with_(LOAF, chest=(1.2 * math.sin(t), 0, 0))
    clip('loaf', list(range(0, 121, 20)), loaf)
    return clips


POSES = [('Stand', 'idle', 0), ('Sit', 'sit', 45), ('Petted', 'petted', 30), ('Fetch', 'fetch', 0), ('Loaf', 'loaf', 0),
         ('Walk_0', 'walk', 0), ('Walk_1', 'walk', 8), ('Walk_2', 'walk', 16), ('Walk_3', 'walk', 24),
         ('Fetch_1', 'fetch', 8), ('Fetch_2', 'fetch', 16), ('Fetch_3', 'fetch', 24)]
# what game core shows for each of Novel's states until the engine skins (frames flip at ~8 fps)
STATES = {'stuffed': ['SM_Plush_Calico'], 'stand': ['SM_Novel_Stand'], 'sit': ['SM_Novel_Sit'],
          'walk': ['SM_Novel_Walk_0', 'SM_Novel_Walk_1', 'SM_Novel_Walk_2', 'SM_Novel_Walk_3'],
          'petted': ['SM_Novel_Petted'],
          'carry_book': ['SM_Novel_Fetch', 'SM_Novel_Fetch_1', 'SM_Novel_Fetch_2', 'SM_Novel_Fetch_3'],
          'sleep': ['SM_Novel_Loaf']}


def rig_json():
    return {
        '_doc': ('Small-quadruped rig (art/blender/scripts/build_novel.py): bone names, sockets and clips Novel uses. '
                 "Novel's other kinds (Changeling: SK_Novel_Hare, SK_Novel_Terrier, SK_Novel_Fox, build_novel_kinds.py) use "
                 "these same 25 bones, sockets and clip names, playing the cat's clips on their own proportions. "
                 'Blender frame: faces -Y, Z up, in place (the game moves SOCKET_Ground).'),
        'bones': ['root', 'pelvis', 'spine', 'chest', 'neck', 'head', 'ear_L', 'ear_R',
                  'tail_01', 'tail_02', 'tail_03', 'tail_04', 'tail_05',
                  'upperarm_L', 'forearm_L', 'paw_front_L', 'upperarm_R', 'forearm_R', 'paw_front_R',
                  'thigh_L', 'shin_L', 'paw_hind_L', 'thigh_R', 'shin_R', 'paw_hind_R'],
        'sockets': {'SOCKET_Collar': 'neck: the wakeful collar, worn', 'SOCKET_Bell': 'neck: the bell (audio collar.bell)',
                    'SOCKET_Mouth': 'head: a carried book (fetch)', 'SOCKET_PetHead': 'head: where the hand goes',
                    'SOCKET_PetBack': 'spine: a stroke along the back', 'SOCKET_Ground': 'root: on the floor'},
        'clips': {'idle': 'stand, breathe, tail, an ear flick; loop 3 s', 'walk': 'in place; loop 32 frames',
                  'trot': 'in place; loop 20 frames', 'sit': 'settle (0.5 s) then hold', 'petted': 'sitting, leaning in, purring; loop 2 s',
                  'fetch': 'walking with a book in the mouth; loop 32 frames', 'loaf': 'asleep at the foot of the bed; loop 4 s'},
        'fps': FPS,
        'static_poses': {f'SM_Novel_{n}': f'{c} @ frame {fr}' for n, c, fr in POSES},
        'states': STATES,
        'static_pose_sockets': 'each SM_Novel_* carries the six sockets where the bones put them in that pose '
                               '(SOCKET_Mouth holds the carried book in the carry_book frames)',
    }


def pose_mesh(rig, mesh_ob, clip, frame, name, coll):
    for pb in rig.pose.bones:
        pb.location = (0, 0, 0); pb.rotation_euler = (0, 0, 0)
    rig.animation_data.action = bpy.data.actions[clip]
    bpy.context.scene.frame_set(frame)
    dg = bpy.context.evaluated_depsgraph_get()
    me = bpy.data.meshes.new_from_object(mesh_ob.evaluated_get(dg))
    me.name = name
    ob = bpy.data.objects.new(name, me)
    coll.objects.link(ob)
    ob.matrix_world = Matrix()
    for e in [o for o in rig.children if o.type == 'EMPTY' and o.name.startswith('SOCKET_')]:   # sockets where this pose puts them
        s = bpy.data.objects.new(e.name.split('.')[0] + '.pose', None)
        s.empty_display_size = 0.02
        coll.objects.link(s)
        s.matrix_world = e.matrix_world.copy()
        for k in e.keys():
            s[k] = e[k]
    rig.animation_data.action = None
    return ob


def main(save_blend=True):
    mm.reset_scene()
    root = mm.collection('Novel')
    out = {}
    for name, fn in (('SM_Plush_Calico', build_plush), ('SM_WakefulCollar', build_collar)):
        ob = fn(mm.collection(name, root))
        out[name] = mm.tri_count(ob)
    c = mm.collection('SK_Novel', root)
    mesh, nodes = build_cat_mesh(c)
    out['SK_Novel_Mesh'] = mm.tri_count(mesh)
    if save_blend:
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_novel.blend'))
    return out


def rig_and_animate():
    """After the cat mesh is baked (bake_prop swaps it to the atlas material):
    rig it, make the clips, bake the static poses."""
    c = bpy.data.collections['SK_Novel']
    mesh = bpy.data.objects['SK_Novel_Mesh']
    for o in [o for o in bpy.data.objects if o.name.startswith(('SK_Novel_Rig', 'SM_Novel_')) or '.pose' in o.name or
              (o.name == 'SK_Novel') or (o.type == 'EMPTY' and o.parent and o.parent.name == 'SK_Novel')]:
        bpy.data.objects.remove(o)
    for a in [a for a in bpy.data.actions if a.get('loop') is not None or
              a.name.split('.')[0] in ('idle', 'walk', 'trot', 'sit', 'petted', 'fetch', 'loaf')]:
        bpy.data.actions.remove(a)
    for arm in [a for a in bpy.data.armatures if a.users == 0]:
        bpy.data.armatures.remove(arm)
    mesh.parent = None
    mesh.modifiers.clear()
    mesh.vertex_groups.clear()
    nodes, _ = cat_graph(toy=False)
    rig = build_rig(mesh, nodes, c)
    clips = make_clips(rig)
    pc = mm.collection('Novel_Poses', bpy.data.collections['Novel'])
    made = []
    for n, clip, fr in POSES:
        pc2 = mm.collection(f'SM_Novel_{n}', pc)
        made.append(pose_mesh(rig, mesh, clip, fr, f'SM_Novel_{n}', pc2).name)
    with open(os.path.join(mm.ART, 'rigs', 'small_quadruped.json'), 'w', encoding='utf-8', newline='\n') as f:
        json.dump(rig_json(), f, indent=1)
    return {'clips': list(clips), 'poses': made}


def export_clean(coll, name):
    """export_glb with the sockets' Blender suffixes taken off (SOCKET_Mouth, not SOCKET_Mouth.pose.003)."""
    parked, renamed = [], []
    for e in [o for o in coll.all_objects if o.type == 'EMPTY' and '.' in o.name]:
        clean = e.name.split('.')[0]
        other = bpy.data.objects.get(clean)
        if other is not None and other is not e:
            other.name = clean + '__parked'; parked.append((other, clean))
        old = e.name; e.name = clean; renamed.append((e, old))
    try:
        return mm.export_glb(coll, name)
    finally:
        for e, old in renamed:
            e.name = old
        for o, clean in parked:
            o.name = clean


def export_poses():
    return [mm.glb_mesh_names(export_clean(bpy.data.objects[f'SM_Novel_{n}'].users_collection[0], f'SM_Novel_{n}'))[0][0]
            for n, _, _ in POSES]


def export_skinned():
    """SK_Novel.glb: the rig, the skinned mesh (baked atlas) and every clip."""
    rig = bpy.data.objects['SK_Novel']
    mesh = bpy.data.objects['SK_Novel_Mesh']
    objs = [rig, mesh] + [o for o in rig.children if o.type == 'EMPTY']
    for o in bpy.context.view_layer.objects: o.select_set(False)
    for o in objs: o.select_set(True)
    bpy.context.view_layer.objects.active = rig
    # every clip as an NLA strip so the exporter writes one animation per action
    rig.animation_data.action = None
    for t in list(rig.animation_data.nla_tracks):
        rig.animation_data.nla_tracks.remove(t)
    for act in [a for a in bpy.data.actions if a.get('loop') is not None]:
        tr = rig.animation_data.nla_tracks.new(); tr.name = act.name
        st = tr.strips.new(act.name, int(act.frame_start), act); st.name = act.name
        tr.mute = True
    path = os.path.join(mm.REPO if hasattr(mm, 'REPO') else os.path.dirname(mm.ART), 'project', 'assets', 'models', 'SK_Novel.glb')
    # socket names must be clean in the file (SOCKET_Collar, not SOCKET_Collar.001): park any other
    # object holding the clean name for the export, then put everything back
    parked, renamed = [], []
    for e in [o for o in objs if o.type == 'EMPTY' and '.' in o.name]:
        clean = e.name.split('.')[0]
        other = bpy.data.objects.get(clean)
        if other is not None:
            other.name = clean + '__parked'; parked.append((other, clean))
        old = e.name; e.name = clean; renamed.append((e, old))
    try:
        bpy.ops.export_scene.gltf(filepath=path, export_format='GLB', use_selection=True, export_skins=True,
                                  export_animations=True, export_animation_mode='NLA_TRACKS', export_extras=True,
                                  export_yup=True, export_apply=False)
    finally:
        for e, old in renamed:
            e.name = old
        for o, clean in parked:
            o.name = clean
    return path
