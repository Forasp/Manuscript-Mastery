# Physics residency: only occupied rooms keep their physics

Status: built: store and load, boot without every region resident, the snapshot, saves, the
records out of the wasm heap on the web, the project.json key (`bliss_smoke --residency`, ctest
`residency`). Next: the load hitch measured in Edge, the 4-peer soak, the game side.

## Measured on a large project's scene (2026-12-02)
A large project's scene, measured in a game's build: 118,599 objects, 32 regions. Natively, the player alone, 93 ticks at 30 Hz.

| | residency off (today's caps) | residency on (the caps below) |
|---|---:|---:|
| heaps.sim used | 436.4 MB of 512 | **206.2 MB, run at heaps.sim 256** |
| advanced physics buffers | 226.8 MB | 33.5 MB |
| RigidBody, Collider, ColliderOffset pools | 42.9 MB | 8.7 MB |
| live rooms / stored | 32 / 0 | 1 / 31 |
| records held (outside the sim heap) | — | 21.0 MB |
| a room's load (the last) | — | 0.3–0.6 ms |
| snapshot | 32.5 MB | 32.6 MB (records packed as the pools are) |
| save | 3.91 MB | 3.89 MB |

The rest of the 206 MB:
- entity table 69;
- component lookups 47;
- renderer pools 33;
- game pools 7;
- lockstep 4.

### In Edge, the same large project's scene published (2026-12-02)
Headless Edge on a mid-to-high-end laptop GPU, `?gfxbench=0`, the player alone, teleported through the 10 busiest regions.
The game side is not residency-aware yet: no `phys_resident`, no reconcile pass.

| | residency off (sim 512) | residency on (sim 256, the caps below) |
|---|---:|---:|
| wasm memory | 1,069.6 MB | **872.9 MB** |
| heaps.sim used | 439.2 MB | 209 MB |
| live rooms (walking / at rest) | 32 | at most 3 / 1 |
| records out of the wasm heap (the page holds them, packed) | — | 4.9–5.5 MB |
| a room's physics loaded (bliss_residency_stat 6) | — | 0.5–1.1 ms |
| the room-entry frame (the teleport, the wake, streaming) | 22–36 ms | 23–31 ms |

**A room's load adds no hitch we can see.** It is 0.5–1.1 ms inside an entry frame of 22–36 ms either way:
the region's wake and texture streaming, which residency doesn't touch. So no doorway prefetch is built. It
would only move that millisecond.

The caps measured (project.json):

```json
"caps": { "colliders": 16384, "collider_pairs": 32768,
          "physics_bodies": 2048, "physics_solver_colliders": 4096, "physics_pairs": 16384,
          "physics_colliders": 16384, "components": { "RigidBody": 12288 } },
"heaps": { "sim": 256 }
```

`colliders` and the RigidBody pool hold the resident set: the 8 largest rooms are 14,601 colliders and 9,797
bodies. The physics budgets are physics' awake set (4877ac2).

## The rule
- A room (a `Region`) keeps its physics **resident** while any player is in it.
- When the **last** player leaves, the room goes dormant as it does today (`region_boundary`). After a
  **grace** of `grace_ticks` outside the occupied set (default 90, 3 s at 30 Hz), its physics is **stored**.
  A player who steps back through the door inside the grace causes no store and no reload.
- When a player enters a stored room, its physics is **loaded** on the tick the room wakes, at the boundary,
  before physics runs.
  - Prefetch: a room whose portal a player stands in (`region_will_wake`, the doorway rule texture streaming
    already uses) may load one tick early. That's stage 3.
- **At most 4 rooms, one per player,** in the steady state. Plus, transiently, a room inside its grace and a
  prefetched doorway. The pools are sized for that (caps, below).
- **Decided from sim state only:** occupancy at the boundary, the grace counter (sim ticks), the region's
  attach order. Never stream state, memory pressure, frame time or which room a peer draws. Every peer stores
  and loads the same rooms on the same tick.
- **Five occupied rooms** (4 players and a thrown body, or a doorway): there is no hard limit at run time. All
  of them are resident. The caps carry a margin, and a load that does not fit says so by name and leaves that
  room stored and dormant, deterministically on every peer. The caps make that unreachable in play.

## What is stored, and where
- **Types, per object in the room's subtree:** `Collider`, `ColliderOffset`, `ConvexHull`, `RigidBody`
  (whose state is RigidBodyState) and `Joint`.
  - Entities, transforms, renderers and game components stay live. Scope is deliberately narrow; extend later only if the
    breakdown says it's worth it (the pools are 43 MB of 439).
  - The solver's own transient data needs no store: contacts, pairs, the query world and the pose cache of a
    dormant room. A dormant room is already out of the solver (a5876bb), and physics rebuilds a room's share
    when it is back. That rebuild must be exact (physics owns it, through
    `layout_version` and the park).
- **The record:** one per stored room. Canonical bytes, versioned:
  - entries sorted by (entity id, type id);
  - each entry: the entity, the type, `started`, `was_active`, the serializer's `base`, and the state's bytes;
  - never pointers or padding of a host struct: the state structs are fixed-layout integer records (they are
    hashed and snapshotted already).
- **Its digest:** FNV-1a over the record bytes. It is computed identically by every peer.
- **Where:** out of the sim heap.
  - Natively, an in-process store first (rounds 1–2), then a per-session file store.
  - On the web, outside the wasm heap: the shell keeps the bytes (a JS-side blob; IndexedDB later), given and
    taken through two exports.
  - The engine keeps only each record's length and digest.
- **Ids:** the room's entities stay alive; the stored ones are **parked** (`bliss_entity_park`, physics
  0083b10). A parked id reads frozen in every contact, touch and joint, so a pair across into a stored room is
  suspended, not ended, and a joint with a stored end waits.

## The hash
- A dormant room's objects are already passed over by the tick hash (`region_hash_skip`). Its `digest`, taken
  at the boundary it went dormant, is hashed in their place. Storing does not change that digest.
- **The rule:** the room's digest = hash(the live, non-stored part as today, record digest). So the digest is
  the same whether the physics is live or stored, at every tick, on every peer:
  - at dormancy, the record digest is computed from the live pools' bytes, by the same writer that stores
    them;
  - after a store, from the record.
- **Instance order:** a store detaches (swap-remove) and a load re-attaches (append), so a room comes back
  with its instances in a different pool order than a run without residency. That is identical on every
  peer, the same rule on the same ticks. A snapshot carries pool order, so a joiner gets it too.
  - A residency-on run is not hash-equal to a residency-off run. **Residency off changes nothing** (every pin
    holds).

## Boot: never every region in the pools
With residency on, a scene load attaches physics components only for rooms that start resident. Every other
room's physics goes straight into its record as the .bsb is read:
- the state is built as an attach builds it (zeroes, field defaults, `on_attach`, each field set with its
  clamp and `on_field_changed`) into a scratch state, not a pool;
- entity references are resolved by the loader's own fix-up pass.

So the pools are sized for the resident set from the first tick. The rooms resident at load are those an
occupant starts in. The rest load on their first occupied tick.

## Portals: things that change rooms
- **Rooms never touch:** each is its own space, reached through a portal. No body or contact spans two rooms,
  and nothing is built for one that would. The park stays as a cheap safety net.
- **Doors are load doors:** a door journey fades from black over 0.45 s. The destination room is loaded on the
  tick its first player arrives, under the fade.
- **No doorway prefetch:** a load measures 0.5–1.1 ms in Edge, well inside the fade. Prefetch would only
  move that millisecond.
- **What crosses** is carried, bagged or thrown bodies, and a player mid-portal. Ownership moves at the
  portal tick (`residency_transfers`, at the boundary, on ticks the tree's structure changed):
  - a live physics object now under a **stored** room joins that room's record (detached, parked);
  - a stored object now under another room leaves its record: into the new room's record if that one is
    stored, else into the pools as a load would put it;
  - the records touched get new keys and digests, and their Regions' digests are taken again.
- **A load that does not fit** first stores the rooms still in their grace, in attach order: a room someone is
  in outranks one somebody just left. If it still doesn't fit, it is refused whole on every peer:
  - the room stays stored, and the console names the pool;
  - the game reads `world_region_resident` false and holds a body that arrived there (the game's transit
    hold);
  - it is tried again every tick the room is awake.
- **The delta join package:** its baseline is taken after the scene's records are built
  (`net_baseline_capture` after the load's staging), on host and joiner alike. So a join ships only what
  changed: about 1 MB in the soak, not the 21 MB of records.

## Saves and joins
- **Save:** the stored records travel with the save, each as itself (their bytes are small: 21 MB raw for
  the 118,599-object test scene, about 140 B a collider and 504 B a body, far less deflated). Stored rooms stay stored on
  load. The live set is rebuilt from occupancy at the loaded tick.
- **Snapshot and join package:** every stored record and its digest, plus the resident set, the grace
  counters and pool order. A joiner holds exactly what the host holds at the join tick. We
  ship all records, not only those the joiner holds. A record not yet received can never be met at a load
  tick.

## Caps
- `physics_bodies`, `physics_solver_colliders` and `physics_pairs`: the awake budget (physics 4877ac2).
- `physics_colliders` (the query world) and the `colliders` pool cap: the resident set, 4 rooms plus a
  doorway each plus a margin. On the 118,599-object test scene that's the 8 largest regions' 14,601 colliders, so 16,384.
- The `RigidBody` pool: `colliders` today. It gets its own cap, sized at the 8 largest rooms' 9,797 bodies,
  so 12,288.
- Target heaps.sim ≤ 256 MB on the 118,599-object test scene (the breakdown estimates about 216).

## API
- project.json `"residency": { "physics": true, "grace_ticks": 90 }`: the shells apply it before the first
  scene. Published in the index; a built page carries it in `BLISS_PROJECT`. Engine:
  `world_residency_set(bool on, int grace_ticks)`, before the scene loads.
- **The tools' pools:** a tool (the scene compiler, a publish, the server's runs) builds every region at once, so
  with physics residency on it boots its colliders and RigidBody pools at `"all_regions_colliders"` /
  `"all_regions_bodies"` in the same block (default 65,536 each; `tools/project_boot.js`). The game never uses
  them. A project.json written with the keys' first names, `"house_colliders"` / `"house_bodies"`, still boots
  the same (`tests/project_boot_test.js`).
- **Out of the wasm heap (web):** a stored room's record is packed (zero runs, about 22% of its size) and
  handed to the page (`Module.__res`, a Map of byte arrays). It comes back one room at a time, only while
  something needs its bytes: the room's load, a snapshot or a save writing it, a save being laid over it.
  Wasm keeps its digest and its (entity, type) keys.
  - Natively the bytes stay in the process.
  - `bliss_residency_offload_test(1)` runs the web's path in a native test. The residency test runs
    everything again that way, and must give the same hashes.
  - `bliss_residency_stat(8/9)`: bytes out of wasm, packed and raw.
- `bliss_physics_live_regions()`: rooms with physics resident now (the soak fails above 4).
  `bliss_physics_stored_regions()`, `bliss_residency_stat(k)`: stores, loads, bytes stored, the last load's cost.
- `RegionEvent` gains nothing. A game that cares asks `world_region_resident(region)`.

## Stages
1. **Store and load,** native: the record writer and reader, attach-restore, park, the grace, the boundary
   decision. The test: a room stored and loaded 100 times with every byte back; two players in a room and one
   leaves (no store); the last leaves (stored after the grace); re-entry within the grace (no reload); hashes
   identical between two residency-on runs, and one of them through a snapshot round-trip.
2. **Boot without every region resident** (load-time records), the caps lowered, the snapshot and save carrying
   records, heaps.sim measured.
3. **The web store** (the bytes outside the wasm heap), the doorway prefetch, the load hitch measured.
4. **The 4-peer soak** (`soak_coop.js --mode residency`), with the game side (its
   `phys_resident`, the reconcile pass).
