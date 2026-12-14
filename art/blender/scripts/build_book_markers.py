# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Shelf markers, one per book form (the director's third playtest 2026-11-27d, #3: a held scroll at the Vestibule's oversize
storage showed the marker as an upright book). While a book is held, the pale marker stands in the slot it will go
to; it now takes the held item's form:

  SM_BookMarker_Codex       an octavo (0.028 x 0.154 x 0.23): boards and a rounded spine, as SM_Vol_Octavo_28
  SM_BookMarker_Folio       a folio (0.045 x 0.294 x 0.42), the same shape
  SM_BookMarker_Scroll      a rolled scroll lying along Y (into a pigeonhole, end to the aisle): 0.30 long, 0.032
                            radius, knobs 0.03 long at both ends (0.36 in all), as SM_Book_Scroll
  SM_BookMarker_Tablet      a standing tablet (0.03 x 0.14 x 0.20), as SM_Book_Tablet
  SM_BookMarker_CaseBox     a lidded box case (0.10 x 0.24 x 0.32), as SM_Book_CaseBox
  SM_BookMarker_CaseRound   a round case or capsa (0.148 across, 0.348 tall), as SM_Book_CaseRound

All in the book mesh convention (art/books/BINDINGS.md): origin at the base centre, height +Z, the spine (or a
scroll's end, a case's label end) toward -Y, thickness along X. Each is its form's blank size: scale it per axis by the
held item's dimensions over these (thickness to X, width to Y, height to Z; a scroll's length to Y, its diameter to X
and Z) and it fills the same room as the item. One material, book_marker: a pale warm cream with a faint glow, no
texture, so the engine's tint still works on it. A marker has no collider and casts no shadow.

    import build_book_markers as bm_; bm_.main()
"""
import math
import os

import bmesh
import bpy

import mm_common as mm

FORMS = {    # name: (kind, dims)
    'SM_BookMarker_Codex': ('codex', (0.028, 0.154, 0.23)),
    'SM_BookMarker_Folio': ('codex', (0.045, 0.294, 0.42)),
    'SM_BookMarker_Scroll': ('scroll', (0.30, 0.032, 0.006, 0.014, 0.03)),
    'SM_BookMarker_Tablet': ('tablet', (0.03, 0.14, 0.20)),
    'SM_BookMarker_CaseBox': ('box', (0.10, 0.24, 0.32)),
    'SM_BookMarker_CaseRound': ('round', (0.074, 0.348)),
}


def marker_material():
    c = mm.srgb_to_linear('#F2E6C8')
    return mm.flat_material('book_marker', c, rough=1.0, emission=c, strength=0.35)


def codex(bm, T, W, H):
    """Boards and text block as one box, the spine a half-round toward -Y."""
    r = T / 2
    mm.add_box(bm, (-T / 2, -W / 2 + r, 0), (T / 2, W / 2, H))
    n = 8
    ring = []
    for k in range(n + 1):                                    # the spine's round, from +X through -Y to -X
        a = math.pi * k / n
        ring.append((r * math.cos(a), -W / 2 + r - r * math.sin(a)))
    bot = [bm.verts.new((x, y, 0)) for x, y in ring]
    top = [bm.verts.new((x, y, H)) for x, y in ring]
    for k in range(n):
        bm.faces.new((bot[k], bot[k + 1], top[k + 1], top[k]))
    bm.faces.new(list(reversed(bot)))
    bm.faces.new(top)


def scroll(bm, L, R, rod, knob, kl):
    z = R
    mm.add_cylinder_between(bm, (0, -L / 2, z), (0, L / 2, z), R, 16)
    for s in (-1, 1):
        mm.add_cylinder_between(bm, (0, s * L / 2, z), (0, s * (L / 2 + kl), z), knob, 10)


def main(save_blend=True):
    mm.reset_scene()
    root = mm.collection('BookMarkers')
    out = {}
    for name, (kind, d) in FORMS.items():
        c = mm.collection(name, root)
        bm = bmesh.new()
        if kind == 'codex':
            codex(bm, *d)
        elif kind == 'scroll':
            scroll(bm, *d)
        elif kind in ('tablet', 'box'):
            T, W, H = d
            mm.add_box(bm, (-T / 2, -W / 2, 0), (T / 2, W / 2, H))
            if kind == 'tablet':
                bmesh.ops.bevel(bm, geom=bm.edges[:], offset=0.004, segments=1, affect='EDGES')
        else:
            R, H = d
            mm.add_cylinder_between(bm, (0, 0, 0), (0, 0, H), R, 20)
        bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-6)
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
        ob = mm.new_object(name, bm, c, [marker_material()])
        out[name] = {'tris': mm.tri_count(ob), 'dims': [round(v, 3) for v in ob.dimensions]}
    names = list(FORMS)
    mm.export_tiled(names)
    for name in names:
        mm.export_glb(bpy.data.objects[name].users_collection[0], name)
    if save_blend:
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_book_markers.blend'))
    return out
