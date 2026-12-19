# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Take the cut ends of a removed reading shelf off a themed bookcase.

SM_Bookcase_ReadingRoom_3's design had a pull-out reading shelf across its middle. Clearing the space for the books
(art/blender/scripts/fit_whole_bookcase.py) cut it through and left both its ends: a short board on each side, joined to the
inner frame and standing 40 cm out into the room. The design's source model isn't needed to mend it: each end is one beam
on the frame, so its faces go and the gap they leave in the frame's front edge is closed, with the wood of that same edge.
SM_Bookcase_Scriptorium_1 is the same with a writing desk: the two ends of its lid stand 27 cm out of the frame. They share
long faces with the frame, so their points are pressed back into the frame's front instead. SM_Bookcase_MusicRoom_3's two
open glass doors are pressed back the same way, into the posts they hang from.

The visual meshes change (LOD0 and LOD1), and a side collision box that reached out with a stub comes back to the frame's front.
The textures, the other collision boxes, the sockets (the shelf rows) and every other face are kept as they are, byte for byte.

    python art/tools/remove_case_stubs.py            # mends every case in CASES, in place
    python art/tools/remove_case_stubs.py --check    # exit 1 if a stub is still there
"""
import json
import os
import struct
import sys

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
MODELS = os.path.join(ROOT, 'project', 'assets', 'models')
# the piece: (the stubs' box in glTF metres: |x| range, height range), the frame edge's depth there, and where the caps' wood
# comes from: a face of the frame's front edge between |x| a and b, about that depth, nearest that height
OWL = ((0.395, 0.48), (0.62, 0.85), 0.388, (0.40, 0.45, 0.388, 0.74))
# Scriptorium_1: the ends of its writing desk's lid share long faces with the frame, so instead of coming off they are pressed
# back flat into the frame's front ('flat'), as the far model's spikes are
DESK = ((0.40, 0.62), (0.5, 1.05), 0.72, None, 'flat')
# MusicRoom_3: its two glass doors stand open, 0.5 m out, woven into the frame's own faces; their points are pressed back into the
# frame's posts, which hide them
MUSIC = ((0.48, 0.72), (0.2, 1.9), 0.47, None, 'flat')
CASES = {'SM_Bookcase_ReadingRoom_3': OWL, 'SM_Bookcase_ReadingRoom_3_Gallery': OWL, 'SM_Bookcase_ReadingRoom_3_Oversize': OWL,
         'SM_Bookcase_Scriptorium_1': DESK, 'SM_Bookcase_Scriptorium_1_Oversize': DESK,
         'SM_Bookcase_MusicRoom_3': MUSIC, 'SM_Bookcase_MusicRoom_3_Oversize': MUSIC}
TYPE = {5126: ('<f4', 4), 5123: ('<u2', 2), 5125: ('<u4', 4)}
COUNT = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}


def load(path):
    b = open(path, 'rb').read()
    n = struct.unpack('<I', b[12:16])[0]
    return json.loads(b[20:20 + n]), b[28 + n:28 + n + struct.unpack('<I', b[20 + n:24 + n])[0]]


def read(g, blob, i):
    a = g['accessors'][i]
    v = g['bufferViews'][a['bufferView']]
    t, s = TYPE[a['componentType']]
    c = COUNT[a['type']]
    assert v.get('byteStride', s * c) == s * c
    o = v.get('byteOffset', 0) + a.get('byteOffset', 0)
    return np.frombuffer(blob, t, a['count'] * c, o).reshape(a['count'], c).copy()


def save(path, g, blob, new):
    """The file again with the accessors in `new` (index: array) replaced; every other view's bytes as they were."""
    views = {g['accessors'][i]['bufferView']: i for i in new}
    out = b''
    for k, v in enumerate(g['bufferViews']):
        o = v.get('byteOffset', 0)
        data = blob[o:o + v['byteLength']]
        if k in views:
            i = views[k]
            a, arr = g['accessors'][i], new[i]
            data = arr.astype(TYPE[a['componentType']][0]).tobytes()
            a['count'] = len(arr)
            if 'min' in a:
                a['min'], a['max'] = [float(x) for x in arr.min(0)], [float(x) for x in arr.max(0)]
        out += b'\0' * (-len(out) % 4)
        v['byteOffset'], v['byteLength'] = len(out), len(data)
        out += data
    out += b'\0' * (-len(out) % 4)
    g['buffers'][0]['byteLength'] = len(out)
    js = json.dumps(g, separators=(',', ':')).encode()
    js += b' ' * (-len(js) % 4)
    with open(path, 'wb') as f:
        f.write(struct.pack('<4sII', b'glTF', 2, 28 + len(js) + len(out)) + struct.pack('<I4s', len(js), b'JSON') + js +
                struct.pack('<I4s', len(out), b'BIN\0') + out)


def stub_faces(P, tri, side, box, edge):
    """The faces that reach out past the frame's edge inside the box on one side."""
    (x0, x1), (z0, z1) = box
    v = P[tri]
    inside = ((v[..., 0] * side > x0) & (v[..., 0] * side < x1) & (v[..., 1] > z0) & (v[..., 1] < z1)).all(1)
    return inside & (v[..., 2].max(1) > edge + 0.02)


def loops_of(weld, tri):
    """The open edges the removed faces leave, as closed loops of welded corners, in the order the cap needs."""
    e = {}
    for t in weld[tri]:
        for a, b in ((t[0], t[1]), (t[1], t[2]), (t[2], t[0])):
            e[(a, b)] = e.get((a, b), 0) + 1
    border = {a: b for (a, b), n in e.items() if (b, a) not in e}
    out = []
    while border:
        a = next(iter(border))
        loop = [a]
        while border.get(loop[-1]) not in (None, a):
            loop.append(border[loop[-1]])
        for p in loop:
            border.pop(p, None)
        out.append(loop)
    return out


def ears(pts):
    """A flat polygon (n, 2), counter-clockwise, cut into triangles."""
    idx, out = list(range(len(pts))), []
    cross = lambda a, b, c: (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])
    while len(idx) > 3:
        for k in range(len(idx)):
            i, j, m = idx[k - 1], idx[k], idx[(k + 1) % len(idx)]
            if cross(pts[i], pts[j], pts[m]) <= 1e-12:
                continue
            if any(min(cross(pts[i], pts[j], pts[q]), cross(pts[j], pts[m], pts[q]), cross(pts[m], pts[i], pts[q])) > 0
                   for q in idx if q not in (i, j, m)):
                continue
            out.append((i, j, m))
            idx.pop(k)
            break
        else:                                   # (nearly flat slivers are left: any order closes them)
            out.append((idx[0], idx[1], idx[2]))
            idx.pop(1)
    return out + [tuple(idx)]


def fit_side_boxes(g, blob, new, P0, past):
    """Bring each side collision box that reaches out past `past` back to the front of what the near model (points P0) still has
    in front of it, so it covers the frame and no more. The boxes changed go into `new`; returns how many."""
    n = 0
    for m in g['meshes']:
        if not (m['name'].startswith('COL_') and m['name'].endswith(('_SideL', '_SideR'))):
            continue
        i = m['primitives'][0]['attributes']['POSITION']
        B = read(g, blob, i)
        lo, hi = B.min(0), B.max(0)
        sel = (P0[:, 0] >= lo[0] - 1e-4) & (P0[:, 0] <= hi[0] + 1e-4) & (P0[:, 1] >= lo[1]) & (P0[:, 1] <= hi[1])
        front = float(P0[sel, 2].max())
        if hi[2] > past and hi[2] > front + 0.005:
            B[B[:, 2] > hi[2] - 1e-4, 2] = front
            new[i] = B
            n += 1
            print(f'  {m["name"]}: front {hi[2]:.3f} -> {front:.3f}')
    return n


def mend(name, write):
    path = os.path.join(MODELS, name + '.glb')
    g, blob = load(path)
    box, edge, src = CASES[name][:2], CASES[name][2], CASES[name][3]
    flat = len(CASES[name]) > 4 and CASES[name][4] == 'flat'
    new, found = {}, 0
    for m in g['meshes']:
        if m['name'].startswith('COL_'):
            continue
        p = m['primitives'][0]
        ai = [p['attributes'][k] for k in ('POSITION', 'NORMAL', 'TEXCOORD_0')]
        P, N, U = (read(g, blob, i) for i in ai)
        tri = read(g, blob, p['indices']).reshape(-1, 3).astype(int)
        if m['name'].endswith('_LOD1') or flat:
            # the far model draws each board as one spike: its tip goes back to the frame
            tip = (np.abs(P[:, 0]) > box[0][0]) & (np.abs(P[:, 0]) < box[0][1]) & (P[:, 1] > box[1][0]) & (P[:, 1] < box[1][1]) & \
                  (P[:, 2] > (edge + 0.02 if flat else max(edge + 0.02, 0.5 if not name.endswith('_Gallery') else 0)))
            found += int(tip.sum())
            P[tip, 2] = edge
            new[ai[0]] = P
            continue
        _, weld = np.unique(np.round(P * 20000).astype(int), axis=0, return_inverse=True)
        weld = weld.reshape(-1)
        at = {w: i for i, w in enumerate(weld)}
        gone = np.zeros(len(tri), bool)
        caps = []
        for side in (-1, 1):
            f = stub_faces(P, tri, side, box, edge)
            found += int(f.sum())
            if not f.any():
                continue
            gone |= f
            # the wood for the caps: a face of the frame's front edge on this side, near the gap
            v = P[tri]
            c = v.mean(1)
            n = np.cross(v[:, 1] - v[:, 0], v[:, 2] - v[:, 0])
            ln = np.linalg.norm(n, axis=1)
            sa, sb, sz, sh = src
            front = ~f & (n[:, 2] > 0.9 * ln) & (ln > 1e-4) & (c[:, 0] * side > sa) & (c[:, 0] * side < sb) & (np.abs(c[:, 2] - sz) < 0.03)
            s = np.where(front)[0][np.argmin(np.abs(c[front, 1] - sh))]
            q, uv = P[tri[s]], U[tri[s]]
            M = np.linalg.lstsq(np.c_[q[:, :2], np.ones(3)], uv, rcond=None)[0]
            for loop in loops_of(weld, tri[f]):
                L = [at[w] for w in loop]
                pts = P[L]
                flat = pts[:, :2]
                area = 0.5 * np.sum(flat[:, 0] * np.roll(flat[:, 1], -1) - np.roll(flat[:, 0], -1) * flat[:, 1])
                order = range(len(L)) if area > 0 else range(len(L) - 1, -1, -1)
                L = [L[k] for k in order]
                caps.append((P[L], s, M, q))
        tri = tri[~gone]
        for pts, s, M, q in caps:
            # the cap's picture: the same stretch of the same edge, folded back and forth over that face's height
            z0, z1 = q[:, 1].min(), q[:, 1].max()
            lo, hi = z0 + 0.25 * (z1 - z0), z0 + 0.75 * (z1 - z0)
            t = (pts[:, 1] - pts[:, 1].min()) / max(1e-6, np.ptp(pts[:, 1]))
            xs = np.full(len(pts), q[:, 0].mean()) + (pts[:, 0] - pts[:, 0].mean()) * 0.3
            uv = np.c_[xs, lo + t * (hi - lo), np.ones(len(pts))] @ M
            k = len(P)
            T = np.array(ears(pts[:, :2])) + k
            P = np.r_[P, pts.astype('f4')]
            N = np.r_[N, np.tile(np.array([[0, 0, 1]], 'f4'), (len(pts), 1))]
            U = np.r_[U, uv.astype('f4')]
            tri = np.r_[tri, T]
        used = np.unique(tri)
        back = np.full(len(P), -1)
        back[used] = np.arange(len(used))
        for i, arr in zip(ai, (P, N, U)):
            new[i] = arr[used]
        new[p['indices']] = back[tri].reshape(-1, 1)
    lod0 = next(m for m in g['meshes'] if m['name'] == name)['primitives'][0]['attributes']['POSITION']
    found += fit_side_boxes(g, blob, new, new[lod0] if lod0 in new else read(g, blob, lod0), edge)
    print(f'{name}: {found} stub faces and points' + (' taken off' if found and write else ''))
    if found and write:
        save(path, g, blob, new)
    return found


if __name__ == '__main__':
    check = '--check' in sys.argv
    left = sum(mend(n, not check) for n in CASES)
    sys.exit(1 if check and left else 0)
