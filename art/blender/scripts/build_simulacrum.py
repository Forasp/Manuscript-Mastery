# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""The co-op simulacra (the lead, 2026-11-28; the design ruling: the host is the librarian, joiners are "simulacra" who
share the host's abilities, and the others must see them). A simulacrum is an uncanny paper-and-ink echo of a keeper,
not a person: a keeper's long coat and shape cut from cream paper, hatched in ink, faceted like folded card; its face
blank paper with two inked eye-holes that have run; a catalogue card pinned to its chest with its numeral. Readable at
a distance by its tint: a sash and an ink-washed hem in one of four colours, and the card's numeral (I-IV).

SK_Simulacrum_1.glb .. _4.glb: one skinned mesh (the same rig, mesh and clips in each; only the atlas differs),
826 tris, a 256 px atlas, 1.75 m tall. Blender: faces -Y, Z up, origin at the feet, in place (the game moves it).
In the engine (-x, z, y) it faces -Z like every character; turn the root to the player's yaw.

RIG (18 bones): root, pelvis, spine, chest, neck, head; upperarm, forearm, hand, thigh, shin, foot (_L, _R; L is +X).
CLIPS (24 fps, in place): idle, walk, sprint, carry, shelve, read, cast, recoil. art/rigs/simulacrum.json lists frames,
loops and events; docs/simulacra-spec.md tells game core how to attach them.

    import build_simulacrum as bs; bs.main()
"""
import json
import math
import os

import bmesh
import bpy
import numpy as np
from mathutils import Matrix, Vector

import mm_common as mm

FPS = 24
TINTS = {1: ('I', '#2B3A86'), 2: ('II', '#8A2222'), 3: ('III', '#2E806B'), 4: ('IV', '#C08A1E')}   # indigo, oxblood, verdigris, ochre
X = Vector((1, 0, 0))

# rest joints (Blender: faces -Y, the figure's left is +X)
J = {
    'root': (0, 0, 0), 'pelvis': (0, 0, 0.95), 'spine': (0, 0, 1.10), 'chest': (0, 0, 1.30), 'neck': (0, 0, 1.49),
    'head': (0, 0, 1.58), 'head_top': (0, 0, 1.79),
}
for s, side in ((1, 'L'), (-1, 'R')):
    J[f'shoulder_{side}'] = (0.19 * s, 0.0, 1.44)
    J[f'elbow_{side}'] = (0.255 * s, 0.01, 1.17)
    J[f'wrist_{side}'] = (0.29 * s, -0.01, 0.92)
    J[f'hand_end_{side}'] = (0.30 * s, -0.02, 0.80)
    J[f'hip_{side}'] = (0.095 * s, 0.0, 0.93)
    J[f'knee_{side}'] = (0.10 * s, -0.01, 0.50)
    J[f'ankle_{side}'] = (0.10 * s, 0.02, 0.085)
    J[f'toe_{side}'] = (0.10 * s, -0.14, 0.03)
BONES = [('root', None, 'root', None), ('pelvis', 'root', 'pelvis', 'spine'), ('spine', 'pelvis', 'spine', 'chest'),
         ('chest', 'spine', 'chest', 'neck'), ('neck', 'chest', 'neck', 'head'), ('head', 'neck', 'head', 'head_top')]
for side in ('L', 'R'):
    BONES += [(f'upperarm_{side}', 'chest', f'shoulder_{side}', f'elbow_{side}'),
              (f'forearm_{side}', f'upperarm_{side}', f'elbow_{side}', f'wrist_{side}'),
              (f'hand_{side}', f'forearm_{side}', f'wrist_{side}', f'hand_end_{side}'),
              (f'thigh_{side}', 'pelvis', f'hip_{side}', f'knee_{side}'),
              (f'shin_{side}', f'thigh_{side}', f'knee_{side}', f'ankle_{side}'),
              (f'foot_{side}', f'shin_{side}', f'ankle_{side}', f'toe_{side}')]
BONE_NAMES = [b[0] for b in BONES]


def v(k):
    return Vector(J[k])


# ----------------------------------------------------------------- atlas --
REG = {'paper': (0.0, 0.0, 0.5, 0.5), 'coat': (0.5, 0.0, 1.0, 0.5), 'tint': (0.0, 0.5, 0.25, 0.75),
       'hem': (0.25, 0.5, 0.5, 0.75), 'face': (0.5, 0.5, 0.75, 0.75), 'card': (0.75, 0.5, 1.0, 0.75),
       'ink': (0.0, 0.75, 0.25, 1.0), 'trouser': (0.25, 0.75, 0.5, 1.0)}


def hex_rgb(h):
    h = h.lstrip('#')
    return np.array([int(h[i:i + 2], 16) / 255 for i in (0, 2, 4)], np.float32)


def atlas(variant, size=256):
    numeral, tint = TINTS[variant]
    rng = np.random.default_rng(11)
    img = np.ones((size, size, 4), np.float32)
    paper = hex_rgb('#E9E0C9')
    ink = hex_rgb('#1E1A22')
    t = hex_rgb(tint)

    def region(key):
        x0, y0, x1, y1 = REG[key]
        return int(y0 * size), int(x0 * size), int((y1 - y0) * size), int((x1 - x0) * size)

    def put(key, block):
        Y0, X0, h, w = region(key)
        img[Y0:Y0 + h, X0:X0 + w, :3] = np.clip(block, 0, 1)

    def grain(h, w, k=0.06):
        return 1 + k * (rng.random((h, w)) - 0.5)[..., None]

    def hatch(h, w, every, angle, weight, density=1.0):
        yy, xx = np.mgrid[0:h, 0:w]
        a = math.radians(angle)
        d = (xx * math.cos(a) + yy * math.sin(a)) % every
        jitter = rng.random((h, w)) < density
        return ((d < weight) & jitter).astype(np.float32)

    def paper_block(key, base, lines, every=7, angle=35, wash=0.0, wash_col=None):
        Y0, X0, h, w = region(key)
        b = base[None, None, :] * grain(h, w)
        if wash:
            yy = np.mgrid[0:h, 0:w][0] / h
            m = np.clip((yy - (1 - wash)) / wash, 0, 1)[..., None] ** 1.5      # ink run toward the bottom
            b = b * (1 - m) + wash_col[None, None, :] * m
        hl = hatch(h, w, every, angle, 1.2, 0.85) * lines
        b = b * (1 - hl[..., None]) + ink[None, None, :] * hl[..., None]
        put(key, b)
    paper_block('paper', paper, 0.35, every=9, angle=40)
    paper_block('coat', paper * 0.93, 0.6, every=6, angle=-35)
    paper_block('trouser', paper * 0.88, 0.55, every=5, angle=80)
    paper_block('tint', t * 0.9 + paper * 0.1, 0.25, every=8, angle=20)
    paper_block('hem', paper * 0.93, 0.5, every=6, angle=-35, wash=0.7, wash_col=t * 0.85)
    Y0, X0, h, w = region('ink'); put('ink', ink[None, None, :] * grain(h, w, 0.1))
    # the face: blank paper, two inked eye-holes that have run
    Y0, X0, h, w = region('face')
    b = paper[None, None, :] * grain(h, w, 0.04)
    yy, xx = np.mgrid[0:h, 0:w] / np.array([h, w])[:, None, None]
    for ex in (0.34, 0.66):
        eye = ((xx - ex) / 0.075) ** 2 + ((yy - 0.42) / 0.05) ** 2 < 1
        drip = (np.abs(xx - ex + 0.01 * np.sin(yy * 40)) < 0.012) & (yy > 0.42) & (yy < 0.42 + 0.25 + 0.1 * (ex > 0.5))
        b[eye | drip] = ink
    put('face', b)
    # the catalogue card: ruled, the numeral large in the tint
    Y0, X0, h, w = region('card')
    b = hex_rgb('#F3EEDF')[None, None, :] * grain(h, w, 0.03)
    for ry in range(int(h * 0.12), h, max(3, h // 8)):
        b[ry:ry + 1, 3:w - 3] = hex_rgb('#9DB4C8')
    b[int(h * 0.08):int(h * 0.08) + 2, 3:w - 3] = hex_rgb('#C25A4E')

    def stroke(x0, y0, x1, y1, wpx):
        n = 200
        for k in range(n + 1):
            px, py = x0 + (x1 - x0) * k / n, y0 + (y1 - y0) * k / n
            b[max(0, int(py - wpx)):int(py + wpx), max(0, int(px - wpx)):int(px + wpx)] = t * 0.85
    glyphs = {'I': [(0, 0, 0, 1)], 'V': [(-0.5, 0, 0, 1), (0.5, 0, 0, 1)]}
    chars = list(numeral)
    cw = 0.5 if len(chars) > 1 else 0.6
    xs = [w * (0.5 + (i - (len(chars) - 1) / 2) * cw * 0.55) for i in range(len(chars))]
    for cx, ch in zip(xs, chars):
        for (ax, ay, bx, by) in glyphs[ch]:
            stroke(cx + ax * w * 0.15, h * 0.25 + ay * h * 0.55, cx + bx * w * 0.15, h * 0.25 + by * h * 0.55, max(2, w // 24))
    put('card', b)
    im = bpy.data.images.new(f'T_Simulacrum_{variant}', size, size)
    im.pixels.foreach_set(img[::-1].ravel())
    im.pack()
    im.use_fake_user = True                       # the other tints are kept in the .blend though only one is shown
    return im


def keeper_atlas(size=256):
    """The keeper's: the coat's bottle-green wool, oxblood cuffs, linen, flesh, the hat's dark felt and the brass button
    (the right fifth of the ink region), matching SK_KeeperHands."""
    rng = np.random.default_rng(13)
    img = np.ones((size, size, 4), np.float32)

    def region(key):
        x0, y0, x1, y1 = REG[key]
        return int(y0 * size), int(x0 * size), int((y1 - y0) * size), int((x1 - x0) * size)

    def fill(key, hexc, var=0.06, weave=False):
        Y0, X0, h, w = region(key)
        b = hex_rgb(hexc)[None, None, :] * (1 + var * (rng.random((h, w)) - 0.5))[..., None]
        if weave:
            yy, xx = np.mgrid[0:h, 0:w]
            b *= (0.94 + 0.06 * ((xx // 2 + yy // 2) % 2))[..., None]
        img[Y0:Y0 + h, X0:X0 + w, :3] = np.clip(b, 0, 1)
        return Y0, X0, h, w
    fill('paper', '#C99A7C', 0.08)                # flesh: the neck, the hands
    fill('coat', '#2F4A36', 0.10, weave=True)
    fill('hem', '#2F4A36', 0.10, weave=True)
    fill('tint', '#5A2A22', 0.08, weave=True)     # the oxblood cuffs
    Y0, X0, h, w = fill('face', '#C99A7C', 0.05)  # the face in the brim's shadow: skin, darkening upward, no features
    yy = np.mgrid[0:h, 0:w][0] / h
    img[Y0:Y0 + h, X0:X0 + w, :3] *= (0.45 + 0.4 * yy)[..., None]
    fill('card', '#E8E0CC', 0.05, weave=True)     # linen
    Y0, X0, h, w = fill('ink', '#24201E', 0.08)   # the hat's felt and the shoes
    img[Y0:Y0 + h, X0 + int(w * 0.8):X0 + w, :3] = hex_rgb('#B8913A')     # brass
    fill('trouser', '#3A3026', 0.08, weave=True)
    im = bpy.data.images.new('T_Keeper', size, size)
    im.pixels.foreach_set(img[::-1].ravel())
    im.pack()
    im.use_fake_user = True
    return im


def material(im):
    m = bpy.data.materials.new('MM_Simulacrum')
    m.use_nodes = True
    nt = m.node_tree
    bsdf = nt.nodes['Principled BSDF']
    tex = nt.nodes.new('ShaderNodeTexImage'); tex.image = im; tex.interpolation = 'Linear'
    nt.links.new(tex.outputs['Color'], bsdf.inputs['Base Color'])
    bsdf.inputs['Roughness'].default_value = 0.9
    # a faint self-light so the paper reads in a dark room, as the house's simulacra should
    nt.links.new(tex.outputs['Color'], bsdf.inputs['Emission Color'])
    bsdf.inputs['Emission Strength'].default_value = 0.12
    return m


# ------------------------------------------------------------------ mesh --
class Builder:
    def __init__(self):
        self.bm = bmesh.new()
        self.uv = self.bm.loops.layers.uv.verify()
        self.w = {}

    def ring(self, c, axis, ref, rx, ry, n, weights, phase=0.0):
        axis = axis.normalized()
        a = (ref - axis * ref.dot(axis)).normalized()
        b = axis.cross(a)
        out = []
        for i in range(n):
            t = 2 * math.pi * (i + phase) / n
            vv = self.bm.verts.new(c + a * rx * math.cos(t) + b * ry * math.sin(t))
            self.w[vv] = dict(weights)
            out.append(vv)
        return out

    def uvset(self, f, region, uvs):
        x0, y0, x1, y1 = REG[region]
        p = 0.01
        for l, (u, w) in zip(f.loops, uvs):
            l[self.uv].uv = (x0 + p + (x1 - x0 - 2 * p) * u, 1 - (y0 + p + (y1 - y0 - 2 * p) * w))

    def tube(self, rings, regions, cap_end=None, cap_start=None):
        n = len(rings[0])
        for k in range(len(rings) - 1):
            a, b = rings[k], rings[k + 1]
            for i in range(n):
                j = (i + 1) % n
                try:
                    f = self.bm.faces.new((a[i], a[j], b[j], b[i]))
                except ValueError:
                    continue
                t0, t1 = k / (len(rings) - 1), (k + 1) / (len(rings) - 1)
                self.uvset(f, regions[k], ((i / n, t0), ((i + 1) / n, t0), ((i + 1) / n, t1), (i / n, t1)))
        for ring_, reg, rev in ((rings[-1], cap_end, False), (rings[0], cap_start, True)):
            if not reg:
                continue
            c = self.bm.verts.new(sum((q.co for q in ring_), Vector()) / n)
            self.w[c] = dict(self.w[ring_[0]])
            for i in range(n):
                j = (i + 1) % n
                vs = (ring_[j], ring_[i], c) if rev else (ring_[i], ring_[j], c)
                try:
                    f = self.bm.faces.new(vs)
                except ValueError:
                    continue
                self.uvset(f, reg, ((i / n, 0.9), ((i + 1) / n, 0.9), (0.5, 1.0)))

    def box(self, lo, hi, weights, region):
        x0, y0, z0 = lo; x1, y1, z1 = hi
        vs = [self.bm.verts.new(p) for p in ((x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0),
                                             (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1))]
        for q in vs:
            self.w[q] = dict(weights)
        for idx in ((0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4), (2, 3, 7, 6), (3, 0, 4, 7), (1, 2, 6, 5)):
            f = self.bm.faces.new([vs[i] for i in idx])
            self.uvset(f, region, ((0, 0), (1, 0), (1, 1), (0, 1)))


def build_mesh(coll, keeper=False):
    """keeper: the host as the others see them (SK_Keeper): no sash or card; a linen shirt cuff and a brass
    button at each wrist; flesh hands; a wide-brimmed felt hat over a face left in its shadow (no features: the
    green-hand inference stays the player's)."""
    B = Builder()
    Y = Vector((0, -1, 0))                      # forward
    Z = Vector((0, 0, 1))
    n = 12
    # torso: from the hips up to the shoulders, a faceted coat body
    torso = [(0.92, 0.17, 0.115, {'pelvis': 1}), (1.02, 0.155, 0.105, {'pelvis': 0.6, 'spine': 0.4}),
             (1.14, 0.15, 0.10, {'spine': 1}), (1.26, 0.17, 0.11, {'spine': 0.5, 'chest': 0.5}),
             (1.38, 0.19, 0.12, {'chest': 1}), (1.45, 0.20, 0.11, {'chest': 1}), (1.50, 0.08, 0.07, {'chest': 0.5, 'neck': 0.5})]
    rings = [B.ring(Vector((0, 0, z)), Z, X, rx, ry, n, w) for z, rx, ry, w in torso]
    B.tube(rings, ['coat'] * (len(rings) - 1))
    # the coat's skirt: from the waist to just below the knee, flaring, split at the back; the hem washed in the tint
    def skirt_w(p, k):
        side = 'L' if p.x > 0 else 'R'
        t = k / 4
        sidew = min(1.0, abs(p.x) / 0.06)
        w = {'pelvis': 1 - t}
        if t > 0:
            w[f'thigh_{side}'] = t * sidew
            if sidew < 1:
                w['pelvis'] = w['pelvis'] + t * (1 - sidew)
        return w
    sk = []
    for k, (z, rx, ry) in enumerate(((0.93, 0.175, 0.12), (0.80, 0.20, 0.14), (0.66, 0.225, 0.16), (0.54, 0.245, 0.17), (0.44, 0.255, 0.18))):
        r = B.ring(Vector((0, 0.005 * k, z)), Z, X, rx, ry, 14, {}, phase=0.5)
        for q in r:
            B.w[q] = skirt_w(q.co, k)
        sk.append(r)
    B.tube(sk, ['coat', 'coat', 'hem', 'hem'])
    # neck and head: a paper egg, its front the blank face
    nk = [B.ring(Vector((0, 0, 1.49)), Z, X, 0.055, 0.055, 10, {'neck': 1}), B.ring(Vector((0, 0, 1.58)), Z, X, 0.06, 0.06, 10, {'neck': 0.5, 'head': 0.5})]
    B.tube(nk, ['paper'])
    head = []
    for z, r in ((1.58, 0.075), (1.62, 0.095), (1.68, 0.103), (1.74, 0.095), (1.78, 0.065), (1.80, 0.02)):
        head.append(B.ring(Vector((0, -0.01, z)), Z, X, r * 0.92, r, 12, {'head': 1}))
    B.tube(head, ['paper'] * (len(head) - 1), cap_end='paper')
    # the face: a flat paper oval set on the front of the head (eye-holes on the texture)
    fc = Vector((0, -0.115, 1.685))
    fr = B.ring(fc, Y, Z, 0.07, 0.085, 12, {'head': 1})
    c = B.bm.verts.new(fc + Y * 0.004); B.w[c] = {'head': 1}
    for i in range(12):
        j = (i + 1) % 12
        f = B.bm.faces.new((fr[i], fr[j], c))
        ui, uj = [(0.5 + 0.5 * math.cos(2 * math.pi * k / 12), 0.5 - 0.5 * math.sin(2 * math.pi * k / 12)) for k in (i, j)]
        B.uvset(f, 'face', (ui, uj, (0.5, 0.5)))
    # arms: the coat's sleeves, a cuff, paper hands (mittens with a thumb)
    for side in ('L', 'R'):
        s = 1 if side == 'L' else -1
        S, E, W, H = v(f'shoulder_{side}'), v(f'elbow_{side}'), v(f'wrist_{side}'), v(f'hand_end_{side}')
        ua, fa = (E - S).normalized(), (W - E).normalized()
        arm = [B.ring(S + Vector((0, 0, 0.02)), ua, Y, 0.068, 0.068, 10, {'chest': 0.4, f'upperarm_{side}': 0.6}),
               B.ring(S + (E - S) * 0.5, ua, Y, 0.06, 0.06, 10, {f'upperarm_{side}': 1}),
               B.ring(E, (ua + fa).normalized(), Y, 0.055, 0.055, 10, {f'upperarm_{side}': 0.5, f'forearm_{side}': 0.5}),
               B.ring(E + (W - E) * 0.6, fa, Y, 0.05, 0.05, 10, {f'forearm_{side}': 1}),
               B.ring(W - fa * 0.03, fa, Y, 0.058, 0.058, 10, {f'forearm_{side}': 1})]
        B.tube(arm, ['coat', 'coat', 'coat', 'tint'])
        if keeper:                                # the linen shirt cuff just past the coat's, and a brass button
            lc = [B.ring(W - fa * 0.035, fa, Y, 0.047, 0.047, 10, {f'forearm_{side}': 1}),
                  B.ring(W + fa * 0.005, fa, Y, 0.042, 0.042, 10, {f'forearm_{side}': 1})]
            B.tube(lc, ['card'])
            out = Vector((s, 0, 0))
            bc = W - fa * 0.06 + out * 0.058
            bt = [B.ring(bc, out, Y, 0.009, 0.009, 6, {f'forearm_{side}': 1}), B.ring(bc + out * 0.006, out, Y, 0.007, 0.007, 6, {f'forearm_{side}': 1})]
            n0 = len(B.bm.faces)
            B.tube(bt, ['ink'], cap_end='ink')
            for f in list(B.bm.faces)[n0:]:          # the right fifth of the ink region is painted brass
                B.uvset(f, 'ink', [(0.85 + 0.1 * (k % 2), 0.5) for k in range(len(f.loops))])
        ha = (H - W).normalized()
        hand = [B.ring(W - fa * 0.02, ha, X * s, 0.032, 0.022, 8, {f'forearm_{side}': 0.5, f'hand_{side}': 0.5}),
                B.ring(W + ha * 0.05, ha, X * s, 0.042, 0.02, 8, {f'hand_{side}': 1}),
                B.ring(H, ha, X * s, 0.035, 0.016, 8, {f'hand_{side}': 1})]
        B.tube(hand, ['paper', 'paper'], cap_end='paper')
        th0 = W + ha * 0.03 + Y * 0.025
        th = [B.ring(th0, (ha + Y * 0.6).normalized(), X, 0.012, 0.012, 6, {f'hand_{side}': 1}),
              B.ring(th0 + (ha + Y * 0.6).normalized() * 0.05, (ha + Y * 0.6).normalized(), X, 0.01, 0.01, 6, {f'hand_{side}': 1})]
        B.tube(th, ['paper'], cap_end='paper')
        # legs below the skirt and the shoes
        Hp, K, A, T = v(f'hip_{side}'), v(f'knee_{side}'), v(f'ankle_{side}'), v(f'toe_{side}')
        th_, sh_ = (K - Hp).normalized(), (A - K).normalized()
        leg = [B.ring(Hp - Vector((0, 0, 0.05)), th_, Y, 0.075, 0.075, 10, {'pelvis': 0.3, f'thigh_{side}': 0.7}),
               B.ring(K, (th_ + sh_).normalized(), Y, 0.058, 0.058, 10, {f'thigh_{side}': 0.5, f'shin_{side}': 0.5}),
               B.ring(A + Vector((0, 0, 0.04)), sh_, Y, 0.045, 0.045, 10, {f'shin_{side}': 1})]
        B.tube(leg, ['trouser', 'trouser'])
        B.box((A.x - 0.045, T.y - 0.01, 0.0), (A.x + 0.045, A.y + 0.06, 0.09), {f'foot_{side}': 1}, 'ink')
    # the sash: a band of the tint from the left shoulder to the right hip, front and back
    for zs, ze in (() if keeper else ((1.44, 0.96),)):
        pts = []
        for k in range(7):
            t = k / 6
            z = zs + (ze - zs) * t
            x = 0.16 - 0.30 * t
            pts.append((x, z))
        for face_y, flip in ((-1, False), (1, True)):
            strip = []
            for x, z in pts:
                # on the torso's surface: its half-depth at that height, a little proud
                ry = 0.125 if z > 1.3 else 0.115 if z > 1.1 else 0.125
                a = B.bm.verts.new((x - 0.035, face_y * (ry + 0.012), z + 0.03)); b = B.bm.verts.new((x + 0.035, face_y * (ry + 0.012), z - 0.03))
                for q in (a, b):
                    B.w[q] = {'chest': 1} if z > 1.25 else {'spine': 1} if z > 1.05 else {'pelvis': 1}
                strip.append((a, b))
            for k in range(len(strip) - 1):
                (a0, b0), (a1, b1) = strip[k], strip[k + 1]
                vs = (a0, b0, b1, a1) if not flip else (a1, b1, b0, a0)
                f = B.bm.faces.new(vs)
                B.uvset(f, 'tint', ((0, k / 6), (1, k / 6), (1, (k + 1) / 6), (0, (k + 1) / 6)) if not flip else
                        ((0, (k + 1) / 6), (1, (k + 1) / 6), (1, k / 6), (0, k / 6)))
    if not keeper:
        # the catalogue card pinned on the right breast, the numeral in the tint
        cc = Vector((-0.085, -0.128, 1.33))
        q = [B.bm.verts.new(cc + Vector(d)) for d in ((0.055, 0, -0.035), (-0.055, 0, -0.035), (-0.055, 0, 0.035), (0.055, 0, 0.035))]
        for x in q:
            B.w[x] = {'chest': 1}
        f = B.bm.faces.new(q)
        B.uvset(f, 'card', ((0, 1), (1, 1), (1, 0), (0, 0)))
    else:
        # the hat: a wide felt brim tipped a little forward over the face, and a low crown
        brim_c = Vector((0, -0.012, 1.765))
        tilt = Matrix.Rotation(math.radians(-7), 3, X)
        rim = [B.ring(brim_c, tilt @ Z, X, 0.105, 0.115, 16, {'head': 1}), B.ring(brim_c - (tilt @ Z) * 0.008, tilt @ Z, X, 0.215, 0.225, 16, {'head': 1}),
               B.ring(brim_c - (tilt @ Z) * 0.018, tilt @ Z, X, 0.22, 0.23, 16, {'head': 1}), B.ring(brim_c - (tilt @ Z) * 0.004, tilt @ Z, X, 0.105, 0.115, 16, {'head': 1})]
        B.tube(rim, ['ink', 'ink', 'ink'])
        crown = [B.ring(brim_c, tilt @ Z, X, 0.105, 0.115, 16, {'head': 1}), B.ring(brim_c + (tilt @ Z) * 0.09, tilt @ Z, X, 0.095, 0.105, 16, {'head': 1}),
                 B.ring(brim_c + (tilt @ Z) * 0.11, tilt @ Z, X, 0.07, 0.08, 16, {'head': 1})]
        B.tube(crown, ['ink', 'ink'], cap_end='ink')
    bmesh.ops.recalc_face_normals(B.bm, faces=[ff for ff in B.bm.faces if len(ff.verts) > 3 or True])
    if keeper:
        # the brass fifth of the ink region is the buttons' alone: the hat and the shoes keep to its dark part
        ix0, _, ix1, _ = REG['ink']
        for f in B.bm.faces:
            uvs = [l[B.uv].uv for l in f.loops]
            if all(ix0 <= u.x <= ix1 for u in uvs) and not all(u.x > ix0 + 0.8 * (ix1 - ix0) for u in uvs):
                for l in f.loops:
                    l[B.uv].uv.x = ix0 + (l[B.uv].uv.x - ix0) * 0.75
    me = bpy.data.meshes.new('SK_Keeper_Mesh' if keeper else 'SK_Simulacrum_Mesh')
    vw = [B.w[q] for q in B.bm.verts]
    B.bm.to_mesh(me)
    B.bm.free()
    ob = bpy.data.objects.new('SK_Keeper_Mesh' if keeper else 'SK_Simulacrum_Mesh', me)
    coll.objects.link(ob)
    for p in me.polygons:
        p.use_smooth = keeper                     # the paper is faceted (folded card); the keeper is not
    return ob, vw


# ------------------------------------------------------------------- rig --
def bone_frame(head, tail):
    y = (tail - head).normalized()
    x = X - y * X.dot(y)
    if x.length < 1e-4:
        x = Vector((0, -1, 0)) - y * Vector((0, -1, 0)).dot(y)
    x.normalize()
    z = x.cross(y)
    m = Matrix((x, y, z)).transposed().to_4x4()
    m.translation = head
    return m


def build_rig(coll):
    arm = bpy.data.armatures.new('SK_Simulacrum_Rig')
    rig = bpy.data.objects.new('SK_Simulacrum', arm)
    coll.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    for o in bpy.context.view_layer.objects:
        o.select_set(False)
    rig.select_set(True)
    bpy.ops.object.mode_set(mode='EDIT')
    eb = {}
    for name, parent, h, t in BONES:
        e = arm.edit_bones.new(name)
        head = v(h)
        tail = v(t) if t else head + Vector((0, 0, 0.1))
        e.head = (0, 0, 0); e.tail = (0, 0.1, 0)
        e.matrix = bone_frame(head, tail)
        e.length = (tail - head).length
        if parent:
            e.parent = eb[parent]
            e.use_connect = False
        eb[name] = e
    bpy.ops.object.mode_set(mode='OBJECT')
    for pb in rig.pose.bones:
        pb.rotation_mode = 'XYZ'
    return rig


# Every bone's local X is the body's left (+X): a positive X rotation pitches a hanging limb back, a rising bone (spine,
# neck) forward; Z is the bone's sideways swing; Y its twist.
def key(rig, f, pose):
    for name in BONE_NAMES:
        pb = rig.pose.bones[name]
        val = pose.get(name, (0, 0, 0))
        if isinstance(val, dict):
            pb.location = Vector(val.get('loc', (0, 0, 0)))
            val = val.get('rot', (0, 0, 0))
        else:
            pb.location = (0, 0, 0)
        pb.rotation_euler = tuple(math.radians(a) for a in val)
        pb.keyframe_insert('rotation_euler', frame=f)
        pb.keyframe_insert('location', frame=f)


def mirror(p):
    """A pose with left and right swapped (sideways swings negated)."""
    out = {}
    for k, val in p.items():
        k2 = k[:-1] + ({'L': 'R', 'R': 'L'}[k[-1]]) if k.endswith(('_L', '_R')) else k
        if isinstance(val, dict):
            out[k2] = val
        else:
            out[k2] = (val[0], -val[1], -val[2])
    return out


ARMS_DOWN = {'upperarm_L': (0, 0, 6), 'upperarm_R': (0, 0, -6), 'forearm_L': (-8, 0, 0), 'forearm_R': (-8, 0, 0)}


def P(**kw):
    p = dict(ARMS_DOWN)
    p.update(kw)
    return p


CLIPS = {}


def clip(name, keys, loop=False, events=None, use=''):
    CLIPS[name] = dict(keys=keys, loop=loop, events=events or {}, use=use)


def make_clips():
    idle0 = P(chest=(1, 0, 0), head=(-2, 0, 0))
    idle1 = P(chest=(-1.5, 0, 0), head=(1, 3, 0), upperarm_L=(-2, 0, 7), upperarm_R=(2, 0, -7))
    clip('idle', [(1, idle0), (36, idle1), (72, idle0)], loop=True, use='standing; a slight paper flutter')
    def walk(a, lean=4, bob=0.02, arm=18, knee=35):
        return P(pelvis={'rot': (0, 0, 0), 'loc': (0, 0, bob)}, spine=(lean, 0, 0), thigh_L=(-a, 0, 0), thigh_R=(a, 0, 0),
                 shin_L=(knee * 0.2, 0, 0), shin_R=(knee, 0, 0), foot_R=(-10, 0, 0),
                 upperarm_L=(arm * a / 25, 0, 6), upperarm_R=(-arm * a / 25, 0, -6), forearm_L=(-12, 0, 0), forearm_R=(-12, 0, 0))
    w0 = walk(25); w1 = mirror(walk(25))
    mid = walk(0, bob=-0.02, knee=10)
    clip('walk', [(1, w0), (9, mid), (17, w1), (25, mirror(mid)), (33, w0)], loop=True, use='in place; 1.35 m/s at this cadence (33 frames a stride pair)')
    def sprint(a):
        return P(pelvis={'rot': (0, 0, 0), 'loc': (0, 0, 0.03)}, spine=(14, 0, 0), chest=(4, 0, 0), thigh_L=(-a * 1.3, 0, 0), thigh_R=(a * 0.8, 0, 0),
                 shin_L=(20, 0, 0), shin_R=(65, 0, 0), foot_R=(-15, 0, 0),
                 upperarm_L=(40, 0, 10), upperarm_R=(-45, 0, -10), forearm_L=(-75, 0, 0), forearm_R=(-85, 0, 0))
    s0 = sprint(35); s1 = mirror(sprint(35))
    smid = P(pelvis={'rot': (0, 0, 0), 'loc': (0, 0, -0.03)}, spine=(14, 0, 0), thigh_L=(-10, 0, 0), thigh_R=(10, 0, 0),
             shin_L=(50, 0, 0), shin_R=(30, 0, 0), upperarm_L=(0, 0, 10), upperarm_R=(0, 0, -10), forearm_L=(-80, 0, 0), forearm_R=(-80, 0, 0))
    clip('sprint', [(1, s0), (6, smid), (11, s1), (16, mirror(smid)), (21, s0)], loop=True, use='in place; about 3.5 m/s')
    carry = P(upperarm_L=(-25, 0, 10), upperarm_R=(-25, 0, -10), forearm_L=(-85, 0, -12), forearm_R=(-85, 0, 12),
              hand_L=(0, 0, -15), hand_R=(0, 0, 15), spine=(-3, 0, 0))
    clip('carry', [(1, carry), (24, P(**dict(carry, chest=(-1.5, 0, 0)))), (48, carry)], loop=True,
         use='a stack held at the waist on SOCKET_Carry (layer it over walk: play carry when standing, walk_carry is walk + these arms)')
    up = P(upperarm_R=(-95, 0, -8), forearm_R=(-15, 0, 0), hand_R=(10, 0, 0), chest=(-3, 0, 0), head=(-6, 0, 0))
    clip('shelve', [(1, carry), (12, up), (18, up), (36, P())], events={'release': 18}, use='the top book goes onto a shelf at frame 18')
    read = P(upperarm_L=(-30, 0, 8), upperarm_R=(-30, 0, -8), forearm_L=(-95, 0, -20), forearm_R=(-95, 0, 20),
             hand_L=(20, 0, 0), hand_R=(20, 0, 0), head=(18, 0, 0), neck=(8, 0, 0))
    clip('read', [(1, read), (36, P(**dict(read, head=(20, 3, 0)))), (72, read)], loop=True, use='an open book on SOCKET_Book')
    cast_a = P(upperarm_L=(-60, 0, 15), upperarm_R=(-60, 0, -15), forearm_L=(-40, 0, 0), forearm_R=(-40, 0, 0), chest=(4, 0, 0))
    cast_b = P(upperarm_L=(-85, 0, 4), upperarm_R=(-85, 0, -4), forearm_L=(-5, 0, 0), forearm_R=(-5, 0, 0), hand_L=(-30, 0, 0),
               hand_R=(-30, 0, 0), chest=(-4, 0, 0), spine=(6, 0, 0))
    clip('cast', [(1, P()), (8, cast_a), (13, cast_b), (20, cast_b), (30, P())], events={'release': 13}, use='both palms thrust out: any spell')
    rec = P(spine=(-12, 0, 0), chest=(-8, 0, 0), head=(-15, 0, 0), upperarm_L=(-20, 0, 45), upperarm_R=(-20, 0, -45),
            forearm_L=(-40, 0, 0), forearm_R=(-40, 0, 0), thigh_R=(-10, 0, 0), shin_R=(15, 0, 0))
    shiver = P(**dict(rec, upperarm_L=(-14, 0, 40), upperarm_R=(-26, 0, -48), head=(-10, 6, 0)))
    clip('recoil', [(1, carry), (4, rec), (8, shiver), (12, rec), (16, shiver), (28, carry)], use='a held book\'s curse acts')


def build_actions(rig):
    made = []
    for name, c in CLIPS.items():
        act = bpy.data.actions.new(name)
        act.use_fake_user = True
        act['loop'] = int(c['loop'])
        rig.animation_data_create()
        rig.animation_data.action = act
        for f, pose in c['keys']:
            key(rig, f, pose)
        act.frame_range = (1, c['keys'][-1][0])
        made.append(name)
    rig.animation_data.action = None
    return made


def sockets(rig, coll):
    def sock(name, bone, loc, rot3=None, **props):
        e = bpy.data.objects.new(name, None)
        e.empty_display_size = 0.03
        coll.objects.link(e)
        e.parent = rig
        e.parent_type = 'BONE'
        e.parent_bone = bone
        m = Matrix.Translation(Vector(loc))
        if rot3 is not None:
            m = m @ rot3.to_4x4()
        e.matrix_world = m
        for k, val in props.items():
            e[k] = val
    # SOCKET_Carry: where the stack sits in the carry pose (between the hands, at the waist), on hand_R
    rig.animation_data.action = bpy.data.actions['carry']
    bpy.context.scene.frame_set(1)
    bpy.context.view_layer.update()
    hl = rig.matrix_world @ rig.pose.bones['hand_L'].matrix
    hr = rig.matrix_world @ rig.pose.bones['hand_R'].matrix
    mid = (hl.translation + hr.translation) / 2 + Vector((0, -0.02, 0.0))
    rest_r = rig.data.bones['hand_R'].matrix_local
    # its frame IS a book lying in place (as the hands' SOCKET_Stack): SM_Vol_* local thickness X -> up, spine -Y ->
    # out (the keeper faces -Y), height Z -> across; origin the stack's bottom-face centre. Attach with zero rotation,
    # book k at (t_below + t/2, -h/2, 0) in glTF/engine terms (docs/hands-spec.md)
    book = Matrix(((0, 0, -1), (0, 1, 0), (1, 0, 0)))            # columns: up, back (spine out front), the keeper's right
    want = Matrix.Translation(mid + Vector((0, 0, 0.012))) @ book.to_4x4()
    local = hr.inverted() @ want
    rig.animation_data.action = None
    for pb in rig.pose.bones:                 # back to rest: clearing the action leaves the carry pose on the bones, and
        pb.matrix_basis.identity()            # a socket placed then sits relative to the posed hand (exported wrong)
    bpy.context.scene.frame_set(1)
    bpy.context.view_layer.update()
    m = rest_r @ local
    sock('SOCKET_Carry', 'hand_R', m.translation, m.to_3x3(),
         holds='the carried stack: zero rotation; book k at (t_below + t/2, -h/2, 0) in the socket frame (+X up); spines out')
    sock('SOCKET_Hand_R', 'hand_R', v('hand_end_R'), holds='a book being shelved; the read book\'s spine')
    sock('SOCKET_Head', 'head', v('head_top') + Vector((0, 0, 0.12)), note='above the head: a name or marker, if the game wants one')
    sock('SOCKET_Ground', 'root', (0, 0, 0), note='the feet: the game moves and turns the root')


def rig_json(clips):
    return {'_doc': "The keeper's rig, SK_Simulacrum (art/blender/scripts/build_simulacrum.py; the name is historical): 18 "
                    "joints and 8 clips, used by SK_Keeper.glb, which every player's body uses (design ruling, 2026-11-30: simulacra "
                    'are literal clones of the keeper; the paper SK_Simulacrum_1..4 are retired). Blender faces -Y, Z up, in '
                    'place. See docs/simulacra-spec.md.',
            'fps': FPS, 'bones': BONE_NAMES,
            'sockets': {'SOCKET_Carry': 'hand_R', 'SOCKET_Hand_R': 'hand_R', 'SOCKET_Head': 'head', 'SOCKET_Ground': 'root'},
            'clips': {n: {'frames': CLIPS[n]['keys'][-1][0], 'seconds': round(CLIPS[n]['keys'][-1][0] / FPS, 2),
                          'loop': CLIPS[n]['loop'], 'events': CLIPS[n]['events'], 'use': CLIPS[n]['use']} for n in clips}}


def export(rig, mesh, path):
    objs = [rig, mesh] + [o for o in rig.children if o.type == 'EMPTY']
    for o in bpy.context.view_layer.objects:
        o.select_set(False)
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = rig
    rig.animation_data.action = None
    for t in list(rig.animation_data.nla_tracks):
        rig.animation_data.nla_tracks.remove(t)
    for act in [a for a in bpy.data.actions if a.get('loop') is not None]:
        tr = rig.animation_data.nla_tracks.new(); tr.name = act.name
        st = tr.strips.new(act.name, int(act.frame_range[0]), act); st.name = act.name
        tr.mute = True
    bpy.ops.export_scene.gltf(filepath=path, export_format='GLB', use_selection=True, export_skins=True,
                              export_animations=True, export_animation_mode='NLA_TRACKS', export_extras=True,
                              export_yup=True, export_apply=False)
    return path


def main(export_files=True, style='simulacrum'):
    """style 'simulacrum': SK_Simulacrum_1..4 (kit_simulacrum.blend); 'keeper': SK_Keeper (kit_keeper.blend), the host as
    the others see them, on the same rig and clips."""
    keeper = style == 'keeper'
    mm.reset_scene()
    coll = mm.collection('SK_Simulacrum')
    rig = build_rig(coll)
    ob, vw = build_mesh(coll, keeper=keeper)
    groups = {b: ob.vertex_groups.new(name=b) for b in BONE_NAMES}
    for i, w in enumerate(vw):
        s = sum(w.values())
        for b, x in w.items():
            if x > 0:
                groups[b].add([i], x / s, 'REPLACE')
    ob.parent = rig
    mod = ob.modifiers.new('rig', 'ARMATURE'); mod.object = rig
    mat = material(keeper_atlas() if keeper else atlas(1))
    if keeper:
        mat.name = 'MM_Keeper'
        mat.node_tree.nodes['Principled BSDF'].inputs['Emission Strength'].default_value = 0.0     # flesh: no self-light
        mat.node_tree.nodes['Principled BSDF'].inputs['Roughness'].default_value = 0.8
    ob.data.materials.append(mat)
    make_clips()
    clips = build_actions(rig)
    sockets(rig, coll)
    if keeper:
        out = {'tris': sum(len(p.vertices) - 2 for p in ob.data.polygons), 'clips': clips, 'glbs': []}
        if export_files:
            models = os.path.join(os.path.dirname(mm.ART), 'project', 'assets', 'models')
            # SK_Keeper.glb is the Tripo keeper now (design ruling, 2026-11-30): art/trials/tripo_keeper/scripts/tk_ship.py writes
            # it. The procedural keeper stays in kit_keeper.blend as the rig and clip source; nothing is exported.
            pass
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_keeper.blend'))
        return out
    with open(os.path.join(mm.ART, 'rigs', 'simulacrum.json'), 'w', encoding='utf-8', newline='\n') as f:
        json.dump(rig_json(clips), f, indent=1)
    out = {'tris': sum(len(p.vertices) - 2 for p in ob.data.polygons), 'clips': clips, 'glbs': []}
    models = os.path.join(os.path.dirname(mm.ART), 'project', 'assets', 'models')
    for k in TINTS:
        tex = mat.node_tree.nodes['Image Texture']
        tex.image = atlas(k) if k != 1 else tex.image
        # retired (design ruling, 2026-11-30): joiners are literal clones of the keeper and use SK_Keeper.glb; the paper
        # SK_Simulacrum_1..4 are no longer exported (kit_simulacrum.blend keeps them as a reference)
    tex = mat.node_tree.nodes['Image Texture']
    tex.image = bpy.data.images['T_Simulacrum_1']
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_simulacrum.blend'))
    return out
