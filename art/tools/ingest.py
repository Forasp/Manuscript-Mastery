#!/usr/bin/env python3
"""Save one ElevenLabs generation into the repo and record it in the ledger.

    ingest.py <dest> <url> <credits> "<what>" [--flow F] [--generation G]

dest ends in .png (kept lossless: texture sources for texture_tool.py) or
.jpg (q93: concept art, prop paintings). Every call appends to
art/books/cover_art/ledger.json, the one credit ledger for the project
(`cover_art.py ledger` sums it). Cover art for books uses cover_art.py
ingest instead, which also updates the cover manifest.
"""
import argparse
import datetime
import io
import json
import os
import urllib.request

from PIL import Image

ART = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPO = os.path.dirname(ART)
LEDGER = os.path.join(ART, 'books', 'cover_art', 'ledger.json')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('dest'); ap.add_argument('url'); ap.add_argument('credits', type=float); ap.add_argument('what')
    ap.add_argument('--flow'); ap.add_argument('--generation'); ap.add_argument('--model', default='gpt-image-2.5-sunburst')
    a = ap.parse_args()
    dest = a.dest if os.path.isabs(a.dest) else os.path.join(REPO, a.dest)
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    im = Image.open(io.BytesIO(urllib.request.urlopen(a.url, timeout=120).read())).convert('RGB')
    if dest.lower().endswith('.png'):
        im.save(dest, optimize=True)
    else:
        im.save(dest, quality=93, optimize=True)
    led = json.load(open(LEDGER, encoding='utf-8')) if os.path.exists(LEDGER) else []
    led.append({'date': datetime.date.today().isoformat(), 'what': a.what, 'model': a.model, 'credits': a.credits,
                'flow': a.flow, 'generation': a.generation, 'file': os.path.relpath(dest, REPO).replace('\\', '/')})
    json.dump(led, open(LEDGER, 'w', encoding='utf-8'), indent=2)
    print('saved', os.path.relpath(dest, REPO), im.size)


if __name__ == '__main__':
    main()
