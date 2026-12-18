# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""How the hands hold things: the palm and the digits found together. fp_rig.py runs this file inside its own names (it uses the
rig's solver, digit_points, box_sd ...) after its own grips, which it replaces: bh.hold (books), the floor and heap grabs, the
letter; and it adds the one-handed holds, thin, small and fist."""
# ---------------------------------------------------------------------------- the natural grip
# The play test: "fingers when running and holding stuff seem super fucky". fit_curls only bent the
# digits, so a thumb that couldn't reach the cover bent on and on (75-82 deg over its last two joints) and lay straight on
# a tall stack. Now the PALM goes where the digits can do their work: its turn about the stack's end, its turn inward and
# its place are found together with the curls, every joint inside a hand's easy range.
import random as _rnd
THUMB_C, FINGER_C = (0.18, 0.62), (0.10, 0.60)           # curl scales: thumb 6-22 and 8-28 deg, fingers at most 57 and 33 after the knuckle
PALM_PTS = ((0.050, 0.000, 0.022), (0.022, 0.000, 0.022), (0.082, 0.020, 0.017), (0.085, -0.020, 0.016), (0.045, 0.028, 0.020), (0.040, -0.028, 0.020))


def palm_points(M, side):
    """(along the hand, toward the thumb, toward the palm) points on the palm's skin: middle, heel, the two ends of the knuckle line,
    the two edges."""
    m = M[f'hand_{side}']; s = bh.SIDES[side]
    Y, Z = m.to_3x3().col[1], m.to_3x3().col[2]
    T = -s * Y.cross(Z)
    return [m.translation + Y * a + T * t - Z * p for a, t, p in PALM_PTS]


def _turned(yaw, roll, pitch):
    """d and n (view terms, right hand) for the fingers pointing forward turned `yaw` inward and up `pitch`, the back of the hand
    outward turned `roll` down (0: the palm flat on the stack's end; 90: the palm up)."""
    y, r, p = (math.radians(v) for v in (yaw, roll, pitch))
    d = Vector((-math.sin(y) * math.cos(p), math.sin(p), math.cos(y) * math.cos(p)))
    out = Vector((math.cos(y), 0, math.sin(y)))
    up = d.cross(out); up = up if up.y > 0 else -up
    n = out * math.cos(r) - up * math.sin(r)
    return tuple(d), tuple(n)


def _grip_pose(v, size, n):
    yaw, roll, pitch, dx, dy, dz, opp, ct, *cf = v
    c = (bh.STACK_C[size][0], bh.STACK_C[size][1] - bh.STACK_DROP[size] * (n - 1), bh.STACK_C[size][2] + bh.STACK_PUSH[size] * (n - 1))
    d, nn = _turned(yaw, roll, pitch)
    palm = (c[0] + bh.SPAN[size] / 2 + dx, c[1] + dy, c[2] + dz)
    w = bh.wrist_under(palm, d, nn, 'R')
    return bh.pose(w, d=d, n=nn, curl=(ct, *cf), spread=0.08, thumb=opp), c


def _grip_boxes(size, n, c):
    R3 = Matrix((bh.U, bh.F, bh.U.cross(bh.F))).transposed()
    s0 = bh.mat4(R3, bh.V(*c)); t, w, a_ = GAME_BOOK[size]; half = Vector((t / 2, w / 2, a_ / 2))
    return [(s0 @ Matrix.Translation(Vector((t * k + t / 2, 0, 0))), half) for k in range(n)]


LO = [0, 25, -5, -0.010, -0.045, -0.045, 0.05, THUMB_C[0]] + [FINGER_C[0]] * 4
HI = [35, 68, 20, 0.022, 0.03, 0.000, 0.80, THUMB_C[1]] + [FINGER_C[1]] * 4


def _grip_cost(v, size, n, boxes=None, parts=False):
    p, c = _grip_pose(v, size, n)
    boxes = boxes or _grip_boxes(size, n, c)
    _SWIVEL_PREV.clear(); CLAMP_LOG.clear()
    M = solve(p, 'R')
    thick = GAME_BOOK[size][0] * n; base, top, end = c[1], c[1] + thick, c[0] + bh.SPAN[size] / 2
    q = {}
    pts = {f: digit_points(M, f, 'R') for f in DIGITS}
    tips = {f: M[f'{f}_03_R'].translation + M[f'{f}_03_R'].to_3x3().col[1] * bh.bone_len(f'{f}_03_R') for f in DIGITS}
    # the thumb's pad on the top cover (a stack too tall for it: on the end), pointing in over it
    tp = pts['thumb'][2]; r, u, f = bh.view(tp)
    reach_top = n == 1
    q['thumb'] = (abs(box_sd(tp, boxes) - 0.001) * 1000) ** 2 * 0.9
    if reach_top:
        q['thumb_on'] = (max(0, (top + 0.002 - u) * 1000) ** 2) * 1.2 + max(0, (r - (end - 0.014)) * 1000) ** 2 * 0.8
        td = M['thumb_03_R'].to_3x3().col[1]; tv = bh.view(td)
        q['thumb_flat'] = 60 * max(0, abs(tv[1]) - 0.35) ** 2 * 10
    # the fingers' ends under the bottom cover
    q['fingers'] = 0
    for k, fn in enumerate(('index', 'middle', 'ring', 'pinky')):
        fp = pts[fn][2]; r, u, f = bh.view(fp)
        q['fingers'] += (abs(box_sd(fp, boxes) - 0.001) * 1000) ** 2 * 0.25 + max(0, (u - (base - 0.001)) * 1000) ** 2 * 0.5 + max(0, (r - (end - 0.012)) * 1000) ** 2 * 0.15
    # nothing in the books; the palm's own edge against the end
    pp = palm_points(M, 'R')
    allp = [x for f_ in DIGITS for x in pts[f_]] + list(tips.values()) + pp
    q['in'] = sum(min(0.0, box_sd(x, boxes)) ** 2 for x in allp) * 1e6 * 6
    q['palm'] = (min(abs(box_sd(x, boxes)) for x in pp[:2] + pp[4:]) * 1000) ** 2 * 0.15
    # ease
    ct, cf = v[7], v[8:]
    q['ease'] = 160 * (ct - 0.40) ** 2 + 60 * (v[6] - 0.35) ** 2 + sum(120 * (x - 0.32) ** 2 for x in cf) + sum(900 * (a - b) ** 2 for a, b in zip(cf, cf[1:]))
    q['ease'] += 0.006 * (v[0] - 15) ** 2 + 0.004 * (v[1] - 40) ** 2 + 0.02 * v[2] ** 2
    if CLAMP_LOG: q['clamp'] = 4 * CLAMP_LOG['R'][0] ** 2 if 'R' in CLAMP_LOG else 0
    return q if parts else sum(q.values())


_GRIP = {}
COUNTS = (1, 2, 3, 4)


def _search(cost, start, lo, hi, rnd, rounds=30, keep=6):
    best = sorted((cost(v), v) for v in start)[:keep]; out = None; N = len(lo)
    for c0, v in best:
        step = [(b - a) * 0.15 for a, b in zip(lo, hi)]; v = list(v)
        for it in range(rounds):
            moved = False
            for i in rnd.sample(range(N), N):
                for sg in (1, -1):
                    w = list(v); w[i] = min(max(w[i] + sg * step[i], lo[i]), hi[i]); cw = cost(w)
                    if cw < c0 - 1e-6: c0, v, moved = cw, w, True; break
            for _ in range(12):                                     # a few mixed steps, for what only moves together
                w = [min(max(x + rnd.gauss(0, 0.7) * s, a), b) for x, s, a, b in zip(v, step, lo, hi)]; cw = cost(w)
                if cw < c0: c0, v, moved = cw, w, True
            if not moved: step = [s * 0.55 for s in step]
            if step[0] < (hi[0] - lo[0]) * 0.001: break
        if out is None or c0 < out[0]: out = (c0, v)
    return out


def grip_fit(size, n):
    """The stack rides the left hand, so a size's holds share ONE palm against the stack (its turn and place), found for one book and
    three at once; each count then has its own digits."""
    if (size, n) in _GRIP: return _GRIP[(size, n)]
    rnd = _rnd.Random(11)
    B = {k: _grip_boxes(size, k, _grip_pose([0] * 12, size, k)[1]) for k in COUNTS}
    # 6 for the palm, 6 digits for one book, 6 for three
    two = lambda v: _grip_cost(v[:12], size, 1, B[1]) * 1.5 + _grip_cost(v[:6] + v[12:], size, 3, B[3])
    lo, hi = LO + LO[6:], HI + HI[6:]
    start = [[rnd.uniform(a, b) for a, b in zip(lo, hi)] for _ in range(700)]
    mid = [0.35, 0.4, .3, .32, .34, .36]
    start += [[y, r, 5, -0.003, -0.012, -0.025] + mid + mid for y in (5, 15, 30) for r in (35, 48, 62)]
    c, v = _search(two, start, lo, hi, rnd)
    palm = v[:6]
    for k in COUNTS:
        cost = lambda w: _grip_cost(palm + list(w), size, k, B[k])
        ck, w = _search(cost, [v[6:12], v[12:], mid], LO[6:], HI[6:], rnd, keep=3)
        _GRIP[(size, k)] = palm + list(w)
        print('GRIP %s%d cost %.1f yaw %.0f roll %.0f pitch %.0f at (%.0f, %.0f, %.0f) mm opp %.2f thumb %.2f fingers %s | %s' % (
            size, k, ck, *palm[:3], *(x * 1000 for x in palm[3:]), w[0], w[1], ' '.join('%.2f' % x for x in w[2:]),
            ' '.join('%s %.1f' % kv for kv in _grip_cost(_GRIP[(size, k)], size, k, B[k], True).items())))
    return _GRIP[(size, n)]


def natural_hold(size, n):
    v = grip_fit(size, n)
    pR, c = _grip_pose(v, size, n)
    # the left hand: the mirror image about the stack's middle (which is c[0] off the view's)
    w = pR['w']
    return {'R': pR, 'L': bh.with_(pR, w=(w[0] - 2 * c[0], w[1], w[2]))}


bh.hold = natural_hold
# the socket rides the left hand: the stack where it lies in each hold
def stack_boxes(size, n, M):
    M1 = bh.solve_pose(natural_hold(size, 1)); R3 = Matrix((bh.U, bh.F, bh.U.cross(bh.F))).transposed()
    sock = M['hand_L'] @ M1['hand_L'].inverted() @ bh.mat4(R3, bh.V(*bh.STACK_C[size]))
    t, w, a_ = GAME_BOOK[size]; half = Vector((t / 2, w / 2, a_ / 2))
    return [(sock @ Matrix.Translation(Vector((t * k + t / 2, 0, 0))), half) for k in range(n)]


# ---------------------------------------------------------------------------- one hand, for things that aren't books
def _rod_sd(a, b, r):
    """signed distance to a round bar from a to b, radius r (flat ends count as round)."""
    ab = b - a; L = ab.dot(ab)
    return lambda p: (p - (a + ab * max(0.0, min(1.0, (p - a).dot(ab) / L)))).length - r


def _jar_sd(c, r, h):
    """signed distance to an upright jar: its foot's middle c, radius r, height h."""
    def f(p):
        q = p - c; a, b = math.hypot(q.x, q.y) - r, abs(q.z - h / 2) - h / 2
        return math.hypot(max(a, 0), max(b, 0)) + min(max(a, b), 0.0)
    return f


ONE = {  # the grip point (right, up, forward); lo and hi of: yaw, roll, pitch, palm dx, dy, dz (from the grip point), opposition, curls
    'thin': ((0.095, -0.115, 0.385), [0, -10, -15, -0.04, -0.14, -0.14, 0.1, 0.15, 0.22, 0.26, 0.34, 0.40], [60, 95, 75, 0.12, 0.03, 0.05, 0.8, 0.62, 0.62, 0.66, 0.70, 0.72]),
    'small': ((0.100, -0.150, 0.395), [0, 75, -5, -0.03, -0.06, -0.05, 0.05, 0.12, 0.12, 0.14, 0.16, 0.18], [50, 100, 25, 0.04, 0.00, 0.03, 0.6, 0.6, 0.60, 0.60, 0.60, 0.62]),
    'fist': ((0.105, -0.135, 0.385), [0, -5, -10, 0.01, -0.05, -0.05, 0.2, 0.2, 0.50, 0.55, 0.60, 0.62], [60, 35, 30, 0.08, 0.03, 0.02, 0.8, 0.62, 0.88, 0.90, 0.92, 0.94])}
_ONE = {}
# the pinched thing's own frame: which way it points out of the fingers (up, in and away), and its flat side, toward the eye
THIN_DIR = Vector((-0.42, 0.72, 0.55)).normalized()                    # (right, up, forward)
THIN_FACE = (Vector((-0.10, 0.45, -0.89)) - THIN_DIR * Vector((-0.10, 0.45, -0.89)).dot(THIN_DIR)).normalized()




PINCH = {'thin': (THIN_DIR, THIN_FACE)}          # kind: (which way the thing points, its face toward the eye)


def _one_pose(kind, v):
    g, *_ = ONE[kind]
    d, nn = _turned(*v[:3]); palm = tuple(a + b for a, b in zip(g, v[3:6]))
    return bh.pose(bh.wrist_under(palm, d, nn, 'R'), d=d, n=nn, curl=tuple(v[7:]), spread=0.10 if kind != 'small' else 0.25, thumb=v[6])


def _one_cost(kind, v, parts=False):
    g, *_ = ONE[kind]; G = bh.V(*g)
    p = _one_pose(kind, v); _SWIVEL_PREV.clear(); CLAMP_LOG.clear(); M = solve(p, 'R')
    pts = {f: digit_points(M, f, 'R') for f in DIGITS}; pp = palm_points(M, 'R'); q = {}
    mm2 = lambda x: (x * 1000) ** 2
    if kind in PINCH:
        # the thumb on its near side, the first two fingers behind: the pads 5 mm apart across it, at the grip point
        t, i, m = pts['thumb'][2], pts['index'][2], pts['middle'][2]
        fw, up = (bh.V(*x) for x in PINCH[kind])
        q['pinch'] = mm2((t - (G + up * 0.0025)).length) * 0.6 + mm2((i - (G - up * 0.0025)).length) * 0.5
        q['middle'] = mm2(max(0, (m - (G - up * 0.004)).length - 0.016)) * 0.4
        tz, iz = -M['thumb_03_R'].to_3x3().col[2], -M['index_03_R'].to_3x3().col[2]        # the pads' facings
        q['face'] = 60 * (1 + tz.dot(up)) ** 2 + 60 * (1 - iz.dot(up)) ** 2
        # room for the thing, and the thumb not lying along it (it would hide it)
        rod = _rod_sd(G + fw * 0.012, G + fw * 0.12, 0.004)
        q['in'] = sum(mm2(min(0, rod(x))) for f in DIGITS for x in pts[f]) * 4
        q['seen'] = 40 * max(0, M['thumb_03_R'].to_3x3().col[1].dot(fw) - 0.55) ** 2
        want = (0.35, 0.42, 0.48, 0.56, 0.60)
    elif kind == 'small':
        sd = _jar_sd(G, 0.036, 0.075)
        q['palm'] = mm2(sd(pp[0]) - 0.001) * 0.6 + mm2(sd(pp[1]) if sd(pp[1]) > 0.02 else 0) * 0.02 + mm2((pp[0] - G).xy.length) * 0.15
        q['round'] = sum(mm2(abs(sd(pts[f][2]) - 0.001)) for f in DIGITS) * 0.4
        q['in'] = sum(mm2(min(0, sd(x))) for x in [y for f in DIGITS for y in pts[f]] + pp) * 4
        want = (0.35, 0.30, 0.32, 0.36, 0.42)
    else:
        sd = _rod_sd(G - Vector((0, 0, .12)), G + Vector((0, 0, .12)), 0.015)
        q['palm'] = mm2(sd(pp[0]) - 0.001) * 0.5 + mm2(sd(pp[2]) - 0.004) * 0.1 + mm2((pp[0] - G).z) * 0.05
        q['round'] = sum(mm2(abs(sd(pts[f][k]) - 0.001)) for f in DIGITS[1:] for k in (1, 2)) * 0.3 + mm2(abs(sd(pts['thumb'][2]) - 0.001)) * 0.5
        q['in'] = sum(mm2(min(0, sd(x))) for x in [y for f in DIGITS for y in pts[f]] + pp) * 4
        want = (0.42, 0.68, 0.72, 0.76, 0.80)
    c = v[7:]
    q['ease'] = sum(90 * (a - b) ** 2 for a, b in zip(c, want)) + sum(500 * ((a - b) - (x - y)) ** 2 for a, b, x, y in zip(c[1:], c[2:], want[1:], want[2:])) + 50 * (v[6] - 0.45) ** 2
    q['ease'] += 0.01 * (v[0] - 20) ** 2 + 0.02 * v[2] ** 2
    if CLAMP_LOG: q['clamp'] = 3 * CLAMP_LOG['R'][0] ** 2 if 'R' in CLAMP_LOG else 0
    return q if parts else sum(q.values())


def one_hold(kind):
    """hold_thin, hold_small, hold_fist: the right hand; the left out of view, as with nothing held."""
    if kind not in _ONE:
        _, lo, hi = ONE[kind]; rnd = _rnd.Random(5)
        c, v = _search(lambda w: _one_cost(kind, w), [[rnd.uniform(a, b) for a, b in zip(lo, hi)] for _ in range(1200)], lo, hi, rnd, rounds=40, keep=8)
        _ONE[kind] = v
        print('ONE %s cost %.1f yaw %.0f roll %.0f pitch %.0f palm (%.0f, %.0f, %.0f) opp %.2f curls %s | %s' % (kind, c, *v[:3], *(x * 1000 for x in v[3:6]), v[6],
              ' '.join('%.2f' % x for x in v[7:]), ' '.join('%s %.1f' % kv for kv in _one_cost(kind, v, True).items())))
    return bh.P(_one_pose(kind, _ONE[kind]), bh.OUT)


# the letter, pinched by its lower edge. The sheet stays where it was before the eye; the hand comes to it (its thumb stood 30 mm
# off the paper)
_letter0 = bh.letter_hold
_LETTER = {}


def letter_hold():
    if not _LETTER:
        _SWIVEL_PREV.clear(); h = solve(_letter0()['R'], 'R')['hand_R']
        hY, hZ = h.to_3x3().col[1], h.to_3x3().col[2]
        mid = h.translation + hY * 0.12 - hZ * 0.050
        _LETTER['sheet'] = bh.mat4(bh.frame(-hY, -hZ), mid)             # SOCKET_Letter's place: the top of the writing up the view
        G = mid - hY * (bh.LETTER_SIZE[1] / 2 - 0.016) + hY.cross(hZ) * 0.018 * (1 if bh.view(hY.cross(hZ))[0] > 0 else -1)
        PINCH['letter'] = (Vector(bh.view(hY)), Vector(bh.view(-hZ)))
        _, lo, hi = ONE['thin']
        ONE['letter'] = (bh.view(G), lo, hi)
        _LETTER['L'] = _letter0()['L']
    return bh.P(one_hold('letter')['R'], _LETTER['L'])


bh.letter_hold = letter_hold


# ---------------------------------------------------------------------------- the two-handed grabs
# A book taken from the floor rides SOCKET_Stack from the grab, as in the hold: the hands meet it as the hold has them, so the
# digits are the hold's own, and each hand is turned about the book from how the old hold had it to how it has it now.
def _hold_digits(p, side):
    h = bh.hold('s', 1)[side]
    return bh.with_(p, curl=h['curl'], spread=h['spread'], thumb=h['thumb'])


def regrip(pL):
    """A left hand placed for the old hold (its palm flat on the book's end), placed for this one, the book staying where it was."""
    _SWIVEL_PREV.clear(); M = solve(pL, 'L')['hand_L'].copy()
    old = bh.solve_pose(_hold0('s', 1))['hand_L'].copy(); new = bh.solve_pose(bh.hold('s', 1))['hand_L'].copy()
    T = M @ old.inverted() @ new; m3 = T.to_3x3()
    s = bh.SIDES['L']
    d, n, w = (bh.view(x) for x in (m3.col[1], m3.col[2], T.translation))
    return bh.with_(pL, w=(w[0] * s, w[1], w[2]), d=(d[0] * s, d[1], d[2]), n=(n[0] * s, n[1], n[2]))


def pair_fit(key, pR, pL, size='s', n=1):
    return bh.P(_hold_digits(pR, 'R'), _hold_digits(pL, 'L'))


def hold_pair(pL, size='s'):
    """The right hand that goes with a left one on the same book, as in the hold."""
    MH = bh.solve_pose(bh.hold(size, 1))
    _SWIVEL_PREV.clear(); ML = solve(pL, 'L'); _SWIVEL_PREV.clear()
    T = ML['hand_L'] @ MH['hand_L'].inverted() @ MH['hand_R']; m3 = T.to_3x3()
    d, n, w = bh.view(m3.col[1]), bh.view(m3.col[2]), bh.view(T.translation)
    return bh.with_(bh.hold(size, 1)['R'], w=tuple(w), d=tuple(d), n=tuple(n), curl=pL['curl'], spread=pL['spread'], thumb=pL['thumb'])


bh.pair_fit, bh.hold_pair, bh.regrip, bh.one_hold = pair_fit, hold_pair, regrip, one_hold


def one_sockets(REST_M):
    """SOCKET_Thin, SOCKET_Small, SOCKET_Fist on hand_R: (name, the rest-pose matrix, what it holds). In the game's axes each
    has +Z toward the eye side, -Z the way a pinched thing points, +Y up (a pinched thing's flat face), +X the keeper's right."""
    out = []
    for kind, what in (('thin', 'a thin thing by its end: it runs along -Z, its flat face +Y'), ('small', 'a small thing on the palm: its foot here, +Y up'),
                       ('fist', 'a bar, neck or handle in the fist: it runs along +Y through here')):
        M = bh.solve_pose(one_hold(kind))['hand_R']
        fw, up = (bh.V(*x) for x in PINCH[kind]) if kind in PINCH else (bh.F, bh.U)
        W = bh.mat4(Matrix((fw.cross(up), fw, up)).transposed(), bh.V(*ONE[kind][0]))
        out.append(('SOCKET_' + kind.capitalize(), REST_M['hand_R'] @ M.inverted() @ W, what))
    return out
