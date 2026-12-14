# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Document props: one SM_Doc_<id> per `kind: document` item, sized from
writing's dimensions_cm, its face textured from art/tools/document_props.py
(art/textures/props/doc_<id>.png, documents.json). Lies flat: the face is +Z,
the text's top toward +Y, origin at the centre of the underside.

Paper and card are thin slabs (edges in the paper colour); the shrine plaque
is a 2 cm slate slab; the globe-maker's plate has a brass edge strip. Each
carries SOCKET_Grip at the face centre (held = read) and its id and home slot
as custom properties.

    import build_documents as bd; bd.main(save_blend=False); mm.export_tiled(bd.names())
"""
import json
import math
import os

import bmesh
import bpy

import mm_common as mm

DOCS = os.path.join(mm.ART, 'textures', 'props', 'documents.json')
PAPER = {'cream': '#EDE3CB', 'buff': '#D8C29A', 'ivory': '#F0EADA', 'grey-brown': '#9A8A72', 'slate': '#8E9497',
         'horn': '#C49A55', 'gesso': '#ECE6D6', 'brass': '#9C7E44'}   # brass: a house plate, its grooves blacked
CORDS = [('straw', '#CDB77A', 9, 0.0035), ('ochre', '#B8862E', 9, 0.0035), ('rust', '#8E3A22', 8, 0.0035),
         ('green', '#3E7A45', 1, 0.0018)]   # the First Keeper's four runs; the green thread is finer


def index():
    return json.load(open(DOCS, encoding='utf-8'))['documents']


def mesh_name(did):
    return 'SM_Doc_' + ''.join(w.capitalize() for w in did.split('-'))


def names():
    return [mesh_name(d) for d in index()]


def face_material(did, rel):
    key = f'MM_doc_{did}'
    if key in bpy.data.materials:
        return bpy.data.materials[key]
    m = bpy.data.materials.new(key)
    m.use_nodes = True
    nt = m.node_tree
    n = nt.nodes.new('ShaderNodeTexImage')
    n.image = bpy.data.images.load(os.path.join(mm.REPO if hasattr(mm, 'REPO') else os.path.dirname(mm.ART), rel), check_existing=True)
    uv = nt.nodes.new('ShaderNodeUVMap'); uv.uv_map = 'UVMap'
    nt.links.new(uv.outputs['UV'], n.inputs['Vector'])
    bsdf = nt.nodes['Principled BSDF']
    nt.links.new(n.outputs['Color'], bsdf.inputs['Base Color'])
    bsdf.inputs['Roughness'].default_value = 0.85
    m['mm_tile_m'] = 1.0
    m['mm_planar'] = True
    return m


def build_cords(did, d, coll):
    """the-first-keepers-count: a tangle of knotted cords in a shallow wooden tray on straw.
    A finger-thick main cord, four runs of pendants (straw, ochre, rust, one fine green thread
    whose last knot is half made), knot clusters along each, and a clay toggle."""
    import random
    from mathutils import Vector
    rng = random.Random(17)
    W, H, T = d['size_m'][0], d['size_m'][1], 0.06
    wall, base = 0.012, 0.01
    mats = [mm.flat_material('tray_wood', mm.srgb_to_linear('#6B4A2E'), rough=0.75),
            mm.flat_material('tray_straw', mm.srgb_to_linear('#A88E52'), rough=0.95),
            mm.flat_material('cord_main', mm.srgb_to_linear('#BFA66A'), rough=0.95),
            mm.flat_material('clay_toggle', mm.srgb_to_linear('#A06A48'), rough=0.9)]
    mats += [mm.flat_material(f'cord_{n}', mm.srgb_to_linear(c), rough=0.95) for n, c, _, _ in CORDS]
    bm = bmesh.new()
    mm.add_box(bm, (-W / 2, -H / 2, 0), (W / 2, H / 2, base), 0)
    for lo, hi in (((-W / 2, -H / 2, base), (W / 2, -H / 2 + wall, T)), ((-W / 2, H / 2 - wall, base), (W / 2, H / 2, T)),
                   ((-W / 2, -H / 2 + wall, base), (-W / 2 + wall, H / 2 - wall, T)), ((W / 2 - wall, -H / 2 + wall, base), (W / 2, H / 2 - wall, T))):
        mm.add_box(bm, lo, hi, 0)
    mm.add_box(bm, (-W / 2 + wall, -H / 2 + wall, base), (W / 2 - wall, H / 2 - wall, base + 0.008), 1)
    z0 = base + 0.008
    def strand(pts, r, mat, seg=6):
        for a, b in zip(pts, pts[1:]):
            mm.add_cylinder_between(bm, a, b, r, seg, mat, caps=False)
    def knot(p, r, mat):
        mm.add_cylinder_between(bm, (p[0] - r * 0.9, p[1], p[2]), (p[0] + r * 0.9, p[1], p[2]), r * 2.2, 8, mat)
    # main cord across the top of the tray, slightly wandering
    xs = [-W / 2 + 0.05 + i * (W - 0.10) / 14 for i in range(15)]
    main = [(x, H / 2 - 0.07 + math.sin(i * 0.9) * 0.012, z0 + 0.0075) for i, x in enumerate(xs)]
    strand(main, 0.0075, 2, 8)
    mm.add_cylinder_between(bm, (main[-1][0], main[-1][1], z0 + 0.0075), (main[-1][0] + 0.03, main[-1][1], z0 + 0.0075), 0.011, 10, 3)
    total = sum(n for _, _, n, _ in CORDS)
    k = 0
    for ci, (name, col, n, r) in enumerate(CORDS):
        for j in range(n):
            t = (k + 0.5) / total; k += 1
            x0 = -W / 2 + 0.07 + t * (W - 0.16)
            y0 = H / 2 - 0.07
            length = rng.uniform(0.24, 0.32) if name != 'green' else 0.30
            pts, x, y = [], x0, y0
            drift = rng.uniform(-0.25, 0.25)
            for s in range(10):
                pts.append((x, y, z0 + r + (0.004 if s % 3 == 1 else 0.0)))
                y -= length / 9
                x += math.sin(s * 0.7 + j) * 0.006 + drift * length / 9
                x = max(-W / 2 + wall + 0.01, min(W / 2 - wall - 0.01, x))
            strand(pts, r, 4 + ci, 5)
            clusters = 3 if name != 'green' else 2
            for c in range(clusters):
                p = pts[2 + c * 3]
                for q in range(rng.randint(1, 4) if name != 'green' else 1):
                    knot((p[0], p[1] - q * r * 3.2, p[2]), r, 4 + ci)
            if name == 'green':                                  # the last knot, only half made: a loop
                p = pts[-1]
                loop = [(p[0] + math.cos(a) * 0.006, p[1] - 0.006 + math.sin(a) * 0.006, p[2]) for a in
                        [i * math.tau / 10 for i in range(9)]]
                strand(loop, r * 0.9, 4 + ci, 5)
    name = mesh_name(did)
    ob = mm.new_object(name, bm, coll, mats)
    mm.box_uv(ob)
    ob['document'] = did
    ob['home_slot'] = d.get('home_slot') or ''
    mm.collider_box(f'COL_{name[3:]}', (-W / 2, -H / 2, 0), (W / 2, H / 2, T), coll)
    mm.socket('SOCKET_Grip', (0, 0, z0 + 0.01), coll, held=True, reads=did)
    return ob


def build_doc(did, d, coll):
    if did == 'the-first-keepers-count':
        return build_cords(did, d, coll)
    w, h, t = d['size_m']
    t = max(t, 0.0004)
    brass = d['paper'] == 'brass'
    edge = mm.flat_material(f'doc_edge_{d["paper"]}', mm.srgb_to_linear(PAPER[d['paper']]), rough=0.45 if brass else 0.9,
                            metal=0.85 if brass else 0.0)
    mats = [face_material(did, d['file']), edge, mm.flat_material('brass_edge', mm.srgb_to_linear('#8A6C34'), rough=0.4, metal=0.85)]
    bm = bmesh.new()
    mm.add_box(bm, (-w / 2, -h / 2, 0), (w / 2, h / 2, t), 1)
    bm.normal_update()                       # add_box leaves normals unset: without this no face got the text
    for f in bm.faces:
        if f.normal.z > 0.9:
            f.material_index = 0
    if did == 'the-great-globe-makers-plate':                                   # brass edge strip
        s = 0.006
        for x0, y0, x1, y1 in ((-w / 2 - s, -h / 2 - s, w / 2 + s, -h / 2), (-w / 2 - s, h / 2, w / 2 + s, h / 2 + s),
                               (-w / 2 - s, -h / 2, -w / 2, h / 2), (w / 2, -h / 2, w / 2 + s, h / 2)):
            mm.add_box(bm, (x0, y0, -0.001), (x1, y1, t + 0.002), 2)
    name = mesh_name(did)
    ob = mm.new_object(name, bm, coll, mats)
    me = ob.data
    uvl = me.uv_layers[0] if me.uv_layers else me.uv_layers.new(name='UVMap')
    me.uv_layers[0].name = 'UVMap'
    for p in me.polygons:
        for li in p.loop_indices:
            v = me.vertices[me.loops[li].vertex_index].co
            if p.material_index == 0:
                uvl.data[li].uv = ((v.x + w / 2) / w, (v.y + h / 2) / h)
            else:
                uvl.data[li].uv = (v.x * 4 + v.z * 4, v.y * 4 + v.z * 4)
    ob['document'] = did
    ob['home_slot'] = d.get('home_slot') or ''
    mm.collider_box(f'COL_{name[3:]}', (-w / 2, -h / 2, 0), (w / 2, h / 2, max(t, 0.002)), coll)
    mm.socket('SOCKET_Grip', (0, 0, t), coll, held=True, reads=did)
    return ob


def main(save_blend=True):
    mm.reset_scene()
    root = mm.collection('Documents')
    out = {}
    for did, d in index().items():
        ob = build_doc(did, d, mm.collection(mesh_name(did), root))
        out[ob.name] = [round(x, 3) for x in ob.dimensions]
    if save_blend:
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(mm.ART, 'blender', 'kit_documents.blend'))
    return out
