#!/usr/bin/env python3
"""Advanced-lighting check: the TILED kit (project/assets/models/tiled/,
multi-material, repeating textures) and the book COVER VARIANTS, imported
with the engine's scene-walking importer (engine branch mm/lighting-advanced
or later) into a project whose project.json says "lighting_model": "advanced".

    python art/tools/engine_check_advanced.py --url http://127.0.0.1:8317 --project MMLight

1. /api/import_mesh with origin "authored", length 0 (metres and the base
   origin as authored). Each material becomes a part (<name>, <name>-1, ...)
   with its own .bmat; every part goes at the same transform.
2. Book blanks are imported the same way; the books in the bay use
   MeshRenderer.material = <Blank>_covers and .variant from
   project/assets/cover_variants.json (copy those assets into the project).
3. Authors `art_reading_corner` (stone floor, panelled walls, a bay of
   books, desk, chair, candle stand and lamp bracket lit by point lights)
   and renders it with /api/render (that branch's runner takes a WebGPU frame).
"""
import argparse
import base64
import json
import math
import os
import random
import urllib.request

ART = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPO = os.path.dirname(ART)
MODELS = os.path.join(REPO, 'project', 'assets', 'models')
SPEC = json.load(open(os.path.join(ART, 'kit_spec.json'), encoding='utf-8'))
SCALE = 1.0        # true size: lights fall off with distance in engine units (1/(1+d^2)), so never scale a lit set


def post(url, token, path, body, raw=False):
    req = urllib.request.Request(url + path, data=json.dumps(body).encode(),
                                 headers={'Content-Type': 'application/json', 'Authorization': 'Bearer ' + token})
    with urllib.request.urlopen(req, timeout=600) as r:
        return (r.read(), dict(r.headers)) if raw else json.loads(r.read())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--url', default='http://127.0.0.1:8317')
    ap.add_argument('--project', default='MMLight')
    ap.add_argument('--token', default=os.environ.get('BLISS_API_TOKEN'))
    ap.add_argument('--skip-import', action='store_true')
    ap.add_argument('--camera', default='-0.5,1.0,-1.2,35,20,5.0',
                    help='engine look-at: cx,cy,cz,yaw_deg,pitch_deg,dist (render camera; this branch only)')
    ap.add_argument('--out', default='engine_advanced_reading_corner.png', help='file name in art/renders/')
    a = ap.parse_args()
    tiled = ['SM_Floor_Stone_2m', 'SM_Wall_Panelled_2m', 'SM_Wall_Window_W1_2m', 'SM_Window_W1', 'SM_Bookcase_Standard',
             'SM_LadderRail', 'SM_ReadingDesk', 'SM_Chair', 'SM_CandleStand', 'SM_LampBracket', 'SM_Flame_Small',
             'SM_Fireplace', 'SM_PortraitFrame', 'SM_GreatLectern']
    blanks = ['SM_Book_Octavo', 'SM_Book_Quarto']
    parts = {}
    import tempfile
    parts_file = os.path.join(tempfile.gettempdir(), f'mm_advanced_parts_{a.project}.json')   # import cache
    if a.skip_import and os.path.exists(parts_file):
        parts = json.load(open(parts_file))
    else:
        for name in tiled + blanks:
            src = os.path.join(MODELS, 'tiled' if name in tiled else '', name + '.glb')
            r = post(a.url, a.token, '/api/import_mesh', {
                'project': a.project, 'name': name, 'origin': 'authored', 'length': 0,
                'src_b64': base64.b64encode(open(src, 'rb').read()).decode()})
            parts[name] = [p if isinstance(p, str) else p.get('name') for p in (r.get('parts') or [name])]
            print(f"import {name:24s} {'ok' if r.get('ok') else r.get('error')}  parts={parts[name]}")
        json.dump(parts, open(parts_file, 'w'))

    variants = json.load(open(os.path.join(REPO, 'project', 'assets', 'cover_variants.json'), encoding='utf-8'))['books']
    ops = [{'op': 'scene.set', 'name': 'art_reading_corner'},
           {'op': 'object.create', 'name': 'Environment',
            'components': {'Environment': {'ambient': 0.35, 'ambient_r': 0.55, 'ambient_g': 0.5, 'ambient_b': 0.5,
                                           'sky_r': 0.02, 'sky_g': 0.02, 'sky_b': 0.03, 'exposure': 1.1}}}]
    n = [0]

    def P(x, y, z):                                    # Blender metres -> engine units
        return [round(-x * SCALE, 3), round(z * SCALE, 3), round(y * SCALE, 3)]

    def place(mesh, at, yaw=0.0, **mr):
        t = math.radians(yaw)
        for part in parts.get(mesh, [mesh]):
            n[0] += 1
            comps = {'MeshRenderer': dict({'mesh': part, 'vis_scale': SCALE}, **mr)}
            op = {'op': 'object.create', 'name': f'{part}_{n[0]}', 'pos': P(*at), 'components': comps}
            if yaw:
                op['rot'] = [0, round(math.sin(t / 2), 6), 0, round(math.cos(t / 2), 6)]
            ops.append(op)

    def light(at, kind='PointLight', **f):
        n[0] += 1
        ops.append({'op': 'object.create', 'name': f'Light_{n[0]}', 'pos': P(*at), 'components': {kind: f}})

    # a corner of the Reading Room: back wall at y = 0 (faces -Y), side wall at x = -2 (faces +X)
    for x in (-1, 1, 3):
        for y in (-1, -3):
            place('SM_Floor_Stone_2m', (x, y, 0))
    place('SM_Wall_Panelled_2m', (-1, 0.15, 0))
    place('SM_Wall_Panelled_2m', (1, 0.15, 0))
    place('SM_Wall_Window_W1_2m', (3, 0.15, 0))
    place('SM_Window_W1', (3, 0.15, 0.9))
    place('SM_Wall_Panelled_2m', (-2.15, -1, 0), yaw=90)
    place('SM_Wall_Panelled_2m', (-2.15, -3, 0), yaw=90)
    bc = SPEC['bookcase']
    v = bc['variants']['standard']
    rng = random.Random(5)
    octavos = [b for b, e in variants.items() if e['mesh'] == 'SM_Book_Octavo']
    quartos = [b for b, e in variants.items() if e['mesh'] == 'SM_Book_Quarto']
    for bx in (-1.2, -0.2):
        place('SM_Bookcase_Standard', (bx, 0, 0))
        place('SM_LadderRail', (bx, -v['depth'], bc['rail_height']))
        z = bc['plinth_height']
        for row in v['rows']:
            top = z + bc['shelf_thickness']
            fs = SPEC['book_forms'][row['form']]
            pool = octavos if row['form'] == 'o' else quartos
            for s in range(int(bc['inner_width'] // fs['slot_pitch'])):
                if rng.random() < 0.25 or not pool:
                    continue
                bid = rng.choice(pool)
                e = variants[bid]
                unid = rng.random() < 0.3                     # some still unidentified: band rubbed off
                place(e['mesh'], (bx - bc['inner_width'] / 2 + fs['slot_pitch'] * (s + 0.5), -v['depth'] + fs['width'] / 2 + 0.01, top),
                      material=e['material'], variant=e['unid_variant' if unid else 'variant'])
            z = top + row['clear']
    place('SM_ReadingDesk', (1.6, -2.0, 0), yaw=8)
    place('SM_Chair', (1.6, -2.7, 0), yaw=175)
    place('SM_CandleStand', (0.6, -1.4, 0))
    # a light inside glass must not be blocked by it: lamp and flame cast no shadows
    place('SM_LampBracket', (1.6, -0.15, 1.7), cast_shadows=0)
    place('SM_Flame_Small', (1.6, -0.39, 1.775), cast_shadows=0)
    place('SM_Fireplace', (-2.15, -3.0, 0), yaw=90)
    place('SM_GreatLectern', (0.2, -3.4, 0), yaw=-15)
    # books lying open-ish on the desk, as covers
    for i, bid in enumerate(octavos[:3]):
        e = variants[bid]
        place(e['mesh'], (1.25 + 0.25 * i, -2.0, 0.762), yaw=90 + 12 * i, material=e['material'], variant=e['variant'])
    # warm candle light, the bracket lamp, a cool window fill
    light((0.6, -1.4, 1.36), intensity=3.0, col_r=1.0, col_g=0.72, col_b=0.42, range=6 * SCALE, flicker=0.25,
          flicker_speed=1.0, shadows=1)
    light((1.6, -0.45, 1.8), intensity=2.2, col_r=1.0, col_g=0.75, col_b=0.45, range=5 * SCALE, flicker=0.15,
          flicker_speed=1.3, shadows=1)
    light((3.0, -0.6, 1.8), intensity=1.2, col_r=0.75, col_g=0.8, col_b=0.95, range=5 * SCALE, shadows=0)
    ops.append({'op': 'scene.finish'})
    try:
        post(a.url, a.token, '/api/scene_delete', {'project': a.project, 'name': 'art_reading_corner'})
    except Exception:
        pass
    r = post(a.url, a.token, '/api/author', {'project': a.project, 'scene': 'art_reading_corner', 'new': 'art_reading_corner', 'ops': ops})
    print('author', r.get('ok'), r.get('saved', r.get('error')), 'errors' if not r.get('ok') else '')
    png, hdr = post(a.url, a.token, '/api/render', {'project': a.project, 'scene': 'art_reading_corner',
                                                    'width': 1600, 'height': 900, 'settle': 9000,
                                                    'camera': [float(v) for v in a.camera.split(',')]}, raw=True)
    out = os.path.join(ART, 'renders', a.out)
    open(out, 'wb').write(png)
    print('render', out, {k: v for k, v in hdr.items() if k.lower().startswith('x-bliss')})


if __name__ == '__main__':
    main()
