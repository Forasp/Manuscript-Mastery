"""WALL TRIM, ONE PIECE PER ROOM (#252: "trim in the vestibule is broken all over, it overlaps windows, but then disappears
above the doors, it also awkwardly stops in a few places").

The string courses and the cornice were baked into each tall wall piece, so they crossed the lancets' glass, were missing
on the door, portal and 2 m walls, and a 6 m piece under a 3 m top-up put its "cornice" at 5.65 m. Now the kit's walls
are bare (build_bigrooms.build_wall) and each room's trim is made here, from the room as it stands:

- the wall lines are the wall pieces' room faces (a wall's room side is its local -y), merged along each face;
- a string course (5 cm proud, 8 cm tall) has its top at every storey (3 m, or the room's own deck spacing) the wall stack rises past by 0.5 m, so the
  heights are the same all round; the cornice (two steps, 12 and 6 cm proud) runs under the stack's top where a
  ceiling meets it;
- every 2 cm along each band three rays look at it (in from 0.4 m out; out from the face; down onto the band from
  0.3 m over it for a string): wherever anything but the bare face is there (an opening, a window's frame, a portal's
  surround, a gallery's deck or post, a stair, a case) the band stops, square, at it; and at a stair, column or post
  standing within 1.2 m of the face, so no band runs behind one. A band passes over an opening
  lower than it (the great door's 2.8 m under the 3 m string);
- a run stopped by another wall runs on into it by its own depth, so the inside corners close; runs parted by under
  10 cm (the crack between two pieces) are one; pieces under 0.6 m are left out. A fixture on the wall (a sconce, a plate, a bracket:
  under 0.7 m every way) doesn't cut a band: the band runs on behind it.
No colliders: the trim is only to look at. Rerun a room after its walls, openings or decks move.

  blender -b --factory-startup -P build_trim.py -- [room ...] [--export] [--runs DIR]
writes SM_Trim_<Room> (tiled glb with --export), and its runs as JSON to DIR for the elevations; rooms with no wall over
3 m get none. tools/trim_layouts.py puts the pieces into the layouts."""
import bpy, bmesh, math, json, sys, os
from mathutils import Vector

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mm_common as mm          # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
LAYOUTS = os.path.join(ROOT, 'art', 'layouts')
MODELS = os.path.join(ROOT, 'project', 'assets', 'models', 'tiled')
T = 0.15                        # half a wall's thickness
STEP = 0.02
# rooms with a look of their own, not the house's classical bands: Reaction Mass (its walls are restyled concrete, its cases
# and ribs are put in by tools/rooms_reaction_mass.py, not its layout)
SKIP = {'reaction-mass'}
FIXTURE = 0.7                   # a piece under this every way is a fixture on the wall: it doesn't cut a band
NEAR = 1.6                      # a stair, ladder, column, post or case this near the face stops a band (it would run behind it)
STANDS = ('Stair', 'Ladder', 'Column', 'Pilaster', 'SM_Post_', 'Pillar', 'Bookcase')
STUB = 0.6                      # band pieces shorter than this are left out (a bit between a deck and a surround reads as a stop)
# the tall walls whose trim used to be baked in: cut away on import if a glb still carries it
BAKED = {'SM_Wall_Plaster_4m_6', 'SM_Wall_Plaster_4m_9', 'SM_Wall_Panelled_4m_6', 'SM_Wall_Panelled_4m_9',
         'SM_Wall_Lancet_W4_4m_9', 'SM_Wall_Clerestory_W3_4m_9', 'SM_Wall_Arch_A2_4m_6', 'SM_Wall_Arch_A2G_4m_6',
         'SM_Wall_Door_D1_4m_6', 'SM_Wall_Door_D1_Panelled_4m_9', 'SM_Wall_Limewash_4m_9', 'SM_Wall_Limewash_Clerestory_W3_4m_9'}


def piece_name(room):
    return 'SM_Trim_' + ''.join(w.capitalize() for w in room.replace('_', '-').split('-'))


def load_room(d, strip=True, fixtures=False):
    """The room's pieces at their layout places; the wall pieces as (mesh, origin, yaw, width, z0, z1).
    strip=False keeps a glb's baked trim and fixtures=True its fixtures (a picture of the room as it was)."""
    sc = bpy.context.scene
    walls = []
    cache = {}                  # mesh -> ([(part name, mesh data, local matrix)], lo, hi): each glb is read once

    def kit(m):
        if m not in cache:
            before = set(bpy.data.objects)
            bpy.ops.import_scene.gltf(filepath=os.path.join(MODELS, m + '.glb'))
            new = [o for o in bpy.data.objects if o not in before]
            parts, lo, hi = [], Vector((1e9,) * 3), Vector((-1e9,) * 3)
            for o in new:
                if o.type == 'MESH' and not o.name.startswith(('COL_', 'SOCKET_')):
                    if strip and m in BAKED:      # the trim a glb of the old kit still carries: proud of the room face, over the wainscot
                        bm = bmesh.new(); bm.from_mesh(o.data)
                        kill = [v for v in bm.verts if v.co.y < -T - 0.003 and v.co.z > 2.55]
                        if kill:
                            bmesh.ops.delete(bm, geom=kill, context='VERTS'); bm.to_mesh(o.data)
                        bm.free()
                    o.data.use_fake_user = True
                    parts.append((o.name, o.data, o.matrix_world.copy()))
                    for v in o.data.vertices:
                        w = o.matrix_world @ v.co
                        lo = Vector(map(min, lo, w)); hi = Vector(map(max, hi, w))
            for o in new:
                bpy.data.objects.remove(o)
            cache[m] = (parts, lo, hi)
        return cache[m]

    for i, p in enumerate(d['pieces']):
        m = p['mesh']
        if p['pos'][2] < -0.5 or m.startswith('SM_Trim_') or not os.path.exists(os.path.join(MODELS, m + '.glb')):
            continue
        parts, lo, hi = kit(m)
        if lo.x > 1e8:
            continue
        if not fixtures and max(hi - lo) < FIXTURE and not m.startswith(('SM_Wall_', 'SM_Window', 'SM_Door', 'SM_Portal')):
            continue                # a sconce, a plate, a bracket: the band runs on behind it
        root = bpy.data.objects.new(f'P{i}|{m}', None)
        sc.collection.objects.link(root)
        root.location = p['pos']
        root.rotation_euler = (0, 0, math.radians(p.get('yaw') or 0))
        for n, me, mx in parts:
            o = bpy.data.objects.new(n, me)
            sc.collection.objects.link(o)
            o.parent = root
            o.matrix_parent_inverse.identity()
            o.matrix_basis = mx
            o['piece'] = root.name
        if m.startswith('SM_Wall_'):
            walls.append((i, m, Vector(p['pos']), (p.get('yaw') or 0) % 360, hi.x - lo.x, p['pos'][2] + lo.z, p['pos'][2] + hi.z))
    bpy.context.view_layer.update()
    load_room.decks = [p['pos'][2] for p in d['pieces'] if p['mesh'].startswith(('SM_Gallery', 'SM_Mezzanine'))]
    return walls


def runs_for(walls, gaps=None, decks=()):
    """The bands' runs; with a list for gaps, every stretch where a band is stopped and by what (for the sheets)."""
    sc = bpy.context.scene
    dg = bpy.context.evaluated_depsgraph_get()
    lines = {}
    for i, m, o, yaw, w, z0, z1 in walls:
        r = math.radians(yaw)
        ax = Vector((math.cos(r), math.sin(r), 0)); n_in = Vector((math.sin(r), -math.cos(r), 0))
        face = o + n_in * T
        key = (round(yaw) % 360, round(face.dot(n_in), 2))
        s = face.dot(ax)
        lines.setdefault(key, dict(ax=ax, n=n_in, off=face.dot(n_in), segs=[]))['segs'].append((s - w / 2, s + w / 2, z0, z1, i, m))

    def ray(o, dvec, dist):
        hit, loc, nrm, idx, ob, mx = sc.ray_cast(dg, o, dvec, distance=dist)
        return hit, loc, (ob.get('piece', ob.name) if ob else 'thing')

    def probe(L, s, z, string):
        base = L['ax'] * s + Vector((0, 0, z))
        org = base + L['n'] * (L['off'] + 0.4)
        hit, loc, who = ray(org, -L['n'], 0.7)
        if not hit or (loc - org).length > 0.41:
            return 'open'
        if (loc - org).length < 0.39:
            return who
        hit, loc, who = ray(base + L['n'] * (L['off'] + 0.01), L['n'], 0.06)          # anything against the face
        if hit:
            return who
        hit, loc, who = ray(base + L['n'] * (L['off'] + NEAR), -L['n'], NEAR - 0.02)  # a stair, a column, a post standing off it
        if hit and any(k in who for k in STANDS):
            return who
        if not string:                                                                 # a cornice wants a ceiling over it
            return 'wall' if ray(base + L['n'] * (L['off'] + 0.3), Vector((0, 0, 1)), 0.6)[0] else 'open'
        hit, loc, who = ray(base + L['n'] * (L['off'] + 0.03) + Vector((0, 0, 0.3)), Vector((0, 0, -1)), 0.3)   # a deck over it
        if hit:
            return who
        hit, loc, who = ray(base + L['n'] * (L['off'] + 0.3) + Vector((0, 0, -0.09)), Vector((0, 0, -1)), 0.6)   # a deck just under it
        return who if hit and any(k in who for k in ('Gallery', 'Mezzanine')) else 'wall'

    runs = []
    storey = 3.0                # a room whose decks stand at another regular spacing (the Memory Theatre's 2.6 m) uses it
    lv = sorted({round(z, 2) for z in decks if z > 2.0 and sum(abs(y - z) < 0.01 for y in decks) >= 2})   # a deck level, not a landing
    if len(lv) >= 2:
        steps = [round(b - a, 2) for a, b in zip(lv, lv[1:])]
        common = max(set(steps), key=steps.count)
        if abs(common - 3.0) > 0.05 and steps.count(common) >= len(steps) / 2 and all(abs(z / common - round(z / common)) < 0.02 for z in lv):
            storey = common
    for key, L in sorted(lines.items()):
        segs = L['segs']
        s0, s1 = min(g[0] for g in segs), max(g[1] for g in segs)

        def stack(s):
            here = sorted([g for g in segs if g[0] - 1e-3 <= s <= g[1] + 1e-3], key=lambda g: g[2])
            if not here:
                return None, None
            z0, z1 = here[0][2], here[0][3]
            for g in here[1:]:
                if g[2] <= z1 + 0.05:
                    z1 = max(z1, g[3])
            return z0, z1
        levels = set()
        for g in segs:
            if g[5].startswith('SM_Wall_Portal'):    # a portal's wall alone sets no bands (Flett's round room, a lobby's 3 m ceiling)
                continue
            z0, z1 = stack((g[0] + g[1]) / 2)
            if z1 and z1 - z0 > 3.01:
                levels |= {('string', round(storey * k, 2)) for k in range(1, int(z1 / storey) + 1) if z0 < storey * k < z1 - 0.5}
                levels.add(('cornice', round(z1, 2)))
        for kind, z in sorted(levels):
            hs = (z - 0.075, z - 0.04, z - 0.005) if kind == 'string' else (z - 0.34, z - 0.22, z - 0.11)
            cur, why0, prev = None, None, 'end'
            n = int((s1 - s0) / STEP) + 1
            for k in range(n + 1):
                s = s0 + k * STEP
                ok, block = False, 'end'
                if k < n:
                    zz0, zz1 = stack(s)
                    if zz1 is not None and (abs(zz1 - z) < 0.02 if kind == 'cornice' else zz1 > z + 0.5) and zz0 < z - 0.4:
                        res = [probe(L, s, h, kind == 'string') for h in hs]
                        ok = all(r == 'wall' for r in res)
                        block = next((r for r in res if r != 'wall'), None)
                if ok and cur is None:
                    cur, why0 = s, prev
                if not ok and cur is not None:
                    runs.append(dict(line=list(key), kind=kind, z=z, s=[cur, s - STEP], ends=[why0, block],
                                     ax=list(L['ax']), n=list(L['n']), off=L['off']))
                    cur = None
                if not ok:
                    prev = block
                    if gaps is not None and k < n:
                        g = gaps[-1] if gaps else None
                        who = str(block).split('|')[-1]
                        if g and g['line'] == list(key) and g['kind'] == kind and g['z'] == z and g['by'] == who and s - g['s'][1] < STEP * 1.5:
                            g['s'][1] = s
                        else:
                            gaps.append(dict(line=list(key), kind=kind, z=z, s=[s, s], by=who))
    def clear(L, kind, z, s):
        hs = (z - 0.075, z - 0.04, z - 0.005) if kind == 'string' else (z - 0.34, z - 0.22, z - 0.11)
        return all(probe(L, s, h, kind == 'string') == 'wall' for h in hs)
    for r in runs:                                  # each end square against what stops it, to 3 mm
        L = lines[tuple(r['line'])]
        for j, d in ((0, -1), (1, 1)):
            if r['ends'][j] == 'end':
                continue
            good, bad = r['s'][j], r['s'][j] + d * STEP
            for _ in range(3):
                mid = (good + bad) / 2
                if clear(L, r['kind'], r['z'], mid):
                    good = mid
                else:
                    bad = mid
            r['s'][j] = good
    runs.sort(key=lambda r: (r['line'], r['kind'], r['z'], r['s'][0]))
    merged = []
    for r in runs:                                  # the crack between two pieces
        q = merged[-1] if merged else None
        if q and (q['line'], q['kind'], q['z']) == (r['line'], r['kind'], r['z']) and r['s'][0] - q['s'][1] < 0.1:
            q['s'][1] = r['s'][1]; q['ends'][1] = r['ends'][1]
        else:
            merged.append(r)
    for r in merged:
        a0, a1 = r['s']
        if a1 - a0 < STUB:
            r['dropped'] = 'stub'
            continue
        dep = 0.05 if r['kind'] == 'string' else 0.12
        if r['ends'][0] == 'end' or '|SM_Wall_' in str(r['ends'][0]):
            a0 -= dep + STEP / 2
        if r['ends'][1] == 'end' or '|SM_Wall_' in str(r['ends'][1]):
            a1 += dep + STEP / 2
        r['s'] = [round(a0, 3), round(a1, 3)]
    return merged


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
        rooms = sorted(f[:-5] for f in os.listdir(LAYOUTS) if f.endswith('.json') and f[:-5] not in SKIP)
    made = {}
    for room in rooms:
        try:
            d = json.load(open(os.path.join(LAYOUTS, room + '.json'), encoding='utf-8'))
        except (OSError, ValueError):
            continue
        if not isinstance(d, dict) or 'pieces' not in d:
            continue
        mm.reset_scene()
        walls = load_room(d)
        runs = runs_for(walls, decks=load_room.decks)
        if rdir:
            os.makedirs(rdir, exist_ok=True)
            json.dump(runs, open(os.path.join(rdir, room + '.json'), 'w', encoding='utf-8'), indent=1)
        kept = [r for r in runs if not r.get('dropped')]
        limewash = any('Limewash' in w[1] for w in walls)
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
