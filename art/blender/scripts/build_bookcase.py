# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Modular bookcase bays (standard and oversize) and the ladder rail.

Bays are 1.000 m wide and share one carcass height, so they line up in any
order. Origin: bottom centre of the BACK face, the bay extends toward -Y, so
bays snap flat to a wall. Row heights and slot pitches come from
kit_spec.json and match the book forms:

  standard  2 quarto rows (16 slots) + 4 octavo rows (20 slots)
  oversize  2 folio rows (13) + 2 tablet rows (26) + 3 scroll rows (12 cubbies)

Each row has a SOCKET_Row<n> empty at the front-left end of the shelf top,
carrying form / slot_pitch / slots / clear / depth as glTF extras, and each
bay has SOCKET_Rail where SM_LadderRail mounts. One tiled oak material
(world-scale UVs), so every bay in a room shares one texture.
"""
import os

import bmesh
import bpy

import mm_common as mm


def build_bay(variant, coll):
    sp = mm.spec()
    bc = sp['bookcase']
    v = bc['variants'][variant]
    D = v['depth']
    W, iw = bc['bay_width'], bc['inner_width']
    st, sh = bc['side_thickness'], bc['shelf_thickness']
    pl, Hc, bt = bc['plinth_height'], bc['carcass_height'], bc['back_thickness']
    oak = mm.tiling_material('oak_shelf')
    bm = bmesh.new()
    cols = []                                   # collider boxes (lo, hi, name)
    # The whole bay, cornice included, is 1 mm inside its 1.000 m pitch (the playtest 2026-11-27b: the cornice
    # stood 25 mm proud each side, so every case ran 5 cm into its neighbour and the two z-fought)
    hx = W / 2 - 0.001
    # sides
    for sx in (-1, 1):
        lo = (sx * hx - (st if sx > 0 else 0), -D, 0) if sx > 0 else (-hx, -D, 0)
        hi = (hx, 0, Hc) if sx > 0 else (-hx + st, 0, Hc)
        lo = (hx - st, -D, 0) if sx > 0 else (-hx, -D, 0)
        mm.add_box(bm, lo, hi)
        cols.append((lo, hi, 'Side' + ('R' if sx > 0 else 'L')))
    ix = iw / 2
    # back
    mm.add_box(bm, (-ix, -bt, pl), (ix, 0, Hc), skip=('-x', '+x', '+y'))
    cols.append(((-ix, -bt, pl), (ix, 0, Hc), 'Back'))
    # plinth kick board
    mm.add_box(bm, (-ix, -D + 0.02, 0), (ix, -D + 0.04, pl), skip=('-x', '+x', '-z'))
    cols.append(((-ix, -D, 0), (ix, 0, pl), 'Plinth'))
    # shelves, front nosings, cubby dividers, sockets
    z = pl
    sockets = []
    rows = v['rows'] + [None]                   # None = the top board
    for i, row in enumerate(rows):
        mm.add_box(bm, (-ix, -D, z), (ix, -bt, z + sh), skip=('-x', '+x', '+y'))
        mm.add_box(bm, (-ix, -D - 0.006, z + sh - 0.034), (ix, -D, z + sh), skip=('-x', '+x', '+y'))
        cols.append(((-ix, -D - 0.006, z), (ix, -bt, z + sh), f'Shelf{i}'))
        if row is None:
            break
        top = z + sh
        form = row['form']
        fs = sp['book_forms'][form]
        if row.get('cubbies'):
            n = row['cubbies']
            dt = 0.012
            pitch = iw / n
            for c in range(1, n):
                x = -ix + c * pitch
                lo, hi = (x - dt / 2, -D, top), (x + dt / 2, -bt, top + row['clear'])
                mm.add_box(bm, lo, hi, skip=('+y', '-z', '+z'))
                cols.append((lo, hi, f'Cubby{i}_{c}'))
            slots, slot_pitch = n, pitch
        else:
            slot_pitch = fs['slot_pitch']
            slots = int(iw // slot_pitch)
        sockets.append((f'SOCKET_Row{i}', (-ix, -D, top), dict(
            form=form, slot_pitch=round(slot_pitch, 4), slots=slots,
            clear=row['clear'], depth=round(D - bt, 4), row=i)))
        z = top + row['clear']
    assert abs(z + sh - Hc) < 1e-6, f'{variant}: rows sum to {z + sh}, carcass is {Hc}'
    # cornice (two steps)
    ch = bc['cornice_height']
    # (front overhang only: in a run the cornices meet end to end and read as one moulding)
    mm.add_box(bm, (-hx, -D - 0.015, Hc), (hx, 0, Hc + 0.040), skip=('+y',))
    mm.add_box(bm, (-hx, -D - 0.030, Hc + 0.040), (hx, 0, Hc + ch), skip=('+y',))
    cols.append(((-hx, -D - 0.030, Hc), (hx, 0, Hc + ch), 'Cornice'))

    name = f'SM_Bookcase_{variant.capitalize()}'
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-5)
    ob = mm.new_object(name, bm, coll, [oak])
    mm.box_uv(ob, grain={0: 'long'})
    for lo, hi, part in cols:
        mm.collider_box(f'COL_Bookcase_{variant.capitalize()}_{part}', lo, hi, coll)
    for sname, loc, props in sockets:
        mm.socket(sname, loc, coll, **props)
    mm.socket('SOCKET_Rail', (0, -D, bc['rail_height']), coll, mounts='SM_LadderRail')
    return ob


def build_rail(coll):
    brass = mm.tiling_material('brass')
    bm = bmesh.new()
    off = 0.07                                   # rod stands this far proud of the bay front
    mm.add_cylinder_between(bm, (-0.5, -off, 0), (0.5, -off, 0), 0.014, 12)
    for x in (-0.35, 0.35):
        mm.add_box(bm, (x - 0.012, -off, -0.020), (x + 0.012, 0, 0.020))                   # bracket arm
        mm.add_box(bm, (x - 0.030, -0.006, -0.050), (x + 0.030, 0, 0.050), skip=('+y',))   # wall plate
    ob = mm.new_object('SM_LadderRail', bm, coll, [brass])
    mm.box_uv(ob)
    mm.collider_box('COL_LadderRail_Rod', (-0.5, -off - 0.014, -0.014), (0.5, -off + 0.014, 0.014), coll, shape='capsule')
    return ob


def main(export=True, bake=True, bake_size=1024, save_blend=True):
    """bake=True: today's WebGPU path samples mesh textures with clamp-to-edge,
    so world-scale tiling UVs (outside 0..1) smear in-engine. Baking to a 0..1
    atlas fixes that (and adds AO). Set bake=False once meshes sample with
    repeat, to get the sharper shared tiled textures back."""
    mm.reset_scene()
    root = mm.collection('Bookcases')
    out = {}
    for variant in ('standard', 'oversize'):
        coll = mm.collection(f'Bookcase_{variant.capitalize()}', root)
        ob = build_bay(variant, coll)
        out[ob.name] = {'tris': mm.tri_count(ob), 'dims': [round(d, 3) for d in ob.dimensions],
                        'colliders': len([o for o in coll.objects if o.name.startswith('COL_')])}
    coll = mm.collection('LadderRail', root)
    rail = build_rail(coll)
    out[rail.name] = {'tris': mm.tri_count(rail)}
    if export:
        for c in root.children:   # floors and walls now live in build_architecture.py
            sm = [o for o in c.objects if o.name.startswith('SM_')][0]
            if bake:
                mm.bake_prop(sm, sm.name, bake_size)
            p = mm.export_glb(c, sm.name)
            out[sm.name]['meshes0'] = mm.glb_mesh_names(p)[0][0]
    if save_blend:
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_bookcase.blend'))
    return out


def layout_for_review(with_books=True):
    """Two standard bays and an oversize bay in a row, rail on, shelves
    partly filled with linked copies of the book blanks (kit_books.blend)."""
    bc = mm.spec()['bookcase']
    std = bpy.data.objects['SM_Bookcase_Standard']
    ovs = bpy.data.objects['SM_Bookcase_Oversize']
    rail = bpy.data.objects['SM_LadderRail']
    rev = mm.collection('_ReviewProps')
    for o in list(rev.objects):
        bpy.data.objects.remove(o, do_unlink=True)
    placed = [(std, -1.0), (std, 0.0), (ovs, 1.0)]
    for i, (src, x) in enumerate(placed):
        o = src if i in (1, 2) else src.copy()
        if o is not src:
            rev.objects.link(o)
        o.location = (x, 0, 0)
        for r in range(2):
            rc = rail.copy(); rev.objects.link(rc)
            depth = bc['variants']['standard' if src is std else 'oversize']['depth']
            rc.location = (x, -depth, bc['rail_height'])
    rail.hide_render = True
    if not with_books:
        return [o for o in rev.objects] + [std, ovs]
    lib = os.path.join(mm.ART, 'blender', 'kit_books.blend')
    with bpy.data.libraries.load(lib, link=False) as (src, dst):
        dst.objects = [n for n in src.objects if n.startswith('SM_Book_')]
    books = {o.name.split('_')[-1].lower(): o for o in dst.objects}
    import random
    rng = random.Random(7)
    sp = mm.spec()
    form_book = {'o': 'octavo', 'q': 'quarto', 'f': 'folio', 's': 'scroll', 't': 'tablet'}
    for bay_obj, x in placed:
        variant = 'standard' if bay_obj.name.startswith('SM_Bookcase_Standard') else 'oversize'
        v = sp['bookcase']['variants'][variant]
        z = sp['bookcase']['plinth_height']
        for row in v['rows']:
            top = z + sp['bookcase']['shelf_thickness']
            form = row['form']
            b = books[form_book[form]]
            fs = sp['book_forms'][form]
            ix = sp['bookcase']['inner_width'] / 2
            n = row.get('cubbies') or int(sp['bookcase']['inner_width'] // fs['slot_pitch'])
            pitch = (sp['bookcase']['inner_width'] / n) if row.get('cubbies') else fs['slot_pitch']
            for s in range(n):
                if rng.random() < 0.3:
                    continue
                c = b.copy(); rev.objects.link(c)
                sx = x - ix + pitch * (s + 0.5)
                if form == 's':
                    c.location = (sx, -v['depth'] + 0.2, top)
                elif form == 't':
                    c.location = (sx, -v['depth'] + fs['width'] / 2 + 0.01, top)
                else:
                    c.location = (sx, -v['depth'] + fs['width'] / 2 + 0.01, top)
                    c.scale.x = rng.uniform(0.7, 1.3)
            z = top + row['clear']
    return list(rev.objects) + [std, ovs]
