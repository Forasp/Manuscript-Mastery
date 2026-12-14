#!/usr/bin/env python3
"""Slots per room in a slice scene: every MMSlot under each top-level root (a room's), and how many of them count toward
the room (room="" — not "-", a holding or a puzzle place). Reads a .bscene from disk or from a git revision.

    python -I tools/slot_counts.py [project/scenes/slice.bscene | <rev>:project/scenes/slice.bscene] [--json out.json]
"""
import json
import re
import subprocess
import sys


def counts(text):
    out = {}
    stack = []
    pat = re.compile(r'\s*<o name="([^"]*)"')
    for line in text.splitlines():
        m = pat.match(line)
        if m:
            stack.append(m.group(1))
            if line.rstrip().endswith('/>'):
                stack.pop()
            continue
        if line.strip().startswith('</o>'):
            if stack:
                stack.pop()
            continue
        if 'c n="MMSlot"' in line and stack:
            room = stack[0]
            c = out.setdefault(room, [0, 0])
            c[0] += 1
            if 'room=""' in line:
                c[1] += 1
    return out


def main():
    src = sys.argv[1] if len(sys.argv) > 1 and not sys.argv[1].startswith('--') else 'project/scenes/slice.bscene'
    text = (subprocess.run(['git', 'show', src], capture_output=True, text=True, encoding='utf-8').stdout if ':' in src and not src[1:3] == ':\\'
            else open(src, encoding='utf-8').read())
    c = counts(text)
    if '--json' in sys.argv:
        json.dump(c, open(sys.argv[sys.argv.index('--json') + 1], 'w', encoding='utf-8'), indent=1)
    for k in sorted(c):
        print(f'{k:40s} {c[k][0]:6d} {c[k][1]:6d}')
    print(f'{"total":40s} {sum(v[0] for v in c.values()):6d} {sum(v[1] for v in c.values()):6d}')


if __name__ == '__main__':
    main()
