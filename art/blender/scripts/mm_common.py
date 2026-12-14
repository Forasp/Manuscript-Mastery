# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Shared helpers for the Manuscript Mastery Blender kit scripts.

Run inside Blender (5.2+), via the Blender MCP or `blender -b -P`:

    import sys; sys.path.insert(0, r'<repo>/art/blender/scripts')
    import mm_common, build_books; build_books.main()

Conventions (docs/art-bible.md): metres, Z up in Blender (glTF export turns it
into +Y up), front faces -Y, origin at the base centre, visual mesh
`SM_<Name>`, LODs `SM_<Name>_LOD1`, collision proxies `COL_<Name>_<Part>`,
attachment points `SOCKET_<Name>`.
"""
import json
import math
import os

import bmesh
import bpy
from mathutils import Matrix, Vector

SCRIPTS = os.path.dirname(os.path.abspath(__file__))
ART = os.path.dirname(os.path.dirname(SCRIPTS))
REPO = os.path.dirname(ART)
TEX = os.path.join(ART, 'textures', 'materials')
MODELS_OUT = os.path.join(REPO, 'project', 'assets', 'models')
BAKED = os.path.join(ART, 'textures', 'baked')


def spec():
    with open(os.path.join(ART, 'kit_spec.json'), encoding='utf-8') as f:
        return json.load(f)


def mat_table():
    with open(os.path.join(ART, 'textures', 'materials.json'), encoding='utf-8') as f:
        return json.load(f)['materials']


def surface(m):
    """Lighting's material polish (art/textures/surface.json): the material's sheen and clearcoat values, and a flat
    material's own metal, roughness and colour, and glass's opacity, as custom properties: the glTF exporter writes them as material extras
    and the importer (engine mm/bmat-extras-sheen) copies them into the .bmat. Texture re-tones (the brass) are in
    the maps themselves (texture_tool) and, for an imported kit, art/tools/compress_textures.py materials."""
    try:
        v = json.load(open(os.path.join(ART, 'textures', 'surface.json'), encoding='utf-8')).get(m.name) or {}
    except (OSError, ValueError):
        return m
    for k in ('sheen', 'sheen_tint', 'clearcoat', 'clearcoat_roughness', 'opacity'):
        if k in v:
            m[k] = float(v[k])
    b = m.node_tree.nodes.get('Principled BSDF') if m.use_nodes else None
    if b is not None and float(v.get('opacity', 1.0)) < 1.0:      # glass (engine mm/glass): the exporter writes alphaMode
        b.inputs['Alpha'].default_value = float(v['opacity'])     # BLEND with this alpha, which the importer reads as opacity
        if hasattr(m, 'surface_render_method'):
            m.surface_render_method = 'BLENDED'
        else:
            m.blend_method = 'BLEND'
    if b is not None and not any(nd.type == 'TEX_IMAGE' for nd in m.node_tree.nodes):
        if 'metallic' in v:
            b.inputs['Metallic'].default_value = float(v['metallic'])
        if 'roughness' in v:
            b.inputs['Roughness'].default_value = float(v['roughness'])
        if 'base_srgb' in v:
            b.inputs['Base Color'].default_value = (*srgb_to_linear(v['base_srgb']), 1.0)
    return m


# ------------------------------------------------------------------ scene --
def reset_scene():
    """Empty the open file without reloading it (reloading would drop the
    MCP add-on's timers)."""
    if bpy.context.object and bpy.context.object.mode != 'OBJECT':
        bpy.ops.object.mode_set(mode='OBJECT')
    for o in list(bpy.data.objects):
        bpy.data.objects.remove(o, do_unlink=True)
    for c in list(bpy.data.collections):
        bpy.data.collections.remove(c)
    for lib in list(bpy.data.libraries):       # review renders append from other kit files
        bpy.data.libraries.remove(lib)
    for coll in (bpy.data.meshes, bpy.data.materials, bpy.data.images,
                 bpy.data.node_groups, bpy.data.cameras, bpy.data.lights):
        for d in list(coll):
            if d.users == 0:
                coll.remove(d)
    sc = bpy.context.scene
    sc.unit_settings.system = 'METRIC'
    sc.unit_settings.scale_length = 1.0


def collection(name, parent=None):
    c = bpy.data.collections.get(name) or bpy.data.collections.new(name)
    p = parent or bpy.context.scene.collection
    if c.name not in [x.name for x in p.children]:
        p.children.link(c)
    return c


def new_object(name, bm, coll, mats=()):
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    if me.uv_layers:                      # bmesh names it 'Float2'; materials and bakes expect UVMap
        me.uv_layers[0].name = 'UVMap'
    for m in mats:
        me.materials.append(m)
    ob = bpy.data.objects.new(name, me)
    coll.objects.link(ob)
    return ob


# --------------------------------------------------------------- geometry --
def add_box(bm, lo, hi, mat=0, skip=()):
    """Axis-aligned box from corner lo to hi. skip: faces to leave out,
    any of '-x','+x','-y','+y','-z','+z' (hidden faces cost tris)."""
    x0, y0, z0 = lo
    x1, y1, z1 = hi
    v = [bm.verts.new(p) for p in (
        (x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0),
        (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1))]
    faces = {'-z': (0, 3, 2, 1), '+z': (4, 5, 6, 7), '-y': (0, 1, 5, 4),
             '+y': (2, 3, 7, 6), '-x': (3, 0, 4, 7), '+x': (1, 2, 6, 5)}
    out = []
    for k, idx in faces.items():
        if k in skip:
            continue
        f = bm.faces.new([v[i] for i in idx])
        f.material_index = mat
        out.append(f)
    return out


def add_lathe(bm, profile, segments, mat=0, axis_origin=(0, 0, 0), cap_top=True, cap_bottom=True):
    """Turned part: profile is [(radius, z), ...] bottom to top, spun about Z.
    The painterly kit leans on turned parts (legs, shafts, knobs)."""
    ox, oy, oz = axis_origin
    rings = []
    for r, z in profile:
        ring = []
        for i in range(segments):
            a = 2 * math.pi * i / segments
            ring.append(bm.verts.new((ox + r * math.cos(a), oy + r * math.sin(a), oz + z)))
        rings.append(ring)
    faces = []
    for a, b in zip(rings, rings[1:]):
        for i in range(segments):
            j = (i + 1) % segments
            f = bm.faces.new((a[i], a[j], b[j], b[i]))
            f.material_index = mat
            faces.append(f)
    if cap_bottom and profile[0][0] > 1e-5:
        f = bm.faces.new(list(reversed(rings[0])))
        f.material_index = mat
        faces.append(f)
    if cap_top and profile[-1][0] > 1e-5:
        f = bm.faces.new(rings[-1])
        f.material_index = mat
        faces.append(f)
    return faces


def add_cylinder_between(bm, p0, p1, radius, segments, mat=0, caps=True):
    """Cylinder from point p0 to p1 (rungs, rods, rails)."""
    p0, p1 = Vector(p0), Vector(p1)
    d = p1 - p0
    length = d.length
    rot = d.to_track_quat('Z', 'Y').to_matrix().to_4x4()
    mtx = Matrix.Translation(p0) @ rot
    before = set(bm.verts)
    faces = add_lathe(bm, [(radius, 0.0), (radius, length)], segments, mat,
                      cap_top=caps, cap_bottom=caps)
    new = [v for v in bm.verts if v not in before]
    bmesh.ops.transform(bm, matrix=mtx, verts=new)
    return faces


def transform_faces(bm, faces, mtx):
    verts = {v for f in faces for v in f.verts}
    bmesh.ops.transform(bm, matrix=mtx, verts=list(verts))


# -------------------------------------------------------------- materials --
def tiling_material(name):
    """Blender material from a texture_tool.py map set. Used directly (one
    material assets) or as a bake source (multi-material props)."""
    key = 'MM_' + name
    if key in bpy.data.materials:
        return bpy.data.materials[key]
    m = bpy.data.materials.new(key)
    m.use_nodes = True
    nt = m.node_tree
    nt.nodes.clear()
    out = nt.nodes.new('ShaderNodeOutputMaterial'); out.location = (600, 0)
    bsdf = nt.nodes.new('ShaderNodeBsdfPrincipled'); bsdf.location = (300, 0)
    nt.links.new(bsdf.outputs['BSDF'], out.inputs['Surface'])
    uv = nt.nodes.new('ShaderNodeUVMap'); uv.location = (-700, 0)
    uv.uv_map = 'UVMap'

    def img(kind, colorspace, y):
        n = nt.nodes.new('ShaderNodeTexImage')
        n.location = (-400, y)
        path = os.path.join(TEX, f'{name}_{kind}.png')
        n.image = bpy.data.images.load(path, check_existing=True)
        n.image.colorspace_settings.name = colorspace
        nt.links.new(uv.outputs['UV'], n.inputs['Vector'])
        return n

    base = img('basecolor', 'sRGB', 300)
    nt.links.new(base.outputs['Color'], bsdf.inputs['Base Color'])
    orm = img('orm', 'Non-Color', 0)
    sep = nt.nodes.new('ShaderNodeSeparateColor'); sep.location = (-100, 0)
    nt.links.new(orm.outputs['Color'], sep.inputs['Color'])
    nt.links.new(sep.outputs['Green'], bsdf.inputs['Roughness'])
    nt.links.new(sep.outputs['Blue'], bsdf.inputs['Metallic'])
    nrm = img('normal', 'Non-Color', -300)
    nmap = nt.nodes.new('ShaderNodeNormalMap'); nmap.location = (-100, -300)
    nt.links.new(nrm.outputs['Color'], nmap.inputs['Color'])
    nt.links.new(nmap.outputs['Normal'], bsdf.inputs['Normal'])
    if os.path.exists(os.path.join(TEX, f'{name}_emissive.png')):          # e.g. charred_leather's ember edges
        emi = img('emissive', 'sRGB', -600)
        nt.links.new(emi.outputs['Color'], bsdf.inputs['Emission Color'])
        bsdf.inputs['Emission Strength'].default_value = 1.0
    m['mm_tile_m'] = float(mat_table()[name]['tile_m'])
    return surface(m)


def _proc_material(name):
    key = 'MM_' + name
    if key in bpy.data.materials:
        return None, bpy.data.materials[key]
    m = bpy.data.materials.new(key)
    m.use_nodes = True
    nt = m.node_tree
    nt.nodes.clear()
    out = nt.nodes.new('ShaderNodeOutputMaterial'); out.location = (800, 0)
    bsdf = nt.nodes.new('ShaderNodeBsdfPrincipled'); bsdf.location = (500, 0)
    nt.links.new(bsdf.outputs['BSDF'], out.inputs['Surface'])
    tc = nt.nodes.new('ShaderNodeTexCoord'); tc.location = (-1000, 0)
    m['mm_tile_m'] = 1.0
    return (nt, bsdf, tc), m


def _ramp(nt, src, stops, loc):
    r = nt.nodes.new('ShaderNodeValToRGB'); r.location = loc
    els = r.color_ramp.elements
    while len(els) < len(stops):
        els.new(0.5)
    for e, (pos, col) in zip(els, stops):
        e.position = pos
        e.color = (*col, 1.0)
    nt.links.new(src, r.inputs['Fac'])
    return r


def ember_material(name='ember_cracked', strength=2.0):
    """A banked ember bed (procedural, baked by bake_prop): dark ash-crusted coals with glowing seams between them
    and a few hot cores, so it reads as embers from above instead of one flat glowing plane (game core's bot shot
    036, 2026-12-06). Emission follows the seams only."""
    parts, m = _proc_material(name)
    if parts is None:
        return m
    nt, bsdf, tc = parts
    vor = nt.nodes.new('ShaderNodeTexVoronoi'); vor.location = (-700, 200)
    vor.feature = 'DISTANCE_TO_EDGE'
    vor.inputs['Scale'].default_value = 9.0
    nt.links.new(tc.outputs['Object'], vor.inputs['Vector'])
    noi = nt.nodes.new('ShaderNodeTexNoise'); noi.location = (-700, -200)
    noi.inputs['Scale'].default_value = 3.0
    noi.inputs['Detail'].default_value = 6.0
    nt.links.new(tc.outputs['Object'], noi.inputs['Vector'])
    seam = _ramp(nt, vor.outputs['Distance'], [(0.0, (1, 1, 1)), (0.06, (0, 0, 0))], (-400, 200))
    hot = _ramp(nt, noi.outputs['Fac'], [(0.45, (0.25, 0.25, 0.25)), (0.7, (1, 1, 1))], (-400, -200))
    mul = nt.nodes.new('ShaderNodeMix'); mul.location = (-100, 0)
    mul.data_type = 'RGBA'; mul.blend_type = 'MULTIPLY'
    mul.inputs['Factor'].default_value = 1.0
    nt.links.new(seam.outputs['Color'], mul.inputs['A'])
    nt.links.new(hot.outputs['Color'], mul.inputs['B'])
    glow = _ramp(nt, mul.outputs['Result'], [(0.0, (0, 0, 0)), (0.35, srgb_to_linear('#B8300C')),
                                              (1.0, srgb_to_linear('#FF9A3A'))], (150, -250))
    crust = _ramp(nt, noi.outputs['Fac'], [(0.3, srgb_to_linear('#1A1210')), (0.75, srgb_to_linear('#4A3F38'))],
                  (150, 250))
    nt.links.new(crust.outputs['Color'], bsdf.inputs['Base Color'])
    nt.links.new(glow.outputs['Color'], bsdf.inputs['Emission Color'])
    bsdf.inputs['Emission Strength'].default_value = strength
    bsdf.inputs['Roughness'].default_value = 0.95
    return m


def flame_gradient_material(name='flame_gradient', z0=0.0, z1=0.8):
    """Fire tongues (procedural, baked by bake_prop): white-gold at the root through orange to deep red at the
    tips, by object height between z0 and z1, so a fire reads as flame rather than flat yellow blobs."""
    parts, m = _proc_material(name)
    if parts is None:
        return m
    nt, bsdf, tc = parts
    sep = nt.nodes.new('ShaderNodeSeparateXYZ'); sep.location = (-800, 0)
    nt.links.new(tc.outputs['Object'], sep.inputs['Vector'])
    mr = nt.nodes.new('ShaderNodeMapRange'); mr.location = (-600, 0)
    mr.inputs['From Min'].default_value = z0
    mr.inputs['From Max'].default_value = z1
    nt.links.new(sep.outputs['Z'], mr.inputs['Value'])
    g = _ramp(nt, mr.outputs['Result'], [(0.0, srgb_to_linear('#FFF1C4')), (0.25, srgb_to_linear('#FFC24A')),
                                         (0.6, srgb_to_linear('#FF7A1E')), (1.0, srgb_to_linear('#A8260C'))],
              (-300, 0))
    nt.links.new(g.outputs['Color'], bsdf.inputs['Base Color'])
    nt.links.new(g.outputs['Color'], bsdf.inputs['Emission Color'])
    bsdf.inputs['Emission Strength'].default_value = 4.0
    bsdf.inputs['Roughness'].default_value = 1.0
    return m


def sooty_brick_material(name='fireback_brick'):
    """Firebox brick (procedural, baked by bake_prop): coursed brick with mortar, blackened by soot toward the top
    and centre, so the back of a hearth reads as brick under firelight, not a flat red plane (bot shots 005/006)."""
    parts, m = _proc_material(name)
    if parts is None:
        return m
    nt, bsdf, tc = parts
    # bricks in the wall plane (X along, Z up); the brick node reads XY, so swap Y and Z
    sep = nt.nodes.new('ShaderNodeSeparateXYZ'); sep.location = (-850, 0)
    nt.links.new(tc.outputs['Object'], sep.inputs['Vector'])
    com = nt.nodes.new('ShaderNodeCombineXYZ'); com.location = (-700, 0)
    nt.links.new(sep.outputs['X'], com.inputs['X'])
    nt.links.new(sep.outputs['Z'], com.inputs['Y'])
    br = nt.nodes.new('ShaderNodeTexBrick'); br.location = (-450, 150)
    br.inputs['Scale'].default_value = 1.0
    br.inputs['Brick Width'].default_value = 0.23
    br.inputs['Row Height'].default_value = 0.075
    br.inputs['Mortar Size'].default_value = 0.008
    br.inputs['Color1'].default_value = (*srgb_to_linear('#6A3A2A'), 1)
    br.inputs['Color2'].default_value = (*srgb_to_linear('#4E2C22'), 1)
    br.inputs['Mortar'].default_value = (*srgb_to_linear('#2A2420'), 1)
    nt.links.new(com.outputs['Vector'], br.inputs['Vector'])
    noi = nt.nodes.new('ShaderNodeTexNoise'); noi.location = (-450, -250)
    noi.inputs['Scale'].default_value = 2.5
    noi.inputs['Detail'].default_value = 8.0
    nt.links.new(tc.outputs['Object'], noi.inputs['Vector'])
    # soot rises: more toward the top (Z) and patchy (noise)
    zr = nt.nodes.new('ShaderNodeMapRange'); zr.location = (-450, -500)
    zr.inputs['From Min'].default_value = 0.3
    zr.inputs['From Max'].default_value = 1.6
    nt.links.new(sep.outputs['Z'], zr.inputs['Value'])
    add = nt.nodes.new('ShaderNodeMath'); add.location = (-200, -350); add.operation = 'MULTIPLY_ADD'
    add.inputs[1].default_value = 0.8
    nt.links.new(noi.outputs['Fac'], add.inputs[0])
    nt.links.new(zr.outputs['Result'], add.inputs[2])
    soot = _ramp(nt, add.outputs['Value'], [(0.7, (0, 0, 0)), (1.1, (0.85, 0.85, 0.85))], (0, -350))
    mix = nt.nodes.new('ShaderNodeMix'); mix.location = (250, 100)
    mix.data_type = 'RGBA'
    nt.links.new(soot.outputs['Color'], mix.inputs['Factor'])
    nt.links.new(br.outputs['Color'], mix.inputs['A'])
    mix.inputs['B'].default_value = (*srgb_to_linear('#161210'), 1)
    nt.links.new(mix.outputs['Result'], bsdf.inputs['Base Color'])
    bump = nt.nodes.new('ShaderNodeBump'); bump.location = (250, -250)
    bump.inputs['Strength'].default_value = 0.5
    nt.links.new(br.outputs['Fac'], bump.inputs['Height'])
    nt.links.new(bump.outputs['Normal'], bsdf.inputs['Normal'])
    bsdf.inputs['Roughness'].default_value = 0.92
    return m


def flat_material(name, color, rough=0.6, metal=0.0, emission=None, strength=0.0):
    """Untextured material (wax, flame). Colours are linear RGB tuples."""
    key = 'MM_' + name
    if key in bpy.data.materials:
        return bpy.data.materials[key]
    m = bpy.data.materials.new(key)
    m.use_nodes = True
    b = m.node_tree.nodes.get('Principled BSDF')
    b.inputs['Base Color'].default_value = (*color, 1.0)
    b.inputs['Roughness'].default_value = rough
    b.inputs['Metallic'].default_value = metal
    if emission:
        b.inputs['Emission Color'].default_value = (*emission, 1.0)
        b.inputs['Emission Strength'].default_value = strength
    m['mm_tile_m'] = 1.0
    return surface(m)


def srgb_to_linear(hexstr):
    h = hexstr.lstrip('#')
    c = [int(h[i:i + 2], 16) / 255.0 for i in (0, 2, 4)]
    return tuple(x / 12.92 if x <= 0.04045 else ((x + 0.055) / 1.055) ** 2.4 for x in c)


# --------------------------------------------------------------------- UVs --
def box_uv(ob, grain=None):
    """World-scale tiling UVs: each face is projected along its dominant
    normal axis and scaled by 1/tile_m of its material, so every surface
    gets the texel density in docs/art-bible.md. grain: {material_index:
    'long'|'cross'} turns wood grain to run along (or across) each face's
    longer side."""
    grain = grain or {}
    me = ob.data
    bm = bmesh.new()
    bm.from_mesh(me)
    uvl = bm.loops.layers.uv.verify()
    for f in bm.faces:
        n = f.normal
        ax = max(range(3), key=lambda i: abs(n[i]))
        a, b = [i for i in range(3) if i != ax]
        # keep the texture upright on vertical faces
        if ax != 2:
            a, b = (1 if ax == 0 else 0), 2
        mat = me.materials[f.material_index] if me.materials else None
        tile = float(mat.get('mm_tile_m', 1.0)) if mat else 1.0
        pts = [(l.vert.co[a], l.vert.co[b]) for l in f.loops]
        ea = max(p[0] for p in pts) - min(p[0] for p in pts)
        eb = max(p[1] for p in pts) - min(p[1] for p in pts)
        g = grain.get(f.material_index)
        swap = (g == 'long' and eb > ea) or (g == 'cross' and ea > eb)
        for l in f.loops:
            u, v = l.vert.co[a] / tile, l.vert.co[b] / tile
            l[uvl].uv = (v, u) if swap else (u, v)
    bm.to_mesh(me)
    bm.free()
    me.uv_layers[0].name = 'UVMap'


# --------------------------------------------------------------- colliders --
def collider_box(name, lo, hi, coll, shape='box'):
    """COL_* proxy: an axis-aligned box, tagged for the physics importer via
    a custom property (exported as glTF extras)."""
    bm = bmesh.new()
    add_box(bm, lo, hi)
    ob = new_object(name, bm, coll)
    ob['collider'] = shape
    ob.display_type = 'WIRE'
    ob.hide_render = True
    return ob


def collider_hull(name, src_objects_or_points, coll):
    """COL_* convex hull of points (for round or slanted parts)."""
    bm = bmesh.new()
    pts = src_objects_or_points
    vs = [bm.verts.new(p) for p in pts]
    bmesh.ops.convex_hull(bm, input=vs)
    ob = new_object(name, bm, coll)
    ob['collider'] = 'convex'
    ob.display_type = 'WIRE'
    ob.hide_render = True
    return ob


def socket(name, location, coll, **props):
    e = bpy.data.objects.new(name, None)
    e.empty_display_type = 'ARROWS'
    e.empty_display_size = 0.05
    e.location = location
    for k, v in props.items():
        e[k] = v
    coll.objects.link(e)
    return e


# ------------------------------------------------------------------- stats --
def tri_count(ob):
    return sum(len(p.vertices) - 2 for p in ob.data.polygons)


def make_lod(ob, ratio, suffix='_LOD1'):
    lod = ob.copy()
    lod.data = ob.data.copy()
    lod.name = ob.name + suffix
    lod.data.name = lod.name
    for c in ob.users_collection:
        c.objects.link(lod)
    mod = lod.modifiers.new('Decimate', 'DECIMATE')
    mod.ratio = ratio
    bpy.context.view_layer.objects.active = lod
    with bpy.context.temp_override(object=lod, active_object=lod):
        bpy.ops.object.modifier_apply(modifier=mod.name)
    return lod


# ------------------------------------------------------------------ export --
def export_glb(coll, filename, subdir=None, reorder=True, image_format='AUTO'):
    """Export one prop collection to project/assets/models/<filename>.glb.

    The Bliss importer today reads meshes[0] only, so the visual LOD0 must be
    the first mesh: we export it alone first and then everything, checking
    the order. Settings match docs/art-pipeline.md."""
    out_dir = os.path.join(MODELS_OUT, subdir) if subdir else MODELS_OUT
    os.makedirs(out_dir, exist_ok=True)
    path = os.path.join(out_dir, filename + '.glb')
    bpy.ops.object.select_all(action='DESELECT')
    objs = [o for o in coll.all_objects]
    for o in objs:
        o.hide_set(False)
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    import contextlib, io
    with contextlib.redirect_stdout(io.StringIO()):
      bpy.ops.export_scene.gltf(
        filepath=path, export_format='GLB', use_selection=True,
        export_yup=True, export_apply=True, export_extras=True,
        export_texcoords=True, export_normals=True, export_tangents=False,
        export_materials='EXPORT', export_image_format=image_format, export_image_quality=90,
        export_cameras=False, export_lights=False, export_animations=False)
    if reorder:
        visual_first(path)
    # Blender's duplicate suffixes off node and mesh names (SOCKET_Grip.013 -> SOCKET_Grip):
    # game core looks sockets up by their exact name (art/tools/clean_glb_names.py)
    import importlib.util
    spec = importlib.util.spec_from_file_location('clean_glb_names', os.path.join(ART, 'tools', 'clean_glb_names.py'))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    mod.process(path)
    # coplanar faces of parts modelled through each other flicker in the engine (lead, 2026-11-28): lift them apart
    spec = importlib.util.spec_from_file_location('fix_zfight_glb', os.path.join(ART, 'tools', 'fix_zfight_glb.py'))
    zf = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(zf)
    zf.process(path)
    return path


def export_tiled(names):
    """Advanced-lighting exports: the UNBAKED multi-material objects with
    their world-scale tiling UVs (glTF sampler: repeat) to
    project/assets/models/tiled/. The engine's importer (mm/lighting-advanced)
    makes one part + .bmat per material and repeats tiled textures. Call after
    a build with bake=False; never save the .blend afterwards (the saved
    sources are the baked ones)."""
    out = {}
    for n in names:
        ob = bpy.data.objects[n]
        if ob.data.materials and ob.data.materials[0].name.endswith('_Baked'):
            raise RuntimeError(f'{n} is baked; rebuild with bake=False first')
        used = sorted({ob.data.materials[p.material_index].name for p in ob.data.polygons})
        # WebP (EXT_texture_webp, read by the engine importer): the shared tiling
        # maps are embedded in every glb, so PNG would cost ~5 MB a piece
        p = export_glb(ob.users_collection[0], n, subdir='tiled', reorder=False, image_format='WEBP')
        # flat-colour materials get a solid swatch texture: the game draws a part from the
        # texture its .bmesh embeds, and a factor-only part has none (art/tools/swatch_tiled.py)
        import importlib.util
        spec = importlib.util.spec_from_file_location(
            'swatch_tiled', os.path.join(ART, 'tools', 'swatch_tiled.py'))
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        mod.process(p)
        out[n] = used
    return out


def visual_first(path):
    """Reorder the glb's meshes so the visual LOD0 (`SM_*`, no _LOD suffix)
    is meshes[0], then LODs, then COL_* proxies. Blender sorts by name, which
    would put COL_ first, and the Bliss importer compiles meshes[0] only."""
    import struct
    data = bytearray(open(path, 'rb').read())
    clen, ctype = struct.unpack('<II', data[12:20])
    gltf = json.loads(bytes(data[20:20 + clen]))
    rest = bytes(data[20 + clen:])
    meshes = gltf.get('meshes', [])

    def rank(i):
        n = meshes[i].get('name', '')
        if n.startswith('COL_'):
            return (2, n)
        if '_LOD' in n:
            return (1, n)
        return (0, n)
    order = sorted(range(len(meshes)), key=rank)
    if order == list(range(len(meshes))):
        return
    remap = {old: new for new, old in enumerate(order)}
    gltf['meshes'] = [meshes[i] for i in order]
    for node in gltf.get('nodes', []):
        if 'mesh' in node:
            node['mesh'] = remap[node['mesh']]
    js = json.dumps(gltf, separators=(',', ':')).encode()
    js += b' ' * (-len(js) % 4)
    total = 12 + 8 + len(js) + len(rest)
    out = struct.pack('<III', 0x46546C67, 2, total) + struct.pack('<II', len(js), 0x4E4F534A) + js + rest
    open(path, 'wb').write(out)


def glb_mesh_names(path):
    import struct
    data = open(path, 'rb').read()
    clen, _ = struct.unpack('<II', data[12:20])
    gltf = json.loads(data[20:20 + clen])
    return [m['name'] for m in gltf.get('meshes', [])], gltf


# ------------------------------------------------------------------ review --
def review_render(objects, path, yaw_deg=-35, pitch_deg=18, res=(1280, 720), floor=True, lens=50):
    """Render `objects` for review: warm key (candle-ish), cool fill, dim
    world, a stone floor. Writes art/renders/<path>. The camera frames the
    objects' bounding box from the front-left (front = -Y)."""
    sc = bpy.context.scene
    sc.render.engine = 'BLENDER_EEVEE'
    sc.render.resolution_x, sc.render.resolution_y = res
    sc.render.film_transparent = False
    sc.view_settings.view_transform = 'AgX'
    sc.view_settings.look = 'AgX - Medium High Contrast' if 'AgX - Medium High Contrast' in [
        i.name for i in type(sc.view_settings).bl_rna.properties['look'].enum_items] else 'None'
    bpy.context.view_layer.update()
    rcoll = collection('_Review')
    for o in list(rcoll.objects):
        bpy.data.objects.remove(o, do_unlink=True)
    pts = [o.matrix_world @ Vector(c) for o in objects for c in o.bound_box]
    lo = Vector((min(p.x for p in pts), min(p.y for p in pts), min(p.z for p in pts)))
    hi = Vector((max(p.x for p in pts), max(p.y for p in pts), max(p.z for p in pts)))
    centre = (lo + hi) / 2
    radius = (hi - lo).length / 2
    world = sc.world or bpy.data.worlds.new('World')
    sc.world = world
    world.use_nodes = True
    bg = world.node_tree.nodes.get('Background')
    bg.inputs['Color'].default_value = (0.020, 0.018, 0.022, 1)
    bg.inputs['Strength'].default_value = 1.0
    if floor:
        bm = bmesh.new()
        s = radius * 6
        add_box(bm, (centre.x - s, centre.y - s, lo.z - 0.02), (centre.x + s, centre.y + s, lo.z), skip=('-z',))
        fl = new_object('_ReviewFloor', bm, rcoll, [tiling_material('stone_floor')])
        box_uv(fl)
    cam_d = bpy.data.cameras.new('_ReviewCam'); cam_d.lens = lens
    cam = bpy.data.objects.new('_ReviewCam', cam_d); rcoll.objects.link(cam)
    yaw, pitch = math.radians(yaw_deg), math.radians(pitch_deg)
    fov = 2 * math.atan(18 / lens)
    dist = radius / math.sin(fov / 2) * 1.05
    direction = Vector((math.sin(yaw) * math.cos(pitch), -math.cos(yaw) * math.cos(pitch), math.sin(pitch)))
    cam.location = centre + direction * dist
    cam.rotation_euler = (-direction).to_track_quat('-Z', 'Y').to_euler()
    sc.camera = cam
    for name, colour, energy, offset in (
            ('_Key', (1.0, 0.72, 0.42), 120.0, Vector((-1.2, -1.6, 1.8))),
            ('_Fill', (0.55, 0.65, 1.0), 30.0, Vector((1.8, -1.0, 0.8))),
            ('_Rim', (1.0, 0.85, 0.6), 60.0, Vector((0.6, 1.8, 1.6)))):
        ld = bpy.data.lights.new(name, 'AREA'); ld.color = colour
        ld.energy = energy * max(radius, 0.3) ** 2; ld.size = max(radius, 0.2)
        lo_ = bpy.data.objects.new(name, ld); rcoll.objects.link(lo_)
        lo_.location = centre + offset * max(radius, 0.3) * 1.5
        lo_.rotation_euler = (centre - lo_.location).to_track_quat('-Z', 'Y').to_euler()
    for o in bpy.data.objects:
        if o.name.startswith('COL_') or o.type == 'EMPTY':
            o.hide_render = True
    out = os.path.join(ART, 'renders', path)
    sc.render.filepath = out
    bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
    return out


# -------------------------------------------------------------------- bake --
def _principled(mat):
    return next((n for n in mat.node_tree.nodes if n.type == 'BSDF_PRINCIPLED'), None)


def _output(mat):
    return next(n for n in mat.node_tree.nodes if n.type == 'OUTPUT_MATERIAL' and n.is_active_output)


def _bake_channel(ob, mats, img, socket_name, scale_socket=None):
    """Bake one Principled input to `img` through an Emission shader (works
    for colour and scalar inputs, and for metals, where a diffuse bake
    would come out black)."""
    saved = []
    for m in mats:
        nt = m.node_tree
        bsdf, out = _principled(m), _output(m)
        em = nt.nodes.new('ShaderNodeEmission')
        em.inputs['Strength'].default_value = 1.0
        sock = bsdf.inputs[socket_name]
        if sock.is_linked:
            nt.links.new(sock.links[0].from_socket, em.inputs['Color'])
        else:
            v = sock.default_value
            em.inputs['Color'].default_value = (tuple(v)[:3] + (1.0,)) if hasattr(v, '__len__') else (v, v, v, 1.0)
        if scale_socket is not None and bsdf.inputs[scale_socket].default_value <= 0.0:
            if em.inputs['Color'].is_linked:
                nt.links.remove(em.inputs['Color'].links[0])
            em.inputs['Color'].default_value = (0, 0, 0, 1)
        prev = out.inputs['Surface'].links[0].from_socket
        nt.links.new(em.outputs['Emission'], out.inputs['Surface'])
        saved.append((m, em, prev))
    _set_bake_target(mats, img)
    bpy.ops.object.bake(type='EMIT', margin=16, use_clear=True)
    for m, em, prev in saved:
        m.node_tree.links.new(prev, _output(m).inputs['Surface'])
        m.node_tree.nodes.remove(em)


def _set_bake_target(mats, img):
    for m in mats:
        nt = m.node_tree
        n = nt.nodes.get('_BakeTarget') or nt.nodes.new('ShaderNodeTexImage')
        n.name = '_BakeTarget'
        n.image = img
        uvn = nt.nodes.get('_BakeUV') or nt.nodes.new('ShaderNodeUVMap')
        uvn.name = '_BakeUV'
        uvn.uv_map = 'Atlas'
        nt.links.new(uvn.outputs['UV'], n.inputs['Vector'])
        for x in nt.nodes:
            x.select = False
        n.select = True
        nt.nodes.active = n


def _new_image(name, size, colorspace):
    if name in bpy.data.images:
        bpy.data.images.remove(bpy.data.images[name])
    img = bpy.data.images.new(name, size, size, alpha=False, float_buffer=False)
    img.colorspace_settings.name = colorspace
    return img


def bake_prop(ob, name, size=1024, ao_samples=48):
    """Bake a multi-material prop to one atlas material.

    UVMap (world-scale tiling UVs from box_uv) feeds the source materials; a
    new Atlas UV (smart project) receives the bake. Writes
    art/textures/baked/<name>_{basecolor,normal,orm[,emissive]}.png, then
    swaps the prop to a single material on the atlas and drops the tiling
    UVs, so the glb carries one primitive with TEXCOORD_0 = atlas."""
    import numpy as np
    os.makedirs(BAKED, exist_ok=True)
    sc = bpy.context.scene
    sc.render.engine = 'CYCLES'
    sc.cycles.device = 'CPU'
    sc.render.bake.margin = 16
    me = ob.data
    for m in me.materials:            # shared source materials stay intact
        pass
    if 'Atlas' not in me.uv_layers:
        me.uv_layers.new(name='Atlas')
    me.uv_layers['UVMap'].active_render = True
    me.uv_layers.active = me.uv_layers['Atlas']
    bpy.ops.object.select_all(action='DESELECT')
    ob.hide_set(False)
    ob.select_set(True)
    bpy.context.view_layer.objects.active = ob
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.smart_project(angle_limit=math.radians(60), island_margin=0.012, correct_aspect=True)
    bpy.ops.uv.pack_islands(rotate=True, margin=0.008)
    bpy.ops.object.mode_set(mode='OBJECT')
    mats = [s.material for s in ob.material_slots if s.material]
    paths = {}

    def save(img, kind):
        p = os.path.join(BAKED, f'{name}_{kind}.png')
        img.filepath_raw = p
        img.file_format = 'PNG'
        img.save()
        paths[kind] = p
        return p

    sc.cycles.samples = 1
    base = _new_image(f'{name}_basecolor', size, 'sRGB')
    _bake_channel(ob, mats, base, 'Base Color')
    rough = _new_image(f'{name}_rough', size, 'Non-Color')
    _bake_channel(ob, mats, rough, 'Roughness')
    metal = _new_image(f'{name}_metal', size, 'Non-Color')
    _bake_channel(ob, mats, metal, 'Metallic')
    used = {me.materials[p.material_index].name for p in me.polygons}
    has_emis = any(_principled(m).inputs['Emission Strength'].default_value > 0 for m in mats if m.name in used)
    if has_emis:
        emis = _new_image(f'{name}_emissive', size, 'sRGB')
        _bake_channel(ob, mats, emis, 'Emission Color', scale_socket='Emission Strength')
        save(emis, 'emissive')
    nrm = _new_image(f'{name}_normal', size, 'Non-Color')
    _set_bake_target(mats, nrm)
    bpy.ops.object.bake(type='NORMAL', normal_space='TANGENT', margin=16, use_clear=True)
    save(nrm, 'normal')
    # no AO bake: the director ruled out baked lighting (2026-12-07), and AO counts as baked lighting. ORM.R is a constant 1
    # and nothing is folded into the base colour; crevice darkening is the engine's live SSAO only. (ao_samples is
    # kept in the signature for old callers and ignored.)

    def px(im):
        return np.array(im.pixels[:], dtype=np.float32).reshape(size, size, 4)
    # pack ORM: R = 1 (no AO), G = roughness, B = metal (glTF layout)
    orm = _new_image(f'{name}_orm', size, 'Non-Color')
    o = np.ones((size, size, 4), np.float32)
    o[..., 1] = px(rough)[..., 0]
    o[..., 2] = px(metal)[..., 0]
    orm.pixels[:] = o.ravel()
    save(orm, 'orm')
    save(base, 'basecolor')
    for m in mats:
        for nn in ('_BakeTarget', '_BakeUV'):
            if m.node_tree.nodes.get(nn):
                m.node_tree.nodes.remove(m.node_tree.nodes[nn])
    for im in (rough, metal):
        bpy.data.images.remove(im)
    baked = atlas_material(name, has_emis)
    me.materials.clear()
    me.materials.append(baked)
    me.uv_layers.remove(me.uv_layers['UVMap'])
    me.uv_layers['Atlas'].name = 'UVMap'
    sc.render.engine = 'BLENDER_EEVEE'
    return paths


def atlas_material(name, emissive=False):
    key = f'MM_{name}_Baked'
    if key in bpy.data.materials:
        bpy.data.materials.remove(bpy.data.materials[key])
    m = bpy.data.materials.new(key)
    m.use_nodes = True
    nt = m.node_tree
    bsdf = nt.nodes.get('Principled BSDF')

    def img(kind, cs, y):
        n = nt.nodes.new('ShaderNodeTexImage')
        n.location = (-500, y)
        im = bpy.data.images.get(f'{name}_{kind}')
        if im is None:
            im = bpy.data.images.load(os.path.join(BAKED, f'{name}_{kind}.png'), check_existing=True)
        im.colorspace_settings.name = cs
        n.image = im
        return n
    nt.links.new(img('basecolor', 'sRGB', 300).outputs['Color'], bsdf.inputs['Base Color'])
    orm = img('orm', 'Non-Color', 0)
    sep = nt.nodes.new('ShaderNodeSeparateColor')
    sep.location = (-200, 0)
    nt.links.new(orm.outputs['Color'], sep.inputs['Color'])
    nt.links.new(sep.outputs['Green'], bsdf.inputs['Roughness'])
    nt.links.new(sep.outputs['Blue'], bsdf.inputs['Metallic'])
    nm = nt.nodes.new('ShaderNodeNormalMap')
    nm.location = (-200, -300)
    nt.links.new(img('normal', 'Non-Color', -300).outputs['Color'], nm.inputs['Color'])
    nt.links.new(nm.outputs['Normal'], bsdf.inputs['Normal'])
    if emissive:
        nt.links.new(img('emissive', 'sRGB', -600).outputs['Color'], bsdf.inputs['Emission Color'])
        bsdf.inputs['Emission Strength'].default_value = 4.0
    return m
