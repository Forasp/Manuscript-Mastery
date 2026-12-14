"""Usage: python art/tools/engine_round12_check.py <repo>   (BLISS_API_TOKEN set; dev server on :8317, project MMLight)

In-engine check of round 12's art, from the shipped (baked) glbs:
  A  the bedroom with writing's choices: the bed with the Selvar tartan quilt, moss curtains on
     the rail, the indigo rug, the jug and basin on the washstand, the peg rail; the plush with
     its pale neck band; the collar with its tag
  B  the room 17-22 props: the 13-hour clock with its quill hand, a 78 and sleeve, the score,
     the shrine offerings, the stage props, the kettle, the key, the letter dial, a rolling case
  C  the new documents: the bedroom's three, the Lodestone's two, the Returns' five
Writes art/renders/engine_r12_{bedroom,props,docs}.png. Layout in Blender metres (Z up),
converted: engine P = (-x, z, y); a Blender yaw about +Z is an engine turn about +Y."""
import base64, math, os, sys
REPO = sys.argv[1]
URL, PROJ, TOK = 'http://127.0.0.1:8317', 'MMLight', os.environ['BLISS_API_TOKEN']
sys.path.insert(0, os.path.join(REPO, 'art', 'tools'))
from engine_check_advanced import post

A = [('SM_Floor_Planks_4m', (0, 0, 0), 0), ('SM_Floor_Planks_4m', (-4, 0, 0), 0), ('SM_Floor_Planks_4m', (4, 0, 0), 0),
     ('SM_Bed_Keeper', (0, 0, 0), 0), ('SM_Bed_Sheet', (0, 0, 0), 0), ('SM_Bedspread_Tartan', (0, 0, 0), 0),
     ('SM_Pillow', (-0.25, 0.68, 0.84), 0), ('SM_Pillow', (0.25, 0.68, 0.84), 0), ('SM_Plush_Calico', (0.0, 0.3, 0.86), 0),
     ('SM_WakefulCollar', (0.45, -0.6, 0.84), 30), ('SM_Washstand', (2.0, 0.9, 0), 0),
     ('SM_Basin_Willow', (1.92, 0.92, 0.8), 0), ('SM_Jug_Willow', (2.24, 0.94, 0.8), 0),
     ('SM_Rug_Indigo', (-1.8, -0.9, 0.0), 0), ('SM_WindowSeat', (-2.7, 1.0, 0), 90),
     ('SM_WindowCurtains_Moss', (-3.0, 1.0, 0.5), 90), ('SM_PegRail', (1.2, 1.99, 1.6), 180),
     ('SM_Rug_Rush', (1.6, -1.4, 0.0), 0), ('SM_Bedspread_Indigo', (-1.2, -2.4, -0.78), 0)]
B = [('SM_Floor_Stone_4m', (20, 0, 0), 0), ('SM_Floor_Stone_4m', (24, 0, 0), 0),
     ('SM_ClockFace_Thirteen', (19.0, 1.5, 1.6), 0), ('SM_ClockHand_Quill', (19.0, 1.41, 1.6), 0),
     ('SM_RollingCase', (21.6, 1.0, 0), 20), ('SM_LibraryTable_4m', (20.5, -0.6, 0), 0)]
props = ['SM_Record78', 'SM_RecordSleeve', 'SM_ScoreFolio', 'SM_Cruet', 'SM_SaltDish', 'SM_WickCoil', 'SM_BlankPage',
         'SM_DelftPlate', 'SM_Bread_Cut', 'SM_Bottle_Whiskey', 'SM_Bottle_Port', 'SM_Kettle', 'SM_Key_LampRoom', 'SM_LetterDial']
for i, m in enumerate(props):
    B.append((m, (19.0 + (i % 7) * 0.4, -0.9 + (i // 7) * 0.55, 0.78 + (0.035 if m == 'SM_LetterDial' else 0)), 0))
docs = ['SM_Doc_TheKeepersRoomCard', 'SM_Doc_AiredOnTheSecond', 'SM_Doc_TheFurnishingsList',
        'SM_Doc_TheCommissionersMinorityReport', 'SM_Doc_ACardOnTheChair', 'SM_Doc_TheLastGreenCard', 'SM_Doc_TheLedgerOfReturns',
        'SM_Doc_TheRegisterBegun', 'SM_Doc_TheSlotPlate']
C = [('SM_Floor_Planks_4m', (-20, 0, 0), 0), ('SM_LibraryTable_4m', (-20, 0, 0), 0)]
for i, m in enumerate(docs):
    C.append((m, (-21.6 + (i % 5) * 0.8, -0.2 + (i // 5) * 0.45, 0.78), 0))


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

ops = [{'op': 'scene.set', 'name': 'art_r12_check'},
       {'op': 'object.create', 'name': 'Environment', 'components': {'Environment': {'ambient': 0.5, 'ambient_r': 1, 'ambient_g': 0.93, 'ambient_b': 0.85,
                                                                                      'sky_r': 0.04, 'sky_g': 0.04, 'sky_b': 0.05, 'exposure': 1.1}}}]
LIGHTS = [((0, -2.5, 2.6), 6, 9), ((-2.0, 0.5, 2.2), 3, 6), ((2.2, -0.5, 2.2), 3, 6),
          ((20, -2.0, 2.6), 6, 8), ((21.5, -1.5, 1.8), 3, 5), ((-20, -1.5, 2.0), 6, 6)]
for i, (p, inten, rng) in enumerate(LIGHTS):
    ops.append({'op': 'object.create', 'name': f'Light_{i}', 'pos': eng(p),
                'components': {'PointLight': {'intensity': inten, 'range': rng, 'col_r': 1, 'col_g': 0.92, 'col_b': 0.8, 'shadows': 0}}})
n = 0
for mesh, pos, yaw in A + B + C:
    for part in parts.get(mesh, []):
        n += 1
        ops.append({'op': 'object.create', 'name': f'{part}_{n}', 'pos': eng(pos), 'rot': yawq(yaw),
                    'components': {'MeshRenderer': {'mesh': part}}})
ops.append({'op': 'scene.finish'})
try:
    post(URL, TOK, '/api/scene_delete', {'project': PROJ, 'name': 'art_r12_check'})
except Exception:
    pass
r = post(URL, TOK, '/api/author', {'project': PROJ, 'scene': 'art_r12_check', 'new': 'art_r12_check', 'ops': ops})
print('author', r.get('ok'), r.get('error'), n, 'objects')
VIEWS = {'bedroom': [0, 0.8, 0.0, 15, 26, 5.6], 'props': [-20.6, 0.9, -0.3, 0, 38, 2.6], 'docs': [19.8, 0.78, 0.0, 0, 70, 2.2]}
for k, cam in VIEWS.items():
    png, hdr = post(URL, TOK, '/api/render', {'project': PROJ, 'scene': 'art_r12_check', 'width': 1600, 'height': 900,
                                              'settle': 8000, 'camera': cam}, raw=True)
    out = os.path.join(REPO, 'art', 'renders', f'engine_r12_{k}.png')
    open(out, 'wb').write(png)
    print('render', out)
