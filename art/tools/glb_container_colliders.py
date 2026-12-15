"""Replace a GLB's COL_ boxes with the hollow set in art/blender/scripts/container_colliders.py, in place, without a
rebuild or rebake: the visual meshes, textures and sockets keep their bytes. The first COL_ node keeps its slot (mesh
index order unchanged; the Bliss importer reads meshes[0] as the visual in the baked GLB); the other boxes are new
nodes and meshes after it. Each box: 24 vertices with face normals and 36 uint16 indices, like the exporter's.

    python art/tools/glb_container_colliders.py project/assets/models/SM_DisplayCase_Lid.glb [more.glb ...]
    python art/tools/glb_container_colliders.py --all          # every container in CONTAINERS, models/ and models/tiled/
"""
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, '..', '..'))
sys.path.insert(0, os.path.join(ROOT, 'art', 'blender', 'scripts'))
import container_colliders as cc  # noqa: E402


def read_glb(p):
    b = open(p, 'rb').read()
    magic, ver, total = struct.unpack('<III', b[:12])
    assert magic == 0x46546C67 and ver == 2, p
    jl, jt = struct.unpack('<II', b[12:20])
    j = json.loads(b[20:20 + jl])
    off = 20 + jl
    bl, bt = struct.unpack('<II', b[off:off + 8])
    assert bt == 0x004E4942
    return j, bytearray(b[off + 8:off + 8 + bl])


def write_glb(p, j, bin_):
    js = json.dumps(j, separators=(',', ':')).encode('utf-8')
    js += b' ' * ((4 - len(js) % 4) % 4)
    bin_ = bytes(bin_) + b'\0' * ((4 - len(bin_) % 4) % 4)
    total = 12 + 8 + len(js) + 8 + len(bin_)
    with open(p, 'wb') as f:
        f.write(struct.pack('<III', 0x46546C67, 2, total))
        f.write(struct.pack('<II', len(js), 0x4E4F534A) + js)
        f.write(struct.pack('<II', len(bin_), 0x004E4942) + bin_)


def to_gltf(v):
    """Blender (x, y, z-up) -> glTF (x, y-up, z): (x, z, -y)."""
    return (v[0], v[2], -v[1])


def box_geometry(lo, hi):
    """24 vertices (4 a face, its normal) and 36 indices, counter-clockwise from outside, in glTF axes."""
    (x0, y0, z0), (x1, y1, z1) = to_gltf(lo), to_gltf(hi)
    x0, x1 = min(x0, x1), max(x0, x1)
    y0, y1 = min(y0, y1), max(y0, y1)
    z0, z1 = min(z0, z1), max(z0, z1)
    faces = [((1, 0, 0), [(x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1)]),
             ((-1, 0, 0), [(x0, y0, z1), (x0, y1, z1), (x0, y1, z0), (x0, y0, z0)]),
             ((0, 1, 0), [(x0, y1, z0), (x0, y1, z1), (x1, y1, z1), (x1, y1, z0)]),
             ((0, -1, 0), [(x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1)]),
             ((0, 0, 1), [(x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)]),
             ((0, 0, -1), [(x0, y1, z0), (x1, y1, z0), (x1, y0, z0), (x0, y0, z0)])]
    pos, nor, idx = [], [], []
    for n, quad in faces:
        k = len(pos)
        pos += quad
        nor += [n] * 4
        idx += [k, k + 1, k + 2, k, k + 2, k + 3]
    return pos, nor, idx, (x0, y0, z0), (x1, y1, z1)


def add_view(j, bin_, data, target=None):
    while len(bin_) % 4:
        bin_.append(0)
    v = {'buffer': 0, 'byteOffset': len(bin_), 'byteLength': len(data)}
    if target:
        v['target'] = target
    bin_ += data
    j['bufferViews'].append(v)
    return len(j['bufferViews']) - 1


def add_box_mesh(j, bin_, name, lo, hi):
    pos, nor, idx, mn, mx = box_geometry(lo, hi)
    acc = j['accessors']
    pv = add_view(j, bin_, b''.join(struct.pack('<fff', *p) for p in pos), 34962)
    acc.append({'bufferView': pv, 'componentType': 5126, 'count': 24, 'type': 'VEC3', 'min': list(mn), 'max': list(mx)})
    pa = len(acc) - 1
    nv = add_view(j, bin_, b''.join(struct.pack('<fff', *n) for n in nor), 34962)
    acc.append({'bufferView': nv, 'componentType': 5126, 'count': 24, 'type': 'VEC3'})
    na = len(acc) - 1
    iv = add_view(j, bin_, b''.join(struct.pack('<H', i) for i in idx), 34963)
    acc.append({'bufferView': iv, 'componentType': 5123, 'count': 36, 'type': 'SCALAR'})
    ia = len(acc) - 1
    return {'name': name, 'primitives': [{'attributes': {'POSITION': pa, 'NORMAL': na}, 'indices': ia}]}


def patch(path, mesh):
    j, bin_ = read_glb(path)
    want = cc.boxes(mesh)
    cols = [i for i, n in enumerate(j['nodes']) if (n.get('name') or '').startswith('COL_')]
    assert cols, f'{path}: no COL_ node'
    first = cols[0]
    extras = dict(j['nodes'][first].get('extras') or {'collider': 'box'})
    # the first box takes the first COL_ node's mesh slot
    name, lo, hi = want[0]
    mi = j['nodes'][first]['mesh']
    j['meshes'][mi] = add_box_mesh(j, bin_, name, lo, hi)
    j['nodes'][first]['name'] = name
    # any further old COL_ nodes: retarget in order, then new nodes for the rest
    rest = want[1:]
    for ni in cols[1:]:
        if not rest:
            raise SystemExit(f'{path}: more old COL_ nodes than new boxes')
        name, lo, hi = rest.pop(0)
        j['meshes'][j['nodes'][ni]['mesh']] = add_box_mesh(j, bin_, name, lo, hi)
        j['nodes'][ni]['name'] = name
        j['nodes'][ni]['extras'] = dict(extras)          # a box now (the Great Lectern's case was a convex hull)
    scene = j['scenes'][j.get('scene', 0)]['nodes']
    for name, lo, hi in rest:
        j['meshes'].append(add_box_mesh(j, bin_, name, lo, hi))
        j['nodes'].append({'mesh': len(j['meshes']) - 1, 'name': name, 'extras': dict(extras)})
        scene.append(len(j['nodes']) - 1)
    j['buffers'][0]['byteLength'] = len(bin_) + (4 - len(bin_) % 4) % 4
    write_glb(path, j, bin_)
    return [w[0] for w in want]


def main(argv):
    if argv == ['--all']:
        paths = []
        for m in cc.CONTAINERS:
            for d in ('project/assets/models', 'project/assets/models/tiled'):
                p = os.path.join(ROOT, d, m + '.glb')
                if os.path.exists(p):
                    paths.append(p)
    else:
        paths = argv
    for p in paths:
        m = os.path.splitext(os.path.basename(p))[0]
        print(p, patch(p, m))


if __name__ == '__main__':
    main(sys.argv[1:])
