# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Room props for rooms 9-24 that the block-outs placed as stand-ins
(docs/art-pipeline.md 4g): the puzzle pieces first. Same conventions as
build_bigrooms.py (origin at the base centre, front toward -Y, metres) and
the architecture materials plus a few flat ones.

Orrery         SM_Orrery (brass rings and planets on a turned base; SOCKET_Planet_n),
               SM_BrassCircle_6m (floor ring the orrery stands in),
               SM_HouseDial (12-faced brass drum, the twelve houses I-XII: one on each arm)
Still Room     SM_Alembic (copper cucurbit, head and beak on a brick stove; SOCKET_Flame)
Cipher Cabinet SM_CipherWheel (two brass discs, the inner one turns: SOCKET_Inner, 26 notches)
Dream Gallery  SM_Curtain_4m (heavy drawn curtain on a rail, for the alcoves)
Counting House SM_GreatBalance (beam balance, 2.2 m: SOCKET_PanL / SOCKET_PanR, SOCKET_Beam)
Hearth Hall    SM_Hearth_Great (4 m hearth, chimney breast to 6 m; SOCKET_Fire, SOCKET_Hob)
Lens Room      SM_LensStand (brass stand with a lens that tilts: SOCKET_Lens)
Automaton      SM_ClockFace_Wall (0.9 m dial, SOCKET_HourHand / SOCKET_MinuteHand)
Music Room     SM_BellFrame (oak frame) + SM_Bell_Drowned (bronze bell, SOCKET_Clapper),
               SM_Gramophone (horn gramophone, SOCKET_Record)
Also           SM_DrawerCabinet_1m (cipher drawers), SM_Stair_Tier_1_5m (memory theatre tiers),
               SM_ReturnsDoorModel (automaton H), SM_Wall_Round_R9_6 + SM_Gallery_Round_R9 (round room,
               45 deg segments about the room centre), SM_Backdrop_8m (theatre backdrop)

Output: art/blender/kit_props_9_24.blend, project/assets/models/SM_*.glb
(baked) and models/tiled/SM_*.glb (export_tiled).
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
COPPER, BRONZE, ENAMEL, VELVET, BRICK, EMBER, CLOTH = range(8, 15)
VERDIGRIS, SALT, FIREBACK, ALTAR_TOP, FLAME, LOG_EMBER = range(15, 21)


def materials():
    base = ba.materials()
    base[GLASS] = ba.clear_glass()                     # props' glass is clear, never the panes' glow
    return base + [
        mm.flat_material('copper', mm.srgb_to_linear('#B5653A'), rough=0.35, metal=0.9),
        mm.flat_material('bell_bronze', mm.srgb_to_linear('#6E5A2E'), rough=0.45, metal=0.85),
        mm.flat_material('dial_enamel', mm.srgb_to_linear('#ECE6D6'), rough=0.3),
        mm.flat_material('velvet_curtain', mm.srgb_to_linear('#5A1E24'), rough=0.95),
        mm.flat_material('stove_brick', mm.srgb_to_linear('#7A4A36'), rough=0.9),
        # cold ash, no glow (art's puzzle readability pass, 2026-11-28: the hearth's bed and the alembic's fire door
        # glowed orange while their fires were out, so the dark and lit states read the same; the lit state is game
        # core's flame, embers and light)
        mm.flat_material('ember_bed', mm.srgb_to_linear('#2B2623'), rough=0.95),
        mm.tiling_material('cloth'),
        mm.flat_material('verdigris', mm.srgb_to_linear('#5F8270'), rough=0.8),
        mm.flat_material('sea_salt', mm.srgb_to_linear('#D9D6CC'), rough=0.95),
        mm.sooty_brick_material(),
        mm.flat_material('altar_marble', mm.srgb_to_linear('#D9D1C3'), rough=0.35),
        mm.flame_gradient_material(z0=0.0, z1=0.85),
        mm.ember_material('log_ember', strength=2.0)]       # the hearth's fireback (was the stove's flat brick: a flat red plane)


def finish(name, bm, coll, smooth_angle=40):
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-5)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    ob = mm.new_object(name, bm, coll, materials())
    mm.box_uv(ob, grain={WOOD: 'long', OAK: 'long'})
    with bpy.context.temp_override(object=ob, active_object=ob, selected_objects=[ob], selected_editable_objects=[ob]):
        bpy.ops.object.shade_smooth_by_angle(angle=math.radians(smooth_angle))
    return ob


def torus(bm, centre, R, r, mat, seg=32, tube=6, axis=(0, 0, 1)):
    """A ring of short cylinders around `axis` (a cheap torus)."""
    c = Vector(centre)
    ax = Vector(axis).normalized()
    u = ax.orthogonal().normalized()
    v = ax.cross(u)
    pts = [c + (u * math.cos(2 * math.pi * k / seg) + v * math.sin(2 * math.pi * k / seg)) * R for k in range(seg)]
    for k in range(seg):
        mm.add_cylinder_between(bm, pts[k], pts[(k + 1) % seg], r, tube, mat, caps=False)


def sphere(bm, centre, r, mat, seg=12):
    before = set(bm.verts)
    prof = [(max(0.001, r * math.sin(math.pi * k / 8)), -r * math.cos(math.pi * k / 8)) for k in range(9)]
    mm.add_lathe(bm, prof, seg, mat)
    bmesh.ops.translate(bm, vec=Vector(centre), verts=bb.new_verts(bm, before))


# ------------------------------------------------------------------ orrery --
def build_orrery(coll):
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.001, 0), (0.55, 0), (0.55, 0.08), (0.35, 0.14), (0.12, 0.2), (0.08, 0.9), (0.14, 1.0), (0.001, 1.02)], 20, WOOD)
    sphere(bm, (0, 0, 1.25), 0.22, BRASS, 16)                                               # the sun
    mm.add_cylinder_between(bm, (0, 0, 1.0), (0, 0, 1.05), 0.05, 10, BRASS)
    for k, (R, rp, z) in enumerate(((0.45, 0.05, 1.22), (0.7, 0.07, 1.2), (0.95, 0.08, 1.18), (1.25, 0.06, 1.16), (1.55, 0.11, 1.14))):
        torus(bm, (0, 0, z), R, 0.008, BRASS, seg=40, tube=4)
        a = 0.9 * k + 0.4
        px, py = R * math.cos(a), R * math.sin(a)
        mm.add_cylinder_between(bm, (0, 0, 1.06), (px, py, 1.06), 0.012, 5, BRASS)
        mm.add_cylinder_between(bm, (px, py, 1.06), (px, py, z), 0.01, 5, BRASS)
        sphere(bm, (px, py, z), rp, [COPPER, ENAMEL, BRONZE, COPPER, BRASS][k], 10)
        mm.socket(f'SOCKET_Planet_{k + 1}', (px, py, z), coll, ring=k + 1, radius=R, turns=True,
                  dial='SM_HouseDial', faces=12, face0_deg=165.0, step_deg=30.0)
        # the arm's dial of twelve houses (art's puzzle pass, 2026-11-28: the dials were not seated): 0.6 of the way out
        # along the arm (clear of the sun and the rings), the drum's axle along the arm and its reading face (-Y) up, so
        # it reads from anywhere round the ring; a brass fork holds its axle
        d = Vector((math.cos(a), math.sin(a), 0.0))
        c = Vector((0.6 * px, 0.6 * py, 1.06 + 0.012 + 0.044))
        for s in (-1, 1):
            f = c + d * (s * 0.025)
            mm.add_cylinder_between(bm, (f.x, f.y, 1.06), (f.x, f.y, c.z), 0.005, 5, BRASS)
            mm.add_cylinder_between(bm, f, f + d * (s * 0.006), 0.009, 8, BRASS)
        e = mm.socket(f'SOCKET_HouseDial_{k + 1}', tuple(c), coll, holds='SM_HouseDial', arm=k + 1,
                      faces=12, face0_deg=165.0, step_deg=30.0, puzzle='orrery.set-the-arms',
                      note='the drum turns about the socket +X (along the arm); its -Y face is the reading face, up')
        yv = Vector((0.0, 0.0, -1.0))
        e.matrix_world = Matrix.Translation(c) @ Matrix((d, yv, d.cross(yv))).transposed().to_4x4()
    ob = finish('SM_Orrery', bm, coll)
    mm.collider_box('COL_Orrery_Base', (-0.55, -0.55, 0), (0.55, 0.55, 1.05), coll)
    mm.socket('SOCKET_Crank', (0.5, 0, 0.6), coll, use='orrery.crank')
    return ob


def build_house_dial(coll, n=12, r=0.04, w=0.04):
    """The Orrery's arm dial: a 12-faced brass drum on an axle along X, face i
    showing house i + 1 (I..XII, art/textures/props/house_dial.png). Face i is
    centred at 30i + 15 deg about +X from +Y toward +Z, so turning the drum by
    face0_deg - 30k (face0_deg = 165) brings face k (house k + 1) to -Y, the
    side that faces the viewer. Same convention as SM_DateWheel (10 faces, 162/36)."""
    bm = bmesh.new()
    r0 = [bm.verts.new((-w / 2, r * math.cos(2 * math.pi * i / n), r * math.sin(2 * math.pi * i / n))) for i in range(n)]
    r1 = [bm.verts.new((w / 2, v.co.y, v.co.z)) for v in r0]
    for i in range(n):
        j = (i + 1) % n
        bm.faces.new((r0[i], r1[i], r1[j], r0[j])).material_index = ENAMEL   # slot replaced by the dial strip below
    bm.faces.new(r0[::-1]).material_index = BRASS
    bm.faces.new(r1).material_index = BRASS
    ob = finish('SM_HouseDial', bm, coll, smooth_angle=10)
    key = 'MM_house_dial'
    m = bpy.data.materials.get(key) or bpy.data.materials.new(key)
    m.use_nodes = True
    nt = m.node_tree
    if not any(nd.type == 'TEX_IMAGE' for nd in nt.nodes):
        tex = nt.nodes.new('ShaderNodeTexImage')
        tex.image = bpy.data.images.load(os.path.join(mm.ART, 'textures', 'props', 'house_dial.png'), check_existing=True)
        uv = nt.nodes.new('ShaderNodeUVMap')
        uv.uv_map = 'UVMap'
        nt.links.new(uv.outputs['UV'], tex.inputs['Vector'])
        b = nt.nodes['Principled BSDF']
        nt.links.new(tex.outputs['Color'], b.inputs['Base Color'])
        b.inputs['Roughness'].default_value = 0.35
        b.inputs['Metallic'].default_value = 0.9
    m['mm_tile_m'] = 1.0
    m['mm_planar'] = True
    me = ob.data
    me.materials[ENAMEL] = m
    tau = 2 * math.pi
    for p in me.polygons:
        if p.material_index != ENAMEL:
            continue
        ac = math.atan2(p.center.z, p.center.y) % tau
        for li in p.loop_indices:
            v = me.vertices[me.loops[li].vertex_index].co
            a = math.atan2(v.z, v.y) % tau
            if a < ac - math.pi:
                a += tau
            elif a > ac + math.pi:
                a -= tau
            me.uv_layers[0].data[li].uv = ((v.x + w / 2) / w, 1 - a / tau)
    ob['faces'] = n
    ob['face0_deg'] = 165.0
    ob['step_deg'] = 30.0
    ob['labels'] = 'I II III IV V VI VII VIII IX X XI XII'
    mm.collider_box('COL_HouseDial', (-w / 2, -r, -r), (w / 2, r, r), coll, shape='capsule')
    return ob


def build_brass_circle(coll, R=3.0):
    bm = bmesh.new()
    seg = 64
    for r0, r1, mat in ((R - 0.12, R, BRASS), (R - 0.5, R - 0.44, BRASS)):
        for k in range(seg):
            a0, a1 = 2 * math.pi * k / seg, 2 * math.pi * (k + 1) / seg
            bb.hull(bm, [Vector((math.cos(a) * r, math.sin(a) * r, z)) for a in (a0, a1) for r in (r0, r1) for z in (0, 0.004)], mat)
    for k in range(12):                                                                     # the twelve houses
        a = 2 * math.pi * k / 12
        bb.hull(bm, [Vector((math.cos(a) * r + dx, math.sin(a) * r + dy, z)) for r in (R - 0.44, R - 0.12)
                     for dx, dy in ((-math.sin(a) * 0.02, math.cos(a) * 0.02), (math.sin(a) * 0.02, -math.cos(a) * 0.02)) for z in (0, 0.004)], BRASS)
    ob = finish('SM_BrassCircle_6m', bm, coll)
    mm.socket('SOCKET_Centre', (0, 0, 0.005), coll, holds='SM_Orrery')
    return ob


# -------------------------------------------------------------- still room --
def build_alembic(coll):
    bm = bmesh.new()
    mm.add_box(bm, (-0.35, -0.35, 0), (0.35, 0.35, 0.55), BRICK)                           # the stove
    mm.add_box(bm, (-0.15, -0.36, 0.08), (0.15, -0.34, 0.3), EMBER)                        # fire door glow
    mm.add_lathe(bm, [(0.001, 0.55), (0.22, 0.58), (0.27, 0.72), (0.24, 0.86), (0.1, 0.95), (0.08, 1.0)], 16, COPPER)   # cucurbit
    mm.add_lathe(bm, [(0.08, 1.0), (0.18, 1.06), (0.2, 1.16), (0.12, 1.26), (0.001, 1.3)], 16, COPPER)                   # head
    mm.add_cylinder_between(bm, (0.18, 0, 1.12), (0.62, 0, 0.82), 0.025, 8, COPPER)                                       # beak
    before = set(bm.verts)
    mm.add_lathe(bm, [(0.001, 0), (0.1, 0.0), (0.13, 0.08), (0.1, 0.18), (0.04, 0.24), (0.035, 0.28)], 12, GLASS)        # receiver
    bmesh.ops.translate(bm, vec=Vector((0.66, 0, 0.55)), verts=bb.new_verts(bm, before))
    ob = finish('SM_Alembic', bm, coll)
    mm.collider_box('COL_Alembic', (-0.35, -0.35, 0), (0.8, 0.35, 1.3), coll)
    mm.socket('SOCKET_Flame', (0, -0.3, 0.2), coll, colour='#FF8A3D', intensity=1.2, range=3)
    mm.socket('SOCKET_Receiver', (0.66, 0, 0.84), coll, holds='a drop')
    return ob


# ----------------------------------------------------------- cipher wheel --
def build_cipher_wheel(coll):
    """Two brass discs on a walnut block, set flat on a desk: the outer ring
    has 26 letter cells, the inner disc turns (SOCKET_Inner, 26 steps)."""
    bm = bmesh.new()
    mm.add_box(bm, (-0.2, -0.2, 0), (0.2, 0.2, 0.03), WOOD)
    mm.add_lathe(bm, [(0.001, 0.03), (0.18, 0.03), (0.18, 0.04), (0.12, 0.042), (0.001, 0.042)], 32, BRASS)
    mm.add_lathe(bm, [(0.001, 0.043), (0.115, 0.043), (0.115, 0.05), (0.001, 0.052)], 32, BRONZE)
    for k in range(26):
        a = 2 * math.pi * k / 26
        for r0, r1, z in ((0.125, 0.175, 0.041), (0.07, 0.11, 0.051)):
            mm.add_box(bm, (math.cos(a) * r0 - 0.002, math.sin(a) * r0 - 0.002, z), (math.cos(a) * r1 + 0.002, math.sin(a) * r1 + 0.002, z + 0.002), IRON)
    mm.add_cylinder_between(bm, (0, 0, 0.052), (0, 0, 0.065), 0.012, 10, BRASS)
    ob = finish('SM_CipherWheel', bm, coll)
    mm.collider_box('COL_CipherWheel', (-0.2, -0.2, 0), (0.2, 0.2, 0.065), coll)
    mm.socket('SOCKET_Inner', (0, 0, 0.05), coll, axis='z', steps=26, turns=True, use='cipher-cabinet.wheel')
    return ob


# ----------------------------------------------------------------- curtain --
def build_curtain(coll, W=4.0, H=5.5):
    bm = bmesh.new()
    mm.add_cylinder_between(bm, (-W / 2 - 0.1, -0.1, H + 0.05), (W / 2 + 0.1, -0.1, H + 0.05), 0.03, 8, BRASS)
    for side in (-1, 1):                                                                    # two drawn panels with folds
        folds = 7
        for k in range(folds):
            xa, xb = sorted((side * (W / 2 - 0.11 * k), side * (W / 2 - 0.11 * (k + 1))))
            d = 0.06 if k % 2 else 0.0
            mm.add_box(bm, (xa, -0.16 - d, 0.02), (xb, -0.1 - d, H), VELVET)
        torus(bm, (side * (W / 2 - 0.4), -0.18, 1.1), 0.12, 0.015, BRASS, seg=16, axis=(0, 1, 0))  # tie-back
    ob = finish('SM_Curtain_4m', bm, coll, smooth_angle=60)
    mm.collider_box('COL_Curtain_4m', (-W / 2, -0.25, 0), (W / 2, -0.05, H), coll)
    mm.socket('SOCKET_Draw', (0, -0.15, 1.5), coll, use='draw', open=True)
    return ob


# ---------------------------------------------------------- great balance --
def build_great_balance(coll):
    """A merchant's beam balance: oak plinth, iron pillar, a 2.2 m brass beam
    with chained pans. SOCKET_Beam tilts (deg), the pans hold weights/ledgers."""
    bm = bmesh.new()
    mm.add_box(bm, (-0.5, -0.35, 0), (0.5, 0.35, 0.15), OAK)
    mm.add_cylinder_between(bm, (0, 0, 0.15), (0, 0, 1.75), 0.05, 10, IRON)
    mm.add_lathe(bm, [(0.001, 1.75), (0.09, 1.75), (0.06, 1.85), (0.001, 1.9)], 10, BRASS)
    mm.add_box(bm, (-1.1, -0.025, 1.78), (1.1, 0.025, 1.84), BRASS)                          # the beam
    for sx in (-1, 1):
        x = sx * 1.05
        for a in range(3):
            ang = 2 * math.pi * a / 3
            mm.add_cylinder_between(bm, (x, 0, 1.78), (x + 0.2 * math.cos(ang), 0.2 * math.sin(ang), 1.05), 0.006, 4, IRON, caps=False)
        before = set(bm.verts)
        mm.add_lathe(bm, [(0.001, 1.0), (0.24, 1.02), (0.26, 1.08), (0.001, 1.05)], 20, BRASS)          # pan
        bmesh.ops.translate(bm, vec=Vector((x, 0, 0)), verts=bb.new_verts(bm, before))
    ob = finish('SM_GreatBalance', bm, coll)
    mm.collider_box('COL_GreatBalance', (-1.15, -0.35, 0), (1.15, 0.35, 1.9), coll)
    mm.socket('SOCKET_Beam', (0, 0, 1.81), coll, axis='y', tilt_max_deg=12)
    mm.socket('SOCKET_PanL', (-1.05, 0, 1.05), coll, holds='weights or a ledger')
    mm.socket('SOCKET_PanR', (1.05, 0, 1.05), coll, holds='weights or a ledger')
    return ob


# ------------------------------------------------------------ great hearth --
def build_hearth(coll, W=4.0):
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2, -0.9, 0), (W / 2, 0, 0.15), STONE)                              # hearthstone
    for sx in (-1, 1):
        mm.add_box(bm, (sx * W / 2 - (0.45 if sx > 0 else 0), -0.6, 0.15), (sx * W / 2 + (0.45 if sx < 0 else 0), 0, 2.2), STONE)
    mm.add_box(bm, (-W / 2, -0.7, 2.2), (W / 2, 0, 2.6), OAK)                               # bressumer beam
    mm.add_box(bm, (-W / 2 + 0.2, -0.55, 2.6), (W / 2 - 0.2, 0, 6.0), PLASTER)               # chimney breast
    mm.add_box(bm, (-W / 2 + 0.45, -0.05, 0.15), (W / 2 - 0.45, 0, 2.2), FIREBACK)           # fireback
    mm.add_box(bm, (-0.9, -0.55, 0.15), (0.9, -0.15, 0.3), EMBER)                            # the bed (dark until laid)
    for sx in (-0.7, 0.7):
        mm.add_cylinder_between(bm, (sx, -0.5, 0.15), (sx, -0.5, 0.55), 0.03, 6, IRON)      # firedogs
        mm.add_cylinder_between(bm, (sx, -0.5, 0.45), (sx, -0.1, 0.35), 0.025, 6, IRON)
    mm.add_cylinder_between(bm, (-1.4, -0.3, 1.6), (1.4, -0.3, 1.6), 0.025, 6, IRON)         # crane bar
    ob = finish('SM_Hearth_Great', bm, coll, smooth_angle=30)
    mm.collider_box('COL_Hearth_Great', (-W / 2, -0.9, 0), (W / 2, 0, 0.15), coll)
    mm.collider_box('COL_Hearth_Breast', (-W / 2, -0.6, 2.2), (W / 2, 0, 6.0), coll)
    mm.socket('SOCKET_Fire', (0, -0.35, 0.35), coll, use='hearth-hall.lay', colour='#FF8A3D', intensity=3.2, range=14)
    mm.socket('SOCKET_Hob', (0, -0.3, 1.55), coll, holds='a kettle or pot')
    return ob


# -------------------------------------------------------------- lens stand --
def build_lens_stand(coll):
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.001, 0), (0.09, 0), (0.09, 0.02), (0.03, 0.04), (0.015, 0.05)], 14, BRASS)
    mm.add_cylinder_between(bm, (0, 0, 0.05), (0, 0, 0.22), 0.01, 8, BRASS)
    torus(bm, (0, 0, 0.3), 0.08, 0.008, BRASS, seg=24, axis=(0, 1, 0))
    mm.add_cylinder_between(bm, (0, -0.004, 0.3), (0, 0.004, 0.3), 0.075, 20, GLASS)
    for sx in (-1, 1):
        mm.add_cylinder_between(bm, (sx * 0.09, 0, 0.22), (sx * 0.09, 0, 0.3), 0.006, 6, BRASS)
    mm.add_cylinder_between(bm, (-0.09, 0, 0.22), (0.09, 0, 0.22), 0.006, 6, BRASS)
    ob = finish('SM_LensStand', bm, coll, smooth_angle=50)
    mm.collider_box('COL_LensStand', (-0.1, -0.09, 0), (0.1, 0.09, 0.39), coll)
    mm.socket('SOCKET_Lens', (0, 0, 0.3), coll, axis='x', tilts=True, use='lens-room.align')
    return ob


# -------------------------------------------------------------- clock face --
def build_clock_face(coll, R=0.45):
    """A wall dial (back at y = 0, face toward -Y) with separate-looking hands:
    SOCKET_HourHand / SOCKET_MinuteHand turn about Y."""
    bm = bmesh.new()
    rx = Matrix.Rotation(math.radians(90), 4, 'X')
    before = set(bm.verts)
    mm.add_lathe(bm, [(0.001, 0), (R + 0.06, 0), (R + 0.06, 0.05), (R, 0.06), (0.001, 0.06)], 40, OAK)
    bmesh.ops.transform(bm, matrix=rx, verts=bb.new_verts(bm, before))
    before = set(bm.verts)
    mm.add_lathe(bm, [(0.001, 0.06), (R - 0.01, 0.06), (R - 0.01, 0.065), (0.001, 0.065)], 40, ENAMEL)
    bmesh.ops.transform(bm, matrix=rx, verts=bb.new_verts(bm, before))
    for k in range(12):
        a = 2 * math.pi * k / 12
        r0 = R - (0.09 if k % 3 == 0 else 0.06)
        mm.add_box(bm, (math.sin(a) * r0 - 0.008, -0.07, math.cos(a) * r0 - 0.008), (math.sin(a) * (R - 0.03) + 0.008, -0.065, math.cos(a) * (R - 0.03) + 0.008), IRON)
    mm.add_box(bm, (-0.012, -0.08, -0.02), (0.012, -0.072, R * 0.55), IRON)                   # hour hand (to 12)
    mm.add_box(bm, (-0.008, -0.088, -0.02), (0.008, -0.08, R * 0.82), IRON)                   # minute hand
    mm.add_cylinder_between(bm, (0, -0.065, 0), (0, -0.095, 0), 0.02, 10, BRASS)
    ob = finish('SM_ClockFace_Wall', bm, coll)
    mm.collider_box('COL_ClockFace_Wall', (-R - 0.06, -0.1, -R - 0.06), (R + 0.06, 0, R + 0.06), coll)
    mm.socket('SOCKET_HourHand', (0, -0.076, 0), coll, axis='y', turns=True)
    mm.socket('SOCKET_MinuteHand', (0, -0.084, 0), coll, axis='y', turns=True)
    return ob


# --------------------------------------------------------- bell and frame --
def build_bell_frame(coll):
    bm = bmesh.new()
    for sx in (-1, 1):
        mm.add_box(bm, (sx * 1.3 - 0.15, -0.6, 0), (sx * 1.3 + 0.15, 0.6, 0.3), STONE)
        mm.add_box(bm, (sx * 1.3 - 0.12, -0.12, 0.3), (sx * 1.3 + 0.12, 0.12, 4.2), OAK)
        for sy in (-1, 1):                                                                  # raking braces
            mm.add_cylinder_between(bm, (sx * 1.3, sy * 0.5, 0.3), (sx * 1.3, sy * 0.1, 2.3), 0.06, 6, OAK)
    mm.add_box(bm, (-1.45, -0.15, 4.2), (1.45, 0.15, 4.5), OAK)                               # headstock
    ob = finish('SM_BellFrame', bm, coll, smooth_angle=25)
    for sx in (-1, 1):
        mm.collider_box(f'COL_BellFrame_{"L" if sx < 0 else "R"}', (sx * 1.3 - 0.15, -0.6, 0), (sx * 1.3 + 0.15, 0.6, 4.5), coll)
    mm.socket('SOCKET_Bell', (0, 0, 4.2), coll, holds='SM_Bell_Drowned')
    return ob


def build_bell(coll):
    """The drowned bell: bronze, green with salt, hung from its crown at the
    origin (z = 0 at the headstock, the bell below)."""
    bm = bmesh.new()
    prof = [(0.001, 0), (0.12, 0), (0.12, -0.08), (0.28, -0.14), (0.36, -0.5), (0.42, -0.95), (0.55, -1.15), (0.56, -1.2),
            (0.5, -1.2), (0.4, -1.0), (0.32, -0.55), (0.24, -0.2), (0.001, -0.18)]
    mm.add_lathe(bm, prof, 28, BRONZE)
    mm.add_cylinder_between(bm, (0, 0, -0.2), (0, 0, -0.95), 0.02, 6, IRON)
    sphere(bm, (0, 0, -1.0), 0.07, IRON, 10)
    # green with salt: verdigris crust in patches round the lip, a few salt crusts on it
    # (flattened blobs on the surface; the old cream boxes cut through the lip and read as white triangles)
    def rad(z):                                                                              # the bell's outer radius at z
        pts = [(0.42, -0.95), (0.55, -1.15), (0.56, -1.2)]
        for (r0, z0), (r1, z1) in zip(pts, pts[1:]):
            if z1 <= z <= z0:
                return r0 + (r1 - r0) * (z0 - z) / (z0 - z1)
        return 0.42
    def blob(a, z, w, h, mat, th=0.01):
        before = set(bm.verts)
        sphere(bm, (0, 0, 0), 1.0, mat, 10)
        r = rad(z)
        tilt = math.atan2(0.13, 0.2)                                                         # lie on the flaring skirt
        m = Matrix.Translation((math.cos(a) * r, math.sin(a) * r, z)) @ Matrix.Rotation(a, 4, 'Z')             @ Matrix.Rotation(-tilt, 4, 'Y') @ Matrix.Diagonal((th, w, h, 1))
        for v in bb.new_verts(bm, before):
            v.co = m @ v.co
    import random
    rng = random.Random(9)
    for k in range(16):                                                                      # verdigris crust in patches
        blob(2 * math.pi * k / 16 + rng.uniform(-0.1, 0.1), rng.uniform(-1.17, -1.07), rng.uniform(0.06, 0.12),
             rng.uniform(0.03, 0.06), VERDIGRIS, 0.012)
    for k in range(6):                                                                       # salt on the crust
        blob(2 * math.pi * k / 6 + 0.4, rng.uniform(-1.15, -1.09), rng.uniform(0.02, 0.035), rng.uniform(0.015, 0.025), SALT, 0.018)
    ob = finish('SM_Bell_Drowned', bm, coll)
    mm.collider_hull('COL_Bell_Drowned', [Vector((math.cos(2 * math.pi * k / 12) * r, math.sin(2 * math.pi * k / 12) * r, z))
                                          for k in range(12) for r, z in ((0.14, 0), (0.56, -1.2))], coll)
    mm.socket('SOCKET_Clapper', (0, 0, -1.0), coll, swings=True, use='music-room.peal')
    return ob


def build_gramophone(coll):
    bm = bmesh.new()
    mm.add_box(bm, (-0.2, -0.2, 0), (0.2, 0.2, 0.14), WOOD)
    mm.add_lathe(bm, [(0.001, 0.14), (0.16, 0.14), (0.16, 0.155), (0.001, 0.155)], 24, IRON)  # turntable + record
    mm.add_cylinder_between(bm, (0.15, 0.15, 0.14), (0.15, 0.15, 0.25), 0.012, 6, BRASS)
    mm.add_cylinder_between(bm, (0.15, 0.15, 0.25), (0.05, 0.02, 0.2), 0.01, 6, BRASS)
    before = set(bm.verts)
    mm.add_lathe(bm, [(0.02, 0), (0.03, 0.12), (0.06, 0.24), (0.14, 0.34), (0.26, 0.4)], 20, BRASS, cap_top=False, cap_bottom=False)
    bmesh.ops.transform(bm, matrix=Matrix.Translation((0.15, 0.15, 0.25)) @ Matrix.Rotation(math.radians(-60), 4, 'X') @ Matrix.Rotation(math.radians(20), 4, 'Y'),
                        verts=bb.new_verts(bm, before))
    mm.add_cylinder_between(bm, (0.2, -0.05, 0.08), (0.27, -0.05, 0.08), 0.008, 6, BRASS)   # crank
    ob = finish('SM_Gramophone', bm, coll)
    mm.collider_box('COL_Gramophone', (-0.2, -0.2, 0), (0.2, 0.2, 0.16), coll)
    mm.socket('SOCKET_Record', (0, 0, 0.156), coll, holds='a record', use='music-room.play')
    return ob


# ------------------------------------------------- the remaining stand-ins --
def build_drawer_cabinet(coll, W=1.0, H=2.25, D=0.6):
    """One bay of the Cipher Cabinet's drawer wall: a wardrobe-sized drawer
    (stack two for the 26) with a brass letter plate and pull. SOCKET_Drawer
    slides out along -Y; SOCKET_Letter is the plate (the letter is a label)."""
    bm = bmesh.new()
    t = 0.04
    for sx in (-1, 1):
        mm.add_box(bm, (sx * W / 2 - (t if sx > 0 else 0), -D, 0), (sx * W / 2 + (t if sx < 0 else 0), 0, H), WOOD)
    mm.add_box(bm, (-W / 2, -D, H - t), (W / 2, 0, H), WOOD)
    mm.add_box(bm, (-W / 2, -D, 0), (W / 2, 0, 0.08), WOOD)
    mm.add_box(bm, (-W / 2, -0.02, 0), (W / 2, 0, H), WOOD)
    mm.add_box(bm, (-W / 2 + t, -D - 0.02, 0.1), (W / 2 - t, -D + 0.01, H - t - 0.02), OAK)    # the drawer front
    mm.add_box(bm, (-W / 2 + 0.1, -D - 0.035, 0.2), (W / 2 - 0.1, -D - 0.02, H - 0.2), WOOD)     # raised panel
    mm.add_box(bm, (-0.1, -D - 0.05, H * 0.62), (0.1, -D - 0.035, H * 0.62 + 0.14), BRASS)       # letter plate
    mm.add_cylinder_between(bm, (-0.12, -D - 0.06, H * 0.45), (0.12, -D - 0.06, H * 0.45), 0.012, 8, BRASS)
    for x in (-0.12, 0.12):
        mm.add_cylinder_between(bm, (x, -D - 0.06, H * 0.45), (x, -D - 0.02, H * 0.45), 0.01, 6, BRASS)
    ob = finish('SM_DrawerCabinet_1m', bm, coll, smooth_angle=30)
    mm.collider_box('COL_DrawerCabinet_1m', (-W / 2, -D, 0), (W / 2, 0, H), coll)
    mm.socket('SOCKET_Drawer', (0, -D, 0.1), coll, slides=[0, -0.5, 0], use='cipher-cabinet.drawer')
    mm.socket('SOCKET_Letter', (0, -D - 0.05, H * 0.62 + 0.07), coll, label=True)
    return ob


def build_tier_stair(coll, rise=1.5, W=1.2, steps=8, going=0.3):
    """A short oak stair for one 1.5 m tier (the Memory Theatre), one rail.
    Origin at the foot, climbs +Y to SOCKET_StairTop at (0, run, rise)."""
    bm = bmesh.new()
    r, L = rise / steps, steps * going
    for i in range(steps):
        mm.add_box(bm, (-W / 2, i * going, 0), (W / 2, (i + 1) * going + 0.02, (i + 1) * r), OAK, skip=('-z',))
    x = W / 2 + 0.03
    mm.add_cylinder_between(bm, (x, 0, 0.95), (x, L, rise + 0.95), 0.03, 8, WOOD)
    for i in range(0, steps + 1, 2):
        y = i * going
        mm.add_cylinder_between(bm, (x, y, i * r), (x, y, i * r + 0.95), 0.02, 6, WOOD, caps=False)
    ob = finish('SM_Stair_Tier_1_5m', bm, coll, smooth_angle=10)
    # the collider runs under the step noses; its foot is carried down the same slope to the floor (a toe of
    # r * L / (rise - r) before the first riser), so a keeper walks on instead of popping up a riser (FP-4, 2026-12-14)
    toe = r * L / (rise - r)
    mm.collider_hull('COL_Stair_Tier_1_5m', [Vector((xx, y, z)) for xx in (-W / 2, W / 2) for y, z in ((-toe, 0), (L, rise), (L, 0))], coll)
    mm.socket('SOCKET_StairTop', (0, L, rise), coll, rise=rise, run=L)
    return ob


def build_returns_model(coll):
    """The cutaway model of the Returns door (Automaton Workshop H): a narrow
    walnut-and-brass door on a plinth, cut open to show the slot, tongue, the
    wheel and counterweight (parts A-F), under a glass bell (the jar itself
    is left to a glass shader: SOCKET_Bell marks it); the card lies beside it (SOCKET_Card)."""
    bm = bmesh.new()
    mm.add_box(bm, (-0.35, -0.25, 0), (0.35, 0.25, 0.08), WOOD)
    mm.add_box(bm, (-0.12, -0.04, 0.08), (0.12, 0.04, 0.62), WOOD)                            # the door, walnut
    mm.add_box(bm, (-0.13, -0.05, 0.08), (0.13, 0.05, 0.1), BRASS)
    mm.add_box(bm, (-0.13, -0.05, 0.6), (0.13, 0.05, 0.63), BRASS)
    mm.add_box(bm, (-0.05, -0.045, 0.47), (0.05, -0.04, 0.485), IRON)                         # A the slot
    mm.add_box(bm, (-0.03, -0.06, 0.42), (0.03, -0.04, 0.45), BRASS)                          # B the tongue
    before = set(bm.verts)
    mm.add_lathe(bm, [(0.001, -0.005), (0.07, -0.005), (0.07, 0.005), (0.001, 0.005)], 20, BRASS)   # D the wheel
    bmesh.ops.transform(bm, matrix=Matrix.Translation((0.0, -0.05, 0.3)) @ Matrix.Rotation(math.radians(90), 4, 'X'),
                        verts=bb.new_verts(bm, before))
    for k in range(20):
        a = 2 * math.pi * k / 20
        mm.add_box(bm, (math.cos(a) * 0.07 - 0.004, -0.055, 0.3 + math.sin(a) * 0.07 - 0.004),
                   (math.cos(a) * 0.08 + 0.004, -0.045, 0.3 + math.sin(a) * 0.08 + 0.004), BRASS)
    mm.add_cylinder_between(bm, (0.09, -0.05, 0.36), (0.09, -0.05, 0.16), 0.004, 5, IRON)     # E the counterweight
    mm.add_box(bm, (0.075, -0.065, 0.12), (0.105, -0.035, 0.16), IRON)
    torus(bm, (0, 0, 0.085), 0.3, 0.01, BRASS, seg=24)                         # the bell jar's brass foot ring
    ob = finish('SM_ReturnsDoorModel', bm, coll)
    mm.collider_box('COL_ReturnsDoorModel', (-0.35, -0.3, 0), (0.35, 0.3, 0.8), coll)
    mm.socket('SOCKET_Bell', (0, 0, 0.08), coll, lifts=True)
    mm.socket('SOCKET_Card', (0.25, -0.18, 0.08), coll, holds='the-returns-model-card')
    return ob


def _arc(r, z, a0, a1, seg):
    return [Vector((math.sin(a0 + (a1 - a0) * k / seg) * r, math.cos(a0 + (a1 - a0) * k / seg) * r, z)) for k in range(seg + 1)]


def build_round_wall(coll, R=9.0, H=6.0, arc=45.0, name='SM_Wall_Round_R9_6'):
    """One 45 deg segment of a round room's wall, radius R to the inner face,
    plaster above a wainscot. Origin at the room centre; the segment spans
    -22.5..+22.5 deg about +Y, so eight at yaw 0, 45 ... 315 close the circle."""
    bm = bmesh.new()
    seg, t = 12, 0.3
    a0, a1 = math.radians(-arc / 2), math.radians(arc / 2)
    for (r_in, r_out, z0, z1, mat) in ((R, R + t, 0, H, PLASTER), (R - 0.03, R, 0, 2.4, WOOD)):
        rings = [_arc(r_in, z0, a0, a1, seg), _arc(r_in, z1, a0, a1, seg), _arc(r_out, z1, a0, a1, seg), _arc(r_out, z0, a0, a1, seg)]
        vs = [[bm.verts.new(p) for p in rr] for rr in rings]
        for a, b in ((0, 1), (1, 2), (2, 3), (3, 0)):
            for k in range(seg):
                f = bm.faces.new((vs[a][k], vs[a][k + 1], vs[b][k + 1], vs[b][k]))
                f.material_index = mat
        for e in (0, seg):
            f = bm.faces.new([vs[i][e] for i in range(4)])
            f.material_index = mat
    ob = finish(name, bm, coll, smooth_angle=20)
    # ROUND COLLISION (one hull between the segment's ends lay on the chord, 0.69 m inside the visible wall mid-segment):
    # six thin hulls, each 7.5 deg of the wall from its inner face out, within 2 cm of the curve
    n = 6
    for i in range(n):
        ai, aj = a0 + (a1 - a0) * i / n, a0 + (a1 - a0) * (i + 1) / n
        mm.collider_hull(f'COL_{name[3:]}_{i}', [Vector((math.sin(a) * r, math.cos(a) * r, z)) for a in (ai, aj) for r in (R, R + t)
                                                  for z in (0, H)], coll)
    return ob


def build_round_gallery(coll, R=9.0, D=2.0, arc=45.0, name='SM_Gallery_Round_R9'):
    """A 45 deg segment of gallery walkway round the inside of the round wall
    (outer edge at R, inner at R - D); its railing is SM_Gallery_Round_R9_Rail. Origin at the room
    centre, walk surface at z = 0 (place it at the gallery height)."""
    bm = bmesh.new()
    seg, th = 12, 0.2
    a0, a1 = math.radians(-arc / 2), math.radians(arc / 2)
    rings = [_arc(R - D, 0, a0, a1, seg), _arc(R, 0, a0, a1, seg), _arc(R, -th, a0, a1, seg), _arc(R - D, -th, a0, a1, seg)]
    vs = [[bm.verts.new(p) for p in rr] for rr in rings]
    for a, b, mat in ((0, 1, OAK), (1, 2, WOOD), (2, 3, WOOD), (3, 0, WOOD)):
        for k in range(seg):
            f = bm.faces.new((vs[a][k], vs[b][k], vs[b][k + 1], vs[a][k + 1]))
            f.material_index = mat
    # its rail is SM_Gallery_Round_R9_Rail, laid on it, which stops a body
    ob = finish(name, bm, coll, smooth_angle=25)
    # ROUND COLLISION (one hull between the segment's ends left the walkway's outer 0.69 m mid-segment with no floor and
    # overhung its inner edge by 0.53 m): six hulls, each 7.5 deg of the walkway, within 2 cm of its curves
    n = 6
    for i in range(n):
        ai, aj = a0 + (a1 - a0) * i / n, a0 + (a1 - a0) * (i + 1) / n
        mm.collider_hull(f'COL_{name[3:]}_{i}', [Vector((math.sin(a) * r, math.cos(a) * r, z)) for a in (ai, aj) for r in (R - D, R)
                                                  for z in (-th, 0)], coll)
    return ob


GALLERY_RAIL_R, GALLERY_RAIL_H = 0.05, 1.0     # the rail's line: 0.05 m in from the walkway's inner edge, its top 1 m up


def build_round_gallery_rail(coll, R=9.0, D=2.0, arc=45.0, name='SM_Gallery_Round_R9_Rail'):
    """The rail along one SM_Gallery_Round_R9 segment's inner edge, with collision (the segment's own rail was only to look
    at, and the edge dropped 3 to 9 m). Placed like the segment: origin at the room centre, walk surface at z = 0, the
    same yaw; laid on each plain segment, not on the _Well pieces (their own rail keeps the spiral's arrival open)."""
    bm = bmesh.new()
    seg = 12
    a0, a1 = math.radians(-arc / 2), math.radians(arc / 2)
    rr = R - D + GALLERY_RAIL_R
    rail = _arc(rr, GALLERY_RAIL_H, a0, a1, seg)
    for k in range(seg):
        mm.add_cylinder_between(bm, rail[k], rail[k + 1], 0.03, 6, WOOD, caps=False)
    for p in _arc(rr, 0, a0, a1, seg)[::2]:
        mm.add_cylinder_between(bm, p, p + Vector((0, 0, GALLERY_RAIL_H)), 0.018, 6, WOOD, caps=False)
    ob = finish(name, bm, coll, smooth_angle=25)
    n = 6                                                   # six slabs, each 7.5 deg, within 1 cm of the curve
    for i in range(n):
        ai, aj = a0 + (a1 - a0) * i / n, a0 + (a1 - a0) * (i + 1) / n
        mm.collider_hull(f'COL_{name[3:]}_{i}', [Vector((math.sin(a) * r, math.cos(a) * r, z)) for a in (ai, aj)
                                                  for r in (rr - 0.03, rr + 0.03) for z in (0.0, GALLERY_RAIL_H + 0.03)], coll)
    return ob


def build_round_gallery_end(coll, R=9.0, D=2.0, arc=45.0, name='SM_Gallery_Round_R9_End'):
    """A rail across a segment's cut end, where the ring stops (at +3 over the entrance): radial, from the inner rail to the
    wall, 0.05 m in from the end. Placed like the segment whose end it closes: SM_Gallery_Round_R9_End on the segment's
    +22.5 deg end (a = +arc/2, measured from +Y toward +X), SM_Gallery_Round_R9_End_B on its -22.5 deg end."""
    sgn = -1 if name.endswith('_B') else 1
    bm = bmesh.new()
    rr0, rr1 = R - D + GALLERY_RAIL_R, R - 0.05
    a = sgn * (math.radians(arc / 2) - GALLERY_RAIL_R / (R - D / 2))
    at = lambda r, z: Vector((math.sin(a) * r, math.cos(a) * r, z))
    n = 4
    for k in range(n):
        mm.add_cylinder_between(bm, at(rr0 + (rr1 - rr0) * k / n, GALLERY_RAIL_H), at(rr0 + (rr1 - rr0) * (k + 1) / n, GALLERY_RAIL_H),
                                0.03, 6, WOOD, caps=False)
    for k in range(n + 1):
        r = rr0 + (rr1 - rr0) * k / n
        mm.add_cylinder_between(bm, at(r, 0), at(r, GALLERY_RAIL_H), 0.018, 6, WOOD, caps=False)
    ob = finish(name, bm, coll, smooth_angle=25)
    side = Vector((math.cos(a), -math.sin(a), 0.0)) * 0.03
    mm.collider_hull(f'COL_{name[3:]}_0', [at(r, z) + side * s2 for r in (rr0, rr1) for z in (0.0, GALLERY_RAIL_H + 0.03)
                                            for s2 in (-1, 1)], coll)
    return ob


# THE GALLERY OVER A SPIRAL (Flett's Shelves: its iron spirals stand in the gallery band, R 0.9 m at 7.6 m from the room
# centre, and the ring above was solid, so a keeper climbing met its underside 2.8 m up at the fifth step). The same
# segment with a WELL over the spiral: the floor is cut away over the part of the climb a head passes under (the treads
# from step 4 on) and kept over the stair's gap and its first steps, where it is the landing the top step walks out onto.
# The spiral kit's frame: its first step's leading edge at 0 deg (atan2(y, x), Blender), climbing counter-clockwise, the
# top step ending at 306 deg. In the segment's frame the spiral stands at (0, WELL_R); the floor kept is the spiral's
# 306..420 deg, which is the wedge `keep` round the well's centre: (k0, k0 + 114) with k0 = 306 + the spiral's yaw - the
# segment's yaw. Two variants, so each of Flett's spirals lands on floor and clear of the ring's bookcases (which stay
# where the house's shelving put them: moving one re-splits its timeline and an old save loses its books' slots):
# _Well for a spiral turned to the segment's yaw - 225 (k0 81), _Well_B for one turned to the segment's yaw + 15 (k0 321)
WELL_R, WELL_HOLE = 7.6, 1.0
WELL_VARIANTS = {'SM_Gallery_Round_R9_Well': (81.0, 195.0), 'SM_Gallery_Round_R9_Well_B': (321.0, 435.0)}
WELL_COLUMN = 0.12          # the floor stops this far round the spiral's column
WELL_RAIL_OPEN = 40.0       # the well's rail stops this far before the top step: there the treads are within 0.3 m of the floor


def gallery_well_outline(keep, R=9.0, D=2.0, arc=45.0, rc=WELL_R, rh=WELL_HOLE):
    """The floor's outline (x, y), in order round it: the segment's band less the well's sector (the disc of radius rh at
    (0, rc) from keep[1] round to keep[0] + 360 deg), and the angles (in that sweep) where the well's edge meets the
    inner edge."""
    ri, h = R - D, math.radians(arc / 2)
    h0, h1 = keep[1], keep[0] + 360                                             # the well's sector
    s = (ri * ri - rh * rh - rc * rc) / (2 * rc * rh)           # the well's edge crosses the inner edge at sin t = s
    t_in = []
    for t in (math.degrees(math.pi - math.asin(s)), math.degrees(2 * math.pi + math.asin(s))):   # ~220, ~320
        while t < h0:
            t += 360
        while t > h1:
            t -= 360
        assert h0 < t < h1, (keep, t)
        t_in.append(t)
    t_in.sort()
    well = lambda t: (rh * math.cos(math.radians(t)), rc + rh * math.sin(math.radians(t)))
    inner = lambda x: math.asin(x / ri)
    ring = lambda r, a0, a1, n: [(math.sin(a0 + (a1 - a0) * k / n) * r, math.cos(a0 + (a1 - a0) * k / n) * r) for k in range(n + 1)]
    steps = lambda t0, t1: [well(t0 + (t1 - t0) * k / max(1, round(abs(t1 - t0) / 4))) for k in range(max(1, round(abs(t1 - t0) / 4)) + 1)]
    xr, xl = well(t_in[1])[0], well(t_in[0])[0]
    out = ring(R, -h, h, 12)                                                    # the outer edge, left to right
    out += ring(ri, h, inner(xr), 6)                                            # the inner edge, right end to the well
    out += steps(t_in[1], h1)                                                   # round the well to the top step
    col = lambda t: (WELL_COLUMN * math.cos(math.radians(t)), rc + WELL_COLUMN * math.sin(math.radians(t)))
    out += [col(keep[0] + (keep[1] - keep[0]) * k / 8) for k in range(9)]       # round the column (the wedge's point)
    out += steps(h0, t_in[0])                                                   # round the well from the low steps
    out += ring(ri, inner(xl), -h, 6)                                           # the inner edge, the well to the left end
    o = []
    for p in out:
        if not o or (abs(p[0] - o[-1][0]) > 1e-6 or abs(p[1] - o[-1][1]) > 1e-6):
            o.append(p)
    return o, t_in


def _ray_out(poly, c, t):
    """Where the ray from c at angle t (deg) leaves the closed outline poly: the farthest crossing."""
    dx, dy = math.cos(math.radians(t)), math.sin(math.radians(t))
    best = None
    for (ax, ay), (bx, by) in zip(poly, poly[1:] + poly[:1]):
        ex, ey = bx - ax, by - ay
        den = dx * ey - dy * ex
        if abs(den) < 1e-12:
            continue
        u = ((ax - c[0]) * ey - (ay - c[1]) * ex) / den
        v = ((ax - c[0]) * dy - (ay - c[1]) * dx) / den
        if u > 1e-6 and -1e-9 <= v <= 1 + 1e-9 and (best is None or u > best):
            best = u
    return (c[0] + dx * best, c[1] + dy * best) if best is not None else None


def _chunks(t0, t1, most):
    n = max(1, math.ceil(abs(t1 - t0) / most))
    return [(t0 + (t1 - t0) * k / n, t0 + (t1 - t0) * (k + 1) / n) for k in range(n)]


def build_round_gallery_well(coll, R=9.0, D=2.0, arc=45.0, name='SM_Gallery_Round_R9_Well'):
    """SM_Gallery_Round_R9 with the well over a spiral stair (above): the walk surface at z = 0, 0.2 m thick, the railing
    round the inner edge where the floor is and round the well; COL_ hulls in fans round the well's centre (each convex)."""
    th = 0.2
    keep = WELL_VARIANTS[name]
    poly, t_in = gallery_well_outline(keep, R, D, arc)
    h0, h1 = keep[1], keep[0] + 360
    bm = bmesh.new()
    top = [bm.verts.new((x, y, 0.0)) for x, y in poly]
    bot = [bm.verts.new((x, y, -th)) for x, y in poly]
    f = bm.faces.new(top)
    f.material_index = OAK
    f = bm.faces.new(list(reversed(bot)))
    f.material_index = WOOD
    n = len(poly)
    for k in range(n):
        f = bm.faces.new((top[k], bot[k], bot[(k + 1) % n], top[(k + 1) % n]))
        f.material_index = WOOD
    bmesh.ops.triangulate(bm, faces=[f for f in bm.faces if len(f.verts) > 4], quad_method='BEAUTY', ngon_method='BEAUTY')
    in_well = lambda p: math.hypot(p.x, p.y - WELL_R) < WELL_HOLE + 0.08 and \
        (math.degrees(math.atan2(p.y - WELL_R, p.x)) - keep[0]) % 360 > keep[1] - keep[0]
    a0, a1, seg = math.radians(-arc / 2), math.radians(arc / 2), 12
    rail = _arc(R - D + 0.05, 1.0, a0, a1, seg)
    for k in range(seg):
        if not (in_well(rail[k]) or in_well(rail[k + 1])):
            mm.add_cylinder_between(bm, rail[k], rail[k + 1], 0.03, 6, WOOD, caps=False)
    for p in _arc(R - D + 0.05, 0, a0, a1, seg)[::2]:
        if not in_well(p):
            mm.add_cylinder_between(bm, p, p + Vector((0, 0, 1.0)), 0.018, 6, WOOD, caps=False)
    kept = [k for k in range(seg) if not (in_well(rail[k]) or in_well(rail[k + 1]))]   # the inner rail's drawn pieces
    inner_cols = []
    for k in kept:                                          # in pairs (7.5 deg), never across the well's gap
        if inner_cols and inner_cols[-1][-1] == k - 1 and len(inner_cols[-1]) < 2:
            inner_cols[-1].append(k)
        else:
            inner_cols.append([k])
    # THE WELL'S RAIL (so the walkway can't be walked off into it): the gallery's rail, 0.05 m in from the edge, along the
    # wedge's side over the low treads and round the well's edges, open only where the top step meets the floor
    at = lambda r, t: Vector((r * math.cos(math.radians(t)), WELL_R + r * math.sin(math.radians(t)), 0.0))
    side_in = Vector((math.cos(math.radians(h0 - 90)), math.sin(math.radians(h0 - 90)), 0.0)) * 0.05
    runs = [[at(r, h0) + side_in for r in (WELL_COLUMN + 0.1, WELL_HOLE + 0.05)]
            + [at(WELL_HOLE + 0.05, h0 + (t_in[0] - h0) * k / 6) for k in range(1, 7)]]
    if h1 - WELL_RAIL_OPEN > t_in[1] + 2:
        runs.append([at(WELL_HOLE + 0.05, t_in[1] + (h1 - WELL_RAIL_OPEN - t_in[1]) * k / 16) for k in range(17)])
    up = Vector((0, 0, 1.0))
    for run in runs:
        for a, b in zip(run, run[1:]):
            mm.add_cylinder_between(bm, a + up, b + up, 0.03, 6, WOOD, caps=False)
        for p in run[::2] + ([run[-1]] if len(run) % 2 == 0 else []):
            mm.add_cylinder_between(bm, p, p + up, 0.018, 6, WOOD, caps=False)
    ob = finish(name, bm, coll, smooth_angle=25)
    # the rail's colliders: a thin slab per piece. (They were in fours: a hull over four pieces that turn a corner, as the
    # wedge's side does into the well's edge, fills the corner -- in _Well_B, whose edge is in 24 deg pieces, a slab 1 m
    # tall across the hole from the column out, under which the third spiral's climb met it at its fifth tread)
    for j, run in enumerate(runs):
        for i in range(len(run) - 1):
            seg = run[i:i + 2]
            pts = []
            for a, b in zip(seg, seg[1:]):
                d = (b - a).normalized()
                side = Vector((-d.y, d.x, 0.0)) * 0.03
                pts += [q + side * sgn + Vector((0, 0, z)) for q in (a, b) for sgn in (-1, 1) for z in (0.0, 1.03)]
            mm.collider_hull(f'COL_{name[3:]}_Rail_{j}_{i}', pts, coll)
    for j, ks in enumerate(inner_cols):                     # the inner edge's rail stops a body as well
        ai, aj = a0 + (a1 - a0) * ks[0] / 12, a0 + (a1 - a0) * (ks[-1] + 1) / 12      # 12: the rail's pieces (seg is reused above)
        rr = R - D + 0.05
        mm.collider_hull(f'COL_{name[3:]}_Edge_{j}', [Vector((math.sin(a) * r, math.cos(a) * r, z)) for a in (ai, aj)
                                                       for r in (rr - 0.03, rr + 0.03) for z in (0.0, 1.03)], coll)
    # the colliders: fans round the well's centre c. Over the kept wedge each fan runs from the column; round the well
    # from its edge; the void between t_in[0] and t_in[1] (inside the inner edge) has none
    c = (0.0, WELL_R)
    fans = [(a, b, False) for a, b in _chunks(keep[0], keep[1], 30)]
    fans += [(a, b, True) for a, b in _chunks(h0, t_in[0], 25)]
    fans += [(a, b, True) for a, b in _chunks(t_in[1], h1, 25)]
    for i, (ta, tb, edge) in enumerate(fans):
        pts = []
        rr = WELL_HOLE if edge else WELL_COLUMN
        for t in (ta, tb):
            pts.append((c[0] + rr * math.cos(math.radians(t)), c[1] + rr * math.sin(math.radians(t))))
            far = _ray_out(poly, c, t)
            if far:
                pts.append(far)
        for x, y in poly:                                       # the outline's corners inside the fan, beyond the well
            d = math.degrees(math.atan2(y - c[1], x - c[0])) % 360
            lo, hi = ta % 360, tb % 360
            inside = lo <= d <= hi if lo <= hi else (d >= lo or d <= hi)
            if inside and math.hypot(x - c[0], y - c[1]) >= rr - 1e-6:
                pts.append((x, y))
        mm.collider_hull(f'COL_{name[3:]}_{i}', [Vector((x, y, z)) for x, y in pts for z in (-th, 0.0)], coll)
    return ob

def build_great_fire(coll):
    """SM_FireFlames_Great: the lit fire for SM_Hearth_Great (game core, 2026-12-06: SM_FireFlames is sized for the
    small SM_Fireplace and read as small teardrops in the 4 m hearth). Three split logs across the firedogs with
    glowing seams, and a bank of flame tongues 0.3-0.85 m tall, white-gold at the root to red at the tips, spread
    1.2 m. Origin = the hearth's SOCKET_Fire (logs rest on the bed 0.05 m below); front faces -Y."""
    bm = bmesh.new()
    for y in (-0.08, 0.08):                                                                         # logs
        mm.add_cylinder_between(bm, (-0.68, y, 0.02), (0.68, y + 0.02, 0.03), 0.07, 8, LOG_EMBER)
    mm.add_cylinder_between(bm, (-0.45, -0.12, 0.13), (0.5, 0.1, 0.12), 0.065, 8, LOG_EMBER)
    tongues = ((-0.5, 0.0, 0.42, 0.07, -0.05), (-0.32, 0.05, 0.62, 0.09, 0.04), (-0.12, -0.04, 0.85, 0.12, -0.02),
               (0.08, 0.04, 0.78, 0.11, 0.05), (0.27, -0.03, 0.6, 0.09, -0.04), (0.46, 0.03, 0.45, 0.075, 0.06),
               (-0.22, -0.08, 0.38, 0.06, 0.07), (0.18, -0.09, 0.42, 0.065, -0.06), (0.0, 0.08, 0.5, 0.08, 0.0),
               (0.6, -0.02, 0.3, 0.055, 0.08), (-0.62, 0.02, 0.3, 0.05, -0.08))
    for x, y, h, w, lean in tongues:
        before = set(bm.verts)
        w *= 1.45
        prof = [(0.5 * w, 0.0), (0.92 * w, 0.14 * h), (w, 0.3 * h), (0.85 * w, 0.5 * h), (0.55 * w, 0.72 * h),
                (0.25 * w, 0.88 * h), (0.0008, h)]
        mm.add_lathe(bm, prof, 10, FLAME, axis_origin=(x, y, 0.05))
        for v in bb.new_verts(bm, before):                                                          # lean and flatten
            t = (v.co.z - 0.05) / h
            v.co.x += lean * t * t
            v.co.y = y + (v.co.y - y) * 0.55
    ob = finish('SM_FireFlames_Great', bm, coll, smooth_angle=80)
    return ob


def build_shrine_altar(coll, W=1.1, D=0.55, H=1.0, n=5, pitch=0.2):
    """The Chapel of Rites' shrine altar (game core, 2026-12-06): a level stone mensa at H for the five small
    offerings (cruet, salt dish, blank page, wick coil, octavo), which floated over SM_Lectern's slanted top. It
    takes a lectern's footprint against the wall: 1.2 x 0.6 m with the step. A stepped plinth, a stone body with
    corner pilasters and one sunk marble panel, an overhanging pale-marble mensa and a velvet runner. Front faces
    -Y, origin at the floor centre, back flat at y = D/2 for the wall. SOCKET_Offering_1..n sit on the runner at
    `pitch`; SOCKET_Top is the centre; SOCKET_Plaque is the front edge of the mensa (the shrine plaque slot)."""
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2 - 0.05, -D / 2 - 0.05, 0), (W / 2 + 0.05, D / 2, 0.1), STONE)          # step
    mm.add_box(bm, (-W / 2 + 0.04, -D / 2 + 0.04, 0.1), (W / 2 - 0.04, D / 2, H - 0.07), STONE)    # body
    mm.add_box(bm, (-W / 2 + 0.02, -D / 2 + 0.02, 0.1), (W / 2 - 0.02, D / 2, 0.18), STONE)        # base moulding
    mm.add_box(bm, (-W / 2 + 0.02, -D / 2 + 0.02, H - 0.12), (W / 2 - 0.02, D / 2, H - 0.07), STONE)  # cornice
    mm.add_box(bm, (-W / 2, -D / 2, H - 0.07), (W / 2, D / 2, H), ALTAR_TOP)                       # mensa (level)
    for sx in (-1, 1):                                                                              # corner pilasters
        x = sx * (W / 2 - 0.1)
        mm.add_box(bm, (x - 0.06, -D / 2 + 0.01, 0.18), (x + 0.06, -D / 2 + 0.04, H - 0.12), STONE)
    mm.add_box(bm, (-W / 2 + 0.24, -D / 2 + 0.025, 0.28), (W / 2 - 0.24, -D / 2 + 0.04, H - 0.22), ALTAR_TOP)  # panel
    rw, rx = 0.3, W / 2 - 0.04                                                                      # runner
    mm.add_box(bm, (-rx, -rw / 2, H), (rx, rw / 2, H + 0.004), VELVET)
    for sx in (-1, 1):                                                                              # runner ends
        mm.add_box(bm, (sx * rx - (0.004 if sx > 0 else 0), -rw / 2, H - 0.22),
                   (sx * rx + (0.004 if sx < 0 else 0), rw / 2, H), VELVET)
    ob = finish('SM_ShrineAltar', bm, coll, smooth_angle=30)
    mm.collider_box('COL_ShrineAltar', (-W / 2 - 0.05, -D / 2 - 0.05, 0), (W / 2 + 0.05, D / 2, H), coll)
    top = H + 0.004
    for k in range(n):
        mm.socket(f'SOCKET_Offering_{k + 1}', (round((k - (n - 1) / 2) * pitch, 4), 0, top), coll, holds='an offering')
    mm.socket('SOCKET_Top', (0, 0, top), coll, holds='an offering or the rite book')
    mm.socket('SOCKET_Plaque', (0, -D / 2, H), coll, holds='the shrine plaque', facing='-y')
    return ob


def build_backdrop(coll, W=8.0, H=5.0):
    """The Little Theatre's painted backdrop (art/tools/prop_textures.py
    backdrop): canvas on a batten frame, face toward -Y."""
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2, -0.02, 0), (W / 2, 0, H), CLOTH)
    for f in bm.faces:                                                         # only the front is painted
        if f.material_index == CLOTH and f.calc_center_median().y > -0.019:
            f.material_index = WOOD
    for z in (0, H - 0.08):
        mm.add_box(bm, (-W / 2 - 0.05, 0, z), (W / 2 + 0.05, 0.08, z + 0.08), WOOD)
    ob = finish('SM_Backdrop_8m', bm, coll)
    key = 'MM_theatre_backdrop'
    m = bpy.data.materials.get(key) or bpy.data.materials.new(key)
    m.use_nodes = True
    nt = m.node_tree
    if not any(n.type == 'TEX_IMAGE' for n in nt.nodes):
        n = nt.nodes.new('ShaderNodeTexImage')
        n.image = bpy.data.images.load(os.path.join(mm.ART, 'textures', 'props', 'theatre_backdrop.jpg'), check_existing=True)
        uv = nt.nodes.new('ShaderNodeUVMap')
        uv.uv_map = 'UVMap'
        nt.links.new(uv.outputs['UV'], n.inputs['Vector'])
        nt.links.new(n.outputs['Color'], nt.nodes['Principled BSDF'].inputs['Base Color'])
        nt.nodes['Principled BSDF'].inputs['Roughness'].default_value = 0.9
    m['mm_tile_m'] = 1.0
    m['mm_planar'] = True
    ob.data.materials[CLOTH] = m
    me = ob.data
    for p in me.polygons:
        if p.material_index == CLOTH and p.normal.y < -0.9:
            for li in p.loop_indices:
                v = me.vertices[me.loops[li].vertex_index].co
                me.uv_layers[0].data[li].uv = ((v.x + W / 2) / W, v.z / H)
    mm.collider_box('COL_Backdrop_8m', (-W / 2, -0.02, 0), (W / 2, 0.08, H), coll)
    mm.socket('SOCKET_Reveal', (0, -0.1, H / 2), coll, use='little-theatre.footlights')
    return ob


def modules():
    return [
        ('SM_Orrery', build_orrery), ('SM_BrassCircle_6m', build_brass_circle), ('SM_Alembic', build_alembic),
        ('SM_CipherWheel', build_cipher_wheel), ('SM_Curtain_4m', build_curtain), ('SM_GreatBalance', build_great_balance),
        ('SM_Hearth_Great', build_hearth), ('SM_LensStand', build_lens_stand), ('SM_ClockFace_Wall', build_clock_face),
        ('SM_BellFrame', build_bell_frame), ('SM_Bell_Drowned', build_bell), ('SM_Gramophone', build_gramophone),
        ('SM_DrawerCabinet_1m', build_drawer_cabinet), ('SM_Stair_Tier_1_5m', build_tier_stair),
        ('SM_ReturnsDoorModel', build_returns_model), ('SM_Wall_Round_R9_6', build_round_wall),
        ('SM_Gallery_Round_R9', build_round_gallery), ('SM_Gallery_Round_R9_Rail', build_round_gallery_rail), ('SM_Gallery_Round_R9_End', build_round_gallery_end),
        ('SM_Gallery_Round_R9_End_B', lambda c: build_round_gallery_end(c, name='SM_Gallery_Round_R9_End_B')), ('SM_Gallery_Round_R9_Well', build_round_gallery_well),
        ('SM_Gallery_Round_R9_Well_B', lambda coll: build_round_gallery_well(coll, name='SM_Gallery_Round_R9_Well_B')),
        ('SM_Backdrop_8m', build_backdrop),
        ('SM_HouseDial', build_house_dial),
        ('SM_ShrineAltar', build_shrine_altar),
        ('SM_FireFlames_Great', build_great_fire),
    ]


def main(only=None, save_blend=True):
    mm.reset_scene()
    root = mm.collection('Props_9_24')
    out = {}
    for name, fn in modules():
        if only and name not in only:
            continue
        ob = fn(mm.collection(name, root))
        out[name] = {'tris': mm.tri_count(ob), 'dims': [round(d, 2) for d in ob.dimensions]}
    if save_blend:
        save()
    return out


def save():
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_props_9_24.blend'))


def bake_export(name, size=None):
    ob = bpy.data.objects[name]
    bpy.context.view_layer.objects.active = ob
    coll = ob.users_collection[0]
    if not ob.data.materials[0].name.endswith('_Baked'):
        mm.bake_prop(ob, name, size or (1024 if max(ob.dimensions) > 1.5 else 512))
    return mm.glb_mesh_names(mm.export_glb(coll, name))[0][0]
