# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Fitting pieces for galleries and landings (playtest 2026-11-27, the Vestibule's gallery): the big-rooms kit's
balustrade and 2.5 m gallery deck in the short lengths a U gallery needs where it meets its landings, so railings
run exactly along open edges and decks meet without overlapping (overlapping decks put a railing through a floor).

  SM_Railing_<L>m        balustrade runs 0.65, 0.75, 0.85, 1.35, 1.85, 2, 2.3, 2.5, 2.65 and 3.05 m (as SM_Railing_4m: origin
                         at the base centre, the rail along X, its collider)
  SM_Gallery_D25_1p35m   a 1.35 m length of the 2.5 m deep gallery deck (as SM_Gallery_4m_D25): the Vestibule's corners
  SM_Gallery_D2_1p85m    a 1.85 m length of the 2 m deep gallery deck (as SM_Gallery_4m_D2): the Reading Room's corners

Same builders and materials as build_bigrooms.py; kit_gallery_fit.blend; baked and tiled glbs.
    import build_gallery_fit as gf; gf.main()
"""
import os

import bpy

import mm_common as mm
import build_bigrooms as bb

RAILS = (0.45, 0.65, 0.7, 0.75, 0.85, 1.15, 1.35, 1.45, 1.7, 1.85, 2.0, 2.3, 2.5, 2.65, 3.05, 3.25, 3.7)
GALLERIES = ((1.35, 2.5), (1.85, 2.0), (0.7, 2.5), (2.0, 2.5), (3.35, 2.5), (1.7, 2.0))   # (length, depth)
OPEN = GALLERIES            # no brackets: over an arch's head (playtest 2026-11-27b) or a case run (blockout unbracket())


def tag(L):
    return f'{L:g}'.replace('.', 'p')


def railing(coll, L):
    ob = bb.build_railing(coll, L)
    name = f'SM_Railing_{tag(L)}m'
    ob.name = name
    ob.data.name = name
    col = bpy.data.objects.get('COL_Railing_4m')
    if col and col.users_collection and col.users_collection[0] is coll:
        col.name = f'COL_Railing_{tag(L)}m'
    return ob


def names():
    return [f'SM_Railing_{tag(L)}m' for L in RAILS] + [gname(L, D) for L, D in GALLERIES] + [gname(L, D) + '_Open' for L, D in OPEN]


def gname(L, D):
    return f"SM_Gallery_D{tag(D * 10) if D != 2.0 else '2'}_{tag(L)}m"


def build_all(root):
    out = {}
    for L in RAILS:
        c = mm.collection(f'SM_Railing_{tag(L)}m', root)
        ob = railing(c, L)
        out[ob.name] = mm.tri_count(ob)
    for L, D in GALLERIES:
        name = gname(L, D)
        c = mm.collection(name, root)
        ob = bb.build_gallery(c, length=L, D=D, name=name)
        out[ob.name] = mm.tri_count(ob)
    for L, D in OPEN:
        name = gname(L, D) + '_Open'
        c = mm.collection(name, root)
        ob = bb.build_gallery(c, length=L, D=D, name=name, brackets=())
        out[ob.name] = mm.tri_count(ob)
    return out


def main():
    mm.reset_scene()
    root = mm.collection('GalleryFit')
    out = build_all(root)
    mm.export_tiled(names())
    for n in names():
        ob = bpy.data.objects[n]
        mm.bake_prop(ob, n, 512)
        mm.export_glb(ob.users_collection[0], n)
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_gallery_fit.blend'))
    return out
