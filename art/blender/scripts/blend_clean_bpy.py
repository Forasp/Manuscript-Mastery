# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Blender side of tools/blend_clean.py: run inside Blender, never imported by other tools.

    blender -b --factory-startup <file.blend> --python art/blender/scripts/blend_clean_bpy.py -- <mode> [repo-root]

Modes:
  count  print COUNT {json}: datablock counts and vertices (the before/after proof)
  clean  reopen without the file's UI (drops saved file-browser folders), keep unused datablocks
         (fake user), remap paths that point into other worktrees to this repo, make every path
         relative, turn off the render filename stamp, save compressed. Prints CLEAN {json}.
"""
import json
import os
import re
import sys

import bpy

KEEP_OUT = ('window_managers', 'screens', 'workspaces', 'libraries', 'scenes')
FILE_COLLS = ('images', 'libraries', 'sounds', 'fonts', 'movieclips', 'cache_files', 'volumes')


def counts():
    c = {k: len(getattr(bpy.data, k)) for k in ('scenes', 'objects', 'meshes', 'materials', 'images',
                                                'collections', 'actions', 'node_groups', 'cameras',
                                                'lights', 'armatures', 'textures', 'curves')}
    c['verts'] = sum(len(m.vertices) for m in bpy.data.meshes)
    return c


def keep_unused():
    n = 0
    for attr in dir(bpy.data):
        coll = getattr(bpy.data, attr, None)
        if not isinstance(coll, bpy.types.bpy_prop_collection) or attr in KEEP_OUT:
            continue
        try:
            for x in coll:
                if isinstance(x, bpy.types.ID) and x.users == 0 and not x.library:
                    x.use_fake_user = True
                    n += 1
        except TypeError:
            pass
    return n


def clean(root):
    path = bpy.data.filepath
    bpy.ops.wm.open_mainfile(filepath=path, load_ui=False)
    rep = {'file': os.path.basename(path), 'kept_unused': keep_unused(), 'remapped': 0, 'missing': [],
           'flattened': 0}
    for name in FILE_COLLS:
        for d in getattr(bpy.data, name):
            fp = (getattr(d, 'filepath', '') or '').replace('\\', '/')
            m = re.search(r'/worktrees/[^/]+/(.*)$', fp)   # a path saved inside a worktree of this repo
            if m and root:
                target = os.path.join(root, m.group(1))
                try:
                    d.filepath = bpy.path.relpath(target)
                except ValueError:   # the .blend is on another drive than the repo: keep the file name only
                    d.filepath = '//' + os.path.basename(target)
                rep['remapped'] += 1
                if not os.path.exists(target):
                    rep['missing'].append(m.group(1))
    try:
        bpy.ops.file.make_paths_relative()
    except Exception as e:  # noqa: BLE001 (report, keep going)
        rep['make_relative_error'] = str(e)
    for name in FILE_COLLS:
        for d in getattr(bpy.data, name):
            fp = getattr(d, 'filepath', '') or ''
            if fp and not fp.startswith('//') and fp != '<builtin>' or re.search(r'(?i)users[\\/]|appdata|onedrive', fp):
                d.filepath = '//' + os.path.basename(fp.replace('\\', '/'))   # unreachable source: keep the name only
                rep['flattened'] += 1
    for sc in bpy.data.scenes:
        if sc.render.filepath and not sc.render.filepath.startswith('//'):
            sc.render.filepath = '//'
        sc.render.use_stamp_filename = False
    bpy.ops.wm.save_as_mainfile(filepath=path, relative_remap=True, compress=True)
    rep['missing'] = sorted(set(rep['missing']))[:10]
    return rep


def main():
    argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    mode = argv[0] if argv else 'count'
    root = argv[1] if len(argv) > 1 else ''
    if mode == 'count':
        print('COUNT ' + json.dumps(counts(), sort_keys=True))
    elif mode == 'clean':
        print('CLEAN ' + json.dumps(clean(root)))
    else:
        print('unknown mode ' + mode)


main()
