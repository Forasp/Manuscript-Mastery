# SPDX-License-Identifier: CC-BY-NC-4.0
"""NO TEST HOOK REACHES THE SHIPPED GAME (the director, 2026-12-18).

1. Every exported mm_debug_* function in src/ is defined inside `#if !defined(MM_PUBLIC_BUILD)`, so the public build has none.
2. tools/check_web_bundle.py refuses a bundle whose code names one (a test build about to be shipped).
"""
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def hooks_outside_guard():
    bad = []
    src = os.path.join(ROOT, 'src')
    for name in sorted(os.listdir(src)):
        if not name.endswith(('.cpp', '.h')):
            continue
        stack = []
        with open(os.path.join(src, name), encoding='utf-8', errors='replace') as f:
            for n, line in enumerate(f, 1):
                s = line.strip()
                if re.match(r'#\s*if', s):
                    stack.append(s)
                elif re.match(r'#\s*else', s) and stack:
                    stack[-1] = '#else of ' + stack[-1]
                elif re.match(r'#\s*endif', s) and stack:
                    stack.pop()
                if re.search(r'\bmm_debug_\w+\s*\(', s) and ('EMSCRIPTEN_KEEPALIVE' in s or 'extern "C"' in s):
                    guarded = any('!defined(MM_PUBLIC_BUILD)' in c.replace(' ', '') and not c.startswith('#else') for c in stack)
                    if not guarded:
                        bad.append(f'{name}:{n}: {s[:100]}')
    return bad


def bundle_check_catches_a_hook():
    with tempfile.TemporaryDirectory() as d:
        with open(os.path.join(d, 'index.html'), 'w', encoding='utf-8') as f:
            f.write('x')
        with open(os.path.join(d, 'bliss.wasm'), 'wb') as f:
            f.write(b'\0asm' + b'\0' * 16 + b'mm_debug_door_unlock' + b'\0' * 16)
        r = subprocess.run([sys.executable, '-I', os.path.join(ROOT, 'tools', 'check_web_bundle.py'), d], capture_output=True, text=True)
        return r.returncode != 0 and 'mm_debug_door_unlock' in (r.stdout + r.stderr)


def main():
    fails = 0
    bad = hooks_outside_guard()
    for b in bad:
        print('NOT GUARDED by !defined(MM_PUBLIC_BUILD):', b)
    fails += len(bad)
    if not bundle_check_catches_a_hook():
        print('FAIL: tools/check_web_bundle.py does not refuse a bundle with mm_debug_door_unlock in its code')
        fails += 1
    print(f'test hooks: {"ok" if not fails else f"{fails} failed"}')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
