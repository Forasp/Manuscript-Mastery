# Physics — the two models

Bliss has two physics models, and a project picks one in `project.json`:

```json
{ "physics_model": "advanced", "physics_substeps": 0, "physics_awake_budget": 120 }
```

| | `"simple"` (default) | `"advanced"` |
|---|---|---|
| what it is | positional response: overlapping colliders are moved back along their own trajectories | deterministic fixed-point rigid bodies (substepped XPBD) |
| moves things | only BACK, out of overlaps the game's own motion caused | gravity, contacts, friction, restitution, joints, the hold |
| components | `Collider` | `Collider` (shapes) + `RigidBody` (bodies) + `Joint` + `ConvexHull` |
| code | `engine/sim/collision.{h,cpp}`, `collision_tick` | `engine/sim/rigid.{h,cpp}`, `physics_advanced_tick` |
| hash | unchanged since BE-9 — pinned by `bliss_smoke` | its own golden hashes, pinned by `bliss_tests` |

This page is the reference for the two models.

Both models run at the same point of the tick — after game motion and the commands, on composed
transforms, before components tick — and neither runs while an editor is authoring.

## Turning it on

| `project.json` key | default | engine call | what |
|---|---|---|---|
| `physics_model` | `"simple"` | `bliss_set_physics_model(0 \| 1)` | the model. A project setting, like `sim_hz`: every peer of a session runs the same one |
| `physics_substeps` | 0 | `bliss_set_physics_substeps(n)` (clamped 0..64) | advanced only: substeps a tick. 0 is about 200 a second (`ceil(200 / sim_hz)`: 20 at 10 Hz, 7 at 30 Hz) |
| `physics_awake_budget` | absent: 120 | `bliss_set_physics_awake_budget(n)` | advanced only: the settle budget, awake bodies solved a tick (0 = no limit). See *Waking a room* |
| `caps.physics_bodies` | the RigidBody pool | `bliss_set_cap` before init | advanced only: bodies in the world at once. See *Awake budgets* |
| `caps.physics_colliders` | `caps.colliders` | 〃 | advanced only: colliders in the world at once |
| `caps.physics_pairs` | `caps.collider_pairs` | 〃 | advanced only: solver pairs (its buffers hold 2x, contacts 4x) |
| `heaps.sim` | 32 MB (`HeapConfig::dev_small`) | `bliss_init_config` | where the solver's buffers live. See *Memory* |

Both shells (the editor and `game.html`) read these keys; `docs/project-json.md` has the rest of
the file. The RigidBody pool is sized like the Collider pool (`caps.colliders`) unless
`caps.components.RigidBody` says otherwise.

## The advanced model in one paragraph

A `Collider` is a **shape**. A `RigidBody` makes its object — and every `Collider` at or below it,
down to the next `RigidBody` — **one body**: a crate is one object with both; a cabinet is a
`RigidBody` with a child object per board, side and back (a compound). A `Collider` with no
`RigidBody` above it is part of the **world**: it never moves and has infinite mass. Each tick the
engine gathers the scene into the solver, steps it in `physics_substeps` substeps, writes the
poses back into the transforms and the motion into the `RigidBody`, and publishes contacts.

## Components

**Collider** (both models; milli fields):

| field | default | meaning |
|---|---|---|
| `radius` | 1000 | sphere and capsule radius |
| `allow_overlap` | 0 | 1000: a trigger, reported, never pushed. Saved (a game may change it in play) |
| `shape` | 0 | 0 sphere (`radius`), 1000 box (`half_x/y/z`), 2000 capsule (`radius` + `half_y`, the half-segment along local Y), 3000 convex hull (a `ConvexHull` on the same object; `half_x/y/z` are its box). The simple model reads a capsule or a hull as a box. |
| `half_x/y/z` | 1000 | box half extents, in the object's local axes |
| `group` | 0 | same nonzero group: reported, never pushed |

Sizes follow the object's uniform world scale. The runtime half (`contact_count`, `contacts`, the
previous position) is the collider's contact list; `contacts` are save data (see *Resting is
free*).

**RigidBody** (advanced; milli fields, like every component):

| field | default | meaning |
|---|---|---|
| `mass` | 1000 | kg ×1000, the whole body, spread over its colliders by volume. **0 = immovable** (a static that still has a layer, friction and restitution) |
| `kinematic` | 0 | 1000: moved by its transform; pushes, is never pushed. Saved (`SERIALIZED`) |
| `friction` | 500 | a pair meets at the geometric mean |
| `restitution` | 0 | a pair bounces at the larger |
| `lin_damping`, `ang_damping` | 50, 100 | per second ×1000 |
| `gravity` | 1000 | how much of the world's gravity it feels (0 for a drawer on runners) |
| `layer` | 0 | 0..31, the one layer it is on |
| `mask` | -1 | bit set of the layers it meets |
| `start_asleep` | 0 | 1000: placed at rest — a rack of 300 stored items costs nothing until touched |

A `RigidBody` nested under another `RigidBody` rides it (kinematic). The runtime half (velocity,
angular velocity, sleep, the queued force/impulse, the hold, the colliders it touches, its turn
under the settle budget) is all `SERIALIZED`: a `world_serialize` save carries a body's motion,
not just its pose. The state is 504 bytes.

**ConvexHull** — the shape of a `shape` 3000 Collider on the same object, as text in one string
field `points`: integer **micrometres** in the collider's own frame, `|`, then the face loops as
vertex indices with `,` between faces — `"x y z x y z … | 0 1 2 3, 4 5 6 7, …"`. Either winding
(the outside is found from the centroid). Up to 32 vertices, 32 faces, 96 edges; more, or a
degenerate hull, and the collider reads as its box. Parsed once per scene and world scale.
The art pipeline writes it (`collider.from_mesh` from a model's `convex` COL_ proxies; see
*Collision proxies from art files*).

Hulls collide by SAT over both hulls' face normals and every pair of edge directions, with the
reference face clipped against the incident one (up to four points, as boxes do); a box meets a
hull as the box's own hull, spheres and capsules by the hull's closest point. Box-on-box keeps its
own path, so the box goldens did not move. A hull's mass sits at its true centroid with its true
volume; its inertia is its bounding box's (a slightly wider spread than the solid). Pinned by a
hull golden in `bliss_tests` produced identically by native clang and wasm.

**ColliderOffset** (2026-11-28) — the `Collider` on the same object sits this far from the object's
origin, in the object's own frame, scaled with it: `offset_x`, `offset_y`, `offset_z` (milli
units). A book whose origin is its base, standing on a shelf, carries its box half its height up
on the book itself instead of on a child object, which is one object fewer a volume. It is
composed as a child's local position is, so the two pose the box alike (`bliss_smoke
--house-physics` drops one of each and they come to rest together). The advanced model and every
physics query honour it. The simple model's collision pass does not, as with capsules and hulls.
Registered last, and `hash_only_if_present`: a world without one hashes as before.

**Joint** — on an object; joins *that object's body* (its nearest `RigidBody`, itself included) to
`connected`'s body (`-1`: the world), at the object's position, about one of its own axes, **as
they are the first tick it runs**. So: author the door shut, put a child object on the hinge line,
give it the Joint.

| field | default | meaning |
|---|---|---|
| `kind` | 0 | 0 hinge (doors, lids), 1000 slider (drawers), 2000 fixed |
| `connected` | -1 | the other body (an entity); -1 the world |
| `axis` | 0 | 0 / 1000 / 2000: the joint object's local X / Y / Z |
| `limited`, `lo`, `hi` | 0 | hinge: **milli-degrees** from the authored pose; slider: milli-units along the axis |
| `compliance` | 0 | µm per newton (0 = rigid) |
| `damping` | 0 | per second ×1000: a door that swings shut slowly |
| `enabled` | 1000 | 0: the joint is broken (a lock forced). Saved |

Angles and distances count the joint's own body relative to `connected`, so a door turning about
+axis opens to a positive angle and a drawer sliding along +axis comes out to a positive distance.

`RigidBody`, `Joint` and `ConvexHull` are engine components appended after `Collider` and flagged
`hash_only_if_present`, so a scene that uses none of them hashes exactly as it did before they
existed.

## The API (`game/world_api.h`)

Everything is **simulation**: `fp` in and out, metres / seconds / kilograms, fine to call from
`on_tick` and from game commands. What you set takes effect in the **next** physics pass (the
start of the next tick) and wakes the body. With `"simple"` the body calls do nothing and the
queries see every collider as part of the world.

```cpp
int  world_physics_model();                                  // 0 simple, 1 advanced
void world_phys_set_gravity(const Vec3fp& g);                // project config; default (0, -9.81, 0)
Vec3fp world_phys_gravity();

// motion
void world_rb_add_force(int e, const Vec3fp& N);             // this one pass; re-apply each tick
void world_rb_add_force_at(int e, const Vec3fp& N, const Vec3fp& world_point);
void world_rb_add_torque(int e, const Vec3fp& Nm);
void world_rb_add_impulse(int e, const Vec3fp& Ns);
void world_rb_add_impulse_at(int e, const Vec3fp& Ns, const Vec3fp& world_point);
void world_rb_set_velocity(int e, const Vec3fp& v);
void world_rb_set_angular_velocity(int e, const Vec3fp& w);
Vec3fp world_rb_velocity(int e), world_rb_angular_velocity(int e);
void world_rb_set_kinematic(int e, bool on);  bool world_rb_kinematic(int e);
bool world_rb_asleep(int e);  void world_rb_wake(int e);

// slotting
void world_rb_freeze(int e, const Vec3fp& world_pos, const Quatfp& world_rot);
void world_rb_unfreeze(int e);  bool world_rb_frozen(int e);

// carrying
struct WorldHold { fp stiffness = 2000 /*N/m*/, angular_stiffness = 200 /*N m/rad*/,
                   damping = 10 /*1/s*/, max_force = 150 /*N; 0 = unlimited*/; bool rotate = true; };
bool world_rb_hold(int e, const Vec3fp& grab_point, const Vec3fp& target, const Quatfp* rot, const WorldHold&);
void world_rb_hold_move(int e, const Vec3fp& target, const Quatfp* rot);   // every tick
void world_rb_release(int e);                    // drop, keeping its velocity
void world_rb_throw(int e, const Vec3fp& v);     // release at a velocity
bool world_rb_held(int e);  fp world_rb_hold_error(int e);   // drop what got stuck too far behind

// queries (layer bit set `mask`; skip one body's colliders with ignore_body)
bool world_phys_raycast(o, unit_dir, max, mask, WorldPhysHit*, ignore_body = -1, triggers = false);
bool world_phys_sweep_sphere / _box / _capsule(from, ..., to, mask, WorldPhysHit*, ignore_body,
                                                leaving_free = false);
int  world_phys_overlap_sphere / _box(centre, ..., mask, int* out, cap, ignore_body, triggers);

// contacts
EventBus& W_sim_bus();   // subscribe CH_COLLISION (CollisionEvent) and CH_PHYSICS_CONTACT
```

`WorldPhysHit` gives the collider's entity, its body's entity (-1 for the world), `t` (ray
distance, or the fraction of a sweep), the point and the normal (facing the query). A collider
with no RigidBody above it is on layer 0. Queries see the colliders as the last physics pass left
them (a query before the first pass of a scene gathers the scene itself), and they do not see
dormant rooms (`docs/regions.md`). The float `world_raycast` stays for picking.

**A sweep that starts touching** (2026-11-28). A shape that starts a sweep overlapping a collider is
hit by it at `t` = 0.
- **With `leaving_free`:** only a collider the move goes *into* (the move points against its contact
  normal) is a hit. One the move leaves, or slides along, is passed over for the rest of the sweep. A
  straight move out of a convex shape cannot come back into it, so nothing gets through.
- **Why a character controller wants it:** a walking body often ends a step touching something: a
  stair's edge, a chair's back, a gallery's underside above a raised floor. Without the flag it
  stands frozen there; the house-size walkability audit found these all over a 31-room house.
- **Tested in** `bliss_tests` ▸ "queries": along the floor and up off it the move is free; down into
  the floor it is a hit at once; along the floor into a box it stops at the box.

**Freeze and thaw: an item in a slot.** An item snapped into a slot (a shelf, a rack, an inventory
socket) is collidable but not movable; full rigid-body physics applies only out of the slot
(the advanced model).

Freeze teleports the body to the slot pose (never a sweep: nothing is pushed on the way) and makes
it kinematic at rest — velocities zeroed, queued forces dropped, the hold let go. Thaw makes it
dynamic where it stands, at rest and awake. A frozen body is never in a dynamic island, so thawing
one item wakes **only** that item: its frozen neighbours are scenery to it. Both are saved state.
`bliss_smoke` ▸ shelving: twelve frozen boxes in a row, one thawed, carried out, dropped and
snapped back — the snap lands exactly on the slot, the eleven neighbours never move a bit, at most
one body is ever awake, and a snapshot and a save taken mid-carry resume exactly. A row of frozen
bodies costs less than a row of sleeping ones (300: about 0.3 ms a tick native).

**Carrying, the intended use.** On the "grab" command: raycast from the eye, `world_rb_hold` the
hit body at the hit point with the hand as target. Every tick: `world_rb_hold_move` to where the
hand is now (the target is interpolated across the substeps, so motion is smooth). The held body
is still a body: shelves and walls stop it (contacts are solved after the hold every substep, and
`max_force` caps what the hand can pull with, so it can be pinned against a wall but never pulled
through one); `world_rb_hold_error` tells you how far behind it is. "Drop" is
`world_rb_release`, "throw" is `world_rb_throw`. Pass the held body as `ignore_body` to the
player's own queries.

**Contacts.** `CollisionEvent` on `CH_COLLISION` (1; enter / stay / exit, collider entities a < b)
fires in both models, so code written against one hears the other. The advanced model adds:

```cpp
struct PhysicsContactEvent {          // CH_PHYSICS_CONTACT (3 — use the constant), fp raw
    i32 a, b;                         // collider entities, a < b
    i32 body_a, body_b;               // their RigidBody objects, -1 for the world
    u8 phase, trigger;                // ContactPhase; 1 = a trigger / same-group pair
    i64 impulse;                      // normal impulse over the tick, N s (a thud's loudness)
    i64 px, py, pz, nx, ny, nz;       // the deepest point; the normal from b toward a
};
```

A pair whose bodies are **both asleep** sends no STAY (it is still touching; its EXIT comes when
it stops). At most 1024 contact events are published a tick. Both channels are drained once a
tick, in order. Channel 2 is the lockstep layer's `CH_NET_PEER` and 4 is `CH_REGION`: listeners
use the constants, never the numbers.

## Shell exports

For shells, tools and tests (game code uses `world_api.h`). Milli in, milli out.

| export | |
|---|---|
| `bliss_set_physics_model(m)`, `bliss_physics_model()` | the model (0 simple, 1 advanced) |
| `bliss_set_physics_substeps(n)`, `bliss_physics_substeps()` | 0..64; 0 automatic |
| `bliss_set_physics_awake_budget(n)`, `bliss_physics_awake_budget()` | the settle budget |
| `bliss_physics_heap_bytes()`, `bliss_physics_no_room()` | what the solver's buffers took; 1 when they did not fit |
| `bliss_phys_raycast_milli(o, d, max)`, `bliss_phys_ray_collider()` | distance to the nearest collider (-1 none), and what it hit |
| `bliss_rb_hold_milli`, `bliss_rb_hold_move_milli`, `bliss_rb_release`, `bliss_rb_asleep`, `bliss_rb_wake`, `bliss_rb_impulse_milli` | the hold, sleep and an impulse, with the default `WorldHold` |
| `bliss_collision_pairs()` | the simple model's pairs last tick |
| `bliss_physics_stat(i)` | the last advanced pass, below |

| `i` | `bliss_physics_stat` |
|---:|---|
| 0 | bodies gathered |
| 1 | bodies awake |
| 2 | broad-phase pairs |
| 3 | active pairs |
| 4 | contacts in the last substep |
| 5 | overflows (a cap was hit) |
| 6 | joints |
| 7 | substeps the pass used |
| 8 | sleepers an energetic body woke this tick |
| 9 | colliders swept (their pairs were made; the rest were passive) |
| 10 | the awake budgets this tick's gather ran into (bit 0 bodies, bit 1 colliders, bit 2 the solver's colliders) |
| 11, 12, 13 | the budgets in force: bodies, the solver's colliders, pairs |
| 14 | awake bodies the settle budget left for a later tick |
| 15, 16 | bodies and colliders the last pass stepped |
| 17 | live colliders (the query world) |
| 18, 19 | pose-cache hits that differed from a fresh pose (check mode), and all hits |
| 20, 21, 22 | query-world gathers rebuilt whole, brought up to date, and the colliders that took |
| 23-27 | **high-water marks** since the engine started or `bliss_physics_peaks_reset()`: solver bodies, solver colliders, pairs in one pass, live colliders, live bodies. Size `physics_bodies` from 23, `physics_colliders` from 26 (the query world holds every live one), `physics_pairs` from 25, each with headroom |

## Memory

The solver's buffers come from the SIM heap the first time a project ticks with the advanced
model or asks a physics query (a simple-model game never pays for them), sized by the awake
budgets: about 6.4 MB at the editor's caps (4096 bodies and colliders, 4096 solver pairs).
`HeapConfig::dev_small` — what the editor, the dev game page and a built page with no project
`"heaps"` boot on — has a 32 MB sim heap for this. If the buffers do not fit, nothing aborts: the
console says how much was needed and how much was free, `bliss_physics_no_room()` reads 1, and
physics stays off until the project raises `"heaps": {"sim": ...}` or lowers its caps.
`bliss_physics_heap_bytes()` says what they took.

### Awake budgets

The solver need not be sized for the whole scene. Dormant rooms are not gathered
(`docs/regions.md`), and since 2026-11-28 a sleeping body nothing reaches is not stepped at all
(below: Stepping what moves). So the caps mean:

- **`caps.physics_bodies`**: the bodies the solver steps in one tick. That is what moves (awake,
  pushed, held, a kinematic given a move), what it reaches, and a few that are always stepped
  (jointed, nested). It is not every body in an awake room. 2048 holds a house of 1,000-book
  rooms with room to spare. With more to step than that (a console line says so), the bodies the
  game touched this tick (held, woken, pushed, given a force) go first, then the ones left out
  longest, and the rest wait a tick standing still with their velocity kept, taking turns
  (2026-12-06; before, the same last bodies in attach order were left out every tick, for good:
  round 41's pushed book kept 3.35 m/s and never moved).
- **`physics_colliders`**: every live collider (every one in an awake room, sleeping or not; the
  queries read them all). It sizes the query world: about 740 B a collider.
- **`physics_solver_colliders`** (2026-11-30): the colliders the solver steps at once (what moves,
  what it reaches, the statics in reach). 0 or absent is `physics_colliders`, the sizing before.
- **`physics_pairs`**: the solver's pairs. At about 950 B each (the buffers hold twice the pairs and
  four times the contacts), this is usually the biggest part.

When the buffers are made, the console names each part and what it takes:

```
[bliss] physics: the advanced model's buffers 62.7 MB: the solver 16384 bodies 14.3 MB, 16384 colliders
6.1 MB, 32768 pairs 29.8 MB; the query world 16384 colliders 11.5 MB, 16384 bodies 0.7 MB; per object 0.4 MB
```

So size `physics_bodies`, `physics_solver_colliders` and `physics_pairs` from the solver's
high-water marks (`bliss_physics_stat` 23, 24, 25), and `physics_colliders` from the live colliders'
(26), each with headroom. A solver sized for the whole house is mostly empty: at 40,960 bodies,
65,536 colliders and 131,072 pairs the buffers took 227 MB, 125 MB of them pairs.

0 (or absent) is the pool's own size, the old behaviour. Past a budget the gather stops in attach
order, the bodies and colliders after it are not simulated that tick, and the console says once
which cap to raise; `bliss_physics_stat(10)` reports it.

Measured on 32 rooms of 625 resting bodies with one room awake: the advanced model's buffers took
94 MB of the sim heap sized for every room, and 21 MB with `physics_bodies` 4096,
`physics_colliders` 8192, `physics_pairs` 16384. On the house at 40 rooms of 1,000 books
(`bliss_smoke --house-physics`), 138.5 MB at the pool's own sizes and 28.9 MB with
`physics_bodies` 2048 and `physics_pairs` 16384. `docs/scale.md` has the whole case.

## Stepping what moves (2026-11-28, the house at 35k volumes)

Manuscript Mastery's rooms hold 1,000 or more books each: 30-40k rigid bodies in the house. A
dormant room cost nothing, but an awake one still put every sleeping book in the solver every
tick: a full `RbBody` slot, its colliders sorted and swept, its write-back, against the
`physics_bodies` budget. A room of 10,000 sleeping books took 6.4 ms of physics a tick natively,
and a room bigger than the budget had books left out of the world. The pass now gathers two worlds
(`shell/main.cpp` ▸ physics_gather):

- **The query world** is every live collider, posed exactly as the solver poses it (the body's
  COM, then the collider about it). Raycasts, sweeps and overlaps read it, in attach order, so they
  answer as they always did, and a sleeping book is still there to be looked at and reached for.
- **The solver world** is only what can change this tick:
  - the ACTIVE bodies (awake, disturbed, held, pushed, given a force, moved by the game, or a
    kinematic given a move) and the triggers;
  - every passive collider their bounds reach, grown by all the tick can move them;
  - a second ring round a body a kinematic move or a joint can wake at once (rb_step's 2b sweep);
  - a sleeper that remembers touching an active collider;
  - the bodies that are always stepped (jointed, nested, carrying a body);
  - all in attach order.

  A sleeping body nothing reaches is left out. rb_step does not touch a passive body that pairs
  with nothing, and its write-back is then the identity, so leaving it out changes no bit.
- **Settled in place.** A body that is due its first write-back (a room just woken, a scene just
  built), and that nothing reaches, has exactly what the pass would write written by the gather
  (the turn cleared, its last pose, its hold target). So waking a room steps none of its books.
- **The pose cache.** A resting collider's world pose and bounds, and its body's COM, are kept
  from the tick that computed them while every input is the same. The inputs are its world
  transform and its body's, its shape, the body's mass and kind, and the pools' layout. The cache
  compares them rather than trusting stamps, so a hit is a pure function of what it compares: it
  holds across a restore, a load and a joiner's fresh process. It is direct-mapped by Collider
  instance, and a clash is a miss. Hulls, kinematic, nested and several-part bodies are posed
  afresh every tick.

**Determinism.** Nothing is computed differently, only not computed. Every pinned and replayed
hash in `bliss_smoke` (the default run, `--scene-capacity`, `--library-stress`,
`--physics-scale`, `--wake-scale`, `--web-perf`, `--saves`) is the one the engine gave before, and
the rigid goldens in `bliss_tests` are unchanged. The one changed lane is `--library-stress budget`
with every room held awake. Before, the gather stopped at `physics_bodies` 4096 and left 16,000
sleeping books out of the world. Now all 20,000 are in it and none is stepped, so that phase's
hash differs, and the lane now checks the new behaviour.

**The proof** is `bliss_smoke --house-physics` (ctest `house_physics`), on 40 rooms × 1,000 books.
One scripted session:

- a book pulled out by the hold and thrown;
- a shelf woken by a tremor;
- a kinematic cart driven through a row;
- a drawer on a slider with books on it;
- a tray carrying a body;
- a two-part body;
- books thrown into a trigger;
- the keeper walking into the next room;
- a snapshot restored mid-run.

It runs with the solver gathering everything (`bliss_set_physics_full_gather`: the pass as it
was), stepping only what changes, with every pose-cache hit recomputed
(`bliss_set_physics_pose_check`), and in its own process with the solver budgeted. Every tick's
state hash and every query's answer (collider, body, time, normal, COM) must agree across all
four.

| | before | now |
|---|---:|---:|
| a room of 10,000 sleeping books awake (native, physics per tick) | 6.36 ms (gather 1.86, step 3.15, contacts 1.10) | 1.66 ms (gather 1.39, step 0.00, contacts 0.26) |
| a room of 1,000 at rest (physics) | 0.32-0.45 ms | 0.08-0.10 ms |
| 32 rooms × 625 all awake, all asleep (physics) | 12.5 ms | 4.3-5.2 ms |
| the house session, 40 × 1,000 (physics per tick, scripted) | 0.94 ms | 0.61 ms |
| bodies stepped in the house session, at most | 1,008 | 108 |
| its solver buffers (`physics_bodies` 2048, `physics_pairs` 16384) | 138.5 MB at the pool's size | 28.9 MB |

## Only what changed: the gather, the contacts and the hash (2026-11-28)

The section above still walked every live body and collider each tick. It cost about 140 ns per
live book natively, and the tick hash folded every awake body's 504 bytes on top: a 10,000-book
room spent 0.8 ms on the gather and 0.9 ms on the hash with nothing moving. All three walks are now
bounded by what changed.

- **Tracked state** (`ComponentTypeDef::track_writes`, `engine/scene/components.h`).
  - **Stamping.** The component pools' mutable accessors stamp an instance's write serial:
    `state`, `instance_state`, `set_field`, attach, detach's swap, and a lifecycle callback handed
    the state. Readers that only look take `state_c` / `instance_state_c`, which stamp nothing.
    The shell's hot readers, and the read-only `world_rb_*` queries game code asks every tick,
    were moved to them.
  - **The hash.** It folds one digest per instance, the hash of its state, kept until the
    instance is written again.
  - **Which types.** RigidBody always, and Collider under the advanced model.
  - **The rule.** A mutable pointer must not be kept across the tick's hash.
- **The query world, kept** (`shell/main.cpp` ▸ THE QUERY WORLD, KEPT).
  - **What one gather does.** It re-enters and re-poses only:
    - the colliders and bodies written since (their write serials);
    - the objects a compose moved since (`EntityPool`'s change log).

    A body nobody wrote and that did not move is exactly as it was.
  - **When it rebuilds whole.** A layout change, the tree's structure, the frozen set, an object
    turned on or off, an overrun change log, or an edited ConvexHull or ColliderOffset. The solver
    then looks only at those bodies and at last pass's.
  - **The rings.** Each source stabs a kept x order of the query world (wide colliders apart),
    unless the sources are a large share of it (a room woken at once): then every collider asks
    the sources, as before.
- **The contacts, bounded.** Only the swept colliders' lists and their partners' can change
  (contacts are symmetric), and they are walked in instance order, so events come out in the
  order the whole walk gives. Every list is walked when that cannot be trusted:
  - the query world was rebuilt this pass;
  - a swept list is at its cap;
  - a pair was once left out of one side's full list (until a whole walk finds every list mirrored
    again).

**The hash changed, once, with this reason.** RigidBody's and the advanced model's Collider's
contribution to the tick hash is now (entity, digest) per instance rather than (entity, words). So
every advanced-model tick hash and replay hash differs from the build before, and a game's pinned
advanced-model replay values must be re-pinned once. Nothing else moves:
- the simple-model pins (`a553acd14b9df767`, `d161fdef18a6112f`) and every smoke hash of a scene
  without bodies;
- the rigid goldens (they hash the solver, not the components);
- the save format and the snapshot format (a digest is derived, never stored).

**The proof** is `bliss_smoke --house-physics` and `--web-perf`, both comparing every tick with
`g_full_walks`, which rebuilds the query world and walks every contact list each tick. The state
hash and every query's answer must agree bit for bit.

**Three faults the packed curse rooms found (2026-11-30).** A late joiner's checks at 1,200 loose books
a room disagreed with the host on the first tick it stepped. The joiner builds its query world afresh;
the host had kept its own. The three faults behind it, and the lane's step that now holds each one:
- **A query took the pass's list.** Game code woke a book and then cast a ray before the pass. The
  ray's gather brought the world up to date and moved the write serial on, and the list of bodies
  written since was dropped. The pass never looked at the woken book, so its `wake` sat set until a
  rebuild stepped it, which a joiner's first tick is. A query's list is now kept until a pass has looked
  (`g_qb_cand_owed`). Lane: at tick 72, six books are woken and a ray is cast before the tick.
- **A mark left behind.** `q_update` gives up for a rebuild when an object turns on or off. Colliders it
  had marked before giving up stayed marked, and a marked collider is never listed again, so it kept
  the pose it had then. Lane: a lamp goes out while two static lifts rise, ticks 74–86.
- **A carrier not stepped on a rebuild tick.** On the rebuild's own pass, the carry list was made but
  not flagged. A tray was left out while a ring reached its rider, and the rider fell into it.
  Lane: the same lamp tick.

Each was put back by itself and the lane failed on it.

| native, the solver sized for what moves | before | now |
|---|---:|---:|
| a room of 10,000 books at rest: gather / hash / physics | 0.78 / 0.84 / 0.97 ms | 0.03 / 0.20 / 0.25 ms |
| 40 rooms × 1,000, one awake: physics / hash / tick | 0.18 / 0.09 / 0.30 ms | 0.007 / 0.028 / 0.08 ms |
| 40 rooms × 1,000, every room held awake (asleep): physics / hash / tick | 7.5 / 3.9 / 14.0 ms | 2.6 / 0.8 / 4.7 ms |
| a room of 1,000 woken at once | 4.3 ms | 4.1 ms |

The game's own types (MMItem, MMSlot: about 5 MB at 35k volumes) can opt into tracked state too.
Their hash would change the same way, once, and their per-tick read loops would need the `_c`
accessors to gain from it.

## A stored room: what physics needs from residency (2026-11-30)

Per-room residency keeps only occupied rooms' objects in the pools. It takes a dormant room's components
out and keeps its entity ids (`docs/residency.md`). Physics' side of it:

1. **A stored object reads as frozen.** Residency parks every id of a stored room, on every peer at
   the same tick: `bliss_entity_park(e, 1)`, and `bliss_entity_park(e, 0)` after putting it back.
   The region gate folds parked ids into the frozen set (value 3, beside 1 frozen and 2 a dormant
   Region). So everything that already honours dormancy honours a stored room:
   - a contact or a touch across into it is suspended, not ended;
   - a joint with an end in it waits, never re-bound to the world;
   - game code's `world_region_frozen` says frozen;
   - the tick hash passes over it, because the stored room's record is hashed in its place.

   `scene_new` clears the marks: after a load, residency parks again from its records.
   `bliss_entity_parked(e)` and `bliss_parked_count()` read them.
2. **Store and load through attach and detach** (or a bump of `layout_version`). The query world is then
   rebuilt and the pose cache misses, so nothing stale is read. The hull cache is keyed by string-table
   index. The table is append-only today. If residency ever frees strings, it must also clear the hull
   cache at that tick.
3. **A body comes back with its saved state:** its component bytes as they were, in the snapshot's form
   (every byte of RigidBodyState and Collider, not only the serialized fields), and its transform. A body
   put back with `has_last` unset is settled in place on its first pass.
4. **A joint with a stored end waits** (1 covers it).

`bliss_smoke --house-physics` holds 1, 3 and 4 with the parked check:
- two boxes rest touching across two Regions, a slider joint from A to B;
- with B's room dormant, B is stored (detached, taken out of the room's tree, parked);
- A must not move and must keep its contact with B;
- put back and woken, with A then shoved into B, a world restored from a snapshot taken as B came back
  (what a joiner builds: every pool and the query world afresh) must run to the same tick hash;
- and both must end exactly where a run that never stored B has them;
- with the park left out, the contact is ended and the check fails.

A put-back room is rebuilt from the pools as they are: the query world in attach order with ties by
index, the solver from it. Putting a room back appends to the pools, so their order differs from a run
that never stored it. Every peer must therefore store and load at the same ticks; a snapshot carries
the order to a joiner.

**Looking at a stored body (2026-12-07).** `world_rb_frozen`, `_kinematic`, `_asleep`, `_velocity` and
`_angular_velocity` on a stored room's body read its record. On the web, and natively under
`bliss_residency_offload_test`, the record's bytes are packed out of the heap.
- **Before:** every look unpacked the whole room and walked it.
- **Now:**
  - The room is unpacked once into a one-room cache. The cache is keyed by the send-out (`off_seq`), so any edit, store or staging sends the bytes out anew and invalidates it.
  - The entry is found by binary search over the room's keys, which now carry each entry's offset.
- **Counters:** `bliss_residency_unpacks(i)` counts unpacks by caller: the last tick's for 0–6, all of them for 7–13. 14–16 count reads, cache hits and offset misses. `bliss_residency_unpack_name(i)` names the callers.
- **Trace:** `BLISS_TRACE_UNPACK=1` prints each unpack, with its tick, entity, room and caller.
- **Check:** `--house-physics`' stored-read check runs with the bytes packed out of the heap and with them kept in it. It holds:
  - live and stored answers equal, the cached and the old unpack-every-call path agreeing;
  - verbs on a stored body seen at once;
  - the same after a load and a second store;
  - 20 looks costing at most one unpack.

**The RigidBody pool** follows `colliders` unless the project sizes it apart:
`"caps": {"components": {"RigidBody": 12288}}` (any component type takes the same override).

**Sizing for resident rooms.** `physics_colliders` holds the live colliders: with residency, the
resident rooms' and no more. Past any budget the console names what the scene wanted, for example:

```
[bliss] physics: 1021 colliders are live at once and physics_colliders holds 256 — 765 are left out of the
world; raise project.json "caps": {"physics_colliders": ...} to at least 1021
```

## Determinism and saves

- fp32.32 and integers only; atan2 is a checked-in CORDIC table. Native clang (x64) and
  emscripten (wasm32) produce identical bytes — `bliss_tests` ▸ "rigid: golden hashes" pins
  three of them (a settle, a pile, 2000 random box manifolds).
- **Nothing of the solver survives a tick.** Pose is in the transform; everything else that
  persists is in the components. So a snapshot resumes hash-exact, and so does a
  `world_serialize` save laid over a freshly built world — both proved in `bliss_smoke` with the
  save taken **mid-settle**, twenty bodies still moving.
- **A body as built is its own last pose** (2026-12-04, `rb_stamp_built`): at the scene's finish,
  after the game's setup, every dynamic body not yet written back gets `has_last` set and its last
  pose (`lp*`, `lq*`) equal to its transform, exactly what its first settle write-back would give it.
  So a body at rest matches the build except where it has moved, and a save can predict its last
  pose from its transform (the last pose of a body at rest always equals its transform). Waking a
  room writes nothing back. A sleeper never stepped, moved by a direct transform write (not a verb),
  now reads as moved and wakes, as a stepped one always did. Kinematic bodies are left as built, and
  so is the simple model. **The hash changed, once, with this reason:** every advanced-model tick and
  replay hash differs from the build before. Nothing pinned moves: the simple-model pins and the
  rigid goldens hold, and no game pins an advanced-model hash. Proof: `--house-physics` ▸ built.
- **A trap worth knowing for any game code**: the arguments of one function call are evaluated in
  an unspecified order (right to left on the MSVC ABI, left to right in WebAssembly).
  `f(rng.next(), rng.next())` builds a different world on each compiler. Draw random numbers one
  statement at a time.

## Fast throws: the speed to cap at

There is no continuous collision detection: game code caps throw speed. A contact is resolved toward the near face only while the moving body's
centre has not crossed the obstacle's mid-plane, so per substep it may travel less than the two
half-thicknesses together. The cap, with a 20 % margin:

    v_max = 0.8 × (t_obstacle + t_body) / 2 × sim_hz × substeps

At 30 Hz the engine runs 7 substeps (210 a second). `bliss_tests` ▸ fastest throw measures it:
a 30 mm box face-first at a 24 mm board first gets through at 6.5 m/s against 5.7 by the
formula, and nothing at or under the cap (4.5 m/s) does. The formula at 30 Hz, the body's
thinnest way first:

| obstacle | 30 mm body | 40 mm body | 50 mm body | 65 mm body |
|---|---:|---:|---:|---:|
| 12 mm board | 3.5 m/s | 4.4 m/s | 5.2 m/s | 6.5 m/s |
| 25 mm board | 4.6 m/s | 5.5 m/s | 6.3 m/s | 7.6 m/s |
| 30 mm board | 5.0 m/s | 5.9 m/s | 6.7 m/s | 8.0 m/s |

So **3.5 m/s** is safe at 30 Hz for any body at least 30 mm thick against any board at least
12 mm thick. A faster throw needs more substeps (`physics_substeps`, linear in both the cap and
the cost).

## The velocity cap (2026-11-27)

The throw cap above is the game's. Under it, the engine has its own ceiling, so no body can
break the maths whatever it is given: **no dynamic body moves faster than 100 m/s or turns
faster than 100 rad/s** (`RbConfig::max_lin_speed` / `max_ang_speed`; 0 = no cap). It is not a
`project.json` key: the shell runs the defaults.

- **Where it applies.** The cap is enforced when a substep integrates (whatever the caller or a
  `world_rb_set_velocity` gave) and again after each substep's velocity pass, so what a tick hands
  back is always under it.
- **Position corrections.** No single correction (a contact, a joint, the hold) turns a body
  further than `max_ang_speed` × the substep (0.48 rad at 210 substeps a second). A correction cut
  to that renormalises the orientation at once.
- **Lengths.** They are measured with `fp_length`, whose squares are summed in 128 bits, so a
  vector far past the cap is scaled down right rather than overflowing.

**Why.** A light, thin body (a 0.05 kg cord 6 mm thick) has an inverse inertia near 10^7 about its
own axis. One hold or contact impulse used to turn it by thousands of radians in a substep. The
quaternion's length then left fp32.32 and `q_normalize` hit `BLISS_ASSERT` (in a release build,
garbage instead).

**Cost and determinism.** Ordinary motion never reaches either cap: a dropped body needs a 500 m
fall for 100 m/s. So the rigid goldens and the simple-model pins are unchanged. The cap is fp
throughout, the same on every peer, and it acts on the velocities the components save and hash.

**The proof.** `bliss_tests` ▸ "a light thin body held and yanked" holds a 0.05 kg cord and a 5 g,
2 mm stick by one end on the default hand. Their targets are thrown 2 m a tick, into a wall,
spun half a turn a tick and let go now and then. Both stay inside the caps with a unit
quaternion, and the run replays exactly. The simple model has no velocities, so it has nothing
to cap.

## Authored overlap comes out slowly (2026-11-28)

Hand-placed scenes overlap. A thin box laid flat on another with a 1.5° tilt digs its corner 4 mm
into the one below, and a box placed a few millimetres into the floor is common. Bodies placed
`start_asleep` keep that overlap untouched until something wakes them.

**The bug.** The solver used to push the whole overlap out in the first substep a body was solved:
8 mm in one 1/210 s substep is 1.7 m/s. A heap of flat thin boxes (20–100 mm thick) woken by the
game, or bumped, jumped onto their edges:
- 40–89° on the way;
- some left lying at 8–25°;
- a bumped heap left standing on its edge at 90°.

**The fix.** A body woken at rest carries `RB_OVERLAP_SLOW`, beside `RB_REST_WOKEN`, in
`sleep_ticks` (saved and hashed like the rest of it).
- **What is limited.** Any of its contacts that starts a substep already overlapping past
  `RbConfig::depen_slop` (1 mm) is pushed apart at no more than `RbConfig::depen_speed`
  (0.1 m/s; 0 = no limit). Like the velocity cap, neither is a `project.json` key: they are
  engine defaults, fixed for every advanced-model project, so that peers agree.
- **What is not.** Overlap made during the substep (a landing, the weight of what rests on it,
  something pushed into it) is still resolved in full.
- **How long.** The bit stays while any such contact still overlaps at the end of a tick, and
  clears when the body sleeps.

**A push is a wake too** (2026-11-28, the curse stress run). The bit was given only to a body woken
STILL. A sleeper woken with a velocity, a force or the hold had its whole old overlap pushed out
in one substep. One case: a book authored 5 cm into a case top, pushed sideways at 0.8 m/s by a
curse, left upward at 11 m/s and flew 3.6 m. Now every body woken from sleep carries
`RB_OVERLAP_SLOW`, and only a still wake is also `RB_REST_WOKEN`. `bliss_tests` ▸ "a sleeper in
old overlap, woken by a push, leaves at the push's speed" pushes a book 50 mm into a case top:
0.98 m/s at most now, 3.9 m/s with no limit on the push-out. The rigid goldens, the smoke pins,
`--physics-scale` and `--wake-scale` are unchanged. Hashes move only where a pushed sleeper's
`sleep_ticks` now holds the bit for its first solved tick (`--house-physics`'s own digest).

**What it leaves alone.** A body that was never asleep never carries the bit. Piles landing, stacks
resting and impacts are solved exactly as before: the rigid goldens, the simple-model pins and
`--wake-scale` are unchanged. Old overlap in ordinary piles reaches 19 mm while they land, so a
general limit would have changed every advanced-model game. It also leaves misplaced colliders
alone: overlap the engine cannot see (a collider whose box does not match its art) is the
scene's to fix.

**The proof.** `bliss_tests` ▸ "a heap of thin flat boxes" puts heaps of three, 20, 36 and 100 mm
thick, 4 and 8 mm into each other and into the floor, with tilts of 1.5° or less. Each heap is
woken by the game or pushed by a paddle. Worst tilt on the way is 14°, every heap ends within 2° of
flat, and the run replays exactly. With the limit off, the same heaps reach 84° (woken) and end on
their edges at 90° (bumped).

**Any old overlap, 1 m/s at most (2026-12-04).** `RB_OVERLAP_SLOW` covers only a body woken from
sleep. A body already awake (a book in hand set down into a neighbour), or one teleported into
place, had all of the overlap it started a substep with pushed out in that substep: depth / h.
A late-join set-down trace caught one case: the Hearth Hall's letter and the book beside it were
flung 19 m into the Vestibule in 12 ticks.
- **The rule.** Every contact's overlap at the start of a substep, past `depen_slop`, now comes out
  at no more than `RbConfig::depen_max`. The shell sets 1 m/s. A body let go at 1 m/s rises 5 cm,
  and at 2 m/s it rises 20. An `RB_OVERLAP_SLOW` body keeps its lower `depen_speed`.
- **What is not limited.** Overlap made during the substep (a landing, an impact, a weight) is
  still resolved in full.
- **The default.** `RbConfig`'s default is 0 (no limit), so the rigid goldens hold. Every
  advanced-model game's hashes move with the shell's setting.
- **The proof.** `--house-physics` ▸ depen. Three pairs of books are put 25–30 mm into each other:
  - one set down from above, both awake;
  - one teleported into a sleeper;
  - one from the side.

  The fastest reaches 1.2 m/s at most. Each hops at most 8 cm above where it comes to rest (it
  hops 7 cm), and all end on the floor at rest. With no limit, the same pairs reach 2.2 m/s and
  hop 32 cm.

**Jammed bodies rest (2026-11-28).** Some overlap can never come out. A box authored partly inside
a stair's solid ramp, a static wedge lying on the floor, is pushed down by the ramp and up by the
floor. Pushed on, it rocked at 0.2–0.5 rad/s and crept along the ramp's foot. It stayed awake for
ever, with its island and its cost. At house size, 3 rooms of 31 each had one such box after their
mess was woken.
- **The rule.** While `RB_OVERLAP_SLOW` lasts, `sleep_ticks` counts its ticks (bits 20–27). After
  `RbConfig::depen_ticks` (the shell sets two seconds of ticks, at most 255) a body still in that
  overlap is jammed and carries `RB_OVERLAP_KEPT`.
- **What that changes.** Its contacts keep the overlap they start each substep with, all of it.
  New overlap is still resolved, so the body comes to rest and sleeps where it is.
- **When it clears.** All of it clears when the body sleeps, or once nothing it touches overlaps
  past the slop.
- **What it does not fix.** The box stays where the scene put it, partly inside the ramp; that
  placement is the scene's to fix.

`bliss_tests` ▸ "a box jammed into a stair's ramp" uses that ramp and that box. It sleeps 75 ticks
after waking, 42 mm from where it lay, and replays exactly. Given 255 ticks instead of 60, the same
box is still turning at 0.5 rad/s at 3 s and creeps 182 mm.

## Tuning and cost

`physics_substeps` 0 means about 200 substeps a second (20 at 10 Hz, 7 at 30 Hz). At 30 Hz with 7
a cabinet compound settles in 21 ticks (0.7 s) and replays and restores exactly, as at 10 Hz (both
rates run in `bliss_tests` and `bliss_smoke`). Sleeping: an island sleeps when every body in it
has moved slower than 5 cm/s and turned slower than 0.1 rad/s for half a second
(`RbConfig::sleep_lin` / `sleep_ang`; the shell sets `sleep_ticks` to half of `sim_hz`).

Cost per tick, 20 substeps (10 Hz), boxes settling in a heap (`bliss_tests` ▸ cost per tick):

| awake bodies | native, clang -O3 | wasm, emscripten -O3 (node) |
|---:|---:|---:|
| 20 | ~1.0 ms | ~3.4 ms |
| 50 | ~2.7 ms | ~7.8 ms |
| 100 | ~5.2 ms | ~16 ms |
| 200 | ~14 ms | ~48 ms |
| asleep (100) | 0.06 ms | 0.13 ms |

WebAssembly is about three times slower because it emulates the 128-bit multiplies fp32.32 rests
on. The budget is a tick every 100 ms; a game that keeps the awake count in the tens (items
asleep in place until touched) is comfortably inside it.

Through the whole engine path (`bliss_smoke`, native Release): 300 thin boxes on 10 shelves,
`start_asleep`, with two knocked loose per shelf, average 0.22 ms a tick and peak at 1.6 ms with
20 bodies awake at most. Asleep they cost 0.10 ms a tick. Before 2026-11-26 it was 2.2 ms average
and 19 ms peak, because a body touching a sleeping row woke the whole row.

## Resting is free (2026-11-26)

The design target is 200–1000 small dynamic bodies a room, most of them at rest almost all the
time (`docs/scale.md`). A body at rest must cost close to nothing, in both models, and waking must
stay local.

**PASSIVE colliders make no pairs (advanced).** A collider is ACTIVE when its body is awake,
disturbed (`wake`) or held, or is a kinematic body given a move, or it is a trigger. Everything
else is PASSIVE: the world, asleep bodies, still kinematic bodies. A pair of two passive colliders
is never made, because nothing in it can change this tick.

- The sweep walks passive colliders past each other through a skip list of the active ones, so a
  sleeping room costs its sort and one step per collider.
- `RbCollider::swept` reports which colliders the tick swept (`bliss_physics_stat(9)`).
- The pass keeps every contact between two passive colliders exactly as it was: the Collider's
  list, the RigidBody's `touching`, and no STAY or EXIT event.

**Waking is local.** A sleeping body is immovable to the solver until one of these wakes it:

- **An energetic dynamic body that pushes it.** Energetic means moving faster than the sleep
  thresholds, held, or disturbed by the game. A push means a contact with a normal impulse this
  tick; bounds that merely overlap are not a push. The pair is a *probe*: solved with the sleeper
  standing firm, and the sleeper wakes at the end of the tick, to answer from the next.
- **A kinematic body given a move** that reaches it. This wakes it at once, because two immovable
  bodies push nothing.
- **A joint to a body that is awake.** Also at once.
- **The game.** Forces, impulses, velocities, the hold, a teleport, or a moved transform.

A body that is awake but still (just woken, or settling) wakes nobody. A HELD body is kept out of
every island, because its bounds are grown by the hand's whole reach: in an island, it kept every
body it passed awake for as long as it was held.

So pulling one box from between two others in a packed row wakes those two and nothing else. They
stay where they stood (1 mm, 0.2° in `bliss_smoke`), every other box stays bit-still, and the row
is asleep again one tick after the box is clear.

**Mass on demand.** An asleep body with one shape centred on it is gathered without its mass and
inertia (`RbBody::mass_pending`). They are never read while it sleeps, and the pass's
`physics_mass_fn` fills them if the tick wakes it. Every per-substep loop walks only the bodies
that move.

**Hash and snapshot.** RigidBody and Joint fold into the tick hash eight bytes at a time
(`ComponentTypeDef::hash_words`), and so does Collider under the advanced model
(`bliss_set_physics_model` switches it). The simple model's pinned hashes are byte-wise and stay
so. A snapshot packs each component's zero runs (`write_packed`, snapshot v2), and a resting body
is mostly zeros.

**Contacts are save data.** `Collider.contact_count` and `contacts` are SERIALIZED, because a
resting pair's contact is kept rather than re-tested. A game loaded from a save must come back
with the contacts it had, and it does: `world_serialize` carries them, and the load normalises
the list (a contact with an object that did not come back is dropped).

**The simple model.** It already skipped pairs of two still boxes, but its sweep still visited
them: on a wall of shelves every box's x-range overlaps hundreds of others. A still box now
walks only the colliders that are not still boxes, through a skip list
(`engine/sim/collision.cpp`). The pairs come out in exactly the same order, and the pinned hashes
do not move.

**Numbers: 1000 thin boxes packed upright on 20 shelves**, face to face, every one a rigid body
asleep (colliders only, in the simple model). Native is `bliss_smoke --physics-scale` (release
build). Edge is `tests/e2e_physics_scale.js` (WebAssembly, 30 Hz, Edge 158). "Before" is the
engine before this change (ccbd157).

| | before | after |
|---|---:|---:|
| advanced, all asleep — native | 1.29 ms/tick (1980 pairs) | 0.34 ms/tick (0 pairs) |
| advanced, all asleep — Edge, 30 Hz | 2.6 ms/tick (physics 1.6–1.9, hash 0.7–0.8) | 0.87 ms/tick (physics 0.5, hash 0.1) |
| pulling one box out — native | 7.8 ms/tick, 100 awake, the shelf never sleeps again | 0.40 ms/tick, 3 awake, asleep 1 tick after |
| pulling one box out — Edge, 30 Hz | (not measurable: no hold export) | 0.87 ms/tick avg, 1.9–2.3 max, 3 awake |
| simple model, all still — native | 0.52 ms/tick | 0.23 ms/tick |
| snapshot of the room | 773 KB | 291–352 KB |

The cabinet, pile and hull goldens in `bliss_tests` are unchanged. A room asleep from the start
was not in them, and everything they replay is awake.

`bliss_smoke` ▸ "library at scale" (the fixture's name) holds this in the default caps:

- no pair made at rest, and a bit-still world;
- the pull wakes at most 3 bodies, the neighbours move under 2 mm and 1°, and every other box
  stays bit-still;
- the shelf sleeps again;
- the pull replays identically, and a snapshot and a save taken mid-pull resume exact;
- the simple model makes no pairs at rest.

`bliss_tests` ▸ "a sleeping row makes no pairs; a pull, a drop and a paddle wake only what they
press" holds the solver alone.

## Waking a room (2026-11-27)

A scripted event, a tremor or a co-op mishap can wake a whole shelf, or a whole room, at once.
Settling a thousand packed bodies costs about 30 ms a tick natively and 75–90 ms in the browser,
and it lasts the half-second each body needs to be still before it sleeps. Two rules keep it
inside the tick:

**Woken at rest, asleep at once.** A body woken while it is still (by the game's wake, by a push
probe, by a joint) carries `RB_REST_WOKEN` in its sleep count. The first tick it is solved
decides. If it is still at the end of that tick, it sleeps again at once: under 5 cm/s, and
turning under twice the usual 0.1 rad/s, because a packed body's faces settle a little when it is
first solved. A wake that does not move a room costs a tick per turn of the budget, not a settle.

**The settle budget** (`project.json` ▸ `physics_awake_budget`; absent is the shell's **120**, 0
is no limit; `RbConfig::awake_budget`, whose own default is 0; `bliss_set_physics_awake_budget`):

- **Turns.** When more bodies are awake than the budget, whole islands are solved in turn, the
  longest-waiting first (ties go to the island's lowest index). The rest wait the tick standing
  still: immovable to the solver, as if asleep, with their velocity kept.
- **Big islands.** The first island that does not fit in what is left of the budget is solved in part, filling it: its longest-waiting bodies first, then index order. (Before 2026-12-06 only an island that came first was split, so behind a held body's island, which comes first every tick, a big pile was deferred for good: round 41's Of Sparks.)
- **Held bodies.** A held body is always solved.
- **The queue is state.** Each body's turn is `RigidBodyState::settle_wait`, which is hashed,
  saved and carried by snapshots and join packages, so every peer picks the same islands.
- **Sleeping under load.** While some bodies wait, an island still for 3 solved ticks may sleep,
  rather than the usual half-second.
- **What the budget counts.** It counts bodies, not milliseconds: a budget by time would differ
  between machines and peers. 120 was measured to keep a woken room of 1000 resting bodies inside
  a 30 Hz tick in Edge with room to spare on a busy machine; a project on faster targets can raise
  it, and a project with fewer than 120 bodies awake never meets it. Friction and restitution
  are worked out only for the pairs actually solved, so the waiting bodies' pairs cost little.
- **What it costs.** `bliss_physics_stat(14)` is how many bodies waited this tick.

**Numbers: 1,000 thin boxes on 20 shelves**, packed face to face, woken at 30 Hz. Native is
`bliss_smoke --wake-scale` (release build). Edge is `tests/e2e_physics_scale.js` (WebAssembly,
Edge 158). "Before" is the engine before this change (5e41990). "Woken" is the game's wake alone;
"pushed" adds a small random (deterministic) push to each body.

| | before (native) | after (native) | after (Edge, three runs) |
|---|---:|---:|---:|
| a shelf (100) woken | 5.0 ms avg, 6.3 max, 16 ticks | 3.1 ms, 1 tick | 10–12 ms, 1 tick |
| a shelf (100) pushed | 7.3 ms avg, 8.5 max, 17 ticks | 4.0 avg, 4.2 max, 17 ticks | 11–13 avg, 12–16 max |
| a room (1000) woken | 48 ms avg, 58 max, 16 ticks | 3.6 avg, 3.9 max, 10 ticks | 10–13 avg, 11–18 max |
| a room (1000) pushed | 71 ms avg, 85 max, 18 ticks | 5.4 avg, 7.6 max, 61 ticks | 14–20 avg, 16.5–27.3 max, 59 ticks (2 s) |

**Tick times vary; the work does not.** The e2e prints the slowest ticks with the work each did,
which is deterministic. A pushed room's slowest ticks all solved 100 bodies and 792 contacts (two
shelf islands), and took 16.5 to 27.3 ms depending on what else the machine was doing. One run
on a machine busy with other builds saw a single 41 ms tick doing that same ordinary work.

The budget changes how long settling takes, not where the room settles. A pushed room under the
budget ends with every box within 1.4 mm of where it stood and tilted at most 0.49°; without it,
2.0 mm and 0.49°. Waiting islands pause, so a room in turmoil moves at a fraction of its speed
for its second or so. That is the trade a fixed budget buys, and the tick never goes over.

Proved by `bliss_tests` ▸ "the settle budget takes islands in turn; a body woken at rest sleeps
again at once":

- no tick solves past the budget, and no body waits past its turn;
- the held body is solved every tick;
- the run replays.

Also by `bliss_smoke` ▸ "library at scale" (in its default caps):

- a woken room sleeps again where it stood;
- a pushed room settles upright under the budget;
- a snapshot taken mid-settle, with bodies waiting their turn, resumes exact.

And by the Edge e2e, for all four cases:

- **Hard checks, on the work.** Each case settles within its tick count, and no tick solves more
  bodies than the budget. These are deterministic.
- **The clock.** The 95th-percentile tick must be under 33 ms. A case over it is measured once
  more, and the second run must do exactly the same work. Every tick's raw time is printed.

The single worst tick is not a check on its own (2026-11-28). Under a loaded sweep every phase ran
about 1.5× slow and one tick took 34.5 ms, doing the same work as the rest.
`BLISS_TICK_BUDGET_MS` lowers the budget, to exercise the second measurement.

**Rooms nobody is in cost (almost) nothing** (2026-11-26, `docs/regions.md`). Put each room under
a `Region`. A dormant room is not gathered at all, so its colliders leave the broad phase too.
Its bodies keep every bit while they wait: pose, velocity, sleep, hold, contacts. Both models
honour it, and so do the physics queries.

## Collision proxies from art files (BUILT, 2026-11-25)

A cabinet or a desk gets its compound collider from the `.glb` it is drawn from, not from
someone typing box sizes.

**What the art provides:**

- A proxy is a glTF **mesh node** named `COL_<Asset>_<Part>` (`COL_Desk_Top`), never drawn, with
  glTF **extras** `{"collider": "box" | "capsule" | "convex"}`. Unreal's `UBX_` (box) and `UCX_`
  (convex) prefixes are read too; no extras means `box`.
- Its pose is the node's transform composed up its parents; its shape is the bounds of its
  vertices **in the node's own frame**: `box` — those bounds (turn the NODE for an oriented box,
  do not bake the turn into the vertices); `capsule` — along the longest bound, radius half the
  larger of the other two; `convex` — a real hull: the proxy's vertices (merged where glTF split
  them) and its faces (coplanar triangles merged), up to 32 vertices and 32 faces — past that, or
  degenerate, it reads as its box and the import says so.
- `SOCKET_*` nodes are not proxies: what a socket means is a game's (attaching is
  `docs/animation.md`). Units metres, glTF +Y up.

**1. Import** (`tools/mesh_compiler.py`; the editor's import and `/api/import_mesh` run it):
every proxy goes through **exactly the placement the visual parts get** — `--origin authored`
or `center`, the `--length` rescale (or `0`), the `--forward` turn — and lands in
`<mesh>.colliders.json` beside the `.bmesh` (no proxies: no file, and a stale one is removed):

```json
{ "colliders": 1, "source": "SM_Desk.glb", "origin": "authored", "scale": 1.0,
  "list": [
    { "name": "COL_Desk_Top", "source": "box", "shape": "box",
      "half": [0.61, 0.081, 0.36], "pos": [0, 0.681, 0], "rot": [0, 0, 0, 1] },
    { "name": "COL_Lamp_Shaft", "source": "capsule", "shape": "capsule",
      "radius": 0.03, "half_segment": 0.47, "pos": [...], "rot": [...] },
    { "name": "COL_Stand_Top", "source": "convex", "shape": "convex",
      "half": [0.275, 0.131, 0.207], "pos": [...], "rot": [...],
      "hull": "x y z … | 0 1 2 3, …", "hull_vertices": 18, "hull_faces": 18 } ] }
```

A convex record's `hull` is the ConvexHull text (micrometres in the record's frame, then face
loops); `half` is its box, for the simple model and the gizmo.

`pos` and `rot` (x, y, z, w) are in the mesh's own (placed) frame; a box whose axes are the
mesh's, permuted or flipped, is written unturned with its extents permuted.

**2. The op** (`tools/scene_ops.js`; the editor, REST and MCP share it):
`collider.from_mesh {id, colliders?, mesh?, replace?}`. It is a MACRO: when it runs it becomes
`object.destroy` for the proxy children it made before (children named `COL_*`/`UBX_*`/`UCX_*`
carrying a Collider; `replace: false` keeps them) and one `object.create` per proxy — a child
named after it, posed by it, carrying a `Collider` (a convex one: shape 3000 and its `ConvexHull`,
the hull scaled with `vis_scale` too) — so undo, rollback and history need nothing
new: the whole run is one undo step. The data is passed inline as `colliders` (the file's object
or its `list`), or read through the session's `loadColliders(mesh)` hook (the headless session
reads the project's assets). The mesh is the object's `MeshRenderer.mesh` unless `mesh` names
one; `MeshRenderer.vis_scale` scales the proxies with the drawing. It adds **no RigidBody**:
whether the desk is furniture the player can shove (give the parent a RigidBody) or part of the
room (leave it) is the designer's call.

**3. The editor**: Edit ▸ **Colliders from Mesh** on the selected object(s) fetches each mesh's
`.colliders.json` from the project and runs the op; Ctrl+Z undoes it. The import log says when a
model brought proxies. The existing collider gizmo shows the result (a capsule draws as a box).

**Proved** by `tests/mesh_colliders.js` (node, no browser) and `tests/proxy_check.py`, which it
runs: each collider must be EXACTLY its proxy — a box the bounds of the proxy's placed vertices,
a hull's vertices the proxy's and every proxy vertex inside the hull — re-walking the `.glb` with
the importer's own placement. How far an artist's proxies stand from the DRAWING is reported, not
judged: proxies are simplified on purpose. On a furniture kit of five models (2026-11-25) — 25
colliders, 6 of them hulls — the colliders are their proxies to 0.0013 mm in both placements; a
thin box rests on a shelf board, on a desk top and on a sloping hull top; two models made bodies
fall as hull compounds and come to rest on the floor, all at 30 Hz. (Reported for the art, not
failed: one model's feet proxy stood up to 116 mm from the drawn feet, others 24 mm and 18 mm.)
Also: a synthetic model with a turned part, a scaled part, a capsule and a convex tag, where every
box proxy's corners must be vertices of its visual twin in both placements; then, in a headless
engine, the op's make / replace / undo, and a box dropped under the advanced model that must come
to rest on the surface, asleep. Real art is passed on the command line —
`node tests/mesh_colliders.js <model>.glb=<Part> [<model>.glb=<Part> ...]` — the part being the
proxy the dropped box must rest on. (Collider fields are milli-units, so a 12.5 mm
half-thickness stores as 13: expect a millimetre.)

Nothing in the engine reads a `.glb` at run time for this: the colliders are ordinary scene
objects once made, saved in the `.bscene`, editable by hand.

## Not built (each its own decision)

Continuous collision detection (something moving more than ~6 cm a substep — 12 m/s at 10 Hz ×
20 — can tunnel through a 2 cm board); a BVH for static geometry; joint motors; per-collider
physics materials (friction and restitution are the body's); the velocity cap from
`project.json`. And one known weakness: a large messy heap — 400 randomly yawed
boxes dropped four deep — stays stable but most of it does not go to sleep within 20 s (boxes
resting corner-on-edge keep their island awake), so it keeps costing its awake price. Neat stacks
and boxes packed on shelves sleep in about half a second.
