#!/usr/bin/env python3
"""Recompose a shipped glb's basecolor and ORM from a fresh AO bake (art-themed, 2026-12-07): the AO fix.

Until 2026-12-07 bake_from (art/blender/scripts/fit_tripo_bookcase.py) baked AO with the Tripo source still in the
scene, so AO came out black in camouflage patches. The bad AO went into ORM.R and, through bake_from's fold
`base *= 0.6 + 0.4 * AO` (art-bible: AO painted into the albedo; art-pipeline 4: some AO folded into the base colour),
into the basecolor. The old AO is still in ORM.R, so the clean colour comes back exactly enough:

    clean = base / (0.6 + 0.4 * old_ao);  base' = clean * (0.6 + 0.4 * new_ao);  ORM.R = new_ao

(8-bit stored values, the space the fold was done in). Texels finish_bookcase_backs repainted after the fold (flat
normal, ORM G 191 / B 0, on the back plane) were never multiplied: they keep their colour and take only the new AO.
Mesh, UVs, colliders, sockets and every other byte of the glb are untouched.

    python -I art/tools/rebake_ao.py <ao_dir> [--preview <dir>] <SM_Name.glb path> [...]

<ao_dir> holds <stem>_ao.png from art/blender/scripts/bake_ao_only.py. With --strip in place of <ao_dir>, the new AO
is white everywhere: the fold comes out of the basecolor and ORM.R becomes 255. That is the no-baked-lighting
ruling (design ruling, 2026-12-07): no AO in any texture; crevice darkening is the engine's live SSAO only.

    python -I art/tools/rebake_ao.py --strip [--preview <dir>] <SM_Name.glb path> [...]

--fold A,B (default 0.6,0.4) names the fold that was applied, base = clean * (A + B * AO): bake_from used 0.6,0.4,
mm_common.bake_prop (kit atlases, Novel, documents) 0.55,0.45, the Tripo keeper (tk_bake) 0.7,0.3.

--preview writes <stem>_basecolor.png and
<stem>_orm.png to <dir> and leaves the glb and art/textures/baked/ alone (the spot check).
Stdlib + Pillow only.
"""
import io
import os
import sys

from PIL import Image, ImageDraw, ImageFilter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from finish_bookcase_backs import BAKED, accessor, read_glb, write_glb  # noqa: E402

BACK_TOL = 0.25          # m: wide enough for every --tol the back pass used (0.03, 0.08, 0.2)


def back_mask(g, b, stem, W, H):
    """UV mask of the visual mesh's back-facing triangles near the back plane (as finish_bookcase_backs finds them)."""
    node = next(nd for nd in g['nodes'] if nd.get('name') == stem)
    prim = g['meshes'][node['mesh']]['primitives'][0]
    P = accessor(g, b, prim['attributes']['POSITION'])
    UV = accessor(g, b, prim['attributes']['TEXCOORD_0'])
    I = [i[0] for i in accessor(g, b, prim['indices'])]
    zmin = min(q[2] for q in P)
    mask = Image.new('L', (W, H), 0)
    dr = ImageDraw.Draw(mask)
    for t in range(0, len(I), 3):
        a, c, e = P[I[t]], P[I[t + 1]], P[I[t + 2]]
        u = [c[k] - a[k] for k in range(3)]
        w = [e[k] - a[k] for k in range(3)]
        nz = u[0] * w[1] - u[1] * w[0]
        ln = sum(x * x for x in (u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], nz)) ** 0.5 or 1.0
        if nz / ln < -0.7 and max(a[2], c[2], e[2]) < zmin + BACK_TOL:
            dr.polygon([(UV[i][0] * W, UV[i][1] * H) for i in (I[t], I[t + 1], I[t + 2])], fill=255)
    return mask.filter(ImageFilter.MaxFilter(11))


def recompose(path, ao_dir, preview=None, fold=(0.6, 0.4)):
    A, B = fold
    stem = os.path.splitext(os.path.basename(path))[0]
    g, b = read_glb(path)
    imgs = {im['name'].rsplit('_', 1)[-1]: k for k, im in enumerate(g['images'])}
    views = [bytes(b[v.get('byteOffset', 0):v.get('byteOffset', 0) + v['byteLength']]) for v in g['bufferViews']]

    def img(kind):
        return Image.open(io.BytesIO(views[g['images'][imgs[kind]]['bufferView']])).convert('RGB')
    base, orm, nrm = img('basecolor'), img('orm'), img('normal')
    W, H = base.size
    if ao_dir is None:
        new_ao = Image.new('L', (W, H), 255)
    else:
        new_ao = Image.open(os.path.join(ao_dir, f'{stem}_ao.png')).convert('L')
    if new_ao.size != (W, H):
        new_ao = new_ao.resize((W, H), Image.BILINEAR)
    bm = back_mask(g, b, stem, W, H).load() if stem.startswith('SM_Bookcase_') else None
    bp, op, npx, ap = base.load(), orm.load(), nrm.load(), new_ao.load()
    kept = 0
    for y in range(H):
        for x in range(W):
            r, gg, bb = op[x, y]
            na = ap[x, y]
            if bm is not None and bm[x, y] and gg == 191 and bb == 0 and npx[x, y] == (128, 128, 255):
                kept += 1                               # a repainted back: never folded
            else:
                f = (A + B * na / 255) / (A + B * r / 255)
                c = bp[x, y]
                bp[x, y] = (min(255, int(c[0] * f + 0.5)), min(255, int(c[1] * f + 0.5)), min(255, int(c[2] * f + 0.5)))
            op[x, y] = (na, gg, bb)
    out = {'basecolor': base, 'orm': orm}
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
            if os.path.exists(png):                     # variants (_Oversize, _Scrolls) live only in their glb
                im.save(png)
        write_glb(path, g, views)
    return stem, kept


if __name__ == '__main__':
    args = sys.argv[1:]
    preview = None
    fold = (0.6, 0.4)
    if '--fold' in args:
        k = args.index('--fold')
        fold = tuple(float(v) for v in args[k + 1].split(','))
        del args[k:k + 2]
    if '--preview' in args:
        k = args.index('--preview')
        preview = args[k + 1]
        del args[k:k + 2]
    ao_dir, paths = (None if args[0] == '--strip' else args[0]), args[1:]
    for p in paths:
        stem, kept = recompose(p, ao_dir, preview, fold)
        print(f'{stem:44s} {"AO stripped" if ao_dir is None else "recomposed"}{f", {kept} repainted back texels kept" if kept else ""}')
