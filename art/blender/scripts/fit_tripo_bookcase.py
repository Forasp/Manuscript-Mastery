# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Fit a Tripo bookcase model onto the kit's exact bay (themed bookcase families, 2026-12-05).

    blender -b --factory-startup -P art/blender/scripts/fit_tripo_bookcase.py -- <src.glb> <Name> [tris] [--flip] [--rot90] [--rich]

--rich: a one-bay design keeps its own stiles, pilasters and frieze round the opening (see carve), not only its plinth
and crest; for a design whose character is on its front.

Writes project/assets/models/SM_Bookcase_<Name>.glb and SM_Bookcase_<Name>_Oversize.glb, each the Tripo shell carved
to the kit bay plus the kit's own interior (boards, back, nosings, cubbies), with the kit's colliders and sockets
unchanged, baked to one 1024² basecolor / normal / ORM set (PNG, no compression) in art/textures/baked/, and an LOD1.

The slot geometry never moves: the bay opening (x ±0.469, z 0.10–2.135, from the back to the front) is cut out of
the shell and filled with the kit interior, so every row, slot pitch, socket and collider is the kit's. Ornament
may stand at most 0.03 m proud of the front between 0.10 and 2.135 m (the ladder rail and the hands), and nothing
crosses the 1.0 m pitch; the plinth and the crest above 2.135 m are free.

Orientation: Tripo normalises a model to 1 m tall with its own axes. The wider horizontal axis becomes X; the back is
the flatter extreme of the other axis (more vertices on it), and goes to +Y. --flip turns it 180° when that guess is
wrong; --rot90 swaps the horizontal axes first.
"""
import math
import os
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mm_common as mm          # noqa: E402
import build_bookcase           # noqa: E402

argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
SRC = argv[0]
NAME = argv[1]
TRIS = int(argv[2]) if len(argv) > 2 and argv[2].isdigit() else 1500
FLIP = '--flip' in argv
ROT90 = '--rot90' in argv
RICH = '--rich' in argv
SIZE = 1024
CAGE = 0.08 if RICH else 0.01   # (--rich: the kit's side boards stand where the design has only its columns' backs, a few cm off)


def import_src():
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=SRC)
    obs = [o for o in bpy.data.objects if o not in before and o.type == 'MESH']
    for o in [o for o in bpy.data.objects if o not in before and o.type != 'MESH']:
        bpy.data.objects.remove(o, do_unlink=True)
    bpy.ops.object.select_all(action='DESELECT')
    for o in obs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = obs[0]
    if len(obs) > 1:
        bpy.ops.object.join()
    src = bpy.context.view_layer.objects.active
    src.parent = None
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    src.name = 'TRIPO_SRC'
    return src


def bounds(ob):
    vs = [ob.matrix_world @ v.co for v in ob.data.vertices]
    return Vector([min(v[i] for v in vs) for i in range(3)]), Vector([max(v[i] for v in vs) for i in range(3)]), vs


def orient(src):
    """Tripo delivers every model with its front toward +X (checked square-on from all four axes, 2026-12-05; the
    earlier guess from vertex counts turned cases back to front). Turn it -90 degrees about Z so the front faces -Y,
    the kit convention. --flip turns it a further 180 degrees, --rot90 a further 90 (for a model that is not)."""
    rot = -math.pi / 2
    if FLIP:
        rot += math.pi
    if ROT90:
        rot += math.pi / 2
    src.data.transform(Matrix.Rotation(rot, 4, 'Z'))
    src.data.update()

def opening_width(src):
    """The design's own shelf opening, measured on its front: in the middle third of the height, the vertices in the
    front fifth of the depth are the stiles' faces; the widest central gap between them is the opening."""
    lo, hi, vs = bounds(src)
    ext = hi - lo
    band = [v for v in vs if lo.z + ext.z * 0.33 < v.z < lo.z + ext.z * 0.66 and v.y < lo.y + ext.y * 0.2]
    cx = (lo.x + hi.x) / 2
    left = [v.x for v in band if v.x < cx - ext.x * 0.05]
    right = [v.x for v in band if v.x > cx + ext.x * 0.05]
    if len(left) < 20 or len(right) < 20:
        return ext.x * 0.8
    import statistics
    xl = sorted(left)[int(len(left) * 0.9)]          # the stile's inner edge (robust to stray verts)
    xr = sorted(right)[int(len(right) * 0.1)]
    w = xr - xl
    return w if ext.x * 0.45 < w < ext.x * 0.95 else ext.x * 0.8


def fit(src, D):
    """Scale and place the shell so its own opening is the kit's 0.94 m opening (uniform in X and Z, so the ornament
    keeps its proportions); the height is stretched to at least 2.25; the case body is D deep (ornament in front of
    it keeps its own depth at the same scale), back at y = 0, base at z = 0."""
    lo, hi, _ = bounds(src)
    ext = hi - lo
    s = mm.spec()['bookcase']['inner_width'] / opening_width(src)
    sz = max(s, 2.25 / ext.z)
    # a tall, narrow design: its own upper shelves would stand above the bay as a heavy block; keep the crest within
    # 0.45 m above the 2.25 m case by compressing the height (the body below 2.135 m is the kit's anyway)
    sz = min(sz, 2.70 / ext.z)
    if RICH:
        sz = s                                       # (--rich: true proportions; seat_crown() puts the crown on the case)
    sy = max(D / ext.y, min(s, (D + 0.3) / ext.y))
    m = Matrix.Diagonal((s, sy, sz, 1.0))
    src.data.transform(Matrix.Translation(-Vector(((lo.x + hi.x) / 2, hi.y, lo.z))))
    src.data.transform(m)
    src.data.update()


def seat_crown(src, D):
    """--rich: the design's crown (everything above its opening's top, the soffit: a ray up the middle, behind the front, meets
    its shelves, then the soffit, then the crown's top) is set down on the kit case's top, the opening's top at 2.135 m, at its
    true size; the body below is squeezed into the case's height (the kit's rows fill its opening), so the run ends' columns
    keep their capitals."""
    Hc = mm.spec()['bookcase']['carcass_height']
    lo, hi, _ = bounds(src)
    y = lo.y + (hi.y - lo.y) * 0.25
    hits, z = [], lo.z + (hi.z - lo.z) * 0.5
    while True:
        ok, loc, *_ = src.ray_cast(Vector((0.0, y, z)), Vector((0, 0, 1)))
        if not ok:
            break
        hits.append(loc.z); z = loc.z + 0.002
    if len(hits) < 2:
        print('KIT_CROWN no soffit found', hits, flush=True)
        return
    soffit = hits[-2]
    pl = mm.spec()['bookcase']['plinth_height']
    k = (Hc - pl) / (soffit - pl)
    for v in src.data.vertices:                     # the body squeezed into the case (the ends' columns keep their capitals),
        z = v.co.z                                  # the crown set on top at its own height, the plinth as it is
        v.co.z = z - (soffit - Hc) if z >= soffit else (pl + (z - pl) * k if z > pl else z)
    src.data.update()
    print('KIT_CROWN', {'soffit': round(soffit, 3), 'crown_h': round(hi.z - soffit, 3), 'top_now': round(Hc + hi.z - soffit, 3)}, flush=True)
    # its overhang held to 7 cm past the case's front, pressed back toward the wall (its true size overhung 0.2-0.27 m: a
    # portal's curtain beside a case in the Memory Theatre came through it)
    # (done after the carve, on the carved pieces and on a copy of the design they bake from: squashed before it, the crown's
    #  slanted faces left the exact booleans nothing)
    global CROWN_F, BAKE_SRC
    front = min(v.co.y for v in src.data.vertices if v.co.z >= Hc - 0.02)
    CROWN_F = min(1.0, (D + 0.07) / max(-front, 1e-6))
    BAKE_SRC = src.copy(); BAKE_SRC.data = src.data.copy(); bpy.context.scene.collection.objects.link(BAKE_SRC)
    crown_squash(BAKE_SRC)


CROWN_F, BAKE_SRC = 1.0, None


def crown_squash(ob):
    Hc = mm.spec()['bookcase']['carcass_height']
    if CROWN_F < 1.0:
        for v in ob.data.vertices:
            if v.co.z >= Hc - 0.02:
                v.co.y *= CROWN_F
        ob.data.update()


def box_cutter(name, lo, hi):
    bm = bmesh.new()
    mm.add_box(bm, lo, hi)
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    return ob


def carve(shell, D, part):
    """part 'bay': the shell inside the 1 m pitch with the bay opening cut out. 'endL' / 'endR': the shell beyond the
    pitch on that side (the run-end ornament: figures, columns, pipes)."""
    bc = mm.spec()['bookcase']
    ix, pl, Hc = bc['inner_width'] / 2, bc['plinth_height'], bc['carcass_height']
    cutters = [box_cutter('CUT_Back', (-3.0, 0.0, -1.0), (3.0, 2.0, 6.0))]
    if part == 'bay' and RICH:
        # --rich (a one-bay design, 2026-12-23): the bay keeps the design's own stiles, pilasters and frieze round the
        # opening, within the 1 m pitch; only the opening is cut (the kit's rows fill it) and whatever stands more than
        # 0.03 m proud of the front between the plinth and the opening's top. Bays side by side meet at the pitch line,
        # each with the inner half of its pilaster, so the joint reads as one pilaster
        cutters += [box_cutter('CUT_Proud', (-0.499, -D - 4.0, pl), (0.499, -D - 0.03, Hc)),
                    box_cutter('CUT_Bay', (-ix, -D - 2.0, pl), (ix, -0.002, Hc)),
                    box_cutter('CUT_L', (-3.0, -4.0, -1.0), (-0.499, 1.0, 6.0)),
                    box_cutter('CUT_R', (0.499, -4.0, -1.0), (3.0, 1.0, 6.0))]
    elif part == 'bay':
        # the bay keeps the design's plinth and cornice/crest only; its sides are the kit's plain 0.03 m sides, so
        # bays run on at the 1 m pitch and the side ornament lives on the run-end pieces
        cutters += [box_cutter('CUT_Body', (-3.0, -4.0, pl), (3.0, 1.0, Hc)),
                    box_cutter('CUT_L', (-3.0, -4.0, -1.0), (-0.499, 1.0, 6.0)),
                    box_cutter('CUT_R', (0.499, -4.0, -1.0), (3.0, 1.0, 6.0))]
    elif part == 'wide':
        # the whole design round the bay (option: a wider pitch): only the opening and what stands proud in front of it
        cutters += [box_cutter('CUT_Front', (-ix, -D - 4.0, pl), (ix, -D - 0.03, Hc)),
                    box_cutter('CUT_Bay', (-ix, -D - 2.0, pl), (ix, -0.002, Hc))]
    elif part == 'endL':
        cutters += [box_cutter('CUT_R', (-ix, -4.0, -1.0), (3.0, 1.0, 6.0))]
    else:
        cutters += [box_cutter('CUT_L', (-3.0, -4.0, -1.0), (ix, 1.0, 6.0))]
    for c in cutters:
        mod = shell.modifiers.new(c.name, 'BOOLEAN')
        mod.operation = 'DIFFERENCE'
        mod.solver = 'EXACT'
        mod.object = c
    bpy.context.view_layer.objects.active = shell
    for c in cutters:
        bpy.ops.object.modifier_apply(modifier=c.name)
        bpy.data.objects.remove(c, do_unlink=True)


def decimate(ob, target):
    tri = mm.tri_count(ob)
    if tri <= target:
        return
    mod = ob.modifiers.new('Dec', 'DECIMATE')
    mod.decimate_type = 'COLLAPSE'
    mod.ratio = target / tri
    mod.use_collapse_triangulate = True
    bpy.context.view_layer.objects.active = ob
    bpy.ops.object.modifier_apply(modifier='Dec')


def kit_interior(variant, coll):
    """The kit bay with its cornice faces removed: sides, boards, back, nosings, kick board, cubbies. Its faces carry
    material index 1 so the bake can give them the design's wood as a flat, matt colour."""
    ob = build_bookcase.build_bay(variant, coll)
    bc = mm.spec()['bookcase']
    Hc = bc['carcass_height']
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    kill = [f for f in bm.faces if any(v.co.z > Hc + 1e-4 for v in f.verts)]
    bmesh.ops.delete(bm, geom=kill, context='FACES')
    bm.to_mesh(ob.data)
    bm.free()
    # two slots (0 = shell, 1 = interior) first, then the index, so neither the mesh nor the join clamps it
    ob.data.materials.clear()
    ob.data.materials.append(bpy.data.materials.new('_ShellSlot'))
    ob.data.materials.append(bpy.data.materials.new('_InteriorSlot'))
    for p in ob.data.polygons:
        p.material_index = 1
    print('KIT interior faces', sum(1 for p in ob.data.polygons if p.material_index == 1))
    return ob


def raster_mask(low, size, polys):
    """A size² boolean mask of the UV triangles of these polygon indices (numpy, no PIL in Blender)."""
    import numpy as np
    me = low.data
    uv = me.uv_layers.active.data
    mask = np.zeros((size, size), bool)
    me.calc_loop_triangles()
    for t in me.loop_triangles:
        if t.polygon_index not in polys:
            continue
        p = np.array([uv[li].uv[:] for li in t.loops]) * size
        x0, y0 = np.floor(p.min(0)).astype(int)
        x1, y1 = np.ceil(p.max(0)).astype(int)
        x0, y0, x1, y1 = max(x0 - 2, 0), max(y0 - 2, 0), min(x1 + 2, size), min(y1 + 2, size)
        if x1 <= x0 or y1 <= y0:
            continue
        xs, ys = np.meshgrid(np.arange(x0, x1) + 0.5, np.arange(y0, y1) + 0.5)
        (ax, ay), (bx, by), (cx, cy) = p
        d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
        if abs(d) < 1e-12:
            continue
        l1 = ((by - cy) * (xs - cx) + (cx - bx) * (ys - cy)) / d
        l2 = ((cy - ay) * (xs - cx) + (ax - cx) * (ys - cy)) / d
        l3 = 1 - l1 - l2
        e = -0.06                                        # a little bleed past the edges
        mask[y0:y1, x0:x1] |= (l1 >= e) & (l2 >= e) & (l3 >= e)
    return mask


def bake_from(src, low, name, keep_uv=False):
    """Selected-to-active bakes from the Tripo high mesh: base colour, roughness, metal (via emission), normal; ORM
    packed R = 1 (no AO: no baked lighting), G = roughness, B = metal. Saves art/textures/baked/<name>_*.png.
    keep_uv: bake into the low mesh's own UVs (a shared layout, as the RM volumes' codex) instead of a fresh unwrap."""
    import numpy as np
    sc = bpy.context.scene
    sc.render.engine = 'CYCLES'
    sc.cycles.device = 'CPU'
    sc.cycles.samples = 1
    sc.render.bake.margin = 16
    sc.render.bake.use_selected_to_active = True
    # the kit boards and back sit up to ~0.3 m from the design's own shelves, so the rays reach well past the shell
    sc.render.bake.cage_extrusion = CAGE      # fit_prop.py may raise it (--cage) for deep crevices
    sc.render.bake.max_ray_distance = 0.6
    me = low.data
    interior = {p.index for p in me.polygons if p.material_index == 1}
    if not keep_uv:
        while me.uv_layers:
            me.uv_layers.remove(me.uv_layers[0])
        me.uv_layers.new(name='UVMap')
        bpy.ops.object.select_all(action='DESELECT')
        low.select_set(True)
        bpy.context.view_layer.objects.active = low
        bpy.ops.object.mode_set(mode='EDIT')
        bpy.ops.mesh.select_all(action='SELECT')
        bpy.ops.uv.smart_project(angle_limit=math.radians(60), island_margin=0.01, correct_aspect=True)
        bpy.ops.uv.pack_islands(rotate=True, margin=0.006)
        bpy.ops.object.mode_set(mode='OBJECT')
    tgt = bpy.data.materials.new(f'{name}_bake')
    tgt.use_nodes = True
    me.materials.clear()
    me.materials.append(tgt)
    src_mats = [s.material for s in src.material_slots if s.material]

    def target(img):
        nt = tgt.node_tree
        n = nt.nodes.get('_T') or nt.nodes.new('ShaderNodeTexImage')
        n.name = '_T'
        n.image = img
        nt.nodes.active = n

    def run(kind, img, **kw):
        target(img)
        bpy.ops.object.select_all(action='DESELECT')
        src.select_set(True)
        low.select_set(True)
        bpy.context.view_layer.objects.active = low
        bpy.ops.object.bake(type=kind, use_selected_to_active=True, margin=16, use_clear=True, **kw)

    base = mm._new_image(f'{name}_basecolor', SIZE, 'sRGB')
    sc.render.bake.use_pass_direct = False
    sc.render.bake.use_pass_indirect = False
    sc.render.bake.use_pass_color = True
    run('DIFFUSE', base, pass_filter={'COLOR'})
    rough = mm._new_image(f'{name}_rough', SIZE, 'Non-Color')
    run('ROUGHNESS', rough)
    # metal: route each source material's Metallic into Emission for one EMIT bake
    saved = []
    for m in src_mats:
        nt = m.node_tree
        b = mm._principled(m)
        link = next((l for l in nt.links if l.to_socket == b.inputs['Metallic']), None)
        old_ec = b.inputs['Emission Color'].default_value[:]
        old_es = b.inputs['Emission Strength'].default_value
        if link:
            nt.links.new(link.from_socket, b.inputs['Emission Color'])
        else:
            v = b.inputs['Metallic'].default_value
            b.inputs['Emission Color'].default_value = (v, v, v, 1)
        b.inputs['Emission Strength'].default_value = 1.0
        saved.append((m, b, old_ec, old_es))
    metal = mm._new_image(f'{name}_metal', SIZE, 'Non-Color')
    run('EMIT', metal)
    for m, b, ec, es in saved:
        for l in [l for l in m.node_tree.links if l.to_socket == b.inputs['Emission Color']]:
            m.node_tree.links.remove(l)
        b.inputs['Emission Color'].default_value = ec
        b.inputs['Emission Strength'].default_value = es
    nrm = mm._new_image(f'{name}_normal', SIZE, 'Non-Color')
    run('NORMAL', nrm, normal_space='TANGENT')
    # no AO: the director ruled out baked lighting (2026-12-07), and AO counts as baked lighting. ORM.R is a constant 1 and
    # nothing is folded into the base colour; crevice darkening is the engine's live SSAO only. (The colour bake
    # above takes the COLOR pass alone, so it carries no light either.)

    def px(im):
        return np.array(im.pixels[:], dtype=np.float32).reshape(SIZE, SIZE, 4)
    os.makedirs(mm.BAKED, exist_ok=True)
    orm = mm._new_image(f'{name}_orm', SIZE, 'Non-Color')
    o = np.ones((SIZE, SIZE, 4), np.float32)
    o[..., 1], o[..., 2] = px(rough)[..., 0], px(metal)[..., 0]           # R stays 1: no AO
    b = px(base)
    n = px(nrm)
    print('BAKE', name, 'interior faces', len(interior), 'of', len(me.polygons))
    if interior:
        # the kit interior: the design's own wood (median of the shell's baked colour), matt, not metal, flat normal
        mask = raster_mask(low, SIZE, interior)
        shell_px = b[~mask][..., :3]
        shell_px = shell_px[shell_px.sum(1) > 0.06]
        wood = np.median(shell_px, 0) if len(shell_px) else np.array([0.35, 0.22, 0.12])
        b[mask, :3] = wood
        o[mask, 1], o[mask, 2] = 0.75, 0.0
        n[mask, :3] = (0.5, 0.5, 1.0)
        nrm.pixels[:] = n.ravel()
    # bake misses: texels inside the UV islands where the selected-to-active rays found no source (fit_whole_bookcase's
    # laid back panel, boards, dividers) come out black, roughness 0, metal 0: a black mirror. Paint them the design's
    # wood like the interior above (art/tools/fill_bake_misses.py did the same for the cases fitted before 2026-12-07)
    isl = raster_mask(low, SIZE, set(range(len(me.polygons))))
    miss = isl & (b[..., :3].sum(-1) < 0.03) & (o[..., 1] == 0) & (o[..., 2] == 0)
    if RICH:                                         # (--rich's wider cage finds some metal or roughness where it finds no colour:
        miss = isl & (b[..., :3].sum(-1) < 0.03)     #  black wood, a grey mirror in the room; no walnut is that black)
    if miss.any():
        good = b[isl & ~miss][..., :3]
        good = good[good.sum(1) > 0.24]
        wood = np.median(good, 0) if len(good) else np.array([0.43, 0.28, 0.17])
        b[miss, :3] = wood
        o[miss, 1], o[miss, 2] = 0.75, 0.0
        n[miss, :3] = (0.5, 0.5, 1.0)
        nrm.pixels[:] = n.ravel()
        print('BAKE', name, 'bake-miss texels filled', int(miss.sum()))
    if RICH:                                         # (--rich's wider cage also lands on the columns' sides at a slant: normals laid
        bad = isl & (n[..., 2] < 0.45)               #  near flat to the surface, which light as a grey mirror; those are made flat)
        n[bad, :3] = (0.5, 0.5, 1.0)
        nrm.pixels[:] = n.ravel()
        print('BAKE', name, 'slanted normal texels flattened', int(bad.sum()))
    orm.pixels[:] = o.ravel()
    base.pixels[:] = b.ravel()
    for p in me.polygons:
        p.material_index = 0
    for img, kind in ((base, 'basecolor'), (orm, 'orm'), (nrm, 'normal')):
        img.filepath_raw = os.path.join(mm.BAKED, f'{name}_{kind}.png')
        img.file_format = 'PNG'
        img.save()
    for im in (rough, metal):
        bpy.data.images.remove(im)
    me.materials.clear()
    me.materials.append(mm.atlas_material(name))
    bpy.data.materials.remove(tgt)
    sc.render.engine = 'BLENDER_EEVEE'


def build_end(src, D, side, suffix):
    """A run-end ornament piece: the shell beyond the 1 m pitch on one side, with the bay's origin (place it with the
    run's first bay for EndL, its last for EndR). Slot-less dressing; one box collider; a 512² set."""
    global SIZE
    coll = mm.collection(f'Bookcase_{NAME}_End{side}{suffix}')
    shell = src.copy()
    shell.data = src.data.copy()
    bpy.context.scene.collection.objects.link(shell)
    carve(shell, D, 'end' + side)
    crown_squash(shell)
    if mm.tri_count(shell) < 60:
        bpy.data.objects.remove(shell, do_unlink=True)
        return None
    for c in list(shell.users_collection):
        c.objects.unlink(shell)
    coll.objects.link(shell)
    decimate(shell, TRIS // 2)
    shell.name = shell.data.name = f'SM_Bookcase_{NAME}_End{side}{suffix}'
    lo, hi, _ = bounds(shell)
    mm.collider_box(f'COL_Bookcase_{NAME}_End{side}{suffix}', tuple(lo), tuple(hi), coll)
    size0, SIZE = SIZE, 512
    bake_from(BAKE_SRC or src, shell, shell.name)
    SIZE = size0
    mm.make_lod(shell, 0.3)
    p = mm.export_glb(coll, shell.name)
    return {'name': shell.name, 'tris': mm.tri_count(shell), 'width': round(hi.x - lo.x, 3), 'glb': p}


def build(variant, suffix):
    bc = mm.spec()['bookcase']
    D = bc['variants'][variant]['depth']
    mm.reset_scene()
    coll = mm.collection(f'Bookcase_{NAME}{suffix}')
    src = import_src()
    orient(src)
    fit(src, D)
    if RICH:
        seat_crown(src, D)
    ends = [e for e in (build_end(src, D, 'L', suffix), build_end(src, D, 'R', suffix)) if e]
    shell = src.copy()
    shell.data = src.data.copy()
    shell.name = 'SHELL'
    bpy.context.scene.collection.objects.link(shell)
    carve(shell, D, 'bay')
    crown_squash(shell)
    interior = kit_interior(variant, coll)
    budget = TRIS - mm.tri_count(interior)
    decimate(shell, max(budget, 400))
    shell.data.materials.clear()
    shell.data.materials.append(bpy.data.materials['_ShellSlot'])
    for p in shell.data.polygons:
        p.material_index = 0
    # join the shell into the interior: one visual mesh, the kit's name convention
    bpy.ops.object.select_all(action='DESELECT')
    interior.select_set(True)
    shell.select_set(True)
    bpy.context.view_layer.objects.active = interior
    bpy.ops.object.join()
    vis = interior
    vis.name = vis.data.name = f'SM_Bookcase_{NAME}{suffix}'
    for o in list(coll.objects):            # kit colliders/sockets keep their names, re-labelled for this design
        if o.name.startswith('COL_Bookcase_') or o.name.startswith('SOCKET_'):
            if o.name.startswith('COL_Bookcase_'):
                part = o.name.split('_', 3)[-1]
                o.name = f'COL_Bookcase_{NAME}{suffix}_{part}'
    bake_from(BAKE_SRC or src, vis, vis.name)
    lod = mm.make_lod(vis, 400 / max(mm.tri_count(vis), 1))
    bpy.data.objects.remove(src, do_unlink=True)
    if BAKE_SRC:
        bpy.data.objects.remove(BAKE_SRC, do_unlink=True)
    p = mm.export_glb(coll, vis.name)
    return {'name': vis.name, 'tris': mm.tri_count(vis), 'lod1': mm.tri_count(lod), 'glb': p, 'ends': ends}


def build_wide(variant, suffix):
    """Preview of the wide option: the full design (stiles, figures, arch) round the kit bay, one mesh."""
    bc = mm.spec()['bookcase']
    D = bc['variants'][variant]['depth']
    mm.reset_scene()
    coll = mm.collection(f'Bookcase_{NAME}_Wide{suffix}')
    src = import_src()
    orient(src)
    fit(src, D)
    shell = src.copy()
    shell.data = src.data.copy()
    bpy.context.scene.collection.objects.link(shell)
    carve(shell, D, 'wide')
    interior = kit_interior(variant, coll)
    decimate(shell, max(TRIS - mm.tri_count(interior), 400))
    shell.data.materials.clear()
    shell.data.materials.append(bpy.data.materials['_ShellSlot'])
    for p in shell.data.polygons:
        p.material_index = 0
    bpy.ops.object.select_all(action='DESELECT')
    interior.select_set(True)
    shell.select_set(True)
    bpy.context.view_layer.objects.active = interior
    bpy.ops.object.join()
    vis = interior
    vis.name = vis.data.name = f'SM_Bookcase_{NAME}_Wide{suffix}'
    for o in list(coll.objects):
        if o.name.startswith('COL_Bookcase_'):
            o.name = f'COL_Bookcase_{NAME}_Wide{suffix}_' + o.name.split('_', 3)[-1]
    bake_from(src, vis, vis.name)
    lo, hi, _ = bounds(vis)
    bpy.data.objects.remove(src, do_unlink=True)
    p = mm.export_glb(coll, vis.name)
    return {'name': vis.name, 'tris': mm.tri_count(vis), 'width': round(hi.x - lo.x, 3), 'glb': p}


if __name__ == '__main__':
    if '--wide' in argv:
        print('FIT_RESULT', [build_wide('standard', '')])
        sys.exit(0)
    out = [build('standard', ''), build('oversize', '_Oversize')]
    print('FIT_RESULT', out)
