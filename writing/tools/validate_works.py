#!/usr/bin/env python3
"""Check writing/works/ (volumes.md): the generated works index and volumes.json
must be up to date with writing/books/, and each library room should hold 40-60
works (design ruling, 2026-11-26). Run on its own, or from validate_books.py's full run.

Usage:  python writing/tools/validate_works.py
"""
import sys
from pathlib import Path

WRITING = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(Path(__file__).resolve().parent))
import split_volumes  # noqa: E402

# rooms that are not library rooms, or are ruled to hold almost nothing (volumes.md)
NOT_LIBRARY = {"returns", "keepers-bedroom"}


def run(files=None, rooms=None, divisions=None):
    """Returns (problem count, lines to print). The arguments are accepted for
    validate_books.py's call and unused: the works are generated from the books."""
    by_room, volumes = split_volumes.build()
    generated = split_volumes.dump(by_room, volumes)
    lines, bad = [], 0
    stale = [p for p, s in generated.items() if not p.exists() or p.read_text(encoding="utf-8") != s]
    if stale:
        bad += 1
        lines.append("works/: out of date with writing/books/ (run python writing/tools/split_volumes.py):")
        lines += [f"  - {p.relative_to(WRITING)}" for p in stale]
    known = {w["id"] for ws in by_room.values() for w in ws}
    for ws in by_room.values():
        for w in ws:
            if w.get("rewrite_of") and w["rewrite_of"] not in known:
                bad += 1
                lines.append(f"work {w['id']}: rewrite_of '{w['rewrite_of']}' is not a work")
    short = [f"{r} {len(ws)}" for r, ws in by_room.items() if r not in NOT_LIBRARY and not 40 <= len(ws) <= 60]
    if short:
        lines.append("warning: rooms outside 40–60 works (the design ruling; being written room by room): "
                     + ", ".join(short))
    lines.append(f"works: {sum(len(w) for w in by_room.values())} works, {len(volumes)} volumes, "
                 f"{len(by_room)} rooms{', up to date' if not stale else ''}")
    return bad, lines


if __name__ == "__main__":
    bad, lines = run()
    print("\n".join(lines))
    sys.exit(1 if bad else 0)
