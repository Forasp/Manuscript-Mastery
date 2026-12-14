# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Portal door classes beyond oak (SM_PortalDoor_Leaf_L/_R), hidden and iron
(SM_IronDoor_Leaf_L/_R): the design ruling 2026-11-26 adds

  CURTAIN   heavy drawn curtains in the P1 portal (the Dream Gallery, the Memory
            Theatre): SM_PortalCurtain_L / _R hang from SM_PortalCurtain_Rod in
            front of SM_Wall_Portal_P1_4m, in place of the oak leaves.
  TRAPDOOR  floor or ceiling hatches, for multi-floor rooms and rooms within
            rooms: SM_Trapdoor_Floor (frame, flush with the floor) or
            SM_Trapdoor_Ceiling (frame under a ceiling, with a pull ring), both
            holding SM_Trapdoor_Leaf at SOCKET_Hinge, and SM_Trapdoor_Veil in
            the well.

Stratum colour on doors is only for doors into single-stratum wings (the
Closed Stacks' iron leaves carry the IV ward plate); none of these is coloured.
The curtain velvet is a dark plum, chosen to read as none of the five stratum
colours (docs/art-bible.md).

Sockets (glb extras; layouts carry `door_class` per portal end):
  rod:      SOCKET_CurtainL / _R (holds the halves; draw = scale X about the
            half's origin at the outer jamb to `open_scale`, over `draw_ms`)
  floor:    SOCKET_Portal (facing +z: you go down through it), SOCKET_Hinge
            (holds the leaf, axis x, swing -110 = up), SOCKET_Veil
  ceiling:  SOCKET_Portal (facing -z: you go up), SOCKET_Hinge (swing +100 =
            down), SOCKET_Ladder (holds SM_Ladder_Fixed_3m under the hatch),
            SOCKET_Pull (the ring)

    import build_portal_classes as pc; pc.main()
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
VELVET, BRAID = 10, 11
HATCH = 1.0          # the clear opening of a trapdoor (m, square)
FRAME = 0.18         # its kerb


def materials():
    return bb.materials() + [
        mm.flat_material('velvet_portal', mm.srgb_to_linear('#3D2436'), rough=0.97),
        mm.flat_material('braid_bronze', mm.srgb_to_linear('#8A6F45'), rough=0.55, metal=0.6)]


def finish(name, bm, coll, smooth_angle=35):
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-5)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    ob = mm.new_object(name, bm, coll, materials())
    mm.box_uv(ob, grain={WOOD: 'long', OAK: 'long'})
    with bpy.context.temp_override(object=ob, active_object=ob, selected_objects=[ob], selected_editable_objects=[ob]):
        bpy.ops.object.shade_smooth_by_angle(angle=math.radians(smooth_angle))
    return ob


def p1():
    o = ba.opening('P1')
    return o['width'], o['height'], ba.spec()['wall_thickness']


# -------------------------------------------------------------- curtain --
def folded_sheet(bm, x0, x1, z0, z1, y, depth, folds, mat, cols=28, rows=6, thick=0.025, gather_top=0.0):
    """A heavy hanging sheet between x0..x1 (x0 the outer edge), its folds a sine
    in Y; closed on both faces (front, back, edges) so it reads from either side."""
    grid = []
    for r in range(rows + 1):
        z = z0 + (z1 - z0) * r / rows
        row = []
        for c in range(cols + 1):
            t = c / cols
            x = x0 + (x1 - x0) * t
            amp = depth * (0.65 + 0.35 * (r / rows)) * (1 - gather_top * (r / rows))
            yy = y + amp * math.sin(t * folds * math.tau)
            row.append((x, yy, z))
        grid.append(row)
    def sheet(off, flip):
        vs = [[bm.verts.new((p[0], p[1] + off, p[2])) for p in row] for row in grid]
        for r in range(rows):
            for c in range(cols):
                q = [vs[r][c], vs[r][c + 1], vs[r + 1][c + 1], vs[r + 1][c]]
                f = bm.faces.new(q[::-1] if flip else q)
                f.material_index = mat
        return vs
    a = sheet(-thick / 2, False)
    b = sheet(thick / 2, True)
    for r in range(rows):                                       # side edges
        for c in (0, cols):
            f = bm.faces.new([a[r][c], a[r + 1][c], b[r + 1][c], b[r][c]] if c == 0 else [a[r][c], b[r][c], b[r + 1][c], a[r + 1][c]])
            f.material_index = mat
    for c in range(cols):                                       # hem
        f = bm.faces.new([a[0][c], b[0][c], b[0][c + 1], a[0][c + 1]])
        f.material_index = mat


def build_curtain_half(name, side, coll):
    """One half of the portal curtain, origin at its outer edge (the jamb side) on
    the floor, hanging from the rod line; it overlaps the centre by 0.12 m. Draw
    it by scaling X about the origin (open_scale on the rod's socket)."""
    w, h, t = p1()
    s = -1 if side == 'L' else 1
    half = w / 2 + 0.27                                         # jamb overlap + centre overlap
    top = h + 0.16
    bm = bmesh.new()
    x0, x1 = 0.0, -s * half                                     # outer edge at 0, toward the centre
    folded_sheet(bm, x0, x1, 0.01, top, 0.0, 0.07, 6.5, VELVET, cols=34, rows=7)
    for z0, z1 in ((0.01, 0.09), (top - 0.08, top)):            # bronze braid at hem and heading
        mm.add_box(bm, (min(x0, x1), -0.1, z0), (max(x0, x1), 0.1, z1), BRAID, skip=())
    ob = finish(name, bm, coll, smooth_angle=70)
    mm.collider_box(f'COL_{name[3:]}', (min(x0, x1), -0.1, 0), (max(x0, x1), 0.1, top), coll)
    mm.socket('SOCKET_Draw', (0, 0, 0), coll, axis='x', open_scale=0.26, note='scale X about this origin to draw it')
    return ob


def build_curtain_rod(coll):
    """Brass rod across the P1 opening, in front of the wall face, with finials and
    rings; it carries the two halves at SOCKET_CurtainL/_R. Origin as the wall
    piece's (place it at the same pos/yaw as SM_Wall_Portal_P1_4m)."""
    w, h, t = p1()
    y = -t / 2 - 0.34                                           # clear of the jambs (they stand 0.16 proud)
    z = h + 0.22
    L = w / 2 + 0.45
    bm = bmesh.new()
    mm.add_cylinder_between(bm, (-L, y, z), (L, y, z), 0.028, 10, BRASS)
    for sx in (-1, 1):
        before = set(bm.verts)
        mm.add_lathe(bm, [(0.001, 0.0), (0.05, 0.02), (0.065, 0.07), (0.03, 0.12), (0.001, 0.16)], 10, BRASS)
        rot = Matrix.Rotation(math.radians(-90 * sx), 4, 'Y')
        bb.xf(bm, before, Matrix.Translation((sx * L, y, z)) @ rot)
        before = set(bm.verts)                                  # wall bracket
        mm.add_cylinder_between(bm, (sx * (L - 0.12), y, z), (sx * (L - 0.12), -t / 2, z), 0.018, 6, BRASS)
    for k in range(16):                                         # rings
        x = -w / 2 - 0.2 + (w + 0.4) * k / 15
        before = set(bm.verts)
        mm.add_lathe(bm, [(0.04, -0.008), (0.046, 0.0), (0.04, 0.008)], 8, BRASS, cap_top=False, cap_bottom=False)
        bb.xf(bm, before, Matrix.Translation((x, y, z)) @ Matrix.Rotation(math.radians(90), 4, 'Y'))
    ob = finish('SM_PortalCurtain_Rod', bm, coll, smooth_angle=40)
    for sx, sd in ((-1, 'L'), (1, 'R')):
        mm.socket(f'SOCKET_Curtain{sd}', (sx * (w / 2 + 0.15), y, 0), coll, holds=f'SM_PortalCurtain_{sd}',
                  draw='scale_x', open_scale=0.26, draw_ms=700)
    mm.socket('SOCKET_DoorClass', (0, y, 0), coll, door_class='curtain')
    return ob


# ------------------------------------------------------------- trapdoor --
def build_trapdoor_leaf(coll):
    """Oak planks with two iron straps and a sunk brass ring; 1.0 m square, 0.06
    thick, top face at z = 0.06. Origin at the hinge edge (+Y side), on its
    underside; it swings about X."""
    a, th = HATCH - 0.02, 0.06
    bm = bmesh.new()
    n = 5
    for i in range(n):                                          # planks with hairline gaps
        x0 = -a / 2 + a * i / n + 0.003
        x1 = -a / 2 + a * (i + 1) / n - 0.003
        mm.add_box(bm, (x0, -a, 0), (x1, 0, th), OAK)
    for y in (-0.18, -a + 0.18):                                # strap hinges and a batten under
        mm.add_box(bm, (-a / 2 + 0.06, y - 0.035, th), (a / 2 - 0.06, y + 0.035, th + 0.008), IRON)
        mm.add_box(bm, (-a / 2 + 0.05, y - 0.05, -0.03), (a / 2 - 0.05, y + 0.05, 0), OAK)
    c = Vector((0, -a + 0.2, th + 0.004))                       # the pull ring, lying flat in its recess
    before = set(bm.verts)
    mm.add_lathe(bm, [(0.055, -0.008), (0.065, 0.0), (0.055, 0.008)], 14, BRASS, cap_top=False, cap_bottom=False)
    bb.xf(bm, before, Matrix.Translation(c))
    mm.add_box(bm, (-0.03, -a + 0.2 + 0.05, th), (0.03, -a + 0.2 + 0.09, th + 0.012), BRASS)
    ob = finish('SM_Trapdoor_Leaf', bm, coll)
    mm.collider_box('COL_Trapdoor_Leaf', (-a / 2, -a, 0), (a / 2, 0, th), coll)
    mm.socket('SOCKET_Hinge', (0, 0, 0), coll, axis='x', note='swing as the frame says')
    mm.socket('SOCKET_Pull', (0, -a + 0.2, th + 0.01), coll, use='grab')
    return ob


def build_trapdoor_shaft(coll, W=1.80, L=1.80):
    """The Vestibule's undercroft hatch (the playtest 2026-11-27b: "that weird spiral staircase in the floor"):
    one oak leaf closing the 2 m shaft over the iron spiral (SM_Stair_Spiral_Iron_Hatch), with two strap hinges
    knuckled at the hinge edge, two battens under, and an iron ring pull lying in a recess at the free edge.
    W across the hinge line, L from it; 0.06 thick, its top 4 mm proud of the floor.

    Origin: the hinge axis, at the middle of the hinge edge, at the leaf's top. The leaf runs along +Y from it.
    CLOSED is the authored pose. OPEN: rotate +90 degrees about local X (the free edge rises and comes over toward
    the hinge side), and the leaf stands upright on its hinge edge, top face toward -Y, underside and battens toward
    +Y. Set the hinge 5 cm off a wall's face and the open leaf stands 5 cm proud of it (clear of the wainscot)."""
    th, top = 0.06, 0.004
    bm = bmesh.new()
    n = 7
    for i in range(n):                                          # planks along the swing, hairline gaps
        x0 = -W / 2 + W * i / n + 0.003
        x1 = -W / 2 + W * (i + 1) / n - 0.003
        mm.add_box(bm, (x0, 0.0, top - th), (x1, L, top), OAK)
    for x in (-W / 2 + 0.3, W / 2 - 0.3):                       # strap hinges: a knuckle on the hinge line, the strap
        mm.add_cylinder_between(bm, (x - 0.09, 0.0, top), (x + 0.09, 0.0, top), 0.022, 8, IRON)   # running onto the leaf
        mm.add_box(bm, (x - 0.035, 0.0, top), (x + 0.035, 1.15, top + 0.007), IRON)
        for y in (0.25, 0.6, 0.95):                              # its nail heads
            mm.add_cylinder_between(bm, (x, y, top + 0.007), (x, y, top + 0.012), 0.011, 6, IRON)
    for y in (0.35, L - 0.35):                                  # battens under, across the planks
        mm.add_box(bm, (-W / 2 + 0.08, y - 0.05, top - th - 0.035), (W / 2 - 0.08, y + 0.05, top - th), OAK)
    c = Vector((0.0, L - 0.2, top - 0.006))                     # the ring pull, lying flat in its recess
    mm.add_box(bm, (-0.1, L - 0.31, top - 0.012), (0.1, L - 0.09, top - 0.006), IRON)   # the recess's dark iron plate
    before = set(bm.verts)
    mm.add_lathe(bm, [(0.07, -0.009), (0.082, 0.0), (0.07, 0.009)], 16, IRON, cap_top=False, cap_bottom=False)
    bb.xf(bm, before, Matrix.Translation(c))
    mm.add_box(bm, (-0.03, L - 0.2 - 0.11, top - 0.006), (0.03, L - 0.2 - 0.07, top + 0.01), IRON)   # its staple
    ob = finish('SM_Trapdoor_Shaft', bm, coll)
    mm.collider_box('COL_Trapdoor_Shaft', (-W / 2, 0.0, top - th), (W / 2, L, top), coll)
    mm.socket('SOCKET_Hinge', (0, 0, 0), coll, axis='x', swing_deg=90, closed_deg=0,
              note='open: +90 about local X; it stands on its hinge edge')
    mm.socket('SOCKET_Pull', (0, L - 0.2, top), coll, use='grab')
    return ob


def _frame(bm, top_z, ceiling=False):
    """Oak kerb round the hatch with a brass inlay line; the well below is solid
    (a portal: there is nothing under it)."""
    A, F = HATCH, FRAME
    z0, z1 = (top_z - 0.06, top_z) if not ceiling else (top_z, top_z + 0.06)
    for x0, y0, x1, y1 in ((-A / 2 - F, -A / 2 - F, A / 2 + F, -A / 2), (-A / 2 - F, A / 2, A / 2 + F, A / 2 + F),
                           (-A / 2 - F, -A / 2, -A / 2, A / 2), (A / 2, -A / 2, A / 2 + F, A / 2)):
        mm.add_box(bm, (x0, y0, z0), (x1, y1, z1), OAK)
    zi = z1 if not ceiling else z0
    for x0, y0, x1, y1 in ((-A / 2 - 0.1, -A / 2 - 0.1, A / 2 + 0.1, -A / 2 - 0.08), (-A / 2 - 0.1, A / 2 + 0.08, A / 2 + 0.1, A / 2 + 0.1),
                           (-A / 2 - 0.1, -A / 2 - 0.08, -A / 2 - 0.08, A / 2 + 0.08), (A / 2 + 0.08, -A / 2 - 0.08, A / 2 + 0.1, A / 2 + 0.08)):
        mm.add_box(bm, (x0, y0, zi - 0.002), (x1, y1, zi + 0.003), INLAY)
    d = 0.35                                                    # the well: four walls and a dark floor
    zw0, zw1 = (top_z - d, top_z - 0.06) if not ceiling else (top_z + 0.06, top_z + d)
    for x0, y0, x1, y1 in ((-A / 2, -A / 2, A / 2, -A / 2 + 0.02), (-A / 2, A / 2 - 0.02, A / 2, A / 2),
                           (-A / 2, -A / 2, -A / 2 + 0.02, A / 2), (A / 2 - 0.02, -A / 2, A / 2, A / 2)):
        mm.add_box(bm, (x0, y0, zw0), (x1, y1, zw1), STONE)
    zb = zw0 if not ceiling else zw1 - 0.02
    mm.add_box(bm, (-A / 2, -A / 2, zb), (A / 2, A / 2, zb + 0.02), STONE)


def build_trapdoor_floor(coll):
    """A floor hatch: the kerb sits 0.01 proud of the floor (z = 0 is the floor),
    the leaf lies in it flush. Place on the floor of the upper room; going
    through takes you DOWN to the other end (a ceiling hatch, or any portal)."""
    bm = bmesh.new()
    _frame(bm, 0.01)
    ob = finish('SM_Trapdoor_Floor', bm, coll)
    A, F = HATCH, FRAME
    mm.collider_box('COL_Trapdoor_Floor_Kerb', (-A / 2 - F, -A / 2 - F, -0.05), (A / 2 + F, A / 2 + F, 0.01), coll)
    mm.socket('SOCKET_Portal', (0, 0, 0.01), coll, portal='', to='', facing='+z', door_class='trapdoor',
              spawn_m=1.2, spawn_dir='-y', note='arriving here (coming up), stand 1.2 m off the hatch on -Y')
    mm.socket('SOCKET_Hinge', (0, A / 2 - 0.01, 0.01 - 0.06), coll, holds='SM_Trapdoor_Leaf', axis='x', swing_deg=-110)
    mm.socket('SOCKET_Veil', (0, 0, -0.06), coll, holds='SM_Trapdoor_Veil')
    return ob


def build_trapdoor_ceiling(coll):
    """A ceiling hatch: the kerb's underside at z = 0 (the ceiling), the leaf
    hanging closed in it; a ring on a cord to pull it down, and a fixed ladder
    under it. Going through takes you UP."""
    bm = bmesh.new()
    _frame(bm, 0.0, ceiling=True)
    A = HATCH
    mm.add_cylinder_between(bm, (0, -A / 2 + 0.2, 0.0), (0, -A / 2 + 0.2, -0.55), 0.006, 5, BRAID)    # the pull cord
    before = set(bm.verts)
    mm.add_lathe(bm, [(0.04, -0.007), (0.047, 0.0), (0.04, 0.007)], 12, BRASS, cap_top=False, cap_bottom=False)
    bb.xf(bm, before, Matrix.Translation((0, -A / 2 + 0.2, -0.6)) @ Matrix.Rotation(math.radians(90), 4, 'X'))
    ob = finish('SM_Trapdoor_Ceiling', bm, coll)
    mm.collider_box('COL_Trapdoor_Ceiling_Kerb', (-A / 2 - FRAME, -A / 2 - FRAME, 0.0), (A / 2 + FRAME, A / 2 + FRAME, 0.06), coll)
    mm.socket('SOCKET_Portal', (0, 0, 0.0), coll, portal='', to='', facing='-z', door_class='trapdoor',
              spawn_m=1.2, spawn_dir='-y', note='arriving here (coming down), stand on the floor 1.2 m off the ladder')
    mm.socket('SOCKET_Hinge', (0, A / 2 - 0.01, 0.06), coll, holds='SM_Trapdoor_Leaf', axis='x', swing_deg=100,
              flip=True, note='the leaf hangs upside down: rotate it 180 about X at the hinge, then swing')
    mm.socket('SOCKET_Pull', (0, -A / 2 + 0.2, -0.6), coll, use='grab')
    mm.socket('SOCKET_Ladder', (0, -A / 2 - 0.05, 0.0), coll, holds='SM_Ladder_Fixed_3m', hang_from_ceiling=True)
    mm.socket('SOCKET_Veil', (0, 0, 0.06), coll, holds='SM_Trapdoor_Veil')
    return ob


def build_trapdoor_veil(coll):
    A = HATCH
    bm = bmesh.new()
    mm.add_box(bm, (-A / 2, -A / 2, -0.004), (A / 2, A / 2, 0.004), VEIL, skip=('-x', '+x', '-y', '+y', '-z'))
    return finish('SM_Trapdoor_Veil', bm, coll)


def modules():
    return [
        ('SM_PortalCurtain_Rod', build_curtain_rod),
        ('SM_PortalCurtain_L', lambda c: build_curtain_half('SM_PortalCurtain_L', 'L', c)),
        ('SM_PortalCurtain_R', lambda c: build_curtain_half('SM_PortalCurtain_R', 'R', c)),
        ('SM_Trapdoor_Leaf', build_trapdoor_leaf),
        ('SM_Trapdoor_Floor', build_trapdoor_floor),
        ('SM_Trapdoor_Ceiling', build_trapdoor_ceiling),
        ('SM_Trapdoor_Veil', build_trapdoor_veil),
        ('SM_Trapdoor_Shaft', build_trapdoor_shaft),
    ]


def names():
    return [n for n, _ in modules()]


def main(save_blend=True):
    mm.reset_scene()
    root = mm.collection('PortalClasses')
    out = {}
    for name, fn in modules():
        ob = fn(mm.collection(name, root))
        out[name] = {'tris': mm.tri_count(ob), 'dims': [round(d, 2) for d in ob.dimensions]}
    if save_blend:
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_portal_classes.blend'))
    return out
