# SPDX-License-Identifier: MIT
# SPDX-FileCopyrightText: 2026 Forasp
"""Lift coplanar overlapping faces apart in a glb (lead, 2026-11-28: z-fighting). A kit mesh built from boxes
modelled through each other has faces that lie in one plane, face the same way and overlap: in the engine they
flicker. In each such plane (check_zfight.fights' grouping), the overlapping parts (triangles joined by shared
vertices) are ordered by area and coloured so no two that overlap share a level; level k moves k x LIFT out along
the plane's normal (the largest stays put, so the silhouette does not move). A plane needing more than MAXLEV
levels (a stair's stacked step sides) is left and reported: fix that mesh at its source.

    python art/tools/fix_zfight_glb.py <glb> ...        # in place; prints what it lifted
mm_common.export_glb runs process() on every export.
"""
import json
import os
import struct
import sys
from collections import defaultdict

import numpy as np

LIFT = 0.0012
MAXLEV = 4
RES = 0.004
CT = {5126: np.float32, 5125: np.uint32, 5123: np.uint16, 5121: np.uint8}
NC = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}


def _raster(q, size):
    m = np.zeros((size[1], size[0]), bool)
    x0, y0 = np.floor(q.min(0)).astype(int)
    x1, y1 = np.ceil(q.max(0)).astype(int)
    ys, xs = np.mgrid[y0:y1 + 1, x0:x1 + 1]
    px, py = xs + 0.5, ys + 0.5
    (ax, ay), (bx, by), (cx, cy) = q

    def edge(x0_, y0_, x1_, y1_):
        return (x1_ - x0_) * (py - y0_) - (y1_ - y0_) * (px - x0_)
    e0, e1, e2 = edge(ax, ay, bx, by), edge(bx, by, cx, cy), edge(cx, cy, ax, ay)
    inside = ((e0 >= 0.3) & (e1 >= 0.3) & (e2 >= 0.3)) | ((e0 <= -0.3) & (e1 <= -0.3) & (e2 <= -0.3))
    m[ys[inside], xs[inside]] = True
    return m


def process(path, verbose=False):
    data = bytearray(open(path, 'rb').read())
    n = struct.unpack_from('<I', data, 12)[0]
    g = json.loads(bytes(data[20:20 + n]))
    binoff = 20 + n + 8

    def view(i):
        a = g['accessors'][i]
        bv = g['bufferViews'][a['bufferView']]
        off = binoff + bv.get('byteOffset', 0) + a.get('byteOffset', 0)
        dt, nc = CT[a['componentType']], NC[a['type']]
        stride = bv.get('byteStride') or np.dtype(dt).itemsize * nc
        return off, stride, dt, nc, a['count']

    def read(i):
        off, stride, dt, nc, cnt = view(i)
        raw = np.frombuffer(bytes(data[off:off + stride * cnt]), np.uint8).reshape(cnt, stride)
        return raw[:, :np.dtype(dt).itemsize * nc].copy().view(dt).reshape(cnt, nc)

    prims = []                                   # (accessor of POSITION, positions (local + node translation), tris)
    for node in g.get('nodes', []):
        if 'mesh' not in node or node.get('name', '').startswith(('COL_', 'SOCKET_')):
            continue
        if node.get('rotation') or node.get('scale'):
            continue
        t = np.array(node.get('translation', [0, 0, 0]), np.float64)
        for prim in g['meshes'][node['mesh']]['primitives']:
            pa = prim['attributes']['POSITION']
            P = read(pa).astype(np.float64)
            I = read(prim['indices']).reshape(-1, 3).astype(np.int64) if 'indices' in prim else np.arange(len(P)).reshape(-1, 3)
            prims.append([pa, P, I, t])
    if not prims:
        return 0
    # every triangle: (prim, tri index)
    groups = defaultdict(list)
    for pi, (pa, P, I, t) in enumerate(prims):
        W = P + t
        a, b, c = W[I[:, 0]], W[I[:, 1]], W[I[:, 2]]
        nrm = np.cross(b - a, c - a)
        ln = np.linalg.norm(nrm, axis=1)
        for k in np.nonzero(ln > 1e-9)[0]:
            nn = nrm[k] / ln[k]
            d = float(nn @ a[k])
            groups[(tuple(np.round(nn / 0.02).astype(int)), int(round(d / 0.0004)))].append((pi, int(k), nn))
    moved = {}                                   # (prim, vertex) -> offset vector
    lifted, unresolved = 0, []
    for key, tris in groups.items():
        if len(tris) < 2:
            continue
        # parts: triangles joined by shared vertices (within a primitive)
        parent = list(range(len(tris)))

        def find(x):
            while parent[x] != x:
                parent[x] = parent[parent[x]]
                x = parent[x]
            return x
        owner = {}
        for j, (pi, k, _) in enumerate(tris):
            for v in prims[pi][2][k]:
                kv = (pi, int(v))
                if kv in owner:
                    parent[find(j)] = find(owner[kv])
                else:
                    owner[kv] = j
        parts = defaultdict(list)
        for j in range(len(tris)):
            parts[find(j)].append(j)
        if len(parts) < 2:
            continue
        nn = tris[0][2]
        u = np.cross(nn, [0, 0, 1] if abs(nn[2]) < 0.9 else [1, 0, 0]); u /= np.linalg.norm(u)
        v = np.cross(nn, u)
        tri2d = {}
        for j, (pi, k, _) in enumerate(tris):
            pa, P, I, t = prims[pi]
            W = P[I[k]] + t
            tri2d[j] = np.stack([W @ u, W @ v], 1)
        allp = np.concatenate(list(tri2d.values()))
        lo = allp.min(0)
        size = np.ceil((allp.max(0) - lo) / RES).astype(int) + 2
        if size[0] * size[1] > 4e6:
            continue
        masks = {}
        for r, js in parts.items():
            m = np.zeros((size[1], size[0]), bool)
            for j in js:
                m |= _raster((tri2d[j] - lo) / RES, size)
            masks[r] = m
        order = sorted(masks, key=lambda r: -masks[r].sum())
        over = {r: set() for r in order}
        for i_, r1 in enumerate(order):
            for r2 in order[i_ + 1:]:
                if (masks[r1] & masks[r2]).sum() * RES * RES > 1e-4:          # 1 cm2
                    over[r1].add(r2); over[r2].add(r1)
        if not any(over.values()):
            continue
        level = {}
        for r in order:
            used = {level[o] for o in over[r] if o in level}
            L = 0
            while L in used:
                L += 1
            level[r] = L
        if max(level.values()) > MAXLEV:
            unresolved.append((key, max(level.values())))
            continue
        for r, L in level.items():
            if not L:
                continue
            for j in parts[r]:
                pi, k, _ = tris[j]
                for vtx in prims[pi][2][k]:
                    moved[(pi, int(vtx))] = nn * (LIFT * L)
            lifted += 1
    if moved:
        for pi, (pa, P, I, t) in enumerate(prims):
            idx = [vk for (p_, vk) in moved if p_ == pi]
            if not idx:
                continue
            Q = P.copy()
            for vk in idx:
                Q[vk] += moved[(pi, vk)]
            off, stride, dt, nc, cnt = view(pa)
            Qf = Q.astype(np.float32)
            for vk in idx:
                data[off + stride * vk: off + stride * vk + 12] = Qf[vk].tobytes()
            acc = g['accessors'][pa]
            acc['min'] = [float(x) for x in Qf.min(0)]
            acc['max'] = [float(x) for x in Qf.max(0)]
        js = json.dumps(g, separators=(',', ':')).encode('utf-8')
        js += b' ' * ((4 - len(js) % 4) % 4)
        out = bytearray(data[:12]) + struct.pack('<I', len(js)) + b'JSON' + js + data[20 + n:]
        struct.pack_into('<I', out, 8, len(out))
        open(path, 'wb').write(bytes(out))
    if verbose or unresolved:
        print(f'{os.path.basename(path)}: {lifted} part(s) lifted' +
              (f'; {len(unresolved)} plane(s) need more than {MAXLEV} levels (fix at the source)' if unresolved else ''))
    return lifted


if __name__ == '__main__':
    for p in sys.argv[1:]:
        process(p, verbose=True)
