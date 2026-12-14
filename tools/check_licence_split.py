#!/usr/bin/env python3
"""Check the licence split of the Python code (see LICENSE and REUSE.toml).

    python3 -I tools/check_licence_split.py [repo-root]

1. Every Python file that imports Blender's API (bpy, bmesh, mathutils, ...) carries
   "SPDX-License-Identifier: GPL-3.0-or-later" in its first lines.
2. No file without that header imports (or loads by path) a GPL file: GPL code may not be
   combined into the CC BY-NC tools (the licences are not compatible).
3. A GPL file may load only GPL or MIT files from this repository.
Exit 0 = clean, 1 = findings.
"""
import ast, os, re, subprocess, sys

BPY = {'bpy', 'bmesh', 'mathutils', 'bpy_extras', 'addon_utils', 'gpu', 'gpu_extras', 'bl_math',
       'idprop', 'aud', 'freestyle', 'bgl', 'blf'}


def licence(src):
    m = re.search(r'(?m)^[ \t]*(?:#|//)[ \t]*SPDX-License-Identifier:[ \t]*([^\s]+)', src[:1200])
    return m.group(1) if m else None


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else '.'
    files = [f for f in subprocess.run(['git', '-C', root, 'ls-files', '*.py'], capture_output=True,
                                       text=True, check=True).stdout.split('\n') if f]
    by_name = {}
    for f in files:
        by_name.setdefault(os.path.splitext(os.path.basename(f))[0], []).append(f)
    info, bad = {}, []
    for f in files:
        src = open(os.path.join(root, f), encoding='utf-8', errors='replace').read()
        try:
            tree = ast.parse(src)
        except SyntaxError as e:
            bad.append(f'{f}: does not parse ({e.msg})'); continue
        mods = set()
        for n in ast.walk(tree):
            if isinstance(n, ast.Import):
                mods |= {a.name.split('.')[0] for a in n.names}
            elif isinstance(n, ast.ImportFrom):
                if n.module:
                    mods.add(n.module.split('.')[0])
                if n.level:
                    mods |= {a.name for a in n.names}
        # files loaded by path into this process (importlib spec_from_file_location / runpy / exec).
        # A script only handed to Blender (`blender --python x.py`) runs in Blender's own process:
        # that is not linking, so a path that is only passed along is not a use.
        if re.search(r'spec_from_file_location|runpy\.|\bexec\(|__import__\(|import_module\(', src):
            for m in re.findall(r"['\"]([A-Za-z0-9_]+)\.py['\"]", src):
                mods.add(m)
        info[f] = (licence(src), bool(mods & BPY), {m for m in mods if m in by_name})
    for f, (lic, uses_bpy, local) in info.items():
        if uses_bpy and lic != 'GPL-3.0-or-later':
            bad.append(f'{f}: imports Blender but is not marked GPL-3.0-or-later')
        for m in local:
            for t in by_name[m]:
                if t == f or t not in info:
                    continue
                tl = info[t][0]
                if lic != 'GPL-3.0-or-later' and tl == 'GPL-3.0-or-later':
                    bad.append(f'{f}: uses GPL file {t}')
                if lic == 'GPL-3.0-or-later' and tl not in ('GPL-3.0-or-later', 'MIT') and len(by_name[m]) == 1:
                    bad.append(f'{f} (GPL): uses {t}, which is neither GPL nor MIT')
    for b in bad:
        print(b)
    print(f'{len(files)} Python files; {sum(1 for v in info.values() if v[0] == "GPL-3.0-or-later")} GPL; '
          f'{len(bad)} finding(s)')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
