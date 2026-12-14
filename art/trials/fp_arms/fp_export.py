# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""A trial export of the first-person arms (SK_KeeperHands.glb's layout: the rig, FP_Arms_Mesh, the SOCKET_* empties,
every clip as an NLA track), written beside the shipping one, never over it.
blender -b <arms blend> --python fp_export.py -- <out.glb>"""
import bpy, sys
out = sys.argv[sys.argv.index('--') + 1]
rig = bpy.data.objects['SK_KeeperHands']; mesh = bpy.data.objects['FP_Arms_Mesh']
# one material (round 3): the engine's mesh compiler makes one part per material and a hands object draws one, so the
# sleeves (their own knit textures) would go missing. Hands (2048 px) and sleeves (1024 px) share a 3072 x 2048 atlas:
# the hands on the left two thirds, the sleeves top right; UVs moved to match.
import os, numpy as np
TEX = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'textures')
me = mesh.data
mats = [m.name for m in me.materials]
uv = me.uv_layers.active.data
sl_idx = [i for i, m in enumerate(me.materials) if 'Sleeve' in m.name]
lo, hi = [9, 9], [-9, -9]
for poly in me.polygons:
    sl = poly.material_index in sl_idx
    for li in poly.loop_indices:
        u, v = uv[li].uv
        if sl:
            lo = [min(lo[0], u), min(lo[1], v)]; hi = [max(hi[0], u), max(hi[1], v)]
            uv[li].uv = (2 / 3 + u / 3, 0.5 + v / 2)
        else:
            uv[li].uv = (u * 2 / 3, v)
assert lo[0] >= -1e-3 and lo[1] >= -1e-3 and hi[0] <= 1.001 and hi[1] <= 1.001, ('sleeve UVs tile', lo, hi)


def atlas(name, hand, sleeve, colour):
    img = bpy.data.images.new(name, 3072, 2048, alpha=False)
    if not colour: img.colorspace_settings.name = 'Non-Color'
    px = np.zeros((2048, 3072, 4), np.float32); px[..., 3] = 1
    for src, x0, y0, n in ((hand, 0, 0, 2048), (sleeve, 2048, 1024, 1024)):
        if isinstance(src, str):
            im = bpy.data.images.load(os.path.join(TEX, src)); a_ = np.array(im.pixels[:], np.float32).reshape(im.size[1], im.size[0], 4)
            assert im.size[0] == n, (src, im.size)
        else:
            a_ = np.ones((n, n, 4), np.float32); a_[..., :3] = src
        px[y0:y0 + n, x0:x0 + n] = a_                  # Blender rows start at the bottom: y0 1024 = the top half
    img.pixels[:] = px.ravel(); img.pack()
    return img


base = atlas('FP_Arms_basecolor', 'FP_Hands_basecolor.png', 'FP_Sleeves_basecolor.png', True)
nrm = atlas('FP_Arms_normal', 'FP_Hands_normal.png', 'FP_Sleeves_normal.png', False)
orm = atlas('FP_Arms_orm', 'FP_Hands_orm.png', (1.0, 0.9, 0.0), False)
m = bpy.data.materials.new('MM_FPArms'); m.use_nodes = True
nt = m.node_tree; bs = nt.nodes['Principled BSDF']
t = nt.nodes.new('ShaderNodeTexImage'); t.image = base; nt.links.new(t.outputs['Color'], bs.inputs['Base Color'])
tn = nt.nodes.new('ShaderNodeTexImage'); tn.image = nrm
nm = nt.nodes.new('ShaderNodeNormalMap'); nt.links.new(tn.outputs['Color'], nm.inputs['Color']); nt.links.new(nm.outputs['Normal'], bs.inputs['Normal'])
to = nt.nodes.new('ShaderNodeTexImage'); to.image = orm
sp = nt.nodes.new('ShaderNodeSeparateColor'); nt.links.new(to.outputs['Color'], sp.inputs['Color'])
nt.links.new(sp.outputs['Green'], bs.inputs['Roughness']); nt.links.new(sp.outputs['Blue'], bs.inputs['Metallic'])
for poly in me.polygons: poly.material_index = 0
me.materials.clear(); me.materials.append(m)
print('ATLAS from', mats, 'sleeve uv', lo, hi)
objs = [rig, mesh] + [o for o in rig.children if o.type == 'EMPTY']
for o in bpy.context.view_layer.objects: o.select_set(False)
for o in objs: o.select_set(True)
bpy.context.view_layer.objects.active = rig
rig.animation_data_create(); rig.animation_data.action = None
for t in list(rig.animation_data.nla_tracks): rig.animation_data.nla_tracks.remove(t)
for act in [a for a in bpy.data.actions if a.get('loop') is not None]:
    tr = rig.animation_data.nla_tracks.new(); tr.name = act.name
    st = tr.strips.new(act.name, int(act.frame_range[0]), act); st.name = act.name
    tr.mute = True
bpy.ops.export_scene.gltf(filepath=out, export_format='GLB', use_selection=True, export_skins=True,
                          export_animations=True, export_animation_mode='NLA_TRACKS', export_extras=True,
                          export_yup=True, export_apply=False)
print('JSON:{"glb": "%s", "clips": %d, "bones": %d}' % (out, len(rig.animation_data.nla_tracks), len(rig.data.bones)))
