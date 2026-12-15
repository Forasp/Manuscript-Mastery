# Book spec format — schema 2

One YAML file per book, at `writing/books/<room>/<id>.yaml`. The runtime
loads these directly. Writers and the continuity pass edit them by hand. This
file is the contract between `writing/` and the game runtime (`src/`). Change
it only by bumping `schema` and noting the change in the changelog at the end.

A machine-readable copy of the same rules lives in
[`book.schema.json`](book.schema.json) (JSON Schema, draft 2020-12). A
dependency-free validator, [`../tools/validate_books.py`](../tools/validate_books.py),
checks every file against it, along with the cross-file rules below.

## At a glance

```yaml
schema: 2
id: kebab-case-unique-id          # == file name without .yaml
kind: book                        # book | document
title: "English title"
author: "Name as printed"
date: { year: 1594, display: "Prague, 1594" }
stratum: 2                        # 0..4  (0 Attested, I Legendary, II Divergent, III Projected, IV Severed)
divergence: { year: 1452, point: "one line: what went differently" }   # stratum 2/3 only
class: 6                          # 0..9
division: 42                      # 0..99, shown as two digits
mark: ALX                         # 3 capital letters
form: ""                          # "" octavo | q | f | s | t | c
language: latin
physical: { ... }                 # art + physics description
length: excerpt                   # fragment | excerpt | tome
effects: [ ... ]                  # curses and boons
yield: { read: 3, shelve: 1 }     # lore currency
clues: [C-04]                     # mystery links
teaches: [order:tell-divergent]   # hint facts this text teaches (GDD §4.12)
room: reading-room                # home room id
text: |                           # or `chapters:` for a tome
  ...
```

## Fields

Required fields are marked **R**. Everything else is optional, and the default
is shown.

### Identity

| Field | | Type | Meaning |
|---|---|---|---|
| `schema` | R | int | Always `2` for this version. |
| `id` | R | string | `^[a-z0-9]+(-[a-z0-9]+)*$`, unique across all books, and equal to the file name. Stable: puzzles and saves reference it, so never rename a shipped id. |
| `kind` | R | enum | `book`: has a call number and a shelf home. `document`: a letter, card or loose sheet with a fixed `home_slot` instead of a call number (see below). |
| `review` | | list | Pre-ship sensitivity reads this text needs: `javanese-reader` (ruled for Ki Jaladri's material), `armenian-reader`, and so on. The runtime ignores it. A ship check refuses books with an open review. |
| `status` | | enum | Pipeline state: `draft` (written), `checked` (passed continuity), `final` (edited). Default `draft`. The runtime ignores it. |
| `title` | R | string | The title as the player reads it, in English. |
| `title_original` | | string | The title in its own language or script, when that differs. |
| `spine` | | string | What is legibly printed on the spine. `""` means a blank or rubbed spine (the player must open it to learn anything). Default: `title`. |
| `author` | R | string | The author as printed. Use `"Anonymous"` or `"Unknown"`. A keeper writes as `"The Eleventh Keeper"` and so on (see bible/glossary). |
| `date` | R | map | `year`: int, in the book's own timeline (negative = BCE, `null` for mythic or undatable). `display`: string shown on the catalogue card, e.g. `"Prague, c. 1594"` or `"in the ninth winter of the Ash King"`. `approx`: bool, default `false`. |
| `shelf_year` | | int | Flett's shelves only (rooms.md § 30, which shelve by year): the year mark the book shelves at, when it differs from `date.year`, e.g. a work printed in 1805 that came into Flett's life in 1926. Defaults to `date.year`. |

### Call number (the Keeper's Order, PLAN §4.11 and `writing/keepers-order.md`)

Required when `kind: book`, and forbidden when `kind: document`.

| Field | | Type | Meaning |
|---|---|---|---|
| `stratum` | R | int 0–4 | `0` Attested, `1` Legendary, `2` Divergent, `3` Projected, `4` Severed. Displayed in Roman numerals (`0`, `I`, `II`, `III`, `IV`). |
| `divergence` | R if stratum 2 or 3 | map | `year` (int): where the timeline split from ours, which is the sort key within a bay. `point` (string): one line on what went differently, shown once the stratum is identified. Forbidden for strata 0, 1 and 4. |
| `class` | R | int 0–9 | Subject class. |
| `division` | R | int 0–99 | Division within the class. It must exist in `keepers-order.md`. |
| `mark` | R | string | `^[A-Z]{3}$`: three letters from the author or principal name, Cutter-style. Anonymous works take the first significant title word. |
| `form` | R | enum | `""` octavo (the default size, shown as nothing), `q` quarto, `f` folio, `s` scroll, `t` tablet, `c` codex case. |

The runtime derives the **display call number** and never stores it:
`<Roman stratum> · <class>.<division:02> · <mark>[ · <form>][ · v.<set.index>]`,
for example `II · 6.42 · ALX · f`, `0 · 0.03 · REG · q · v.11` or
`0 · 6.70 · WEN · v.3`.

**Shelving sort key** within a room (rules 3–5 of PLAN §4.11, with volume
order added as real libraries do):
`(stratum, class, division, divergence.year or -inf, mark, set.index or 0, id)`.
The player can't see `id`, so books whose keys match up to `id` (for example
two of Flett's notebooks, both `0 · 0.20 · FLE`) count as in order either way
round: the runtime accepts either order of an identical pair.

Form does not enter the sort key. Forms `f`, `s` and `t` go to the room's
oversize/special shelving first (rule 2) and sort by the same key there. Form
`c` (a case) shelves normally.

### Documents

| Field | | Type | Meaning |
|---|---|---|---|
| `home_slot` | R if `kind: document` | string | A slot id authored in the room scene, e.g. `vestibule.letter-rack`. The document belongs there instead of on a shelf. |
| `carryable_in_pocket` | | bool | `true` if it can sit in the keeper's inventory instead of hands. Default `false`. |

### Language and legibility

| Field | | Type | Meaning |
|---|---|---|---|
| `language` | R | string | The original language id, lowercase, e.g. `english`, `latin`, `old-javanese`, `greek`, `birdspeech`. Invented tongues are fine for strata I–IV (list them in bible/glossary.md). |
| `readable_with` | | string | `none` (default), or the id of an ability, item or language the keeper needs before the text renders. Until then the renderer shows the text **scrambled into a script style for `language`**, with the same paragraph shapes. `text` is always stored in readable English. |

### Physical object (art and physics)

```yaml
physical:
  dimensions_cm: [23, 15, 4]      # height, width, depth (thickness). R
  mass_kg: 0.9                    # R; the physics mass before curse modifiers
  binding: "full brown calf over boards, five raised bands, blind-tooled"   # R
  cover: "what the front cover looks like, for the cover generator"         # R
  condition: worn                 # pristine | sound | worn | torn | burned | water-damaged; default sound
  colour: "oxblood"               # dominant cover colour, optional, helps art
  mesh: book_octavo_a             # optional; art fills it in. Defaults from form.
```

The **spine band** is not authored. The runtime derives it from `stratum`
(see `keepers-order.md` § Spine bands). `condition: torn` books need Mend
before `damaged_text` is replaced by `text` (see below).

### Length and text

| Field | | Type | Meaning |
|---|---|---|---|
| `length` | R | enum | `fragment` (≤150 words), `excerpt` (300–2,400 words), `tome` (multi-page, uses `chapters`). The validator enforces the word counts. A `fragment` may run to 180 words if it is a document. |
| `text` | R unless tome | block string | The book's readable text, in the markup below. |
| `chapters` | R if tome | list | `- { title: "I. Of Lamps", text: \| ... }`. Each chapter ≤ 900 words, and a whole tome is 1,000–4,000 words. |
| `damaged_text` | | block string | Shown instead of `text` while `physical.condition` is `torn`, `burned` or `water-damaged` and the book is unmended. It should be a recognisably broken version of `text`, using `{illegible}`. |
| `drop_cap` | | bool | Default `true` for a book, `false` for a `kind: document`: a drop cap on the first paragraph of the text and of each chapter. |
| `still` | | bool | Stratum III only: its future has become impossible, so the text no longer rearranges and the band loses its glow (keepers-order.md § 1). Default `false`. A still book has no `variants`. |
| `variants` | | list | Stratum III `text-rearranges` only: `- { paragraph: 3, text: "…" }`. Alternate versions of a paragraph (1-based, as for marginalia). Each time the book is opened, the renderer picks the original or one variant. A variant must be the same passage, subtly rewritten, not a new one. |
| `whole` | | bool | **Never cut into volumes**: the book is one item holding all its paragraphs, because a puzzle counts it at one named home (Wen's five-slot shelf, the Map Gallery's chart hooks). Set it on every member of such a set. |
| `rewrite_of` | | string | A **retelling**: the id of the work this one retells, from another character's side or with another outcome. It is its own work, with its own title, author or edition, text and binding. Art gives it a visibly different edition of the original. Never for puzzle books or a room's own lore books. |
| `teaches_at`, `clues_at`, `puzzles_at` | | map | Where in the text each `teaches`, `clues` or `puzzles` id sits: `{ id: paragraph }` (1-based). The volume holding that paragraph carries it (volumes.md). Absent, it lands in the book's first volume. |
| `turned` | | map | What the object is in a **turned run** (NG+ after a Turning, `flag:turned`; mystery.md § After the Turning): `text`, and optionally `title` and `cover`, replace the book's own. The object keeps its id and home slot, so restoration counts are unchanged. Used by `letter-of-appointment`, which becomes the house's card. |

**Text markup.** This is a deliberately small subset that the rich-text UI
(PLAN §5.5) renders:

| Markup | Renders as |
|---|---|
| blank line | paragraph break |
| `*italic*`, `**bold**` | italics, bold |
| `# Heading`, `## Subheading` | headings inside a text (chapters use `chapters:` instead) |
| `> line` | indented quotation or epigraph |
| `---` alone on a line | page turn |
| `~~words~~` | struck through, still legible |
| `{cut}` | a neat razored hole in the page, about one name long. Used where the house blots the name of a keeper not yet come: yours (bible/mystery.md). Never for Flett. |
| `{illegible}` | a smudge, stain or burn over a word or two |
| `{lore}`, `{Lore}` | the earned currency's in-house name, **teja** (GDD §4.5), substituted at load. Only keepers and the house use it, so authors from outside call it in their own words. |
| `{pamor}`, `{Pamor}` | the refined currency, **pamor**, substituted at load. |
| `{pinned}` | **runtime**: the passage the player most recently pinned or recorded in their Commonplace Book, word for word. For green notes only (C-21, the handwriting reveal; **on hold**: the green hand is inference only, so the token is not resolved in the game). **Resolved once, when the note first surfaces, and fixed thereafter** (green notes are old, not fresh). If nothing is pinned yet, the note stays hidden until something is. |

No HTML, no other tokens. Use real typographic characters (— ’ “ ”) and no
smart-quote escapes.

**Counting paragraphs** (`after_paragraph`, `variants.paragraph`): split
the text on blank lines. A heading or `>` quote block counts as a paragraph,
and a `---` page turn does not.

### Marginalia

Notes written in the margins by a known hand. They render beside the
paragraph they follow. They are the main carrier of the mystery
(bible/clue-plan.md).

```yaml
marginalia:
  - hand: green                 # R: a hand id from bible/glossary.md § Hands
    after_paragraph: 2          # R: 1-based paragraph of `text` (or of the chapter)
    chapter: 1                  # tome only, 1-based
    text: "The note itself."    # R; same markup, ≤60 words
    appears_when: "room_restored:bindery:100"   # optional; absent = always visible
    clues: [C-04]               # optional; marked found when the note is shown
```

`appears_when` grammar (used here and in `arrives_when`):
`room_restored:<room>:<pct>` · `library:<pct>` (the house as a whole at least that % restored; rooms.md's "house N%") · `clue:<C-id>` · `flag:<name>` ·
`book_shelved:<id>` · `ability:<id>` · `season:<spring|summer|autumn|winter>` ·
`hour:<dawn|day|dusk|night>` (writing/seasons.md). Combine with ` & ` (all must hold).
The runtime owns the flags; writers must list any new flag name in
rooms.md under its room's puzzles.

### Curses and boons

```yaml
effects:
  - kind: curse                 # R: curse | boon
    id: flees                   # R: from the vocabulary below
    trigger: open               # R: open | carry | misshelve | shelve | read_complete
    params: { speed: slow }     # optional, id-specific
    ends: shelve                # how it ends: shelve | ward | mend | counter:<spell or ward item id> | never
    note: "flavour for the effect tooltip, ≤25 words"
```

The vocabulary comes from PLAN §4.3. The runtime implements the behaviour, and
writers pick ids. Any new id needs a line here first.

**Every curse acts only while its book is held.** Held means carried, **the bag included**: a cursed book in the satchel still acts on whoever carries the bag. The satchel is no refuge for a cursed book; only shelving it, or its ward, ends the curse. Books go into the bag only from the hand, so a fleeing book never reaches it unless a spell has dispelled its curse.
The trigger starts it; on a floor, a table or a shelf the book does nothing.
`recursive` also **snaps back on release**: let go anywhere, the book is back
where it was lifted. The boons are `grants` and `auto-sort` only; `reveals-slot`, `lightens`,
`lights-room`, `extends-reach` and the curse `rewrites-card` are not part of the vocabulary. A book's text may keep the lore a cut boon grew from,
but no line may promise its effect.

| id | kind | Behaviour |
|---|---|---|
| `flees` | curse | While held, the book slides or hops out of the keeper's hand. It never goes into the bag (books go into the bag only from the hand, and a fleeing one won't stay there long enough), unless a spell has dispelled its curse. `params.speed`: slow/fast. |
| `heavy` | curse | Mass multiplied while held. `params.factor` (default 4). Dragged, it weighs what it weighs. |
| `scatters` | curse | On trigger, while held, knocks nearby books off their shelf. `params.radius_m`. |
| `darkens` | curse | Dims the room's lights while held (open in the hand). |
| `attracts` / `repels` | curse | While held, pulls or pushes other loose books. `params.radius_m`. Can solve puzzles. |
| `whispers` | curse | While held, obscures nearby books' text with `{illegible}`. `params.radius_m`. |
| `auto-sort` | boon | When shelved, it pulls up to `params.count` correctly identified books on its shelf into order. |
| `grants` | boon | On `read_complete`, grants `params.ability` (a recipe or other ability id) and/or `params.parts` (spell parts, a list of verbs and matters from writing/spells.md; spells themselves are *discovered* from parts, GDD §4.4). (Named `teaches` in schema 1, renamed so it can't be confused with the `teaches:` facts field.) |
| `hot` / `immovable` / `recursive` / `possesses` | handling | Stratum IV only: the Forbidden-room handling (PLAN §4.10), acting only while held (bible/forbidden.md § 1): `hot` is dropped at once, `immovable` can't be picked up, `possesses` possesses whoever carries it, and `recursive` won't be let go and **snaps back on release** to where it was lifted. `possesses` is the Lodestone Stack's (bible/forbidden.md § 4: pacing, caps and the guaranteed release are all in that section). `kind: curse`, `trigger: carry`, `ends: counter:<the room's ward>`. |

### Economy

| Field | | Type | Meaning |
|---|---|---|---|
| `yield` | R | map | `read`: int, {lore} for the first full read. `shelve`: int, for the first correct shelving. Guide: fragment 1–2 / 1, excerpt 2–4 / 1, tome 5–9 / 2. These are base values: the **runtime adds +1 shelve** for a Stratum I–III book identified without a lens. Don't author that bonus. `facet`: reserved string, unused until currency.md is ruled. |
| `materials` | | list | Things found inside the book on first open: `- { id: pressed-flower, count: 1 }`. |

### Facts and hints (GDD §4.12)

Difficulty changes only hints. **Hints appear only while a puzzle is being
solved**: on **Easy**; perhaps on **Normal**, behind a cost
or another requirement (the gate is set by the game; GDD §4.12's is that the
keeper has read a book that contains the information); on Hard, none. No
puzzle provides hints, and green notes are lore, not hints. Each hintable
piece of information is a **fact** in [`../facts.yaml`](../facts.yaml), and
its `hint` line is the text the game shows.

| Field | | Type | Meaning |
|---|---|---|---|
| `teaches` | | list of fact ids | The facts this book's text **states or clearly implies**. Reading the book (opening it to the page) records them in the keeper's Commonplace Book. Never list a fact the text doesn't actually carry: the continuity pass checks this. |

- Every book **implicitly teaches `place:<its id>`**: reading a book tells
  you what it is about, and so where it shelves. Don't list it. A book whose
  own text can't place it (a blank register, for example) gets an explicit
  `place:<id>` fact in facts.yaml, taught by some *other* book.
- **Fact ids**: `^[a-z0-9-]+:[a-z0-9-]+$`, a scope and a slug.
  The scopes are `order` (the Keeper's Order), `curse`, `recipe`, `spell` (a spell's verb + matter pair), `place`
  (one book's home), and a room id (that room's puzzle steps).
- **Coverage rule** (the validator enforces it): every fact in facts.yaml is
  taught by at least one book whose room opens no later than the fact's
  `needed_in` room. Finer gating (a book locked inside the puzzle it
  teaches) is checked by the continuity pass, and facts.yaml records it in
  `not_from`.
- Text should stay skippable in sensible chunks for NG+ speedruns (GDD
  §4.13). Use page turns (`---`) between natural sections of longer texts.

### Mystery, puzzles and placement

| Field | | Type | Meaning |
|---|---|---|---|
| `clues` | | list of ids | Clue ids from `bible/clue-plan.md` (`C-01`…) that this book carries. Reading it fully marks them found. A torn, burned or water-damaged book marks its `clues` found only once mended. |
| `puzzles` | | list of ids | Puzzle ids from `rooms.md` that this book takes part in (`<room>.<puzzle>`). |
| `set` | | map | A series for silent puzzles: `{ id: keepers-registers, index: 3, of: 11 }`. A complete run in index order is the usual silent trigger. |
| `room` | R | string | The home room id (`rooms.md`). It must agree with the room's call-number ranges. |
| `found_in` | | string | The room where the book spawns in the mess. Default: `room`. Stratum IV books are usually found elsewhere. |
| `arrives_when` | | condition | The book is not in the starting mess. It arrives through the Book Drop when the condition holds. |
| `tells` | | list | Physical giveaways of stratum the player can notice: `imprint-checks`, `gilt-shifts`, `unreal-script`, `imprint-wrong`, `anachronistic-material`, `text-rearranges`, `hot`, `immovable`, `recursive`. |
| `source` | | map | Real public-domain works only (the epilogue wing, epilogue.md): `edition` (the exact PD edition), `url`, `licence: public-domain`, `translator` ("Name (d. YYYY)" or `new`). |
| `notes` | | string | Optional free-text field for writers (rationale, clue bookkeeping). Not imported into the game and never shown. |

### Cross-file rules (the validator checks these)

1. `id` is unique and matches the file name, and the file sits in `books/<room>/`.
2. `room` exists in rooms.md, and the call number falls in that room's ranges. Stratum IV goes to its Forbidden room.
3. `division` exists for `class` in keepers-order.md.
4. Every `clues` id exists in clue-plan.md, and every `hand` exists in the glossary.
5. Word counts match `length`.
6. `divergence` is present exactly when the stratum is 2 or 3.
7. `effects[].id` is in the vocabulary above.
8. Every `teaches` id exists in facts.yaml, and every fact in facts.yaml has coverage (see Facts and hints).

## Worked example

`writing/books/vestibule/register-of-keepers-eleventh.yaml`:

```yaml
schema: 2
id: register-of-keepers-eleventh
kind: book
status: checked
title: "Register of Keepers, Volume the Eleventh"
spine: "REGISTER · XI"
author: "The Eleventh Keeper"
date: { year: null, display: "kept in the Margin; begun in the house's 1st year of the Eleventh Keeping" }

stratum: 0
class: 0
division: 3          # 0.03 Keepers' Registers
mark: REG
form: q

language: english
physical:
  dimensions_cm: [29, 22, 5]
  mass_kg: 1.6
  binding: "quarter black roan, grey marbled boards, brass corners gone green with damp, a clasp that no longer closes; written throughout in soft pencil, with a pencil stub kept in the hollow of the spine; the house’s open-hand watermark blind-stamped in the lower margin of every leaf"
  cover: "Worn marbled boards in slate grey and sea-green, the lower edges tide-marked with a faint white line of salt, as if the book once lived on a sill that let the weather in. A paper label, lettered in pencil and gone over twice to make it last: REGISTER OF KEEPERS — XI. A short, well-sharpened pencil is pushed into the spine."
  condition: worn
  colour: "slate grey"

length: excerpt
yield: { read: 3, shelve: 1 }
clues: [C-02, C-03, C-04, C-08]
puzzles: [vestibule.register-gap]
set: { id: keepers-registers, index: 11, of: 11 }
room: vestibule
tells: [imprint-checks]

text: |
  Entered this first day of my Keeping, in the hand of the Keeper, that the house may know who tends it.

  Keeper: M. Flett.
  Of: Stromness, Orkney, in the attested world; lately of the Brough of Selvar light.
  Arrived: with one kitbag, an oilskin, and the lamp-room key still in my pocket.

  I came by the letter, as all of us have. It was tucked into the light’s own logbook, between the entry for the second and the entry for the third, where nobody had put it. November 1937. Wind north-west, strong; sea rough. I had kept that lamp eleven years for ships I never met, and I thought: well, this will be more of the same. I read the letter twice and then I put on my coat.

  ---

  House-year 1. Lamp lit at dusk; there is no dusk here, so I chose one. Cleared nineteen of the Tenth Keeper’s two hundred and six tea chests. Book Drop emptied at the same hour each night. No wind. I miss it more than I expected.

  The Tenth Keeper kept the Order in his head and not on paper. A house whose system lives in one skull is a house one fall downstairs from ruin. I mean to remedy that.

  House-year 2. Someone has been here before me, and is kinder than I am. Green ink in the margins, small and slanted, in book after book: where the oil is, which drawer sticks, *spine first*. Not the Tenth Keeper’s hand; his is all loops. The oil was under the window, as the note said.

  ---

  House-year 11. The Order is on paper at last, in a primer any successor could follow. I did not invent it. I set it down from notes in another hand: the green notes had most of it already, a line in this margin and a line in that, and I put the lines in order. I have given the strata names, because a thing without a name cannot be shelved, and I was tired of saying *the odd ones*.

  House-year 14. I write back now, in pencil, beside the green. Weather, mostly, and thanks. Nobody answers. That was the arrangement at the light too, and I was content with it there.

  ---

  The last entry, in the same pencil but much later, the hand less steady:

  Kept this year: the Drop, nightly; the lamps, trimmed; the Catalogue, a little further on. Wind none. It never is.

  The card for this volume has begun adding a second compiler, then rubbing the name out. I have stopped correcting it. It does no harm, and I would rather not know what it is trying to write.

  The letter is written, to the keeper who writes in green. The house would not give me a name, so I addressed it to the hand. We shall not meet. Keepers don’t. I have known that a long while, and I set it down here so that it is logged, like weather.
marginalia:
  - hand: flett
    after_paragraph: 6
    text: "House-year 30. Still kinder than I am. Still right about everything but the third drawer, which sticks whatever anyone writes about it."
  - hand: green
    after_paragraph: 12
    appears_when: "room_restored:vestibule:100"
    text: "Registers in number order, one to eleven. The gap isn’t your fault. Shelve this one last."
notes: >
  Flett's register, written throughout in pencil in a lighthouse log voice
  (time, wind, what was done, one line that isn't work). C-02: M. Flett's
  name is printed, the register is in pencil, and house-year 14 says the
  pencil writes back beside the green. C-03: the late entry says the letter
  is written, to "the keeper who writes in green", before the ruin. C-08:
  Stromness, the Brough of Selvar light, November 1937, a lamp kept for
  ships never met. C-04: the green note on the last page surfaces when the
  Vestibule reaches 100% (vestibule.first-fresh-note); it is practical and
  about the registers, never about Flett. House-year 2 lets the player
  see that the green notes predate Flett, which quietly breaks the Act I
  first guess (clue-plan § misdirection) without saying whose they are. The
  last entry deliberately avoids "every lamp lit, every book shelved" so as
  not to state C-11 or C-25 early. The card's habit of adding a second
  compiler and rubbing it out is lore only, with no effect (the rewrites-card curse is
  cut): an oblique seed of
  C-24 (the Complete Catalogue, "compiled by M. Flett and {cut}"),
  carrying no clue id. No pronouns for Flett anywhere. Four clues: the
  clue plan's exception for registers.
```

## Changelog

- **1** (2026-11-25): first version.
- **2** (2026-11-25): `teaches: [fact ids]` added, with the fact registry `writing/facts.yaml` (GDD §4.12 difficulty ruling). The effect id `teaches` is renamed **`grants`**. `variants` added for Stratum III. Volume (`set.index`) is added to the sort key and display call number.
- **2, additive** (2026-11-25, later): `source` for public-domain works, and the handling effect `possesses` (the Lodestone Stack).
- **2, additive** (2026-11-25): `still`, `review`, the tokens `{pamor}`/`{Pamor}`, the conditions `season:` and `hour:`, and `grants` `params.parts`. Currency names teja and pamor, and spells as discovered combinations.
- **2, additive** (2026-11-26): a damaged book marks its `clues` found only once mended; books with identical call numbers shelve in either order.
- **2, additive** (2026-11-26, later): `shelf_year` for books on Flett's shelves (by-year shelving).
- **2, additive** (2026-11-26, later): `turned` (the object's state in a turned run).
- **2, additive** (2026-11-26, later): `rewrite_of`, and `teaches_at`/`clues_at`/`puzzles_at` for volumes.
- **2, cut** (2026-11-27): the `rewrites-card` curse (removed from the vocabulary).
- **2, cut** (2026-11-27): the boons `reveals-slot`, `lightens`, `lights-room` and `extends-reach` (removed from the vocabulary). Every curse acts only while its book is held; `recursive` snaps back on release. The boons are `grants` and `auto-sort`.
