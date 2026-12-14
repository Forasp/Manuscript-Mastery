# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""First-person hand, modelled (prototype): one right hand and forearm built on SK_KeeperHands' own rest skeleton
(art/blender/kit_hands.blend), so every joint sits where the rig bends.

Primitives in each bone's frame (fingers a little flatter than round), unioned watertight by a fine voxel remesh,
smoothed, then QuadriFlow to clean quads:
- phalanges: tapered capsules, a slightly fuller sphere at each knuckle;
- palm: the convex hull of spheres at the wrist, along the palm and at the knuckle line;
- pads: the thenar (thumb ball) and hypothenar, ellipsoids on the palm side;
- thumb: CMC-MCP-IP capsules, thicker than the fingers;
- forearm: a tapered, slightly flattened capsule from mid-forearm to the wrist.

blender -b --python fp_hand_build.py -- <repo> <out.blend> [quads]
"""
import bpy, bmesh, sys, os, math, json
from mathutils import Vector, Matrix

a = sys.argv[sys.argv.index('--') + 1:]
REPO, OUT = a[0], a[1]
QUADS = int(a[2]) if len(a) > 2 else 6000
VOX = float(os.environ.get('FP_VOX', '0.0011'))

bpy.ops.wm.open_mainfile(filepath=os.environ.get('FP_RIG') or os.path.join(REPO, 'art', 'trials', 'fp_arms', 'work', 'fp_rig.blend'))
rig = bpy.data.objects['SK_KeeperHands']
B = rig.data.bones
for o in [o for o in bpy.data.objects if o is not rig]:
    bpy.data.objects.remove(o)


def bone(n):
    b = B[n]
    return b.head_local.copy(), b.tail_local.copy(), b.matrix_local.to_3x3()


bm = bmesh.new()


def ellipsoid(c, R3, rx, ry, rz, seg=20):
    """An ellipsoid at c, axes R3 columns (x, y, z) with radii rx, ry, rz."""
    m = bmesh.ops.create_uvsphere(bm, u_segments=seg, v_segments=seg // 2, radius=1.0)
    S = R3 @ Matrix.Diagonal((rx, ry, rz))
    for v in m['verts']:
        v.co = c + S @ v.co


def capsule(p, q, ra, rb, R3, flat=0.85, seg=20):
    """A tapered capsule p->q in frame R3 (its y along the bone), cross-section flattened on z (the back of the hand)."""
    d = q - p
    L = d.length
    y = d.normalized()
    x = R3.col[0] - y * R3.col[0].dot(y); x.normalize()
    z = x.cross(y)
    F = Matrix((x, y, z)).transposed()
    m = bmesh.ops.create_cone(bm, cap_ends=True, segments=seg, radius1=1.0, radius2=1.0, depth=1.0)
    for v in m['verts']:
        t = v.co.z + 0.5                                   # 0 at p, 1 at q
        r = ra + (rb - ra) * t
        v.co = p + F @ Vector((v.co.x * r, t * L, v.co.y * r * flat))
    for c, r in ((p, ra), (q, rb)):
        ellipsoid(c, F, r, r, r * flat, seg)


side = 'R'
W, Wt, HR = bone(f'hand_{side}')
FR = bone(f'forearm_{side}')
fingers = {'index': 0.0104, 'middle': 0.0108, 'ring': 0.0101, 'pinky': 0.0088}   # storybook: a touch chunky
taper = (1.0, 0.9, 0.82)
# phalanges and knuckles
for fn, r0 in fingers.items():
    for j in range(3):
        h, t, R3 = bone(f'{fn}_0{j + 1}_{side}')
        ra, rb = r0 * taper[j], r0 * (taper[j + 1] if j < 2 else 0.74)
        capsule(h, t, ra, rb, R3)
        if j == 0:                                         # the big knuckle, on the back of the hand only
            ellipsoid(h + R3.col[2] * ra * 0.12, R3, ra * 1.08, ra * 0.95, ra * 0.95)
# thumb
tr = (0.0125, 0.0112, 0.0100)
for j in range(3):
    h, t, R3 = bone(f'thumb_0{j + 1}_{side}')
    capsule(h, t, tr[j], tr[j + 1] * 0.95 if j < 2 else 0.0078, R3, flat=0.88)
# palm: convex hull of spheres (wrist pair, mid-palm, knuckle line), in the hand's frame
X, Y, Z = HR.col[0], HR.col[1], HR.col[2]          # Y wrist->knuckles, Z the back of the hand
# the palm's own axes: across (from the pinky knuckle to the index knuckle), along, and the back (up in rest)
across = (B[f'index_01_{side}'].head_local - B[f'pinky_01_{side}'].head_local).normalized()
up = Vector((0, 0, 1))
along = up.cross(across).normalized()
if along.dot(Wt - W) < 0: along = -along
P = Matrix((across, along, up)).transposed()
pts = []
hull = bmesh.new()
def sph(c, r):
    m = bmesh.ops.create_icosphere(hull, subdivisions=2, radius=r)
    for v in m['verts']: v.co = c + P @ Matrix.Diagonal((1, 1, 0.78)) @ v.co
for fn, r0 in fingers.items():
    sph(B[f'{fn}_01_{side}'].head_local - up * 0.002, r0 * 1.25)
mid_index = B[f'index_01_{side}'].head_local; mid_pinky = B[f'pinky_01_{side}'].head_local
for f in (0.35, 0.65):
    c = W + (Wt - W) * f
    sph(c + across * (0.016 + 0.012 * f) - up * 0.004, 0.0135)
    sph(c - across * (0.016 + 0.012 * f) - up * 0.004, 0.0135)
sph(W + (Wt - W) * 0.5 + up * 0.003, 0.016)
sph(W + across * 0.008 - up * 0.003, 0.0155)
sph(W - across * 0.008 - up * 0.003, 0.0155)
bmesh.ops.convex_hull(hull, input=hull.verts[:])
me_h = bpy.data.meshes.new('hull'); hull.to_mesh(me_h); hull.free()
bm.from_mesh(me_h); bpy.data.meshes.remove(me_h)
# the thumb's fleshy base: the thenar along the thumb's first bone, sunk into the palm, and the web to the index
th, tt, tR = bone(f'thumb_01_{side}')
t2h, t2t, t2R = bone(f'thumb_02_{side}')
ellipsoid(th + (tt - th) * 0.15 - up * 0.004 + (W - th) * 0.18, tR, 0.0165, 0.030, 0.0135)
web_a = t2h + (t2t - t2h) * 0.2
web_b = mid_index + along * 0.004 - up * 0.004
web_c = (web_a + web_b) / 2 - (along * 0.006)
Fw = Matrix(((web_b - web_a).normalized(), up.cross((web_b - web_a).normalized()).normalized(), up)).transposed()
ellipsoid(web_c, Fw, (web_b - web_a).length * 0.55, 0.014, 0.0065)
# the hypothenar, flatter and sunk into the palm's pinky edge
ellipsoid(W + (mid_pinky - W) * 0.48 - up * 0.008 - across * 0.002, P, 0.0115, 0.030, 0.0085)
# the wrist: a flattened ellipsoid joining the palm's heel to the forearm
ellipsoid(W - along * 0.008 - up * 0.004, P, 0.021, 0.018, 0.0130)
# forearm: from 55% along the forearm bone to the wrist, wider across than deep
fh, ft, fR = FR
capsule(fh + (ft - fh) * 0.55, ft - (ft - fh).normalized() * 0.016, 0.033, 0.0225, fR, flat=0.72, seg=24)

me = bpy.data.meshes.new('FP_Hand_R_hi'); bm.to_mesh(me); bm.free()
nb = bmesh.new()
for fn, r0 in list(fingers.items()) + [('thumb', 0.0100)]:
    h, t, R3 = bone(f'{fn}_03_{side}')
    rr = r0 * (0.8 if fn != 'thumb' else 0.95)
    c = h + (t - h) * 0.6 + R3.col[2] * rr * 0.66
    m = bmesh.ops.create_uvsphere(nb, u_segments=20, v_segments=10, radius=1.0)
    S = R3 @ Matrix.Diagonal((rr * 0.70, (t - h).length * 0.36, rr * 0.12))
    for v in m['verts']: v.co = c + S @ v.co
nails = bpy.data.meshes.new('FP_Nails_R'); nb.to_mesh(nails); nb.free()
nails_ob = bpy.data.objects.new('FP_Nails_R', nails); bpy.context.scene.collection.objects.link(nails_ob)
if os.environ.get('FP_NAIL_SHELLS', '0') != '1':        # nails are painted (fp_arms_build), not shells
    bpy.data.objects.remove(nails_ob)
ob = bpy.data.objects.new('FP_Hand_R_hi', me); bpy.context.scene.collection.objects.link(ob)
bpy.context.view_layer.objects.active = ob; ob.select_set(True)
me.remesh_voxel_size = VOX
bpy.ops.object.voxel_remesh()
sm = ob.modifiers.new('sm', 'SMOOTH'); sm.factor = 0.6; sm.iterations = int(os.environ.get('FP_SMOOTH', '16'))
bpy.ops.object.modifier_apply(modifier='sm')
out = {'hi_tris': sum(len(p.vertices) - 2 for p in me.polygons)}
hi = ob.copy(); hi.data = me.copy(); bpy.context.scene.collection.objects.link(hi); hi.name = 'FP_Hand_R_sculpt'
bpy.ops.object.select_all(action='DESELECT'); ob.select_set(True); bpy.context.view_layer.objects.active = ob
r = bpy.ops.object.quadriflow_remesh(target_faces=QUADS, use_mesh_symmetry=False, seed=5, use_preserve_sharp=False, use_preserve_boundary=False)
out['quadriflow'] = list(r)
ob.name = ob.data.name = 'FP_Hand_R'
for p in ob.data.polygons: p.use_smooth = True
out['lo_tris'] = sum(len(p.vertices) - 2 for p in ob.data.polygons)
bpy.ops.wm.save_as_mainfile(filepath=OUT)
print('JSON:' + json.dumps(out))
