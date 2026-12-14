"""Usage: python art/tools/engine_bindings_check.py <repo> <project_assets_dir>
(BLISS_API_TOKEN set; dev server on :8317, project MMLight; bindings.py demo run first)

The binding system in the engine: the demo room's 50 works and 1000 volumes (art/tools/bindings.py demo)
stood on a wall of shelves, each volume three instances (body: bind_demo + the work's variant; numeral
plate: bind_numerals_<scheme> + its numeral; band: bind_bands + a stratum state). Copies the bind_*
assets into the project's assets folder (the scratch project; nothing else is touched), imports the
volume meshes, authors `art_bindings_check` and renders it at three distances:
  art/renders/engine_bindings_{wall,browse}.png
The response headers of each render are printed (draws, instances, timings when the runner gives them)."""
import base64, glob, json, math, os, shutil, sys
REPO, PASSETS = sys.argv[1], sys.argv[2]
URL, PROJ, TOK = 'http://127.0.0.1:8317', 'MMLight', os.environ['BLISS_API_TOKEN']
sys.path.insert(0, os.path.join(REPO, 'art', 'tools'))
from engine_check_advanced import post

ASSETS = os.path.join(REPO, 'project', 'assets')
n = 0
for f in glob.glob(os.path.join(ASSETS, 'bind_*')):
    shutil.copy2(f, os.path.join(PASSETS, os.path.basename(f))); n += 1
print('copied', n, 'binding assets')
data = json.load(open(os.path.join(ASSETS, 'binding_variants.json'), encoding='utf-8'))
FORMATS = {k: (v['height_m'], v['width_m']) for k, v in data['formats'].items()}

meshes = set()
for w in data['works'].values():
    for v in w['volumes']:
        meshes |= {v['mesh'], v['numeral_mesh'], v['band_mesh']}
meshes |= {'SM_KeeperShelf_4m', 'SM_Floor_Planks_4m'}
parts = {}
for m in sorted(meshes):
    src = os.path.join(REPO, 'project', 'assets', 'models', m + '.glb')
    r = post(URL, TOK, '/api/import_mesh', {'project': PROJ, 'name': m + '_chk', 'origin': 'authored', 'length': 0,
                                             'src_b64': base64.b64encode(open(src, 'rb').read()).decode()})
    parts[m] = [q if isinstance(q, str) else q.get('name') for q in (r.get('parts') or [m + '_chk'])]
    if not r.get('ok'):
        print(m, r.get('error'))


def eng(p):
    return [round(-p[0], 4), round(p[2], 4), round(p[1], 4)]


ops = [{'op': 'scene.set', 'name': 'art_bindings_check'},
       {'op': 'object.create', 'name': 'Environment', 'components': {'Environment': {'ambient': 0.55, 'ambient_r': 1, 'ambient_g': 0.95, 'ambient_b': 0.88,
                                                                                      'sky_r': 0.04, 'sky_g': 0.04, 'sky_b': 0.05, 'exposure': 1.05}}}]
for i, x in enumerate((-6, -2, 2, 6)):
    ops.append({'op': 'object.create', 'name': f'Light_{i}', 'pos': eng((x, -2.2, 2.0)),
                'components': {'PointLight': {'intensity': 4, 'range': 7, 'col_r': 1, 'col_g': 0.9, 'col_b': 0.78, 'shadows': 0}}})
for x in (-6, -2, 2, 6):
    for y in (-2, 2):
        ops.append({'op': 'object.create', 'name': 'Floor', 'pos': eng((x, y - 2, 0)), 'components': {'MeshRenderer': {'mesh': parts['SM_Floor_Planks_4m'][0]}}})
LEVELS = [0.35, 0.83, 1.31, 1.79]               # shelf tops
SHELF_X = [-4.0, 0.0, 4.0]                       # three 4 m shelves side by side (their centres)
shelf_slots = [(sx, z) for z in LEVELS for sx in SHELF_X]
for sx, z in shelf_slots:
    for part in parts['SM_KeeperShelf_4m']:
        ops.append({'op': 'object.create', 'name': 'Shelf', 'pos': eng((sx, 0.0, z - 1.15)), 'components': {'MeshRenderer': {'mesh': part}}})
slot, x = 0, None
GAP = 0.002
count = 0
strata = ['0', '0', '0', 'I', 'I', 'II', 'III', 'IV', 'rubbed', 'rubbed', 'still']
for wid, w in data['works'].items():
    Hf, Wf = FORMATS[w['format']]
    for v in w['volumes']:
        t = int(v['mesh'].rsplit('_', 1)[1]) / 1000
        if x is None or x + t > shelf_slots[slot][0] + 1.95:
            if x is not None:
                slot += 1
            if slot >= len(shelf_slots):
                break
            x = shelf_slots[slot][0] - 1.95
        sx, z = shelf_slots[slot]
        if Hf > 0.46:
            Hf = 0.46
        cx = x + t / 2
        y = Wf / 2 + 0.004                       # spine at the shelf's front edge (shelf front at y = 0... back +Y)
        crown = (cx, y - Wf / 2 - 0.004, z)
        ops.append({'op': 'object.create', 'name': f'Vol {wid} {v["index"]}', 'pos': eng((cx, y, z)),
                    'components': {'MeshRenderer': {'mesh': parts[v['mesh']][0], 'material': w['material'], 'variant': w['variant'],
                                                    'cast_shadows': 0}}})
        if v.get('numeral_variant') is not None:
            ops.append({'op': 'object.create', 'name': 'Numeral', 'pos': eng((crown[0], crown[1], z + w['numeral_at'] * FORMATS[w['format']][0])),
                        'components': {'MeshRenderer': {'mesh': parts[v['numeral_mesh']][0], 'material': w['numeral_material'],
                                                        'variant': v['numeral_variant'], 'cast_shadows': 0}}})
        band = strata[(hash(wid) + v['index'] * 0) % len(strata)]
        ops.append({'op': 'object.create', 'name': 'Band', 'pos': eng((crown[0], crown[1], z + w['band_at'] * FORMATS[w['format']][0])),
                    'components': {'MeshRenderer': {'mesh': parts[v['band_mesh']][0], 'material': 'bind_bands',
                                                    'variant': data['bands']['variants'][band], 'cast_shadows': 0}}})
        x += t + GAP
        count += 1
ops.append({'op': 'scene.finish'})
print('volumes placed', count, 'objects', len(ops))
try:
    post(URL, TOK, '/api/scene_delete', {'project': PROJ, 'name': 'art_bindings_check'})
except Exception:
    pass
r = post(URL, TOK, '/api/author', {'project': PROJ, 'scene': 'art_bindings_check', 'new': 'art_bindings_check', 'ops': ops})
print('author', r.get('ok'), r.get('error'))
VIEWS = {'wall': [0.0, 1.05, 0.0, 0, 4, 6.5], 'browse': [1.2, 1.05, 0.0, 0, 6, 1.4]}
for k, cam in VIEWS.items():
    png, hdr = post(URL, TOK, '/api/render', {'project': PROJ, 'scene': 'art_bindings_check', 'width': 1600, 'height': 900,
                                              'settle': 8000, 'camera': cam}, raw=True)
    open(os.path.join(REPO, 'art', 'renders', f'engine_bindings_{k}.png'), 'wb').write(png)
    print('render', k, {h: v for h, v in (hdr.items() if hasattr(hdr, 'items') else []) if 'bliss' in h.lower() or 'x-' in h.lower()})
