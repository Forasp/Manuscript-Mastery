# SPDX-License-Identifier: CC-BY-NC-4.0
"""The site Worker's endpoints and its guard (docs/metrics.md, docs/multiplayer.md).

  1. deploy/web/api.js takes a good batch and drops anything else (tests/metrics_api_test.mjs), and serves the
     co-op room codes (tests/signal_api_test.mjs); both under node with tests/cf_workers_stub.mjs, skipped when
     node is not installed;
  2. tools/check_web_bundle.py accepts deploy/web/cloudflare.config.ts as it is, and refuses it with any more
     code: every path run first, a second binding, another entrypoint, a second export, another storage.
Exit 0 = pass, 1 = fail.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CONFIG = os.path.join(ROOT, 'deploy', 'web', 'cloudflare.config.ts')


def config_problems(text):
    with tempfile.TemporaryDirectory() as d:
        os.makedirs(os.path.join(d, 'bundle'))
        cfg = os.path.join(d, 'site.ts')
        with open(cfg, 'w', encoding='utf-8') as f:
            f.write(text)
        r = subprocess.run([sys.executable, '-I', os.path.join(ROOT, 'tools', 'check_web_bundle.py'),
                            os.path.join(d, 'bundle'), '--config', cfg], capture_output=True, text=True)
        return [l for l in (r.stdout + r.stderr).splitlines() if 'site.ts' in l]


def main():
    fails = []
    node = shutil.which('node')
    if node:
        for test in ('metrics_api_test.mjs', 'signal_api_test.mjs'):
            r = subprocess.run([node, '--import', './tests/cf_workers_stub.mjs', os.path.join('tests', test)],
                               cwd=ROOT, capture_output=True, text=True)
            if r.returncode != 0:
                fails.append(f'api.js ({test}): ' + (r.stdout + r.stderr).strip())
    else:
        print('note: node not found, api.js not run')

    with open(CONFIG, encoding='utf-8') as f:
        good = f.read()
    p = config_problems(good)
    if p:
        fails.append('the config as it is was refused: ' + '; '.join(p))
    bad = {
        'every path first': good.replace('runWorkerFirst: ["/api/*"]', 'runWorkerFirst: true'),
        'a second binding': good.replace('PLAY: bindings.analyticsEngineDataset({ name: "mm_play" }),',
                                         'PLAY: bindings.analyticsEngineDataset({ name: "mm_play" }),\n      DB: bindings.d1({ name: "x" }),'),
        'another entrypoint': good.replace('entrypoint: "./api.js"', 'entrypoint: "./other.js"'),
        'a kv namespace': good.replace('workersDev: false,', 'workersDev: false,\n    kv: [],'),
        'a second export': good.replace('SignalRoom: exports.durableObject({ storage: "sqlite" }),',
                                        'SignalRoom: exports.durableObject({ storage: "sqlite" }),\n      Other: exports.durableObject({ storage: "sqlite" }),'),
        'a workflow export': good.replace('SignalRoom: exports.durableObject({ storage: "sqlite" }),',
                                          'SignalRoom: exports.workflow({ name: "x" }),'),
    }
    for what, text in bad.items():
        if text == good:
            fails.append(f'test is stale: could not make "{what}"')
        elif not config_problems(text):
            fails.append(f'check_web_bundle.py accepted a config with {what}')

    for f in fails:
        print('FAIL', f)
    if not fails:
        print('ok: api.js and the config guard')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
