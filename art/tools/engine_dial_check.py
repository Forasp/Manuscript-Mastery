"""Usage: python art/tools/engine_dial_check.py <repo> "0[;180]"  (BLISS_API_TOKEN set; dev server on :8317, project MMLight)

In-engine check of the wheel convention (src/mm_hands.cpp wheel_pose):
rot = base * spin(local +X, face0 - k*360/faces). Rows (engine x across, the camera looks from -Z):
  top:    SM_HouseDial, faces 12, face0 165, k = 0..11   -> should read I..XII
  middle: SM_DateWheel, faces 10, face0 162, k = 0..9    -> should read 0..9
  bottom: what game core authors on the Orrery arms today: SM_DateWheel, faces 12, face0 0, k = 0..11"""
import base64, json, math, os, sys
REPO = sys.argv[1]
URL, PROJ, TOK = 'http://127.0.0.1:8317', 'MMLight', os.environ['BLISS_API_TOKEN']
sys.path.insert(0, os.path.join(REPO, 'art', 'tools'))
from engine_check_advanced import post
parts = {}
for mesh in ('SM_HouseDial', 'SM_DateWheel'):
    src = os.path.join(REPO, 'project', 'assets', 'models', mesh + '.glb')     # the baked, shipped mesh
    r = post(URL, TOK, '/api/import_mesh', {'project': PROJ, 'name': mesh + '_chk', 'origin': 'authored', 'length': 0,
                                             'src_b64': base64.b64encode(open(src, 'rb').read()).decode()})
    parts[mesh] = [q if isinstance(q, str) else q.get('name') for q in (r.get('parts') or [mesh])]
    print(mesh, r.get('ok'), r.get('error'), parts[mesh])
def spin(deg):
    t = math.radians(deg) / 2
    return [round(math.sin(t), 6), 0, 0, round(math.cos(t), 6)]
ops = [{'op': 'scene.set', 'name': 'art_dial_check'},
       {'op': 'object.create', 'name': 'Environment', 'components': {'Environment': {'ambient': 0.9, 'ambient_r': 1, 'ambient_g': 0.95, 'ambient_b': 0.9,
                                                                                      'sky_r': 0.05, 'sky_g': 0.05, 'sky_b': 0.06, 'exposure': 1.2}}},
       {'op': 'object.create', 'name': 'Key', 'pos': [0, 0.3, -0.8], 'components': {'PointLight': {'intensity': 3, 'range': 4, 'col_r': 1, 'col_g': 0.97, 'col_b': 0.9, 'shadows': 0}}}]
rows = [('SM_HouseDial', 12, 165, 0.12), ('SM_DateWheel', 10, 162, 0.0), ('SM_DateWheel', 12, 0, -0.12)]
SC = 1.0
n = 0
for mesh, faces, face0, y in rows:
    cnt = 12 if faces == 12 else 10
    for k in range(cnt):
        x = (k - (cnt - 1) / 2) * 0.06 * SC
        for part in parts[mesh]:
            n += 1
            ops.append({'op': 'object.create', 'name': f'{part}_{n}', 'pos': [x, y * SC, 0], 'rot': spin(face0 - k * 360 / faces),
                        'components': {'MeshRenderer': {'mesh': part}}})
ops.append({'op': 'scene.finish'})
try: post(URL, TOK, '/api/scene_delete', {'project': PROJ, 'name': 'art_dial_check'})
except Exception: pass
r = post(URL, TOK, '/api/author', {'project': PROJ, 'scene': 'art_dial_check', 'new': 'art_dial_check', 'ops': ops})
print('author', r.get('ok'), r.get('error'))
for yaw in sys.argv[2].split(';'):
    cam = [0, 0, 0, float(yaw), 0, 1.2]
    png, hdr = post(URL, TOK, '/api/render', {'project': PROJ, 'scene': 'art_dial_check', 'width': 3200, 'height': 1600, 'settle': 8000, 'camera': cam}, raw=True)
    out = os.path.join(REPO, 'art', 'renders', 'engine_int2_prop_dials.png' if yaw == '0' else f'engine_int2_prop_dials_{yaw}.png')
    open(out, 'wb').write(png)
    from PIL import Image
    im = Image.open(out); w, h = im.size; im.crop((w*0.28, h*0.3, w*0.72, h*0.7)).save(out); print('render', out)
