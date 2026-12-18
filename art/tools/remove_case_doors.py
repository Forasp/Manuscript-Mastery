# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Take the open door leaves off themed bookcases whose doors stand out into the room.

Some cases were modelled with a door swung wide open: SM_Bookcase_ChronicleStacks_3's lattice door stands 0.7 m out, the
two glass doors of SM_Bookcase_LensRoom_3 0.5 m. A door left open looks like a mistake and is in the way, and a closed one
would hide the books, so the leaves go and the frame stays.

- 'part': the door is a piece of its own; every face of a piece lying wholly past `cut` (its depth from the back, in glTF
  metres) goes.
- 'cut': the door is joined to the frame at its hinge; every face lying wholly past `cut`, more than `x` to the side of the
  middle and between the heights `y`, goes, and the openings this leaves at the hinge are closed with faces of their own.

The near (LOD0) and far (LOD1) models both change. The side collision boxes are brought back to the frame's own front, and
still cover it. Textures, the shelf rows (sockets) and every other face stay as they were.

    python art/tools/remove_case_doors.py            # takes the doors off, in place
    python art/tools/remove_case_doors.py --check    # exit 1 if a door is still there
"""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import remove_case_stubs as S  # noqa: E402

CHRONICLE = ('part', 0.68, 0.0, (0.0, 2.4))
LENS = ('cut', 0.55, 0.45, (0.3, 2.0))
CASES = {'SM_Bookcase_ChronicleStacks_3': CHRONICLE, 'SM_Bookcase_ChronicleStacks_3_Oversize': CHRONICLE,
         'SM_Bookcase_LensRoom_3': LENS, 'SM_Bookcase_LensRoom_3_Oversize': LENS}


def weld_of(P):
    _, w = np.unique(np.round(P * 20000).astype(int), axis=0, return_inverse=True)
    return w.reshape(-1)


def parts(weld, tri):
    """A label per face: faces sharing a welded corner are one piece (labels spread to a fixed point)."""
    W = weld[tri]
    lab = np.arange(weld.max() + 1)
    while True:
        f = lab[W].min(1)
        nxt = lab.copy()
        for k in range(3):
            np.minimum.at(nxt, W[:, k], f)
        nxt = nxt[nxt]
        if np.array_equal(nxt, lab):
            return lab[W[:, 0]]
        lab = nxt


def door_faces(P, tri, rule):
    kind, cut, x, (y0, y1) = rule
    v = P[tri]
    past = (v[..., 2] > cut).all(1)
    if kind == 'part':
        lab = parts(weld_of(P), tri)
        keep = np.unique(lab[~past])
        return ~np.isin(lab, keep)
    c = v.mean(1)
    return past & (np.abs(c[:, 0]) > x) & (c[:, 1] > y0) & (c[:, 1] < y1)


def hinge_loops(weld, tri, gone):
    """The openings left in the kept faces: edges a removed face shares with a kept one, chained into closed loops. A chain that
    doesn't close (a corner where more than two such edges meet) is left open rather than guessed at."""
    def edges(faces):
        out = set()
        for t in weld[faces]:
            out |= {(t[0], t[1]), (t[1], t[2]), (t[2], t[0])}
        return out
    kept = edges(tri[~gone])
    nxt = {}
    for a, b in edges(tri[gone]):
        if (b, a) in kept:
            nxt.setdefault(a, []).append(b)
    loops, seen = [], set()
    for start in list(nxt):
        if start in seen or len(nxt[start]) != 1:
            continue
        loop, a = [start], nxt[start][0]
        while a != start and a not in seen and len(nxt.get(a, [])) == 1 and len(loop) < 10000:
            loop.append(a)
            a = nxt[a][0]
        seen.update(loop)
        if a == start and len(loop) >= 3:
            loops.append(loop)
    return loops


def cap(P, N, U, tri, gone):
    """Close the openings the removed faces leave: one fan of faces a loop, laid flat on the loop's own best plane."""
    weld = weld_of(P)
    at = {w: i for i, w in enumerate(weld)}
    new = []
    for loop in hinge_loops(weld, tri, gone):
        L = [at[w] for w in loop]
        if len(L) < 3:
            continue
        pts = P[L].astype(float)
        c = pts.mean(0)
        _, _, vt = np.linalg.svd(pts - c)
        flat = (pts - c) @ vt[:2].T
        area = 0.5 * np.sum(flat[:, 0] * np.roll(flat[:, 1], -1) - np.roll(flat[:, 0], -1) * flat[:, 1])
        if area < 0:
            L, flat = L[::-1], flat[::-1]
        n = vt[2] if np.dot(np.cross(pts[1] - pts[0], pts[2] - pts[0]), vt[2]) >= 0 else -vt[2]
        k = len(P)
        P = np.r_[P, P[L]]
        N = np.r_[N, np.tile(n.astype('f4'), (len(L), 1))]
        U = np.r_[U, U[L]]
        new.append(np.array(S.ears(flat)) + k)
    return P, N, U, np.r_[tri[~gone], *new] if new else tri[~gone]


def mend(name, write):
    path = os.path.join(S.MODELS, name + '.glb')
    g, blob = S.load(path)
    rule = CASES[name]
    new, found, lod0 = {}, 0, None
    for m in g['meshes']:
        if m['name'].startswith('COL_'):
            continue
        p = m['primitives'][0]
        ai = [p['attributes'][k] for k in ('POSITION', 'NORMAL', 'TEXCOORD_0')]
        P, N, U = (S.read(g, blob, i) for i in ai)
        tri = S.read(g, blob, p['indices']).reshape(-1, 3).astype(int)
        gone = door_faces(P, tri, rule)
        found += int(gone.sum())
        if not gone.any():
            if not m['name'].endswith('_LOD1'):
                lod0 = P
            continue
        if rule[0] == 'cut' and not m['name'].endswith('_LOD1'):
            P, N, U, tri = cap(P, N, U, tri, gone)
        else:
            tri = tri[~gone]
        used = np.unique(tri)
        back = np.full(len(P), -1)
        back[used] = np.arange(len(used))
        for i, arr in zip(ai, (P, N, U)):
            new[i] = arr[used]
        new[p['indices']] = back[tri].reshape(-1, 1)
        if not m['name'].endswith('_LOD1'):
            lod0 = P[used]
    # the side boxes: their front comes back to the frame's own
    found += S.fit_side_boxes(g, blob, new, lod0, rule[1])
    print(f'{name}: {found} door faces and boxes' + (' mended' if found and write else ''))
    if found and write:
        S.save(path, g, blob, new)
    return found


if __name__ == '__main__':
    check = '--check' in sys.argv
    left = sum(mend(n, not check) for n in CASES)
    sys.exit(1 if check and left else 0)
