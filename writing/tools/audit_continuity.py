"""Continuity and proofreading audit across writing/books (read-only; prints a report).

Checks: duplicate titles across works; set shape and shared fields; one divergence
point, one year; dates against strata and divergences; retellings against their
originals (stratum, world, title, date); one author string across centuries or worlds;
lines that may leak the green hand or a hand-over; keeper names and the house's
numbers in ordinary books; shared call numbers; proofreading (mojibake, doubled words,
spacing, straight quotes, unbalanced marks). Many hits are lore by design (keepers'
own books, registers, cross-world retellings): read the report, don't bulk-fix it.

    python writing/tools/audit_continuity.py
"""
import sys
if hasattr(sys.stdout, 'reconfigure'): sys.stdout.reconfigure(encoding='utf-8')

def part_one():
    import yaml, glob, collections, os, re, unicodedata
    os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))

    B = {}
    for p in glob.glob('books/**/*.yaml', recursive=True):
        if 'briefs' in p.split(os.sep): continue
        d = yaml.safe_load(open(p, encoding='utf-8'))
        d['_path'] = p.replace(os.sep, '/')
        d['_dir'] = p.split(os.sep)[1]
        B[d['id']] = d

    def norm(t):
        t = unicodedata.normalize('NFKD', str(t)).encode('ascii', 'ignore').decode().lower()
        t = re.sub(r'\b(part|volume|vol|book)\s+[ivxlc0-9]+\b', '', t)
        t = re.sub(r'[^a-z0-9 ]', ' ', t)
        t = re.sub(r'^(the|a|an) ', '', t.strip())
        return re.sub(r'\s+', ' ', t).strip()

    def work(d):
        s = d.get('set')
        return s['id'] if isinstance(s, dict) and s.get('id') else d['id']

    def yr(d):
        dt = d.get('date') or {}
        return dt.get('year') if isinstance(dt, dict) else None

    out = collections.defaultdict(list)

    # 1. duplicate titles across different works
    bytitle = collections.defaultdict(set)
    for d in B.values():
        bytitle[norm(d.get('title', ''))].add(work(d))
    for t, ws in bytitle.items():
        if len(ws) > 1:
            out['dup-title'].append(f"{t!r}: {sorted(ws)}")

    # 2. sets: complete indices, same author/divergence/stratum/class/mark/language
    sets = collections.defaultdict(list)
    for d in B.values():
        s = d.get('set')
        if isinstance(s, dict) and s.get('id'): sets[s['id']].append(d)
    for sid, ms in sets.items():
        of = {m['set'].get('of') for m in ms}
        idx = sorted(m['set'].get('index') for m in ms if m['set'].get('index') is not None)
        if len(of) != 1 or (of and list(of)[0] != len(ms)) or idx != list(range(1, len(ms) + 1)):
            out['set-shape'].append(f"{sid}: of={of} n={len(ms)} idx={idx}")
        for f in ('author', 'stratum', 'class', 'mark', 'language', 'rewrite_of'):
            vals = {str(m.get(f)) for m in ms}
            if len(vals) > 1: out['set-field'].append(f"{sid}.{f}: {sorted(vals)}")
        dv = {str((m.get('divergence') or {}).get('year')) + '|' + str((m.get('divergence') or {}).get('point'))[:60] for m in ms}
        if len(dv) > 1: out['set-field'].append(f"{sid}.divergence: {sorted(dv)}")

    # 3. divergence points: one point text, one year
    bypoint = collections.defaultdict(set)
    for d in B.values():
        dv = d.get('divergence')
        if isinstance(dv, dict) and dv.get('point'):
            bypoint[dv['point'].strip()].add(dv.get('year'))
    for pt, ys in bypoint.items():
        if len(ys) > 1: out['divergence-year'].append(f"{sorted(map(str, ys))}: {pt[:120]}")
    # near-identical points (same first 50 chars) with different text
    pre = collections.defaultdict(set)
    for pt in bypoint: pre[norm(pt)[:50]].add(pt)
    for k, pts in pre.items():
        if len(pts) > 1: out['divergence-text'].append(' || '.join(p[:110] for p in sorted(pts)))

    # 4. dates against strata and divergences
    for d in B.values():
        y = yr(d); st = d.get('stratum'); dv = d.get('divergence') or {}
        if y is None: continue
        if st == 2 and isinstance(dv, dict) and dv.get('year') is not None and y < dv['year']:
            out['date-before-divergence'].append(f"{d['id']}: date {y} < divergence {dv['year']}")
        if st == 3 and y <= 2026:
            out['projected-not-future'].append(f"{d['id']}: {y}")
        if st == 0 and y > 2026 and d['_dir'] not in ('own-timeline-wing',):
            out['attested-future'].append(f"{d['id']}: {y}")
        if st in (2, 3) and not dv:
            out['missing-divergence'].append(f"{d['id']} (stratum {st})")
        if st in (0, 1) and dv:
            out['divergence-on-attested'].append(f"{d['id']} (stratum {st})")

    # 5. retellings
    for d in B.values():
        o = d.get('rewrite_of')
        if not o: continue
        if o not in B and o not in sets:
            out['retelling-missing-original'].append(f"{d['id']} -> {o}"); continue
        od = B.get(o) or sets[o][0]
        for f in ('stratum',):
            if d.get(f) != od.get(f): out['retelling-stratum'].append(f"{d['id']} ({d.get(f)}) vs {o} ({od.get(f)})")
        a, b = d.get('divergence') or {}, od.get('divergence') or {}
        if (a.get('year'), (a.get('point') or '').strip()) != (b.get('year'), (b.get('point') or '').strip()):
            out['retelling-divergence'].append(f"{d['id']} {a.get('year')} vs {o} {b.get('year')}")
        if norm(d.get('title')) == norm(od.get('title')):
            out['retelling-same-title'].append(f"{d['id']} = {o}")
        ya, yb = yr(d), yr(od)
        if ya is not None and yb is not None and abs(ya - yb) > 300:
            out['retelling-date-far'].append(f"{d['id']} {ya} vs {o} {yb}")

    # 6. one author string, centuries apart (an invented person can't span them)
    byauth = collections.defaultdict(list)
    for d in B.values():
        a = str(d.get('author') or '').strip()
        if a and d['_dir'] != 'own-timeline-wing': byauth[a].append(d)
    skip = re.compile(r'anonym|unknown|various|house|keeper|the |guild|company|office|society|board|court|college|clerks|scribes', re.I)
    for a, ds in byauth.items():
        ys = [yr(x) for x in ds if yr(x) is not None]
        ws = {work(x) for x in ds}
        if len(ws) > 1 and ys and max(ys) - min(ys) > 90 and not skip.search(a):
            out['author-span'].append(f"{a!r}: {sorted(ws)} years {min(ys)}..{max(ys)}")
        dvs = {str((x.get('divergence') or {}).get('point', ''))[:40] for x in ds}
        if len(ws) > 1 and len(dvs) > 1 and not skip.search(a):
            out['author-worlds'].append(f"{a!r}: {sorted(ws)} in {len(dvs)} worlds")

    # 7. green-hand leaks: identity of the green hand stated or implied in text
    def texts(d):
        for k in ('text', 'title', 'notes'):
            v = d.get(k)
            if isinstance(v, str) and k != 'notes': yield k, v
        for m in d.get('marginalia') or []:
            if isinstance(m, dict): yield 'marginalia:' + str(m.get('hand')), str(m.get('text', ''))
        for v in d.get('variants') or []:
            if isinstance(v, dict): yield 'variant', str(v.get('text', ''))
        ph = d.get('physical') or {}
        for k in ('binding', 'cover'):
            if ph.get(k): yield k, ph[k]
    leak = re.compile(r"(you are|you were|it was you|it is you|you will be|you'll be)[^.]{0,40}green|green[^.]{0,30}\b(your own|is yours|was yours|you wrote|in your hand)\b|\byour (own )?(green )?hand\b[^.]{0,30}green|\bthe green hand is\b|\bwhoever (comes|is) next\b|\bnext keeper\b|\bsuccessor\b", re.I)
    for d in B.values():
        for k, v in texts(d):
            m = leak.search(v)
            if m:
                s = max(0, m.start() - 60)
                out['green-leak?'].append(f"{d['_dir']}/{d['id']} [{k}]: ...{v[s:m.end()+60]!s}...".replace('\n', ' '))

    # 8. green marginalia outside lore
    for d in B.values():
        for m in d.get('marginalia') or []:
            if isinstance(m, dict) and str(m.get('hand')) not in ('owner', 'scribe', 'flett', 'tull', 'green', 'pencil', 'None'):
                out['marginalia-hand'].append(f"{d['id']}: {m.get('hand')}")

    for k in out:
        print(f"\n## {k} ({len(out[k])})")
        for line in out[k][:80]: print(' -', line[:400])


def part_two():
    import yaml, glob, collections, os, re
    os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
    B = {}
    for p in glob.glob('books/**/*.yaml', recursive=True):
        if 'briefs' in p.split(os.sep): continue
        d = yaml.safe_load(open(p, encoding='utf-8')); d['_dir'] = p.split(os.sep)[1]; d['_raw'] = open(p, encoding='utf-8').read()
        B[d['id']] = d
    LORE_DIRS = {'vestibule', 'keepers-quarters', 'flett-shelves', 'returns', 'keepers-bedroom', 'ash-stack', 'lead-stack', 'loop-stack', 'lodestone-stack'}

    def work(d):
        s = d.get('set'); return s['id'] if isinstance(s, dict) and s.get('id') else d['id']

    def shown(d):
        """Player-visible strings."""
        for k in ('title', 'text', 'damaged_text', 'still'):
            v = d.get(k)
            if isinstance(v, str): yield k, v
        for m in d.get('marginalia') or []:
            if isinstance(m, dict): yield 'marginalia', str(m.get('text', ''))
        for v in d.get('variants') or []:
            if isinstance(v, dict):
                for kk in ('text', 'to', 'from'):
                    if isinstance(v.get(kk), str): yield 'variant', v[kk]
        ph = d.get('physical') or {}
        for k in ('cover',):
            if ph.get(k): yield k, ph[k]
        if isinstance(d.get('author'), str): yield 'author', d['author']
        dt = d.get('date') or {}
        if isinstance(dt, dict) and isinstance(dt.get('display'), str): yield 'date', dt['display']

    out = collections.defaultdict(list)

    # keeper names in ordinary books (a lore leak unless the book is a keeper's own or carries their marginalia)
    KEEPERS = ['Flett', 'Tull', 'Quist', 'Jaladri', 'Mekhitar', 'Theodosia', 'Iuty', 'Wen Shuyi', 'Yusuf ibn Haddad', 'Hannelore', 'Erasmus']
    for d in B.values():
        if d['_dir'] in LORE_DIRS or d['_dir'] == 'own-timeline-wing': continue
        hands = {str(m.get('hand')) for m in d.get('marginalia') or [] if isinstance(m, dict)}
        for k, v in shown(d):
            for n in KEEPERS:
                if re.search(r'\b' + re.escape(n) + r'\b', v):
                    out['keeper-name-outside-lore'].append(f"{d['_dir']}/{d['id']} [{k}] {n} (hands {sorted(hands)}) :: {v[max(0, v.find(n)-50):v.find(n)+60]!s}".replace('\n', ' '))

    # house numbers in ordinary books' shown text
    HN = re.compile(r'(?<![\d,.])(412|3,427|3427|206|9,611|9611|10,405|10405)(?![\d,])')
    for d in B.values():
        if d['_dir'] in LORE_DIRS or d['_dir'] == 'own-timeline-wing': continue
        for k, v in shown(d):
            for m in HN.finditer(v):
                out['house-number'].append(f"{d['_dir']}/{d['id']} [{k}] {m.group(1)} :: {v[max(0, m.start()-50):m.end()+40]}".replace('\n', ' '))

    # call numbers: (stratum, class, division, mark) shared by different works
    cn = collections.defaultdict(set)
    for d in B.values():
        if d.get('mark'): cn[(d.get('stratum'), d.get('class'), d.get('division'), d.get('mark'))].add(work(d))
    for k, ws in cn.items():
        if len(ws) > 1: out['call-number-shared'].append(f"{k}: {sorted(ws)}")

    # proofreading
    PR = [
        ('mojibake', re.compile(r'Ã.|â€|Â |\ufffd')),
        ('doubled word', re.compile(r'\b(\w{2,})\s+\1\b', re.I)),
        ('double space', re.compile(r'[^\s]  +[^\s]')),
        ('space before punct', re.compile(r'\w [,;:.!?](?!\.)')),
        ('straight quote', re.compile(r"(?<!\w)'(?=\w)|\w'(?!\w)|\"")),
        ('double punct', re.compile(r'(?<!\.)\.\.(?!\.)|,,|;;|\?\.|!\.|,\.|\.,')),
        ('lowercase after stop', re.compile(r'[a-z]{2}\. [a-z]{3,}')),
        ('unbalanced asterisk', None),
        ('unbalanced paren', None),
        ('curly mismatch', None),
    ]
    ALLOW_DOUBLE = {'that', 'had', 'is', 'long', 'very', 'far', 'round', 'tick', 'no', 'ha', 'so', 'knock', 'go', 'come', 'bang', 'tap', 'away', 'on', 'again', 'more', 'over', 'hush', 'yes', 'well', 'down', 'up', 'sh', 'ho', 'la', 'do', 'pull', 'step', 'out', 'drip', 'never', 'little', 'slowly', 'one', 'two', 'and', 'oh', 'ding', 'ah', 'tut', 'now', 'mm', 'hm', 'bo', 'cuckoo', 'pa', 'ma'}
    for d in B.values():
        for k, v in shown(d):
            if d['_dir'] == 'own-timeline-wing' and k in ('text',): continue   # verbatim public-domain text
            for name, rx in PR:
                if rx is None: continue
                for m in rx.finditer(v):
                    if name == 'doubled word' and m.group(1).lower() in ALLOW_DOUBLE: continue
                    if name == 'lowercase after stop' and re.search(r'\b(e\.g|i\.e|etc|vs|viz|cf|ca|no|vol|pp|ff|ed|tr|fl|d|b|c|st|mr|mrs|dr)\. [a-z]', v[max(0, m.start()-4):m.end()], re.I): continue
                    out['proof:' + name].append(f"{d['_dir']}/{d['id']} [{k}] :: {v[max(0, m.start()-40):m.end()+40]!r}")
            if v.count('*') % 2: out['proof:unbalanced asterisk'].append(f"{d['_dir']}/{d['id']} [{k}]")
            if v.count('(') != v.count(')'): out['proof:unbalanced paren'].append(f"{d['_dir']}/{d['id']} [{k}] ({v.count('(')} vs {v.count(')')})")
            if v.count('“') != v.count('”'): out['proof:curly mismatch'].append(f"{d['_dir']}/{d['id']} [{k}] “{v.count('“')} ”{v.count('”')}")

    for k in sorted(out):
        print(f"\n## {k} ({len(out[k])})")
        for line in out[k][:60]: print(' -', line[:330])


if __name__ == '__main__':
    part_one()
    part_two()
