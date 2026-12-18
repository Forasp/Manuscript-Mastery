# The engine's docs, in this game's terms

`bliss/docs/` explains the engine for any game, so it says "a large indoor scene", "region A" and "small prop". Many
of its figures were measured in this game's house. This page says which room, scene or test each came from, and
keeps the values recommended for this game. Nothing here was measured again when it was written; each figure's date is in
the engine's page.

## Lighting (`bliss/docs/lighting.md`)

### Region letters in the measured tables

"A large indoor scene from a real project" in the page is the game's published house (41–47k objects, 32 rooms).

| letter | room |
|---|---|
| A | Catalogue Hall (`catalogue-hall`) |
| B | Chronicle Stacks (`chronicle-stacks`) |
| C | Little Theatre (`little-theatre`) |
| D | Reading Room (`reading-room`) |
| E | Tablet Vault (`tablet-vault`) |

The letters are used in: Measured — the densest rooms, per preset (both tables); Depth prepass (the Low and
Medium table); Small props at scale (the table with 45,000 more books).

### Ambient occlusion

- Recommended for the game: `ao_strength` **1.5** and `ao_radius` **0.6 m** (the engine's defaults are 0.8 and
  0.4). The shelf backs, the bookcases' feet and the gap under a fallen book read as grounded, and the cost is
  unchanged (the same taps). The page keeps the two figures as a tried setting, not as this game's value.
- The mood's ambient floor is the umber the keeper never sees below.

### Books

- The house holds about 18,000–35,000 volumes, about 1,000 a room; test scenes reach 50,000. The rooms are
  1,000–3,000 books.
- `small_caster` **0.3** suits a house of books: it takes the volumes (radius 0.15–0.26 m) and leaves furniture.
- A volume was three renderers when measured: the spine (the work's tile), the bands (their state) and the
  numeral plate (its cell). Merging it into one mesh with material regions takes the bands' and the plates'
  buckets out.
- Draw calls: 350–440 a frame at every preset. Keep the awake room under about 600.
- A volume's material, as the page's example had it:

```json
{ "bmat": 1, "base_maps": ["bind_reading-room_00.jpg", "…"], "atlas": [4, 2], "atlas_pad": 4,
  "regions": ["bind_bands", "bind_numerals"] }
```

### Material values by family

The page keeps these values under plain material names.

| family | keys |
|---|---|
| leather spines (`bind_<room>`) | `roughness 0.66`, `sheen 0.55`, `sheen_tint 0.6` |
| cloth spines | `roughness 0.85`, `sheen 0.7`, `sheen_tint 0.8` |
| gilt spine bands (`bind_bands`) | `roughness 0.4` and metal in the gilt variants' ORM (B = 1), `sheen 0.2` |
| polished brass (cage, candlesticks, plates) | `metallic 1`, `roughness 0.32–0.42`, base about `[0.84, 0.66, 0.32]` |
| aged brass | `metallic 1`, `roughness 0.55–0.65` |
| paper, catalogue cards | `roughness 0.92`, `sheen 0.3`, `sheen_tint 0.2` |
| vellum | `roughness 0.75`, `sheen 0.4`, `sheen_tint 0.3` |
| waxed wood (desks, lecterns, cases) | `clearcoat 0.35`, `clearcoat_roughness 0.22`, its own roughness from the ORM |

### Room moods

Deep umber shadow that never goes black: a floor of about `40 30 20`
(0.04, 0.03, 0.02) keeps an unlit room's walnut and stone readable at night.

### Auto-exposure tuning

The game's settings. The page keeps them as a worked example, with the measured brightness table.

```json
"auto_exposure": true, "ae_key": 0.1, "ae_strength": 0.6, "ae_min": 0.7, "ae_max": 5,
"ae_up_s": 3, "ae_down_s": 1.2
```

Names in that table: evening = vespers; furnished room = reading room; red-lit room = ember-lit stack;
the entrance hall and the vault are as named. Not checked: puzzle faces close up (no puzzle was framed).

### Effects and moments

- The editor's **Dark Motes** preset (Ink Lift until 2026-12): iron-gall motes lifting off a shelf bay. **Glow Points**
  (Green Points) are the green that stays put as the dark comes up.
- **Day & Seasons** had this game's palette until 2026-12 (paper-yellow summer, tea-coloured autumn, `writing/seasons.md`),
  opening in late autumn. The house's own keys are in its scene and have not changed.
- The grade's `edge`: a page's edges. The warm tint (≈ 1.08 1.0 0.86) is the page-light.
- The 2048 ParticleEmitter capacity came from the 32-room house: each of its effect props had its own emitter.

## Physics (`bliss/docs/physics.md`)

### Component types that could opt into tracked state
From "Only what changed: the gather, the contacts and the hash (2026-11-28)".
- The game's own types, MMItem and MMSlot, are about 5 MB at 35k volumes. They can opt into tracked state too.
  Their hash would change the same way, once, and their per-tick read loops would need the `_c` accessors to
  gain from it.

### What the scenes in the doc were
The figures stay in the doc; these are the game's names for what they were measured or seen on.
- The house: 30-40k rigid bodies, rooms of 1,000 or more books each. The doc says "a large indoor scene".
- The scene of 31 rooms (the walkability audit; 3 rooms of 31 with a box jammed in a stair's ramp) is the house.
  The jammed boxes were found after each room's mess was woken.
- "Three faults found in densely packed regions (2026-11-30)": the packed curse rooms, 1,200 loose books a room.
- The held-back pushed body at 3.35 m/s (2026-12-06, the `physics_bodies` entry): a pushed book.
- The big pile deferred for good behind a held body's island (before 2026-12-06): the books of Of Sparks.
- "A push is a wake too" (2026-11-28): the curse stress run. A book authored 5 cm into a case top, pushed
  sideways at 0.8 m/s by a curse, left upward at 11 m/s and flew 3.6 m.
- The set-down flung 19 m in 12 ticks (2026-12-04): the Hearth Hall's letter and the book beside it, into the
  Vestibule.

## Networking (`bliss/docs/networking.md`)

### Input delay under load
- Manuscript Mastery's house, four Edge pages on one machine (~20 frames/s each; `tests/probe_coop_rate.js`):
  D 2 -> 18.6 ticks/s, 3 -> 22.7, 4 -> 26.7, against `sim_hz` 30.

### Packages and joins, in the game's house
- 41,363 objects, 2026-11-28, four Edge peers on one machine, the game's own four-peer suite (`tests/e2e_coop4.js`
  is the four-peer test the doc named): a 9.2 MB snapshot, a 3.3 MB package.
- 53,926 objects, a 12.0 MB baseline: the delta table. Its rows were "as it starts", "30 % restored" and
  "80 % restored" (restored = the share of the house's books shelved in their right places). The engine doc says
  "in place" for "restored".
- The 54k-object house: the joiners that spent 10-50 s in catch-up, and the co-op soak of about 20 minutes that began
  to fail texture requests. The 40-minute soak with every hash agreeing is `tests/soak_coop.js`.

### Local prediction
- The game's is in `src/mm_player.cpp` (LOCAL PREDICTION); its `move_character_vy` keeps the fall speed in a local.
  What must ride the body is the book in hand (`world_render_nudge`).
- Latency: `tests/probe_latency.js`, RTX, 60 Hz: solo, input to the camera moving went from 42 ms median (66 worst)
  to 18 (23). Walking in the open, into a wall and along it: 0 corrections.

### Desync forensics
- `tests/e2e_coop4.js` turns `bliss_hash_parts_enable` on in every page and names the differing types when a tripwire
  latches. The pair that usually differs together: a book's body and its item.

### Session rules
- The game's own rule the doc gave as an example: who pays for a hint.
