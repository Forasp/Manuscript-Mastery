# Bliss Engine — portals, followers and acoustics between regions

Rooms are **big**
(186 m² and up, several floors, rooms within rooms) and **separate, distant places in one scene,
joined by portal doors**. Going through a door moves you to the matching door in the other room.
**Only occupied rooms simulate and render**; a room with nobody in it is **dormant**, keeps every
bit of its state, and carries on from there when someone comes back.

Three parts. Regions are **docs/regions.md** (`engine/scene/region.h`, `shell/main.cpp`); portals,
followers and room acoustics are `shell/portals.inc`:

| part | what | sim or presentation |
|---|---|---|
| **Regions** | `Region` marks a subtree as a room; `RegionOccupant` keeps a room awake while it is inside | sim (hashed, saved, in join packages) |
| **Portals** | `Portal` pairs a door with its destination; `world_portal_traverse` / `CMD_PORTAL` move a body through | sim |
| **Followers** | `Follower` brings a companion through every door its leader takes | sim |
| **Room acoustics** | `AudioReverb`: a room's reverb, crossfaded at a door; a room's voices heard only in that room | presentation |

There is no `project.json` key for any of it: a scene uses the components or it does not.
`Portal` and `Follower` are hashed only once a scene has one (`hash_only_if_present`), so a scene
without them hashes as before. Pools: 256 Portals, 64 Followers, 128 AudioReverbs a scene
(`caps.components` raises them).

## Regions (in brief; docs/regions.md is the reference)

    Room A (Region: control, box)          ← a room: everything under it sleeps together
      ├─ Bed A (AudioSource)
      ├─ Clock (a game component)
      └─ Door A to B (Portal → Door B to A)
    Avatar 0 (RegionOccupant, AudioListener)  ← at the root; its room is the box it stands in

`Region` fields: `control` (0 auto: awake while an occupant is inside; 1000 held awake; 2000 held
dormant), `center_x/y/z` and `half_x/y/z` (milli, the occupancy box in the room's own frame).
Runtime (hashed): `awake`, `occupants`, `digest`.

**The region boundary** runs once a tick, after commands and game motion (someone who just went
through a door counts where they arrived) and before physics, in Region attach order. A change
is written to the Region, published on the sim bus (`CH_REGION`, `RegionEvent`), and takes effect
for everything after it in that tick.

**Dormant** means frozen, not inactive: nothing under the Region ticks (`on_start`, `on_tick`),
runs `on_frame`, simulates in either physics model, draws, lights or sounds (its loops fade out and
back in; its one-shots are dropped), and nothing is forgotten. An unstarted component stays
unstarted (a dormant room's clock starts when the room wakes). A game system with a pool of its own
asks `world_region_frozen(e)`.

| call | |
|---|---|
| `world_region_of(e)` | the Region at or above `e` in the tree, or -1 |
| `world_region_containing(e)` | that, else the Region whose box holds `e` (an avatar at the root) — the smallest when boxes nest |
| `world_region_awake(r)` | -1 (no room) is always awake |
| `world_region_frozen(e)` | at or under a dormant Region |
| `world_region_set_control(r, c)` | 0 / 1000 / 2000 |
| `world_region_set_occupant(e, on)` | attaches a RegionOccupant if needed |

## Portals

| `Portal` field | default | |
|---|---|---|
| `target` | -1 | the door you come out of (an entity; usually a Portal back) |
| `spawn` | 1600 | milli: how far in front of the target you arrive. The target's own `spawn` is used when it has a Portal |
| `enabled` | 1000 | 0: a locked door. Saved (`world_portal_set_enabled`) |

The target's **local −Z faces into its room** (the `SOCKET_Portal` convention for door models:
Blender −Y, which imports as engine −Z). An arriving body is placed `spawn` in front of the
target, at the height it had above the door it left, facing into the room (the target's
rotation). Anything it **carries** keeps its pose relative to it.

    world_portal_traverse(body, portal, carried, n)   // now: from a tick or a game command
    world_cmd_portal(body, portal, carried, n)        // queued: CMD_PORTAL, ≤ 6 carried
    world_portal_target(portal)                       // its target, or -1
    world_portal_set_enabled(portal, on)              // lock / unlock (saved)
    bliss_portal_traverse(body, portal)               // the shell's mirror of the queued form

`world_portal_traverse` returns false when the portal is disabled, has no target (or targets
itself), or the body is the portal or holds the target. A traversal is deterministic (fp only),
so every peer moves the same body to the same place at the same tick. Each object goes through
`world_teleport` (docs/regions.md), the generic primitive. On the way:

* **An object that belongs to a room moves to the room it arrives in.** If it sits under a Region
  and the target door is in another, it is reparented under the destination's Region (world pose
  kept). A carried item stops being part of the room it left and sleeps with its new room. A
  body at the scene root (an avatar) stays at the root.
* **A teleport, never a sweep.** The collider's and rigid body's "last pose" memory is cleared,
  velocities turn with the door, a **held** body's hand target goes with it (so the hold spring
  does not pull it back across the level for a tick), and the drawn pose snaps rather than
  sliding across the level.
* The destination wakes at this tick's region boundary; the room left behind sleeps if nobody
  is still in it.

A game command is the other road (the test fixture's op 250: `world_portal_traverse` from the
game's own command handler). Both ride the lockstep stream. `CMD_PORTAL` is engine command type 6,
laid out on the wire like a game command (`docs/networking.md`).

## Followers (companions, pets)

A **follower** — a pet, a companion, an escort, a party member — must be the same on every peer
and in every join package, and must never be left behind by a door in a room that is about to
sleep. The split:

* **How it follows between doors is the game's**: its own component's `on_tick`, in fixed point or
  integer milli (the test fixture's `TestPet`: pad after the leader at `speed` until `stop` away).
  That makes it simulation like any other: hashed, saved, carried by a join package, frozen with
  its room when it is in a dormant one, exactly where it was.
* **Doors are the engine's**: a `Follower` component, and every traversal of its leader brings it
  along.

| `Follower` field | default | |
|---|---|---|
| `leader` | -1 | who it follows (an entity; -1 nobody). Saved |
| `through_portals` | 1000 | 0: it stays behind and sleeps with the room. Saved |
| `offset_x` | 600 | milli: where it arrives, to the leader's right... |
| `offset_z` | 800 | milli: ...and behind (+Z: the leader faces −Z) |

It is placed at the offset from where the leader **arrives** (not from where it stood: a
companion ten metres down the hall would come out of a wall), at its own height relative to the
leader, facing the way the leader faces. Several followers of one leader go in Follower attach
order. A follower does not use one of the command's six carried slots, and one that is also in
the carried list goes as carried.

    world_set_follower(pet, leader);      // attaches a Follower; -1 stops following
    world_follower_leader(pet);           // -1 when none

A follower is not an occupant: a pet alone in a room does not keep it awake (give it a
`RegionOccupant` if it should).

## Room acoustics (presentation)

| `AudioReverb` field | default | |
|---|---|---|
| `impulse` | "" | a clip used as the impulse response; empty = generated |
| `wet` | 350 | milli: the reverb's level |
| `decay` | 1800 | ms: the generated tail's RT60 |
| `pre_delay` | 20 | ms |
| `damping` | 6000 | Hz: the tail's lowpass |
| `half_x/y/z` | 0 | milli: a zone box in the object's frame; 0 = the whole room |
| `fade` | 600 | ms: the crossfade INTO this zone |
| `ambience_send` | 0 | milli: how much of the ambience bus reaches it (beds carry their own room) |
| `enabled` | 1000 | |

**Which zone:** of the enabled zones in awake rooms, those that hold the listener — its box holds
the ears; or it has no box and sits on (or under) the listener's room's Region; or it has no box
and no room (the scene default). **The smallest wins**, so a vault or an alcove inside a hall gets
its own sound. `bliss_audio_reverb_zone()` / `bliss_audio_reverb_params(e)`.

**The shell** (`shell/bliss_audio.js`) keeps two reverb slots — pre-delay → ConvolverNode →
lowpass → wet gain → master — fed by the sfx and voice buses (and the ambience bus by
`ambience_send`; music and ui stay dry). A new zone goes into the idle slot and the two
**crossfade** over the new zone's `fade`. A generated impulse is seeded noise falling 60 dB over
`decay`; an authored one waits for its clip to decode (the old zone keeps sounding meanwhile),
and a missing clip falls back to the generated one, never to silence.

**Who hears what.** Audio event record v4 carries each sound's room (field 18). Every voice has a
**room gate**: a voice in room *r* is heard only while *r* is awake and, when the listener is in a
room, only if that room is *r*. In co-op, a peer's room is awake but is somewhere else, so it is
gated off. A voice with an object re-asks its room every frame (it may be carried through a door).
When the listener goes through a door, the gates ramp over the destination's `fade`, together
with the reverb. A one-shot asked for in a **dormant** room (a voice's object, or a
`world_audio_play_clip` point) is dropped by the engine (`bliss_audio_dormant_skipped()`).

Each peer hears from its own avatar: the test fixture's `TestEars` switches on only the local
slot's `AudioListener`. A game does the same from its own frame code (AudioListener is not hashed).

## Verification

* `bliss_smoke` ▸ **rooms x drop-in**: three rooms 250 m apart, two players in two rooms, a portal
  command from the stream, a late join while a room is dormant (its clock held exactly), an item
  carried A → B (it becomes B's), the host's pet walking to it by game code and coming through the
  door beside it, every joiner tick hash equal to the host's. Ears and reverb zone follow the
  door, a small zone wins inside its box, a dormant room's one-shot is dropped.
* `tests/e2e_regions_coop.js` (player shell, three Edge pages): a published three-room scene; J1 goes
  A → B by game command and B → C by the engine command; each peer hears its own room and has its
  own reverb (B's authored impulse on J1); J2 drops in while B is dormant and finds B's clock where
  it stopped; the host's pet (Follower + TestPet) sits in the same place on all three pages; the
  host carries an item A → B and the pet comes through beside it on every peer; hashes equal and
  the tripwire silent throughout.
* `tests/e2e_regions_audio.js` (editor): rooms authored with editor ops; signal measured through a
  reverb slot; a door's crossfade sampled mid-fade (both slots partly up); B's authored impulse;
  a vault's zone inside B; an awake room the listener is not in stays inaudible; a dormant room's
  one-shot dropped; a live wet edit followed.

## Not covered yet

* **Awake rooms other than the listener's are gated, not culled**: their voices play silently
  (in co-op, at most four rooms are awake). Dormant rooms' loops are stopped by the engine.
* **No acoustic occlusion or portal "leak"** (hearing the next room through an open door): rooms
  are separate places by design.
* **No portal rendering**: you cannot see through a door into the other room (docs/regions.md ▸
  Not done).
