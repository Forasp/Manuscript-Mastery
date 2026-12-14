#!/usr/bin/env python3
"""Graybox meshes: plain boxes in the proportions the graybox room needs, imported into the
project through the dev server's model import (POST /api/import_mesh) — the same door the
editor's Assets > Import uses, so a designer can re-run or replace any of them there.

The engine's transforms scale uniformly, so every box proportion is its own mesh. Names are
prefixed gb_ (graybox) so they never collide with the art stream's real assets; the art stream
replaces them by importing real models under new names and re-pointing MeshRenderers.

Sizes below are written at 10 units per metre and scaled to src/mm_units.h (docs/game-core.md, "World scale").

  python tools/gen_graybox_meshes.py [--server http://127.0.0.1:8315] [--token-file F] [--out build/graybox]
"""
import argparse
import base64
import json
import os
import struct
import urllib.request

# name: (x, y, z) full extents in DECIMETRES (scaled to units by the world scale)
BOXES = {
    'gb_floor_tile': (20, 1, 20),
    'gb_wall_panel': (20, 30, 2),
    'gb_door': (20, 30, 1.5),
    'gb_shelf_board': (16, 0.5, 3),
    'gb_shelf_side': (0.6, 24, 3),
    'gb_book_o': (0.45, 2.3, 1.6),     # octavo, standing, spine to +-Z
    'gb_book_q': (0.6, 3.0, 2.2),      # quarto
    'gb_book_f': (4.2, 0.8, 3.0),      # folio, lying flat
    'gb_book_t': (3.0, 0.6, 2.0),      # tablet, lying flat
    'gb_plinth': (5, 10, 5),
    'gb_desk': (14, 8, 7),
    'gb_lamp': (1, 3, 1),
    'gb_key': (1.6, 0.3, 0.5),
    'gb_note': (2, 0.1, 1.4),
    'gb_niche': (6, 6, 3),
    'gb_slot': (1.2, 0.08, 1.6),       # a slot marker, under a book
    'gb_writing': (12, 4, 0.2),
    'gb_body': (5, 17, 5),
    'gb_candle': (0.8, 2.5, 0.8),
    'gb_drawer': (4, 2, 3),
    # the keeper's bedroom and Novel (tools/rooms_bedroom.py) until art's bedroom kit and cat land
    'gb_cat': (2.2, 2.8, 4.6),         # the living cat, standing (it faces local -Z)
    'gb_cat_stuffed': (2.4, 2.2, 3.6), # the stuffed toy, sitting
    'gb_collar': (1.4, 0.4, 1.4),
    'gb_quilt': (13, 0.6, 16),         # over the bed
    'gb_rug': (30, 0.2, 20),
    'gb_pillow': (5, 1.4, 3.4),
}


def units_per_metre():
    """The world scale, read from its one switch (src/mm_units.h); --units / MM_UNITS overrides it."""
    import re as _re
    if os.environ.get('MM_UNITS'):
        return int(os.environ['MM_UNITS'])
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    text = open(os.path.join(here, 'src', 'mm_units.h'), encoding='utf-8').read()
    return int(_re.search(r'#define MM_UNITS_PER_METRE (\d+)', text).group(1))


def box_glb(sx, sy, sz):
    hx, hy, hz = sx / 2, sy / 2, sz / 2
    faces = [  # normal, 4 corners (counter-clockwise seen from outside)
        ((1, 0, 0), [(hx, -hy, hz), (hx, -hy, -hz), (hx, hy, -hz), (hx, hy, hz)]),
        ((-1, 0, 0), [(-hx, -hy, -hz), (-hx, -hy, hz), (-hx, hy, hz), (-hx, hy, -hz)]),
        ((0, 1, 0), [(-hx, hy, hz), (hx, hy, hz), (hx, hy, -hz), (-hx, hy, -hz)]),
        ((0, -1, 0), [(-hx, -hy, -hz), (hx, -hy, -hz), (hx, -hy, hz), (-hx, -hy, hz)]),
        ((0, 0, 1), [(-hx, -hy, hz), (hx, -hy, hz), (hx, hy, hz), (-hx, hy, hz)]),
        ((0, 0, -1), [(hx, -hy, -hz), (-hx, -hy, -hz), (-hx, hy, -hz), (hx, hy, -hz)]),
    ]
    pos, nrm, uv, idx = [], [], [], []
    for n, corners in faces:
        base = len(pos)
        for c, t in zip(corners, [(0, 1), (1, 1), (1, 0), (0, 0)]):
            pos.append(c); nrm.append(n); uv.append(t)
        idx += [base, base + 1, base + 2, base, base + 2, base + 3]
    bin_ = b''.join(struct.pack('<3f', *p) for p in pos)
    o_n = len(bin_); bin_ += b''.join(struct.pack('<3f', *n) for n in nrm)
    o_t = len(bin_); bin_ += b''.join(struct.pack('<2f', *t) for t in uv)
    o_i = len(bin_); bin_ += b''.join(struct.pack('<H', i) for i in idx)
    while len(bin_) % 4: bin_ += b'\0'
    nv = len(pos)
    gltf = {
        'asset': {'version': '2.0', 'generator': 'manuscript-mastery gen_graybox_meshes'},
        'scenes': [{'nodes': [0]}], 'nodes': [{'mesh': 0}],
        'meshes': [{'primitives': [{'attributes': {'POSITION': 0, 'NORMAL': 1, 'TEXCOORD_0': 2}, 'indices': 3}]}],
        'buffers': [{'byteLength': len(bin_)}],
        'bufferViews': [
            {'buffer': 0, 'byteOffset': 0, 'byteLength': o_n},
            {'buffer': 0, 'byteOffset': o_n, 'byteLength': o_t - o_n},
            {'buffer': 0, 'byteOffset': o_t, 'byteLength': o_i - o_t},
            {'buffer': 0, 'byteOffset': o_i, 'byteLength': len(idx) * 2},
        ],
        'accessors': [
            {'bufferView': 0, 'componentType': 5126, 'count': nv, 'type': 'VEC3',
             'min': [-hx, -hy, -hz], 'max': [hx, hy, hz]},
            {'bufferView': 1, 'componentType': 5126, 'count': nv, 'type': 'VEC3'},
            {'bufferView': 2, 'componentType': 5126, 'count': nv, 'type': 'VEC2'},
            {'bufferView': 3, 'componentType': 5123, 'count': len(idx), 'type': 'SCALAR'},
        ],
    }
    js = json.dumps(gltf).encode()
    while len(js) % 4: js += b' '
    body = struct.pack('<II', len(js), 0x4E4F534A) + js + struct.pack('<II', len(bin_), 0x004E4942) + bin_
    return struct.pack('<III', 0x46546C67, 2, 12 + len(body)) + body


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--server', default='http://127.0.0.1:8315')
    ap.add_argument('--token-file', default=os.environ.get('BLISS_TOKEN_FILE', ''))
    ap.add_argument('--project', default='ManuscriptMastery')
    ap.add_argument('--out', default='build/graybox')
    ap.add_argument('--units', type=int, default=0, help='units per metre (default: src/mm_units.h)')
    a = ap.parse_args()
    k = (a.units or units_per_metre()) / 10.0
    token = os.environ.get('BLISS_API_TOKEN') or (open(a.token_file).read().strip() if a.token_file else '')
    os.makedirs(a.out, exist_ok=True)
    for name, dims in BOXES.items():
        sx, sy, sz = (d * k for d in dims)
        glb = box_glb(sx, sy, sz)
        open(os.path.join(a.out, name + '.glb'), 'wb').write(glb)
        # the compiler scales the LONGEST axis to `length`: give it the true longest extent
        # and the box keeps its exact size. Front +z (the compiler turns +z to -z; boxes
        # are symmetric, so nothing moves).
        req = {'project': a.project, 'name': name, 'length': max(sx, sy, sz), 'forward': '-z',
               'src_b64': base64.b64encode(glb).decode()}
        r = urllib.request.Request(a.server + '/api/import_mesh', data=json.dumps(req).encode(), method='POST',
                                   headers={'Content-Type': 'application/json', 'Authorization': 'Bearer ' + token})
        out = json.loads(urllib.request.urlopen(r, timeout=120).read())
        print(name, 'ok' if out.get('ok') else out)


if __name__ == '__main__':
    main()
