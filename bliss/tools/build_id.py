#!/usr/bin/env python3
"""THE BUILD ID (2026-11-28; docs/shipping.md ▸ The build ID): a hash of the SOURCE a web build was
made from — never of its binary — written next to bliss.js as bliss_build_id.txt.

    python tools/build_id.py --out <dir>/bliss_build_id.txt --root <bliss dir> [--extra-list <file>]

Co-op joins only a host with the same build ID (bliss_net.js, through the export's BLISS_BUILD_ID).
The id names what decides how a world simulates and talks: the engine (engine/, game/, shell/'s
C++ and its JS and pages, tools/scene_ops.js) and the game compiled into it (every file in the
directories of BLISS_GAME_SOURCES, generated data sources included). It does NOT name the
optimiser, LTO, minification or source maps: a dev build and a shipping build of the same source
simulate bit for bit alike (tests/build_determinism.js proves it on every change to the release
configuration), so they may play together. Change one line of code or data and the id changes.

The file is rewritten only when the id changes, so an unchanged tree rebuilds nothing.
"""
import hashlib
import os
import sys

EXTS = ('.cpp', '.h', '.hpp', '.inc', '.c', '.js', '.html', '.json', '.txt', '.py')


def files_under(d, recursive):
    out = []
    if not os.path.isdir(d):
        return out
    if recursive:
        for root, dirs, names in os.walk(d):
            dirs[:] = sorted(x for x in dirs if x not in ('node_modules', '.git', '__pycache__'))
            out += [os.path.join(root, n) for n in names if n.endswith(EXTS)]
    else:
        out += [os.path.join(d, n) for n in os.listdir(d) if n.endswith(EXTS) and os.path.isfile(os.path.join(d, n))]
    return out


def main(argv):
    def arg(name, default=None):
        return argv[argv.index('--' + name) + 1] if '--' + name in argv else default
    out, root, extra, binary = arg('out'), arg('root'), arg('extra-list'), arg('binary-dir')
    binary = os.path.abspath(binary) if binary else None
    under_bin = lambda p: bool(binary) and (os.path.abspath(p) + os.sep).startswith(binary + os.sep)
    if not out or not root:
        print(__doc__)
        return 2
    files = []
    for sub in ('engine', 'game'):
        files += files_under(os.path.join(root, sub), True)
    files += files_under(os.path.join(root, 'shell'), False)
    files += [os.path.join(root, 'tools', 'scene_ops.js')]
    if extra and os.path.isfile(extra):
        dirs = set()
        with open(extra, encoding='utf-8') as fh:
            for line in fh:
                p = line.strip()
                if p:
                    dirs.add(os.path.dirname(os.path.abspath(p)))
                    files.append(os.path.abspath(p))
        # a source generated INTO the build (embedded data) is itself in the id; its directory is
        # not scanned (a build directory holds the build's own files, which differ per build)
        for d in sorted(dirs):
            if not under_bin(d):
                files += files_under(d, False)
    h = hashlib.sha256()
    for f in sorted(set(os.path.abspath(x) for x in files)):
        if not os.path.isfile(f):
            continue
        # a generated file by its place in the build, so two build directories name it alike
        rel = ('<build>/' + os.path.relpath(f, binary) if under_bin(f) else os.path.relpath(f, root)).replace('\\', '/')
        with open(f, 'rb') as fh:
            data = fh.read().replace(b'\r\n', b'\n')      # a checkout's line endings are not the source
        h.update(rel.encode('utf-8') + b'\0' + hashlib.sha256(data).digest())
    bid = h.hexdigest()[:16]
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    old = open(out, encoding='utf-8').read().strip() if os.path.isfile(out) else ''
    if old != bid:
        with open(out, 'w', encoding='utf-8', newline='\n') as fh:
            fh.write(bid + '\n')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
