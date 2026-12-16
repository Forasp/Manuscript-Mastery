# The full-screen menus

The menus behind the HUD's medallions, drawn over the whole screen. So far: **Upgrades** (U), **Crafting** (Y), the
**Bag** (B), **Run Info** (L) and the **Journal** (J).

| File | What it holds |
|---|---|
| `src/mm_menu_frame.h/.cpp` | What every menu shares: the canvas, the ground, the title, the close button, and the drawing calls |
| `src/mm_menu_upgrades.cpp` | The skill tree |
| `src/mm_menu_crafting.cpp` | Composing, the recipes, refining, and the materials |
| `src/mm_menu_bag.cpp` | The bag's places, the hands, and the chosen thing |
| `src/mm_menu_run.cpp` | The run's time, its progress and records, and the rooms restored |
| `src/mm_menu_journal.cpp` | The open book: its contents, a room's page, and the keeper's notes |
| `src/mm_menu_data.h/.cpp` | What the menus show, read from the world; no layout |
| `art/tools/menu_sprites.py` | The sprites: the tree's symbols, the glow, the ground |
| `art/tools/font_widths.py` | The two faces' letter widths, for labels that fit their words (`src/mm_menu_widths.inc`) |

## The frame

- Authored at 1920x1080 and fitted to the screen. The HUD is hidden while a menu is up.
- A menu draws itself with `panel`, `label`, `text`, `icon` and `line`, in the order they lie. Nodes are kept from one drawing to the
  next, and a menu draws only when something it shows has changed.
- A panel with a `hit` takes the pointer. `clicked()` and `hovered()` name it.
- The ground is opaque, so the 3D view is not drawn while a menu is up (`world_view_covered`, said every frame). A menu that fades, or a
  ground that can be seen through, must leave that call out.
- **A menu has no keys of its own.** One key or button belongs to one action: given to a second in `project.json`, the first loses it
  everywhere. Use an action the game has, or the pad's nav verbs. `mm_tests` fails when two actions share a key.
- The keeper stands still under a full-screen menu, and nothing in the world answers a key. It counts as a menu for possession, as the
  journal does.

| Key | Pad | Does |
|---|---|---|
| The menu's own key, Esc | B | Closes it |
| Another menu's key | X, Y | Opens that one instead |
| Z, X | LT, RT (LB, RB too) | The page before, the next page: the keys that turn a book's pages |
| Arrows | D-pad | Choose |
| Enter | A | Take |

**Look.** Ground `#100E0F` with a faint warm centre. Panels `rgba(10,10,14,.9)`, a 1 px border of the accent at 38%, radius 18. Cinzel for
titles and headings, Cormorant for the rest, never under 18 px, with its lining figures (`project.json` `fonts`), so a 1 does not read as an I. The accent is the room's, as on the HUD. The chosen node has a white ring;
a chosen tab is solid accent.

## Upgrades

- Five branches. Each working stands at the foot of its own line and its steps climb from it; the last is a diamond.
- **A working not yet found is never named.** It shows a question mark, and no string of its own is given to any node. The last branch is
  called "Not yet found" until it has something found in it.
- A node is taken (solid), ready (accent border and a glow), too dear (dull gold) or locked (dim).
- The words are in `writing/panel-texts.yaml`: `upgrade_tree`, and each upgrade's `effect` and `card`. A card is
  `symbol | label | now | with this`. `python tools/check_upgrade_cards.py` checks them against the numbers in `project/data/spells.json`.
- A new working with upgrades needs a place in `BRANCHES` (`src/mm_menu_upgrades.cpp`); the same check says so.
- **Test:** `tests/e2e_menu_upgrades.js`.

## Crafting

- Three pages: **Compose**, **Recipes**, **Refine**. The twelve materials and the two currencies stand beside all three, at 0 too.
- **It hints at nothing.** A word not learned is "unknown". A pair not tried says only that; one that failed is remembered and says so.
  Recipes not learned are one line with a count.
- Left and Right choose among the words known, Up and Down go between verbs and matters. The choice is the HUD's too (keys 7 and 8).
- A recipe is made at its station, so its row only says where, what it takes against what there is, and what is missing.
- Refining works at the circulation desk. Elsewhere the button is off and says so.
- The words are in `writing/panel-texts.yaml`, `crafting_menu`.
- **Test:** `tests/e2e_menu_crafting.js`.

## Bag

- Twelve places, as cards: filled, empty, or still needing a satchel upgrade. Under them, what the hands hold; beside them, the chosen
  thing with its whole name.
- On a card a long name takes three lines and is cut with an ellipsis, before its volume number.
- **A book not yet read** shows no author and no date, and "?" for its stratum: they would give away the cataloguing puzzle.
- A thing is taken into empty hands only. A button that would be refused is off and says why.
- Arrows choose a place, and Down from the last row goes to the hands. Enter takes out, or puts in from the hands; P puts in from anywhere.
  On a pad LB and RB go round the menus, as the bag has no pages.
- The words are in `writing/panel-texts.yaml`, `bag_menu`.
- **Test:** `tests/e2e_menu_bag.js`.

## Run Info

- The run's time, the day, the difficulty and the house's seed; how far it has got in books, rooms and pencil notes; its records; and every
  room restored, with when, and how long after the one before.
- The list shows seven rooms, the newest at first. Up and Down move it by one, Z and X (LT and RT) by seven, and its two arrows by the mouse.
- A finished run has a button to watch it again (K, or A on a pad).
- The books are counted once a second, not every frame: the count goes through every thing in the house.
- The words are in `writing/panel-texts.yaml`, `run_menu`.
- **Test:** `tests/e2e_menu_run.js`.

## Journal

- An open book. Contents on the left: each room entered, with a "new" mark until its page is looked at, then Leads (not on Hard), Lore and
  Workings. It opens at the room one stands in.
- A room's left page holds what is noted there (on Hard, only what was pinned). Facing it: the next steps, and the keeper's own notes.
- **Notes** belong to a room. They are the keeper's as they are typed, and reach the disk only when the player saves. At most
  `journal_note_max()` characters; from 80 % of it the page says how many. While the field has the keys no key is a command; Esc gives them back.
- A hint is offered only in the room one stands in, at the game's price (free on Easy, none on Hard).
- What does not fit a page goes on to the next: Z and X (LT and RT), or the two arrows at its foot.
- `menu::field` is the one field a menu may have. It lies on a layer over the rest, so a redrawing never takes the caret out of it.
- The words are in `writing/panel-texts.yaml`, `journal_menu`. The font for the notes is its own family, "Cormorant Italic".
- **Test:** `tests/e2e_menu_journal.js`.
