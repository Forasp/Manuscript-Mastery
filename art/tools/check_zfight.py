"""Z-fighting in a kit mesh: faces that lie in one plane, face the same way and overlap (two parts modelled through
each other, a panel laid on a panel). Each glb's drawn triangles (not COL_ / SOCKET_) are grouped by plane (normal
to 0.02, offset to 0.4 mm, same facing), and each group is rasterised at 4 mm in its plane: a cell covered twice is
a fight. Reports the overlapping area per mesh and plane.

    python art/tools/check_zfight.py [mesh ...]          # default: every mesh a layout places
"""
import glob
import json
import os
import struct
import sys
from collections import defaultdict

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
MODELS = os.path.join(ROOT, 'project', 'assets', 'models')
CT = {5126: np.float32, 5125: np.uint32, 5123: np.uint16, 5121: np.uint8}
NC = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}
RES = 0.004


def load(path):
    data = open(path, 'rb').read()
    n = struct.unpack_from('<I', data, 12)[0]
    g = json.loads(data[20:20 + n])
    binoff = 20 + n + 8

    def acc(i):
        a = g['accessors'][i]
        bv = g['bufferViews'][a['bufferView']]
        off = binoff + bv.get('byteOffset', 0) + a.get('byteOffset', 0)
        dt, nc = CT[a['componentType']], NC[a['type']]
        stride = bv.get('byteStride')
        if stride and stride != np.dtype(dt).itemsize * nc:
            raw = np.frombuffer(data, np.uint8, count=stride * a['count'], offset=off).reshape(a['count'], stride)
            return raw[:, :np.dtype(dt).itemsize * nc].copy().view(dt).reshape(a['count'], nc)
        return np.frombuffer(data, dt, count=a['count'] * nc, offset=off).reshape(a['count'], nc)
    tris = []
    for node in g.get('nodes', []):
        if 'mesh' not in node or node.get('name', '').startswith(('COL_', 'SOCKET_')):
            continue
        t = np.array(node.get('translation', [0, 0, 0]), np.float64)
        for prim in g['meshes'][node['mesh']]['primitives']:
            P = acc(prim['attributes']['POSITION']).astype(np.float64) + t
            I = acc(prim['indices']).reshape(-1, 3) if 'indices' in prim else np.arange(len(P)).reshape(-1, 3)
            tris.append(P[I])
    return np.concatenate(tris) if tris else np.zeros((0, 3, 3))


def fights(tris):
    a, b, c = tris[:, 0], tris[:, 1], tris[:, 2]
    nrm = np.cross(b - a, c - a)
    ln = np.linalg.norm(nrm, axis=1)
    ok = ln > 1e-9
    tris, nrm, ln = tris[ok], nrm[ok], ln[ok]
    nrm = nrm / ln[:, None]
    d = np.einsum('ij,ij->i', nrm, tris[:, 0])
    groups = defaultdict(list)
    for k in range(len(tris)):
        key = (tuple(np.round(nrm[k] / 0.02).astype(int)), int(round(d[k] / 0.0004)))
        groups[key].append(k)
    out = []
    for key, ks in groups.items():
        if len(ks) < 2:
            continue
        n = nrm[ks[0]]
        u = np.cross(n, [0, 0, 1] if abs(n[2]) < 0.9 else [1, 0, 0]); u /= np.linalg.norm(u)
        v = np.cross(n, u)
        pts = [np.stack([tris[k] @ u, tris[k] @ v], 1) for k in ks]
        allp = np.concatenate(pts)
        lo = allp.min(0)
        size = np.ceil((allp.max(0) - lo) / RES).astype(int) + 2
        if size[0] * size[1] > 4e6:
            continue
        cov = np.zeros((size[1], size[0]), np.uint8)
        for p in pts:
            q = (p - lo) / RES
            x0, y0 = np.floor(q.min(0)).astype(int)
            x1, y1 = np.ceil(q.max(0)).astype(int)
            ys, xs = np.mgrid[y0:y1 + 1, x0:x1 + 1]
            px, py = xs + 0.5, ys + 0.5
            (ax, ay), (bx, by), (cx, cy) = q
            def edge(x0_, y0_, x1_, y1_):
                return (x1_ - x0_) * (py - y0_) - (y1_ - y0_) * (px - x0_)
            e0, e1, e2 = edge(ax, ay, bx, by), edge(bx, by, cx, cy), edge(cx, cy, ax, ay)
            inside = ((e0 >= 0.3) & (e1 >= 0.3) & (e2 >= 0.3)) | ((e0 <= -0.3) & (e1 <= -0.3) & (e2 <= -0.3))
            cov[ys[inside], xs[inside]] += 1
        over = int((cov > 1).sum())
        if over * RES * RES > 2e-4:                          # 2 cm2
            out.append((over * RES * RES, [round(float(x), 2) for x in n], round(float(key[1] * 0.0004), 4)))
    return sorted(out, reverse=True)


def main():
    meshes = [a for a in sys.argv[1:] if not a.startswith('--')]
    if not meshes:
        used = set()
        for f in glob.glob(os.path.join(ROOT, 'art', 'layouts', '*.json')):
            if 'variants' in f:
                continue
            for p in json.load(open(f, encoding='utf-8'))['pieces']:
                used.add(p['mesh'])
        meshes = sorted(used)
    bad = 0
    for m in meshes:
        p = os.path.join(MODELS, m + '.glb')
        if not os.path.exists(p):
            continue
        f = fights(load(p))
        if f:
            bad += 1
            print(f'{m}: {sum(x[0] for x in f) * 1e4:.0f} cm2 in {len(f)} plane(s); worst {f[0][0] * 1e4:.0f} cm2 '
                  f'facing {f[0][1]} at {f[0][2]} (glTF axes)')
    print(f'{bad} of {len(meshes)} meshes fight')


if __name__ == '__main__':
    main()
