# SPDX-License-Identifier: CC-BY-NC-4.0
"""Check the web bundle before it is deployed to Cloudflare (docs/hosting.md).

    python3 -I tools/check_web_bundle.py <bundle dir> [--config deploy/web/cloudflare.config.ts]

Fails (exit 1) on any of:
  - a file of 25 MiB or more (Cloudflare's per-file cap for Worker static assets is 25 MiB);
  - more than 90,000 files (the cap on Workers Paid is 100,000 a version);
  - source maps, Blender/Photoshop sources, or dot-files (the export's .bliss-export marker
    is removed before this runs);
  - the pages: index.html must be the browser gate (window.BLISS_GATE going on to play.html, the
    supported-browsers splash, the game's title); play.html must be the shipped game page
    (BLISS_SHIPPED, the static packs, the title); no other page (editor.html, game.html, a dev
    page) ships; no _headers; a data/dir-<hash>.json that is missing or does not parse, names a pack the bundle
    lacks, or puts a member past the end of its pack;
  - a config with any code or binding beyond the one allowed (docs/metrics.md): entrypoint "./api.js",
    run first for "/api/*" only, and one binding, PLAY, an Analytics Engine dataset. Anything else
    (another entrypoint, path or binding, R2/KV/D1/Durable Objects/...) fails: every game file stays
    a static asset that runs no code;
  - any finding of tools/prepush_scan.py over the bundle (personal data, local paths, secrets);
  - a test hook in the shipped code: any mm_debug_ name in a .wasm or .js (the test build's probes: set a flag, open a door's
    lock, ... are compiled out of the public build, MM_PUBLIC_BUILD; one found here means a test build is being shipped).
Prints a one-line summary on success.
"""
import hashlib
import json
import os
import re
import subprocess
import sys

# the pages that may ship, and what each must contain (markers, not whole pages: the shell may grow)
PAGES = {
    'index.html': (('window.BLISS_GATE = ', 'not the browser gate'),
                   ('"play":"play.html"', 'not a gate that goes on to play.html'),
                   ('id="bliss-unsupported"', 'missing the supported-browsers splash'),
                   ('supported browsers', 'missing the splash text'),
                   ('<title>Manuscript Mastery</title>', 'not titled Manuscript Mastery')),
    'play.html': (('window.BLISS_SHIPPED = 1', 'not the shipped game page'),
                  ('window.BLISS_STATIC = ', 'not reading the static packs'),
                  ('<title>Manuscript Mastery</title>', 'not titled Manuscript Mastery')),
    '404.html': (),
}
MAX_FILE = 25 * 1024 * 1024   # Cloudflare: 25 MiB a file; a file of exactly 25 MiB is refused too
MAX_FILES = 90_000            # under the 100,000 cap, with room to spare
FORBIDDEN_EXT = {'.map', '.blend', '.blend1', '.psd', '.kra', '.xcf'}
# keys that would give the Worker more code or a metered resource
FORBIDDEN_CONFIG = ['triggers', 'domains', 'routes',
                    'r2', 'kv', 'd1', 'durableObjects', 'queues', 'ai', 'hyperdrive', 'containers',
                    'logpush', 'tailConsumers', 'placement', 'unsafe']
# the one piece of code the site Worker may run (docs/metrics.md, docs/multiplayer.md), exactly as the config must say it
ALLOWED_CODE = [
    (r'entrypoint\s*:\s*"\./api\.js"\s*,', 'entrypoint must be "./api.js"'),
    (r'env\s*:\s*\{\s*PLAY\s*:\s*bindings\.analyticsEngineDataset\(\s*\{\s*name\s*:\s*"mm_play"\s*\}\s*\)\s*,?\s*\}',
     'env must hold only PLAY: bindings.analyticsEngineDataset({ name: "mm_play" })'),
    (r'runWorkerFirst\s*:\s*\[\s*"/api/\*"\s*\]', 'runWorkerFirst must be ["/api/*"]'),
    (r'exports\s*:\s*\{\s*SignalRoom\s*:\s*exports\.durableObject\(\s*\{\s*storage\s*:\s*"sqlite"\s*\}\s*\)\s*,?\s*\}',
     'exports must hold only SignalRoom: exports.durableObject({ storage: "sqlite" })'),
]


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
    for rel in files:
        if rel.lower().endswith(('.html', '.htm')) and rel not in PAGES:
            problems.append(f'a page other than the gate and the game: {rel} (only {", ".join(PAGES)} ship)')
    for name, markers in PAGES.items():
        if name not in files:
            if name != '404.html':
                problems.append(f'no {name}')
            continue
        with open(os.path.join(root, name), encoding='utf-8', errors='replace') as f:
            page = f.read()
        for marker, why in markers:
            if marker not in page:
                problems.append(f'{name} is {why} (no {marker!r})')
    # NO TEST HOOKS SHIP (the director, 2026-12-18: nothing of the test build's tools reachable on the live site)
    for rel in files:
        if rel.lower().endswith(('.wasm', '.js')):
            with open(os.path.join(root, rel), 'rb') as f:
                blob = f.read()
            for m in sorted(set(re.findall(rb'mm_debug_[A-Za-z0-9_]+', blob)))[:5]:
                problems.append(f'a test hook in the shipped code: {m.decode()} in {rel} (a test build, not MM_PUBLIC_BUILD)')
    if '_headers' not in files:
        problems.append('no _headers (copy deploy/web/_headers into the bundle)')

    # the packs' directory, named by its content (data/dir-<hash>.json); the page names it
    data = os.path.join(root, 'data')
    dirs = [n for n in (os.listdir(data) if os.path.isdir(data) else []) if re.fullmatch(r'dir(-[0-9a-f]+)?\.json', n)]
    if os.path.isdir(data) and len(dirs) != 1:
        problems.append(f'data/ holds {len(dirs)} pack directories (dir-<hash>.json), not one')
    for name in dirs:
        rel_dir = 'data/' + name
        dir_json = os.path.join(data, name)
        try:
            with open(dir_json, encoding='utf-8') as f:
                d = json.load(f)
        except ValueError as e:
            problems.append(f'{rel_dir} does not parse: {e}')
            continue
        packs, want = d.get('packs'), d.get('sizes')
        if not (isinstance(packs, list) and isinstance(want, list) and len(packs) == len(want)):
            problems.append(f'{rel_dir} does not list its packs and their sizes')
            continue
        play = os.path.join(root, 'play.html')
        if os.path.exists(play):
            with open(play, encoding='utf-8', errors='replace') as f:
                page = f.read()
            for n in [rel_dir] + packs:
                if f'"{n}"' not in page:
                    problems.append(f'play.html does not name {n}')
        for pack, size in zip(packs, want):
            full = os.path.join(root, pack)
            if not os.path.exists(full):
                problems.append(f'{rel_dir} names {pack}, which the bundle lacks')
                continue
            if os.path.getsize(full) != size:
                problems.append(f'{pack} is {os.path.getsize(full)} bytes; {rel_dir} says {size}')
            with open(full, 'rb') as f:
                digest = hashlib.sha256(f.read()).hexdigest()
            if os.path.basename(pack) != digest[:20] + '.pack':
                problems.append(f'{pack} is not named by its content ({digest[:20]})')
        for rel, m in (d.get('files') or {}).items():
            if not (isinstance(m, list) and len(m) >= 3 and 0 <= m[0] < len(packs)):
                problems.append(f'{rel_dir}: member {rel} is not [pack, offset, length, ...]')
            elif m[1] + m[2] > want[m[0]]:
                problems.append(f'{rel_dir}: {rel} ends past the end of {packs[m[0]]}')

    if config:
        with open(config, encoding='utf-8') as f:
            src = f.read()
        code = re.sub(r'//[^\n]*', '', src)
        for key in FORBIDDEN_CONFIG:
            if re.search(r'\b' + re.escape(key) + r'\s*:', code):
                problems.append(f'{config}: "{key}" is set (only api.js, its one binding and its one export may run)')
        for pattern, why in ALLOWED_CODE:
            if not re.search(pattern, code):
                problems.append(f'{config}: {why}')
        # exactly one entrypoint, one env and one binding
        for key, n in (('entrypoint', 1), ('env', 1), ('runWorkerFirst', 1), ('exports', 1)):
            if len(re.findall(r'\b' + key + r'\s*:', code)) != n:
                problems.append(f'{config}: "{key}" must appear exactly once')
        if len(re.findall(r'\bbindings\.\w+\(', code)) != 1:
            problems.append(f'{config}: exactly one binding is allowed (PLAY)')
        if len(re.findall(r'\bexports\.\w+\(', code)) != 1:
            problems.append(f'{config}: exactly one export is allowed (SignalRoom)')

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
    print(f'ok: {len(files)} files, {total / 1048576:.1f} MiB, largest under 25 MiB, config: assets + api.js only')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
