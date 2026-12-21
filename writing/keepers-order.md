# The Keeper's Order: full scheme

This expands PLAN §4.11 (ruled as our own scheme, with the draft up for
review). In-world it was set down by the Eleventh Keeper in *A Short Key to
the Keeper's Order*, house-year 11, building on Theodosia's subject classes
and Tull's unwritten habits.

**Call number:** `Stratum · Class.Division · Mark · Form`, for example
`II · 6.42 · ALX · f`. Data fields and the derived display form are in
[books/SCHEMA.md](books/SCHEMA.md).

**Machine-readable rule:** every division row below has the form
`| c.dd | Name | … |`. The validator reads these rows, so a book's
`class`/`division` must match one. Divisions are two digits, and the tens
digit names a section.
Unused numbers are deliberate room to grow: add a row before using one.

## 1. Strata: tells and spine bands

| Stratum | Name | Tells (`tells:` ids) | Spine band (derived; colours and patterns from docs/art-bible.md) |
|---|---|---|---|
| 0 | Attested | `imprint-checks`: places, dates and printers agree with known history. House works carry the open-hand watermark. | **pewter** #9C9A94, plain |
| I | Legendary | `gilt-shifts`: gilt and colour swim in candlelight. `unreal-script`: tongues that never existed. | **gold** #C9A23A, metallic, two gilt rules |
| II | Divergent | `imprint-wrong`: a city, ruler, calendar or date that is subtly wrong. Divergence year in the colophon. | **verdigris** #3F8A7E, split by a dark line (a timeline that forked) |
| III | Projected | `anachronistic-material`: grown leather, light-holding paper, glass leaves. `text-rearranges`: text differs between readings. | **cobalt** #3E5FB8, dotted "circuit" line, emissive glow #7FA8FF |
| IV | Severed | `hot`, `immovable`, `recursive` (forbidden.md) | **oxblood** #7E1A1A, scorched jagged edge, emissive ember #FF5A1F |

The band colours and patterns are **adopted from the art bible** (art
stream's proposal), so the two docs agree. Patterns and values differ as well
as hues, so colour-blind players lose nothing. Scrolls carry the band as
their tie ribbon, and tablets as pigment on the aisle edge (art-bible.md).
Writing adds three rules the cover compositor (`art/tools/book_covers.py`)
should support:

1. **Tooled numeral.** Each band carries its Roman stratum numeral (`0`, `I`,
   `II`, `III`, `IV`), small and blind-tooled. It is a third channel
   alongside colour and pattern, and it teaches the call-number notation.
2. **Rubbed blank until identified.** Before a book's stratum is identified,
   its band is rubbed to bare leather: no colour, pattern or glow.
   Identifying it (by tells, a lens or a spell) restores the band. That is the
   visible reward for the cataloguing puzzle. The runtime swaps the material.
   Art needs one "rubbed" band variant.
3. **Still Projected books.** A Stratum III book whose future has become
   impossible (bible/setting.md) keeps the cobalt band but **loses its glow**,
   dulling to grey-blue. Writing will mark these with a future `still: true`
   field, and none exist in the slice.

**Divergence order.** Within a Stratum II or III bay, books sort by
divergence year, earliest first. Walking the shelf left to right walks
further from our world.

## 2. Classes and divisions

Each division lists the room that holds it. Room ids are in [rooms.md](rooms.md).

### Class 0: Catalogues & Keys
| Division | Name | Notes | Room |
|---|---|---|---|
| 0.00 | The house: general records | | vestibule |
| 0.01 | Primers and keys to the Order | *A Short Key to the Keeper's Order* | vestibule |
| 0.02 | Treatises on keeping | keepers' advice to successors | vestibule |
| 0.03 | Registers of Keepers | eleven volumes, mark `REG` | vestibule |
| 0.05 | Ledgers of the Book Drop | arrivals | vestibule |
| 0.07 | Accession and shelf lists | | vestibule |
| 0.09 | House miscellany: lost and found | | vestibule |
| 0.10 | Catalogues of other libraries | including libraries in other strata | vestibule |
| 0.12 | Catalogues of lost libraries | | vestibule |
| 0.15 | Sale, auction and booksellers' catalogues | | vestibule |
| 0.20 | Keepers' personal papers | notebooks and lists (a keeper's *letters* are correspondence, 9.47) | keepers-quarters |
| 0.25 | The Eleventh Keeper's working papers | a working paper on one subject shelves with the subject: *Notes on Holding* is 6.44 | keepers-quarters |
| 0.30 | Bibliographies | | catalogue-hall |
| 0.40 | Indexes and concordances | | catalogue-hall |
| 0.50 | Encyclopaedias and compendia | | catalogue-hall |
| 0.60 | Catalogues of collections and cabinets | museums, curiosities | catalogue-hall |
| 0.70 | Keys, locks and passwords | books *about* opening things | catalogue-hall |
| 0.80 | Inventories and registers of other institutions | parish books, manifests | cellar-archive |
| 0.90 | The Complete Catalogue | the Eleventh Keeper's, unfinished | catalogue-hall |

### Class 1: Mind & Dream
| Division | Name | Notes | Room |
|---|---|---|---|
| 1.00 | Philosophy: general | | long-stair |
| 1.10 | Metaphysics: being, time and number of worlds | | long-stair |
| 1.20 | Ethics and conduct | | long-stair |
| 1.30 | Logic, argument and paradox | | long-stair |
| 1.40 | The arts of memory | memory palaces, loci | memory-theatre |
| 1.45 | The passions and the workings of the mind | | memory-theatre |
| 1.50 | Dreams and dream-books | | dream-gallery |
| 1.60 | Sleep and waking | | dream-gallery |
| 1.70 | Visions and trance | | dream-gallery |
| 1.80 | Melancholy and madness | | dream-gallery |
| 1.90 | Death and what follows: philosophies | | dream-gallery |

### Class 2: Gods & Rites
Respect rule: living faiths only at Stratum 0 and only with a historian's care
(bible/voice.md).

| Division | Name | Notes | Room |
|---|---|---|---|
| 2.00 | Religion: general and comparative | | chapel-of-rites |
| 2.10 | Creation and the shapes of the world | | chapel-of-rites |
| 2.20 | Gods and pantheons | mostly Legendary | chapel-of-rites |
| 2.30 | Spirits, guardians and intercessors | | chapel-of-rites |
| 2.40 | Ritual and ceremony | | chapel-of-rites |
| 2.50 | Devotional books | | chapel-of-rites |
| 2.60 | Oracles, divination and prophecy | | chapel-of-rites |
| 2.70 | Rites of the dead | | chapel-of-rites |
| 2.80 | Heresies and suppressed rites | | chapel-of-rites |
| 2.90 | Temples, shrines and holy places | | chapel-of-rites |

### Class 3: Peoples & Customs
| Division | Name | Notes | Room |
|---|---|---|---|
| 3.00 | Society: general | | counting-house |
| 3.10 | Law and judgement | | counting-house |
| 3.20 | Government and rule | | counting-house |
| 3.30 | Trade and money | | counting-house |
| 3.35 | Ledgers and accounts | | counting-house |
| 3.40 | Surveys and censuses | the Lead Stack's world rhymes here | counting-house |
| 3.50 | Folklore: tales as told | collected, not literary (cf. 8.50) | hearth-hall |
| 3.60 | Festivals and calendars | | hearth-hall |
| 3.70 | Hearth, household and food | | hearth-hall |
| 3.80 | Guilds and customs of work | | hearth-hall |
| 3.90 | Manners, dress and courtesy | | hearth-hall |

### Class 4: Tongues & Ciphers
| Division | Name | Notes | Room |
|---|---|---|---|
| 4.00 | Language: general | | scriptorium |
| 4.10 | Grammars | | scriptorium |
| 4.20 | Dictionaries and glossaries | | scriptorium |
| 4.30 | Scripts and alphabets | | scriptorium |
| 4.40 | Handwriting and scribal practice | palaeography | scriptorium |
| 4.45 | Copying and fair copies | the simulacra's lore | scriptorium |
| 4.50 | Codes and ciphers | | cipher-cabinet |
| 4.60 | Chronograms and number-words | Ki Jaladri's (currency.md § 5) | cipher-cabinet |
| 4.70 | Secret and invented alphabets | | cipher-cabinet |
| 4.80 | The speech of beasts and birds | | cipher-cabinet |
| 4.90 | Tongues that never were | | cipher-cabinet |

### Class 5: Star & Number
| Division | Name | Notes | Room |
|---|---|---|---|
| 5.00 | Mathematics: general | | orrery |
| 5.10 | Arithmetic and number | | orrery |
| 5.20 | Geometry and proportion | | orrery |
| 5.30 | Astronomy and the heavens | | orrery |
| 5.35 | Almanacs and ephemerides | the Loop world's almanacs rhyme here | orrery |
| 5.40 | Astrology: as practised | | orrery |
| 5.50 | Natural philosophy | | orrery |
| 5.60 | Light and colour: theory | (lens-making is 6.50) | orrery |
| 5.70 | Weather and airs | | orrery |
| 5.80 | Stones, metals and the earth | | orrery |
| 5.90 | Natural history: living things | | orrery |

### Class 6: Arts of Making
| Division | Name | Notes | Room |
|---|---|---|---|
| 6.00 | Making: general | | still-room |
| 6.10 | Medicine and physic | | still-room |
| 6.20 | Herbals and simples | | still-room |
| 6.30 | Alchemy and the still | | still-room |
| 6.40 | Artifice: general | | automaton-workshop |
| 6.42 | Automata | | automaton-workshop |
| 6.44 | Clocks and horology | Mekhitar's | automaton-workshop |
| 6.50 | Lenses and optics | | lens-room |
| 6.55 | Light-craft and lumen engineering | Quist's world, and other light-craft | lens-room |
| 6.60 | Architecture and building | | automaton-workshop |
| 6.65 | Machines and engines | | automaton-workshop |
| 6.70 | Bookbinding | Wen's *Five Threads*, mark `WEN` | bindery |
| 6.71 | Paper and parchment | | bindery |
| 6.72 | Inks and pigments | | bindery |
| 6.73 | Printing and type | | bindery |
| 6.74 | Conservation and repair | | bindery |
| 6.75 | Bindings of power | books that hold what they name | bindery |
| 6.78 | The book as object | | bindery |
| 6.80 | Candles, lamps and light-making | | chandlery |
| 6.85 | Fire, smithing and metalwork | | chandlery |
| 6.90 | Thread, cloth and dye | | chandlery |

### Class 7: Arts of Wonder
| Division | Name | Notes | Room |
|---|---|---|---|
| 7.00 | Beauty: general | | music-room |
| 7.10 | Music: theory and harmony | | music-room |
| 7.20 | Songs and scores | | music-room |
| 7.30 | Instruments and their making | | music-room |
| 7.40 | Bells and sounding things | | music-room |
| 7.50 | Painting and the image | | little-theatre |
| 7.60 | Portraits and likeness | | little-theatre |
| 7.70 | Theatre and stagecraft | (play *texts* are 8.30) | little-theatre |
| 7.80 | Illusion, conjuring and stage magic | | little-theatre |
| 7.90 | Dance, masque and spectacle | | little-theatre |

### Class 8: Letters
| Division | Name | Notes | Room |
|---|---|---|---|
| 8.00 | Anthologies and miscellanies | | reading-room |
| 8.10 | Epic and heroic verse | | reading-room |
| 8.20 | Lyric poetry | | reading-room |
| 8.30 | Drama | play texts | reading-room |
| 8.40 | Novels and romances | | reading-room |
| 8.41 | Reaction Mass: Baldr | one novel, still being written; its own room. A part a division, a chapter a case | reaction-mass |
| 8.42 | Reaction Mass: Skadi | | reaction-mass |
| 8.43 | Reaction Mass: Loki | | reaction-mass |
| 8.44 | Reaction Mass: Mímir | | reaction-mass |
| 8.45 | Reaction Mass: Fallen | | reaction-mass |
| 8.50 | Tales and fables | literary (cf. 3.50) | reading-room |
| 8.60 | Satire and comedy | | reading-room |
| 8.70 | Essays, commonplace books and table-talk | | reading-room |
| 8.80 | Letters as literature | epistolary works (real correspondence is 9.47) | reading-room |
| 8.90 | Books for children | | reading-room |

### Class 9: Chronicle & Chart
| Division | Name | Notes | Room |
|---|---|---|---|
| 9.00 | History: general | | chronicle-stacks |
| 9.10 | Chronicles and annals | | chronicle-stacks |
| 9.20 | Histories of peoples and places | | chronicle-stacks |
| 9.30 | Wars and the falls of cities | | chronicle-stacks |
| 9.40 | Lives: biography and memoir | | chronicle-stacks |
| 9.45 | Diaries and journals | | chronicle-stacks |
| 9.47 | Correspondence | Flett's letters to the green hand | chronicle-stacks |
| 9.50 | Geography and description | | map-gallery |
| 9.60 | Maps and atlases | mostly `f` | map-gallery |
| 9.70 | Voyages and travels | | map-gallery |
| 9.80 | Sea charts and coasts | | map-gallery |
| 9.90 | Lost and imaginary places | | map-gallery |

## 3. Marks

Three capital letters, Cutter-style:
- a personal author: the first three letters of the surname or principal name
  (`WEN` for Wen Shuyi, `TUL` for Tull);
- a keeper's **own** works (poems, treatises, table-talk, notes): the
  keeper's personal mark (`YUS`, `WEN`, `TUL`, `JAL`, `FLE`);
- work a keeper does **for the house, as keeper** (primers, registers,
  ledgers): the first significant title word (`KEY`, `REG`, `LED`);
- anonymous and collective works and serials (including Legendary
  collectives such as "the Ascensionists"): the first *distinctive* word of
  the title (`REG` for the Registers, `KEY` for the primer, `RIS` for *On
  Rising*, `DRO` for *A Chart of the Drowned Coast*). ‘Distinctive’ is the
  word a reader would file the book under, and the brief chooses it: often
  the head noun when the title names a kind of book (`KEY`, `CAT`, `LEX`),
  often the subject when the kind is generic (`DRO`, `CLO`, `EMP`, `STR`);
- invented-language names: transliterate, then take three letters.

## 4. Form

| Form | Code | Shelving |
|---|---|---|
| octavo and smaller | *(none)* | normal |
| quarto | `q` | normal |
| folio | `f` | the room's oversize shelving |
| scroll | `s` | the room's special storage (pigeonholes) |
| tablet | `t` | the room's special storage (trays) |
| codex case / box | `c` | normal; a case holds rolls, cords, leaves or loose sheets |

## 5. Shelving rules, in priority order

1. **Stratum IV goes to its Closed Stack.** Nothing else matters.
2. **Forms `f`, `s`, `t`** go to the room's oversize or special storage.
3. **Class and division** pick the **room** (§ 2 above).
4. **Stratum** picks the **bay** within the room, colour-banded 0 to III from
   the door inward.
5. **Division, then divergence year (II/III), then mark, then volume** pick the
   **slot**.

**House works** are Stratum 0 by convention (bible/setting.md).

## 6. Discovery (the cataloguing puzzle)

- **Class** comes from the title, the spine or reading.
- **Form** is obvious from the object.
- **Stratum** comes from the tells, a lens (Lens Room) or Sift. Until then the
  band is rubbed blank.
- **Division** comes from reading, or from the catalogue card once the book
  has been read.
- **Mark** is on the spine label, when there is one. Blank spines need opening.
- Guessing is allowed. A wrong guess yields less and may provoke a curse
  (`trigger: misshelve`).
