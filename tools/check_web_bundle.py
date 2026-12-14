# SPDX-License-Identifier: CC-BY-NC-4.0
"""Check the web bundle before it is deployed to Cloudflare (docs/hosting.md).

    python3 -I tools/check_web_bundle.py <bundle dir> [--config deploy/web/cloudflare.config.ts]

Fails (exit 1) on any of:
  - a file of 25 MiB or more (Cloudflare's per-file cap for Worker static assets is 25 MiB);
  - more than 90,000 files (the cap on Workers Paid is 100,000 a version);
  - source maps, Blender/Photoshop sources, or dot-files (the export's .bliss-export marker
    is removed before this runs);
  - no index.html or _headers; a data/dir.json that does not parse, names a pack the bundle
    lacks, or puts a member past the end of its pack;
  - a config that names an entrypoint or any binding (the host must stay assets-only: no code,
    nothing metered);
  - any finding of tools/prepush_scan.py over the bundle (personal data, local paths, secrets).
Prints a one-line summary on success.
"""
import json
import os
import re
import subprocess
import sys

MAX_FILE = 25 * 1024 * 1024   # Cloudflare: 25 MiB a file; a file of exactly 25 MiB is refused too
MAX_FILES = 90_000            # under the 100,000 cap, with room to spare
FORBIDDEN_EXT = {'.map', '.blend', '.blend1', '.psd', '.kra', '.xcf'}
# keys that would give the Worker code or a metered resource
FORBIDDEN_CONFIG = ['entrypoint', 'env', 'exports', 'triggers', 'domains', 'routes', 'bindings',
                    'r2', 'kv', 'd1', 'durableObjects', 'queues', 'ai', 'hyperdrive', 'containers',
                    'logpush', 'tailConsumers', 'placement', 'unsafe']


def main(argv):
    if not argv or argv[0] in ('-h', '--help'):
        print(__doc__)
        return 2
    root = argv[0]
    config = None
    if '--config' in argv:
        config = argv[argv.index('--config') + 1]
    problems = []
    files = []
    total = 0
    for dirpath, dirnames, filenames in os.walk(root):
        for name in dirnames:
            if name.startswith('.'):
                problems.append(f'dot-folder: {os.path.relpath(os.path.join(dirpath, name), root)}')
        dirnames[:] = [d for d in dirnames if not d.startswith('.')]
        for name in filenames:
            full = os.path.join(dirpath, name)
            rel = os.path.relpath(full, root).replace('\\', '/')
            size = os.path.getsize(full)
            files.append(rel)
            total += size
            if size >= MAX_FILE:
                problems.append(f'too large ({size / 1048576:.1f} MiB, the cap is 25 MiB): {rel}')
            if name.startswith('.'):
                problems.append(f'dot-file: {rel}')
            if os.path.splitext(name)[1].lower() in FORBIDDEN_EXT:
                problems.append(f'source or map file: {rel}')
    if len(files) > MAX_FILES:
        problems.append(f'{len(files)} files: over {MAX_FILES}')
    if 'index.html' not in files:
        problems.append('no index.html')
    if '_headers' not in files:
        problems.append('no _headers (copy deploy/web/_headers into the bundle)')

    dir_json = os.path.join(root, 'data', 'dir.json')
    if os.path.exists(dir_json):
        try:
            with open(dir_json, encoding='utf-8') as f:
                d = json.load(f)
        except ValueError as e:
            problems.append(f'data/dir.json does not parse: {e}')
            d = None
        if isinstance(d, dict):
            members = d.get('files') or {}
            sizes = {}
            for rel, m in members.items():
                if not (isinstance(m, list) and len(m) >= 3):
                    problems.append(f'data/dir.json: member {rel} is not [pack, offset, length, ...]')
                    continue
                pack = f'data/{m[0]}.pack'
                if pack not in sizes:
                    full = os.path.join(root, pack)
                    sizes[pack] = os.path.getsize(full) if os.path.exists(full) else None
                    if sizes[pack] is None:
                        problems.append(f'data/dir.json names {pack}, which the bundle lacks')
                if sizes[pack] is not None and m[1] + m[2] > sizes[pack]:
                    problems.append(f'data/dir.json: {rel} ends past the end of {pack}')

    if config:
        with open(config, encoding='utf-8') as f:
            src = f.read()
        code = re.sub(r'//[^\n]*', '', src)
        for key in FORBIDDEN_CONFIG:
            if re.search(r'\b' + re.escape(key) + r'\s*:', code):
                problems.append(f'{config}: "{key}" is set (the host must stay assets-only)')
        if not re.search(r'runWorkerFirst\s*:\s*false', code):
            problems.append(f'{config}: runWorkerFirst must be false')

    scanner = os.environ.get('MM_PREPUSH_SCANNER') or \
        os.path.join(os.path.dirname(os.path.abspath(__file__)), 'prepush_scan.py')
    if os.path.exists(scanner):
        r = subprocess.run([sys.executable, '-I', scanner, root, '--dir'], capture_output=True, text=True)
        if r.returncode != 0:
            problems.append('prepush_scan found something:\n' + (r.stdout + r.stderr).strip())
    else:
        problems.append('tools/prepush_scan.py not found')

    if problems:
        for p in problems:
            print('FAIL', p)
        return 1
    print(f'ok: {len(files)} files, {total / 1048576:.1f} MiB, largest under 25 MiB, config assets-only')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
