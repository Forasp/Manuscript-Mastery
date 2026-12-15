# Large worlds: many small bodies

The design target: **200–1000 small dynamic bodies a room, across 32 rooms**, about 20,000 in one
scene. Every one is an item with a `RigidBody` (the advanced physics model, `docs/physics.md`),
drawn from one mesh with a per-item texture variant. Most rest almost all the time; only the
rooms someone is in are awake (`docs/regions.md`). This page is what that costs, which engine
features make it fit, and what a project sets for it.

The numbers come from two tests. Their fixture is the densest resting case the engine has: thin
boxes packed upright, face to face, on shelves (the fixture calls them books).

- `bliss_smoke --library-stress [budget]` (ctest `library_stress`, `library_stress_budget`):
  native. Env: `BLISS_STRESS_ROOMS` (32), `_BOOKS` (625 a room), `_ONE_ROOM` (1000), `_HZ` (30).
  `BLISS_STRESS_POOLS=1` prints the sim heap pool by pool; `BLISS_STRESS_ZONES=1` every profiler
  zone of a tick; `BLISS_STRESS_NO_TOUCH=1` leaves out the barrier check below.
- `tests/e2e_library_stress.js`: Edge with WebGPU, the same scenes published from a scratch copy
  of the `bighall` fixture and played in `game.html`. `LIB_BUDGET=0` measures without the awake
  budgets; `LIB_ATLAS=0` draws with a plain 16-layer texture array instead of an atlas.

Both measure two scenes at 30 Hz:

- **A.** One room, 1000 bodies placed **awake** on 20 shelves. Every body settles at once, then
  rests.
- **B.** 32 rooms × 625 bodies, placed asleep. The avatar's room is awake; the other 31 are
  dormant.

## The features it uses

| problem at this scale | feature | where it is documented |
|---|---|---|
| A body at rest cost pairs, contacts and hash time every tick; touching one woke its whole row | **Resting is free, waking is local**: passive pairs are never made, a sleeper wakes only when pushed | `docs/physics.md` ▸ Resting is free |
| A whole room woken at once was a 75–90 ms settle | **Settle budget** (`physics_awake_budget`, default 120): islands take turns | `docs/physics.md` ▸ Waking a room |
| The advanced model's buffers were sized for every room at once: 94 MB | **Awake budgets**: caps `physics_bodies` / `physics_colliders` / `physics_pairs` size the solver for what is in the world | `docs/physics.md` ▸ Awake budgets, `docs/project-json.md` ▸ Awake budgets |
| A component pool that did not fit the sim heap registered with no memory | It says so at boot and holds nothing | — |
| The hash folded a 504-byte RigidBody byte by byte | **Hash words**: advanced-model types (`RigidBody`, `Joint`, and `Collider` under the advanced model) fold a u64 at a time (`ComponentTypeDef::hash_words`); no pinned hash moves | `docs/physics.md` ▸ Resting is free |
| A full string table refused every name after it (20,482 names, a 16,384 cap) | **Growable string table**: it grows past `strings` / `strings_kb`; payloads never move | `engine/core/datatable.h` ▸ THE TABLE GROWS |
| Join and resync packages carried the whole snapshot: 19 MB, 70 % zeros | **Join codec**: the package is packed with `engine/core/lz` (package v2) | `docs/networking.md` ▸ Drop-in sessions ▸ The package |
| Snapshots carried every zero | **Packed snapshots**: each component's zero runs are packed (snapshot v2) | `docs/physics.md` ▸ Resting is free |
| 31 sleeping rooms still cost every pass a walk over every object | **Transform write barrier and awake-instance lists** | *Sleeping rooms cost nothing per object*, below |
| More than 256 texture variants a room (WebGPU's default texture-array limit) | **Material atlases**: `.bmat` `"atlas": [cols, rows]`, `"atlas_pad"` | `docs/lighting.md` ▸ Atlases |
| Publish, the compiler and the sim runner booted the 32 MB dev heap, so a project's big pools failed ("attach MeshRenderer failed (component cap?)") | Tools boot the project's heaps (`applyProjectBoot { heaps: 'sim' }`, `tools/project_boot.js`) | `docs/project-json.md` ▸ Heaps |

Draw calls were never the problem. Instancing already groups by (mesh, material), so 1000 or
20,000 bodies of one mesh and one texture array are one draw per pass. Past 256 variants a room
the material needs several variants to a layer: an atlas turns `variant` into a tile, and 4 x 4
tiles over 64 layers is 1,024 variants, still one draw. `e2e_library_stress` draws 256 variants
from one 4 x 4 atlas material.

## Before and after (Edge, WASM)

"Before" is the engine before any of these features (ccbd157). "Strings and codec" is the join
codec, hash words, awake budgets and growable strings alone. "All" adds resting is free (with
packed snapshots) and material atlases. The settle budget and the transform barrier came later;
their own numbers are in `docs/physics.md` ▸ Waking a room and in the section below.

| | before | strings and codec | all |
|---|---|---|---|
| A settling, sim ms/tick | 26.8 avg, **75 max** | 26.1 avg, 73 max | 24.9–25.3 avg, 79–90 max: a whole room waking is still a full settle (see the settle budget) |
| A at rest, sim ms/tick | 3.27 (physics 2.40, hash 0.79) | 2.36–2.64 (hash **0.19**) | **0.79–0.92** (physics 0.63–0.73, hash 0.10) |
| B one room occupied, sim ms/tick | 2.56 (physics 1.27, hash 0.62) | 2.59–2.67 (hash 0.41) | **1.90–2.15** (physics 0.81–0.90, hash 0.34) |
| draw calls (A / B) | 5 / 5 | 5 / 5 | 5 / 5, with 256 atlas variants |
| frame (CPU) / renderer JS, B | 0.69 / 0.55 ms | 0.73 / 0.58 ms | 0.78 / 0.61 ms (atlas), 0.78 / 0.62 (layers) |
| snapshot, B | 19.2 MB | 19.2 MB | 8.8 MB |
| **late join / resync package, B** | **19.2 MB** | **2.23 MB** (written in 45 ms) | **2.19 MB** |
| late join package, A | 0.96 MB | 0.12 MB | 0.12 MB |
| world save (`world_serialize`), B | 0.34 MB | 0.34 MB | 0.34 MB |
| **sim heap in use** | **138.8 MB** (physics 94.1) | **65.5 MB** (physics 20.8) | 65.6 MB (physics 21.0) |
| string table | 16,384 cap: past it refused | grows from 4,096 to 20,523 | the same |

Native, all (`--library-stress budget`): A at rest 0.39 ms/tick (gather 0.10, solver 0.16,
contacts 0.03, hash 0.08); B one room 0.98 ms/tick; B with every room held awake past the budget
(4,096 stepped) 3.8 ms/tick. Before: 1.79, 1.9 and 40.4 (every room stepped).

## What a project sets

The stress test's project:

```json
"caps": { "entities": 32768, "colliders": 32768, "collider_pairs": 65536, "renders": 32768,
          "scene_kb": 65536, "save_kb": 65536,
          "physics_bodies": 4096, "physics_colliders": 8192, "physics_pairs": 16384,
          "components": { "RigidBody": 32768, "MeshRenderer": 32768 } },
"heaps": { "persistent": 16, "sim": 128, "asset": 64, "frame": 8, "debug": 8 }
```

Caps size pools and buffers once, at boot (`bliss_set_cap` before `bliss_init`; an unknown name
is refused and said on the console). `docs/project-json.md` ▸ Caps lists every name and default.
The ones that matter here:

- **`components`:** one pool per type, by name (`"component:<Type>"` to `bliss_set_cap`). The
  RigidBody pool otherwise follows `colliders`.
- **`strings` / `strings_kb`:** no longer need raising. The table boots at `strings` (default
  4,096) / `strings_kb` (256) and grows past them, up to `strings_max` (4,194,304) /
  `strings_max_kb` (262,144); a full table says so once, with the cap to raise. The stress test's
  20,482 names take the boot table of 4,096 to 32,768 in four steps, and the replay hash is the
  one a table booted at 32,768 gives (`be942f5ec2c204e5`, `--library-stress budget`). Payloads
  live in chunks that are never moved or freed, so a pointer that `get_str` handed out stays
  good; indices, dedup and the written blob are exactly a big table's. Capacity is never
  serialized or hashed. `bliss_table_count()` / `bliss_table_bytes()` say how full it is.
- **`save_kb`:** must hold the unpacked snapshot, 19.2 MB for scene B, on the host and on every
  joiner (a package bigger than the joiner's `save_kb` is refused).
- **The physics budgets:** here four players in four rooms of 1000 bodies. Past a budget the
  gather stops in attach order, and the console says which cap to raise (`docs/physics.md` ▸
  Awake budgets).
- **`heaps`:** MB per heap; `sim` holds every component pool and the solver
  (`docs/project-json.md` ▸ Heaps). The editor, the dev game page and a page with no `heaps`
  boot on `HeapConfig::dev_small` (32 MB sim).
- **Resting bodies placed asleep** (`start_asleep` 1000) cost nothing until touched. Placed awake,
  a full room settles all at once (with the settle budget, inside the tick).

## Sleeping rooms cost nothing per object (2026-11-27)

The 31 sleeping rooms of scene B still cost the occupied room about 1.2 ms a tick in Edge, and
the frame 0.5 ms: every pass walked every object, asking each one whether it was asleep. Five
passes are now bounded by what is awake. Nothing to turn on: a dormant Region seals its subtree.

| pass | before | now |
|---|---|---|
| the composes (`update_world`, `compose_after_tick`) | every object, every pass | a **sealed** subtree (a dormant Region) is skipped unless something in it was written; a write barrier in `EntityPool` (`local()`, `set_active`, create, reparent, destroy, a restore) marks what was written (`engine/scene/entity.h` ▸ SEALED SUBTREES) |
| `tick_all`, `frame_all`, the hash, the physics gather, the contact walk | every instance, asked the frozen test | the **awake instances**, a list per type kept against the frozen set's generation and the pools' layout (`ComponentSystem::live_instances`, `LIVE_TICK` / `LIVE_HASH`); a callback that attaches or detaches mid-pass ends the list there and the pass goes on one by one |
| the render rows (`cache_world`) | every MeshRenderer, every tick | only the rows whose object's world changed (`EntityPool::world_stamp`) |
| the entity view (`bliss_entity_view`, every frame) | every object's pose and facing, every frame | only the rows whose object's world changed |

Nothing is computed differently, only not recomputed: the replay hashes of `--library-stress` and
`--library-stress budget` are the ones a build before the barrier gives (`e40613fb1d6b746c`,
`e3e7d6ae1a494e9c`, with `BLISS_STRESS_NO_TOUCH=1`), and every pinned smoke hash passes. The
barrier checks itself: `EntityPool::worlds_match_full()` (`bliss_worlds_match_full()`) composes
every object from scratch and compares. `--library-stress` and `e2e_library_stress` call it, and
move a body in a sleeping room by hand to see the write land. `bliss_compose_visited()` and
`bliss_compose_skipped()` report the last compose. `bliss_tests` ▸ sealed subtrees writes through
every path, inside and outside a sealed room and past the barrier's list.

| scene B, one room occupied | before (b23661f) | now |
|---|---|---|
| Edge, sim ms/tick | 2.01–2.09 (physics 0.88, hash 0.38–0.40) | **0.70–0.79** (physics 0.47–0.53, hash 0.06) |
| Edge, frame / renderer JS | 0.85 / 0.68 ms | **0.34 / 0.23 ms** |
| native, ms/tick | 1.0–1.1 | **0.36–0.49** |
| objects the compose visits | 20,481 | 673 (31 rooms skipped) |

A sleeping room's seal is a hint, not a promise. Correctness is the barrier's: a room that woke
but is still sealed composes everything that moved in it. A reader that only looks takes
`local_c()`, which marks nothing. A caller that kept a `Transform&` from `local()` across a compose
and wrote through it later would not be seen. Nothing in the engine does; keep it that way.

## Only what changed, at 41k objects (2026-11-28)

A real game's house (41,362 objects, 32 rooms, one awake) still took 14–30 ms a frame
in its busiest rooms in Edge. The section above bounds the passes by what is awake, but several
paths still walked every object or every mesh to find the few that changed, and two of them were
asked thousands of times a frame by game code. Each is now bounded by what changed, and each
falls back to the full walk whenever it cannot trust its shortcut:

| path | before | now |
|---|---|---|
| `world_render_pos` / `world_render_quat` (game code: per sound, marker, held thing) | scanned every MeshRenderer for the object | `ComponentSystem::instance_index`, the pool's own entity index |
| `region_gate()` (game code asks it per object: `in_world` → `world_region_frozen`) | signed every Region's state on every call | a memo, dirtied wherever a Region's `awake` can be written (the boundary, attach, a world cleared, built or restored, every frame) and keyed on the tick, the structure, the Region count and `game_ticks` |
| the entity view, the render rows (`cache_world`) | every object / every MeshRenderer, comparing stamps | the objects in the `EntityPool` **change log** since the last look: a ring of `CHANGE_LOG` (4096) objects each compose stamped. Walks everything when the log overran or the structure, layout or count moved (`entity.h` ▸ THE CHANGE LOG) |
| the tick's roll (`prev = curr`) | a copy of every row | only the rows the refresh wrote (a moved-row list; every row when it overran) |
| the render list (`bliss_render_instances`) | every MeshRenderer, asked the frozen test | the awake rooms' meshes: a list in shell memory, rebuilt with the frozen set or the pools' layout |

The proof is `bliss_smoke --web-perf` (ctest `web_perf`). It runs a scripted session on a 32 × 1250
house twice: with the shortcuts, and with `g_full_walks`, which makes every shortcut take the walk
it replaced. The session walks rooms, moves books and a shelf, moves a mesh, makes and destroys
objects, restores a snapshot and overruns the log. Every frame must give the same tick hash,
entity view, render rows (prev and curr) and render list, bit for bit. `tests/e2e_web_perf.js`
does the same comparison in an Edge page, through the test-only export `bliss_set_full_walks`.
The counters `bliss_view_stat`, `bliss_cache_world_stat`, `bliss_region_gate_stat` and
`bliss_mesh_live_stat` say which path ran.

| the house, Edge (interleaved A/B, same load) | before (409f138) | now |
|---|---|---|
| frame, the four busiest rooms (median) | 13.9–29.6 ms | **1.6–2.9 ms** |
| `bliss_frame` (tick + compose), per frame | 9.5–25.9 ms | **0.27–0.37 ms** |
| renderer JS | 2.0–2.8 ms | 1.1–2.0 ms |
| boot: first lit frame / all assets in | 6.1–6.8 s / 16.9–17.8 s | 6.1–6.4 s / 12.0–12.8 s |
| native (`--web-perf`): entity view / render list / 400 `world_render_pos` / 8000 `world_region_frozen` | 0.61 / 0.45 / 7.7 / 1.17 ms | 0.018 / 0.058 / 0.02 / 0.03 ms |

Draw calls are unchanged (89–272). The volumes are already instanced: 1,433 listed instances
are 106 (mesh, material) commands, drawn once in the scene pass and once in each of 3 sun
cascades.

## The house at 35k volumes (2026-11-28)

Rooms of 1,000+ books, 30-40k rigid volumes: the solver now steps only what moves
(`docs/physics.md` ▸ Stepping what moves), so the caps a project of that size sets are these.
`bliss_smoke --house-physics` runs 40 × 1,000 in them.

| cap | for 35-40k volumes | why |
|---|---|---|
| `component:RigidBody` | 40,960 (or the next power of two over the volumes) | every volume is a body; a body's state is 504 B (20 MB at 40,960) |
| `colliders` | 65,536 | one a volume (the game slims each volume to one) and the rooms' statics |
| `physics_colliders` | the live colliders of the rooms awake at once (16,384 holds four rooms of 3,000) | the query world holds every collider in an awake room |
| `physics_bodies` | 2,048 | what moves in a tick, not what sleeps |
| `physics_pairs` | 16,384 | the solver's pairs |
| `entities` | 2^18 at five objects a volume, 2^17 at two | |
| `save_kb` | 24,576 or more | the unpacked snapshot is about 0.45 KB a volume (17.7 MB for 40,000) |
| `heaps.sim` | 192 MB holds it | 40 × 1,000: 105 MB used with the budgets above, 214 MB with the solver at the pool's size |

## 120k objects (2026-11-28)

A large world of many regions, most of them dormant, full of small resting bodies.
`shell/scale_world.inc` builds it from engine components: 33 regions x 1800 bodies. Each body is a
named object (a mesh, a box collider, a rigid body placed asleep) with a named anchor, so the world has
120,055 objects and 120,060 unique strings. `bliss_smoke --scale` (ctest `scale`) and
`tests/e2e_scale.js` (an Edge player page) measure it end to end. It is test code: a web build has it
only with `-DBLISS_TEST_FIXTURES=ON`, and no shipped build does. Both assert that everything round-trips, and print the
timings without asserting them.

**No engine limit stands in the way.** The ceilings were already far above this size:

| limit | ceiling |
|---|---|
| `entities` | 1,048,576 |
| `renders` / `collider_pairs` | 1,048,576 |
| `colliders` | 262,144 |
| `scene_kb` | 256 MB |
| `save_kb` | 512 MB |
| string table | grows to 4,194,304 entries / 256 MB (`strings_max`) |

A project raises its own caps. The ones this world needs:

```json
"caps": { "entities": 262144, "colliders": 131072, "collider_pairs": 131072, "renders": 65536,
          "scene_kb": 32768, "save_kb": 49152,
          "physics_bodies": 4096, "physics_colliders": 8192, "physics_pairs": 16384,
          "components": { "RigidBody": 65536, "MeshRenderer": 65536 } },
"heaps": { "persistent": 16, "sim": 384, "asset": 64, "frame": 8, "debug": 8 }
```

- `entities`: a power of two above the object count, with room for what play makes.
- `scene_kb`: holds the raw `.bsb`.
- `save_kb`: holds the raw snapshot, on the host and on every joiner.
- `sim`: holds every pool plus the solver. This world uses 198 MB of it.

| at 120,055 objects | native | Edge (player page) |
|---|---|---|
| build the world | 0.25–0.31 s | 0.22 s |
| a frame, the player in one region (32 dormant) | 1.1–1.5 ms | 0.95 ms (`bliss_frame`, median) |
| `.bsb` | 20.4 MB raw, 2.8 MB LZ | 20.4 MB raw, **1.5 MB gzipped** (the export's download) |
| `.bsb` written / loaded | 54–66 ms / 0.19–0.27 s | 0.10 s / 0.18 s |
| snapshot (a join package's world, a load point) | 33.4 MB raw, 9.8 MB LZ | 7.0 MB gzipped |
| snapshot written / restored | 38–45 ms / 0.15–0.18 s | 0.10 s / 0.13 s |
| join package (the snapshot, LZ) | 9.8 MB | |
| save, one region visited | 0.93 MB in 0.33 s | 1 KB right after a load |
| save, all 33 regions visited | 30.6 MB raw, **1.3 MB LZ** (a save file is packed) | |
| memory | sim heap 198 MB | wasm 883 MB of the 2 GB cap, JS heap 71 MB |
| four players in four regions (4 awake, 29 dormant) | a frame 3.5 ms, sim heap 198 MB, snapshot 34.8 MB | `bliss_frame` 2.0 ms, wasm 883 MB |

Measured again natively on 2026-12-14 (a faster machine, the same world): a frame with one region awake
0.15 ms, four players in four regions 0.53 ms, sim heap 188 MB, snapshot 35.6 MB. A save after the player
has visited every region is now under 0.1 MB, where the table says 30.6 MB: resting bodies no longer add to it.
The Edge column has not been measured again.

What the numbers say:

- **The scene file is not the download problem it looked like.** It is 20.4 MB raw (360 B a
  body) and 1.5 MB gzipped; the export gzips it.
- **Room-by-room streaming** (`docs/lighting.md` ▸ Room-by-room streaming) streams a region's
  assets with the region. The objects themselves are all loaded at boot. At this size that is
  0.2 s and 200 MB, and the dormant regions cost nothing a frame.
- **A body that has ticked once differs from the body as built.** Its runtime fields change: the
  last pose, the contacts, `has_last`. So every region the player has visited adds its bodies to a
  save, at 532 B each.
  - Raw, a world that was all visited saves 30.6 MB; packed, mostly zeros, it is 1.3 MB.
  - Saves are packed on disk (`engine/core/save_file.h`), but the raw size is what a save is
    built in.
  - Eliding a resting body's zero fields is the physics model's to decide: those fields are what
    let a loaded save replay exactly.
- **The save was twice as slow as it needed to be** at this size, ~0.6 s, mostly rehashing and a
  types × members scan. Its sets are now sized up front, the orphan pass runs only when a copy's
  part exists, and the built members are bucketed by type once. It is byte-identical
  (fnv `9a96f279196e5fe1`) in 0.33 s.
- **Region residency (dormant regions kept stored, out of the pools) is not needed at this size.**
  - The whole world is resident and the page holds 883 MB of wasm memory, one player or four. The
    heaps are reserved at boot, so more players awake do not grow it.
  - That is under the 1.5 GB a web build should stay within.
  - A dormant region costs memory, not frame time: 198 MB of sim heap for the whole world, including
    a 4-byte entity lookup per type per object.
  - The sim heap can be cut to about 256 MB (198 used, plus headroom) to bring the page near 750 MB.
  - A world that outgrows that can keep its dormant regions stored: `docs/residency.md`.
- **What still costs a walk of every object:** a save (by design: it compares every object with
  how it was built), a snapshot, and a `.bsb` load. Each is a fraction of a second at 120k.

## Known, not changed

- **Settling.** Without the settle budget, 1000 awake bodies average about 25 ms a tick and peak
  at 75–90 ms in Edge, and a woken room of 625 takes about 7 ms a tick natively while it settles.
  Resting is free and a pulled body is local (3 bodies wake, not 100), but a whole room woken at
  once is a full settle. The settle budget (`physics_awake_budget`, default 120 bodies solved a
  tick) bounds it: 1000 packed bodies pushed at once go from 75–90 ms ticks to a worst tick of
  16.5–27.3 ms in Edge, and natively from 71 ms average, 85 max, to 5.4 and 7.6
  (`docs/physics.md` ▸ Waking a room). Scene A was not re-measured with it. Resting bodies are
  best placed with `start_asleep`.
- **What still walks every object:** `region_gate` when the set of sleeping rooms changes (once
  per change), the change-log readers when they fall back (a structure change, an overrun log), a
  snapshot or a save (every object, by design), and the editor, where nothing sleeps.
- **Snapshot size.** The snapshot is every byte of every component, so the buffer must hold
  19.2 MB unpacked however it is packed for the wire.

History: these features were built on separate engine branches in 2026-11 and merged together;
`docs/status.md` and `docs/decisions.md` keep the branch-by-branch record.
