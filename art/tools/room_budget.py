#!/usr/bin/env python3
"""Per-room budgets for the block-outs (art/layouts/<room>.json), on the
advanced (tiled) path the big rooms use: triangles, draw parts, texture
memory and texel density. Only one or two rooms are awake at a time
(GDD §4.1 dormant rooms), so these are the numbers that matter.

    python art/tools/room_budget.py [--md]      # --md prints the docs table

Reads project/assets/models/tiled/SM_*.glb (falls back to the baked glb for
pieces that have no tiled export), art/textures/materials.json (tile_m) and
project/assets/cover_variants.json (cover arrays per room).
"""
import argparse
import glob
import json
import os
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
ART = os.path.dirname(HERE)
REPO = os.path.dirname(ART)
MODELS = os.path.join(REPO, 'project', 'assets', 'models')
MIB = 4 * 4 / 3 / 2 ** 20                       # rgba8 + mips, per texel


def glb(path):
    d = open(path, 'rb').read()
    n = struct.unpack('<I', d[12:16])[0]
    g = json.loads(d[20:20 + n])
    return g


def mesh_stats(name, cache={}):
    """(tris of the visual mesh, parts (primitives = materials), set of
    material names, {image name: (w, h)}) for one kit piece."""
    if name in cache:
        return cache[name]
    p = os.path.join(MODELS, 'tiled', name + '.glb')
    tiled = os.path.exists(p)
    if not tiled:
        p = os.path.join(MODELS, name + '.glb')
    if not os.path.exists(p):
        cache[name] = (0, 0, set(), {}, False)
        return cache[name]
    g = glb(p)
    acc = g.get('accessors', [])
    tris, parts, mats = 0, 0, set()
    for m in g.get('meshes', []):
        if m.get('name', '').startswith('COL_') or '_LOD' in m.get('name', ''):
            continue
        for pr in m.get('primitives', []):
            parts += 1
            if 'indices' in pr:
                tris += acc[pr['indices']]['count'] // 3
            if 'material' in pr:
                mats.add(g['materials'][pr['material']].get('name', '?'))
        break                                      # the visual LOD0 is meshes[0]
    imgs = {}
    for im in g.get('images', []):
        imgs[im.get('name', im.get('uri', '?'))] = None
    cache[name] = (tris, parts, mats, imgs, tiled)
    return cache[name]


def tile_density():
    """px per metre for each tiling material (1024 px maps over tile_m)."""
    m = json.load(open(os.path.join(ART, 'textures', 'materials.json'), encoding='utf-8'))['materials']
    return {k: round(1024 / float(v.get('tile_m', 1.0))) for k, v in m.items()}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--md', action='store_true')
    a = ap.parse_args()
    covers = json.load(open(os.path.join(REPO, 'project', 'assets', 'cover_variants.json'), encoding='utf-8')).get('rooms', {})
    dens = tile_density()
    rows = []
    for path in sorted(glob.glob(os.path.join(ART, 'layouts', '*.json'))):
        L = json.load(open(path, encoding='utf-8'))
        tris = parts = 0
        mats, meshes, untiled = set(), set(), set()
        for pc in L['pieces']:
            t, n, ms, _, tiled = mesh_stats(pc['mesh'])
            tris += t; parts += n; mats |= ms; meshes.add(pc['mesh'])
            if not tiled:
                untiled.add(pc['mesh'])
        tile_mats = {m[3:] if m.startswith('MM_') else m for m in mats}
        tex = sum(3 for m in tile_mats if m in dens) * 1024 * 1024 * MIB      # base + normal + ORM per tiling material
        tex += sum(3 for m in mats if m.endswith('_Baked')) * 512 * 512 * MIB
        lights = len(L.get('lights', []))
        rows.append(dict(room=L['room'], area=L['area_m2'], floors=L['floors'], pieces=len(L['pieces']), unique=len(meshes),
                         tris=tris, parts=parts, materials=len(mats), tex_mib=round(tex, 1), covers_mib=covers.get(L['room'], 0),
                         lights=lights, slots=L['capacity']['slots'], untiled=sorted(untiled)))
    if a.md:
        print('| Room | m² | Floors | Pieces (unique) | Tris | Draw parts | Materials | Tiled tex MiB | Cover MiB | Lights | Shelf slots |')
        print('|---|---|---|---|---|---|---|---|---|---|---|')
        for r in rows:
            print(f"| {r['room']} | {r['area']} | {r['floors']} | {r['pieces']} ({r['unique']}) | {r['tris']:,} | {r['parts']:,} | "
                  f"{r['materials']} | {r['tex_mib']} | {r['covers_mib']} | {r['lights']} | {r['slots']:,} |")
        print()
        print('Texel density of the tiling materials (px/m, 1024 px maps): ' +
              ', '.join(f'{k} {v}' for k, v in sorted(dens.items(), key=lambda kv: -kv[1])))
    else:
        for r in rows:
            print(json.dumps(r))


if __name__ == '__main__':
    main()
