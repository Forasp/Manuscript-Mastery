# Works and volumes: the scale of the shelves

## How the shelves are counted

- A **work** is one book file, or one `set` of book files (the registers, the Complete Catalogue, Wen's Five Threads). Every library room holds **40-60 works**.
- A **volume** is the thing you pick up, read and shelve: one or two paragraphs of its work's text, split at natural breaks. A page is one paragraph. A paragraph of fewer than 3 sentences takes the next one with it; a heading rides with what follows; a short tail joins the volume before it. A `whole: true` book is one volume.
- Every library room holds **200-1000 volumes** (the teaching room, the Vestibule, is tuned separately). The Returns and the Keeper's Bedroom hold no library books.
- A puzzle's or a fact's passage stays whole in one volume: `teaches_at`, `clues_at` and `puzzles_at` name its paragraph.
- A work may **retell** another from a different side or with a different outcome. It is its own work, carries `rewrite_of: <original work id>`, and has a visibly different edition look. Puzzle books and a room's lore books stay unique.

## Volume counts per room (generated)

`tools/split_volumes.py` rewrites this table from the books.

<!-- volume-table -->
| # | Room | Works | Volumes | Against the ruling |
|---|---|---|---|---|
| 1 | vestibule | 40 | 1065 | volumes over 150–190 |
| 2 | reading-room | 59 | 1056 | volumes over 200–1000 |
| 3 | bindery | 60 | 1110 | volumes over 200–1000 |
| 4 | long-stair | 60 | 1104 | volumes over 200–1000 |
| 5 | map-gallery | 52 | 1090 | volumes over 200–1000 |
| 6 | chandlery | 57 | 1097 | volumes over 200–1000 |
| 7 | scriptorium | 56 | 1092 | volumes over 200–1000 |
| 8 | chronicle-stacks | 55 | 1106 | volumes over 200–1000 |
| 9 | orrery | 56 | 1123 | volumes over 200–1000 |
| 10 | still-room | 55 | 1088 | volumes over 200–1000 |
| 11 | cipher-cabinet | 54 | 1105 | volumes over 200–1000 |
| 12 | dream-gallery | 55 | 1116 | volumes over 200–1000 |
| 13 | memory-theatre | 54 | 1067 | volumes over 200–1000 |
| 14 | counting-house | 56 | 1100 | volumes over 200–1000 |
| 15 | hearth-hall | 56 | 1090 | volumes over 200–1000 |
| 16 | lens-room | 54 | 1052 | volumes over 200–1000 |
| 17 | automaton-workshop | 55 | 1106 | volumes over 200–1000 |
| 18 | chapel-of-rites | 49 | 1098 | volumes over 200–1000 |
| 19 | music-room | 51 | 1070 | volumes over 200–1000 |
| 20 | little-theatre | 55 | 1094 | volumes over 200–1000 |
| 21 | catalogue-hall | 55 | 1098 | volumes over 200–1000 |
| 22 | keepers-quarters | 49 | 1071 | volumes over 200–1000 |
| 23 | cellar-archive | 54 | 1072 | volumes over 200–1000 |
| 24 | tablet-vault | 52 | 1107 | volumes over 200–1000 |
| 25 | ash-stack | 50 | 1069 | volumes over 200–1000 |
| 26 | lead-stack | 49 | 1029 | volumes over 200–1000 |
| 27 | loop-stack | 46 | 1064 | volumes over 200–1000 |
| 29 | lodestone-stack | 49 | 1012 | volumes over 200–1000 |
| 30 | flett-shelves | 58 | 1060 | volumes over 200–1000 |
| 31 | own-timeline-wing | 60 | 1044 | volumes over 200–1000 |
| 32 | reaction-mass | 1 | 909 | works under 40–60 |
| | **total** | **1612** | **33364** | |
<!-- /volume-table -->

## The data

`tools/split_volumes.py` cuts every work into volumes and writes, **generated** (never hand-edit):
- `works/<room>.yaml`, the works index. Per work: `id`, `title`, `author`, `call`, `books` (the book files, in set order), `of` (a set's declared size), `binding_note` and `colour` (from `physical`, for art), `rewrite_of`, and `volumes` (the count). Art's `bindings.py` reads it.
- `works/volumes.json`, every volume, for the game's import:

```json
{ "id": "qasida-of-the-lamp.v2", "work": "qasida-of-the-lamp", "book": "qasida-of-the-lamp",
  "room": "reading-room", "title": "The Qasida of the Lamp, II", "title_short": "…", "part": 2, "parts": 4,
  "index": 1, "of": 1, "paragraphs": [2, 2], "pages": 1, "numeral": "II",
  "teaches": ["…"], "clues": ["…"], "puzzles": ["…"], "marginalia": [0, 1] }
```

**Ids, titles and numerals.**
- A book that makes one volume keeps its own id and title. A book cut into several gives `<book-id>.v<n>`, titled "<book title>, <numeral>".
- In a set, `index` and `of` are the book's place in the set, and `part` and `parts` are the volume's place in that book.
- Numerals are roman for strata 0 and I, arabic for II and III. Every volume carries its number on a small plate at the top third of the spine.
- The volume's text is its book's paragraphs in its range, with its marginalia. Its call number is its book's, and it sorts by (set index, part).

The validator's full run checks that `works/` is up to date, that `rewrite_of` names a real work, and how many works each room holds.

## Writing new works

- Each new work is a book file in the room's folder, to SCHEMA.md. It needs a call number in the room's holds and bays, a `length`, a `physical.binding` line for art, and an author who is never a real person (outside the epilogue wing and Flett's shelves).
- The mix follows the room: house records in the Vestibule, literature in the Reading Room, and so on. Strata follow the bays.
- Rules: no clue unless the clue plan lists its id; Flett has no pronouns; the green hand is never about Flett; `{cut}` for the player's name; keep to voice.md.
