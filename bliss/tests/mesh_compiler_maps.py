#!/usr/bin/env python3
"""THE MATERIAL MAPS' FORMATS (tools/mesh_compiler.py --map-format / --base-format; 2026-11-28).

Builds a small textured GLB here (a quad with base colour, metallic-roughness, normal and
emissive textures), compiles it three ways into a scratch folder and checks:
  * the default writes what it always wrote: <part>_base.jpg, _normal.png, _orm.png, _emissive.png,
    and the .bmat names them;
  * --map-format webp writes the normal, ORM and emissive maps as LOSSLESS WebP (a VP8L stream),
    pixel for pixel the PNG's, names them in the .bmat, and leaves the base map a JPEG;
  * --base-format webp writes the base map as LOSSY WebP (a VP8 stream) at --base-quality;
  * the .bmesh is byte-identical in all three (the map format touches only the maps).
Run: python tests/mesh_compiler_maps.py   (needs Pillow with WebP; ctest mesh_compiler_maps)
"""
import io
import json
import os
import struct
import subprocess
import sys
import tempfile

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
COMPILER = os.path.join(HERE, '..', 'tools', 'mesh_compiler.py')


def png_bytes(img):
    b = io.BytesIO()
    img.save(b, 'PNG')
    return b.getvalue()


def make_glb(path):
    # four textures, smooth enough to compress and distinct per channel (a packed map's channels
    # are independent data: a lossy format would bleed them into one another)
    base = Image.new('RGB', (1024, 1024))
    base.putdata([((x * 7) % 256, (y * 5) % 256, ((x ^ y) * 3) % 256) for y in range(1024) for x in range(1024)])
    nrm = Image.new('RGB', (256, 256))
    nrm.putdata([(128 + (x % 64) - 32, 128 + (y % 32) - 16, 255 - (x + y) % 40) for y in range(256) for x in range(256)])
    mr = Image.new('RGB', (256, 256))
    mr.putdata([(0, (x * 2) % 256, 255 if (x // 32 + y // 32) % 2 else 0) for y in range(256) for x in range(256)])
    emi = Image.new('RGB', (128, 128))
    emi.putdata([(255 if (x - 64) ** 2 + (y - 64) ** 2 < 900 else 0, 120, 0) for y in range(128) for x in range(128)])
    images = [png_bytes(i) for i in (base, mr, nrm, emi)]

    pos = [(-1, 0, -1), (1, 0, -1), (1, 0, 1), (-1, 0, 1)]
    nor = [(0, 1, 0)] * 4
    uv = [(0, 0), (1, 0), (1, 1), (0, 1)]
    idx = [0, 1, 2, 0, 2, 3]
    blob = b''.join(struct.pack('<3f', *p) for p in pos)
    o_nrm = len(blob); blob += b''.join(struct.pack('<3f', *n) for n in nor)
    o_uv = len(blob); blob += b''.join(struct.pack('<2f', *t) for t in uv)
    o_idx = len(blob); blob += struct.pack('<6H', *idx) + b'\0\0'
    views = [{'buffer': 0, 'byteOffset': 0, 'byteLength': 48}, {'buffer': 0, 'byteOffset': o_nrm, 'byteLength': 48},
             {'buffer': 0, 'byteOffset': o_uv, 'byteLength': 32}, {'buffer': 0, 'byteOffset': o_idx, 'byteLength': 12}]
    imgs = []
    for data in images:
        while len(blob) % 4:
            blob += b'\0'
        views.append({'buffer': 0, 'byteOffset': len(blob), 'byteLength': len(data)})
        imgs.append({'bufferView': len(views) - 1, 'mimeType': 'image/png'})
        blob += data
    while len(blob) % 4:
        blob += b'\0'
    gltf = {
        'asset': {'version': '2.0'}, 'scene': 0, 'scenes': [{'nodes': [0]}], 'nodes': [{'mesh': 0, 'name': 'Quad'}],
        'meshes': [{'primitives': [{'attributes': {'POSITION': 0, 'NORMAL': 1, 'TEXCOORD_0': 2}, 'indices': 3, 'material': 0}]}],
        'accessors': [
            {'bufferView': 0, 'componentType': 5126, 'count': 4, 'type': 'VEC3', 'min': [-1, 0, -1], 'max': [1, 0, 1]},
            {'bufferView': 1, 'componentType': 5126, 'count': 4, 'type': 'VEC3'},
            {'bufferView': 2, 'componentType': 5126, 'count': 4, 'type': 'VEC2'},
            {'bufferView': 3, 'componentType': 5123, 'count': 6, 'type': 'SCALAR'}],
        'bufferViews': views, 'buffers': [{'byteLength': len(blob)}],
        'images': imgs, 'textures': [{'source': i} for i in range(4)],
        'materials': [{'name': 'Test', 'pbrMetallicRoughness': {'baseColorTexture': {'index': 0},
                                                               'metallicRoughnessTexture': {'index': 1}},
                       'normalTexture': {'index': 2}, 'emissiveTexture': {'index': 3}, 'emissiveFactor': [1, 1, 1]}],
    }
    js = json.dumps(gltf).encode()
    while len(js) % 4:
        js += b' '
    total = 12 + 8 + len(js) + 8 + len(blob)
    with open(path, 'wb') as f:
        f.write(struct.pack('<III', 0x46546C67, 2, total))
        f.write(struct.pack('<II', len(js), 0x4E4F534A) + js)
        f.write(struct.pack('<II', len(blob), 0x004E4942) + blob)


def run(glb, outdir, *extra):
    os.makedirs(outdir, exist_ok=True)
    dst = os.path.join(outdir, 'quad.bmesh')
    subprocess.run([sys.executable, COMPILER, glb, dst, '--length', '2', *extra], check=True, capture_output=True)
    return json.load(open(os.path.join(outdir, 'quad.bmat'))), open(dst, 'rb').read()


def webp_kind(path):
    head = open(path, 'rb').read(16)
    assert head[:4] == b'RIFF' and head[8:12] == b'WEBP', f'{path} is not WebP'
    return head[12:16].decode()                       # 'VP8L' lossless, 'VP8 ' lossy


def main():
    fails = []
    check = lambda ok, msg: (print(('  ok - ' if ok else '  FAIL - ') + msg), ok or fails.append(msg))
    with tempfile.TemporaryDirectory() as tmp:
        glb = os.path.join(tmp, 'quad.glb')
        make_glb(glb)
        d0, m0 = run(glb, os.path.join(tmp, 'png'))
        d1, m1 = run(glb, os.path.join(tmp, 'webp'), '--map-format', 'webp')
        d2, m2 = run(glb, os.path.join(tmp, 'base'), '--map-format', 'webp', '--base-format', 'webp', '--base-quality', '80')
        d3, m3 = run(glb, os.path.join(tmp, 'avif'), '--map-format', 'avif444', '--map-quality', '85')
        keys = ('base_map', 'normal_map', 'orm_map', 'emissive_map')
        check([d0[k] for k in keys] == ['quad_base.jpg', 'quad_normal.png', 'quad_orm.png', 'quad_emissive.png'],
              f'the default writes and names what it always did: {[d0[k] for k in keys]}')
        check([d1[k] for k in keys] == ['quad_base.jpg', 'quad_normal.webp', 'quad_orm.webp', 'quad_emissive.webp'],
              f'--map-format webp names the data maps .webp and keeps the base a JPEG: {[d1[k] for k in keys]}')
        sizes = []
        for k in ('normal_map', 'orm_map', 'emissive_map'):
            pp, wp = os.path.join(tmp, 'png', d0[k]), os.path.join(tmp, 'webp', d1[k])
            same = Image.open(pp).convert('RGB').tobytes() == Image.open(wp).convert('RGB').tobytes()
            kind = webp_kind(wp)
            check(kind == 'VP8L' and same, f'{d1[k]}: lossless WebP ({kind}), pixel for pixel the PNG')
            sizes.append(f'{k[:-4]} {os.path.getsize(pp)} -> {os.path.getsize(wp)} B')
        print('    sizes (png -> webp): ' + ', '.join(sizes))
        bp = os.path.join(tmp, 'base', d2['base_map'])
        check(d2['base_map'] == 'quad_base.webp' and webp_kind(bp) == 'VP8 ' and Image.open(bp).size == (1024, 1024),
              f'--base-format webp writes the base map as lossy WebP ({d2["base_map"]}, '
              f'{os.path.getsize(bp)} B against the JPEG\'s {os.path.getsize(os.path.join(tmp, "png", d0["base_map"]))} B)')
        # avif444: lossy, but with no chroma subsampling: every channel close to the PNG on its own
        errs = []
        for k in ('normal_map', 'orm_map', 'emissive_map'):
            ap = os.path.join(tmp, 'avif', d3[k])
            head = open(ap, 'rb').read(12)
            a = Image.open(ap).convert('RGB').tobytes()
            p = Image.open(os.path.join(tmp, 'png', d0[k])).convert('RGB').tobytes()
            worst = max(abs(x - y) for x, y in zip(a, p))
            mean = sum(abs(x - y) for x, y in zip(a, p)) / len(a)
            errs.append(f'{k[:-4]} max {worst} mean {mean:.2f}')
            check(d3[k].endswith('.avif') and head[4:12] == b'ftypavif' and mean < 2.0 and worst <= 48,
                  f'{d3[k]}: AVIF 4:4:4, every channel near the PNG (max {worst}, mean {mean:.2f} of 255)')
        check(d3['base_map'] == 'quad_base.jpg', '--map-format avif444 leaves the base map a JPEG')
        check(m0 == m1 == m2 == m3, 'the .bmesh is byte-identical whatever the map format')
        check(all(d0[k] == d1[k] == d2[k] for k in d0 if k not in keys), 'every other .bmat key is the same')
    if fails:
        print(f'mesh_compiler_maps: {len(fails)} failure(s)')
        sys.exit(1)
    print('mesh_compiler_maps: ALL PASS')


if __name__ == '__main__':
    main()
