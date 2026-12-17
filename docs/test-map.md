# Which tests a change needs

Each change runs the sections it needs; the full run is for merges and nightly.

`python tools/tests_for_diff.py` reads a diff and prints what to run:
- the native suites;
- the `MM_SLICE_SECTIONS` value for mm_slice, or FULL;
- the e2e suites;
- whether editor-rooms is needed.

It checks the current branch against `origin/integration/game` by default (the integration branch). Pass `A..B` for a range, or `--files a b c` for a list
of paths. Add `-v` to see which rule matched each path.

## mm_slice in sections

Every top-level section of `tests/test_slice.cpp` is a `SECTION_BLOCK(N, label)`. N counts from 1 in file order, and the
log prints it as `[N]` after the label.

### The full run

The full run writes a checkpoint at the start of each section, in `build/slice-checkpoints`:
- `NN.sav`: the world as a **save** (`world_serialize`), by name, so a later build still loads it;
- `NN.txt`: the section's label.

A bliss snapshot would only load on the build that took it, which is why the checkpoints are saves.
`MM_SLICE_NO_CHECKPOINTS=1` turns the writing off.

### A section run

`MM_SLICE_SECTIONS=27,31`, `13-18` or `4,13-18` runs only those sections:

1. At the first wanted section, and after any gap in the list, the scene is built again and that section's checkpoint is
   laid over it.
2. The harness finds the keeper again by name.
3. Past the last wanted section, the run stops.

The run fails at once if a checkpoint's label is not the section's label (sections were renumbered or renamed). Refresh the
checkpoints with a full run.

### Staleness

A checkpoint is the last full run's world at that point. Two cases:

| The change touches | Run from |
|---|---|
| Only a section's own code or data | That section, alone |
| Something upstream of a section (an earlier room's data, the scene) | The earliest section it touches |

The script's set is a minimum. A failure upstream of a wanted section is not seen in a section run.

**Full runs** happen at merge, nightly, and whenever the script says FULL.

## The map (as the script applies it)

| Changed | Run |
|---|---|
| `docs/**`, `*.md` | nothing (mm_tests is always cheap) |
| `audio/**`, `project/assets/audio/**`, `project/data/audio_cues.json`, `src/mm_audio.cpp` | mm_tests; the audio e2e. No mm_slice |
| `writing/**` | mm_tests (the shipped-data checks), plus mm_slice for the room the book or work belongs to |
| `project/data/rooms/<act>.json` | mm_tests, plus mm_slice for the rooms of that act |
| `tools/rooms_<act>.py` | mm_slice: the scene budget, the books, the reach audit and the walks (sections 1-4 and 13), plus that act's rooms; editor-rooms |
| `tools/author_*.py`, `tools/relayout*`, `project/scenes/**` | the scene budget, reach and walks, plus every room; editor-rooms |
| `art/layouts/<room>.json` | the scene budget, reach and walks, plus that room; editor-rooms |
| `project/assets/**` (meshes, materials) | the scene budget, reach and walks; editor-rooms |
| `src/mm_hud.cpp`, `tools/hud_ops.py`, `project/sprites/**` | e2e_hud_menus, e2e_hands; editor-rooms. No mm_slice |
| `src/mm_teach.cpp` | mm_world; e2e_hud_menus |
| `src/mm_settings.cpp` | e2e_hud_menus |
| `src/mm_pet.cpp` | e2e_novel |
| `src/mm_hands.cpp`, `src/mm_player.cpp` | mm_slice FULL (shelving is in every room); e2e_hands (and e2e_hud_menus for the player) |
| `src/logic/**`, `src/mm_types.h`, `src/mm_components.cpp`, `src/mm_library.cpp`, `src/mm_bodies.cpp`, any other `src/**` | everything: mm_tests, mm_world, mm_slice FULL |
| `project/project.json` | mm_slice FULL; e2e_boot |
| `bliss/shell/rhi_lighting.js` (the advanced lighting's shaders) | mm_slice FULL; e2e_lit_finite, e2e_boot |
| `bliss` (the engine pin) | everything, plus the engine's own suites |
| `tests/test_logic.cpp` / `test_world.cpp` / `test_slice.cpp` | mm_tests / mm_world / mm_slice FULL |
| `tests/e2e_<name>.js` | that e2e |

## The full run's speed

The full run is kept fast by these measures:
1. The home pass finds each item's candidate rules by index: its room's shelf rules, its id's named places, and every
   other kind.
2. shelve_room asks the room's own pass. The scene budget compares every room's pass with the whole house's, book for book.
3. The re-homing pass runs only when something was displaced.
4. The Lodestone and Lead Stacks walk one book in 20; the rest are set into their places.
5. The native build is RelWithDebInfo with assert() kept: CMakeLists strips -DNDEBUG, and the tests refuse to run built
   with NDEBUG.
