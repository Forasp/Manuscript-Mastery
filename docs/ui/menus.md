# The full-screen menus

The menus behind the HUD's medallions, drawn over the whole screen. So far: **Upgrades** (U). Bag, Crafting, Run Info and the journal
still use the HUD's shared panel and move here one at a time.

| File | What it holds |
|---|---|
| `src/mm_menu_frame.h/.cpp` | What every menu shares: the canvas, the ground, the title, the close button, and the drawing calls |
| `src/mm_menu_upgrades.cpp` | The skill tree |
| `art/tools/menu_sprites.py` | The sprites: the tree's symbols, the glow, the ground |
| `art/tools/font_widths.py` | The two faces' letter widths, for labels that fit their words (`src/mm_menu_widths.inc`) |

## The frame

- Authored at 1920x1080 and fitted to the screen. The HUD is hidden while a menu is up.
- A menu draws itself with `panel`, `label`, `text`, `icon` and `line`, in the order they lie. Nodes are kept from one drawing to the
  next, and a menu draws only when something it shows has changed.
- A panel with a `hit` takes the pointer. `clicked()` and `hovered()` name it.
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
