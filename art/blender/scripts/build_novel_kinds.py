# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Novel's other kinds (writing/novel.md § Changeling, spells.md: join + name turns Novel into
the next of its kinds: calico cat, hare, Boston terrier, red fox (design ruling, 2026-11-28: the barn owl is cut, and
SK_Novel_Owl retired once game core switched to the terrier); the collar, the bell and the name stay the same).
Game core shows them as Novel Form 1..3.

  SK_Novel_Hare  a brown hare: long hind feet, a white scut, long black-tipped ears
  SK_Novel_Terrier  a Boston terrier: black with the white muzzle band, blaze, chest and feet, a broad
                 round skull, a short muzzle, big round dark eyes set wide, tall bat ears, a stub tail
  SK_Novel_Fox   a red fox: russet, the white bib and tail tip, black stockings and ear backs

Each is one skinned mesh on the small-quadruped rig (art/rigs/small_quadruped.json, the same
25 bone names as SK_Novel, so the engine treats all four alike), wearing the wakeful collar with
its bell and NOVEL tag, with the same seven clips by name: idle, walk, trot, sit, petted, fetch,
loaf, the cat's clips on each kind's own proportions. Same sockets as SK_Novel. Faces -Y; in place.

    import build_novel_kinds as nk
    nk.main()                 # build the three meshes (unbaked) into kit_novel_kinds.blend
    nk.bake_all()             # bake each to its atlas
    nk.rig_all()              # rig, clips
    nk.export_all()           # project/assets/models/SK_Novel_<Kind>.glb
"""
import os

import bmesh
import bpy
from mathutils import Matrix, Vector

import mm_common as mm
import build_novel as bn
from build_novel import (CALICO, THREAD, BUTTON, EYE, NOSE, GREEN, RIBBON, CORD_A, CORD_B, CORD_C, BRASS, INNER_EAR,
                         PALE, TAG, GROUND, EYE_IMG, RIBBON_COLLAR, MOUTH, WHISKER, INNER_FUR)

TEX = os.path.join(mm.ART, 'textures', 'props')
# after build_novel's 19 slots. The seven _UNUSED slots were the barn owl's (cut, design ruling 2026-11-28): they stay as
# placeholders so the other kinds' slots don't move
(HARE_COAT, HARE_BELLY, FOX_COAT, FOX_WHITE, FOX_BLACK, _UNUSED_24, _UNUSED_25, _UNUSED_26, _UNUSED_27, _UNUSED_28,
 _UNUSED_29, EYE_FOX, EYE_HARE, _UNUSED_32, TERR_BLACK, TERR_WHITE, EYE_TERRIER) = range(19, 36)
KINDS = ('Hare', 'Terrier', 'Fox')
BLEND = os.path.join(mm.ART, 'blender', 'kit_novel_kinds.blend')
COLLAR_MATS = (CORD_A, CORD_B, CORD_C, BRASS, TAG, RIBBON_COLLAR)
KEEP = bn.KEEP_UV + (EYE_FOX, EYE_HARE, EYE_TERRIER)                        # the kinds' eyes keep their own UVs too


def kind_materials():
    # seamless coats (bn.coat_material: noise in the model's own space, fur as a bump), as the calico's
    f = lambda n, c, r=0.6: mm.flat_material(n, mm.srgb_to_linear(c), rough=r)
    eye = lambda k: bn.img_material(f'eye_{k}', f'novel_eye_{k}.png', 1.0, 0.08)
    co = bn.coat_material
    return [co('hare', '#8E6E4A', [('#7A5C3E', 7.0, 0.6, (3.1, 0, 0)), ('#9E8060', 11.0, 0.63, (0, 5.3, 2))], fur=0.2),
            co('hare_belly', '#ECE4D4', [], fur=0.12),
            co('fox', '#C0602A', [('#A84E24', 5.0, 0.62, (1.7, 2.2, 0)), ('#CC6E34', 9.0, 0.63, (0, 0, 4.4))], fur=0.18),
            co('fox_white', '#EFE8DC', [], fur=0.12), co('fox_black', '#2A221E', [], fur=0.15),
            *[f(f'unused_{i}', '#808080') for i in range(24, 30)],
            eye('fox'), eye('hare'), f('unused_32', '#808080'),
            co('terrier', '#1E1A1A', [('#2B2421', 6.0, 0.6, (1.3, 2.1, 0)), ('#141112', 10.0, 0.63, (0, 3.7, 1.9))], fur=0.1, rough=0.55),
            co('terrier_white', '#EEEAE2', [], fur=0.08),
            eye('terrier')]


# ----------------------------------------------------------- the graphs --
def _quad_edges(n):
    e = [('hip', 'mid'), ('mid', 'chest'), ('chest', 'neck'), ('neck', 'head'), ('head', 'muzzle'),
         ('hip', 'tail1'), ('tail1', 'tail2'), ('tail2', 'tail3'), ('tail3', 'tail4'), ('tail4', 'tail5')]
    for s in 'LR':
        e += [('chest', f'sh{s}'), (f'sh{s}', f'el{s}'), (f'el{s}', f'wr{s}'), (f'wr{s}', f'pa{s}'),
              ('hip', f'hp{s}'), (f'hp{s}', f'kn{s}'), (f'kn{s}', f'ho{s}'), (f'ho{s}', f'hf{s}')]
    return e


# the fox sits upright like the cat with its brush laid round its forefeet (fitted to the floor, off the body)
FOX_SIT_TAIL = {'tail_01': (14.8, 0, 61.8), 'tail_02': (-41.8, 0, 67.6), 'tail_03': (-24.2, 0, 28.5),
                'tail_04': (-12.0, 0, 7.1), 'tail_05': (0, 0, 15)}      # the brush along the flank to the forelegs


def graph(kind, grounded=True):
    """The kind as a skin graph with the cat's node names (so bn.rig_bones() rigs it). Faces -Y."""
    if kind == 'Hare':
        n = {'hip': ((0, 0.11, 0.225), (0.075, 0.078)), 'mid': ((0, 0.0, 0.228), (0.068, 0.07)),
             'chest': ((0, -0.12, 0.225), (0.058, 0.066)), 'neck': ((0, -0.19, 0.272), 0.044),
             'head': ((0, -0.235, 0.315), (0.034, 0.032)), 'muzzle': ((0, -0.283, 0.296), (0.012, 0.01)),
             'tail1': ((0, 0.172, 0.236), 0.026), 'tail2': ((0, 0.188, 0.25), 0.024), 'tail3': ((0, 0.198, 0.262), 0.02),
             'tail4': ((0, 0.203, 0.272), 0.015), 'tail5': ((0, 0.205, 0.28), 0.01)}
        for s, sx in (('L', -1), ('R', 1)):
            n.update({f'sh{s}': ((sx * 0.04, -0.125, 0.19), 0.03), f'el{s}': ((sx * 0.04, -0.135, 0.115), 0.021),
                      f'wr{s}': ((sx * 0.038, -0.13, 0.035), 0.016), f'pa{s}': ((sx * 0.038, -0.15, 0.011), (0.02, 0.015)),
                      f'hp{s}': ((sx * 0.052, 0.12, 0.19), 0.046), f'kn{s}': ((sx * 0.056, 0.06, 0.12), 0.03),
                      f'ho{s}': ((sx * 0.056, 0.17, 0.045), 0.017), f'hf{s}': ((sx * 0.052, 0.07, 0.011), (0.022, 0.014))})
    elif kind == 'Fox':
        # the body (2026-11-27): a deep chest and a tucked-up waist, a ruff at the neck, haunches over the hind legs
        n = {'hip': ((0, 0.13, 0.25), (0.058, 0.062)), 'mid': ((0, 0.0, 0.268), (0.05, 0.052)),
             'chest': ((0, -0.13, 0.252), (0.064, 0.084)), 'neck': ((0, -0.2, 0.305), (0.052, 0.054)),
             'head': ((0, -0.25, 0.34), (0.034, 0.03)), 'muzzle': ((0, -0.33, 0.316), (0.01, 0.008)),
             'tail1': ((0, 0.19, 0.255), 0.03), 'tail2': ((0, 0.26, 0.238), 0.045), 'tail3': ((0, 0.33, 0.212), 0.052),
             'tail4': ((0, 0.39, 0.19), 0.045), 'tail5': ((0, 0.43, 0.176), 0.03)}
        for s, sx in (('L', -1), ('R', 1)):
            n.update({f'sh{s}': ((sx * 0.042, -0.135, 0.225), 0.034), f'el{s}': ((sx * 0.042, -0.145, 0.135), 0.024),
                      f'wr{s}': ((sx * 0.04, -0.14, 0.04), 0.018), f'pa{s}': ((sx * 0.04, -0.16, 0.011), (0.022, 0.016)),
                      f'hp{s}': ((sx * 0.05, 0.13, 0.21), 0.05), f'kn{s}': ((sx * 0.052, 0.085, 0.135), 0.034),
                      f'ho{s}': ((sx * 0.05, 0.16, 0.065), 0.019), f'hf{s}': ((sx * 0.05, 0.135, 0.011), (0.022, 0.016))})
    elif kind == 'Terrier':
        # a Boston terrier: compact and short-coupled, a broad deep chest, straight legs, a big round skull on a
        # short neck, a short blunt muzzle, a stub of a tail
        n = {'hip': ((0, 0.10, 0.24), (0.06, 0.062)), 'mid': ((0, 0.0, 0.25), (0.062, 0.064)),
             'chest': ((0, -0.10, 0.25), (0.072, 0.085)), 'neck': ((0, -0.16, 0.30), (0.05, 0.052)),
             'head': ((0, -0.20, 0.345), (0.05, 0.046)), 'muzzle': ((0, -0.245, 0.33), (0.012, 0.01)),
             'tail1': ((0, 0.15, 0.262), 0.016), 'tail2': ((0, 0.162, 0.268), 0.012), 'tail3': ((0, 0.17, 0.27), 0.009),
             'tail4': ((0, 0.174, 0.271), 0.006), 'tail5': ((0, 0.177, 0.272), 0.004)}
        for s, sx in (('L', -1), ('R', 1)):
            n.update({f'sh{s}': ((sx * 0.05, -0.10, 0.21), 0.034), f'el{s}': ((sx * 0.05, -0.105, 0.13), 0.026),
                      f'wr{s}': ((sx * 0.048, -0.10, 0.045), 0.019), f'pa{s}': ((sx * 0.048, -0.115, 0.011), (0.022, 0.016)),
                      f'hp{s}': ((sx * 0.05, 0.105, 0.22), 0.048), f'kn{s}': ((sx * 0.054, 0.07, 0.14), 0.032),
                      f'ho{s}': ((sx * 0.05, 0.13, 0.065), 0.019), f'hf{s}': ((sx * 0.05, 0.11, 0.011), (0.022, 0.016))})
    else:
        raise ValueError(f'no such kind: {kind} (the kinds are {KINDS})')
    if grounded:
        n = {k: ((p[0], p[1], p[2] + GROUND), r) for k, (p, r) in n.items()}
    return n, _quad_edges(n)


# ------------------------------------------------------------ the heads --
def head_parts(bm, kind, n, bvh):
    """The art pass (2026-11-26): each kind's sculpted head (bn.head_shell) over its skin graph's head, eyes with
    pupils and lids in their sockets, cupped ears with inner fur, the nose and whiskers."""
    h = Vector(n['head'][0])
    if kind == 'Hare':
        c = h + Vector((0, -0.004, -0.002))
        socks, nose = bn.head_shell(bm, c, (0.045, 0.055, 0.044), CALICO, muzzle=0.45, muzzle_len=0.55, socket=(0.68, 0.18),
                                    socket_depth=0.1, snout_narrow=0.25)
        for s, sp in zip((-1, 1), socks):
            bn.eye_with_lids(bm, sp + Vector((-s * 0.002, 0.002, 0)), 0.0115, EYE_HARE, CALICO, look=Vector((s * 1.0, -0.55, 0.05)))
            bn.ear_cup(bm, c + Vector((s * 0.018, 0.012, 0.036)), Vector((s * 0.18, 0.25, 1.0)), Vector((s * 0.3, -1, 0.1)),
                       0.105, 0.019, HARE_COAT, INNER_EAR, INNER_FUR)
        bn.nose_mouth(bm, nose + Vector((0, -0.001, 0.002)), 0.005, NOSE, MOUTH, WHISKER, pad_x=0.01, whiskers=3)
    elif kind == 'Fox':
        c = h + Vector((0, -0.004, -0.002))
        socks, nose = bn.head_shell(bm, c, (0.05, 0.05, 0.04), CALICO, muzzle=0.45, muzzle_len=1.3, socket=(0.45, 0.22),
                                    socket_depth=0.13, snout_narrow=0.6)
        for s, sp in zip((-1, 1), socks):
            bn.eye_with_lids(bm, sp + Vector((-s * 0.001, 0.004, 0)), 0.0085, EYE_FOX, CALICO, look=Vector((s * 0.35, -1, 0.05)))
            bn.ear_cup(bm, c + Vector((s * 0.03, 0.01, 0.03)), Vector((s * 0.25, 0.05, 1.0)), Vector((s * 0.35, -1, 0.1)),
                       0.07, 0.03, FOX_BLACK, INNER_EAR, INNER_FUR)
        bn.nose_mouth(bm, nose + Vector((0, -0.001, 0.002)), 0.0065, BUTTON, MOUTH, WHISKER, pad_x=0.008, whiskers=3)
    elif kind == 'Terrier':
        # the Boston's head: a broad, flat-topped skull, the short square muzzle, big round eyes set wide and looking
        # ahead, tall bat ears standing up and out, a black button nose
        c = h + Vector((0, -0.002, -0.002))
        socks, nose = bn.head_shell(bm, c, (0.058, 0.05, 0.048), CALICO, muzzle=0.62, muzzle_len=0.42, socket=(0.5, 0.18),
                                    socket_depth=0.12, snout_narrow=-0.05)          # a broad, square muzzle
        for s, sp in zip((-1, 1), socks):
            bn.eye_with_lids(bm, sp + Vector((-s * 0.001, 0.002, 0)), 0.0128, EYE_TERRIER, CALICO, look=Vector((s * 0.28, -1, 0.04)), lid=0.12)
            bn.ear_cup(bm, c + Vector((s * 0.038, 0.014, 0.034)), Vector((s * 0.55, 0.08, 1.0)), Vector((s * 0.45, -1, 0.05)),
                       0.07, 0.046, TERR_BLACK, INNER_EAR, INNER_FUR, arc=140)          # bat ears: big, set wide, open
        bn.nose_mouth(bm, nose + Vector((0, -0.002, 0.004)), 0.0105, FOX_BLACK, MOUTH, WHISKER, pad_x=0.016, whiskers=0)


def collar_at(kind, n):
    p, r = n['neck']
    r = r if not isinstance(r, tuple) else max(r)
    c = Vector(p) + Vector((0, 0.004, -0.012))
    return c, r + 0.003


def regions(ob, kind, n):
    """Paint the body's fur by region (the skin graph comes out all CALICO)."""
    me = ob.data
    for p in me.polygons:
        if p.material_index != CALICO:
            continue
        c, nz, ny = p.center, p.normal.z, p.normal.y
        if kind == 'Hare':
            m = HARE_COAT
            if nz < -0.45 or (c.y > 0.165 and c.z > 0.2):          # the belly, the chin, the white scut
                m = HARE_BELLY
            if c.z > 0.38:                                          # (never the body: ears are separate)
                m = FOX_BLACK
        elif kind == 'Fox':
            m = FOX_COAT
            if (c.y < -0.15 and nz < -0.15 and c.z > 0.12) or (c.y < -0.3 and c.z < 0.312) or c.y > 0.415:
                m = FOX_WHITE                                       # the bib, the lower jaw, the tail's tip
            elif c.z < 0.085 and abs(c.x) > 0.018:
                m = FOX_BLACK                                       # the stockings
        elif kind == 'Terrier':
            # black with the Boston's white: a band round the muzzle, a blaze up the forehead, the chest, the forefeet and
            # hind feet
            m = TERR_BLACK
            hx, hy, hz = n['head'][0]
            ch = n['chest'][0]
            near_head = (c - Vector((hx, hy, hz))).length < 0.075
            if near_head and ((c.y < hy - 0.028 and c.z < hz - 0.004) or (abs(c.x) < 0.0085 and c.y < hy - 0.012)):
                m = TERR_WHITE
            elif not near_head and c.y < ch[1] + 0.035 and ny < -0.3 and ch[2] - 0.12 < c.z < n['neck'][0][2] - 0.01:
                m = TERR_WHITE                                      # the chest
            elif c.y < -0.06 and c.z < ch[2] - 0.05:
                m = TERR_WHITE                                      # the forelegs, white from under the chest down
            elif c.z < GROUND + 0.035:
                m = TERR_WHITE                                      # the hind feet
        p.material_index = m
    # the hare's ears: their outer faces above the tip line go black
    if kind == 'Hare':
        for p in me.polygons:
            if p.material_index == HARE_COAT and p.center.z > n['head'][0][2] + 0.09:
                p.material_index = FOX_BLACK


def build_kind_mesh(kind, coll):
    n, e = graph(kind)
    body = bn.skin_body(f'SK_Novel_{kind}_Mesh', n, e, coll, subsurf=1)
    bm = bmesh.new()
    head_parts(bm, kind, n, bn.bvh_of(body))
    c, r = collar_at(kind, n)
    bn.ribbon_collar(bm, c, r)
    saved = bn.materials
    bn.materials = lambda: saved() + kind_materials()             # join_parts lays out the slots
    try:
        ob = bn.join_parts(body, bm, f'SK_Novel_{kind}_Mesh', coll, keep_uv_mats=KEEP)
    finally:
        bn.materials = saved
    regions(ob, kind, n)
    bn.box_uv_keep(ob, KEEP)
    bn.tag_uv(ob)
    for p in ob.data.polygons:
        p.use_smooth = p.material_index not in (TAG, BRASS, RIBBON_COLLAR, MOUTH)
    return ob, n


# -------------------------------------------------------------- the rig --
def fix_collar_weights(mesh_ob):
    """The collar, bell and tag ride the neck bone whole (build_rig's island test is the cat's)."""
    me = mesh_ob.data
    vs = {i for p in me.polygons if p.material_index in COLLAR_MATS for i in p.vertices}
    neck = mesh_ob.vertex_groups['neck']
    for g in mesh_ob.vertex_groups:
        g.remove(list(vs))
    neck.add(list(vs), 1.0, 'REPLACE')


def place_sockets(rig, kind, n):
    neck, _ = collar_at(kind, n)
    nr = collar_at(kind, n)[1]
    head, muzzle, mid = (Vector(n[k][0]) for k in ('head', 'muzzle', 'mid'))
    where = {'SOCKET_Collar': neck, 'SOCKET_Bell': neck + Vector((0, -nr - 0.006, -0.008)),
             'SOCKET_Mouth': muzzle + Vector((0, -0.03, -0.012)),
             'SOCKET_PetHead': head + Vector((0, 0, 0.06)), 'SOCKET_PetBack': mid + Vector((0, 0.0, 0.08)),
             'SOCKET_Ground': Vector((0, 0, 0))}
    for e in [o for o in rig.children if o.type == 'EMPTY']:
        base = e.name.split('.')[0]
        if base in where:
            e.matrix_world = rig.matrix_world @ Matrix.Translation(where[base])


def rig_kind(kind):
    c = bpy.data.collections[f'SK_Novel_{kind}']
    mesh = bpy.data.objects[f'SK_Novel_{kind}_Mesh']
    n, e = graph(kind)
    for a in [a for a in bpy.data.actions if a.get('kind') == kind]:   # the last build's clips (the file keeps them),
        bpy.data.actions.remove(a)                                     # or the new ones would be named .001
    saved = bn.cat_graph
    bn.cat_graph = lambda toy=False, grounded=True: (n, e)          # make_clips reads the graph for sit and loaf
    try:
        rig = bn.build_rig(mesh, n, c)
        rig.name = f'SK_Novel_{kind}'
        rig.data.name = f'SK_Novel_{kind}_Rig'
        fix_collar_weights(mesh)
        place_sockets(rig, kind, n)
        clips = (bn.make_clips(rig, sit=bn.SIT_HUNCHED) if kind == 'Hare' else
                 bn.make_clips(rig) if kind == 'Terrier' else                   # the cat's sit: a stub has no brush to lay
                 bn.make_clips(rig, sit_tail=FOX_SIT_TAIL))
    finally:
        bn.cat_graph = saved
    for name, act in clips.items():
        act.name = f'{kind}_{name}'
        act['clip'] = name
        act['kind'] = kind
    return rig, clips


# ------------------------------------------------------------- pipeline --
def main(save_blend=True):
    mm.reset_scene()
    root = mm.collection('Novel_Kinds')
    out = {}
    for kind in KINDS:
        ob, _ = build_kind_mesh(kind, mm.collection(f'SK_Novel_{kind}', root))
        out[kind] = {'tris': mm.tri_count(ob), 'dims': [round(d, 3) for d in ob.dimensions]}
    if save_blend:
        bpy.ops.wm.save_as_mainfile(filepath=BLEND)
    return out


def bake_all():
    for kind in KINDS:
        ob = bpy.data.objects[f'SK_Novel_{kind}_Mesh']
        for o in bpy.data.objects:
            if o.type == 'MESH':
                o.hide_render = o is not ob
        if not ob.data.materials[0].name.endswith('_Baked'):
            mm.bake_prop(ob, f'SK_Novel_{kind}_Mesh', 1024)
    for o in bpy.data.objects:
        if o.type == 'MESH':
            o.hide_render = False
    bpy.ops.wm.save_as_mainfile(filepath=BLEND)


def rig_all():
    out = {}
    for kind in KINDS:
        rig, clips = rig_kind(kind)
        out[kind] = sorted(clips)
    bpy.ops.wm.save_as_mainfile(filepath=BLEND)
    return out


def export_kind(kind):
    rig = bpy.data.objects[f'SK_Novel_{kind}']
    mesh = bpy.data.objects[f'SK_Novel_{kind}_Mesh']
    objs = [rig, mesh] + [o for o in rig.children if o.type == 'EMPTY']
    for o in bpy.context.view_layer.objects:
        o.select_set(False)
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = rig
    rig.animation_data_create()
    rig.animation_data.action = None
    for t in list(rig.animation_data.nla_tracks):
        rig.animation_data.nla_tracks.remove(t)
    for act in [a for a in bpy.data.actions if a.get('kind') == kind]:
        tr = rig.animation_data.nla_tracks.new(); tr.name = act['clip']
        st = tr.strips.new(act['clip'], int(act.frame_start), act); st.name = act['clip']
        tr.mute = True
    path = os.path.join(os.path.dirname(mm.ART), 'project', 'assets', 'models', f'SK_Novel_{kind}.glb')
    parked, renamed = [], []
    for e in [o for o in objs if o.type == 'EMPTY' and '.' in o.name]:
        clean = e.name.split('.')[0]
        other = bpy.data.objects.get(clean)
        if other is not None:
            other.name = clean + '__parked'; parked.append((other, clean))
        old = e.name; e.name = clean; renamed.append((e, old))
    try:
        bpy.ops.export_scene.gltf(filepath=path, export_format='GLB', use_selection=True, export_skins=True,
                                  export_animations=True, export_animation_mode='NLA_TRACKS', export_extras=True,
                                  export_yup=True, export_apply=False)
    finally:
        for e, old in renamed:
            e.name = old
        for o, clean in parked:
            o.name = clean
        for t in list(rig.animation_data.nla_tracks):
            rig.animation_data.nla_tracks.remove(t)
    import importlib.util
    spec = importlib.util.spec_from_file_location('clean_glb_names', os.path.join(mm.ART, 'tools', 'clean_glb_names.py'))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    mod.process(path)
    return path


def export_all():
    return [export_kind(k) for k in KINDS]
