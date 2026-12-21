# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""THE REACTION MASS ROOM'S PIECES: worn brutalist, Republic-era sci-fi (the approved concepts, no holograms).

  SM_RM_Bookcase           a chapter case after the concepts' shelving: dark metal, heavy uprights, deep shelves with
                           metal lips, a header with the lit chapter plaque, cyan at its base and up its front edges; the
                           kit bay's footprint, rows, sockets and colliders (it shelves like any case), empty
  SM_RM_PortraitFrame      a wing's end portrait, 1.8 x 2.4 m: a heavy chamfered gunmetal frame, a lamp hood over it, the
                           3:4 canvas (1.5 x 2.0) its -1 part
  SM_RM_Pedestal           the hub's low dark octagon for SM_Lectern, its reading top at 1.12 m (SOCKET_Top)
  SM_RM_WallRib            a lit pilaster against a 4 m wall module: 0.3 m wide, 6 m, angled, a red stripe, a vertical
                           amber lamp, cyan up its front edges
  SM_RM_LightBar(_4m)      a 2 m (4 m) ceiling light bar, cold white in a gunmetal housing
  SM_RM_RingLight          the hub's ring of light, 4 m across, hung under the ceiling
  SM_RM_Door_D1            the alcove's door leaf, as SM_Door_D1: steel, sunk panels, a red band, a lit pull

Worn metal and concrete: rm_gunmetal and rm_concrete (art/tools/rm_textures.py: chipped paint, grime, rust streaks).
Origins as the kit pieces they stand in for.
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

GUN, CONC, DARK, RED, AMBER, CYAN, WHITE, CANVAS, PLAQUE = range(9)


def materials():
    return [mm.tiling_material('rm_gunmetal'), mm.tiling_material('rm_concrete'),
            mm.flat_material('rm_dark', mm.srgb_to_linear('#18191B'), rough=0.6, metal=0.3),
            mm.flat_material('rm_red', mm.srgb_to_linear('#8E1F1A'), rough=0.55),
            # the lights dim and dirty behind grime, not clean neon (the author's ruling on the first samples)
            mm.flat_material('rm_amber', mm.srgb_to_linear('#2A1A08'), emission=mm.srgb_to_linear('#C8822F'), strength=1.6),
            mm.flat_material('rm_cyan', mm.srgb_to_linear('#061A20'), emission=mm.srgb_to_linear('#3E9AA8'), strength=0.7),
            mm.flat_material('rm_white', mm.srgb_to_linear('#1C2026'), emission=mm.srgb_to_linear('#C8D4E0'), strength=3.5),
            mm.flat_material('rm_canvas', mm.srgb_to_linear('#2B2622'), rough=0.6),
            # a chapter plaque: the amber lamps' glow, its own part so each case takes its chapter's image (RM_Plaque_*)
            mm.flat_material('rm_plaque', mm.srgb_to_linear('#2A1A08'), emission=mm.srgb_to_linear('#C8822F'), strength=1.6)]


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
    """After the concepts' shelving (3 to 6): a tall dark metal case, heavy uprights, deep shelves with metal lips, a
    header with the lit chapter plaque, a cyan strip along its base and up its front edges. The kit bay's footprint
    (1.0 x 0.36 m), its six rows (q q o o o o) at their heights, its SOCKET_Row sockets and colliders are the kit's own
    (build_bookcase.build_bay), so swapping the mesh moves no slot; nothing stands in the rows' space. Empty: the books
    are real items. The plaque's face (0.62 x 0.13 m, amber) is where the chapter's name goes, as a decal."""
    sp = mm.spec()['bookcase']
    D, bt, Hc, ch = sp['variants']['standard']['depth'], sp['back_thickness'], sp['carcass_height'], sp['cornice_height']
    st, sh, pl, ix = sp['side_thickness'], sp['shelf_thickness'], sp['plinth_height'], sp['inner_width'] / 2
    ob = bkc.build_bay('standard', coll)                 # for its colliders and sockets; its mesh is made again below
    for o in list(coll.objects):
        o.name = o.name.replace('Bookcase_Standard', 'RM_Bookcase')
    hx = 0.499
    bm = bmesh.new()
    for sx in (-1, 1):                                    # the uprights: the side board, a heavy post proud at the front
        x0, x1 = sorted((sx * hx, sx * (hx - st)))
        box(bm, (x0, -D, 0), (x1, 0, Hc), GUN)
        p0, p1 = sorted((sx * hx, sx * (hx - 0.03)))
        hull(bm, [(p0, -D, 0), (p1, -D, 0), (p0, -D - 0.045, 0), (p1, -D - 0.03, 0),
                  (p0, -D, Hc + 0.36), (p1, -D, Hc + 0.36), (p0, -D - 0.045, Hc + 0.36), (p1, -D - 0.03, Hc + 0.36)], GUN)
        c0, c1 = sorted((sx * (hx - 0.032), sx * (hx - 0.04)))      # a cyan line up the post's inner edge
        box(bm, (c0, -D - 0.036, pl), (c1, -D - 0.028, Hc - 0.05), CYAN)
    box(bm, (-ix, -bt, pl), (ix, 0, Hc), DARK)            # the back
    box(bm, (-ix, -D + 0.01, 0), (ix, -D + 0.035, pl), DARK)   # the kick
    box(bm, (-ix, -D - 0.004, 0.03), (ix, -D + 0.01, 0.05), CYAN)   # the base strip
    z = pl
    for row in sp['variants']['standard']['rows'] + [None]:
        box(bm, (-ix, -D, z), (ix, -bt, z + sh), GUN)                         # the shelf
        box(bm, (-ix, -D - 0.012, z + sh - 0.045), (ix, -D, z + sh), GUN)     # its metal lip (under the shelf's top)
        if row is None:
            break
        z += sh + row['clear']
    # the header over the rows: the frame closes over them and carries the plaque
    box(bm, (-hx, -D - 0.03, Hc), (hx, 0, Hc + 0.36), GUN)
    box(bm, (-hx + 0.02, -D - 0.05, Hc + 0.30), (hx - 0.02, -D - 0.03, Hc + 0.36), GUN)     # a cap
    box(bm, (-0.33, -D - 0.042, Hc + 0.095), (0.33, -D - 0.03, Hc + 0.255), DARK)          # the plaque's bezel
    box(bm, (-0.31, -D - 0.046, Hc + 0.11), (0.31, -D - 0.042, Hc + 0.24), PLAQUE)          # the plaque (its own part)
    me = ob.data
    me.materials.clear()
    for m in materials():
        me.materials.append(m)
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-5)
    bm.to_mesh(me); bm.free()
    ob.name = me.name = 'SM_RM_Bookcase'
    mm.box_uv(ob)
    bm2 = bmesh.new(); bm2.from_mesh(me)                  # the plaque's face: UV 0-1 over it, for its chapter's image
    uv = bm2.loops.layers.uv.active
    for fc in bm2.faces:
        if fc.material_index == PLAQUE:
            for lp in fc.loops:
                x, y, z = lp.vert.co
                lp[uv].uv = ((x + 0.31) / 0.62, (z - Hc - 0.11) / 0.13)
    bm2.to_mesh(me); bm2.free()
    mm.collider_box('COL_RM_Bookcase_Header', (-hx, -D - 0.03, Hc), (hx, 0, Hc + 0.36), coll)
    return ob


# ------------------------------------------------------------------ the portrait frame --
def portrait_frame(coll):
    """The portrait at a wing's end, filling it as the concepts' do: 1.80 x 2.40 m, hangs on a wall at +Y, origin bottom
    centre. A heavy chamfered gunmetal frame; the canvas (1.50 x 2.00 m, 3:4) is the -1 part, UV 0-1 over it, for the
    per-character RM_Portrait_<Name> materials."""
    W, H, cw, chh = 1.80, 2.40, 1.50, 2.00
    fx, fz = (W - cw) / 2, (H - chh) / 2
    bm = bmesh.new()
    k = 0.12
    outer = [(-W / 2 + k, 0), (W / 2 - k, 0), (W / 2, k), (W / 2, H - k), (W / 2 - k, H), (-W / 2 + k, H), (-W / 2, H - k), (-W / 2, k)]
    inner = [(-cw / 2, fz), (cw / 2, fz), (cw / 2, H - fz), (-cw / 2, H - fz)]

    def near(x, z):
        return min(inner, key=lambda p: (p[0] - x) ** 2 + (p[1] - z) ** 2)
    for a_, b_ in zip(range(8), list(range(1, 8)) + [0]):
        (x0, z0), (x1, z1) = outer[a_], outer[b_]
        p0, p1 = near(x0, z0), near(x1, z1)
        hull(bm, [(x0, 0, z0), (x1, 0, z1), (x0, -0.12, z0), (x1, -0.12, z1),
                  (p0[0], 0, p0[1]), (p1[0], 0, p1[1]), (p0[0], -0.08, p0[1]), (p1[0], -0.08, p1[1])], GUN)
    for sx in (-1, 1):                                    # bolts along it
        for z in (0.07, H - 0.07):
            for x in (0.25, 0.6):
                box(bm, (sx * x - 0.02, -0.13, z - 0.02), (sx * x + 0.02, -0.118, z + 0.02), GUN)
        for z in (0.6, 1.2, 1.8):
            box(bm, (sx * (W / 2 - 0.07) - 0.02, -0.13, z - 0.02), (sx * (W / 2 - 0.07) + 0.02, -0.118, z + 0.02), GUN)
    # the lamp hood over it, on an arm (its light is the room's spot)
    box(bm, (-0.04, -0.55, H + 0.10), (0.04, 0, H + 0.16), GUN)
    hull(bm, [(-0.45, -0.70, H + 0.04), (0.45, -0.70, H + 0.04), (-0.45, -0.42, H + 0.04), (0.45, -0.42, H + 0.04),
              (-0.42, -0.67, H + 0.20), (0.42, -0.67, H + 0.20), (-0.42, -0.45, H + 0.20), (0.42, -0.45, H + 0.20)], GUN)
    box(bm, (-cw / 2, -0.05, fz), (cw / 2, -0.04, H - fz), CANVAS, skip=('+y', '-x', '+x', '-z', '+z'))
    ob = finish('SM_RM_PortraitFrame', bm, coll)
    me = ob.data
    bm2 = bmesh.new(); bm2.from_mesh(me)
    uv = bm2.loops.layers.uv.active
    for fc in bm2.faces:
        if fc.material_index == CANVAS:
            for lp in fc.loops:
                x, y, z = lp.vert.co
                lp[uv].uv = ((x + cw / 2) / cw, (z - fz) / chh)
    bm2.to_mesh(me); bm2.free()
    mm.collider_box('COL_RM_PortraitFrame', (-W / 2, -0.13, 0), (W / 2, 0, H), coll)
    mm.socket('SOCKET_Light', (0, -0.56, H + 0.04), coll, aims='down')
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
    """An angled buttress (a lit pilaster) standing against a wall at +Y, between two cases: 0.3 m along the wall,
    0.36 m out at the floor, leaning back to 0.18 m out under the ceiling. Origin: floor, on the wall face."""
    bm = bmesh.new()
    w, d0, d1, zk = 0.15, 0.36, 0.18, 2.6                 # half width; depth at the foot, at the top; where it leans from
    hull(bm, [(sx * w, y, z) for sx in (-1, 1) for (y, z) in ((0, 0), (-d0, 0), (0, zk), (-d0, zk))], CONC)
    hull(bm, [(sx * w, y, z) for sx in (-1, 1) for (y, z) in ((0, zk), (-d0, zk), (0, H), (-d1, H))], CONC)
    box(bm, (-w - 0.004, -d0 - 0.004, 0.0), (w + 0.004, 0, 0.16), DARK)                     # a dark foot
    box(bm, (-w - 0.004, -d0 - 0.004, 1.00), (w + 0.004, 0, 1.18), RED)                     # the red stripe
    box(bm, (-0.04, -d0 - 0.035, 1.55), (0.04, -d0 + 0.001, 2.45), GUN)                   # the lamp's housing
    box(bm, (-0.026, -d0 - 0.042, 1.60), (0.026, -d0 - 0.034, 2.40), AMBER)                 # the amber lamp
    for sx in (-1, 1):                                                                       # cyan up both front edges
        e = sx * (w - 0.010)
        hull(bm, [(e + dx, y, z) for dx in (-0.008, 0.008) for (y, z) in ((-d0 - 0.006, 0.16), (-d0 + 0.006, 0.16),
                                                                         (-d0 - 0.006, zk), (-d0 + 0.006, zk))], CYAN)
        hull(bm, [(e + dx, y, z) for dx in (-0.008, 0.008) for (y, z) in ((-d0 - 0.006, zk), (-d0 + 0.006, zk),
                                                                         (-d1 - 0.006, H - 0.2), (-d1 + 0.006, H - 0.2))], CYAN)
    ob = finish('SM_RM_WallRib', bm, coll)
    mm.collider_box('COL_RM_WallRib', (-w, -d0, 0), (w, 0, zk), coll)
    return ob


# ------------------------------------------------------------------ the lights --
def light_bar(coll, L=2.0, name='SM_RM_LightBar'):
    """Hung flush under a ceiling: origin at its top centre, along X."""
    bm = bmesh.new()
    box(bm, (-L / 2, -0.08, -0.07), (L / 2, 0.08, 0), GUN)
    box(bm, (-L / 2 + 0.04, -0.055, -0.078), (L / 2 - 0.04, 0.055, -0.07), WHITE)
    for x in (-L / 2 + 0.25, L / 2 - 0.25):
        box(bm, (x - 0.03, -0.09, -0.075), (x + 0.03, 0.09, -0.06), DARK)
    ob = finish(name, bm, coll)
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


# ------------------------------------------------------------------ the alcove's door --
def door_leaf(coll):
    """As SM_Door_D1: 1.19 x 2.39 m, 6 cm thick, origin at the hinge edge's foot, closing along +X; SOCKET_Hinge."""
    import build_architecture as ba
    o = ba.opening('D1')
    w, h, th = o['width'] - 0.01, o['height'] - 0.01, 0.06
    bm = bmesh.new()
    box(bm, (0, -th / 2, 0), (w, th / 2, h), GUN)
    for sy in (-1, 1):                                    # both faces: two sunk panels, a red band, a cyan pull
        y0, y1 = sorted((sy * th / 2, sy * (th / 2 + 0.006)))
        box(bm, (0.12, y0, 0.18), (w - 0.12, y1, 1.0), DARK)
        box(bm, (0.12, y0, 1.22), (w - 0.12, y1, h - 0.18), DARK)
        y0, y1 = sorted((sy * th / 2, sy * (th / 2 + 0.008)))
        box(bm, (0.08, y0, 1.06), (w - 0.08, y1, 1.16), RED)
        y0, y1 = sorted((sy * th / 2, sy * (th / 2 + 0.03)))
        box(bm, (w - 0.11, y0, 0.85), (w - 0.07, y1, 1.35), GUN)
        y0, y1 = sorted((sy * (th / 2 + 0.03), sy * (th / 2 + 0.034)))
        box(bm, (w - 0.10, y0, 0.88), (w - 0.08, y1, 1.32), CYAN)
    ob = finish('SM_RM_Door_D1', bm, coll)
    mm.collider_box('COL_RM_Door_D1', (0, -th / 2, 0), (w, th / 2, h), coll)
    mm.socket('SOCKET_Hinge', (0, 0, 0), coll, axis='z', opening='D1', swing_deg=100)
    return ob


PIECES = (('SM_RM_Bookcase', bookcase), ('SM_RM_PortraitFrame', portrait_frame), ('SM_RM_Pedestal', pedestal),
          ('SM_RM_WallRib', wall_rib), ('SM_RM_LightBar', light_bar),
          ('SM_RM_LightBar_4m', lambda c: light_bar(c, 4.0, 'SM_RM_LightBar_4m')), ('SM_RM_RingLight', ring_light),
          ('SM_RM_Door_D1', door_leaf))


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
