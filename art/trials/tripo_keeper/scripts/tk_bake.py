# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Stage 4: UV-unwrap a low mesh and bake the Tripo high mesh's base colour, ORM and normal onto one 1024 set.
blender -b --python tk_bake.py -- <repo> <low.blend> <low object> <tex name> <out.blend> [grade]
Writes art/trials/tripo_keeper/textures/<tex name>_{basecolor,orm,normal}.png (+ _basecolor_ungraded.png)."""
import bpy, bmesh, sys, os, json, math, time, colorsys
sys.path.insert(0, os.path.dirname(__file__))
import numpy as np
from tk_common import *
a = sys.argv[sys.argv.index('--') + 1:]
LOWF, LOWN, NAME, OUTF = a[1], a[2], a[3], a[4]
GRADE = len(a) > 5 and a[5] == 'grade'
SIZE = 1024
t0 = time.time()
TEX = trial('textures'); os.makedirs(TEX, exist_ok=True)
bpy.ops.wm.open_mainfile(filepath=LOWF)
low = bpy.data.objects[LOWN]
with bpy.data.libraries.load(trial('work', 'tk_high.blend')) as (src, dst):
    dst.objects = ['TK_High']
hi = dst.objects[0]; bpy.context.scene.collection.objects.link(hi)
out = {'low_tris': tris(low)}
# --- UVs: smart project + pack, one island set for the whole low mesh
low.data.materials.clear()
for l in list(low.data.uv_layers): low.data.uv_layers.remove(l)
low.data.uv_layers.new(name='UVMap')
select_only(low)
bpy.ops.object.mode_set(mode='EDIT'); bpy.ops.mesh.select_all(action='SELECT')
bpy.ops.uv.smart_project(angle_limit=math.radians(66), island_margin=0.004, correct_aspect=True)
bpy.ops.uv.pack_islands(rotate=True, margin=0.004)
bpy.ops.object.mode_set(mode='OBJECT')
# --- bake set-up
sc = bpy.context.scene
sc.render.engine = 'CYCLES'; sc.cycles.device = 'CPU'; sc.cycles.samples = 1
bk = sc.render.bake
bk.use_selected_to_active = True; bk.cage_extrusion = 0.03; bk.max_ray_distance = 0.08; bk.margin = 8
def new_img(n, cs):
    if n in bpy.data.images: bpy.data.images.remove(bpy.data.images[n])
    im = bpy.data.images.new(n, SIZE, SIZE, alpha=False); im.colorspace_settings.name = cs; return im
tm = bpy.data.materials.new('bake_target'); tm.use_nodes = True
tnode = tm.node_tree.nodes.new('ShaderNodeTexImage'); tm.node_tree.nodes.active = tnode
low.data.materials.append(tm)
hmat = hi.data.materials[0]; nt = hmat.node_tree
bsdf = next(n for n in nt.nodes if n.type == 'BSDF_PRINCIPLED'); outn = next(n for n in nt.nodes if n.type == 'OUTPUT_MATERIAL')
emis = nt.nodes.new('ShaderNodeEmission')
def tex_node(kind):
    for l in bsdf.inputs[kind].links:
        n = l.from_node
        while n.type != 'TEX_IMAGE':
            n = n.inputs[0].links[0].from_node if n.inputs and n.inputs[0].links else None
            if n is None: break
        if n: return n
orm_node = tex_node('Roughness') or tex_node('Metallic')
col_node = tex_node('Base Color')
def bake_emit(src_node, im):
    nt.links.new(src_node.outputs['Color'], emis.inputs['Color'])
    nt.links.new(emis.outputs['Emission'], outn.inputs['Surface'])
    tnode.image = im
    select_only(low); hi.select_set(True); bpy.context.view_layer.objects.active = low
    bpy.ops.object.bake(type='EMIT', use_clear=True)
def px(im): return np.array(im.pixels[:], np.float32).reshape(SIZE, SIZE, 4)
def save(im, kind):
    p = os.path.join(TEX, f'{NAME}_{kind}.png'); im.filepath_raw = p; im.file_format = 'PNG'; im.save(); return p
base = new_img(f'{NAME}_basecolor', 'sRGB'); bake_emit(col_node, base)
orm = new_img(f'{NAME}_orm', 'Non-Color'); bake_emit(orm_node, orm)
nt.links.new(bsdf.outputs['BSDF'], outn.inputs['Surface'])
nrm = new_img(f'{NAME}_normal', 'Non-Color'); tnode.image = nrm
select_only(low); hi.select_set(True); bpy.context.view_layer.objects.active = low
bpy.ops.object.bake(type='NORMAL', normal_space='TANGENT', use_clear=True)
save(nrm, 'normal')
o = px(orm); b = px(base)
out['orm_mean'] = o[..., :3].reshape(-1, 3).mean(0).round(3).tolist()
# fold a little of Tripo's AO into the base colour (house convention, mm_common.bake_prop)
b[..., :3] *= (0.7 + 0.3 * o[..., :1])
base.pixels[:] = b.ravel(); save(base, 'basecolor_ungraded')
if GRADE:
    grade_base(b, low, out)                               # tk_common.grade_base: green, skin, linen
    base.pixels[:] = b.ravel()
    _bad = getattr(grade_base, 'refilled', None)            # the refilled skin had nothing real under it (the filled
    if _bad is not None and _bad.any():                     # palm): a flat normal there, not the bake's streaks
        n = px(nrm); n[_bad] = (0.5, 0.5, 1.0, 1.0); nrm.pixels[:] = n.ravel(); save(nrm, 'normal')
        out['normal_flattened_px'] = int(_bad.sum())
save(base, 'basecolor'); save(orm, 'orm')
# --- swap to the baked material, drop the high mesh
bpy.data.objects.remove(hi)
low.data.materials.clear()
m = bpy.data.materials.new(f'MM_{NAME}'); m.use_nodes = True; mt = m.node_tree
pb = mt.nodes.get('Principled BSDF')
def img(im, cs, y):
    n = mt.nodes.new('ShaderNodeTexImage'); n.image = im; im.colorspace_settings.name = cs; n.location = (-500, y); return n
mt.links.new(img(base, 'sRGB', 300).outputs['Color'], pb.inputs['Base Color'])
sep = mt.nodes.new('ShaderNodeSeparateColor'); mt.links.new(img(orm, 'Non-Color', 0).outputs['Color'], sep.inputs['Color'])
mt.links.new(sep.outputs['Green'], pb.inputs['Roughness']); mt.links.new(sep.outputs['Blue'], pb.inputs['Metallic'])
nm = mt.nodes.new('ShaderNodeNormalMap'); mt.links.new(img(nrm, 'Non-Color', -300).outputs['Color'], nm.inputs['Color'])
mt.links.new(nm.outputs['Normal'], pb.inputs['Normal'])
low.data.materials.append(m)
for im in (base, orm, nrm):
    im.filepath = os.path.join(TEX, f'{NAME}_{"basecolor" if im is base else "orm" if im is orm else "normal"}.png')
sc.render.engine = 'BLENDER_EEVEE'
bpy.ops.wm.save_as_mainfile(filepath=OUTF)
out['secs'] = round(time.time() - t0, 1)
print('JSON:' + json.dumps(out))
