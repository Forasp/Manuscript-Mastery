# SPDX-License-Identifier: MIT
# SPDX-FileCopyrightText: 2026 Forasp
"""Usage: python art/tools/swatch_tiled.py [glb ...]    (default: every project/assets/models/tiled/*.glb)

Every tiled-kit material that has a flat colour and no base-colour texture gets one: an 8x8
solid swatch of that colour (sRGB PNG), and its baseColorFactor becomes white (alpha kept).

Why: the engine's mesh compiler embeds a part's base-colour texture in its .bmesh, and the
game draws a part from that embedded texture. A part whose material has only a factor (iron
fittings, bell bronze, curtain velvet, glass, wax, ...) has no embedded texture, so it draws
white in the game (found 2026-11-26: the Music Room's bells and the Dream Gallery's curtain
doors). With a swatch, the .bmesh and the .bmat both carry the colour, so it is right
whichever path draws it. Idempotent: a material that already has a texture is left alone.
export_tiled() in art/blender/scripts/mm_common.py runs this on every glb it writes."""
import glob
import json
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
TILED = os.path.join(HERE, '..', '..', 'project', 'assets', 'models', 'tiled')
SIZE = 8


def to_srgb(c):
    c = max(0.0, min(1.0, c))
    return 12.92 * c if c <= 0.0031308 else 1.055 * c ** (1 / 2.4) - 0.055


def swatch(rgb):
    """An 8x8 solid RGB PNG, written by hand (Blender's Python has no PIL)."""
    px = bytes(round(255 * to_srgb(c)) for c in rgb)
    raw = b''.join(b'\x00' + px * SIZE for _ in range(SIZE))

    def chunk(tag, body):
        return struct.pack('>I', len(body)) + tag + body + struct.pack('>I', zlib.crc32(tag + body) & 0xFFFFFFFF)
    head = struct.pack('>IIBBBBB', SIZE, SIZE, 8, 2, 0, 0, 0)
    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', head) + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b'')


def process(path):
    data = open(path, 'rb').read()
    magic, ver, _ = struct.unpack('<III', data[:12])
    assert magic == 0x46546C67 and ver == 2, path
    jlen, jtype = struct.unpack('<II', data[12:20])
    gltf = json.loads(data[20:20 + jlen])
    off = 20 + jlen
    blen, btype = struct.unpack('<II', data[off:off + 8])
    assert btype == 0x004E4942, path
    binbuf = bytearray(data[off + 8:off + 8 + blen])
    done = []
    for mat in gltf.get('materials', []):
        pbr = mat.setdefault('pbrMetallicRoughness', {})
        if 'baseColorTexture' in pbr:
            continue
        f = pbr.get('baseColorFactor', [1, 1, 1, 1])
        png = swatch(f[:3])
        binbuf += b'\0' * (-len(binbuf) % 4)
        gltf.setdefault('bufferViews', []).append({'buffer': 0, 'byteOffset': len(binbuf), 'byteLength': len(png)})
        binbuf += png
        gltf.setdefault('images', []).append({'name': mat.get('name', 'swatch') + '_swatch', 'mimeType': 'image/png',
                                              'bufferView': len(gltf['bufferViews']) - 1})
        samplers = gltf.setdefault('samplers', [])
        samplers.append({'magFilter': 9729, 'minFilter': 9987, 'wrapS': 10497, 'wrapT': 10497})
        gltf.setdefault('textures', []).append({'sampler': len(samplers) - 1, 'source': len(gltf['images']) - 1})
        pbr['baseColorTexture'] = {'index': len(gltf['textures']) - 1}
        pbr['baseColorFactor'] = [1.0, 1.0, 1.0, f[3] if len(f) > 3 else 1.0]
        done.append(mat.get('name'))
    if not done:
        return []
    binbuf += b'\0' * (-len(binbuf) % 4)
    gltf['buffers'][0]['byteLength'] = len(binbuf)
    js = json.dumps(gltf, separators=(',', ':')).encode()
    js += b' ' * (-len(js) % 4)
    total = 12 + 8 + len(js) + 8 + len(binbuf)
    out = (struct.pack('<III', 0x46546C67, 2, total) + struct.pack('<II', len(js), 0x4E4F534A) + js
           + struct.pack('<II', len(binbuf), 0x004E4942) + bytes(binbuf))
    open(path, 'wb').write(out)
    return done


if __name__ == '__main__':
    paths = sys.argv[1:] or sorted(glob.glob(os.path.join(TILED, '*.glb')))
    n = 0
    for p in paths:
        d = process(p)
        if d:
            n += 1
            print(os.path.basename(p), ', '.join(d))
    print(n, 'glbs given swatches')
