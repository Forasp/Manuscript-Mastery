# The text in play

What the screen says while the keeper walks about: every word on a plate, none straight on the room.

| File | What it holds |
|---|---|
| `src/mm_play_text.h/.cpp` | The held thing's pill, the prompt, a line of teaching |
| `src/mm_menu_frame.h/.cpp` | The drawing calls, shared with the full-screen menus (`docs/ui/menus.md`); `play_begin` and `play_end` put them on a layer of its own |
| `src/mm_hud.cpp` | What they say |

- Authored at 1920x1080 and fitted to the screen, over the HUD and under the menus. Hidden while a page, the journal or a menu has the floor.
- **Plates:** `rgba(10,10,14,.82)`, a 1 px border of the accent at 38%. The accent is the room's.
- **A line** is written as `Title      [KEY] act   [KEY] act`; `split` takes it apart and each key is drawn as a cap. `[LMB]` reads "Click". With a pad in use
  the line already holds the pad's buttons.
- **Held thing:** one pill at the top, its title on one line, then `G` drop and `F` read or examine.
- **Prompt:** over the crosshair, at most 820 wide and two lines of title. What does not fit ends in an ellipsis, and a set's volume keeps its number after it.
  It stands clear of the pale book in the gap aimed at.
- **Tests:** `MM_SLICE_PLAY_ONLY=1 mm_slice`. The browser tests read the lines whole from `mm_debug_play_text` (`tests/lib/e2e_game.js` `hud`).
