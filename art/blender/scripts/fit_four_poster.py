# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""SM_KeepersBedroomFourPosterBed (art-themed's Tripo bed, abf2a59d) made the Keeper's Bed for game core's round 43.

- Turned +90 deg about Z so its head (the gabled headboard) is at +Y, as on SM_Bed_Keeper; the fit left it at +X.
- Colliders: the frame and mattress up to the mattress top, the headboard, the four posts (with the tied drapes) and the
  canopy, in place of the fit's three stacked boxes (which filled the bed up to the canopy).
- SM_Bed_Keeper's seven sockets with the same extras, fitted to this mattress (x +-0.65, y -0.75..+0.79, the top 0.78 at
  the foot rising to 0.83 at the head; build_bedroom.MAT). The sheet, blankets and bedspreads in build_bedroom.py are
  modelled on this mattress in the bed's own space.
- Exports project/assets/models/SM_KeepersBedroomFourPosterBed.glb and tiled/ (the baked atlas, WebP), and updates the
  sidecar art/layouts/props/SM_KeepersBedroomFourPosterBed.json (width/depth/footprint after the turn, colliders, sockets).

Idempotent: a glb that already has SOCKET_Pillow is not turned again.

    blender -b --factory-startup --python art/blender/scripts/fit_four_poster.py
"""
import json
import math
import os
import sys

import bpy
from mathutils import Matrix

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mm_common as mm
import build_bedroom as bd

NAME = 'SM_KeepersBedroomFourPosterBed'
GLB = os.path.join(mm.MODELS_OUT, NAME + '.glb')
SIDECAR = os.path.join(mm.ART, 'layouts', 'props', NAME + '.json')


def bounds(vs):
    return [min(v[k] for v in vs) for k in range(3)], [max(v[k] for v in vs) for k in range(3)]


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=GLB)
    turned = 'SOCKET_Pillow' in bpy.data.objects
    coll = bpy.data.collections.new(NAME)
    bpy.context.scene.collection.children.link(coll)
    for o in list(bpy.data.objects):
        if o.name.startswith('COL_') or o.name.startswith('SOCKET_'):
            bpy.data.objects.remove(o)
            continue
        for c in o.users_collection:
            c.objects.unlink(o)
        coll.objects.link(o)
        if not turned:
            o.data.transform(Matrix.Rotation(math.radians(90), 4, 'Z') @ o.matrix_world)
            o.matrix_world = Matrix()
    ob = bpy.data.objects[NAME]
    vs = [v.co.copy() for v in ob.data.vertices]
    lo, hi = bounds(vs)
    M = bd.MAT
    top = bd.mattress_z(M['y1'])
    # colliders: the frame and mattress; the headboard; four posts (with the drapes tied to them); the canopy
    mm.collider_box('COL_FourPoster', (M['hx'] * -1 - 0.07, M['y0'] - 0.09, 0), (M['hx'] + 0.07, M['y1'], round(top, 3) - 0.03), coll)
    mm.collider_box('COL_FourPoster_Head', (-M['hx'], M['y1'] - 0.02, 0.3), (M['hx'], M['y1'] + 0.06, 1.55), coll)
    posts = []
    for sx in (-1, 1):
        for sy in (-1, 1):
            q = [v for v in vs if 1.0 < v.z < 1.9 and v.x * sx > 0.45 and v.y * sy > 0.5]
            plo, phi = bounds(q)
            posts.append((plo, phi))
            mm.collider_box(f'COL_FourPoster_Post_{len(posts)}', (plo[0], plo[1], 0), (phi[0], phi[1], 2.05), coll)
    zc = max(v.z for v in vs) - 0.25
    mm.collider_box('COL_FourPoster_Canopy', (lo[0], lo[1], zc), (hi[0], hi[1], hi[2]), coll)
    # SM_Bed_Keeper's sockets, on this mattress
    zm = round(bd.mattress_z(0.0), 3)
    py = round(M['y1'] - 0.35, 3)
    zp = round(bd.mattress_z(py), 3)
    yf = round(M['y0'] + 0.3, 3)
    mm.socket('SOCKET_Sheet', (0, 0, zm), coll, holds='SM_Bed_Sheet', step=1, puzzle='keepers-bedroom.made')
    mm.socket('SOCKET_Blanket', (0, 0, zm), coll, holds='SM_Bed_Blanket_Blue|SM_Bed_Blanket_Grey', step=2)
    mm.socket('SOCKET_Pillow', (0, py, zp), coll, holds='SM_Pillow', step=3)
    mm.socket('SOCKET_Bedspread', (0, 0, zm), coll, holds='SM_Bedspread_*', slot='bedspread', cosmetic=True)
    mm.socket('SOCKET_CatPillow', (0.18, py, round(zp + 0.14, 3)), coll, holds='SM_Plush_Calico', step=4,
              note='the cat back on the pillow, where it was; Novel wakes here')
    mm.socket('SOCKET_CatFoot', (0, yf, round(bd.mattress_z(yf) + 0.05, 3)), coll, use='novel_sleeps',
              note='a woken one sleeps at the foot of the bed')
    mm.socket('SOCKET_Sleep', (0, 0.1, round(zm + 0.1, 3)), coll, use='sleep', hours=8, facing='+y')
    mm.export_glb(coll, NAME)
    mm.export_glb(coll, NAME, subdir='tiled', reorder=False, image_format='WEBP')
    # the sidecar
    s = json.load(open(SIDECAR, encoding='utf-8')) if os.path.exists(SIDECAR) else {'name': NAME}
    s.update(width=round(hi[0] - lo[0], 3), depth=round(hi[1] - lo[1], 3), height=round(hi[2] - lo[2], 3),
             footprint=[round(lo[0], 3), round(hi[0], 3), round(lo[1], 3), round(hi[1], 3)],
             colliders=len([o for o in coll.objects if o.name.startswith('COL_')]),
             head='+y', mattress={'x': [-M['hx'], M['hx']], 'y': [M['y0'], M['y1']], 'top': [round(bd.mattress_z(M['y0']), 3), round(top, 3)]},
             sockets=sorted(o.name for o in coll.objects if o.name.startswith('SOCKET_')))
    with open(SIDECAR, 'wb') as f:
        f.write(json.dumps(s, indent=1).encode('utf-8'))
    print('FOURPOSTER', json.dumps({'turned_now': not turned, 'posts': [[[round(a, 3) for a in p[0][:2]], [round(a, 3) for a in p[1][:2]]] for p in posts],
                                    'sidecar': s}))


if __name__ == '__main__':
    main()
