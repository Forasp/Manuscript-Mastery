# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""First-person arms (both): the modelled hand (fp_hand_build.py) mirrored to the left, cardigan sleeves built ring by
ring on the rig's own arm bones, UVs, painted-and-baked textures, weights on the first-person rig (fp_rig.py).

Sleeve: from 60% down the upper arm to 6.5 cm short of the wrist, a little loose, soft folds bunching at the elbow;
a turned-back ribbed cuff (oxblood) 5 cm deep with its rolled edge and inner wall, so the opening has thickness; the
linen shirt cuff showing 2 cm past it. Hands: skin painted per vertex (knuckles and fingertips warmer, palm and the
inside of the wrist lighter, nails pale), multiplied by baked ambient occlusion, then baked to one 2048 map set.

blender -b --python fp_arms_build.py -- <repo> <hand.blend> <out.blend>
"""
import bpy, bmesh, sys, os, math, json, colorsys
import numpy as np
from mathutils import Vector, Matrix
from mathutils.kdtree import KDTree

a = sys.argv[sys.argv.index('--') + 1:]
REPO, HAND, OUT = a[0], a[1], a[2]
TEX = os.path.join(REPO, 'art', 'trials', 'fp_arms', 'textures'); os.makedirs(TEX, exist_ok=True)
SIZE = int(os.environ.get('FP_TEX', '2048'))
out = {}

bpy.ops.wm.open_mainfile(filepath=os.path.join(REPO, 'art', 'trials', 'fp_arms', 'work', 'fp_rig.blend'))
rig = next(o for o in bpy.data.objects if o.type == 'ARMATURE')
B = rig.data.bones
with bpy.data.libraries.load(HAND) as (src, dst):
    dst.objects = [n for n in ('FP_Hand_R', 'FP_Hand_R_hi') if n in src.objects]
for o in dst.objects: bpy.context.scene.collection.objects.link(o)
hand_r = bpy.data.objects['FP_Hand_R']; hi_r = bpy.data.objects.get('FP_Hand_R_hi')
sc = bpy.context.scene


def sel(*obs):
    for o in sc.objects: o.select_set(False)
    for o in obs: o.select_set(True)
    bpy.context.view_layer.objects.active = obs[0]


# ---------------------------------------------------------------- the left hand: a mirror of the right
hand_l = hand_r.copy(); hand_l.data = hand_r.data.copy(); sc.collection.objects.link(hand_l)
bm = bmesh.new(); bm.from_mesh(hand_l.data)
for v in bm.verts: v.co.x = -v.co.x
bmesh.ops.reverse_faces(bm, faces=bm.faces[:])
bm.to_mesh(hand_l.data); bm.free()
hand_l.name = hand_l.data.name = 'FP_Hand_L'
hi_l = None
if hi_r is not None:                                       # the sculpt, mirrored too, for the normal bake
    hi_l = hi_r.copy(); hi_l.data = hi_r.data.copy(); sc.collection.objects.link(hi_l)
    bm = bmesh.new(); bm.from_mesh(hi_l.data)
    for v in bm.verts: v.co.x = -v.co.x
    bmesh.ops.reverse_faces(bm, faces=bm.faces[:])
    bm.to_mesh(hi_l.data); bm.free(); hi_l.name = 'FP_Hand_L_hi'
    hi_r.hide_render = hi_l.hide_render = True          # not in the AO bake (they coincide with the low hands)


# ---------------------------------------------------------------- sleeves
def sleeve(side):
    """Rings along the upper arm's last 40%, the elbow and the forearm; quads, u around, v along."""
    S0, E0 = B[f'upperarm_{side}'].head_local, B[f'upperarm_{side}'].tail_local
    W = B[f'hand_{side}'].head_local
    fx = B[f'forearm_{side}'].matrix_local.to_3x3().col[0]
    path = []
    for t in np.linspace(0.6, 1.0, 7)[:-1]: path.append(S0 + (E0 - S0) * t)
    fdir = (W - E0).normalized()
    end = W - fdir * 0.065
    for t in np.linspace(0.0, 1.0, 22): path.append(E0 + (end - E0) * t)
    # smooth the elbow corner
    P = [path[0]] + [(path[i - 1] + path[i] * 2 + path[i + 1]) / 4 for i in range(1, len(path) - 1)] + [path[-1]]
    n = len(P); seg = 40
    L = [0.0]
    for i in range(1, n): L.append(L[-1] + (P[i] - P[i - 1]).length)
    Lt = L[-1]
    bm = bmesh.new()
    uv_l = bm.loops.layers.uv.new('UVMap')
    mat_l = []
    rings = []
    x_prev = fx
    rnd = np.random.RandomState(7 if side == 'R' else 11)
    phase = rnd.uniform(0, 6.28, 6)
    for i in range(n):
        d = (P[min(i + 1, n - 1)] - P[max(i - 1, 0)]).normalized()
        x = (x_prev - d * x_prev.dot(d)).normalized(); x_prev = x
        z = d.cross(x)
        s = L[i] / Lt                                         # 0 at the upper arm, 1 at the cuff mouth
        r = 0.050 + (0.043 - 0.050) * s                       # loose wool, tapering to the cuff
        elbow = math.exp(-((L[i] - L[6]) / 0.05) ** 2)       # bunching at the elbow
        ring = []
        for k in range(seg):
            th = 2 * math.pi * k / seg
            calm = min(1.0, max(0.0, (0.93 - s) / 0.12))            # no folds under the turned-back cuff
            fold = calm * (0.06 * elbow * math.sin(3 * th + phase[0] + L[i] * 40)
                    + 0.025 * math.sin(2 * th + phase[1] + L[i] * 22)
                    + 0.018 * math.sin(5 * th + phase[2]) * (1 - s))
            rr = r * (1 + fold)
            ring.append(bm.verts.new(P[i] + (x * math.cos(th) * 1.0 + z * math.sin(th) * 0.86) * rr))
        rings.append((ring, s, L[i]))
    for i in range(n - 1):
        for k in range(seg):
            k2 = (k + 1) % seg
            f = bm.faces.new((rings[i][0][k], rings[i][0][k2], rings[i + 1][0][k2], rings[i + 1][0][k]))
            for lp, (uu, vv) in zip(f.loops, ((k, i), (k + 1, i), (k + 1, i + 1), (k, i + 1))):
                lp[uv_l].uv = (uu / seg * 0.5, rings[vv][2] / Lt * 0.62)
            f.material_index = 0
    # the cuff: a turned-back ribbed band over the last 5 cm, its rolled edge, and an inner wall into the sleeve
    cuff_rings = []
    last = rings[-1][0]
    c_end = P[-1]; d_end = fdir
    x = (fx - d_end * fx.dot(d_end)).normalized(); z = d_end.cross(x)
    def ring_at(c, r, ox=1.0, oz=0.86):
        return [bm.verts.new(c + (x * math.cos(2 * math.pi * k / seg) * ox + z * math.sin(2 * math.pi * k / seg) * oz) * r) for k in range(seg)]
    profile = [(-0.052, 0.0478), (-0.030, 0.0486), (-0.008, 0.0484), (0.0, 0.0472), (0.003, 0.0452),   # outer band, the roll
               (0.0, 0.0415), (-0.006, 0.0400), (-0.030, 0.0392)]                                         # inner wall
    prev = None
    for j, (off, r) in enumerate(profile):
        rg = ring_at(c_end + d_end * off, r)
        if prev is not None:
            for k in range(seg):
                k2 = (k + 1) % seg
                f = bm.faces.new((prev[k], prev[k2], rg[k2], rg[k]))
                f.material_index = 1
                for lp, (uu, vv) in zip(f.loops, ((k, j - 1), (k + 1, j - 1), (k + 1, j), (k, j))):
                    lp[uv_l].uv = (0.5 + uu / seg * 0.5, 0.64 + vv / len(profile) * 0.16)
        prev = rg
    # the sleeve's last ring joins the cuff band's start (tucked under it)
    # the linen shirt cuff: a short tube under the cardigan cuff, its edge showing 2 cm past it
    lin = [(-0.045, 0.0335), (0.012, 0.0335), (0.022, 0.0330), (0.024, 0.0315), (0.021, 0.0300), (-0.03, 0.0300)]
    prev = None
    for j, (off, r) in enumerate(lin):
        rg = ring_at(c_end + d_end * off, r, 1.0, 0.82)
        if prev is not None:
            for k in range(seg):
                k2 = (k + 1) % seg
                f = bm.faces.new((prev[k], prev[k2], rg[k2], rg[k]))
                f.material_index = 2
                for lp, (uu, vv) in zip(f.loops, ((k, j - 1), (k + 1, j - 1), (k + 1, j), (k, j))):
                    lp[uv_l].uv = (0.5 + uu / seg * 0.5, 0.82 + vv / len(lin) * 0.16)
        prev = rg
    # cap the open upper end
    top = rings[0][0]
    f = bm.faces.new(top); f.material_index = 0
    for lp in f.loops: lp[uv_l].uv = (0.0, 0.0)
    me = bpy.data.meshes.new(f'FP_Sleeve_{side}'); bm.to_mesh(me); bm.free()
    ob = bpy.data.objects.new(f'FP_Sleeve_{side}', me); sc.collection.objects.link(ob)
    for p in me.polygons: p.use_smooth = True
    return ob


sl_r, sl_l = sleeve('R'), sleeve('L')
out['sleeve_tris'] = sum(len(p.vertices) - 2 for p in sl_r.data.polygons) * 2

# ---------------------------------------------------------------- hands: UVs, painted skin, AO, baked
hands = [hand_r, hand_l]
for h in hands:
    sel(h); bpy.ops.object.mode_set(mode='EDIT'); bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.smart_project(angle_limit=math.radians(60), island_margin=0.006)
    bpy.ops.object.mode_set(mode='OBJECT')
# both hands share one map: the right hand's islands on the left half, the left's on the right half
for h, off in ((hand_r, 0.0), (hand_l, 0.5)):
    uv = h.data.uv_layers.active.data
    for l in uv: l.uv = (off + l.uv[0] * 0.5, l.uv[1])


def skin_colours(h, side):
    """Per-vertex painted skin (sRGB): a warm base, redder knuckles and fingertips, a lighter palm and inner wrist,
    pale nails. Within the art bible's range (#1B1714..#E8DFC6), stylized, no noise."""
    base = Vector((0.78, 0.60, 0.49)); warm = Vector((0.76, 0.49, 0.42)); light = Vector((0.84, 0.66, 0.58))
    nail = Vector((0.84, 0.70, 0.66))
    joints = [B[f'{f}_0{j}_{side}'].head_local for f in ('index', 'middle', 'ring', 'pinky') for j in (1, 2, 3)]
    joints += [B[f'thumb_0{j}_{side}'].head_local for j in (2, 3)]
    tips = [B[f'{f}_03_{side}'].tail_local for f in ('index', 'middle', 'ring', 'pinky', 'thumb')]
    up = Vector((0, 0, 1))
    cols = []
    for v in h.data.vertices:
        p = v.co; n = v.normal
        c = base.copy()
        dk = min((p - j).length for j in joints); dt = min((p - t).length for t in tips)
        c = c.lerp(warm, 0.55 * math.exp(-(dk / 0.011) ** 2) * max(0.0, n.dot(up)) + 0.5 * math.exp(-(dt / 0.012) ** 2))
        c = c.lerp(light, 0.5 * max(0.0, -n.dot(up)))       # the palm and the inside of the wrist
        cols.append(c)
    return cols


nails_tag = []
for h, side in ((hand_r, 'R'), (hand_l, 'L')):
    cols = skin_colours(h, side)
    # nails: the small separate shells joined into the hand (each under 200 verts)
    bm = bmesh.new(); bm.from_mesh(h.data); bm.verts.ensure_lookup_table()
    seen = set(); nailv = set()
    for v in bm.verts:
        if v in seen: continue
        st = [v]; comp = []; seen.add(v)
        while st:
            x = st.pop(); comp.append(x.index)
            for e in x.link_edges:
                y = e.other_vert(x)
                if y not in seen: seen.add(y); st.append(y)
        if len(comp) < 400: nailv.update(comp)
    bm.free()
    for i in nailv: cols[i] = Vector((0.80, 0.66, 0.60))
    # (the nails are painted in texture space after the bake: per vertex they went blocky, round 9)
    att = h.data.color_attributes.new('paint', 'FLOAT_COLOR', 'POINT')
    for i, c in enumerate(cols): att.data[i].color = (c.x ** 2.2, c.y ** 2.2, c.z ** 2.2, 1.0)   # painted in sRGB, baked linear
    out[f'nail_verts_{side}'] = len(nailv)

# bake: AO, then the painted colour x AO into one sRGB base map; a flat-ish ORM
sc.render.engine = 'CYCLES'; sc.cycles.samples = 64; sc.cycles.device = 'CPU'
sc.world = sc.world or bpy.data.worlds.new('w'); sc.world.light_settings.distance = 0.03
img_base = bpy.data.images.new('FP_Hands_basecolor', SIZE, SIZE, alpha=False); img_base.colorspace_settings.name = 'sRGB'
img_ao = bpy.data.images.new('FP_Hands_ao', SIZE, SIZE, alpha=False); img_ao.colorspace_settings.name = 'Non-Color'


def bake_mat(name):
    m = bpy.data.materials.new(name); m.use_nodes = True
    nt = m.node_tree; nt.nodes.clear()
    o = nt.nodes.new('ShaderNodeOutputMaterial'); em = nt.nodes.new('ShaderNodeEmission')
    at = nt.nodes.new('ShaderNodeAttribute'); at.attribute_name = 'paint'
    nt.links.new(at.outputs['Color'], em.inputs['Color']); nt.links.new(em.outputs['Emission'], o.inputs['Surface'])
    tx = nt.nodes.new('ShaderNodeTexImage'); tx.name = 'target'
    return m, tx


hm, htx = bake_mat('MM_FPHands_bake')
for h in hands:
    h.data.materials.clear(); h.data.materials.append(hm)
htx.image = img_ao; hm.node_tree.nodes.active = htx
sel(hand_r, hand_l)
bpy.ops.object.bake(type='AO', use_clear=True, margin=8)
htx.image = img_base
bpy.ops.object.bake(type='EMIT', use_clear=True, margin=8)
b = np.array(img_base.pixels[:], np.float32).reshape(SIZE, SIZE, 4)
ao = np.array(img_ao.pixels[:], np.float32).reshape(SIZE, SIZE, 4)
# nails, per texel: bake each texel's rest position and object-space normal, then paint an ellipse on the back of
# each last phalanx, ending 2 mm short of the tip, pale pink with a lighter free edge and a soft darker rim
img_pos = bpy.data.images.new('pos', SIZE, SIZE, alpha=False, float_buffer=True); img_pos.colorspace_settings.name = 'Non-Color'
img_on = bpy.data.images.new('onrm', SIZE, SIZE, alpha=False, float_buffer=True); img_on.colorspace_settings.name = 'Non-Color'
nt_ = hm.node_tree; em_ = [n for n in nt_.nodes if n.type == 'EMISSION'][0]
geo = nt_.nodes.new('ShaderNodeNewGeometry'); lk = nt_.links.new(geo.outputs['Position'], em_.inputs['Color'])
htx.image = img_pos; bpy.ops.object.bake(type='EMIT', use_clear=True, margin=2)
nt_.links.remove(lk)
htx.image = img_on; bpy.ops.object.bake(type='NORMAL', normal_space='OBJECT', use_clear=True, margin=2)
pos = np.array(img_pos.pixels[:], np.float32).reshape(SIZE, SIZE, 4)[..., :3]
onr = np.array(img_on.pixels[:], np.float32).reshape(SIZE, SIZE, 4)[..., :3] * 2 - 1
ucol = (np.arange(SIZE) + 0.5) / SIZE
for side, half in (('R', ucol < 0.5), ('L', ucol >= 0.5)):
    hm_ = (ao[..., 0] > 0.01) & half[None, :]
    for fn in ('index', 'middle', 'ring', 'pinky', 'thumb'):
        bn = B[f'{fn}_03_{side}']
        h0 = np.array(bn.head_local[:]); R3 = np.array(bn.matrix_local.to_3x3()); Lb = bn.length
        q = (pos - h0) @ R3
        rtip = 0.0104 if fn == 'thumb' else {'index': 0.0091, 'middle': 0.0094, 'ring': 0.0089, 'pinky': 0.0080}[fn]
        nl = 0.0125 if fn == 'thumb' else {'index': 0.0110, 'middle': 0.0115, 'ring': 0.0108, 'pinky': 0.0092}[fn]
        cy = Lb + rtip - 0.002 - nl / 2
        e = (q[..., 0] / (rtip * 0.84)) ** 2 + ((q[..., 1] - cy) / (nl / 2)) ** 2
        ok = hm_ & (q[..., 2] > 0) & ((onr @ R3[:, 2]) > 0.35)
        tip = np.clip((q[..., 1] - (cy + nl * 0.3)) / (nl * 0.2), 0, 1)[..., None]
        nailc = np.array([0.84, 0.69, 0.63]) * (1 - tip) + np.array([0.88, 0.80, 0.72]) * tip
        rim = ok & (e >= 1.0) & (e < 1.35)
        b[..., :3] = np.where(rim[..., None], b[..., :3] * 0.5 + np.array([0.62, 0.42, 0.35]) * 0.5, b[..., :3])
        w_ = np.clip((1.0 - e) / 0.08, 0, 1)[..., None] * ok[..., None]          # a soft edge, a few texels
        b[..., :3] = b[..., :3] * (1 - w_) + nailc * w_
out['nail_texels'] = int(((b[..., 0] > 0) & (ao[..., 0] > 0.01)).sum())
# (round 5) skin detail: the palm's lines and the fingers' creases, per texel from the baked rest position, as the
# nails. In each hand's frame (hand_X at rest: y from the wrist toward the knuckles, u toward the thumb, the palm on
# -Z): the distal and proximal transverse creases and the thenar crease, two wrist creases; on the palm side of every
# finger the base crease and a double crease at the middle joint, a single one at the last; on the thumb its two
# joints; and faint wrinkles over the middle knuckles on the back. A crease darkens the colour, roughens the skin and
# dents the normal (below).
crease = np.zeros((SIZE, SIZE), np.float32)


def line_field(P2, pts, sig):
    """a crease along the polyline pts: a soft dent sigma mm wide, fading out over the last fifth at each end"""
    pts = [np.array(x, np.float32) for x in pts]
    L = np.cumsum([0.0] + [float(np.linalg.norm(b_ - a)) for a, b_ in zip(pts, pts[1:])])
    best = np.full(P2.shape[:-1], 1e9, np.float32); along = np.zeros(P2.shape[:-1], np.float32)
    for k, (a, b_) in enumerate(zip(pts, pts[1:])):
        ab = b_ - a
        t = np.clip(((P2 - a) @ ab) / (ab @ ab), 0, 1)
        d = np.linalg.norm(P2 - (a + t[..., None] * ab), axis=-1)
        m = d < best; best = np.where(m, d, best); along = np.where(m, (L[k] + t * (L[k + 1] - L[k])) / L[-1], along)
    taper = np.clip(np.minimum(along, 1 - along) / 0.2, 0, 1)
    return np.exp(-(best / sig) ** 2) * taper


PALM_LINES = [   # (u, y) mm in the hand's frame (the palm's skin runs to y ~100 at the fingers' base); sigma mm, depth
    ([(-40, 80), (-30, 82), (-18, 84), (-6, 86), (5, 89), (12, 93), (16, 98)], 0.6, 1.0),        # distal transverse
    ([(34, 74), (24, 71), (12, 67), (0, 63), (-12, 60), (-24, 58), (-32, 57)], 0.6, 0.9),        # proximal transverse
    ([(34, 72), (28, 62), (23, 50), (19, 38), (16, 26), (14, 14), (13, 4)], 0.65, 1.0),          # thenar
    ([(-28, -4), (0, -4.5), (26, -4)], 0.45, 0.6), ([(-26, -10), (0, -10.5), (24, -10)], 0.45, 0.45),   # wrist
]
for side, half in (('R', ucol < 0.5), ('L', ucol >= 0.5)):
    sgn = 1 if side == 'R' else -1
    hm_ = (ao[..., 0] > 0.01) & half[None, :]
    hb = B[f'hand_{side}']; R3 = np.array(hb.matrix_local.to_3x3()); h0 = np.array(hb.head_local[:])
    q = (pos - h0) @ R3 * 1000.0
    P2 = np.stack([-sgn * q[..., 0], q[..., 1]], -1)
    palm = hm_ & ((onr @ R3[:, 2]) < -0.2) & (q[..., 1] > -16) & (q[..., 1] < 102)
    for pts, sig, dep in PALM_LINES:
        crease = np.maximum(crease, np.where(palm, dep * line_field(P2, pts, sig), 0))
    for fn in ('index', 'middle', 'ring', 'pinky', 'thumb'):
        for j, ys, dep in ((1, (0.42,), 0.8), (2, (-0.0012, 0.0012), 0.75), (3, (0.0,), 0.6)):
            if fn == 'thumb' and j == 1: continue
            bn = B[f'{fn}_0{j}_{side}']; R3b = np.array(bn.matrix_local.to_3x3()); hb0 = np.array(bn.head_local[:])
            qb = (pos - hb0) @ R3b
            rr = {'index': 0.0092, 'middle': 0.0096, 'ring': 0.0090, 'pinky': 0.0078, 'thumb': 0.0108}[fn]
            nz = onr @ R3b[:, 2]
            under = hm_ & (nz < -0.25) & (np.abs(qb[..., 0]) < rr * 0.95)
            for y0 in ys:
                y0 = y0 * bn.length if j == 1 else y0
                g = dep * np.exp(-(((qb[..., 1] - y0) * 1000) / 0.4) ** 2) * np.clip(1.2 - np.abs(qb[..., 0]) / rr, 0, 1)
                crease = np.maximum(crease, np.where(under, g, 0))
            if j == 2 and fn != 'thumb':                                       # the back of the middle knuckle
                over = hm_ & (nz > 0.3) & (np.abs(qb[..., 0]) < rr * 0.6)
                for y0 in (-0.0028, -0.0004, 0.002):
                    g = 0.35 * np.exp(-(((qb[..., 1] - y0) * 1000) / 0.35) ** 2) * np.clip(1 - np.abs(qb[..., 0]) / (rr * 0.6), 0, 1)
                    crease = np.maximum(crease, np.where(over, g, 0))
b[..., :3] *= (1 - 0.17 * crease[..., None]) * np.array([1.0, 0.97, 0.97])[None, None, :] ** crease[..., None]
out['crease_texels'] = int((crease > 0.3).sum())
b[..., :3] *= (0.55 + 0.45 * ao[..., :1])                     # painted-in occlusion (art bible: AO in the albedo)
img_base.pixels[:] = b.ravel()
# skin mottling: low-frequency warm/cool variation and fine freckle-free grain, inside the hands' islands only
rng = np.random.RandomState(5)
def blur_noise(n, r):
    z = rng.rand(n, n).astype(np.float32)
    k = np.ones(r) / r
    for ax in (0, 1): z = np.apply_along_axis(lambda m: np.convolve(m, k, 'same'), ax, z)
    return (z - z.mean()) / (z.std() + 1e-6)
low = blur_noise(SIZE // 8, 9); low = np.kron(low, np.ones((8, 8), np.float32))[:SIZE, :SIZE]
fine = blur_noise(SIZE, 3)
inside = ao[..., 0] > 0.01
tint = np.stack([1 + 0.035 * low, 1 + 0.02 * low, 1 - 0.01 * low], -1) * (1 + 0.025 * fine)[..., None]
b[..., :3] = np.where(inside[..., None], b[..., :3] * tint, b[..., :3])
img_base.pixels[:] = b.ravel()
for im, nm in ((img_base, 'basecolor'), (img_ao, 'ao')):
    im.filepath_raw = os.path.join(TEX, f'FP_Hands_{nm}.png'); im.file_format = 'PNG'; im.save()
img_nrm = bpy.data.images.new('FP_Hands_normal', SIZE, SIZE, alpha=False); img_nrm.colorspace_settings.name = 'Non-Color'
if hi_r is not None:
    htx.image = img_nrm
    hi_r.hide_render = hi_l.hide_render = False
    for k, (lo_o, hi_o) in enumerate(((hand_r, hi_r), (hand_l, hi_l))):
        sel(lo_o, hi_o); bpy.context.view_layer.objects.active = lo_o
        bpy.ops.object.bake(type='NORMAL', normal_space='TANGENT', use_selected_to_active=True, cage_extrusion=0.002,
                            max_ray_distance=0.006, use_clear=(k == 0), margin=8)
    out['normal_baked'] = True
else:
    img_nrm.pixels[:] = np.tile(np.array([0.5, 0.5, 1.0, 1.0], np.float32), SIZE * SIZE)
# the creases dented into the tangent-space normal (OpenGL: +x along u, +y along v; the height is -crease)
nr = np.array(img_nrm.pixels[:], np.float32).reshape(SIZE, SIZE, 4)
gv, gu = np.gradient(crease)
nv = nr[..., :3] * 2 - 1
nv[..., 0] += 0.6 * gu; nv[..., 1] += 0.6 * gv
nv /= np.linalg.norm(nv, axis=-1, keepdims=True) + 1e-8
nr[..., :3] = nv * 0.5 + 0.5
img_nrm.pixels[:] = nr.ravel()
img_nrm.filepath_raw = os.path.join(TEX, 'FP_Hands_normal.png'); img_nrm.file_format = 'PNG'; img_nrm.save()
# ORM: occlusion, roughness (skin 0.5, rougher in the creases, the nails glossier), no metal
img_orm = bpy.data.images.new('FP_Hands_orm', SIZE, SIZE, alpha=False); img_orm.colorspace_settings.name = 'Non-Color'
orm = np.zeros((SIZE, SIZE, 4), np.float32); orm[..., 3] = 1
orm[..., 0] = np.where(inside, 0.4 + 0.6 * ao[..., 0], 1.0)
nailmask = (b[..., 0] > 0.0) & (np.abs(b[..., 0] - b[..., 1]) < 0.12) & inside & (b[..., 1] > 0.45)
orm[..., 1] = np.where(nailmask, 0.32, 0.48 + 0.18 * (1 - ao[..., 0]) + 0.1 * crease)
img_orm.pixels[:] = orm.ravel()
img_orm.filepath_raw = os.path.join(TEX, 'FP_Hands_orm.png'); img_orm.file_format = 'PNG'; img_orm.save()
for o in (hi_r, hi_l):
    if o is not None: bpy.data.objects.remove(o)
out['ao_mean'] = float(ao[..., 0].mean())

# ---------------------------------------------------------------- sleeves: knit (green), ribbed cuff (oxblood), linen
img_sl = bpy.data.images.new('FP_Sleeves_basecolor', SIZE // 2, SIZE // 2, alpha=False)
H = SIZE // 2
yy, xx = np.mgrid[0:H, 0:H] / H
sl = np.zeros((H, H, 3), np.float32)
green = np.array([0.18, 0.29, 0.23]); green_hi = np.array([0.26, 0.38, 0.30])
ox = np.array([0.26, 0.09, 0.08]); ox_hi = np.array([0.36, 0.14, 0.12])
linen = np.array([0.80, 0.76, 0.66])
knit = 0.5 + 0.5 * np.sin(xx * 2 * np.pi * 60) * np.sin(yy * 2 * np.pi * 90 + np.sin(xx * 2 * np.pi * 60) * 0.8)
sl[:] = green + (green_hi - green) * knit[..., None] * 0.6
rib = 0.5 + 0.5 * np.sin(xx * 2 * np.pi * 80)
cuff = (xx >= 0.5) & (yy >= 0.64) & (yy < 0.81)
sl[cuff] = (ox + (ox_hi - ox) * rib[..., None] * 0.8)[cuff]
lin = (xx >= 0.5) & (yy >= 0.81)
sl[lin] = linen[None, :] * (0.94 + 0.06 * np.sin(yy[lin] * 2 * np.pi * 120))[:, None]
img_sl.pixels[:] = np.concatenate([sl, np.ones((H, H, 1), np.float32)], -1).ravel()
img_sl.filepath_raw = os.path.join(TEX, 'FP_Sleeves_basecolor.png'); img_sl.file_format = 'PNG'; img_sl.save()
hgt = np.zeros((H, H), np.float32)
st_u, st_v = 60, 90                                         # stitches around, rows along (the body's knit)
cu = (xx * st_u) % 1.0; cv = (yy * st_v + 0.5 * np.floor(xx * st_u)) % 1.0
vstitch = np.exp(-((cu - 0.5) / 0.28) ** 2) * (0.6 + 0.4 * np.cos(2 * np.pi * (cv - 0.25 * np.sign(cu - 0.5))))
hgt[:] = vstitch
hgt[cuff] = (0.5 + 0.5 * np.cos(2 * np.pi * xx * 80))[cuff] ** 1.5          # the rib's ridges
hgt[lin] = 0.5 + 0.02 * np.sin(yy[lin] * 2 * np.pi * 300)
gy, gx = np.gradient(hgt)
strength = 3.0
nx, ny = -gx * strength, -gy * strength; nz = np.ones_like(nx)
ln = np.sqrt(nx * nx + ny * ny + nz * nz)
nm_ = np.stack([nx / ln * 0.5 + 0.5, ny / ln * 0.5 + 0.5, nz / ln * 0.5 + 0.5, np.ones_like(nx)], -1)
img_sln = bpy.data.images.new('FP_Sleeves_normal', H, H, alpha=False); img_sln.colorspace_settings.name = 'Non-Color'
img_sln.pixels[:] = nm_.astype(np.float32).ravel()
img_sln.filepath_raw = os.path.join(TEX, 'FP_Sleeves_normal.png'); img_sln.file_format = 'PNG'; img_sln.save()
sl[:] *= (0.85 + 0.15 * hgt)[..., None]                        # the knit's own shading in the colour, as painted
img_sl.pixels[:] = np.concatenate([sl, np.ones((H, H, 1), np.float32)], -1).ravel(); img_sl.save()

# ---------------------------------------------------------------- final materials
def pbr(name, img, rough, nrm=None, orm=None):
    m = bpy.data.materials.new(name); m.use_nodes = True
    nt = m.node_tree; pb = nt.nodes.get('Principled BSDF')
    tx = nt.nodes.new('ShaderNodeTexImage'); tx.image = img
    nt.links.new(tx.outputs['Color'], pb.inputs['Base Color']); pb.inputs['Roughness'].default_value = rough
    if nrm is not None:
        tn = nt.nodes.new('ShaderNodeTexImage'); tn.image = nrm
        nm = nt.nodes.new('ShaderNodeNormalMap'); nt.links.new(tn.outputs['Color'], nm.inputs['Color'])
        nt.links.new(nm.outputs['Normal'], pb.inputs['Normal'])
    if orm is not None:
        to = nt.nodes.new('ShaderNodeTexImage'); to.image = orm
        sp = nt.nodes.new('ShaderNodeSeparateColor'); nt.links.new(to.outputs['Color'], sp.inputs['Color'])
        nt.links.new(sp.outputs['Green'], pb.inputs['Roughness']); nt.links.new(sp.outputs['Blue'], pb.inputs['Metallic'])
    return m


m_h = pbr('MM_FPHands', img_base, 0.55, img_nrm, img_orm)
for h in hands:
    h.data.materials.clear(); h.data.materials.append(m_h)
m_s = pbr('MM_FPSleeves', img_sl, 0.9, img_sln)
for s_ in (sl_r, sl_l):
    s_.data.materials.clear(); s_.data.materials.append(m_s)
    for p in s_.data.polygons: p.material_index = 0

# ---------------------------------------------------------------- weights
def segment_weights(o, side, names, sigma=0.010, smooth=6, post=None):
    from mathutils.geometry import intersect_point_line
    segs = [(nm, B[nm].head_local, B[nm].tail_local) for nm in names]
    for nm in names:
        if nm not in o.vertex_groups: o.vertex_groups.new(name=nm)
    me = o.data; nv = len(me.vertices); idx = {nm: i for i, nm in enumerate(names)}
    Wm = np.zeros((nv, len(names)))
    for v in me.vertices:
        ds = []
        for nm, h, t in segs:
            q, f = intersect_point_line(v.co, h, t)
            q = h if f < 0 else t if f > 1 else q
            ds.append(((v.co - q).length, nm))
        ds.sort(); d0 = ds[0][0]
        for d, nm in ds[:4]: Wm[v.index, idx[nm]] = math.exp(-((d - d0) / sigma) ** 2)
    ev = np.zeros(len(me.edges) * 2, dtype=np.int64); me.edges.foreach_get('vertices', ev); ev = ev.reshape(-1, 2)
    deg = np.bincount(ev.ravel(), minlength=nv).astype(float)[:, None]
    Wm /= Wm.sum(1, keepdims=True)
    if post: Wm = post(np.array([v.co[:] for v in me.vertices]), Wm, idx)
    for _ in range(smooth):
        acc = np.zeros_like(Wm); np.add.at(acc, ev[:, 0], Wm[ev[:, 1]]); np.add.at(acc, ev[:, 1], Wm[ev[:, 0]])
        Wm = 0.5 * Wm + 0.5 * acc / np.maximum(deg, 1)
    Wm /= np.maximum(Wm.sum(1, keepdims=True), 1e-9)
    for nm, gi in idx.items():
        g = o.vertex_groups[nm]
        for i in np.nonzero(Wm[:, gi] > 1e-3)[0]: g.add([int(i)], float(Wm[i, gi]), 'REPLACE')


def palm_weights(side):
    """the director (round 9): the posed hand caved in on the back between the thumb and the index and at the wrist edges,
    though the sculpt is full there: nearest-bone weights let the thumb's and fingers' first bones drag the back of the
    hand. Anatomical weights instead: the palm body (wrist to knuckles) rides the hand bone alone; a band about the
    wrist blends forearm to hand; a band about the knuckle line blends hand to the fingers; the thumb's first bone
    moves the thumb and only part of the thenar, fading out toward the palm."""
    W = np.array(B[f'hand_{side}'].head_local[:]); Wt = np.array(B[f'hand_{side}'].tail_local[:])
    kn = {f: np.array(B[f'{f}_01_{side}'].head_local[:]) for f in ('pinky', 'ring', 'middle', 'index')}
    UP = np.array([0, 0, 1.0]); ac = kn['index'] - kn['pinky']; ac /= np.linalg.norm(ac)
    al = np.cross(UP, ac); al /= np.linalg.norm(al)
    if al.dot(Wt - W) < 0: al = -al
    ku = np.array([(kn[f] - W) @ ac for f in kn]); kv = np.array([(kn[f] - W) @ al for f in kn])
    if ku[0] > ku[-1]: ku, kv = ku[::-1], kv[::-1]
    th = np.array(B[f'thumb_01_{side}'].head_local[:]); tt = np.array(B[f'thumb_01_{side}'].tail_local[:])
    ss = lambda a, b, x: (lambda t: t * t * (3 - 2 * t))(np.clip((x - a) / (b - a), 0, 1))

    def post(co, Wm, idx):
        u = (co - W) @ ac; v = (co - W) @ al
        kline = np.interp(u, ku, kv)
        fa = idx[f'forearm_twist2_{side}']                            # (anim round 2: the wrist rides the twist bones)
        t1 = idx[f'thumb_01_{side}']
        thumbs = [idx[f'thumb_0{j}_{side}'] for j in (1, 2, 3)]
        palm = [i for n_, i in idx.items() if n_.endswith(f'_00_{side}')]     # round 10: the wrist-rooted palm bones
        fing = [i for n_, i in idx.items() if not n_.startswith('forearm') and i not in thumbs and i not in palm]
        # how far along the thumb's first bone (0 at its base, 1 at its tip), and whether the vertex is thumb flesh
        tf = np.clip((co - th) @ (tt - th) / np.dot(tt - th, tt - th), 0, 1.2)
        thumbish = Wm[:, thumbs].sum(1)
        # 1) the thumb's first bone fades from 0 at its base to full at 70% along: the web and thenar stay with the hand
        Wm[:, t1] *= ss(-0.10, 0.60, tf)                              # (10f: 0.0-0.45 folded the web when the thumb bent)
        # 2) finger weights only past the knuckle band (palm-side skin a little further on), else the hand
        fb = ss(kline - 0.008, kline + 0.012, v)                      # (round 10: kline is now the real knuckle joint)
        Wm[:, fing] *= fb[:, None]
        Wm /= np.maximum(Wm.sum(1, keepdims=True), 1e-9)
        # 3) the palm body: whatever is not thumb or finger is hand, then the wrist band shares it with the forearm
        rest = 1 - Wm[:, thumbs].sum(1) - Wm[:, fing].sum(1)
        wb = ss(-0.016, 0.006, v)                                     # 0 forearm .. 1 hand
        ps = Wm[:, palm].sum(1, keepdims=True)
        share = np.where(ps > 1e-6, Wm[:, palm] / np.maximum(ps, 1e-9), 1.0 / len(palm))   # the palm bones share it as they lie
        Wm[:, fa] = rest * (1 - wb); Wm[:, palm] = share * (rest * wb)[:, None]
        return Wm
    return post


TW = ('forearm', 'forearm_twist1', 'forearm_twist2')
TW_AT = np.array([0.15, 0.50, 0.85])                 # where along the forearm each carries the skin alone


def twist_split(side, inner=None):
    """(anim round 2) the forearm's weight shared along it between forearm, forearm_twist1 and forearm_twist2 (5%,
    42%, 80% of the hand's roll): the skin and the sleeve turn a little more at each step toward the wrist."""
    E = np.array(B[f'forearm_{side}'].head_local[:]); Wr = E + np.array(B[f'forearm_{side}'].matrix_local.to_3x3().col[1][:]) * 0.27

    def post(co, Wm, idx):
        if inner: Wm = inner(co, Wm, idx)
        cols = [idx[f'{b}_{side}'] for b in TW]
        t = np.clip((co - E) @ (Wr - E) / np.dot(Wr - E, Wr - E), TW_AT[0], TW_AT[-1])
        tot = Wm[:, cols].sum(1)
        for k, c in enumerate(cols):
            hat = np.clip(1 - np.abs(t - TW_AT[k]) / 0.35, 0, 1)
            Wm[:, c] = hat
        Wm[:, cols] *= (tot / np.maximum(Wm[:, cols].sum(1), 1e-9))[:, None]
        return Wm
    return post


for h, side in ((hand_r, 'R'), (hand_l, 'L')):
    names = [f'{b}_{side}' for b in TW] + [f'{f}_0{j}_{side}' for f in ('thumb', 'index', 'middle', 'ring', 'pinky') for j in (0, 1, 2, 3)]   # round 10: palm bones, not hand
    segment_weights(h, side, names, sigma=0.008, smooth=40, post=twist_split(side, palm_weights(side)))   # round 9: 4 passes left pinches at the bands
for s_, side in ((sl_r, 'R'), (sl_l, 'L')):
    segment_weights(s_, side, [f'upperarm_{side}'] + [f'{b}_{side}' for b in TW], sigma=0.03, smooth=8, post=twist_split(side))
for o in (hand_r, hand_l, sl_r, sl_l):
    o.parent = rig
    md = o.modifiers.new('rig', 'ARMATURE'); md.object = rig
# one mesh for the game: SK_KeeperHands_Mesh
sel(hand_r, hand_l, sl_r, sl_l); bpy.ops.object.join()
arms = bpy.context.view_layer.objects.active
arms.name = arms.data.name = 'FP_Arms_Mesh'
while sum(1 for m in arms.modifiers if m.type == 'ARMATURE') > 1:
    arms.modifiers.remove([m for m in arms.modifiers if m.type == 'ARMATURE'][-1])


def drop_hidden_forearm(o, behind=0.04, reach=0.04):
    """(engine contract, 2026-12-06) the forearm's skin under the sleeve is never seen, but it ran within 1 mm of the
    knit (sleevecheck.py: ~330 vertices in every hold), and in the engine it showed through the sleeve behind the cuff
    in hold_s1. Skin faces more than `behind` back from the wrist whose every vertex the sleeve covers at rest (a ray
    out along its normal meets the sleeve within `reach`) are removed. The skin just inside the cuff's opening stays."""
    import bmesh
    from mathutils.bvhtree import BVHTree
    bm = bmesh.new(); bm.from_mesh(o.data); bm.transform(o.matrix_world); bm.normal_update()
    bm.verts.ensure_lookup_table()
    sl = bmesh.new(); vm = {}
    for f in bm.faces:
        if f.material_index != 1: continue
        vs = []
        for v in f.verts:
            if v.index not in vm: vm[v.index] = sl.verts.new(v.co)
            vs.append(vm[v.index])
        try: sl.faces.new(vs)
        except ValueError: pass
    tree = BVHTree.FromBMesh(sl)
    arm_ = [(rig.matrix_world @ B[f'hand_{s}'].head_local, rig.matrix_world @ B[f'forearm_{s}'].head_local) for s in ('R', 'L')]

    def hidden(v):
        wr, el = min(arm_, key=lambda a: (v.co - a[0]).length)
        ax = (wr - el).normalized()
        return (wr - v.co).dot(ax) >= behind and tree.ray_cast(v.co, v.normal, reach)[0] is not None
    hv = {v.index for v in bm.verts if hidden(v)}
    gone = [f for f in bm.faces if f.material_index == 0 and all(v.index in hv for v in f.verts)]
    n = len(gone)
    bmesh.ops.delete(bm, geom=gone, context='FACES_ONLY')
    loose = [v for v in bm.verts if not v.link_faces]
    bmesh.ops.delete(bm, geom=loose, context='VERTS')
    bm.transform(o.matrix_world.inverted()); bm.to_mesh(o.data); o.data.update(); bm.free(); sl.free()
    return n


out['hidden_forearm_faces'] = drop_hidden_forearm(arms)
sel(arms)
bpy.ops.object.vertex_group_limit_total(group_select_mode='ALL', limit=4)
bpy.ops.object.vertex_group_normalize_all(group_select_mode='ALL', lock_active=False)
out['tris'] = sum(len(p.vertices) - 2 for p in arms.data.polygons)
sc.render.engine = 'BLENDER_EEVEE'
bpy.ops.wm.save_as_mainfile(filepath=OUT)
print('JSON:' + json.dumps(out))
