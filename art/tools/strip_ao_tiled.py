#!/usr/bin/env python3
"""Strip AO from the tiled path and the loose ORM sets (art-themed, 2026-12-07): the director's no-baked-lighting ruling.

texture_tool.py wrote a height-derived AO into each tiled material's ORM.R (not folded into the base colour), and
book_covers.py did the same for the book sources. This pass:

1. art/textures/materials/<mat>_orm.png, art/textures/books/*_orm.png, project/assets/KIT_MM_*_orm.png and
   project/assets/bind_band_*_orm.webp (lossless): R = 255, G and B untouched.
2. project/assets/models/tiled/*.glb: each embedded <mat>_orm image is re-encoded from its stripped source
   (art/textures/materials/<mat>_orm.png, resized to the embedded size) as lossless WebP: lossy WebP's 4:2:0 chroma
   bleeds roughness and metal into R (250-255, not 255; cover_arrays.py notes the same for covers). An embedded baked atlas (<SM_Name>_basecolor/_orm with no material
   source) takes its basecolor and ORM from the already stripped project/assets/models/<SM_Name>.glb.
3. art/textures/baked/SK_Novel*_Mesh_{basecolor,orm}.png (bake_prop's names for the Novel meshes, unlike their glbs'):
   the 0.55 + 0.45 * AO fold divided out of the basecolor, ORM.R = 255.
JSON and every non-image byte of each glb are untouched.

    python art/tools/strip_ao_tiled.py           (needs numpy: run without -I)
"""
import glob
import io
import os
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from finish_bookcase_backs import read_glb, write_glb  # noqa: E402

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
MAT = os.path.join(REPO, 'art', 'textures', 'materials')
ASSETS = os.path.join(REPO, 'project', 'assets')
BAKED = os.path.join(REPO, 'art', 'textures', 'baked')


def white_r(im):
    a = np.array(im.convert('RGB'))
    a[..., 0] = 255
    return Image.fromarray(a, 'RGB')


def is_white(im):
    return im.convert('RGB').getchannel('R').getextrema() == (255, 255)


def strip_files():
    n = 0
    pats = [os.path.join(MAT, '*_orm.png'), os.path.join(REPO, 'art', 'textures', 'books', '*_orm.png'),
            os.path.join(ASSETS, 'KIT_MM_*_orm.png')]
    for p in sorted(f for pat in pats for f in glob.glob(pat)):
        im = Image.open(p)
        if not is_white(im):
            white_r(im).save(p)
            n += 1
    for p in sorted(glob.glob(os.path.join(ASSETS, 'bind_band_*_orm.webp'))):
        im = Image.open(p)
        if not is_white(im):
            white_r(im).save(p, lossless=True)
            n += 1
    print('loose ORM files stripped:', n)


def webp(im, lossless=False):
    buf = io.BytesIO()
    if lossless:
        im.save(buf, 'WEBP', lossless=True)
    else:
        im.save(buf, 'WEBP', quality=90)
    return buf.getvalue()


def glb_image(path, name):
    g, b = read_glb(path)
    i = next(i for i in g['images'] if i['name'] == name)
    v = g['bufferViews'][i['bufferView']]
    o = v.get('byteOffset', 0)
    return Image.open(io.BytesIO(bytes(b[o:o + v['byteLength']]))).convert('RGB')


def strip_tiled():
    cache = {}
    n_glb = n_img = 0
    for path in sorted(glob.glob(os.path.join(ASSETS, 'models', 'tiled', '*.glb'))):
        try:
            g, b = read_glb(path)
        except Exception:
            print('skip (not a glb, e.g. an LFS pointer):', os.path.basename(path))
            continue
        views = [bytes(b[v.get('byteOffset', 0):v.get('byteOffset', 0) + v['byteLength']]) for v in g['bufferViews']]
        changed = False
        for im in g.get('images', []):
            name = im.get('name', '')
            kind = name.rsplit('_', 1)[-1]
            stem = name[:-len(kind) - 1]
            cur = Image.open(io.BytesIO(views[im['bufferView']]))
            src = os.path.join(MAT, f'{name}.png')
            if kind == 'orm' and os.path.exists(src):
                key = (name, cur.size)
                if key not in cache:
                    cache[key] = webp(white_r(white_r(Image.open(src)).resize(cur.size, Image.LANCZOS)), True)
                new = cache[key]
            elif kind in ('orm', 'basecolor') and stem.startswith('SM_') and \
                    os.path.exists(os.path.join(ASSETS, 'models', stem + '.glb')):
                key = (name, cur.size)
                if key not in cache:
                    s = glb_image(os.path.join(ASSETS, 'models', stem + '.glb'), name)
                    if kind == 'orm' and not is_white(s):
                        raise SystemExit(f'{stem}.glb is not stripped yet')
                    cache[key] = webp(s.resize(cur.size, Image.LANCZOS), kind == 'orm')
                new = cache[key]
            else:
                if kind == 'orm' and not is_white(cur):
                    print('  no source for', name, 'in', os.path.basename(path), '- R set to 255 in place')
                    new = webp(white_r(cur), True)
                elif kind == 'orm' and cur.format == 'WEBP' and not is_white(cur.convert('RGB')):
                    new = webp(white_r(cur), True)
                else:
                    continue
            views[im['bufferView']] = new
            changed = True
            n_img += 1
        if changed:
            write_glb(path, g, views)
            n_glb += 1
    print(f'tiled glbs rewritten: {n_glb}, images replaced: {n_img}')


def strip_novel_baked():
    for orm_p in sorted(glob.glob(os.path.join(BAKED, 'SK_Novel*_Mesh_orm.png'))):
        base_p = orm_p[:-len('orm.png')] + 'basecolor.png'
        orm = np.array(Image.open(orm_p).convert('RGB'))
        if orm[..., 0].min() == 255:
            continue                                    # already stripped: never divide twice
        base = Image.open(base_p)
        b = np.array(base.convert('RGB'), np.float32)
        f = 0.55 + 0.45 * orm[..., :1] / 255.0
        b = np.clip(b / f + 0.5, 0, 255).astype(np.uint8)
        orm[..., 0] = 255
        Image.fromarray(b, 'RGB').save(base_p)
        Image.fromarray(orm, 'RGB').save(orm_p)
        print('baked set stripped:', os.path.basename(base_p)[:-14])


if __name__ == '__main__':
    strip_files()
    strip_novel_baked()
    strip_tiled()
