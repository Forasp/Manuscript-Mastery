# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Puzzle props the readability pass found missing (art, 2026-11-28; docs/playtest/puzzle-readability.md): three
puzzles ran on stand-ins that could not show what they ask.

SM_Coffer        counting-house.green-tallies, "a coffer with a four-figure lock" (it was SM_DocumentBox, a cloth
                 box with a blank label): an iron-bound oak coffer, a brass lock plate on its front with four drum
                 seats, SOCKET_Drum_1..4 (left to right) each holding an SM_DateWheel (ten digits, turned about X, as
                 on the Great Globe). 0.56 x 0.38 x 0.34 m.
SM_LockDial      cipher-cabinet.jaladri-lock, "four word-tiles on a dial" (it was the bare SM_VaultDoor): a round
                 brass dial plate for the vault door's face, four word-tile windows across it, SOCKET_Tile_1..4
                 each holding an SM_WordWheel_<n> (turned about X), a ruled brass label strip above them. Origin at
                 the plate's back centre, its face toward -Y: mount it on the door at about 1.35 m.
SM_DisplayCase   dream-gallery.sleeping-lock, "a locked case with one book in it" (it was the Vestibule's Register
                 Case): an oak stand and tray with a brass lattice lid on a back hinge (no glass: the director), a lock plate
                 on the tray's front (SOCKET_Lock), SOCKET_Book on the tray, SOCKET_LidHinge for the lid's open state.

The art follow-ups of the same pass (the lead, 2026-11-28):
SM_Satchel_Wen   bindery.satchel (it was a tinted SM_DocumentBox): a leather satchel hung by its strap, its right side
                 seam split, green thread, a leather offcut and the paste pot showing. Origin at the hang point.
SM_GrindingKit   lens-room.grind (the bench was bare): a grinding post with its lap (SOCKET_Lap), spare laps, a pitch
                 lap, the pitch pot, emery and a water dish; sits on SM_Workbench's SOCKET_Bench.
SM_ShelfRibbon   lens-room.quists-shelf (it was SM_Bookmark scaled x8): a broad grey-blue band across the shelf front,
                 brass-pinned, with a bow and two tails. Origin at the band's back centre.

Same conventions as the kit (origin at the base centre, front toward -Y, metres; build_architecture's materials).
    import build_puzzle_props as pp; pp.main()      # builds, exports tiled then baked, saves kit_puzzle_props.blend
"""
import math
import os

import bmesh
import bpy
from mathutils import Vector

import mm_common as mm
import container_colliders
import build_architecture as ba

PLASTER, WOOD, OAK, STONE, MARBLE, BRASS, IRON, GLASS = range(8)
LEATHER, THREAD, PASTE, PITCH, RIBBON, DARK, WEATHERED, ROPE = range(8, 16)


def materials():
    return ba.materials() + [
        mm.tiling_material('leather'),
        mm.flat_material('green_thread', mm.srgb_to_linear('#3F8A3A'), rough=0.7),
        mm.flat_material('paste', mm.srgb_to_linear('#D9CFB4'), rough=0.8),
        mm.flat_material('pitch', mm.srgb_to_linear('#17120E'), rough=0.25),
        mm.flat_material('ribbon_slate', mm.srgb_to_linear('#6E8AB0'), rough=0.35),     # Quist's grey-blue, a shade bolder
        mm.flat_material('satchel_dark', mm.srgb_to_linear('#120D09'), rough=0.9),       # the split's shadowed inside
        mm.tiling_material('oak_weathered'),                                             # Flett's sea-chest: oak, quieter
        mm.flat_material('rope_tarred', mm.srgb_to_linear('#6F6450'), rough=0.85)]       # its beckets


def finish(name, bm, coll):
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-6)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    ob = mm.new_object(name, bm, coll, materials())
    mm.box_uv(ob, grain={WOOD: 'long', OAK: 'long'})
    return ob


def two_sided(bm, verts, mat, off):
    """A thin sheet: the quad, and its back a hair behind it (bmesh won't take two faces on the same verts)."""
    bm.faces.new(verts).material_index = mat
    back = [bm.verts.new(v.co + Vector(off)) for v in verts]
    bm.faces.new(back[::-1]).material_index = mat


def build_coffer(coll, W=0.56, D=0.38, H=0.34):
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2, -D / 2, 0.02), (W / 2, D / 2, H - 0.08), OAK)                     # the body
    mm.add_box(bm, (-W / 2 - 0.01, -D / 2 - 0.01, H - 0.08), (W / 2 + 0.01, D / 2 + 0.01, H - 0.03), OAK)   # the lid
    mm.add_box(bm, (-W / 2 + 0.02, -D / 2 + 0.02, H - 0.03), (W / 2 - 0.02, D / 2 - 0.02, H), OAK)
    for x in (-W / 2 + 0.06, 0.0, W / 2 - 0.06):                                                 # iron straps over the lid
        mm.add_box(bm, (x - 0.018, -D / 2 - 0.014, 0.02), (x + 0.018, -D / 2 - 0.01, H - 0.02), IRON)
        mm.add_box(bm, (x - 0.018, -D / 2 - 0.014, H - 0.012), (x + 0.018, D / 2 + 0.014, H + 0.004), IRON)
        mm.add_box(bm, (x - 0.018, D / 2 + 0.01, 0.02), (x + 0.018, D / 2 + 0.014, H - 0.02), IRON)
    for sx in (-1, 1):                                                                           # feet
        for sy in (-1, 1):
            mm.add_box(bm, (sx * W / 2 - 0.04 * (sx > 0) - 0.0, sy * D / 2 - 0.04 * (sy > 0), 0), (sx * W / 2 + 0.04 * (sx < 0), sy * D / 2 + 0.04 * (sy < 0), 0.02), IRON)
    # the lock plate: brass, four drum seats in a row, a keyless face
    pz = 0.16
    mm.add_box(bm, (-0.125, -D / 2 - 0.022, pz - 0.05), (0.125, -D / 2 - 0.012, pz + 0.05), BRASS)
    seats = [(-0.075 + 0.05 * k) for k in range(4)]
    for x in seats:                                                                              # each seat's cheeks
        for dx in (-0.024, 0.024):
            mm.add_box(bm, (x + dx - 0.003, -D / 2 - 0.05, pz - 0.034), (x + dx + 0.003, -D / 2 - 0.022, pz + 0.034), BRASS)
    mm.add_box(bm, (-0.09, -D / 2 - 0.024, pz + 0.054), (0.09, -D / 2 - 0.012, pz + 0.062), BRASS)   # the rule above
    ob = finish('SM_Coffer', bm, coll)
    mm.collider_box('COL_Coffer', (-W / 2, -D / 2, 0), (W / 2, D / 2, H), coll)
    for k, x in enumerate(seats):
        mm.socket(f'SOCKET_Drum_{k + 1}', (x, -D / 2 - 0.036, pz), coll, holds='SM_DateWheel', axis='x', faces=10,
                  digit=k + 1, puzzle='counting-house.green-tallies', note='ten digits; turn 36 deg about +X a step')
    mm.socket('SOCKET_Lid', (0, D / 2, H - 0.08), coll, note='the lid hinges here (+90 deg about X opens it)')
    return ob


def build_lock_dial(coll, R=0.2):
    bm = bmesh.new()
    n = 32
    back = [bm.verts.new((R * math.cos(2 * math.pi * k / n), 0.0, R * math.sin(2 * math.pi * k / n))) for k in range(n)]
    face = [bm.verts.new((R * math.cos(2 * math.pi * k / n), -0.02, R * math.sin(2 * math.pi * k / n))) for k in range(n)]
    for k in range(n):
        j = (k + 1) % n
        bm.faces.new((back[k], back[j], face[j], face[k])).material_index = BRASS
    bm.faces.new(face[::-1]).material_index = BRASS
    bm.faces.new(back).material_index = BRASS
    rim = [bm.verts.new(((R + 0.012) * math.cos(2 * math.pi * k / n), -0.028, (R + 0.012) * math.sin(2 * math.pi * k / n))) for k in range(n)]
    rim_in = [bm.verts.new(((R - 0.014) * math.cos(2 * math.pi * k / n), -0.028, (R - 0.014) * math.sin(2 * math.pi * k / n))) for k in range(n)]
    for k in range(n):
        j = (k + 1) % n
        bm.faces.new((rim[k], rim[j], rim_in[j], rim_in[k])).material_index = IRON
    # the four windows: dark recesses with brass cheeks, the tiles' seats
    xs = [-0.1275 + 0.085 * k for k in range(4)]
    mm.add_box(bm, (-0.17, -0.024, -0.045), (0.17, -0.02, 0.045), IRON)
    for x in xs:
        for dx in (-0.042, 0.042):
            mm.add_box(bm, (x + dx - 0.003, -0.06, -0.04), (x + dx + 0.003, -0.024, 0.04), BRASS)
    mm.add_box(bm, (-0.12, -0.026, 0.07), (0.12, -0.02, 0.105), BRASS)                          # the label strip
    mm.add_box(bm, (-0.11, -0.028, 0.08), (0.11, -0.026, 0.095), IRON)                          # its engraved rule
    ob = finish('SM_LockDial', bm, coll)
    mm.collider_box('COL_LockDial', (-R, -0.06, -R), (R, 0, R), coll)
    for k, x in enumerate(xs):
        mm.socket(f'SOCKET_Tile_{k + 1}', (x, -0.045, 0.0), coll, holds='SM_WordWheel', axis='x', tile=k + 1,
                  puzzle='cipher-cabinet.jaladri-lock', note='a word wheel turns about +X in its window')
    return ob


def build_display_case(coll, W=0.9, D=0.6):
    bm = bmesh.new()
    for sx in (-1, 1):                                                                           # the stand's legs and rails
        for sy in (-1, 1):
            x, y = sx * (W / 2 - 0.05), sy * (D / 2 - 0.05)
            mm.add_box(bm, (x - 0.025, y - 0.025, 0), (x + 0.025, y + 0.025, 0.72), OAK)
    for sy in (-1, 1):
        mm.add_box(bm, (-W / 2 + 0.05, sy * (D / 2 - 0.05) - 0.015, 0.12), (W / 2 - 0.05, sy * (D / 2 - 0.05) + 0.015, 0.16), OAK)
    mm.add_box(bm, (-W / 2, -D / 2, 0.72), (W / 2, D / 2, 0.86), OAK)                          # the tray
    mm.add_box(bm, (-W / 2 + 0.03, -D / 2 + 0.03, 0.86), (W / 2 - 0.03, D / 2 - 0.03, 0.865), WOOD)   # its baize floor
    # the lock plate on the tray's front, its keyhole dark
    mm.add_box(bm, (-0.06, -D / 2 - 0.012, 0.75), (0.06, -D / 2, 0.84), BRASS)
    mm.add_box(bm, (-0.006, -D / 2 - 0.014, 0.785), (0.006, -D / 2 - 0.011, 0.815), IRON)
    ob = finish('SM_DisplayCase', bm, coll)
    mm.collider_box('COL_DisplayCase', (-W / 2, -D / 2, 0), (W / 2, D / 2, 0.865), coll)      # solid up to the baize; the lid has its own
    mm.socket('SOCKET_Book', (0, 0, 0.865), coll, holds='the one book, lying open or closed on the baize')
    mm.socket('SOCKET_Lock', (0, -D / 2 - 0.012, 0.8), coll, puzzle='dream-gallery.sleeping-lock')
    mm.socket('SOCKET_LidHinge', (0, D / 2, 0.865), coll, holds='SM_DisplayCase_Lid', axis='x', swing_deg=100)
    return ob


def build_display_case_lid(coll, W=0.9, D=0.6):
    """The display case's lid, its own piece so it can swing open: origin on the hinge (the case's SOCKET_LidHinge), the frame
    standing forward of it (-Y). It opens -100 degrees about X."""
    bm = bmesh.new()
    lz0, lz1 = 0.0, 0.195
    y0_, y1_ = -D, 0.0                                                                           # front, and the hinge
    for (x0, y0, x1, y1) in ((-W / 2, y0_, W / 2, y0_ + 0.02), (-W / 2, y1_ - 0.02, W / 2, y1_),
                             (-W / 2, y0_, -W / 2 + 0.02, y1_), (W / 2 - 0.02, y0_, W / 2, y1_)):
        mm.add_box(bm, (x0, y0, lz0), (x1, y1, lz0 + 0.02), BRASS)
        mm.add_box(bm, (x0, y0, lz1 - 0.02), (x1, y1, lz1), BRASS)
    for x in (-W / 2, W / 2 - 0.02):
        for y in (y0_, y1_ - 0.02):
            mm.add_box(bm, (x, y, lz0), (x + 0.02, y + 0.02, lz1), BRASS)
    for k in range(1, 9):                                                                        # the lattice over the top
        x = -W / 2 + W * k / 9
        mm.add_box(bm, (x - 0.004, y0_, lz1 - 0.012), (x + 0.004, y1_, lz1 - 0.004), BRASS)
    for k in range(1, 6):
        y = y0_ + D * k / 6
        mm.add_box(bm, (-W / 2, y - 0.004, lz1 - 0.012), (W / 2, y + 0.004, lz1 - 0.004), BRASS)
    for k in range(1, 9):                                                                        # and down the front
        x = -W / 2 + W * k / 9
        mm.add_box(bm, (x - 0.004, y0_ - 0.002, lz0 + 0.02), (x + 0.004, y0_ + 0.006, lz1 - 0.02), BRASS)
    ob = finish('SM_DisplayCase_Lid', bm, coll)
    for cn, lo, hi in container_colliders.display_case_lid(W, D):                                 # hollow: the book lies under it
        mm.collider_box(cn, lo, hi, coll)
    return ob


def build_satchel(coll, W=0.36, T=0.11, Hb=0.28, drop=0.3):
    """Wen's Satchel (bindery.satchel, "a satchel on a peg, split along one seam. Thread, paste, leather"): a leather
    satchel. Origin at the bag's base, like any loose thing's (it lies on the floor, then on the press), its strap
    standing over it up to the hang point (SOCKET_Hang), its front toward -Y. The
    right-hand side seam is split open from the bottom: a dark gap, and out of it a skein of green thread hanging
    loose, a leather offcut and the paste pot's rim."""
    bm = bmesh.new()
    z0 = 0.0
    z1 = Hb
    top = Hb + drop            # the hang point: the strap's top
    mm.add_box(bm, (-W / 2, -T / 2, z0 + 0.02), (W / 2 - 0.05, T / 2, z1), LEATHER)                 # the body, left part
    # the split: the right 5 cm of the body is a torn-open corner, its front panel peeled forward and down
    mm.add_box(bm, (W / 2 - 0.05, -T / 2 + 0.01, z0 + 0.1), (W / 2, T / 2, z1), LEATHER)
    mm.add_box(bm, (W / 2 - 0.05, -T / 2 + 0.012, z0 + 0.02), (W / 2 - 0.004, T / 2 - 0.012, z0 + 0.1), DARK)
    v = [bm.verts.new(p) for p in ((W / 2 - 0.05, -T / 2, z0 + 0.1), (W / 2, -T / 2 + 0.01, z0 + 0.1),
                                    (W / 2 + 0.03, -T / 2 - 0.05, z0 + 0.02), (W / 2 - 0.04, -T / 2 - 0.035, z0 + 0.0))]
    two_sided(bm, v, LEATHER, (0.0, 0.004, 0.0))                                                   # the peeled flap
    mm.add_box(bm, (-W / 2 + 0.01, -T / 2 + 0.01, z0), (W / 2 - 0.06, T / 2 - 0.01, z0 + 0.02), LEATHER)   # the gusset
    # the flap over the front, and its buckle strap
    mm.add_box(bm, (-W / 2 - 0.006, -T / 2 - 0.008, z1 - 0.15), (W / 2 + 0.006, -T / 2 - 0.002, z1 + 0.004), LEATHER)
    mm.add_box(bm, (-W / 2 - 0.006, -T / 2 - 0.002, z1), (W / 2 + 0.006, T / 2 + 0.006, z1 + 0.008), LEATHER)
    mm.add_box(bm, (-0.015, -T / 2 - 0.012, z1 - 0.2), (0.015, -T / 2 - 0.008, z1 - 0.08), LEATHER)
    mm.add_box(bm, (-0.02, -T / 2 - 0.016, z1 - 0.185), (0.02, -T / 2 - 0.011, z1 - 0.155), BRASS)       # buckle
    # the strap: from each top corner up to the peg, over it
    for sx in (-1, 1):
        mm.add_cylinder_between(bm, (sx * (W / 2 - 0.02), 0, z1 + 0.004), (sx * 0.02, 0, top - 0.012), 0.012, 6, LEATHER)
    mm.add_cylinder_between(bm, (-0.025, 0.0, top - 0.012), (0.025, 0.0, top - 0.012), 0.014, 8, LEATHER)
    # the spill from the split: thread trailing on the ground, the offcut, the paste pot's rim inside
    tx, ty = W / 2 - 0.02, -T / 2 - 0.02
    pts = [(tx, ty + 0.02, z0 + 0.06), (tx + 0.02, ty, z0 + 0.008), (tx + 0.005, ty - 0.07, z0 + 0.007),
           (tx + 0.04, ty - 0.11, z0 + 0.007), (tx + 0.015, ty - 0.17, z0 + 0.007)]
    for a, b in zip(pts, pts[1:]):
        mm.add_cylinder_between(bm, a, b, 0.007, 6, THREAD)
    mm.add_cylinder_between(bm, (tx - 0.01, ty + 0.025, z0 + 0.04), (tx + 0.035, ty + 0.025, z0 + 0.04), 0.024, 10, THREAD)  # the skein
    mm.add_box(bm, (W / 2 - 0.045, -T / 2 - 0.025, z0 + 0.05), (W / 2 + 0.035, -T / 2 - 0.02, z0 + 0.13), LEATHER)   # offcut
    mm.add_cylinder_between(bm, (W / 2 - 0.03, 0.0, z0 + 0.025), (W / 2 - 0.03, 0.0, z0 + 0.075), 0.03, 10, PASTE)
    ob = finish('SM_Satchel_Wen', bm, coll)
    mm.collider_box('COL_Satchel_Wen', (-W / 2, -T / 2 - 0.02, z0), (W / 2 + 0.03, T / 2, z1 + 0.01), coll)
    mm.socket('SOCKET_Hang', (0, 0, top), coll, note='the hang point: put it on the peg rail\'s peg')
    mm.socket('SOCKET_Split', (W / 2 - 0.01, -T / 2 - 0.03, z0 + 0.06), coll, puzzle='bindery.satchel',
              note='the split seam, where thread, paste and leather show; a mended state can hide the spill')
    return ob


def build_grinding_kit(coll):
    """The Lens Room's grinding dressing (lens-room.grind, "laps and pitch on the grinding bench"), laid on
    SM_Workbench's SOCKET_Bench: origin at its base centre, the bench's front toward -Y. A grinding post (an oak
    block, an iron pillar, the convex lap on top: SOCKET_Lap, where a blank sits while it is ground), two spare iron
    laps, a pitch lap (a dish of black pitch cut in squares), the pitch pot with its stick, a jar of emery and a
    water dish."""
    bm = bmesh.new()
    # the grinding post, front left
    mm.add_box(bm, (-0.42, -0.2, 0), (-0.2, 0.02, 0.06), OAK)
    mm.add_cylinder_between(bm, (-0.31, -0.09, 0.06), (-0.31, -0.09, 0.22), 0.03, 10, IRON)
    xf_lap = (-0.31, -0.09)
    mm.add_lathe(bm, [(0.001, 0.22), (0.1, 0.22), (0.1, 0.235), (0.07, 0.255), (0.001, 0.262)], 20, IRON,
                 axis_origin=(xf_lap[0], xf_lap[1], 0))
    # spare laps, stacked, back left
    for i, (r, h) in enumerate(((0.085, 0.025), (0.065, 0.022))):
        z = 0.025 * i
        mm.add_lathe(bm, [(0.001, z), (r, z), (r, z + h), (r * 0.7, z + h + 0.008), (0.001, z + h + 0.01)], 16, IRON,
                     axis_origin=(-0.12, 0.17, 0))
    # the pitch lap: an iron dish, black pitch on it, cut in squares (grooves of iron showing)
    mm.add_lathe(bm, [(0.001, 0), (0.11, 0), (0.11, 0.03), (0.001, 0.03)], 20, IRON, axis_origin=(0.08, -0.06, 0))
    mm.add_lathe(bm, [(0.001, 0.03), (0.1, 0.03), (0.095, 0.045), (0.001, 0.05)], 20, PITCH, axis_origin=(0.08, -0.06, 0))
    for k in (-1, 0, 1):
        mm.add_box(bm, (0.08 + k * 0.045 - 0.003, -0.15, 0.047), (0.08 + k * 0.045 + 0.003, 0.03, 0.052), IRON)
        mm.add_box(bm, (-0.01, -0.06 + k * 0.045 - 0.003, 0.047), (0.17, -0.06 + k * 0.045 + 0.003, 0.052), IRON)
    # the pitch pot (iron, a black skin of pitch, a stick in it), back
    mm.add_lathe(bm, [(0.001, 0), (0.06, 0), (0.07, 0.04), (0.065, 0.1), (0.07, 0.11), (0.06, 0.11)], 14, IRON,
                 axis_origin=(0.16, 0.2, 0), cap_top=False)
    mm.add_lathe(bm, [(0.001, 0.095), (0.062, 0.095), (0.001, 0.097)], 14, PITCH, axis_origin=(0.16, 0.2, 0))
    mm.add_cylinder_between(bm, (0.17, 0.2, 0.08), (0.24, 0.25, 0.25), 0.007, 6, WOOD)
    # a jar of emery (stoneware, a cork) and the water dish
    mm.add_lathe(bm, [(0.001, 0), (0.035, 0), (0.04, 0.05), (0.03, 0.1), (0.022, 0.11), (0.022, 0.13), (0.001, 0.13)], 12,
                 STONE, axis_origin=(0.33, 0.12, 0))
    mm.add_lathe(bm, [(0.001, 0), (0.09, 0), (0.11, 0.035), (0.1, 0.035), (0.08, 0.008), (0.001, 0.008)], 18, STONE,
                 axis_origin=(0.36, -0.12, 0), cap_top=False)
    ob = finish('SM_GrindingKit', bm, coll)
    mm.collider_box('COL_GrindingKit', (-0.45, -0.25, 0), (0.48, 0.3, 0.27), coll)
    mm.socket('SOCKET_Lap', (xf_lap[0], xf_lap[1], 0.262), coll, holds='the lens blank, while it is ground',
              puzzle='lens-room.grind')
    mm.socket('SOCKET_PitchLap', (0.08, -0.06, 0.052), coll, holds='the blank, polishing', puzzle='lens-room.grind')
    return ob


def build_shelf_ribbon(coll, L=0.94, Wr=0.045, drop=0.18):
    """Quist's Ribbon (lens-room.quists-shelf, "one shelf set apart with a ribbon across it"): a broad grey-blue silk
    band stretched across the shelf's front, brass-pinned at the two uprights, tied in a bow at the middle with two
    tails hanging. Origin at the band's centre on its back face, the band in the XZ plane facing -Y: put it on the
    shelf front's lip, a hand above the books' feet."""
    bm = bmesh.new()
    mm.add_box(bm, (-L / 2, -0.004, -Wr / 2), (L / 2, 0.0, Wr / 2), RIBBON)                          # the band
    for sx in (-1, 1):                                                                             # the pins
        mm.add_cylinder_between(bm, (sx * (L / 2 - 0.015), 0.0, 0), (sx * (L / 2 - 0.015), -0.012, 0), 0.009, 8, BRASS)
    # the bow: two loops (flattened hulls) and the knot, then two tails falling and splayed
    for sx in (-1, 1):
        pts = [(0, -0.006, 0), (sx * 0.1, -0.02, 0.045), (sx * 0.12, -0.02, -0.01), (sx * 0.03, -0.012, -0.02)]
        hull_pts = [(x, y + dy, z) for (x, y, z) in pts for dy in (0, -0.012)]
        res = bmesh.ops.convex_hull(bm, input=[bm.verts.new(p) for p in hull_pts])
        for f in [g for g in res['geom'] if isinstance(g, bmesh.types.BMFace)]:
            f.material_index = RIBBON
        v = [bm.verts.new(p) for p in ((sx * 0.01, -0.016, -0.01), (sx * 0.035, -0.016, -0.012),
                                        (sx * 0.075, -0.012, -drop), (sx * 0.035, -0.012, -drop + 0.02))]
        two_sided(bm, v, RIBBON, (0.0, 0.003, 0.0))
    mm.add_box(bm, (-0.022, -0.026, -0.02), (0.022, -0.004, 0.02), RIBBON)                            # the knot
    ob = finish('SM_ShelfRibbon', bm, coll)
    mm.socket('SOCKET_Knot', (0, -0.026, 0), coll, puzzle='lens-room.quists-shelf', note='untie here')
    return ob


def build_sea_chest(coll, W0=0.92, D0=0.48, W1=0.86, D1=0.44, H=0.42, LH=0.07):
    """Flett's Sea-Chest (keepers-quarters.sea-chest, "a brass-bound sea-chest with a six-letter dial lock. A card on
    the hasp"; it was SM_MapChest, whose oak read orange under the lamps: lighting). A sailor's chest, wider at the
    foot than the lid, in weathered oak (oak_shelf at 80% saturation), brass corners and two brass bands, tarred rope
    beckets at the ends, a brass lock plate with six dial windows, SOCKET_Dial_1..6 (left to right) each holding an
    SM_LetterDial (26 letters, turned about +X: letter k faces -Y after 360k/26 deg, A at rest), the hasp above them
    (SOCKET_Card, the card on the hasp) and SOCKET_Lid at the back hinge. Origin at the base centre, front -Y."""
    bm = bmesh.new()
    lo = [(-W0 / 2, -D0 / 2), (W0 / 2, -D0 / 2), (W0 / 2, D0 / 2), (-W0 / 2, D0 / 2)]
    hi = [(-W1 / 2, -D1 / 2), (W1 / 2, -D1 / 2), (W1 / 2, D1 / 2), (-W1 / 2, D1 / 2)]
    b0 = [bm.verts.new((x, y, 0.0)) for x, y in lo]
    b1 = [bm.verts.new((x, y, H)) for x, y in hi]
    for k in range(4):                                                    # the tapered body
        j = (k + 1) % 4
        bm.faces.new((b0[k], b0[j], b1[j], b1[k])).material_index = WEATHERED
    bm.faces.new(b0[::-1]).material_index = WEATHERED
    bm.faces.new(b1).material_index = WEATHERED
    mm.add_box(bm, (-W1 / 2 - 0.015, -D1 / 2 - 0.015, H), (W1 / 2 + 0.015, D1 / 2 + 0.015, H + LH), WEATHERED)   # the lid
    for sx in (-1, 1):                                                    # brass corners, foot and lid
        for sy in (-1, 1):
            mm.add_box(bm, (sx * W0 / 2 - 0.05 * (sx > 0) - 0.004 * (sx < 0), sy * D0 / 2 - 0.05 * (sy > 0) - 0.004 * (sy < 0), 0),
                       (sx * W0 / 2 + 0.05 * (sx < 0) + 0.004 * (sx > 0), sy * D0 / 2 + 0.05 * (sy < 0) + 0.004 * (sy > 0), 0.06), BRASS)
            mm.add_box(bm, (sx * (W1 / 2 + 0.015) - 0.05 * (sx > 0) - 0.004 * (sx < 0), sy * (D1 / 2 + 0.015) - 0.05 * (sy > 0) - 0.004 * (sy < 0), H + LH - 0.05),
                       (sx * (W1 / 2 + 0.015) + 0.05 * (sx < 0) + 0.004 * (sx > 0), sy * (D1 / 2 + 0.015) + 0.05 * (sy < 0) + 0.004 * (sy > 0), H + LH + 0.004), BRASS)
    for z in (0.12, 0.30):                                                # two brass bands round the body
        t = z / H
        w, d = W0 + (W1 - W0) * t, D0 + (D1 - D0) * t
        mm.add_box(bm, (-w / 2 - 0.006, -d / 2 - 0.006, z - 0.015), (w / 2 + 0.006, d / 2 + 0.006, z + 0.015), BRASS)
    for sx in (-1, 1):                                                    # rope beckets: cleats and a hanging loop
        x = sx * (W0 + W1) / 4
        for dy in (-0.08, 0.08):
            mm.add_box(bm, (x + sx * 0.0 - 0.01, dy - 0.02, 0.27), (x + sx * 0.03 + 0.01, dy + 0.02, 0.33), WEATHERED)
        pts = [(x + sx * 0.035, -0.08, 0.30), (x + sx * 0.06, -0.06, 0.24), (x + sx * 0.065, 0.0, 0.22),
               (x + sx * 0.06, 0.06, 0.24), (x + sx * 0.035, 0.08, 0.30)]
        for a, b in zip(pts, pts[1:]):
            mm.add_cylinder_between(bm, a, b, 0.011, 6, ROPE)
    # the lock plate: six dial windows between brass cheeks, a hood over them, the hasp above
    yf = -(D0 + (D1 - D0) * (0.25 / H)) / 2                               # the body's front face at the plate's height
    pz, n, step = 0.25, 6, 0.04
    xs = [step * (i - (n - 1) / 2) for i in range(n)]
    mm.add_box(bm, (-0.15, yf - 0.012, pz - 0.055), (0.15, yf, pz + 0.055), BRASS)
    for x in [xs[0] - step / 2] + [v + step / 2 for v in xs]:
        mm.add_box(bm, (x - 0.003, yf - 0.05, pz - 0.038), (x + 0.003, yf - 0.012, pz + 0.038), BRASS)
    mm.add_box(bm, (xs[0] - step / 2 - 0.003, yf - 0.05, pz + 0.038), (xs[-1] + step / 2 + 0.003, yf - 0.012, pz + 0.045), BRASS)
    mm.add_box(bm, (-0.025, yf - 0.02, pz + 0.06), (0.025, yf - 0.012, H + LH - 0.005), BRASS)          # the hasp
    ob = finish('SM_SeaChest', bm, coll)
    for cn, lo, hi in container_colliders.sea_chest(W0, D0, H, LH):                      # hollow (the drafts inside; the lid its own box)
        mm.collider_box(cn, lo, hi, coll)
    for k, x in enumerate(xs):
        mm.socket(f'SOCKET_Dial_{k + 1}', (x, yf - 0.042, pz), coll, holds='SM_LetterDial', axis='x', faces=26,
                  step_deg=360 / 26, face0_deg=0.0, dial=k + 1, puzzle='keepers-quarters.sea-chest',
                  note='letter k faces -Y after the drum turns 360k/26 deg about +X (A at rest)')
    mm.socket('SOCKET_Card', (0.0, yf - 0.022, (pz + 0.06 + H + LH) / 2), coll, holds='the card on the hasp')
    mm.socket('SOCKET_Lid', (0.0, D1 / 2 + 0.015, H), coll, note='the lid hinges here (+100 deg about X opens it)')
    mm.socket('SOCKET_Inside', (0.0, 0.0, 0.03), coll, holds='the letter drafts and the reckonings, inside')
    return ob


MODULES = [('SM_Coffer', build_coffer), ('SM_LockDial', build_lock_dial), ('SM_DisplayCase', build_display_case),
           ('SM_DisplayCase_Lid', build_display_case_lid),
           ('SM_Satchel_Wen', build_satchel), ('SM_GrindingKit', build_grinding_kit), ('SM_ShelfRibbon', build_shelf_ribbon),
           ('SM_SeaChest', build_sea_chest)]


def main():
    mm.reset_scene()
    root = mm.collection('PuzzleProps')
    out = {}
    for name, fn in MODULES:
        ob = fn(mm.collection(name, root))
        out[name] = {'tris': mm.tri_count(ob), 'dims': [round(d, 3) for d in ob.dimensions]}
    mm.export_tiled([n for n, _ in MODULES])
    for name, _ in MODULES:
        ob = bpy.data.objects[name]
        mm.bake_prop(ob, name, 512)
        mm.export_glb(ob.users_collection[0], name)
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_puzzle_props.blend'))
    return out
