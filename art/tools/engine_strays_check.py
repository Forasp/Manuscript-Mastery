"""Usage: python art/tools/engine_strays_check.py <repo> <project_assets_dir>
(BLISS_API_TOKEN set; dev server on :8317, project MMLight; an engine with Decal and ParticleEmitter, integration3)

Severed strays in an ordinary room (docs/art-pipeline.md section 4m): one volume of each curse (hot, immovable,
recursive, possession) standing on a library table, on a shelf and on the floor. Each is a bound body
(bind_reading-room), its curse piece at the same transform (SM_Vol<Kind>_Octavo_28), the fixed mark under it
(an engine Decal, mark_<kind>.bmat, the standing variant) and its ambient particles (hot: sparks; recursive:
flakes). The Lead volume sits 3 mm sunk. Renders art/renders/engine_strays_{table,shelf,floor}.png."""
import base64, glob, json, math, os, shutil, struct, sys
REPO, PASSETS = sys.argv[1], sys.argv[2]
URL, PROJ, TOK = 'http://127.0.0.1:8317', 'MMLight', os.environ['BLISS_API_TOKEN']
sys.path.insert(0, os.path.join(REPO, 'art', 'tools'))
from engine_check_advanced import post

ASSETS = os.path.join(REPO, 'project', 'assets')
MODELS = os.path.join(ASSETS, 'models')
for f in glob.glob(os.path.join(ASSETS, 'bind_reading-room*')) + glob.glob(os.path.join(ASSETS, 'mark_*')):
    shutil.copy2(f, os.path.join(PASSETS, os.path.basename(f)))

T, H, WD = 0.028, 0.23, 0.15
KINDS = [('Ember', 'scorch', 0), ('Lead', 'crack', 0), ('Rime', 'frost', 1), ('Compass', 'filings', 1)]


def glb_top(path):
    d = open(path, 'rb').read()
    j = json.loads(d[20:20 + struct.unpack('<I', d[12:16])[0]])
    acc = j['accessors'][j['meshes'][0]['primitives'][0]['attributes']['POSITION']]
    return acc['max'][1]                                 # glTF is Y-up


src = {'SM_Vol_Octavo_28': os.path.join(MODELS, 'SM_Vol_Octavo_28.glb'),
       'SM_KeeperShelf_4m': os.path.join(MODELS, 'SM_KeeperShelf_4m.glb'),
       'SM_LibraryTable_4m': os.path.join(MODELS, 'SM_LibraryTable_4m.glb'),
       'SM_Floor_Planks_4m': os.path.join(MODELS, 'SM_Floor_Planks_4m.glb')}
for k, _, _ in KINDS:
    src[f'SM_Vol{k}_Octavo_28'] = os.path.join(MODELS, 'strays', f'SM_Vol{k}_Octavo_28.glb')
parts = {}
for m, p in src.items():
    r = post(URL, TOK, '/api/import_mesh', {'project': PROJ, 'name': m + '_chk', 'origin': 'authored', 'length': 0,
                                             'src_b64': base64.b64encode(open(p, 'rb').read()).decode()})
    parts[m] = [q if isinstance(q, str) else q.get('name') for q in (r.get('parts') or [m + '_chk'])]
    if not r.get('ok'):
        print(m, r.get('error'))
TABLE_TOP = glb_top(src['SM_LibraryTable_4m'])
print('table top', round(TABLE_TOP, 3), 'parts', {k: len(v) for k, v in parts.items()})


def eng(p):
    return [round(-p[0], 4), round(p[2], 4), round(p[1], 4)]


def yawq(deg):
    a = math.radians(deg) / 2
    return [0, round(math.sin(a), 6), 0, round(math.cos(a), 6)]


ops = [{'op': 'scene.set', 'name': 'art_strays_check'},
       {'op': 'object.create', 'name': 'Environment', 'components': {'Environment': {'ambient': 0.45, 'ambient_r': 1, 'ambient_g': 0.95, 'ambient_b': 0.88,
                                                                                      'sky_r': 0.03, 'sky_g': 0.03, 'sky_b': 0.04, 'exposure': 1.0}}}]
for i, x in enumerate((-3, 0, 3)):
    ops.append({'op': 'object.create', 'name': f'Light_{i}', 'pos': eng((x, -1.2, 1.6)),
                'components': {'PointLight': {'intensity': 3.2, 'range': 5, 'col_r': 1, 'col_g': 0.88, 'col_b': 0.74, 'shadows': 1}}})
for x in (-4, 0, 4):
    for y in (-2, 2):
        ops.append({'op': 'object.create', 'name': 'Floor', 'pos': eng((x, y, 0)), 'components': {'MeshRenderer': {'mesh': parts['SM_Floor_Planks_4m'][0]}}})
SHELF_TOP = 0.83
for part in parts['SM_KeeperShelf_4m']:
    ops.append({'op': 'object.create', 'name': 'Shelf', 'pos': eng((-3.0, 0.0, SHELF_TOP - 1.15)), 'components': {'MeshRenderer': {'mesh': part}}})
for part in parts['SM_LibraryTable_4m']:
    ops.append({'op': 'object.create', 'name': 'Table', 'pos': eng((0.0, 0.25, 0)), 'components': {'MeshRenderer': {'mesh': part}}})

SPARK = {'rate': 0.15, 'lifetime': 1.2, 'speed': 0.12, 'spread': 35, 'gravity': 0.15, 'drag': 1.0, 'size': 0.006, 'size_end': 0.002,
         'col_r': 1.0, 'col_g': 0.45, 'col_b': 0.15, 'col_end_r': 0.6, 'col_end_g': 0.1, 'col_end_b': 0.02, 'alpha': 1, 'alpha_end': 0,
         'shape': 2, 'extent': 0.012, 'blend': 1, 'lit': 0, 'max': 4, 'emissive': 1}
FLAKE = {'rate': 0.4, 'lifetime': 3.0, 'speed': 0.03, 'spread': 60, 'gravity': -0.05, 'drag': 0.6, 'turbulence': 0.03, 'size': 0.005,
         'size_end': 0.003, 'col_r': 0.92, 'col_g': 0.95, 'col_b': 1.0, 'col_end_r': 0.92, 'col_end_g': 0.95, 'col_end_b': 1.0,
         'alpha': 0.9, 'alpha_end': 0, 'shape': 2, 'extent': 0.03, 'blend': 0, 'lit': 1, 'max': 4}


def stray(tag, x, y, z, yaw, kind, mark, mode, variant):
    sink = -0.003 if kind == 'Lead' else 0.0
    p = (x, y, z + sink)
    out = [{'op': 'object.create', 'name': f'{tag} body', 'pos': eng(p), 'rot': yawq(yaw),
            'components': {'MeshRenderer': {'mesh': parts['SM_Vol_Octavo_28'][0], 'material': 'bind_reading-room', 'variant': variant}}}]
    for i, part in enumerate(parts[f'SM_Vol{kind}_Octavo_28']):
        out.append({'op': 'object.create', 'name': f'{tag} {kind} {i}', 'pos': eng(p), 'rot': yawq(yaw),
                    'components': {'MeshRenderer': {'mesh': part, 'cast_shadows': 0}}})
    out.append({'op': 'object.create', 'name': f'{tag} mark', 'pos': eng((x, y, z + 0.02)), 'rot': yawq(yaw),
                'components': {'Decal': {'material': f'mark_{mark}', 'variant': 1, 'mode': mode, 'size_x': 1.5 * T + 0.03,
                                         'size_y': 0.1, 'size_z': 1.5 * WD + 0.03, 'opacity': 1}}})
    if kind in ('Ember', 'Rime'):
        out.append({'op': 'object.create', 'name': f'{tag} {kind} particles', 'pos': eng((x, y + 0.03, z + H + 0.01)),
                    'components': {'ParticleEmitter': SPARK if kind == 'Ember' else FLAKE}})
    return out


SPOTS = {'table': (0.0, 0.0, TABLE_TOP), 'shelf': (-3.0, 0.11, SHELF_TOP), 'floor': (3.0, 0.0, 0.0)}
for place, (cx, cy, cz) in SPOTS.items():
    for i, (kind, mark, mode) in enumerate(KINDS):
        ops += stray(f'{place} {kind}', cx - 0.45 + 0.3 * i, cy, cz, float(os.environ.get('STRAY_YAW', 135)), kind, mark, mode, 2 + i * 3)
ops.append({'op': 'scene.finish'})
try:
    post(URL, TOK, '/api/scene_delete', {'project': PROJ, 'name': 'art_strays_check'})
except Exception:
    pass
r = post(URL, TOK, '/api/author', {'project': PROJ, 'scene': 'art_strays_check', 'new': 'art_strays_check', 'ops': ops})
print('author', r.get('ok'), r.get('error'), 'objects', len(ops))
for place, (cx, cy, cz) in SPOTS.items():
    t = eng((cx, cy, cz + 0.12))
    cam = [t[0], t[1], t[2], 0, 24, float(os.environ.get('STRAY_DIST', 0.85))]
    png, hdr = post(URL, TOK, '/api/render', {'project': PROJ, 'scene': 'art_strays_check', 'width': 1600, 'height': 900,
                                              'settle': 9000, 'camera': cam}, raw=True)
    open(os.path.join(REPO, 'art', 'renders', f'engine_strays_{place}.png'), 'wb').write(png)
    print('render', place, hdr.get('X-Bliss-lighting'), hdr.get('X-Bliss-backend'))
