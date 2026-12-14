#!/usr/bin/env python3
"""GALLERY VARIANTS of the themed bookcases (fp-art-ui, 2026-12-08; the lead and game core's relayout_apply rule: off the
floor a themed case may be no deeper than the kit case it replaces, +5 cm -- the gallery decks are built for the kit's
0.39 m). Every design in tools/relayout_recipe.json that stands off the floor gets SM_Bookcase_<Name>_Gallery: the same
case pressed shallow along its depth only, so seen from the front it is the same design, the same width, height, rows,
slot places and textures.

THE PRESS (glTF +Z is depth, out from the back face at 0; art's kit convention):
  - the carcass (0 .. carcass_depth) is scaled to CARCASS m (never stretched: k <= 1);
  - what stands proud of it (plinth, cornice, pilasters, statues, rails: out to the visual's full depth) is flattened
    into the next RELIEF m, so the whole case, colliders included, is no deeper than CARCASS + RELIEF;
  - normals follow (the inverse of the press's slope at each vertex), so the flattened relief still catches the light as
    relief; UVs and textures are untouched (the importer shares the design's maps).
The sidecar (art/layouts/bookcases/<Name>_Gallery.json) is the design's with every depth mapped the same way: depth,
carcass_depth, collider_depth, each row's y (its front) and depth. Rows keep their form, clear height, width, slots and
x/z: a gallery case holds what the design holds. A row too shallow for its form after the press is reported (and the run
fails).

    python -I art/tools/gallery_variants.py [--names A,B] [--dry]
"""
import array
import json
import math
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
MODELS = os.path.join(ROOT, 'project', 'assets', 'models')
SIDECARS = os.path.join(ROOT, 'art', 'layouts', 'bookcases')
RECIPE = os.path.join(ROOT, 'tools', 'relayout_recipe.json')
CARCASS = 0.375          # the pressed carcass: the kit case's 0.39 less a margin
RELIEF = 0.045           # the flattened relief in front of it: 0.42 in all, under the rule's 0.39 + 0.05
NEED = {'f': 0.33, 'q': 0.27, 'o': 0.19, 't': 0.18, 's': 0.38}   # fit_whole_bookcase's book depths + 20 mm


def designs_off_floor():
    r = json.load(open(RECIPE, encoding='utf-8'))
    out = set()
    for rid, room in r['rooms'].items():
        for c in room['cases']:
            if c['pos'][2] > 0.5:
                out.add(c['design'][len('SM_Bookcase_'):])
    return sorted(out)


def read_glb(p):
    b = open(p, 'rb').read()
    jl = struct.unpack('<I', b[12:16])[0]
    g = json.loads(b[20:20 + jl])
    off = 20 + jl
    bl = struct.unpack('<I', b[off:off + 4])[0]
    return g, bytearray(b[off + 8:off + 8 + bl])


def write_glb(p, g, buf):
    buf += b'\0' * (-len(buf) % 4)
    g['buffers'][0]['byteLength'] = len(buf)
    js = json.dumps(g, separators=(',', ':')).encode()
    js += b' ' * (-len(js) % 4)
    total = 12 + 8 + len(js) + 8 + len(buf)
    open(p, 'wb').write(struct.pack('<III', 0x46546C67, 2, total) + struct.pack('<II', len(js), 0x4E4F534A) + js
                        + struct.pack('<II', len(buf), 0x004E4942) + bytes(buf))


def floats(g, buf, ai):
    a = g['accessors'][ai]
    assert a['componentType'] == 5126, 'float accessors only'
    bv = g['bufferViews'][a['bufferView']]
    n = {'VEC3': 3, 'VEC2': 2, 'SCALAR': 1, 'VEC4': 4}[a['type']]
    start = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
    stride = bv.get('byteStride') or 4 * n
    assert stride == 4 * n, 'tightly packed accessors only'
    arr = array.array('f')
    arr.frombytes(bytes(buf[start:start + 4 * n * a['count']]))
    return arr, start, n


def press(C, D):
    """The depth map z -> z' and its slope."""
    k = min(1.0, CARCASS / C)
    m = min(1.0, (CARCASS + RELIEF - C * k) / (D - C)) if D > C + 1e-6 else 1.0

    def f(z):
        return z * k if z <= C else C * k + (z - C) * m

    def slope(z):
        return k if z <= C + 1e-6 else m
    return f, slope


def make(name, dry=False):
    sc = json.load(open(os.path.join(SIDECARS, name + '.json'), encoding='utf-8'))
    src = os.path.join(MODELS, f'SM_Bookcase_{name}.glb')
    g, buf = read_glb(src)
    # the full depth: the visual's (and the colliders') furthest z
    D = 0.0
    for m in g['meshes']:
        for pr in m['primitives']:
            D = max(D, g['accessors'][pr['attributes']['POSITION']]['max'][2])
    C = sc.get('carcass_depth') or sc['depth']
    C = max(C, max(-r['y'] for r in sc['rows']))     # (the rows are scaled, never flattened into the relief)
    f, slope = press(C, D)
    new = f'{name}_Gallery'
    # the meshes: positions pressed, normals by the press's inverse slope
    done = set()
    for m in g['meshes']:
        for pr in m['primitives']:
            pa = pr['attributes']['POSITION']
            if pa in done:
                continue
            done.add(pa)
            pos, ps, _ = floats(g, buf, pa)
            nrm = None
            if 'NORMAL' in pr['attributes']:
                nrm, ns, _ = floats(g, buf, pr['attributes']['NORMAL'])
            for i in range(0, len(pos), 3):
                z = pos[i + 2]
                s = slope(z)
                pos[i + 2] = f(z)
                if nrm is not None:
                    nx, ny, nz = nrm[i], nrm[i + 1], nrm[i + 2] / s
                    L = math.sqrt(nx * nx + ny * ny + nz * nz) or 1.0
                    nrm[i], nrm[i + 1], nrm[i + 2] = nx / L, ny / L, nz / L
            buf[ps:ps + 4 * len(pos)] = pos.tobytes()
            if nrm is not None:
                buf[ns:ns + 4 * len(nrm)] = nrm.tobytes()
            acc = g['accessors'][pa]
            zs = pos[2::3]
            acc['min'][2], acc['max'][2] = min(zs), max(zs)
        m['name'] = m['name'].replace(f'Bookcase_{name}', f'Bookcase_{new}')
    for nd in g['nodes']:
        if 'translation' in nd:
            nd['translation'][2] = f(nd['translation'][2])
        nd['name'] = nd['name'].replace(f'Bookcase_{name}', f'Bookcase_{new}')   # (row sockets' depth extras: below)
    # the sidecar: every depth mapped
    s2 = dict(sc)
    s2['name'] = f'SM_Bookcase_{new}'
    s2['depth'] = round(f(sc['depth']), 4)
    s2['carcass_depth'] = round(f(C), 4)
    if sc.get('collider_depth'):
        s2['collider_depth'] = round(f(sc['collider_depth']), 4)
    s2['gallery_of'] = f'SM_Bookcase_{name}'
    rows, short = [], []
    for r in sc['rows']:
        r2 = dict(r)
        front = -r['y']
        back = front - r['depth']
        r2['y'] = round(-f(front), 4)
        r2['depth'] = round(f(front) - f(back), 4)
        if r2['depth'] < min(NEED.get(r['form'], 0.19), r['depth']) - 1e-4:   # (the press made it too shallow)
            short.append((r['row'], r['form'], r2['depth']))
        rows.append(r2)
    s2['rows'] = rows
    by_row = {f"SOCKET_Row{r['row']}": r['depth'] for r in rows}
    for nd in g['nodes']:
        if nd['name'] in by_row and nd.get('extras') and 'depth' in nd['extras']:
            nd['extras']['depth'] = by_row[nd['name']]
    full = max(f(D), s2.get('collider_depth') or 0)
    if not dry:
        write_glb(os.path.join(MODELS, f'SM_Bookcase_{new}.glb'), g, buf)
        json.dump(s2, open(os.path.join(SIDECARS, new + '.json'), 'w', encoding='utf-8', newline='\n'), indent=1)
    return {'name': name, 'carcass': (round(C, 3), s2['carcass_depth']), 'full': (round(D, 3), round(full, 3)),
            'rows': len(rows), 'slots': sc['slots_total'], 'short': short}


def main():
    names = None
    if '--names' in sys.argv:
        names = sys.argv[sys.argv.index('--names') + 1].split(',')
    names = names or designs_off_floor()
    bad = 0
    for n in names:
        r = make(n, '--dry' in sys.argv)
        bad += bool(r['short']) or r['full'][1] > CARCASS + RELIEF + 1e-3
        print(f"{n:28s} carcass {r['carcass'][0]:.3f} -> {r['carcass'][1]:.3f}  full {r['full'][0]:.3f} -> {r['full'][1]:.3f}  "
              f"rows {r['rows']} slots {r['slots']}" + (f"  SHORT {r['short']}" if r['short'] else ''))
    print(len(names), 'gallery variants', 'FAILED' if bad else 'ok')
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
