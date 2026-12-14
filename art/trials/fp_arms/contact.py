# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""How the fingers meet the books (design ruling, round 1: "fingers that close on the books"). For each clip frame given, the signed
distance (mm, negative = inside the book) from each digit's pad, and from the palm's centre, to the nearest held
book: the stack's books on SOCKET_Stack / SOCKET_Stack_L (build_hands' BOOK and SPAN: small 32 x 150 x 230 mm,
large 40 x 240 x 360, the k-th at (t k + t/2, 0, -across/2) in the socket frame) or the shelved book on SOCKET_Grip_R (the same box standing at the socket).
blender -b <rig or arms blend> --python contact.py -- clip:frame:books[:stack|grip],...   (books = how many on the stack)
"""
import bpy, sys
from mathutils import Vector, Matrix
specs = sys.argv[sys.argv.index('--') + 1].split(',')
rig = bpy.data.objects['SK_KeeperHands']; sc = bpy.context.scene
rig.animation_data_create()
for t in rig.animation_data.nla_tracks: t.mute = True
DIMS = {'s': (0.028, 0.15, 0.23), 'l': (0.028, 0.26, 0.36)}   # thickness, front-to-back, across (fp_rig GAME_BOOK)
RAD = {'thumb': 0.0085, 'index': 0.0085, 'middle': 0.0088, 'ring': 0.0083, 'pinky': 0.0073}


def sdist(p_world, box_world, size='s'):
    t, w, a = DIMS[size]; HALF = Vector((t / 2, w / 2, a / 2)); CEN = Vector((0, 0, a / 2))
    q = box_world.inverted() @ p_world - CEN
    d = Vector((abs(q.x) - HALF.x, abs(q.y) - HALF.y, abs(q.z) - HALF.z))
    out = Vector((max(d.x, 0), max(d.y, 0), max(d.z, 0))).length
    return out + min(max(d.x, d.y, d.z), 0.0)


def pads(side):
    mw = rig.matrix_world; out = {}
    for f in RAD:
        pb = rig.pose.bones[f'{f}_03_{side}']
        m = mw @ pb.matrix
        y, z = m.to_3x3().col[1].normalized(), m.to_3x3().col[2].normalized()
        out[f] = m.translation + y * pb.length * 0.6 - z * RAD[f] * 0.8     # the pad: palm side of the last phalanx
    h = mw @ rig.pose.bones[f'hand_{side}'].matrix
    out['palm'] = h.translation + h.to_3x3().col[1] * 0.05 - h.to_3x3().col[2] * 0.022
    return out


for spec in specs:
    p = spec.split(':'); name, f, n = p[0], int(p[1]), int(p[2]); kind = p[3] if len(p) > 3 else 'stack'
    act = bpy.data.actions[name]; rig.animation_data.action = act
    if getattr(act, 'slots', None): rig.animation_data.action_slot = act.slots[0]
    sc.frame_set(f); bpy.context.view_layer.update()
    size = 's'
    if kind == 'grip':
        boxes = [bpy.data.objects['SOCKET_Grip_R'].matrix_world]          # SM_Vol_*: origin at the base centre, Z up
    else:
        sock = bpy.data.objects['SOCKET_Stack_L' if '_l' in name else 'SOCKET_Stack']
        size = 'l' if ('_l' in name or name.startswith('hold_l')) else 's'; t, w, a = DIMS[size]
        boxes = [sock.matrix_world @ Matrix.Translation(Vector((t * k + t / 2, 0, -a / 2))) for k in range(n)]
    for side in ('R', 'L') if kind != 'grip' else ('R',):
        ps = pads(side)
        row = ' '.join('%s %+6.1f' % (k[:5], min(sdist(v, b, size) for b in boxes) * 1000) for k, v in ps.items())
        print('CONTACT %-14s @%-3d %s %s' % (name, f, side, row))
