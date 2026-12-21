# Bliss Engine — lockstep networking (implemented)

`docs/bliss-engine-architecture.md` §9 realized. The sim never sees the network: it consumes
per-tick command blobs exactly as in single player. Everything below the
command queue is untouched by multiplayer — that was the design bet, and it
held. Drop-in sessions (late join, leave, resync, up to four peers) were added
on top of the same bet in 2026-11: the sim still sees only command blobs, and
the one new thing it reads from them is who is present.

## Layers

    game code ──▶ world_cmd_* ──▶ submit_cmd()  [shell/main.cpp]
                                       │
                   no session          │ session active
                   ▼                   ▼
             pending queue     LockstepSession (engine/net/)
                   ▲                   │  delay · gating · merge · membership
                   └──── per-tick ─────┘  hash exchange · catch-up
                                       │ packets (opaque bytes)
                                       ▼
             shell/bliss_net.js (both shells): connections, slots, relay,
             join/resync packages — WebRTC DataChannels in a star around the
             host (a Photon adapter is another mover, same contract)

## LockstepSession (engine/net/lockstep.h/.cpp)

- **Input delay D (project.json `net_input_delay_ticks`, default 2, 1..6):**
  commands captured during tick T execute at T+D on every peer. Ticks, so its
  length in time follows `sim_hz` (at 30 Hz the default is 67 ms). A host's
  sessions use its project's value (`bliss_set_net_input_delay`, clamped to
  1..6; `bliss_net_delay()` reads it back); a joiner takes the host's from the
  package.
  **D bounds the tick rate under load:** a peer commits its input for T+D only when it runs T,
  so a session runs about D ticks per round of frames and network. Measured in a large indoor
  scene, four Edge pages on one machine (~20 frames/s each): D 2 → 18.6 ticks/s, 3 → 22.7,
  4 → 26.7, against `sim_hz` 30. Peers on their own machines at 60 frames/s keep 30 at D 2; a
  game that wants headroom for slow machines takes 3.
- **Packets go into the engine the moment they arrive** (2026-11-30, `shell/bliss_net.js`), the
  host's and a joiner's alike: the host relays them and feeds its own engine in the same
  `onmessage`. Fed only after the next frame, an input that came during a stall sat unread through
  that frame too, a whole frame per hop: four pages ran at 10.4 ticks/s, and 18.6 with this.
- **Tick gating:** tick T runs only when every MEMBER's blob for T is present.
  A member owes nothing for the first D ticks after it joined — the bootstrap
  that starts its pipeline. At a session start that is ticks 1..D for every
  starting slot, exactly the old pre-seed; a late joiner gets the same window
  after its join tick. Exec of T sends inputs for T+D, so no deadlock. The
  engine's fixed-tick loop asks the gate before each tick and clamps the
  accumulator while stalled (smooth catch-up, no burst).
- **Deterministic merge:** blobs apply in slot order, always.
- **Hash exchange:** every executed tick broadcasts the post-tick state hash.
  The first mismatching tick latches as `desync_tick`; which slots disagreed is
  kept as `desync_mask` (what a host resyncs). Hashes from a spectator are
  compared too — a joiner replaying its way up is checked tick for tick.
- **Commands are opaque bytes** to the session. The shim serializes its
  PendingCmd wire format (type u8 · entity u16 · payload, LE).
- Sizing: 16-tick ring × 4 slots × 64 KB blobs + 256 KB outbox (512 packets),
  64 hashes kept for comparison, allocated from the sim heap.

## Drop-in sessions (late join, leave, resync)

The model: the HOST's game
is the game. Joiners arrive and leave while it runs; nobody else stops; the
save is the host's, and a pause holds only for a player alone. Nothing to turn on: any session the engine
opens is a drop-in session.

**Slots.** 0..3. Slot 0 is the host — authoritative for membership, present for
the whole session, the world every joiner receives. Slots 1..3 are joiners,
assigned by the host (lowest free).

**Membership is a command.** The host admits or removes a slot by queuing an
engine command (type 5, `CMD_NET_MEMBER`: op JOIN/LEAVE, entity = slot) into
its own blob. It executes at a tick every peer agrees on — including a joiner
still replaying its way up — and is honoured only from the host's blob. The sim
applies it AFTER that tick's commands (a leaver's last orders still reach its
avatar) and before motion, physics and the component tick, calls the game's peer
hooks (`game_register_peer_hook`), and publishes `NetPeerEvent` on the sim bus
(`CH_NET_PEER`, 2; use the name). The roster the gate and the game read changes
there and nowhere else.

**Peer hooks.** `game_register_peer_hook(fn)` (`game/game_registry.h`; up to 8,
called in registration order) is `void fn(int slot, bool joined, unsigned long
long tick)`, called inside that tick on every peer. It is the place to spawn a
joining player's avatar and remove a leaving one's: what it creates gets the
same entity id everywhere and is in the next snapshot a later joiner receives.
Slot 0 never arrives there. The bus event carries the same change for anything
that would rather subscribe:

```cpp
struct NetPeerEvent {       // engine/net/lockstep.h, on CH_NET_PEER
    u8 slot;
    u8 joined;              // 1 joined, 0 left
    u8 reason;              // a leave's: 0 said goodbye, 1 connection lost (world_net_leave_reason)
    u32 generation;         // how many times this slot has been joined, this one included
    u64 tick;
};
```

**Opening a running game.** `bliss_net_host(delay)` starts an open session over
the world as it is, at the current tick: no scene reload, no clock reset
(the two-peer `bliss_net_start` flow reset both). The host's own input takes
the delay from then on; `bliss_net.js` opens the session lazily, when the first
joiner connects, and closes it again when the last one has gone.
**Orders in flight go with it** (2026-11-28): the session opens between frames,
and orders the host's player gave solo since the last tick are still pending.
Run from there they would be in no blob, so in no package and no stream, and the
first joiner's world would lack them (a test scene: the player and a carried item
elsewhere on the joiner until a resync). Opening moves them into the host's own
blob, so they run at one tick on every peer (`bliss_smoke` ▸ drop-in with an
order in flight). `bliss_net_stop` is the same hand-over the other way.

**Late join.**

1. The joiner connects (signaling below); the host assigns a slot and sends a
   **join package**: `bliss_net_package_write(slot, resync)` =
   `[BLJP header][LockstepSession::write_state(N)][bliss_snapshot_write(), packed]` —
   the exact world snapshot at tick N plus the roster and every command blob
   the host holds for ticks after N. The snapshot carries every byte of every
   component instance, whatever the build registered, so state a later engine
   adds (physics bodies, regions, the settle budget's queue) rides along with
   no change here. Same build only, like every snapshot: another build's package
   is refused before anything is touched (see *The package*, below).
2. From the moment the package is written the host relays the live stream to
   the new channel. Before writing it, the host feeds itself everything still
   queued from the other joiners, so the package is a clean cut: everything up
   to it is inside it, everything after it follows it on the channel.
3. The joiner loads it (`bliss_net_package_load`: restore the world, then the
   session over it) and is a **spectator**: it runs ticks, gating nobody, from
   the relayed stream; its own commands go nowhere. A command too far ahead to
   hold yet is DEFERRED (`bliss_net_packet_in` returns -1) and the transport
   offers it again next frame, in order. While more ticks are ready than a live
   member could ever have, the frame runs extra ticks back to back (≤ 48 a
   frame, ≤ 12 ms; ≤ 45 ms while the tick window is full, i.e. the rest of the
   stream waits behind it: such a peer is not playing yet, 2026-11-30) — the
   catch-up. Those ticks are the past, so the one-shot
   sounds they ask for are not queued (docs/audio.md ▸ Catch-up is silent);
   loops are, so the music is on when the replay ends.
4. Caught up (nothing deferred, at most D+1 ticks ready **plus a frame's
   worth at this page's pace**), it sends `ready` with its tick and that slack.
   The host admits it if it is within 2·D+2 ticks plus both pages' slack (at
   most half a second; `bliss_net_admit` → JOIN executes at host tick + 1 + D),
   else answers `notyet`. From the join tick the joiner is a member: it owes
   blobs from join + D + 1. (The slack, 2026-11-30: packets are fed as they
   arrive, so a page keeping up still has a frame's ticks waiting; judged
   without it, a joiner with long frames in a 54k-object scene never looked
   caught up and spent 10–50 s in catch-up.)

**Leave.** A polite `bye`, a closed channel, a failed connection, or six
seconds of silence (keepalives run every second from a timer, so a backgrounded
tab is not mistaken for a dead one) all end in `bliss_net_drop(slot)`. Silence
counts from the channel's open, not the hello. A joiner not yet admitted gets 30 s,
not 6, to load its package and run its first ticks; it gates nobody meanwhile.
A frame of our own longer than a keepalive is not the peer's silence: its packets
are still queued, so the verdict waits a frame. Then the host
queues LEAVE and **speaks for the peer** until it executes — an empty blob for
every tick up to the leave that the peer has not sent, broadcast as that slot's.
Every packet passes through the host, so every peer ends up with the same
blobs: the real ones up to where the peer stopped, empty ones after. Nobody
waits on a peer that is never coming back. A slot is free again once its leave
has executed; the next joiner there is generation 2.

**Resync.** When a member's hash disagrees with the host's, the host sends it a
package marked resync (`bliss_net_package_write(slot, 1)`). It reloads world
and session but KEEPS its own blobs after N (some are still in flight to the
host; they are what everyone ran), then sends `resync-ack`. The host clears its
record of that slot's disagreement (`bliss_net_desync_clear(slot)`) on the ack,
not on sending — the bad-timeline hashes are on the same ordered channel, ahead
of the ack — and tells the others to do the same (`resynced`).

**The resync order.** Ahead of it on the channel is not the same as fed to the
engine: binary waits in a queue for the next frame while a control message is
handled at once, so a clear run on arrival could land before the bad-timeline
hashes it was meant to follow, and they would latch the desync again. So the
clear goes INTO the slot's queue (host: that connection's; joiner: the upstream
one) as a `{ clear: slot }` marker, and runs when the queue reaches it, after
every bad-timeline packet ahead of it, even one the engine deferred
(`tests/net_resync_order.js`). The others stall only while the resynced peer
catches up.

**The host leaving ends the session.** Joiners get `end` (or notice the
silence) and play on locally on their copy.

**A pause holds only alone.** With another player in the session, host or joiner,
`world_set_sim_paused(true)` is refused with a console line: the pause menu overlays a running
world, shown with UI calls, not a hold. Alone (no session, or hosting with nobody joined yet) it
is a real pause. A hold made alone is released the moment a joiner starts arriving, before its
package, so the joiner never lands in a stopped world.

### Session rules

What a game needs to run co-op. The engine provides the generic part; the game's own rules
(banners, the title flow, who pays for a shared cost) sit on top.

| rule | the engine | the game |
|---|---|---|
| **Pause** | **Holds only alone** (2026-11-29). `world_set_sim_paused(true)` is refused whenever anyone else is in the session: always on a joiner, and on a host with a member, a pending membership or a joiner on the way in (its shell reports those, `bliss_net_shell_arriving`, before their package). A hold made alone is released when someone arrives, so `world_sim_paused()` turns false under an open menu. **`world_sim_hold_allowed()`** says beforehand which one a pause gets. `world_net_host_paused()` is now true only on a host holding alone, and the shell sends no `'pause'` (a joiner still accepts one) | every pause card in co-op sits over a running world, the host's included; the card can say so when `!world_sim_hold_allowed()`; with the card still up when the last joiner leaves, hold again if wanted; a run timer counted in ticks keeps running |
| **Saves** | **`world_net_may_save()`**: true solo and on the host; false on a joiner (its world is the host's, and its file writes are refused) unless the game opts in (`world_net_allow_joiner_files`) | gate the save menu and autosave on it; a joiner's work is in the host's world, so the host's save has it |
| **A peer leaving** | the leave command carries WHY, so every peer's peer hook (and `NetPeerEvent::reason`) reads the same reason at the same tick: **`world_net_leave_reason(slot)`** = `NET_LEFT_GOODBYE` (a `bye`) or `NET_LEFT_LOST` (closed, failed, timed out). `bliss_net_drop_reason(slot, reason)`; `bliss_net_drop` = goodbye | in the hook: what it held is set down, its body folded back; "X left" / "X lost connection" |
| **The host leaving** | no host migration. Joiners get **`NET_ERR_HOST_LEFT`** for an ended session (`end`), `NET_ERR_LOST` for a dropped connection; each keeps a copy of the world, running alone | "the host has gone", back to the title |

Tests: `bliss_smoke` ▸ session rules covers the reasons replayed by a joiner, a host's pause alone
that stops every tick, a join releasing it, and a refused pause with a peer present.
`tests/net_session_rules.js` (node) covers the shell's arriving count reported before the package,
no `'pause'` sent, the reasons and `HOST_LEFT`. `tests/e2e_signal_static.js` (Edge) checks across
three browsers that a pause alone holds, the first joiner ends it, and with others present every
pause is refused while the world runs on; also a goodbye, a vanished browser and the host leaving.

**Saves belong to the host.** A joiner's world is the host's. While that is so
(`bliss_net_foreign_world`, `world_net_foreign_world`) the file store refuses
writes and deletes, so a joiner's autosave timer cannot write the host's game
over the joiner's own save. It stays so after the session ends, until the peer
builds a world of its own (any scene load). A game whose joiners keep files of
their own opts in (`world_net_allow_joiner_files`). Preferences
(`world_persist_*`) are never refused. The pattern for a game: save on a timer
everywhere, and let the engine make that a no-op on joiners; gate anything else
the host alone should do on `world_net_is_host()`.

### The package

    [magic 'BLJP' u32][version u16 = 2][slot u8][flags u8: 1 = resync]
    [session state len u32][LockstepSession::write_state]
    [snapshot len u32][packed len u32][bliss_snapshot_write(), packed with engine/core/lz]

- **Packed (`NETPKG_VERSION` 2, 2026-11-26).** The snapshot is packed with
  `engine/core/lz.h`, a small LZ4-shaped codec of the engine's own (no
  dependency, both builds). It is transport only: the joiner unpacks exactly
  the host's bytes before anything checks or restores them, and the decoder
  checks every length and offset, so a damaged stream is refused, not read.
- **The snapshot inside is v3 (`SNAP_VERSION` 3):** each component's zero runs
  packed (`docs/physics.md` ▸ Resting is free, v2), and since 2026-11-28 the
  presentation side table after the sim string table (v3): the host's labels,
  clips and sockets travel under the indices its components hold, and a joiner
  draws them until it sets its own. Neither table is in the tick hash; only the
  sim table's indices are, and no presentation call ever adds to it.
- **Versions are exact.** A loader reads only its own `NETPKG_VERSION` and
  `SNAP_VERSION`; a v1 package is refused ("not a join package"), as is any
  other build's snapshot. Host and joiners run the same build, so nothing older
  is ever sent.
- **Size.** 20,000 resting rigid bodies in 32 rooms is a 19.2 MB snapshot, 70 %
  zeros, and a 2.2 MB package; one room of 1,000, 0.96 MB and 0.12 MB
  (`bliss_smoke --library-stress`, `docs/scale.md`). **A large indoor scene**
  (41,363 objects, 2026-11-28, four Edge peers on one machine, a
  project's own four-peer suite): a 9.2 MB snapshot, a **3.3 MB** package, written in
  41–90 ms and loaded in 59–112 ms; a joiner is then 0–2 ticks behind and in play
  2.5–8 s after its own ~1 s boot (connect ~1 s, transfer ~0.5 s, catch-up and
  admission 1–3.5 s). The browser's own deflate over it would give 2.4 MB for
  ~200 ms a side: not worth a codec change at this size. The package grows about
  linearly with the scene; flow control (below) keeps any size off the channel's
  16 MB limit.
- **Bounds.** The unpacked snapshot is still bounded by the caps' `save_kb`, on
  both sides: a host's world larger than the joiner's buffer is refused with
  that reason. `bliss_net_package_raw_bytes()` is the last package's unpacked
  size and `bliss_net_package_base()` the tick it was taken at.
- **Not between a scene request and its performance.** `bliss_net_package_write`
  returns 0 then (`bliss_net_scene_hold()` says why) and `bliss_net.js` tries
  again next frame.

### Delta

A joiner boots the same published scene as the host before it drops in, so most
of the host's snapshot is bytes the joiner already has. Every peer takes a
**baseline**, the snapshot of a scene **as built**: once, when it loads one
(not an additive load), before any tick. Its id is a hash, `bliss_net_baseline_id()`.
**The first build of a named scene stays the baseline** for the page's life
(2026-11-30): a quick load rebuilds the start scene on a page that has played a
while, which is not the bytes a fresh joiner builds, so every rejoin after a load
got the whole package. Another scene takes its own.

**While the session is busy** (a joiner loading its package or catching up, a
host with a package still going out), the shell runs its asset streaming 4 times
a second, and a joiner catching up draws 4 frames a second: after a reload every
page re-streamed the whole scene at once, and that work held up the package and the
replay (`BlissNet.busy`, `shell/game.html`).

The joiner's hello carries that id. A host whose baseline id is the same sends the
world as a **delta** against it (`bliss_net_package_write_delta(slot, resync, 1)`,
flag 2 in the header); any other joiner gets the whole package. The delta codec is
`engine/core/delta.h`: rsync-shaped, our own. Its op stream holds copies from the
baseline (in place, or found by a rolling hash when an object added or removed has
shifted everything after it) and the changed bytes as literals, and is then packed
with lz.

    delta:  [magic][version][slot][flags | 2][state len][state]
            [snapshot len][packed len][ops len][baseline hash u64][snapshot hash u64][lz(ops)]

The joiner rebuilds the snapshot from its own baseline and checks two things: that
the baseline hash is its own, and that what it rebuilt hashes to the host's snapshot.
Only then does anything check or restore it. A joiner whose baseline is not the
host's ("a delta against a scene this peer did not build as the host did") is
refused with nothing touched. The tick hash is the same whatever the package's
form: the joiner ends with the same snapshot bytes. A delta that would not be
smaller than the whole is sent whole. `bliss_net_package_delta()` and
`bliss_net_package_ops_bytes()` describe the last one. On a joiner page,
`window.BLISS_NO_DELTA` asks for the whole package (for comparisons).

**Measured** (a large indoor scene: 53,926 objects, a 12.0 MB baseline; one host and one
fresh joiner, each its own Edge on one machine; a project's own measuring script). "In place" is
the share of the scene's loose props that play had moved to their places before the join:

| scene | delta | whole | transfer (delta / whole) | package → playable (delta / whole) |
|---|---|---|---|---|
| as it starts | **252 KB** | 4,317 KB | 21 / 142 ms | **608** / 595 ms |
| 30 % in place | **1,131 KB** | 4,441 KB | 45 / 2,681 ms | **650** / 1,044 ms |
| 80 % in place | **1,166 KB** | 4,305 KB | 46 / 141 ms | **601** / 689 ms |

- **Costs:** a delta takes the host 114–145 ms to write (the whole package, about
  55 ms). The joiner loads it in 110–140 ms. The baseline costs each peer its size
  in memory (12 MB here).
- **"Package → playable"** runs from the package's last byte to the joiner being in
  play. Its parts are the load, the catch-up (2 ticks) and the admission (about
  0.5 s: the JOIN executes at the host's tick + 1 + delay, and the joiner's first
  frames in the new world are heavy).
- **"Ready" again 100 ms after a "not yet"**, not a second later: that second was
  most of a join once the package itself got quick.
- **The joiner's own region first:** in a session the player shell turns on
  `bliss_render_focus_local`. Only the region this peer's ears are in is then priority
  0 for meshes, materials and clips (`bliss_render_focus_region()`); the other
  players' regions, awake but elsewhere, queue behind it with the near ones
  (docs/lighting.md ▸ Room-by-room streaming).

`bliss_smoke` ▸ delta join covers a host that played on (moved, removed), a joiner
from the baseline with the host's hash at every tick, and another baseline refused
untouched. `bliss_tests` ▸ delta covers round trips (same, in place, shifted,
unrelated, empty) and malformed streams.

### Flow control (host → each joiner)

A DataChannel keeps what it has not sent yet in its own buffer, and Chromium
closes a channel whose buffer passes 16 MB. A large indoor scene's package was
3.3 MB at 41k objects (2026-11-28) and grows with the scene, and the live stream keeps
coming while it goes out. So everything the host sends one joiner (the package
header and chunks, the relayed stream, the host's own packets, `admit` /
`notyet` / `resynced` / `ka`) goes through **one ordered queue per joiner**
(`connSend`): at most `SEND_HIGH` (4 MB) is handed to the channel at a time, the
rest waits, and the channel's `bufferedamountlow` event (below `SEND_LOW`, 1 MB)
and every frame hand it more. One queue is one order, so a control message never
overtakes the packets ahead of it: the resync order above holds whatever the
package's size. `netInfo().stats.queuedPeak` is the most that ever waited for
one joiner. A joiner's own sends are small and stay direct. An adopted channel
without `bufferedAmount` (another transport) never waits.
`tests/net_flow_control.js` (node): a 20 MB package to a channel that throws
past 16 MB, with relays and a `resynced` arriving while it goes out.

**The dev server under a long co-op soak (known, left as is, 2026-11-28).**
`server/serve.py` is a development server. Its listen backlog is 256
(`tests/serve_backlog_test.py`; at 5 it refused bursts outright), but with four
Edge browsers on one machine each streaming textures in and out of a 54k-object
scene for about 20 minutes, texture requests start failing with `ERR_FAILED`.
There were about 2,000 when every page re-streamed at once after a reload. The
texture queue retries them (rhi_lighting.js) and the simulation never notices:
every hash agreed in the 40-minute soak (a project's own test). A real build
is a static bundle served by a static host or CDN, so this is not chased further.
A long soak that must be free of request errors can serve the bundle with
`tools/static_server.js`.

### Local prediction (presentation, 2026-12-02)

A peer's own input reaches the sim at the next tick solo, and `input_delay` ticks later in a session, and
the drawn world is blended a tick behind that. So a key moved the view 40–70 ms late solo, plus 100 ms more
at D 3. A game may **predict its own player**: draw the local body where the sim will put it. The engine
gives it what it needs and nothing it could misuse:

- **Inputs:**
  - `world_current_tick()`;
  - `world_interp_alpha()`: how far the frame is into the next tick, 0..1;
  - `world_net_input_delay()`: 0 out of a session;
  - `world_predict_local()`: project.json `"predict_local"`, default **on**; false turns a game's
    prediction off.
- **What rides the body:** `world_render_nudge(entity, dx, dy, dz)` draws an entity and its subtree offset
  this frame only (up to 8). The predicted camera is ahead of the sim's body, and an item in hand must stay
  in front of the eyes.
- **Never sim state.** The prediction runs the game's own movement rules on copies (the fall speed,
  for one, is kept in a local). It reads the query world the frame's picking already
  reads. Hashes and replays are unchanged; remote players stay interpolated.

One project's prediction, as a pattern:
- **How it predicts:** from the sim's body at the world's tick, it runs the ticks in flight again with the
  intents it has sent, each at the tick it will apply. It adds the frame's share of the next tick with the
  input held now.
- **How it reconciles:** each tick that lands is checked against what the previous frame predicted for that
  same tick. A difference (a shove, something this peer could not foresee) becomes an offset that fades over
  100 ms. More than 1 m (a teleport, a portal, a load) is taken at once.
- **Measured** (that project's own latency probe, RTX, 60 Hz): solo, input to the camera moving went from
  42 ms median (66 worst) to 18 (23). Walking in the open, into a wall and along it: 0 corrections.

### Desync forensics

The tripwire says THAT two peers disagree at tick T. To see WHAT disagreed,
`bliss_hash_parts_enable(1, focus_type)` makes every tick also keep, for each
sim_hashed component type, a hash of its instances' transforms and a hash of its
state (the same bytes the tick hash mixes, in the same order), for the last 1,024
ticks; and, for one focus type (-1 none), each instance's own two hashes for the
last 32. `bliss_hash_parts_json(T)` → `{"tick":T,"parts":[[type,"name","xf","state"],…]}`
(or `"missing":1`), `bliss_hash_focus_json(T)` → `{"tick":T,"type":t,"inst":[[entity,xf,state],…]}`.
**Up to four focus types** (2026-11-30): `bliss_hash_focus_set(slot 0..3, type)` (slot 0 is the
`focus_type` above; `bliss_component_type_id(name)` finds a type), read with
`bliss_hash_focus_slot_json(T, slot)`. A desync usually shows two types at once (a player's body
and its game state; a prop's body and its gameplay component), so focus them all and diff the instances: the
entities that differ at T.
Read both peers' parts for T and diff them: the type that differs, and whether
its transforms or its state. It only reads (no hash, no state changes); off, it
costs nothing. A project's own co-op test can turn it on in every page and
name the differing types the moment any tripwire latches.

### Game API (game/world_api.h, game/game_registry.h)

| call | what |
|---|---|
| `game_register_peer_hook(fn(slot, joined, tick))` | inside the join/leave tick: spawn / remove the avatar here |
| `CH_NET_PEER` / `bliss::NetPeerEvent` | the same change on the sim bus |
| `world_net_active()` | in a session |
| `world_net_local_slot()` | this peer's slot (0 out of a session) |
| `world_net_is_host()` | slot 0, or no session (a solo game is its own host) |
| `world_net_slot_present(slot)` / `world_net_present_count()` | the roster as of this tick — deterministic |
| `world_net_slot_count()` | the most a session can hold (4) |
| `world_net_local_present()` | admitted yet (a spectator's input reaches nothing) |
| `world_net_foreign_world()` / `world_net_allow_joiner_files(bool)` | the save guard |
| `world_net_request_host(room)` / `_join(room)` / `_leave()` | ask the shell; performed after the frame (`room`: letters, digits, `-` and `_`, at most 20) |
| `world_set_sim_paused(on)` / `world_sim_hold_allowed()` | a real pause only alone; refused while anyone else is in the session |

**Co-op across portal doors** (docs/portals.md). Peers may be in different rooms at once: every
room that holds an occupant is awake, on every peer, decided at one tick. A portal teleport is a
command like any other — the engine's own `CMD_PORTAL` (type 6, `world_cmd_portal`, laid out on
the wire like a game command: the portal and up to six carried objects) or a game command whose
handler calls `world_portal_traverse`. A late joiner's package carries dormant rooms exactly
(their awake flags, digests, and everything under them where it stopped). A **follower** (a pet,
a companion) is game simulation like any avatar — its own on_tick in fixed point, so it is the same
on every peer and in every package — and a `Follower` component brings it through every door its
leader takes (docs/portals.md ▸ Followers). `bliss_smoke` ▸ rooms x drop-in and
`tests/e2e_rooms_coop.js`.

Everything a game keeps across a join must live in component state — the
snapshot is the component state. A C++ static is invisible to it (it was
already invisible to save/resume; a join is the case that punishes it).

### Shell exports (shell/main.cpp)

`bliss_net_host(delay)` (delay ≤ 0: the project's), `bliss_net_start(players,
local, delay)` (the closed session that starts both peers at tick 0 — kept),
`bliss_net_stop`, `bliss_net_active`, `bliss_set_net_input_delay(ticks)`,
`bliss_net_delay`, `bliss_net_in_buffer`, `bliss_net_packet_in(len) → 1/0/-1`,
`bliss_net_out_count` / `_ptr` / `_len` / `_clear`,
`bliss_net_admit(slot) → tick`, `bliss_net_drop(slot) → tick`,
`bliss_net_package_write(slot, resync) → len`, `bliss_net_package_ptr`,
`bliss_net_package_base`, `bliss_net_package_raw_bytes`,
`bliss_net_package_reserve(len) → ptr`, `bliss_net_package_load(len)`,
`bliss_net_local_slot`, `bliss_net_is_host`, `bliss_net_member(slot)`,
`bliss_net_local_member`, `bliss_net_member_count`, `bliss_net_generation(slot)`,
`bliss_net_pending`, `bliss_net_behind`, `bliss_net_ready_ahead`,
`bliss_net_desync_tick`, `bliss_net_desync_mask`, `bliss_net_desync_clear(slot)`,
`bliss_net_waiting_tick`, `bliss_net_drops`, `bliss_net_foreign_world`,
`bliss_net_scene_hold`, `bliss_scene_requests_settled`,
`bliss_net_request` / `_room` / `_clear`;
forensics: `bliss_hash_parts_enable(on, focus_type)`, `bliss_hash_parts_json(tick)`,
`bliss_hash_focus_json(tick)`.

## Transports (shell/bliss_net.js — both shells)

- **A star of WebRTC DataChannels** (reliable, ordered) around the host. The
  host relays each joiner packet verbatim, in arrival order, to every other
  joiner. LAN needs no STUN/TURN.
- **Signaling for N peers** over the dev server's polling mailboxes
  (`/api/signal`, in-memory; posting an `offer` wipes a room). Main room
  `<room>`: joiners post `hello` with a random id until offered; the host wipes
  the room when it opens. One sub-room `<room>-<id>` per joiner carries that
  pair's offer, answer and ICE. No server change was needed.
- **From a static page (no dev server): ROOM CODES** through the project's own
  signaling server, `server/signal_server.py`, named by project.json
  `export.signal_url` — the same mailboxes, plus a code per room, a build check
  before any WebRTC, and clear errors for the game's co-op screen
  (`world_net_status` / `_error` / `_room_code` / `_error_text`). docs/signaling.md
  has it all, including the deploy note.
- Control messages are JSON strings on the same channel: `pkg` (header before
  the package chunks), `ready`/`notyet`/`admit`, `resync-ack`/`resynced`,
  `bye`, `end`, `full`, `ka`.
- **Editor:** Network → Host / Join Session (`netHost`, `netJoin`, `netLeave`;
  `netInfo()` for tests). **Solo Lockstep** runs the delay/gating pipeline
  against one player with no transport.
- **Player shell (game.html):** `?host=<room>` / `?join=<room>` on the URL, or
  the game's own `world_net_request_*`. `window.BLISS_SIGNAL_URL` points
  signaling elsewhere than `/api/signal` (a built page served by another host).
- The Photon adapter (`shell/photon_adapter.js`) hands over a DataChannel-shaped
  object; `hostAdopt` / `joinAdopt` take it. UNTESTED against Photon.

## Known constraints (deliberate, documented)

- Editor mutations (inspector edits, speed slider, scene loads) during a
  session are LOCAL — they desync on purpose, the tripwire says so, and the
  host will resync a joiner that did it. Networked play is play, not editing.
- **A scene change ends the session** (scene changes happen only at
  menus). Both shells leave, loudly, when they replace the world.
- **Rooms — additive loads and unloads — are part of the session** ("one
  scene, many rooms"). Asked from inside a tick, every peer asks at the
  same tick; that peer's next tick is HELD (`net_tick_gate`, the catch-up loop)
  until its shell has performed the batch and called
  `bliss_scene_requests_settled`, so every peer applies the change between the
  same two ticks however long its fetch takes, and lockstep gating keeps the
  others in step. Asked from outside a tick (a frame hook, a UI click) during a
  session it is REFUSED with a console line: only that peer asked. A game sends
  a command and asks from the handler. The host never writes a join or resync
  package between a request and its performance (`bliss_net_scene_hold`;
  `bliss_net.js` waits a frame and tries again). A join snapshot carries the
  loaded rooms and the registry they are unloaded by.
- **The UI rides along** (accepted). A snapshot is the whole world,
  presentation band included, so a joiner arrives with the host's UI objects.
  UI is per-user and unhashed, so nothing desyncs; a HUD that redraws from game
  state every frame (the rule for presentation anyway) shows the joiner its own.
- **A pause holds only alone** (*Drop-in sessions* above): a host's pause does not stop the joiners.
- **LAN by default.** With no ICE servers, candidates are host candidates, so peers must reach each other
  directly. Signaling is the dev server's `/api/signal`, or a static page's own signaling server
  (`docs/signaling.md`). For peers on different networks a project names STUN and TURN servers: in the
  page (`export.ice_servers`) or in its signaling server's answers (`ice_servers`), so a TURN relay's
  short-lived credentials can be renewed without a new build.
- **The dev server listens on this machine only by default** (127.0.0.1). Peers on other machines reach its signaling only when it is
  started for the LAN: `python3 server/serve.py ... --bind 0.0.0.0` (or
  `--bind ::` for both families). Peers on one machine (the suites) need
  nothing.
- A joiner must run the same build as the host (the snapshot check refuses
  anything else, with a reason; *The package* above).
- Peer count: 4 (slot 0 + three joiners). The wire and the session are sized
  for it; a fifth is told `full`.

## Verification

- `tests/test_main.cpp`: gating/bootstrap/stall, byte-exact blob delivery and
  merge order, hash exchange + desync latch, solo delay; **a joined slot's
  bootstrap, host cover for a vanished slot, deferral past the ring**; and
  **`test_lockstep_dropin`** — a star of in-process peers around a host that
  played alone for 100 ticks and then opened: three joiners at different
  times, one vanishing mid-stream with packets in its outbox, its slot taken
  again, a member's world corrupted and resynced; every tick every guest ran,
  replayed or live, equals the host's (667 compared), the host never stalled.
- `bliss_smoke` ▸ drop-in: the real sim, snapshot and package. The host opens a
  running game, admits and loses a peer twice (avatars spawned and removed by a
  peer hook), and records its stream; the process then becomes a joiner, loads
  the package, is fed the stream with deferral, replays 396 ticks in 43 frames
  against the host's 2400, matches every hash, is corrupted and repaired by a
  resync package, and has its file writes refused until it builds its own world.
- `tests/e2e_dropin.js`: four browsers (one process each). The host plays
  alone, opens, keeps playing; three editors join at different times, each
  reaching `playing` with the host's world; hashes identical over 16-tick spans
  at every stage, avatars identical under the same ids, every joiner's orders
  moving its avatar on all four sims; a polite leave and an abrupt one (the
  browser killed — caught by the liveness timeout); the slot rejoined
  (generation 2); a corrupted member resynced; the host leaving.
- `tests/net_resync_order.js` (node, no browser): `bliss_net.js` driven with a
  fake engine and channel; a resync's clear reaches the engine after every
  packet ahead of it on the channel, at the host and at a joiner, behind a
  deferred packet too. (Timing alone rarely shows it: e2e_dropin failed at
  (g) on a loaded machine whose frames paused while messages kept arriving.)
- `tests/e2e_dropin_game.js`: the player shell with ROOMS — a published game
  with `?host=` loads two rooms from inside ticks (fixture ops 245/246, the
  shell fetching each room's bytes), a `?join=` page arrives with both, the host
  loads a third and unloads the first, a second joiner arrives with the new set,
  then a room in and a room out with three peers; rooms, avatars and 16-tick
  hash spans identical on every page at every step.
- `bliss_smoke` ▸ drop-in also covers rooms natively: the joiner's package is
  taken with two rooms loaded, the host then loads a third and unloads the
  first, the joiner replays all of it (holding at each request) hash-exact, and
  a load asked outside a tick during the session is refused.
- `tests/e2e_lockstep.js`: the original two-browser suite, unchanged, now
  passing over the drop-in flow (the guest's "scene hand-off" is the package).
