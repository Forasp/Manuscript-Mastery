#!/usr/bin/env python3
"""Bliss mesh compiler: glTF/GLB → .bmesh runtime binary.

The first real piece of the Phase 3 asset pipeline (architecture §6): editor
formats are interchange (glTF), runtime formats are compact binaries loaded
with a single fetch + fixup. This tool:

  * walks the glTF SCENE (2026-11-25): every node that carries a mesh, with its
    node transform (TRS or matrix, through the hierarchy), all of its triangle
    primitives — EXCEPT the nodes a kit marks as not-for-drawing: collision proxies
    (COL_*, UCX_*) and SOCKET_* empties. Before, it read meshes[0] / primitives[0]
    and nothing else.
  * LEVELS OF DETAIL (2026-11-26, docs/lighting.md ▸ Big rooms): a node named *_LOD1,
    *_LOD2 … (and its subtree) is a lower level of the model. It is split by material
    like the model itself and placed by the SAME transform, and each part gets one mesh
    per level: <part>_LOD1.bmesh, <part>_LOD2.bmesh … A part a level has no triangles
    for (the brass feet a far LOD drops) gets a mesh with nothing in it, so that part
    vanishes at that distance. The advanced lighting model picks the level by how big
    the object is on screen; the simple model draws level 0.
  * groups the primitives BY MATERIAL: one .bmesh per material. The first is
    <stem>.bmesh; each further material is a PART, <stem>-1.bmesh, <stem>-2.bmesh …,
    all in the same model space, so parented at the same point they reassemble.
  * places the model: --origin center (the default: centred on its bounds, as
    always) or --origin authored (the glTF origin kept — a kit authored with its
    origin at the base stays standing on it); --length L scales the longest axis to
    L, and --length 0 keeps the authored size (metres in, metres out). Then rotates
    so the model's front (glTF's +Z by default, --forward to say otherwise) faces
    local -Z (math doc: objects' local forward is -Z)
  * downsizes the baked base-color texture to 512px JPEG
  * writes .bmesh:  magic 'BMSH' u32 | version u32 | vert_count u32 |
    index_count u32 | tex_bytes u32 | verts (pos3 nrm3 uv2 f32) |
    indices u16 (4-byte aligned) | texture (JPEG)
  * and, for each part with a glTF material (2026-11-25), its MATERIAL ASSET
    beside it: <part>.bmat (docs/decisions.md ▸ Materials) plus the maps it names,
    at --mapsize: <part>_normal.png, <part>_orm.png (occlusion R, roughness G,
    metal B — glTF's own packing, occlusion folded in), <part>_emissive.png, and
    <part>_base.jpg (--map-format webp: lossless .webp for the first three;
    --base-format webp: a lossy .webp base) when the source base colour is larger than the mesh's embedded
    copy; `wrap` from the base texture's glTF sampler. The mesh still embeds its base
    texture, so the SIMPLE lighting model (and WebGL2) draw exactly what they always
    drew; the advanced model reads the .bmat. A MeshRenderer whose `material` is
    empty uses <mesh>.bmat when it exists.

SKINNED MESHES (2026-11-26, docs/animation.md): a mesh node with a glTF `skin` is read in its
bind pose (the node's own transform ignored, as glTF says), with JOINTS_0 / WEIGHTS_0 (at most
4 influences) and, from the skin and the file's animations, a SKELETON (at most 64 joints:
parents, rest pose, inverse bind matrices through the same placement as the vertices) and
every CLIP, baked at --anim-fps (30) into tracks per joint (a track that never changes is one
sample). They ride in the .bmesh itself, as a trailing block after the texture (version 2):
older readers stop at the texture and draw the bind pose. SOCKET_* nodes under a joint are
kept in the skeleton (their joint and offset) for attaching things later.

A model with one material and one node comes out exactly as it always did.
SOCKET_* empties are skipped, not exported: what a socket MEANS is a game's.

COLLISION PROXIES (2026-11-25, docs/physics.md > Collision proxies from art files): the
COL_* / UBX_* / UCX_* mesh nodes are not drawn either, but they are READ - each becomes a
box or capsule in <stem>.colliders.json beside the mesh, placed by exactly the transform the
visual parts get (the same origin mode, scale and turn), so the editor's "Colliders from
mesh" (the collider.from_mesh op) can build child Collider objects that line up with what
is drawn. glTF extras {"collider": "box" | "capsule" | "convex"} say which (UBX_ = box,
UCX_ = convex, none = box); the shape is the bounds of the node's vertices in its own frame,
a capsule along the longest of them, and convex a real hull (the proxy's merged vertices and its
coplanar triangles merged into faces; past 32 vertices or 32 faces it reads as its box).

Usage: mesh_compiler.py in.glb out.bmesh [--length 4.5] [--forward +x]
                        [--origin center|authored] [--mapsize 1024] [--no-material]
                        [--map-format png|webp|avif444] [--map-quality 85]
                        [--base-format jpeg|webp] [--base-quality 88]
                        [--anim-fps 30]
"""
import os
import argparse
import io
import json
import math
import re
import struct
import sys

from PIL import Image

COMP_SIZE = {5120: 1, 5121: 1, 5122: 2, 5123: 2, 5125: 4, 5126: 4}
COMP_FMT = {5120: 'b', 5121: 'B', 5122: 'h', 5123: 'H', 5125: 'I', 5126: 'f'}
NCOMP = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}
# a node of these is not drawn: a collision proxy, an empty socket
SKIP_NODE = re.compile(r'^(COL_|UCX_|UBX_|SOCKET_)', re.I)
# a lower level of detail: compiled to <part>_LOD<n>.bmesh
LOD_NODE = re.compile(r'_LOD([1-9]\d*)$', re.I)
PROXY_NODE = re.compile(r'^(COL_|UCX_|UBX_)', re.I)
SOCKET_NODE = re.compile(r'^SOCKET_', re.I)
MAX_JOINTS = 64                                  # docs/animation.md: small animals, not crowds
WRAP = {10497: 'repeat', 33071: 'clamp', 33648: 'mirror'}


def read_accessor(gltf, binblob, idx):
    acc = gltf['accessors'][idx]
    bv = gltf['bufferViews'][acc['bufferView']]
    n = NCOMP[acc['type']]
    comp = acc['componentType']
    count = acc['count']
    stride = bv.get('byteStride') or n * COMP_SIZE[comp]
    base = bv.get('byteOffset', 0) + acc.get('byteOffset', 0)
    fmt = '<' + COMP_FMT[comp] * n
    out = []
    for i in range(count):
        v = struct.unpack_from(fmt, binblob, base + i * stride)
        if acc.get('normalized') and comp != 5126:           # normalized ints (UVs)
            m = {5120: 127, 5121: 255, 5122: 32767, 5123: 65535}[comp]
            v = tuple(max(-1.0, c / m) for c in v)
        out.append(v)
    return out


# ---- column-major 4x4 matrices (glTF's convention) --------------------------------
def mat_mul(a, b):
    return [sum(a[k * 4 + r] * b[c * 4 + k] for k in range(4)) for c in range(4) for r in range(4)]


def _num(v):
    return isinstance(v, (int, float)) and not isinstance(v, bool)


# .bmat keys a glTF material's extras may carry (docs/lighting.md ▸ The material asset ▸ Import):
# each with the check its value must pass. Anything else in extras is left alone.
BMAT_EXTRAS = {
    'emissive_sky': lambda v: _num(v) and 0 <= v <= 1,
    'cast_shadows': lambda v: isinstance(v, bool) or v in (0, 1),
    'wrap': lambda v: v in ('repeat', 'clamp', 'mirror'),
    'uv_scale': lambda v: isinstance(v, list) and len(v) == 2 and all(_num(x) and x > 0 for x in v),
    'atlas': lambda v: isinstance(v, list) and len(v) == 2 and all(isinstance(x, int) and not isinstance(x, bool) and 1 <= x <= 64 for x in v),
    'atlas_pad': lambda v: _num(v) and 0 <= v <= 64,
    # the material polish (2026-11-28, docs/lighting.md ▸ The ambient's reflection, sheen and clearcoat)
    'sheen': lambda v: _num(v) and 0 <= v <= 1,
    'sheen_tint': lambda v: _num(v) and 0 <= v <= 1,
    'clearcoat': lambda v: _num(v) and 0 <= v <= 1,
    'clearcoat_roughness': lambda v: _num(v) and 0.03 <= v <= 1,
}


def bmat_extras(extras, stem=''):
    """The known .bmat keys in a material's glTF extras that pass their check ({} for none).
    A key that fails its check is reported and skipped."""
    out = {}
    for k, v in (extras or {}).items() if isinstance(extras, dict) else ():
        check = BMAT_EXTRAS.get(k)
        if check is None:
            continue
        if check(v):
            out[k] = bool(v) if k == 'cast_shadows' else v
        else:
            print(f'{stem}: material extras "{k}": {v!r} is not a valid value; ignored')
    return out


def node_matrix(n):
    if 'matrix' in n:
        return list(n['matrix'])
    tx, ty, tz = n.get('translation', [0, 0, 0])
    qx, qy, qz, qw = n.get('rotation', [0, 0, 0, 1])
    sx, sy, sz = n.get('scale', [1, 1, 1])
    r = [1 - 2 * (qy * qy + qz * qz), 2 * (qx * qy + qz * qw), 2 * (qx * qz - qy * qw),
         2 * (qx * qy - qz * qw), 1 - 2 * (qx * qx + qz * qz), 2 * (qy * qz + qx * qw),
         2 * (qx * qz + qy * qw), 2 * (qy * qz - qx * qw), 1 - 2 * (qx * qx + qy * qy)]
    return [r[0] * sx, r[1] * sx, r[2] * sx, 0, r[3] * sy, r[4] * sy, r[5] * sy, 0,
            r[6] * sz, r[7] * sz, r[8] * sz, 0, tx, ty, tz, 1]


def xform_point(m, p):
    return tuple(m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r] for r in range(3))


def normal_matrix(m):
    """The inverse transpose of the upper 3x3 (cofactors; the scale drops out on normalise)."""
    a = [[m[c * 4 + r] for c in range(3)] for r in range(3)]   # a[row][col]
    cof = [[0.0] * 3 for _ in range(3)]
    for r in range(3):
        for c in range(3):
            r1, r2 = [x for x in range(3) if x != r]
            c1, c2 = [x for x in range(3) if x != c]
            cof[r][c] = (-1) ** (r + c) * (a[r1][c1] * a[r2][c2] - a[r1][c2] * a[r2][c1])
    return cof


def xform_normal(cof, n):
    v = [cof[r][0] * n[0] + cof[r][1] * n[1] + cof[r][2] * n[2] for r in range(3)]
    l = math.sqrt(sum(x * x for x in v)) or 1.0
    return tuple(x / l for x in v)


def gather(gltf, binblob):
    """{material index (or None): (pos, nrm, uv, idx, joints, weights)} over every drawn node,
    in model space, in the order the materials are first met. Plus the names skipped, the
    collision proxies: (name, shape tag, model matrix, vertices in the node's own frame), and
    the lower levels of detail: {level: {material index: (pos, nrm, uv, idx)}}."""
    nodes = gltf.get('nodes', [])
    scenes = gltf.get('scenes') or []
    roots = scenes[gltf.get('scene', 0)]['nodes'] if scenes else \
        [i for i in range(len(nodes)) if not any(i in (n.get('children') or []) for n in nodes)]
    groups, order, skipped, proxies = {}, [], [], []
    lods = {}                                        # level -> {material: group}
    skins = []                                       # the skin indices met (one is supported)
    ident = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]

    def visit(i, parent, level=0):
        n = nodes[i]
        name = n.get('name') or (gltf['meshes'][n['mesh']].get('name') if 'mesh' in n else '') or ''
        lm = LOD_NODE.search(name)
        if lm:
            level = int(lm.group(1))                 # this node and its subtree are that level
        if SKIP_NODE.search(name):
            skipped.append(name)
            if PROXY_NODE.match(name) and 'mesh' in n:
                pm = mat_mul(parent, node_matrix(n))
                mesh = gltf['meshes'][n['mesh']]
                tag = (n.get('extras') or {}).get('collider') or (mesh.get('extras') or {}).get('collider')
                if not tag:
                    tag = 'convex' if name.upper().startswith('UCX_') else 'box'
                verts, tris = [], []
                for prim in mesh['primitives']:
                    if 'POSITION' not in prim.get('attributes', {}):
                        continue
                    base = len(verts)
                    pv = read_accessor(gltf, binblob, prim['attributes']['POSITION'])
                    verts.extend(pv)
                    ix = [k[0] for k in read_accessor(gltf, binblob, prim['indices'])] if 'indices' in prim \
                        else list(range(len(pv)))
                    tris.extend((base + ix[t], base + ix[t + 1], base + ix[t + 2]) for t in range(0, len(ix) - 2, 3))
                if verts:
                    proxies.append((name, str(tag).lower(), pm, verts, tris))
            return                                   # and its children: a proxy's subtree is the proxy
        m = mat_mul(parent, node_matrix(n))
        if 'mesh' in n:
            skin = n.get('skin')
            if skin is not None and skin not in skins:
                skins.append(skin)
            # a SKINNED mesh is drawn by its joints alone: glTF ignores the node's own transform
            pm = ident if skin is not None else m
            cof = normal_matrix(pm)
            for prim in gltf['meshes'][n['mesh']]['primitives']:
                if prim.get('mode', 4) != 4 or 'POSITION' not in prim.get('attributes', {}):
                    continue                             # triangles only
                at = prim['attributes']
                pos = [xform_point(pm, p) for p in read_accessor(gltf, binblob, at['POSITION'])]
                if 'NORMAL' in at:
                    nrm = [xform_normal(cof, v) for v in read_accessor(gltf, binblob, at['NORMAL'])]
                else:
                    nrm = [(0.0, 1.0, 0.0)] * len(pos)
                uv = read_accessor(gltf, binblob, at['TEXCOORD_0']) if 'TEXCOORD_0' in at else [(0.0, 0.0)] * len(pos)
                idx = [k[0] for k in read_accessor(gltf, binblob, prim['indices'])] if 'indices' in prim \
                    else list(range(len(pos)))
                # a node mirrored by a negative scale turns its triangles inside out: keep them facing out
                det = (pm[0] * (pm[5] * pm[10] - pm[9] * pm[6]) - pm[4] * (pm[1] * pm[10] - pm[9] * pm[2])
                       + pm[8] * (pm[1] * pm[6] - pm[5] * pm[2]))
                if det < 0:
                    idx = [idx[t + o] for t in range(0, len(idx) - 2, 3) for o in (0, 2, 1)]
                jnt = wgt = None
                if skin is not None and 'JOINTS_0' in at and 'WEIGHTS_0' in at:
                    jnt = [tuple(int(c) for c in j) for j in read_accessor(gltf, binblob, at['JOINTS_0'])]
                    wgt = read_accessor(gltf, binblob, at['WEIGHTS_0'])
                key = prim.get('material')
                if level:
                    lg = lods.setdefault(level, {})
                    if key not in lg:
                        lg[key] = ([], [], [], [], [], [])
                    g = lg[key]
                else:
                    if key not in groups:
                        groups[key] = ([], [], [], [], [], [])
                        order.append(key)
                    g = groups[key]
                base = len(g[0])
                g[0].extend(pos); g[1].extend(nrm); g[2].extend((u[0], u[1]) for u in uv)
                g[3].extend(base + k for k in idx)
                if jnt is not None or g[4]:
                    # a group that holds any skinned vertex holds joints for all of them; an
                    # unskinned one has weight 0 everywhere and draws where it was bound
                    pad = base - len(g[4])
                    g[4].extend([(0, 0, 0, 0)] * pad); g[5].extend([(0.0, 0.0, 0.0, 0.0)] * pad)
                    g[4].extend(jnt if jnt is not None else [(0, 0, 0, 0)] * len(pos))
                    g[5].extend(wgt if wgt is not None else [(0.0, 0.0, 0.0, 0.0)] * len(pos))
        for c in n.get('children') or []:
            visit(c, m, level)

    for r in roots:
        visit(r, ident)
    if not order and gltf.get('meshes'):            # a file with no scene graph: the first mesh, as before
        prim = gltf['meshes'][0]['primitives'][0]
        at = prim['attributes']
        pos = read_accessor(gltf, binblob, at['POSITION'])
        groups[prim.get('material')] = (pos, read_accessor(gltf, binblob, at['NORMAL']),
                                        [(u[0], u[1]) for u in read_accessor(gltf, binblob, at['TEXCOORD_0'])],
                                        [k[0] for k in read_accessor(gltf, binblob, prim['indices'])], [], [])
        order.append(prim.get('material'))
    for g in list(groups.values()) + [g for lg in lods.values() for g in lg.values()]:
        if g[4] and len(g[4]) < len(g[0]):          # unskinned triangles after the skinned ones
            pad = len(g[0]) - len(g[4])
            g[4].extend([(0, 0, 0, 0)] * pad); g[5].extend([(0.0, 0.0, 0.0, 0.0)] * pad)
    return [(k, groups[k]) for k in order], skipped, proxies, lods, skins


# ---- SKELETONS AND CLIPS (2026-11-26, docs/animation.md) ---------------------------
def mat_inv(m):
    """The inverse of a column-major 4x4 (Gauss-Jordan; the matrices here are affine)."""
    a = [[m[c * 4 + r] for c in range(4)] + [1.0 if r == k else 0.0 for k in range(4)] for r in range(4)]
    for c in range(4):
        piv = max(range(c, 4), key=lambda r: abs(a[r][c]))
        a[c], a[piv] = a[piv], a[c]
        d = a[c][c] or 1e-12
        a[c] = [x / d for x in a[c]]
        for r in range(4):
            if r != c and a[r][c]:
                f = a[r][c]
                a[r] = [x - f * y for x, y in zip(a[r], a[c])]
    return [a[r][4 + c] for c in range(4) for r in range(4)]


def quat_from_matrix(m):
    """The rotation of a column-major 4x4 whose columns may be scaled."""
    cols = [[m[c * 4 + r] for r in range(3)] for c in range(3)]
    sc = [math.sqrt(sum(x * x for x in col)) or 1.0 for col in cols]
    r = [[cols[c][rr] / sc[c] for c in range(3)] for rr in range(3)]   # r[row][col]
    tr = r[0][0] + r[1][1] + r[2][2]
    if tr > 0:
        k = math.sqrt(tr + 1.0) * 2
        q = ((r[2][1] - r[1][2]) / k, (r[0][2] - r[2][0]) / k, (r[1][0] - r[0][1]) / k, 0.25 * k)
    elif r[0][0] > r[1][1] and r[0][0] > r[2][2]:
        k = math.sqrt(1.0 + r[0][0] - r[1][1] - r[2][2]) * 2
        q = (0.25 * k, (r[0][1] + r[1][0]) / k, (r[0][2] + r[2][0]) / k, (r[2][1] - r[1][2]) / k)
    elif r[1][1] > r[2][2]:
        k = math.sqrt(1.0 + r[1][1] - r[0][0] - r[2][2]) * 2
        q = ((r[0][1] + r[1][0]) / k, 0.25 * k, (r[1][2] + r[2][1]) / k, (r[0][2] - r[2][0]) / k)
    else:
        k = math.sqrt(1.0 + r[2][2] - r[0][0] - r[1][1]) * 2
        q = ((r[0][2] + r[2][0]) / k, (r[1][2] + r[2][1]) / k, 0.25 * k, (r[1][0] - r[0][1]) / k)
    return q, sc


def node_trs(n):
    if 'matrix' in n:
        m = n['matrix']
        q, sc = quat_from_matrix(m)
        return [m[12], m[13], m[14]], list(q), sc
    return list(n.get('translation', [0, 0, 0])), list(n.get('rotation', [0, 0, 0, 1])), list(n.get('scale', [1, 1, 1]))


def slerp(a, b, t):
    d = sum(x * y for x, y in zip(a, b))
    if d < 0:
        b = [-x for x in b]
        d = -d
    if d > 0.9995:
        q = [x + (y - x) * t for x, y in zip(a, b)]
    else:
        th = math.acos(min(1.0, d))
        sa, sb = math.sin((1 - t) * th), math.sin(t * th)
        q = [(x * sa + y * sb) / math.sin(th) for x, y in zip(a, b)]
    l = math.sqrt(sum(x * x for x in q)) or 1.0
    return [x / l for x in q]


def sample_channel(times, values, interp, path, t):
    """A glTF sampler's value at time t: STEP holds, LINEAR lerps (slerps a rotation);
    CUBICSPLINE is read by its key values (the tangents are dropped)."""
    if interp == 'CUBICSPLINE':
        values = values[1::3]
    if t <= times[0] or len(times) == 1:
        return list(values[0])
    if t >= times[-1]:
        return list(values[-1])
    k = max(i for i in range(len(times)) if times[i] <= t)
    if interp == 'STEP':
        return list(values[k])
    u = (t - times[k]) / ((times[k + 1] - times[k]) or 1.0)
    a, b = values[k], values[k + 1]
    if path == 'rotation':
        return slerp(a, b, u)
    return [x + (y - x) * u for x, y in zip(a, b)]


def placement_matrix(xform):
    """The placement (recentre, scale, turn) as a column-major 4x4: the skeleton goes through it."""
    o = xform((0.0, 0.0, 0.0))
    cols = [[xform(e)[r] - o[r] for r in range(3)] for e in ((1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0))]
    return cols[0] + [0.0] + cols[1] + [0.0] + cols[2] + [0.0] + list(o) + [1.0]


def build_skeleton(gltf, binblob, skin_index, P, fps):
    """(skeleton dict, clip floats). Joint transforms stay in the file's units; the placement P
    is folded into the roots' parent matrix ("pre") and the inverse bind matrices, so a skinned
    vertex lands exactly where the placed bind-pose vertex is."""
    nodes = gltf['nodes']
    skin = gltf['skins'][skin_index]
    jn = list(skin['joints'])
    assert len(jn) <= MAX_JOINTS, f'{len(jn)} joints: the engine skins at most {MAX_JOINTS} (docs/animation.md)'
    parent_of = {}
    for i, n in enumerate(nodes):
        for c in n.get('children') or []:
            parent_of[c] = i
    jidx = {node: k for k, node in enumerate(jn)}
    Pinv = mat_inv(P)
    ident = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)
    ibms = read_accessor(gltf, binblob, skin['inverseBindMatrices']) if 'inverseBindMatrices' in skin \
        else [ident] * len(jn)
    joints = []
    for k, node in enumerate(jn):
        n = nodes[node]
        p = parent_of.get(node)
        while p is not None and p not in jidx:
            p = parent_of.get(p)
        t, r, sc = node_trs(n)
        j = {'name': n.get('name', f'joint{k}'), 'parent': jidx[p] if p is not None else -1,
             't': [round(x, 6) for x in t], 'r': [round(x, 7) for x in r], 's': [round(x, 6) for x in sc],
             'ibm': [round(x, 7) for x in mat_mul(list(ibms[k]), Pinv)]}
        if j['parent'] < 0:
            # a root joint: its non-joint ancestors' transform, then the placement
            anc = list(ident)
            q = parent_of.get(node)
            while q is not None:
                anc = mat_mul(node_matrix(nodes[q]), anc)
                q = parent_of.get(q)
            j['pre'] = [round(x, 7) for x in mat_mul(P, anc)]
        joints.append(j)
    sockets = []
    for i, n in enumerate(nodes):
        if SOCKET_NODE.match(n.get('name', '')) and parent_of.get(i) in jidx:
            sockets.append({'name': n['name'], 'joint': jidx[parent_of[i]],
                            'm': [round(x, 6) for x in node_matrix(n)]})
    floats, clips = [], []
    for a in gltf.get('animations') or []:
        chans = {}
        dur = 0.0
        for ch in a['channels']:
            tgt = ch['target']
            if tgt.get('node') not in jidx or tgt.get('path') not in ('translation', 'rotation', 'scale'):
                continue
            smp = a['samplers'][ch['sampler']]
            times = [x[0] for x in read_accessor(gltf, binblob, smp['input'])]
            vals = read_accessor(gltf, binblob, smp['output'])
            chans[(jidx[tgt['node']], tgt['path'])] = (times, vals, smp.get('interpolation', 'LINEAR'))
            dur = max(dur, times[-1])
        if not chans:
            continue
        frames = max(1, int(round(dur * fps))) + 1
        tracks = []
        for k in range(len(jn)):
            row = []
            for path in ('translation', 'rotation', 'scale'):
                c = chans.get((k, path))
                if not c:
                    row += [0, 0]                    # none: the joint's rest value
                    continue
                vals = [sample_channel(c[0], c[1], c[2], path, min(f / fps, dur)) for f in range(frames)]
                if all(max(abs(x - y) for x, y in zip(v, vals[0])) < 1e-6 for v in vals):
                    vals = vals[:1]                  # it never changes: one sample
                row += [len(floats), len(vals)]
                for v in vals:
                    floats.extend(v)
            tracks.append(row)
        clips.append({'name': a.get('name') or f'clip{len(clips)}', 'duration': round(dur, 6),
                      'frames': frames, 'tracks': tracks})
    return {'skel': 1, 'fps': fps, 'joints': joints, 'clips': clips, 'sockets': sockets}, floats


def skel_palette(skel, floats, clip=None, t=0.0):
    """The skinning matrices (column-major 4x4 each) of a pose: the rest pose, or a clip at t
    (nearest baked frame) - what the shells compute, for the importer's own checks and bounds."""
    js = skel['joints']
    depth = []
    for k in range(len(js)):
        n, q = 0, k
        while js[q]['parent'] >= 0:
            q = js[q]['parent']
            n += 1
        depth.append(n)
    world = [None] * len(js)
    f = min(int(round(t * skel['fps'])), clip['frames'] - 1) if clip else 0
    for k in sorted(range(len(js)), key=lambda k: depth[k]):
        j = js[k]
        trs = [j['t'], j['r'], j['s']]
        if clip:
            tr = clip['tracks'][k]
            for a, w in ((0, 3), (1, 4), (2, 3)):
                o, n = tr[2 * a], tr[2 * a + 1]
                if n:
                    i = min(f, n - 1)
                    trs[a] = list(floats[o + i * w: o + i * w + w])
        n = {'translation': trs[0], 'rotation': trs[1], 'scale': trs[2]}
        world[k] = mat_mul(world[j['parent']] if j['parent'] >= 0 else j['pre'], node_matrix(n))
    return [mat_mul(world[k], js[k]['ibm']) for k in range(len(js))]


def anim_bound(pos, jnt, wgt, skel, floats):
    """A sphere (centre, radius) around the part in EVERY pose its clips reach, so the renderer
    never culls a character that has stretched out of its bind-pose bounds (sampled: every 4th frame,
    a spread of the vertices; 5% margin)."""
    step = max(1, len(pos) // 400)
    vs = [(pos[i], jnt[i], wgt[i]) for i in range(0, len(pos), step)]
    lo = [min(p[a] for p, _, _ in vs) for a in range(3)]
    hi = [max(p[a] for p, _, _ in vs) for a in range(3)]
    c = [(lo[a] + hi[a]) / 2 for a in range(3)]
    r2 = max(sum((p[a] - c[a]) ** 2 for a in range(3)) for p, _, _ in vs)
    for clip in skel['clips']:
        for f in range(0, clip['frames'], 4):
            pal = skel_palette(skel, floats, clip, f / skel['fps'])
            for p, j, w in vs:
                tot = sum(w)
                if tot <= 1e-6:
                    continue
                o = [0.0, 0.0, 0.0]
                for a in range(4):
                    if w[a] <= 0:
                        continue
                    m = pal[j[a]]
                    for r in range(3):
                        o[r] += w[a] / tot * (m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r])
                r2 = max(r2, sum((o[a] - c[a]) ** 2 for a in range(3)))
    return [round(x, 5) for x in c], round(math.sqrt(r2) * 1.05, 5)


def skin_block(jnt, wgt, skel, floats):
    """The .bmesh version-2 trailer: 'SKIN' | joint count | json bytes | float count |
    joints u8x4 per vertex | weights u8x4 per vertex (sum 255) | skeleton JSON (4-aligned) |
    clip floats. A level of detail carries no skeleton (json 0): it uses its level 0's."""
    out = io.BytesIO()
    js = json.dumps(skel, separators=(',', ':')).encode('utf-8') if skel else b''
    js += b' ' * (-len(js) % 4)
    out.write(struct.pack('<4sIII', b'SKIN', len(skel['joints']) if skel else 0, len(js), len(floats)))
    q = []
    for j, w in zip(jnt, wgt):
        tot = sum(w)
        if tot <= 1e-6:
            q.append(((0, 0, 0, 0), (0, 0, 0, 0)))
            continue
        b = [int(round(255 * x / tot)) for x in w]
        b[max(range(4), key=lambda i: w[i])] += 255 - sum(b)   # the largest takes the rounding
        q.append((tuple(min(255, max(0, x)) for x in j), tuple(max(0, x) for x in b)))
    for j, _ in q:
        out.write(struct.pack('<4B', *j))
    for _, b in q:
        out.write(struct.pack('<4B', *b))
    out.write(js)
    out.write(struct.pack(f'<{len(floats)}f', *floats))
    return out.getvalue()


def quat_from_axes(x, y, z):
    """Unit quaternion (x, y, z, w) of the rotation whose COLUMNS are the orthonormal x, y, z."""
    m00, m11, m22 = x[0], y[1], z[2]
    tr = m00 + m11 + m22
    if tr > 0:
        S = math.sqrt(tr + 1.0) * 2
        q = ((y[2] - z[1]) / S, (z[0] - x[2]) / S, (x[1] - y[0]) / S, 0.25 * S)
    elif m00 > m11 and m00 > m22:
        S = math.sqrt(1.0 + m00 - m11 - m22) * 2
        q = (0.25 * S, (y[0] + x[1]) / S, (z[0] + x[2]) / S, (y[2] - z[1]) / S)
    elif m11 > m22:
        S = math.sqrt(1.0 + m11 - m00 - m22) * 2
        q = ((y[0] + x[1]) / S, 0.25 * S, (z[1] + y[2]) / S, (z[0] - x[2]) / S)
    else:
        S = math.sqrt(1.0 + m22 - m00 - m11) * 2
        q = ((z[0] + x[2]) / S, (z[1] + y[2]) / S, 0.25 * S, (x[1] - y[0]) / S)
    ln = math.sqrt(sum(c * c for c in q)) or 1.0
    q = tuple(c / ln for c in q)
    return q if q[3] >= 0 else tuple(-c for c in q)


def hull_text(local, tris, limit_v=32, limit_f=32):
    """A convex proxy's vertices (collider frame) and triangles as the engine's ConvexHull text:
    integer micrometres, '|', then the face loops, coplanar triangles merged into one polygon
    each (a 2-D convex hull in the plane). (text, vertices, faces), or None past the limits."""
    q = lambda x: int(round(x * 1e6))
    keys, uniq, remap = {}, [], []
    for v in local:                                   # glTF splits vertices per normal: merge them
        k = (q(v[0]) // 5, q(v[1]) // 5, q(v[2]) // 5)   # 5 um
        if k not in keys:
            keys[k] = len(uniq); uniq.append(v)
        remap.append(keys[k])
    if len(uniq) < 4 or len(uniq) > limit_v:
        return None
    c = [sum(v[i] for v in uniq) / len(uniq) for i in range(3)]
    sub = lambda a, b: [a[i] - b[i] for i in range(3)]
    cross = lambda a, b: [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
    dot = lambda a, b: sum(a[i] * b[i] for i in range(3))
    planes = []                                       # [(n, d, set of vertex indices)]
    for t in tris:
        a, b2, c2 = (remap[i] for i in t)
        if len({a, b2, c2}) < 3:
            continue
        n = cross(sub(uniq[b2], uniq[a]), sub(uniq[c2], uniq[a]))
        ln = dot(n, n) ** 0.5
        if ln < 1e-12:
            continue
        n = [x / ln for x in n]
        d = dot(n, uniq[a])
        if dot(n, c) > d:                              # point it outward
            n = [-x for x in n]; d = -d
        for pl in planes:
            if dot(pl[0], n) > 1 - 1e-5 and abs(pl[1] - d) < 1e-5:
                pl[2].update((a, b2, c2)); break
        else:
            planes.append((n, d, {a, b2, c2}))
    if len(planes) < 4 or len(planes) > limit_f:
        return None
    loops = []
    for n, d, idx in planes:
        # 2-D convex hull of the face's vertices, counter-clockwise seen from outside
        u = sub(uniq[next(iter(idx))], c)
        u = sub(u, [n[i] * dot(u, n) for i in range(3)])
        if dot(u, u) < 1e-18:
            u = [1, 0, 0] if abs(n[0]) < 0.9 else [0, 1, 0]
            u = sub(u, [n[i] * dot(u, n) for i in range(3)])
        lu = dot(u, u) ** 0.5; u = [x / lu for x in u]
        w = cross(n, u)
        pts = sorted(idx, key=lambda i: (dot(uniq[i], u), dot(uniq[i], w)))
        def turn(o, a, b3):
            return (dot(uniq[a], u) - dot(uniq[o], u)) * (dot(uniq[b3], w) - dot(uniq[o], w)) - \
                   (dot(uniq[a], w) - dot(uniq[o], w)) * (dot(uniq[b3], u) - dot(uniq[o], u))
        lower, upper = [], []
        for i in pts:
            while len(lower) >= 2 and turn(lower[-2], lower[-1], i) <= 1e-14: lower.pop()
            lower.append(i)
        for i in reversed(pts):
            while len(upper) >= 2 and turn(upper[-2], upper[-1], i) <= 1e-14: upper.pop()
            upper.append(i)
        ring = lower[:-1] + upper[:-1]
        if len(ring) >= 3:
            loops.append(ring)
    if len(loops) < 4:
        return None
    text = ' '.join(f'{q(v[0])} {q(v[1])} {q(v[2])}' for v in uniq) + ' | ' + \
        ', '.join(' '.join(str(i) for i in ring) for ring in loops)
    return text, len(uniq), len(loops)


def proxy_colliders(proxies, xform, s):
    """The proxies as engine colliders, in the PLACED model space (xform and s: the visual's)."""
    dot = lambda a, b: sum(a[i] * b[i] for i in range(3))
    unit = lambda a: [x / (math.sqrt(dot(a, a)) or 1.0) for x in a]
    out = []
    for name, tag, m, verts, tris in proxies:
        lo = [min(v[a] for v in verts) for a in range(3)]
        hi = [max(v[a] for v in verts) for a in range(3)]
        c_local = [(lo[a] + hi[a]) / 2 for a in range(3)]
        h_local = [(hi[a] - lo[a]) / 2 for a in range(3)]
        # the node frame's axes and scales (columns of the model matrix), orthonormalised:
        # a proxy turned by its node is an oriented box
        cols = [[m[c * 4 + r] for r in range(3)] for c in range(3)]
        scl = [math.sqrt(dot(col, col)) or 1.0 for col in cols]
        a0 = unit(cols[0])
        a1 = unit([cols[1][i] - a0[i] * dot(cols[1], a0) for i in range(3)])
        a2 = [a0[1] * a1[2] - a0[2] * a1[1], a0[2] * a1[0] - a0[0] * a1[2], a0[0] * a1[1] - a0[1] * a1[0]]
        centre = xform(xform_point(m, c_local))
        half = [h_local[a] * scl[a] * s for a in range(3)]
        axes = [list(xform(a, True)) for a in (a0, a1, a2)]   # the placement's turn, no scale
        rec = {'name': name, 'source': tag}
        hull = None
        if tag == 'convex':
            # the proxy's own vertices, in the collider's frame (placed, then onto its axes)
            local = []
            for v in verts:
                w = xform(xform_point(m, v))
                d = [w[i] - centre[i] for i in range(3)]
                local.append(tuple(sum(d[i] * a[i] for i in range(3)) for a in axes))
            hull = hull_text(local, tris)
            if hull is None:
                print(f'{name}: a convex proxy past the engine\'s hull limits (32 vertices, 32 faces) '
                      f'or degenerate - read as its box', file=sys.stderr)
        if hull is not None:
            rec.update(shape='convex', half=[round(h, 6) for h in half], hull=hull[0],
                       hull_vertices=hull[1], hull_faces=hull[2])
        elif tag == 'capsule':
            k = max(range(3), key=lambda a: half[a])
            r = max(half[(k + 1) % 3], half[(k + 2) % 3])
            # the engine's capsule runs along its local Y; (X, Y, Z) = (a[k+2], a[k], a[k+1])
            # keeps the frame right-handed
            axes = [axes[(k + 2) % 3], axes[k], axes[(k + 1) % 3]]
            rec.update(shape='capsule', radius=round(r, 6), half_segment=round(max(0.0, half[k] - r), 6))
        else:
            # A box is its own mirror image: when its axes are the world's, signed and
            # permuted (the placement's 180° turn does exactly that), it IS the world-axis box
            # with its extents permuted — say so, rather than carry a turn that means nothing.
            perm = [max(range(3), key=lambda w: abs(a[w])) for a in axes]
            if sorted(perm) == [0, 1, 2] and all(abs(abs(a[w]) - 1) < 1e-6 for a, w in zip(axes, perm)):
                h2 = [0.0, 0.0, 0.0]
                for i, w in enumerate(perm):
                    h2[w] = half[i]
                half, axes = h2, [[1, 0, 0], [0, 1, 0], [0, 0, 1]]
            rec.update(shape='box', half=[round(h, 6) for h in half])
        rec['pos'] = [round(c, 6) + 0.0 for c in centre]          # + 0.0: no -0.0 in the file
        rec['rot'] = [round(c, 6) + 0.0 for c in quat_from_axes(*axes)]
        out.append(rec)
    return out


def placement(parts, origin, length, forward):
    """The transform every part (and every collision proxy) is placed by: (xform, scale).
    xform(v) recentres (origin 'center'), scales and turns the front to -Z; xform(n, True) only
    turns."""
    allp = [p for _, g in parts for p in g[0]]
    mins = [min(p[a] for p in allp) for a in range(3)]
    maxs = [max(p[a] for p in allp) for a in range(3)]
    center = [(mins[a] + maxs[a]) / 2 for a in range(3)] if origin == 'center' else [0.0, 0.0, 0.0]
    longest = max(maxs[a] - mins[a] for a in range(3)) or 1.0
    s = length / longest if length > 0 else 1.0

    def xform(v, is_normal=False):
        x, y, z = v if is_normal else [(v[a] - center[a]) * s for a in range(3)]
        # rotate source forward axis onto -Z (Y-up preserved)
        if forward == '+x':   x, z = z, -x        # +X → -Z
        elif forward == '-x': x, z = -z, x        # -X → -Z
        elif forward == '+z': x, z = -x, -z       # +Z → -Z
        return (x, y, z)                          # -z: already -Z
    return xform, s


def write_bmesh(path, pos, nrm, uv, idx, tex_bytes, skin=b''):
    """magic 'BMSH' u32 | version u32 | vert_count u32 | index_count u32 | tex_bytes u32 |
    verts (pos3 nrm3 uv2 f32) | indices u16 (4-byte aligned) | texture | (version 2, 4-aligned)
    the skin trailer (skin_block). Returns the size."""
    out = io.BytesIO()
    out.write(struct.pack('<4sIIII', b'BMSH', 2 if skin else 1, len(pos), len(idx), len(tex_bytes)))
    for p, n, t in zip(pos, nrm, uv):
        out.write(struct.pack('<8f', *p, *n, t[0], t[1]))
    out.write(struct.pack(f'<{len(idx)}H', *idx))
    if len(idx) % 2: out.write(b'\0\0')
    out.write(tex_bytes)
    if skin:
        out.write(b'\0' * (-out.tell() % 4))
        out.write(skin)
    with open(path, 'wb') as f:
        f.write(out.getvalue())
    return out.tell()


def read_glb(path):
    data = open(path, 'rb').read()
    magic, _ver, _length = struct.unpack('<III', data[:12])
    assert magic == 0x46546C67, 'not a GLB'
    off = 12
    gltf, binblob = None, b''
    while off < len(data):
        clen, ctype = struct.unpack('<II', data[off:off + 8])
        chunk = data[off + 8: off + 8 + clen]
        if ctype == 0x4E4F534A: gltf = json.loads(chunk)
        elif ctype == 0x004E4942: binblob = chunk
        off += 8 + clen + (-clen % 4)
    return gltf, binblob


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('src'); ap.add_argument('dst')
    ap.add_argument('--length', type=float, default=4.5,
                    help='longest axis, in world units; 0 keeps the authored size')
    ap.add_argument('--forward', default='+z', choices=['+x', '-x', '+z', '-z'],
                    help="which source axis is the model's front "
                         "(glTF's convention is +Z, hence the default)")
    ap.add_argument('--origin', default='center', choices=['center', 'authored'],
                    help='center: on the bounds (the default); authored: keep the glTF origin')
    ap.add_argument('--texsize', type=int, default=512)
    ap.add_argument('--mapsize', type=int, default=1024,
                    help='largest side of the material maps written beside the mesh')
    # MAP FORMATS (2026-11-28, docs/lighting.md ▸ Import): what the material maps beside the mesh
    # are written as. png (the default, as ever) or webp, which is LOSSLESS for the data maps:
    # normal and ORM hold independent per-channel data, and lossy WebP/JPEG subsample chroma
    # (YUV 4:2:0), which bleeds one channel into another. Lossless WebP is usually 25-40% smaller
    # than PNG with identical pixels. Emissive goes with them.
    # avif444: LOSSY but with NO chroma subsampling (YUV 4:4:4), at --map-quality: a fraction of
    # lossless WebP's size (an ORM map of a large kit about a fifth) with small per-channel error
    # (measured in Edge at q80 on independent channels: 3-5 of 255 at worst; 4:2:0 was 137). For
    # when the download matters more than exact data. Edge/Chrome 121+, Firefox 93+, Safari 16+.
    ap.add_argument('--map-format', default='png', choices=['png', 'webp', 'avif444'],
                    help='normal, ORM and emissive maps: png (default), lossless webp, or avif444 (lossy, 4:4:4)')
    ap.add_argument('--map-quality', type=int, default=85,
                    help='quality of --map-format avif444, 1..100 (default 85)')
    # the base colour map (written only when the source is larger than the mesh's embedded copy):
    # jpeg (the default, as ever) or lossy webp, both at --base-quality
    ap.add_argument('--base-format', default='jpeg', choices=['jpeg', 'webp'],
                    help='the base colour map: jpeg (default) or lossy webp')
    ap.add_argument('--base-quality', type=int, default=88,
                    help='quality of the lossy base colour map, 1..100 (default 88)')
    ap.add_argument('--no-material', action='store_true',
                    help='write the .bmesh only, no .bmat and no maps')
    ap.add_argument('--anim-fps', type=float, default=30.0,
                    help="the rate a skinned model's clips are baked at")
    args = ap.parse_args()

    data = open(args.src, 'rb').read()
    magic, _ver, _length = struct.unpack('<III', data[:12])
    assert magic == 0x46546C67, 'not a GLB'
    off = 12
    gltf, binblob = None, b''
    while off < len(data):
        clen, ctype = struct.unpack('<II', data[off:off + 8])
        chunk = data[off + 8: off + 8 + clen]
        if ctype == 0x4E4F534A: gltf = json.loads(chunk)
        elif ctype == 0x004E4942: binblob = chunk
        off += 8 + clen + (-clen % 4)

    parts, skipped, proxies, lods, skins = gather(gltf, binblob)
    assert parts, 'no drawable triangles (every mesh node is a COL_/SOCKET_/LOD proxy?)'

    # --- place: one transform for every part, so the parts reassemble ---
    xform, s = placement(parts, args.origin, args.length, args.forward)
    skel, clip_floats = None, []
    if skins:
        if len(skins) > 1:
            print(f'{len(skins)} skins in the file: only the first is used (docs/animation.md)', file=sys.stderr)
        skel, clip_floats = build_skeleton(gltf, binblob, skins[0], placement_matrix(xform), args.anim_fps)

    def image_of(ref):
        """The PIL image a glTF textureInfo points at (EXT_texture_webp too)."""
        tex = gltf['textures'][ref['index']]
        # EXT_texture_webp: the image lives under the extension.
        source = tex.get('source',
                 tex.get('extensions', {}).get('EXT_texture_webp', {}).get('source'))
        img_def = gltf['images'][source]
        bv = gltf['bufferViews'][img_def['bufferView']]
        raw = binblob[bv.get('byteOffset', 0): bv.get('byteOffset', 0) + bv['byteLength']]
        return Image.open(io.BytesIO(raw))

    stem0 = os.path.splitext(os.path.basename(args.dst))[0]
    outdir = os.path.dirname(os.path.abspath(args.dst))
    report = []
    for pi, (mat_index, (pos, nrm, uv, idx, jnt, wgt)) in enumerate(parts):
        stem = stem0 if pi == 0 else f'{stem0}-{pi}'
        assert len(pos) < 65536, f'{stem}: {len(pos)} vertices — a part must fit u16 indices (split it in the DCC)'
        pos = [xform(p) for p in pos]
        nrm = [xform(n, True) for n in nrm]
        mat = gltf['materials'][mat_index] if mat_index is not None and gltf.get('materials') else {}
        pbr = mat.get('pbrMetallicRoughness', {})

        # --- base color texture → JPEG ---
        tex_bytes = b''
        base_src = None
        if 'baseColorTexture' in pbr:
            base_src = image_of(pbr['baseColorTexture']).convert('RGB')
            img = base_src.copy()
            img.thumbnail((args.texsize, args.texsize))
            buf = io.BytesIO()
            img.save(buf, 'JPEG', quality=82)
            tex_bytes = buf.getvalue()

        # --- the material asset (.bmat + maps), beside the mesh ---
        wrote = []
        if mat_index is not None and mat and not args.no_material:
            ms = (args.mapsize, args.mapsize)

            # kind: 'base' (lossy: --base-format at --base-quality) or 'data' (normal, ORM,
            # emissive: --map-format, lossless either way); suffix without its extension
            def save(img, suffix, kind):
                img = img.copy()
                img.thumbnail(ms)
                q = max(1, min(100, args.base_quality))
                if kind == 'base':
                    ext, fmt, opts = ('.webp', 'WEBP', {'quality': q, 'method': 6}) if args.base_format == 'webp'                         else ('.jpg', 'JPEG', {'quality': q})
                else:
                    if args.map_format == 'webp':
                        ext, fmt, opts = '.webp', 'WEBP', {'lossless': True, 'quality': 100, 'method': 6}
                    elif args.map_format == 'avif444':
                        ext, fmt, opts = '.avif', 'AVIF', {'quality': max(1, min(100, args.map_quality)),
                                                           'subsampling': '4:4:4'}
                    else:
                        ext, fmt, opts = '.png', 'PNG', {}
                name = stem + suffix + ext
                img.save(os.path.join(outdir, name), fmt, **opts)
                wrote.append(name)
                return name

            bcf = pbr.get('baseColorFactor', [1, 1, 1, 1])
            ext = mat.get('extensions', {})
            wrap = 'repeat'                          # glTF's default addressing
            if 'baseColorTexture' in pbr:
                smp = gltf['textures'][pbr['baseColorTexture']['index']].get('sampler')
                if smp is not None:
                    wrap = WRAP.get((gltf.get('samplers') or [{}])[smp].get('wrapS', 10497), 'repeat')
            d = {
                'bmat': 1,
                # glTF factors are linear; the engine authors colour in display space (as
                # MeshRenderer.tint is), so they are encoded on the way in
                'base_color': [round(max(0.0, c) ** (1 / 2.2), 4) for c in bcf[:3]],
                'base_map': '', 'normal_map': '', 'normal_scale': 1.0, 'orm_map': '',
                'roughness': float(pbr.get('roughnessFactor', 1.0)),
                'metallic': float(pbr.get('metallicFactor', 1.0)),
                'occlusion_strength': 1.0,
                'emissive': [round(max(0.0, c) ** (1 / 2.2), 4) for c in mat.get('emissiveFactor', [0, 0, 0])],
                'emissive_strength': float(ext.get('KHR_materials_emissive_strength', {}).get('emissiveStrength', 1.0)),
                'emissive_map': '', 'uv_scale': [1, 1], 'wrap': wrap,
                'source': os.path.basename(args.src) + (f" : {mat.get('name')}" if mat.get('name') else ''),
            }
            if base_src is not None and max(base_src.size) > args.texsize:
                d['base_map'] = save(base_src, '_base', 'base')
            if 'normalTexture' in mat:
                d['normal_map'] = save(image_of(mat['normalTexture']).convert('RGB'), '_normal', 'data')
                d['normal_scale'] = float(mat['normalTexture'].get('scale', 1.0))
            mr = image_of(pbr['metallicRoughnessTexture']).convert('RGB') if 'metallicRoughnessTexture' in pbr else None
            occ = image_of(mat['occlusionTexture']).convert('RGB') if 'occlusionTexture' in mat else None
            if mr is not None or occ is not None:
                size = max(im.size for im in (mr, occ) if im is not None)
                white = Image.new('L', size, 255)
                if occ is not None:
                    r = occ.resize(size).split()[0]
                else:
                    # glTF leaves R of the metallic-roughness texture unused; a kit that packs
                    # AO there (R AO, G rough, B metal) is honoured, an exporter that wrote 0
                    # there is not (that would black out the ambient light)
                    mr_r = mr.resize(size).split()[0]
                    r = mr_r if mr_r.getextrema()[1] > 8 else white
                g = mr.resize(size).split()[1] if mr is not None else white
                b = mr.resize(size).split()[2] if mr is not None else white
                d['orm_map'] = save(Image.merge('RGB', (r, g, b)), '_orm', 'data')
                # occlusion lives in R when the file says so — its own texture, or an ORM
                # packed into the metallic-roughness image (R = AO by the kit's convention)
                d['occlusion_strength'] = float(mat['occlusionTexture'].get('strength', 1.0)) \
                    if occ is not None else (1.0 if r is not white else 0.0)
            coverage = 1.0
            if 'emissiveTexture' in mat:
                emi = image_of(mat['emissiveTexture']).convert('RGB')
                d['emissive_map'] = save(emi, '_emissive', 'data')
                small = emi.convert('L').resize((64, 64))
                coverage = sum(small.histogram()[65:]) / (64 * 64)          # share of the surface that glows
            # CASTS NO SHADOW (docs/lighting.md ▸ The material asset): glass and flames would throw a solid
            # shadow they do not have. Transparent = alpha BLEND, KHR_materials_transmission, or a
            # material NAMED as glass; emissive-dominant = a strong glow over most of the surface
            # (a flame part — not a candle stand whose atlas glows in one corner). The .bmat's
            # "cast_shadows" overrides either way.
            ef = mat.get('emissiveFactor', [0, 0, 0])
            glow = (0.2126 * ef[0] + 0.7152 * ef[1] + 0.0722 * ef[2]) * d['emissive_strength']
            why = ('transparent (alpha blend)' if mat.get('alphaMode') == 'BLEND' else
                   'transparent (transmission)' if 'KHR_materials_transmission' in ext else
                   'glass (by name)' if re.search(r'glass', mat.get('name', ''), re.I) else
                   'emissive-dominant' if glow >= 0.5 and coverage >= 0.5 else '')
            d['cast_shadows'] = not why
            # GLASS (2026-11-28, docs/lighting.md ▸ Glass): a blended material's base-colour alpha, or
            # 1 - its transmission, becomes "opacity" (written only under 1: the default is opaque)
            op = 1.0
            if mat.get('alphaMode') == 'BLEND':
                op = float(((mat.get('pbrMetallicRoughness') or {}).get('baseColorFactor') or [1, 1, 1, 1])[3])
            if 'KHR_materials_transmission' in ext:
                op = min(op, 1.0 - float(ext['KHR_materials_transmission'].get('transmissionFactor', 0.0)))
            if op < 0.999:
                d['opacity'] = round(max(0.0, op), 3)
            # THE SOURCE'S OWN .bmat KEYS (2026-11-28): a material's glTF extras (Blender's custom
            # properties) may carry engine material keys that glTF has no word for. The known ones
            # are taken, checked by type, over what was inferred, so a re-import keeps them.
            taken = bmat_extras(mat.get('extras'), stem)
            if 'cast_shadows' in taken:
                why = ''
            d.update(taken)
            if why:
                print(f'{stem}: cast_shadows off - {why} (set "cast_shadows": true in the .bmat to keep them)')
            with open(os.path.join(outdir, stem + '.bmat'), 'w', encoding='utf-8', newline='\n') as f:
                json.dump(d, f, indent=2, ensure_ascii=False)
                f.write('\n')
            wrote.insert(0, stem + '.bmat')

        # --- write .bmesh ---
        path = os.path.join(outdir, stem + '.bmesh')
        sk = b''
        if skel and jnt:
            bc, br = anim_bound(pos, jnt, wgt, skel, clip_floats)
            sk = skin_block(jnt, wgt, dict(skel, bound={'c': bc, 'r': br}), clip_floats)
        size = write_bmesh(path, pos, nrm, uv, idx, tex_bytes, sk)
        report.append(f'{path}: {len(pos)} verts, {len(idx)//3} tris, '
                      f'tex {len(tex_bytes)//1024} KB, total {size//1024} KB'
                      + (f'; material: {", ".join(wrote)}' if wrote else '')
                      + (f'; skinned: {len(skel["joints"])} joints, clips '
                         + ', '.join(f'{c["name"]} {c["duration"]:.2f}s' for c in skel['clips']) if sk else ''))
        # --- its lower levels of detail: the same material's triangles in each LOD node,
        # through the same placement; no texture (the renderer draws a level with level 0's)
        for level in sorted(lods):
            g = lods[level].get(mat_index)
            lpath = os.path.join(outdir, f'{stem}_LOD{level}.bmesh')
            if g and g[3]:
                assert len(g[0]) < 65536, f'{stem}_LOD{level}: {len(g[0])} vertices - split it in the DCC'
                lsk = skin_block(g[4], g[5], None, []) if (skel and g[4]) else b''
                write_bmesh(lpath, [xform(p) for p in g[0]], [xform(n, True) for n in g[1]], g[2], g[3], b'', lsk)
                report.append(f'{lpath}: {len(g[0])} verts, {len(g[3])//3} tris (level {level})')
            else:
                # this level drops the part: a mesh that draws nothing (one degenerate triangle)
                write_bmesh(lpath, [(0.0, 0.0, 0.0)] * 3, [(0.0, 1.0, 0.0)] * 3, [(0.0, 0.0)] * 3, [0, 1, 2], b'')
                report.append(f'{lpath}: empty (level {level} has no triangles of this material)')
    # LOD triangles in a material level 0 never uses have no part to belong to
    for level in sorted(lods):
        stray = [k for k in lods[level] if k not in [p[0] for p in parts]]
        if stray:
            print(f'level {level}: material(s) {stray} are not in level 0 - those triangles are dropped',
                  file=sys.stderr)
    # a re-export with fewer levels leaves none of the old ones behind
    for pi in range(len(parts)):
        stem = stem0 if pi == 0 else f'{stem0}-{pi}'
        for f in os.listdir(outdir):
            m = re.match(re.escape(stem) + r'_LOD([1-9]\d*)\.bmesh$', f)
            if m and int(m.group(1)) not in lods:
                os.remove(os.path.join(outdir, f))
    # --- the collision proxies, through the SAME placement as the visual parts ---
    cpath = os.path.join(outdir, stem0 + '.colliders.json')
    if proxies:
        cols = proxy_colliders(proxies, xform, s)
        with open(cpath, 'w', encoding='utf-8', newline='\n') as f:
            json.dump({'colliders': 1, 'source': os.path.basename(args.src), 'origin': args.origin,
                       'scale': round(s, 6), 'list': cols}, f, indent=2)
            f.write('\n')
        report.append(f'{cpath}: {len(cols)} collider(s) from ' + ', '.join(c['name'] for c in cols))
    elif os.path.exists(cpath):
        os.remove(cpath)                             # a re-export without proxies leaves none behind
    for line in report:
        print(line)
    if skipped:
        print('skipped (not drawn): ' + ', '.join(skipped))
    print(f'origin {args.origin}, scale {s:.4g}' + (f', {len(parts)} parts' if len(parts) > 1 else '')
          + (f', {len(lods)} lower level(s) of detail' if lods else ''))


if __name__ == '__main__':
    main()
