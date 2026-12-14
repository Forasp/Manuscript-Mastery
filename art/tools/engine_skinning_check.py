"""Usage: python art/tools/engine_skinning_check.py <repo>   (BLISS_API_TOKEN set; dev server on :8317, project MMLight,
an engine with skeletal animation: mm/integration3 74a661a or later)

Novel's skinned clips in the engine (docs/animation.md in the engine): SK_Novel.glb imported as it is,
seven cats in a row each with an Animator playing one clip (idle, walk, trot, sit, petted, fetch, loaf),
an eighth with no Animator (the bind pose) at the end. Rendered by the dev server (headless Edge) twice,
at two different settle times, so each clip is caught mid-play at two instants:
art/renders/engine_skin_{a,b}.png, and one close-up per clip art/renders/engine_skin_<clip>.png.

--mesh SK_Novel_Hare (or _Terrier, _Fox: Novel's other kinds, build_novel_kinds.py) checks that skinned mesh
instead; its renders are art/renders/engine_skin_<kind>_{a,b}.png."""
import base64, math, os, sys
REPO = sys.argv[1]
URL, PROJ, TOK = 'http://127.0.0.1:8317', 'MMLight', os.environ['BLISS_API_TOKEN']
sys.path.insert(0, os.path.join(REPO, 'art', 'tools'))
from engine_check_advanced import post

CLIPS = ['idle', 'walk', 'trot', 'sit', 'petted', 'fetch', 'loaf']
MESH = sys.argv[sys.argv.index('--mesh') + 1] if '--mesh' in sys.argv else 'SK_Novel'
TAG = '' if MESH == 'SK_Novel' else MESH.split('_')[-1].lower() + '_'
src = os.path.join(REPO, 'project', 'assets', 'models', MESH + '.glb')
r = post(URL, TOK, '/api/import_mesh', {'project': PROJ, 'name': MESH, 'origin': 'authored', 'length': 0,
                                         'src_b64': base64.b64encode(open(src, 'rb').read()).decode()})
print('import', r.get('ok'), r.get('error'), r.get('parts'), (r.get('report') or r.get('log') or '')[:300] if isinstance(r.get('report') or r.get('log'), str) else '')
parts = [q if isinstance(q, str) else q.get('name') for q in (r.get('parts') or [MESH])]
fl = post(URL, TOK, '/api/import_mesh', {'project': PROJ, 'name': 'SM_Floor_Planks_4m_chk', 'origin': 'authored', 'length': 0,
                                          'src_b64': base64.b64encode(open(os.path.join(REPO, 'project', 'assets', 'models',
                                                                                         'SM_Floor_Planks_4m.glb'), 'rb').read()).decode()})
floor = [q if isinstance(q, str) else q.get('name') for q in (fl.get('parts') or ['SM_Floor_Planks_4m_chk'])]

SP = 0.75                                    # metres between cats
X0 = -SP * 3.5
ops = [{'op': 'scene.set', 'name': 'art_skin_check'},
       {'op': 'object.create', 'name': 'Environment', 'components': {'Environment': {'ambient': 0.55, 'ambient_r': 1, 'ambient_g': 0.95, 'ambient_b': 0.9,
                                                                                      'sky_r': 0.05, 'sky_g': 0.05, 'sky_b': 0.06, 'exposure': 1.1}}}]
for i, (x, z) in enumerate(((-1.5, -1.6), (1.5, -1.6), (0, -2.2), (-3.2, -0.8), (3.2, -0.8))):
    ops.append({'op': 'object.create', 'name': f'Light_{i}', 'pos': [x, 1.6, z],
                'components': {'PointLight': {'intensity': 4, 'range': 6, 'col_r': 1, 'col_g': 0.94, 'col_b': 0.85, 'shadows': 0}}})
for k in (-1, 0, 1):
    for f in floor:
        ops.append({'op': 'object.create', 'name': f'Floor_{k}_{f}', 'pos': [k * 4.0, 0, 0], 'components': {'MeshRenderer': {'mesh': f}}})
# the cat faces Blender -Y = engine -Z; turn it a little toward a camera in front (-Z)
yaw = math.radians(-35) / 2
q = [0, round(math.sin(yaw), 6), 0, round(math.cos(yaw), 6)]
for i, clip in enumerate(CLIPS + ['bind']):
    comps = {'MeshRenderer': {'mesh': parts[0]}}
    if clip != 'bind':
        comps['Animator'] = {'on': 1, 'clip': clip, 'speed': 1, 'loop': 0 if clip == 'sit' else 1, 'crossfade': 0}
    ops.append({'op': 'object.create', 'name': f'Novel_{clip}', 'pos': [round(X0 + i * SP, 3), 0, 0], 'rot': q, 'components': comps})
ops.append({'op': 'scene.finish'})
try:
    post(URL, TOK, '/api/scene_delete', {'project': PROJ, 'name': 'art_skin_check'})
except Exception:
    pass
r = post(URL, TOK, '/api/author', {'project': PROJ, 'scene': 'art_skin_check', 'new': 'art_skin_check', 'ops': ops})
print('author', r.get('ok'), r.get('error'))
for tag, settle in (('a', 4000), ('b', 4450)):
    png, hdr = post(URL, TOK, '/api/render', {'project': PROJ, 'scene': 'art_skin_check', 'width': 1920, 'height': 700,
                                              'settle': settle, 'camera': [0, 0.25, 0, 0, 12, 4.2]}, raw=True)
    open(os.path.join(REPO, 'art', 'renders', f'engine_skin_{TAG}{tag}.png'), 'wb').write(png)
    print('render', tag)
if '--each' in sys.argv:                     # one close-up per clip, two instants 300 ms apart, side by side
    from PIL import Image
    import io
    for i, clip in enumerate(CLIPS):
        x = round(X0 + i * SP, 3)
        shots = []
        for settle in (3000, 3300):
            png, hdr = post(URL, TOK, '/api/render', {'project': PROJ, 'scene': 'art_skin_check', 'width': 640, 'height': 480,
                                                      'settle': settle, 'camera': [round(x - SP, 3), 0.16, 0, 0, 8, 0.95]}, raw=True)
            shots.append(Image.open(io.BytesIO(png)).convert('RGB'))
        sheet = Image.new('RGB', (1280, 480))
        sheet.paste(shots[0], (0, 0)); sheet.paste(shots[1], (640, 0))
        sheet.save(os.path.join(REPO, 'art', 'renders', f'engine_skin_{TAG}{clip}.png'))
        print('render', clip)
