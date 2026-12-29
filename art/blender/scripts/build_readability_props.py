# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Puzzle-readability props, round 3 (fp-art-ui, 2026-12-08; docs/playtest/puzzle-readability.md): the puzzles whose
place showed nothing to say what it wanted, found by walking every room data puzzle's prompt object in the round-44
scene for the mesh at it.

SM_PictureHook      little-theatre.portraits ("portraits stacked face to the wall, eleven hooks, no name plates": the
                    slots hung in bare plaster). A brass picture hook on its nail, and under it the unfaded patch where a
                    portrait hung for years: a rectangle of plaster paler than the wall around it, the size of
                    SM_PortraitFrame (0.78 x 1.0 m). Surface colour only (no baked light: the director, 2026-12-07); the patch is
                    paler paint, not a shadow. Origin = the slot = the hung frame's origin (its bottom centre, on the
                    wall); the patch on the wall plane, the hook above the frame's top. Front toward -Y.
SM_CenotaphPlinth   chapel-of-rites.rite-for-the-missing ("an empty plinth in the south chapel": it was SM_Lectern). A
                    stone plinth for an empty tomb: a moulded base, a plain shaft with a blank sunk panel on its face
                    (nothing carved: the missing have no name yet), a cap with a raised rim round an empty bed, the
                    bookmark's place at its centre (SOCKET_Top, 1.10 m, where the slot sits). Lectern footprint.
SM_SaltGroove       ash-stack.bank ("the trench lips glow red; the salt bin lies overturned": the two salt-line slots lay on
                    bare floor). A shallow stone kerb, 1.2 m, its channel empty but for a crust of old salt at each end:
                    where a line of salt goes. Origin at its base centre, the channel along X. No collider (walked over).
SM_LocusLedge       memory-theatre.lost-speech / pencil-card ("seven tiers of loci, each a little painted door": the loci were
                    slots in the air before plain doors). A small gilt ledge with an empty frame standing behind it: the
                    place an image is set. Origin = the slot (the image stands on the ledge's top); front toward -Y.
SM_PromptDesk       little-theatre.stage-the-wake ("a property list on the prompt desk, in pencil": it was SM_Lectern, whose
                    slanted top left the list hanging over its edge at the slot's 1.12 m). A prompter's standing desk: a
                    flat top at 1.10 m with a raised back rail and a hood over it against the stage's glare, a shelf
                    below for the book of the play, a lamp bracket at its side. Lectern footprint; front toward -Y.
SM_ImageBoard_<id>  memory-theatre.lost-speech's seven images (lamp, key, ship, bell, thread, gate, hand: they were tinted
                    SM_CatalogueCards). A small painted board, the image on its face (Tripo Studio, free, 2026-12-08;
                    art/tools/locus_crops.py -> art/textures/props/locus_<id>.png), plain wood on its edges and back. Made
                    the catalogue card's size and frame (0.11 x 0.0825 x 0.008, upright, origin at its foot, face toward
                    -Y) so the item keeps its collider and its vis_scale 2.
SM_LocusWindowPanel memory-theatre.pencil-card ("the window-painted door on the seventh tier"): the window painted on a
                    board, 0.48 x 0.64 m, for the Window Locus door. Origin at its foot centre, face toward -Y.
SM_FilingsOutline   lodestone-stack.filings-door ("iron filings on the Tablet Vault's bare wall, drawn into the outline of a
                    door"): ~2,600 iron specks (one triangle each, 3-9 mm) drawn along the outline of the portal door the
                    wall hides (2.38 x 3.39 m, its two leaves), a seam down its middle and a ring where a handle would
                    be, thick on the line and thinning to a loose scatter 15 cm out. On game core's "Filings Wall Face"
                    (it goes with the face when the door opens). Origin at the foot centre on the wall, specks 3 mm
                    proud of it, front toward -Y. No collider.
SM_WallHook         hearth-hall.bannocks ("a card on the buttery hook, tied with green thread": the slot hung in the air).
                    A wrought-iron hook on a small back plate. Origin at the hook's crook (where the card hangs), the
                    plate 10 cm behind it (+Y), on the wall (the slot stands 0.1 m out from the buttery shelves' back).
SM_Girdle           hearth-hall.bannocks, found (fp-art-ui, 2026-12-29: the bannocks lay on an invisible girdle, a slab in the
                    air above the fire bed). A Scots girdle: a round iron plate, 0.40 m across and 12 mm thick, its hooped
                    bool handle pivoting at two ears, and an iron pot-hook from the bool's crown up over the great hearth's
                    crane bar: the bar sits in the hook 0.712 m above the plate's foot and 0.032 m toward +Y (hung so, its
                    face is at 0.90 m under the bar at 1.60). Origin at the plate's foot centre; SOCKET_Top on its face,
                    SOCKET_Bar where the bar goes. A box collider on the plate only.
SM_Bannocks         hearth-hall.bannock-round (it was a tinted SM_LeatherOffcut, one flat orange hexagon): three bere
                    bannocks, round oatcakes 14-15 cm across and 14 mm thick, dark meal dusted pale on top and scored in
                    farls; one flat, one leaning on it, one farl broken off beside them. Origin at the foot centre, within
                    the item's 0.18 x 0.04 x 0.18 m collider.

Same conventions as build_puzzle_props (origin at the base centre unless said, front toward -Y, metres; the kit's
materials). Builds, exports tiled then baked (no AO: bake_prop writes ORM.R = 1), saves kit_readability_props.blend.
    blender -b --factory-startup -P art/blender/scripts/build_readability_props.py
"""
import math
import os
import sys

import bmesh
import bpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mm_common as mm               # noqa: E402
import build_architecture as ba      # noqa: E402

PLASTER, WOOD, OAK, STONE, MARBLE, BRASS, IRON, GLASS = range(8)
UNFADED, SALT, STONE_PALE = range(8, 11)
FILINGS = 11                                 # the filings' steel (bright enough to read on dark panelling)
BERE, MEAL, SCORE = 12, 13, 14              # a bannock's crust, the meal dusted on its top, its farl scores
PAINT = 15                                   # a board's painting (its own material, appended per board)
IMAGES = ('lamp', 'key', 'ship', 'bell', 'thread', 'gate', 'hand')


def painting_material(key):
    """The painted face: the image as base colour (surface colour only), oil paint's roughness, no metal."""
    name = 'MM_painting_' + key
    if name in bpy.data.materials:
        return bpy.data.materials[name]
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    b = nt.nodes.get('Principled BSDF')
    t = nt.nodes.new('ShaderNodeTexImage')
    t.image = bpy.data.images.load(os.path.join(mm.ART, 'textures', 'props', f'locus_{key}.png'), check_existing=True)
    nt.links.new(t.outputs['Color'], b.inputs['Base Color'])
    b.inputs['Roughness'].default_value = 0.55
    b.inputs['Metallic'].default_value = 0.0
    m['mm_tile_m'] = 1.0
    return m


def painted_board(name, key, W, H, T, coll):
    """A board W x H x T, upright, its foot at the origin, the painting on its -Y face (UVs 0..1 across it), wood
    elsewhere."""
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2, -T / 2, 0), (W / 2, T / 2, H), WOOD)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    front = min(bm.faces, key=lambda f: f.calc_center_median().y)
    front.material_index = PAINT
    ob = mm.new_object(name, bm, coll, materials() + [painting_material(key)])
    mm.box_uv(ob, grain={WOOD: 'long'})
    me = ob.data
    bm = bmesh.new()
    bm.from_mesh(me)
    uvl = bm.loops.layers.uv.verify()
    for f in bm.faces:
        if f.material_index == PAINT:
            for l in f.loops:
                l[uvl].uv = ((l.vert.co.x + W / 2) / W, l.vert.co.z / H)
    bm.to_mesh(me)
    bm.free()
    me.uv_layers[0].name = 'UVMap'
    return ob


def build_image_board(key):
    def fn(coll):
        ob = painted_board(f'SM_ImageBoard_{key.capitalize()}', key, 0.11, 0.0825, 0.008, coll)
        mm.socket('SOCKET_Grip', (0, 0, 0.04), coll)
        return ob
    return fn


def build_locus_window_panel(coll):
    ob = painted_board('SM_LocusWindowPanel', 'window', 0.48, 0.64, 0.012, coll)
    return ob


def materials():
    return ba.materials() + [
        # the wall under a picture kept its first paint: paler and cooler than the plaster around (surface colour)
        mm.flat_material('plaster_unfaded', mm.srgb_to_linear('#EEE8DA'), rough=0.85),
        mm.flat_material('salt_crust', mm.srgb_to_linear('#E9E6DE'), rough=0.95),
        mm.flat_material('stone_pale', mm.srgb_to_linear('#9C968A'), rough=0.8),
        # iron filings catch the light: a pale bright steel (Edge shot, 2026-12-09: kit iron on the panelling did not read)
        mm.flat_material('iron_filings', mm.srgb_to_linear('#B4B6B8'), rough=0.3, metal=0.85),
        # bere meal bakes darker than oats: a grey-brown crust, a paler dusting of meal on top, the scores darker still
        mm.flat_material('bannock_crust', mm.srgb_to_linear('#8E6A42'), rough=0.9),
        mm.flat_material('bannock_meal', mm.srgb_to_linear('#C2A77E'), rough=0.95),
        mm.flat_material('bannock_score', mm.srgb_to_linear('#5E4228'), rough=0.9)]


def finish(name, bm, coll):
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-6)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    ob = mm.new_object(name, bm, coll, materials())
    mm.box_uv(ob, grain={WOOD: 'long', OAK: 'long'})
    return ob


def build_picture_hook(coll, FW=0.78, FH=1.0):
    bm = bmesh.new()
    m = 0.03                                                                  # the patch runs a little past the frame
    mm.add_box(bm, (-FW / 2 - m, 0.0006, -m), (FW / 2 + m, 0.0026, FH + m), UNFADED)
    hz = FH + 0.06
    mm.add_cylinder_between(bm, (0, 0.002, hz + 0.012), (0, -0.016, hz + 0.004), 0.0035, 8, BRASS)     # the nail, angled down
    mm.add_box(bm, (-0.011, -0.004, hz - 0.03), (0.011, 0.0, hz + 0.02), BRASS)                          # the hook's plate
    mm.add_box(bm, (-0.006, -0.014, hz - 0.034), (0.006, -0.004, hz - 0.026), BRASS)                     # its lip
    ob = finish('SM_PictureHook', bm, coll)
    mm.socket('SOCKET_Hang', (0, 0, 0), coll, puzzle='little-theatre.portraits', note='the frame hangs here')
    return ob


def build_cenotaph_plinth(coll, W=0.56, D=0.5, H=1.15):
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2 - 0.04, -D / 2 - 0.04, 0), (W / 2 + 0.04, D / 2 + 0.04, 0.1), STONE)            # the plinth
    mm.add_box(bm, (-W / 2 - 0.02, -D / 2 - 0.02, 0.1), (W / 2 + 0.02, D / 2 + 0.02, 0.15), STONE)         # a step
    mm.add_box(bm, (-W / 2, -D / 2, 0.15), (W / 2, D / 2, H - 0.09), STONE)                                 # the shaft
    # the blank sunk panel on its face: a raised moulding round a field left plain
    y0, z0, z1, x0 = -D / 2, 0.3, H - 0.22, W / 2 - 0.07
    for lo, hi in (((-x0, y0 - 0.015, z1 - 0.025), (x0, y0, z1)), ((-x0, y0 - 0.015, z0), (x0, y0, z0 + 0.025)),
                   ((-x0, y0 - 0.015, z0), (-x0 + 0.025, y0, z1)), ((x0 - 0.025, y0 - 0.015, z0), (x0, y0, z1))):
        mm.add_box(bm, lo, hi, STONE)
    mm.add_box(bm, (-x0 + 0.025, y0 - 0.004, z0 + 0.025), (x0 - 0.025, y0, z1 - 0.025), STONE_PALE)       # the field
    mm.add_box(bm, (-W / 2 - 0.035, -D / 2 - 0.035, H - 0.09), (W / 2 + 0.035, D / 2 + 0.035, H - 0.03), MARBLE)   # the cap
    # the empty bed: a rim round a lower floor
    r, top = 0.04, H
    for lo, hi in (((-W / 2 - 0.035, -D / 2 - 0.035, H - 0.03), (W / 2 + 0.035, -D / 2 - 0.035 + r, top)),
                   ((-W / 2 - 0.035, D / 2 + 0.035 - r, H - 0.03), (W / 2 + 0.035, D / 2 + 0.035, top)),
                   ((-W / 2 - 0.035, -D / 2 - 0.035, H - 0.03), (-W / 2 - 0.035 + r, D / 2 + 0.035, top)),
                   ((W / 2 + 0.035 - r, -D / 2 - 0.035, H - 0.03), (W / 2 + 0.035, D / 2 + 0.035, top))):
        mm.add_box(bm, lo, hi, MARBLE)
    ob = finish('SM_CenotaphPlinth', bm, coll)
    mm.collider_box('COL_CenotaphPlinth', (-W / 2 - 0.04, -D / 2 - 0.04, 0), (W / 2 + 0.04, D / 2 + 0.04, H - 0.03), coll)
    mm.socket('SOCKET_Top', (0, 0, H - 0.03), coll, puzzle='chapel-of-rites.rite-for-the-missing', note='the empty bed')
    return ob


def build_salt_groove(coll, L=1.2, Wd=0.16, H=0.05):
    bm = bmesh.new()
    c = 0.05                                                                    # the channel's width
    mm.add_box(bm, (-L / 2, -Wd / 2, 0), (L / 2, Wd / 2, 0.015), STONE_PALE)                        # its bed
    mm.add_box(bm, (-L / 2, -Wd / 2, 0.015), (L / 2, -c / 2, H), STONE_PALE)                        # the two lips
    mm.add_box(bm, (-L / 2, c / 2, 0.015), (L / 2, Wd / 2, H), STONE_PALE)
    for sx in (-1, 1):                                                          # a crust of old salt at each end
        x0, x1 = sorted((sx * (L / 2 - 0.02), sx * (L / 2 - 0.16)))
        mm.add_box(bm, (x0, -c / 2 + 0.004, 0.015), (x1, c / 2 - 0.004, 0.024), SALT)
    ob = finish('SM_SaltGroove', bm, coll)
    mm.socket('SOCKET_Line', (0, 0, 0.02), coll, puzzle='ash-stack.bank', note='lay the salt here')
    return ob


def build_wall_hook(coll):
    bm = bmesh.new()
    mm.add_box(bm, (-0.025, 0.094, -0.05), (0.025, 0.1, 0.07), IRON)                                   # the back plate (on the wall)
    mm.add_cylinder_between(bm, (0, 0.096, 0.04), (0, 0.0, 0.04), 0.007, 8, IRON)                        # the shank out
    mm.add_cylinder_between(bm, (0, 0.0, 0.04), (0, -0.006, 0.0), 0.007, 8, IRON)                        # down to the crook
    mm.add_cylinder_between(bm, (0, -0.006, 0.0), (0, -0.026, 0.025), 0.006, 8, IRON)                    # and up: the hook
    ob = finish('SM_WallHook', bm, coll)
    mm.socket('SOCKET_Hang', (0, -0.006, 0.0), coll, puzzle='hearth-hall.bannocks', note='the card hangs here')
    return ob


def build_girdle(coll, R=0.20, T=0.012, BOOL=0.30, HOOK=0.712, C=0.032):
    bm = bmesh.new()
    mm.add_lathe(bm, [(0.001, 0.0), (R - 0.004, 0.0), (R, 0.004), (R, T - 0.002), (R - 0.003, T), (0.001, T)], 40, IRON)
    for sx in (-1, 1):                                                                             # the ears
        mm.add_box(bm, (sx * R - 0.012, -0.012, 0.0), (sx * (R + 0.018), 0.012, T + 0.02), IRON)
    n = 16                                                                                         # the bool: a half hoop
    pts = [(-(R + 0.01) * math.cos(math.pi * k / n), 0.0, T + 0.015 + (BOOL - T - 0.015) * math.sin(math.pi * k / n))
           for k in range(n + 1)]
    for a, b in zip(pts, pts[1:]):
        mm.add_cylinder_between(bm, a, b, 0.007, 8, IRON)
    mm.add_cylinder_between(bm, (0, 0, BOOL - 0.01), (0, 0, HOOK), 0.008, 8, IRON)                  # the pot-hook, up
    hk = [(0, C - C * math.cos(math.pi * k / 8), HOOK + C * math.sin(math.pi * k / 8)) for k in range(9)]
    hk.append((0, 2 * C, HOOK - 0.02))
    for a, b in zip(hk, hk[1:]):                                                                   # and over the crane bar
        mm.add_cylinder_between(bm, a, b, 0.007, 8, IRON)
    ob = finish('SM_Girdle', bm, coll)
    mm.collider_box('COL_Girdle', (-R, -R, 0.0), (R, R, T), coll)
    mm.socket('SOCKET_Top', (0, 0, T), coll, holds='bannocks', puzzle='hearth-hall.bannocks')
    mm.socket('SOCKET_Bar', (0, C, HOOK), coll, note='the crane bar sits in the hook here')
    return ob


def bannock(bm, r, t, at, tilt=(0.0, 0.0), farl=False, seed=0):
    """One round bere bannock (or a quarter of one, a farl): a low domed cake, its edge a little ragged, the meal pale on
    its top and two scores across it. Placed at `at` (its foot centre), tilted (deg about X, Y)."""
    import random
    rng = random.Random(seed)
    before = set(bm.verts)
    seg = 28
    a0, a1 = (0.0, math.pi / 2) if farl else (0.0, 2 * math.pi)
    prof = [(0.0, 0.0), (r - 0.006, 0.0), (r, t * 0.4), (r - 0.007, t * 0.95), (r * 0.6, t), (0.0, t * 1.08)]
    rag = [1 + 0.035 * rng.uniform(-1, 1) for _ in range(seg + 1)]
    if not farl:
        rag[-1] = rag[0]
    ring = lambda k: a0 + (a1 - a0) * k / seg                                                   # noqa: E731
    vs = [[bm.verts.new((rad * rag[k] * math.cos(ring(k)), rad * rag[k] * math.sin(ring(k)), z)) for k in range(seg + 1)]
          for rad, z in prof]
    for i in range(len(prof) - 1):
        mat = MEAL if i >= 3 else BERE
        for k in range(seg):
            if prof[i][0] == 0 and prof[i + 1][0] == 0:
                continue
            q = [vs[i][k], vs[i][k + 1], vs[i + 1][k + 1], vs[i + 1][k]]
            q = [v for j, v in enumerate(q) if j == 0 or v is not q[j - 1]]
            if len(set(q)) >= 3:
                f = bm.faces.new(list(dict.fromkeys(q)))
                f.material_index = mat
    if farl:                                                                                    # the two broken faces
        for k in (0, seg):
            f = bm.faces.new(list(dict.fromkeys([vs[i][k] for i in range(len(prof))])))
            f.material_index = BERE
    if not farl:                                                                                # the farl scores, a cross
        for ang in (0.35, 0.35 + math.pi / 2):
            ca, sa = math.cos(ang), math.sin(ang)
            mm.add_cylinder_between(bm, (-ca * r * 0.85, -sa * r * 0.85, t * 1.0), (ca * r * 0.85, sa * r * 0.85, t * 1.0),
                                    0.0018, 4, SCORE, caps=False)
    new = [v for v in bm.verts if v not in before]
    from mathutils import Matrix, Vector
    m = Matrix.Translation(Vector(at)) @ Matrix.Rotation(math.radians(tilt[1]), 4, 'Y') @ Matrix.Rotation(math.radians(tilt[0]), 4, 'X')
    for v in new:
        v.co = m @ v.co


def build_bannocks(coll):
    bm = bmesh.new()
    bannock(bm, 0.075, 0.014, (-0.018, -0.012, 0.0), seed=1)                                     # flat on the girdle
    bannock(bm, 0.07, 0.014, (0.026, 0.024, 0.012), tilt=(-6.0, 7.0), seed=2)                     # leaning on the first
    bannock(bm, 0.07, 0.014, (0.035, -0.068, 0.0), farl=True, seed=3)                             # a farl broken off
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-6)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    ob = mm.new_object('SM_Bannocks', bm, coll, materials())
    mm.box_uv(ob)
    for p in ob.data.polygons:
        p.use_smooth = True
    return ob


def build_locus_ledge(coll, W=0.32, D=0.07):
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2, -D / 2, -0.02), (W / 2, D / 2, 0.0), BRASS)                                  # the ledge
    mm.add_box(bm, (-W / 2 - 0.006, -D / 2 - 0.006, -0.012), (W / 2 + 0.006, -D / 2, 0.012), BRASS)       # its lip
    for sx in (-1, 1):                                                                                   # brackets
        mm.add_box(bm, (sx * (W / 2 - 0.04) - 0.008, -D / 2 + 0.01, -0.09), (sx * (W / 2 - 0.04) + 0.008, D / 2, -0.02), BRASS)
    # the empty frame behind: a gilt outline the size of an image board (0.24 x 0.16), standing on the ledge's back
    fw, fh, t, y0, y1 = 0.28, 0.21, 0.018, D / 2 - 0.012, D / 2 + 0.004
    for lo, hi in (((-fw / 2, y0, 0.0), (fw / 2, y1, t)), ((-fw / 2, y0, fh - t), (fw / 2, y1, fh)),
                   ((-fw / 2, y0, 0.0), (-fw / 2 + t, y1, fh)), ((fw / 2 - t, y0, 0.0), (fw / 2, y1, fh))):
        mm.add_box(bm, lo, hi, BRASS)
    ob = finish('SM_LocusLedge', bm, coll)
    mm.socket('SOCKET_Image', (0, 0, 0), coll, puzzle='memory-theatre.lost-speech', note='an image stands here')
    return ob


def build_prompt_desk(coll, W=0.62, D=0.46, H=1.10):
    bm = bmesh.new()
    for sx in (-1, 1):                                                                                   # the four legs
        for sy in (-1, 1):
            mm.add_box(bm, (sx * (W / 2 - 0.03) - 0.025, sy * (D / 2 - 0.03) - 0.025, 0),
                       (sx * (W / 2 - 0.03) + 0.025, sy * (D / 2 - 0.03) + 0.025, H - 0.03), WOOD)
    mm.add_box(bm, (-W / 2 + 0.02, -D / 2 + 0.02, 0.32), (W / 2 - 0.02, D / 2 - 0.02, 0.35), WOOD)        # the shelf
    mm.add_box(bm, (-W / 2 + 0.03, -D / 2 + 0.03, H - 0.12), (W / 2 - 0.03, D / 2 - 0.03, H - 0.03), WOOD)   # the apron
    mm.add_box(bm, (-W / 2, -D / 2, H - 0.03), (W / 2, D / 2, H), OAK)                                    # the top
    mm.add_box(bm, (-W / 2, D / 2 - 0.03, H), (W / 2, D / 2, H + 0.06), OAK)                              # the back rail
    for sx in (-1, 1):                                                                                   # the hood's cheeks
        mm.add_box(bm, (sx * W / 2 - (0.02 if sx > 0 else 0), 0.0, H), (sx * W / 2 + (0.0 if sx > 0 else 0.02), D / 2, H + 0.42), WOOD)
    mm.add_box(bm, (-W / 2, -0.04, H + 0.4), (W / 2, D / 2, H + 0.43), WOOD)                              # the hood
    mm.add_box(bm, (W / 2, -0.06, H - 0.02), (W / 2 + 0.12, 0.02, H), BRASS)                              # the lamp bracket
    ob = finish('SM_PromptDesk', bm, coll)
    mm.collider_box('COL_PromptDesk', (-W / 2, -D / 2, 0), (W / 2, D / 2, H + 0.06), coll)
    mm.socket('SOCKET_Top', (0, 0, H + 0.02), coll, puzzle='little-theatre.stage-the-wake', note='the property list')
    mm.socket('SOCKET_Lamp', (W / 2 + 0.08, -0.02, H), coll)
    return ob


def build_filings_outline(coll, W=2.38, H=3.39, seed=7):
    import random
    rng = random.Random(seed)
    path = []                                                    # points along the outline, every 6 mm
    def seg(a, b):
        n = max(2, int(((b[0] - a[0]) ** 2 + (b[1] - a[1]) ** 2) ** 0.5 / 0.006))
        path.extend(((a[0] + (b[0] - a[0]) * k / n, a[1] + (b[1] - a[1]) * k / n, w) for k in range(n) for w in (1.0,)))
    seg((-W / 2, 0.0), (-W / 2, H)); seg((-W / 2, H), (W / 2, H)); seg((W / 2, H), (W / 2, 0.0))
    n0 = len(path)
    seg((0.0, 0.02), (0.0, H - 0.02))                               # the seam between the leaves, fainter
    path[n0:] = [(x, z, 0.55) for x, z, _ in path[n0:]]
    for side in (-1, 1):                                            # the two rings, where handles would be
        cx, cz, r = side * 0.18, 1.05, 0.06
        for k in range(70):
            a = 2 * math.pi * k / 70
            path.append((cx + r * math.cos(a), cz + r * math.sin(a), 0.8))
    bm = bmesh.new()
    def speck(x, z):
        s_ = rng.uniform(0.004, 0.011)
        a = rng.uniform(0, 2 * math.pi)
        vs = [bm.verts.new((x + s_ * math.cos(a + t), -0.003, z + s_ * math.sin(a + t) * rng.uniform(0.35, 0.8)))
              for t in (0.0, 2.2, 4.1)]
        f = bm.faces.new(vs[::-1])                                 # facing -Y
        f.material_index = FILINGS
    for x, z, w in path:                                           # thick on the line
        for _ in range(2):
            if rng.random() < 0.6 * w:
                speck(x + rng.gauss(0, 0.012), z + rng.gauss(0, 0.012))
    for _ in range(int(len(path) * 0.3)):                         # a loose scatter round it
        x, z, w = path[rng.randrange(len(path))]
        speck(x + rng.gauss(0, 0.06), max(0.004, z + rng.gauss(0, 0.06)))
    ob = mm.new_object('SM_FilingsOutline', bm, coll, materials())    # (no normal recalc: each speck already faces -Y)
    mm.box_uv(ob)
    return ob


MODULES = [('SM_FilingsOutline', build_filings_outline)] + [(f'SM_ImageBoard_{k.capitalize()}', build_image_board(k)) for k in IMAGES] + [
    ('SM_LocusWindowPanel', build_locus_window_panel), ('SM_PromptDesk', build_prompt_desk), ('SM_LocusLedge', build_locus_ledge), ('SM_PictureHook', build_picture_hook), ('SM_CenotaphPlinth', build_cenotaph_plinth),
           ('SM_SaltGroove', build_salt_groove), ('SM_WallHook', build_wall_hook),
           ('SM_Girdle', build_girdle), ('SM_Bannocks', build_bannocks)]


NO_BAKE = {'SM_FilingsOutline'}


def main():
    """MM_ONLY=SM_A,SM_B builds only those (the rest of the blend is not kept: run it whole before saving the blend)."""
    only = [n for n in os.environ.get('MM_ONLY', '').split(',') if n]
    mods = [m for m in MODULES if not only or m[0] in only]
    mm.reset_scene()
    root = mm.collection('ReadabilityProps')
    out = {}
    for name, fn in mods:
        ob = fn(mm.collection(name, root))
        out[name] = {'tris': mm.tri_count(ob), 'dims': [round(d, 3) for d in ob.dimensions]}
    mm.export_tiled([n for n, _ in mods])
    for name, _ in mods:
        ob = bpy.data.objects[name]
        if name not in NO_BAKE:      # (one flat colour on thousands of loose specks: a bake would only add an atlas, slowly)
            mm.bake_prop(ob, name, 1024 if 'Board' in name or 'Panel' in name else 512)
        mm.export_glb(ob.users_collection[0], name)
    if not only:
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_readability_props.blend'))
    print('READABILITY', out)
    return out


if __name__ == '__main__':
    main()
