# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""WALL TRIM, ONE PIECE PER ROOM (#252: the string courses and cornice, baked into each tall wall piece, crossed the lancets'
glass, vanished over the portals and stopped short where a 3 m piece topped up a 6 m one). The kit's walls are bare now
(build_bigrooms.build_wall) and each room's bands are made here from tools/trim_plan.py's runs, worked out from the room's
layout: a string course 5 cm proud and 8 cm tall with its top on the storey line, and a two-step cornice (12 and 6 cm proud)
under the ceiling. No colliders: the trim is only to look at. Rerun a room after its walls, openings or decks move.

  blender -b --factory-startup -P build_trim.py -- [room ...] [--export] [--runs DIR]
writes SM_Trim_<Room> (tiled glb with --export), and its runs as JSON to DIR; rooms with no wall over 3 m get none.
tools/trim_layouts.py puts the pieces into the layouts; tools/trim_plan.py --draw draws the elevations."""
import bpy, bmesh, json, sys, os
from mathutils import Vector

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mm_common as mm          # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import trim_plan as tp          # noqa: E402
LAYOUTS = os.path.join(ROOT, 'art', 'layouts')


def piece_name(room):
    return 'SM_Trim_' + ''.join(w.capitalize() for w in room.replace('_', '-').split('-'))


def build(name, runs, coll, limewash=False):
    import build_bigrooms as bb
    bm = bmesh.new()

    def box(r, n0, n1, z0, z1, mat):
        ax, nn = Vector(r['ax']), Vector(r['n'])
        a0, a1 = r['s']
        vs = [bm.verts.new(ax * s + nn * (r['off'] + o) + Vector((0, 0, z))) for s in (a0, a1) for o in (n0, n1) for z in (z0, z1)]
        res = bmesh.ops.convex_hull(bm, input=vs)
        for f in [g for g in res['geom'] if isinstance(g, bmesh.types.BMFace)]:
            f.material_index = mat
    for r in runs:
        if r.get('dropped'):
            continue
        if r['kind'] == 'string':
            box(r, 0.0, 0.05, r['z'] - 0.08, r['z'], bb.STONE)
        else:
            box(r, 0.0, 0.12, r['z'] - 0.35, r['z'] - 0.2, bb.PLASTER)
            box(r, 0.0, 0.06, r['z'] - 0.2, r['z'] - 0.1, bb.PLASTER)
    ob = bb.finish(name, bm, coll, smooth_angle=30)
    if limewash:
        for i, mat in bb.WING.items():
            if i < len(ob.data.materials):
                ob.data.materials[i] = mm.tiling_material(mat)
    return ob


def main():
    a = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    export = '--export' in a
    rdir = a[a.index('--runs') + 1] if '--runs' in a else None
    rooms = [x for x in a if not x.startswith('--') and x != rdir]
    if not rooms:
        rooms = tp.rooms()
    made = {}
    for room in rooms:
        try:
            d = json.load(open(os.path.join(LAYOUTS, room + '.json'), encoding='utf-8'))
        except (OSError, ValueError):
            continue
        if not isinstance(d, dict) or 'pieces' not in d:
            continue
        runs = tp.plan(room)
        if rdir:
            os.makedirs(rdir, exist_ok=True)
            json.dump(runs, open(os.path.join(rdir, room + '.json'), 'w', encoding='utf-8'), indent=1)
        kept = [r for r in runs if not r.get('dropped')]
        limewash = tp.limewash(room)
        mm.reset_scene()
        if not kept:
            print(f'TRIM {room}: none', flush=True)
            continue
        name = piece_name(room)
        build(name, kept, mm.collection(name), limewash)
        if export:
            mm.export_tiled([name])
        made[room] = dict(piece=name, runs=len(kept), metres=round(sum(r['s'][1] - r['s'][0] for r in kept), 1))
        print(f'TRIM {room}: {name} {made[room]}', flush=True)
    print('TRIM_DONE', json.dumps(made), flush=True)


if __name__ == '__main__':
    main()
