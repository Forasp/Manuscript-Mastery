# Game core

The systems in `src/` that make Manuscript Mastery a game, the data they read, the
graybox room they are tested in, and the engine features each one uses. Design
is the game design document (GDD, in the project wiki; §3 core loop, §4 systems, §4.12 difficulty, §4.13 NG+); this is how
it is built.

## Layout

| Path | What |
|---|---|
| `src/logic/` | Engine-agnostic, integer-only game logic: the Keeper's Order (`keepers_order`), home-slot rules (`slot_rules`), the condition graph (`conditions`), the catalogue and data loader, puzzles, rooms and Forbidden rules (`catalog`), the ledger (`ledger`), curses and boons (`curses`), knowledge, difficulty, runs and the coverage rule (`knowledge`), a JSON reader (`json`). Compiled into the game **and** the native unit tests. |
| `src/mm_types.h` | Component state structs, with `SERIALIZED` markers (what a save keeps). |
| `src/mm_components.cpp` | Registration of every component type, the catalogue boot, the command and tick hooks. |
| `src/mm_player.cpp` | The first-person controller: the frame hook (input → commands, camera, aim) and the motion tick. |
| `src/mm_hands.cpp` | Grab, carry, rotate, place, drop, read; curse triggers; Forbidden handling; item-level curses (flee, repel). |
| `src/mm_library.cpp` | Per-tick systems: reveals, slot verdicts, runs, rooms, lamps, puzzles, curse timers. |
| `src/mm_hud.cpp` | The HUD (presentation only). |
| `src/mm_physics.h`, `mm_physics_simple.cpp` | The physics adapter and its Simple implementation. |
| `src/mm_look.h`, `mm_look.cpp` | The look adapter (pointer lock, or a fallback). |
| `src/mm_peers.cpp` | Who this peer is; fair copies joining and leaving with the engine's session roster. |
| `src/mm_bodies.cpp` | Each body's own: knowledge, bag, spells; collation; the bag and spell commands and spell effects. |
| `project/data/` | Data files: economy, curses, items, books, rooms and puzzles (format below). |
| `project/scenes/graybox.*` | The graybox room (authored by `tools/author_graybox.py` through the op protocol). |
| `tests/test_logic.cpp` | `mm_tests`: unit tests of `src/logic/` and of every shipped data file. |
| `tests/test_world.cpp` | `mm_world`: the graybox scene played headless in a native engine build, plus a save round-trip. |
| `tools/embed_data.py` | Carries `project/data/**/*.json` (and the writing import) into the build (configure time). |
| `tools/import_writing.py` | The writing stream's books, facts and room index (`writing/`, schema 2) → the game's data format. |
| `tools/kit_layout.py` | Art kit bookcase bays (`art/kit_spec.json`) → HomeSlot and collider positions, and the ops that place them. |
| `tools/gen_graybox_meshes.py` | Graybox box meshes (`gb_*`), imported through `POST /api/import_mesh`. |
| `tools/author_graybox.py` | Builds the graybox scene through `POST /api/author` (re-runnable). |

## World scale: one switch (`src/mm_units.h`)

`MM_UNITS_PER_METRE` in `src/mm_units.h` is the only place the scale is written. Everything
else is in METRES and scaled: component defaults and ranges (`UM(1600)` = 1.6 m), physics
constants (gravity, the knee and chest spheres, terminal speed), hand distances, the seeded
mess's wall margin; data files (curse radius in metres, push speed in m/s); the authoring tools
(`gen_graybox_meshes.py`, `author_graybox.py`, `kit_layout.py` read the header, `--units`
overrides); the world test (it reads and writes the graybox's decimetre numbers through the scale).

- **Today: 1 unit = 1 metre** (matches the Advanced physics model's m / kg / s). The
  engine's near plane is a project setting (engine):
  `project.json` `"camera": {"near": 0.05, "far": 500}`, so a shelf you stand at is not cut away.
- **Changing it:** change the one number, re-run `tools/gen_graybox_meshes.py` and
  `tools/author_graybox.py`, republish. `mm_tests` and `mm_world` pass at 1 and at the old 10.
- The graybox's own layout numbers in `author_graybox.py` are still written in decimetres (it was
  laid out at 10) and scaled by `obj()`; the scene it writes is in metres.

## Components

All game types are `sim_hashed` (folded into the tick hash, identical on every peer)
except the HUD. Registration order is the save contract: **append** new types.

| Type | Authored fields | Saved state | What it does |
|---|---|---|---|
| `MMPlayer` | walk/crouch speed, eye heights, reach, hold distance, radius, `peer`, `is_host` | yaw, pitch, crouch, held item, hold turn/extra distance, reading, curses, and its OWN **knowledge** (known facts, Commonplace Book), **bag** (slots, items), **spells** (parts, spells, upgrades), Levitate | A body: the exemplar (host) or a fair copy (joiner). Nothing is shared. |
| `MMItem` | `item_id` (catalogue id), pick `radius`, `half_h` | mode (loose/held/slotted/falling), holder, slot, pickup point, velocity, curse active, flags (read, identified, claimed yields) | Anything that can be picked up. Items are **root objects**. |
| `MMSlot` | `rule`, `run`, `order`, `room`, `radius` | occupant | A HomeSlot. Verdict each tick: empty / correct / wrong / misordered. An item authored on a slot starts in it. |
| `MMRoom` | `room_id`, half extents, `mess` | unlocked, milestones | Bounds, restoration %, renown milestones, darkness, the unlock condition and its cost. |
| `MMLamp` | `room`, `fuel`, `cost`, `lit_at_start`, `intensity`, `dim`, `radius` | lit | Kindled with a consumable, snuffed for free, darkened by a curse; drives a `Light` on its object. |
| `MMReveal` | `shown_at_start` | shown | An object a puzzle shows or hides, save-safely. |
| `MMLibrary` | `debug`, `seed` | started, ledger (teja, pamor, consumables, renown), solved puzzles and flags (by name hash); **difficulty** and the lowest used; the **run** (seed, set/random, NG+, timer ticks, splits, ending); the **clock** | The manager (the house's state). One per scene; its presence makes a scene a Manuscript Mastery scene. |
| `MMHud` | entity refs to UI nodes | — | Presentation only. |
| `MMDoor` | `door` (graph id), `end`, `spawn`, `radius`, `face`, **`audio_class`** (oak / hidden / iron / curtain / trapdoor), **`stratum`** (only for a door into a single-stratum wing: the Closed Stacks, IV), `impossible` (the fold) | — | A portal end. Its 900 ms crossing plays `portal.<class>.open` here, `portal.through` (or `portal.fold`) with `portal.stratum.<n>` for a coloured door, and the far end's `portal.<class>.close`. `tools/author_slice.py` `door_style` proposes each door's class (in-room portals: trapdoor; the Dream Gallery and Memory Theatre: curtain; vaults and the Closed Stacks: iron; panels and bookcases: hidden; the rest oak); a layout portal's `class` wins. |
| `MMPet` | `collar` (the item that wakes it), `speed`, `keep` (how far behind), `radius` | mode, position and heading (milli), whom it serves, its target and the book in its mouth, the keeper's trail (16 points), its cooldowns, species, times petted, the look it shows | **Novel** (GDD §4.15, `src/mm_pet.cpp`): stuffed until its "`<name> Collar Slot`" holds the collar, then a cat that follows the exemplar along the keeper's own trail (a gap over 6 m is a door: it jumps it), and does its tricks. A TOP-LEVEL object (never in a room's subtree). Its parts: `<name> (stuffed)`, `<name> Form 0-7` (one per species), `<name> Collar`, `<name> Mouthful`; their meshes look down local −Z, feet at the origin. |

## Commands and the tick

Everything the player does reaches the simulation as a game command (ops **100–119**,
`mm_world.h`), applied at the tick boundary on every peer:

| Op | Meaning |
|---|---|
| 100 `OP_INTENT` | move keys (forward/strafe), crouch, yaw, pitch — sent when they change |
| 101 `OP_GRAB` | take an item / kindle or snuff a lamp |
| 102 `OP_PLACE` | put the held item in a slot, or set it down (slot −1) |
| 103 `OP_ROTATE` | turn the held item 15° steps |
| 104 `OP_READ` | open/close a book or note |
| 105 `OP_HOLD_DIST` | hold nearer/farther |
| 106 `OP_PIN` | pin a passage (a fact) of the open book into the Commonplace Book |
| 107 `OP_DIFFICULTY` | Easy / Normal / Hard (host only) |
| 108 `OP_NEW_RUN` | a new run with this seed; NG+ keeps knowledge, abilities, the bag |
| 109 `OP_CARRY` | NG+ carry-over, three fact/ability hashes per command (host only) |
| 110 `OP_SUMMON`, 111 `OP_DISMISS` | debug: a fair copy joins / leaves (the same path the engine's peer hook takes) |
| 112 `OP_BAG_PUT`, 113 `OP_BAG_TAKE` | the held item into this body's bag / the last one out into the hands |
| 114 `OP_REFINE` | teja refines into pamor (host) |
| 115 `OP_COMPOSE`, 116 `OP_CAST`, 117 `OP_UPGRADE` | compose a verb + object into a spell; cast one at a target; buy an upgrade |
| 118 `OP_SLEEP` | the cot: the clock jumps to the next dawn (host) |
| 119 `OP_SETTING` | a body's setting: a = 0 Gentle possession (b = on/off) |

Per tick: commands → **motion hook** (bodies walk with collide-and-slide, held items follow
the hand, loose items fall and slide) → engine collision → component ticks → **sim hook**
(item curses; then `library_sim_tick`: reveals, slots, runs, rooms, lamps, puzzles, curse
timers). The frame hook and the HUD are presentation (floats, never hashed). Native debug
builds verify that (`bliss_smoke` and `mm_world` check the frame-purity latch).

## The adapters

**Physics** (`mm_physics.h`). One interface the game calls, split exactly where the engine
splits presentation from simulation:

- presentation: `raycast(origin, dir, max, mask, ignore)` — what the crosshair is on (items,
  slots, lamps; static geometry occludes);
- simulation: `move_character`, `cast_static`, `hold_begin/drive/end` (the hold joint),
  `place` (kinematic snap), `teleport`, `impulse`, `step`.

The **Simple** implementation runs on today's engine: static geometry is every solid
`Collider` (spheres and boxes); items carry no Collider and are moved by the game; the hold
joint is a stiffness-weighted follow (heavy books lag); the character tests a knee and a
chest sphere with the engine's exact `collide_gap` and bisects a blocked step so walls are
flush and diagonals slide. The **Advanced** implementation maps the same verbs onto rigid
bodies (hold spring, sleep on place, engine raycasts) and is selected by
`physics_select()`; nothing outside the adapter changes.

**Look** (`mm_look.h`). With the engine's pointer lock (auto-detected:
`MM_HAVE_POINTER_LOCK`), `EngineAxisLook` turns the view by the project's `LookX`/`LookY` axis
actions (mouse while locked, the right stick always; degrees, per the project's `axis` scale and
the player's sensitivity); a click while the pointer is free asks for the lock and is not also a
grab; losing it says "Click to look around". Without it, `PointerLockLook` uses the cursor
delta while the shell reports capture (editor Play), and `FallbackLook` is right-drag or the arrow
keys.

**Reader.** With the engine's rich text (`MM_HAVE_RICH_TEXT`), a book is
one `UiRichText` page (`MMHud.reader_rich`, authored when the engine's UI has a `rich` node):
the writing markup converted by `logic/markup.cpp` (italics, bold, headings, quotations, page
turns, `{cut}`, `{illegible}`), title / byline / call-number styles, a drop cap on the opening
paragraph, Z / X to turn pages. Without it, the plain text
(marks removed) is word-wrapped into the panel's 16 single-line nodes.

## Data files (`project/data/**/*.json`)

Loaded at boot by `catalog_load_all` (all `economy` and `curses` first, then the rest);
a bad file stops the load with a reason, shown on the HUD and in the console, and
`mm_tests` loads every shipped file. Numbers are read as integers or milli values, never
floats. `//` comments are allowed.

```jsonc
{ "economy": { "aspects": ["wahyu"], "consumables": ["candle", "lamp_oil", ...],
               "start": { "candle": 1 } },
  "curses": [ { "id": "flees", "kind": "flee|heavy|darken|repel|lighten|light_room",
                "trigger": "open|carry|misshelve|shelve|always", "remedy": "none|shelve|ward",
                "duration_ticks": 200, "magnitude": 1.4, "radius": 25, "text": "..." } ],
  "items": [ { "id": "gb.key.hours", "kind": "key", "name": "...", "weight": 0.5, "text": "..." } ],
  "books": [ { "id": "...", "title": "...", "author": "...", "era": "...", "language": "...",
               "call": "II · 6.42 · ALX · f", "divergence": 1453, "identified": false,
               "read_yield": { "wahyu": 2 }, "shelve_yield": { "wahyu": 3 },
               "curse": "leaden", "boon": "...", "forbidden": "hot|heavy|recursive",
               "weight": 4, "mystery": "...", "text": "..." } ],
  "rooms": [ { "id": "gb.annex", "name": "...", "roles": ["storage", "catalogue", "study",
               "workshop", "story", "forbidden"], "classes": [8, 9], "renown": [1, 1, 2, 4],
               "unlock": <condition>, "unlock_cost": { "wahyu": 10 }, "unlock_text": "..." } ],
  "puzzles": [ { "id": "...", "room": "...", "tier": "explicit|hinted|silent",
                 "prompt_object": "Brass Door", "prompt": "...", "solved_text": "...",
                 "when": <condition>, "effects": [ { "activate": "Name" }, { "deactivate": "Name" },
                 { "grant": { "wahyu": 5 } }, { "flag": "f" }, { "unlock": "room id" },
                 { "light": "Lamp", "on": true } ] } ] }
```

**Books.** The book record above follows `writing/books/SCHEMA.md` and PLAN §4.2 (title,
author, era, language, subject via the call number, physical form via its form letter,
text, aspect yield, curse/boon, mystery link) and §4.11 (call number, divergence year,
Forbidden). The writing stream's specs (`writing/books/*.yaml`) are expected to be the
source; reconciling means a converter from those specs into this JSON (or extending this
loader), not two schemas. Rules the loader enforces: a call number must parse; only
Strata II/III carry a divergence year; Stratum IV books always resist handling
(recursive unless the data says hot or heavy); a curse/boon id must name the right kind.
Unread books show their stratum as `?` (the cataloguing puzzle) unless `"identified": true`.

**Conditions** (puzzles and room unlocks) are trees: `{"all": [...]}`, `{"any": [...]}`,
`{"not": c}`, `{"count": n, "of": [...]}`, and leaves
`{"slot": "Name", "is": "empty|filled|correct|wrong"}`, `{"item": "id", "in": "Slot"}`,
`{"run": "id", "is": "ordered|full|complete"}`, `{"light": "Lamp", "is": "on|off"}`,
`{"room": "id", "restored_at_least": 50}`, `{"room": "id", "is": "unlocked"}`,
`{"puzzle": "id"}`, `{"flag": "name"}`, `{"ledger": "key", "at_least": n}`,
`{"holding": "item id"}`, `{"read": "item id"}`. Names are scene object names, run ids,
room/puzzle/item ids. Puzzles latch; puzzles may depend on puzzles (evaluated to a fixed
point each tick). Silent puzzles may have no prompt and no solved text; hinted ones name
the object that carries the hint.

**Slot rules**: `shelf:<room>/<bay>[/<form>[/<class>|/<class.division>]]` (the Keeper's Order destination: bay `0`, `I`–`IV`,
`oversize`, `forbidden`, `*`; a class for your timeline's wing's ten class bays, a division for a Long Stair landing, so a
landing never takes another room's book of its division), `call:<pattern>` (any part `*`; no room: avoid for homes), `id:<item>`,
`kind:<kind>`, `any`. A run (`run` + `order`) is ordered by §4.11 rule 5 (division, then
divergence year in II/III, then mark) among the books in the right section; a correct book
out of order is **misordered** and does not count toward restoration.

**Why embedded.** `tools/embed_data.py` copies the files into the build at configure time
(editing one re-runs configure). The browser shell has no door for a game to fetch
arbitrary project files; when it has, `catalog_boot` reads them instead and nothing else
changes.

## The economy

One key space (`logic/ledger.h`): up to 8 lore-currency facets (default one, `wahyu`), up
to 8 consumables, renown. Earned by first reading (`read_yield`), first correct shelving
(`shelve_yield`; a wrong first guess pays a quarter, the later correct shelving the rest),
puzzle grants and room milestones (25/50/75/100% → renown). Spent on kindling lamps and
room unlock costs. Saturating, never negative, spends are all-or-nothing.

## Curses, boons, simulacra

`flee` (item runs from nearby bodies until shelved), `heavy` (carry: holder slowed, item
lags), `darken` (open: the room's lamps are snuffed while it lasts), `repel` (pushes loose
books away), and boons `lighten` (faster, cancels heavy) and `light_room` (shelved: every
lamp in its room lit). Curses are the books': a curse acts
only while its book is held or bagged, and stops when it is put down; nothing lingers on a body, so
`OP_SUMMON` and `OP_DISMISS` carry no curses. Ready for late-join: the join/leave events call
the same two functions.

## The Closed Stacks and curses

- **No anterooms.** Each Stack's iron door opens straight into its hall (`<stack>.iron-door`, the
  Lodestone's `filings-door`). The tong rack and ribbon hook just inside are dressing. The four anteroom cards are
  cut; what they said is on `the-iron-door-plates`, the brass plate at the head of the Cellar's iron-door corridor
  (its slot `cellar-archive.iron-door-plate`, at the art marker). The Clerk's Release sits on `lead-stack.clerks-desk`
  and the Commissioner's report on `lodestone-stack.desk`.
- **Strays.** Writing scatters the Stacks' Severed books through the other rooms (`found_in`). A room's restoration
  counts only its own books, so a stray never blocks it.
- **Handling.** A Severed book is handled (held, shelved) once its Stack is found AND the keeper has the spell its
  effect names: writing's `ends: counter:<spell>`, imported as `handled_by` (Douse for Ash, Levitate for Lead,
  Fasten for Loop). A `handled_by` naming an item instead means that item is carried. A Stack's room `ward` is only
  a fallback for a book that names nothing (`forbidden_unlocked`, `src/mm_hands.cpp`).
- **Quell (#17).** The dead chain, its hammer and its puzzle are cut. A ward-type spell cast on a book whose curse
  names that spell as its counter (`counter:quell`) dispels it until the ending (`IF_DISPELLED`): no possession, no
  trigger. Possession starts only from a held Lodestone book.
- **Curses act only while held.** Nothing acts from the floor or the shelf. **The bag counts as held**: a cursed book in a bag goes on working its curse on whoever carries the bag (a carry curse stays;
  attract, repel and whisper act from the carrier); taken out and set down, it ends, as from the hand
  (`item_release_from(..., into_bag)`, `drop_at_feet`).
  - a fleeing book twists free after two seconds in the hand. Only the book in the hand goes in the bag, and the
    bag refuses a fleeing book while its curse is live (it never makes it into the bag unless the book has been
    uncursed), and a recursive book until Fasten is known (writing forbidden.md); a broken, warded or
    dispelled curse bags normally (`item_can_bag`);
  - repel and whisper act only from a hand or a bag;
  - an open-curse fires the first time the book is opened in hand (`IF_OPENED_HELD`), never when it is read where
    it lies.
  - Release counts: a recursive book snaps back as it is set down. `rewrites-card` is cut: the curse table no longer
    knows it and the importer drops it.

## Forbidden books (§4.10)

Until their Forbidden room is unlocked: **hot** books drop after 1.5 s in hand; **heavy**
ones cannot be lifted, only dragged 2.5 cm a tug; **recursive** ones return to where they
were picked up when set down anywhere but home. Unlocking the room lifts all three, unless the
room names a **ward** (`room_rules[].ward`, `RoomDef::has_ward`; writing/bible/forbidden.md): then
a book eases only for a body that, with the Stack open, carries the ward in its bag (`carry`: the
ash-tongs, an end-ribbon), whose `when` condition holds, and whose Levitate is running
(`levitating`: the Lead Stack, under the signed Release). `refuse` is what a heavy book says when the
ward is wanting. A Severed (Stratum IV) book is shelved only in its own Closed Stack, whatever rule 1's
"first Forbidden room" would say (`item_destination`; the Stacks' bays are `shelf:<stack>/forbidden`).

**The restoration rule** (writing/rooms.md): a room's % never counts a book whose `found_in` room is not
open yet (the letter that came back lies in the Ash Stack: the Chronicle Stacks reach 100 % without it
until the Stack opens, and with it after). Stratum IV books found elsewhere count only in their Stack.

## Difficulty and knowledge (GDD §4.12)

Difficulty changes **hints only**. Facts (`scope:slug` ids) come from the registry
(`facts`), and every book implicitly teaches `place:<its id>`. Books (and notes) declare
`teaches`; puzzles and curses declare `hints`. The library keeps two sets of fact hashes:

- **known**: what was read, at any difficulty. Normal's hints ask this; it carries into NG+.
- **journal**: the Commonplace Book. Easy and Normal write a book's facts into it when it is
  read; on Hard it starts blank and only `OP_PIN` (key P while reading) puts passages in.

Hints are the Commonplace Book's (see "What a hint looks like"). Difficulty switches freely (key V,
`OP_DIFFICULTY`, host only); `lowest_difficulty` keeps the lowest ever used.

**The coverage rule** (`coverage_check`, `src/logic/knowledge.cpp`): every fact something
asks for must be taught by a book whose room is no later (data order = room order) than
the room that needs it. `mm_tests` runs it over everything the game ships, the writing
import included, so CI fails when content breaks it. (The writing stream's validator checks
the same rule on its YAML; the finer `not_from` rule is the continuity pass's.)

## Runs: seeds, the timer, splits, NG+ (GDD §4.13)

- **Seeds.** `OP_NEW_RUN(seed)` (or `MMLibrary.seed` in the level) lays out the mess: every
  loose item in a room with `mess` gets a position from that room's own PCG stream
  (`mess_seed(seed, room id hash)`), at the room's centre height, redrawn if inside static
  geometry, and falls onto whatever is below. A pure function of scene + seed: `mm_world`
  checks the same seed twice gives the same library and another seed another.
- **The timer** counts sim ticks (`run_ticks`), never wall time, so loads and a held sim do
  not count and a replay splits identically. **Splits** are recorded once per room the first
  time it is 100% restored, plus a final one when the wheel turns (the run ends there, on the ending committed to).
  The HUD shows time, difficulty (and lowest), seed, NG+ and the last split.
- **NG+** (key `-`): the host copies its knowledge, journal, abilities and bag, rebuilds the
  world from its scenes, then sends `OP_NEW_RUN(seed, 1)` and the carry as `OP_CARRY`
  commands. Currency and renown reset (the new-game ledger is granted again). Key `0` is a
  plain new run.
- **The rule that keeps replays cheap:** the only inputs to a run are its seed (chosen by
  presentation, then sent as a command) and the command stream. Nothing in the sim reads a
  clock or an unseeded random source.
- **The speed affordances** (GDD §4.13):
  - **Skip and fast-forward text.** Enter (`SkipText`) clears the message on screen. The settings
    menu's **Text** row is Auto, Normal or Quick; Auto is Quick in NG+ and Normal otherwise. Quick text
    holds a message 2 s + 12 ms a character (Normal: 6 s + 35 ms) and runs the portal fade in 0.15 s.
    All of it is presentation: `text_quick()` in `src/mm_settings.cpp`.
  - **Instant open and close.** A book opens and shuts on the tick `OP_READ` lands, with no animation
    (`mm_world` checks it).
  - **Remembered call numbers.** At NG+ the host gathers the id hash of every work catalogued
    (shelved in its place) or identified (read) this playthrough, and `OP_CARRY` 8 marks every copy
    of those works identified in the new turn, so their call numbers show whole, unread. `mm_slice`
    follows the Turning's handover: 357 remembered.
- **The run panel** (L, `RunPanel`; "Run Panel" in `tools/hud_ops.py`, drawn in `src/mm_hud.cpp`): the
  time and seed, each launch category labelled as `run_category_label` writes it (Any%, All Books with
  books catalogued of total, All Rooms with rooms restored of total, the ending), marked + / - once the
  run is finished, the musings found, and every split so far.
- **Replay files** (`src/mm_replay.cpp`): a run is its scene plus its command stream, so a replay
  is that stream written down.
  - **Recording:** a run's scene load (`request_run` arms it: keys 0, = and -, and the Turning)
    starts it. Every game command that executes is kept with its tick counted from the scene load.
    A quick load ends it, and so does a drop-in session. Every 10 s of sim, and once at the run's
    end, a checkpoint keeps the world's state hash, with the engine's absolute tick taken back out
    (FNV's last step inverted), since a scene load does not reset the tick.
  - **The file:** when the run finishes it is written to `mm/replay.mmr` ("MMR1": sim Hz, scene id,
    the commands as 7 × i32 each, the checkpoints).
  - **Playback** (K, `Replay`; only once the run in play has finished, so a run in progress is never
    thrown away): the recorded scene loads and each command goes back into its own tick at the
    start of the game's motion pass (the first game code after the engine's command phase).
    Live commands are dropped while it plays, and the camera follows the body. Each checkpoint is
    compared as it passes: "verified to the end", or the time it parted from the recording.
  - **Tests:** `mm_world` records a run's opening (a seed, walking, a difficulty change), plays it
    back past a checkpoint to the same place with a live command dropped, and checks that a
    tampered file is caught. Not yet driven in the browser: no e2e finishes a run.

## Simulacra and sessions (GDD §4.9)

`mm_peers.cpp` is the one file that knows whether the engine has drop-in sessions. CMake
defines `MM_HAVE_NET` when `bliss/game/game_registry.h` declares `game_register_peer_hook`
(the engine's late-join support); then the hook, which fires inside the tick a join or leave
executes on every peer, calls `simulacrum_join(slot)` / `simulacrum_leave(slot)`: a body from
the scene's `Simulacrum Template` with every host curse copied in, and on leaving its curses
merged back. The local body is `body_for_slot(world_net_local_slot())`; only the host saves.
Without sessions the game is single-player and the debug keys `]`/`[` take the same path.
`mm_world` fires the engine's peer event directly.

## The writing stream's data

`tools/import_writing.py` reads `writing/books/<room>/<id>.yaml` (schema 2),
`writing/facts.yaml` and the room index in `writing/rooms.md`, and writes the game's JSON
(rooms with `holds` ranges and `strata`, facts, one curse per distinct effect, books per
room). CMake runs it at configure time when `writing/rooms.md` and `writing/facts.yaml` are
in the tree (PyYAML needed; skipped with a warning otherwise) and embeds the output after
`project/data`. By hand: `python tools/import_writing.py --out <dir>`, then `MM_EXTRA_DATA=<dir> build/native/mm_tests`.

Mapping notes: the call number is derived from `stratum/class/division/mark/form`;
`{lore}`/`{Lore}` in text become the economy's lore-currency name and yields use the key
`$lore`; `hot`/`immovable`/`recursive` effects become the book's Forbidden handling; a book's
declared `room` names its home (rooms hold call-number **ranges**, `"6.70-6.79"`, and the
test checks they agree); `kind: document` becomes an item. Every effect id the game keeps is built: the curses `flees`, `heavy`, `scatters`, `darkens`, `attracts`, `repels`,
`whispers`, `hot`, `immovable`, `recursive`, `possesses`, and the boons `grants` and `auto-sort`.
The cut ones (`rewrites-card`; the boons `reveals-slot`, `lightens`, `lights-room`,
`extends-reach`) are dropped on import with a note and no longer parse in the curse table. A book
with two curses keeps the first today. Marginalia, `appears_when`/`arrives_when` conditions, `readable_with`,
variants and the text markup are carried as text, not yet acted on.

## Works and volumes (`writing/volumes.md`)

A room holds 40–60 **works**. A work is cut into **volumes**: each holds about three pages of its book's
real text, and a long book becomes a series. The loop is unchanged: shelving, restoration and puzzles work as
before, with more books.

- **The data:** `writing/works/volumes.json` (writing's `split_volumes.py`). `tools/import_writing.py` takes
  it for the **volume rooms** (`--volume-rooms`, today the Vestibule, the Reading Room, the Bindery, the Long Stair, the Map Gallery, the
  Chandlery, the Scriptorium, the Chronicle Stacks, the Orrery, the Still Room and the Cipher Cabinet). Each volume of a
  book cut into several becomes one game item:
  - its own id (`<book>.v<n>`) and title ("<title>, <numeral>");
  - its book's call number;
  - its text: the book's paragraphs `[a, b]`, counted as writing counts them;
  - the facts, clue, puzzles and margin notes that land in it;
  - its book's effects, arrival and seasons;
  - its book's read yield shared out across the volumes; it weighs at least 0.25 kg (see below);
  - `set` `{id: work, index: set index × 100 + part}`: the **shelf order** (ShelfKey `set_index`, after the
    mark). The sim's run check and the auto-sort use it.
  - `place_as`: the book's id. Every volume teaches and asks its book's one `place:` fact, so knowledge does
    not grow with the count.
  - `book` and `primary`: the alias. A rule, condition or puzzle naming the book finds its primary volume
    (`Catalog::find_item` / `find_item_name`), which is the one carrying its puzzles, else part 1. A
    `shelved: <book>` condition holds when **every** volume has been shelved (the series together); `read: <book>`
    once **any** volume has been read, and `holding: <book>` while any volume is in a hand.
  - A one-volume book keeps its id, with its set index scaled the same way.
  - A book writing marks `whole: true` is never cut (Wen's five threads and the Selvar coast sheets: each has one
    named place a puzzle counts, the five-slot shelf and the chart hooks).
- **The scene** (`tools/author_slice.py`):
  - A volume in the art bindings (`project/assets/binding_variants.json`) is `SM_Vol_<Format>_<T>` in its
    room's atlas material (`bind_<room>`, the work's tile as `variant`). Its numeral plate (`bind_numerals`)
    and its band (`bind_bands`, variant 0 "rubbed" today) go up the spine from `SOCKET_Spine` at
    `numeral_at` / `band_at` of the format's height. Cases, scrolls and tablets keep the blanks.
  - **Display works** (cover option B: `binding_variants.json` `display`): every volume of a
    `painted` one wears its book's painted cover (`cover_variants.json`, resident with its room) instead of the
    plain binding, so it reads face-out on a lectern, a desk or in the hand. A `pending` one keeps its binding
    until its painting is approved.
  - Book objects share the name "Book". The only per-volume string is MMItem's id.
  - A stratum's books run through as many of its standard cases as they need, the order carried from case
    to case. Those cases get their full colliders.
  - A room with oversize books but no oversize case (the Vestibule and the Reading Room) puts their places
    in its first free standard case, as one run (`shelf:<room>/oversize/*`), until art adds an oversize case.
  - An oversize case too small for a room's folios, tablets and scrolls (the Map Gallery's charts and atlases,
    the Bindery's petitions) goes on, in the same runs and order, into the room's other oversize cases, then form
    by form into its free standard cases (`Bays.room`); the author prints any book left without a place.
  - The Register Case has a slot per register volume.
  - Each room's mess comes from its own random stream (`mess:<room>`), half a metre apart; where a floor runs
    out (the Long Stair's landings), 0.3 m and then 0.22 m apart, reported, so no two books start in one place.
    One room's count never moves another's.
- **Counts today** (with the Orrery's works; at about 10 s a volume to find, take, walk and shelve, without upgrades):

  | room | works | volumes | tidy |
  |---|---|---|---|
  | Vestibule | 40 | 187 | ~31 min |
  | Reading Room | 59 | 227 | ~38 min |
  | Bindery | 60 | 220 | ~37 min |
  | Long Stair | 60 | 224 | ~37 min |
  | Map Gallery | 52 | 222 | ~37 min |
  | Chandlery | 57 | 243 | ~40 min |
  | Scriptorium | 56 | 227 | ~38 min |
  | Chronicle Stacks | 55 | 242 | ~40 min |
  | Orrery | 56 | 242 | ~40 min |

  The house is 2,481 items (MMItem and MMSlot caps 4,096; physics bodies 6,144, colliders 12,288, pairs 24,576). The sim judges every shelf run each tick: up to
  256 runs of up to 512 places (`src/mm_library.cpp` RUN_CAP / RUN_SLOTS; a slot past them is not judged, and
  `runs_overflowed()`, which the slice test checks, counts them).
- **Mass:** the engine caps no spin, so a very light, thin held body can overflow its integrator
  (rigid.cpp `q_normalize`). Volumes weigh at least 0.25 kg and the Tablet Vault's cords 0.2 kg.

## Bookcases and books from the art kit

The engine's importer skips the kit's `SOCKET_Row<n>` empties and `COL_*` proxies, so
`tools/kit_layout.py` derives the same facts from `art/kit_spec.json` with the arithmetic of
the art `build_bookcase.py` (it asserts the rows add up to the carcass the same way): per row
the form, the shelf top, the slot pitch and count (octavo 20, quarto 16, folio 13, tablet 26,
scrolls 12 cubbies), every slot's position, and the colliders (sides, back, plinth, shelves,
cubby dividers, cornice). Positions are bay-local, in metres, origin at the back-bottom centre,
front toward −Z, slot 0 at the left as seen from the front; the bay object is scaled by 10.

`bookcase_ops(layout, name, pos, rot, room, bay_for_row, slot_name=, run_name=)` returns the
op-protocol ops for a bay: the `SM_Bookcase_*` mesh, its colliders, and a HomeSlot per slot
with the rule `shelf:<room>/<bay>/<form>` (a row is cut for one form; `c` shelves on quarto
rows) and one run per row, left to right. A room script names slots and runs so its puzzles
can refer to them. `book_ops()` places a book as one of the five shared blanks
(`SM_Book_Octavo` … `SM_Book_Tablet`) with `MeshRenderer.variant` = its cover index (the
lighting branch's material variants), set only when the engine's schema has the field. A
dry run of a two-bay room (289 ops) validates against the engine. The graybox keeps its
gb_ boxes; the slice's bookcases use `bookcase_ops` and its books `book_ops` with the per-book cover indices.

## Co-op: nothing shared (GDD §4.9)

The host is the **exemplar**, a joiner a **fair copy**, leaving is **collation**. Each body has its
own knowledge (Normal's hints ask the body's own known facts; the HUD asks the local body), its
own hands and its own bag, and its own spells. Difficulty and the ledger are the house's.

- **Join** (`simulacrum_join`): a body from the scene's `Simulacrum Template` with a copy of the
  exemplar's knowledge and spells, the exemplar's curses, empty hands and an empty bag of the same
  size. A fair copy starts from a copy of what the exemplar knows at the split, then diverges (dropping the
  copy in `simulacrum_join` would start it knowing nothing).
- **Leave** (`collate_into`): known facts and journal entries (a union), spells, parts and upgrades
  (a union), and the bag's contents into the exemplar's bag while there
  is room; the rest is set down at the exemplar's feet. What it held is let go.
- NG+ carries the exemplar's knowledge, spells and bag size.

## The bag of holding (GDD §4.4)

Per body: `bag_slots` (0 until unlocked; it grows 4 -> 12 over the game, GDD: Wen's satchel from the Bindery, then more) and up to 20 items (12 slots plus Hoist's floating extra). It unlocks early and small — the
graybox's brass door gives 4 slots (`{"bag_slots": 4}` puzzle effect; a later effect or upgrade
grows it, never shrinks). Books and small items only: an item marked `"bulky": true` (furniture)
is refused. A bagged item is out of the world (inactive, mode `IM_BAGGED`, no physics) and saved
with the body. Key B: holding something puts it in; empty hands take the last out.

## Spells: workings = verb + matter (GDD §4.4; `writing/spells.md`)

`project/data/spells.json` is writing's grammar: **8 verbs** (draw, light, join, lift, seek, still,
send, guard) and **7 matters** (book, flame, thread, dust, weight, name, ink) in `spell_parts`
(`"kind": "verb" | "matter"`), and the **14 first spells** in `spells`: each a verb + a matter, an
`effect`, parameters (`range` m, `duration_ticks`, `count`), a `cost` per cast (teja and usually a
consumable), a discovery `reward`, `"found": true` for the third that no book suggests (a bigger
reward), and an **upgrade tree** of three minor steps (teja: reach, ease, breadth) and one major
(pamor, `"set": {"major": true}` plus parameters), each after the last. `spell_duds` names pairs
that are deliberately nothing with their own line (draw + name); any other pair: "The house does
not answer."

Composing a valid pair discovers the spell: its name, its reward, and its fact `spell:<id>` into
the body's Commonplace Book (hints, GDD §4.12); a discovery is a step of work for the clock.
Parts come from books (writing's `grants`, `params.parts` and/or `params.ability`), puzzles
(`{"learn": "lift"}`) and `spell_start` (the graybox keeper starts with draw + book). Ability ids in
conditions: `{"knows": "kindle"}`, and writing's `part:<name>` works too.

Effects built (`mm_bodies.cpp`): **Kindle** (light or snuff a lamp; count/major: every lamp in
reach), **Beckon** (a book into the hands from range), **Mend** (the held or targeted item is
whole: `IF_MENDED`, its curse let go), **Fasten** (pinned where it lies: no physics, curse asleep,
for a duration), **Gleam** (a marker glow, `IF_GLEAM`), **Sift** (counts what is out of place in
reach; `PlayerState.sift` for the shimmer), **Gather** (small loose things in reach to a heap at
your feet), **Levitate** (carried weight vanishes), **Hoist** (extra carry, floating, for a while:
temporary bag slots; when it ends the overflow comes down at your feet), **Settle** (every curse in
reach asleep for a while), **Douse** (a lamp out, or a hot book cool enough to hold), **Recall** (an
identified item to an empty correct slot; count/major: every one in reach), **Unveil** (hidden
writing: `IF_UNVEILED` and the flag `unveiled:<item id>`), **Ward** (one book's curse let go of every
body and asleep; major: everything in reach). A sleeping curse (`ItemState.still`) neither
triggers nor acts. Keys: 7 / 8 pick a known verb / matter, 6 composes, N picks a spell, Q casts at
what you look at, U buys the next affordable upgrade. Visual shimmer/glow is presentation still
to do (the flags are there).

**The settings menu** (`src/mm_settings.cpp`, `tools/hud_ops.py`; the node is still "Sound Panel"):
- **Keys:** M opens it. Up and Down pick a row; Left and Right step it (a bus by 10 %). With the pointer free, each row's − / + (or < / >) buttons do the same.
- **Rows:** Master, Music, Effects and Ambience, which are the engine's mixer buses (every room tone and bed is on Ambience; the shell keeps the player's levels in the browser), then **Gentle possession** (Off / On: `OP_SETTING` 0 for this body), **Difficulty** (Easy / Normal / Hard: `OP_DIFFICULTY`, the host's) and **Text** (Auto / Normal / Quick: this player's own, below). O and V still toggle those two as shortcuts; the key line names M settings only.
- **The mix is presentation**; the two settings are commands, so every peer applies them on one tick. It takes UI events only while it is open, so the shell's own menu keeps its events. While it is open the body is off safe ground (no possession episode starts).

**Novel's look:**
- **The pose is simulation:** `pose_of` in `src/mm_pet.cpp` picks it from the cat's mode: sit, stand, petted, fetch, loaf after a long sit, and the walk's four frames at 8 per second.
- **The static-pose backend:** today `pose_show` shows the art static pose meshes (`SM_Novel_*`, children "Novel Pose: …" of "Novel Form 0").
- **Skinned:** "Novel Form 0" is the art `SK_Novel` with an Animator. `pose_show` plays the clip its state asks for (`clip_of`): idle, walk (or trot when it fetches, pounces or comes), sit and loaf (held), petted, fetch. A scene with the art static poses (`SM_Novel_*` children) still shows them.
- **The Follower (engine follower support):** the cat's leader is the exemplar (`world_set_follower`: hashed, saved, in a join package). The game's doors are `MMDoor` commands of their own, so `use_door` asks `pet_follow_through`, which brings a body's followers through beside where it arrived (0.6 m to its right, 0.8 m behind). Between doors, the cat follows the keeper's trail as before.
- **Room boxes:** every room's Region box is `region.fit` to its colliders (pad 0.25 m) at the end of authoring, replacing the hand-set boxes.

**The Orrery's season dial** (from writing): once `orrery.turning` is solved, the sim turns "Orrery Season
Ring" (a child of The Orrery) a quarter turn a season, sweeping through the season's days (`season_ring_tick`).
Seasons only come and go; nothing in the game is triggered by one (GDD §6.1).

**Bells** (UK_BELL, `MMUse` kind 4): each use rings the bell, recording its `answer` for its group (`use`) in the library's last 16 rings. A use action of the group's own name, if there is one, gates the bells (the Music Room's knotted ropes). The condition `{"rung": group, "is": [0, 1, 2, 3, 0]}` holds when the group's latest rings were exactly those, in order: the drowned peal.

**Abilities** (Novel's tricks, GDD §4.15): a spell entry with no `parts` is never composed; an upgrade's
`"teaches": "<spell id>"` teaches it (the loader refuses one that names no spell). Effects `novel`
(Call: the cat comes to the caster), `fetch` (the next volume of the held or open book's `set`;
`duration_ticks` is the cooldown; major: from any room), `nose` (passive: the nearest unfound musing
page or `"secret": true` item in range, until it is in a hand (`IF_FOUND`); major: names the room),
`change` (Changeling, join + name: the next of the `pet` species). Nothing in the tree is cast (no Call, no Mouser, no Lap cat): Fetch happens of its own accord, its `duration_ticks` the
least gap between fetches (900, 600, 400), Long errands from any room. Between, Novel wanders, grooms and
naps, follows a body chosen at random every 30-90 s, and speaks at the Stack doorways; it carries into
NG+ awake. The cooldowns are the cat's; the numbers the caster's.
`"pet": { "species": [{id, name}], "lines": { "stuffed" | "wake" | "pet" | "nose" | "nose_far" |
"fetch" | "fetch_none" | "refuse" | "mouse" | "lap" | "sleep" | "call" | "change": [text] } }` —
writing's lines, taken in turn, `{}` the thing a line is about (never a format string).

## Currency: teja and pamor (GDD §4.5)

Teja is earned (reading, first correct shelving, puzzles; a book's `$lore` yield is teja); it
**refines** into pamor (`economy.refine`: 5 teja → 1 pamor; key Y) for room openings and major
upgrades. *Wahyu* is gone from data and UI.

## Time: days and seasons (GDD §4.14; `writing/seasons.md`)

**The clock runs with play time**: sim ticks, idling included, a **36-minute
day** (`calendar.day_minutes`). The keeper's bed (`{"sleep": 8}`) moves it eight hours on. Sleeping at the cot (`OP_SLEEP`, the host) jumps to the next
dawn; nothing else does. **6-day seasons**, a **24-day house-year**, and the game **opens on the
4th day of autumn** (`"start": "autumn", "start_day": 4`; NG+ starts there again). The clock is
the house's, so seasons follow the exemplar; fair copies live in its day. (`"steps_per_day": n`
would make only work move it: `clock_progress()` is called on reading and shelving rewards,
discoveries and puzzles; it does nothing with the tick clock.)

**The atmosphere** (engine atmosphere, auto-detected as `MM_HAVE_ATMOSPHERE`): every tick the
library hands the scene its hour and season, `world_atmosphere_set(milli_hours, milli_season)`
(season 0 winter .. 3000 autumn, moving smoothly through each season's days); the authored
Atmosphere keys (the editor preset "Day & Seasons") decide the look.

**Light in the sim, never from pixels.** A dusk-beam puzzle asks a condition: `{"beam": {"window":
"<object>", "target": "<object>", "hours": [17, 20], "reach": 6, "width": 0.8, "sweep": 40}}`.
Between the hours, light comes through the window object along its forward (+Z), level, swept by
`sweep` degrees across the band; the target is lit if it lies ahead within `reach` m and within
half the `width` aside. Fixed-point, from the clock and positions only. (Put the window object at
the root or under an unrotated parent: its own rotation is the beam's.) The shafts on screen are
presentation following the same clock.

Conditions read it: `{"season": "winter"}`, `{"day_at_least": 3}`, `{"hour_between": [17, 20]}`
(wrapping past midnight) and writing's phases `{"phase": "dawn|day|dusk|night"}` (05-08, 08-17,
17-20, 20-05). Items with `"seasons": [...]` are in the world only then (until handled), each from
a **seeded day of its season** (`seasonal_arrival_day`: the run seed fixes the arrival order); a
missed season comes round again. `time_of_day_milli()` is for lighting; on Simple lighting the
library tints the Environment sky by it. The HUD shows the day, season and hour. No fail state.

Other writing atoms (the importer converts `appears_when` / `arrives_when`): `{"knows": id}` (any
body), `{"shelved": item}` (correctly shelved once), `{"ending": "any" | id}`. A book with
`"arrives_when"` is not in the mess: it appears where it was authored (the Book Drop) the first
time its condition holds, and stays.

## Speedrun categories (GDD §4.13)

`run_record()` gathers what classifies a run — seed and set/random, the lowest difficulty used,
NG+, books catalogued of total, rooms restored of total, the ending reached and the time — and
`run_categories()` says which launch categories it qualifies for (Any%, All Books, All Rooms,
per-ending), labelled like "All Books · Normal · set seed". `OP_NEW_RUN` takes bit 1 for a set
seed (key `=` uses the data's `runs.set_seed`); an effect `{"end_run": "<ending id>"}` tries that
ending (each try supersedes the last). Completing the house ends nothing by itself: it opens every
ending (`wheel_ready`, flag `wheel-ready`), and the next ending tried commits: the run finishes on it and the wheel turns
(flag `wheel-turned`).

## What a hint looks like (GDD §4.12)

There are **no HUD hints** on any difficulty (`MMHud.hint` stays empty). Hints live in the **Commonplace Book** (J), one
section per room: the room you stand in first, then every room entered (`LibraryState.rooms_seen`, set twice a second
from where the bodies stand). Each section holds the player's own notes (`mm.notes.<room>`; the typing field waits on the
engine's text area) and, on Easy and Normal only, what is noted automatically: the room's details once entered
(writing/journal.yaml `details`, imported as messages `jy.d.<room>.<n>`) and the knowledge read that the room needs
(`FactDef.needed_in`; the line is journal.yaml's `read`, `jy.r.<fact>`, with its book's title). Hard: notes and pinned
passages only, and no hints. Difficulty is fixed at New Game (the title's card). What no listed room needs goes under Lore.

Two forms, both `OP_HINT` (a = puzzle, b = form), any body's (its own knowledge, the house's teja):
- **Form A, the next step** (b 0): writing's explicit steps (facts.yaml `puzzles:`, imported into facts.json `steps`,
  `PuzzleDef.step_line/step_needs/step_done`), given one at a time into the room's section under the puzzle's name.
  `next_step` is the first after those given (`hints_bought`) whose `done` note does not already hold (`step_done` reads
  `read:`, `book_shelved:`, `flag:` and `ability:` clauses, joined by `&` or `|`; anything else waits to be asked for). A
  step is given only when every fact it `needs` is read by the body or a book teaching it stands in its own place
  (`hint_step_ready`, `fact_shelved`). A silent puzzle has no steps until found (`puzzle_found`: a step done, or a fact it
  needs, not the Order's own, read). Asked for with **Enter** in the Commonplace Book. Easy free; Normal 5, 10, 20 teja
  for each further step paid on the same puzzle (`steps_paid`).
- **Form B, the book that knows** (b 1, **H**, anywhere): the nearest unread book in an open room among the next step's
  `books` (writing's list of the books that teach its `needs`; else any book teaching the first unread one) is lit for that body (`PlayerState.hint_book`, `hint_until` 90 s),
  in the hover's brass, breathing, until read. Easy free, Normal 3 teja. Lines: panel-texts `highlight.*`.

The puzzle is the one looked at last if it is in this room, else the first unsolved one here with a step left
(`hint_puzzle_in`). The section you stand in shows the offer and its price, or that it waits on reading.

## The books are the source

- **The New Year's page** (loop-stack.new-year): the tear is an effect `"tear": <item id>` (`IF_PAGE_OUT`: the book is torn
  again); Mend, or a press's mending recipe, sews it back in (`item_mended`) and sets `<item id>.sewn`, which the puzzle waits on.
- **The bed made** (keepers-bedroom.made): both pillows and the flag `cat-on-pillow`: LMB on the stuffed calico sets it on
  the pillow; awake, Novel hops onto the made bed by itself in the bedroom.
- **The trays** (tablet-vault.trays): every tray holding exactly its own tablets, i.e. the vault 100 % (the end tray is not
  counted).
- **The Lead Stack**: once Levitate is known, Lead books carry normally (`ward.when: knows levitate`); the Release gates nothing.

## Reading, shelving and lighting behaviour

- **Spine out.** Shelf slots stand at their case's own yaw (a case's front and a volume's spine are both its local -Z),
  and each row is packed by the volumes' real thickness, side by side in volume order (`Bays.fill`, `book_thickness`;
  scrolls keep their cubbies). `Bays.capacity` simulates the same packing, so a run never runs out of places. The
  Register Case and Flett's year shelves stand spine out too. The Shelf Marker is a volume (`SM_Vol_Octavo_28`).
- **The row outline.** The "Shelf Row Light" is gone: the art emissive frames ("Shelf Row Frame o/q/f/t/s") stand at the
  front edge of the held book's row, at its case's centre line and turn (`src/mm_player.cpp` `light_row`,
  `row_frame_shown()` for the tests).
- **The edge hint (a glow).** On Easy and Medium (never Hard), while a book is held and its shelf is out of view, the
  screen's side toward the shelf glows: a soft amber band along the whole side, strongest at the edge and fading inward,
  deeper and brighter the further the shelf is out (just past the view's edge, faint; 60 degrees beyond or behind, full).
  Left or right, and above, each its own band, so a shelf off to one side and above lights both and they blend at the
  corner. A shelf below the view (a low row at the feet) lights the bottom, fainter and shallower than the other sides (under the held books). Each fades in and out over 0.25 s. `logic/knowledge.h` `edge_hint` (unit-tested) decides whether; `src/mm_hud.cpp` draws the bands at run time
  (sprites `hud_edge_glow_{l,r,u}`, art/tools/edge_glow_sprites.py); the authored marks `edge_l/r/u/d` stay hidden.
  Checked in Edge by tests/e2e_edge_glow.js (Easy against Hard, the same views).
- **The mess.** Every strewn volume lies flat, a few degrees off true; three or more piles a room (4 to 12 a pile, each
  book a little askew; from thirty books one pile toppled in a fan), the rest alone; specials set down at a spot lie flat
  too. From the room's own pose stream, asleep until touched, reachable (a pile is taken from the top). Checked in
  mm_slice: none upright, the piles, all within reach. (Open face-down needs an open-book mesh; books on desks and chairs
  need surface heights: not yet.)
- **Every shelf place reachable** (mm_slice's reach audit, a CHECK): for every shelf place in the house, an open side, a
  floor or gallery to stand on there, room to stand, within the hands' 2.6 m reach of the eye (standing or crouched),
  and nothing in the way.
- **No overlapping cases or furniture** (`tools/check_overlaps.py`, the CTest `mm_layout_overlaps`): the art layouts'
  footprints (the kit's collider boxes, or `art/layouts/footprints.json`), turned by yaw, no two overlapping in plan.
- **The thresholds' rings** are authored hidden and shown only with the debug line on ("Portal Threshold").
- **The Undercroft trapdoor** ("Undercroft Trapdoor", closed and walkable, and its open pose) opens with the Cellar
  Archive's unlock (`rooms/trapdoor.json`).
- **Daylight follows the clock** in every room: the skylight and window fills as well as the bedroom's window
  (`daylight_tick`), so Flett's beam shows at night.
- **Novel's mouthful** wears the carried volume's own mesh, binding and variant at true size, gripped by the spine.

## Doors and gates

Each door is gated per connection: the first room opens the second at about 25 % restored, the ordinary doors at about
50 % of the room they leave, and later doors on the house's overall completion, `{"library": N}` (every room of the
index: its places put right, in percent; `library_pct_now()`). The Closed Stacks open on their spells (Ash Douse, Lead
Levitate, Loop Fasten; the Lodestone's filings wall on Quell, whose Minority Report lies beside it in the Tablet Vault),
and the Turning on everything. The table as applied (act1-5.json, slice.json):

| Door | Needs |
|---|---|
| Vestibule -> Reading Room | the Short Key shelved + Vestibule 25 % |
| Vestibule -> Long Stair | the East Lobby lamp lit + Vestibule 50 % |
| Bindery -> Chandlery | Kindle + Bindery 50 % |
| Reading Room -> Scriptorium | renown 2 + Reading Room 50 % |
| Long Stair -> Chronicle Stacks | rooms 1-7 each 50 % |
| Map Gallery -> Orrery | renown 3 + Map Gallery 50 % |
| Scriptorium -> Cipher Cabinet | the card + renown 4 + Scriptorium 50 % |
| Long Stair -> Dream Gallery | renown 4 + house 20 % |
| Chronicle -> Counting House | Chronicle 50 % + 5 pamor |
| Chronicle -> Hearth Hall | renown 5 + house 25 % |
| Orrery -> Lens Room | renown 6 + the ninth register + Orrery 50 % |
| Hearth -> Chapel | renown 7 + house 30 % |
| Music Room -> Little Theatre | renown 8 + house 35 % |
| Vestibule -> Catalogue Hall | renown 9 + every Act II room 50 % + house 40 % |
| the Cellar Archive (its unlock) | the bag + house 45 % |
| Cellar -> Tablet Vault | renown 10 + the aisle pumped + house 50 % |
| Cellar -> Ash / Lead / Loop | Douse / Levitate / Fasten + renown 11 / 11 / 12 + the aisle pumped |
| Tablet Vault -> Lodestone | Quell + house 60 % |
| Vestibule -> Returns | the registers complete + house 75 % |
| Flett's Shelves (its unlock) | clue C-26 + house 80 % |
| the Turning | every room 100 % |

The debug door `OP_DEBUG_SHELVE` (121: the room the body stands in shelved until b % restored) is for the e2e tests.

## Hover names, examine lines, the mouth and the beam

- **Look texts** (`writing/look-texts.yaml` → the import's `looks.json`, data `"looks": {"puzzles": {id: {name,
  examine}}, "items": {...}}`, `Catalog::looks`): the hover shows only a thing's NAME and its action ("Register
  Case      [F] examine"); flavour is the EXAMINE line, on F. A puzzle's look names its prompt object (solved or
  not); an item's look names a thing that is not a book (a book keeps its title and F reads it). An id the data
  does not have is skipped and counted. `src/mm_hud.cpp` `display_name` / `examine_text`.
- **Novel's mouthful** (`src/mm_pet.cpp` `apply_look`): while it carries a fetched book, "Novel Mouthful" is drawn
  at the shown form's `SOCKET_Mouth` (engine Attach, from the tick), following the posed jaw. The carried item
  itself stays out of the world.
- **Flett's lamp beam** (rooms.md 30: the great lens turns): a lamp may have a "<lamp> Beam" SpotLight child
  (`author_slice.py` `lamp(beam=...)`, the Lamp-Room Lamp's in `rooms_act5.py`). It is on while the lamp burns
  and the sim turns it once in twelve seconds from `run_ticks` (saved, the same on every peer), 15 degrees down.

## The Wheel: margins, musings, endings (GDD §6.1)

**Margins.** A book's `marginalia` (writing's schema: `hand`, `after_paragraph`, `text`,
`appears_when`, `clues`; the importer turns a tome's chapter-relative paragraph into one of the
joined text) load as `Catalog::notes`. When a body opens the book (and every half-second while it
reads) `notes_refresh(item, body)` decides which show **to that body** (`PlayerState.reading_notes`,
a bit per note): `{"knows": ...}` asks the reader's own knowledge (nothing is shared), world
conditions are the house's. A note that shows sets its clues' flags (`clue:C-nn`). The plain
reader sets the notes after their paragraphs as quotation lines labelled by hand; the rich reader
gives each its own paragraph in the hand's style (`{hand:<id>}` in the markup becomes
`<p=hand_<id>>`). `wheel.hands` is `"id": "label"` or `{label, font, color}`: the font family and
ink of each hand (art picks the faces). **Green is the player's own hand**, so the Commonplace
Book is written in `hand_green` too. `flett` is the beloved keeper's pencil (Morgan Flett, the Eleventh Keeper).

**Musings.** `wheel.musing_hands` (`["pencil"]` until writing names the beloved keeper's hand):
every note in such a hand, and every item marked `"musing": true`, is a musing. One found (read
while it shows) goes into `LibraryState.musings`; `Catalog::musings_total` counts them all.
Conditions: `{"musings": "all"}` or `{"musings": n}`, and `{"rooms_restored": "all"}`, so the
hidden ending is data: `{"all": [{"musings": "all"}, {"rooms_restored": "all"}]}` with
`{"end_run": "turn-together"}`. The run record carries musings found / total.

**Endings.** `wheel.endings`: Write back, Hold the wheel, Turn together (`"hidden": true`). An
`end_run` effect must name one of them (when the list is given), and the run's closing line names
it. **They are chosen in the Returns** (`project/data/rooms/act5.json`, writing/rooms.md 28): Write back is a use at the
ledger stand (the Commonplace Book stays in hand: its last page is laid as text), Hold the wheel the ribboned Return Rite
set in the slot's lip (the end-ribbon carried lets it stay there), Turn together a second ledger use that shows only once
every musing is found and every room restored. **They are not exclusive**: on one save
they may be tried in turn, in any order, as often as you like, before the wheel turns. Each try's `end_run` sets
`LibraryState.ending` (the last tried supersedes) and `flag:ending-reached`, which only opens the outer doors and locks
nothing out. Write back and Turn together are ledger uses (each laying is a try). Hold the wheel is a puzzle with
**`again`** effects: a solved puzzle's `"again": [effects]` fire each later time its `when` holds afresh (false, then
true: the rite set at the lip again), so a second hold tries the ending again but shows no second moment
(`LibraryState.again_held`). The run ends, and the last ending tried lands, only when the wheel turns (`FX_TURNING` calls
`run_finish` on `ending`); after that no try changes it. The ending pencils are beats, not marginalia: cards the puzzles
show ("Oh. There you are." at the first hold; "It came." when the library completes with Write back the last tried,
`{"ending": "write-back"}`). The first try opens the outer doors (a **sealed** door opens once its lock holds) on your timeline's wing; its last shelf
completes the library, `house.turning` sets `turning`, the host asks for NG+ carrying the ending (OP_CARRY 7), and the
next turn begins at the bridge.

**Documents** are the art own sheets (`SM_Doc_<Name>`, their text set in the writer's hand; sized from art/textures/props/documents.json), a generic card only where art has none.

**Novel's places** (writing/novel.md, Following): a room may keep a "Novel's Place" (sit) or "Novel's Place (lie)" object; while the keeper is in that room the cat goes there and stays, facing the place's -Z: just inside the Ash Stack's anteroom, lying across the Loop Stack's threshold, by the Returns' chair facing the slot.

**Novel's other kinds**: Changeling's hare, barn owl and red fox are the art skinned SK_Novel_Hare / _Owl / _Fox on the small-quadruped rig, with the cat's clips; `pose_show` plays the clip on the form of the kind it is now.

**Restored Stacks look restored**: a puzzle swaps a room's restoration groups (an MMReveal parent): the Ash Stack's red trench glow for a plain light (`ash-cooled`), the Lead Stack's bowed floor for level stone (`floor-level`), the Loop Stack's snow off the sills (`year-turned`).

**Pointing a client's eyes** (tests, tools): `Module._mm_debug_look(yaw_milli, pitch_milli)` sets the local look (presentation; pitch down positive); the next frame sends it as an ordinary intent. e2e_novel aims at the cat with it before petting and checks its focus line, `Novel [LMB] pet`.

**A book's own clue** (writing's `clues`, the import's `mystery`, for books and documents alike) is found when it is
read: the flag `clue:C-nn`, as a margin note's clue is when it shows (C-26 opens Flett's shelves, C-29 brings your
register to the Drop).

**The house's flags writing relies on.** The importer writes `puzzles.json` with
`house.three-stacks` (Ash, Lead and Loop all restored sets `three-stacks`). Room-index keys the game
does not use (`keepers_timeline`, `source` ...) are ignored. No room is optional: the
Lodestone Stack is required for the library to be complete, and a room carrying `"optional"` is refused at load.

**The epilogue wing.** Writing's `own-timeline-wing` (`post_game: true`, holds `0.00-9.99`) imports
with `"unlock": {"ending": "any"}`; a holding range may now cross classes (`shelf_ranges_parse`).
**Nothing assumes the book list is closed**: the catalogue holds 4096 items, 96 rooms, 256 puzzles,
8192 facts and names, 8192 margin notes, and texts grow as loaded (to 64 MB); a body's known facts
1024, journal 768; the house's flags 384, solved puzzles 256 (the puzzle bitset widened to match),
splits 96, musings 256. Counts in the run record are counted from the scene, never fixed.

## The sim rate: 30 Hz

`project.json` `sim_hz` is 30. **Data times stay in tenths of a second**: every `*_ticks` field
(curses, spells, possession, the calendar's day) was written at 10 Hz and is read through
`T10(tenths)`, which turns it into this project's ticks; the game's own constants go through it
too, and `clock_rules()` is the calendar scaled. The world test runs at the project's rate
(`MM_SIM_HZ` overrides it) and speaks tenths of a second (`ticks(n)` = n frames of 100 ms), so it
passes unchanged at 10 and 30 Hz.

## Shelved books are static

A book set into a HomeSlot snaps to the slot pose (`physics().place`) and is **static**:
collidable, not movable, right slot or wrong (a wrong one snaps the same way and the slot reports
`wrong`). It becomes a rigid body again only through `physics().unplace`: when it is picked up, or
pulled down by Possession. The Simple adapter already treats slotted items as fixed (the step and
impulses skip them); the Advanced adapter does the dynamic/static conversion.

**Throws are capped** (`MM_THROW_MAX_MMS`, 6 m/s until physics publishes its safe speed at 30 Hz):
`throw_body` shortens any faster throw, and Possession's flings go through it.

## FX: particles and decals (engine atmosphere; presentation)

The Advanced lighting model draws them; the Simple one draws none, and nothing the sim decides
reads them. An item's child emitter named **"<its name> FX"** is switched on by the library while
its curse holds, while a hot Forbidden book is out of its slot, or while it gleams (written from
the sim like a lamp's Light, so every peer agrees). `fx_burst(entity, n)` puffs an object's FX
emitter (`world_particles_burst`): a curse or boon taking hold, a spell cast (at the caster's
"<body> FX" and the target's), a Possession throw. `tools/author_graybox.py` authors them when the
engine's schema has `ParticleEmitter` and `Decal`: the Magic Wisps preset (renamed from Curse Wisps) on cursed books, Embers (and a Soot
decal on the floor) for the hot Forbidden book, and spell sparks at the keeper's hands.

## Possession: a curse that drives the body (GDD §4.10; pacing `writing/bible/forbidden.md` §4)

**Writing's pacing is the default** (a `possesses` curse with no numbers): a 10 s grace after
pickup; an episode every 25-40 s (seeded) lasting 2-4 s, never more than 15% of the time held; no
episode while a page is open (it waits); one act per episode by how long the book has been held:
**Lean** (under 30 s: a few slow steps and a turn, toward `toward` if the curse names an object),
**Walk** (under 90 s: walk, then drop the book or pick up one more), **Seize** (unshelve one
correctly placed book within reach into an empty wrong slot near by, neatly and without a
misshelve, or toss one light loose thing). Anything it moved glows for 30 s (`ItemState.glow`,
the item's FX). **Letting go always works**, mid-episode (the guaranteed out). **The counter**:
`ends: counter:<item>` (the dead chain): a body carrying that item in its bag is never taken, and
its curse does not trigger for it. **Quell** (still + ink, the 15th working) silences the book
for 60 s. The numbers can still be given (`period_ticks`, `fit_ticks`, `grace_ticks`, `every_ticks`,
`actions`): then those acts, every `every_ticks`, as the test curse does. **Letting go mid-episode
means holding Drop for a second** (a tap is refused then; the client sends `OP_PLACE` with b = 1
after the hold). **Gentle possession** (accessibility, per body, `OP_SETTING` 0, on the settings
menu, O as a shortcut): an episode still comes and its act still happens (with the glow), but the
camera, the walk and the player's own commands are never taken. **Safe ground**
(`possession_safe_ground`): an episode that falls due waits while a page is open, while a menu or
the journal is open on that body's screen (the client sends `OP_SETTING` 1 with the state on a
change; the sound panel and the journal count), while the body falls, or while the ground 0.7 m out
in any of four directions lies more than 0.3 m below the feet (the stairs, a stairwell's head, a
gallery's edge; a loft ladder's top is a gallery's edge, since the keeper never climbs). Mid-episode
the forced walk stops at such a drop ahead (the turn goes on). **A fair copy takes the book**:
another body's grab of a book held by a body in a fit of its possession takes it out of those hands
and ends the fit; the taker carries the curse from its own grace. A book in hands at peace cannot
be taken.

The mechanism:

The fourth Closed Stack. A curse of kind `possess` (`"trigger": "carry"` typically) on a body
runs `possession_tick` before the body walks: every `period_ticks` a **fit** of `fit_ticks` takes
it (after a grace of period - fit). During a fit the player's walk and look are replaced by the
curse's (`drive_f/drive_s/drive_turn`; the client's camera follows the body's yaw), their own
hand, bag and spell commands are refused ("Your hands are not your own."), and every
`every_ticks` it does the fit's act, chosen from `actions`: **walk** (only the forced walk),
**grab** the nearest loose book, **drop** what it holds, **unshelve** the nearest correctly placed
book, **throw** what it holds (or something near) at `magnitude` m/s through the physics adapter's
`throw_body` (capped at the safe speed). Everything is in on_tick and seeded by the run seed, the body and the tick, so every
peer sees the same fit. Letting go of the book (or a throw of it) ends a carry possession; a Ward
lets it go too. Writing designs the pacing (period, fit, acts, ward); `gb.possession` in
`curses.json` is the test's.

## The graybox room

`project/scenes/graybox` — the Reading Room (two bookcases with five ordered runs, an
oversize table, a reading desk with a lamp, a key plinth, a brass door) and the locked
Annex: 19 test books (`project/data/books/graybox.json`, graybox test data, not canon),
3 items, 19 HomeSlots, 2 lamps, puzzles of each tier (explicit: the Key of Hours opens the
door; hinted: the Keeper's Note and Talos's gap; silent: the Divergent run complete under a
lit lamp opens a niche, and a second one reveals writing on the wall), every curse and
boon, two Forbidden books, a simulacrum template, the HUD.

Rebuild it (dev server running, token in a file):

```powershell
python tools/gen_graybox_meshes.py --token-file <token.txt>
python tools/author_graybox.py --token-file <token.txt>
```

Play: build the web target, `python bliss/server/serve.py --root ../build/web/bliss --port 8315`
(from `bliss/`), publish the project, open `/game.html`. Keys: WASD, C crouch,
right-drag or arrows to look, LMB/E take-place-kindle, G set down, R/T turn, F read,
wheel distance, 5/9 quick save/load, `]`/`[` summon/dismiss a simulacrum, `` ` `` debug.

## The vertical slice (PLAN §8 M4; GDD §4.1 "Room scale and portals")

`project/scenes/slice` is the game's start scene: **rooms 1-16** of `writing/rooms.md` at the
scale (the vertical slice, rooms 1-3; Act I's rooms 4-7; Act II's Chronicle Stacks, Orrery, Still
Room, Cipher Cabinet, Dream Gallery, Memory Theatre, Counting House and Hearth Hall; Act III's Lens Room), built from **the art block-outs** (`art/layouts/<room>.json`: every piece of the big-room kit
placed, its portals, its lights), dressed with writing's 191 books for those rooms as rigid bodies.
The graybox stays as a test scene. Screenshots from headless Edge (`tools/slice_tour.js`), one or
two a room: `docs/img/slice_vestibule.png`, `slice_vestibule_gallery.png`, `slice_reading_room.png`,
`slice_reading_room_west.png`, `slice_bindery.png`, `slice_long_stair.png`,
`slice_long_stair_landing.png`, `slice_map_gallery.png`, `slice_chandlery.png`,
`slice_scriptorium.png`, `slice_chronicle_stacks.png`, `slice_chronicle_cage.png`, `slice_orrery.png`,
`slice_still_room.png`, `slice_cipher_cabinet.png`, `slice_dream_gallery.png`,
`slice_memory_theatre.png`, `slice_counting_house.png`, `slice_hearth_hall.png`, `slice_lens_room.png`.
Rooms 4-8 are built by `tools/rooms_act1.py`, rooms 9-13 by `tools/rooms_act2.py`, rooms 14-16 by
`tools/rooms_act3.py` (all called from `author_slice.py`); their rules are
`project/data/rooms/act1.json`, `act2.json` and `act3.json`.

A layout is in Blender metres (north +Y, east +X); the author script maps a piece at (x, y, z) to
engine (ox − x, z, y) with the same yaw, where ox is the room's place on the 250 m grid
(Vestibule 0, Reading Room 250, Bindery 500 ... the Chronicle Stacks 1750). Layout portals become `MMDoor`s (spawn at the
layout's `spawn_m`, facing into the room); skylights and windows become fills, a noted point light
becomes its named lamp (desk lamp, hearth, paste-kitchen lamp), `kindle` lights become the room's
kindle lamps. The game's own objects (cases' slots, the register case, the lectern, the press, the
niche, the cot, the hopper, the globe's date wheels, the chart rail's hooks, the ink rack's wells,
the cage's lock wheels ...) are placed against the layout's pieces (`Room.find`) at the SOCKETS art
put in the piece (`tools/kit_sockets.py` reads them out of `project/assets/models/<piece>.glb`).

**Rooms are separate, distant places** in the one scene (room n of the index at x = 250 (n - 1)),
each a subtree under its root object. **Doors are portals**: an
`MMDoor` end names writing's door graph (`writing/rooms.md` "Door graph", imported as
`doors.json`); taking it (the take key) checks the graph's lock and puts the body at the other
end with the engine's `world_teleport` (the hold carried across), facing into that room, what it
carries with it; the frame turns the eyes and fades up from black (0.45 s) once the room
is in (4 s at most; `src/logic/passage_fade.h`). Audio's portal
sequence plays (`portal.oak.open`, `portal.through` at 350 ms, `portal.oak.close` at the far door
at 900 ms). Sealed doors and doors into rooms the slice does not have say so.

**Each room is an engine region** (with `MM_HAVE_REGIONS`): the
room's root carries a `Region` (auto control, the box round its pieces), the engine wakes the
region a body stands in and freezes the rest (no physics, drawing, lights, particles or sound;
their state kept), and the rooms pass reads occupancy back (`world_region_awake`). In co-op every
room holding a body is awake. A dormant room's components never start until it wakes, so the
game starts what it finds unstarted at the top of the tick (`ensure_started`), and asks
`in_world(e)` (active and not frozen) where it used to ask the active flag. Built against engine
main (no regions) the same code falls back to the active flag: the rooms pass sets the occupied
room's root active and the rest inactive, and a held item is moved to its holder's room
(`item_to_room_of`). **Reverb per room**: the author script gives each room's region an
`AudioReverb` from audio's preset (`audio_cues.json` rooms.<id>.reverb, `reverb.presets`: the IR
clip, wet, RT60 mid as the decay, pre-delay; a lowpass per preset, books soak up the highs) — the
Vestibule, the Chandlery and the Scriptorium `tall_hall`; the Reading Room, the Bindery, the Map
Gallery and the Chronicle Stacks `gallery`; the Long Stair `stone_vault` — and every alcove and
carrel a `small_study` zone of its own (`reverb.zone_kinds`; the smallest zone holding the
listener wins). Each room's music layers and its seasonal beds come from the same file's
rooms.<id> (`layers`, `beds`, `floor`). Seasons in rooms 4-8 are audio's beds and the house's sky:
writing/seasons.md has seasonal content for rooms 1-3 only.

| Room | Size | Floors and rooms within | Portals |
|---|---|---|---|
| The Vestibule | 20 × 16 m, 9 m | a U gallery at 3 m (west, north, south) up twin stairs either side of the outer doors; the drop room behind the west wall (the hopper); the porter's corner (the cot: the porter's armchair; the oilskin's peg); the east lobby (one lamp) | north arch → Reading Room; east lobby → Long Stair; gallery north door → Catalogue Hall; undercroft stair → Cellar Archive; drop-wall door → Returns (sealed); outer doors (sealed) |
| The Reading Room | 36 × 14 m, 9 m | a gallery at 3 m round north, east and south (its bay holds the two thrown books; the broken ladder); six carrels on the south wall with the six lamps; the window bay at the west end (the desk's place, the soot writing, the oil cupboard); the inglenook; a 20 m dark passage off the east end (two lamps) | south arch → Vestibule; passage end → Bindery; gallery back stair → Scriptorium |
| The Bindery | 18 × 14 m, 6 m | the drying loft at 3 m over the bays (its ladder a portal within the room, `bindery.loft-ladder` in `slice.json`); the long bench under three skylights; the press bay with the niche behind the press; the thread cabinet; Wen's corner; the paste bench; the drying lines (beeswax) | west door → Reading Room passage; back door → Chandlery |
| The Long Stair | 16 × 16 m, 18 m | four landing rooms at 3, 6, 9, 12 m (north, south, north, south), each with its division's cases; the four flights of the spiral are portals within the room (`long-stair.flight-1..4`, act1.json; the second locked by the toppled case); the seventh step; the game's door landings under the landing-3, landing-4 and top doors | foot → Vestibule; landing 3 → Chronicle Stacks; top → Map Gallery; landing 4 → Dream Gallery (unbuilt) |
| The Map Gallery | 50 × 12 m, 9 m | the globe rotunda (the globe and its three date wheels), the plan-chest alcove (drawer four stuck), the chart rail (five hooks), the folio stacks (oversize), the chart loft up a ladder (a portal) | east → Long Stair top; globe end → Orrery (unbuilt) |
| The Chandlery | 20 × 14 m, 6 m | the hearths and vats (the station), the dipping racks, the candle tree (four holders), the mould pantry (the good spares, a brazier under the shelf), the wax-store loft up a ladder | draught door → Bindery; flue door → Still Room (unbuilt) |
| The Scriptorium | 20 × 16 m, 9 m | the four-seat desk (the station; three stools pushed back, one tucked in), the ink rack (four wells), the press cupboard (its door drawn with a keyhole), four carrels, the exemplar gallery at 3 m up the grand stair | stair head → Reading Room gallery; press door → Cipher Cabinet (unbuilt) |
| The Orrery | 20 × 18 m, 9 m | the brass circle under the round skylight (the orrery belongs there; it starts shoved under a case), the ephemeris desk, the observing gallery at 3 m up a grand stair | west → Map Gallery globe end; dome stair → Lens Room, clock door → Automaton Workshop (unbuilt) |
| The Still Room | 16 × 14 m, 6 m | the range: three alembics on their stoves (the middle one cracked), the drawer wall (four keepers' hands), the seed press, the drying racks, the herb loft up a ladder (a portal) | range door → the Chandlery's flue |
| The Cipher Cabinet | 16 × 14 m, 9 m | the drawer wall (26 wardrobe-sized drawers: the art oversize cases), Jaladri's inner cabinet (its vault door and four word-tiles), the desk alcove (the cipher wheel, the Seventh's sheet, the chair nobody sits in) | panel door → the Scriptorium's press |
| The Dream Gallery | 40 × 12 m, 9 m | six curtained alcoves with daybeds (the sleeping lock in alcove 3), the glass case, the painted ceiling's twelfth panel over its door | stair door → Long Stair landing 4; twelfth-panel door → Memory Theatre |
| The Memory Theatre | 16 × 16 m, 15 m | the stage; seven tiers of painted-door loci, 1.5 m apart, each a gallery ring (ladders between: portals); the empty locus on tier 4, the window locus on tier 7 | stage door → Dream Gallery |
| The Counting House | 20 × 20 m, 6 m | the counting floor (two tables, the great balance: five places in its left pan), the clerks' gallery at 3 m up a grand stair, the strongroom behind its grille (the coffer's four figures), the Survey folio where it fell; the II bay's first place, the Survey's, stays empty | ledger door → Chronicle Stacks east |
| The Hearth Hall | 24 × 20 m, 9 m | the great hearth (a grate place for each layer, the girdle on the hob: a station), the festival table down the middle (eight places, the eighth chair), the kitchen and the buttery (its shelves, the salt bin, the card on its hook) | kitchen door → Chronicle Stacks north; hearth-alcove door → Chapel of Rites (unbuilt) |
| The Automaton Workshop | 24 × 18 m, 6 m | the gear gallery; the Returns model under its bell (its latch: the card read); the clocks wall (the art five clocks, each hour hand a dial of 13); the reader's desk (scenery: #9 on hold); the hand pump | gear door → the Orrery's clock door (the wound key) |
| The Chapel of Rites | 30 × 20 m, 9 m | the shrine in the west porch (five offering places in the plaque's order; the shrine lamp; the tuning fork); the empty cenotaph plinth (2.7's chapel); eleven memorial candles (lamps) and the green next one of the long row | west porch → the Hearth Hall's alcove (renown 7); bell door → the Music Room (the tuning fork) |
| The Music Room | 20 × 20 m, 9 m | the bell frame (four bells: Grandmother, Ebb, Morrow, Small, each a UK_BELL; the ropes a use that gates them); the gramophone (its turntable a place, its crank a use); the music rack (seven clips); the instrument store (the test pressing in the viola's case) | south door → the Chapel; green-room door → the Little Theatre (renown 8) |
| The Little Theatre | 24 × 20 m, 9 m | the stage (the dresser, the table's three places, the range, the stage clock a dial at four); the prompt desk in the wings; the portrait corridor (eleven hooks, the Seventh's never made); nine floats (lamps); the lighthouse cloth (shown when every float burns) | wings → the Music Room |
| The Catalogue Hall | 40 × 30 m, 9 m, 3 floors | the Complete Catalogue lectern (four volume places, not counted); the circle (four of the art twelve dragged cases are rolling-case bodies with sockets four metres out along their scrapes; the card, the pencil stub); the 0.90 case | west door → the Vestibule's gallery north door (renown 9, every Act II room half restored); small door → the Quarters (the lectern's key) |
| The Keepers' Study | 16 × 14 m, 6 m, 2 floors | Flett's sea-chest (six letter dials: SELVAR); the desk (a lock place for the lamp-room key); the oilskin's own peg (its home: the Vestibule's coat hook takes the porter's coat, one thing one home); the range (the kettle's place); the chair's place by the window; the sill lamp | front door → the Catalogue Hall; study door → Flett's shelves (C-26 known; room 30) |
| The Keeper's Bedroom (GDD §4.15; the art kit, one floor) | 16 × 12 m, 6 m | the bed (8 hours; the bedspread a choice), the nightstand (the candlestick, the bedside lamp), the bedside shelf (the furnishings list), the keepsake shelf (4 keepsakes), the wardrobe, the wardrobe pegs, the washstand (jug, basin), the grate (its brush), the keeper's own shelf (6 keepsake places, not counted), the rug, the curtains, the two pictures and the footstool (choices; the quilts drawn from the bed's origin, art modelling them in the bed's space), Novel behind the bed; **lit as a lived-in room**: a lit oil lamp on a bedside table at the bed's head, the reading lamp and the room light warm, and the window's light following the clock (`daylight_tick`: a "Window Daylight" PointLight written from the sim, full at midday, warm at dawn and dusk, a cool glimmer at night); e2e_novel checks the frame's luminance | door → the Vestibule's porter's alcove (`vestibule-bedroom`, open) |
| The Lens Room | 16 × 16 m, 6 m | the grinding bench (the lens bench: a station), three lenses that tilt down the lens bench and a cracked fourth, the dark room's white wall, the lens store (the glass blank), Quist's ribboned shelf | bench door → Orrery dome stair |
| The Chronicle Stacks | 30 × 30 m, 9 m | three floors of stacks (0, 3, 6 m) up two grand stairs; the cage (four lock wheels, Flett's letters), the reading chair under the cage lamp (the letter in its green thread, the drawer), the annals alcove | south → Long Stair landing 3; north → Hearth Hall, east → Counting House |

Bays: each stratum's run of cases (Vestibule 4 × 3, Reading Room 4 × 4, Bindery 4 × 2, plus
gallery overflow); HomeSlots only in a run's first case and only for the books that live there,
in call order (writing's "free capacity" is shelf space, not slots, so a room reaches 100 %).
Folios, tablets and scrolls go to the room's first oversize case. The Long Stair's landing cases
hold one division each (1.00 at landing 1 ... 1.30 at landing 4; `call:` rules) with stratum bays
inside. A block-out whose cases carry no stratum (the Chandlery, the Chronicle Stacks) has its
ground floor's cases split into four runs, 0 / I / II / III. Special storage is by id: the chart
rail's hooks, the cage, the ink wells, the globe's plate, the mould's label. A **holding** slot (a
`room` that is no room: the toppled case, drawer four) keeps the mess's wrong books and is nobody's
home, so it does not count against restoration.

**Made through the op protocol**, never by hand:

```powershell
python tools/import_kit.py --token-file <token.txt>       # the kit and book blanks: origin "authored", length 0
python tools/author_slice.py --token-file <token.txt>     # the scene (reads build/native/generated/writing_data)
python tools/author_graybox.py --token-file <token.txt>   # the test scene
```

Walls, floors and decks get one box collider per run (openings that are walked through leave a
gap); props keep their `COL_*` proxies (`collider.from_mesh`), stairs their ramp hulls. A bookcase
that holds home slots keeps a proxy per board (its slots stay reachable by the hands' ray); a
free-capacity case gets one box round its carcass (eight rooms of kit cases would otherwise be
~3,500 more colliders). **Scene limits** the seventeen rooms (and the bedroom) meet: 9,833 objects, 3,273 colliders
of `project.json`'s caps.colliders 16,384 (engine per-project caps; the advanced model's solver then
takes 47 MB of the 128 MB sim heap `"heaps"` gives it — the engine prints "physics: the ADVANCED model needs ..."
and leaves physics OFF when it does not fit, which a native test must guard: `mm_slice` boots on the project's heaps;
earlier, at the default caps: a room's ground floor is one box, a run of free cases one box), 136 AudioSources, 114 hulls,
68 lamps (`project.json` caps.components raise AudioSource, ConvexHull, MMLamp, MMReveal, MMUse
and MMDoor), and the scene string table holds caps.strings (16,384 now; 4,096 before) — so plain architecture, part
meshes and free cases share one name per room and mesh (2,680 strings); only pieces something
looks up are numbered (2,648 strings; book objects, shelf slots, fills and plain lamps share one name each). `mm_slice`
reports both against the caps after loading and fails above 90 %; the library's flags (128) likewise after rooms 14-16 (65 set).
The engine's project-set string table and collider cap (16,384) bound a scene. An overflowing string table is
silent: every component of the scene fails to attach (noted to the engine). **So is a full component pool**: with rooms 23-27 the
scene had reached exactly 128 MMLamps, 256 PointLights, 192 AudioSources and 256 hulls, and the rest were silently not there (a
lamp with no MMLamp). caps.components now: MMItem and MMSlot 4,096, MMUse and MMReveal 256, MMDoor 160, MMLamp 384, PointLight
768, AudioSource 384, ConvexHull 512; renders 16,000; the library's flags 384 (116 set after rooms 1-27).

**Rooms 28-31** (`tools/rooms_act5.py`, `project/data/rooms/act5.json`): the **Returns** (your register, come in at the
Drop at three-stacks + C-29, laid in the drop-wall door's own slot with the eleven registers whole; the slot whose flap
won't give; the ledger, the chair facing the slot, the tray and its cups, the cards as home places; the endings above),
the **Lodestone Stack** (always required: its door can't be missed for good, since the first
Lodestone book comes in at the Drop at night once the three Stacks are
restored, nightly until it has, and the Tablet Vault's filings wall opens for a keeper carrying it
(`open:tablets-lodestone`); Quell, taught just inside, dispels a held book's possession until the ending; the hum stills
at 100 %), **Flett's shelves** (C-26; ten copies each at its year's mark
up the three rings, `shelf_year` from the import; the lamp-room lamp kindled once the spiral is shelved), and **your
timeline's wing** (the 48 public-domain works in ten class bays). The test plays all four, the endings tried in turn (each try supersedes), the
library complete, the Turning, and **the NG+ handover end to end**: the host's pending NG+ run (`run_ngplus_pending`),
the scene reloaded as the shell would, the next turn begun at the bridge (flag `turned`, the ending carried, the green
note on the desk), the house back in its mess, the bag and spells carried.

**Rooms 23-27** (`tools/rooms_act4.py`, `project/data/rooms/act4.json`, writing/rooms.md Act IV): the Cellar Archive (the
Undercroft stair on the satchel; the flooded aisle: Mekhitar's pump in the housing, the can dipped at the flood's edge and set in
the prime cup, the handle; chest 117 prised with Tull's crowbar; four loose chests stacked into the stair to the high window), the
Tablet Vault (renown 10 and the aisle drained; the First Keeper's four cords laid in order in the end tray; the trays balance when
every tablet and roll is in its tray, a second strap; the vault lamp kindled then shows the longest note), and the three Closed
Stacks behind the cellar's iron doors, each with its ward: the **Ash Stack** (renown 11 + Ward; the tongs in the bag carry the
Pyre's books; salt along both rows of trench lips; the one cool letter picked up by hand; cooled at 100 % once banked), the **Lead
Stack** (renown 11 + the Counting House restored; the Release signed on the Keeper's line, read first, the clerk's and witness's
lines doing nothing; Levitate lifts a ledger only under it; the last volume opens at the Margin's folio once the index is read;
the Survey shelved flat on the first bowed ledger bay; level at 100 %), the **Loop Stack** (renown 12 + the Automaton Workshop
restored; an end-ribbon in the bag lets a Loop book end where it is set down; the New Year's page torn with the later diary on the
desk; the rite card read and put back on the bare sill; the year turns at 100 %, the June diary and the almanac included).

**The advanced physics model** (`project.json` `"physics_model": "advanced"`; the adapter is
chosen per scene from `world_physics_model()`): items are **rigid bodies** (RigidBody + a box
collider child, mass from writing's `mass_kg`, layer 1). The hold is the engine's spring, a place
**freezes** the body at the slot's pose (shelved books are static), a take thaws it, a drop
releases it, flee and repel are velocity changes, a throw is capped at physics' published 3.5
m/s, Fasten freezes where it lies. A teleport is the engine's own (freeze, then thaw). The
**keeper** is a capsule swept against the static world (layer 0) with one slide, standing on what
a ray straight down finds within a step (0.38 m) or falling: the twin stairs and the galleries are
walked. The hands' ray meets static geometry through the engine's raycast (hulls as hulls). Items
without a RigidBody (the graybox) keep the simple behaviour.

**Its rules are data** (`project/data/rooms/slice.json`, `act1.json`): room rules (the Reading
Room on `reading-room-open`, the Bindery on Kindle and the key, rooms 4-8 on their door's flag), the
items, uses, the stations' recipes, the doors inside rooms (ladders, the stair's flights), and
rooms.md's puzzles. **Door openings**: a locked door in writing's graph whose flag is "met and
paid" (writing: `flag:long-stair-open` is the east lamp kindled and 2 pamor) has a use named
`open:<door id>` — what it needs, what it costs — and taking the door pays it and sets the flag
(the Long Stair: the east lobby lamp lit, 2 pamor; the Chandlery: Kindle known, 1 wax; the
Scriptorium: renown 2, 3 pamor; the Chronicle Stacks: rooms 1-7 at least half restored, 4 pamor).

| Tier | Puzzles |
|---|---|
| explicit | `vestibule.primer-door` (the Short Key shelved unlocks the north arch), `reading-room.lectern-case` (the word wheels to THE / READER / STAYS; face k at 157.5° − 45k, the art sockets), `reading-room.passage` (both passage lamps, Kindle, the key), `bindery.press` (the first mend), `bindery.satchel` (thread, paste, leather at the press: the bag of holding) |
| hinted | `vestibule.register-gap` (eleven registers home in order: the key arrives, two candles), `reading-room.gallery-reach` (Beckon a book down; the portrait looks up), `bindery.hidden-niche` (the manual home, then the press pushed aside) |
| silent | `vestibule.drop-wakes`, `vestibule.first-fresh-note`, `reading-room.dusk-line` (the desk at the window at dusk, decided from the clock and the window's facing), `reading-room.lamp-writing`, `reading-room.hearth`, `bindery.five-threads`, `bindery.skylight` |
| explicit (4-8) | `long-stair.toppled-case` (EMPTY BEFORE MOVING: the six books out, then the case set upright; the second flight opens), `map-gallery.globe-date` (1611 on three digit wheels: 6 / 1 / 1 under an engraved 1; the spyglass, 2 pamor), `chandlery.dipping-rack` (the vat's coals Kindled, the recipe read, a candle dipped: wax + wick at the station), `scriptorium.damaged-key` (the copybook's wards in iron ink on a blank card: the press opens, bag +1), `chronicle-stacks.the-cage` (its own call number on four digit wheels: 0 / 9 / 4 / 7) |
| hinted (4-8) | `long-stair.seventh-step` (the hidey-hole: a strap, bag +1), `map-gallery.drawer-four` (the folio chart out of the drawer onto the oversize shelves: Tull's map), `chandlery.good-spares` (the brazier under the mould shelf Kindled: four candles), `scriptorium.fourth-seat` (sit at the tucked-in stool: the green note), `chronicle-stacks.the-bundle` (Flett's first letter read) |
| silent (4-8) | `long-stair.stair-of-argument` (every landing's runs complete: the top door, the windows brighten), `map-gallery.one-coast` (the Selvar sheets in order on the rail: the light on sheet 5), `chandlery.four-flames` (a candle of each stratum's wax on the tree, each holder lit by knowing its wax: bag +1), `chandlery.hearth`, `scriptorium.four-inks` (one ink of each stratum in the wells: one from the Bindery, one made at the station), `chronicle-stacks.letters-in-order` (the six letters in the cage in order: the cage lamp, bag +1), `chronicle-stacks.lamps` |

| explicit (9-13) | `orrery.set-the-arms` (2 November 1937 on five arms' house dials: Mercury 7, Venus 5, Earth 1, Mars 11, Jupiter 10; the flue key, 2 pamor), `still-room.lens-spirit` (the cracked alembic Mended, Holt read, the fire Kindled: 2 pressed flowers + salt at the still), `cipher-cabinet.jaladri-lock` (netra samudra turangga bumi on four word-tiles), `dream-gallery.sleeping-lock` (a nap on the daybed by the case), `memory-theatre.lost-speech` (Sarto's seven images, one a tier) |
| hinted (9-13) | `orrery.under-the-sky` (the orrery pushed onto its circle), `still-room.keepers-drawers` (four herbs in four keepers' drawers: bag +1), `cipher-cabinet.seventh-note` (the sheet read with the cipher wheel at its first setting), `dream-gallery.blank-panel` (Flett's logged dreams shelved: the panel paints itself, the theatre's door), `memory-theatre.pencil-card` (Flett's card in the window locus) |
| silent (9-13) | `orrery.turning` (on its circle, the almanacs home, at dusk: the wound key), `still-room.three-alembics` (three fires: the lemon-juice writing), `cipher-cabinet.twenty-six` (26 letter-cards in the bell-ringers' order), `dream-gallery.the-woken` (every book written after waking, home), `memory-theatre.theatre-complete` (the loci full: the verb seek) |
| explicit (14-16) | `counting-house.balance` (the widow's 47 ducats in the left pan: weights 32 + 8 + 4 + 2 + 1, one of each power of two; the strongroom grille), `hearth-hall.lay-the-hearth` (ash, kindling, turf, log in the grate's places, then Kindle), `lens-room.grind` (a glass blank on the lens bench, lens-spirit from the Still Room, Doesburg read: the stratum lens, bag +1) |
| hinted (14-16) | `counting-house.green-tallies` (1-4-1-2 on the coffer's figures: 3 pamor, the leaf), `hearth-hall.bannocks` (bere meal and buttermilk set by the girdle, salt, the hearth lit, the recipe read), `lens-room.quists-shelf` (the three still Rotterdam books home: the ribbon falls) |
| explicit (17-22) | `chapel-of-rites.shrine` (water, salt, a blank page, a lit wick, a closed book: the tuning fork), `music-room.drowned-peal` (ropes untied, then Grandmother, Ebb, Morrow, Small, Grandmother: the `{"rung": group, "is": [...]}` condition), `little-theatre.stage-the-wake` (delft, bread, whiskey, port in their places, the stage clock at four: 2 pamor), `catalogue-hall.reassemble` (the four volumes on the lectern: the Quarters' key), `keepers-quarters.sea-chest` (SELVAR) |
| hinted (17-22) | `automaton-workshop.returns-model` (the card read, the latch turned), `chapel-of-rites.rite-for-the-missing` (the rite read, Flett's bookmark on the plinth), `music-room.quiet-tune` (K 3417 on the turntable, the crank: 2 pamor), `little-theatre.portraits` (ten portraits on hooks I-XI, the Seventh's empty), `catalogue-hall.circle` (four cases back on their sockets: bag +1), `keepers-quarters.oilskin` (the oilskin on its own peg: the lamp-room key; the key in the desk's lock opens it) |
| silent (17-22) | `automaton-workshop.impossible-hour` (every clock at the thirteenth hour), `chapel-of-rites.candles` (the eleven lit: the next lights green), `music-room.key-rack` (seven scores under their signatures; the F sharp in the dais drawer, by hand), `little-theatre.footlights` (all nine floats: the lighthouse cloth), `catalogue-hall.both-names` (the hall at 100 %), `keepers-quarters.kettle` (oilskin, kettle, chair, sill lamp as the note for the relief says) |
| silent (14-16) | `counting-house.earliest-survey` (the II bay's surveys home, its first place empty), `hearth-hall.festival-table` (loaf, candle, sword, four lamps and the green quill at their places: the eighth chair turns out), `lens-room.projection` (three lenses true down the bench: the cut-out name on the dark room's wall) |

Writing's "bag +1" is the effect `bag_more` (the bag grows by n; `bag_slots` is "at least n").
Rooms 9-13's deviations are in act2.json's `_doc` (the orrery is pushed onto its circle before
its arms can be set; five arms, so the almanac's Saturn has none; the dials show twelve houses;
the Memory Theatre's 2 pamor is not charged; the Dream Gallery's whisper is a flag until audio has
a bed for it). Rooms 14-16's are in act3.json's `_doc` (the weights are powers of two, so 47 is one
set; Heaney's order is the grate's places, not the laying order; any four feast lamps at the corners;
the stratum lens is a flag until identification by lens exists; the Solingen tallow block in the
buttery also lights the Chandlery's Stratum II holder when held). Two deviations from rooms.md in rooms 4-8, both forced by the art pieces and noted in
act1.json's `_doc`: the
globe's and the cage's wheels are digit drums (0-9), so the year 1611 is set as 6/1/1 under an
engraved 1 and the cage's 0 · 9.47 · FLE as 0/9/4/7. A lamp whose fuel is `kindle` takes only the
spell (a hearth, the coals under a vat); one whose fuel is `use` is lit only by its own MMUse (the
candle tree's holders: a candle of the right wax).

**Curses and boons of rooms 4-8** (the rest were built for the slice): `scatters` (opened: the
loose things within 1.5 m are flung off at 3 m/s), `attracts` (carried: loose books within 2 m are
drawn in, a steady pull past the floor's friction, never into the hand), `whispers` (open or carried:
a book read within 2 m of it goes soft and teaches nothing; shelved, it stops), `auto-sort`
(shelved: the six books beside it in its run, those in the right section, set in shelf order).
Cut: `rewrites-card`, and the boons `extends-reach`, `reveals-slot` (the drawer
under the reading chair is simply there; the Bindery's press is pushed aside by hand; the F sharp score lies in
the Music Room's dais drawer from the start: writing), `lightens` and `lights-room`. Every curse acts only while
the book is held (in a hand or a bag): setting it down ends every curse it put on that body.

**Also in the game for the slice.** `MMUse` (uses, a crafting station with data recipes, word
wheels and the `{"wheels": group}` condition, and CHOICES: kind 3, `faces` options, its "`<name> Option: <what>`"
children shown one at a time, sim state), `MMDoor`, room rules, effect `sleep` (`true`: to the next dawn, the cot;
a number: that many hours, the keeper's bed), item `torn`
and `IF_SPENT`, ledger paste and leather, lamps driving PointLights and `<lamp> Flame` meshes, an
Atmosphere owning the sky, spells cast past the hands' reach on their own ray, prompts following a
piece's parents, the seeded mess scattering only what lies on the floor. **Audio** plays audio's
own events (`project/data/audio_cues.json`, read by its schema into `Catalog::audio`): every game
cue is one of its events (variants, bus, where, preset, a follow-up, ducks with hold and release),
footsteps on the room's `footstep_event`, each room's four stems by restoration and its seasonal
ruined / restored tones.

**Big rooms** (engine): per-instance culling, LODs, a shadow budget and
room-fitted cascades are the renderer's; the game's part is `project.json` `lighting`
(`shadow_lights` 8 at `cube_size` 256, `shadow_updates` 4, `cull_pixels` 2, `lod_bias` 1,
`region_fit`) and only ever having one room awake (a dormant region is not emitted). **Frame cost
with each room awake** (`docs/perf-rooms.json`, `tools/slice_tour.js --perf`: headless Edge,
WebGPU, 1280 × 720, 60 frames simulated and rendered back to back then the GPU drained, best of
three; RTX 5070 Ti laptop):

| View | Room | ms / frame | instances emitted | drawn | triangles | shadow-pass instances |
|---|---|---|---|---|---|---|
| `slice_vestibule` | vestibule | 0.92 | 336 | 151 | 23,316 | 856 |
| `slice_vestibule_gallery` | vestibule | 0.88 | 336 | 82 | 9,522 | 902 |
| `slice_reading_room` | reading-room | 0.96 | 525 | 139 | 17,658 | 1,205 |
| `slice_reading_room_west` | reading-room | 1.01 | 525 | 138 | 19,646 | 1,309 |
| `slice_bindery` | bindery | 0.81 | 238 | 71 | 4,574 | 428 |
| `slice_long_stair` | long-stair | 0.96 | 367 | 102 | 12,674 | 896 |
| `slice_long_stair_landing` | long-stair | 1.01 | 367 | 148 | 17,548 | 930 |
| `slice_map_gallery` | map-gallery | 0.87 | 369 | 50 | 3,916 | 910 |
| `slice_chandlery` | chandlery | 0.88 | 243 | 122 | 12,622 | 657 |
| `slice_scriptorium` | scriptorium | 0.86 | 286 | 83 | 7,820 | 770 |
| `slice_chronicle_stacks` | chronicle-stacks | 1.02 | 706 | 378 | 51,366 | 1,548 |
| `slice_chronicle_cage` | chronicle-stacks | 1.06 | 706 | 96 | 11,816 | 1,260 |
| `slice_orrery` | orrery | 0.88 | 310 | 142 | 16,758 | 779 |
| `slice_still_room` | still-room | 0.79 | 196 | 56 | 4,162 | 301 |
| `slice_cipher_cabinet` | cipher-cabinet | 0.89 | 218 | 87 | 10,800 | 414 |
| `slice_dream_gallery` | dream-gallery | 0.84 | 278 | 50 | 3,736 | 662 |
| `slice_memory_theatre` | memory-theatre | 0.89 | 406 | 165 | 40,772 | 683 |

**Not done yet.** No climbing (ladders and the Long Stair's spiral are portals; the Reading Room's
gallery is reached only by Beckon, as written); the reading desk and the toppled case are not
pushed (the case is set upright by its use once empty); the press "runs aside" by trading places
with its moved copy; `rewrites-card` is cut; the keeper's candle burns like any other; "Mend and
copying cost no ink" after the four inks is a flag only. The Vestibule's grand stair (the art layout)
has its foot against the south wall between the balustrades (noted to art; the test starts on its
first step). The state hash after a load agrees from the first tick on (lazy runtime caches);
replays agree.

## Co-op in the slice (PLAN M5; GDD §4.9)

`game.html?host=<room>` hosts the running slice; `?join=<room>` drops a peer in. The joiner's body
is a FAIR COPY (the engine's peer hook → `simulacrum_join`: the scene's "Simulacrum Template",
beside the host, the host's knowledge, spells and curses copied; the same entity on every peer);
when it leaves, the copy folds back into the host. Every room holding a body is awake (regions),
so the host in the Reading Room and the copy in the Vestibule keep both rooms running on both
pages; when both have gone through, the Vestibule sleeps everywhere. `tests/e2e_coop.js` plays
exactly that in two Edge browsers and checks the tick hashes at every step.

**What it took: hashed state may not index a table a process fills in its own order.** A joiner
restores the host's snapshot into a fresh process (component state and the engine's string table,
nothing the game built in C++). Three cached fields in hashed state did: a slot's `rule_idx` (an
index into a rule table filled in slot-start order), a slot's `run_name` and a wheel's `group`
(names interned at runtime). The joiner's world then disagreed with the host's on every tick, and
the host resynced it every tick until the session stalled. Now `rule_idx` is the engine
string-table index of the rule text (the parsed rule a lazy cache keyed by it, in any process),
and a run's or a group's id is the catalogue's name id when the data names it (built identically at
boot on every peer) or a hash of its text above every name id. `mm_slice` checks the class
(`snapshot_agrees`): the host's snapshot restored into a reloaded scene with empty caches, no tick
run, must reach the host's hash 30 ticks later, at the start and after rooms 1-8 are played.

`OP_GOTO` (120) is the debug door's teleport, a game command applied in the tick: the browser tests
move bodies with it (a page that writes a position itself changes one peer's world, and the next
hash says so).

## Tests

- `build/native/mm_tests` — 1186 checks (with writing's rooms 1-8 imported): call numbers (parse, format, round trip,
  malformed), shelf order incl. divergence years, destinations (rules 1–4), runs, slot
  rules, the catalogue loader and its refusals, all three puzzle tiers and chained puzzles,
  room unlock conditions, ledger, curses (the books', while held), rooms and milestones, Forbidden
  rules, room ranges and volume order, knowledge and difficulty (Easy/Normal/Hard, pins,
  switching), NG+ carry, splits and the timer format, the seeded-mess generator, facts and
  hints in data, the coverage rule (passing and failing), book markup to rich and plain text,
  spells (compose, upgrade trees, collation, found spells, duds, majors), the clock and seasonal
  conditions and the late-autumn start, the bag, the run record and its categories, margins and
  musings, endings, cross-class ranges, and every shipped data file.
- `build/native/mm_world` — 249 checks, at 30 Hz and at 10 Hz: the authored scene played through commands —
  walls, slide, crouch, grab/carry/rotate/place, wrong guesses, misordering, every puzzle,
  every curse and boon, Forbidden books, a simulacrum joining and leaving, reading, Normal and
  Hard reading and pinning, difficulty switching, the timer across tickless frames, a room
  split — then a **save round-trip** (serialize, rebuild, deserialize: every saved fact back,
  knowledge and run included) and a replay of the same save twice to the same hash; then
  seeded runs (same seed, same mess), NG+ carry-over, and (with sessions) the peer hook. Also
  spells (compose, Beckon, Levitate, Recall, an upgrade), the bag (in, out, saved), refining,
  the clock jumping to dawn at a room's split, a fair copy's own knowledge collating back, and the
  run record's categories; margins and a musing found; work (not idling) moving the clock;
  sleeping; a possession fit (forced walk, refused commands, a throw, release); Fasten, Gather,
  Ward, Hoist and a found spell's reward; a dusk beam decided from the clock and geometry; and
  writing's possession pacing (the grace, a lean, letting go mid-episode, the counter item).
- `build/native/mm_slice` — 729 checks, at 30 Hz and at 10 Hz, under the project's caps and heaps and the
  advanced physics model (its solver's buffers must fit the sim heap: physics ON): audio's cue table and its portal events; all 42 slice books and rooms
  4-8's 60 present, rigid, and homed, every home slot somebody's; rooms far apart and only the
  occupied one's region awake; a book taken (thawed), dropped (it
  falls) and shelved (frozen, and still frozen after its room slept); walls; the twin stairs walked
  to the gallery; locked, sealed and unfinished portals, then through and back; every slice puzzle
  of every tier; Beckon from the gallery floor, Kindle and the passage, the dusk line from the
  clock; the loft ladder; the materials, the satchel, the mend, Wen's threads, the niche; every room
  to 100 % lighting the desk lamp, the hearth and the skylight; the cot; then rooms 4-8: every
  door opening paid at its door, the Long Stair's flights and the toppled case, every puzzle of
  every tier in the five rooms, the six new curses and boons each doing what it says, all five
  rooms to 100 %; rooms 9-13 and rooms 14-16 the same way (every door's opening, all twenty-four puzzles, every room
  to 100 %; the girdle's and the lens bench's recipes from things set down by them); the keeper's bedroom
  (its door, eight hours in the bed, the collar from the Long Stair waking Novel, Novel following across the
  room and through the door, petting, its tree bought, Fetch bringing Wen's next thread and then cooling
  down, the Nose finding the sea-glass, the quilt changed,
  the room to 100 %, Changeling); rooms 17-22 the same way (every door's opening, the 17 puzzles of writing's 18 that
  are not on hold, every room to 100 %, the oilskin home again); rooms 23-27 the same way (the stairwell door, every door's
  opening, all nineteen puzzles, each Stack's ward refused and then working: a Pyre book dropped by bare hands and held in the
  tongs, a ledger that will not lift until Levitate under the signed Release, a Loop diary carried out and set down coming back
  until the ribbon is carried, every room to 100 %, Severed books homed only in their Stack); the scene budget
  (strings, colliders) and the flags against their caps; a joiner's view twice (the host's snapshot into a fresh scene, to the host's hash);
  a save that loads back and replays to one hash.
- `tests/e2e_boot.js` — the published game in Edge: writing's data in the web build first, then no
  console error, failed request or incomplete texture array, at most 64 requests in flight, the
  HUD, the Vestibule's covers, the Short Key shelved, through the Reading Room's doors, its covers.
- `tests/e2e_novel.js` — the keeper's bedroom and Novel end to end in Edge, through the game's own commands and read
  back from the HUD:
  - **Teja:** earned by reading, never granted.
  - **The collar:** taken from the Long Stair's first landing and put on the stuffed calico; the wake line; the living
    calico in place of the toy.
  - **Petting:** a pet line and the Petted pose.
  - **Following:** Novel follows across the room and through the door into the Vestibule.
  - **The tree:** bought for its prices (Fetch, Nose; never cast).
  - **Fetch:** Novel brings Wen's second thread to the keeper holding the first, then refuses while cooling down.
  - **The Nose:** Novel sits by the sea-glass.
  - **The settings menu:** M opens it, Left turns the Ambience bus down, Right turns gentle possession on and steps the difficulty and the text speed (`--shots` writes settings_menu.png).
  - **Enter** skips the message on screen; **L** opens the run panel (`--shots` writes run_panel.png).
- `tests/e2e_coop.js` — two Edge peers in the slice (above); see `tests/README.md`.

## Engine features the game detects

The game detects each engine feature from `world_api.h` (`MM_HAVE_*`). All of these are in the engine in `bliss/`:
pointer lock, rich text, drop-in sessions, atmosphere with particles and decals, regions, big-room culling and LODs,
per-room audio, and the project-settable camera near plane (the world is in metres).

| Engine feature | What the game does with it |
|---|---|
| regions | Rooms are regions; portals use `world_teleport`. Without regions the active flag stands in. |
| room audio | Each room's region has its `AudioReverb`; alcoves and carrels a zone. The engine's `Portal` is not used: doors stay `MMDoor` (a game command, the graph's locks and openings). |
| shell fetch queue | The game page requests every published mesh, material and map at once; a concurrency cap in the shell's asset loader (or publishing only what the scenes use) keeps Edge from refusing requests (`net::ERR_INSUFFICIENT_RESOURCES`). |
| scene string table | Kept under 4,096 strings by naming (above). An overflowing table is silent: every component of the scene fails to attach. |
| pushing furniture | The advanced adapter carries items as bodies; heavy furniture is carried, not pushed. |
| mesh outline highlight | Not available: the engine's highlight outlines sprites only, so meshes are highlighted by tint. |

## Things to know

- **The player frame hook's dt is in SECONDS** (bliss/game/player.h PlayerFrameHook); component
  on_frame callbacks get milliseconds. mm_frame names both (dt, dt_ms): the portal's 0.45 s fade and
  the hold-to-drop counted seconds as milliseconds, so the screen stayed black for minutes after a
  portal (e2e_boot now measures the frame after it).

- **UI rects measure `offset_r`/`offset_b` inward** (right edge = anchor − offset_r). The
  graybox script writes Unity-style edges and converts (`rect()` in `author_graybox.py`).
- A UI node made visible at run time is not re-laid out until something authored changes,
  so the reader panel stays laid out and fades its plate instead.
- Items must be root objects (their transform is their world pose).
- Puzzles, flags and solved state are saved **by name hash**, so data can gain, lose or
  reorder puzzles without breaking saves; ledger keys are saved by index (keep the order
  of aspects/consumables stable, or migrate).

## Counting puzzles
The catalog holds 114 puzzles; six are the graybox test room's (gb.pz.*: first-words, dusk_beam, brass_door, talos_gap,
divergent_run, wall_writing), loaded for the graybox scene's tests and unreachable in the house. Nothing player-facing
counts puzzles today (the journal lists a room's puzzles only for the house's rooms). Any count added later (run info,
the journal's totals, achievements, completion) counts only puzzles whose room is in the shipping scene: 108, with
house.bridge NG+ only.

## Physics residency (engine feature)
Physics exists only for rooms with a player in them, four at most: a room's bodies, colliders, contacts and query world
are written out when its last player leaves and loaded when someone enters. Entities, renderers and the game's own
components stay live and keep ticking. The game side, audited (every `physics()` call and every physics-fed
read in src/):

**Already safe, by construction.**
- No contact or collision listeners; no pressure plates or scales; no puzzle condition reads physics (WorldFacts reads
  slots, lamps, uses, flags, the ledger and transforms only).
- Room completion, restoration counts, run records, `fact_shelved` and `done_clause` read SlotState and ItemState only:
  books in stored rooms count.
- H (form B) and the journal choose a book by position and room; the brass tint is a MeshRenderer write.
- Spells are range-limited from the caster's eye, and rooms stand 100 m+ apart: every target is in the caster's room,
  except Recall (below). Curses act round a held or bagged book, so in the holder's room.
- Novel moves by transforms and the Follower; it makes no physics calls but one (setting a fetched book down).

**Fixed ahead of the engine (they were already wrong under dormant regions).** An item is reparented into its room
before it is moved or activated, never after:
- `place_in_slot` and the recursive book's home teleports: into the slot's (or the home's) room;
- `drop_at_feet` (Hoist's end), `collate_into` (a copy's overflow), `simulacrum_leave` (a copy's stack), the orphan
  sweep in the library tick, `bag_take_into_hands`, `stack_pop_into_hands`, Novel's `set_down`;
- `bring_held_along` carries the bag and the stack (inactive, so nothing physical moves) with the held book;
- Recall takes a correct slot in the caster's room first;
- "in my room" is a room comparison, not `in_world` (the edge hint, the row marker, Novel's long errands).

**Planned game-side work for physics residency** (then caps):
1. `phys_resident(e)`: the room of the entity's root is occupied (RoomState.occupied, the library tick's own "a player
   stands here"), or the engine's own call if it gives one. `in_world` keeps meaning "active and live" for game logic.
   The physics adapter (mm_physics_simple.cpp) filters with it: `begin_tick`'s statics (STATIC_CAP 4096 would overflow
   with every room's), the Simple `step` (a stored room's loose books would fall to y = 0 with no statics under them),
   the Advanced `step` (`world_rb_asleep` on a stored body would turn every loose book IM_FALLING).
2. A non-resident target gets state, not physics: transform, mode, slot, occupant, velocity zeroed. `slot_start` (also
   run for rooms that never started), Recall and the debug shelve into a stored room write the slot pose only.
3. A reconcile pass when a room becomes resident (the engine's region event, or RoomState.occupied rising): slotted
   items `place`d at their slot pose, pinned ones frozen, loose and falling ones teleported to their transform (woken),
   held and bagged ones left alone. The room's mess is laid then too: `lay_out_mess` per room (its stream is already
   per room, `mess_seed(run, room)`), a "mess laid" bit in RoomState, instead of the whole house at the first tick
   (where `overlaps_static` sees no stored room's statics and piles would land in bookcases).
4. The transit tick: a body taken through a door (`use_door`, OP_GOTO) lands before its room is resident. Hold it
   still (no XZ move, vy 0) and keep the held book at the hand by transform until the room is resident, then grip again
   (`hold_begin` if the hold did not come across).
5. Ask of the engine: carry a held body and its hold across at the boundary; drop a stored body whose entity left the
   room (a book Novel took in its mouth from a shelf); load a room's physics to match its entities' active flags (the
   library tick shows and hides seasonal and revealed items in every room).
6. Caps for four rooms and a doorway, from physics' awake budget; heaps.sim back down from 512.
