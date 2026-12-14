#!/usr/bin/env python3
"""Give a whole bookcase a finished back (no Tripo, no re-fit): the faces on the case's back plane are repainted in the
baked textures as a plain panelled back in the design's own wood colour (art-themed, 2026-12-07).

Some Tripo models came back with a pale, blotchy or untextured rear (back_finished false); a case standing at a wall-run
end or alone shows it. This post-pass:
- finds the visual mesh's triangles that face backward (+Y in Blender, -Z in glTF) and lie on the back plane;
- rasterises their UV triangles into a mask (grown a few texels for the bake margin);
- basecolor: the design's median wood colour (the texels outside the mask) with gentle vertical board lines and grain
  noise; normal: flat; ORM: AO kept, roughness 0.75, metal 0;
- writes the three images back into the glb (rebuilding the binary chunk) and into art/textures/baked/.
Colliders, sockets and every other byte of the mesh are untouched.

    python -I art/tools/finish_bookcase_backs.py [--tol 0.08] <Name> [<Name> ...]     # e.g. Bindery_2 Bindery_2_Oversize

Stdlib + Pillow only.
"""
import io
import json
import os
import random
import statistics
import struct
import sys
from array import array

from PIL import Image, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
MODELS = os.path.join(REPO, 'project', 'assets', 'models')
BAKED = os.path.join(REPO, 'art', 'textures', 'baked')
BACK_TOL = 0.03                  # m: how close to the back plane a triangle must lie
GROW = 5                         # texels the mask grows by (the bake margin)


def read_glb(p):
    d = open(p, 'rb').read()
    jl = struct.unpack('<I', d[12:16])[0]
    g = json.loads(d[20:20 + jl])
    b0 = 20 + jl
    bl = struct.unpack('<I', d[b0:b0 + 4])[0]
    return g, d[b0 + 8:b0 + 8 + bl]


def write_glb(p, g, views):
    """views: the new bytes of every bufferView, in order; offsets are recomputed, 4-byte aligned."""
    out = bytearray()
    for i, v in enumerate(views):
        out += b'\0' * ((4 - len(out) % 4) % 4)
        g['bufferViews'][i]['byteOffset'] = len(out)
        g['bufferViews'][i]['byteLength'] = len(v)
        out += v
    out += b'\0' * ((4 - len(out) % 4) % 4)
    g['buffers'][0]['byteLength'] = len(out)
    j = json.dumps(g, separators=(',', ':')).encode('utf-8')
    j += b' ' * ((4 - len(j) % 4) % 4)
    total = 12 + 8 + len(j) + 8 + len(out)
    open(p, 'wb').write(struct.pack('<III', 0x46546C67, 2, total) + struct.pack('<II', len(j), 0x4E4F534A) + j +
                        struct.pack('<II', len(out), 0x004E4942) + bytes(out))


def accessor(g, b, idx):
    a = g['accessors'][idx]
    v = g['bufferViews'][a['bufferView']]
    off = v.get('byteOffset', 0) + a.get('byteOffset', 0)
    n = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}[a['type']]
    code = {5126: 'f', 5125: 'I', 5123: 'H', 5121: 'B'}[a['componentType']]
    size = {'f': 4, 'I': 4, 'H': 2, 'B': 1}[code]
    st = v.get('byteStride', n * size)
    out = []
    for i in range(a['count']):
        arr = array(code)
        arr.frombytes(b[off + i * st:off + i * st + n * size])
        out.append(list(arr))
    return out


def finish(name):
    p = os.path.join(MODELS, f'SM_Bookcase_{name}.glb')
    g, b = read_glb(p)
    node = next(nd for nd in g['nodes'] if nd.get('name') == f'SM_Bookcase_{name}')
    prim = g['meshes'][node['mesh']]['primitives'][0]
    P = accessor(g, b, prim['attributes']['POSITION'])
    UV = accessor(g, b, prim['attributes']['TEXCOORD_0'])
    I = [i[0] for i in accessor(g, b, prim['indices'])]
    zmin = min(q[2] for q in P)
    tris = []
    for t in range(0, len(I), 3):
        a, c, e = P[I[t]], P[I[t + 1]], P[I[t + 2]]
        u = [c[k] - a[k] for k in range(3)]
        w = [e[k] - a[k] for k in range(3)]
        nz = u[0] * w[1] - u[1] * w[0]
        ln = sum(x * x for x in (u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], nz)) ** 0.5 or 1.0
        if nz / ln < -0.7 and max(a[2], c[2], e[2]) < zmin + BACK_TOL:
            tris.append((I[t], I[t + 1], I[t + 2]))
    imgs = {im['name'].rsplit('_', 1)[-1]: k for k, im in enumerate(g['images'])}
    views = [bytes(b[v.get('byteOffset', 0):v.get('byteOffset', 0) + v['byteLength']]) for v in g['bufferViews']]
    base = Image.open(io.BytesIO(views[g['images'][imgs['basecolor']]['bufferView']])).convert('RGBA')
    W, H = base.size
    mask = Image.new('L', (W, H), 0)
    dr = ImageDraw.Draw(mask)
    for tri in tris:
        dr.polygon([(UV[i][0] * W, UV[i][1] * H) for i in tri], fill=255)
    mask = mask.filter(ImageFilter.MaxFilter(2 * GROW + 1))
    mpx = mask.load()
    bpx = base.load()
    outside = [bpx[x, y][:3] for y in range(0, H, 4) for x in range(0, W, 4) if not mpx[x, y] and sum(bpx[x, y][:3]) > 60]
    wood = tuple(int(statistics.median(c[k] for c in outside)) for k in range(3)) if outside else (110, 72, 44)
    rng = random.Random(7)
    covered = 0
    for y in range(H):
        for x in range(W):
            if mpx[x, y]:
                covered += 1
                f = 0.93 + 0.07 * rng.random()
                if x % 64 < 2:
                    f *= 0.8                     # board joints (texture space; the faces are flat panels)
                bpx[x, y] = tuple(int(min(255, ch * f)) for ch in wood) + (255,)
    nrm = Image.open(io.BytesIO(views[g['images'][imgs['normal']]['bufferView']])).convert('RGB')
    orm = Image.open(io.BytesIO(views[g['images'][imgs['orm']]['bufferView']])).convert('RGB')
    flat = Image.new('RGB', (W, H), (128, 128, 255))
    nrm.paste(flat, (0, 0), mask)
    r, _, _ = orm.split()
    orm2 = Image.merge('RGB', (r, Image.new('L', (W, H), 191), Image.new('L', (W, H), 0)))
    orm.paste(orm2, (0, 0), mask)
    for kind, im in (('basecolor', base.convert('RGB')), ('normal', nrm), ('orm', orm)):
        buf = io.BytesIO()
        im.save(buf, 'PNG')
        views[g['images'][imgs[kind]]['bufferView']] = buf.getvalue()
        im.save(os.path.join(BAKED, f'SM_Bookcase_{name}_{kind}.png'))
    write_glb(p, g, views)
    return len(tris), covered / (W * H), wood


if __name__ == '__main__':
    args = sys.argv[1:]
    if '--tol' in args:                          # a cornice or plinth back a few cm in front of the back plane
        k = args.index('--tol')
        BACK_TOL = float(args[k + 1])
        del args[k:k + 2]
    for nm in args:
        n, frac, wood = finish(nm)
        print(f'{nm:28s} {n} back triangles, {frac * 100:.1f}% of the texture repainted, wood {wood}')
