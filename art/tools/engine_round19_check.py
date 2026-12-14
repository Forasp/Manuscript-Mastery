"""Usage: python art/tools/engine_round19_check.py <repo>   (BLISS_API_TOKEN set; dev server on :8317, project MMLight)

The small props, checked in the engine under a bright work light with the camera lifted over them (the
game's dark rooms hide them from the keeper's standing eye). From the shipped (baked) glbs:
  A  rooms 17-22's small floor props: the records, sleeve and score, the shrine offerings, the stage props,
     the kettle, the key, the letter dial, the tuning fork
  B  rooms 23-31's props: the pump and its housing, the water can, the crowbar, Tull's tea chests (shut,
     open, the lid), the cords, the salt scoop, the tea tray with its teapot, mug and cup, the ledger
     stand, the live chain, the needle, a stretch of ruled lines
  C  the linen (woven, round 19: the bed's sheet, the pillows, the tumbled bedclothes) and the keeper's things: the folded nightshirt and cardigan, the slippers, the candlestick, the hearth
     brush, the sea-glass, with the nightstand and the peg rail for scale
Writes art/renders/engine_r19_{small,props,keeper}.png. Layout in Blender metres (Z up), converted:
engine P = (-x, z, y)."""
import base64, math, os, sys
REPO = sys.argv[1]
URL, PROJ, TOK = 'http://127.0.0.1:8317', 'MMLight', os.environ['BLISS_API_TOKEN']
sys.path.insert(0, os.path.join(REPO, 'art', 'tools'))
from engine_check_advanced import post


def grid(meshes, x0, y0, cols, dx, dy, z=0.0):
    return [(m, (x0 + (i % cols) * dx, y0 + (i // cols) * dy, z), 0) for i, m in enumerate(meshes)]


A = [('SM_Floor_Planks_4m', (0, 0, 0), 0)] + grid(
    ['SM_Record78', 'SM_RecordSleeve', 'SM_ScoreFolio', 'SM_Cruet', 'SM_SaltDish', 'SM_WickCoil', 'SM_BlankPage',
     'SM_DelftPlate', 'SM_Bread_Cut', 'SM_Bottle_Whiskey', 'SM_Bottle_Port', 'SM_Kettle', 'SM_Key_LampRoom', 'SM_TuningFork'],
    -1.2, -0.5, 7, 0.4, 0.6)
B = [('SM_Floor_Stone_4m', (20, 0, 0), 0), ('SM_Floor_Stone_4m', (24, 0, 0), 0), ('SM_Floor_Stone_4m', (20, 4, 0), 0),
     ('SM_Floor_Stone_4m', (24, 4, 0), 0),
     ('SM_PumpHousing', (18.8, 1.2, 0), 0), ('SM_HandPump', (18.8, 1.2, 0.42), 0), ('SM_WaterCan', (19.6, 0.4, 0), 30),
     ('SM_Crowbar', (19.4, -0.6, 0), 60),
     ('SM_TeaChest_117', (20.6, 1.2, 0), 0), ('SM_TeaChest_112', (21.3, 1.2, 0), 10), ('SM_TeaChest_140', (20.95, 1.25, 0.37), -8),
     ('SM_TeaChest_117_Open', (22.1, 1.2, 0), 0), ('SM_TeaChest_Lid', (22.1, 0.5, 0), 25), ('SM_TeaChest_203', (22.9, 1.2, 0), 180),
     ('SM_Cord_Straw', (20.4, -0.6, 0), 0), ('SM_Cord_Ochre', (20.6, -0.6, 0), 0), ('SM_Cord_Rust', (20.8, -0.6, 0), 0),
     ('SM_Cord_Green', (21.0, -0.6, 0), 0), ('SM_SaltScoop', (21.4, -0.6, 0), 0),
     ('SM_TeaTray', (22.0, -0.6, 0), 0), ('SM_Teapot', (21.89, -0.58, 0.006), 0), ('SM_Mug', (22.1, -0.54, 0.006), 0),
     ('SM_Cup', (22.12, -0.68, 0.006), 0), ('SM_LedgerStand', (23.0, -0.3, 0), 0), ('SM_LiveChain', (23.6, -0.8, 0), 0),
     ('SM_LodestoneNeedle', (24.4, 2.6, 0), 90), ('SM_RuledLines_8m', (22.0, 3.6, 0), 0)]
C = [('SM_Floor_Planks_4m', (-20, 0, 0), 0), ('SM_Nightstand', (-21.2, 0.8, 0), 0), ('SM_Candlestick', (-21.1, 0.75, 0.64), 0),
     ('SM_PegRail', (-19.6, 1.3, 1.0), 0), ('SM_Bed_Keeper', (-18.6, 1.4, 0), 0), ('SM_Bed_Sheet', (-18.6, 1.4, 0), 0),
     ('SM_Pillow', (-18.6, 2.08, 0.79), 0), ('SM_Pillow', (-19.6, -0.2, 0), 25), ('SM_Bedclothes_Tumbled', (-17.4, 0.0, 0), 20)] + grid(
    ['SM_Nightshirt_Folded', 'SM_Cardigan_Folded', 'SM_Slipper', 'SM_Slipper_R', 'SM_Candlestick', 'SM_HearthBrush', 'SM_SeaGlass'],
    -21.0, -0.4, 7, 0.38, 0.6)


def eng(p):
    return [round(-p[0], 4), round(p[2], 4), round(p[1], 4)]


def yawq(deg):
    t = math.radians(deg) / 2
    return [0, round(math.sin(t), 6), 0, round(math.cos(t), 6)]


meshes = sorted({m for m, _, _ in A + B + C})
parts = {}
for mesh in meshes:
    src = os.path.join(REPO, 'project', 'assets', 'models', mesh + '.glb')
    if not os.path.exists(src):
        print('missing', mesh)
        continue
    r = post(URL, TOK, '/api/import_mesh', {'project': PROJ, 'name': mesh + '_chk', 'origin': 'authored', 'length': 0,
                                             'src_b64': base64.b64encode(open(src, 'rb').read()).decode()})
    parts[mesh] = [q if isinstance(q, str) else q.get('name') for q in (r.get('parts') or [mesh + '_chk'])]
    if not r.get('ok'):
        print(mesh, r.get('error'))

ops = [{'op': 'scene.set', 'name': 'art_r19_check'},
       {'op': 'object.create', 'name': 'Environment', 'components': {'Environment': {'ambient': 0.8, 'ambient_r': 1, 'ambient_g': 0.96, 'ambient_b': 0.9,
                                                                                      'sky_r': 0.05, 'sky_g': 0.05, 'sky_b': 0.06, 'exposure': 1.0}}}]
LIGHTS = [((0, -1.5, 2.2), 5, 6), ((-1.5, 1.0, 2.0), 3, 5), ((1.5, 1.0, 2.0), 3, 5),
          ((20, -1.5, 2.6), 6, 7), ((23, -1.5, 2.6), 6, 7), ((21.5, 2.5, 3.0), 6, 8), ((24.5, 2.5, 2.4), 4, 6),
          ((-20.5, -1.5, 2.0), 5, 6), ((-21, 1.0, 2.0), 3, 5)]
for i, (p, inten, rng) in enumerate(LIGHTS):
    ops.append({'op': 'object.create', 'name': f'Light_{i}', 'pos': eng(p),
                'components': {'PointLight': {'intensity': inten, 'range': rng, 'col_r': 1, 'col_g': 0.95, 'col_b': 0.88, 'shadows': 0}}})
n = 0
for mesh, pos, yaw in A + B + C:
    for part in parts.get(mesh, []):
        n += 1
        ops.append({'op': 'object.create', 'name': f'{part}_{n}', 'pos': eng(pos), 'rot': yawq(yaw),
                    'components': {'MeshRenderer': {'mesh': part}}})
ops.append({'op': 'scene.finish'})
try:
    post(URL, TOK, '/api/scene_delete', {'project': PROJ, 'name': 'art_r19_check'})
except Exception:
    pass
r = post(URL, TOK, '/api/author', {'project': PROJ, 'scene': 'art_r19_check', 'new': 'art_r19_check', 'ops': ops})
print('author', r.get('ok'), r.get('error'), n, 'objects')
# camera [cx, cy, cz, yaw, pitch, dist] in engine space; lifted over each group
VIEWS = {'small': [0.0, 0.0, -0.2, 0, 55, 2.0], 'props': [-21.6, 0.3, 1.0, 0, 40, 5.2], 'props_tea': [-21.7, 0.2, 1.0, 0, 35, 2.4],
         'props_front': [-21.4, 0.1, -0.5, 0, 50, 2.4], 'keeper': [20.0, 0.3, 0.2, 0, 45, 2.2], 'linen': [18.8, 0.5, 1.0, 20, 30, 3.2]}
for k, cam in VIEWS.items():
    png, hdr = post(URL, TOK, '/api/render', {'project': PROJ, 'scene': 'art_r19_check', 'width': 1600, 'height': 900,
                                              'settle': 8000, 'camera': cam}, raw=True)
    out = os.path.join(REPO, 'art', 'renders', f'engine_r19_{k}.png')
    open(out, 'wb').write(png)
    print('render', out)
