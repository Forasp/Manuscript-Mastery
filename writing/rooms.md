# Room roster: machine-readable data (the room design lives in the wiki design document)

## Room index (machine-readable)

```yaml
rooms:
  - { n: 1,  id: vestibule,          act: 1, holds: ["0.00-0.19"],               strata: [0, 1, 2, 3] }
  - { n: 2,  id: reading-room,       act: 1, holds: ["8.00-8.99"],               strata: [0, 1, 2, 3] }
  - { n: 3,  id: bindery,            act: 1, holds: ["6.70-6.79"],               strata: [0, 1, 2, 3] }
  - { n: 4,  id: long-stair,         act: 1, holds: ["1.00-1.39"],               strata: [0, 1, 2, 3] }
  - { n: 5,  id: map-gallery,        act: 1, holds: ["9.50-9.99"],               strata: [0, 1, 2, 3] }
  - { n: 6,  id: chandlery,          act: 1, holds: ["6.80-6.99"],               strata: [0, 1, 2, 3] }
  - { n: 7,  id: scriptorium,        act: 1, holds: ["4.00-4.49"],               strata: [0, 1, 2, 3] }
  - { n: 8,  id: chronicle-stacks,   act: 2, holds: ["9.00-9.49"],               strata: [0, 1, 2, 3] }
  - { n: 9,  id: orrery,             act: 2, holds: ["5.00-5.99"],               strata: [0, 1, 2, 3] }
  - { n: 10, id: still-room,         act: 2, holds: ["6.00-6.39"],               strata: [0, 1, 2, 3] }
  - { n: 11, id: cipher-cabinet,     act: 2, holds: ["4.50-4.99"],               strata: [0, 1, 2, 3] }
  - { n: 12, id: dream-gallery,      act: 2, holds: ["1.50-1.99"],               strata: [0, 1, 2, 3] }
  - { n: 13, id: memory-theatre,     act: 2, holds: ["1.40-1.49"],               strata: [0, 1, 2, 3] }
  - { n: 14, id: counting-house,     act: 2, holds: ["3.00-3.49"],               strata: [0, 1, 2, 3] }
  - { n: 15, id: hearth-hall,        act: 2, holds: ["3.50-3.99"],               strata: [0, 1, 2, 3] }
  - { n: 16, id: lens-room,          act: 3, holds: ["6.50-6.59"],               strata: [0, 1, 2, 3] }
  - { n: 17, id: automaton-workshop, act: 3, holds: ["6.40-6.49", "6.60-6.69"],  strata: [0, 1, 2, 3] }
  - { n: 18, id: chapel-of-rites,    act: 3, holds: ["2.00-2.99"],               strata: [0, 1, 2, 3] }
  - { n: 19, id: music-room,         act: 3, holds: ["7.00-7.49"],               strata: [0, 1, 2, 3] }
  - { n: 20, id: little-theatre,     act: 3, holds: ["7.50-7.99"],               strata: [0, 1, 2, 3] }
  - { n: 21, id: catalogue-hall,     act: 3, holds: ["0.30-0.79", "0.90-0.99"],  strata: [0, 1, 2, 3] }
  - { n: 22, id: keepers-quarters,   act: 3, holds: ["0.20-0.29"],               strata: [0, 1, 2, 3] }
  - { n: 23, id: cellar-archive,     act: 4, holds: ["0.80-0.89"],               strata: [0, 1, 2, 3] }
  - { n: 24, id: tablet-vault,       act: 4, holds: [],  special_storage_for: [chapel-of-rites, chronicle-stacks], strata: [0, 1, 2, 3] }
  - { n: 25, id: ash-stack,          act: 4, holds: [],  strata: [4], closed_stack: ash }
  - { n: 26, id: lead-stack,         act: 4, holds: [],  strata: [4], closed_stack: lead }
  - { n: 27, id: loop-stack,         act: 4, holds: [],  strata: [4], closed_stack: loop }
  - { n: 28, id: returns,            act: 4, holds: [],  strata: [] }
  - { n: 29, id: lodestone-stack,    act: 4, holds: [],  strata: [4], closed_stack: lodestone }
  - { n: 30, id: flett-shelves,   act: 3, holds: ["0.00-9.99"], strata: [0], keepers_timeline: flett }
  - { n: 31, id: own-timeline-wing,  act: 5, holds: ["0.00-9.99"], strata: [0], keepers_timeline: you, post_game: true }
  - { n: 32, id: reaction-mass,      act: 1, holds: ["8.41-8.45"],               strata: [0], from_start: true, bonus: true }
```

### Door graph (machine-readable)

```yaml
doors:
  - { id: vestibule-reading,   kind: portal, a: { room: vestibule, at: north-wall },          b: { room: reading-room, at: south-arch },        lock: "flag:reading-room-open" }
  - { id: reading-bindery,     kind: portal, a: { room: reading-room, at: passage-end },      b: { room: bindery, at: west-door },              lock: "ability:kindle & flag:bindery-key" }
  - { id: reading-scriptorium, kind: portal, a: { room: reading-room, at: gallery-back-stair }, b: { room: scriptorium, at: stair-head },       lock: "flag:scriptorium-open" }
  - { id: bindery-chandlery,   kind: portal, a: { room: bindery, at: back-door },             b: { room: chandlery, at: draught-door },         lock: "flag:chandlery-sealed" }
  - { id: vestibule-longstair, kind: portal, a: { room: vestibule, at: east-lobby },          b: { room: long-stair, at: foot },                lock: "flag:long-stair-open" }
  - { id: vestibule-catalogue, kind: portal, a: { room: vestibule, at: gallery-north-door },  b: { room: catalogue-hall, at: west-door },       lock: "flag:catalogue-open" }
  - { id: vestibule-undercroft, kind: portal, a: { room: vestibule, at: undercroft-stair },   b: { room: cellar-archive, at: stair-foot },      lock: "flag:bag & library:45" }
  - { id: vestibule-returns,   kind: portal, a: { room: vestibule, at: drop-wall-door },      b: { room: returns, at: the-only-door },          lock: "flag:returns-open" }
  - { id: vestibule-outer,     kind: sealed, a: { room: vestibule, at: outer-doors },          b: { room: own-timeline-wing, at: entrance },     lock: "flag:ending-reached" }
  - { id: vestibule-reactionmass, kind: portal, a: { room: vestibule, at: alcove-back },     b: { room: reaction-mass, at: entrance },      lock: none }
  - { id: book-drop,           kind: one-way, a: { room: vestibule, at: book-drop-slot },      b: { room: vestibule, at: drop-hopper },          lock: none }
  - { id: longstair-mapgallery, kind: portal, a: { room: long-stair, at: top-door },         b: { room: map-gallery, at: east-door },          lock: "flag:stair-argued" }
  - { id: longstair-chronicle, kind: portal, a: { room: long-stair, at: landing-3-door },     b: { room: chronicle-stacks, at: south-door },    lock: "flag:chronicle-open" }
  - { id: longstair-dream,     kind: portal, a: { room: long-stair, at: landing-4-door },     b: { room: dream-gallery, at: stair-door },       lock: "flag:dream-open" }
  - { id: chandlery-still,     kind: portal, a: { room: chandlery, at: flue-door },           b: { room: still-room, at: range-door },          lock: "flag:arms-set & ability:kindle" }
  - { id: scriptorium-cipher,  kind: portal, a: { room: scriptorium, at: press-door },        b: { room: cipher-cabinet, at: panel-door },      lock: "flag:cipher-card & flag:renown-4" }
  - { id: mapgallery-orrery,   kind: portal, a: { room: map-gallery, at: globe-end-door },    b: { room: orrery, at: west-door },               lock: "flag:orrery-open" }
  - { id: dream-memory,        kind: portal, a: { room: dream-gallery, at: twelfth-panel-door }, b: { room: memory-theatre, at: stage-door },   lock: "flag:panel-painted" }
  - { id: chronicle-counting,  kind: portal, a: { room: chronicle-stacks, at: east-door },    b: { room: counting-house, at: ledger-door },     lock: "flag:counting-open" }
  - { id: chronicle-hearth,    kind: portal, a: { room: chronicle-stacks, at: north-door },   b: { room: hearth-hall, at: kitchen-door },       lock: "flag:hearth-open" }
  - { id: orrery-lens,         kind: portal, a: { room: orrery, at: dome-stair },             b: { room: lens-room, at: bench-door },           lock: "flag:lens-open" }
  - { id: orrery-automaton,    kind: portal, a: { room: orrery, at: clock-door },             b: { room: automaton-workshop, at: gear-door },   lock: "flag:wound-key" }
  - { id: hearth-chapel,       kind: portal, a: { room: hearth-hall, at: hearth-alcove-door }, b: { room: chapel-of-rites, at: west-porch },    lock: "flag:chapel-open" }
  - { id: chapel-music,        kind: portal, a: { room: chapel-of-rites, at: bell-door },     b: { room: music-room, at: south-door },          lock: "flag:tuning-fork" }
  - { id: music-theatre,       kind: portal, a: { room: music-room, at: green-room-door },    b: { room: little-theatre, at: wings },           lock: "flag:theatre-open" }
  - { id: catalogue-quarters,  kind: portal, a: { room: catalogue-hall, at: small-door },     b: { room: keepers-quarters, at: front-door },    lock: "flag:quarters-key" }
  - { id: quarters-flett,      kind: portal, a: { room: keepers-quarters, at: study-door },   b: { room: flett-shelves, at: entrance },         lock: "clue:C-26 & library:80" }
  - { id: cellar-tablets,      kind: portal, a: { room: cellar-archive, at: vault-arch },      b: { room: tablet-vault, at: arch },              lock: "flag:tablets-open" }
  - { id: cellar-ash,          kind: portal, a: { room: cellar-archive, at: iron-door-1 },     b: { room: ash-stack, at: iron-door },             lock: "flag:ash-open" }
  - { id: cellar-lead,         kind: portal, a: { room: cellar-archive, at: iron-door-2 },     b: { room: lead-stack, at: iron-door },            lock: "flag:lead-open" }
  - { id: cellar-loop,         kind: portal, a: { room: cellar-archive, at: iron-door-3 },     b: { room: loop-stack, at: iron-door },            lock: "flag:loop-open" }
  - { id: tablets-lodestone,   kind: portal, a: { room: tablet-vault, at: filings-door },      b: { room: lodestone-stack, at: filings-door },       lock: "flag:filings-door" }
```

## Puzzle ids (machine-readable)

The puzzle ids built in the game's room data (`project/data/rooms/*.json` "puzzles"; the graybox's `gb.*` test puzzles left out).
writing/tools/validate_books.py checks a book's `puzzles` against the ids in this file.

- `ash-stack.bank`
- `ash-stack.cooling`
- `ash-stack.salt-north`
- `ash-stack.salt-south`
- `ash-stack.the-cool-letter`
- `automaton-workshop.impossible-hour`
- `automaton-workshop.returns-model`
- `bindery.five-threads`
- `bindery.hidden-niche`
- `bindery.press`
- `bindery.satchel`
- `bindery.skylight`
- `catalogue-hall.both-names`
- `catalogue-hall.circle`
- `catalogue-hall.reassemble`
- `cellar-archive.can-filled`
- `cellar-archive.chest-117`
- `cellar-archive.flooded-aisle`
- `cellar-archive.high-window`
- `chandlery.dipping-rack`
- `chandlery.four-flames`
- `chandlery.good-spares`
- `chandlery.hearth`
- `chapel-of-rites.candles`
- `chapel-of-rites.rite-for-the-missing`
- `chapel-of-rites.shrine`
- `chronicle-stacks.lamps`
- `chronicle-stacks.letters-in-order`
- `chronicle-stacks.the-bundle`
- `chronicle-stacks.the-cage`
- `cipher-cabinet.jaladri-lock`
- `cipher-cabinet.seventh-note`
- `cipher-cabinet.twenty-six`
- `counting-house.balance`
- `counting-house.earliest-survey`
- `counting-house.green-tallies`
- `dream-gallery.blank-panel`
- `dream-gallery.sleeping-lock`
- `dream-gallery.the-woken`
- `flett-shelves.by-year`
- `flett-shelves.the-lamp`
- `hearth-hall.bannocks`
- `hearth-hall.festival-table`
- `hearth-hall.lay-the-hearth`
- `house.bridge`
- `house.turning`
- `keepers-bedroom.made`
- `keepers-bedroom.wake-novel`
- `keepers-quarters.desk`
- `keepers-quarters.kettle`
- `keepers-quarters.oilskin`
- `keepers-quarters.sea-chest`
- `lead-stack.level`
- `lead-stack.margin-folio`
- `lead-stack.release`
- `lens-room.grind`
- `lens-room.projection`
- `lens-room.quists-shelf`
- `little-theatre.footlights`
- `little-theatre.portraits`
- `little-theatre.stage-the-wake`
- `lodestone-stack.filings-door`
- `lodestone-stack.the-hum`
- `long-stair.seventh-step`
- `long-stair.stair-of-argument`
- `long-stair.toppled-case`
- `loop-stack.new-year`
- `loop-stack.snowless-sill`
- `loop-stack.year-turns`
- `map-gallery.drawer-four`
- `map-gallery.globe-date`
- `map-gallery.one-coast`
- `memory-theatre.lost-speech`
- `memory-theatre.pencil-card`
- `memory-theatre.theatre-complete`
- `music-room.drowned-peal`
- `music-room.key-rack`
- `music-room.quiet-tune`
- `orrery.set-the-arms`
- `orrery.turning`
- `orrery.under-the-sky`
- `reading-room.dusk-line`
- `reading-room.gallery-reach`
- `reading-room.hearth`
- `reading-room.lamp-writing`
- `reading-room.lectern-case`
- `reading-room.passage`
- `returns.hold-the-wheel`
- `returns.last-beat`
- `returns.offer-turn-together`
- `returns.register-lock`
- `returns.together-beat`
- `returns.turn-together`
- `returns.write-back`
- `scriptorium.damaged-key`
- `scriptorium.four-inks`
- `scriptorium.fourth-seat`
- `still-room.keepers-drawers`
- `still-room.lens-spirit`
- `still-room.three-alembics`
- `tablet-vault.cords`
- `tablet-vault.lamp`
- `tablet-vault.trays`
- `vestibule.drop-wakes`
- `vestibule.first-fresh-note`
- `vestibule.primer-door`
- `vestibule.register-gap`
- `vestibule.trapdoor-opens`

## Places and props (machine-readable; not puzzles)

Named places in the rooms that are not puzzles: a document's `home_slot` (a slot in the room scene, under its own object name),
or a prop or fitting the room text names. None of them gates progress; the puzzles and objectives that use them are listed above
or in facts.yaml.

- `automaton-workshop.clock-wall` (home of `the-twelve-clocks`)
- `bindery.wen-1`
- `catalogue-hall.circle-centre` (home of `the-card-at-the-centre`)
- `cellar-archive.iron-door-plate` (home of `the-iron-door-plates`)
- `cellar-archive.pump-housing` (home of `the-sump-notice`)
- `cellar-archive.water-can`
- `chandlery.mould-shelf` (home of `the-good-spares-label`)
- `chandlery.rack-board`
- `chronicle-stacks.chair-drawer`
- `cipher-cabinet.desk` (home of `the-seventh-sheet`)
- `flett-shelves.lectern` (home of `the-record-of-the-eleventh-world`)
- `hearth-hall.buttery-hook` (home of `for-you-if-you-ever-eat`)
- `keepers-bedroom.bedside-shelf` (home of `the-furnishings-list`)
- `keepers-bedroom.door-frame` (home of `the-keepers-room-card`)
- `keepers-bedroom.washstand` (home of `aired-on-the-second`)
- `keepers-quarters.kitchen-table` (home of `for-the-relief`)
- `keepers-quarters.study-wall` (home of `the-study-chart`)
- `lead-stack.clerks-desk` (home of `the-clerks-release`)
- `little-theatre.prompt-desk` (home of `the-property-list`)
- `lodestone-stack.desk` (home of `the-commissioners-minority-report`)
- `map-gallery.globe-plate` (home of `the-great-globe-makers-plate`)
- `memory-theatre.window-locus` (home of `where-id-put-you`)
- `music-room.dais-drawer`
- `music-room.gramophone-nook` (home of `the-test-pressing`)
- `reaction-mass.pedestal` (home of `the-unfinished-shelves`)
- `reading-room.desk-window`
- `returns.chair` (home of `a-card-on-the-chair`)
- `returns.door-slot` (home of `the-register-begun`)
- `returns.ledger-stand` (home of `the-ledger-of-returns`)
- `returns.slot-ledge` (home of `the-last-green-card`)
- `returns.slot-plate` (home of `the-slot-plate`)
- `scriptorium.ink-rack` (home of `the-four-inks-card`)
- `tablet-vault.arch-board` (home of `the-tray-keepers-rule`)
- `tablet-vault.end-tray` (home of `the-first-keepers-count`)
- `tablet-vault.lamp-niche` (home of `the-longest-note`)
- `vestibule.desk-lamp`
- `vestibule.letter-rack` (home of `letter-of-appointment`)
- `vestibule.porters-coat`
- `vestibule.register-1`
