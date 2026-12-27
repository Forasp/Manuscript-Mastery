#!/usr/bin/env python3
"""Put each room's wall-trim piece (art/blender/scripts/build_trim.py, #252) into its layout, once, at the room's origin.

  python tools/trim_layouts.py ROOM=SM_Trim_Room [...]      (build_trim.py's TRIM_DONE list gives the pairs)
  python tools/trim_layouts.py --drop ROOM [...]             (a room that no longer gets one)

The layout's text is kept as it is: the piece goes in after the last of "pieces" (no re-dump of the file)."""
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NOTE = "the room's wall trim, cut round its openings and decks (build_trim.py, #252); rebuild it when they move"


def pieces_span(text):
    i = text.index('"pieces"')
    j = text.index('[', i)
    _, end = json.JSONDecoder().raw_decode(text, j)
    return j, end                                   # text[j:end] is the array, ']' at end - 1


def put(room, mesh):
    p = os.path.join(ROOT, 'art', 'layouts', room + '.json')
    text = open(p, 'rb').read().decode('utf-8')
    d = json.loads(text)
    if any(x.get('mesh') == mesh for x in d['pieces']):
        return 'has it'
    if any(str(x.get('mesh', '')).startswith('SM_Trim_') for x in d['pieces']):
        return 'has another trim piece'
    j, end = pieces_span(text)
    close = text.rindex('}', j, end) + 1             # the last piece's end
    entry = (',\n  {\n   "mesh": %s,\n   "pos": [\n    0.0,\n    0.0,\n    0.0\n   ],\n   "yaw": 0,\n   "note": %s\n  }'
             % (json.dumps(mesh), json.dumps(NOTE)))
    out = text[:close] + entry + text[close:]
    json.loads(out)
    open(p, 'wb').write(out.encode('utf-8'))
    return 'added'


def drop(room):
    p = os.path.join(ROOT, 'art', 'layouts', room + '.json')
    text = open(p, 'rb').read().decode('utf-8')
    j, end = pieces_span(text)
    arr = json.loads(text[j:end])
    keep = [x for x in arr if not str(x.get('mesh', '')).startswith('SM_Trim_')]
    if len(keep) == len(arr):
        return 'none'
    k = next(i for i, x in enumerate(arr) if str(x.get('mesh', '')).startswith('SM_Trim_'))
    # its own text: from the comma before its '{' to its '}'
    dec, pos, starts = json.JSONDecoder(), j + 1, []
    for _ in arr:
        while text[pos] in ' \n\r\t,':
            pos += 1
        _, e = dec.raw_decode(text, pos)
        starts.append((pos, e)); pos = e
    s, e = starts[k]
    s0 = text.rindex(',', j, s) if k else s
    e = e if k else text.index(',', e) + 1
    out = text[:s0] + text[e:]
    json.loads(out)
    open(p, 'wb').write(out.encode('utf-8'))
    return 'dropped'


if __name__ == '__main__':
    a = sys.argv[1:]
    if a and a[0] == '--drop':
        for r in a[1:]:
            print(r, drop(r))
    else:
        for pair in a:
            room, mesh = pair.split('=')
            print(room, put(room, mesh))
