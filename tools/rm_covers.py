#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""THE REACTION MASS COVERS, on the front boards of its volumes (the author, 2026-12-21: "Fit them"): one painted cover per
chapter (made in Tripo Studio from the author's character cards), on every volume of that chapter, the front board only.

  - SM_RM_CoverBoard: a flat quad, its face +X, from y 0 to 1 and z -0.5 to 0.5 (its picture upright, read from +X: the
    form x volumes' front board is their +X face, their spine at +Z). Each volume scales it to its own board
    (tools/rooms_reaction_mass.py: cover_board) and sets it just off the board, a child of the book: it goes into the hand.
  - RM_Cover_<Part>_<n>: one material a chapter, its image project/assets/RM_Cover_<Part>_<n>.jpg (the author's: all rights
    reserved, REUSE.toml).

    python tools/rm_covers.py <folder of RM_Cover_<Part>_<Roman>.jpg>    the images (600 x 800) and materials
    python tools/rm_covers.py --mesh                                     project/assets/models/SM_RM_CoverBoard.glb"""
import json
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS = os.path.join(ROOT, 'project', 'assets')
ROMAN = ['I', 'II', 'III', 'IV', 'V']
W, H = 600, 800


def mesh(name='SM_RM_CoverBoard'):
    """A one-sided quad, as glTF. SM_RM_CoverBoard: x 0, y 0..1, z -0.5..0.5, normal +X; u runs along -Z (right as seen from
    +X), v down. SM_RM_SpineLabel: z 0, x and y -0.5..0.5, normal +Z, its u in 2..3 -- the binding material's second region,
    the number plates (bliss/docs/lighting.md, Material regions): with a volume's numeral cell at variant3 it shows that
    volume's number ("I.1"), as the house's bound books do (the import turns a model half round: +X/+Z become -X/-Z)."""
    if name == 'SM_RM_SpineLabel':
        pos = [(-0.5, -0.5, 0), (0.5, -0.5, 0), (0.5, 0.5, 0), (-0.5, 0.5, 0)]
        nrm = [(0, 0, 1)] * 4
        uv = [(2.0, 1), (2.999, 1), (2.999, 0), (2.0, 0)]
    else:
        pos = [(0, 0, 0.5), (0, 0, -0.5), (0, 1, -0.5), (0, 1, 0.5)]
        nrm = [(1, 0, 0)] * 4
        uv = [(0, 1), (1, 1), (1, 0), (0, 0)]
    idx = [0, 1, 2, 0, 2, 3]
    blob = b''.join(struct.pack('<3f', *p) for p in pos) + b''.join(struct.pack('<3f', *n) for n in nrm) + \
        b''.join(struct.pack('<2f', *t) for t in uv) + b''.join(struct.pack('<H', i) for i in idx)
    blob += b'\0' * (-len(blob) % 4)
    J = {'asset': {'version': '2.0', 'generator': 'tools/rm_covers.py'},
         'scene': 0, 'scenes': [{'nodes': [0]}], 'nodes': [{'name': name, 'mesh': 0}],
         'meshes': [{'name': name, 'primitives': [{'attributes': {'POSITION': 0, 'NORMAL': 1, 'TEXCOORD_0': 2},
                                                                'indices': 3, 'material': 0}]}],
         'materials': [{'name': 'RM_CoverBoard', 'pbrMetallicRoughness': {'metallicFactor': 0.0, 'roughnessFactor': 0.7}}],
         'buffers': [{'byteLength': len(blob)}],
         'bufferViews': [{'buffer': 0, 'byteOffset': 0, 'byteLength': 48, 'target': 34962},
                         {'buffer': 0, 'byteOffset': 48, 'byteLength': 48, 'target': 34962},
                         {'buffer': 0, 'byteOffset': 96, 'byteLength': 32, 'target': 34962},
                         {'buffer': 0, 'byteOffset': 128, 'byteLength': 12, 'target': 34963}],
         'accessors': [{'bufferView': 0, 'componentType': 5126, 'count': 4, 'type': 'VEC3',
                        'min': [min(q[i] for q in pos) for i in range(3)], 'max': [max(q[i] for q in pos) for i in range(3)]},
                       {'bufferView': 1, 'componentType': 5126, 'count': 4, 'type': 'VEC3'},
                       {'bufferView': 2, 'componentType': 5126, 'count': 4, 'type': 'VEC2'},
                       {'bufferView': 3, 'componentType': 5123, 'count': 6, 'type': 'SCALAR'}]}
    js = json.dumps(J, separators=(',', ':')).encode()
    js += b' ' * (-len(js) % 4)
    out = struct.pack('<III', 0x46546C67, 2, 12 + 8 + len(js) + 8 + len(blob)) + struct.pack('<II', len(js), 0x4E4F534A) + js + \
        struct.pack('<II', len(blob), 0x004E4942) + blob
    p = os.path.join(ASSETS, 'models', name + '.glb')
    open(p, 'wb').write(out)
    print('wrote', os.path.relpath(p, ROOT))


def spine_title():
    """THE SPINE'S TITLE (the approved plate, art's look 3: "REACTION MASS" over the volume's number): one small texture shared by
    every volume, in the house's paper number-plate look (art/tools/bindings.py numeral_atlas: #E4DAC0, ink #2A241E, a ruled
    box), the spine title's Cinzel. Its material repeats: the label quad's U runs 2..3, which a material without regions wraps."""
    from PIL import Image, ImageDraw, ImageFont
    S_ = 256
    img = Image.new('RGB', (S_, S_), (228, 218, 192))
    d = ImageDraw.Draw(img)
    ink = (42, 36, 30)
    d.rectangle((8, 8, S_ - 9, S_ - 9), outline=ink, width=10)
    f = ImageFont.truetype(os.path.join(ROOT, 'art', 'fonts', 'cinzel', 'Cinzel[wght].ttf'), 10)
    for size in range(80, 10, -1):
        f = ImageFont.truetype(os.path.join(ROOT, 'art', 'fonts', 'cinzel', 'Cinzel[wght].ttf'), size)
        try:
            f.set_variation_by_axes([700])
        except Exception:
            pass
        if d.textlength('REACTION', font=f) <= S_ - 56:
            break
    d.text((S_ / 2, S_ * 0.36), 'REACTION', font=f, fill=ink, anchor='mm')
    d.text((S_ / 2, S_ * 0.66), 'MASS', font=f, fill=ink, anchor='mm')
    img.resize((128, 128), Image.LANCZOS).save(os.path.join(ASSETS, 'RM_SpineTitle.png'))
    mat = {'bmat': 1, 'base_color': [1.0, 1.0, 1.0], 'base_map': 'RM_SpineTitle.png', 'normal_map': '', 'normal_scale': 1.0,
           'orm_map': '', 'roughness': 0.55, 'metallic': 0.0, 'occlusion_strength': 1.0, 'emissive': [0.0, 0.0, 0.0],
           'emissive_strength': 1.0, 'emissive_map': '', 'uv_scale': [1, 1], 'wrap': 'repeat',
           'source': 'Reaction Mass: the spine title on the volumes\' plates (tools/rm_covers.py)', 'cast_shadows': False}
    open(os.path.join(ASSETS, 'RM_SpineTitle.bmat'), 'w', encoding='utf-8', newline='\n').write(json.dumps(mat, indent=2) + '\n')
    print('wrote RM_SpineTitle')


def covers(src):
    from PIL import Image
    n = 0
    for f in sorted(os.listdir(src)):
        if not (f.startswith('RM_Cover_') and f.endswith('.jpg')):
            continue
        part, roman = f[:-4].split('_')[2:4]
        name = f'RM_Cover_{part}_{ROMAN.index(roman) + 1}'
        im = Image.open(os.path.join(src, f)).convert('RGB').resize((W, H), Image.LANCZOS)
        im.save(os.path.join(ASSETS, name + '.jpg'), quality=86, optimize=True)
        mat = {'bmat': 1, 'base_color': [1.0, 1.0, 1.0], 'base_map': name + '.jpg', 'normal_map': '', 'normal_scale': 1.0,
               'orm_map': '', 'roughness': 0.72, 'metallic': 0.0, 'occlusion_strength': 1.0, 'emissive': [0.0, 0.0, 0.0],
               'emissive_strength': 1.0, 'emissive_map': '', 'uv_scale': [1, 1], 'wrap': 'clamp',
               'source': f'Reaction Mass: the cover of {part} {roman} (the author\'s: all rights reserved)', 'cast_shadows': False}
        open(os.path.join(ASSETS, name + '.bmat'), 'w', encoding='utf-8', newline='\n').write(json.dumps(mat, indent=2) + '\n')
        n += 1
    print(f'rm_covers: {n} covers')
    return 0 if n == 22 else 1


if __name__ == '__main__':
    if '--mesh' in sys.argv:
        mesh()
        mesh('SM_RM_SpineLabel')
        spine_title()
        sys.exit(0)
    sys.exit(covers(sys.argv[1]))
