# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Shelf-row outline frames (the playtest ruling 2026-11-27b (b): the "Shelf Row Light" glow goes, and an OUTLINE
round the held book's shelf row takes its place; the engine outlines only sprites and scales entities uniformly,
so the frame is a mesh, one per row form).

the director, round 35 ("this highlight seems wrong"): the first frames were 8 mm bars, glowing at strength 6, standing 12 mm
in front of the row, so they read as a bright box floating before the shelf. Now they trace the row's opening like
a selection outline: 3 mm bars on the shelf's lip, up the inner faces of the uprights, and along the underside of
the shelf above (under its nosing), 2 mm in front of the nosing, at a low glow.

  SM_ShelfRowFrame_o, _q                the standard case's octavo (0.285 m clear) and quarto (0.36 m) rows
  SM_ShelfRowFrame_Over_f, _t, _s       the oversize case's folio (0.46), tablet (0.24) and scroll (0.145) rows
  SM_ShelfRowFrame_Register             the Register Case's middle slot row (I-V): 1.56 m between its sides, 0.645
                                        to 1.34 m
  SM_ShelfRowFrame_RegisterLow          its lower slot row (VI-XI): 0.125 to 0.62 m
  SM_ShelfRowFrame_LedgerBay            one shelf of the Lead Stack's SM_LedgerBay_Bowed: 1.92 m, 0.37 m clear, its
                                        lip following the 4 cm bow
  SM_ShelfRowFrame_FiveSlot             the Bindery's SM_FiveSlotShelf (Wen's five bays): 0.39 m between the outer
                                        dividers, 0.24 m to their tops
  SM_ShelfRowFrame_KeeperShelf          the Keeper's Bedroom SM_KeeperShelf_4m (fourteen upright slots): the whole
                                        4 m board, its ends 0.32 m tall (a quarto stands in it)
The two fixture shelves have no shelf above, so their frames are open at the top: the lip and the two ends, no
bar floating over the books.

Origin: the row's front edge at the shelf top, on the case's centre line; the case's front is -Y here (local -Z in
the engine, as in the case kit). Placed at the case's rotation:
  standard / oversize   SOCKET_Row<n> (its x moved to the case's centre line: (0, top, -D) in the engine)
  Register Case         (0, 0.645, -0.21) from the case's origin (behind its glass doors' plane): registers I-V
  Register Case, lower  SM_ShelfRowFrame_RegisterLow at (0, 0.125, -0.21): registers VI-XI (0.495 m clear)
  LedgerBay             SOCKET_Shelf_<n> + (0, 0, -0.23) (the board's front, 2 cm in from the bay's face)
  FiveSlot              (0, 0.02, -0.24) from the shelf's origin (the base board's front edge, at its top)
  KeeperShelf           (0, 1.15, 0) from the shelf's origin (the board's front edge, at its top)

One flat warm emissive material (no texture, no bake), strength 1.2: it reads in the dark with little bloom.
Row heights come from kit_spec.json, so the frames follow the case if its rows change.

    import build_shelf_frames as sf; sf.main()
"""
import math
import os

import bmesh
import bpy

import mm_common as mm

BAR = 0.003               # the bars' square section (m)
NOSE = 0.006              # a shelf's nosing stands this far in front of the row's front edge
UNDER = 0.009             # the shelf above's nosing hangs this far below the row's clear height


def frame_material():
    c = mm.srgb_to_linear('#FFD48A')
    return mm.flat_material('shelf_row_frame', c, rough=1.0, emission=c, strength=1.2)


def rows():
    """[(name, inner half width, clear height, bow, nose, open top)]: every row form of each case variant
    (kit_spec.json), the Register Case's slot row, the ledger bay's shelf and the two fixture shelves."""
    bc = mm.spec()['bookcase']
    hw = bc['inner_width'] / 2
    out = []
    for variant, prefix in (('standard', 'SM_ShelfRowFrame_'), ('oversize', 'SM_ShelfRowFrame_Over_')):
        seen = {}
        for r in bc['variants'][variant]['rows']:
            seen.setdefault(r['form'], r['clear'])
        out += [(prefix + form, hw, clear, 0.0, NOSE, False) for form, clear in seen.items()]
    out.append(('SM_ShelfRowFrame_Register', 0.78, 1.34 - 0.645, 0.0, NOSE, False))   # build_rooms.register_case: W 1.62, t 0.03
    out.append(('SM_ShelfRowFrame_RegisterLow', 0.78, 0.62 - 0.125, 0.0, NOSE, False))
    out.append(('SM_ShelfRowFrame_LedgerBay', 0.96, 0.37, 0.04, NOSE, False))         # build_closed_stacks.build_ledger_bay
    out.append(('SM_ShelfRowFrame_FiveSlot', 0.194, 0.24, 0.0, 0.0, True))            # build_rooms.five_slot_shelf
    out.append(('SM_ShelfRowFrame_KeeperShelf', 2.0, 0.32, 0.0, 0.005, True))         # build_bedroom.build_keeper_shelf
    return out


def bar(bm, p0, p1):
    """A square bar from p0 to p1 (axis-aligned in x or z, or any line in the xz plane)."""
    mm.add_cylinder_between(bm, p0, p1, BAR / 2 * math.sqrt(2), 4, 0, caps=True)


def build_frame(name, hw, clear, bow, nose, open_top, coll):
    y = -(nose + 0.002 + BAR / 2)
    top = clear - BAR / 2 if open_top else clear - UNDER - BAR / 2
    bm = bmesh.new()
    n = 12 if bow else 1                                     # the lip: straight, or along the bowed board
    pts = []
    for k in range(n + 1):
        x = -hw + 2 * hw * k / n
        pts.append((x, y, BAR / 2 - bow * (1 - (x / hw) ** 2)))
    for a, b in zip(pts, pts[1:]):
        bar(bm, a, b)
    if not open_top:
        bar(bm, (-hw, y, top), (hw, y, top))                 # under the shelf above
    for sx in (-1, 1):                                       # up the uprights' inner faces
        bar(bm, (sx * (hw - BAR / 2), y, BAR / 2), (sx * (hw - BAR / 2), y, top))
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-6)
    ob = mm.new_object(name, bm, coll, [frame_material()])
    mm.socket('SOCKET_RowFront', (0, 0, 0), coll, note="the row's front edge at the shelf top: place here, at the case's rotation",
              width=round(2 * hw, 3), clear=round(clear, 3))
    return ob


def names():
    return [r[0] for r in rows()]


def main(save_blend=True):
    mm.reset_scene()
    root = mm.collection('ShelfRowFrames')
    out = {}
    for name, hw, clear, bow, nose, open_top in rows():
        c = mm.collection(name, root)
        ob = build_frame(name, hw, clear, bow, nose, open_top, c)
        out[name] = {'tris': mm.tri_count(ob), 'dims': [round(d, 3) for d in ob.dimensions]}
    mm.export_tiled(names())
    for name in names():
        mm.export_glb(bpy.data.objects[name].users_collection[0], name)
    if save_blend:
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_shelf_frames.blend'))
    return out
