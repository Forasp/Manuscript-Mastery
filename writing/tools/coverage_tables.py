#!/usr/bin/env python3
"""Regenerate the *Hint coverage* tables in writing/rooms.md from
writing/facts.yaml and the books' `teaches:` fields (GDD §4.12).

Usage:  python writing/tools/coverage_tables.py

Add a room to ROOMS once its books exist: (room id, the text that begins
the section after it in rooms.md, or None for the last section).
Re-running replaces the old tables.
"""
import glob
import os
import re
from pathlib import Path

import yaml

os.chdir(Path(__file__).resolve().parent.parent)

ROOMS = [
    ("vestibule", "### 2. The Reading Room"),
    ("reading-room", "### 3. The Bindery"),
    ("bindery", "---\n\n## Act I, continued"),
    ("long-stair", "### 5. The Map Gallery"),
    ("map-gallery", "### 6. The Chandlery"),
    ("chandlery", "### 7. The Scriptorium"),
    ("scriptorium", "### 8. The Chronicle Stacks"),
    ("chronicle-stacks", "## Act II: The Keeper"),
    ("orrery", "### 10. The Still Room"),
    ("still-room", "### 11. The Cipher Cabinet"),
    ("cipher-cabinet", "### 12. The Dream Gallery"),
    ("dream-gallery", "### 13. The Memory Theatre"),
    ("memory-theatre", "### 14. The Counting House"),
    ("counting-house", "### 15. The Hearth Hall"),
    ("hearth-hall", "## Act III: The Turning"),
    ("lens-room", "### 17. The Automaton Workshop"),
    ("automaton-workshop", "### 18. The Chapel of Rites"),
    ("chapel-of-rites", "### 19. The Music Room"),
    ("music-room", "### 20. The Little Theatre"),
    ("little-theatre", "### 21. The Catalogue Hall"),
    ("catalogue-hall", "### 22. The Keepers' Study"),
    ("keepers-quarters", "## Act IV: The Last Page"),
    ("flett-shelves", "### 31. Your timeline's wing"),
    ("cellar-archive", "### 24. The Tablet Vault"),
    ("tablet-vault", "### 25. The Ash Stack"),
    ("ash-stack", "### 26. The Lead Stack"),
    ("lead-stack", "### 27. The Loop Stack"),
    ("loop-stack", "### 29. The Lodestone Stack"),
    ("lodestone-stack", "### 30. Flett's shelves"),
    ("keepers-bedroom", "### 28. The Returns"),
    ("returns", None),  # the last section in the file: its table goes at the end
]

facts = yaml.safe_load(open("facts.yaml", encoding="utf-8"))["facts"]
teach = {}
for p in glob.glob("books/*/*.yaml"):
    b = yaml.safe_load(open(p, encoding="utf-8"))
    for t in b.get("teaches") or []:
        teach.setdefault(t, []).append((b["id"], b["room"]))


def table(room):
    rows = []
    for f in facts:
        if f["needed_in"] != room:
            continue
        who = ", ".join(
            f"`{i}`" + ("" if r == room else f" ({r})")
            for i, r in teach.get(f["id"], [])
            if i not in (f.get("not_from") or [])
        )
        serves = ", ".join(f"`{s}`" if "." in s else s for s in f["serves"])
        rows.append(f"| `{f['id']}` | {serves} | {who or '**none**'} |")
    return (
        "**Hint coverage** (generated from facts.yaml and the books' `teaches`; "
        "facts first needed here):\n\n| Fact | Serves | Taught by |\n|---|---|---|\n"
        + "\n".join(rows)
        + "\n"
    )


s = open("rooms.md", encoding="utf-8").read()
s = re.sub(r"\*\*Hint coverage\*\* \(generated.*?\n\n(\|.*\n)+\n", "", s)
for room, nxt in ROOMS:
    i = s.index(nxt) if nxt else len(s)
    s = s[:i] + table(room) + "\n" + s[i:]
open("rooms.md", "w", encoding="utf-8", newline="\n").write(s)
print("rooms.md coverage tables regenerated")
