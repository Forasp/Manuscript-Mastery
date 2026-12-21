#!/usr/bin/env python3
"""Cut every book into volumes (writing/volumes.md, the design rulings of 2026-11-26).

A work is one book file, or one `set` of book files. Its text is cut into
volumes of one or two paragraphs (design ruling, 2026-11-28: "one or two paragraphs per
volume, split at natural breaks"): a page is one paragraph (SCHEMA.md's count),
and a volume is one paragraph, except that a paragraph of fewer than MIN_SENTENCES
(3) sentences takes the next one with it (a heading counts none, so it always rides
with what follows; a verse or list line counts as a sentence). A short tail joins
the volume before it. Facts, clues and puzzles land in the volume their passage falls in
(the book's optional `teaches_at` / `clues_at` / `puzzles_at` maps, paragraph
numbers, 1-based); absent, they land in the book's first volume. Marginalia go
by `after_paragraph`. A book with `whole: true` is never cut: one volume, all its
paragraphs (a puzzle counts it at one named home).

Writes (generated, do not hand-edit):
  writing/works/<room>.yaml   the works index per room (art reads it for bindings)
  writing/works/volumes.json  every volume, for game core's import

Usage:  python writing/tools/split_volumes.py [--check] [--index]
  --check  writes nothing; exits 1 if the generated files are out of date
  --index  only the book files in git's index (stage what you mean to commit first)
"""
import json
import re
import sys
from collections import OrderedDict
from pathlib import Path

import yaml

WRITING = Path(__file__).resolve().parent.parent
BOOKS, WORKS = WRITING / "books", WRITING / "works"
MIN_SENTENCES = 3
ROMAN = [(1000, "M"), (900, "CM"), (500, "D"), (400, "CD"), (100, "C"), (90, "XC"),
         (50, "L"), (40, "XL"), (10, "X"), (9, "IX"), (5, "V"), (4, "IV"), (1, "I")]
SENT = re.compile(r"[.!?\u2026]+[\"'\u2019\u201d)*_\]]*(?=\s|$)")


def roman(n):
    out = ""
    for v, s in ROMAN:
        while n >= v:
            out += s
            n -= v
    return out


def paragraphs(s):
    return [p for p in re.split(r"\n\s*\n", (s or "").strip()) if p.strip() and p.strip() != "---"]


# A PARAGRAPH'S SENTENCES (a volume may begin or end inside a paragraph, at a sentence's end: Reaction Mass's books, cut by an
# editor's ear, the author 2026-12-21). The same rule is tools/import_writing.py's sentences(): keep the two alike
_SENT_END = re.compile(r'[.!?\u2026]["\u201d\u2019\')*_]*\s+(?=["\u201c\u2018\'(*_]?[A-Z0-9])')


def sentences(par):
    out, start = [], 0
    for m in _SENT_END.finditer(par):
        if re.search(r'\b(?:Mr|Mrs|Ms|Dr|St|Sgt|Lt|Capt|Col|Gen|Prof|vs|etc|e\.g|i\.e|No)\.$', par[start:m.start() + 1]):
            continue                                   # (an abbreviation's stop ends no sentence)
        out.append(par[start:m.end()].rstrip())
        start = m.end()
    out.append(par[start:].strip())
    return [s for s in out if s]


def starts_of(b):
    """volume_starts as (paragraph, sentence): 12 is (12, 1); "12.3" is paragraph 12 from its third sentence."""
    out = []
    for x in b["volume_starts"]:
        p, _, s = str(x).partition(".")
        out.append((int(p), int(s or 1)))
    return out


def book_text(b):
    parts = [b.get("text") or ""]
    for ch in b.get("chapters") or []:
        parts.append(f"# {ch.get('title', '')}\n\n{ch.get('text', '')}")
    return "\n\n".join(p for p in parts if p.strip())


def sentences(p):
    """Sentences in a paragraph: a heading counts none; a verse or list line counts as one."""
    t = p.strip()
    if t.startswith("#"):
        return 0
    lines = [l for l in t.split("\n") if l.strip()]
    n = len(SENT.findall(t))
    if len(lines) > 1:
        n = max(n, len(lines))
    return max(n, 1)


def cut(pars):
    """Paragraph ranges (1-based, inclusive): one paragraph a volume, a short one taking the next."""
    if not pars:
        return [(1, 0)]
    ranges, start, s = [], 1, 0
    for i, p in enumerate(pars, 1):
        s += sentences(p)
        if s >= MIN_SENTENCES:
            ranges.append((start, i))
            start, s = i + 1, 0
    if start <= len(pars):                      # a short tail joins the volume before it
        if ranges:
            ranges[-1] = (ranges[-1][0], len(pars))
        else:
            ranges.append((1, len(pars)))
    return ranges


def label(n, stratum):
    return roman(n) if stratum in (0, 1, None) else str(n)


def land(book, key, ranges):
    """Which volume (index into ranges) each id of book[key] lands in."""
    at = book.get(f"{key}_at") or {}
    out = {}
    for x in book.get(key) or []:
        p = at.get(x)
        i = 0
        if isinstance(p, int):
            i = next((k for k, (a, z) in enumerate(ranges) if a <= p <= z), len(ranges) - 1)
        out.setdefault(i, []).append(x)
    return out


def indexed():
    """Book files in git's index (tracked or staged): lets a commit's works/ leave out drafts in progress."""
    import subprocess
    out = subprocess.run(["git", "ls-files", "--cached", "--", "books"], cwd=WRITING, capture_output=True, text=True).stdout
    return {(WRITING / l).resolve() for l in out.splitlines() if l.endswith(".yaml")}


def build(only=None):
    books = []
    for p in sorted(BOOKS.glob("*/*.yaml")):
        if only is not None and p.resolve() not in only:
            continue
        b = yaml.safe_load(p.read_text(encoding="utf-8")) or {}
        if isinstance(b, dict) and b.get("kind", "book") == "book" and b.get("id"):
            books.append(b)
    works = OrderedDict()                      # (room, work id) -> list of books in order
    for b in books:
        s = b.get("set")
        wid = s["id"] if s else b["id"]
        works.setdefault((b["room"], wid), []).append(b)
    rooms, volumes = OrderedDict(), []
    for (room, wid), members in works.items():
        members.sort(key=lambda b: (b.get("set") or {}).get("index", 0))
        first = members[0]
        s = first.get("set")
        title = (s or {}).get("title") or (first["title"] if not s else common_title(members))
        entry = OrderedDict(id=wid, title=title, author=first.get("author", ""),
                            call=OrderedDict(stratum=first.get("stratum"), **{"class": first.get("class")},
                                             division=first.get("division"), mark=first.get("mark"),
                                             form=first.get("form", "")),
                            books=[b["id"] for b in members],
                            binding_note=(first.get("physical") or {}).get("binding", ""),
                            colour=(first.get("physical") or {}).get("colour", ""))
        if s:
            entry["of"] = s.get("of")
        if first.get("rewrite_of"):
            entry["rewrite_of"] = first["rewrite_of"]   # a retelling: another side, or another outcome (design ruling; art's edition look)
        n_vol = 0
        counted = {}                                    # numbered_as: (title, numeral) -> the volumes counted so far
        for b in members:
            pars = paragraphs(book_text(b))
            ranges = [(1, len(pars))] if b.get("whole") else cut(pars)   # `whole`: a puzzle counts it at one home
            sents = [None] * len(ranges)                # a volume begun or ended inside a paragraph: [its first sentence, its last (0: all)]
            if b.get("volume_starts"):                  # the volumes as the book file sets them: where each begins
                st = starts_of(b)
                ranges, sents = [], []
                for k, (p, s) in enumerate(st):
                    if k + 1 < len(st):
                        np_, ns = st[k + 1]
                        z, e = (np_, ns - 1) if ns > 1 else (np_ - 1, 0)
                    else:
                        z, e = len(pars), 0
                    ranges.append((p, z))
                    sents.append([s, e] if (s, e) != (1, 0) else None)
            if b.get("unwritten"):                      # not yet written: N volumes of no text (shown as shifting symbols)
                ranges = [(1, 0)] * int(b["unwritten"])
            t, c, z = land(b, "teaches", ranges), land(b, "clues", ranges), land(b, "puzzles", ranges)
            marg = {}
            for k, m in enumerate(b.get("marginalia") or []):
                p = m.get("after_paragraph", 0) or 0
                i = next((j for j, (a, zz) in enumerate(ranges) if a <= max(p, 1) <= zz), len(ranges) - 1)
                marg.setdefault(i, []).append(k)
            st = b.get("stratum")
            bs = b.get("set") or {}
            in_set = (bs.get("of") or 1) > 1
            for i, (a, zz) in enumerate(ranges):
                n_vol += 1
                single = len(ranges) == 1
                vid = b["id"] if single else f"{b['id']}.v{i + 1}"
                as_ = b.get("numbered_as")
                if as_:
                    # counted by its chapter, whatever number of files the chapter came in (2026-12-22: chapter II's
                    # books read IV.x, V.x and VI.x, the files' own count)
                    k = (as_["title"], str(as_["numeral"]))
                    counted[k] = counted.get(k, 0) + 1
                    num = f"{k[1]}.{counted[k]}"
                    vtitle, short = f"{k[0]}, {num}", k[0]
                elif in_set:
                    # a set member: "<work title>, <set index>" or, cut, "<work title>, <set index>.<part>"
                    num = label(bs.get("index", 1), st) + ("" if single else f".{i + 1}")
                    vtitle, short = f"{title}, {num}", title
                else:
                    num = "" if single else label(i + 1, st)
                    vtitle, short = (b["title"] if single else f"{b['title']}, {num}"), b["title"]
                v = OrderedDict(id=vid, work=wid, book=b["id"], room=room, title=vtitle, title_short=short,
                                part=i + 1, parts=len(ranges),
                                index=(b.get("set") or {}).get("index", 1), of=(b.get("set") or {}).get("of", 1),
                                paragraphs=[a, zz], pages=max(zz - a + 1, 0),
                                numeral=num or label(1, st))
                if b.get("unwritten"):
                    v["unwritten"] = True
                if not b.get("unwritten") and sents[i]:
                    v["sentences"] = sents[i]
                for key, d in (("teaches", t), ("clues", c), ("puzzles", z), ("marginalia", marg)):
                    if d.get(i):
                        v[key] = d[i]
                volumes.append(v)
        entry["volumes"] = n_vol
        rooms.setdefault(room, []).append(entry)
    return rooms, volumes


PART = re.compile(r"[,:;]?\s*(?:Part|Book|Volume|Vol\.|Canto|No\.)\s+[IVXLC\d]+\.?$", re.I)


def common_title(members):
    titles = [PART.sub("", m["title"]).strip() for m in members]
    pre = titles[0]
    for t in titles[1:]:
        while not t.startswith(pre):
            pre = pre[:-1]
    if pre not in titles and not (len(pre) < len(titles[0]) and not titles[0][len(pre)].isalnum()
                                  and not pre[-1:].isalnum()):
        # the shared prefix stops mid-phrase ("Register of Keepers, Volume the"): cut back to the
        # last comma, else to the last whole word
        cut_at = pre.rfind(",")
        pre = pre[:cut_at] if cut_at > 0 else pre[:pre.rfind(" ")] if " " in pre else pre
    pre = pre.rstrip(" ,:–—-")
    pre = re.sub(r"[\s,:;–—-]+(?:the|of|a|an|and|on|in|to)$", "", pre)   # a dangling small word
    return pre.rstrip(" ,:–—-") or titles[0]


def dump(rooms, volumes):
    out = {}
    for room, works in rooms.items():
        doc = OrderedDict(schema=2, room=room,
                          _doc="GENERATED by writing/tools/split_volumes.py from writing/books/ (volumes.md). Do not hand-edit.",
                          works=[dict(w) for w in works])
        out[WORKS / f"{room}.yaml"] = yaml.safe_dump(json.loads(json.dumps(doc)), allow_unicode=True,
                                                     sort_keys=False, width=100)
    out[WORKS / "volumes.json"] = json.dumps(
        {"_doc": "GENERATED by writing/tools/split_volumes.py (volumes.md): one entry per volume",
         "cut": {"paragraphs_per_volume": "1-2", "min_sentences": MIN_SENTENCES}, "volumes": volumes}, ensure_ascii=False, indent=1) + "\n"
    # the per-room count table in volumes.md, between its markers
    vm = WRITING / "volumes.md"
    text = vm.read_text(encoding="utf-8")
    a, z = "<!-- volume-table -->", "<!-- /volume-table -->"
    if a in text and z in text:
        out[vm] = text[:text.index(a) + len(a)] + "\n" + volume_table(rooms) + text[text.index(z):]
    return out


ORDER = None


def volume_table(rooms):
    """Markdown: room, works, volumes, and where it stands against the director's ranges (40–60 works, 200–1000 volumes)."""
    try:
        idx = yaml.safe_load(re.search(r"## Room index.*?```yaml\n(.*?)```",
                                       (WRITING / "rooms.md").read_text(encoding="utf-8"), re.S).group(1))["rooms"]
        order = {r["id"]: r["n"] for r in idx}
    except Exception:
        order = {}
    lines = ["| # | Room | Works | Volumes | Against the ruling |", "|---|---|---|---|---|"]
    for room in sorted(rooms, key=lambda r: (order.get(r, 99), r)):
        w, v = len(rooms[room]), sum(x["volumes"] for x in rooms[room])
        note = []
        if not 40 <= w <= 60:
            note.append(f"works {'under' if w < 40 else 'over'} 40–60")
        lo, hi = (150, 190) if room == "vestibule" else (200, 1000)   # the teaching room (design ruling, 2026-11-27)
        if not lo <= v <= hi:
            note.append(f"volumes {'under' if v < lo else 'over'} {lo}–{hi}")
        lines.append(f"| {order.get(room, '')} | {room} | {w} | {v} | {'; '.join(note) or 'in range'} |")
    tw = sum(len(x) for x in rooms.values())
    tv = sum(sum(x['volumes'] for x in ws) for ws in rooms.values())
    lines.append(f"| | **total** | **{tw}** | **{tv}** | |")
    return "\n".join(lines) + "\n"


def main(argv):
    if "-h" in argv or "--help" in argv:
        print(__doc__)
        return 0
    unknown = [x for x in argv if x not in ("--check", "--index")]
    if unknown:
        print("unknown option(s): " + " ".join(unknown))
        print(__doc__)
        return 2
    rooms, volumes = build(indexed() if "--index" in argv else None)
    files = dump(rooms, volumes)
    stale = [p for p, s in files.items() if not p.exists() or p.read_text(encoding="utf-8") != s]
    if "--check" in argv:
        for p in stale:
            print(f"out of date: {p.relative_to(WRITING)}")
        return 1 if stale else 0
    WORKS.mkdir(exist_ok=True)
    for p, s in files.items():
        p.write_text(s, encoding="utf-8", newline="\n")
    per = {r: sum(w["volumes"] for w in ws) for r, ws in rooms.items()}
    for r in sorted(per, key=lambda r: -per[r]):
        print(f"{r:22} {len(rooms[r]):3} works {per[r]:5} volumes")
    print(f"total: {sum(len(w) for w in rooms.values())} works, {len(volumes)} volumes")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
