#!/usr/bin/env python3
"""Targets for tests/e2e_prop_shots.js: each named object's world position and yaw from project/scenes/slice.bscene
(its own pos and rot under its room's root, the roots at the origin unturned, as tools/author_slice.py writes them).

    python -I tools/prop_shot_targets.py <out.json> "<object name>" ["<object name>" ...]
"""
import json
import math
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def main():
    out, names = sys.argv[1], sys.argv[2:]
    want = set(names)
    found = {}
    depth = 0
    pat = re.compile(r'<o name="([^"]*)" pos="(-?\d+) (-?\d+) (-?\d+)" rot="(-?\d+) (-?\d+) (-?\d+) (-?\d+)"')
    for line in open(os.path.join(ROOT, 'project', 'scenes', 'slice.bscene'), encoding='utf-8'):
        s = line.strip()
        m = pat.match(s)
        if m:
            if m.group(1) in want and m.group(1) not in found and depth == 1:
                x, y, z = (int(m.group(i)) / 1000 for i in (2, 3, 4))
                qy, qw = int(m.group(6)) / 1000, int(m.group(8)) / 1000
                found[m.group(1)] = {'name': m.group(1), 'x': x, 'y': y, 'z': z, 'yaw': math.degrees(2 * math.atan2(qy, qw)),
                                     'floor': 0.0 if y < 2.5 else y - 1.0}
            if not s.endswith('/>'):
                depth += 1
        elif s.startswith('</o>'):
            depth -= 1
    missing = [n for n in names if n not in found]
    if missing:
        print('missing:', missing)
    json.dump([found[n] for n in names if n in found], open(out, 'w', encoding='utf-8'), indent=1)
    print(len(found), 'targets ->', out)


if __name__ == '__main__':
    main()
