# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""The first-person arms rig (design ruling, 2026-12-04: "from the first person view ... your own hands and anims should look
better"). Same bone names (plus five palm bones a side, round 10), sockets and clip names as SK_KeeperHands (art/blender/scripts/build_hands.py, whose
solver, poses, sockets and clips this reuses), with:
- the thumb fixed: build_hands swings it across the palm even at opposition 0 (a sign slip in solve()); here 0 is
  splayed off the index side (abducted, its pad turned toward the fingers) and 1 is across the palm;
- a relaxed rest for modelling and weighting: fingers a little spread, lightly flexed, the thumb splayed.

blender -b --python fp_rig.py -- <repo> <out.blend>
"""
import bpy, sys, os, math
a = sys.argv[sys.argv.index('--') + 1:]
REPO, OUT = a[0], a[1]
sys.path.insert(0, os.path.join(REPO, 'art', 'blender', 'scripts'))
import build_hands as bh
import mm_common as mm
from mathutils import Matrix, Vector, Quaternion

_solve0 = bh.solve

# ---------------------------------------------------------------------------- anatomy (animations round 2)
# the director (2026-12-04, animations round 1): "arm randomly twisting in ways that would break an arm ... the thumb has been
# ejected from the hand". build_hands placed the hand wherever a key said and hung the elbow from a fixed pole, so the
# wrist bent 150-178 deg in the satchel clips, the forearm turned up to 177 deg past neutral and the wrist itself
# twisted (jointcheck.py). Now, every frame:
# - the elbow's swivel about the shoulder-wrist line is chosen (searched) to keep the wrist and forearm comfortable:
#   the shoulder's rotation does what the forearm can't, as a real arm's does;
# - whatever is still out of range is clamped: the wrist bends at most 70 deg toward the palm, 60 back, 18 toward the
#   thumb and 30 toward the pinky; the forearm turns at most 80 deg either way from the handshake;
# - the wrist never twists: the hand's roll from rest is shared along the forearm as a real forearm's skin shares it,
#   5% forearm (at the elbow), 42% forearm_twist1 (a third of the way down), 80% forearm_twist2 (two thirds), 100% hand
#   (two new bones; the bind has the palm down and a book hold or the open book turns the forearm 100-160 deg from it,
#   too much for one bone's blend without the sleeve pinching).
LIM = dict(flex=70.0, ext=60.0, rad=18.0, uln=30.0, pron=80.0, sup=80.0)
K_TW = (('forearm', 0.0, 0.05), ('forearm_twist1', 1 / 3, 0.42), ('forearm_twist2', 2 / 3, 0.80))   # bone, along, share
_ROLL_PREV = {}                       # per side, the last frame's roll from rest (unwrapped)
_SWIVEL_PREV = {}                     # per side, the last frame's swivel (fp_clips resets it per clip)
SWIVEL_GRID = list(range(-150, 151, 5))
CLAMP_LOG = {}                        # per side, the largest clamp (deg) since the last reset, and what it was
_REST_REL = {}                        # per side: the rest pose's thumb_01 and thumb_00 relative to the hand, the rest roll


def _sang(a, b, axis):
    a = (a - axis * a.dot(axis)).normalized(); b = (b - axis * b.dot(axis)).normalized()
    return math.atan2(a.cross(b).dot(axis), a.dot(b))


def _angles(fa, hinge, Y, Z, s):
    Zp = (Z - fa * Z.dot(fa)).normalized(); Xp = fa.cross(Zp)
    flex = math.degrees(math.atan2(-Y.dot(Zp), Y.dot(fa)))
    dev = math.degrees(math.atan2(Y.dot(-s * Xp), Y.dot(fa)))
    Zn = s * hinge.normalized()
    pron = -s * math.degrees(_sang(Zn, Zp, fa))
    return flex, dev, pron, Zp, Xp, Zn


def _exc(x, hi):
    return max(0.0, x - hi)


def arm_fit(p, side):
    """The elbow's place and the hand's orientation, within the limits above. Returns (p with d, n possibly clamped,
    elbow E, hinge axis)."""
    s = bh.SIDES[side]
    S = bh.V(0.19 * s, -0.30, -0.06)
    W = bh.V(p['w'][0] * s, p['w'][1], p['w'][2])
    H = bh.frame(bh.V(p['d'][0] * s, p['d'][1], p['d'][2]), bh.V(p['n'][0] * s, p['n'][1], p['n'][2]))
    Y, Z = H.col[1], H.col[2]
    D = W - S
    dist = min(D.length, bh.L_UP + bh.L_FORE - 1e-4)
    Dn = D.normalized()
    W = S + Dn * dist
    a_ = (bh.L_UP ** 2 - bh.L_FORE ** 2 + dist ** 2) / (2 * dist)
    h_ = math.sqrt(max(0.0, bh.L_UP ** 2 - a_ ** 2))
    u = bh.V(0.55 * s, -1.0, 0.15 + p.get('elbow', 0.0)); u = (u - Dn * u.dot(Dn)).normalized()
    v = Dn.cross(u)
    prev = _SWIVEL_PREV.get(side)
    up_S = S.z

    def at(phi, cont=True):
        r = math.radians(phi)
        e = u * math.cos(r) + v * math.sin(r)
        E = S + Dn * a_ + e * h_
        fa = (W - E).normalized()
        hinge = e.cross(Dn)
        flex, dev, pron, *_ = _angles(fa, hinge, Y, Z, s)
        c = 20 * (_exc(flex, LIM['flex']) ** 2 + _exc(-flex, LIM['ext']) ** 2 + _exc(dev, LIM['rad']) ** 2 +
                  _exc(-dev, LIM['uln']) ** 2 + _exc(pron, LIM['pron']) ** 2 + _exc(-pron, LIM['sup']) ** 2)
        c += 0.02 * flex ** 2 + 0.05 * dev ** 2 + 0.006 * pron ** 2 + 0.02 * phi ** 2
        lat = -E.x * s                                   # the elbow's distance out to its own side (m)
        c += 0.1 * max(0.0, (0.10 - lat) * 1000) ** 2    # not in toward the body's middle
        c += 0.1 * max(0.0, (E.z - (up_S + 0.02)) * 1000) ** 2   # not above the shoulder
        if cont and prev is not None:
            c += 0.3 * (phi - prev) ** 2
        return c, E, fa, hinge
    if p.get('_costs'):                                  # fp_clips' path search asks for the cost at each swivel
        return [at(f_, False)[0] for f_ in SWIVEL_GRID]
    if p.get('_phi') is not None:
        # fp_clips chose this frame's swivel for the whole clip at once (a path through every frame's costs, moving
        # fast only where the hand truly turns): refined within the grid's step
        prev = p['_phi']
        best = min((p['_phi'] - 2.5 + 0.25 * i for i in range(21)), key=lambda f_: at(f_)[0])
    else:
        best = min(SWIVEL_GRID, key=lambda f_: at(f_)[0])
        lo = best - 5
        best = min((lo + 0.25 * i for i in range(41)), key=lambda f_: at(f_)[0])
    _SWIVEL_PREV[side] = best
    _, E, fa, hinge = at(best)
    flex, dev, pron, Zp, Xp, Zn = _angles(fa, hinge, Y, Z, s)
    clamp = 0.0
    q = dict(p)
    pc = min(max(pron, -LIM['sup']), LIM['pron'])
    if pc != pron:                                       # turn the hand back about the forearm
        R = Matrix.Rotation(math.radians(-s * (pc - pron)), 3, fa)
        Y, Z = R @ Y, R @ Z
        clamp = max(clamp, abs(pc - pron))
        flex, dev, pron, Zp, Xp, Zn = _angles(fa, hinge, Y, Z, s)
    fc = min(max(flex, -LIM['ext']), LIM['flex']); dc = min(max(dev, -LIM['uln']), LIM['rad'])
    if fc != flex or dc != dev:                          # bend the wrist back within range, no twist
        Yn = (fa + (-Zp) * math.tan(math.radians(fc)) + (-s * Xp) * math.tan(math.radians(dc))).normalized()
        Z = (Z - Yn * Z.dot(Yn)).normalized(); Y = Yn
        clamp = max(clamp, abs(fc - flex), abs(dc - dev))
    if clamp > 0:
        dv, nv = bh.view(Y), bh.view(Z)
        q['d'] = (dv[0] * s, dv[1], dv[2]); q['n'] = (nv[0] * s, nv[1], nv[2])
        if clamp > CLAMP_LOG.get(side, (0, ''))[0]:
            CLAMP_LOG[side] = (clamp, 'flex %.0f dev %.0f pron %.0f' % (flex if fc == flex else fc, dev, pc))
    r, u_, f_ = bh.view(W)
    q['w'] = (r * s, u_, f_)
    return q, E, hinge


def thumb_dirs(opp):
    """The thumb's metacarpal: (swing off the index side, tilt toward the palm), deg. Round 2: opposition moves it far
    less (a 75 deg swing and the tip ~77 mm off the palm stood the thumb out of the hand); opp 0.1 is the bind, -0.2
    the photo pose (as round 10e matched it)."""
    if opp >= 0.1:
        return 35.5 - 45 * (opp - 0.1), 16.6 + 26 * (opp - 0.1)
    return 35.5 + (50 - 35.5) / 0.3 * (0.1 - opp), 16.6 + (19 - 16.6) / 0.3 * (0.1 - opp)


def solve(p, side):
    p, E, hinge = arm_fit(p, side)
    out = _solve0(p, side)
    s = bh.SIDES[side]
    h = out[f'hand_{side}']
    W = h.translation
    Y, Z = h.to_3x3().col[1], h.to_3x3().col[2]
    thumbside = -s * Y.cross(Z)
    curl_axis = -(Y.cross(Z))
    tb, tph, _ = bh.THUMB
    tc = p['curl'][0]
    tc = tc if isinstance(tc, (tuple, list)) else (15 * tc, 35 * tc, 45 * tc)
    opp = p.get('thumb', 0.3)
    head = W + Y * tb[0] + thumbside * tb[1] + Z * tb[2]
    sw, tilt = thumb_dirs(opp)
    tdir = bh.rot(bh.rot(Y, Z, s * sw), curl_axis, tilt)
    tz = (thumbside + Z * 0.6).normalized()
    tz = (tz - tdir * tz.dot(tdir)).normalized()
    t_axis = tdir.cross(tz).normalized()
    acc = 0.0
    for j in range(3):
        acc += tc[j]
        dj = bh.rot(tdir, t_axis, -acc)
        zj = bh.rot(tz, t_axis, -acc)
        out[f'thumb_0{j + 1}_{side}'] = bh.mat4(bh.frame(dj, zj), head)
        head = head + dj * tph[j]
    # (10e, the director's circle 1: the pinky's base sat 2-3 mm inside the photo's while its tip was right) the pinky's knuckle
    # sits further out and its chain leans 2.5 deg back toward the ring finger about that knuckle
    pk = out[f'pinky_01_{side}'].translation.copy()
    tip_dir = (out[f'pinky_02_{side}'].translation - pk).normalized()
    for sgn in (1, -1):
        R = Matrix.Rotation(math.radians(2.5 * sgn), 4, Z)
        if (R.to_3x3() @ tip_dir).dot(thumbside) > tip_dir.dot(thumbside): break
    for j in (1, 2, 3):
        b = f'pinky_0{j}_{side}'
        out[b] = Matrix.Translation(pk) @ R @ Matrix.Translation(-pk) @ out[b]
    # (10e, circle 2: the thumb tip fell short and high of the photo's) at rest only, the thumb's two phalanges open 8 deg
    # away from the fingers about its knuckle, the base and the thenar staying put
    if p.get('photo'):
        tk = out[f'thumb_02_{side}'].translation.copy()
        td = (out[f'thumb_03_{side}'].translation - tk).normalized()
        for sgn in (1, -1):
            Rt = Matrix.Rotation(math.radians(8 * sgn), 4, Z)
            if (Rt.to_3x3() @ td).dot(thumbside) > td.dot(thumbside): break
        for j in (2, 3):
            b = f'thumb_0{j}_{side}'
            out[b] = Matrix.Translation(tk) @ Rt @ Matrix.Translation(-tk) @ out[b]
    # the arm (round 2): the upper arm rolls with the elbow's hinge; the forearm and its twist bones carry their share
    # (K_TW) of the hand's roll away from its rest roll, about the forearm; the wrist itself does not twist
    S = out[f'upperarm_{side}'].translation.copy()
    ua = (E - S).normalized(); fa = (W - E).normalized()
    Zn = s * hinge.normalized()
    out[f'upperarm_{side}'] = bh.mat4(bh.frame(ua, Zn), S)
    Zp = (Z - fa * Z.dot(fa)).normalized()
    th = _sang(Zn, Zp, fa)
    th0 = _REST_REL.get(side, {}).get('roll', th)
    dth = th - th0
    pv = _ROLL_PREV.get(side)                            # unwrapped from the last frame's, not wrapped to +-180
    ref = 0.0 if pv is None else pv
    dth -= 2 * math.pi * round((dth - ref) / (2 * math.pi))
    _ROLL_PREV[side] = dth
    for b, at_, k in K_TW:
        zb = Matrix.Rotation(-(1 - k) * dth, 3, fa) @ Zp
        out[f'{b}_{side}'] = bh.mat4(bh.frame(fa, zb), E + fa * (bh.L_FORE * at_))
    # the palm bones (design ruling, round 10: "all the bones should connect to a root node at the centre of the wrist"): one
    # per digit from the wrist centre to the digit's first joint (the finger's knuckle, the thumb's base)
    for d in DIGITS:
        tgt = out[f'{d}_01_{side}'].translation
        out[f'{d}_00_{side}'] = bh.mat4(bh.frame((tgt - W).normalized(), Z), W.copy())
    # (round 2: "the thumb ejected") the thenar follows half the thumb's metacarpal turn, about the thumb's base, so
    # the flesh at its root goes with it instead of staying with the palm
    rr = _REST_REL.get(side)
    if rr:
        Hm = out[f'hand_{side}']; Hi = Hm.inverted()
        rel = (Hi @ out[f'thumb_01_{side}']).to_3x3() @ rr['t01'].inverted()
        half = Quaternion().slerp(rel.to_quaternion(), 0.5).to_matrix().to_4x4()
        c = rr['cmc']
        out[f'thumb_00_{side}'] = Hm @ Matrix.Translation(c) @ half @ Matrix.Translation(-c) @ rr['t00']
    return out


def rest_rel():
    """the rest pose's thumb frames relative to the hand, and its forearm roll (needs the rest solved first)."""
    _REST_REL.clear()
    M = bh.solve_pose(bh.REST)
    for side in ('R', 'L'):
        s = bh.SIDES[side]
        Hi = M[f'hand_{side}'].inverted()
        E = M[f'forearm_{side}'].translation; W = M[f'hand_{side}'].translation
        fa = (W - E).normalized()
        Z = M[f'hand_{side}'].to_3x3().col[2]
        Zp = (Z - fa * Z.dot(fa)).normalized()
        Zn = M[f'upperarm_{side}'].to_3x3().col[2]
        _REST_REL[side] = dict(t01=(Hi @ M[f'thumb_01_{side}']).to_3x3(), t00=Hi @ M[f'thumb_00_{side}'],
                               cmc=(Hi @ M[f'thumb_01_{side}']).translation.copy(), roll=_sang(Zn, Zp, fa))
    _SWIVEL_PREV.clear(); _ROLL_PREV.clear()


DIGITS = ('thumb', 'index', 'middle', 'ring', 'pinky')
bh.solve = solve                       # solve_pose and every clip pick this up
bh._SWIVEL_PREV = _SWIVEL_PREV; bh._CLAMP_LOG = CLAMP_LOG; bh._ROLL_PREV = _ROLL_PREV
bh.SWIVEL_GRID = SWIVEL_GRID; bh.SWIVEL_COSTS = lambda p, side: arm_fit(p, side)      # fp_clips resets them per clip
# the palm bones join the skeleton: <digit>_00_<side> under hand, each digit's _01 under its _00
_hand = ['upperarm', 'forearm', 'forearm_twist1', 'forearm_twist2', 'hand'] + [f'{d}_00' for d in DIGITS] + [f'{d}_0{j}' for d in DIGITS for j in (1, 2, 3)]
bh.BONES = ['root'] + [f'{b}_{s}' for s in ('R', 'L') for b in _hand]
_parent0 = bh.parent_of


def parent_of(b):
    name, side = b.rsplit('_', 1) if b != 'root' else (b, '')
    if name.endswith('_00'): return f'hand_{side}'
    if name.startswith('forearm_twist'): return f'forearm_{side}'
    if name.endswith('_01'): return f'{name[:-3]}_00_{side}'
    return _parent0(b)


bh.parent_of = parent_of
_MC_LEN = {}
_bone_len0 = bh.bone_len
bh.bone_len = lambda b: _MC_LEN[b] if b in _MC_LEN else (bh.L_FORE / 3 if b.startswith('forearm_twist') else _bone_len0(b))
# the director (2026-12-04): the thumb is about 20% too long. Its phalanges shrink (build_rig, bone_len and solve all read
# THUMB), the base stays where it is
# the director (2026-12-04, from reference photos): a man's hand. build_hands' palm was short and narrow (8.8 cm wrist to
# middle knuckle, 5.3 cm index to pinky knuckle; a man's is about 10 and 6.3), which made the fingers look long and
# the hand skinny. Palm 10 cm, knuckles 1.2x wider apart.
# Round 10 (a palm reference photo, measured: renders/rig/compare_palm_v12.jpg): the knuckle joints sat ~17 mm too far
# forward, at the finger webs, so the fingers bent where they part. In the photo knuckle-to-tip is 1.37x
# wrist-crease-to-knuckle; the model was 0.95x. The hand keeps its length (wrist to middle tip ~18.7 cm): the
# knuckles move back to 8.5 cm from the wrist and the first phalanges grow by as much (build_hands' own lengths, a
# man's: middle 44/28/20 mm). The thumb is rooted by the wrist and full length, its tip reaching the knuckle line.
_PS = 0.085 / bh.PALM
bh.PALM = 0.085
bh.FINGERS = {k: (v[0] * _PS * (0.90 if k == 'pinky' else 1.0), v[1] * 0.92 - (0.0055 if k == 'pinky' else 0.0), tuple(x * (1.18 if k == 'pinky' else 1.0) for x in v[2]), v[3] * 1.1) for k, v in bh.FINGERS.items()}   # (round 10, photo: palm 7% narrower, the pinky's base lower)   # (1.2 wide made the palm 20% wider than the photo's)
_tb, _tph, _tr = bh.THUMB
bh.THUMB = ((0.016, 0.003, -0.012), (0.044, 0.035, 0.031), _tr)   # (10e: circle 2, the tip 11 mm short)   # (overlay: 0.022 out rooted it outside the palm)
# (10f) The bind pose and the photo pose are separate. Binding with the thumb opened out as in the director's photo made every
# clip swing it ~37 deg from where the skin was bound, folding the web; the bind thumb sits mid-range (0.1, the clips
# run 0..0.8). The photo pose (thumb out ~46 deg, its phalanges opened 8 deg) is stored on the rig as 'photo_pose'
# (bone -> matrix) for compare renders of the skinned mesh.
# (anim round 2) the book holds' fingers point 30 deg up along the stack's ends (were level): level, with the hands at
# chin height and the elbows down, the wrist had to bend 50 deg toward the pinky (its limit is ~30)
bh.HOLD_D = (-0.15, 0.6, 1)
# (anim round 2) build_hands reached the shelf with the palm turned outward, thumb down: 180 deg from the handshake,
# past any forearm's turn. Now thumb up, palm in, pinching the book's spine. Patched here so the clips and
# SOCKET_Grip_R (placed in this pose) agree.
_reach0 = bh.reach_poses


def _reach():
    up, let = _reach0()
    return bh.with_(up, n=(0.9, 0.15, 0.2)), bh.with_(let, n=(0.9, 0.15, 0.2))


bh.reach_poses = _reach

# ---------------------------------------------------------------------------- contact (round 3)
# the director (round 1: "fingers that close on the books"). Measured (contact.py): in hold_s1 the fingertips floated 25-53 mm
# off the book, in hold_s4 they sank 11 mm into it, and the palms stood 8-10 mm off the stack's ends. Now each hold's
# curls are fitted: every finger's and the thumb's pad comes to rest on the nearest book (1 mm off), none of its
# joints inside one, and the palm sits on the stack's end. The books are boxes as the game holds them: SPAN across,
# BOOK's width front to back and thickness each, stacked up from SOCKET_Stack (on hand_L).
bh.PALM_IN = {k: 0.002 for k in bh.SPAN}
# the books as the game's SM_Vol_* meshes are (build_volumes.FORMATS; the e2e contract test holds _28s): thickness,
# front to back, across. Small: an octavo 28 mm. Large: the hands' span (between a quarto's 0.30 and a folio's 0.42),
# a quarto-to-folio depth.
GAME_BOOK = {'s': (0.028, 0.15, 0.23), 'l': (0.028, 0.26, 0.36),
             # (FP-14) the per-form holds: each form's own size (build_volumes.FORMATS, TABLET)
             'd': (0.028, 0.105, 0.17), 'q': (0.028, 0.235, 0.30), 'f': (0.028, 0.29, 0.42), 't': (0.03, 0.14, 0.20)}
REACH_SAT = 0.018
RAD_PAD = {'index': 0.0085, 'middle': 0.0088, 'ring': 0.0083, 'pinky': 0.0073, 'thumb': 0.0085}
CURL_BASE = {'thumb': (15, 35, 45), 'finger': (70, 95, 55)}
_hold0 = bh.hold
_HOLD_FIT = {}
FIT_LOG = []


def stack_boxes(size, n, M):
    """(world 4x4 of each book's centre, half extents) for a stack of n in the solved pose M."""
    book_rot = Matrix((bh.U, bh.F, bh.U.cross(bh.F))).transposed()
    s0 = bh.mat4(book_rot, bh.V(*bh.STACK_C[size]))
    M1 = bh.solve_pose(_hold0(size, 1))
    sock = M['hand_L'] @ M1['hand_L'].inverted() @ s0
    t, w, a_ = GAME_BOOK[size]
    half = Vector((t / 2, w / 2, a_ / 2))
    return [(sock @ Matrix.Translation(Vector((t * k + t / 2, 0, 0))), half) for k in range(n)]


def box_sd(pt, boxes):
    if callable(boxes):                      # (FP-14) any other shape: its own signed distance (the scroll's roll)
        return boxes(pt)
    best = 1e9
    for m, half in boxes:
        q = m.inverted() @ pt
        d = Vector((abs(q.x) - half.x, abs(q.y) - half.y, abs(q.z) - half.z))
        o = Vector((max(d.x, 0), max(d.y, 0), max(d.z, 0))).length + min(max(d.x, d.y, d.z), 0.0)
        best = min(best, o)
    return best


def digit_points(M, d, side):
    """the pads of a digit's three phalanges (palm side, 60% along each)."""
    out = []
    for j in (1, 2, 3):
        b = f'{d}_0{j}_{side}'; m = M[b]
        y, z = m.to_3x3().col[1], m.to_3x3().col[2]
        out.append(m.translation + y * bh.bone_len(b) * 0.6 - z * RAD_PAD[d] * 0.8)
    return out


def fit_curls(p, side, boxes):
    """the digits' curls (scales of build_hands' joint split) whose pads rest 1 mm off the books with no joint inside
    one. The four fingers are fitted together, each kept near its neighbours (a hand closes as a cascade, not one
    finger hooked and the next straight: the director's "fingers in odd positions"); the thumb's opposition is fitted with its
    curl."""
    # (inside a hand's easy range: the thumb's last two joints bend 28 deg each at most, a finger's 90 together. Without a limit
    # a digit that couldn't reach bent on and on)
    grid = [-0.04 + 0.02 * i for i in range(34)]
    fingers = ('index', 'middle', 'ring', 'pinky')

    def digit_cost(M, d, c):
        sd = [box_sd(x, boxes) for x in digit_points(M, d, side)]
        # (round 4) the reach term saturates past REACH_SAT: a finger that can't get to the book (a single thin book
        # sits at the pinky side of the palm, the index far above its face) gains nothing by curling ever further,
        # so it rests near the regular curl and its neighbours instead of hooking into a ring (pickup_floor: index
        # 35 mm off at full curl)
        e = sd[2] - 0.001
        reach = e * e if abs(e) < REACH_SAT else REACH_SAT ** 2 + 2 * REACH_SAT * (abs(e) - REACH_SAT) * 0.05
        return reach * 1e6 + sum(max(0.0, -x) ** 2 for x in sd) * 4e7 + 30 * (c - 0.3) ** 2
    cost = {d: [] for d in fingers}
    for c in grid:
        q = dict(p); q['curl'] = (p['curl'][0],) + tuple(tuple(c * x for x in CURL_BASE['finger']) for _ in fingers)
        _SWIVEL_PREV.clear()
        M = solve(q, side)
        for d in fingers:
            cost[d].append(digit_cost(M, d, c))
    # a chain over the four fingers: each one's cost plus LAM x (its curl - the last one's) squared
    LAM = 3000.0
    m = len(grid); acc = list(cost['index']); back = []
    for d in fingers[1:]:
        nb, na = [], []
        for j in range(m):
            i = min(range(m), key=lambda i_: acc[i_] + LAM * (grid[i_] - grid[j]) ** 2)
            nb.append(i); na.append(acc[i] + LAM * (grid[i] - grid[j]) ** 2 + cost[d][j])
        back.append(nb); acc = na
    j = min(range(m), key=lambda j_: acc[j_]); path = [j]
    for nb in reversed(back):
        j = nb[j]; path.append(j)
    path = path[::-1]
    out = list(p['curl'])
    for k, d in enumerate(fingers):
        out[k + 1] = tuple(grid[path[k]] * x for x in CURL_BASE['finger'])
        FIT_LOG.append((side, d, grid[path[k]], cost[d][path[k]]))
    # the thumb: its opposition and curl together
    best = None
    for opp in [0.05 * i for i in range(17)]:
        for c in [0.18 + 0.04 * i for i in range(12)]:
            q = dict(p); q['thumb'] = opp; q['curl'] = (tuple(c * x for x in CURL_BASE['thumb']),) + tuple(out[1:])
            _SWIVEL_PREV.clear()
            M = solve(q, side)
            cst = digit_cost(M, 'thumb', c) + 200 * (opp - p.get('thumb', 0.3)) ** 2
            if best is None or cst < best[0]: best = (cst, opp, c)
    _SWIVEL_PREV.clear()
    out[0] = tuple(best[2] * x for x in CURL_BASE['thumb'])
    FIT_LOG.append((side, 'thumb%.2f' % best[1], best[2], best[0]))
    return tuple(out), best[1]


def _hold_fit(size, n):
    if (size, n) not in _HOLD_FIT:
        h = _hold0(size, n)
        M = bh.solve_pose(h)
        boxes = stack_boxes(size, n, M)
        FIT_LOG.clear()
        fit = {side: fit_curls(h[side], side, boxes) for side in ('R', 'L')}
        _HOLD_FIT[(size, n)] = {side: bh.with_(h[side], curl=fit[side][0], thumb=fit[side][1]) for side in ('R', 'L')}
        print('FIT hold_%s%d %s' % (size, n, ' '.join('%s%s %.2f (%.0f)' % (a_[0], a_[1][:9], a_[2], a_[3]) for a_ in FIT_LOG)))
    return {k: dict(v) for k, v in _HOLD_FIT[(size, n)].items()}


bh.hold = _hold_fit


# (FP-14) the scroll's grip: the digits fitted to the roll as the holds are to the books (a capsule along the view's
# right through SCROLL_C, the roll's radius; the knobs past its ends are not in the way of a grip inside them)
_scroll0 = bh.scroll_hold
_SCROLL_FIT = {}


def roll_sd(pt):
    c, ax = bh.V(*bh.SCROLL_C), -bh.R
    R_, L_ = bh.SCROLL[0], bh.SCROLL[1]
    t = max(-L_ / 2, min(L_ / 2, (pt - c).dot(ax)))
    return (pt - (c + ax * t)).length - R_


def _scroll_fit():
    if not _SCROLL_FIT:
        h = _scroll0()
        FIT_LOG.clear()
        fit = {side: fit_curls(h[side], side, roll_sd) for side in ('R', 'L')}
        _SCROLL_FIT.update({side: bh.with_(h[side], curl=fit[side][0], thumb=fit[side][1]) for side in ('R', 'L')})
        print('FIT hold_scroll %s' % ' '.join('%s%s %.2f (%.0f)' % (a_[0], a_[1][:9], a_[2], a_[3]) for a_ in FIT_LOG))
    return {k: dict(v) for k, v in _SCROLL_FIT.items()}


bh.scroll_hold = _scroll_fit


_REACH_FIT = []


def _reach_fit():
    """(round 3) the shelf grip: the shelved book pinched between the thumb and the fingers. The book stays where
    build_hands put it (standing, 6 cm below and 3 cm beyond the middle finger's middle joint in the unfitted `up`
    pose); the digits are fitted to it as the holds are, and SOCKET_Grip_R is set to that same place afterwards (see
    below), so the book doesn't follow the fitted finger into the hand."""
    if not _REACH_FIT:
        up, let = _reach()
        t, w, a_ = GAME_BOOK['s']                       # an octavo standing
        stand = Matrix((bh.R, bh.F, bh.U)).transposed()
        G = bh.solve_pose(bh.P(up, _hold0('s', 1)['L']))
        g = G['middle_02_R'].translation
        base = bh.mat4(stand, g - bh.U * 0.06 + bh.F * 0.03)
        FIT_LOG.clear()
        curl, opp = fit_curls(up, 'R', [(base @ Matrix.Translation(Vector((0, 0, a_ / 2))), Vector((t / 2, w / 2, a_ / 2)))])
        up = bh.with_(up, curl=curl, thumb=opp)
        print('FIT reach %s' % ' '.join('%s %.2f (%.0f)' % (a[1][:9], a[2], a[3]) for a in FIT_LOG))
        _REACH_FIT.extend([up, let, base])
    return dict(_REACH_FIT[0]), dict(_REACH_FIT[1])


bh.reach_poses = _reach_fit


# ---------------------------------------------------------------------------- contact (round 4)
# The other grips. SOCKET_Grip_R rides middle_02_R, so wherever the right hand carries a book on it (bag_out, bag_in,
# throw, pickup_shelf's carry) the book sits where the shelf pinch put it relative to the middle finger. Measured
# (contact.py, round 3): with their own curls (0.4-0.7) the fingers sank 4-13 mm into that book. A grip keyed with the
# pinch's own curls, spread and thumb closes on it exactly as the fitted pinch does, whatever the arm is doing.
def grip_hand(p):
    up = bh.reach_poses()[0]
    return bh.with_(p, curl=up['curl'], spread=up['spread'], thumb=up['thumb'])


# The floor and heap pickups: the book rides SOCKET_Stack (on hand_L) from the grab, so the digits of both hands are
# fitted to it there as the holds are (round 3 measured the fingertips 25-58 mm off it, the right pinky 12 mm in).
_PAIR_FIT = {}


def pair_fit(key, pR, pL, size='s', n=1):
    if key not in _PAIR_FIT:
        pp = bh.P(pR, pL)
        boxes = stack_boxes(size, n, bh.solve_pose(pp))
        FIT_LOG.clear()
        fit = {side: fit_curls(pp[side], side, boxes) for side in ('R', 'L')}
        _PAIR_FIT[key] = {side: bh.with_(pp[side], curl=fit[side][0], thumb=fit[side][1]) for side in ('R', 'L')}
        print('FIT %s %s' % (key, ' '.join('%s%s %.2f (%.0f)' % (a_[0], a_[1][:9], a_[2], a_[3]) for a_ in FIT_LOG)))
    return {k: dict(v) for k, v in _PAIR_FIT[key].items()}


# (round 5) the right hand of a two-handed grab placed on the book as hold_s1 places it. The book rides SOCKET_Stack
# on hand_L at its hold placement, so with both hands keyed as mirror images (round 4) the right one came down on the
# middle of the book's face, its index 35-45 mm above it (contact.py): the book's other end was beside it, not under
# it. Now the right hand takes, relative to the left, the transform it has in hold_s1, so it meets the book's right end
# as the hold does, and the digits are fitted after (pair_fit).
def hold_pair(pL, size='s'):
    h = _hold0(size, 1)
    MH = bh.solve_pose(h)
    _SWIVEL_PREV.clear()
    ML = solve(pL, 'L')
    _SWIVEL_PREV.clear()
    T = ML['hand_L'] @ MH['hand_L'].inverted() @ MH['hand_R']
    m3 = T.to_3x3()
    d, n, w = bh.view(m3.col[1]), bh.view(m3.col[2]), bh.view(T.translation)
    return bh.with_(h['R'], w=tuple(w), d=tuple(d), n=tuple(n), curl=pL['curl'], spread=pL['spread'], thumb=pL['thumb'])


bh.grip_hand = grip_hand
bh.pair_fit = pair_fit
bh.hold_pair = hold_pair
# the holds as they are now: palm and digits found together, and one hand for small things
exec(compile(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'fp_grip.py'), encoding='utf-8').read(), 'fp_grip.py', 'exec'))
REST_ARM = bh.pose((0.17, -0.20, 0.36), d=(0, 0.05, 1), n=(0, 1, 0), curl=(0.08, 0.06, 0.08, 0.1, 0.12), spread=0.04, thumb=0.1)
PHOTO_ARM = bh.pose((0.17, -0.20, 0.36), d=(0, 0.05, 1), n=(0, 1, 0), curl=(0.08, 0.06, 0.08, 0.1, 0.12), spread=0.04, thumb=-0.20)
PHOTO_ARM['photo'] = True
bh.REST = {'R': REST_ARM, 'L': REST_ARM}

mm.reset_scene()
coll = mm.collection('FP_KeeperHands')
rest_rel()
REST_M = bh.solve_pose(bh.REST)
for side in ('R', 'L'):
    for d in DIGITS:
        _MC_LEN[f'{d}_00_{side}'] = (REST_M[f'{d}_01_{side}'].translation - REST_M[f'hand_{side}'].translation).length
rig = bh.build_rig(coll, REST_M)
bh.sockets(rig, coll, REST_M)
# (round 3) SOCKET_Grip_R where the fitted pinch holds the book (build_hands placed it from the fitted middle finger)
_Gm = bh.solve_pose(bh.P(bh.reach_poses()[0], bh.hold('s', 1)['L']))
bpy.data.objects['SOCKET_Grip_R'].matrix_world = rig.matrix_world @ REST_M['middle_02_R'] @ _Gm['middle_02_R'].inverted() @ _REACH_FIT[2]
# the letter's sheet where it always was before the eye, on the hand that now pinches it
_SWIVEL_PREV.clear()
_Lh = bh.solve_pose(bh.letter_hold())['hand_R']
bpy.data.objects['SOCKET_Letter'].matrix_world = rig.matrix_world @ REST_M['hand_R'] @ _Lh.inverted() @ _LETTER['sheet']
for _name, _m, _what in one_sockets(REST_M):
    _e = bpy.data.objects.new(_name, None); _e.empty_display_size = 0.02; coll.objects.link(_e)
    _e.parent, _e.parent_type, _e.parent_bone = rig, 'BONE', 'hand_R'
    _e.matrix_world = rig.matrix_world @ _m; _e['holds'] = _what
# ---------------------------------------------------------------------------- the read pose (art-themed, 2026-12-07)
# The open book is not a mesh: it is the engine's held reading view, art's cut-out reading_<form>.png drawn as UI over
# the frame (game core's read-pose-book-size.md). Seen from the eye it is a rectangle at SOCKET_Book's depth d: the
# octavo (fitted here; read_hold is one clip) 1.062 d wide and 0.657 d tall, its centre 0.0373 d below the view axis,
# and the engine's grips on its left and right edges at 0.1 x its height below the centre. The hands now hold the
# book's side edges there, from outside: fingers behind the book, palm toward the eye, the thumb round onto the front
# margin (hidden under the cut-out until the UI can draw thumbs over the page). SOCKET_Book keeps its world placement
# in read_hold (its depth is what game core sizes the book by); only its offset in hand_R is redone.
READ_FORM = {'w': 1.062, 'h': 0.657, 'c': 0.0373}            # the octavo, per metre of depth
# (game core, 12-07) the other widths get their own clips (read_hold_<w>, read_turn_<w>), each fitted to its forms'
# mean cut-out (per metre of depth, 16:9; read-pose-book-size.md)
READ_WIDTHS = {'_narrow': ({'w': 0.867, 'h': 0.684, 'c': 0.0373}, 'duodecimo, scroll or tablet'),
               '_wide': ({'w': 1.253, 'h': 0.743, 'c': 0.0373}, 'quarto or ledger'),
               '_folio': ({'w': 1.423, 'h': 0.806, 'c': 0.0373}, 'folio')}
_SWIVEL_PREV.clear()
_R_OLD = bh.solve_pose(bh.READ)
_BOOK_W = _R_OLD['hand_R'] @ REST_M['hand_R'].inverted() @ (rig.matrix_world.inverted() @ bpy.data.objects['SOCKET_Book'].matrix_world)
READ_D = -_BOOK_W.translation.y                               # SOCKET_Book's depth in read_hold (forward is -Y)


def _read_target(form):
    """(the book box, the right grip (right, up, forward)) for a form's cut-out at SOCKET_Book's depth."""
    bw, bh_, bc = (form[k] * READ_D for k in ('w', 'h', 'c'))
    return [(Matrix.Translation(bh.V(0, -bc, READ_D)), Vector((bw / 2, 0.006, bh_ / 2)))], (bw / 2, -bc - 0.1 * bh_, READ_D)


def _web(M, side):
    """the hand's web, where the book's edge should cross it: between the thumb's base joint and the index knuckle."""
    return (M[f'thumb_02_{side}'].translation + M[f'index_01_{side}'].translation) / 2


def _read_fit(form=READ_FORM, tag='read_hold'):
    READ_BOX, READ_GRIP = _read_target(form)
    # the back of the hand faces away from the eye and a little out; the fingers run up and in behind the book
    _n = tuple(float(x) for x in os.environ.get('READ_N', '0.75,0.0,0.65').split(','))
    _d = tuple(float(x) for x in os.environ.get('READ_DIR', '-0.45,0.85,0.05').split(','))
    base = bh.pose((READ_GRIP[0] + 0.035, READ_GRIP[1] - 0.06, READ_D + 0.02), d=_d, n=_n,
                   curl=(0.3, 0.35, 0.35, 0.4, 0.45), spread=0.12, thumb=float(os.environ.get('READ_THUMB', '0.8')))
    p = dict(base)
    for _ in range(4):                                        # move the wrist until the web projects onto the grip
        _SWIVEL_PREV.clear()
        M = solve(p, 'R')
        r, u, f = bh.view(_web(M, 'R'))
        tr, tu, tf = READ_GRIP
        k = f / tf                                            # match the direction from the eye, at the web's own depth
        p = bh.with_(p, w=(p['w'][0] + (tr * k - r), p['w'][1] + (tu * k - u), p['w'][2]))
    FIT_LOG.clear()
    fit = {side: fit_curls(p, side, READ_BOX) for side in ('R', 'L')}
    print('FIT %s %s' % (tag, ' '.join('%s%s %.2f (%.0f)' % (a_[0], a_[1][:9], a_[2], a_[3]) for a_ in FIT_LOG)))
    out = bh.P(bh.with_(p, curl=fit['R'][0], thumb=fit['R'][1]), bh.with_(p, curl=fit['L'][0], thumb=fit['L'][1]))
    _SWIVEL_PREV.clear()
    M = bh.solve_pose(out)
    for side, sg in (('R', 1), ('L', -1)):
        r, u, f = bh.view(_web(M, side))
        print('READFIT %s %s web dir (%.3f, %.3f) target (%.3f, %.3f); depth %.3f; wrist %s' % (
            tag, side, r / f, u / f, sg * READ_GRIP[0] / READ_D, READ_GRIP[1] / READ_D, f, tuple(round(x, 3) for x in out[side]['w'])))
    return out


READ_NEW = _read_fit()
bh.READ = READ_NEW
_SWIVEL_PREV.clear()
_R_NEW = bh.solve_pose(READ_NEW)
bpy.data.objects['SOCKET_Book'].matrix_world = rig.matrix_world @ REST_M['hand_R'] @ _R_NEW['hand_R'].inverted() @ _BOOK_W
_SWIVEL_PREV.clear()
# the clips, redone (fp_clips.py: splines, overlap, breathing; the same names and events plus new clips)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fp_clips
fp_clips.READ = READ_NEW
fp_clips.READ_VARIANTS = {suf: (_read_fit(form, 'read_hold' + suf), forms) for suf, (form, forms) in READ_WIDTHS.items()}
fp_clips.make_clips()
clips = fp_clips.build_actions(rig)
import json as _json
_PM = bh.solve_pose({'R': PHOTO_ARM, 'L': PHOTO_ARM})
rig['photo_pose'] = _json.dumps({b: [list(r) for r in _PM[b]] for b in bh.BONES if b in _PM})
# (round 4) the rig data for game core, as build_hands writes it for the shipping hands: on the swap it replaces
# art/rigs/keeper_hands.json (written beside the work blends until then)
_rj = bh.rig_json(clips)
_rj['_doc'] = ("The keeper's first-person hands (art/trials/fp_arms: fp_rig.py, fp_clips.py, fp_export.py; "
               "SK_KeeperHands.glb). Blender: the camera at the origin looking -Y, up +Z, the keeper's right -X; in the "
               "engine the camera's own frame (forward -Z, up +Y, right +X). See docs/hands-spec.md.")
_rj['book_sizes_m'] = {k: dict(zip(('thickness', 'width', 'depth'), v)) for k, v in GAME_BOOK.items()}
with open(os.path.join(os.path.dirname(OUT), 'keeper_hands.json'), 'w', encoding='utf-8', newline='\n') as _f:
    _json.dump(_rj, _f, indent=1)
bpy.ops.wm.save_as_mainfile(filepath=OUT)
print('JSON:{"clips": %d}' % len(clips))
