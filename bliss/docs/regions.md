# Regions: rooms that sleep

This page is the reference.
The model is `engine/scene/region.h`; the passes that honour it are in `shell/main.cpp`; the
game-facing calls are in `game/world_api.h` ▸ *regions*.

A game's world can be many big rooms (186 m² and up, several floors). They are separate, distant
places in **one scene**, joined by portal doors (`docs/portals.md`). **Only occupied rooms simulate
and render.** A `Region` component makes its object's subtree one room. At any tick each Region
is **awake** or **dormant**.

**Turning it on.** There is no `project.json` key. Put a `Region` on the object whose subtree is
the room, fit its box (*Authoring the box*), and put a `RegionOccupant` on whatever should keep a
room awake (the avatars). A scene with no Region behaves exactly as before: nothing is frozen and
the tick hash does not move.

## What dormant means

A dormant room is a room where time has stopped. Everything at or under a dormant Region is
**frozen**:

| | while dormant |
|---|---|
| physics, both models | not gathered: no integration, broad phase, contacts or joints. Every body keeps its exact pose, velocity, sleep counter, queued forces, hold, `has_last` / `has_prev` and contact memory. Physics queries (`world_phys_*`) do not see it. |
| contacts across the edge | a pair between a frozen collider and an awake one is **suspended**, not ended. Both sides keep it, and it stays or ends (EXIT) once both are in the world again. |
| components | `tick_all` and `frame_all` pass over its instances entirely: no `on_start`, `on_enable`/`on_disable`, `on_tick` or `on_frame`. An instance that never started starts when the room wakes. |
| game systems | the engine cannot see a game's own pools. A system that iterates them asks `world_region_frozen(e)` and skips, exactly as the engine does. |
| meshes, sprites | not in the instance list or the sprite list, so they are not drawn and cast no shadow. |
| lights | dropped before the light list, the view cull and the **shadow budget**. A dormant room's lights take none of the 256 places and none of the cube shadow slots. The sun is the first *awake* `Light`. |
| environment, atmosphere | the first `Environment` / `Atmosphere` that is not frozen is the one drawn, so each room may carry its own ambient and fog. With no regions this is the first, as before. |
| particles | its emitters are not listed. They owe nothing while it sleeps, so there is no flood of smoke on waking, and a burst waits for the room to wake. |
| decals | not listed. |
| audio | its looping sources are stopped with a 0.3 s fade when it goes dormant and started again when it wakes. A one-shot asked of an object in it is dropped. `bliss_audio_replay_loops` skips it. |
| transforms | its subtree is **sealed**: the compose skips it unless something in it was written (`docs/scale.md` ▸ Sleeping rooms cost nothing per object). |
| textures | the renderer streams the materials of awake rooms and of rooms one engine `Portal` away. A game whose doors are its own components names the rooms worth having ready with `world_render_prefetch_region(region, on)` (presentation, per peer, never hashed; `docs/lighting.md` ▸ Texture streaming). |

Waking resumes from the exact bits it stopped at. bliss_smoke proves the room's hash stream
after waking is the uninterrupted run's, shifted by the length of the sleep.

Objects under no Region are always in the world. A Region inside a dormant Region is frozen with
it. In the editor (not in Play) nothing is frozen: authoring shows every room as built.

## Which rooms are awake: the region boundary

Which rooms are awake is **simulation state**. Once a tick, at the **region boundary**, every
Region decides, in attach order, whether it is awake for this tick. The boundary runs after
commands and game motion (so an occupant who just stepped through a portal counts where it
arrived) and before physics. A change is written to the Region (`awake`, `occupants`: hashed and
saved) and published on the sim bus. From then on it holds for everything after it in the tick:
physics, components, the tick hash and the frame drawn. Every peer decides the same thing at the
same tick. A snapshot, a `world_serialize` save and a late joiner's package carry dormant rooms
and their frozen contents exactly.

`Region.control` decides:

| control | |
|---|---|
| `REGION_AUTO` (0) | awake while any enabled, active `RegionOccupant` is inside: inside the Region's box, **or anywhere under the Region in the tree** |
| `REGION_AWAKE` (1000) | held awake |
| `REGION_DORMANT` (2000) | held dormant |

`world_region_set_control` changes it. Like every change made during a tick, the new control
applies at the next boundary.

## Components

**`Region`** goes on the object whose subtree is the room. Its fields are milli, as everywhere:

| field | default | |
|---|---|---|
| `control` | 0 | auto / held awake (1000) / held dormant (2000). SERIALIZED: a game's change is saved |
| `center_x/y/z` | 0 | the occupancy box's centre, **in the region object's own frame** |
| `half_x/y/z` | 10000, 5000, 10000 | its half extents (default: a 20 × 10 × 20 m room) |
| *runtime* `awake`, `occupants`, `digest` | | written by the boundary; SERIALIZED. `digest` is the contents hashed when it went dormant (0 awake); see *Cost* |

The box turns, moves and scales with the region object. Its faces count as inside. The test is
fp (`region_box_contains`), because it decides sim state.

**`RegionOccupant`** (`enabled`, default 1000, SERIALIZED) goes on whatever keeps an auto room
awake: a player's avatar, a companion, a ghost that must keep haunting.
`world_region_set_occupant` attaches it. A `Follower` is not an occupant (`docs/portals.md` ▸
Followers).

Both are engine components appended after `ConvexHull` and `hash_only_if_present`, so a scene
that uses neither hashes exactly as it did before regions existed. The simple-model pins do not
move. Pools: 256 Regions and 64 occupants a scene (`caps.components` raises them).

## The game's calls (`game/world_api.h`)

```cpp
int  world_region_of(int entity);                  // nearest Region at or above, or -1
int  world_region_containing(int entity);          // that, else the Region whose box holds it
bool world_region_awake(int region);               // true for anything that is not a Region
bool world_region_frozen(int entity);              // under a dormant Region right now
void world_region_set_control(int region, int control);   // REGION_AUTO / _AWAKE / _DORMANT
int  world_region_control(int region);
int  world_region_occupants(int region);           // at the last boundary
void world_region_set_occupant(int entity, bool on);
bool world_teleport(int entity, int dest_parent, const Vec3fp& world_pos,
                    const Quatfp& world_rot, bool keep_velocity);
```

`world_region_containing` is what portals and the audio shell use to find the room an avatar at
the scene root stands in; when boxes nest, the smallest wins.

Region changes come on the **sim bus**, channel `CH_REGION` (4; use the name), one per change,
in Region attach order, drained with the tick's other events:

```cpp
struct RegionEvent {        // engine/scene/region.h
    i32 region;             // the entity carrying the Region
    i32 awake;              // 1 woke, 0 went dormant
    i32 occupants;          // occupants inside at this boundary
    u64 tick;
};
```

Subscribe with `W_sim_bus().subscribe(CH_REGION, ...)`. `region.h` is included by `world_api.h`,
and the constants `REGION_AUTO`, `REGION_AWAKE` and `REGION_DORMANT` are there.

Shells and tests also get `bliss_region_awake(e)`, `bliss_region_frozen(e)`, `bliss_region_of(e)`,
`bliss_region_set_control(e, control)`, and the fit below (`bliss_region_fit`,
`bliss_region_fit_value`).

## Portals: `world_teleport`

`world_teleport` moves an object and its subtree to a **world** pose under `dest_parent`, in one
step. `dest_parent` is usually the destination room's Region object or something in it; -1 is the
scene root. It is a teleport, never a sweep.

- **Velocity.** With `keep_velocity`, a RigidBody's linear and angular velocity are turned by the
  change in its world orientation: a body thrown through one door flies out of the other.
  Otherwise the velocity is zeroed.
- **Arrival.** The body arrives awake, and no trajectory is charged for the jump (`has_last` is
  cleared in the advanced model, `has_prev` in the simple one), as `world_rb_freeze` does.
- **Holds.** A hold on the body is carried across with it: the target and its last position move
  rigidly with the object, so a carried item does not yank back across the world.
- **Contacts.** Contacts in the room it left end on the next pass (EXIT events). If that room has
  just gone dormant, they are suspended instead.
- **Dormant destination.** Teleporting into a dormant room freezes the object there, mid-air if
  that is where it was put, until the room wakes.
- **Drawing.** The drawn object arrives rather than sliding across the world: its mesh blend
  restarts where it landed, and its sprite and light caches are reset.
- **Refusals.** It returns false for a dead id, or for a destination inside the object itself.

It is simulation: call it from a game command or `on_tick`, and every peer moves the same object
at the same tick. An occupant teleported into an auto room wakes that room at the next boundary
and lets the room it left go dormant.

## Cost

The frozen set is a **cache**, not state. It is a byte per object, rebuilt only when the tree's
`EntityPool::structure_version()` or the set of dormant Regions changed. Every pass that honours
regions starts with `region_gate()`, which costs O(number of Regions). Asking about one object is
then a byte read. A scene with no dormant Region never touches the bitmap.

**The tick hash folds a dormant room once.** The tick hash is the desync tripwire. When a room
goes dormant, the boundary hashes its contents into the Region's `digest`, which is hashed, saved
and carried in join packages. From then on the per-tick hash passes over the frozen contents
(`ComponentSystem::set_hash_skip`) instead of re-hashing bytes that cannot change. Without this,
hashing 3,300 frozen bodies byte by byte was 1.75 ms of the 2.1 ms a tick that ten dormant rooms
cost.

The trade: if game code writes into a dormant room's contents, the tick hash does not see it
until the room wakes, when its contents rejoin the hash. A desync there is caught at the wake,
not at the write. A deterministic write, such as a teleport into a sleeping room, is the same on
every peer and changes nothing. A scene with no dormant room hashes exactly as before.

`bliss_smoke --regions-perf` measures 11 rooms × 300 thin boxes packed on shelves: 3,300 rigid
bodies, each with a mesh, on 110 shelves. Native, release build, three runs. These were measured
before the transform barrier and the awake-instance lists, which since stopped most passes
walking a dormant room's objects at all (`docs/scale.md` ▸ Sleeping rooms cost nothing per
object, measured on a larger scene; `--regions-perf` was not re-measured):

| | sim tick | render list |
|---|---:|---:|
| all 11 rooms awake, every body asleep on its shelf | 8.5–9.2 ms | 0.045 ms |
| 10 rooms dormant, 1 occupied | 0.50–0.51 ms | 0.012 ms |
| the occupied room alone in the scene | 0.39–0.41 ms | 0.004 ms |
| **ten dormant rooms cost** | **≈ 0.11 ms** | **≈ 0.008 ms** |

For comparison, the same 3,300 bodies all settling at once take about 24.5 ms a tick. The
residue of about 0.11 ms was loops that walked every instance to skip it, with a byte read
each: the gather, the contact bookkeeping, `tick_all`, and the mesh pose cache. A sleeping room
cost about 1 µs per 30 bodies. WebAssembly, measured (`node tests/region_perf.js --engine <web build>/bliss.js`: the same scene
built through the op protocol in bliss.js, the engine the browser runs; node 24, two runs):

| | sim tick | render list |
|---|---:|---:|
| all 11 rooms awake, bodies asleep | 16–24 ms | 0.06–0.08 ms |
| 10 rooms dormant, 1 occupied | 0.86–1.21 ms | 0.016–0.024 ms |
| the occupied room alone | 0.86–0.93 ms | 0.006–0.007 ms |
| **ten dormant rooms cost** | **0–0.3 ms** (run-to-run noise) | **≈ 0.01 ms** |

In the browser, eleven awake rooms of this size, even with every body asleep, take half to
three quarters of a 30 Hz tick (33 ms). With ten of them dormant the tick is about a millisecond.

`BLISS_REGIONS_PROF=1` with `--regions-perf` also prints the profiler zones of one tick with ten
rooms dormant.

## Authoring the box

The occupancy box is easy to get wrong by hand. The default covers only 5 m either side of the
room's origin, so the upper floor of a three-storey room is outside it and the room never wakes
for someone standing there. Two aids:

- **Fit Room Box** (Edit menu) and the **`region.fit {id, pad?}`** op. They make the selected
  object a Region, if it is not one, and size its box to hold every Collider at or under it,
  grown by `pad` metres (default 0.25), in the room's own frame. A sphere counts as its cube, a
  capsule and a hull as their boxes. The op expands to `component.attach` (when needed) plus
  `component.set`, so Ctrl+Z, the history and an agent's batch undo it like any edit. The engine
  half is `bliss_region_fit(region, pad_milli)` with `bliss_region_fit_value(0..5)` (centre,
  then half extents, milli). An object with no colliders under it is refused.
- **The room box gizmo.** A selected Region draws its box in amber, labelled "room box", dashed
  when the room is held dormant. Like the collider wire it is authoring-only, never in Play or
  a built game, and never hit-tested. Its edges are drawn in short pieces, so the box stays
  visible with the camera inside the room.

`node tests/region_fit.js --engine <web build>/bliss.js` proves the fit headless:
- a turned, scaled, two-storey room's box, which ignores a collider outside the room;
- undo, with and without a Region already present, and the pad;
- the refusal of an object with no colliders;
- in Play, an occupant above the upper deck waking the room, and one past the far wall not.

## Proof

- **`bliss_smoke` ▸ "regions OK".** Three rooms 100 m apart, a shelf unit of 20 rigid bodies in
  each.
  - **Sleep mid-settle.** Room A goes dormant mid-settle with every body moving. Its hash is
    unchanged for 40 ticks while room B's stream matches a run where A never slept. Woken, A's
    hash equals the uninterrupted run's for 90 ticks, shifted by the 40-tick sleep.
  - **A save taken while A sleeps.** A `world_serialize` save, laid over a freshly built world,
    comes back dormant and wakes onto the same run.
  - **The simple model.** A room with a ram, a wall and a rider on a moving deck does the same.
  - **Teleport.** A teleport lands exact, with its motion turned.
  - **Presentation.** A dormant room draws, lights, shadows, emits, paints and sounds nothing
    (6 → 3 lights, 4 → 3 shadow slots), and its loop stops and resumes.
  - **Late join.** A late joiner arrives while A sleeps with its bodies frozen mid-fall. It
    matches the host on every tick through a body thrown into the sleeping room, the occupant
    walking into A (A wakes, B sleeps) and on into C (whose bodies, frozen since the first tick,
    finally drop).
- **`bliss_tests` ▸ regions.** The occupancy box in a turned, moved and scaled room, and
  `structure_version` moving for tree changes and only for them.
- **`node tests/region_fit.js`** (*Authoring the box*) and `node tests/region_perf.js` (*Cost*),
  both against a web build's `bliss.js`.

## Not done

- **No portal rendering.** You cannot see through a door into another room. That would be a
  second view, and the renderer draws one view a frame.
- **No automatic "awake neighbours".** A room next to an occupied one is not woken ahead of
  time. A game that wants the next room warm holds it awake (`REGION_AWAKE`) as the player nears
  the door.
- **Physics across the edge.** A body pushed across a room's edge by physics stays in the room
  it belongs to in the tree. Moving between rooms is `world_teleport` (or a reparent); nothing
  reparents by position.
