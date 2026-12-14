# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Props for rooms 17-22 that game core plays with stand-ins (game-core.md, d8fb25f:
tools/rooms_act3b.py). Same conventions as build_props_9_24.py: origin at the base
centre, front toward -Y, metres; small things baked at 512.

Automaton Workshop  SM_ClockFace_Thirteen (a 13-hour wall dial, no hands; SOCKET_Hand),
                    SM_ClockHand_Quill (the gilt quill that is each clock's hour hand;
                    origin at its pivot, pointing +Z: turn it about Y in 1/13 steps)
Music Room          SM_Record78 (a 10-inch shellac disc, the house's own label),
                    SM_RecordSleeve (its paper sleeve), SM_ScoreFolio (a music score)
Chapel of Rites     the shrine offerings: SM_Cruet (water), SM_SaltDish, SM_WickCoil,
                    SM_BlankPage (and a closed book is any SM_Book_* blank)
Little Theatre      stage props: SM_DelftPlate, SM_Bread_Cut, SM_Bottle_Whiskey, SM_Bottle_Port
Catalogue Hall      SM_RollingCase (a double-faced standard bay on four castors: the cases
                    that are dragged and put back; SOCKET_Row<n>_F / _B on both faces)
Keepers' Study      SM_Kettle, SM_Key_LampRoom, SM_LetterDial (one of the sea-chest's six
                    letter dials, A-Z: SOCKET_Face0 is A, turn about X in 1/26 steps)

    import build_props_17_22 as p; p.main(); p.bake_export_all()
"""
import math
import os

import bmesh
import bpy
from mathutils import Matrix, Vector

import mm_common as mm
import build_architecture as ba
import build_bigrooms as bb

PLASTER, WOOD, OAK, STONE, MARBLE, BRASS, IRON, GLASS = range(8)
(GILT, ENAMEL, SHELLAC, PAPER, CERAMIC, CLEARGLASS, SALT, COTTON, CRUST, CRUMB, AMBER, PORTGLASS, COPPER,
 DELFT, SCORE, RECORD, SLEEVE, LETTERS, L_WHISKEY, L_PORT, PEWTER) = range(8, 29)
TEX = os.path.join(mm.ART, 'textures', 'props')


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
    f = lambda n, c, r=0.6, me=0.0: mm.flat_material(n, mm.srgb_to_linear(c), rough=r, metal=me)
    return ba.materials() + [
        f('gilt', '#C9A15A', 0.3, 0.9), f('dial_enamel', '#ECE6D6', 0.3), f('shellac', '#141212', 0.25),
        f('paper_buff', '#D8C29A', 0.9), f('ceramic_cream', '#EDE6D6', 0.3), f('glass_water', '#BFD3D6', 0.05),
        f('salt', '#F2F0EA', 0.9), f('cotton_wick', '#E6DCC4', 0.95), f('bread_crust', '#9A5E2C', 0.8),
        f('bread_crumb', '#E2CFA6', 0.95), f('glass_amber', '#5A3412', 0.1), f('glass_port', '#1E2A1A', 0.1),
        f('copper', '#B5653A', 0.35, 0.9),
        img_material('p1722_delft', 'p1722_delft.png', 0.2), img_material('p1722_score', 'p1722_score.png', 0.9),
        img_material('p1722_record', 'p1722_record.png', 0.3), img_material('p1722_sleeve', 'p1722_sleeve.png', 0.9),
        img_material('p1722_letters', 'p1722_letters.png', 0.35, 0.6),
        img_material('p1722_whiskey', 'p1722_whiskey.png', 0.8), img_material('p1722_port', 'p1722_port.png', 0.8),
        f('pewter', '#8E9497', 0.45, 0.7)]


IMG = (DELFT, SCORE, RECORD, SLEEVE, LETTERS, L_WHISKEY, L_PORT)


def finish(name, bm, coll, smooth_angle=40, planar=(), uvfix=None):
    """planar: (slot, (axis_u, axis_v)) pairs whose faces get a 0..1 UV over the piece;
    uvfix(ob): any other hand-made UVs (the letter dial)."""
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
            for li in p.loop_indices:
                v = me.vertices[me.loops[li].vertex_index].co
                uvl.data[li].uv = ((v[au] - lo[au]) / max(1e-6, hi[au] - lo[au]), (v[av] - lo[av]) / max(1e-6, hi[av] - lo[av]))
    if uvfix:
        uvfix(ob)
    with bpy.context.temp_override(object=ob, active_object=ob, selected_objects=[ob], selected_editable_objects=[ob]):
        bpy.ops.object.shade_smooth_by_angle(angle=math.radians(smooth_angle))
    return ob


def lathe_at(bm, prof, seg, mat, at, rot=None):
    before = set(bm.verts)
    mm.add_lathe(bm, prof, seg, mat)
    bb.xf(bm, before, Matrix.Translation(at) @ (rot or Matrix()))


RX = Matrix.Rotation(math.radians(90), 4, 'X')        # lathe axis Z -> -Y (a face toward -Y)


# ------------------------------------------------------------ the clocks --
def build_clock_thirteen(coll, R=0.45):
    """A wall dial (back at y = 0, face toward -Y) with thirteen hours marked and no hands:
    the hour hand is SM_ClockHand_Quill at SOCKET_Hand. Same size as SM_ClockFace_Wall."""
    bm = bmesh.new()
    lathe_at(bm, [(0.001, 0), (R + 0.06, 0), (R + 0.06, 0.05), (R, 0.06), (0.001, 0.06)], 40, OAK, (0, 0, 0), RX)
    lathe_at(bm, [(0.001, 0.06), (R - 0.01, 0.06), (R - 0.01, 0.065), (0.001, 0.065)], 40, ENAMEL, (0, 0, 0), RX)
    for k in range(13):
        a = 2 * math.pi * k / 13
        r0 = R - (0.11 if k == 0 else 0.07)
        w = 0.012 if k == 0 else 0.008
        p0 = Vector((math.sin(a) * r0, -0.068, math.cos(a) * r0))
        p1 = Vector((math.sin(a) * (R - 0.03), -0.068, math.cos(a) * (R - 0.03)))
        mm.add_cylinder_between(bm, p0, p1, w, 4, IRON)
        if k == 0:                                                            # the thirteenth: a gilt star
            mm.add_cylinder_between(bm, p0 - Vector((0, 0.002, 0.03)), p0 - Vector((0, 0.002, 0.05)), 0.016, 5, GILT)
    mm.add_cylinder_between(bm, (0, -0.065, 0), (0, -0.09, 0), 0.02, 10, BRASS)
    ob = finish('SM_ClockFace_Thirteen', bm, coll)
    mm.collider_box('COL_ClockFace_Thirteen', (-R - 0.06, -0.1, -R - 0.06), (R + 0.06, 0, R + 0.06), coll)
    mm.socket('SOCKET_Hand', (0, -0.09, 0), coll, holds='SM_ClockHand_Quill', axis='y', faces=13,
              note='hour k of 13: turn the quill -360*k/13 deg about Y (clockwise, seen from the front)')
    return ob


def build_quill_hand(coll, L=0.36):
    """A gilt quill as an hour hand: origin at the pivot, the nib end pointing +Z."""
    bm = bmesh.new()
    mm.add_cylinder_between(bm, (0, 0, -0.06), (0, 0, L), 0.005, 6, GILT)                 # the shaft
    n = 10
    for side in (-1, 1):                                                                 # the vane: a tapering blade
        pts = []
        for k in range(n + 1):
            t = k / n
            z = 0.04 + t * (L - 0.06)
            w = 0.028 * math.sin(math.pi * min(1, t * 1.1)) * (1 - 0.3 * t)
            pts.append((side * w, z))
        for k in range(n):
            (x0, z0), (x1, z1) = pts[k], pts[k + 1]
            v = [bm.verts.new(p) for p in ((0, 0, z0), (x0, 0, z0), (x1, 0, z1), (0, 0, z1))]
            f = bm.faces.new(v if side > 0 else v[::-1])
            f.material_index = GILT
    bmesh.ops.solidify(bm, geom=[f for f in bm.faces if abs(f.normal.y) > 0.9], thickness=0.003)
    mm.add_cylinder_between(bm, (0, 0, -0.012), (0, 0, 0.012), 0.016, 10, GILT)              # the boss
    ob = finish('SM_ClockHand_Quill', bm, coll, smooth_angle=30)
    mm.collider_box('COL_ClockHand_Quill', (-0.03, -0.01, -0.06), (0.03, 0.01, L), coll)
    return ob


# -------------------------------------------------------------- music --
def build_record(coll):
    """A 10-inch shellac 78, lying flat. Origin at its centre underneath."""
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.004, 0), (0.127, 0), (0.127, 0.002), (0.004, 0.002)], 48, RECORD)
    ob = finish('SM_Record78', bm, coll, planar=((RECORD, (0, 1)),), smooth_angle=20)
    mm.collider_box('COL_Record78', (-0.127, -0.127, 0), (0.127, 0.127, 0.002), coll)
    mm.socket('SOCKET_Grip', (0, 0, 0.002), coll, held=True)
    mm.socket('SOCKET_Spindle', (0, 0, 0), coll, note='on SM_Gramophone SOCKET_Record')
    return ob


def build_sleeve(coll):
    bm = bmesh.new()
    mm.add_box(bm, (-0.132, -0.132, 0), (0.132, 0.132, 0.004), SLEEVE)
    ob = finish('SM_RecordSleeve', bm, coll, planar=((SLEEVE, (0, 1)),))
    mm.collider_box('COL_RecordSleeve', (-0.132, -0.132, 0), (0.132, 0.132, 0.004), coll)
    mm.socket('SOCKET_Grip', (0, 0, 0.004), coll, held=True)
    mm.socket('SOCKET_Record', (0, 0, 0.002), coll, holds='SM_Record78', note='the disc inside')
    return ob


def build_score(coll):
    """A music score: a stitched folio, 24 x 32 cm, lying flat, the top sheet's staves showing."""
    bm = bmesh.new()
    mm.add_box(bm, (-0.12, -0.16, 0), (0.12, 0.16, 0.006), PAPER)
    mm.add_box(bm, (-0.118, -0.158, 0.006), (0.118, 0.158, 0.0065), SCORE)
    ob = finish('SM_ScoreFolio', bm, coll, planar=((SCORE, (0, 1)),))
    mm.collider_box('COL_ScoreFolio', (-0.12, -0.16, 0), (0.12, 0.16, 0.007), coll)
    mm.socket('SOCKET_Grip', (0, 0, 0.007), coll, held=True)
    return ob


# ------------------------------------------------------------ the shrine --
def build_cruet(coll):
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.001, 0), (0.03, 0), (0.038, 0.03), (0.034, 0.07), (0.012, 0.1), (0.01, 0.125), (0.014, 0.13), (0.001, 0.13)],
                 16, CLEARGLASS)
    lathe_at(bm, [(0.001, 0), (0.009, 0), (0.012, 0.012), (0.006, 0.022), (0.001, 0.024)], 10, CLEARGLASS, (0, 0, 0.128))
    ob = finish('SM_Cruet', bm, coll, smooth_angle=60)
    mm.collider_box('COL_Cruet', (-0.04, -0.04, 0), (0.04, 0.04, 0.15), coll)
    mm.socket('SOCKET_Grip', (0, 0, 0.07), coll, held=True)
    return ob


def build_salt_dish(coll):
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.001, 0), (0.035, 0), (0.05, 0.02), (0.048, 0.022), (0.033, 0.006), (0.001, 0.006)], 20, PEWTER)
    mm.add_lathe(bm, [(0.001, 0.006), (0.04, 0.008), (0.022, 0.02), (0.001, 0.026)], 14, SALT)
    ob = finish('SM_SaltDish', bm, coll, smooth_angle=60)
    mm.collider_box('COL_SaltDish', (-0.05, -0.05, 0), (0.05, 0.05, 0.026), coll)
    mm.socket('SOCKET_Grip', (0.048, 0, 0.02), coll, held=True)
    return ob


def build_wick(coll):
    """A coil of candle wick on a little brass saucer."""
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.001, 0), (0.035, 0), (0.042, 0.008), (0.04, 0.009), (0.032, 0.003), (0.001, 0.003)], 18, BRASS)
    prev = None
    for k in range(64):
        a = k * 0.42
        r = 0.006 + 0.0045 * a / math.tau
        p = Vector((math.cos(a) * r, math.sin(a) * r, 0.006 + 0.0012 * (k % 2)))
        if prev is not None:
            mm.add_cylinder_between(bm, prev, p, 0.0016, 4, COTTON, caps=False)
        prev = p
    mm.add_cylinder_between(bm, prev, prev + Vector((0.02, -0.006, 0.0)), 0.0016, 4, COTTON)
    ob = finish('SM_WickCoil', bm, coll, smooth_angle=60)
    mm.collider_box('COL_WickCoil', (-0.042, -0.042, 0), (0.042, 0.042, 0.012), coll)
    mm.socket('SOCKET_Grip', (0.04, 0, 0.008), coll, held=True)
    return ob


def build_blank_page(coll):
    bm = bmesh.new()
    mm.add_box(bm, (-0.105, -0.15, 0), (0.105, 0.15, 0.0008), PAPER)
    ob = finish('SM_BlankPage', bm, coll)
    mm.collider_box('COL_BlankPage', (-0.105, -0.15, 0), (0.105, 0.15, 0.002), coll)
    mm.socket('SOCKET_Grip', (0, 0, 0.001), coll, held=True)
    return ob


# ------------------------------------------------------------ the stage --
def build_delft_plate(coll):
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.001, 0.0), (0.07, 0.0), (0.075, 0.006), (0.12, 0.016), (0.125, 0.02), (0.12, 0.021),
                      (0.075, 0.012), (0.001, 0.012)], 36, CERAMIC, cap_top=False)
    mm.add_lathe(bm, [(0.001, 0.0125), (0.122, 0.0125), (0.122, 0.022), (0.001, 0.022)], 36, DELFT, cap_bottom=False)
    me_bm = bm
    ob = finish('SM_DelftPlate', me_bm, coll, planar=((DELFT, (0, 1)),), smooth_angle=50)
    mm.collider_box('COL_DelftPlate', (-0.125, -0.125, 0), (0.125, 0.125, 0.022), coll)
    mm.socket('SOCKET_Grip', (0.12, 0, 0.02), coll, held=True)
    mm.socket('SOCKET_On', (0, 0, 0.013), coll, note='what is on the plate (the cut bread)')
    return ob


def build_bread(coll):
    """A round loaf with its end cut off, and the slice lying beside it."""
    bm = bmesh.new()
    before = set(bm.verts)
    bmesh.ops.create_uvsphere(bm, u_segments=16, v_segments=10, radius=1.0)
    for v in bb.new_verts(bm, before):
        v.co = Vector((v.co.x * 0.11, v.co.y * 0.085, max(0.0, v.co.z) * 0.075 + 0.002))
    for f in bm.faces:
        if all(v not in before for v in f.verts):
            f.material_index = CRUST
    cut = [f for f in bm.faces if f.calc_center_median().x > 0.06]                       # cut the end off flat
    for v in {v for f in cut for v in f.verts}:
        v.co.x = min(v.co.x, 0.07)
    for f in cut:
        if f.normal.x > 0.6:
            f.material_index = CRUMB
    # the slice
    mm.add_box(bm, (0.1, -0.07, 0), (0.115, 0.06, 0.06), CRUMB)
    mm.add_box(bm, (0.1, -0.075, 0), (0.115, 0.065, 0.004), CRUST)
    ob = finish('SM_Bread_Cut', bm, coll, smooth_angle=70)
    mm.collider_box('COL_Bread_Cut', (-0.11, -0.085, 0), (0.115, 0.085, 0.08), coll)
    mm.socket('SOCKET_Grip', (0, 0, 0.08), coll, held=True)
    return ob


def build_bottle(coll, kind):
    glass, lab = (AMBER, L_WHISKEY) if kind == 'Whiskey' else (PORTGLASS, L_PORT)
    bm = bmesh.new()
    prof = [(0.001, 0), (0.036, 0), (0.038, 0.01), (0.038, 0.19), (0.03, 0.225), (0.014, 0.25), (0.013, 0.29), (0.016, 0.295), (0.001, 0.295)]
    if kind == 'Port':
        prof = [(0.001, 0), (0.04, 0), (0.042, 0.01), (0.04, 0.17), (0.028, 0.21), (0.014, 0.235), (0.013, 0.28), (0.016, 0.285), (0.001, 0.285)]
    mm.add_lathe(bm, prof, 20, glass)
    top = prof[-1][1]
    lathe_at(bm, [(0.001, 0), (0.0135, 0), (0.0135, 0.022), (0.001, 0.024)], 10, WOOD, (0, 0, top - 0.012))   # the cork
    mm.add_box(bm, (-0.03, -0.0405, 0.05), (0.03, -0.039, 0.13), lab)                     # the label
    ob = finish(f'SM_Bottle_{kind}', bm, coll, planar=((lab, (0, 2)),), smooth_angle=60)
    mm.collider_box(f'COL_Bottle_{kind}', (-0.042, -0.042, 0), (0.042, 0.042, top + 0.01), coll)
    mm.socket('SOCKET_Grip', (0, 0, 0.12), coll, held=True)
    return ob


# ------------------------------------------------------- catalogue hall --
def build_rolling_case(coll):
    """Two standard bays back to back on a plinth with four iron castors: a case that is
    dragged out of its run and put back. Origin at the floor, centre; faces -Y (F) and +Y (B).
    Its rows' sockets are the standard bay's, on both faces (SOCKET_Row<n>_F / _B)."""
    import build_bookcase as bk
    tmp = mm.collection('_rolling_tmp')
    bay = bk.build_bay('standard', tmp)
    rows = [(o.name.split('.')[0], Vector(o.location), dict(o.items())) for o in tmp.objects if o.name.startswith('SOCKET_Row')]
    lift = 0.12
    bm = bmesh.new()
    bm.from_mesh(bay.data)
    m_f = Matrix.Translation((0, 0, lift))
    bmesh.ops.transform(bm, matrix=m_f, verts=bm.verts[:])
    before = set(bm.verts)
    bm.from_mesh(bay.data)
    bb.xf(bm, before, Matrix.Translation((0, 0, lift)) @ Matrix.Rotation(math.pi, 4, 'Z'))
    for f in bm.faces:
        f.material_index = OAK
    D = max(-v.co.y for v in bm.verts)
    mm.add_box(bm, (-0.52, -D - 0.02, 0.07), (0.52, D + 0.02, lift), OAK)                  # the plinth
    for sx in (-1, 1):
        for sy in (-1, 1):
            c = Vector((sx * 0.42, sy * (D - 0.08), 0.035))
            mm.add_cylinder_between(bm, c + Vector((-0.012, 0, 0)), c + Vector((0.012, 0, 0)), 0.035, 12, IRON)   # wheel
            mm.add_box(bm, (c.x - 0.03, c.y - 0.03, 0.045), (c.x + 0.03, c.y + 0.03, 0.07), IRON)             # fork
    for o in list(tmp.objects):
        bpy.data.objects.remove(o, do_unlink=True)
    bpy.data.collections.remove(tmp)
    ob = finish('SM_RollingCase', bm, coll)
    H = max(v.co.z for v in ob.data.vertices)
    mm.collider_box('COL_RollingCase', (-0.53, -D - 0.02, 0), (0.53, D + 0.02, H), coll)
    for name, loc, props in sorted(rows):
        props = {k: v for k, v in props.items() if not k.startswith('_')}
        mm.socket(name + '_F', (loc.x, loc.y, loc.z + lift), coll, face='front', **props)
        mm.socket(name + '_B', (-loc.x, -loc.y, loc.z + lift), coll, face='back', yaw=180, **props)
    mm.socket('SOCKET_Push', (0, -D - 0.05, 1.0), coll, use='drag', note='push / pull handle; the castors roll')
    return ob


# -------------------------------------------------------------- quarters --
def build_kettle(coll):
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.001, 0), (0.09, 0), (0.1, 0.03), (0.095, 0.1), (0.07, 0.14), (0.035, 0.15), (0.001, 0.15)], 24, COPPER)
    lathe_at(bm, [(0.001, 0), (0.035, 0), (0.03, 0.012), (0.01, 0.02), (0.012, 0.035), (0.001, 0.038)], 14, COPPER, (0, 0, 0.148))
    mm.add_cylinder_between(bm, (0.08, 0, 0.05), (0.16, 0, 0.14), 0.012, 8, COPPER)        # the spout
    prev = None
    for k in range(11):                                                                  # the bail handle
        a = math.pi * k / 10
        p = Vector((math.cos(a) * 0.07, 0, 0.15 + math.sin(a) * 0.09))
        if prev is not None:
            mm.add_cylinder_between(bm, prev, p, 0.006, 6, IRON, caps=False)
        prev = p
    ob = finish('SM_Kettle', bm, coll, smooth_angle=50)
    mm.collider_box('COL_Kettle', (-0.1, -0.1, 0), (0.17, 0.1, 0.24), coll)
    mm.socket('SOCKET_Grip', (0, 0, 0.24), coll, held=True)
    return ob


def build_key(coll):
    """The lamp-room key: an iron key with a brass tag on a ring. Lies flat, origin at its centre."""
    bm = bmesh.new()
    prev = None
    for k in range(17):                                                                  # the bow
        a = math.tau * k / 16
        p = Vector((-0.045 + math.cos(a) * 0.016, math.sin(a) * 0.016, 0.004))
        if prev is not None:
            mm.add_cylinder_between(bm, prev, p, 0.003, 5, IRON, caps=False)
        prev = p
    mm.add_cylinder_between(bm, (-0.029, 0, 0.004), (0.05, 0, 0.004), 0.0035, 6, IRON)      # the shank
    mm.add_box(bm, (0.035, -0.016, 0.001), (0.05, -0.002, 0.007), IRON)                    # the bit
    mm.add_box(bm, (-0.09, -0.012, 0.0), (-0.065, 0.012, 0.0015), BRASS)                   # the tag
    mm.add_cylinder_between(bm, (-0.065, 0, 0.001), (-0.06, 0, 0.003), 0.002, 4, BRASS)
    ob = finish('SM_Key_LampRoom', bm, coll)
    mm.collider_box('COL_Key_LampRoom', (-0.09, -0.02, 0), (0.05, 0.02, 0.008), coll)
    mm.socket('SOCKET_Grip', (-0.045, 0, 0.004), coll, held=True)
    return ob


def build_letter_dial(coll, R=0.035, W=0.03):
    """One of the sea-chest's letter dials: a 26-sided brass drum on a spindle along X,
    the letters A-Z round it. Origin at the spindle centre; letter k faces -Y after the
    drum turns 360*k/26 deg about +X (SOCKET_Face0 is A, facing -Y at rest)."""
    bm = bmesh.new()
    n = 26
    # the rings half a face round, so a FACE (not an edge) looks at -Y at rest: face j is centred j steps on from -Y
    # toward -Z (art's puzzle pass, 2026-11-28: A had sat half a face below the window)
    ang = [math.tau * (k - 0.5) / n for k in range(n)]
    ring0 = [bm.verts.new((-W / 2, -R * math.cos(t), -R * math.sin(t))) for t in ang]
    ring1 = [bm.verts.new((W / 2, -R * math.cos(t), -R * math.sin(t))) for t in ang]
    faces = []
    for k in range(n):
        f = bm.faces.new([ring0[k], ring0[(k + 1) % n], ring1[(k + 1) % n], ring1[k]])
        f.material_index = LETTERS
        faces.append(f)
    bm.faces.new(ring0[::-1]).material_index = BRASS
    bm.faces.new(ring1).material_index = BRASS
    mm.add_cylinder_between(bm, (-W / 2 - 0.01, 0, 0), (W / 2 + 0.01, 0, 0), 0.006, 8, IRON)

    def uvfix(ob):
        me = ob.data
        uvl = me.uv_layers['UVMap']
        step = math.tau / n
        for p in me.polygons:
            if p.material_index != LETTERS:
                continue
            c = p.center
            j = round(math.atan2(-c.z, -c.y) / step) % n                       # which face (centred j steps down)
            # turning the drum +360/26 about +X carries the front face down and brings the one above round, so the
            # face j steps BELOW the window shows letter (n - j): letter k comes to -Y after 360k/26 deg, as the
            # docstring and socket say (the order had run backwards)
            band = (n - j) % n
            for li in p.loop_indices:
                v = me.vertices[me.loops[li].vertex_index].co
                a = math.atan2(-v.z, -v.y) / step
                d = ((a - j + n / 2) % n) - n / 2                                 # -0.5 at its upper edge, +0.5 lower
                frac = 0.0 if d < 0 else 1.0
                # band `band` of the strip (A at the top), across the drum along X, the face's upper edge at the band's
                # top: the letter stands upright (the letters had lain on their sides)
                uvl.data[li].uv = ((v.x + W / 2) / W, 1.0 - (band + frac) / n)
    ob = finish('SM_LetterDial', bm, coll, smooth_angle=10, uvfix=uvfix)
    mm.collider_box('COL_LetterDial', (-W / 2, -R, -R), (W / 2, R, R), coll)
    mm.socket('SOCKET_Face0', (0, -R, 0), coll, axis='x', faces=26, note='A at rest; letter k after 360*k/26 deg about +X')
    return ob


def modules():
    return [
        ('SM_ClockFace_Thirteen', build_clock_thirteen), ('SM_ClockHand_Quill', build_quill_hand),
        ('SM_Record78', build_record), ('SM_RecordSleeve', build_sleeve), ('SM_ScoreFolio', build_score),
        ('SM_Cruet', build_cruet), ('SM_SaltDish', build_salt_dish), ('SM_WickCoil', build_wick), ('SM_BlankPage', build_blank_page),
        ('SM_DelftPlate', build_delft_plate), ('SM_Bread_Cut', build_bread),
        ('SM_Bottle_Whiskey', lambda c: build_bottle(c, 'Whiskey')), ('SM_Bottle_Port', lambda c: build_bottle(c, 'Port')),
        ('SM_RollingCase', build_rolling_case), ('SM_Kettle', build_kettle), ('SM_Key_LampRoom', build_key),
        ('SM_LetterDial', build_letter_dial),
    ]


def names():
    return [n for n, _ in modules()]


def main(only=None, save_blend=False):
    mm.reset_scene()
    root = mm.collection('Props_17_22')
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
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_props_17_22.blend'))


def bake_export(name, size=None):
    for o in bpy.data.objects:
        if o.type == 'MESH':
            o.hide_render = o.name != name
    ob = bpy.data.objects[name]
    if not ob.data.materials[0].name.endswith('_Baked'):
        mm.bake_prop(ob, name, size or (1024 if max(ob.dimensions) > 1.5 else 512))
    return mm.glb_mesh_names(mm.export_glb(ob.users_collection[0], name))[0][0]
