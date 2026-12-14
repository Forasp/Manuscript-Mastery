# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Props for rooms 23-31 that game core plays with stand-ins (game-core-rooms-23-31.md,
744be59 / 930ed74: tools/rooms_act4.py, rooms_act5.py), and the hand pump room 17 hands on.
Same conventions as build_props_17_22.py: origin at the base centre, front toward -Y,
metres; small things baked at 512.

Automaton Workshop  SM_HandPump (Mekhitar's carryable pitcher pump: the item that goes in
                    the Cellar's housing; SOCKET_Handle, SOCKET_Prime)
Cellar Archive      SM_PumpHousing (the sump's empty iron housing on its stone kerb, a post
                    with the notice clip; SOCKET_Pump, SOCKET_Ledge, SOCKET_Card),
                    SM_WaterCan, SM_Crowbar, SM_FloodWater_4m (black standing water, no
                    collider), Tull's tea chests SM_TeaChest_117 / _112 / _140 / _203 (the
                    number stencilled on two faces), SM_TeaChest_117_Open and SM_TeaChest_Lid
                    (the prised state)
Tablet Vault        the First Keeper's cords SM_Cord_Straw / _Ochre / _Rust / _Green (the
                    last still being tied: shorter, a loose end)
Ash Stack           SM_SaltScoop (a tin scoop heaped with salt)
Returns             SM_LedgerStand (the plain sloped desk; SOCKET_Ledger), SM_TeaTray,
                    SM_Teapot (brown, cold), SM_Mug (enamel), SM_Cup (clean china)
Lodestone Stack     SM_LiveChain (the chain before it is struck dead: SM_DeadChain's links
                    with a cold blue sheen), SM_LodestoneNeedle (the 3 m iron needle on its
                    compass rose; SOCKET_Pivot)
Returns             SM_RuledLines_8m (the faint ruled lines in the air, with a red margin rule)
Chapel of Rites     SM_TuningFork

    import build_props_23_31 as p; p.main(); p.bake_export_all()
"""
import math
import os

import bmesh
import bpy
from mathutils import Matrix, Vector

import mm_common as mm
import container_colliders
import build_architecture as ba
import build_bigrooms as bb

PLASTER, WOOD, OAK, STONE, MARBLE, BRASS, IRON, GLASS = range(8)
(GALV, CASTIRON, PLY, TIN, WATER, BETTY, ENAMEL, ENAMEL_RIM, CHINA, SALT, C_STRAW, C_OCHRE, C_RUST, C_GREEN,
 LIVE, TRAYPAINT, GILT, CH117, CH112, CH140, CH203, PLYDARK) = range(8, 30)
STEEL, NEEDLE_BLUE, RULE_BLUE, RULE_RED = range(30, 34)
TEX = os.path.join(mm.ART, 'textures', 'props')
CHESTS = {'117': CH117, '112': CH112, '140': CH140, '203': CH203}
CORD = {'Straw': C_STRAW, 'Ochre': C_OCHRE, 'Rust': C_RUST, 'Green': C_GREEN}


def img_material(key, file, rough=0.6, metal=0.0):
    k = f'MM_{key}'
    if k in bpy.data.materials:
        return bpy.data.materials[k]
    m = bpy.data.materials.new(k)
    m.use_nodes = True
    nt = m.node_tree
    n = nt.nodes.new('ShaderNodeTexImage')
    n.image = bpy.data.images.load(os.path.join(TEX, file), check_existing=True)
    uv = nt.nodes.new('ShaderNodeUVMap'); uv.uv_map = 'UVMap'
    nt.links.new(uv.outputs['UV'], n.inputs['Vector'])
    b = nt.nodes['Principled BSDF']
    nt.links.new(n.outputs['Color'], b.inputs['Base Color'])
    b.inputs['Roughness'].default_value = rough
    b.inputs['Metallic'].default_value = metal
    m['mm_tile_m'] = 1.0
    return m


def materials():
    f = lambda n, c, r=0.6, me=0.0, **k: mm.flat_material(n, mm.srgb_to_linear(c), rough=r, metal=me, **k)
    return ba.materials() + [
        f('galvanised', '#9AA0A2', 0.45, 0.8), f('cast_iron', '#34312E', 0.65, 0.6), f('plywood', '#C49A62', 0.85),
        f('tin_edge', '#8E9090', 0.4, 0.8), f('water_black', '#0B1218', 0.04), f('glaze_brownbetty', '#5A2E18', 0.15),
        f('enamel_cream', '#ECE6D6', 0.3), f('enamel_rim', '#24406E', 0.3), f('china_white', '#F4F2EC', 0.18),
        f('salt', '#F2F0EA', 0.9), f('cord_straw', '#D9C27A', 0.9), f('cord_ochre', '#C08A2E', 0.9),
        f('cord_rust', '#9A4A26', 0.9), f('cord_green', '#3E7A44', 0.9),
        f('iron_live', '#34384A', 0.35, 0.85, emission=mm.srgb_to_linear('#1C2438'), strength=0.08),
        f('tray_green', '#2E3B2C', 0.55, 0.1), f('gilt', '#C9A15A', 0.3, 0.9),
        img_material('p2331_teachest_117', 'p2331_teachest_117.png', 0.85),
        img_material('p2331_teachest_112', 'p2331_teachest_112.png', 0.85),
        img_material('p2331_teachest_140', 'p2331_teachest_140.png', 0.85),
        img_material('p2331_teachest_203', 'p2331_teachest_203.png', 0.85),
        f('plywood_dark', '#8A6A44', 0.9), f('steel_bright', '#B9BEC2', 0.25, 0.9), f('iron_blued', '#2C3A5C', 0.3, 0.8),
        f('rule_blue', '#8FA6C0', 0.9, emission=mm.srgb_to_linear('#2C3440'), strength=0.12),   # the bake ships emission x4: the colour sets the glow
        f('rule_red', '#B0605A', 0.9, emission=mm.srgb_to_linear('#3A201E'), strength=0.1)]


def finish(name, bm, coll, smooth_angle=40, planar=()):
    """planar: (slot, (axis_u, axis_v)) pairs whose faces get a 0..1 UV over the piece."""
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-6)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    ob = mm.new_object(name, bm, coll, materials())
    mm.box_uv(ob, grain={WOOD: 'long', OAK: 'long'})
    me = ob.data
    uvl = me.uv_layers['UVMap']
    for slot, (au, av) in planar:
        vs = [me.vertices[i].co for p in me.polygons if p.material_index == slot for i in p.vertices]
        if not vs:
            continue
        lo = [min(v[k] for v in vs) for k in range(3)]
        hi = [max(v[k] for v in vs) for k in range(3)]
        for p in me.polygons:
            if p.material_index != slot:
                continue
            flip = p.normal[1] > 0 if au == 0 else False                    # the back face reads the right way round
            for li in p.loop_indices:
                v = me.vertices[me.loops[li].vertex_index].co
                u = (v[au] - lo[au]) / max(1e-6, hi[au] - lo[au])
                uvl.data[li].uv = (1 - u if flip else u, (v[av] - lo[av]) / max(1e-6, hi[av] - lo[av]))
    with bpy.context.temp_override(object=ob, active_object=ob, selected_objects=[ob], selected_editable_objects=[ob]):
        bpy.ops.object.shade_smooth_by_angle(angle=math.radians(smooth_angle))
    return ob


def lathe_at(bm, prof, seg, mat, at, rot=None):
    before = set(bm.verts)
    mm.add_lathe(bm, prof, seg, mat)
    bb.xf(bm, before, Matrix.Translation(at) @ (rot or Matrix()))


def tube(bm, pts, r, mat, seg=8):
    for a, b in zip(pts, pts[1:]):
        mm.add_cylinder_between(bm, a, b, r, seg, mat)


def arc(c, r, a0, a1, n, plane='xz'):
    out = []
    for k in range(n + 1):
        a = math.radians(a0 + (a1 - a0) * k / n)
        if plane == 'xz':
            out.append(Vector((c[0] + r * math.cos(a), c[1], c[2] + r * math.sin(a))))
        else:
            out.append(Vector((c[0] + r * math.cos(a), c[1] + r * math.sin(a), c[2])))
    return out


# ------------------------------------------------------------- the pump --
def build_hand_pump(coll):
    """Mekhitar's hand pump, small enough to carry: a cast-iron pitcher pump on a round flange,
    the spout toward -Y, the handle lever up and back. Origin at the flange's foot; 0.55 m."""
    bm = bmesh.new()
    lathe_at(bm, [(0.001, 0.0), (0.12, 0.0), (0.12, 0.025), (0.075, 0.035), (0.07, 0.06), (0.07, 0.3), (0.08, 0.31),
                  (0.08, 0.34), (0.05, 0.36), (0.001, 0.37)], 16, CASTIRON, (0, 0, 0))
    mm.add_cylinder_between(bm, (0, -0.06, 0.24), (0, -0.2, 0.22), 0.025, 10, CASTIRON)            # the spout
    mm.add_cylinder_between(bm, (0, -0.2, 0.22), (0, -0.215, 0.18), 0.024, 10, CASTIRON)
    tube(bm, [Vector((0, 0.03, 0.36)), Vector((0, 0.07, 0.42))], 0.012, IRON)                         # the pivot ears
    tube(bm, [Vector((0, 0.0, 0.37)), Vector((0, 0.12, 0.47)), Vector((0, 0.34, 0.52))], 0.014, CASTIRON)   # the lever
    lathe_at(bm, [(0.001, 0.0), (0.02, 0.0), (0.02, 0.09), (0.001, 0.09)], 8, OAK, (0, 0.34, 0.52),
             Matrix.Rotation(math.radians(-80), 4, 'X'))                                               # its grip
    ob = finish('SM_HandPump', bm, coll)
    mm.collider_box('COL_HandPump', (-0.12, -0.22, 0), (0.12, 0.44, 0.55), coll)
    mm.socket('SOCKET_Handle', (0, 0.38, 0.53), coll, use='pump-handle', note='work the handle')
    mm.socket('SOCKET_Prime', (0, 0, 0.37), coll, holds='a can of water', note='prime it with one can')
    mm.socket('SOCKET_Grip', (0, 0.0, 0.3), coll, held=True)
    return ob


def build_pump_housing(coll):
    """The sump's iron pump-housing at the flooded aisle's lowest point, empty: a stone kerb
    with an iron cap and its round seat, a ledge for the water can, and an iron post behind
    with the clip the sump notice is nailed under. Origin at the kerb's foot, front -Y."""
    bm = bmesh.new()
    lathe_at(bm, [(0.001, 0.0), (0.46, 0.0), (0.46, 0.3), (0.43, 0.34), (0.3, 0.34), (0.3, 0.32), (0.001, 0.32)], 24, STONE, (0, 0, 0))
    lathe_at(bm, [(0.13, 0.34), (0.34, 0.34), (0.34, 0.39), (0.16, 0.42), (0.13, 0.42)], 24, CASTIRON, (0, 0, 0))   # the cap and seat
    for k in range(8):                                                                                # bolts
        a = math.tau * k / 8
        lathe_at(bm, [(0.001, 0.0), (0.014, 0.0), (0.014, 0.012), (0.001, 0.016)], 6, IRON,
                 (math.cos(a) * 0.27, math.sin(a) * 0.27, 0.38))
    mm.add_box(bm, (0.36, -0.1, 0.5), (0.62, 0.1, 0.53), CASTIRON)                                  # the ledge
    for y in (-0.08, 0.08):
        bb.hull(bm, [Vector((x, y + dy, z)) for dy in (-0.01, 0.01) for x, z in ((0.42, 0.5), (0.6, 0.5), (0.42, 0.34))], CASTIRON)
    mm.add_box(bm, (-0.04, 0.38, 0.0), (0.04, 0.46, 1.5), CASTIRON)                                 # the post
    mm.add_box(bm, (-0.16, 0.365, 1.22), (0.16, 0.38, 1.42), BRASS)                                 # the notice clip's plate
    ob = finish('SM_PumpHousing', bm, coll)
    mm.collider_hull('COL_PumpHousing', [Vector((math.cos(a) * 0.46, math.sin(a) * 0.46, z))
                                         for a in [math.tau * k / 12 for k in range(12)] for z in (0, 0.42)], coll)
    mm.collider_box('COL_PumpHousing_Post', (-0.04, 0.38, 0), (0.04, 0.46, 1.5), coll)
    mm.socket('SOCKET_Pump', (0, 0, 0.42), coll, holds='automaton-workshop.hand-pump', note='the hand pump sits in the seat')
    mm.socket('SOCKET_Ledge', (0.49, 0, 0.53), coll, holds='cellar-archive.water-can', note='the can waits here; prime the pump from it')
    mm.socket('SOCKET_Card', (0, 0.36, 1.32), coll, holds='the-sump-notice', lean='+y')
    return ob


def build_water_can(coll):
    """A galvanised water can: an oval body, a long spout from the foot with a rose, a carrying
    handle over the top. Origin at the base, spout toward -Y."""
    bm = bmesh.new()
    before = set(bm.verts)
    lathe_at(bm, [(0.001, 0.0), (0.1, 0.0), (0.105, 0.01), (0.105, 0.2), (0.095, 0.215), (0.05, 0.225), (0.05, 0.235), (0.001, 0.235)],
             20, GALV, (0, 0, 0))
    for v in bb.new_verts(bm, before):
        v.co.x *= 0.7
    mm.add_cylinder_between(bm, (0, -0.07, 0.04), (0, -0.3, 0.26), 0.014, 8, GALV)                  # spout
    lathe_at(bm, [(0.001, 0.0), (0.015, 0.0), (0.035, 0.03), (0.035, 0.035), (0.001, 0.036)], 10, GALV, (0, -0.3, 0.26),
             Matrix.Rotation(math.radians(130), 4, 'X'))                                                # rose
    tube(bm, arc((0, 0.0, 0.23), 0.08, 0, 180, 8, 'xz'), 0.008, GALV)                                 # the handle over the top
    ob = finish('SM_WaterCan', bm, coll)
    mm.collider_box('COL_WaterCan', (-0.08, -0.32, 0), (0.08, 0.11, 0.32), coll)
    mm.socket('SOCKET_Grip', (0, 0, 0.31), coll, held=True)
    return ob


def build_crowbar(coll):
    """Tull's crowbar off its hook: a hexagonal iron bar 0.76 m with a gooseneck claw at +Y and
    a chisel end at -Y, lying on its side (the bend in the floor plane). Origin at its middle,
    on the floor."""
    bm = bmesh.new()
    r = 0.014
    pts = [Vector((0, -0.38, r)), Vector((0, 0.22, r))] + [Vector((-0.07 + 0.07 * math.cos(math.radians(a)), 0.22 + 0.07 * math.sin(math.radians(a)), r))
                                                            for a in range(0, 181, 30)]
    tube(bm, pts, r, IRON, seg=6)
    bb.hull(bm, [Vector((x, y, z)) for x in (-0.012, 0.012) for y, z in ((-0.38, r * 0.4), (-0.38, r * 1.6), (-0.42, r))], IRON)   # chisel
    bb.hull(bm, [Vector((x, y, z)) for x, y in ((-0.14, 0.22), (-0.16, 0.22), (-0.13, 0.16), (-0.17, 0.16)) for z in (0.004, 2 * r - 0.004)], IRON)  # claw
    ob = finish('SM_Crowbar', bm, coll, smooth_angle=35)
    mm.collider_box('COL_Crowbar', (-0.18, -0.42, 0), (0.02, 0.3, 2 * r), coll)
    mm.socket('SOCKET_Grip', (0, -0.15, r), coll, held=True)
    mm.socket('SOCKET_Claw', (-0.15, 0.17, r), coll, use='prise', note="the claw: prise chest 117's lid")
    return ob


def build_flood_water(coll):
    """The flooded aisle's black standing water, a 4 m tile: a thin slab whose top is the water
    line (origin at the surface centre). No collider: you see it and wade it."""
    bm = bmesh.new()
    mm.add_box(bm, (-2.0, -2.0, -0.03), (2.0, 2.0, 0.0), WATER)
    return finish('SM_FloodWater_4m', bm, coll)


def build_tea_chest(coll, num, open_=False):
    """One of Tull's tea chests: plywood on battens, tin-edged corners, the number stencilled
    on the front (-Y) and back. 0.5 x 0.45 x 0.36 m (the chest stair's step). Closed: a lid
    board nailed on (SOCKET_Lid for the crowbar). Open (117 only): hollow, SOCKET_Inside."""
    W, D, H, t = 0.5, 0.45, 0.36, 0.012
    face = CHESTS[num]
    bm = bmesh.new()
    if open_:
        mm.add_box(bm, (-W / 2, -D / 2, 0), (W / 2, D / 2, t), PLY)                                   # floor
        for sy in (-1, 1):
            mm.add_box(bm, (-W / 2, sy * D / 2 - (t if sy > 0 else 0), 0), (W / 2, sy * D / 2 + (0 if sy > 0 else t), H), PLY)
        for sx in (-1, 1):
            mm.add_box(bm, (sx * W / 2 - (t if sx > 0 else 0), -D / 2, 0), (sx * W / 2 + (0 if sx > 0 else t), D / 2, H), PLY)
        mm.add_box(bm, (-W / 2 + t, -D / 2 + t, t), (W / 2 - t, D / 2 - t, t + 0.004), PLYDARK)       # the dark inside
    else:
        mm.add_box(bm, (-W / 2, -D / 2, 0), (W / 2, D / 2, H), PLY)
        mm.add_box(bm, (-W / 2 + 0.01, -D / 2 + 0.01, H), (W / 2 - 0.01, D / 2 - 0.01, H + 0.01), PLYDARK)   # the nailed lid
        for x in (-0.2, 0.0, 0.2):
            for y in (-0.19, 0.19):
                lathe_at(bm, [(0.001, 0.0), (0.006, 0.0), (0.006, 0.003), (0.001, 0.004)], 6, IRON, (x, y, H + 0.01))
    for sy in (-1, 1):                                                                               # the stencilled faces
        y = sy * (D / 2 + 0.001)
        mm.add_box(bm, (-W / 2 + 0.02, min(y, y + sy * 0.001), 0.02), (W / 2 - 0.02, max(y, y + sy * 0.001), H - 0.02), face)
    for sx in (-1, 1):                                                                               # tin corners
        for sy in (-1, 1):
            x, y = sx * W / 2, sy * D / 2
            mm.add_box(bm, (x - 0.025 if sx > 0 else x - 0.002, y - 0.002 if sy < 0 else y - 0.025, 0),
                       (x + 0.002 if sx > 0 else x + 0.025, y + 0.025 if sy < 0 else y + 0.002, H), TIN)
    name = f'SM_TeaChest_{num}' + ('_Open' if open_ else '')
    ob = finish(name, bm, coll, smooth_angle=20, planar=((face, (0, 2)),))
    if open_:                                                                        # hollow: the notebook and note lie inside
        for cn, lo, hi in container_colliders.tea_chest_open(W, D, H):
            mm.collider_box(cn, lo, hi, coll)
    else:
        mm.collider_box('COL_' + name[3:], (-W / 2, -D / 2, 0), (W / 2, D / 2, H + 0.01), coll)
    if open_:
        mm.socket('SOCKET_Inside', (0, 0, t + 0.01), coll, holds='a-childs-notebook-in-green, tulls-note-in-chest-117')
    else:
        mm.socket('SOCKET_Lid', (0, -D / 2 + 0.03, H + 0.01), coll, use='prise', needs='cellar-archive.crowbar')
        mm.socket('SOCKET_Stack', (0, 0, H + 0.01), coll, holds='a tea chest', note='chests stack into a stair')
    return ob


def build_tea_chest_lid(coll):
    """Chest 117's lid, prised off: the board with its nails bent up. Origin at its middle, on the floor."""
    W, D = 0.48, 0.43
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2, -D / 2, 0), (W / 2, D / 2, 0.01), PLYDARK)
    for x in (-0.2, 0.0, 0.2):
        for y in (-0.19, 0.19):
            mm.add_cylinder_between(bm, (x, y, 0.0), (x + 0.01, y, -0.025 if x else 0.03), 0.0025, 4, IRON)
    ob = finish('SM_TeaChest_Lid', bm, coll, smooth_angle=20)
    mm.collider_box('COL_TeaChest_Lid', (-W / 2, -D / 2, 0), (W / 2, D / 2, 0.01), coll)
    return ob


# ------------------------------------------------------------ the vault --
def build_cord(coll, kind):
    """One of the First Keeper's knot-count cords: a twisted fibre cord lying in a loose S, with
    knots along it. The green one is still being tied: shorter, a loose unknotted end. Origin
    at its middle, on the floor."""
    mat = CORD[kind]
    L = 0.32 if kind == 'Green' else 0.42
    r = 0.004
    pts = [Vector((0.03 * math.sin(t * math.tau * 1.1), -L / 2 + L * t, r)) for t in [k / 24 for k in range(25)]]
    bm = bmesh.new()
    tube(bm, pts, r, mat, seg=6)
    knots = (0.12, 0.25, 0.33, 0.5, 0.58, 0.74) if kind != 'Green' else (0.15, 0.3, 0.42)
    for t in knots:
        p = pts[int(t * 24)]
        lathe_at(bm, [(0.001, -0.007), (0.007, -0.004), (0.008, 0.0), (0.007, 0.004), (0.001, 0.007)], 8, mat, (p.x, p.y, r))
    if kind == 'Green':                                                                                # the loose end, fraying
        for k in range(4):
            a = math.radians(-30 + 20 * k)
            mm.add_cylinder_between(bm, pts[-1], pts[-1] + Vector((0.03 * math.sin(a), 0.04 * math.cos(a), 0)), 0.0015, 4, mat)
    ob = finish(f'SM_Cord_{kind}', bm, coll, smooth_angle=60)
    mm.collider_box(f'COL_Cord_{kind}', (-0.04, -L / 2, 0), (0.04, L / 2, 2 * r + 0.004), coll)
    mm.socket('SOCKET_Grip', (0, 0, r), coll, held=True, order={'Straw': 1, 'Ochre': 2, 'Rust': 3, 'Green': 4}[kind])
    return ob


# ------------------------------------------------------------ the ash --
def build_salt_scoop(coll):
    """A tin scoop heaped with salt, for laying the line along the trenches. Origin at its foot,
    the handle toward +Y."""
    bm = bmesh.new()
    before = set(bm.verts)
    lathe_at(bm, [(0.001, 0.0), (0.045, 0.0), (0.05, 0.005), (0.05, 0.06), (0.047, 0.06), (0.047, 0.006), (0.001, 0.006)], 16, TIN,
             (0, 0, 0), Matrix.Rotation(math.radians(90), 4, 'X'))
    for v in bb.new_verts(bm, before):                                                                # a scoop: cut the top half away
        v.co.z = min(v.co.z, 0.0)
    for v in bb.new_verts(bm, before):
        v.co.z += 0.05
    bb.hull(bm, [Vector((x, y, z)) for x in (-0.035, 0.035) for y in (-0.055, 0.0) for z in (0.03, 0.07)] +
            [Vector((0, -0.03, 0.085))], SALT)                                                         # the heaped salt
    mm.add_cylinder_between(bm, (0, 0.005, 0.05), (0, 0.11, 0.07), 0.009, 8, OAK)                    # the handle
    ob = finish('SM_SaltScoop', bm, coll)
    mm.collider_box('COL_SaltScoop', (-0.05, -0.065, 0), (0.05, 0.12, 0.1), coll)
    mm.socket('SOCKET_Grip', (0, 0.08, 0.065), coll, held=True)
    return ob


# ---------------------------------------------------------- the Returns --
def build_ledger_stand(coll):
    """The Returns' ledger stand: a plain sloped desk on four square legs, a lip at the foot of
    the slope. The slope's centre is SOCKET_Ledger at 1.12 m. Origin at the floor, the reader
    at -Y."""
    W, D = 0.62, 0.46
    bm = bmesh.new()
    for sx in (-1, 1):
        for sy in (-1, 1):
            mm.add_box(bm, (sx * (W / 2 - 0.04) - 0.022, sy * (D / 2 - 0.05) - 0.022, 0), (sx * (W / 2 - 0.04) + 0.022, sy * (D / 2 - 0.05) + 0.022,
                                                                                          1.16 if sy > 0 else 1.04), OAK)
    for z in (0.18,):
        mm.add_box(bm, (-W / 2 + 0.04, -D / 2 + 0.05 - 0.012, z), (W / 2 - 0.04, -D / 2 + 0.05 + 0.012, z + 0.05), OAK)
        mm.add_box(bm, (-W / 2 + 0.04, D / 2 - 0.05 - 0.012, z), (W / 2 - 0.04, D / 2 - 0.05 + 0.012, z + 0.05), OAK)
    top = set(bm.verts)
    mm.add_box(bm, (-W / 2, -D / 2, -0.012), (W / 2, D / 2, 0.012), OAK)                              # the slope (tilted below)
    mm.add_box(bm, (-W / 2, -D / 2 - 0.012, 0.012), (W / 2, -D / 2, 0.04), OAK)                      # the lip
    bb.xf(bm, top, Matrix.Translation((0, 0, 1.12)) @ Matrix.Rotation(math.radians(18), 4, 'X'))
    ob = finish('SM_LedgerStand', bm, coll)
    mm.collider_box('COL_LedgerStand', (-W / 2, -D / 2 - 0.02, 0), (W / 2, D / 2, 1.2), coll)
    mm.socket('SOCKET_Ledger', (0, 0, 1.13), coll, holds='the-ledger-of-returns', tilt_deg=18,
              note='the open page takes the last page or the whole book')
    return ob


def build_tea_tray(coll):
    """A tin tea tray, painted dark green with a gilt line, a low rolled rim. Origin at its foot."""
    W, D = 0.46, 0.32
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2, -D / 2, 0), (W / 2, D / 2, 0.006), TRAYPAINT)
    for sx in (-1, 1):
        mm.add_box(bm, (sx * W / 2 - 0.006, -D / 2, 0), (sx * W / 2 + 0.006, D / 2, 0.025), TRAYPAINT)
    for sy in (-1, 1):
        mm.add_box(bm, (-W / 2, sy * D / 2 - 0.006, 0), (W / 2, sy * D / 2 + 0.006, 0.025), TRAYPAINT)
    mm.add_box(bm, (-W / 2 + 0.03, -D / 2 + 0.03, 0.006), (W / 2 - 0.03, -D / 2 + 0.036, 0.0065), GILT)
    mm.add_box(bm, (-W / 2 + 0.03, D / 2 - 0.036, 0.006), (W / 2 - 0.03, D / 2 - 0.03, 0.0065), GILT)
    ob = finish('SM_TeaTray', bm, coll, smooth_angle=20)
    mm.collider_box('COL_TeaTray', (-W / 2 - 0.006, -D / 2 - 0.006, 0), (W / 2 + 0.006, D / 2 + 0.006, 0.025), coll)
    for name, (x, y) in (('Teapot', (-0.11, 0.02)), ('Mug', (0.1, 0.06)), ('Cup', (0.12, -0.08))):
        mm.socket(f'SOCKET_{name}', (x, y, 0.006), coll, holds=f'returns.{name.lower()}')
    return ob


def build_teapot(coll):
    """A brown teapot (a Brown Betty), cold: round body, short spout toward -Y, loop handle at +Y,
    lid and knob. Origin at its foot; 0.17 m."""
    bm = bmesh.new()
    lathe_at(bm, [(0.001, 0.0), (0.05, 0.0), (0.075, 0.02), (0.092, 0.06), (0.088, 0.1), (0.065, 0.125), (0.04, 0.13),
                  (0.04, 0.134), (0.001, 0.134)], 20, BETTY, (0, 0, 0))
    lathe_at(bm, [(0.001, 0.13), (0.042, 0.13), (0.036, 0.145), (0.012, 0.15), (0.016, 0.165), (0.001, 0.172)], 14, BETTY, (0, 0, 0))
    tube(bm, [Vector((0, -0.075, 0.04)), Vector((0, -0.11, 0.08)), Vector((0, -0.135, 0.115))], 0.013, BETTY)
    tube(bm, [Vector((0, 0.08, 0.1)), Vector((0, 0.12, 0.1)), Vector((0, 0.13, 0.07)), Vector((0, 0.115, 0.035)), Vector((0, 0.085, 0.035))],
         0.009, BETTY)
    ob = finish('SM_Teapot', bm, coll, smooth_angle=60)
    mm.collider_box('COL_Teapot', (-0.092, -0.14, 0), (0.092, 0.135, 0.172), coll)
    mm.socket('SOCKET_Grip', (0, 0.12, 0.08), coll, held=True)
    return ob


def build_mug(coll):
    """An enamel mug, cream with a blue rim and handle. Origin at its foot."""
    bm = bmesh.new()
    lathe_at(bm, [(0.001, 0.0), (0.042, 0.0), (0.045, 0.004), (0.045, 0.088), (0.041, 0.088), (0.041, 0.006), (0.001, 0.006)],
             18, ENAMEL, (0, 0, 0))
    lathe_at(bm, [(0.041, 0.086), (0.0465, 0.086), (0.0465, 0.093), (0.041, 0.093)], 18, ENAMEL_RIM, (0, 0, 0))
    tube(bm, [Vector((0, 0.044, 0.075)), Vector((0, 0.072, 0.07)), Vector((0, 0.074, 0.03)), Vector((0, 0.044, 0.022))], 0.006, ENAMEL_RIM)
    ob = finish('SM_Mug', bm, coll, smooth_angle=60)
    mm.collider_box('COL_Mug', (-0.047, -0.047, 0), (0.047, 0.08, 0.093), coll)
    return ob


def build_cup(coll):
    """A clean china cup (no saucer): a flared bowl on a foot ring, a small loop handle."""
    bm = bmesh.new()
    lathe_at(bm, [(0.001, 0.0), (0.024, 0.0), (0.026, 0.006), (0.03, 0.012), (0.042, 0.04), (0.046, 0.062), (0.0435, 0.062),
                  (0.039, 0.04), (0.026, 0.016), (0.001, 0.014)], 20, CHINA, (0, 0, 0))
    tube(bm, [Vector((0, 0.04, 0.05)), Vector((0, 0.062, 0.048)), Vector((0, 0.06, 0.026)), Vector((0, 0.034, 0.024))], 0.004, CHINA)
    ob = finish('SM_Cup', bm, coll, smooth_angle=60)
    mm.collider_box('COL_Cup', (-0.046, -0.046, 0), (0.046, 0.066, 0.062), coll)
    return ob


# -------------------------------------------------------- the Lodestone --
def build_live_chain(coll):
    """The chain on the Lodestone's hook before it is struck dead: SM_DeadChain's links (build_closed_stacks)
    with a cold blue sheen (an emissive iron). Same origin, size and SOCKET_Grip."""
    import build_closed_stacks as cs
    ob = cs.build_dead_chain(coll)
    live = bpy.data.materials.get('MM_iron_live') or materials()[LIVE]
    for i, m in enumerate(ob.data.materials):
        if m and m.name == 'MM_iron':
            ob.data.materials[i] = live
    ob.name = ob.data.name = 'SM_LiveChain'
    for o in coll.objects:
        if o.name.startswith('COL_DeadChain'):
            o.name = o.data.name = 'COL_LiveChain'
        if o.name.startswith('SOCKET_Grip'):
            o['ward'] = ''
            o['note'] = 'live: it wards nothing until struck dead'
    return ob


# ------------------------------------------------- game core's round-19 asks --
def build_tuning_fork(coll):
    """The Chapel's tuning fork: a steel fork on a short stem with a ball foot, lying on its side.
    Origin on the floor at its middle, the tines toward -Y; 0.13 m."""
    bm = bmesh.new()
    r = 0.0035
    for sx in (-1, 1):                                                                        # the tines
        mm.add_box(bm, (sx * 0.006 - r, -0.075, 0.0), (sx * 0.006 + r, 0.015, 2 * r), STEEL)
    tube(bm, [Vector((-0.006, 0.015, r)), Vector((-0.004, 0.022, r)), Vector((0.0, 0.025, r)), Vector((0.004, 0.022, r)),
              Vector((0.006, 0.015, r))], r, STEEL, seg=6)                                     # the yoke
    mm.add_cylinder_between(bm, (0, 0.025, r), (0, 0.05, r), 0.0028, 8, STEEL)                  # the stem
    lathe_at(bm, [(0.001, -0.006), (0.005, -0.004), (0.006, 0.0), (0.005, 0.004), (0.001, 0.006)], 10, STEEL,
             (0, 0.056, 0.006))                                                                 # the ball
    ob = finish('SM_TuningFork', bm, coll, smooth_angle=40)
    mm.collider_box('COL_TuningFork', (-0.012, -0.075, 0), (0.012, 0.062, 0.012), coll)
    mm.socket('SOCKET_Grip', (0, 0.04, r), coll, held=True)
    return ob


def build_lodestone_needle(coll):
    """The Lodestone Stack's iron needle on its compass rose (SM_CompassFloor_8m): a 3 m lozenge of
    black iron on a brass pivot, the north half's tip blued. It swings and trembles until the stack
    is stilled, then rests (game core turns it about Z at SOCKET_Pivot). Origin on the floor under
    the pivot; the needle points +Y."""
    bm = bmesh.new()
    lathe_at(bm, [(0.001, 0.0), (0.09, 0.0), (0.09, 0.02), (0.05, 0.03), (0.025, 0.1), (0.001, 0.11)], 16, BRASS, (0, 0, 0))   # pivot post
    L, W, T, Z = 1.5, 0.11, 0.025, 0.11
    bb.hull(bm, [Vector((x, y, z)) for x, y in ((0, L), (W, 0), (0, -L), (-W, 0)) for z in (Z, Z + T)], IRON)
    bb.hull(bm, [Vector((x, y, z)) for x, y in ((0, L + 0.004), (0.03, L - 0.35), (-0.03, L - 0.35)) for z in (Z + T, Z + T + 0.002)],
            NEEDLE_BLUE)                                                                        # the north tip, blued
    lathe_at(bm, [(0.001, 0.0), (0.05, 0.0), (0.04, 0.02), (0.001, 0.03)], 14, BRASS, (0, 0, Z + T))   # the cap
    ob = finish('SM_LodestoneNeedle', bm, coll, smooth_angle=20)
    mm.collider_box('COL_LodestoneNeedle', (-0.12, -1.5, 0), (0.12, 1.5, 0.17), coll)
    mm.socket('SOCKET_Pivot', (0, 0, Z), coll, axis='z', note='turn here; it trembles until the stack is stilled, then rests')
    return ob


def build_ruled_lines(coll):
    """The Returns' ruled lines in the air: a page waiting for a hand. Fourteen faint blue rules 8 m
    long, 0.3 m apart from 0.9 m up, and a red margin rule standing at the west end: thin ribbons
    6 mm deep, glowing a little (the engine draws no transparency, so they are opaque and thin).
    Origin on the floor at the middle; tile them down the room (SOCKET_Tile). No collider."""
    bm = bmesh.new()
    for k in range(14):
        z = 0.9 + 0.3 * k
        mm.add_box(bm, (-4.0, -0.0015, z - 0.003), (4.0, 0.0015, z + 0.003), RULE_BLUE)
    mm.add_box(bm, (-3.6, -0.0015, 0.6), (-3.594, 0.0015, 5.2), RULE_RED)
    ob = finish('SM_RuledLines_8m', bm, coll, smooth_angle=10)
    mm.socket('SOCKET_Tile', (8.0, 0, 0), coll, note='the next 8 m of rules')
    return ob


def modules():
    m = [('SM_HandPump', build_hand_pump), ('SM_PumpHousing', build_pump_housing), ('SM_WaterCan', build_water_can),
         ('SM_Crowbar', build_crowbar), ('SM_FloodWater_4m', build_flood_water)]
    m += [(f'SM_TeaChest_{n}', (lambda n: lambda c: build_tea_chest(c, n))(n)) for n in CHESTS]
    m += [('SM_TeaChest_117_Open', lambda c: build_tea_chest(c, '117', open_=True)), ('SM_TeaChest_Lid', build_tea_chest_lid)]
    m += [(f'SM_Cord_{k}', (lambda k: lambda c: build_cord(c, k))(k)) for k in CORD]
    m += [('SM_SaltScoop', build_salt_scoop), ('SM_LedgerStand', build_ledger_stand), ('SM_TeaTray', build_tea_tray),
          ('SM_Teapot', build_teapot), ('SM_Mug', build_mug), ('SM_Cup', build_cup), ('SM_LiveChain', build_live_chain)]
    m += [('SM_TuningFork', build_tuning_fork), ('SM_LodestoneNeedle', build_lodestone_needle),
          ('SM_RuledLines_8m', build_ruled_lines)]
    return m


def names():
    return [n for n, _ in modules()]


def main(only=None, save_blend=False):
    mm.reset_scene()
    root = mm.collection('Props_23_31')
    out = {}
    for name, fn in modules():
        if only and name not in only:
            continue
        ob = fn(mm.collection(name, root))
        out[name] = {'tris': mm.tri_count(ob), 'dims': [round(d, 3) for d in ob.dimensions]}
    if save_blend:
        save()
    return out


def save():
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_props_23_31.blend'))


def bake_export(name, size=None):
    for o in bpy.data.objects:
        if o.type == 'MESH':
            o.hide_render = o.name != name
    ob = bpy.data.objects[name]
    if not ob.data.materials[0].name.endswith('_Baked'):
        mm.bake_prop(ob, name, size or (1024 if max(ob.dimensions) > 1.5 else 512))
    return mm.glb_mesh_names(mm.export_glb(ob.users_collection[0], name))[0][0]


def bake_export_all():
    out = {n: bake_export(n) for n in names()}
    for o in bpy.data.objects:
        if o.type == 'MESH':
            o.hide_render = False
    save()
    return out
