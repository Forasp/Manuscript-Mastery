# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""First-person hand, realistic (round 2; the director, 2026-12-04: "still too low quality ... webbed fingers ... more
realistic"). The right hand and forearm as a signed-distance field on a 0.35 mm grid, on the first-person rig's own
rest skeleton (work/fp_rig.blend), meshed through OpenVDB and Blender's Volume to Mesh.

Why a field: each finger is smooth-unioned with the palm alone (a real web at its base, a few millimetres deep), and
the fingers are only ever hard-unioned with one another, so they can never web together. Anatomy goes in as field
operations: finger pads, knuckle and joint swellings, dorsal tendons and two veins (smooth unions), joint creases and
the palm's three lines (smooth subtractions), nail plates standing proud with a fold behind them.

blender -b --python fp_hand_sdf.py -- <repo> <out.blend>        (FP_RES voxel size in m, default 0.00035)
Saves FP_Hand_R_hi (the sculpt, ~1M tris).
"""
import bpy, sys, os, math, json, time
import numpy as np
import openvdb
from mathutils import Vector, Matrix

a = sys.argv[sys.argv.index('--') + 1:]
REPO, OUT = a[0], a[1]
RES = float(os.environ.get('FP_RES', '0.00035'))
t0 = time.time()
bpy.ops.wm.open_mainfile(filepath=os.environ.get('FP_RIG') or os.path.join(REPO, 'art', 'trials', 'fp_arms', 'work', 'fp_rig.blend'))
rig = bpy.data.objects['SK_KeeperHands']
B = rig.data.bones
side = 'R'
V = lambda v: np.array(v[:], np.float64)


def bone(n):
    b = B[n]
    return V(b.head_local), V(b.tail_local), np.array(b.matrix_local.to_3x3())


# ------------------------------------------------------------------ field primitives (P: (N, 3))
def to_local(P, o, R):
    return (P - o) @ R                                    # R columns are the local axes


def round_cone(P, a, b, ra, rb, xaxis, flat=0.86):
    """Tapered capsule a->b, cross-section flattened on the local z (the back of the finger) by `flat`."""
    d = b - a; h = np.linalg.norm(d); y = d / h
    x = xaxis - y * xaxis.dot(y); x /= np.linalg.norm(x); z = np.cross(x, y)
    q = to_local(P, a, np.stack([x, y, z], 1))
    r2 = np.sqrt(q[:, 0] ** 2 + (q[:, 2] / flat) ** 2); qy = q[:, 1]
    bb = (ra - rb) / h; aa = math.sqrt(max(1e-9, 1 - bb * bb))
    k = -bb * r2 + aa * qy
    d0 = np.sqrt(r2 ** 2 + qy ** 2) - ra
    d1 = np.sqrt(r2 ** 2 + (qy - h) ** 2) - rb
    d2 = aa * r2 + bb * qy - ra
    return np.where(k < 0, d0, np.where(k > aa * h, d1, d2)) * flat


def ellipsoid(P, c, R, r):
    q = to_local(P, c, R) / r
    k0 = np.linalg.norm(q, axis=1); k1 = np.linalg.norm(q / r, axis=1)
    return k0 * (k0 - 1) / np.maximum(k1, 1e-9)


def tapered_box(P, c, R, w0, w1, hl, ht, rad):
    """A rounded box (half extents: across w(y) from w0 at -hl to w1 at +hl, along hl, thickness ht), radius rad."""
    q = to_local(P, c, R)
    t = np.clip((q[:, 1] + hl) / (2 * hl), 0, 1)
    w = w0 + (w1 - w0) * t
    dq = np.abs(q) - np.stack([w - rad, np.full_like(w, hl - rad), np.full_like(w, ht - rad)], 1)
    return np.linalg.norm(np.maximum(dq, 0), axis=1) + np.minimum(dq.max(1), 0) - rad


def smin(a, b, k):
    h = np.maximum(k - np.abs(a - b), 0) / k
    return np.minimum(a, b) - h * h * k * 0.25


def smax(a, b, k):
    return -smin(-a, -b, k)


def groove(P, pts, r):
    """A thin polyline tube (for creases and lines)."""
    d = np.full(len(P), 1e9)
    for p, q in zip(pts, pts[1:]):
        d = np.minimum(d, round_cone(P, p, q, r, r, np.array([0.0, 0.0, 1.0]) if abs((q - p)[2]) < 0.9 * np.linalg.norm(q - p) else np.array([1.0, 0.0, 0.0]), 1.0))
    return d


# ------------------------------------------------------------------ the hand's frame and sizes
W, Wt, HR = bone(f'hand_{side}')
fh, ft, FRm = bone(f'forearm_{side}')
UP = np.array([0.0, 0.0, 1.0])
kn = {f: V(B[f'{f}_01_{side}'].head_local) for f in ('index', 'middle', 'ring', 'pinky')}
across = kn['index'] - kn['pinky']; across /= np.linalg.norm(across)
along = np.cross(UP, across); along /= np.linalg.norm(along)
if along.dot(Wt - W) < 0: along = -along
PR = np.stack([across, along, UP], 1)                      # palm frame: across (to the index), along, up (the back)
R_FING = {'index': 0.0093, 'middle': 0.0096, 'ring': 0.0091, 'pinky': 0.0080}   # round 10: matched to the director's photo (was 12% wider)   # design ruling: more flesh (was 0.0088..)   # proximal phalanx radius (m)
TAPER = (1.0, 0.92, 0.84, 0.74)   # round 10: tapering to narrower tips, as in the photo                           # real fingers stay thick nearly to the tip                           # at the MCP, PIP, DIP joints and the tip
knuckle_mid = sum(kn.values()) / 4
palm_c = (W + knuckle_mid) / 2 - UP * 0.004
palm_len = np.linalg.norm((knuckle_mid - W) @ along) / 2


NAIL_LEN = {'index': 0.0110, 'middle': 0.0115, 'ring': 0.0108, 'pinky': 0.0092}


def nail_outline(P, d, h, t, R3, rb, nl, flat=0.86):
    """A nail flush with the skin, as real ones are: a fine groove round its sides and base (the free edge at the tip
    left as the skin's own curve), ending 2 mm short of the fingertip."""
    x, y = R3[:, 0], R3[:, 2] * 0 + (t - h) / np.linalg.norm(t - h)
    z = R3[:, 2]
    cy = rb - 0.002 - nl / 2                                # the nail's centre, past the bone's end (the tip's cap)
    pts = []
    for k in range(13):
        th = math.radians(-20 - 140 * k / 12)                # from the right side, round the base, to the left side
        px = rb * 0.72 * math.cos(th); py = cy + nl / 2 * math.sin(th)
        zz = flat * math.sqrt(max(0.0, rb * rb - px * px - max(0.0, py) ** 2))
        pts.append(t + x * px + y * py + z * zz)
    return smax(d, -groove(P, pts, 0.00032), 0.0004)


def tilt(R, deg):
    """R's frame turned about its own x (positive tips y toward z)."""
    c, s_ = math.cos(math.radians(deg)), math.sin(math.radians(deg))
    x, y, z = R[:, 0], R[:, 1], R[:, 2]
    return np.stack([x, y * c + z * s_, z * c - y * s_], 1)


def fingers_field(P, fn):
    r0 = R_FING[fn]
    d = np.full(len(P), 1e9)
    for j in range(3):
        h, t, R3 = bone(f'{fn}_0{j + 1}_{side}')
        x = R3[:, 0]; z = R3[:, 2]
        ra, rb = r0 * TAPER[j], r0 * TAPER[j + 1]
        seg = round_cone(P, h, t, ra, rb, x)
        L = np.linalg.norm(t - h); y = (t - h) / L
        Rl = np.stack([x, y, z], 1)
        pad = ellipsoid(P, h + y * L * 0.50 - z * ra * 0.22, Rl, np.array([ra * 0.78, L * 0.46, ra * 0.52]))   # the pad
        if os.environ.get('FP_PADS', '0') == '1': seg = smin(seg, pad, 0.004)   # off: pads made the fingers read as links
        if j > 0 and os.environ.get('FP_SWELL', '0') == '1':     # the joint swelling (PIP, DIP)
            seg = smin(seg, ellipsoid(P, h + z * ra * 0.10, Rl, np.array([ra * 0.92, ra * 0.7, ra * 0.88])), 0.005)   # a soft knuckle
        d = np.minimum(d, seg) if j else seg          # the bones meet at equal radii: a plain union, no ring at the joint
        if j > 0 and os.environ.get('FP_CREASES', '0') == '1':   # dorsal wrinkles over the joint, a palmar crease under it
            for off in (-0.0009, 0.0009):
                c = h + y * off + z * ra * 0.97
                d = smax(d, -groove(P, [c - x * ra * 0.42, c + x * ra * 0.42], 0.00020), 0.0004)
            c = h - z * ra * 0.92 + y * 0.0008
            d = smax(d, -groove(P, [c - x * ra * 0.8, c + x * ra * 0.8], 0.00045), 0.0006)
        if j == 2:                                          # the nail: a plate standing 0.25 mm proud, its fold behind
            # design ruling: the nail ends 1-3 mm short of the fingertip (the tip's round cap runs rb past the bone's end), its plate
            # tipped down 10 degrees to follow the tip's curve; the fold just behind it
            pass                                            # the nail is painted (fp_arms_build): flush, as real ones
    return d


def thumb_field(P):
    d = np.full(len(P), 1e9)
    tr = (0.0118, 0.0090, 0.0086, 0.0076)                  # a man's thumb tapering from the thenar to the tip (round 10)
    for j in range(3):
        h, t, R3 = bone(f'thumb_0{j + 1}_{side}')
        x = R3[:, 0]; z = R3[:, 2]
        seg = round_cone(P, h, t, tr[j], tr[j + 1], x, 0.88)
        L = np.linalg.norm(t - h); y = (t - h) / L; Rl = np.stack([x, y, z], 1)
        d = smin(d, seg, 0.004) if j else seg              # round 10: one smooth taper (the swellings read as balls)
        if j == 2:
            pass
        if j == 1 and os.environ.get('FP_THUMB_CREASES', '0') == '1':
            c = t + z * tr[2] * 0.95
            for off in (-0.0009, 0.0009):
                d = smax(d, -groove(P, [c + y * off - x * 0.0045, c + y * off + x * 0.0045], 0.0002), 0.0004)
    th, tt, tR = bone(f'thumb_01_{side}')
    Lt = np.linalg.norm(tt - th); yt = (tt - th) / Lt
    thenar = ellipsoid(P, th + yt * Lt * 0.54 - UP * 0.004 + (palm_c - th) * 0.20, tR, np.array([0.0145, 0.030, 0.0145]))   # (10e: its belly stood past the photo's straight thumb edge)   # (10b: higher, the metacarpal inside it; less at the wrist)   # round 10: ends at the wrist crease, not past it
    return smin(d, thenar, 0.028)                          # (round 10: 0.006 left a groove between thenar and palm)


def palm_field(P):
    """Four metacarpals, wrist to knuckle, smooth-unioned (a soft, arched palm, the back of the hand following the
    bones), the distal palm pad under the knuckles, the knuckles and faint extensor tendons on the back."""
    base = {'index': 0.0150, 'middle': 0.0050, 'ring': -0.0050, 'pinky': -0.0150}
    d = None
    for fn in kn:
        w = W + across * base[fn] * 0.55 + along * 0.006 - UP * 0.003   # (10e: 0.8 splayed the heel 2% wider than the photo's wrist)
        m = round_cone(P, w, kn[fn] - UP * 0.0004, 0.0104, R_FING[fn] * 0.98, across, 0.86)   # rounder: height, not width
        d = m if d is None else smin(d, m, 0.010)
    pad = ellipsoid(P, knuckle_mid - along * 0.012 - across * 0.001 - UP * 0.0045, PR, np.array([0.029, 0.013, 0.0068]))   # (round 10b: 0.038 wide jutted out past the pinky)
    d = smin(d, pad, 0.020)                                 # (10c: 0.014 left a ridge across the palm)
    # the director's references: on the palm side the palm runs on past the knuckles to the finger creases, about a third of
    # the way up the fingers; the fingers look long and thin without it
    fpad = ellipsoid(P, knuckle_mid + along * 0.012 + across * 0.005 - UP * 0.0058, PR, np.array([0.031, 0.022, 0.0064]))   # round 10: on to the webs
    d = smin(d, fpad, 0.010)
    for fn in kn:                                           # the MCP knuckles, on the back
        d = smin(d, ellipsoid(P, kn[fn] + UP * 0.0036, PR, np.array([R_FING[fn] * 0.83, R_FING[fn] * 0.77, R_FING[fn] * 0.65])), 0.0036)   # design ruling: knuckles 10% smaller
        w = W + across * base[fn] * 1.1                      # the extensor tendons, faint
        d = smin(d, round_cone(P, w + UP * 0.0078, kn[fn] + UP * 0.0068 - along * 0.008, 0.0010, 0.0012, across, 0.8), 0.005)
    # the director (2026-12-04): more meat on the back of the hand, between the knuckles and the wrist: a soft dorsal pad
    # (round 5's wide flat pad read as ironed: the director wants height, not width) a narrow raised dome along the middle
    d = smin(d, ellipsoid(P, palm_c + UP * 0.0050 + along * 0.008, PR, np.array([0.025, 0.027, 0.0088])), 0.008)
    # two veins on the back of the hand
    v0 = W + UP * 0.0090 + across * 0.004
    d = smin(d, groove(P, [v0, v0 + along * 0.022 + across * 0.006 - UP * 0.0006, kn['ring'] + UP * 0.006 - along * 0.018], 0.0006), 0.004)
    d = smin(d, groove(P, [v0 + across * 0.010, v0 + along * 0.02 + across * 0.014 - UP * 0.0005], 0.00055), 0.004)
    # round 10 (a palm reference photo): the palm's middle is a shallow hollow, not a valley between the thenar and the
    # hypothenar: a broad flat pad under it
    d = smin(d, ellipsoid(P, palm_c - UP * 0.0050 - along * 0.004 + across * 0.004, PR, np.array([0.026, 0.032, 0.0085])), 0.016)
    # round 10 (design ruling: the pinky side curved absurdly inward): the hand's pinky edge runs straight from the wrist to the
    # pinky knuckle, the hypothenar a long soft pad along it
    # (10d, design ruling: a lump on the pinky side below the knuckle, where three overlapping shapes met; the pinky's base was
    # as wide as the palm edge) one straight edge from the wrist to just below the pinky knuckle, and the hypothenar
    # pad set inward of it so it fills the palm side without pushing the edge out
    e0 = W - across * 0.017 + along * 0.032 - UP * 0.003; e1 = kn['pinky'] - across * 0.001 - along * 0.010 - UP * 0.002
    d = smin(d, round_cone(P, e0, e1, 0.0118, 0.0090, UP, 1.0), 0.012)   # (10e: circle 3, fuller low)
    d = smin(d, ellipsoid(P, W + (kn['pinky'] - W) * 0.52 - UP * 0.005 + across * 0.004, PR, np.array([0.0120, 0.026, 0.0110])), 0.010)
    # (10e: the photo's pinky edge flares gently out at the pinky's base, up to its crease) a long soft pad, smooth-joined
    ph_, pt_, _ = bone(f'pinky_01_{side}')
    d = smin(d, ellipsoid(P, ph_ + (pt_ - ph_) * 0.10 - across * 0.0025 - UP * 0.002, PR, np.array([0.0095, 0.020, 0.0080])), 0.012)   # (10e: the director's circle 1, the pinky's base 2-3 mm further out)
    # the wrist and forearm (wider across than deep), the ulnar head as a bump on the pinky side
    # (its rounded end, 1 cm short of the wrist and 1.9 cm deep, poked up as a knob on the back of the wrist: a real
    # wrist is about 6 cm across but only 4 deep, so the end is flatter and reaches the wrist)
    # (probed: the knob on the back of the wrist was this tube's top, standing ~1 cm above the hand's back where the
    # rest pose bends the wrist; its wrist end now sits lower, so its top runs into the back of the hand)
    d = smin(d, round_cone(P, fh + (ft - fh) * 0.5, ft - (ft - fh) / np.linalg.norm(ft - fh) * 0.004 - UP * 0.0075, 0.036, 0.0215, FRm[:, 0], 0.66), 0.014)   # (10e: circle 4, the wrist crease 2% too wide each side)
    return d


def palm_lines(P, d):
    """The palm's three lines and a wrist crease, carved."""
    pl = lambda u, v: palm_c + across * u + along * v - UP * 0.0124
    heart = [pl(-0.036, 0.020), pl(-0.012, 0.024), pl(0.010, 0.026), pl(0.024, 0.032)]
    head = [pl(0.034, 0.016), pl(0.012, 0.010), pl(-0.012, 0.004), pl(-0.030, -0.004)]
    life = [pl(0.034, 0.014), pl(0.026, 0.002), pl(0.020, -0.012), pl(0.018, -0.026), pl(0.014, -0.040)]
    for line, r in ((heart, 0.0007), (head, 0.00065), (life, 0.00075)):
        d = smax(d, -groove(P, line, r), 0.0009)
    wc = [W - along * 0.006 - UP * 0.010 + across * u for u in (-0.018, 0.0, 0.018)]
    return smax(d, -groove(P, wc, 0.0005), 0.0007)


def hand_field(P):
    palm = palm_field(P)
    d = smin(palm, thumb_field(P), 0.007)
    for fn in kn:                                           # each finger webbed to the palm, never to its neighbour
        d = np.minimum(d, smin(palm, fingers_field(P, fn), 0.0060))
    # the webs between the finger bases (a third up the first phalanx, palm side lower), and the thumb's deep web
    names = ['index', 'middle', 'ring', 'pinky']
    for f1, f2 in zip(names, names[1:]):
        h1, t1, _ = bone(f'{f1}_01_{side}'); h2, t2, _ = bone(f'{f2}_01_{side}')
        fr = 0.22 if f2 == 'pinky' else 0.42                 # round 10: webs ~2 cm past the knuckles, the pinky's lower
        a1 = h1 + (t1 - h1) * fr; a2 = h2 + (t2 - h2) * fr
        c = (a1 + a2) / 2 - UP * 0.0025
        ax = (a2 - a1) / np.linalg.norm(a2 - a1); al = np.cross(UP, ax); al /= np.linalg.norm(al)
        if al.dot(along) < 0: al = -al
        d = smin(d, ellipsoid(P, c - al * 0.002, np.stack([ax, al, UP], 1), np.array([np.linalg.norm(a2 - a1) * 0.5, 0.0085, 0.0048])), 0.004)
    # design ruling: a deep hollow on the back between the thumb and the index bone, down to the wrist. On a real hand the first
    # dorsal interosseous fills it (a bulge when the thumb is in), with soft flesh over the thumb side of the wrist
    t1h_, t1t_, _ = bone(f'thumb_01_{side}')
    im = W + (kn['index'] - W) * 0.50                        # the index metacarpal's middle
    c1 = (t1t_ * 0.45 + im * 0.55) + UP * 0.0045
    ax1 = (kn['index'] - t1h_); ax1 /= np.linalg.norm(ax1)
    up1 = UP - ax1 * UP.dot(ax1); up1 /= np.linalg.norm(up1); sd1 = np.cross(ax1, up1)
    d = smin(d, ellipsoid(P, c1, np.stack([sd1, ax1, up1], 1), np.array([0.0125, 0.024, 0.0115])), 0.010)
    # the thumb's web: flesh from the thumb's first bone to the index knuckle, in the plane they span
    t1h, t1t, _ = bone(f'thumb_01_{side}')
    wa = t1t; wb = kn['index'] - along * 0.006
    ax = (wb - wa) / np.linalg.norm(wb - wa)
    nrm = np.cross(t1t - t1h, wb - t1h); nrm /= np.linalg.norm(nrm)
    yv = np.cross(nrm, ax)
    if yv.dot(W - kn['index']) < 0: yv = -yv
    d = smin(d, ellipsoid(P, (wa + wb) / 2 + yv * 0.006, np.stack([ax, yv, nrm], 1),
                          np.array([np.linalg.norm(wb - wa) * 0.5, 0.012, 0.0085])), 0.008)
    d = d - float(os.environ.get('FP_FAT', '0.0007'))       # a thin fat layer over everything (softens the bones)
    return d                                               # palm lines: painted, not carved


# ------------------------------------------------------------------ evaluate on the grid (z slabs), mesh through OpenVDB
pts = [V(B[n].head_local) for n in B.keys() if n.endswith('_' + side) and not n.startswith(('upperarm', 'forearm'))]
pts += [V(B[n].tail_local) for n in B.keys() if n.endswith('_' + side) and not n.startswith(('upperarm', 'forearm'))]
pts += [fh + (ft - fh) * 0.5]
lo = np.min(pts, 0) - 0.036; hi = np.max(pts, 0) + 0.016
n = np.ceil((hi - lo) / RES).astype(int)
out = {'grid': n.tolist(), 'res': RES}
vol = np.zeros(n, np.float32)
xs = lo[0] + np.arange(n[0]) * RES; ys = lo[1] + np.arange(n[1]) * RES
X, Y = np.meshgrid(xs, ys, indexing='ij')
for k in range(n[2]):
    P = np.stack([X.ravel(), Y.ravel(), np.full(X.size, lo[2] + k * RES)], 1)
    # skip slabs far from everything quickly: a coarse bound by the palm/forearm/fingers boxes is the grid itself
    vol[:, :, k] = (-hand_field(P)).reshape(n[0], n[1]).astype(np.float32)
out['field_secs'] = round(time.time() - t0, 1)
g = openvdb.FloatGrid()
g.copyFromArray(vol)
g.transform = openvdb.createLinearTransform(voxelSize=RES)
g.name = 'density'
vdb = os.path.join(os.path.dirname(OUT), 'fp_hand_R.vdb')
openvdb.write(vdb, grids=[g])
bpy.ops.object.volume_import(filepath=vdb, align='WORLD', location=(0, 0, 0))
vo = bpy.context.view_layer.objects.active
vo.location = Vector(lo.tolist())
me = bpy.data.meshes.new('FP_Hand_R_hi'); ob = bpy.data.objects.new('FP_Hand_R_hi', me)
bpy.context.scene.collection.objects.link(ob)
md = ob.modifiers.new('v2m', 'VOLUME_TO_MESH'); md.object = vo; md.threshold = 1e-6; md.resolution_mode = 'GRID'; md.use_smooth_shade = True
for o in bpy.context.scene.objects: o.select_set(False)
bpy.context.view_layer.objects.active = ob; ob.select_set(True)
bpy.ops.object.modifier_apply(modifier='v2m')
bpy.data.objects.remove(vo)
bpy.ops.object.mode_set(mode='EDIT'); bpy.ops.mesh.select_all(action='SELECT')        # the mesher's normals point in
bpy.ops.mesh.normals_make_consistent(inside=False); bpy.ops.object.mode_set(mode='OBJECT')
out['hi_tris'] = sum(len(p.vertices) - 2 for p in me.polygons)
out['secs'] = round(time.time() - t0, 1)
bpy.ops.wm.save_as_mainfile(filepath=OUT)
print('JSON:' + json.dumps(out))
