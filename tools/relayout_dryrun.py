#!/usr/bin/env python3
"""The scene recipe without the dev server: runs tools/author_slice.py's main() with the server's answers stubbed
(every component known, an empty scene) and writes the ops it would send to --out, plus a per-room count of cases,
shelf slots and the author's own warnings. For the room re-layout (tools/relayout_apply.py): compare a run with the
re-layout off against one with rooms switched on (MM_RELAYOUT=a,b or all).

Meshes the kit import has not seen yet (art's themed cases and props: tools/import_kit.py runs at authoring) get a
stand-in entry so the build can run.

  python tools/relayout_dryrun.py --out build/relayout/ops_off.json [--module tools/author_slice.py] [--rooms a,b|all]
"""
import argparse
import collections
import contextlib
import importlib.util
import io
import json
import os
import sys
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

SCHEMA = {'components': {k: {} for k in ('ParticleEmitter', 'Decal', 'RegionGrade', 'Region', 'RegionOccupant', 'AudioReverb')}
          | {'UiText': {'fields': ['font']}}, 'ui': {'types': ['rich']}}


class _Resp:
    def __init__(self, body):
        self.body = json.dumps(body).encode()

    def read(self):
        return self.body


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', required=True)
    ap.add_argument('--module', default=os.path.join(HERE, 'author_slice.py'))
    ap.add_argument('--rooms', default='')
    ap.add_argument('--writing', default=os.path.join(os.path.dirname(HERE), 'build', 'native', 'generated', 'writing_data'))
    a = ap.parse_args()
    if a.rooms:
        os.environ['MM_RELAYOUT'] = a.rooms
    else:
        os.environ.pop('MM_RELAYOUT', None)
    spec = importlib.util.spec_from_file_location('author_slice_dry', a.module)
    S = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = S
    spec.loader.exec_module(S)
    sent = {}

    def urlopen(req, timeout=None):
        path = req.full_url.split('8315', 1)[-1]
        if path.startswith('/api/schema'):
            return _Resp(SCHEMA)
        if path.startswith('/api/scenes'):
            return _Resp({'scenes': ['slice']})
        if path.startswith('/api/tree'):
            return _Resp({'tree': {'roots': []}})
        if path.startswith('/api/author'):
            sent['ops'] = json.loads(req.data)['ops']
            return _Resp({'ok': True, 'saved': False})
        return _Resp({})
    urllib.request.urlopen = urlopen
    load = S.load_book_tables

    def load_book_tables():
        load()
        for d in ('art/layouts/bookcases', 'art/layouts/props'):
            p = os.path.join(S.ROOT, d)
            for f in os.listdir(p) if os.path.isdir(p) else []:
                if f.endswith('.json') and f.startswith('SM_') is (d.endswith('props')):
                    m = f[:-5] if d.endswith('props') else 'SM_Bookcase_' + f[:-5]
                    S.KIT.setdefault(m, {'parts': [m], 'colliders': True, '_stand_in': True})
    S.load_book_tables = load_book_tables
    sys.argv = ['author_slice', '--dry-run', '--writing', a.writing]
    log = io.StringIO()
    with contextlib.redirect_stdout(log):
        S.main()
    ops = sent.get('ops') or []
    json.dump(ops, open(a.out, 'w', encoding='utf-8'), separators=(',', ':'))
    text = log.getvalue()
    open(os.path.splitext(a.out)[0] + '.log', 'w', encoding='utf-8').write(text)
    slots = collections.Counter(o.get('name') for o in ops if o.get('op') == 'object.create' and 'MMSlot' in (o.get('components') or {}))
    print(f'{len(ops)} ops; {sum(slots.values())} shelf slots; log {os.path.splitext(a.out)[0]}.log')
    for line in text.splitlines():
        if line.startswith('  ') and not line.startswith('  (') and ('past' in line or 'no case' in line or 're-layout' in line or 'needs' in line
                                      or 'left out' in line or 'borrows' in line):
            print(line)


if __name__ == '__main__':
    main()
