# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Joint limits through every clip (design ruling, 2026-12-04: "arm randomly twisting in ways that would break an arm, fingers in
odd positions, the thumb ejected from the hand"). Per clip and side, the worst of:
- the wrist: flexion (toward the palm) / extension, radial (toward the thumb) / ulnar deviation, and its own twist
  (a wrist barely twists: the forearm does it);
- the forearm's pronation from neutral (the handshake: palm facing in, thumb up), about the elbow's hinge plane;
- the elbow's bend;
- each finger joint's bend (from its parent bone), each finger's sideways splay, and the thumb's place: its tip's
  distance in front of the palm (negative = behind the back of the hand) and out from the index side.
blender -b <rig or arms blend> --python jointcheck.py [-- clip1,clip2]
"""
import bpy, math, sys
from mathutils import Vector
rig = bpy.data.objects['SK_KeeperHands']; sc = bpy.context.scene
names = sys.argv[sys.argv.index('--') + 1].split(',') if '--' in sys.argv and len(sys.argv) > sys.argv.index('--') + 1 else None
rig.animation_data_create()
for t in rig.animation_data.nla_tracks: t.mute = True
LIM = dict(flex=75, ext=65, rad=22, uln=35, twist=40, pron=85, sup=85, elbow=150, mcp=95, pip=115, dip=90, hyper=-25, splay=25)
S = {'R': 1, 'L': -1}


def deg(x): return math.degrees(x)


def sang(a, b, axis):
    """the signed angle from a to b about axis (both made perpendicular to it)."""
    a = (a - axis * a.dot(axis)).normalized(); b = (b - axis * b.dot(axis)).normalized()
    return math.atan2(a.cross(b).dot(axis), a.dot(b))


def measure(side):
    s = S[side]
    M = lambda b: rig.pose.bones[f'{b}_{side}'].matrix
    ua = M('upperarm').to_3x3().col[1].normalized(); fa3 = M('forearm').to_3x3(); fa = fa3.col[1].normalized()
    h3 = M('hand').to_3x3(); X, Y, Z = (h3.col[i].normalized() for i in range(3))
    out = {}
    out['elbow'] = deg(ua.angle(fa))
    # wrist bend in the forearm's frame, with the hand's own normal as the reference (so twist doesn't read as bend)
    Zp = (Z - fa * Z.dot(fa)).normalized()
    Xp = fa.cross(Zp)
    out['flex'] = deg(math.atan2(-Y.dot(Zp), Y.dot(fa)))                  # + toward the palm (palm = -Z)
    out['dev'] = deg(math.atan2(Y.dot(-s * Xp), Y.dot(fa)))               # + toward the thumb (thumbside = -s X)
    # the roll's steps along the arm: forearm -> forearm_twist -> hand (each step blends over skin: keep it small)
    chain = [fa3.col[2]] + [M(t).to_3x3().col[2] for t in ('forearm_twist1', 'forearm_twist2') if f'{t}_{side}' in rig.pose.bones] + [Z]
    out['twist'] = deg(max(abs(sang(a_, b_, fa)) for a_, b_ in zip(chain, chain[1:])))
    hinge = ua.cross(fa)
    if hinge.length > 0.05:
        Zn = s * hinge.normalized()
        out['pron'] = deg(-s * sang(Zn, Z, fa))                           # + pronation (back of the hand up)
    # fingers: each joint's bend from its parent, about the parent's X; splay of _01 from the hand's Y about Z
    for f in ('index', 'middle', 'ring', 'pinky'):
        for j in (1, 2, 3):
            par = M(f'{f}_0{j - 1}') if j > 1 else h3.to_4x4()
            py = par.to_3x3().col[1].normalized(); cy = M(f'{f}_0{j}').to_3x3().col[1].normalized()
            px = par.to_3x3().col[0].normalized() if j > 1 else X
            out[f'{f}{j}'] = deg(sang(py, cy, px)) * (1 if X.dot(Y.cross(-Z)) > 0 else -1)
        y1 = M(f'{f}_01').to_3x3().col[1]
        out[f'{f}_splay'] = deg(sang(Y, y1, Z))
    # the thumb tip relative to the palm: in front of the palm (+, along -Z), out from the index edge (thumbside)
    tip = M('thumb_03').translation + M('thumb_03').to_3x3().col[1] * 0.025
    W = M('hand').translation
    thumbside = -s * X
    ki = M('index_01').translation
    out['thumb_front'] = (tip - W).dot(-Z) * 1000                          # mm in front of the wrist's palm plane
    out['thumb_out'] = (tip - ki).dot(thumbside) * 1000                    # mm out past the index knuckle's side
    out['thumb_along'] = (tip - W).dot(Y) * 1000
    return out


def bad(o):
    msgs = []
    if o['flex'] > LIM['flex']: msgs.append('flex %.0f' % o['flex'])
    if -o['flex'] > LIM['ext']: msgs.append('ext %.0f' % -o['flex'])
    if o['dev'] > LIM['rad']: msgs.append('radial %.0f' % o['dev'])
    if -o['dev'] > LIM['uln']: msgs.append('ulnar %.0f' % -o['dev'])
    if abs(o['twist']) > LIM['twist']: msgs.append('wrist-twist %.0f' % o['twist'])
    if 'pron' in o and o['pron'] > LIM['pron']: msgs.append('pronation %.0f' % o['pron'])
    if 'pron' in o and -o['pron'] > LIM['sup']: msgs.append('supination %.0f' % -o['pron'])
    if o['elbow'] > LIM['elbow']: msgs.append('elbow %.0f' % o['elbow'])
    for f in ('index', 'middle', 'ring', 'pinky'):
        for j, lim in ((1, 'mcp'), (2, 'pip'), (3, 'dip')):
            a = o[f'{f}{j}']
            if a > LIM[lim] or a < LIM['hyper'] or (j > 1 and a < -5): msgs.append('%s%d %.0f' % (f, j, a))
        if abs(o[f'{f}_splay']) > LIM['splay']: msgs.append('%s-splay %.0f' % (f, o[f'{f}_splay']))
    if o['thumb_front'] < -12: msgs.append('thumb behind the hand %.0fmm' % o['thumb_front'])
    if o['thumb_out'] > 75: msgs.append('thumb out %.0fmm' % o['thumb_out'])
    return msgs


acts = sorted(bpy.data.actions, key=lambda a: a.name)
if names: acts = [a for a in acts if a.name in names]
total = 0
for act in acts:
    rig.animation_data.action = act
    if getattr(act, 'slots', None): rig.animation_data.action_slot = act.slots[0]
    f0, f1 = int(act.frame_range[0]), int(act.frame_range[1])
    worst = {}
    rng = {}
    for f in range(f0, f1 + 1):
        sc.frame_set(f); bpy.context.view_layer.update()
        for side in ('R', 'L'):
            o = measure(side)
            for k, v in o.items():
                lo, hi = rng.get((side, k), (1e9, -1e9)); rng[(side, k)] = (min(lo, v), max(hi, v))
            for m in bad(o):
                key = (side, m.split(' ')[0])
                val = float(m.split(' ')[-1].rstrip('m'))
                if key not in worst or abs(val) > abs(worst[key][1]): worst[key] = (f, val, m)
    total += len(worst)
    line = '; '.join('%s@%d %s' % (k[0], v[0], v[2]) for k, v in sorted(worst.items()))
    print('JOINTS %-15s %s' % (act.name, line or 'ok'))
    if names:
        for (side, k), (lo, hi) in sorted(rng.items()):
            print('   RANGE %s %-14s %7.1f .. %7.1f' % (side, k, lo, hi))
print('JOINTS total problems:', total)
