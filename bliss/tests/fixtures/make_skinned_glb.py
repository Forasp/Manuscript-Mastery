#!/usr/bin/env python3
"""A small SKINNED glTF for the animation tests (docs/animation.md), written from scratch:

    python tests/fixtures/make_skinned_glb.py out.glb

A square column 0.3 x 1.5 x 0.3 m standing on its base, skinned to a chain of three joints
(root at the floor, mid at 0.5 m, top at 1.0 m; each vertex weighted between the two joints it
lies between), an orange material, a SOCKET_Tip under the top joint, and two clips:
  bend  1 s, loop: mid and top swing about Z, +35, 0, -35, 0 degrees (the column waves)
  sway  2 s: the root leans about X by 10 degrees and back
Exported the way Blender writes a rig: joints as TRS nodes, inverse bind matrices, LINEAR keys,
the mesh node under the scene root with the armature beside it.
"""
import json
import math
import struct
import sys

H, W, RINGS = 1.5, 0.15, 11
JOINT_Y = [0.0, 0.5, 1.0]


def weights_at(y):
    if y >= JOINT_Y[2]:
        return (2, 0, 0, 0), (1.0, 0.0, 0.0, 0.0)
    k = 0 if y < JOINT_Y[1] else 1
    u = (y - JOINT_Y[k]) / (JOINT_Y[k + 1] - JOINT_Y[k])
    return (k, k + 1, 0, 0), (1.0 - u, u, 0.0, 0.0)


def build():
    pos, nrm, uv, jnt, wgt, idx = [], [], [], [], [], []
    sides = [((W, 0, W), (W, 0, -W), (1, 0, 0)), ((W, 0, -W), (-W, 0, -W), (0, 0, -1)),
             ((-W, 0, -W), (-W, 0, W), (-1, 0, 0)), ((-W, 0, W), (W, 0, W), (0, 0, 1))]
    for a, b, n in sides:
        base = len(pos)
        for r in range(RINGS):
            y = H * r / (RINGS - 1)
            j, w = weights_at(y)
            for c, p in enumerate((a, b)):
                pos.append((p[0], y, p[2])); nrm.append(n); uv.append((c, y / H)); jnt.append(j); wgt.append(w)
        for r in range(RINGS - 1):
            i0 = base + r * 2
            idx += [i0, i0 + 1, i0 + 3, i0, i0 + 3, i0 + 2]
    base = len(pos)                                   # the top cap
    j, w = weights_at(H)
    for x, z in ((W, W), (W, -W), (-W, -W), (-W, W)):
        pos.append((x, H, z)); nrm.append((0, 1, 0)); uv.append((0, 0)); jnt.append(j); wgt.append(w)
    idx += [base, base + 1, base + 2, base, base + 2, base + 3]
    return pos, nrm, uv, jnt, wgt, idx


def quat_z(deg):
    h = math.radians(deg) / 2
    return (0.0, 0.0, math.sin(h), math.cos(h))


def quat_x(deg):
    h = math.radians(deg) / 2
    return (math.sin(h), 0.0, 0.0, math.cos(h))


def main(out):
    pos, nrm, uv, jnt, wgt, idx = build()
    blob = bytearray()
    views, accs = [], []

    def add(data, fmt, comp, typ, count, target=None, minmax=None):
        while len(blob) % 4:
            blob.append(0)
        off = len(blob)
        for d in data:
            blob.extend(struct.pack(fmt, *(d if isinstance(d, (tuple, list)) else (d,))))
        v = {'buffer': 0, 'byteOffset': off, 'byteLength': len(blob) - off}
        if target:
            v['target'] = target
        views.append(v)
        a = {'bufferView': len(views) - 1, 'componentType': comp, 'count': count, 'type': typ}
        if minmax:
            a['min'], a['max'] = minmax
        accs.append(a)
        return len(accs) - 1

    lo = [min(p[k] for p in pos) for k in range(3)]
    hi = [max(p[k] for p in pos) for k in range(3)]
    a_pos = add(pos, '<3f', 5126, 'VEC3', len(pos), 34962, (lo, hi))
    a_nrm = add(nrm, '<3f', 5126, 'VEC3', len(nrm), 34962)
    a_uv = add(uv, '<2f', 5126, 'VEC2', len(uv), 34962)
    a_j = add(jnt, '<4B', 5121, 'VEC4', len(jnt), 34962)
    a_w = add(wgt, '<4f', 5126, 'VEC4', len(wgt), 34962)
    a_i = add(idx, '<H', 5123, 'SCALAR', len(idx), 34963)
    ibm = []
    for y in JOINT_Y:                                 # the inverse of each joint's bind (a lift by y)
        ibm.append((1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -y, 0, 1))
    a_ibm = add(ibm, '<16f', 5126, 'MAT4', 3)
    # clips
    bend_t = [0.0, 0.25, 0.5, 0.75, 1.0]
    bend_q = [quat_z(d) for d in (0, 35, 0, -35, 0)]
    sway_t = [0.0, 1.0, 2.0]
    sway_q = [quat_x(d) for d in (0, 10, 0)]
    a_bt = add(bend_t, '<f', 5126, 'SCALAR', len(bend_t), None, ([0.0], [1.0]))
    a_bq = add(bend_q, '<4f', 5126, 'VEC4', len(bend_q))
    a_st = add(sway_t, '<f', 5126, 'SCALAR', len(sway_t), None, ([0.0], [2.0]))
    a_sq = add(sway_q, '<4f', 5126, 'VEC4', len(sway_q))
    gltf = {
        'asset': {'version': '2.0', 'generator': 'bliss tests/fixtures/make_skinned_glb.py'},
        'scene': 0,
        'scenes': [{'nodes': [0]}],
        'nodes': [
            {'name': 'SK_Probe', 'children': [1, 2]},
            {'name': 'SK_Probe_Mesh', 'mesh': 0, 'skin': 0},
            {'name': 'root', 'children': [3]},
            {'name': 'mid', 'translation': [0, 0.5, 0], 'children': [4]},
            {'name': 'top', 'translation': [0, 0.5, 0], 'children': [5]},
            {'name': 'SOCKET_Tip', 'translation': [0, 0.5, 0]},
        ],
        'skins': [{'joints': [2, 3, 4], 'inverseBindMatrices': a_ibm}],
        'meshes': [{'name': 'SK_Probe_Mesh', 'primitives': [{
            'attributes': {'POSITION': a_pos, 'NORMAL': a_nrm, 'TEXCOORD_0': a_uv, 'JOINTS_0': a_j, 'WEIGHTS_0': a_w},
            'indices': a_i, 'material': 0}]}],
        'materials': [{'name': 'Probe_Orange', 'pbrMetallicRoughness': {
            'baseColorFactor': [0.9, 0.35, 0.08, 1.0], 'metallicFactor': 0.0, 'roughnessFactor': 0.6}}],
        'animations': [
            {'name': 'bend', 'samplers': [{'input': a_bt, 'output': a_bq, 'interpolation': 'LINEAR'}],
             'channels': [{'sampler': 0, 'target': {'node': 3, 'path': 'rotation'}},
                          {'sampler': 0, 'target': {'node': 4, 'path': 'rotation'}}]},
            {'name': 'sway', 'samplers': [{'input': a_st, 'output': a_sq, 'interpolation': 'LINEAR'}],
             'channels': [{'sampler': 0, 'target': {'node': 2, 'path': 'rotation'}}]},
        ],
        'accessors': accs,
        'bufferViews': views,
        'buffers': [{'byteLength': len(blob)}],
    }
    js = json.dumps(gltf).encode('utf-8')
    js += b' ' * (-len(js) % 4)
    while len(blob) % 4:
        blob.append(0)
    total = 12 + 8 + len(js) + 8 + len(blob)
    with open(out, 'wb') as f:
        f.write(struct.pack('<III', 0x46546C67, 2, total))
        f.write(struct.pack('<II', len(js), 0x4E4F534A)); f.write(js)
        f.write(struct.pack('<II', len(blob), 0x004E4942)); f.write(bytes(blob))
    print(f'{out}: {len(pos)} vertices, 3 joints, clips bend 1 s and sway 2 s')


if __name__ == '__main__':
    main(sys.argv[1])
