# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""THE REACTION MASS ROOM'S PIECES: worn brutalist, Republic-era sci-fi (the approved concepts, no holograms).

  SM_RM_Bookcase           a chapter case: the kit's standard bay (1.0 x 0.36 m, its rows, sockets and colliders as they
                           are, so it shelves like any case), in gunmetal with a dark back, a cyan strip along its plinth
                           and a lit amber plaque on its cornice
  SM_RM_PortraitFrame      a gunmetal frame with chamfered corners and a lamp hood over it; the canvas (1.2 x 1.64 m, the
                           kit frame's proportions doubled) is its own part, UV'd onto the whole picture
  SM_RM_Pedestal           the hub's low dark octagon, its reading top at 1.12 m (SOCKET_Top): a red band, a cyan glow
                           at its foot
  SM_RM_WallRib            an angled buttress against a wall, 6 m: concrete faces, a red stripe, a vertical amber lamp,
                           cyan strips up its front edges
  SM_RM_LightBar           a 2 m ceiling light bar, cold white in a gunmetal housing
  SM_RM_RingLight          the hub's ring of light, 4 m across, hung under the ceiling
  SM_RM_Wall_Portal_P1_4m  the room's way in: a 4 x 6 m wall with the P1 opening (as SM_Wall_Portal_P1_4m) in a chamfered
                           gunmetal surround, a red stripe and cyan jamb strips
  SM_RM_PortalDoor_Leaf_L/R  its two leaves (the kit leaves' size and hinge origins), panelled steel

Colours are flat; the room's restyle (RM_* materials) may swap the tiled ones. Origins as the kit pieces they stand in for.
  blender -b --factory-startup -P build_reaction_mass.py -- [--export]"""
import math
import os
import sys

import bmesh
import bpy
from mathutils import Vector

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mm_common as mm          # noqa: E402
import build_bookcase as bkc    # noqa: E402

GUN, CONC, DARK, RED, AMBER, CYAN, WHITE, CANVAS = range(8)


def materials():
    return [mm.flat_material('rm_gunmetal', mm.srgb_to_linear('#3B3E42'), rough=0.42, metal=0.75),
            mm.flat_material('rm_concrete', mm.srgb_to_linear('#B8B3A8'), rough=0.88),
            mm.flat_material('rm_dark', mm.srgb_to_linear('#18191B'), rough=0.6, metal=0.3),
            mm.flat_material('rm_red', mm.srgb_to_linear('#8E1F1A'), rough=0.55),
            mm.flat_material('rm_amber', mm.srgb_to_linear('#2A1A08'), emission=mm.srgb_to_linear('#FFB347'), strength=6.0),
            mm.flat_material('rm_cyan', mm.srgb_to_linear('#061A20'), emission=mm.srgb_to_linear('#5FE3FF'), strength=5.0),
            mm.flat_material('rm_white', mm.srgb_to_linear('#1C2026'), emission=mm.srgb_to_linear('#DDEBFF'), strength=8.0),
            mm.flat_material('rm_canvas', mm.srgb_to_linear('#2B2622'), rough=0.6)]


def finish(name, bm, coll, smooth_angle=30):
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-5)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    ob = mm.new_object(name, bm, coll, materials())
    mm.box_uv(ob)
    with bpy.context.temp_override(object=ob, active_object=ob, selected_objects=[ob], selected_editable_objects=[ob]):
        bpy.ops.object.shade_smooth_by_angle(angle=math.radians(smooth_angle))
    return ob


def hull(bm, pts, mat):
    res = bmesh.ops.convex_hull(bm, input=[bm.verts.new(Vector(p)) for p in pts])
    for f in [g for g in res['geom'] if isinstance(g, bmesh.types.BMFace)]:
        f.material_index = mat


def box(bm, lo, hi, mat, skip=()):
    mm.add_box(bm, lo, hi, mat, skip=skip)


# ------------------------------------------------------------------ the chapter case --
def bookcase(coll):
    """The kit bay rebuilt as it is (its rows, sockets, colliders), then dressed: every face gunmetal, the back's room
    face dark, a cyan strip along the plinth, an amber plaque on the cornice. Nothing in the rows' space changes."""
    sp = mm.spec()['bookcase']
    D, bt, Hc, ch = sp['variants']['standard']['depth'], sp['back_thickness'], sp['carcass_height'], sp['cornice_height']
    ob = bkc.build_bay('standard', coll)
    for o in list(coll.objects):                         # the case's own names
        o.name = o.name.replace('Bookcase_Standard', 'RM_Bookcase')
    ob.name = ob.data.name = 'SM_RM_Bookcase'
    me = ob.data
    me.materials.clear()
    for m in materials():
        me.materials.append(m)
    bm = bmesh.new(); bm.from_mesh(me)
    for f in bm.faces:
        c = f.calc_center_median()
        f.material_index = DARK if (abs(c.y + bt) < 0.002 and f.normal.y < -0.5) else GUN
    ix = sp['inner_width'] / 2
    box(bm, (-ix, -D - 0.012, 0.025), (ix, -D - 0.002, 0.045), CYAN)                         # the plinth's strip
    box(bm, (-0.22, -D - 0.045, Hc + 0.045), (0.22, -D - 0.030, Hc + ch - 0.012), AMBER)      # the plaque, on the cornice
    box(bm, (-0.24, -D - 0.040, Hc + 0.040), (0.24, -D - 0.031, Hc + ch - 0.006), GUN)        # its rim
    bm.to_mesh(me); bm.free()
    mm.box_uv(ob)
    return ob


# ------------------------------------------------------------------ the portrait frame --
def portrait_frame(coll):
    """Hangs on a wall at +Y; origin bottom centre (as SM_PortraitFrame)."""
    cw, chh, f = 1.2, 1.64, 0.12
    W, H = cw + 2 * f, chh + 2 * f
    bm = bmesh.new()
    k = 0.10                                              # the chamfer of its corners
    outer = [(-W / 2 + k, 0), (W / 2 - k, 0), (W / 2, k), (W / 2, H - k), (W / 2 - k, H), (-W / 2 + k, H), (-W / 2, H - k), (-W / 2, k)]
    inner = [(-cw / 2, f), (cw / 2, f), (cw / 2, H - f), (-cw / 2, H - f)]
    # the frame: a ring of hulls between the chamfered outline and the canvas edge, 7 cm deep, its face bevelled in
    for a, b in zip(range(8), list(range(1, 8)) + [0]):
        (x0, z0), (x1, z1) = outer[a], outer[b]
        # nearest canvas corners to this outline edge
        def near(x, z):
            return min(inner, key=lambda p: (p[0] - x) ** 2 + (p[1] - z) ** 2)
        p0, p1 = near(x0, z0), near(x1, z1)
        pts = [(x0, 0, z0), (x1, 0, z1), (x0, -0.07, z0), (x1, -0.07, z1),
               (p0[0], 0, p0[1]), (p1[0], 0, p1[1]), (p0[0], -0.045, p0[1]), (p1[0], -0.045, p1[1])]
        hull(bm, pts, GUN)
    box(bm, (-cw / 2 - 0.02, -0.075, f - 0.02), (cw / 2 + 0.02, -0.068, f), RED)               # a red sill under the canvas
    box(bm, (-cw / 2, -0.03, f), (cw / 2, -0.02, H - f), CANVAS, skip=('+y', '-x', '+x', '-z', '+z'))
    # the lamp hood over it: an arm and a slot of light aimed down
    box(bm, (-0.03, -0.30, H + 0.05), (0.03, 0, H + 0.09), GUN)
    hull(bm, [(-0.35, -0.42, H + 0.02), (0.35, -0.42, H + 0.02), (-0.35, -0.24, H + 0.02), (0.35, -0.24, H + 0.02),
              (-0.33, -0.40, H + 0.11), (0.33, -0.40, H + 0.11), (-0.33, -0.26, H + 0.11), (0.33, -0.26, H + 0.11)], GUN)
    box(bm, (-0.30, -0.40, H + 0.012), (0.30, -0.26, H + 0.02), WHITE)
    ob = finish('SM_RM_PortraitFrame', bm, coll)
    me = ob.data                                          # the canvas: the whole picture
    bm2 = bmesh.new(); bm2.from_mesh(me)
    uv = bm2.loops.layers.uv.active
    for fc in bm2.faces:
        if fc.material_index == CANVAS:
            for lp in fc.loops:
                x, y, z = lp.vert.co
                lp[uv].uv = ((x + cw / 2) / cw, (z - f) / chh)
    bm2.to_mesh(me); bm2.free()
    mm.collider_box('COL_RM_PortraitFrame', (-W / 2, -0.075, 0), (W / 2, 0, H), coll)
    mm.socket('SOCKET_Light', (0, -0.33, H), coll, aims='down')
    return ob


# ------------------------------------------------------------------ the pedestal --
def pedestal(coll, top=1.12):
    """The hub's pedestal: a low dark octagon (1.6 m across its plinth), a column, a sloped reading top at 1.12 m.
    Origin: floor centre; its front (the reader's side) is -Y."""
    bm = bmesh.new()

    def octa(r, z0, z1, mat, r1=None):
        r1 = r if r1 is None else r1
        pts = []
        for i in range(8):
            a = math.pi / 8 + i * math.pi / 4
            pts += [(r * math.cos(a), r * math.sin(a), z0), (r1 * math.cos(a), r1 * math.sin(a), z1)]
        hull(bm, pts, mat)
    octa(0.80, 0.0, 0.06, DARK)
    octa(0.79, 0.06, 0.075, CYAN, 0.77)                   # the glow at its foot
    octa(0.74, 0.075, 0.22, DARK, 0.70)
    octa(0.46, 0.22, 0.90, DARK, 0.42)
    octa(0.465, 0.62, 0.70, RED)                          # the red band
    octa(0.56, 0.90, 0.96, GUN, 0.58)
    # the reading top: a slab sloped 12 degrees to the reader, its high edge at `top`
    s = math.tan(math.radians(12))
    d = 0.42
    lo_z = top - 2 * d * s
    hull(bm, [(-0.52, -d, lo_z), (0.52, -d, lo_z), (-0.52, d, top), (0.52, d, top),
              (-0.52, -d, 0.96), (0.52, -d, 0.96), (-0.52, d, 0.96), (0.52, d, 0.96)], GUN)
    hull(bm, [(-0.44, -d + 0.06, lo_z + 0.06 * 2 * s * 0.5 + 0.004), (0.44, -d + 0.06, lo_z + 0.06 * 2 * s * 0.5 + 0.004),
              (-0.44, d - 0.06, top - 0.06 * 2 * s * 0.5 + 0.004), (0.44, d - 0.06, top - 0.06 * 2 * s * 0.5 + 0.004),
              (-0.44, -d + 0.06, lo_z + 0.06 * 2 * s * 0.5 - 0.004), (0.44, -d + 0.06, lo_z + 0.06 * 2 * s * 0.5 - 0.004),
              (-0.44, d - 0.06, top - 0.06 * 2 * s * 0.5 - 0.004), (0.44, d - 0.06, top - 0.06 * 2 * s * 0.5 - 0.004)], AMBER)
    ob = finish('SM_RM_Pedestal', bm, coll)
    mm.collider_box('COL_RM_Pedestal_Plinth', (-0.80, -0.80, 0), (0.80, 0.80, 0.22), coll)
    mm.collider_box('COL_RM_Pedestal_Column', (-0.46, -0.46, 0.22), (0.46, 0.46, 0.96), coll)
    mm.collider_box('COL_RM_Pedestal_Top', (-0.52, -d, 0.96), (0.52, d, top), coll)
    mm.socket('SOCKET_Top', (0, 0, (top + lo_z) / 2 + 0.01), coll, slope_deg=12, holds='document')
    return ob


# ------------------------------------------------------------------ the wall rib --
def wall_rib(coll, H=6.0):
    """An angled buttress standing against a wall at +Y (its back on the wall), between two cases: 0.5 m along the
    wall, 0.42 m out at the floor, leaning back to 0.2 m out under the ceiling. Origin: floor, on the wall face."""
    bm = bmesh.new()
    w, d0, d1, zk = 0.25, 0.42, 0.20, 2.6                 # half width; depth at the foot, at the top; where it leans from
    hull(bm, [(sx * w, y, z) for sx in (-1, 1) for (y, z) in ((0, 0), (-d0, 0), (0, zk), (-d0, zk))], CONC)
    hull(bm, [(sx * w, y, z) for sx in (-1, 1) for (y, z) in ((0, zk), (-d0, zk), (0, H), (-d1, H))], CONC)
    box(bm, (-w - 0.004, -d0 - 0.004, 0.0), (w + 0.004, 0, 0.16), DARK)                     # a dark foot
    box(bm, (-w - 0.004, -d0 - 0.004, 1.00), (w + 0.004, 0, 1.18), RED)                     # the red stripe
    box(bm, (-0.045, -d0 - 0.035, 1.55), (0.045, -d0 + 0.001, 2.45), GUN)                   # the lamp's housing
    box(bm, (-0.030, -d0 - 0.042, 1.60), (0.030, -d0 - 0.034, 2.40), AMBER)                 # the amber lamp
    for sx in (-1, 1):                                                                       # cyan up both front edges
        e = sx * (w - 0.012)
        hull(bm, [(e + dx, y, z) for dx in (-0.008, 0.008) for (y, z) in ((-d0 - 0.006, 0.16), (-d0 + 0.006, 0.16),
                                                                         (-d0 - 0.006, zk), (-d0 + 0.006, zk))], CYAN)
        hull(bm, [(e + dx, y, z) for dx in (-0.008, 0.008) for (y, z) in ((-d0 - 0.006, zk), (-d0 + 0.006, zk),
                                                                         (-d1 - 0.006, H - 0.2), (-d1 + 0.006, H - 0.2))], CYAN)
    ob = finish('SM_RM_WallRib', bm, coll)
    mm.collider_box('COL_RM_WallRib', (-w, -d0, 0), (w, 0, zk), coll)
    return ob


# ------------------------------------------------------------------ the lights --
def light_bar(coll, L=2.0):
    """Hung flush under a ceiling: origin at its top centre, along X."""
    bm = bmesh.new()
    box(bm, (-L / 2, -0.08, -0.07), (L / 2, 0.08, 0), GUN)
    box(bm, (-L / 2 + 0.04, -0.055, -0.078), (L / 2 - 0.04, 0.055, -0.07), WHITE)
    for x in (-L / 2 + 0.25, L / 2 - 0.25):
        box(bm, (x - 0.03, -0.09, -0.075), (x + 0.03, 0.09, -0.06), DARK)
    ob = finish('SM_RM_LightBar', bm, coll)
    mm.socket('SOCKET_Light', (0, 0, -0.08), coll, aims='down')
    return ob


def ring_light(coll, R=2.0, n=48):
    """The hub's ring: under a ceiling, origin at its top centre."""
    bm = bmesh.new()
    for i in range(n):
        a0, a1 = 2 * math.pi * i / n, 2 * math.pi * (i + 1) / n
        for (r0, r1, z0, z1, m) in ((R - 0.09, R + 0.09, -0.08, 0.0, GUN), (R - 0.06, R + 0.06, -0.088, -0.08, WHITE)):
            hull(bm, [(r * math.cos(a), r * math.sin(a), z) for r in (r0, r1) for a in (a0, a1) for z in (z0, z1)], m)
    for i in range(4):                                     # its hangers
        a = math.pi / 4 + i * math.pi / 2
        box(bm, (R * math.cos(a) - 0.02, R * math.sin(a) - 0.02, -0.08), (R * math.cos(a) + 0.02, R * math.sin(a) + 0.02, 0.0), DARK)
    ob = finish('SM_RM_RingLight', bm, coll, smooth_angle=10)
    mm.socket('SOCKET_Light', (0, 0, -0.09), coll, aims='down')
    return ob


# ------------------------------------------------------------------ the way in --
def portal_wall(coll):
    """As SM_Wall_Portal_P1_4m: 4 x 6 m, 0.3 thick on its grid line, the P1 opening (2.4 x 3.4 m) at its middle; the room
    side is -Y. A chamfered gunmetal surround, a red stripe over it, cyan strips up its jambs. Solid behind the leaves
    (a portal has no other side)."""
    import build_architecture as ba
    o = ba.opening('P1')
    W, H, t = 4.0, 6.0, 0.3
    ow, oh = o['width'], o['height']
    bm = bmesh.new()
    y = -t / 2
    box(bm, (-W / 2, -t / 2, 0), (-ow / 2, t / 2, H), CONC)                                   # the wall round the opening
    box(bm, (ow / 2, -t / 2, 0), (W / 2, t / 2, H), CONC)
    box(bm, (-ow / 2, -t / 2, oh), (ow / 2, t / 2, H), CONC)
    box(bm, (-ow / 2, 0.02, 0), (ow / 2, t / 2, oh), DARK)                                    # solid behind the leaves
    k, s = 0.35, 0.22                                                                          # chamfer, surround width
    for sx in (-1, 1):                                                                         # the jambs
        hull(bm, [(sx * x, yy, z) for x in (ow / 2, ow / 2 + s) for yy in (y, y - 0.12) for z in (0, oh - k)], GUN)
        hull(bm, [(sx * x, yy, z) for (x, z) in ((ow / 2, oh - k), (ow / 2 + s, oh - k), (ow / 2 - k, oh), (ow / 2 - k + s * 0.6, oh + s))
                  for yy in (y, y - 0.12)], GUN)
        hull(bm, [(sx * x, yy, z) for x in (ow / 2 + s + 0.01, ow / 2 + s + 0.03) for yy in (y - 0.002, y - 0.02) for z in (0.1, oh - k)], CYAN)
    hull(bm, [(x, yy, z) for x in (-(ow / 2 - k), ow / 2 - k) for yy in (y, y - 0.12) for z in (oh, oh + s)], GUN)   # the head
    box(bm, (-ow / 2 - 0.4, y - 0.03, oh + s + 0.18), (ow / 2 + 0.4, y, oh + s + 0.34), RED)                          # the red stripe
    box(bm, (-0.3, y - 0.05, oh + s + 0.45), (0.3, y - 0.03, oh + s + 0.62), AMBER)                                   # a lit plate for its name
    ob = finish('SM_RM_Wall_Portal_P1_4m', bm, coll)
    mm.collider_box('COL_RM_Wall_Portal_P1_4m_L', (-W / 2, -t / 2, 0), (-ow / 2, t / 2, H), coll)
    mm.collider_box('COL_RM_Wall_Portal_P1_4m_R', (ow / 2, -t / 2, 0), (W / 2, t / 2, H), coll)
    mm.collider_box('COL_RM_Wall_Portal_P1_4m_Head', (-ow / 2, -t / 2, oh), (ow / 2, t / 2, H), coll)
    mm.collider_box('COL_RM_Wall_Portal_P1_4m_Back', (-ow / 2, 0.02, 0), (ow / 2, t / 2, oh), coll)
    mm.socket('SOCKET_Doorway_P1', (0, 0, 0), coll, opening='P1', width=ow, height=oh, wall_thickness=t)
    return ob


def portal_leaf(coll, hand):
    """As SM_PortalDoor_Leaf_<hand>: 1.19 x 3.39 x 0.14 m; origin at the hinge foot (L: the leaf runs +X, R: -X)."""
    W, H, T = 1.19, 3.39, 0.10
    sx = 1 if hand == 'L' else -1
    bm = bmesh.new()

    def bx(x0, x1, y0, y1, z0, z1, m):
        a, b = sorted((sx * x0, sx * x1))
        box(bm, (a, y0, z0), (b, y1, z1), m)
    bx(0, W, -0.04, T - 0.04, 0, H, GUN)
    for z0, z1 in ((0.25, 1.45), (1.65, 3.15)):                                               # two sunk panels
        bx(0.12, W - 0.12, -0.046, -0.04, z0, z1, DARK)
    bx(0.12, W - 0.12, -0.05, -0.04, 1.50, 1.60, RED)                                          # a red band
    bx(W - 0.06, W - 0.015, -0.052, -0.04, 0.3, H - 0.3, CYAN)                                 # cyan where the leaves meet
    ob = finish(f'SM_RM_PortalDoor_Leaf_{hand}', bm, coll)
    a, b = sorted((0.0, sx * W))
    mm.collider_box(f'COL_RM_PortalDoor_Leaf_{hand}', (a, -0.04, 0), (b, T - 0.04, H), coll)
    return ob


PIECES = (('SM_RM_Bookcase', bookcase), ('SM_RM_PortraitFrame', portrait_frame), ('SM_RM_Pedestal', pedestal),
          ('SM_RM_WallRib', wall_rib), ('SM_RM_LightBar', light_bar), ('SM_RM_RingLight', ring_light),
          ('SM_RM_Wall_Portal_P1_4m', portal_wall), ('SM_RM_PortalDoor_Leaf_L', lambda c: portal_leaf(c, 'L')),
          ('SM_RM_PortalDoor_Leaf_R', lambda c: portal_leaf(c, 'R')))


def main(only=None):
    mm.reset_scene()
    root = mm.collection('ReactionMass')
    out = {}
    for name, fn in PIECES:
        if only and name not in only:
            continue
        ob = fn(mm.collection(name, root))
        out[name] = {'tris': mm.tri_count(ob), 'dims': [round(d, 3) for d in ob.dimensions]}
    return out


if __name__ == '__main__':
    a = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    names = [x for x in a if x.startswith('SM_')]
    res = main(names or None)
    print('RM_BUILT', res, flush=True)
    if '--export' in a:
        mm.export_tiled(list(res))
        print('RM_EXPORTED', flush=True)
