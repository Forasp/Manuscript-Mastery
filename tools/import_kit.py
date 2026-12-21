#!/usr/bin/env python3
"""Import art's tiled kit (project/assets/models/tiled/*.glb) and the book blanks
(project/assets/models/SM_Book_*.glb) into the project through the dev server's model
importer (POST /api/import_mesh), the way docs/art-pipeline.md asks for the advanced model:
origin "authored" (props stand on their footprint, bays on their back face, walls on the grid
line) and length 0 (authored metres). Each material becomes its own part (SM_X, SM_X-1, ...)
with its .bmat; COL_* proxies land in SM_X.colliders.json for the collider.from_mesh op.

The importer's answer (the parts of every piece) is written to tools/kit_parts.json, which
tools/author_slice.py reads: every part of a piece goes at the same transform.
NO BAKED AO (design ruling, 2026-12-07): every ORM map is written with R = 255 (lossless PNG), a shared KIT_*_orm file is
never overwritten (a different ORM takes KIT_<mat>_orm_<sha8>.png), and the run fails if any ORM its parts use has
R below 255.

  python tools/import_kit.py --token-file F [--only SM_A,SM_B] [--server http://127.0.0.1:8315]
"""
import argparse
import base64
import json
import os
import sys
import urllib.error
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import case_backs       # noqa: E402
MODELS = os.path.join(ROOT, 'project', 'assets', 'models')
OUT = os.path.join(ROOT, 'tools', 'kit_parts.json')
PROJECT = 'ManuscriptMastery'


def sources():
    out = {}
    tiled = os.path.join(MODELS, 'tiled')
    for n in sorted(os.listdir(tiled)):
        if n.endswith('.glb'):
            out[n[:-4]] = os.path.join(tiled, n)
    for n in sorted(os.listdir(MODELS)):
        # the book blanks, and Novel's static poses (art: the engine has no skinning yet)
        # (and the Reaction Mass room's Tripo pieces, each a whole baked model: fit_tripo_rm_case.py / fit_tripo_rm_piece.py;
        # its volumes, form x, fit_tripo_rm_book.py: the sizes carry no images, tools/rm_volume_maps.py after the import)
        if n.startswith(('SM_Book_', 'SM_Novel_', 'SK_', 'SM_RM_', 'SM_Vol_X_')) and n.endswith('.glb'):   # SK_: skinned (clips), engine mm/skinning
            out[n[:-4]] = os.path.join(MODELS, n)
        # the themed bookcases, each a whole model (art/layouts/bookcases/<Name>.json: tools/design_layout.py); the
        # kit's own bays stay the tiled ones
        elif n.startswith('SM_Bookcase_') and n.endswith('.glb') and n[:-4] not in out:
            out[n[:-4]] = os.path.join(MODELS, n)
    # art's modelled dressing (art/layouts/props/<mesh>.json: one whole piece each, COL_ boxes; the room re-layout's
    # tools/relayout_recipe.json places them)
    props = os.path.join(ROOT, 'art', 'layouts', 'props')
    for n in sorted(os.listdir(props)) if os.path.isdir(props) else []:
        glb = os.path.join(MODELS, n[:-5] + '.glb')
        if n.startswith('SM_') and n.endswith('.json') and n[:-5] not in out and os.path.exists(glb):
            out[n[:-5]] = glb
    return out


ASSETS = os.path.join(ROOT, 'project', 'assets')
MAP_KEYS = ('base_map', 'normal_map', 'orm_map', 'emissive_map')
claimed = set()   # KIT names a part of this run points at (main fills OUTSIDE before the run)
OUTSIDE = {}      # KIT name -> the parts NOT in this run whose .bmat points at it


def users_outside(name):
    return bool(OUTSIDE.get(name))


def orm_no_ao(p):
    """NO BAKED AO (design ruling, 2026-12-07): an ORM map's R (occlusion) is 1 everywhere. The importer re-encodes the glb's
    ORM and its R came out 246..255 (fp-art-ui, 2026-12-08): the map is rewritten with R = 255, lossless PNG. Returns the
    map's path (a .png; another format is converted and the old file removed)."""
    from PIL import Image
    im = Image.open(p)
    im.load()
    r, g, b, a = im.convert('RGBA').split()
    white = r.point(lambda _: 255)
    out = Image.merge('RGB', (white, g, b)) if a.getextrema() == (255, 255) else Image.merge('RGBA', (white, g, b, a))
    q = os.path.splitext(p)[0] + '.png'
    out.save(q, optimize=True)
    if q != p:
        os.remove(p)
    return q


def orm_r_min(p):
    from PIL import Image
    return Image.open(p).convert('RGB').getchannel('R').getextrema()[0]


def share_maps(part, seen):
    """The importer writes every part's texture maps beside it (<part>_base.jpg ...), so a
    material the kit shares (MM_oak_shelf on every bay) would be stored once per piece. Keep one
    copy per distinct file, named after the source material (KIT_<material>_<map>), and point
    the part's .bmat at it."""
    import hashlib
    import re
    bp = os.path.join(ASSETS, part + '.bmat')
    if not os.path.exists(bp):
        return
    m = json.load(open(bp, encoding='utf-8'))
    mat = re.sub(r'[^A-Za-z0-9_]+', '_', (m.get('source') or part).split(':')[-1].strip()) or part
    changed = False
    for k in MAP_KEYS:
        f = m.get(k) or ''
        p = os.path.join(ASSETS, f)
        if not f or f.startswith('KIT_') or not os.path.exists(p):
            continue
        if k == 'orm_map':                 # no AO, ever: R = 255 before it is compared or shared
            p = orm_no_ao(p)
            f = os.path.basename(p)
        digest = hashlib.sha1(open(p, 'rb').read()).hexdigest()
        if digest not in seen:
            ext = os.path.splitext(f)[1]
            name = f'KIT_{mat}_{k[:-4]}{ext}'
            # a name already holding OTHER content (this digest is new, so it differs) is replaced only when nothing
            # else still wants the old picture: no part outside this run points at it, and no earlier part of this run
            # claimed it. Otherwise this picture takes a name of its own. (Before 2026-12-07 it was replaced whenever
            # the name was known, so of two different brass normals in one run the second swapped itself in under
            # every part of the first.)
            # A SHARED ORM IS NEVER OVERWRITTEN (the lead, 2026-12-08): a different ORM always takes a name of its own
            if os.path.exists(os.path.join(ASSETS, name)) and (name in claimed or users_outside(name) or k == 'orm_map'):
                name = f'KIT_{mat}_{k[:-4]}_{digest[:8]}{ext}'
            claimed.add(name)
            target = os.path.join(ASSETS, name)
            if os.path.exists(target):
                os.remove(target)
                for d in [d for d, n in seen.items() if n == name]:
                    del seen[d]            # that picture is gone: a later part bringing it gets it written again
            os.replace(p, target)
            seen[digest] = name
        else:
            os.remove(p)
            claimed.add(seen[digest])
        m[k] = seen[digest]
        changed = True
    if changed:
        open(bp, 'w', encoding='utf-8', newline='\n').write(json.dumps(m, indent=2) + '\n')


def known_maps():
    import hashlib
    seen = {}
    for n in os.listdir(ASSETS):
        if n.startswith('KIT_'):
            seen[hashlib.sha1(open(os.path.join(ASSETS, n), 'rb').read()).hexdigest()] = n
    return seen


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--server', default='http://127.0.0.1:8315')
    ap.add_argument('--token-file', default=os.environ.get('BLISS_TOKEN_FILE', ''))
    ap.add_argument('--only', default='')
    a = ap.parse_args()
    token = os.environ.get('BLISS_API_TOKEN') or (open(a.token_file).read().strip() if a.token_file else '')
    src = sources()
    names = [n for n in a.only.split(',') if n] or list(src)
    parts = json.load(open(OUT, encoding='utf-8')) if os.path.exists(OUT) else {}
    parts.pop('_doc', None)
    bad = 0
    seen = known_maps()
    run_parts = set(names) | {p for n in names for p in (parts.get(n) or {}).get('parts', [])}
    live = {p for v in parts.values() for p in v.get('parts', [])}   # a part no piece lists any more wants nothing
    for b in os.listdir(ASSETS):
        if b.endswith('.bmat') and b[:-5] in live and b[:-5] not in run_parts:
            bm = json.load(open(os.path.join(ASSETS, b), encoding='utf-8'))
            for k in MAP_KEYS:
                if (bm.get(k) or '').startswith('KIT_'):
                    OUTSIDE.setdefault(bm[k], set()).add(b[:-5])
    for name in names:
        body = {'project': PROJECT, 'name': name, 'origin': 'authored', 'length': 0,
                'src_b64': base64.b64encode(open(src[name], 'rb').read()).decode()}
        req = urllib.request.Request(a.server + '/api/import_mesh', data=json.dumps(body).encode(), method='POST',
                                     headers={'Content-Type': 'application/json', 'Authorization': 'Bearer ' + token})
        try:
            r = json.loads(urllib.request.urlopen(req, timeout=600).read())
        except urllib.error.HTTPError as e:
            r = json.loads(e.read() or b'{}')
        if not r.get('ok'):
            print(f'{name:28s} FAILED {r.get("error")}')
            bad += 1
            continue
        ps = [p if isinstance(p, str) else p.get('name') for p in (r.get('parts') or [name])]
        for p in ps:
            share_maps(p, seen)
        case_backs.close_case(ASSETS, name)    # a themed bookcase: its back closed to its frame, its LODs too
        parts[name] ={'parts': ps, 'colliders': bool(r.get('colliders'))}
        print(f'{name:28s} parts={len(ps)} colliders={"yes" if r.get("colliders") else "no"}')
    # THE AO CHECK: every ORM a part of this run points at has R = 255 everywhere, else the import fails
    for name in names:
        for p in (parts.get(name) or {}).get('parts', []):
            bp = os.path.join(ASSETS, p + '.bmat')
            orm = json.load(open(bp, encoding='utf-8')).get('orm_map') if os.path.exists(bp) else ''
            if orm and os.path.exists(os.path.join(ASSETS, orm)):
                lo = orm_r_min(os.path.join(ASSETS, orm))
                if lo < 255:
                    print(f'{p:28s} FAILED its ORM {orm} has R down to {lo}: baked AO (design ruling, 2026-12-07: none)')
                    bad += 1
    out = {'_doc': 'GENERATED by tools/import_kit.py: the engine parts of each kit piece (place every part at the '
                   'same transform) and whether it carries collision proxies (<name>.colliders.json).'}
    out.update(dict(sorted(parts.items())))
    open(OUT, 'w', encoding='utf-8', newline='\n').write(json.dumps(out, indent=1) + '\n')
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
