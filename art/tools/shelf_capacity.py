"""Shelf need against shelf capacity per room: are there cases enough for writing's volumes?

    python art/tools/shelf_capacity.py [--writing DIR] [--rooms a,b] [--json out.json]

--writing is a writing/ tree (default the repo's): its works/<room>.yaml and works/volumes.json. To check a
writing commit that isn't merged, export it first, e.g.
    git archive <commit> writing/works writing/books | tar -x -C <dir>   ->   --writing <dir>/writing

The model follows game core's dry run (tools/author_slice.py Bays.capacity):
- a volume is as thick as bindings.py makes it (works_from_writing: the work's believable thickness, varied by its
  share of pages), snapped to its SM_Vol thickness class;
- it stands in its form's row: quarto (and cased works, c) on a standard case's two quarto rows, octavo and
  duodecimo on its four octavo rows, folio and tablet on the oversize case's rows, scrolls in its cubbies;
- rows are packed spine out, 4 mm apart;
- a stratum's run takes whole cases: each stratum's need is counted alone and rounded up.
A layout's cases with a stratum count only for that stratum; stratum-less cases go to whichever stratum runs short.
Game core's dry run against the authored scene stays the authority. This is the art side's own check before a push.
"""
import argparse
import collections
import json
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import bindings  # noqa: E402

GAP = 0.004
STD = {'q': [0.896] * 2, 'o': [0.90] * 4}          # kit_spec bookcase.variants.standard: 2 quarto + 4 octavo rows
OVER = {'f': [0.88] * 2, 't': [0.88] * 2}          # .oversize: 2 folio + 2 tablet rows, and 3 x 12 scroll cubbies
CUBBIES = 36
ST = {'0': '0', '1': 'I', '2': 'II', '3': 'III', '4': 'IV'}   # works number strata, layouts write them as numerals
ROW_OF = {'quarto': 'q', 'octavo': 'o', 'duodecimo': 'o', 'folio': 'f', 'tablet': 't', 'scroll': 's'}


def cases_for(ts, widths):
    """How many cases of these rows take these thicknesses, packed in order."""
    cases, k = 0, 0
    while k < len(ts):
        cases += 1
        before = k
        for w in widths:
            used = 0.0
            while k < len(ts) and used + ts[k] <= w + 1e-6:
                used += ts[k] + GAP
                k += 1
        if k == before:
            k += 1
    return cases


def need_by_room(writing):
    works = bindings.works_from_writing(os.path.join(writing, 'works'), os.path.join(writing, 'works', 'volumes.json'))
    vj = json.load(open(os.path.join(writing, 'works', 'volumes.json'), encoding='utf-8'))
    counted = {w['id'] for w in works}
    need = collections.defaultdict(lambda: collections.defaultdict(lambda: collections.defaultdict(list)))
    for w in works:
        row = ROW_OF.get(w['format'], 'o')
        for v in w['volumes']:
            t = 0.03 if row == 't' else bindings.THICK[bindings.thick_class(v['thickness_cm'] / 100)]   # tablets: their blank (30 mm)
            need[w['room']][ST.get(str(w['stratum']), str(w['stratum']))][row].append(t)
    # cased works (form c), which bindings leaves to their blanks: on the quarto rows, a case ~5 cm thick
    import yaml
    for f in os.listdir(os.path.join(writing, 'works')):
        if not f.endswith('.yaml'):
            continue
        d = yaml.safe_load(open(os.path.join(writing, 'works', f), encoding='utf-8')) or {}
        for w in d.get('works') or []:
            if w['id'] in counted or str((w.get('call') or {}).get('form') or '') != 'c':
                continue
            n = sum(1 for v in vj['volumes'] if v.get('work') == w['id']) or int(w.get('volumes') or 1)
            st = str((w.get('call') or {}).get('stratum', 0))
            need[d.get('room')][ST.get(st, st)]['q'] += [0.05] * n
    return need


def check(writing, layouts, rooms=None):
    need = need_by_room(writing)
    out = {}
    for room in sorted(need):
        if rooms and room not in rooms:
            continue
        p = os.path.join(layouts, room + '.json')
        if not os.path.exists(p):
            continue
        L = json.load(open(p, encoding='utf-8'))
        have = collections.Counter()
        free = collections.Counter()
        for pc in L['pieces']:
            m = pc['mesh']
            if m not in ('SM_Bookcase_Standard', 'SM_Bookcase_Oversize', 'SM_LedgerBay_Bowed'):
                continue
            kind = 'over' if m == 'SM_Bookcase_Oversize' else 'std' if m == 'SM_Bookcase_Standard' else 'bay'
            if pc.get('stratum') is None:
                free[kind] += 1
            else:
                have[(kind, ST.get(str(pc['stratum']), str(pc['stratum'])))] += 1
        short = {'std': 0, 'over': 0}
        spare = {'std': 0, 'over': 0}
        per = {}
        vols = 0
        for st in set(need[room]) | {s for (_, s) in have}:
            rows = need[room].get(st) or collections.defaultdict(list)
            vols += sum(len(v) for v in rows.values())
            s_need = max(cases_for(rows['q'], STD['q']) if rows['q'] else 0,
                         cases_for(rows['o'], STD['o']) if rows['o'] else 0)
            o_need = max(cases_for(rows['f'], OVER['f']) if rows['f'] else 0,
                         cases_for(rows['t'], OVER['t']) if rows['t'] else 0,
                         math.ceil(len(rows['s']) / CUBBIES) if rows['s'] else 0)
            per[st] = {'std': s_need, 'over': o_need}
            for k, n in (('std', s_need), ('over', o_need)):
                short[k] += max(0, n - have[(k, st)])
                spare[k] += max(0, have[(k, st)] - n)       # a stratum's unused cases lend to the short ones
        bays = free['bay'] + sum(v for (k, _), v in have.items() if k == 'bay')
        if bays:                                         # the Lead Stack's ledger bays: 25 ledgers each
            short['std'] = max(0, math.ceil((vols - 25 * bays) / 100)) if vols > 25 * bays else 0
        # game core's order (author_slice): a short stratum takes the stratum-less cases, then other strata's spare;
        # oversize forms past the oversize cases overflow into the free standard cases
        gap = {k: max(0, short[k] - free[k] - spare[k]) for k in short}
        if gap['over']:
            left = max(0, free['std'] + spare['std'] - short['std'])
            take = min(gap['over'], left)
            gap['over'] -= take
        out[room] = {'volumes': vols, 'need': per, 'standard': sum(v for (k, _), v in have.items() if k == 'std') + free['std'],
                     'oversize': sum(v for (k, _), v in have.items() if k == 'over') + free['over'], 'short': gap}
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--writing', default=os.path.join(REPO, 'writing'))
    ap.add_argument('--layouts', default=os.path.join(REPO, 'art', 'layouts'))
    ap.add_argument('--rooms'); ap.add_argument('--json')
    a = ap.parse_args()
    res = check(a.writing, a.layouts, set(a.rooms.split(',')) if a.rooms else None)
    print(f"{'room':20s} {'vols':>6s} {'std need/have':>14s} {'over need/have':>15s}  short")
    tot = 0
    for room, r in res.items():
        sn = sum(v['std'] for v in r['need'].values()); on = sum(v['over'] for v in r['need'].values())
        tot += r['volumes']
        flag = ', '.join(f"{k} +{v}" for k, v in r['short'].items() if v)
        print(f"{room:20s} {r['volumes']:6d} {sn:7d}/{r['standard']:<6d} {on:8d}/{r['oversize']:<6d}  {flag}")
    print('volumes', tot)
    if a.json:
        json.dump(res, open(a.json, 'w', encoding='utf-8'), indent=1)


if __name__ == '__main__':
    main()
