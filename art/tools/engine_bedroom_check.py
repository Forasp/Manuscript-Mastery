"""Usage: python art/tools/engine_bedroom_check.py <repo>   (BLISS_API_TOKEN set; dev server on :8317, project MMLight)

In-engine check of round 8's art, from the shipped (baked) glbs, before game core imports them:
  A  the bedroom kit as a vignette (bed made with the patchwork, the plush on the pillow,
     chest, washstand and jug, grate, chair, table and lamp, rug, window seat and curtains,
     the keeper's shelf, two pictures)
  B  the new door classes: the P1 portal wall with the curtain rod and halves (left closed,
     right drawn), a floor trapdoor with its leaf open
  C  Novel: the static poses (stand, sit, petted, carry-book, sleep, walk), the plush, the collar
Writes art/renders/engine_bedroom_{kit,doors,novel}.png. Layout is in Blender metres (Z up)
and converted: engine P = (-x, z, y); a Blender yaw about +Z is an engine turn about +Y."""
import base64, math, os, sys
REPO = sys.argv[1]
URL, PROJ, TOK = 'http://127.0.0.1:8317', 'MMLight', os.environ['BLISS_API_TOKEN']
sys.path.insert(0, os.path.join(REPO, 'art', 'tools'))
from engine_check_advanced import post

A = [('SM_Floor_Planks_4m', (0, 0, 0), 0), ('SM_Floor_Planks_4m', (-4, 0, 0), 0), ('SM_Floor_Planks_4m', (4, 0, 0), 0),
     ('SM_Bed_Keeper', (0, 0, 0), 0), ('SM_Bed_Sheet', (0, 0, 0), 0), ('SM_Bed_Blanket_Blue', (0, 0, 0), 0),
     ('SM_Bedspread_Patchwork', (0, 0, 0), 0), ('SM_Pillow', (0, 0.68, 0.84), 0),
     ('SM_Plush_Calico', (0.18, 0.62, 0.92), 0),
     ('SM_BlanketChest', (0, -1.45, 0), 0), ('SM_Washstand', (2.0, 0.9, 0), 0), ('SM_JugBasin_Willow', (2.0, 0.92, 0.8), 0),
     ('SM_Grate_Small', (-2.5, 1.6, 0), 0), ('SM_ReadingChair', (-2.0, -0.3, 0), 150), ('SM_SideTable', (-1.3, -0.9, 0), 0),
     ('SM_Lamp_PaperShade', (-1.3, -0.9, 0.65), 0), ('SM_Rug_Turkey', (-2.0, -0.5, 0.0), 0),
     ('SM_WindowSeat', (2.7, -1.0, 0), -90), ('SM_WindowCurtains_Chintz', (3.0, -1.0, 0.5), -90),
     ('SM_KeeperShelf_4m', (0, 1.75, 0), 0), ('SM_Picture_Harbour', (-1.0, 1.99, 1.75), 0), ('SM_Picture_Owl', (1.0, 1.99, 1.75), 0),
     ('SM_Footstool', (-1.5, -1.5, 0), 0)]
B = [('SM_Floor_Planks_4m', (20, 0, 0), 0), ('SM_Floor_Planks_4m', (24, 0, 0), 0),
     ('SM_Wall_Portal_P1_4m', (20, 1.9, 0), 0), ('SM_Portal_Threshold', (20, 1.9, 0), 0), ('SM_PortalCurtain_Rod', (20, 1.9, 0), 0),
     ('SM_PortalCurtain_L', (18.65, 1.41, 0), 0), ('SM_PortalCurtain_R', (21.35, 1.41, 0), 0),
     ('SM_Trapdoor_Floor', (24, 0, 0), 0)]
C = [('SM_Floor_Planks_4m', (-20, 0, 0), 0)]
for i, n in enumerate(('Stand', 'Sit', 'Petted', 'Fetch', 'Loaf', 'Walk_1')):
    C.append((f'SM_Novel_{n}', (-21.5 + i * 0.6, 0.3, 0), 0))
C += [('SM_Plush_Calico', (-20.6, -0.6, 0), 0), ('SM_WakefulCollar', (-19.9, -0.6, 0), 0)]


def eng(p):
    return [round(-p[0], 4), round(p[2], 4), round(p[1], 4)]


def yawq(deg):
    t = math.radians(deg) / 2
    return [0, round(math.sin(t), 6), 0, round(math.cos(t), 6)]


def pitchq_leaf():                      # the open trapdoor leaf: -110 about Blender X (engine -X)
    t = math.radians(110) / 2
    return [round(math.sin(t), 6), 0, 0, round(math.cos(t), 6)]


meshes = sorted({m for m, _, _ in A + B + C} | {'SM_Trapdoor_Leaf'})
parts = {}
for mesh in meshes:
    src = os.path.join(REPO, 'project', 'assets', 'models', mesh + '.glb')
    r = post(URL, TOK, '/api/import_mesh', {'project': PROJ, 'name': mesh + '_chk', 'origin': 'authored', 'length': 0,
                                             'src_b64': base64.b64encode(open(src, 'rb').read()).decode()})
    parts[mesh] = [q if isinstance(q, str) else q.get('name') for q in (r.get('parts') or [mesh + '_chk'])]
    if not r.get('ok'):
        print(mesh, r.get('error'))

ops = [{'op': 'scene.set', 'name': 'art_bedroom_check'},
       {'op': 'object.create', 'name': 'Environment', 'components': {'Environment': {'ambient': 0.45, 'ambient_r': 1, 'ambient_g': 0.93, 'ambient_b': 0.85,
                                                                                      'sky_r': 0.04, 'sky_g': 0.04, 'sky_b': 0.05, 'exposure': 1.1}}}]
LIGHTS = [((0, -2.5, 2.6), 6, 9), ((-2.0, 0.5, 2.2), 3, 6), ((2.2, -0.5, 2.2), 3, 6),
          ((20, -1.5, 3.2), 6, 9), ((24, -1.5, 2.5), 4, 6), ((-20, -1.6, 1.6), 5, 6), ((-21.5, 0.6, 1.2), 2, 4), ((-19.0, 0.6, 1.2), 2, 4)]
for i, (p, inten, rng) in enumerate(LIGHTS):
    ops.append({'op': 'object.create', 'name': f'Light_{i}', 'pos': eng(p),
                'components': {'PointLight': {'intensity': inten, 'range': rng, 'col_r': 1, 'col_g': 0.92, 'col_b': 0.8, 'shadows': 0}}})
n = 0
for mesh, pos, yaw in A + B + C:
    for part in parts[mesh]:
        n += 1
        ops.append({'op': 'object.create', 'name': f'{part}_{n}', 'pos': eng(pos), 'rot': yawq(yaw),
                    'components': {'MeshRenderer': {'mesh': part}}})
for part in parts['SM_Trapdoor_Leaf']:                     # hinge at the frame's SOCKET_Hinge (0, 0.49, -0.05)
    ops.append({'op': 'object.create', 'name': f'{part}_open', 'pos': eng((24, 0.49, -0.05)), 'rot': pitchq_leaf(),
                'components': {'MeshRenderer': {'mesh': part}}})
ops.append({'op': 'scene.finish'})
try:
    post(URL, TOK, '/api/scene_delete', {'project': PROJ, 'name': 'art_bedroom_check'})
except Exception:
    pass
r = post(URL, TOK, '/api/author', {'project': PROJ, 'scene': 'art_bedroom_check', 'new': 'art_bedroom_check', 'ops': ops})
print('author', r.get('ok'), r.get('error'), n, 'objects')
VIEWS = {'kit': [0, 0.7, 0.0, 20, 28, 6.2], 'doors': [-22, 1.6, 0.6, 15, 12, 7.5], 'novel': [20.5, 0.25, -0.1, 25, 16, 2.6]}
for k, cam in VIEWS.items():
    png, hdr = post(URL, TOK, '/api/render', {'project': PROJ, 'scene': 'art_bedroom_check', 'width': 1920, 'height': 1080,
                                              'settle': 8000, 'camera': cam}, raw=True)
    out = os.path.join(REPO, 'art', 'renders', f'engine_bedroom_{k}.png')
    open(out, 'wb').write(png)
    print('render', out)
