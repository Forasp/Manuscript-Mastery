# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Stage 2: classify the bare hands by skin colour and report their extents (wrists, tips)."""
import bpy, json, sys, os
sys.path.insert(0, os.path.dirname(__file__))
import numpy as np
from tk_common import *
bpy.ops.wm.open_mainfile(filepath=trial('work', 'tk_high.blend'))
ob = bpy.data.objects['TK_High']
img = image_of(ob)
col = vertex_colours(ob, img)
skin = is_skin(col)
co = np.array([v.co[:] for v in ob.data.vertices])
out = {'img': list(img.size), 'skin_verts': int(skin.sum())}
for side, sgn in (('R', -1), ('L', 1)):
    m = skin & (co[:, 0] * sgn > HAND_X) & (co[:, 2] > 0.5)
    p = co[m]
    out[side] = {'n': int(m.sum()), 'xrange': [round(float(p[:, 0].min()), 3), round(float(p[:, 0].max()), 3)],
                 'zrange': [round(float(p[:, 2].min()), 3), round(float(p[:, 2].max()), 3)]}
    # wrist: the skin vertices nearest the shoulder end (smallest |x|)
    ax = np.abs(p[:, 0]); near = p[ax < ax.min() + 0.02]; far = p[ax > ax.max() - 0.02]
    out[side]['wrist'] = near.mean(0).round(3).tolist(); out[side]['tip'] = far.mean(0).round(3).tolist()
other = skin & ~((np.abs(co[:, 0]) > HAND_X) & (co[:, 2] > 0.5))
out['skin_elsewhere'] = int(other.sum()); out['skin_elsewhere_where'] = co[other].mean(0).round(3).tolist() if other.sum() else None
# colour clusters for the report
for name, m in (('skin', skin), ('rest', ~skin)):
    out['mean_' + name] = col[m].mean(0).round(3).tolist()
np.save(trial('work', 'skin_mask.npy'), skin)
# arm landmarks, generic for arms out (pass 1) or down (F3): shoulder from the rig's height, wrist/tip from the hand skin,
# elbow on the arm surface centroid 53% of the way down
L = {}
HAND_LEN = float(os.environ.get('TK_HAND_LEN', '9'))      # F3: skin within this of the fingertip is hand (the rest is inside the sleeve)
hand_mask = np.zeros(len(co), bool)
for side, sgn in (('R', -1), ('L', 1)):
    m = skin & (co[:, 0] * sgn > HAND_X) & (co[:, 2] > 0.5)
    tipz = co[m, 2].min()
    tipd = np.linalg.norm(co - co[m][co[m, 2].argmin()], axis=1)   # distance from the fingertip (any arm angle)
    if HAND_LEN < 1:
        hand_mask |= m & (tipd < float(os.environ.get('TK_HAND_GEO_LEN', HAND_LEN)))   # geometry: into the cuff
        m &= tipd < HAND_LEN                                                         # landmarks: the hand itself
    else:
        hand_mask |= m
    hand = co[m]
    row = co[np.abs(co[:, 2] - 1.42) < 0.01]
    S = np.array([sgn * 0.19, (row[:, 1].min() + row[:, 1].max()) / 2, 1.42])
    dist = np.linalg.norm(hand - S, axis=1)
    W = hand[dist < dist.min() + 0.015].mean(0)
    T = hand[dist > dist.max() - 0.015].mean(0)
    E0 = S + (W - S) * 0.53
    near = co[(np.linalg.norm(co - E0, axis=1) < 0.06) & (co[:, 0] * sgn > abs(E0[0]) - 0.02)]
    E = near.mean(0) if len(near) > 20 else E0
    L[side] = {k: [round(float(x), 4) for x in v] for k, v in (('shoulder', S), ('elbow', E), ('wrist', W), ('tip', T))}
json.dump(L, open(trial('work', 'landmarks.json'), 'w'), indent=1)
np.save(trial('work', 'hand_mask.npy'), hand_mask)
out['landmarks'] = L
print('JSON:' + json.dumps(out))
