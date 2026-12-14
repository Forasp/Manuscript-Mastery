#!/usr/bin/env python3
"""Fill a whole bookcase's bake-miss texels with its own wood (art-themed, 2026-12-07): the black-mirror inner backs.

fit_whole_bookcase.py lays its own flat parts (the inner back panel, shelf boards, cubby dividers) and joins them to the
cut Tripo shell with the materials cleared, so bake_from's interior fill (material slot 1) never ran for them. Where the
selected-to-active bake from the Tripo source found nothing, every map stayed empty: basecolor black, roughness 0,
metal 0, i.e. a black mirror (174 of 216 cases' inner backs, the survey in the side-session notes).

This post-pass finds those texels and paints them the way bake_from's interior fill would have:
- a bake miss: inside the visual mesh's UV islands (grown 3 texels for the bilinear edge), basecolor black (sum < 24)
  AND ORM roughness 0 AND metal 0. Painted texels (finish_bookcase_backs' outer backs) and real dark texture are kept.
- basecolor: the design's median wood (the island texels that are not misses) with faint grain and vertical board
  joints every 64 texels. No AO fold since 2026-12-07 (design ruling: no baked lighting; the AO was stripped, ORM.R = 255);
- normal: flat; ORM: R kept, roughness 0.75, metal 0.
Writes the images back into the glb (binary chunk rebuilt) and, where a baked set exists, art/textures/baked/.
Mesh, UVs, colliders, sockets untouched.

    python -I art/tools/fill_bake_misses.py [--preview <dir>] <SM_Bookcase_*.glb> [...]

Stdlib + Pillow only.
"""
import io
import os
import random
import statistics
import sys

from PIL import Image, ImageDraw, ImageFilter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from finish_bookcase_backs import BAKED, accessor, read_glb, write_glb  # noqa: E402

GROW = 3


def fill(path, preview=None):
    stem = os.path.splitext(os.path.basename(path))[0]
    g, b = read_glb(path)
    node = next(nd for nd in g['nodes'] if nd.get('name') == stem)
    prim = g['meshes'][node['mesh']]['primitives'][0]
    UV = accessor(g, b, prim['attributes']['TEXCOORD_0'])
    I = [i[0] for i in accessor(g, b, prim['indices'])]
    imgs = {im['name'].rsplit('_', 1)[-1]: k for k, im in enumerate(g['images'])}
    views = [bytes(b[v.get('byteOffset', 0):v.get('byteOffset', 0) + v['byteLength']]) for v in g['bufferViews']]

    def img(kind):
        return Image.open(io.BytesIO(views[g['images'][imgs[kind]]['bufferView']])).convert('RGB')
    base, orm, nrm = img('basecolor'), img('orm'), img('normal')
    W, H = base.size
    isl = Image.new('L', (W, H), 0)
    dr = ImageDraw.Draw(isl)
    for t in range(0, len(I), 3):
        dr.polygon([(UV[i][0] * W, UV[i][1] * H) for i in I[t:t + 3]], fill=255)
    isl = isl.filter(ImageFilter.MaxFilter(2 * GROW + 1))
    ip, bp, op, npx = isl.load(), base.load(), orm.load(), nrm.load()
    miss = []
    good = []
    for y in range(H):
        for x in range(W):
            if not ip[x, y]:
                continue
            c = bp[x, y]
            o = op[x, y]
            if sum(c) < 24 and o[1] == 0 and o[2] == 0:
                miss.append((x, y))
            elif (x & 3) == 0 and (y & 3) == 0 and sum(c) > 60:
                good.append(c)
    if not miss:
        return stem, 0, None
    wood = tuple(int(statistics.median(c[k] for c in good)) for k in range(3)) if good else (110, 72, 44)
    rng = random.Random(11)
    for x, y in miss:
        f = 0.93 + 0.07 * rng.random()
        if x % 64 < 2:
            f *= 0.8
        bp[x, y] = tuple(int(min(255, ch * f + 0.5)) for ch in wood)
        npx[x, y] = (128, 128, 255)
        op[x, y] = (op[x, y][0], 191, 0)
    out = {'basecolor': base, 'orm': orm, 'normal': nrm}
    if preview:
        os.makedirs(preview, exist_ok=True)
        for kind, im in out.items():
            im.save(os.path.join(preview, f'{stem}_{kind}.png'))
    else:
        for kind, im in out.items():
            buf = io.BytesIO()
            im.save(buf, 'PNG')
            views[g['images'][imgs[kind]]['bufferView']] = buf.getvalue()
            png = os.path.join(BAKED, f'{stem}_{kind}.png')
            in_project = os.path.normcase(os.path.abspath(os.path.dirname(path))).endswith(
                os.path.normcase(os.path.join('project', 'assets', 'models')))
            if in_project and os.path.exists(png):      # a scratch copy never touches the project's baked PNGs
                im.save(png)
        write_glb(path, g, views)
    return stem, len(miss), wood


if __name__ == '__main__':
    args = sys.argv[1:]
    preview = None
    if '--preview' in args:
        k = args.index('--preview')
        preview = args[k + 1]
        del args[k:k + 2]
    for p in args:
        stem, n, wood = fill(p, preview)
        print(f'{stem:44s} {n} bake-miss texels filled' + (f', wood {wood}' if wood else ''))
