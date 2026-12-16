#!/usr/bin/env python3
"""The upgrade tree's words (writing/panel-texts.yaml `upgrades`) against the game's numbers (project/data/spells.json).

    python tools/check_upgrade_cards.py

Every upgrade of every spell has an effect and a card; a card's symbol is one the menu draws; its "now" is what the step
before it left, and its "with this" is what the upgrade sets; each spell's steps are one chain (the tree draws one); and every
spell with upgrades stands on one branch of src/mm_menu_upgrades.cpp. Exit 1 says what is wrong.
"""
import json
import os
import re
import sys

import yaml

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
SYMBOLS = {'reach', 'time', 'count', 'ease', 'room', 'star', 'satchel'}
TICKS = 10                                     # spells.json's duration_ticks: ten to the second
SHORT = {'binding_thread': 'thread'}
ODD = {'mark', 'satchel', 'novel'}             # feet, places and tricks: not the numbers `set` holds


def fee(c):
    return ' + '.join(f'{n} {SHORT.get(k, k.replace("_", " "))}' for k, n in c.items()) or 'free'


def feet(m):
    """A distance as the player reads it: to the nearest 5 ft, whole feet under 10."""
    f = m * 3.28084
    return f'{round(f) if f < 9.5 else int(f / 5 + 0.5) * 5} ft'


def says(s, field, trick):
    if field == 'cost':
        return fee(s['cost'])
    if field == 'range':
        return feet(s['range'])
    if field == 'count':
        return f'{s.get("count", 1):g} at once'
    t = s['duration_ticks'] / TICKS
    return {f'{t:g} s', f'{t / 60:g} min'}


def main():
    spells = json.load(open(os.path.join(ROOT, 'project', 'data', 'spells.json'), encoding='utf-8'))['spells']
    texts = yaml.safe_load(open(os.path.join(ROOT, 'writing', 'panel-texts.yaml'), encoding='utf-8'))['upgrades']
    code = open(os.path.join(ROOT, 'src', 'mm_menu_upgrades.cpp'), encoding='utf-8').read()
    branches = re.search(r'BRANCHES\[\] = \{(.*?)\n\};', code, re.S).group(1)
    bad, n = [], 0
    for sp in spells:
        ups = sp.get('upgrades') or []
        if ups and branches.count(f'"{sp["id"]}"') != 1:
            bad.append(f'{sp["id"]}: on {branches.count(chr(34) + sp["id"] + chr(34))} branches of the tree, wants 1')
        at = {'cost': sp.get('cost', {}), 'range': sp.get('range'), 'count': sp.get('count', 1), 'duration_ticks': sp.get('duration_ticks')}
        for k, u in enumerate(ups):
            n += 1
            want = [ups[k - 1]['id']] if k else []
            if u.get('requires', []) != want and sp['id'] != 'novel':
                bad.append(f'{u["id"]}: needs {u.get("requires")}, the tree draws {want}')
            t = texts.get(u['id']) or {}
            if not t.get('effect'):
                bad.append(f'{u["id"]}: no effect')
            if re.search(r'\d m\b', f'{t.get("effect")} {t.get("card")}'):
                bad.append(f'{u["id"]}: a distance in metres')
            told, reach = re.findall(r'[\d.]+ ft', t.get('effect') or ''), (u.get('set') or {}).get('range')
            if told and reach and sp['id'] not in ODD and told != [feet(reach)]:
                bad.append(f'{u["id"]}: the effect says {told}, the data {feet(reach)}')
            if sp['id'] == 'novel':            # (the two tricks are the Novel branch's own roots)
                continue
            card = [x.strip() for x in (t.get('card') or '').split('|')]
            if card[0] not in SYMBOLS or len(card) not in (2, 4) or not card[1]:
                bad.append(f'{u["id"]}: card {t.get("card")!r}')
                continue
            new = dict(at, **{f: v for f, v in (u.get('set') or {}).items() if f != 'major'})
            if len(card) == 4 and sp['id'] not in ODD:
                field = {'ease': 'cost', 'reach': 'range', 'count': 'count', 'time': 'duration_ticks'}.get(card[0])
                for said, s in ((card[2], at), (card[3], new)):
                    ok = says(s, field, sp['id'])
                    if said.lower() not in (ok if isinstance(ok, set) else {ok}):
                        bad.append(f'{u["id"]}: the card says {said!r}, the data {ok!r}')
            at = new
    for i in texts:
        if i not in {u['id'] for s in spells for u in s.get('upgrades') or []}:
            bad.append(f'{i}: words for an upgrade the game does not have')
    for b in bad:
        print('WRONG', b)
    print(f'{n} upgrades, {len(bad)} wrong')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
