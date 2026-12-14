#!/usr/bin/env python3
"""Pull each whole bookcase's Plinth and Top COL_ boxes back to the case's real geometry (Room re-layout, 2026-12-06).

fit_whole_bookcase.py built both boxes from the frontmost point of the whole model (a statue, a side door), so a plinth
box could reach 1.4 m out under a 0.6 m case. This post-pass reads each glb's visual mesh, finds how far forward it
really reaches inside each box's own width and height, and moves the box's front face there (+5 mm). It never grows a
box. The side boxes get the same treatment, but only geometry below 1.9 m sets their front (a crest overhanging above
head height used to drag the full-height side box out over the floor). The back and shelf boards are left alone.

Also writes collider_depth into each sidecar: how far the COL_ boxes standing on the floor (all but Top) reach from the
back, the depth to plan floor space with.

    python -I art/tools/trim_bookcase_colliders.py [names...]     # default: every project/assets/models/SM_Bookcase_*.glb

glTF axes (export_yup): x, height, z with the case's front toward +z and its back at z = 0. Stdlib only, no numpy.
"""
import glob
import json
import os
import struct
import sys
from array import array

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
MODELS = os.path.join(REPO, 'project', 'assets', 'models')
SIDECARS = os.path.join(REPO, 'art', 'layouts', 'bookcases')
MARGIN = 0.005
TRIM = ('Plinth', 'Top', 'SideL', 'SideR')
REACH = 1.9


def read_glb(p):
    d = open(p, 'rb').read()
    jl = struct.unpack('<I', d[12:16])[0]
    g = json.loads(d[20:20 + jl])
    b0 = 20 + jl
    bl = struct.unpack('<I', d[b0:b0 + 4])[0]
    return g, bytearray(d[b0 + 8:b0 + 8 + bl])


def write_glb(p, g, b):
    j = json.dumps(g, separators=(',', ':')).encode('utf-8')
    j += b' ' * ((4 - len(j) % 4) % 4)
    b = bytes(b) + b'\0' * ((4 - len(b) % 4) % 4)
    total = 12 + 8 + len(j) + 8 + len(b)
    out = struct.pack('<III', 0x46546C67, 2, total) + struct.pack('<II', len(j), 0x4E4F534A) + j + \
        struct.pack('<II', len(b), 0x004E4942) + b
    open(p, 'wb').write(out)


def positions(g, b, mesh):
    acc = g['accessors'][g['meshes'][mesh]['primitives'][0]['attributes']['POSITION']]
    v = g['bufferViews'][acc['bufferView']]
    off = v.get('byteOffset', 0) + acc.get('byteOffset', 0)
    st = v.get('byteStride', 12)
    f = array('f')
    f.frombytes(bytes(b[off:off + acc['count'] * st]))
    k = st // 4
    return acc, off, st, [[f[i * k], f[i * k + 1], f[i * k + 2]] for i in range(acc['count'])]


def trim(name):
    p = os.path.join(MODELS, f'SM_Bookcase_{name}.glb')
    g, b = read_glb(p)
    vis = next(nd for nd in g['nodes'] if nd.get('name') == f'SM_Bookcase_{name}')
    _, _, _, V = positions(g, b, vis['mesh'])
    report, deepest = [], 0.0
    for nd in g['nodes']:
        nm = nd.get('name', '')
        if not nm.startswith('COL_') or 'mesh' not in nd:
            continue
        part = nm.rsplit('_', 1)[-1]
        acc, off, st, P = positions(g, b, nd['mesh'])
        lo = [min(q[i] for q in P) for i in range(3)]
        hi = [max(q[i] for q in P) for i in range(3)]
        if part in TRIM:
            # the sides: only what stands below head height (REACH) sets their front; a crest overhanging above it
            # no longer drags a full-height box out over the floor
            top = min(hi[1], REACH) if part.startswith('Side') else hi[1]
            zs = [v[2] for v in V if lo[0] - 1e-3 <= v[0] <= hi[0] + 1e-3 and lo[1] - 1e-3 <= v[1] <= top + 1e-3]
            real = (max(zs) if zs else lo[2]) + MARGIN
            if real < hi[2] - 0.01:
                new = max(real, lo[2] + 0.01)
                for i, q in enumerate(P):
                    if abs(q[2] - hi[2]) < 1e-5:
                        struct.pack_into('<f', b, off + i * st + 8, new)
                acc['max'][2] = new
                report.append(f'{part} {hi[2]:.2f}->{new:.2f}')
                hi[2] = new
        if lo[1] < REACH and part != 'Top':          # the hood or crest box overhangs above head height
            deepest = max(deepest, hi[2])
    if report:                                       # untouched glbs keep their bytes
        write_glb(p, g, b)
    for sc in (name,):
        sp = os.path.join(SIDECARS, f'{sc}.json')
        if os.path.exists(sp):
            s = json.load(open(sp, encoding='utf-8'))
            s['collider_depth'] = round(deepest, 3)
            open(sp, 'wb').write((json.dumps(s, indent=1)).encode('utf-8'))
    return report, deepest


def main():
    names = sys.argv[1:] or sorted(os.path.basename(p)[len('SM_Bookcase_'):-4]   # themed designs only (with a sidecar)
                                   for p in glob.glob(os.path.join(MODELS, 'SM_Bookcase_*.glb'))
                                   if os.path.exists(os.path.join(SIDECARS, os.path.basename(p)[len('SM_Bookcase_'):-4] + '.json')))
    n = 0
    for nm in names:
        rep, deep = trim(nm)
        n += bool(rep)
        print(f'{nm:34s} collider_depth {deep:.3f}  {"; ".join(rep)}')
    print(n, 'of', len(names), 'trimmed')


if __name__ == '__main__':
    main()
