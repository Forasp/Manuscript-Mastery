#!/usr/bin/env python3
"""Bliss — are a model's colliders EXACTLY its collision proxies? (tests/mesh_colliders.js runs it)

Reads the .glb's COL_* / UBX_* / UCX_* nodes with tools/mesh_compiler.py's own scene walk and
placement, and checks every record of the <mesh>.colliders.json the compiler wrote from it:
  box      the record's box is the bounds of the proxy's placed vertices in the record's frame
  capsule  likewise, its axis the longest bound and its radius the larger of the other two
  convex   every hull vertex is one of the proxy's placed vertices, and every proxy vertex is on
           or inside the hull (so the hull IS the proxy's convex hull, placed where it is drawn)
This is placement, not resemblance: how far an artist's proxy stands from the drawing is the
art's business, and mesh_colliders.js reports that separately.

  python tests/proxy_check.py model.glb model.colliders.json --origin authored --length 0 [--forward=+z]
Prints one JSON line: {"ok": bool, "worst_mm": float, "checked": n, "bad": [...]}.
"""
import argparse, json, math, os, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools'))
import mesh_compiler as mc   # noqa: E402

TOL = 2e-5                   # 20 µm: the file's own rounding is 1 µm


def qrot(q, v):
    x, y, z, w = q
    tx, ty, tz = 2 * (y * v[2] - z * v[1]), 2 * (z * v[0] - x * v[2]), 2 * (x * v[1] - y * v[0])
    return (v[0] + w * tx + (y * tz - z * ty), v[1] + w * ty + (z * tx - x * tz), v[2] + w * tz + (x * ty - y * tx))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('glb'); ap.add_argument('colliders')
    ap.add_argument('--origin', default='center'); ap.add_argument('--length', type=float, default=4.5)
    ap.add_argument('--forward', default='+z')
    a = ap.parse_args()
    gltf, blob = mc.read_glb(a.glb)
    parts, _skipped, proxies = mc.gather(gltf, blob)
    xform, _s = mc.placement(parts, a.origin, a.length, a.forward)
    recs = {r['name']: r for r in json.load(open(a.colliders, encoding='utf-8'))['list']}
    worst, bad, n = 0.0, [], 0
    for name, tag, m, verts, _tris in proxies:
        r = recs.get(name)
        if r is None:
            bad.append(f'{name}: no record'); continue
        P = [xform(mc.xform_point(m, v)) for v in verts]
        conj = (-r['rot'][0], -r['rot'][1], -r['rot'][2], r['rot'][3])
        L = [qrot(conj, (p[0] - r['pos'][0], p[1] - r['pos'][1], p[2] - r['pos'][2])) for p in P]
        lo = [min(p[i] for p in L) for i in range(3)]; hi = [max(p[i] for p in L) for i in range(3)]
        n += 1
        if r['shape'] == 'box':
            err = max(max(abs(lo[i] + r['half'][i]), abs(hi[i] - r['half'][i])) for i in range(3))
        elif r['shape'] == 'capsule':
            hy = r['half_segment'] + r['radius']
            err = max(abs(lo[1] + hy), abs(hi[1] - hy),
                      abs(max(hi[0], hi[2], -lo[0], -lo[2]) - r['radius']))
        else:   # convex
            vt, ft = r['hull'].split('|')
            hv = [float(x) / 1e6 for x in vt.split()]
            H = [tuple(hv[i:i + 3]) for i in range(0, len(hv) - 2, 3)]
            on = max(min(math.dist(h, q) for q in L) for h in H)        # hull vertex → a proxy vertex
            outside = 0.0
            for loop in ft.split(','):
                idx = [int(x) for x in loop.split()]
                nrm = [0.0, 0.0, 0.0]
                for k in range(len(idx)):                                # Newell
                    p0, p1 = H[idx[k]], H[idx[(k + 1) % len(idx)]]
                    nrm[0] += (p0[1] - p1[1]) * (p0[2] + p1[2])
                    nrm[1] += (p0[2] - p1[2]) * (p0[0] + p1[0])
                    nrm[2] += (p0[0] - p1[0]) * (p0[1] + p1[1])
                ln = math.sqrt(sum(c * c for c in nrm)) or 1.0
                nrm = [c / ln for c in nrm]
                d = sum(nrm[i] * H[idx[0]][i] for i in range(3))
                cen = [sum(h[i] for h in H) / len(H) for i in range(3)]
                if sum(nrm[i] * cen[i] for i in range(3)) > d:
                    nrm = [-c for c in nrm]; d = -d
                outside = max(outside, max(sum(nrm[i] * q[i] for i in range(3)) - d for q in L))
            err = max(on, outside)
        worst = max(worst, err)
        if err > TOL:
            bad.append(f'{name} ({r["shape"]}): {err * 1000:.3f} mm')
    for name in recs:
        if name not in {p[0] for p in proxies}:
            bad.append(f'{name}: a record with no proxy')
    print(json.dumps({'ok': not bad and n > 0, 'worst_mm': round(worst * 1000, 4), 'checked': n, 'bad': bad}))


if __name__ == '__main__':
    main()
