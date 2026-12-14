# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Clip sanity: loop seams, the largest frame-to-frame bone turn (deg) and wrist move (mm), per clip.
blender -b work/fp_rig.blend --python clipcheck.py"""
import bpy, math, json
rig = bpy.data.objects['SK_KeeperHands']; sc = bpy.context.scene
rig.animation_data_create()
for t in rig.animation_data.nla_tracks: t.mute = True
bones = [b.name for b in rig.pose.bones if b.name.endswith('_R') or b.name.endswith('_L')]
def snap():
    bpy.context.view_layer.update()
    return {b: rig.pose.bones[b].matrix.copy() for b in bones}
flips = 0
rows = []
for act in sorted(bpy.data.actions, key=lambda a: a.name):
    rig.animation_data.action = act
    for fc in [c for c in act.fcurves if c.data_path.endswith('rotation_quaternion')] if hasattr(act, 'fcurves') else []:
        pass
    if getattr(act, 'slots', None): rig.animation_data.action_slot = act.slots[0]
    f0, f1 = int(act.frame_range[0]), int(act.frame_range[1])
    prev = None; worst = (0, '', 0); move = (0, '', 0); first = None
    for f in range(f0, f1 + 1):
        sc.frame_set(f); s = snap()
        if first is None: first = s
        if prev:
            for b in bones:
                a = (prev[b].to_quaternion().rotation_difference(s[b].to_quaternion())).angle; a = min(a, 2 * math.pi - a)
                if math.degrees(a) > worst[0]: worst = (math.degrees(a), b, f)
            for b in ('hand_R', 'hand_L'):
                d = (s[b].translation - prev[b].translation).length * 1000
                if d > move[0]: move = (d, b, f)
        prev = s
    seam = max((first[b].translation - prev[b].translation).length * 1000 for b in bones) if act.get('loop') else None
    rows.append((act.name, f1, bool(act.get('loop')), round(worst[0], 1), worst[1], worst[2], round(move[0], 1), move[1], move[2], None if seam is None else round(seam, 2)))
print('CLIPCHECK name frames loop | max turn deg (bone@frame) | max wrist move mm/frame (bone@frame) | loop seam mm')
for r in rows:
    print('CLIPCHECK %-15s %3d %-5s | %5.1f %-12s @%-3d | %5.1f %-7s @%-3d | %s' % r)
