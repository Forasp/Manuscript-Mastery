"""Whole-bookcase sidecar post-pass, re-run after any re-fit (the fit writes back_finished = None).

- back_finished: from art/layouts/back_finished.json ({design: true/false}), judged on the back renders
  (render_whole_bookcase.py <Name> <out.png> --empty --back). true = the back reads as finished furniture
  (panelled, carved or textured to match), so a wall-run end or single case can show it; false = plain slab or
  broken/untextured.
- carcass_depth: deepest shelf row + the back panel (0.012), capped at the bounding-box depth; filled in for
  sidecars fitted before the fit wrote it.

Usage: python -I art/tools/set_back_finished.py [bookcases dir] [verdicts json]
"""
import glob, json, os, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
d = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'art', 'layouts', 'bookcases')
vp = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, 'art', 'layouts', 'back_finished.json')
verdicts = json.load(open(vp, encoding='utf-8')) if os.path.exists(vp) else {}
n = missing = 0
for p in sorted(glob.glob(os.path.join(d, '*.json'))):
    s = json.load(open(p, encoding='utf-8'))
    if 'carcass_depth' not in s:
        rd = [r['depth'] for r in s.get('rows', []) if r.get('depth')]
        s['carcass_depth'] = round(min(max(rd) + 0.012, s['depth']), 3) if rd else s['depth']
    base = os.path.basename(p)[:-5].replace('_Oversize', '').replace('_Scrolls', '')
    if base in verdicts:
        s['back_finished'] = bool(verdicts[base])
    else:
        missing += 1
    with open(p, 'wb') as f:
        f.write(json.dumps(s, indent=1).encode('utf-8'))
    n += 1
print(n, 'sidecars;', missing, 'without a back verdict')
