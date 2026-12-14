#!/usr/bin/env python3
"""Check every book mesh against the book mesh convention (art/books/BINDINGS.md, "The book mesh convention").

  python art/tools/check_book_meshes.py            # exit 1 and a line per fault if any mesh breaks it

Reads the exported glbs (project/assets/models/, models/tiled/ and models/strays/): SM_Vol_*, SM_Vol<Kind>_* (the
strays), SM_Book_Octavo / _Quarto / _Folio / _Duodecimo / _Tablet / _CaseBox (standing books), SM_Book_Scroll (lies
along Y) and SM_Book_CaseRound (a standing cylinder), and the shelf markers SM_BookMarker_* (the same rules by form). Bounds and sockets are read in Blender axes (glTF x, -z, y).

The convention, for a standing book (Blender axes; the engine's are (-x, z, y), so: up +Y, spine -Z, front -X):
  height        +Z, from z = 0 (the origin is on the base)
  depth         Y, fore-edge to spine; the SPINE faces -Y (the aisle on a shelf), the fore-edge +Y
  thickness     X, centred on x = 0; the FRONT cover faces +X, the back -X
  extents       thickness < depth < height
  sockets       SOCKET_Spine, when present, on the spine (y = the -Y extreme, x = 0, z = 0)
  sizes         SM_Vol_<Format>_<T>: height and depth the format's (bindings.FORMATS), thickness T mm
A stray's tell (SM_Vol<Kind>_<Format>_<T>: a compass plate, a lead or rime shell, embers) is not a book: it shares its
volume's frame, so it must carry no node rotation and lie within that volume's bounds plus 12 mm.
"""
import json
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
MODELS = os.path.join(REPO, 'project', 'assets', 'models')
FORMATS = {'Duodecimo': (0.17, 0.105), 'Octavo': (0.23, 0.15), 'Quarto': (0.30, 0.235), 'Folio': (0.42, 0.29)}
STANDING = re.compile(r'^SM_(Vol_[A-Z][a-z]+_\d+|Book_(Octavo|Quarto|Folio|Duodecimo|Tablet|CaseBox)|'
                      r'BookMarker_(Codex|Folio|Tablet|CaseBox))$')
STRAY = re.compile(r'^SM_Vol([A-Z][a-z]+)_([A-Z][a-z]+_\d+)$')   # a stray's tell, fitted over or onto SM_Vol_<Fmt>_<T>


def read(path):
    b = open(path, 'rb').read()
    n = struct.unpack('<I', b[12:16])[0]
    j = json.loads(b[20:20 + n])
    lo, hi = [1e9] * 3, [-1e9] * 3
    for m in j['meshes']:
        for pr in m['primitives']:
            a = j['accessors'][pr['attributes']['POSITION']]
            for i in range(3):
                lo[i] = min(lo[i], a['min'][i]); hi[i] = max(hi[i], a['max'][i])
    blo, bhi = (lo[0], -hi[2], lo[1]), (hi[0], -lo[2], hi[1])
    socks = {}
    for nd in j['nodes']:
        if nd['name'].startswith('SOCKET_'):
            t = nd.get('translation', [0, 0, 0])
            socks[nd['name']] = (t[0], -t[2], t[1])
    rotated = [nd['name'] for nd in j['nodes'] if 'mesh' in nd and nd.get('rotation') not in (None, [0, 0, 0, 1])]
    return blo, bhi, socks, rotated


def check(name, blo, bhi, socks, rotated):
    f = []
    d = [bhi[i] - blo[i] for i in range(3)]
    if rotated:
        f.append(f'mesh node carries a rotation ({rotated[0]}): bake it into the vertices')
    if name in ('SM_Book_Scroll', 'SM_BookMarker_Scroll'):
        if not (d[1] > d[0] and d[1] > d[2]):
            f.append(f'a scroll lies along Y: dims {[round(v, 3) for v in d]}')
        return f
    if name in ('SM_Book_CaseRound', 'SM_BookMarker_CaseRound'):
        if abs(d[0] - d[1]) > 0.01 or d[2] < d[0]:
            f.append(f'a round case stands upright, round in plan: dims {[round(v, 3) for v in d]}')
        return f
    if abs(blo[2]) > 0.003:
        f.append(f'origin not on the base: z from {blo[2]:+.3f}')
    if abs(blo[0] + bhi[0]) > 0.006:
        f.append(f'thickness not centred on x = 0: x {blo[0]:+.3f}..{bhi[0]:+.3f}')
    if not (d[0] < d[1] < d[2]):
        f.append(f'expects thickness X < depth Y < height Z: dims {[round(v, 3) for v in d]}')
    sp = socks.get('SOCKET_Spine')
    if sp:
        if abs(sp[1] - blo[1]) > 0.004 or abs(sp[0]) > 0.003 or abs(sp[2]) > 0.003:
            f.append(f'SOCKET_Spine not on the spine at the base: {tuple(round(v, 3) for v in sp)}, y min {blo[1]:+.3f}')
    elif -blo[1] + 0.0005 < bhi[1]:
        f.append(f'spine side (-Y) not the deeper one: y {blo[1]:+.3f}..{bhi[1]:+.3f}')
    m = re.match(r'^SM_Vol[A-Za-z]*_([A-Z][a-z]+)_(\d+)$', name)
    if m and m.group(1) in FORMATS:
        H, W = FORMATS[m.group(1)]
        T = int(m.group(2)) / 1000
        if abs(d[2] - H) > 0.01 or abs(d[1] - W) > 0.012 or abs(d[0] - T) > 0.003:
            f.append(f'size {[round(v, 3) for v in d]} is not {m.group(1)} {T * 1000:.0f} mm (H {H}, W {W})')
    return f


def main():
    seen, faults = set(), 0
    vols = {}
    for sub in ('tiled', '', 'strays'):
        d = os.path.join(MODELS, sub)
        if not os.path.isdir(d):
            continue
        for fn in sorted(os.listdir(d)):
            name = fn[:-4]
            if not fn.endswith('.glb') or name in seen:
                continue
            st = STRAY.match(name)
            if not (STANDING.match(name) or st or name in ('SM_Book_Scroll', 'SM_Book_CaseRound', 'SM_BookMarker_Scroll',
                                                          'SM_BookMarker_CaseRound')):
                continue
            seen.add(name)
            r = read(os.path.join(d, fn))
            if name.startswith('SM_Vol_'):
                vols[name[len('SM_Vol_'):]] = r
            if st:
                msgs = []
                v = vols.get(st.group(2))
                if r[3]:
                    msgs.append(f'mesh node carries a rotation ({r[3][0]})')
                if v is None:
                    msgs.append(f'no SM_Vol_{st.group(2)} to fit')
                elif any(r[0][i] < v[0][i] - 0.012 or r[1][i] > v[1][i] + 0.012 for i in range(3)):
                    msgs.append(f'not within SM_Vol_{st.group(2)} + 12 mm: {[round(x, 3) for x in r[0]]}..{[round(x, 3) for x in r[1]]}')
                for msg in msgs:
                    faults += 1
                    print(f'{name}: {msg}')
                continue
            for msg in check(name, *r):
                faults += 1
                print(f'{name}: {msg}')
    print(f'{len(seen)} book meshes checked, {faults} faults')
    return 1 if faults else 0


if __name__ == '__main__':
    sys.exit(main())
