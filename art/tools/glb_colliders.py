"""Replace a glb's COL_* collision proxies in place, leaving everything else as it was (its meshes, baked textures,
sockets and animation keep their bytes). For a collider change on a baked prop, where a rebuild would re-bake.

    python art/tools/glb_colliders.py <colliders.json> <models dir> [name ...]

colliders.json: {"SM_Chair": [{"name": "COL_Chair_Seat", "collider": "box" | "convex", "tris": [[[x, y, z] x 3], ...]},
...]} in glTF space (Y up). The builder writes it: build each asset's pieces (no bake, no export) and dump its COL_
objects' triangles as (x, z, -y), so the glb's proxies are exactly the builder's.

Every root COL_ node goes, and its mesh, accessors and buffer views with it (the binary chunk is compacted); the
new proxies come first among the root nodes, as mm_common.export_glb orders them.
"""
import json
import os
import struct
import sys

import numpy as np


def read_glb(path):
    data = open(path, 'rb').read()
    n = struct.unpack_from('<I', data, 12)[0]
    g = json.loads(data[20:20 + n])
    off = 20 + n
    blen = struct.unpack_from('<I', data, off)[0]
    return g, data[off + 8:off + 8 + blen]


def write_glb(path, g, bin_):
    js = json.dumps(g, separators=(',', ':')).encode()
    js += b' ' * (-len(js) % 4)
    bin_ = bytes(bin_) + b'\0' * (-len(bin_) % 4)
    total = 12 + 8 + len(js) + 8 + len(bin_)
    with open(path, 'wb') as f:
        f.write(struct.pack('<III', 0x46546C67, 2, total))
        f.write(struct.pack('<II', len(js), 0x4E4F534A) + js)
        f.write(struct.pack('<II', len(bin_), 0x004E4942) + bin_)


def replace(path, cols):
    g, bin_ = read_glb(path)
    nodes = g['nodes']
    scene = g['scenes'][g.get('scene', 0)]
    old = [i for i in scene['nodes'] if nodes[i].get('name', '').startswith('COL_')]
    for i in old:
        assert not nodes[i].get('children') and 'skin' not in nodes[i], f'{path}: {nodes[i]["name"]} has children or a skin'
    old_meshes = {nodes[i]['mesh'] for i in old if 'mesh' in nodes[i]}
    still = {nd['mesh'] for j, nd in enumerate(nodes) if j not in old and 'mesh' in nd}
    drop_meshes = old_meshes - still

    # the accessors and buffer views only the dropped meshes use
    def mesh_accessors(m):
        out = set()
        for p in g['meshes'][m]['primitives']:
            out |= set(p['attributes'].values())
            if 'indices' in p:
                out.add(p['indices'])
            for t in p.get('targets', []):
                out |= set(t.values())
        return out
    used_acc = set()
    for m in range(len(g['meshes'])):
        if m not in drop_meshes:
            used_acc |= mesh_accessors(m)
    for s in g.get('skins', []):
        if 'inverseBindMatrices' in s:
            used_acc.add(s['inverseBindMatrices'])
    for a in g.get('animations', []):
        for s in a['samplers']:
            used_acc |= {s['input'], s['output']}
    drop_acc = set()
    for m in drop_meshes:
        drop_acc |= mesh_accessors(m) - used_acc
    used_bv = {a['bufferView'] for k, a in enumerate(g['accessors']) if k not in drop_acc and 'bufferView' in a}
    used_bv |= {im['bufferView'] for im in g.get('images', []) if 'bufferView' in im}

    # compact the binary: the kept views in their order, 4-aligned
    bv_map, views, chunks, pos = {}, [], [], 0
    for k, bv in enumerate(g['bufferViews']):
        if k not in used_bv:
            continue
        raw = bin_[bv.get('byteOffset', 0):bv.get('byteOffset', 0) + bv['byteLength']]
        pad = -pos % 4
        chunks.append(b'\0' * pad); pos += pad
        nb = dict(bv); nb['byteOffset'] = pos
        chunks.append(raw); pos += len(raw)
        bv_map[k] = len(views); views.append(nb)
    acc_map, accs = {}, []
    for k, a in enumerate(g['accessors']):
        if k in drop_acc:
            continue
        na = dict(a)
        if 'bufferView' in na:
            na['bufferView'] = bv_map[na['bufferView']]
        acc_map[k] = len(accs); accs.append(na)
    mesh_map, meshes = {}, []
    for k, m in enumerate(g['meshes']):
        if k in drop_meshes:
            continue
        for p in m['primitives']:
            p['attributes'] = {a: acc_map[v] for a, v in p['attributes'].items()}
            if 'indices' in p:
                p['indices'] = acc_map[p['indices']]
            if 'targets' in p:
                p['targets'] = [{a: acc_map[v] for a, v in t.items()} for t in p['targets']]
        mesh_map[k] = len(meshes); meshes.append(m)
    for im in g.get('images', []):
        if 'bufferView' in im:
            im['bufferView'] = bv_map[im['bufferView']]
    for s in g.get('skins', []):
        if 'inverseBindMatrices' in s:
            s['inverseBindMatrices'] = acc_map[s['inverseBindMatrices']]
    for a in g.get('animations', []):
        for s in a['samplers']:
            s['input'], s['output'] = acc_map[s['input']], acc_map[s['output']]

    # the new proxies: flat triangles, positions + face normals, uint16 indices
    new_nodes = []
    for c in cols:
        t = np.asarray(c['tris'], np.float32).reshape(-1, 3, 3)
        nrm = np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0])
        nrm /= np.maximum(np.linalg.norm(nrm, axis=1, keepdims=True), 1e-12)
        P = t.reshape(-1, 3)
        N = np.repeat(nrm, 3, axis=0).astype(np.float32)
        I = np.arange(len(P), dtype=np.uint16)
        ids = []
        for arr, target, typ, ct, mm in ((P, 34962, 'VEC3', 5126, True), (N, 34962, 'VEC3', 5126, False),
                                         (I, 34963, 'SCALAR', 5123, False)):
            raw = arr.tobytes()
            pad = -pos % 4
            chunks.append(b'\0' * pad); pos += pad
            views.append({'buffer': 0, 'byteOffset': pos, 'byteLength': len(raw), 'target': target})
            chunks.append(raw); pos += len(raw)
            acc = {'bufferView': len(views) - 1, 'componentType': ct, 'count': len(arr), 'type': typ}
            if mm:
                acc['min'] = [float(v) for v in arr.min(0)]; acc['max'] = [float(v) for v in arr.max(0)]
            accs.append(acc); ids.append(len(accs) - 1)
        meshes.append({'name': c['name'], 'primitives': [{'attributes': {'POSITION': ids[0], 'NORMAL': ids[1]}, 'indices': ids[2]}]})
        new_nodes.append({'extras': {'collider': c['collider']}, 'mesh': len(meshes) - 1, 'name': c['name']})

    # the nodes: the new proxies first, then the rest in their order
    keep = [i for i in range(len(nodes)) if i not in old]
    node_map = {i: len(new_nodes) + k for k, i in enumerate(keep)}
    out_nodes = list(new_nodes)
    for i in keep:
        nd = dict(nodes[i])
        if 'mesh' in nd:
            nd['mesh'] = mesh_map[nd['mesh']]
        if 'children' in nd:
            nd['children'] = [node_map[c] for c in nd['children']]
        out_nodes.append(nd)
    for s in g.get('skins', []):
        s['joints'] = [node_map[j] for j in s['joints']]
        if 'skeleton' in s:
            s['skeleton'] = node_map[s['skeleton']]
    for a in g.get('animations', []):
        for ch in a['channels']:
            if 'node' in ch['target']:
                ch['target']['node'] = node_map[ch['target']['node']]
    for sc in g['scenes']:
        sc['nodes'] = list(range(len(new_nodes))) + [node_map[i] for i in sc['nodes'] if i not in old] if sc is scene \
            else [node_map[i] for i in sc['nodes'] if i not in old]
    g['nodes'], g['meshes'], g['accessors'], g['bufferViews'] = out_nodes, meshes, accs, views
    bin_ = b''.join(chunks)
    g['buffers'] = [{'byteLength': len(bin_) + (-len(bin_) % 4)}]
    write_glb(path, g, bin_)
    return [nodes[i]['name'] for i in old], [c['name'] for c in cols]


def main():
    spec = json.load(open(sys.argv[1], encoding='utf-8'))
    d = sys.argv[2]
    names = sys.argv[3:] or list(spec)
    for n in names:
        was, now = replace(os.path.join(d, n + '.glb'), spec[n])
        print(f'{n}: {", ".join(was)} -> {", ".join(now)}')


if __name__ == '__main__':
    main()
