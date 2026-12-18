# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Furniture: rolling library ladder, reading desk, chair, candle stand,
lectern. Modelled with the tiling materials, then baked to one atlas per
prop (mm_common.bake_prop), with a decimated _LOD1 and COL_* proxies.
Origin at the base centre, front toward -Y.
Output: art/blender/kit_furniture.blend, project/assets/models/SM_*.glb
"""
import math
import os

import bmesh
import bpy
from mathutils import Matrix, Vector

import mm_common as mm

WOOD, CLOTH, BRASS, LEATHER, WAX, FLAME, OAK = range(7)


def materials():
    return [mm.tiling_material('wood_dark'), mm.tiling_material('cloth'), mm.tiling_material('brass'),
            mm.tiling_material('leather'),
            mm.flat_material('wax', mm.srgb_to_linear('#E6DCC2'), rough=0.45),
            mm.flat_material('flame', mm.srgb_to_linear('#FFC46B'), rough=1.0,
                             emission=mm.srgb_to_linear('#FFB347'), strength=8.0),
            mm.tiling_material('oak_shelf')]


def finish(name, bm, coll, lod_ratio=0.5, smooth_angle=50):
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    ob = mm.new_object(name, bm, coll, materials())
    mm.box_uv(ob, grain={WOOD: 'long', OAK: 'long'})
    bpy.context.view_layer.objects.active = ob
    with bpy.context.temp_override(object=ob, active_object=ob, selected_objects=[ob], selected_editable_objects=[ob]):
        bpy.ops.object.shade_smooth_by_angle(angle=math.radians(smooth_angle))
    return ob


def knob(bm, at, axis, r=0.012, mat=BRASS):
    """Little turned knob pointing along axis ('-y' etc.)."""
    before = set(bm.verts)
    mm.add_lathe(bm, [(r * 0.45, 0.0), (r * 0.5, r * 0.6), (r, r * 1.1), (r * 0.8, r * 1.7), (0.001, r * 1.9)], 10, mat)
    new = [v for v in bm.verts if v not in before]
    rot = {'-y': Matrix.Rotation(math.radians(90), 4, 'X'), '+y': Matrix.Rotation(math.radians(-90), 4, 'X'),
           '+z': Matrix.Identity(4)}[axis]
    bmesh.ops.transform(bm, matrix=Matrix.Translation(at) @ rot, verts=new)


# ----------------------------------------------------------------- props --
def reading_desk(coll, sp):
    W, D, H = sp['width'], sp['depth'], sp['height']
    bm = bmesh.new()
    hw, hd = W / 2, D / 2
    mm.add_box(bm, (-hw, -hd, H - 0.035), (hw, hd, H), WOOD)                              # top
    mm.add_box(bm, (-hw + 0.08, -hd + 0.08, H), (hw - 0.08, hd - 0.08, H + 0.002), CLOTH, skip=('-z',))  # baize
    mm.add_box(bm, (-hw - 0.01, -hd - 0.01, H - 0.05), (hw + 0.01, hd + 0.01, H - 0.035), WOOD)  # moulding
    mm.add_box(bm, (-hw + 0.06, -hd + 0.06, H - 0.16), (hw - 0.06, hd - 0.06, H - 0.05), WOOD, skip=('-z', '+z'))  # apron
    mm.add_box(bm, (-0.25, -hd + 0.05, H - 0.145), (0.25, -hd + 0.06, H - 0.065), OAK, skip=('+y',))  # drawer front
    for x in (-0.12, 0.12):
        knob(bm, (x, -hd + 0.05, H - 0.105), '-y')
    prof = [(0.020, 0.0), (0.028, 0.025), (0.024, 0.05), (0.019, 0.17), (0.031, 0.29), (0.022, 0.41),
            (0.029, 0.50), (0.030, H - 0.16), (0.030, H - 0.05)]
    for sx in (-1, 1):
        for sy in (-1, 1):
            mm.add_lathe(bm, prof, 10, WOOD, axis_origin=(sx * (hw - 0.07), sy * (hd - 0.07), 0), cap_top=False)
    ob = finish('SM_ReadingDesk', bm, coll)
    mm.collider_box('COL_ReadingDesk_Top', (-hw - 0.01, -hd - 0.01, H - 0.16), (hw + 0.01, hd + 0.01, H + 0.002), coll)
    for sx in (-1, 1):
        for sy in (-1, 1):
            cx, cy = sx * (hw - 0.07), sy * (hd - 0.07)
            mm.collider_box(f'COL_ReadingDesk_Leg{"L" if sx < 0 else "R"}{"F" if sy < 0 else "B"}',
                            (cx - 0.03, cy - 0.03, 0), (cx + 0.03, cy + 0.03, H - 0.16), coll)
    return ob


def chair(coll, sp):
    sh, W, D, bh = sp['seat_height'], sp['width'], sp['depth'], sp['back_height']
    hw, hd = W / 2, D / 2
    bm = bmesh.new()
    mm.add_box(bm, (-hw, -hd, sh - 0.05), (hw, hd - 0.02, sh), WOOD)                     # seat rail
    cush = mm.add_box(bm, (-hw + 0.02, -hd + 0.01, sh), (hw - 0.02, hd - 0.05, sh + 0.035), LEATHER, skip=('-z',))
    edges = list({e for f in cush for e in f.edges if all(v.co.z > sh + 0.001 for v in e.verts) or
                  (abs(e.verts[0].co.z - e.verts[1].co.z) > 0.01)})
    bmesh.ops.bevel(bm, geom=edges, offset=0.012, segments=2, profile=0.6, affect='EDGES')
    prof = [(0.017, 0.0), (0.020, 0.03), (0.015, 0.12), (0.022, 0.22), (0.016, 0.33), (0.020, sh - 0.05)]
    for sx in (-1, 1):
        mm.add_lathe(bm, prof, 8, WOOD, axis_origin=(sx * (hw - 0.03), -hd + 0.03, 0), cap_top=False)
        # back posts, slightly raked
        post = mm.add_box(bm, (sx * (hw - 0.03) - 0.018, hd - 0.06, 0), (sx * (hw - 0.03) + 0.018, hd - 0.025, bh), WOOD)
        top = [v for f in post for v in f.verts if v.co.z > bh - 0.001]
        for v in set(top):
            v.co.y += 0.06
        mm.add_box(bm, (sx * (hw - 0.03) - 0.012, -hd + 0.03, 0.12), (sx * (hw - 0.03) + 0.012, hd - 0.06, 0.145), WOOD)  # side stretcher
    mm.add_box(bm, (-hw + 0.03, -hd + 0.02, 0.10), (hw - 0.03, -hd + 0.04, 0.12), WOOD)          # front stretcher

    def back_y(z):
        return hd - 0.0425 + 0.06 * (z / bh)
    for z0, z1, mat, t in ((bh - 0.10, bh - 0.01, WOOD, 0.03), (sh + 0.10, bh - 0.12, LEATHER, 0.018)):
        f = mm.add_box(bm, (-hw + 0.045, -t / 2, z0), (hw - 0.045, t / 2, z1), mat)
        for v in {v for ff in f for v in ff.verts}:
            v.co.y += back_y(v.co.z)
    ob = finish('SM_Chair', bm, coll)
    # the seat from its rail up and the four legs: the floor under the seat stays open (physics' curse stress run,
    # 2026-11-28: a solid seat block to the floor buried books drawn under the chair)
    mm.collider_box('COL_Chair_Seat', (-hw, -hd, sh - 0.05), (hw, hd - 0.02, sh + 0.035), coll)
    for i, (sx, y0, y1) in enumerate(((-1, -hd + 0.008, -hd + 0.052), (1, -hd + 0.008, -hd + 0.052),
                                      (-1, hd - 0.06, hd - 0.025 + 0.06 * sh / bh), (1, hd - 0.06, hd - 0.025 + 0.06 * sh / bh)), 1):
        x = sx * (hw - 0.03)
        mm.collider_box(f'COL_Chair_Leg_{i}', (x - 0.022, y0, 0), (x + 0.022, y1, sh - 0.05), coll)
    mm.collider_hull('COL_Chair_Back', [Vector((x, back_y(z) + dy, z)) for x in (-hw, hw) for z in (sh, bh)
                                        for dy in (-0.03, 0.03)], coll)
    return ob


def candle_stand(coll, sp):
    H, R = sp['height'], sp['base_radius']
    bm = bmesh.new()
    prof = [(0.0005, 0.0), (R, 0.0), (R, 0.018), (R * 0.85, 0.03), (R * 0.45, 0.07), (0.05, 0.10), (0.032, 0.13),
            (0.040, 0.15), (0.022, 0.17), (0.018, 0.40), (0.034, 0.43), (0.020, 0.46), (0.016, H - 0.22),
            (0.030, H - 0.19), (0.016, H - 0.17), (0.020, H - 0.15),
            (0.11, H - 0.13), (0.115, H - 0.115), (0.034, H - 0.11), (0.036, H - 0.075), (0.028, H - 0.07)]
    mm.add_lathe(bm, prof, 14, BRASS)
    for i in range(3):                                         # three ball feet
        a = 2 * math.pi * i / 3 + 0.5
        mm.add_lathe(bm, [(0.0005, -0.0), (0.02, 0.006), (0.024, 0.016), (0.016, 0.026), (0.0005, 0.03)], 8, BRASS,
                     axis_origin=(R * 0.8 * math.cos(a), R * 0.8 * math.sin(a), -0.0))
    ztop = H - 0.075
    mm.add_lathe(bm, [(0.0005, ztop - 0.01), (0.022, ztop - 0.01), (0.022, ztop + 0.12), (0.019, ztop + 0.128),
                      (0.012, ztop + 0.126), (0.0005, ztop + 0.12)], 12, WAX, cap_bottom=False)
    zf = ztop + 0.125
    mm.add_lathe(bm, [(0.0005, zf), (0.008, zf + 0.008), (0.007, zf + 0.022), (0.0005, zf + 0.045)], 8, FLAME)
    ob = finish('SM_CandleStand', bm, coll, smooth_angle=70)
    mm.collider_hull('COL_CandleStand_Base', [Vector((R * math.cos(a), R * math.sin(a), z))
                                              for a in [i * math.pi / 4 for i in range(8)] for z in (0, 0.03)]
                     + [Vector((0, 0, 0.15))], coll)
    mm.collider_box('COL_CandleStand_Shaft', (-0.03, -0.03, 0.15), (0.03, 0.03, H - 0.15), coll, shape='capsule')
    mm.collider_hull('COL_CandleStand_Pan', [Vector((0.115 * math.cos(a), 0.115 * math.sin(a), z))
                                             for a in [i * math.pi / 4 for i in range(8)] for z in (H - 0.15, H - 0.11)]
                     + [Vector((0, 0, zf))], coll)
    mm.socket('SOCKET_Flame', (0, 0, zf + 0.02), coll, light='candle', radius_m=4.0, colour='#FFB347')
    return ob


def lectern(coll, sp):
    H, Wd, tilt = sp['height'], sp['width'], math.radians(sp['desk_tilt_deg'])
    bm = bmesh.new()
    for ang in (0, 90):                                        # crossed feet
        f = mm.add_box(bm, (-0.26, -0.035, 0), (0.26, 0.035, 0.06), WOOD)
        vs = {v for ff in f for v in ff.verts}
        for v in vs:                                           # taper the toes
            if abs(v.co.x) > 0.2 and v.co.z > 0.03:
                v.co.z = 0.035
        bmesh.ops.rotate(bm, verts=list(vs), cent=(0, 0, 0), matrix=Matrix.Rotation(math.radians(ang + 45), 3, 'Z'))
    mm.add_lathe(bm, [(0.07, 0.06), (0.06, 0.09), (0.035, 0.12), (0.03, 0.30), (0.045, 0.36), (0.03, 0.42),
                      (0.028, 0.72), (0.045, 0.76), (0.05, 0.80)], 12, WOOD)
    # sloped desk: built flat, tilted about X so the high edge is at the back (+Y)
    dd, th = 0.42, 0.03
    zc = 0.80 + math.sin(tilt) * dd / 2 + 0.04
    top = mm.add_box(bm, (-Wd / 2, -dd / 2, -th / 2), (Wd / 2, dd / 2, th / 2), WOOD)
    ledge = mm.add_box(bm, (-Wd / 2 + 0.02, -dd / 2 - 0.02, th / 2), (Wd / 2 - 0.02, -dd / 2, th / 2 + 0.035), BRASS)
    vs = list({v for f in top + ledge for v in f.verts})
    # +tilt about X lifts +Y (the back) and drops the front ledge
    bmesh.ops.transform(bm, matrix=Matrix.Translation((0, 0, zc)) @ Matrix.Rotation(tilt, 4, 'X'), verts=vs)
    # wedge block joining column and desk
    under = [Vector(v.co) for v in vs if v.co.z < zc and abs(v.co.x) < Wd / 2 - 0.01]
    lo_pts = [Vector((x, y, 0.80)) for x in (-0.06, 0.06) for y in (-0.06, 0.06)]
    hull_pts = [p for p in under if abs(p.x) <= 0.1 + 1e-6] or under
    wedge_pts = lo_pts + [Vector((x, y, zc + (y * math.sin(tilt)) - th / 2 - 0.002)) for x in (-0.1, 0.1) for y in (-0.15, 0.15)]
    wv = [bm.verts.new(p) for p in wedge_pts]
    res = bmesh.ops.convex_hull(bm, input=wv)
    for f in [g for g in res['geom'] if isinstance(g, bmesh.types.BMFace)]:
        f.material_index = WOOD
    ob = finish('SM_Lectern', bm, coll)
    mm.collider_box('COL_Lectern_Feet', (-0.26, -0.26, 0), (0.26, 0.26, 0.06), coll)
    mm.collider_box('COL_Lectern_Column', (-0.05, -0.05, 0.06), (0.05, 0.05, 0.80), coll)
    mm.collider_hull('COL_Lectern_Desk', [Vector(v.co) for v in ob.data.vertices if v.co.z > 0.80], coll)
    mm.socket('SOCKET_BookRest', (0, -0.02, zc + 0.03), coll, holds='book', tilt_deg=sp['desk_tilt_deg'])
    return ob


# a snapped tread's two stubs, top tread first (left, right): how far each of its four strips of wood still reaches in (m)
STUBS = (((0.050, 0.085, 0.120, 0.070), (0.060, 0.040, 0.030, 0.045)),
         ((0.035, 0.055, 0.040, 0.030), (0.075, 0.130, 0.095, 0.060)),
         ((0.090, 0.145, 0.110, 0.065), (0.040, 0.065, 0.085, 0.050)))


def snapped_stub(bm, sx, x0, z, reach):
    """What is left of a flat tread at one rail: the board's section at the rail (x0), torn into strips along the grain,
    each running out to a thin edge at its own length, high or low in the board by turns."""
    y0, y1, h = -0.05, 0.03, 0.012
    w = (y1 - y0) / len(reach)
    faces = []
    for k, r in enumerate(reach):
        ya, yb = y0 + k * w, y0 + (k + 1) * w
        zt = z + (0.006 if k % 2 else -0.005)                       # the tip's height in the board
        xm, xe = x0 - sx * r * 0.55, x0 - sx * r                    # solid to just past the middle, then torn to the tip
        yt = (ya + yb) / 2
        ring = lambda x, a, b, lo, hi: [bm.verts.new(p) for p in ((x, a, lo), (x, b, lo), (x, b, hi), (x, a, hi))]
        R = [ring(x0, ya, yb, z - h, z + h), ring(xm, ya, yb, z - h, z + h),
             ring(xe, yt - w * 0.18, yt + w * 0.18, zt - 0.0015, zt + 0.0015)]
        for a, b in zip(R, R[1:]):
            faces += [bm.faces.new((a[j], a[(j + 1) % 4], b[(j + 1) % 4], b[j])) for j in range(4)]
        faces += [bm.faces.new(R[0]), bm.faces.new(R[-1])]
    for f in faces:
        f.material_index = OAK
    bmesh.ops.recalc_face_normals(bm, faces=faces)


def ladder(coll, sp, rail_h, rail_off=0.07, missing_top=0, name='SM_RollingLadder'):
    """Leans toward +Y (the bay) at lean_deg; the hooks sit on SM_LadderRail.
    Built upright, then tilted about the wheel axle."""
    lean = math.radians(sp['lean_deg'])
    wr = 0.035                                                  # wheel radius
    L = (rail_h + 0.02 - wr) / math.cos(lean)
    hw = sp['width'] / 2
    bm = bmesh.new()
    for sx in (-1, 1):
        mm.add_box(bm, (sx * hw - 0.025, -0.03, 0), (sx * hw + 0.025, 0.03, L), WOOD)
        # brass hook over the rail, then wheel at the foot
        mm.add_box(bm, (sx * hw - 0.012, -0.01, L - 0.01), (sx * hw + 0.012, 0.10, L + 0.015), BRASS)
        mm.add_box(bm, (sx * hw - 0.012, 0.075, L - 0.06), (sx * hw + 0.012, 0.10, L + 0.015), BRASS)
        mm.add_cylinder_between(bm, (sx * hw - 0.032 * sx, 0, 0), (sx * hw + 0.012 * sx, 0, 0), wr, 12, BRASS)
    rung = sp['rung_pitch']
    n = int((L - 0.15) // rung)
    for i in range(1, n + 1 - missing_top):
        z = i * rung
        mm.add_box(bm, (-hw + 0.02, -0.05, z - 0.012), (hw - 0.02, 0.03, z + 0.012), OAK)   # flat treads
    # the snapped treads' stubs, on the rails like the whole ones (they go in before the tilt: added after it they stood in a
    # straight line up from the floor, beside the rails)
    for k in range(missing_top):
        z = (n - k) * rung
        for sx in (-1, 1):
            snapped_stub(bm, sx, sx * (hw - 0.02), z, STUBS[k % len(STUBS)][(sx + 1) // 2])
    m = Matrix.Translation((0, 0, wr)) @ Matrix.Rotation(-lean, 4, 'X')
    bmesh.ops.transform(bm, matrix=m, verts=bm.verts[:])
    ob = finish(name, bm, coll, smooth_angle=30)
    tag = name.replace('SM_', '')
    for sx in (-1, 1):
        pts = [m @ Vector((sx * hw + dx, dy, z)) for dx in (-0.032, 0.032) for dy in (-0.035, 0.035) for z in (-wr, L + 0.015)]
        mm.collider_hull(f'COL_{tag}_Stile{"L" if sx < 0 else "R"}', pts, coll)
    pts = [m @ Vector((x, y, z)) for x in (-hw, hw) for y in (-0.05, 0.03) for z in (rung - 0.012, n * rung + 0.012)]
    mm.collider_hull(f'COL_{tag}_Treads', pts, coll)
    top = m @ Vector((0, 0.0875, L))
    mm.socket('SOCKET_RailHook', top, coll, hangs_on='SM_LadderRail')
    return ob


def main(export=True, bake=True, bake_size=1024, save_blend=True):
    mm.reset_scene()
    sp = mm.spec()
    fur = sp['furniture']
    root = mm.collection('Furniture')
    builders = [('RollingLadder', lambda c: ladder(c, fur['ladder'], sp['bookcase']['rail_height'])),
                ('ReadingDesk', lambda c: reading_desk(c, fur['reading_desk'])),
                ('Chair', lambda c: chair(c, fur['chair'])),
                ('CandleStand', lambda c: candle_stand(c, fur['candle_stand'])),
                ('Lectern', lambda c: lectern(c, fur['lectern']))]
    out = {}
    for name, fn in builders:
        coll = mm.collection(name, root)
        ob = fn(coll)
        info = {'tris': mm.tri_count(ob), 'dims': [round(d, 3) for d in ob.dimensions]}
        if bake:
            info['baked'] = sorted(mm.bake_prop(ob, ob.name, bake_size))
            lod = mm.make_lod(ob, 0.5)
            info['lod1_tris'] = mm.tri_count(lod)
        if export:
            p = mm.export_glb(coll, ob.name)
            info['meshes'] = mm.glb_mesh_names(p)[0][:3]
        out[ob.name] = info
    if save_blend:
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_furniture.blend'))
    return out


def layout_for_review():
    pos = {'SM_RollingLadder': (-1.3, 0.2, 0), 'SM_ReadingDesk': (0.2, 0.0, 0), 'SM_Chair': (0.25, -0.75, 0),
           'SM_CandleStand': (1.35, 0.35, 0), 'SM_Lectern': (-0.55, -0.6, 0)}
    rot = {'SM_Chair': math.radians(180), 'SM_Lectern': math.radians(25)}
    obs = []
    for name, p in pos.items():
        ob = bpy.data.objects[name]
        for o in ob.users_collection[0].objects:
            o.location = p
            o.rotation_euler = (0, 0, rot.get(name, 0))
            if o.name.endswith('_LOD1'):
                o.hide_render = True
        obs.append(ob)
    return obs


def bake_export(name, bake_size=1024, export=True):
    """Bake one already-built prop, add its LOD1, export it, save the file.
    (Split from main() so each Blender call stays short.)"""
    ob = bpy.data.objects[name]
    coll = ob.users_collection[0]
    for o in coll.objects:
        o.location = (0, 0, 0)
        o.rotation_euler = (0, 0, 0)
    info = {'tris': mm.tri_count(ob)}
    if not ob.data.materials[0].name.endswith('_Baked'):
        info['baked'] = sorted(mm.bake_prop(ob, name, bake_size))
    if name + '_LOD1' not in bpy.data.objects:
        info['lod1_tris'] = mm.tri_count(mm.make_lod(ob, 0.5))
    if export:
        p = mm.export_glb(coll, name)
        info['meshes'] = mm.glb_mesh_names(p)[0][:3]
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_furniture.blend'))
    return info
