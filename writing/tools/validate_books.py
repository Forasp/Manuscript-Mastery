#!/usr/bin/env python3
"""Validate writing/books/**/*.yaml against book.schema.json and the
cross-file rules in writing/books/SCHEMA.md.

Usage:  python writing/tools/validate_books.py [book.yaml ...]
        (no arguments = every book under writing/books/)

Needs only PyYAML. Exit code 0 = clean, 1 = errors.
"""
import json
import re
import sys
from pathlib import Path

import yaml

WRITING = Path(__file__).resolve().parent.parent
BOOKS = WRITING / "books"

# --------------------------------------------------------------------------
# A small JSON Schema subset validator (enough for book.schema.json)
# --------------------------------------------------------------------------
TYPES = {
    "object": dict, "array": list, "string": str, "boolean": bool,
    "integer": int, "number": (int, float), "null": type(None),
}


def _is_type(v, t):
    if t in ("integer", "number") and isinstance(v, bool):
        return False
    return isinstance(v, TYPES[t])


def check(schema, v, root, path="$"):
    errs = []
    if "$ref" in schema:
        name = schema["$ref"].split("/")[-1]
        return check(root["$defs"][name], v, root, path)
    if "type" in schema:
        ts = schema["type"] if isinstance(schema["type"], list) else [schema["type"]]
        if not any(_is_type(v, t) for t in ts):
            return [f"{path}: expected {'/'.join(ts)}, got {type(v).__name__}"]
    if "const" in schema and v != schema["const"]:
        errs.append(f"{path}: must be {schema['const']!r}")
    if "enum" in schema and v not in schema["enum"]:
        errs.append(f"{path}: {v!r} not in {schema['enum']}")
    if isinstance(v, str):
        if "pattern" in schema and not re.search(schema["pattern"], v):
            errs.append(f"{path}: {v!r} does not match {schema['pattern']}")
        if len(v) < schema.get("minLength", 0):
            errs.append(f"{path}: empty")
    if _is_type(v, "number"):
        if "minimum" in schema and v < schema["minimum"]:
            errs.append(f"{path}: {v} < {schema['minimum']}")
        if "maximum" in schema and v > schema["maximum"]:
            errs.append(f"{path}: {v} > {schema['maximum']}")
        if "exclusiveMinimum" in schema and v <= schema["exclusiveMinimum"]:
            errs.append(f"{path}: {v} <= {schema['exclusiveMinimum']}")
    if isinstance(v, list):
        if len(v) < schema.get("minItems", 0):
            errs.append(f"{path}: needs at least {schema['minItems']} items")
        if "maxItems" in schema and len(v) > schema["maxItems"]:
            errs.append(f"{path}: at most {schema['maxItems']} items")
        if "items" in schema:
            for i, item in enumerate(v):
                errs += check(schema["items"], item, root, f"{path}[{i}]")
    if isinstance(v, dict):
        for k in schema.get("required", []):
            if k not in v:
                errs.append(f"{path}: missing required '{k}'")
        props = schema.get("properties", {})
        for k, item in v.items():
            if k in props:
                errs += check(props[k], item, root, f"{path}.{k}")
            elif schema.get("additionalProperties") is False:
                errs.append(f"{path}: unknown field '{k}'")
    for sub in schema.get("allOf", []):
        errs += check(sub, v, root, path)
    if "anyOf" in schema and not any(not check(s, v, root, path) for s in schema["anyOf"]):
        errs.append(f"{path}: matches none of anyOf")
    if "not" in schema and not check(schema["not"], v, root, path):
        errs.append(f"{path}: matches a forbidden shape ({json.dumps(schema['not'])[:80]})")
    if "if" in schema:
        branch = "then" if not check(schema["if"], v, root, path) else "else"
        if branch in schema:
            errs += check(schema[branch], v, root, path)
    return errs


# --------------------------------------------------------------------------
# Reference data parsed from the writing docs
# --------------------------------------------------------------------------
def load_rooms():
    text = (WRITING / "rooms.md").read_text(encoding="utf-8")
    m = re.search(r"## Room index.*?```yaml\n(.*?)```", text, re.S)
    rooms = {}
    for r in yaml.safe_load(m.group(1))["rooms"]:
        ranges = []
        for h in r.get("holds", []):
            a, b = h.split("-")
            ca, da = a.split(".")
            cb, db = b.split(".")
            ranges.append(((int(ca), int(da)), (int(cb), int(db))))
        # a room open from the start is reachable at once, whatever its index number
        rooms[r["id"]] = {"n": 1 if r.get("from_start") else r["n"], "ranges": ranges, "strata": r.get("strata", []),
                          "special_for": r.get("special_storage_for", [])}
    # rooms game core defines in its own room data (e.g. keepers-bedroom, GDD 4.15)
    # rather than in rooms.md's index: they hold nothing in the Order and are
    # treated as open from the start (rooms.md says so for each one)
    import json
    for jp in sorted((WRITING.parent / "project" / "data" / "rooms").glob("*.json")):
        try:
            data = json.loads(jp.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            continue
        for r in data.get("rooms", []) or []:
            if isinstance(r, dict) and r.get("id") and r["id"] not in rooms:
                rooms[r["id"]] = {"n": 1, "ranges": [], "strata": [], "special_for": []}
    return rooms, text


def load_divisions():
    text = (WRITING / "keepers-order.md").read_text(encoding="utf-8")
    return {(int(c), int(d)) for c, d in re.findall(r"^\| (\d)\.(\d\d) \|", text, re.M)}


def load_clues():
    text = (WRITING / "bible" / "clue-plan.md").read_text(encoding="utf-8")
    return set(re.findall(r"^\| (C-\d\d) \|", text, re.M))


def load_facts():
    data = yaml.safe_load((WRITING / "facts.yaml").read_text(encoding="utf-8"))
    return {f["id"]: f for f in data["facts"]}


def load_hands():
    text = (WRITING / "bible" / "glossary.md").read_text(encoding="utf-8")
    sec = text.split("## Hands", 1)[1].split("\n## ", 1)[0]
    return set(re.findall(r"^\| `([a-z0-9-]+)` \|", sec, re.M))


# --------------------------------------------------------------------------
# Text helpers
# --------------------------------------------------------------------------
TOKEN = re.compile(r"\{(cut|illegible|lore|Lore|pamor|Pamor|pinned)\}")
BAD_TOKEN = re.compile(r"\{(?!cut\}|illegible\}|lore\}|Lore\}|pamor\}|Pamor\}|pinned\})[^}]*\}")


def words(s):
    s = re.sub(r"^\s*(#+|>|---)\s*", " ", s, flags=re.M)
    s = re.sub(r"[*~]", "", s)
    return len(re.findall(r"[\w’'{}-]+", s))


def paragraphs(s):
    return [p for p in re.split(r"\n\s*\n", s.strip()) if p.strip() and p.strip() != "---"]


PRONOUN = re.compile(r"\b(he|she|his|her|him|hers|himself|herself)\b", re.I)
# phrases near Flett whose pronoun is someone else's (Tull's, in Register X's notes)
PRONOUN_OK = re.compile(r"entered by his successor", re.I)
ISB = re.compile(r"Flett|M\.F\.|\bMorgan\b")


# --------------------------------------------------------------------------
WARNINGS = []


def normalise_legacy(b, path):
    """Accept schema-1 files during the migration, with a warning."""
    if b.get("schema") == 1:
        WARNINGS.append(f"{path.name}: schema 1 -> treat as 2 (bump it)")
        b["schema"] = 2
    for e in b.get("effects", []) or []:
        if isinstance(e, dict) and e.get("id") == "teaches":
            WARNINGS.append(f"{path.name}: effect id 'teaches' -> 'grants' (rename it)")
            e["id"] = "grants"


def validate(path, schema, rooms, rooms_text, divisions, clues, hands, facts, seen):
    errs = []
    try:
        b = yaml.safe_load(path.read_text(encoding="utf-8"))
    except yaml.YAMLError as e:
        return [f"YAML error: {e}"]
    if not isinstance(b, dict):
        return ["not a YAML mapping"]
    normalise_legacy(b, path)
    errs += check(schema, b, schema)
    bid = b.get("id", "")
    if bid != path.stem:
        errs.append(f"id '{bid}' != file name '{path.stem}'")
    if bid in seen:
        errs.append(f"duplicate id (also {seen[bid]})")
    seen[bid] = path
    room = b.get("room")
    if room not in rooms:
        errs.append(f"room '{room}' not in rooms.md")
    elif path.parent.name != room:
        errs.append(f"file is in books/{path.parent.name}/ but room is '{room}'")
    if b.get("kind") == "book" and room in rooms:
        st, c, d = b.get("stratum"), b.get("class"), b.get("division")
        r = rooms[room]
        if st == 4:
            if r["strata"] != [4]:
                errs.append("stratum IV books must have a Closed Stack room")
        else:
            if isinstance(c, int) and isinstance(d, int):
                if (c, d) not in divisions:
                    errs.append(f"division {c}.{d:02} not in keepers-order.md")

                def room_holds(rr):
                    return st in rr["strata"] and any(lo <= (c, d) <= hi for lo, hi in rr["ranges"])
                # the game's layout rule (room_keeps, src/logic/keepers_order.cpp): the
                # home room keeps the call if its own holds take it (class, division,
                # stratum), or if it is form s/t and a room this one is special storage
                # for holds it, with that room's strata
                served = [rooms[x] for x in r["special_for"] if x in rooms]
                if not (room_holds(r) or (b.get("form") in ("s", "t")
                                          and any(room_holds(x) for x in served))):
                    if not served and st not in r["strata"]:
                        errs.append(f"stratum {st} has no bay in {room}")
                    else:
                        errs.append(f"{c}.{d:02} (stratum {st}) is outside {room}'s ranges"
                                    + (" and the rooms it serves" if served else ""))
            elif st not in r["strata"]:
                errs.append(f"stratum {st} has no bay in {room}")
                # special storage (keepers-order rule 2) takes only forms s and t
                if r["special_for"] and b.get("form") not in ("s", "t"):
                    errs.append(f"{room} is special storage: only forms s and t shelve here")
    for cl in b.get("clues", []) or []:
        if cl not in clues:
            errs.append(f"clue {cl} not in clue-plan.md")
    for t in b.get("teaches", []) or []:
        if t not in facts:
            errs.append(f"teaches {t} not in facts.yaml")
    for p in b.get("puzzles", []) or []:
        if f"`{p}`" not in rooms_text:
            errs.append(f"puzzle {p} not in rooms.md")
    if b.get("found_in") and b["found_in"] not in rooms:
        errs.append(f"found_in '{b['found_in']}' not in rooms.md")

    # text, length, markup
    length = b.get("length")
    bodies = []
    if length == "tome":
        chs = b.get("chapters") or []
        total = 0
        for i, ch in enumerate(chs, 1):
            n = words(ch.get("text", ""))
            total += n
            bodies.append(ch.get("text", ""))
            if n > 900:
                errs.append(f"chapter {i}: {n} words > 900")
        if chs and not 1000 <= total <= 4000:
            errs.append(f"tome: {total} words, want 1000-4000")
    elif isinstance(b.get("text"), str):
        n = words(b["text"])
        bodies.append(b["text"])
        cap = 180 if b.get("kind") == "document" else 150
        if length == "fragment" and n > cap:
            errs.append(f"fragment: {n} words > {cap}")
        if length == "excerpt" and not 300 <= n <= 2400:   # 800 until the director's "lengthen works" (2026-11-28)
            errs.append(f"excerpt: {n} words, want 300-2400")
    if b.get("damaged_text"):
        bodies.append(b["damaged_text"])
    for m in b.get("marginalia", []) or []:
        if m.get("hand") not in hands:
            errs.append(f"marginalia hand '{m.get('hand')}' not in glossary")
        if words(m.get("text", "")) > 60:
            errs.append("a marginal note is over 60 words")
        bodies.append(m.get("text", ""))
        src = b.get("text") or ""
        if length == "tome" and m.get("chapter"):
            chs = b.get("chapters") or []
            if m["chapter"] <= len(chs):
                src = chs[m["chapter"] - 1].get("text", "")
        if src and m.get("after_paragraph", 0) > len(paragraphs(src)):
            errs.append(f"marginalia after_paragraph {m.get('after_paragraph')} > {len(paragraphs(src))} paragraphs")
    if b.get("still") and (b.get("stratum") != 3 or b.get("variants")):
        errs.append("still: true is for Stratum III books without variants")
    for v in b.get("variants", []) or []:
        if b.get("stratum") != 3:
            errs.append("variants are for Stratum III books only")
        if isinstance(b.get("text"), str) and v.get("paragraph", 0) > len(paragraphs(b["text"])):
            errs.append(f"variant paragraph {v.get('paragraph')} out of range")
        bodies.append(v.get("text", ""))
    for body in bodies + [b.get("title", ""), b.get("spine", "") or ""]:
        for t in BAD_TOKEN.findall(body):
            errs.append(f"unknown token {{{t}}}")
    # the Wheel's rules: no pronouns near Flett; green notes never mention Flett
    for body in bodies + [b.get("notes", "") or ""]:
        for m in ISB.finditer(body):
            win = body[max(0, m.start() - 40): m.end() + 40]
            win = win.split(" ", 1)[-1].rsplit(" ", 1)[0]  # drop partial words at the edges
            if PRONOUN.search(PRONOUN_OK.sub("", win)):
                WARNINGS.append(f"{path.name}: gendered pronoun near Flett: …{win.strip()[:70]}…")
    for mg in b.get("marginalia", []) or []:
        if mg.get("hand") == "green" and ISB.search(mg.get("text", "")):
            errs.append("a green note mentions Flett (the green hand never does)")
        for cl in mg.get("clues", []) or []:
            if cl not in clues:
                errs.append(f"marginalia clue {cl} not in clue-plan.md")
    s = b.get("set")
    if s and s["index"] > s["of"]:
        errs.append("set.index > set.of")
    return errs


def main(argv):
    schema = json.loads((BOOKS / "book.schema.json").read_text(encoding="utf-8"))
    rooms, rooms_text = load_rooms()
    divisions, clues, hands = load_divisions(), load_clues(), load_hands()
    facts = load_facts()
    full_run = not argv
    files = [Path(a) for a in argv] if argv else sorted(BOOKS.glob("*/*.yaml"))
    seen, bad, sets, taught, places = {}, 0, {}, {}, []
    for f in files:
        errs = validate(f, schema, rooms, rooms_text, divisions, clues, hands, facts, seen)
        try:
            b = yaml.safe_load(f.read_text(encoding="utf-8")) or {}
            if isinstance(b, dict) and b.get("set"):
                sets.setdefault(b["set"]["id"], []).append((b["set"]["index"], b["set"]["of"], f.name))
            if isinstance(b, dict):
                # a book teaches where it is first in hand: found_in, else its home (the game's rule)
                reach = b.get("found_in") or b.get("room")
                for t in b.get("teaches", []) or []:
                    taught.setdefault(t, []).append((b.get("id"), reach))
                if b.get("kind", "book") == "book" and b.get("id"):
                    places.append((b["id"], b.get("room"), reach, b.get("stratum")))
        except yaml.YAMLError:
            pass
        if errs:
            bad += 1
            print(f"{f.relative_to(WRITING) if f.is_absolute() else f}:")
            for e in errs:
                print(f"  - {e}")
    for sid, members in sets.items():
        ofs = {m[1] for m in members}
        idx = [m[0] for m in members]
        if len(ofs) > 1:
            print(f"set {sid}: members disagree on 'of' {sorted(ofs)}")
            bad += 1
        if len(idx) != len(set(idx)):
            print(f"set {sid}: duplicate index")
            bad += 1
    # coverage (GDD §4.12): only meaningful over the whole corpus
    if full_run:
        for fid, f in facts.items():
            need = rooms.get(f.get("needed_in"), {}).get("n")
            if need is None:
                print(f"fact {fid}: needed_in '{f.get('needed_in')}' is not a room")
                bad += 1
                continue
            ok = [bid for bid, room in taught.get(fid, [])
                  if bid not in (f.get("not_from") or [])
                  and rooms.get(room, {}).get("n", 99) <= need]
            if not ok:
                print(f"fact {fid}: no teaching book reachable by {f['needed_in']} (coverage rule)")
                bad += 1
        # implicit place facts (the game's catalog): "place:<id>" is needed in the book's
        # home room and taught by the book where it is found, unless facts.yaml registers it
        for bid, home, reach, st in places:
            if f"place:{bid}" in facts or st == 4:
                continue
            hn = rooms.get(home, {}).get("n")
            rn = rooms.get(reach, {}).get("n")
            if hn is not None and rn is not None and rn > hn:
                print(f"fact place:{bid}: needed in {home} but the book is first found in {reach} "
                      f"(register place:{bid} in facts.yaml with needed_in {reach})")
                bad += 1
    # works and volumes (volumes.md): checked on a full run
    if full_run and (WRITING / "works").is_dir():
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        import validate_works
        wbad, wlines = validate_works.run(rooms=rooms, divisions=divisions)
        for line in wlines:
            print(line)
        bad += wbad
    for w in WARNINGS:
        print(f"warning: {w}")
    print(f"{len(files)} file(s), {bad} with problems")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
