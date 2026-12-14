# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""The Returns door (design ruling 2026-11-27): its counterweight drum shows when the door opens, as a mechanism inside the frame.

SM_Wall_Portal_P1_Returns_4m is SM_Wall_Portal_P1_4m (build_bigrooms.build_portal_wall: the stone surround, keystone,
name plate, pintles, the same sockets) with the opening's reveal the wall's whole depth instead of a blind face
2 cm in, and in that reveal:
  - THE DRUM, across the head of the opening: an oak barrel 0.2 m across and 2 m long on an iron axle, iron hoops
    and solid iron end flanges (no spokes: a drum, not a wheel), the axle in iron bearing blocks on the jambs;
  - hemp rope wound on each end of the drum and paid off its back, down each jamb to
  - TWO COUNTERWEIGHTS: iron plates stacked on a rod under a yoke, each running between oak guide battens in its
    jamb, one high and one low (the drum turns one rope on as it pays the other off).
The oak leaves still hang on SOCKET_HingeL/_R and swing out into the room, clear of all of it (it lies behind
the wall face). The blind back is at the reveal's far end and SOCKET_Veil moves there.
    import build_returns_door as brd; brd.main()        # builds, exports tiled + baked, saves kit_returns_door.blend
"""
import math
import os

import bmesh
import bpy
from mathutils import Matrix, Vector

import mm_common as mm
import build_architecture as ba
import build_bigrooms as bb

PLASTER, WOOD, OAK, STONE, MARBLE, BRASS, IRON, GLASS, VEIL, INLAY = range(10)
ROPE = 10
NAME = 'SM_Wall_Portal_P1_Returns_4m'


def materials():
    return bb.materials() + [mm.flat_material('hemp_rope', mm.srgb_to_linear('#9A8462'), rough=0.95)]


def finish(name, bm, coll):
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-5)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    ob = mm.new_object(name, bm, coll, materials())
    mm.box_uv(ob, grain={WOOD: 'long', OAK: 'long'})
    with bpy.context.temp_override(object=ob, active_object=ob, selected_objects=[ob], selected_editable_objects=[ob]):
        bpy.ops.object.shade_smooth_by_angle(angle=math.radians(35))
    return ob


def lathe_x(bm, profile, segs, mat, at):
    """mm.add_lathe about Z, turned to lie along X and moved to `at` (profile: (radius, x) pairs)."""
    before = set(bm.verts)
    mm.add_lathe(bm, profile, segs, mat)
    new = [v for v in bm.verts if v not in before]
    bmesh.ops.transform(bm, matrix=Matrix.Translation(at) @ Matrix.Rotation(math.radians(90), 4, 'Y'), verts=new)


def ring_x(bm, x, R, r, mat, at, seg=24, tube=6):
    """A torus about the X axis (a turn of rope on the drum)."""
    rows = []
    for i in range(seg):
        a = 2 * math.pi * i / seg
        row = []
        for j in range(tube):
            b = 2 * math.pi * j / tube
            rr = R + r * math.cos(b)
            row.append(bm.verts.new((at[0] + x + r * math.sin(b), at[1] + rr * math.cos(a), at[2] + rr * math.sin(a))))
        rows.append(row)
    for i in range(seg):
        for j in range(tube):
            f = bm.faces.new((rows[i][j], rows[(i + 1) % seg][j], rows[(i + 1) % seg][(j + 1) % tube], rows[i][(j + 1) % tube]))
            f.material_index = mat


def counterweight(bm, x, y, z_top):
    """Iron plates on a rod under a yoke and hook; z_top is the hook's eye. Returns the eye's height."""
    mm.add_box(bm, (x - 0.075, y - 0.03, z_top - 0.06), (x + 0.075, y + 0.03, z_top - 0.03), IRON)          # the yoke
    mm.add_cylinder_between(bm, (x, y, z_top - 0.03), (x, y, z_top + 0.02), 0.012, 6, IRON)                  # the eye post
    mm.add_cylinder_between(bm, (x, y, z_top - 0.06), (x, y, z_top - 0.62), 0.011, 6, IRON)                  # the rod
    z = z_top - 0.1
    for k in range(12):                                                                                      # the plates
        mm.add_box(bm, (x - 0.07, y - 0.03, z - 0.034), (x + 0.07, y + 0.03, z), IRON)
        z -= 0.038
    mm.add_box(bm, (x - 0.035, y - 0.03, z - 0.03), (x + 0.035, y + 0.03, z), IRON)                         # the nut plate
    return z_top + 0.02


def build(coll):
    o = ba.opening('P1')
    W, H = 4.0, 6.0
    t = ba.spec()['wall_thickness']
    w, h = o['width'], o['height']
    bm = bmesh.new()
    ba.wall(bm, W, H, [(o, 0)])
    ba.wainscot(bm, W, [(o, 0)], height=2.4)
    y = -t / 2
    for sx in (-1, 1):                                                                     # jambs, as the portal wall
        x0, x1 = (-w / 2 - 0.35, -w / 2) if sx < 0 else (w / 2, w / 2 + 0.35)
        mm.add_box(bm, (x0, y - 0.12, 0), (x1, y + 0.02, h), STONE, skip=('+y',))
        mm.add_box(bm, (x0 - 0.04 * (sx < 0), y - 0.16, 0), (x1 + 0.04 * (sx > 0), y + 0.02, 0.3), STONE, skip=('+y',))
    mm.add_box(bm, (-w / 2 - 0.45, y - 0.16, h), (w / 2 + 0.45, y + 0.02, h + 0.55), STONE, skip=('+y',))   # lintel
    mm.add_box(bm, (-w / 2 - 0.55, y - 0.22, h + 0.55), (w / 2 + 0.55, y + 0.02, h + 0.7), STONE, skip=('+y',))
    bb.hull(bm, [Vector((x, yy, z)) for x, z in ((-0.22, h + 0.7), (0.22, h + 0.7), (-0.15, h + 0.1), (0.15, h + 0.1))
                 for yy in (y - 0.24, y + 0.0)], STONE)                                    # keystone
    mm.add_box(bm, (-0.6, y - 0.28, h + 0.17), (0.6, y - 0.25, h + 0.42), BRASS)           # name plate
    for sx in (-1, 1):                                                                     # iron pintles
        for z in (0.4, h - 0.5):
            mm.add_cylinder_between(bm, (sx * w / 2, y - 0.03, z), (sx * w / 2, y - 0.03, z + 0.18), 0.025, 6, IRON)
    # the reveal, the wall's whole depth: stone lining on the jambs and the soffit, a dark oak back at the far end
    back = t / 2 - 0.006                                                                   # thin boards at the very back
    for sx in (-1, 1):
        mm.add_box(bm, (sx * w / 2 - (0.03 if sx > 0 else 0), y + 0.02, 0), (sx * w / 2 + (0.03 if sx < 0 else 0), back, h), STONE)
    mm.add_box(bm, (-w / 2, y + 0.02, h - 0.03), (w / 2, back, h), STONE)
    mm.add_box(bm, (-w / 2, back, 0), (w / 2, t / 2, h), WOOD)                                # the back boards, dark
    for k in range(1, 6):                                                                  # their joints
        x = -w / 2 + w * k / 6
        mm.add_box(bm, (x - 0.006, back - 0.003, 0), (x + 0.006, back, h), OAK)
    # THE DRUM across the head: centre 0.19 m under the soffit, mid-reveal. Everything stays between the wall face
    # (y -0.15: the closed leaves are in front of it) and the veil at the back (y 0.14)
    dc = Vector((0.0, 0.0, h - 0.19))
    R, L2 = 0.09, 1.0
    lathe_x(bm, [(R, -L2), (R, L2)], 24, OAK, dc)                   # the oak barrel
    for xc in (-L2 + 0.02, -0.42, 0.0, 0.42, L2 - 0.02):                                     # iron hoops
        lathe_x(bm, [(R + 0.006, xc - 0.015), (R + 0.006, xc + 0.015)], 24, IRON, dc)
    for xc in (-L2, L2):                                                                   # solid end flanges
        lathe_x(bm, [(0.125, xc - 0.012), (0.125, xc + 0.012)], 24, IRON, dc)
        a0, a1 = sorted((xc, xc + 0.03 * (1 if xc > 0 else -1)))
        lathe_x(bm, [(0.05, a0), (0.05, a1)], 12, IRON, dc)              # the hub boss
    mm.add_cylinder_between(bm, (-w / 2, dc.y, dc.z), (w / 2, dc.y, dc.z), 0.028, 10, IRON)   # the axle
    for sx in (-1, 1):                                                                     # bearing blocks on the jambs
        x0, x1 = sorted((sx * (w / 2 - 0.03), sx * (w / 2 - 0.13)))
        mm.add_box(bm, (x0, dc.y - 0.08, dc.z - 0.1), (x1, dc.y + 0.08, dc.z + 0.06), IRON)
        mm.add_box(bm, (x0 - 0.01, dc.y - 0.09, dc.z + 0.06), (x1 + 0.01, dc.y + 0.09, dc.z + 0.09), IRON)   # the cap
    # the rope: turns on each end of the barrel, paid off its back and down each jamb to a counterweight
    yr = dc.y + R + 0.009
    for sx, turns, z_eye in ((-1, 9, 1.55), (1, 4, 2.35)):
        for k in range(turns):
            ring_x(bm, sx * (L2 - 0.06 - 0.019 * k), R + 0.009, 0.009, ROPE, dc)
        xr = sx * (L2 - 0.06)
        eye = counterweight(bm, xr, yr, z_eye)
        mm.add_cylinder_between(bm, (xr, yr, dc.z), (xr, yr, eye), 0.009, 6, ROPE)
        for gx in (xr - 0.09, xr + 0.09):                                                   # oak guide rails either side
            mm.add_box(bm, (gx - 0.012, yr - 0.03, 0.05), (gx + 0.012, yr + 0.03, dc.z - 0.15), OAK)
        mm.add_box(bm, (xr - 0.11, yr - 0.035, 0.0), (xr + 0.11, yr + 0.035, 0.05), OAK)       # the sill block they stand in
    ob = finish(NAME, bm, coll)
    ba.wall_colliders(NAME, W, H, [], coll)                                                 # solid: you go THROUGH, not past
    sp = bb.big()['portal']['spawn_m']
    mm.socket('SOCKET_Portal', (0, y - 0.8, 0), coll, portal='', to='', spawn=sp, facing='-y', opening='P1')
    mm.socket('SOCKET_HingeL', (-w / 2, y - 0.04, 0), coll, holds='SM_PortalDoor_Leaf_L', axis='z', swing_deg=100)
    mm.socket('SOCKET_HingeR', (w / 2, y - 0.04, 0), coll, holds='SM_PortalDoor_Leaf_R', axis='z', swing_deg=-100)
    mm.socket('SOCKET_Label', (0, y - 0.29, h + 0.3), coll, size=[1.2, 0.25], text='destination')
    mm.socket('SOCKET_PortalLight', (0, y - 0.5, h * 0.6), coll, light='destination', note="a frame of the far room's light")
    mm.socket('SOCKET_Veil', (0, back - 0.004, 0), coll, holds='SM_Portal_Veil', note='at the reveal\'s far end, behind the drum')
    mm.socket('SOCKET_Drum', (dc.x, dc.y, dc.z), coll, axis='x', note='the counterweight drum: turn it about X as the doors open, if you like')
    return ob


def main(bake=True, export=True):
    mm.reset_scene()
    root = mm.collection('ReturnsDoor')
    c = mm.collection(NAME, root)
    ob = build(c)
    out = {'tris': mm.tri_count(ob), 'dims': [round(d, 2) for d in ob.dimensions]}
    if export:
        mm.export_tiled([NAME])
    if bake and export:
        mm.bake_prop(ob, NAME, 1024)
        out['glb'] = mm.glb_mesh_names(mm.export_glb(c, NAME))[0][0]
    if export:
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_returns_door.blend'))
    return out
