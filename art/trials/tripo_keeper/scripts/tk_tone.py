# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Re-grade a baked basecolor from its _basecolor_ungraded.png (tk_common.grade_base) without re-baking.
blender -b --python tk_tone.py -- <repo> <baked.blend> <low object> <tex name>
Rewrites art/trials/tripo_keeper/<pass>/textures/<tex name>_basecolor.png."""
import bpy, sys, os, json
sys.path.insert(0, os.path.dirname(__file__))
import numpy as np
from tk_common import *
a = sys.argv[sys.argv.index('--') + 1:]
bpy.ops.wm.open_mainfile(filepath=a[1])
low = bpy.data.objects[a[2]]; NAME = a[3]
src = bpy.data.images.load(trial('textures', f'{NAME}_basecolor_ungraded.png'))
n = src.size[0]
b = np.array(src.pixels[:], np.float32).reshape(n, n, 4)
out = {}
grade_base(b, low, out)
im = bpy.data.images.new(f'{NAME}_tone', n, n, alpha=True)
im.pixels[:] = b.ravel()
im.filepath_raw = trial('textures', f'{NAME}_basecolor.png'); im.file_format = 'PNG'; im.save()
print('JSON:' + json.dumps(out))
