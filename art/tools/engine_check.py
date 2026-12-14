#!/usr/bin/env python3
"""Import the kit into a running Bliss dev server and render it.

    set BLISS_API_TOKEN=blsk_...      (an `author` token; see docs/art-pipeline.md)
    python art/tools/engine_check.py [--url http://127.0.0.1:8316] [--project ManuscriptMastery]

1. POST /api/import_mesh for every project/assets/models/*.glb: the same
   path as the editor's Assets > Import Model. Each asset goes in at its true
   size (`length` = its longest dimension), forward +z.
2. Also imports book variants: the blank's glb with a composited cover
   swapped in (art/textures/books/<id>_basecolor.png). That is the proof that
   any cover fits the shared book UVs.
3. Authors the scene `art_kit_check` (bays, rail, ladder, books on shelves,
   furniture, floor, wall) and renders it to art/renders/engine_kit*.png.

The editor's default camera sits ~60 m from the origin, so the layout is
scaled up uniformly (MeshRenderer.vis_scale and positions x SCALE), which
looks the same as bringing the camera in.

--edge-runner: render through a patched copy of bliss/server/render_runner.js
instead of /api/render. With Edge as BLISS_CHROMIUM the editor picks WebGPU,
and the pinned runner (which checks for a WebGL2 context) reports a good
frame as "WebGL2 never came up". The copy also accepts GL.backend 'webgpu'.
It needs a session, so set BLISS_USER / BLISS_PASS (a local test account).
"""
import argparse
import base64
import glob
import math
import json
import os
import struct
import urllib.error
import urllib.request

ART = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPO = os.path.dirname(ART)
MODELS = os.path.join(REPO, 'project', 'assets', 'models')
SPEC = json.load(open(os.path.join(ART, 'kit_spec.json'), encoding='utf-8'))
SCALE = 10.0
OFFSET = [0.0, 0.0]
CUTAWAY = True       # review renders leave out the two walls nearest the editor camera (south, west)
ROOM_YAW = 0.0


# ------------------------------------------------------------------- glb --
def read_glb(data):
    off, gltf, binblob = 12, None, b''
    while off < len(data):
        clen, ctype = struct.unpack('<II', data[off:off + 8])
        chunk = data[off + 8: off + 8 + clen]
        if ctype == 0x4E4F534A:
            gltf = json.loads(chunk)
        elif ctype == 0x004E4942:
            binblob = chunk
        off += 8 + clen + (-clen % 4)
    return gltf, binblob


def write_glb(gltf, binblob):
    js = json.dumps(gltf, separators=(',', ':')).encode()
    js += b' ' * (-len(js) % 4)
    binblob += b'\0' * (-len(binblob) % 4)
    total = 12 + 8 + len(js) + 8 + len(binblob)
    return (struct.pack('<III', 0x46546C67, 2, total) + struct.pack('<II', len(js), 0x4E4F534A) + js
            + struct.pack('<II', len(binblob), 0x004E4942) + binblob)


def bounds(gltf):
    """glTF-space min/max of meshes[0]'s positions (what the importer compiles)."""
    acc = gltf['accessors'][gltf['meshes'][0]['primitives'][0]['attributes']['POSITION']]
    return acc['min'], acc['max']


def swap_base_colour(data, png_bytes):
    """Replace the base-colour image of meshes[0]'s material, rebuilding the
    binary chunk so every bufferView keeps a valid offset."""
    gltf, blob = read_glb(data)
    prim = gltf['meshes'][0]['primitives'][0]
    mat = gltf['materials'][prim['material']]
    tex = gltf['textures'][mat['pbrMetallicRoughness']['baseColorTexture']['index']]
    target = gltf['images'][tex['source']]['bufferView']
    out = b''
    for i, bv in enumerate(gltf['bufferViews']):
        chunk = png_bytes if i == target else blob[bv.get('byteOffset', 0): bv.get('byteOffset', 0) + bv['byteLength']]
        out += b'\0' * (-len(out) % 4)
        bv['byteOffset'] = len(out)
        bv['byteLength'] = len(chunk)
        out += chunk
    gltf['buffers'][0]['byteLength'] = len(out)
    gltf['images'][tex['source']]['mimeType'] = 'image/png'
    return write_glb(gltf, out)


# ------------------------------------------------------------------ http --
class Api:
    def __init__(self, url, token):
        self.url, self.token = url.rstrip('/'), token

    def post(self, path, body, raw=False):
        req = urllib.request.Request(self.url + path, data=json.dumps(body).encode(),
                                     headers={'Content-Type': 'application/json',
                                              'Authorization': 'Bearer ' + self.token})
        with urllib.request.urlopen(req, timeout=300) as r:
            return (r.read(), dict(r.headers)) if raw else json.loads(r.read())


# ---------------------------------------------------------------- layout --
def engine_pos(origin_b, centre_g):
    """Blender-space object origin + glTF-space bbox centre -> engine position.
    Blender (x, y, z) -> glTF (x, z, -y) -> importer (+z forward) (-x, y, -z)."""
    bx, by, bz = origin_b
    gx, gy, gz = centre_g
    cx, cy, cz = bx + gx, by - gz, bz + gy          # mesh centre in Blender space
    return [round(-cx * SCALE, 3), round(cz * SCALE, 3), round(cy * SCALE, 3)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--url', default='http://127.0.0.1:8316')
    ap.add_argument('--project', default='ManuscriptMastery')
    ap.add_argument('--token', default=os.environ.get('BLISS_API_TOKEN'))
    ap.add_argument('--skip-import', action='store_true')
    ap.add_argument('--scene', default='kit', choices=['kit', 'vestibule'])
    ap.add_argument('--slice-books', help='glob of book YAML: import those books as BK_<id> cover variants')
    ap.add_argument('--only', nargs='*', help='import only these mesh names')
    ap.add_argument('--edge-runner', action='store_true', help='render via the patched local runner (see doc)')
    a = ap.parse_args()
    api = Api(a.url, a.token)

    meshes = {}
    for f in sorted(os.listdir(MODELS)):
        if f.endswith('.glb'):
            data = open(os.path.join(MODELS, f), 'rb').read()
            meshes[f[:-4]] = data
    books = os.path.join(ART, 'textures', 'books')
    variants = {'SM_Book_Octavo': ['ex-attested-octavo', 'ex-projected-octavo', 'ex-victorian-cloth'],
                'SM_Book_Quarto': ['ex-legendary-quarto', 'ex-severed-quarto'],
                'SM_Book_Folio': ['ex-divergent-folio'],
                'SM_Book_Scroll': ['ex-attested-scroll'],
                'SM_Book_Tablet': ['ex-legendary-tablet']}
    for blank, ids in variants.items():
        for bid in ids:
            png = open(os.path.join(books, bid + '_basecolor.png'), 'rb').read()
            meshes['BK_' + bid.replace('-', '_')] = swap_base_colour(meshes[blank], png)
    if a.slice_books:                    # the real books, on their form's blank
        import yaml
        for pth in sorted(glob.glob(a.slice_books)):
            bk = yaml.safe_load(open(pth, encoding='utf-8'))
            png_path = os.path.join(books, bk['id'] + '_basecolor.png')
            if bk.get('kind') != 'book' or not os.path.exists(png_path) or bk.get('form') in ('c', 's', 't'):
                continue
            blank = BLANK_FOR[{'': 'o', 'q': 'q', 'f': 'f'}.get(bk.get('form') or '', 'o')]
            meshes['BK_' + bk['id'].replace('-', '_')] = swap_base_colour(meshes[blank], open(png_path, 'rb').read())

    info = {}
    for name, data in meshes.items():
        gltf, _ = read_glb(data)
        lo, hi = bounds(gltf)
        length = max(h - l for h, l in zip(hi, lo))
        info[name] = {'centre': [(h + l) / 2 for h, l in zip(hi, lo)], 'length': length}
        if not a.skip_import and (not a.only or name in a.only):
            r = api.post('/api/import_mesh', {'project': a.project, 'name': name, 'forward': '+z',
                                              'length': round(length, 4),
                                              'src_b64': base64.b64encode(data).decode()})
            print(f"import {name:34s} {'ok' if r.get('ok') else r.get('error')}  {r.get('log', '').strip()[-70:]}")

    global SCALE
    scene_id = {'kit': 'art_kit_check', 'vestibule': 'art_vestibule'}[a.scene]
    SCALE = {'kit': 10.0, 'vestibule': 6.0}[a.scene]
    OFFSET[:] = {'kit': (0, 0), 'vestibule': (0, 5.0)}[a.scene]       # centre the room on the editor camera's target
    global ROOM_YAW
    # The editor camera looks from the room's south-east; turning the room 90 degrees
    # puts it south-west, facing the east bays, with the north wall behind them.
    ROOM_YAW = {'kit': 0.0, 'vestibule': 90.0}[a.scene]
    ops = [{'op': 'scene.set', 'name': scene_id}]
    n = [0]

    def place(mesh, origin, yaw=0.0):
        """Put a kit mesh with its Blender-space origin at `origin`, turned
        `yaw` degrees about up. The importer recentred the mesh on its bbox,
        so the bbox-centre offset is rotated too."""
        n[0] += 1
        gx, gy, gz = info[mesh]['centre']
        ox, oy, oz = gx, -gz, gy
        t = math.radians(yaw)
        rx, ry = ox * math.cos(t) - oy * math.sin(t), ox * math.sin(t) + oy * math.cos(t)
        bx, by, bz = origin
        cx, cy, cz = bx + rx + OFFSET[0], by + ry + OFFSET[1], bz + oz
        if ROOM_YAW:                        # turn the whole room about the camera target
            u = math.radians(ROOM_YAW)
            cx, cy = cx * math.cos(u) - cy * math.sin(u), cx * math.sin(u) + cy * math.cos(u)
            yaw, t = yaw + ROOM_YAW, t + u
        op = {'op': 'object.create', 'name': f'{mesh}_{n[0]}',
              'pos': [round(-cx * SCALE, 3), round(cz * SCALE, 3), round(cy * SCALE, 3)],
              'components': {'MeshRenderer': {'mesh': mesh, 'vis_scale': SCALE}}}
        if yaw:                             # rot is a quaternion (x, y, z, w) about engine +Y
            # Blender (x, y, z) -> engine (-x, z, y): a +Z turn in Blender is a +Y turn here
            op['rot'] = [0, round(math.sin(t / 2), 6), 0, round(math.cos(t / 2), 6)]
        ops.append(op)

    {'kit': layout_kit, 'vestibule': layout_vestibule}[a.scene](place, info)
    ops.append({'op': 'scene.finish'})
    try:                                   # start clean: author appends to an existing scene
        api.post('/api/scene_delete', {'project': a.project, 'name': scene_id})
    except urllib.error.HTTPError:
        pass
    r = api.post('/api/author', {'project': a.project, 'scene': scene_id, 'new': scene_id, 'ops': ops})
    print('author', r.get('ok'), r.get('saved', r.get('error')))
    out = os.path.join(ART, 'renders', 'engine_kit.png' if a.scene == 'kit' else f'engine_{a.scene}.png')
    if a.edge_runner:
        print('render', render_local(a.url, a.project, scene_id, out))
    else:
        png, hdr = api.post('/api/render', {'project': a.project, 'scene': scene_id,
                                            'width': 1600, 'height': 900, 'settle': 8000}, raw=True)
        open(out, 'wb').write(png)
        print('render', out, {k: v for k, v in hdr.items() if k.lower().startswith('x-bliss')})


BLANK_FOR = {'o': 'SM_Book_Octavo', 'q': 'SM_Book_Quarto', 'f': 'SM_Book_Folio',
             's': 'SM_Book_Scroll', 't': 'SM_Book_Tablet'}


def fill_bay(place, x, y, yaw, variant, rng, choose):
    """Books on every row of a bay whose back-bottom-centre is at (x, y),
    turned `yaw` (0 = facing -Y)."""
    bc = SPEC['bookcase']
    v = bc['variants'][variant]
    D = v['depth']
    t = math.radians(yaw)

    def at(lx, ly, lz):                     # bay-local -> world
        return (x + lx * math.cos(t) - ly * math.sin(t), y + lx * math.sin(t) + ly * math.cos(t), lz)
    z = bc['plinth_height']
    for row in v['rows']:
        top = z + bc['shelf_thickness']
        form = row['form']
        fs = SPEC['book_forms'][form]
        cnt = row.get('cubbies') or int(bc['inner_width'] // fs['slot_pitch'])
        pitch = bc['inner_width'] / cnt if row.get('cubbies') else fs['slot_pitch']
        for s in range(cnt):
            if rng.random() < 0.35:
                continue
            lx = -bc['inner_width'] / 2 + pitch * (s + 0.5)
            ly = -D + 0.2 if form == 's' else -D + fs['width'] / 2 + 0.01
            place(choose(form), at(lx, ly, top), yaw)
        z = top + row['clear']
    place('SM_LadderRail', at(0, -D, bc['rail_height']), yaw)


def layout_kit(place, info):
    import random
    rng = random.Random(3)
    showcase = {'o': ['BK_ex_attested_octavo', 'BK_ex_projected_octavo', 'BK_ex_victorian_cloth'],
                'q': ['BK_ex_legendary_quarto', 'BK_ex_severed_quarto'], 'f': ['BK_ex_divergent_folio'],
                's': ['BK_ex_attested_scroll'], 't': ['BK_ex_legendary_tablet']}
    for x in (-2, 0, 2):
        for y in (-3, -1, 1):
            place('SM_Floor_Stone_2m', (x, y, 0))
        place('SM_Wall_Plaster_2m', (x, 0.15, 0))
    for mesh, x, variant in (('SM_Bookcase_Standard', -1.0, 'standard'), ('SM_Bookcase_Standard', 0.0, 'standard'),
                             ('SM_Bookcase_Oversize', 1.0, 'oversize')):
        place(mesh, (x, 0, 0))
        fill_bay(place, x, 0, 0, variant, rng,
                 lambda f: rng.choice(showcase[f]) if rng.random() < 0.5 else BLANK_FOR[f])
    D0 = SPEC['bookcase']['variants']['standard']['depth']
    place('SM_RollingLadder', (-1.3, -D0 - 0.07 - 0.0875 - 0.52, 0))
    place('SM_ReadingDesk', (0.4, -2.0, 0))
    place('SM_Chair', (0.4, -2.65, 0), yaw=180)
    place('SM_Lectern', (-1.0, -2.0, 0), yaw=-20)
    place('SM_CandleStand', (1.5, -1.6, 0))


def layout_vestibule(place, info):
    """The Vestibule (rooms.md room 1) from the kit, in its mess state: an
    8 x 10 m panelled hall, marble floor, register case (north), Book Drop and
    hopper (west), four bays (east), great door (south), circulation desk in
    the middle, books blown into drifts. Room interior: x -4..4, y -10..0."""
    import random
    rng = random.Random(11)
    slice_books = sorted(k for k in info if k.startswith('BK_') and not k.startswith('BK_ex_'))
    for x in (-3, -1, 1, 3):
        for y in (-1, -3, -5, -7, -9):
            place('SM_Floor_Marble_2m', (x, y, 0))
    # north wall (y = 0, faces -Y): panelled, Reading Room door at x = 1
    for x, m in ((-3, 'SM_Wall_Panelled_2m'), (-1, 'SM_Wall_Panelled_2m'), (1, 'SM_Wall_Door_D1_Panelled_2m'), (3, 'SM_Wall_Panelled_2m')):
        place(m, (x, 0.15, 0))
    place('SM_Door_D1', (1 - 0.6, 0.15, 0))
    # west wall (x = -4, faces +X): the Book Drop
    for y, m in ((-1, 'SM_Wall_Panelled_2m'), (-3, 'SM_Wall_BookDrop_2m'), (-5, 'SM_Wall_Panelled_2m'),
                 (-7, 'SM_Wall_Panelled_2m'), (-9, 'SM_Wall_Panelled_2m')):
        if not CUTAWAY:                     # cutaway: nearest the camera in the review layout
            place(m, (-4.15, y, 0), yaw=90)  # yaw +90 turns the room face (-Y) to +X
    place('SM_BookDrop_Plate', (-4.0, -3, 1.0), yaw=90)
    place('SM_BookDrop_Hopper', (-3.55, -3, 0), yaw=90)
    # south wall (y = -10, faces +Y): the barred great doors. Left out of the
    # review render (cutaway): it stands between the editor camera and the room.
    if not CUTAWAY:
        place('SM_Wall_Panelled_2m', (-3, -10.15, 0), yaw=180)
        place('SM_Wall_Door_D2_4m', (0, -10.15, 0), yaw=180)
        place('SM_Wall_Panelled_2m', (3, -10.15, 0), yaw=180)
    # east wall (x = 4): four bays against it, colour-banded 0 / I / II / III
    for i, y in enumerate((-2.5, -3.5, -4.5, -5.5)):
        place('SM_Bookcase_Standard', (3.85, y, 0), yaw=-90)
        fill_bay(place, 3.85, y, -90, 'standard', rng,
                 lambda f: (rng.choice(slice_books) if slice_books and f == 'o' and rng.random() < 0.3 else BLANK_FOR[f]))
    for y, m in ((-1, 'SM_Wall_Panelled_2m'), (-3, 'SM_Wall_Panelled_2m'), (-5, 'SM_Wall_Panelled_2m'),
                 (-7, 'SM_Wall_Panelled_2m'), (-9, 'SM_Wall_Panelled_2m')):
        place(m, (4.15, y, 0), yaw=-90)
    # the register case on the north wall, open and empty but for two strays
    place('SM_RegisterCase', (-2.2, -0.22, 0))
    place('SM_RegisterCase_Door', (-2.2 - 0.78, -0.43, 0.1), yaw=100)    # swung open
    # circulation desk, its lamp, the coat stand and the letter rack
    place('SM_CirculationDesk', (0, -5.0, 0))       # open side north: the librarian faces the great door
    place('SM_OilLamp_Desk', (0.7, -5.5, 1.02))
    place('SM_CoatStand', (1.9, -6.6, 0))
    place('SM_LetterRack', (-1.0, -5.6, 1.02))
    # mess: drifts of books and scattered cards
    for k in range(70):
        cx, cy = rng.choice(((-1.5, -7.0), (2.0, -2.0), (-2.6, -4.0), (1.5, -8.2)))
        bx, by = cx + rng.gauss(0, 0.7), cy + rng.gauss(0, 0.6)
        m = rng.choice(slice_books) if slice_books and rng.random() < 0.7 else BLANK_FOR[rng.choice('ooq')]
        place(m, (bx, by, 0.0), yaw=rng.uniform(0, 360))
    for k in range(40):
        place('SM_CatalogueCard', (rng.uniform(-2, 2), rng.uniform(-7, -3), 0.0), yaw=rng.uniform(0, 360))


def render_local(url, project, scene, out, width=1600, height=900, settle=8000):
    import http.cookiejar
    import subprocess
    import tempfile
    bliss = os.path.join(REPO, 'bliss')
    src = open(os.path.join(bliss, 'server', 'render_runner.js'), encoding='utf-8').read()
    src = src.replace("const REPO = path.join(__dirname, '..');", 'const REPO = %s;' % json.dumps(bliss))
    old = "gl: typeof GL !== 'undefined' && !!GL.gl,"
    assert old in src, 'render_runner.js changed; re-check the patch'
    src = src.replace(old, "gl: typeof GL !== 'undefined' && (!!GL.gl || GL.backend === 'webgpu'),")
    cj = http.cookiejar.CookieJar()
    op = urllib.request.build_opener(urllib.request.HTTPCookieProcessor(cj))
    op.open(urllib.request.Request(url + '/api/login', headers={'Content-Type': 'application/json'},
                                   data=json.dumps({'user': os.environ['BLISS_USER'],
                                                    'pass': os.environ['BLISS_PASS']}).encode()))
    cookie = next(c.value for c in cj if c.name == 'bliss_session')
    with tempfile.TemporaryDirectory() as td:
        runner, req = os.path.join(td, 'runner.js'), os.path.join(td, 'req.json')
        open(runner, 'w', encoding='utf-8').write(src)
        json.dump({'base': url, 'cookie': cookie, 'project': project, 'scene_file': scene + '.bscene',
                   'width': width, 'height': height, 'play': False, 'settle': settle, 'transparent': False,
                   'chrome': False, 'select': None, 'out': out}, open(req, 'w'))
        env = dict(os.environ, NODE_PATH=os.path.join(bliss, 'node_modules'))
        env.setdefault('BLISS_CHROMIUM', os.path.join(os.environ.get('ProgramFiles(x86)', ''),
                                                      'Microsoft', 'Edge', 'Application', 'msedge.exe'))
        r = subprocess.run(['node', runner, req], capture_output=True, text=True, encoding='utf-8', env=env)
    return (r.stdout or r.stderr).strip().splitlines()[-1]


if __name__ == '__main__':
    main()
