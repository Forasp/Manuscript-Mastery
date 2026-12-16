# The text in play

What the screen says while the keeper walks about: every word on a plate, none straight on the room.

| File | What it holds |
|---|---|
| `src/mm_play_text.h/.cpp` | The held thing's pill, the prompt, the messages, the examine card, the two chips |
| `src/mm_menu_frame.h/.cpp` | The drawing calls, shared with the full-screen menus (`docs/ui/menus.md`); `play_begin` and `play_end` put them on a layer of its own |
| `src/mm_hud.cpp` | What they say |

- Authored at 1920x1080 and fitted to the screen, over the HUD and under the menus. Hidden while a page, the journal or a menu has the floor.
- **Plates:** `rgba(10,10,14,.82)`, a 1 px border of the accent at 38%. The accent is the room's.
- **A line** is written as `Title      [KEY] act   [KEY] act`; `split` takes it apart and each key is drawn as a cap. `[LMB]` reads "Click". With a pad in use
  the line already holds the pad's buttons.
- **Held thing:** one pill at the top, its title on one line, then `G` drop and `F` read or examine.
- **Prompt:** over the crosshair, at most 820 wide and two lines of title. What does not fit ends in an ellipsis, and a set's volume keeps its number after it.
  It stands clear of the pale book in the gap aimed at.
- **Messages:** cards on the right, at most three, the newest at the bottom; the oldest goes for a fourth. The same words again count up on their
  card. They grow old only while they can be seen. Enter clears them.
- **Examine:** what `F` says of a thing, under the crosshair, up while the keeper looks at it. `F` again takes it away.
- **A story's words** (a puzzle solved, what a drawer gives, the cat) stand in full in the same place when what the keeper looks at tells them; else
  they are a card.
- **Chips** under the room's name: the objective with its count, and the spell chosen with its symbol, its cost and its key.
- **Tips** (`writing/teaching.yaml`): a card of the noted kind, each once ever, alone: never with a message, a speech or a puzzle up.

## A message's kind

`message(kind, ...)` (`src/mm_world.h`). Its text may open with an icon's id between `\x01` and `\x02`; after a line end comes a smaller second line.

| Kind | Enum | Symbol | Border |
|---|---|---|---|
| Found | `MSG_GAIN`, `MSG_BOON` | `item`, `marker.boon` | accent |
| Noted | `MSG_INFO` | `journal.note` | accent |
| Story | `MSG_PUZZLE` | `journal.lore` | accent |
| Warning | `MSG_WARN`, `MSG_CURSE` | `menu.warn`, `marker.curse` | `#F0A37A` |

**What is not a message:** what the player can see, hears captioned, or reads at a counter or in the menu they are in. Wrong data goes to the console
(`data_fault`), never to the screen.

- **Tests:** `MM_SLICE_PLAY_ONLY=1 mm_slice`. The browser tests read the lines whole from `mm_debug_play_text` (`tests/lib/e2e_game.js` `hud`).
