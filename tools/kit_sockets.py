#!/usr/bin/env python3
"""The SOCKET_* empties of an art kit piece (project/assets/models/<piece>.glb), in the ENGINE's
local frame of the piece: glTF (x, y, z) -> engine (-x, y, -z) (the importer's turn, see
docs/game-core.md "Bookcases and books from the art kit"), with each socket's glTF extras.

  python tools/kit_sockets.py SM_GlobeStand SM_ChartRail ...      # print them
  import kit_sockets; kit_sockets.sockets('SM_GlobeStand')        # {name: {'pos': (x, y, z), 'extras': {...}}}
"""
import json
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_cache = {}


def _gltf(piece):
    p = os.path.join(ROOT, 'project', 'assets', 'models', piece + '.glb')
    with open(p, 'rb') as f:
        data = f.read()
    magic, _ver, _len = struct.unpack_from('<III', data, 0)
    if magic != 0x46546C67:
        raise SystemExit(f'{p}: not a glb')
    clen, ctype = struct.unpack_from('<II', data, 12)
    return json.loads(data[20:20 + clen].decode('utf-8'))


def _qmul(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz)


def _qrot(q, v):
    x, y, z, w = q
    vx, vy, vz = v
    tx, ty, tz = 2 * (y * vz - z * vy), 2 * (z * vx - x * vz), 2 * (x * vy - y * vx)
    return (vx + w * tx + (y * tz - z * ty), vy + w * ty + (z * tx - x * tz), vz + w * tz + (x * ty - y * tx))


def sockets(piece):
    """{socket name: {'pos': engine local (x, y, z), 'extras': dict}} for every SOCKET_* node (world
    transform within the file, so a socket under a part node is placed where it sits)."""
    if piece in _cache:
        return _cache[piece]
    g = _gltf(piece)
    nodes = g.get('nodes', [])
    out = {}

    def walk(i, pt, pr):
        n = nodes[i]
        t = n.get('translation', [0, 0, 0])
        r = n.get('rotation', [0, 0, 0, 1])
        wt = tuple(pt[k] + _qrot(pr, t)[k] for k in range(3))
        wr = _qmul(pr, tuple(r))
        name = n.get('name', '')
        if name.startswith('SOCKET_'):
            out[name] = {'pos': (round(-wt[0], 4), round(wt[1], 4), round(-wt[2], 4)), 'extras': n.get('extras', {})}
        for c in n.get('children', []):
            walk(c, wt, wr)

    scene = g.get('scenes', [{}])[g.get('scene', 0)]
    for r in scene.get('nodes', []):
        walk(r, (0.0, 0.0, 0.0), (0.0, 0.0, 0.0, 1.0))
    _cache[piece] = out
    return out


if __name__ == '__main__':
    for piece in sys.argv[1:]:
        print(piece)
        for k, v in sockets(piece).items():
            print(f'  {k:28s} {v["pos"]}  {json.dumps(v["extras"])[:160]}')
