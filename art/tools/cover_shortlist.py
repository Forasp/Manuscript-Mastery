#!/usr/bin/env python3
"""Cover option B (design ruling, 2026-11-27: intent only; NO generation until the director approves the spend in the art session):
paint the front boards of about 80 hero and display works, 2-3 a room, the ones a player is shown face-out.

Picks each room's works by what the game asks of them (writing/works/volumes.json per volume): puzzles 3, clues 2,
teaches 1, marginalia 0.5, plus 6 for a work holding a book in art/books/heroes.txt. Bound works only (scrolls and
tablets have no board; a case's face counts). A work whose books already have a painting
(art/textures/cover_art/<book>.jpg) reuses it at no cost; the rest get the house prompt (cover_art.prompt_for: the
board flat and straight-on, painterly, no lettering) from the work's first book's YAML.

    python art/tools/cover_shortlist.py [--works writing/works] [--books "writing/books/**/*.yaml"] [--target 80]
-> art/books/cover_art/option_b.json and art/books/COVERS_OPTION_B.md. Generates nothing and spends nothing.
"""
import argparse
import glob
import json
import os
import sys

import yaml

HERE = os.path.dirname(os.path.abspath(__file__))
ART = os.path.dirname(HERE)
REPO = os.path.dirname(ART)
sys.path.insert(0, HERE)
import cover_art as ca  # noqa: E402

CREDITS_EACH = 80          # the ledger's real cost of one painting (gpt-image at 1K, medium)
WEIGHTS = {'puzzles': 3.0, 'clues': 2.0, 'teaches': 1.0, 'marginalia': 0.5}


def heroes():
    p = os.path.join(ART, 'books', 'heroes.txt')
    return {l.split('#')[0].strip() for l in open(p, encoding='utf-8') if l.split('#')[0].strip()}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--works', default=os.path.join(REPO, 'writing', 'works'))
    ap.add_argument('--books', default=os.path.join(REPO, 'writing', 'books', '**', '*.yaml'))
    ap.add_argument('--target', type=int, default=80)
    a = ap.parse_args()
    books = {}
    for f in glob.glob(a.books, recursive=True):
        try:
            d = yaml.safe_load(open(f, encoding='utf-8'))
        except Exception:
            continue
        if isinstance(d, dict) and d.get('id'):
            books[d['id']] = d
    vols = json.load(open(os.path.join(a.works, 'volumes.json'), encoding='utf-8'))['volumes']
    score, why = {}, {}
    for v in vols:
        for k, wgt in WEIGHTS.items():
            n = len(v.get(k) or [])
            if n:
                score[v['work']] = score.get(v['work'], 0) + wgt * n
                why.setdefault(v['work'], set()).add(k)
    hero = heroes()
    painted = {os.path.splitext(f)[0] for f in os.listdir(os.path.join(ART, 'textures', 'cover_art'))}
    man = os.path.join(ART, 'books', 'cover_art', 'manifest.json')     # a book that shares a painting (`art`) has one
    if os.path.exists(man):
        painted |= {k for k, v in json.load(open(man, encoding='utf-8')).items() if v.get('art') in painted}
    picks = []
    for f in sorted(glob.glob(os.path.join(a.works, '*.yaml'))):
        d = yaml.safe_load(open(f, encoding='utf-8'))
        room = d.get('room') or os.path.basename(f)[:-5]
        cands = []
        for w in d['works']:
            form = str((w.get('call') or {}).get('form') or '')
            if form in ('s', 't'):
                continue
            s = score.get(w['id'], 0.0)
            reasons = sorted(why.get(w['id'], ()))
            if any(b in hero for b in w.get('books') or []):
                s += 6
                reasons.append('hero')
            if s <= 0:
                continue
            cands.append((s, w, reasons))
        cands.sort(key=lambda t: -t[0])
        for rank, (s, w, reasons) in enumerate(cands[:3]):
            src = next((b for b in (w.get('books') or []) if b in books and (books[b].get('physical') or {}).get('cover')), None)
            have = next((b for b in (w.get('books') or []) if b in painted), None)
            picks.append({'room': room, 'work': w['id'], 'title': w.get('title'), 'rank': rank, 'score': round(s, 1),
                          'why': reasons, 'form': str((w.get('call') or {}).get('form') or 'o'),
                          'existing_painting': have, 'board_from_book': src,
                          'prompt': None if have or not src else ca.prompt_for(books[src])})
    # trim to the target: drop the lowest-scoring third picks first, then second picks
    picks.sort(key=lambda p: (p['rank'], -p['score']))
    while len(picks) > a.target:
        worst = max((p for p in picks if p['rank'] > 0), key=lambda p: (p['rank'], -p['score']))
        picks.remove(worst)
    picks.sort(key=lambda p: (p['room'], p['rank']))
    new = [p for p in picks if not p['existing_painting'] and p['prompt']]
    noyaml = [p for p in picks if not p['existing_painting'] and not p['prompt']]
    out = {'_doc': 'cover option B shortlist (art/tools/cover_shortlist.py). Intent only: nothing generated or spent.',
           'source': {'works': a.works}, 'count': len(picks), 'reuse_existing': len(picks) - len(new) - len(noyaml),
           'new_paintings': len(new), 'no_cover_text': len(noyaml), 'credits_estimate': CREDITS_EACH * len(new),
           'picks': picks}
    os.makedirs(os.path.join(ART, 'books', 'cover_art'), exist_ok=True)
    json.dump(out, open(os.path.join(ART, 'books', 'cover_art', 'option_b.json'), 'w', encoding='utf-8', newline='\n'),
              indent=1, ensure_ascii=False)
    md = ['# Cover option B: the shortlist (waiting on the director; nothing generated)', '',
          f"the director chose option B (art/books/BINDINGS.md § 5): paint the front boards of about 80 hero and display works. "
          f"This is the list and the prompts, ready for when he approves the spend **in the art session**.", '',
          f"- **{len(picks)} works** in {len({p['room'] for p in picks})} rooms, the top two or three a room by what the "
          "game asks of them (puzzles, clues, teaching, marginalia) and the heroes list.",
          f"- **{out['reuse_existing']}** already have a painting (one of their books' 261) and cost nothing.",
          f"- **{len(new)} new paintings**, about **{out['credits_estimate']:,} credits** at ~{CREDITS_EACH} each "
          "(the ledger's real cost per painting).",
          f"- {len(noyaml)} picks have no cover text in writing's YAML yet, so no prompt; writing would add `physical.cover`.",
          '- Prompts: `art/books/cover_art/option_b.json` (the house prompt: the board flat and straight-on, painterly, '
          'no lettering; titles are set afterwards in the shipped fonts).', '',
          '| Room | Work | Why | Board |', '|---|---|---|---|']
    for p in picks:
        board = (f"reuses `{p['existing_painting']}`" if p['existing_painting'] else
                 'new' if p['prompt'] else 'needs cover text')
        md.append(f"| {p['room']} | {p['title'] or p['work']} (`{p['work']}`) | {', '.join(p['why'])} | {board} |")
    open(os.path.join(ART, 'books', 'COVERS_OPTION_B.md'), 'w', encoding='utf-8', newline='\n').write('\n'.join(md) + '\n')
    print(f"{len(picks)} works; reuse {out['reuse_existing']}; new {len(new)} (~{out['credits_estimate']} credits); "
          f"no cover text {len(noyaml)}")


if __name__ == '__main__':
    main()
