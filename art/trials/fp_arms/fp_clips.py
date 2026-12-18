# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""The first-person arms' clips, redone (design ruling, 2026-12-04: "their animations need to be better").

Same 27 clip names, lengths and event frames as build_hands' make_clips (docs/hands-spec.md), so game core's timing
holds; new clips are added after them. What changed is how a clip moves between its key poses:

- **Curves, not straight blends.** Every pose parameter (wrist position, hand direction and normal, each joint's curl,
  spread, thumb) runs on a cubic Hermite spline through the keys (Catmull-Rom tangents; a loop wraps; a one-shot eases
  to rest at its ends), keyed every frame (24 fps) so the engine's linear sampling reads smooth.
- **Overlap.** The fingers trail the wrist (curls and spread sampled 2 frames late), and each finger a little more than
  the one before it (index 2, middle 2.6, ring 3.2, pinky 3.8 frames; thumb 1.5), so a hand never closes as one block.
- **Breathing and sway** on every loop: a breath (wrists rise and fall), a slower sway (side to side and a little
  fore-aft) and a faint finger drift, each a whole number of cycles per loop so it joins seamlessly, the left hand a
  little out of phase with the right.
- **Settle.** One-shots that end in a hold overshoot the hold slightly and settle (2 mm, 4 frames).

blender: imported by fp_rig.py after build_hands is configured; it replaces bh.make_clips and bh.build_actions.
"""
import math
import build_hands as bh
from build_hands import P, pose, with_, hold, reach_poses, letter_hold, LOW, OUT, IDLE, READ

FINGERS5 = ('thumb', 'index', 'middle', 'ring', 'pinky')
LAG = (1.5, 2.0, 2.6, 3.2, 3.8)                    # frames each digit trails the wrist (thumb, index .. pinky)


# ---------------------------------------------------------------------------- pose <-> vector
def _curl_deg(c, j):
    """A curl entry as joint degrees (build_hands: a scalar is 0..1 of (15,35,45) for the thumb, (70,95,55) else)."""
    if isinstance(c, (tuple, list)):
        return tuple(float(x) for x in c)
    k = (15, 35, 45) if j == 0 else (70, 95, 55)
    return tuple(c * x for x in k)


def norm(p):
    """A pose with every curl as degree triples and only numeric fields (flags such as 'photo' dropped)."""
    c = p['curl'] if isinstance(p['curl'], (tuple, list)) else (p['curl'],) * 5
    return dict(w=tuple(p['w']), d=tuple(p['d']), n=tuple(p['n']), curl=tuple(_curl_deg(c[j], j) for j in range(5)),
                spread=float(p.get('spread', 0.15)), thumb=float(p.get('thumb', 0.3)), elbow=float(p.get('elbow', 0.0)))


def _quat(d, n):
    """The hand's orientation as a quaternion (y along d, z the back-of-hand normal n made perpendicular to d). Blending
    d and n as plain vectors let n pass through nothing when the palm turns over (a 180 deg roll), and the roll
    whipped round in a frame; quaternions turn the short way, smoothly."""
    from mathutils import Vector, Matrix
    y = Vector(d).normalized(); z = Vector(n); z = (z - y * z.dot(y)).normalized(); x = y.cross(z)
    return Matrix((x, y, z)).transposed().to_quaternion()


def flat(p):
    q = norm(p)
    v = list(q['w']) + list(_quat(q['d'], q['n']))
    for t in q['curl']: v += list(t)
    return v + [q['spread'], q['thumb'], q['elbow']]


def unflat(v):
    from mathutils import Quaternion
    M = Quaternion(v[3:7]).normalized().to_matrix()
    curl = tuple(tuple(v[7 + 3 * j: 10 + 3 * j]) for j in range(5))
    return dict(w=tuple(v[0:3]), d=tuple(M.col[1]), n=tuple(M.col[2]), curl=curl, spread=v[22], thumb=v[23], elbow=v[24])


CURL_IDX = [list(range(7 + 3 * j, 10 + 3 * j)) for j in range(5)]
SPREAD_IDX, THUMB_IDX = 22, 23
READ_VARIANTS = {}                 # suffix: (the read pose for that book width, its forms); set by fp_rig.py
DIGIT_LO, DIGIT_HI = 7, 24                              # the digits' values: curls, spread, thumb


def align_quats(ks):
    """Each key's quaternion on the same side as the key before it, so the spline takes the short way."""
    out = [ks[0]]
    for f, v in ks[1:]:
        pv = out[-1][1]
        if sum(a * b for a, b in zip(v[3:7], pv[3:7])) < 0:
            v = v[:3] + [-x for x in v[3:7]] + v[7:]
        out.append((f, v))
    return out


# ---------------------------------------------------------------------------- splines
def hermite(keys, f, loop, length):
    """keys: [(frame, vector)]; the value at frame f on a Catmull-Rom spline (loop: wraps over `length`)."""
    fr = [k[0] for k in keys]; vs = [k[1] for k in keys]; n = len(keys)
    T = length - 1                                              # a loop's period: its last key repeats its first
    if loop:
        f = 1 + (f - 1) % T
    else:
        f = min(max(f, fr[0]), fr[-1])
    i = 0
    for j in range(n - 1):
        if fr[j] <= f: i = j
    f0, f1 = fr[i], fr[i + 1]
    t = (f - f0) / (f1 - f0) if f1 > f0 else 0.0

    def tangent(j):
        if loop:
            u = n - 1                                           # the unique keys: 0 .. n-2
            jj = j % u
            a, b = (jj - 1) % u, (jj + 1) % u
            fj = fr[jj]
            fa = fr[a] - (T if fr[a] >= fj else 0)
            fb = fr[b] + (T if fr[b] <= fj else 0)
            if u == 1:                                          # a single pose: no motion from the spline
                return [0.0] * len(vs[j])
            return [(y - x) / (fb - fa) for x, y in zip(vs[a], vs[b])]
        if j == 0 or j == n - 1:
            return [0.0] * len(vs[j])                           # one-shots ease in and out at their ends
        # a held key (same pose either side) gets a flat tangent, so holds read as holds. (round 5) For the digits
        # (curls, spread, thumb) this is per value: a key where a value turns or holds (the same grip keyed twice, as
        # bag_in 4 and 7) gets a flat tangent there, so the spline doesn't swing the fingers through the book between
        # two keys that agree (bag_in 5: pinky 12 mm in, index 15 mm off)
        out = [(y - x) / (fr[j + 1] - fr[j - 1]) for x, y in zip(vs[j - 1], vs[j + 1])]
        for k in range(DIGIT_LO, DIGIT_HI):
            if (vs[j][k] - vs[j - 1][k]) * (vs[j + 1][k] - vs[j][k]) <= 1e-9:
                out[k] = 0.0
        return out

    m0, m1 = tangent(i), tangent(i + 1)
    h = f1 - f0
    t2, t3 = t * t, t * t * t
    a, b, c, d = 2 * t3 - 3 * t2 + 1, t3 - 2 * t2 + t, -2 * t3 + 3 * t2, t3 - t2
    return [a * p0 + b * h * s0 + c * p1 + d * h * s1 for p0, s0, p1, s1 in zip(vs[i], m0, vs[i + 1], m1)]


GRIP_IN, GRIP_OUT = 4.0, 5.0                         # frames over which the digits' lag goes to nought and comes back


def lagged(f, lag, spans):
    """(round 5) The frame a digit samples at: f minus its lag, except while the hand holds a book (spans: (first,
    last) keyed frames of a grip). There the digits keep time with the wrist, so they are on the book when the wrist
    is: the lag runs down to nought over GRIP_IN frames before the grip (the fingers catch up as they close) and back
    up over GRIP_OUT after it. Measured before: bag_in and throw 5-7 had the hold's curls trailing into the carry, a
    finger 7-15 mm in or out of the book; the floor grab's fingers were 25-40 mm off it at the grab."""
    for c0, c1 in spans:
        if c0 - GRIP_IN <= f <= c0:
            return f - lag * (c0 - f) / GRIP_IN
        if c0 <= f <= c1:
            return f
        if c1 <= f <= c1 + GRIP_OUT:
            return f - lag * (f - c1) / GRIP_OUT
    return f - lag


def sample(keys, f, loop, length, spans=()):
    """The full pose vector at frame f: the wrist from the spline at f, each digit's curl (and the spread, thumb) at
    f minus its lag (overlap)."""
    v = hermite(keys, f, loop, length)
    for j in range(5):
        lv = hermite(keys, lagged(f, LAG[j], spans), loop, length)
        for k in CURL_IDX[j]: v[k] = lv[k]
    lv = hermite(keys, lagged(f, 2.0, spans), loop, length)
    v[SPREAD_IDX] = lv[SPREAD_IDX]; v[THUMB_IDX] = hermite(keys, lagged(f, LAG[0], spans), loop, length)[THUMB_IDX]
    return limits(v)


# (round 2, design ruling: "fingers in odd positions") a spline overshoots its keys: the joints are held in their real ranges
JOINT_RANGE = [((-5, 40), (0, 60), (0, 80))] + [((-12, 90), (0, 105), (0, 80))] * 4


def limits(v):
    for j in range(5):
        for k, (lo, hi) in zip(CURL_IDX[j], JOINT_RANGE[j]):
            v[k] = min(max(v[k], lo), hi)
    v[SPREAD_IDX] = min(max(v[SPREAD_IDX], 0.0), 0.7)
    v[THUMB_IDX] = min(max(v[THUMB_IDX], -0.1), 1.0)
    return v


def life(v, f, length, side, amp=1.0):
    """Breathing, sway and finger drift for loops: whole cycles per loop so it joins (amp scales it)."""
    ph = 0.0 if side == 'R' else 0.9
    T = length - 1
    cyc = lambda n_: 2 * math.pi * n_ * (f - 1) / T
    br = max(1, round(T / 84))                                  # a breath every ~3.5 s
    sw = max(1, round(T / 140))                                 # a sway every ~6 s (at least one per loop)
    s = 1 if side == 'R' else -1
    v = list(v)
    v[1] += amp * (0.0035 * math.sin(cyc(br) + ph) + 0.0012 * math.sin(cyc(2 * br) + 0.4 + ph))      # up
    v[0] += amp * s * 0.0025 * math.sin(cyc(sw) + 1.3 + ph)                                          # right
    v[2] += amp * 0.0018 * math.sin(cyc(sw) + 2.1 + ph)                                              # forward
    for j in range(1, 5):                                       # fingers breathe a little open and closed
        for k in CURL_IDX[j]:
            v[k] += amp * 2.2 * math.sin(cyc(br) + 0.6 * j + ph)
    return limits(v)


# ---------------------------------------------------------------------------- clips
CLIPS = bh.CLIPS
OLD_WRIST = (0.160, -0.133, 0.348)                     # hold_s1's right wrist when the reactions below were written


def from_hold(w):
    """A right wrist written out for the old hold, the same way off the hold as it is now."""
    return tuple(a + b - o for a, b, o in zip(w, hold('s', 1)['R']['w'], OLD_WRIST))


def clip(name, keys, loop=False, events=None, use='', amp=1.0, settle=False, extra=None, grip=()):
    CLIPS[name] = dict(keys=keys, loop=loop, events=events or {}, use=use, amp=amp, settle=settle, extra=extra, grip=grip)


def shift(p, dr=0.0, du=0.0, df=0.0, **kw):
    w = p['w']
    return with_(p, w=(w[0] + dr, w[1] + du, w[2] + df), **kw)


def both(pp, **kw):
    return P(shift(pp['R'], **kw), shift(pp['L'], **kw))


def make_clips():
    CLIPS.clear()
    # ---- loops: idle, holds, letter, reading
    clip('idle_empty', [(1, IDLE), (96, IDLE)], loop=True, use='nothing held: the right hand rests at the lower edge')
    for size in ('s', 'l') + bh.FORM_SIZES:
        for n in (1, 2, 3, 4):
            h = hold(size, n)
            clip(f'hold_{size}{n}', [(1, h), (72, h)], loop=True, amp=0.8 + 0.1 * n,
                 use=f'a stack of {n} {bh.SIZE_NAME[size]}(s) on {bh.STACK_SOCKET[size]}' + ('' if size in 'sl' else ' (NEW, FP-14)'))
    # (FP-14) the scroll across both hands, the fingers round the roll (fp_rig's fit)
    hs = bh.scroll_hold()
    clip('hold_scroll', [(1, hs), (72, hs)], loop=True, amp=0.8, use='NEW (FP-14): a scroll lying across both hands on SOCKET_Scroll')
    # one hand, for things that aren't books (the game bobs the hands while walking: no walk or sprint clips of these)
    for kind, use in (('thin', 'a thin thing pinched by its end (a key, a quill) on SOCKET_Thin'), ('small', 'a small thing on the cupped palm (a cup, an inkwell) on SOCKET_Small'),
                      ('fist', 'a bar, neck or handle in the fist (a candlestick, a bottle) on SOCKET_Fist')):
        ho = bh.one_hold(kind)
        clip(f'hold_{kind}', [(1, ho), (72, ho)], loop=True, amp=0.8, use='NEW: ' + use)
    hl = letter_hold()
    clip('hold_letter', [(1, hl), (72, hl)], loop=True, amp=0.8, use='a letter or document (SM_Doc_*) on SOCKET_Letter, held up facing the eye')
    rb, lb = READ['R'], READ['L']
    clip('read_hold', [(1, P(rb, lb)), (72, P(rb, lb))], loop=True, amp=0.6, use='an open book between the hands on SOCKET_Book')

    # ---- shelving: the right hand lifts the top book off the stack, carries it up in an arc, slides it in, lets go,
    # and comes back down to the stack
    h1 = hold('s', 1)
    up, let = bh.reach_poses()                         # (round 2: re-posed in fp_rig, thumb up, palm in)
    lift = shift(h1['R'], du=0.05, df=0.02, curl=(0.3, 0.45, 0.5, 0.55, 0.6))
    mid = shift(up, du=-0.06, df=-0.05, d=(-0.1, 0.4, 1))
    push = shift(up, df=0.015)
    back = shift(let, du=-0.04, df=-0.03)
    clip('reach_shelve', [(1, h1), (5, P(lift, h1['L'])), (9, P(mid, h1['L'])), (13, P(up, h1['L'])), (16, P(push, h1['L'])),
                          (18, P(let, h1['L'])), (22, P(let, h1['L'])), (28, P(back, h1['L'])), (36, h1)],
         events={'release': 18}, settle=True, grip=((9, 16),), use='the top book goes onto a shelf: SOCKET_Grip_R carries it from about frame 8 to 18')

    # ---- the floor (and heap) pickup: both hands reach down, the fingers spread then close on the book, lift
    # (round 2) the hands come down either side of the book, palms facing each other, the fingers along the forearms
    # (were palm-down, bent 90 deg back at the wrist; the camera is pitched at the floor, so 'forward' is down)
    down = pose((0.10, -0.17, 0.44), d=(-0.1, 0.05, 1), n=(0.95, -0.05, 0.15), curl=0.1, spread=0.3, thumb=0.1)
    grab = with_(down, curl=(0.45, 0.55, 0.6, 0.65, 0.65), spread=0.12, w=(0.08, -0.18, 0.45))
    # (round 4) the digits fitted to the book they close on (it rides SOCKET_Stack from the grab)
    # (round 5) the right hand placed on the book's right end as hold_s1 places it (hold_pair), not the left's mirror
    grab = bh.regrip(grab)
    gf = bh.pair_fit('pickup_floor', bh.hold_pair(grab), grab)
    grab, grabL = gf['R'], gf['L']
    h1s = hold('s', 1)
    lift_L = bh.regrip(with_(shift(down, dr=-0.02, du=0.07, df=-0.05), d=(-0.1, 0.1, 1), n=(0.95, 0.0, 0.15), curl=grabL['curl'], spread=grabL['spread'], thumb=grabL['thumb']))
    lift_ = with_(bh.hold_pair(lift_L), curl=grab['curl'], spread=grab['spread'], thumb=grab['thumb'])
    downR = with_(grab, curl=0.1, spread=0.3, thumb=0.1)                     # the right hand comes down open, above its grab
    downR = shift(downR, du=0.03)
    pre = with_(shift(down, du=-0.01), curl=0.28, spread=0.2)                 # the fingers start to close before contact
    preR = with_(shift(grab, du=0.01), curl=0.28, spread=0.2, thumb=0.1)
    clip('pickup_floor', [(1, P(downR, down)), (3, P(preR, pre)), (7, P(grab, grabL)),
                          (12, P(grab, grabL)), (20, P(lift_, lift_L)), (32, h1s)],
         events={'grab': 8}, settle=True, grip=((7, 32),), use='a book taken from the floor (the camera pitched down): both hands reach down, '
                                              'close on it at frame 8 and lift it into hold_s1 on SOCKET_Stack')
    hdown = shift(down, du=0.05, df=-0.04, d=(-0.1, 0.15, 1))
    hgrab = with_(hdown, curl=(0.45, 0.55, 0.6, 0.65, 0.65), spread=0.12)
    hgrab = bh.regrip(hgrab)
    hf = bh.pair_fit('pickup_heap', bh.hold_pair(hgrab), hgrab)
    hpre = with_(shift(hdown, du=-0.008), curl=0.28, spread=0.2)
    hdownR = shift(with_(hf['R'], curl=0.1, spread=0.3, thumb=0.1), du=0.03)
    hpreR = with_(shift(hf['R'], du=0.01), curl=0.28, spread=0.2, thumb=0.1)
    hliftL = shift(hf['L'], du=0.05, df=-0.04)
    hliftR = with_(bh.hold_pair(hliftL), curl=hf['R']['curl'], spread=hf['R']['spread'], thumb=hf['R']['thumb'])
    clip('pickup_heap', [(1, P(hdownR, hdown)), (3, P(hpreR, hpre)), (7, P(hf['R'], hf['L'])),
                         (12, P(hf['R'], hf['L'])), (20, P(hliftR, hliftL)), (32, h1s)],
         events={'grab': 8}, settle=True, grip=((7, 32),), use='NEW: a book taken from a heap or low table (knee height): as pickup_floor, less far down')

    # ---- a book taken from a shelf: the right hand reaches up, hooks the spine, draws it out; the left meets it
    hook = up                                          # (round 3: the fitted pinch, as reach_shelve's)
    draw = shift(hook, df=-0.07, du=-0.03)
    # (round 4) every carry rides SOCKET_Grip_R: the pinch's own fitted digits (fp_rig grip_hand)
    carry = bh.grip_hand(shift(h1s['R'], du=0.06, df=0.02))
    # (round 5) the grip held until the book is set on the stack (the event), then the hand opens into the hold
    onto = bh.grip_hand(shift(h1s['R'], du=0.02))
    clip('pickup_shelf', [(1, IDLE), (8, P(shift(up, df=-0.03), LOW)), (12, P(up, LOW)), (14, P(hook, LOW)), (18, P(draw, LOW)),
                          (26, P(carry, shift(h1s['L'], du=-0.02))), (30, P(onto, h1s['L'])), (36, h1s)],
         events={'grab': 14, 'stack': 30}, settle=True, grip=((14, 30),),
         use='NEW: a book taken from a shelf: it rides SOCKET_Grip_R from the grab at 14, then SOCKET_Stack from 30 (hold_s1)')

    # ---- the satchel at the right hip, below the view: bag_out brings a book up from it, bag_in puts the top one away
    # (round 2: was the left hip, the right hand reaching across the body with the elbow inside it and the wrist bent
    # 60 deg: the hand now hangs at the side, palm in, as a hand goes into a satchel at the hip)
    hip = pose((0.21, -0.66, 0.06), d=(0.05, -1, 0.15), n=(1, 0.05, 0.1), curl=0.5, thumb=0.4)
    clip('bag_out', [(1, IDLE), (8, P(with_(hip, curl=0.25), OUT)), (11, P(bh.grip_hand(hip), OUT)), (16, P(bh.grip_hand(hip), OUT)), (22, P(carry, shift(h1s['L'], du=-0.03))), (26, P(onto, h1s['L'])), (30, h1s)],
         events={'grab': 12, 'stack': 26}, settle=True, grip=((11, 26),),
         use='NEW: a book from the satchel (below the view, right hip) onto the stack: SOCKET_Grip_R from 12, SOCKET_Stack from 26')
    clip('bag_in', [(1, h1s), (4, P(bh.grip_hand(shift(h1s['R'], du=0.02)), h1s['L'])), (7, P(carry, h1s['L'])), (14, P(bh.grip_hand(hip), h1s['L'])), (16, P(bh.grip_hand(hip), h1s['L'])), (18, P(hip, h1s['L'])), (30, h1s)],
         events={'release': 16}, settle=True, grip=((4, 16),),
         use='NEW: the top book into the satchel: SOCKET_Grip_R from frame 4, released out of view at 16; ends on hold_s1')

    # ---- throw: the top book drawn back past the ear and flung forward, released at 12, the arm following through
    wind = bh.grip_hand(pose((0.20, 0.02, 0.22), d=(0.3, 0.6, -0.4), n=(0.6, 0.2, -0.8)))
    fling = bh.grip_hand(pose((0.06, -0.02, 0.60), d=(-0.1, 0.1, 1), n=(0.2, -0.2, -1)))
    open_ = with_(fling, curl=0.05, spread=0.45, thumb=0.0, w=(0.03, -0.06, 0.58))
    clip('throw', [(1, h1s), (4, P(onto, h1s['L'])), (6, P(carry, h1s['L'])), (9, P(wind, h1s['L'])), (12, P(fling, h1s['L'])), (15, P(open_, h1s['L'])),
                   (24, P(shift(LOW, du=0.03), h1s['L'])), (34, h1s)],
         events={'release': 12}, grip=((4, 12),), use='NEW: the top book thrown forward: SOCKET_Grip_R from 4, released at 12; ends on hold_s1')

    # ---- walking and sprinting: the bob, a step every 12 frames (walk) or 8 (sprint)
    def gait(base, step, up_, side_, pump, n_):
        keys = []
        L_ = step * 2 * n_
        for i in range(0, L_ + 1, step // 2):
            ph = i / step * math.pi                              # a dip on each footfall
            bob = -up_ * abs(math.sin(ph))
            sw = side_ * math.sin(ph / 2)                         # one side-to-side cycle per two steps
            fw = pump * math.sin(ph / 2)                          # the arms pump opposite each other
            keys.append((1 + i, P(shift(base['R'], du=bob, dr=sw, df=fw), shift(base['L'], du=bob, dr=sw, df=-fw))))
        return keys
    clip('walk_empty', gait(IDLE, 12, 0.010, 0.006, 0.015, 2), loop=True, amp=0.5, use='NEW: walking, nothing held (loop: 4 steps)')
    clip('sprint_empty', gait(IDLE, 8, 0.022, 0.010, 0.05, 2), loop=True, amp=0.3, use='NEW: sprinting, nothing held (loop: 4 strides)')
    for size in ('s', 'l') + bh.FORM_SIZES:
        h = hold(size, 2)
        clip(f'walk_{size}', gait(h, 12, 0.008, 0.004, 0.0, 2), loop=True, amp=0.5,
             use=f'walking while holding a stack of {bh.SIZE_NAME[size]}s (any count): play instead of hold_{size}N')
        clip(f'sprint_{size}', gait(h, 8, 0.016, 0.006, 0.0, 2), loop=True, amp=0.3,
             use=f'sprinting while holding a stack of {bh.SIZE_NAME[size]}s (any count)')
    hs = bh.scroll_hold()
    clip('walk_scroll', gait(hs, 12, 0.008, 0.004, 0.0, 2), loop=True, amp=0.5, use='NEW (FP-14): walking with a scroll: play instead of hold_scroll')
    clip('sprint_scroll', gait(hs, 8, 0.016, 0.006, 0.0, 2), loop=True, amp=0.3, use='NEW (FP-14): sprinting with a scroll')

    # ---- read_turn, light_lamp and the casts: build_hands' keys, run through the new splines and overlap
    # (round 2) the page is turned palm down, the hand rolling over from the palm-up hold as it lifts (was the back of
    # the hand toward the eye, the forearm turned past its range)
    liftp = pose((0.04, -0.07, 0.34), d=(-0.6, 0.4, 0.8), n=(0.2, 1, -0.3), curl=(0.5, 0.2, 0.6, 0.7, 0.75), thumb=0.8)
    over = pose((-0.10, -0.08, 0.34), d=(-0.7, 0.3, 0.7), n=(-0.2, 1, -0.2), curl=(0.5, 0.2, 0.6, 0.7, 0.75), thumb=0.8)
    arc = shift(lerp(liftp, over, 0.5), du=0.035)
    clip('read_turn', [(1, P(rb, lb)), (8, P(liftp, lb)), (12, P(arc, lb)), (16, P(over, lb)), (24, P(over, lb)), (30, P(rb, lb))],
         events={'page': 15}, use='the right hand lifts the page corner and lays it over at frame 15')
    # (art-themed, 2026-12-07) the reading view's other book widths (game core's names): each read_hold_<w> holds that
    # width's cut-out by its side edges, and read_turn_<w> starts and ends on it (the same page event)
    for suf, (RV, forms) in READ_VARIANTS.items():
        rv, lv = RV['R'], RV['L']
        clip(f'read_hold{suf}', [(1, P(rv, lv)), (72, P(rv, lv))], loop=True, amp=0.6,
             use=f'NEW: reading a {forms} (the held reading view): the hands on the cut-out\'s side edges')
        clip(f'read_turn{suf}', [(1, P(rv, lv)), (8, P(liftp, lv)), (12, P(arc, lv)), (16, P(over, lv)), (24, P(over, lv)), (30, P(rv, lv))],
             events={'page': 15}, use=f'NEW: a page turn while reading a {forms}: from and back to read_hold{suf}, the page laid over at frame 15')
    g = {
        'still': (pose((0.10, -0.08, 0.40), d=(0, 1, 0.25), n=(0, 0.25, -1), curl=0.05, spread=0.1, thumb=0.0), 'a flat palm held out: stop'),
        'flame': (pose((0.12, -0.10, 0.38), d=(-0.1, 1, 0.4), n=(0, 0.3, -1), curl=(0.2, 0.0, 0.1, 0.3, 0.4), spread=0.6, thumb=0.3), 'fingers flick up and open'),
        'lift': (pose((0.12, -0.02, 0.38), d=(-0.2, 0.2, 1), n=(0, -1, 0.1), curl=0.25, spread=0.3, thumb=0.2), 'palm up, rising'),
        'weight': (pose((0.12, -0.30, 0.38), d=(-0.2, -0.1, 1), n=(0, 1, 0), curl=0.2, spread=0.2, thumb=0.2), 'palm down, pressing'),
        'join': (pose((0.03, -0.14, 0.38), d=(-1, 0.3, 0.6), n=(0, 1, 0.2), curl=(0.4, 0.6, 0.6, 0.6, 0.6), thumb=0.6), 'the hands come together, fingers interlacing'),
        'book': (pose((0.05, -0.14, 0.38), d=(-0.3, 0.3, 1), n=(0.9, -0.2, 0.3), curl=0.1, thumb=0.0), 'the palms open like a book'),
        'ink': (pose((0.08, -0.12, 0.40), d=(-0.2, 0.2, 1), n=(0.1, 1, 0.1), curl=(0.6, 0.0, 0.85, 0.9, 0.9), thumb=0.7), 'the index writes a glyph in the air'),
    }
    for el, (pr, use) in g.items():
        pl = {'join': with_(pr, w=(0.03, -0.14, 0.38)), 'book': with_(pr, w=(0.05, -0.14, 0.38))}.get(el, LOW)
        antic = P(shift(LOW, du=-0.015, df=-0.01), lerp(IDLE['L'], pl, 0.3))    # a small dip before every gesture
        rise = P(shift(lerp(LOW, pr, 0.6), du=0.02), lerp(IDLE['L'], pl, 0.7))
        keys = [(1, IDLE), (4, antic), (7, rise), (10, P(pr, pl)), (16, P(shift(pr, df=0.008), pl)), (26, IDLE)]
        if el == 'lift':
            keys = [(1, IDLE), (4, antic), (9, P(with_(pr, w=(0.12, -0.16, 0.38)), pl)), (16, P(pr, pl)), (26, IDLE)]
        if el == 'weight':
            # (round 4) it read weakly: the hand pressed from 12 cm below the eye to 30 cm, out at the view's lower edge.
            # Now the palm rises into the middle of the view, spread, and presses down hard at the release; it stays in
            # view to the end.
            hi = with_(pr, w=(0.11, -0.03, 0.40), d=(-0.2, 0.25, 1), spread=0.45, curl=0.02, thumb=0.0)
            press = with_(pr, w=(0.12, -0.15, 0.42), d=(-0.2, 0.1, 1), spread=0.4, curl=0.05, thumb=0.0)
            keys = [(1, IDLE), (4, P(with_(antic['R'], curl=0.1, spread=0.3), antic['L'])), (8, P(hi, pl)), (10, P(shift(hi, du=0.01), pl)), (13, P(press, pl)),
                    (18, P(shift(press, du=0.012), pl)), (26, IDLE)]
        if el == 'ink':
            a = with_(pr, w=(0.05, -0.08, 0.40)); b = with_(pr, w=(0.12, -0.13, 0.40)); c = with_(pr, w=(0.07, -0.16, 0.40))
            keys = [(1, IDLE), (4, antic), (8, P(a, LOW)), (12, P(b, LOW)), (16, P(c, LOW)), (26, IDLE)]
        if el == 'flame':
            closed = with_(pr, curl=(0.6, 0.7, 0.75, 0.8, 0.8), spread=0.05)
            keys = [(1, IDLE), (4, antic), (8, P(closed, LOW)), (12, P(pr, LOW)), (18, P(pr, LOW)), (26, IDLE)]
        clip(f'cast_{el}', keys, events={'release': 12}, use=f'{use} (a spell plays its two elements back to back)')
    point = pose((0.08, -0.02, 0.50), d=(-0.1, 0.3, 1), n=(-0.2, 1, 0.1), curl=(0.6, 0.0, 0.8, 0.85, 0.85), thumb=0.7)
    clip('light_lamp', [(1, IDLE), (10, P(shift(point, du=-0.03, df=-0.04), LOW)), (14, P(point, LOW)), (20, P(shift(point, df=0.006), LOW)),
                        (30, P(point, LOW)), (40, IDLE)],
         events={'ignite': 20}, use='the index reaches to the wick: the flame on SOCKET_Flame from frame 14, the lamp lit at 20')

    # ---- curse reactions, from the holding pose
    jerk = pose((0.25, -0.18, 0.24), d=(0.3, 0.6, 0.6), n=(0.5, -0.5, -0.3), curl=0.05, spread=0.7, thumb=0.0)
    shake = with_(jerk, w=(0.28, -0.15, 0.26), d=(0.6, 0.4, 0.6))
    shake2 = with_(jerk, w=(0.26, -0.17, 0.25), d=(0.4, 0.5, 0.6))
    clip('recoil_hot', [(1, h1), (3, P(shift(h1['R'], du=0.01), h1['L'])), (4, P(lerp(h1['R'], jerk, 0.35), h1['L'])), (6, P(jerk, h1['L'])), (8, P(shake, h1['L'])), (10, P(shake2, h1['L'])),
                        (13, P(shake, h1['L'])), (16, P(jerk, h1['L'])), (24, h1)],
         events={'drop': 4}, use='hot (the Ash Stack): the hand snaps back off the stack, drops it, and shakes')
    sag = hold('s', 1)
    sagR = with_(sag['R'], w=from_hold((0.17, -0.25, 0.32)), curl=(0.45, 0.22, 0.25, 0.3, 0.38))
    sagL = shift(sag['L'], dr=0.01, du=-0.11, df=-0.03, curl=(0.45, 0.22, 0.25, 0.3, 0.38))      # (was written 18 cm over on the right)
    strain = lambda k: P(shift(sagR, du=0.03 * k, dr=0.003 * (-1) ** int(k * 10)), shift(sagL, du=0.03 * k))
    clip('recoil_heavy', [(1, sag), (5, P(sagR, sagL)), (9, P(shift(sagR, du=-0.01), shift(sagL, du=-0.01))), (14, strain(1.0)),
                          (18, strain(0.7)), (22, P(sagR, sagL)), (32, sag)],
         use='heavy (the Lead Stack): the arms drop under the weight, strain it back up, tremble, give a little')
    pushR = with_(h1['R'], w=from_hold((0.27, -0.15, 0.24)), n=(0.5, -1, -0.3)); pushL = shift(h1['L'], dr=0.09, du=0.0, df=-0.10)      # (outward: was 32 cm over on the right)
    clip('recoil_repel', [(1, h1), (5, P(pushR, pushL)), (8, P(shift(pushR, dr=0.01), shift(pushL, dr=-0.01))), (14, P(pushR, pushL)), (24, h1)],
         use='repels: the hands are pushed apart and back')
    drift = with_(h1['R'], w=from_hold((0.04, -0.09, 0.42)), d=(-0.6, 0.2, 0.8), curl=(0.2, 0.05, 0.5, 0.2, 0.6))
    twitch = with_(drift, curl=(0.4, 0.5, 0.1, 0.6, 0.2))
    clip('recoil_possess', [(1, h1), (12, P(drift, h1['L'])), (18, P(twitch, h1['L'])), (24, P(drift, h1['L'])), (30, P(twitch, h1['L'])), (44, h1)],
         use='possession (the Lodestone Stack): the right hand moves on its own')
    nod = with_(h1['R'], w=from_hold((0.16, -0.10, 0.36)))
    clip('recoil_loop', [(1, h1), (6, P(nod, h1['L'])), (12, h1), (18, P(nod, h1['L'])), (24, h1), (30, P(nod, h1['L'])), (36, h1)],
         use='recursive (the Loop Stack): the same small lift, again and again, exactly')
    # the book pulls away from the hands: they lurch after it, clutch, and haul it back
    tug = both(h1, df=0.06, du=-0.01)
    clutch = P(with_(shift(h1['R'], df=0.07), curl=(0.5, 0.32, 0.35, 0.4, 0.46)), with_(shift(h1['L'], df=0.07), curl=(0.5, 0.32, 0.35, 0.4, 0.46)))
    haul = both(h1, df=-0.03, du=0.01)
    clip('recoil_flee', [(1, h1), (4, tug), (8, clutch), (12, both(clutch, df=0.02)), (18, haul), (26, both(h1, df=-0.01)), (36, h1)],
         events={'flee': 4}, settle=True, use='NEW: flees (a stack that tries to get away): the hands lurch after it at 4, clutch it and haul it back')


def lerp(a, b, t):
    na, nb = norm(a), norm(b)
    va, vb = flat(na), flat(nb)
    return unflat([x + (y - x) * t for x, y in zip(va, vb)])


def key_pose(rig, f, M, prevq):
    """bh.key_pose, keeping each bone's quaternion on the same side as the frame before (q and -q are the same turn,
    but a key-to-key sign flip makes an engine's blend spin the bone the long way round)."""
    bh.apply_pose(rig, M)
    for b in bh.BONES:
        pb = rig.pose.bones[b]
        q = pb.rotation_quaternion.copy()
        if b in prevq and q.dot(prevq[b]) < 0:
            q.negate(); pb.rotation_quaternion = q
        prevq[b] = q
        pb.keyframe_insert('rotation_quaternion', frame=f)
        pb.keyframe_insert('location', frame=f)


SWIVEL_STEP_W = 2.0                       # cost per (deg of swivel change per frame) squared


def swivel_path(poses, side, loop):
    """The elbow's swivel for every frame (round 2): the cheapest path through each frame's costs (fp_rig.arm_fit:
    joint limits, comfort, the elbow's place) plus SWIVEL_STEP_W x the squared change frame to frame (Viterbi), so the
    arm takes the turn the whole move needs instead of each frame grabbing its own best and flipping between two."""
    grid = bh.SWIVEL_GRID
    C = [bh.SWIVEL_COSTS(dict(p, _costs=True), side) for p in poses]
    if loop:                                    # a loop: solved over three laps, the middle one kept, so it joins
        n0 = len(C)
        full = _viterbi(C[:-1] * 3 + C[:1], grid)
        mid = full[n0 - 1: 2 * (n0 - 1) + 1]
        mid[-1] = mid[0]
        return mid
    return _viterbi(C, grid)


def _viterbi(C, grid):
    n, m = len(C), len(grid)
    trans = [[SWIVEL_STEP_W * (grid[i] - grid[j]) ** 2 for j in range(m)] for i in range(m)]
    acc = list(C[0]); back = []
    for t in range(1, n):
        nb, na = [], []
        for j in range(m):
            i = min(range(m), key=lambda i_: acc[i_] + trans[i_][j])
            nb.append(i); na.append(acc[i] + trans[i][j] + C[t][j])
        back.append(nb); acc = na
    j = min(range(m), key=lambda j_: acc[j_])
    path = [j]
    for nb in reversed(back):
        j = nb[j]; path.append(j)
    return [grid[j] for j in reversed(path)]


def build_actions(rig):
    made = []
    for name, c in CLIPS.items():
        prevq = {}
        bh._SWIVEL_PREV.clear(); bh._CLAMP_LOG.clear(); bh._ROLL_PREV.clear()          # the elbow's swivel starts afresh each clip
        act = bh.bpy.data.actions.new(name)
        act.use_fake_user = True
        act['loop'] = int(c['loop'])
        rig.animation_data_create()
        rig.animation_data.action = act
        keys = c['keys']
        length = keys[-1][0]
        ks = {side: align_quats([(f, flat(p[side])) for f, p in keys]) for side in ('R', 'L')}
        if c.get('settle') and not c['loop']:                     # overshoot the end pose a little, then settle
            for side in ('R', 'L'):
                f_end, v_end = ks[side][-1]; f_prev, v_prev = ks[side][-2]
                d = [b - a for a, b in zip(v_prev[:3], v_end[:3])]
                L_ = math.sqrt(sum(x * x for x in d)) or 1.0
                over = list(v_end); over[0:3] = [e + 0.002 * x / L_ for e, x in zip(v_end[:3], d)]
                # (round 5) never on top of the key before the end (bag_out keys its grip at 26, four from its end)
                f_s = f_end - 4 if f_prev < f_end - 4 else (f_prev + f_end + 1) // 2
                # the settle is the wrist's: the digits pass it on their way from the key before to the end pose, so a
                # late grip key (a book set down) opens over all the frames left, not the two up to the settle
                u_ = (f_s - f_prev) / (f_end - f_prev)
                for k in range(DIGIT_LO, DIGIT_HI):
                    over[k] = v_prev[k] + (v_end[k] - v_prev[k]) * u_
                ks[side].insert(-1, (f_s, over))
        frames = []
        for f in range(1, length + 1):
            pp = {}
            for side in ('R', 'L'):
                v = sample(ks[side], f, c['loop'], length, c.get('grip', ()))
                if c['loop']:
                    v = life(v, f, length, side, c.get('amp', 1.0))
                pp[side] = unflat(v)
            frames.append(pp)
        for side in ('R', 'L'):                                 # the elbow's swivel: one path through the clip
            path_ = swivel_path([pp[side] for pp in frames], side, c['loop'])
            jump = max((abs(a_ - b_), i_ + 2) for i_, (a_, b_) in enumerate(zip(path_, path_[1:]))) if len(path_) > 1 else (0, 0)
            if jump[0] > 20: print('SWIVEL %-15s %s jump %d deg @%d: %s' % (name, side, jump[0], jump[1], path_))
            for f_, phi in enumerate(path_):
                frames[f_][side]['_phi'] = phi
        for f, pp in enumerate(frames, 1):
            key_pose(rig, f, bh.solve_pose(pp), prevq)
        act.frame_range = (1, length)
        made.append(name)
        if bh._CLAMP_LOG:
            print('CLAMP %-15s %s' % (name, '; '.join('%s %.0f deg (%s)' % (k, v[0], v[1]) for k, v in sorted(bh._CLAMP_LOG.items()))))
    rig.animation_data.action = None
    return made
