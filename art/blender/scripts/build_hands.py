# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""The keeper's first-person hands (the lead, 2026-11-28: "the held stack shown at the lower right until there are
hand models"; the design ruling, playtest 2026-11-27d #6). One skinned mesh, SK_KeeperHands.glb: two hands and forearms
in the keeper's bottle-green wool coat, turned-back cuffs with a brass button, linen shirt cuffs, ink on the right
index and middle fingertips. Low-poly in the house style, one 256 px painted atlas, ~3k tris.

VIEW FRAME (Blender): the camera at the origin, looking -Y, up +Z; the keeper's right is -X. In the engine (-x, z, y)
that is the camera's own frame: forward -Z, up +Y, right +X. Parent the root to the camera at (0, 0, 0) with no
rotation; the shoulders sit just behind and below the eye, out of view.

RIG (37 bones): root; per side (_R, _L): upperarm, forearm, hand, thumb_01..03, index_01..03, middle_01..03,
ring_01..03, pinky_01..03. Poses are written as wrist targets, hand orientation and finger curls (pose() below),
solved here (two-bone IK with the elbow down and out) and keyed as plain bone transforms: the engine needs no IK.

CLIPS (24 fps; art/rigs/keeper_hands.json lists frames, loops and event frames): idle_empty, hold_s1..s4 (a stack of
1-4 octavos/duodecimos), hold_l1..l4 (quartos/folios), hold_letter (a document held up), reach_shelve, pickup_floor, read_hold, read_turn,
cast_still / _flame / _lift / _weight / _join / _book / _ink (the composed spells' elements: a spell plays its two
elements back to back), light_lamp, recoil_hot / _heavy / _repel / _possess / _loop.

SOCKETS (empties on bones): SOCKET_Stack / SOCKET_Stack_L (hand_L: the held stack's bottom-face centre between the
palms in hold_s* / hold_l*; the socket frame is a book lying in place, attach with zero rotation), SOCKET_Letter
(hand_R: a document held up facing the eye, hold_letter), SOCKET_Book (between the hands, on the right hand: the open book, read_*), SOCKET_Grip_R (right
fingers: the book being shelved or picked up), SOCKET_Flame (right index tip: light_lamp, cast_flame),
SOCKET_Cast_R / SOCKET_Cast_L (palms: spell particles), SOCKET_View (root: the camera's origin).

    import build_hands as bh; bh.main()            # builds, exports SK_KeeperHands.glb, writes the rig json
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
R = Vector((-1, 0, 0))          # the keeper's right
U = Vector((0, 0, 1))           # up
F = Vector((0, -1, 0))          # forward (the view)


def V(r, u, f):
    """A point or direction in view terms (right, up, forward, metres) as Blender coordinates."""
    return R * r + U * u + F * f


L_UP, L_FORE = 0.30, 0.27       # upper arm, forearm (m)
PALM = 0.088                    # wrist to the middle knuckle
FINGERS = {                     # name: (knuckle along, toward-thumb offset, phalanges (m), radius (m))
    'index': (0.084, 0.026, (0.040, 0.024, 0.019), 0.0092),
    'middle': (0.088, 0.008, (0.044, 0.028, 0.020), 0.0096),
    'ring': (0.084, -0.010, (0.041, 0.026, 0.019), 0.0090),
    'pinky': (0.076, -0.027, (0.032, 0.019, 0.017), 0.0078),
}
THUMB = ((0.022, 0.024, -0.016), (0.040, 0.030, 0.024), 0.0108)     # base (along, toward thumb, toward palm); phalanges; radius
SIDES = {'R': 1, 'L': -1}


# --------------------------------------------------------------- solving --
def rot(v, axis, deg):
    return Matrix.Rotation(math.radians(deg), 3, axis.normalized()) @ v


def frame(y, z):
    """A bone frame: Y along y, Z as near z as stays perpendicular, X = Y x Z."""
    y = y.normalized()
    z = (z - y * z.dot(y))
    if z.length < 1e-6:
        z = U - y * U.dot(y)
    z = z.normalized()
    x = y.cross(z)
    return Matrix((x, y, z)).transposed()


def mat4(rot3, head):
    m = rot3.to_4x4()
    m.translation = head
    return m


def solve(p, side):
    """{bone: armature-space 4x4} for one arm in pose p (see pose())."""
    s = SIDES[side]
    S = V(0.19 * s, -0.30, -0.06)
    W = V(p['w'][0] * s, p['w'][1], p['w'][2])
    d = V(p['d'][0] * s, p['d'][1], p['d'][2]).normalized()
    zb = V(p['n'][0] * s, p['n'][1], p['n'][2]).normalized()      # the back of the hand
    # two-bone IK, the elbow down and out
    D = W - S
    dist = min(D.length, L_UP + L_FORE - 1e-4)
    D = D.normalized()
    W = S + D * dist
    a = (L_UP ** 2 - L_FORE ** 2 + dist ** 2) / (2 * dist)
    h = math.sqrt(max(0.0, L_UP ** 2 - a ** 2))
    pole = V(0.55 * s, -1.0, 0.15 + p.get('elbow', 0.0))
    pole = (pole - D * pole.dot(D)).normalized()
    E = S + D * a + pole * h
    out = {}
    hand = frame(d, zb)
    fz = hand.col[2]
    out[f'forearm_{side}'] = mat4(frame(W - E, fz), E)
    out[f'upperarm_{side}'] = mat4(frame(E - S, out[f'forearm_{side}'].to_3x3().col[2]), S)
    out[f'hand_{side}'] = mat4(hand, W)
    Y, Z = hand.col[1], hand.col[2]
    thumbside = -s * Y.cross(Z)                                   # toward the thumb
    curl_axis = -(Y.cross(Z))                                     # rotates Y toward the palm
    spread = p.get('spread', 0.15)
    curls = p.get('curl', (0.1, 0.1, 0.1, 0.1, 0.1))
    for k, (fname, (along, off, ph, _r)) in enumerate(FINGERS.items()):
        c = curls[k + 1]
        c = c if isinstance(c, (tuple, list)) else (70 * c, 95 * c, 55 * c)
        head = W + Y * along + thumbside * off + Z * 0.004
        dirv = rot(Y, Z, s * spread * (off / 0.027) * 12)          # fan the fingers about the back-of-hand normal
        zz = Z.copy()
        acc = 0.0
        for j in range(3):
            acc += c[j]
            dj = rot(dirv, curl_axis, acc)
            zj = rot(zz, curl_axis, acc)
            out[f'{fname}_0{j + 1}_{side}'] = mat4(frame(dj, zj), head)
            head = head + dj * ph[j]
    # thumb: from the base of the palm, swung toward the index (opposition) and the palm
    tb, tph, _ = THUMB
    tc = curls[0]
    tc = tc if isinstance(tc, (tuple, list)) else (15 * tc, 35 * tc, 45 * tc)
    opp = p.get('thumb', 0.3)                                       # 0 = beside the palm, 1 = across it
    head = W + Y * tb[0] + thumbside * tb[1] + Z * tb[2]
    tdir = rot(rot(Y, Z, -s * (40 - 25 * opp)), curl_axis, 25 + 30 * opp)
    tz = rot(thumbside, Y, 0)                                       # the thumbnail faces away from the palm, sideways
    tz = (tz + Z * 0.6).normalized()
    t_axis = (tdir.cross(tz)).normalized()                          # the thumb curls across the palm
    acc = 0.0
    for j in range(3):
        acc += tc[j]
        dj = rot(tdir, t_axis, -acc)
        zj = rot(tz, t_axis, -acc)
        out[f'thumb_0{j + 1}_{side}'] = mat4(frame(dj, zj), head)
        head = head + dj * tph[j]
    return out


def solve_pose(p):
    out = {'root': Matrix.Identity(4)}
    for side in ('R', 'L'):
        out.update(solve(p[side], side))
    return out


def pose(w, d=(0, 0, 1), n=(0, 1, 0), curl=0.15, spread=0.15, thumb=0.3, elbow=0.0):
    """One arm: w the wrist (right, up, forward in m, mirrored for the left), d the fingers' direction, n the back of
    the hand's normal, curl one value (all fingers) or five (thumb, index, middle, ring, pinky), each a value 0-1
    or three joint angles (deg)."""
    c = curl if isinstance(curl, (tuple, list)) and len(curl) == 5 else (curl,) * 5
    return dict(w=w, d=d, n=n, curl=c, spread=spread, thumb=thumb, elbow=elbow)


# ------------------------------------------------------------------ mesh --
REG = {'skin': (0.0, 0.0, 0.5, 0.5), 'ink': (0.5, 0.0, 0.75, 0.25), 'nail': (0.75, 0.0, 1.0, 0.25),
       'linen': (0.5, 0.25, 0.75, 0.5), 'brass': (0.75, 0.25, 1.0, 0.5), 'wool': (0.0, 0.5, 0.5, 1.0),
       'facing': (0.5, 0.5, 1.0, 0.75), 'lining': (0.5, 0.75, 1.0, 1.0)}


SIM_TINTS = {1: '#2B3A86', 2: '#8A2222', 3: '#2E806B', 4: '#C08A1E'}     # as build_simulacrum.TINTS


def atlas_image(size=256, sim=None):
    """The hands' atlas; sim = 1..4 paints a simulacrum's (a joiner's own hands): paper for skin and coat, hatched in
    ink, the cuff's facing and the inked fingertips in the peer's tint."""
    rng = np.random.default_rng(7)
    img = np.zeros((size, size, 4), np.float32)
    img[..., 3] = 1

    def noise(h, w, scale):
        g = rng.random((h // scale + 2, w // scale + 2))
        ys = np.linspace(0, g.shape[0] - 1.001, h); xs = np.linspace(0, g.shape[1] - 1.001, w)
        y0 = ys.astype(int); x0 = xs.astype(int); fy = (ys - y0)[:, None]; fx = (xs - x0)[None, :]
        a = g[y0][:, x0]; b = g[y0][:, x0 + 1]; c = g[y0 + 1][:, x0]; d = g[y0 + 1][:, x0 + 1]
        return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy

    def fill(key, rgb, var=0.08, scale=8, weave=False):
        x0, y0, x1, y1 = REG[key]
        X0, Y0, X1, Y1 = int(x0 * size), int(y0 * size), int(x1 * size), int(y1 * size)
        h, w = Y1 - Y0, X1 - X0
        n = noise(h, w, scale) - 0.5
        col = np.array([mm.srgb_to_linear(c) if False else c for c in rgb], np.float32)
        block = col[None, None, :] * (1 + var * 2 * n[..., None])
        if weave:
            yy, xx = np.mgrid[0:h, 0:w]
            block *= (0.94 + 0.06 * ((xx // 2 + yy // 2) % 2))[..., None]
        img[Y0:Y1, X0:X1, :3] = np.clip(block, 0, 1)
        return Y0, X0, h, w

    def h2rgb(hx):
        hx = hx.lstrip('#')
        return [int(hx[i:i + 2], 16) / 255 for i in (0, 2, 4)]
    if sim:
        tint = h2rgb(SIM_TINTS[sim])
        def hatch(key, every, angle):
            x0, y0, x1, y1 = REG[key]
            X0, Y0, X1, Y1 = int(x0 * size), int(y0 * size), int(x1 * size), int(y1 * size)
            yy, xx = np.mgrid[0:Y1 - Y0, 0:X1 - X0]
            a = math.radians(angle)
            m = ((xx * math.cos(a) + yy * math.sin(a)) % every < 1.2) & (rng.random(yy.shape) < 0.85)
            img[Y0:Y1, X0:X1, :3][m] = np.array(h2rgb('#1E1A22'), np.float32)
        fill('skin', h2rgb('#E9E0C9'), 0.05, 6); hatch('skin', 9, 40)
        Y0, X0, h, w = fill('ink', h2rgb('#E9E0C9'), 0.05, 6)
        yy, xx = np.mgrid[0:h, 0:w]
        img[Y0:Y0 + h, X0:X0 + w, :3][yy > h * 0.35] = np.array(tint, np.float32) * 0.85       # fingertips dipped in the tint
        fill('nail', h2rgb('#F3EEDF'), 0.03, 8)
        fill('linen', h2rgb('#F3EEDF'), 0.04, 4); hatch('linen', 7, 80)
        fill('brass', h2rgb('#1E1A22'), 0.1, 3)
        fill('wool', h2rgb('#DCD2BA'), 0.06, 3); hatch('wool', 6, -35)
        fill('facing', [c * 0.9 for c in tint], 0.08, 3); hatch('facing', 8, 20)
        fill('lining', [c * 0.6 for c in tint], 0.08, 4)
    else:
        fill('skin', h2rgb('#C99A7C'), 0.10, 6)
        Y0, X0, h, w = fill('ink', h2rgb('#C99A7C'), 0.10, 6)
        yy, xx = np.mgrid[0:h, 0:w]
        blot = (noise(h, w, 4) > 0.48) & (yy > h * 0.35)                # ink toward the tips
        img[Y0:Y0 + h, X0:X0 + w, :3][blot] = np.array(h2rgb('#20263A'), np.float32) * 0.9 + img[Y0:Y0 + h, X0:X0 + w, :3][blot] * 0.1
        fill('nail', h2rgb('#E0BBA8'), 0.05, 8)
        fill('linen', h2rgb('#E8E0CC'), 0.05, 4, weave=True)
        fill('brass', h2rgb('#B8913A'), 0.18, 3)
        fill('wool', h2rgb('#2F4A36'), 0.10, 3, weave=True)
        fill('facing', h2rgb('#5A2A22'), 0.08, 3, weave=True)           # the cuff's turned-back oxblood facing
        fill('lining', h2rgb('#3A2E24'), 0.08, 4)
    im = bpy.data.images.new('T_KeeperHands' + (f'_Sim{sim}' if sim else ''), size, size)
    im.pixels.foreach_set(img[::-1].ravel())                        # rows bottom-up for Blender
    im.file_format = 'PNG'
    im.pack()
    im.use_fake_user = True
    return im


def hands_material(im):
    m = bpy.data.materials.new('MM_KeeperHands')
    m.use_nodes = True
    nt = m.node_tree
    bsdf = nt.nodes['Principled BSDF']
    tex = nt.nodes.new('ShaderNodeTexImage'); tex.image = im; tex.interpolation = 'Linear'
    nt.links.new(tex.outputs['Color'], bsdf.inputs['Base Color'])
    bsdf.inputs['Roughness'].default_value = 0.75
    return m


class Builder:
    """Parts as rings of verts in the rest pose; each vertex carries {bone: weight}; faces carry an atlas region."""

    def __init__(self):
        self.bm = bmesh.new()
        self.uv = self.bm.loops.layers.uv.verify()
        self.w = {}

    def ring(self, centre, axis, zref, r, n, weights, squash=1.0):
        x = axis.cross(zref).normalized()
        z = x.cross(axis).normalized()
        vs = []
        for i in range(n):
            a = 2 * math.pi * i / n
            v = self.bm.verts.new(centre + x * (r * math.cos(a)) + z * (r * squash * math.sin(a)))
            self.w[v] = dict(weights)
            vs.append(v)
        return vs

    def face(self, verts, region, uvs):
        try:
            f = self.bm.faces.new(verts)
        except ValueError:
            return None
        x0, y0, x1, y1 = REG[region]
        pad = 0.01
        for l, (u, v) in zip(f.loops, uvs):
            l[self.uv].uv = (x0 + pad + (x1 - x0 - 2 * pad) * u, 1 - (y0 + pad + (y1 - y0 - 2 * pad) * v))
        return f

    def tube(self, rings, regions, cap=None):
        """Quads between consecutive rings (all n verts); regions[k] for the band after ring k; cap: region of an
        end cap (a fan to a centre vert) on the last ring."""
        n = len(rings[0])
        for k in range(len(rings) - 1):
            a, b = rings[k], rings[k + 1]
            for i in range(n):
                j = (i + 1) % n
                self.face((a[i], a[j], b[j], b[i]), regions[k],
                          ((i / n, k / (len(rings) - 1)), ((i + 1) / n, k / (len(rings) - 1)),
                           ((i + 1) / n, (k + 1) / (len(rings) - 1)), (i / n, (k + 1) / (len(rings) - 1))))
        if cap:
            last = rings[-1]
            c = self.bm.verts.new(sum((v.co for v in last), Vector()) / n)
            self.w[c] = dict(self.w[last[0]])
            for i in range(n):
                j = (i + 1) % n
                self.face((last[i], last[j], c), cap, ((i / n, 0.9), ((i + 1) / n, 0.9), (0.5, 1.0)))

    def close_start(self, ring, region):
        n = len(ring)
        c = self.bm.verts.new(sum((v.co for v in ring), Vector()) / n)
        self.w[c] = dict(self.w[ring[0]])
        for i in range(n):
            j = (i + 1) % n
            self.face((ring[j], ring[i], c), region, ((i / n, 0.1), ((i + 1) / n, 0.1), (0.5, 0.0)))


def build_arm(B, M, side):
    """One arm in the rest pose M (bone -> 4x4)."""
    s = SIDES[side]
    up, fo, ha = M[f'upperarm_{side}'], M[f'forearm_{side}'], M[f'hand_{side}']
    S, E, W = up.translation, fo.translation, ha.translation
    fy, fz = fo.to_3x3().col[1], fo.to_3x3().col[2]
    uy, uz = up.to_3x3().col[1], up.to_3x3().col[2]
    hy, hz = ha.to_3x3().col[1], ha.to_3x3().col[2]
    ub, fb, hb = f'upperarm_{side}', f'forearm_{side}', f'hand_{side}'
    n = 12
    # the sleeve: upper arm into the forearm, tapering to the cuff
    rings = [B.ring(S - uy * 0.02, uy, uz, 0.062, n, {ub: 1}),
             B.ring(S + uy * (L_UP * 0.6), uy, uz, 0.058, n, {ub: 1}),
             B.ring(E, (uy + fy).normalized(), fz, 0.056, n, {ub: 0.5, fb: 0.5}),
             B.ring(E + fy * 0.08, fy, fz, 0.052, n, {fb: 1}),
             B.ring(W - fy * 0.075, fy, fz, 0.047, n, {fb: 1})]
    B.tube(rings, ['wool'] * 4)
    B.close_start(rings[0], 'wool')
    # the turned-back cuff: a wider band of the oxblood facing, a brass button on its outer side
    c0 = B.ring(W - fy * 0.078, fy, fz, 0.052, n, {fb: 1})
    c1 = B.ring(W - fy * 0.030, fy, fz, 0.054, n, {fb: 1})
    c2 = B.ring(W - fy * 0.026, fy, fz, 0.046, n, {fb: 1})          # the cuff's lip turns in
    B.tube([c0, c1, c2], ['facing', 'lining'])
    outer = (-s * fy.cross(fz)).normalized() * -1                    # the arm's outer side (away from the body)
    bc = W - fy * 0.054 + outer * 0.055
    bt = B.ring(bc, outer, fy, 0.007, 8, {fb: 1})
    btop = B.ring(bc + outer * 0.004, outer, fy, 0.0055, 8, {fb: 1})
    B.tube([bt, btop], ['brass'], cap='brass')
    # the shirt's linen cuff, just showing
    l0 = B.ring(W - fy * 0.040, fy, fz, 0.043, n, {fb: 1})
    l1 = B.ring(W - fy * 0.008, fy, fz, 0.040, n, {fb: 0.7, hb: 0.3})
    l2 = B.ring(W - fy * 0.004, fy, fz, 0.034, n, {fb: 0.7, hb: 0.3})
    B.tube([l0, l1, l2], ['linen', 'linen'])
    # wrist and palm: flattened rings lofted to the knuckles
    thumbside = -s * hy.cross(hz)
    wr = [B.ring(W - hy * 0.01, hy, hz, 0.028, n, {fb: 0.5, hb: 0.5}, squash=0.68),
          B.ring(W + hy * 0.025, hy, hz, 0.036, n, {hb: 1}, squash=0.55),
          B.ring(W + hy * 0.060 + thumbside * 0.002, hy, hz, 0.043, n, {hb: 1}, squash=0.42),
          B.ring(W + hy * 0.082, hy, hz, 0.044, n, {hb: 1}, squash=0.38)]
    B.tube(wr, ['skin'] * 3)
    B.close_start(wr[0], 'skin')
    B.close_start(list(reversed(wr[-1])), 'skin')
    # fingers and thumb: a tube per digit through its joints, a cap at the tip, a nail on the last phalanx
    digits = [(f, FINGERS[f][2], FINGERS[f][3]) for f in FINGERS] + [('thumb', THUMB[1], THUMB[2])]
    for name, ph, rad in digits:
        bones = [f'{name}_0{j}_{side}' for j in (1, 2, 3)]
        mats = [M[b] for b in bones]
        rings = []
        heads = [m.translation for m in mats]
        tip = heads[2] + mats[2].to_3x3().col[1] * ph[2]
        prev = hb
        for j in range(3):
            y, z = mats[j].to_3x3().col[1], mats[j].to_3x3().col[2]
            r0 = rad * (1 - 0.08 * j)
            rings.append(B.ring(heads[j] + y * 0.002, y, z, r0, 8, {prev: 0.5, bones[j]: 0.5}, squash=0.85))
            rings.append(B.ring(heads[j] + y * ph[j] * 0.5, y, z, r0 * 0.94, 8, {bones[j]: 1}, squash=0.85))
            prev = bones[j]
        y3, z3 = mats[2].to_3x3().col[1], mats[2].to_3x3().col[2]
        rings.append(B.ring(tip - y3 * 0.004, y3, z3, rad * 0.78, 8, {bones[2]: 1}, squash=0.8))
        rings.append(B.ring(tip + y3 * 0.001, y3, z3, rad * 0.45, 8, {bones[2]: 1}, squash=0.8))
        inked = side == 'R' and name in ('index', 'middle')
        regs = ['skin'] * (len(rings) - 3) + ['ink' if inked else 'skin'] * 2
        B.tube(rings, regs, cap='ink' if inked else 'skin')
        # the nail: a thin plate on the back of the last phalanx
        nc = heads[2] + y3 * ph[2] * 0.62 + z3 * rad * 0.72
        nw, nl = rad * 0.75, ph[2] * 0.55
        xax = y3.cross(z3)
        vs = [B.bm.verts.new(nc + xax * a * nw + y3 * b * nl * 0.5) for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
        for v in vs:
            B.w[v] = {bones[2]: 1}
        B.face(vs, 'nail', ((0, 0), (1, 0), (1, 1), (0, 1)))


# ------------------------------------------------------------------- rig --
BONES = ['root'] + [f'{b}_{s}' for s in ('R', 'L') for b in
                    ['upperarm', 'forearm', 'hand'] + [f'{d}_0{j}' for d in ('thumb', 'index', 'middle', 'ring', 'pinky') for j in (1, 2, 3)]]


def parent_of(b):
    if b == 'root':
        return None
    name, side = b.rsplit('_', 1)
    if name == 'upperarm':
        return 'root'
    if name == 'forearm':
        return f'upperarm_{side}'
    if name == 'hand':
        return f'forearm_{side}'
    d, j = name.rsplit('_', 1)
    return f'hand_{side}' if j == '01' else f'{d}_0{int(j) - 1}_{side}'


def bone_len(b):
    if b == 'root':
        return 0.05
    name, side = b.rsplit('_', 1)
    if name == 'upperarm':
        return L_UP
    if name == 'forearm':
        return L_FORE
    if name == 'hand':
        return PALM
    d, j = name.rsplit('_', 1)
    ph = THUMB[1] if d == 'thumb' else FINGERS[d][2]
    return ph[int(j) - 1]


REST = {'R': pose((0.17, -0.20, 0.36), d=(0, 0.05, 1), n=(0, 1, 0), curl=0.0, spread=0.25, thumb=0.0),
        'L': pose((0.17, -0.20, 0.36), d=(0, 0.05, 1), n=(0, 1, 0), curl=0.0, spread=0.25, thumb=0.0)}


def build_rig(coll, M):
    arm = bpy.data.armatures.new('SK_KeeperHands_Rig')
    rig = bpy.data.objects.new('SK_KeeperHands', arm)
    coll.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    for o in bpy.context.view_layer.objects:
        o.select_set(False)
    rig.select_set(True)
    bpy.ops.object.mode_set(mode='EDIT')
    eb = {}
    for b in BONES:
        e = arm.edit_bones.new(b)
        e.head = (0, 0, 0); e.tail = (0, 0.05, 0)
        e.matrix = M[b]
        e.length = bone_len(b)
        p = parent_of(b)
        if p:
            e.parent = eb[p]
            e.use_connect = False
        eb[b] = e
    bpy.ops.object.mode_set(mode='OBJECT')
    for pb in rig.pose.bones:
        pb.rotation_mode = 'QUATERNION'
    return rig


def apply_pose(rig, M):
    for b in BONES:                                       # parents first (BONES is ordered)
        rig.pose.bones[b].matrix = M[b]
        bpy.context.view_layer.update()


def key_pose(rig, frame_no, M):
    apply_pose(rig, M)
    for b in BONES:
        pb = rig.pose.bones[b]
        pb.keyframe_insert('rotation_quaternion', frame=frame_no)
        pb.keyframe_insert('location', frame=frame_no)


# ----------------------------------------------------------------- poses --
def P(R_, L_):
    return {'R': R_, 'L': L_}


LOW = pose((0.21, -0.20, 0.32), d=(-0.2, 0.15, 1), n=(0.45, 1, 0.1), curl=0.35, thumb=0.2)          # at rest, just in view
OUT = pose((0.24, -0.46, 0.20), d=(0, -0.8, 0.6), n=(0.5, 0.6, 0.4), curl=0.4, thumb=0.2)          # dropped out of view
IDLE = P(LOW, OUT)
BOOK = {'s': (0.15, 0.23, 0.032), 'l': (0.24, 0.30, 0.04),         # a held book: width, depth, thickness (m)
        'd': (0.105, 0.17, 0.028), 'q': (0.235, 0.30, 0.04), 'f': (0.29, 0.42, 0.04), 't': (0.14, 0.20, 0.03)}
# EVERY HELD FORM GRIPPED (FP-14, the playtest 2026-12-12: "should just hold it with hands"; the lead: each form visibly
# gripped, the hands touching it): s and l were the only stack holds, octavo-wide (0.23 m across) and between a quarto and
# a folio (0.36), so a tablet (0.20) or a duodecimo (0.17) hung 15-30 mm off both palms and a folio (0.42) ran 30 mm into
# them. Each form now has its own: d duodecimo, q quarto, f folio, t tablet (s stays the octavo's, l the old large
# hold's), on its own socket (STACK_SOCKET), and the scroll its own grip (scroll_hold, SOCKET_Scroll)
FORM_SIZES = ('d', 'q', 'f', 't')
STACK_SOCKET = {'s': 'SOCKET_Stack', 'l': 'SOCKET_Stack_L', 'd': 'SOCKET_Stack_D', 'q': 'SOCKET_Stack_Q',
                'f': 'SOCKET_Stack_F', 't': 'SOCKET_Stack_T'}
SIZE_NAME = {'s': 'octavo', 'l': 'quarto or folio (the one large hold, before the per-form holds)', 'd': 'duodecimo',
             'q': 'quarto', 'f': 'folio', 't': 'tablet'}


# the stack lies across both palms: its length (the books' height, spines toward the eye) runs across the view
SPAN = {'s': 0.23, 'l': 0.36, 'd': 0.17, 'q': 0.30, 'f': 0.42, 't': 0.20}  # across: the book's height (l: between a quarto and a folio)
STACK_C = {'s': (0.02, -0.115, 0.40), 'l': (0.02, -0.125, 0.46),    # the stack's bottom-face centre (right, up, forward), one book
           'd': (0.02, -0.112, 0.38), 'q': (0.02, -0.122, 0.44), 'f': (0.02, -0.128, 0.48), 't': (0.02, -0.115, 0.39)}
# each further book: the stack this much lower and this much further out (by size). The view's vertical half-angle is ~25 deg
# (80 horizontal at 16:9): the bottom book (the palms) wants ~18 deg down, the top ~4 deg under the crosshair (a book is
# 3.2 / 4 cm thick), and the stack within 0.6 m of the eye (e2e_hands' hold check)
STACK_DROP = {'s': 0.012, 'l': 0.020, 'd': 0.012, 'q': 0.020, 'f': 0.020, 't': 0.012}
STACK_PUSH = {'s': 0.035, 'l': 0.025, 'd': 0.035, 'q': 0.025, 'f': 0.025, 't': 0.035}
HOLD_D = (-0.15, 0.12, 1)                                           # fingers forward along the stack's end (mirrored for the left)
HOLD_N = (1, -0.35, 0.05)                                           # the backs of the hands outward: palms on the ends
PALM_IN = {k: -0.008 for k in SPAN}                                 # palm surface just outside the stack's end
# THE SCROLL (SM_Vol_Scroll_*: a roll lying along its local Y, radius, body length, knob length, knob radius; origin at the
# base centre): lying across the view in both hands, held as a rolled map is carried, an overhand grip inside its knobs:
# each palm on the roll's near top, the backs of the hands toward the eye, the fingers over the top and down its far
# side, the thumb under it from the near side (the digits are fitted to the roll). (A first try held it palms up from
# below: the hands all but hid under it and the thumbs came through its front)
SCROLL = (0.032, 0.30, 0.03, 0.014)
SCROLL_C = (0.02, -0.10, 0.38)                                      # the roll's axis, its middle (right, up, forward)
SCROLL_GRIP = 0.085                                                 # each palm's middle this far either side of it
SCROLL_D = (-0.2, 0.75, 0.65)                                       # fingers up and forward over the roll, a little in
SCROLL_N = (0.25, 0.55, -0.8)                                       # the back of the hand toward the eye, a little up and out
LETTER_SIZE = (0.10, 0.15)                                          # SM_Doc_*: width, height (m)


def view(v):
    """Blender coordinates back to view terms (right, up, forward)."""
    return (-v.x, v.z, -v.y)


def wrist_under(palm, d, n, side):
    """The wrist target (pose() terms, mirrored for the left) that puts the palm's centre at `palm` (view terms, the
    actual position) with the hand frame from d, n: the palm centre is 5 cm along the hand and 2.2 cm off its back."""
    s = SIDES[side]
    hf = frame(V(d[0] * s, d[1], d[2]), V(n[0] * s, n[1], n[2]))
    W = V(*palm) - hf.col[1] * 0.05 + hf.col[2] * 0.022
    r, u, f = view(W)
    return (r * s, u, f)


def hold(size, n):
    """The stack gripped from its two ends: each palm flat on an end of the bottom book, the back of the hand outward,
    fingers forward along the end and a little under it, the thumb up over the top edge. The stack's bottom-face centre is STACK_C (on SOCKET_Stack / SOCKET_Stack_L, on hand_L); a
    taller stack sits a little lower."""
    # A TALLER STACK IS HELD LOWER AND FURTHER OUT (the director's r41 shots: four books rose to the crosshair and the hands that
    # hold them fell below the frame, only thumbs and cuffs in view): each book past the first lowers the stack by
    # STACK_DROP and carries it STACK_PUSH further out, the grip on it the same (the socket rides hand_L, so the stack
    # follows). Four octavos: the top ~4 degrees under the crosshair, the palms ~18 degrees down, inside the view's ~25
    # (the first try, 3 cm down a book, put the palms at 23 degrees: still cut off in the short set's shot).
    c = (STACK_C[size][0], STACK_C[size][1] - STACK_DROP[size] * (n - 1), STACK_C[size][2] + STACK_PUSH[size] * (n - 1))
    sag = 0.004 * (n - 1)
    half = SPAN[size] / 2 - PALM_IN[size]
    out = {}
    for side, sx in (('R', 1), ('L', -1)):
        palm = (c[0] + sx * half, c[1] + 0.012 - sag, c[2] - 0.015)
        out[side] = pose(wrist_under(palm, HOLD_D, HOLD_N, side), d=HOLD_D, n=HOLD_N,
                         curl=(0.2, 0.3, 0.3, 0.32, 0.36), spread=0.1, thumb=0.35)
    return out


def scroll_hold():
    """An overhand grip: each palm on the roll's near top, SCROLL_GRIP either side of its middle, so the fingers reach
    over it and down its far side (their curls: fitted, art/trials/fp_arms/fp_rig.py)."""
    R_ = SCROLL[0]
    out = {}
    for side, sx in (('R', 1), ('L', -1)):
        palm = (SCROLL_C[0] + sx * SCROLL_GRIP, SCROLL_C[1] + 0.006, SCROLL_C[2] - R_ - 0.006)
        out[side] = pose(wrist_under(palm, SCROLL_D, SCROLL_N, side), d=SCROLL_D, n=SCROLL_N,
                         curl=(0.6, 0.7, 0.72, 0.75, 0.78), spread=0.05, thumb=0.8)
    return out


def reach_poses():
    """reach_shelve's right hand: `up` gripping the book at the shelf (frame 12), `let` releasing it (frame 18)."""
    up = pose((0.10, 0.02, 0.52), d=(-0.05, 0.25, 1), n=(-0.9, 0.1, 0.2), curl=(0.4, 0.45, 0.5, 0.55, 0.6), thumb=0.6)
    let = with_(up, curl=(0.1, 0.15, 0.15, 0.2, 0.2), w=(0.10, 0.03, 0.56))
    return up, let


def letter_hold():
    """A letter held up by its bottom edge in the right hand, facing the eye and tipped back: fingers behind the sheet,
    thumb in front; the left hand at rest just in view."""
    rw = pose((0.07, -0.19, 0.34), d=(-0.25, 1, -0.15), n=(0.25, 0.25, 1), curl=(0.45, 0.2, 0.2, 0.25, 0.3), spread=0.1, thumb=0.7)
    return P(rw, LOW)


def with_(p, **kw):
    q = dict(p)
    q.update({k: (v if k != 'curl' or (isinstance(v, (tuple, list)) and len(v) == 5) else (v,) * 5) for k, v in kw.items()})
    return q


def lerp_pose(a, b, t):
    """Blend two arm poses (positions and directions linearly, curls per joint)."""
    def L(x, y):
        if isinstance(x, (tuple, list)):
            return tuple(L(i, j) for i, j in zip(x, y))
        return x + (y - x) * t
    return {k: L(a[k], b[k]) for k in a}


def ease(t):
    return t * t * (3 - 2 * t)


READ = P(pose((0.10, -0.12, 0.34), d=(-0.45, 0.2, 1), n=(0.35, -1, 0.1), curl=(0.4, 0.3, 0.3, 0.35, 0.4), thumb=0.0),
         pose((0.10, -0.12, 0.34), d=(-0.45, 0.2, 1), n=(0.35, -1, 0.1), curl=(0.4, 0.3, 0.3, 0.35, 0.4), thumb=0.0))
CLIPS = {}                                                    # name: (frames, loop, events, keys [(frame, pose)])


def clip(name, keys, loop=False, events=None, use=''):
    CLIPS[name] = dict(keys=keys, loop=loop, events=events or {}, use=use)


def make_clips():
    breathe = lambda p, k: P(with_(p['R'], w=(p['R']['w'][0], p['R']['w'][1] + 0.004 * k, p['R']['w'][2])),
                             with_(p['L'], w=(p['L']['w'][0], p['L']['w'][1] + 0.004 * k, p['L']['w'][2])))
    clip('idle_empty', [(1, IDLE), (48, breathe(IDLE, 1)), (96, IDLE)], loop=True, use='nothing held: the right hand rests at the lower edge')
    for size in ('s', 'l') + FORM_SIZES:
        for n in (1, 2, 3, 4):
            h = hold(size, n)
            clip(f'hold_{size}{n}', [(1, h), (36, breathe(h, 1)), (72, h)], loop=True,
                 use=f'a stack of {n} {SIZE_NAME[size]}(s) on {STACK_SOCKET[size]}')
    hs = scroll_hold()
    clip('hold_scroll', [(1, hs), (36, breathe(hs, 1)), (72, hs)], loop=True, use='a scroll across both hands on SOCKET_Scroll')
    h1 = hold('s', 1)
    up, let = reach_poses()
    clip('reach_shelve', [(1, h1), (12, P(up, h1['L'])), (18, P(let, h1['L'])), (22, P(let, h1['L'])), (36, h1)],
         events={'release': 18}, use='the top book of the stack goes onto a shelf: SOCKET_Grip_R carries it to frame 18')
    # the game pitches the camera to the floor: both hands reach well down and forward into the view, close on the book
    # and lift it into hold_s1 (it rides SOCKET_Stack on hand_L throughout, so it rises from the floor with them)
    down = pose((0.10, -0.09, 0.48), d=(-0.35, -0.75, 0.6), n=(0.1, 0.5, 0.85), curl=0.1, spread=0.3, thumb=0.1)
    downL = pose((0.10, -0.09, 0.48), d=(-0.35, -0.75, 0.6), n=(0.1, 0.5, 0.85), curl=0.1, spread=0.3, thumb=0.1)
    grab = with_(down, curl=(0.45, 0.55, 0.6, 0.65, 0.65), w=(0.08, -0.11, 0.50))
    grabL = with_(downL, curl=(0.45, 0.55, 0.6, 0.65, 0.65), w=(0.08, -0.11, 0.50))
    clip('pickup_floor', [(1, P(down, downL)), (8, P(grab, grabL)), (14, P(grab, grabL)), (32, hold('s', 1))],
         events={'grab': 8}, use='a book taken from the floor or a heap (the camera pitched down, game): both hands reach '
                                 'down, close on it at frame 8 and lift it into hold_s1 on SOCKET_Stack')
    hl = letter_hold()
    clip('hold_letter', [(1, hl), (36, breathe(hl, 1)), (72, hl)], loop=True,
         use='a letter or document (SM_Doc_*) on SOCKET_Letter, held up facing the eye')
    rb, lb = READ['R'], READ['L']
    clip('read_hold', [(1, P(rb, lb)), (36, breathe(P(rb, lb), 1)), (72, P(rb, lb))], loop=True,
         use='an open book between the hands on SOCKET_Book')
    lift = pose((0.04, -0.07, 0.34), d=(-0.6, 0.4, 0.8), n=(-0.4, 0.2, -1), curl=(0.5, 0.2, 0.6, 0.7, 0.75), thumb=0.8)
    over = pose((-0.10, -0.08, 0.34), d=(-0.7, 0.3, 0.7), n=(-0.2, 0.5, -1), curl=(0.5, 0.2, 0.6, 0.7, 0.75), thumb=0.8)
    clip('read_turn', [(1, P(rb, lb)), (8, P(lift, lb)), (16, P(over, lb)), (24, P(over, lb)), (30, P(rb, lb))],
         events={'page': 15}, use='the right hand lifts the page corner and lays it over at frame 15')
    # the spells' elements: a gesture each, from LOW back to LOW
    g = {
        'still': (pose((0.10, -0.08, 0.40), d=(0, 1, 0.25), n=(0, 0.25, -1), curl=0.05, spread=0.1, thumb=0.0),          # palm out, flat
                  'a flat palm held out: stop'),
        'flame': (pose((0.12, -0.10, 0.38), d=(-0.1, 1, 0.4), n=(0, 0.3, -1), curl=(0.2, 0.0, 0.1, 0.3, 0.4), spread=0.6, thumb=0.3),
                  'fingers flick up and open'),
        'lift': (pose((0.12, -0.02, 0.38), d=(-0.2, 0.2, 1), n=(0, -1, 0.1), curl=0.25, spread=0.3, thumb=0.2),
                 'palm up, rising'),
        'weight': (pose((0.12, -0.30, 0.38), d=(-0.2, -0.1, 1), n=(0, 1, 0), curl=0.2, spread=0.2, thumb=0.2),
                   'palm down, pressing'),
        'join': (pose((0.03, -0.14, 0.38), d=(-1, 0.3, 0.6), n=(0, 1, 0.2), curl=(0.4, 0.6, 0.6, 0.6, 0.6), thumb=0.6),
                 'the hands come together, fingers interlacing'),
        'book': (pose((0.05, -0.14, 0.38), d=(-0.3, 0.3, 1), n=(0.9, -0.2, 0.3), curl=0.1, thumb=0.0),
                 'the palms open like a book'),
        'ink': (pose((0.08, -0.12, 0.40), d=(-0.2, 0.2, 1), n=(0.1, 1, 0.1), curl=(0.6, 0.0, 0.85, 0.9, 0.9), thumb=0.7),
                'the index writes a glyph in the air'),
    }
    for el, (pr, use) in g.items():
        pl = {'join': with_(pr, w=(0.03, -0.14, 0.38)), 'book': with_(pr, w=(0.05, -0.14, 0.38))}.get(el, LOW)
        keys = [(1, IDLE), (8, P(pr, pl)), (16, P(pr, pl)), (26, IDLE)]
        if el == 'lift':
            keys = [(1, IDLE), (8, P(with_(pr, w=(0.12, -0.16, 0.38)), pl)), (16, P(pr, pl)), (26, IDLE)]
        if el == 'weight':
            keys = [(1, IDLE), (8, P(with_(pr, w=(0.12, -0.12, 0.38)), pl)), (16, P(pr, pl)), (26, IDLE)]
        if el == 'ink':
            a = with_(pr, w=(0.05, -0.08, 0.40)); b = with_(pr, w=(0.12, -0.13, 0.40)); c = with_(pr, w=(0.07, -0.16, 0.40))
            keys = [(1, IDLE), (6, P(a, LOW)), (11, P(b, LOW)), (16, P(c, LOW)), (26, IDLE)]
        if el == 'flame':
            closed = with_(pr, curl=(0.6, 0.7, 0.75, 0.8, 0.8), spread=0.05)
            keys = [(1, IDLE), (7, P(closed, LOW)), (12, P(pr, LOW)), (18, P(pr, LOW)), (26, IDLE)]
        clip(f'cast_{el}', keys, events={'release': 12}, use=f'{use} (a spell plays its two elements back to back)')
    point = pose((0.08, -0.02, 0.50), d=(-0.1, 0.3, 1), n=(-0.2, 1, 0.1), curl=(0.6, 0.0, 0.8, 0.85, 0.85), thumb=0.7)
    clip('light_lamp', [(1, IDLE), (14, P(point, LOW)), (20, P(point, LOW)), (30, P(point, LOW)), (40, IDLE)],
         events={'ignite': 20}, use='the index reaches to the wick: the flame on SOCKET_Flame from frame 14, the lamp lit at 20')
    # recoils: from the holding pose, the curse acts while the stack is held
    jerk = pose((0.25, -0.18, 0.24), d=(0.3, 0.6, 0.6), n=(0.5, -0.5, -0.3), curl=0.05, spread=0.7, thumb=0.0)
    shake = with_(jerk, w=(0.28, -0.15, 0.26), d=(0.6, 0.4, 0.6))
    clip('recoil_hot', [(1, h1), (4, P(jerk, h1['L'])), (8, P(shake, h1['L'])), (12, P(jerk, h1['L'])), (16, P(shake, h1['L'])),
                        (24, h1)], events={'drop': 4}, use='hot (the Ash Stack): the hand snaps back and shakes')
    sag = hold('s', 1)
    sagR = with_(sag['R'], w=(0.17, -0.25, 0.32)); sagL = with_(sag['L'], w=(-0.06, -0.21, 0.32))
    clip('recoil_heavy', [(1, sag), (6, P(sagR, sagL)), (14, P(with_(sagR, w=(0.17, -0.22, 0.33)), with_(sagL, w=(-0.06, -0.18, 0.33)))),
                          (22, P(sagR, sagL)), (32, sag)], use='heavy (the Lead Stack): the arms drop and strain')
    pushR = with_(h1['R'], w=(0.27, -0.15, 0.24), n=(0.5, -1, -0.3))
    pushL = with_(h1['L'], w=(-0.20, -0.12, 0.24))
    clip('recoil_repel', [(1, h1), (4, P(pushR, pushL)), (14, P(pushR, pushL)), (24, h1)], use='repels: the hands are pushed apart and back')
    drift = with_(h1['R'], w=(0.04, -0.09, 0.42), d=(-0.6, 0.2, 0.8), curl=(0.2, 0.05, 0.5, 0.2, 0.6))
    twitch = with_(drift, curl=(0.4, 0.5, 0.1, 0.6, 0.2))
    clip('recoil_possess', [(1, h1), (12, P(drift, h1['L'])), (18, P(twitch, h1['L'])), (24, P(drift, h1['L'])),
                            (30, P(twitch, h1['L'])), (44, h1)], use='possession (the Lodestone Stack): the right hand moves on its own')
    nod = with_(h1['R'], w=(0.16, -0.10, 0.36))
    clip('recoil_loop', [(1, h1), (6, P(nod, h1['L'])), (12, h1), (18, P(nod, h1['L'])), (24, h1), (30, P(nod, h1['L'])), (36, h1)],
         use='recursive (the Loop Stack): the same small lift, again and again, exactly')


def build_actions(rig):
    made = []
    for name, c in CLIPS.items():
        act = bpy.data.actions.new(name)
        act.use_fake_user = True
        act['loop'] = int(c['loop'])
        rig.animation_data_create()
        rig.animation_data.action = act
        keys = c['keys']
        # in-betweens with ease, every 2 frames, so the engine's linear sampling reads smooth
        for (f0, p0), (f1, p1) in zip(keys, keys[1:]):
            for f in range(f0, f1, 2):
                t = ease((f - f0) / (f1 - f0))
                pp = {side: lerp_pose(p0[side], p1[side], t) for side in ('R', 'L')}
                key_pose(rig, f, solve_pose(pp))
        key_pose(rig, keys[-1][0], solve_pose(keys[-1][1]))
        act.frame_range = (1, keys[-1][0])
        made.append(name)
    rig.animation_data.action = None
    return made


def sockets(rig, coll, M):
    def sock(name, bone, loc, rot3=None, **props):
        e = bpy.data.objects.new(name, None)
        e.empty_display_size = 0.02
        coll.objects.link(e)
        e.parent = rig
        e.parent_type = 'BONE'
        e.parent_bone = bone
        e.matrix_world = rig.matrix_world @ (mat4(rot3, Vector(loc)) if rot3 is not None else Matrix.Translation(Vector(loc)))
        for k, v in props.items():
            e[k] = v

    def in_pose(bone, pose_m, want):
        """The rest-pose matrix that puts a socket on `bone` at `want` (4x4, view frame) in the pose pose_m."""
        return M[bone] @ (pose_m[bone].inverted() @ want)
    # the stack: its frame IS a book lying where it belongs, so the game attaches with zero rotation. Book local axes
    # (SM_Vol_*: origin at the base centre, thickness X, spine -Y, height Z) -> the view: thickness up, spine toward
    # the eye, height across to the keeper's left. Origin: the bottom face's centre (STACK_C) in the hold pose, on
    # hand_L (which stays under the stack while the right hand shelves). Book k: offset (t_below + t/2, -h/2, 0) in
    # glTF/engine terms (+X up, +Y left, +Z toward the eye), rotation 0.
    book_rot = Matrix((U, F, U.cross(F))).transposed()
    for size, name in STACK_SOCKET.items():
        Hm = solve_pose(hold(size, 1))
        st = in_pose('hand_L', Hm, mat4(book_rot, V(*STACK_C[size])))
        sock(name, 'hand_L', st.translation, st.to_3x3(),
             holds=f'the held stack (hold_{size}1..4): zero rotation; book k at (t_below + t/2, -h/2, 0) in the socket frame '
                   '(+X up, +Y to the left, +Z toward the eye); the spines face the eye')
    # the scroll: its frame IS the roll lying across the hands (SM_Vol_Scroll_*: length along local Y, to the keeper's left;
    # local Z up; origin at the base centre, the roll's lowest line under its middle), on hand_L; attach with zero offset
    # and rotation
    Sm = solve_pose(scroll_hold())
    roll = Matrix((F, -R, U)).transposed()
    sc = in_pose('hand_L', Sm, mat4(roll, V(*SCROLL_C) - U * SCROLL[0]))
    sock('SOCKET_Scroll', 'hand_L', sc.translation, sc.to_3x3(),
         holds='a scroll (hold_scroll): zero offset and rotation; it lies across the hands, its tag end (-Y) to the keeper\'s right')
    # a letter (SM_Doc_*: flat in XY, origin at the sheet's centre, written on its -Z side, top toward -Y) upright in the right hand, facing the eye
    Lm = solve_pose(letter_hold())
    hR = Lm['hand_R']; hY, hZ = hR.to_3x3().col[1], hR.to_3x3().col[2]
    # orientation fixed in the engine (e2e_hands_contract.js, the letter seen from in front of the hands): the written
    # face toward the eye and upright there takes this frame; three earlier guesses read mirrored or upside down
    lt = in_pose('hand_R', Lm, mat4(frame(-hY, -hZ), hR.translation + hY * 0.12 - hZ * 0.028))
    sock('SOCKET_Letter', 'hand_R', lt.translation, lt.to_3x3(),
         holds='a letter or document (hold_letter): zero offset, zero rotation; its face toward the eye')
    # the open book: between the hands in read_hold, tipped 35 degrees toward the eye
    Rm = solve_pose(READ)
    mid = (Rm['hand_R'].translation + Rm['hand_L'].translation) / 2 + U * 0.03 + F * 0.03
    bk = in_pose('hand_R', Rm, mat4(Matrix.Rotation(math.radians(35), 3, R), mid))
    sock('SOCKET_Book', 'hand_R', bk.translation, bk.to_3x3(), holds='the open book (read_*): its spine on the socket, pages up')
    # the book being shelved: its frame IS the book standing as it will on the shelf (height up the view, spine toward the
    # eye: SM_Vol_* local Z up, -Y toward the eye), held by its lower back corner in the right fingers at reach_shelve's
    # grip (frame 12); attach with zero offset and rotation
    up, _let = reach_poses()
    Gm = solve_pose(P(up, hold('s', 1)['L']))
    g = Gm['middle_02_R'].translation
    stand = Matrix((R, F, U)).transposed()            # columns: book X (thickness) to the keeper's right, Y away, Z up
    gr = in_pose('middle_02_R', Gm, mat4(stand, g - U * 0.06 + F * 0.03))
    sock('SOCKET_Grip_R', 'middle_02_R', gr.translation, gr.to_3x3(),
         holds='the book being shelved (reach_shelve, to its release at 18): zero offset and rotation; it stands upright, spine toward the eye')
    ti = M['index_03_R']
    sock('SOCKET_Flame', 'index_03_R', ti.translation + ti.to_3x3().col[1] * 0.022, holds='a small flame (light_lamp, cast_flame)')
    for side in ('R', 'L'):
        h = M[f'hand_{side}']
        sock(f'SOCKET_Cast_{side}', f'hand_{side}', h.translation + h.to_3x3().col[1] * 0.05 - h.to_3x3().col[2] * 0.025,
             holds='spell particles (the palm)')
    sock('SOCKET_View', 'root', (0, 0, 0), note="the camera's origin: parent the root here")


def rig_json(clips):
    return {
        '_doc': "The keeper's first-person hands (art/blender/scripts/build_hands.py, SK_KeeperHands.glb). Blender: the "
                "camera at the origin looking -Y, up +Z, the keeper's right -X; in the engine the camera's own frame "
                "(forward -Z, up +Y, right +X). See docs/hands-spec.md.",
        'mesh': 'SK_KeeperHands', 'fps': FPS, 'bones': BONES,
        'sockets': {**{v: 'hand_L' for v in STACK_SOCKET.values()}, 'SOCKET_Scroll': 'hand_L', 'SOCKET_Letter': 'hand_R', 'SOCKET_Book': 'hand_R', 'SOCKET_Grip_R': 'middle_02_R', 'SOCKET_Flame': 'index_03_R',
                    'SOCKET_Cast_R': 'hand_R', 'SOCKET_Cast_L': 'hand_L', 'SOCKET_View': 'root'},
        'book_sizes_m': {k: dict(zip(('width', 'depth', 'thickness'), v)) for k, v in BOOK.items()},
        'clips': {n: {'frames': CLIPS[n]['keys'][-1][0], 'seconds': round(CLIPS[n]['keys'][-1][0] / FPS, 2), 'loop': CLIPS[n]['loop'],
                      'events': CLIPS[n]['events'], 'use': CLIPS[n]['use']} for n in clips},
    }


def main(export=True):
    mm.reset_scene()
    coll = mm.collection('SK_KeeperHands')
    REST_M = solve_pose(REST)
    rig = build_rig(coll, REST_M)
    B = Builder()
    for side in ('R', 'L'):
        build_arm(B, REST_M, side)
    me = bpy.data.meshes.new('SK_KeeperHands_Mesh')
    bmesh.ops.recalc_face_normals(B.bm, faces=B.bm.faces[:])
    B.bm.to_mesh(me)
    vw = [B.w[v] for v in B.bm.verts]
    B.bm.free()
    ob = bpy.data.objects.new('SK_KeeperHands_Mesh', me)
    coll.objects.link(ob)
    for p in me.polygons:
        p.use_smooth = True
    mat = hands_material(atlas_image())
    me.materials.append(mat)
    groups = {b: ob.vertex_groups.new(name=b) for b in BONES}
    for i, w in enumerate(vw):
        s = sum(w.values())
        for b, x in w.items():
            groups[b].add([i], x / s, 'REPLACE')
    ob.parent = rig
    mod = ob.modifiers.new('rig', 'ARMATURE'); mod.object = rig
    sockets(rig, coll, REST_M)
    make_clips()
    clips = build_actions(rig)
    os.makedirs(os.path.join(mm.ART, 'rigs'), exist_ok=True)
    with open(os.path.join(mm.ART, 'rigs', 'keeper_hands.json'), 'w', encoding='utf-8', newline='\n') as f:
        json.dump(rig_json(clips), f, indent=1)
    out = {'tris': sum(len(p.vertices) - 2 for p in me.polygons), 'clips': len(clips)}
    if export:
        # Nothing is exported any more (design ruling, 2026-11-30). SK_KeeperHands.glb is the Tripo keeper's arms
        # (art/trials/tripo_keeper/scripts/tk_ship.py), and joiners are literal clones of the keeper, so they use it
        # too (the paper SK_SimulacrumHands_1..4 are retired). This file stays the rig and clip source (kit_hands.blend).
        pass
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_hands.blend'))
    return out


def export_skinned(rig, mesh, name='SK_KeeperHands'):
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
    path = os.path.join(os.path.dirname(mm.ART), 'project', 'assets', 'models', name + '.glb')
    bpy.ops.export_scene.gltf(filepath=path, export_format='GLB', use_selection=True, export_skins=True,
                              export_animations=True, export_animation_mode='NLA_TRACKS', export_extras=True,
                              export_yup=True, export_apply=False)
    return path
