# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Shared helpers for the Tripo keeper trial scripts (run inside Blender)."""
import bpy, bmesh, os, sys, colorsys
import numpy as np
from mathutils import Vector, Matrix

HAND_X = float(os.environ.get('TK_HAND_X', '0.3'))          # |x| beyond which skin is the hands (pass 1: arms out)
HAND_SCALE = float(os.environ.get('TK_HAND_SCALE', '0.82'))  # hands scaled about the wrist in the reposes
SLEEVE = float(os.environ.get('TK_SLEEVE', '0.82'))          # first-person sleeves slimmed about the arm axis
ARM_RADIUS = float(os.environ.get('TK_ARM_RADIUS', '0.14'))  # first-person cut: max distance from the arm axis


def repo():
    return sys.argv[sys.argv.index('--') + 1]

def trial(*p):
    """The trial folder: art/trials/tripo_keeper, or its sub-pass folder named by TK_PASS (e.g. 'f3')."""
    sub = os.environ.get('TK_PASS', '')
    return os.path.join(repo(), 'art', 'trials', 'tripo_keeper', *([sub] if sub else []), *p)

def tris(ob):
    return sum(len(p.vertices) - 2 for p in ob.data.polygons)

def image_of(ob, kind='Base Color'):
    mat = ob.data.materials[0]
    bsdf = next(n for n in mat.node_tree.nodes if n.type == 'BSDF_PRINCIPLED')
    def walk(sock):
        for l in sock.links:
            n = l.from_node
            if n.type == 'TEX_IMAGE':
                return n.image
            for i in n.inputs:
                r = walk(i)
                if r: return r
    return walk(bsdf.inputs[kind])

def vertex_colours(ob, img):
    """Per-vertex mean base colour (linear 0-1 RGB), sampled at the loops' UVs."""
    w, h = img.size
    px = np.array(img.pixels[:], dtype=np.float32).reshape(h, w, 4)
    me = ob.data
    uv = np.zeros(len(me.loops) * 2, dtype=np.float32); me.uv_layers.active.data.foreach_get('uv', uv); uv = uv.reshape(-1, 2)
    vi = np.zeros(len(me.loops), dtype=np.int64); me.loops.foreach_get('vertex_index', vi)
    xs = np.clip((uv[:, 0] % 1) * w, 0, w - 1).astype(int); ys = np.clip((uv[:, 1] % 1) * h, 0, h - 1).astype(int)
    c = px[ys, xs, :3]
    acc = np.zeros((len(me.vertices), 3)); cnt = np.zeros(len(me.vertices))
    np.add.at(acc, vi, c); np.add.at(cnt, vi, 1)
    return acc / np.maximum(cnt, 1)[:, None]

def is_skin(rgb):
    out = np.zeros(len(rgb), bool)
    for i, (r, g, b) in enumerate(rgb):
        hh, ss, vv = colorsys.rgb_to_hsv(r, g, b)
        out[i] = (0.02 < hh < 0.12) and ss > 0.25 and vv > 0.35 and r > 0.3
    return out

def select_only(*obs):
    for o in bpy.context.scene.objects:
        if o is not None:
            o.select_set(False)
    for o in obs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = obs[0]

def split_by_faces(ob, face_mask, name):
    """Duplicate ob keeping only the faces in face_mask (bool per polygon)."""
    me = ob.data.copy(); me.name = name
    new = bpy.data.objects.new(name, me); bpy.context.scene.collection.objects.link(new)
    bm = bmesh.new(); bm.from_mesh(me)
    bm.faces.ensure_lookup_table()
    bmesh.ops.delete(bm, geom=[f for f in bm.faces if not face_mask[f.index]], context='FACES')
    bm.to_mesh(me); bm.free()
    return new

def fill_unweighted(ob):
    """Give vertices that heat weighting missed the weights of their nearest weighted vertex. Returns how many."""
    from mathutils.kdtree import KDTree
    vs = ob.data.vertices
    good = [v.index for v in vs if any(g.weight > 1e-4 for g in v.groups)]
    bad = [v.index for v in vs if not any(g.weight > 1e-4 for g in v.groups)]
    if not bad: return 0
    if not good: raise RuntimeError(f'{ob.name}: bone heat weighted no vertex at all')
    kd = KDTree(len(good))
    for i in good: kd.insert(vs[i].co, i)
    kd.balance()
    for i in bad:
        for g in vs[kd.find(vs[i].co)[1]].groups:
            ob.vertex_groups[g.group].add([i], g.weight, 'REPLACE')
    return len(bad)

def weld_cuffs(ob, radius=0.045):
    """The bare hands are their own shells tucked into the cuffs: blend each nearby sleeve vertex's weights toward its
    nearest hand-shell vertex's so the cuff mouth follows the wrist instead of gaping."""
    from mathutils.kdtree import KDTree
    me = ob.data; att = me.attributes.get('hand_shell')
    if att is None: return 0
    flag = [False] * len(me.vertices); att.data.foreach_get('value', flag)
    vs = me.vertices
    hand = [i for i, f in enumerate(flag) if f]
    kd = KDTree(len(hand))
    for i in hand: kd.insert(vs[i].co, i)
    kd.balance()
    n = 0
    for v in vs:
        if flag[v.index]: continue
        co, j, d = kd.find(v.co)
        if d >= radius: continue
        f = 1.0 - d / radius
        own = {g.group: g.weight for g in v.groups}
        hw = {g.group: g.weight for g in vs[j].groups}
        for gi in set(own) | set(hw):
            w = own.get(gi, 0.0) * (1 - f) + hw.get(gi, 0.0) * f
            if w > 1e-4: ob.vertex_groups[gi].add([v.index], w, 'REPLACE')
            elif gi in own: ob.vertex_groups[gi].remove([v.index])
        n += 1
    return n

def heat_scaled(o, rig, k=None):
    """Bone heat on a temporarily enlarged copy of the scene (both objects scaled k about the origin): Blender's heat
    solve fails on hand-sized shells (a few cm between fingers) and succeeds on the same shape ten times larger.
    Both objects must sit at the identity; the parent inverse is reset after."""
    from mathutils import Matrix
    k = k or float(os.environ.get('TK_HEAT_SCALE', '10'))
    m0, r0 = o.matrix_world.copy(), rig.matrix_world.copy()
    S = Matrix.Scale(k, 4)
    o.matrix_world = S @ m0; rig.matrix_world = S @ r0
    bpy.context.view_layer.update()
    select_only(o); rig.select_set(True); bpy.context.view_layer.objects.active = rig
    bpy.ops.object.parent_set(type='ARMATURE_AUTO')
    rig.matrix_world = r0; o.matrix_parent_inverse = r0.inverted(); o.matrix_basis = m0
    bpy.context.view_layer.update()

def segment_weights(o, rig, k=4, sigma=None, smooth=None):
    """Hand-shell weights without bone heat (which fails on these shells): each vertex takes its k nearest deform
    bones of its own side (by distance to the bone's head-tail segment, the upper arm excluded), weighted by
    exp(-((d - d_nearest) / sigma)^2) and normalised, then smoothed over the surface. Fingers follow their own bone's
    axis; the palm blends hand and knuckle bones; the wrist blends hand and forearm."""
    import math
    from mathutils.geometry import intersect_point_line
    sigma = sigma or float(os.environ.get('TK_SEG_SIGMA', '0.008'))
    smooth = int(os.environ.get('TK_SEG_SMOOTH', '4')) if smooth is None else smooth
    mw = o.matrix_world; rw = rig.matrix_world
    segs = {'R': [], 'L': []}
    for b in rig.data.bones:
        if not b.use_deform or b.name[-2:] not in ('_R', '_L'): continue
        if not b.name.split('_')[0] in ('forearm', 'hand', 'thumb', 'index', 'middle', 'ring', 'pinky'): continue
        segs[b.name[-1]].append((b.name, rw @ b.head_local, rw @ b.tail_local))
    for name in {n for v in segs.values() for n, _, _ in v}:
        if name not in o.vertex_groups: o.vertex_groups.new(name=name)
    for v in o.data.vertices:
        c = mw @ v.co
        side = segs['L' if c.x > 0 else 'R'] or segs['R'] or segs['L']
        ds = []
        for name, h, t in side:
            q, f = intersect_point_line(c, h, t)
            q = h if f < 0 else t if f > 1 else q
            ds.append(((c - q).length, name))
        ds.sort()
        d0 = ds[0][0]                                    # blend only bones nearly as near as the nearest: a far
        w = [(math.exp(-((d - d0) / sigma) ** 2), n) for d, n in ds[:k]]   # thumb must not pull the wrist or palm
        tot = sum(x for x, _ in w)
        for x, n in w:
            o.vertex_groups[n].add([v.index], x / tot, 'REPLACE')
    if smooth:                                           # Laplacian smoothing of all groups over the mesh edges
        me = o.data; nv = len(me.vertices); G = len(o.vertex_groups)
        W = np.zeros((nv, G))
        for v in me.vertices:
            for g in v.groups: W[v.index, g.group] = g.weight
        ev = np.zeros(len(me.edges) * 2, dtype=np.int64); me.edges.foreach_get('vertices', ev); ev = ev.reshape(-1, 2)
        deg = np.bincount(ev.ravel(), minlength=nv).astype(float)[:, None]
        for _ in range(smooth):
            acc = np.zeros_like(W); np.add.at(acc, ev[:, 0], W[ev[:, 1]]); np.add.at(acc, ev[:, 1], W[ev[:, 0]])
            W = 0.5 * W + 0.5 * acc / np.maximum(deg, 1)
        W /= np.maximum(W.sum(1, keepdims=True), 1e-9)
        for gi, g in enumerate(o.vertex_groups):
            for i in np.nonzero(W[:, gi] > 1e-4)[0]: g.add([int(i)], float(W[i, gi]), 'REPLACE')
            z = [int(i) for i in np.nonzero(W[:, gi] <= 1e-4)[0]]
            if z: g.remove(z)

def heat_bind_parts(ob, rig, out=None, tag=''):
    """ARMATURE_AUTO (bone heat) per part, the hand shells and the rest apart: one solve over these mixed shells fails
    outright. Rejoins them into one object (same name, one Armature modifier) and returns it."""
    import bmesh
    name = ob.name
    att = ob.data.attributes.get('hand_shell')
    flag = [False] * len(ob.data.vertices)
    if att is not None:
        att.data.foreach_get('value', flag)
    parts = []
    for want in ((True, False) if any(flag) else (False,)):
        me = ob.data.copy(); o = bpy.data.objects.new(f'part_{want}', me); bpy.context.scene.collection.objects.link(o)
        o.matrix_world = ob.matrix_world.copy()
        bm = bmesh.new(); bm.from_mesh(me); bm.verts.ensure_lookup_table()
        bmesh.ops.delete(bm, geom=[v for v in bm.verts if flag[v.index] != want], context='VERTS')
        bm.to_mesh(me); bm.free()
        o.vertex_groups.clear()
        if want and os.environ.get('TK_HAND_WEIGHTS', 'segment') == 'segment':
            select_only(o); rig.select_set(True); bpy.context.view_layer.objects.active = rig
            bpy.ops.object.parent_set(type='ARMATURE_NAME')
            segment_weights(o, rig)
        else:
            heat_scaled(o, rig)
        bad = sum(1 for v in me.vertices if not any(g.weight > 1e-4 for g in v.groups))
        if bad > 0.2 * len(me.vertices):
            # the solve failed on the dense mesh: heat a decimated proxy, then carry its weights across (nearest face)
            px = o.copy(); px.data = me.copy(); bpy.context.scene.collection.objects.link(px)
            px.parent = None; px.matrix_world = o.matrix_world.copy()
            for m in list(px.modifiers): px.modifiers.remove(m)
            px.vertex_groups.clear()
            select_only(px)
            bpy.ops.object.mode_set(mode='EDIT'); bpy.ops.mesh.select_all(action='SELECT')
            bpy.ops.mesh.remove_doubles(threshold=0.001); bpy.ops.object.mode_set(mode='OBJECT')
            d = px.modifiers.new('dec', 'DECIMATE'); d.ratio = min(1.0, 6000 / max(1, len(px.data.polygons)))
            bpy.ops.object.modifier_apply(modifier='dec')
            heat_scaled(px, rig)
            for g in px.vertex_groups:
                if g.name not in o.vertex_groups: o.vertex_groups.new(name=g.name)
            dt = o.modifiers.new('dt', 'DATA_TRANSFER'); dt.object = px
            dt.use_vert_data = True; dt.data_types_verts = {'VGROUP_WEIGHTS'}; dt.vert_mapping = 'POLYINTERP_NEAREST'
            dt.layers_vgroup_select_src = 'ALL'; dt.layers_vgroup_select_dst = 'NAME'
            o.modifiers.move(len(o.modifiers) - 1, 0)
            select_only(o); bpy.ops.object.modifier_apply(modifier='dt')
            if out is not None:
                out[f'proxy_heat_{tag}{"hands" if want else "rest"}'] = [len(px.data.polygons), sum(1 for v in px.data.vertices if not any(g.weight > 1e-4 for g in v.groups))]
            bpy.data.objects.remove(px)
        if out is not None:
            out[f'heat_unweighted_{tag}{"hands" if want else "rest"}'] = sum(1 for v in me.vertices if not any(g.weight > 1e-4 for g in v.groups))
        parts.append(o)
    bpy.data.objects.remove(ob)
    select_only(*parts); bpy.context.view_layer.objects.active = parts[-1]
    if len(parts) > 1:
        bpy.ops.object.join()
    j = parts[-1]
    arm_mods = [m for m in j.modifiers if m.type == 'ARMATURE']
    for m in arm_mods[1:]:
        j.modifiers.remove(m)
    j.name = j.data.name = name
    return j

def confine_arm_weights(ob, land, r_upper=0.095, r_fore=0.075, out=None):
    """Arms that hang against the body (F3) pick up hip/thigh weights from bone heat. Keep the arm bones' weights only
    on the arm itself: the hand bones on the hand shells (and the cuff within 4 cm of the wrist), the forearm on a tube
    around the forearm that stays outside the hip, the upper arm on a tube around the upper arm. Renormalises."""
    import numpy as np
    from mathutils import Vector
    me = ob.data
    flag = [False] * len(me.vertices)
    if me.attributes.get('hand_shell') is not None:
        me.attributes['hand_shell'].data.foreach_get('value', flag)
    def seg_dist(p, a, b):
        ab = b - a; t = max(0.0, min(1.0, (p - a).dot(ab) / ab.length_squared)); return (p - (a + ab * t)).length
    gi = {g.name: g.index for g in ob.vertex_groups}
    removed = 0
    for side, sgn in (('R', -1), ('L', 1)):
        S, E, W, T = (Vector(land[side][k]) for k in ('shoulder', 'elbow', 'wrist', 'tip'))
        hip_x = abs(W.x) - 0.045
        for v in me.vertices:
            p = v.co; ws = {g.group: g.weight for g in v.groups}
            on_side = p.x * sgn > 0
            for b in ('upperarm', 'forearm', 'hand'):
                g = gi.get(f'{b}_{side}')
                if g is None or g not in ws: continue
                if b == 'hand':
                    ok = on_side and (flag[v.index] or (p - W).length < 0.04)
                elif b == 'forearm':
                    ok = on_side and (flag[v.index] or (seg_dist(p, E, W) < r_fore and p.x * sgn > hip_x))
                else:
                    ok = on_side and seg_dist(p, S, E) < r_upper and p.x * sgn > 0.14
                if not ok:
                    ob.vertex_groups[g].remove([v.index]); removed += 1
    # vertices left with nothing: nearest weighted neighbour
    n_empty = fill_unweighted(ob)
    if out is not None:
        out['arm_weights_removed'] = removed; out['refilled_after_confine'] = n_empty


# ------------------------------------------------------------------ texture grade (basecolor) --
def _rgb2hsv(rgb):
    mx, mn = rgb.max(-1), rgb.min(-1); d = mx - mn
    h = np.zeros_like(mx); m = d > 1e-6
    r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
    i = m & (mx == r); h[i] = ((g[i] - b[i]) / d[i]) % 6
    i = m & (mx == g) & (mx != r); h[i] = (b[i] - r[i]) / d[i] + 2
    i = m & (mx == b) & (mx != r) & (mx != g); h[i] = (r[i] - g[i]) / d[i] + 4
    return np.stack([h / 6.0, np.where(mx > 0, d / np.maximum(mx, 1e-6), 0), mx], -1)

def _hsv2rgb(hsv):
    h, s, v = hsv[..., 0] % 1.0, hsv[..., 1], hsv[..., 2]
    i = np.floor(h * 6).astype(int) % 6; f = h * 6 - np.floor(h * 6)
    p, q, t = v * (1 - s), v * (1 - s * f), v * (1 - s * (1 - f))
    out = np.zeros(h.shape + (3,), np.float32)
    for k, (a, b, c) in enumerate(((v, t, p), (q, v, p), (p, v, t), (p, q, v), (t, p, v), (v, p, q))):
        sel = i == k; out[sel] = np.stack([a[sel], b[sel], c[sel]], -1)
    return out

def uv_mask(ob, size, attr='hand_shell'):
    """Texels covered by the UV triangles of the faces whose vertices all carry `attr` (numpy rasteriser),
    dilated 3 px across the islands' padding."""
    me = ob.data; att = me.attributes.get(attr)
    mask = np.zeros((size, size), bool)
    if att is None: return mask
    flag = [False] * len(me.vertices); att.data.foreach_get('value', flag)
    uv = me.uv_layers.active.data
    me.calc_loop_triangles()
    for lt in me.loop_triangles:
        if not all(flag[v] for v in lt.vertices): continue
        P = np.array([uv[l].uv[:] for l in lt.loops]) * size
        x0, y0 = np.floor(P.min(0)).astype(int); x1, y1 = np.ceil(P.max(0)).astype(int)
        x0, y0 = max(x0, 0), max(y0, 0); x1, y1 = min(x1, size - 1), min(y1, size - 1)
        if x1 < x0 or y1 < y0: continue
        X, Y = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
        (ax, ay), (bx, by), (cx, cy) = P
        den = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
        if abs(den) < 1e-12: continue
        l1 = ((by - cy) * (X - cx) + (cx - bx) * (Y - cy)) / den
        l2 = ((cy - ay) * (X - cx) + (ax - cx) * (Y - cy)) / den
        inside = (l1 >= -0.02) & (l2 >= -0.02) & (1 - l1 - l2 >= -0.02)
        mask[y0:y1 + 1, x0:x1 + 1] |= inside
    for _ in range(3):
        m = mask.copy(); m[1:] |= mask[:-1]; m[:-1] |= mask[1:]; m[:, 1:] |= mask[:, :-1]; m[:, :-1] |= mask[:, 1:]; mask = m
    return mask

def _box(a, r):
    """Box blur of a (H, W, C) array, radius r, by summed-area tables."""
    c = np.pad(a, ((r + 1, r), (r + 1, r), (0, 0)), mode='edge').cumsum(0).cumsum(1)
    k = 2 * r + 1
    return (c[k:, k:] - c[:-k, k:] - c[k:, :-k] + c[:-k, :-k]) / (k * k)

def grade_base(b, ob, out=None):
    """The keeper's basecolor grade, in place on b (H, W, 4 float, Blender's bottom-up rows = UV space).
    1. Tripo's grass green toward the brief's bottle green (green hues only, darker, a touch cooler).
    2. Skin (the hand shells' UV islands): the bake picked up thigh and cardigan where Tripo's palms touched them, so
       texels far from the skin's median (dark, or not skin-hued) are refilled from the good skin around them; then the
       skin is pulled from orange-red toward a neutral tone (less saturated, hue toward 0.075): under the game's warm
       lamps the old skin read nearly red (game core's round-31 shots).
    3. Linen (light, unsaturated texels off the skin): whiter and cooler, so the shirt cuffs part from the skin."""
    H, W = b.shape[:2]
    rgb = b[..., :3]
    hsv = _rgb2hsv(rgb)
    g = (hsv[..., 0] > 0.17) & (hsv[..., 0] < 0.48) & (hsv[..., 1] > 0.2)
    hsv[g, 0] = hsv[g, 0] + (0.40 - hsv[g, 0]) * 0.45; hsv[g, 2] *= 0.68; hsv[g, 1] = np.minimum(1, hsv[g, 1] * 0.92)
    skin = uv_mask(ob, H)
    if skin.any():
        sk = hsv[skin]
        med = np.median(sk, 0)
        bad = skin & ((hsv[..., 2] < 0.74 * med[2]) | (hsv[..., 1] > med[1] * 1.8) |
                      (np.abs(((hsv[..., 0] - med[0] + 0.5) % 1.0) - 0.5) > 0.06))
        good = skin & ~bad
        rgb0 = _hsv2rgb(hsv)
        acc = np.where(good[..., None], rgb0, 0.0).astype(np.float32); wt = good[..., None].astype(np.float32)
        fill = rgb0.copy(); todo = bad.copy()
        for r in (4, 8, 16, 32, 64):
            A, Wt = _box(acc, r), _box(wt, r)
            ok = todo & (Wt[..., 0] > 0.05)
            fill[ok] = A[ok] / Wt[ok]
            todo &= ~ok
            if not todo.any(): break
        fill[todo] = _hsv2rgb(med[None, :])[0]
        rgb0[bad] = fill[bad]
        grade_base.refilled = bad                          # tk_bake flattens the normal map there too
        hsv = _rgb2hsv(rgb0)
        hsv[skin, 1] *= 0.72
        hsv[skin, 0] += (0.075 - hsv[skin, 0]) * 0.35
        hsv[skin, 2] *= 0.98
        if out is not None:
            out['skin_px'] = int(skin.sum()); out['skin_refilled_px'] = int(bad.sum())
            out['skin_median_hsv'] = [round(float(x), 3) for x in med]
    lin = ~skin & (hsv[..., 1] < 0.28) & (hsv[..., 2] > 0.5)
    hsv[lin, 1] *= 0.55; hsv[lin, 2] = np.minimum(1.0, hsv[lin, 2] * 1.06)
    hsv[lin, 0] += (0.12 - hsv[lin, 0]) * 0.3
    b[..., :3] = _hsv2rgb(hsv)
    if out is not None: out['graded_px'] = int(g.sum()); out['linen_px'] = int(lin.sum())
    return b
