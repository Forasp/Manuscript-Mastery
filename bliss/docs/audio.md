# Bliss Engine — audio

Audio is **presentation**. Nothing here is `sim_hashed`, nothing reaches the
lockstep wire, and nothing allocates a sim object: the engine describes what
should sound (a queue drained once per FRAME by the shell), the shell plays it.
`bliss_smoke` ▸ audio proves the first two by running the same 120 frames with
and without sound and comparing the tick hash, object high-water mark and
string-table size. The ruling is in `docs/decisions.md` ▸ Audio.

## Layers

    game code ── world_audio_* (game/world_api.h) ──▶ event record (shell/main.cpp)
                                                          │ drained per frame
                                                          ▼
                         shell/bliss_audio.js — ONE copy, both shells (editor.html, game.html)

The browser half used to be two copies that drifted: the editor's never learned
the fades, the voice queue, or that a context which starts running by itself
(Edge, headless) must re-ask for the scene's loops — so a scene's music played
in the game and was silent in the editor's Play (the `e2e_audio` failure). A
shell now supplies only `window.BLISS_AUDIO_HOOKS = { bases, manifest, ready,
held }` (all optional: the URL prefixes to fetch from, best first; the clip →
extension index when known; a promise for that index; whether the sim is held).

WebAudio graph:

    voice ─▶ [PannerNode] ─▶ voice gain ─▶ room gate ─▶ bus mix gain ─▶ bus duck gain ─▶ master

Browsers start an AudioContext only after a gesture. Requests before then are
dropped, except a loop (re-asked on any road to a running context) and a voice
line (the newest waits).

## Buses

| AudioSource `bus` | name | mixer index (`BUS_*`) | default mix |
|---|---|---|---|
| — | master | 0 `BUS_MASTER` | 0.9 |
| 0 | sfx | 2 `BUS_SFX` | 1.0 |
| 1000 | music | 1 `BUS_MUSIC` | 0.55 |
| 2000 | ui | 4 `BUS_UI` | 1.0 |
| 3000 | voice (a queue; pauses with the held sim) | 3 `BUS_VOICE` | 1.0 |
| 4000 | **ambience** (room tones, beds) | 5 `BUS_AMBIENCE` | 1.0 |

`world_audio_play_clip`'s `bus` uses the AudioSource numbering without the milli
(0 sfx, 1 music, 2 ui, 3 voice, 4 ambience); the mixer calls use `BUS_*`.

Two gains per bus, deliberately apart:

* **The player's mix** — `world_audio_set_bus_volume(bus, v, ramp_ms)` (0..2, 1 =
  as authored; read with `world_audio_bus_volume`): the sound-settings value,
  saved per page in the browser, ramped so a slider never zips.
* **The game's duck** — `world_audio_duck_bus(bus, gain, ramp_ms)`: a stinger
  pulls the music down and lets it back up. Multiplies with the mix, never saved,
  never touches the slider.

The one shared mute is `world_audio_muted()` / `world_audio_set_muted(on)`: the
engine holds the flag, the shell applies it to the master gain and remembers it
per page.

## AudioSource

Capacity 512. `play_on_start` sources start when the scene starts in a game (or the
editor's Play), never while the editor only has the scene open for authoring.

| field | default | meaning |
|---|---|---|
| `clip` | "" | the clip's name (no extension) |
| `volume` | 1000 | milli, 0..1000 |
| `pitch` | 1000 | milli, 250..4000 |
| `loop` | 0 | 0/1000 |
| `bus` | 0 | 0 sfx, 1000 music, 2000 ui, 3000 voice, 4000 ambience |
| `play_on_start` | 0 | 0/1000 |
| `loop_start`, `loop_end` (ms) | 0, 0 | **loop points**: a loop plays from 0 then repeats [start, end] — an intro, then the loop. 0 = the clip's end |
| `spatial` | 1000 | positioned at its object, heard against the listener's position **and facing** (a PannerNode). Music and ui are never positioned |
| `ref_distance`, `max_distance` | 1000, 100000000 | milli metres (1 m and 100 km): the inverse distance model's reference and cap |
| `rolloff` | 0 | milli, 0..10000. **0 = no falloff**, so a scene authored before falloff existed is as loud as it was. 1000 = natural |

The fields from `loop_start` on were appended; a `.bsb` written before them loads
with the defaults.

A positioned voice follows its object every frame. The **AudioListener** (the
first enabled one; field `enabled`) gives the ears their position and facing;
with none they sit at the origin facing −Z.

## Calls (game/world_api.h)

| call | |
|---|---|
| `world_audio_play / stop(e)`, `world_audio_play_fade / stop_fade(e, fade_ms)` | start or end the object's AudioSource; with a fade, play rises from silence and stop falls to it, then ends the voice |
| `world_audio_playing(e)` | does the engine believe this source has a live voice (play asked, no stop) |
| `world_audio_set_volume(e, milli, ramp_ms)` | **live volume**: a PLAYING voice's gain, ramped; remembered as the source's volume (a replay starts at it); the authored field is untouched |
| `world_audio_play_clip(clip, bus, x, y, z, vol, pitch, ref, max, rolloff)` | **fire-and-forget**: a named clip at a point (milli units), no object behind it. Defaults: vol and pitch 1000, ref 1000 (1 m), max 50000 (50 m), rolloff 1000 (natural). Allocates nothing in the sim — the name rides in the event's own slot, never the string table (a table index lives in hashed state; one peer's footstep would desync a session). Safe from a tick, a frame hook or a peer-local effect. A variant pick (`step_03` of `_01.._08`) uses a PRESENTATION random source |
| `world_audio_play_clip_2d(clip, bus, vol, pitch)` | the same, unpositioned |
| `world_audio_loop_clip(clip, bus, x, y, z, vol, pitch, ref, max, rolloff, fade_ms)` -> handle | a **looping clip with a handle**: the same arguments, plus a fade in, and it loops until stopped. Returns a handle > 0, or 0 when refused (no name, a name of 64 bytes or more, or 64 loops already sounding). Allocates nothing in the sim; the handle is a presentation counter. Unlike a one-shot it is state: queued while a peer catches up, asked for again when the autoplay gate opens (`bliss_audio_replay_loops`; the shell never starts one twice), and started behind the room gate in a dormant room rather than dropped. Every handle dies when the world is rebuilt (`scene_new`; the game hears `game_on_scene_new`) |
| `world_audio_loop_clip_2d(clip, bus, vol, pitch, fade_ms)` -> handle | the same, unpositioned |
| `world_audio_stop_clip(handle, fade_ms)` | stop it, falling to silence over fade_ms; stopped at once as far as anyone asks. A dead handle does nothing |
| `world_audio_move_clip(handle, x, y, z)` | carry a positioned loop: the voice follows, and so does the room it is heard in. Unchanged positions queue nothing; an unpositioned loop ignores it |
| `world_audio_set_clip_volume(handle, milli, ramp_ms)` | its live volume, ramped (a replay starts at it) |
| `world_audio_clip_playing(handle)` | asked, not stopped, world not rebuilt |
| `world_audio_shot_2d(clip, bus, vol, fade_ms)` -> handle | **one long sound held by its handle**: played once, unpositioned (a narration, a recording). It waits for its clip (fetched when asked for, never prewarmed) and for the autoplay gate; its decoded sound is its own, outside the clip cache, and is dropped as it ends. On the voice bus it does not join the queue. 0 when refused (no name, a name of 64 bytes or more, 8 held, a peer replaying the past) |
| `world_audio_shot_pause(handle, on, fade_ms, from_ms)` | silence, keeping its place; off, on again from there or from `from_ms` |
| `world_audio_shot_stop(handle, fade_ms)` | end it |
| `world_audio_shot_state(handle)`, `world_audio_shot_ms(handle)` | `SHOT_DEAD` (ended or stopped), `WAITING`, `SOUNDING`, `PAUSED`, `FAILED` (no clip, or no audio here); how far into the clip it is. The shell says so each frame (`bliss_audio_shot_note`) |
| `world_audio_play_group(entities, n, fade_ms)` | a **start group**: every source waits for every clip to decode, then all start at one context time — stems that must not drift. Returns how many it started |
| `world_audio_duck_bus(bus, gain, ramp_ms)` | the game's duck (above) |
| `world_audio_set_bus_volume(bus, v, ramp_ms)`, `world_audio_bus_volume(bus)` | the player's mix (above) |
| `world_audio_muted()`, `world_audio_set_muted(on)` | the shared mute |

JS mirrors for the shells, a console and the suites: `bliss_audio_play_clip`,
`_play_clip_2d`, `_loop_clip`, `_loop_clip_2d`, `_stop_clip`, `_move_clip`, `_set_clip_volume`,
`_clip_loop_count`, `_shot_2d`, `_shot_pause`, `_shot_stop`, `_shot_state`, `_shot_ms`, `_set_volume`, `_duck_bus`, `_play_group` (+ `_group_buffer`),
`_set_bus_volume`, `_ears`, `_entity_pos`.

Event record (stride exported by `bliss_audio_event_stride()`, 19 floats; fields
only ever appended; at most 128 events a frame):
`0 entity 1 clip 2 vol 3 pitch 4 bus 5 loop 6 x 7 z 8 op 9 fade 10 y
11 loop_start 12 loop_end 13 group 14 spatial 15 ref 16 max 17 rolloff
18 region`; ops 0 play, 1 stop, 2 volume, 3 clip (name: `bliss_audio_event_name(k)`),
4 duck, 5 move, 6 shot (named, key -1 - handle in 0), 7 pause, 8 resume (from field 11 seconds, -1 where it was). Times in the record are seconds. Field 18 (record v4, rooms) is the room
the sound is in (-1 none). A clip with loop set and entity <= -2 is a looping clip
with a handle, filed by the shell under that key (-1 - handle): a stop, a volume or
a move (op 5: x y z in 6/10/7, room in 18) naming the key reaches that voice alone.

## Rooms: who hears what, and the room's reverb

Rooms are separate places joined by portal doors (`docs/portals.md`). Each voice has a **room gate**
after its voice gain: heard only while its room is awake and, when the listener is in a room, only
in the listener's room (a co-op peer's awake room is somewhere else). A one-shot asked for in a
dormant room is dropped by the engine. The **AudioReverb** component is a room's (or a zone's)
reverb, an authored impulse response or a generated one; the shell crossfades two convolver slots
when the listener's zone changes, and the gates ramp with it. Graph:

    voice ─▶ … voice gain ─▶ room gate ─▶ bus mix ─▶ bus duck ─▶ master
    sfx, voice (+ ambience × ambience_send) duck ─▶ reverb in ─▶ slot A | slot B ─▶ master

AudioReverb's fields, how its zone is picked and how the gates ramp are in
`docs/portals.md` ▸ Room acoustics.

## Catch-up is silent

A late joiner or a resynced member catches up by running up to 48 ticks a frame
(`docs/networking.md` ▸ Drop-in sessions). The one-shots those ticks ask for are the
past — forty footsteps at once, and past the 128-event queue. So while a peer is
**replaying**, a one-shot asked from inside a tick (a non-looping AudioSource,
`world_audio_play_clip`) is not queued; loops are (the music must be on when the
replay ends), and stops, volumes and ducks always pass. Replaying is set by a
join or resync package, a frame that starts behind, or a frame that runs extra
catch-up ticks, and cleared by the first frame that runs none.
`bliss_audio_replay_skipped()` counts what was dropped; `bliss_smoke` ▸ drop-in
proves no catch-up tick queues one.

## Clips: formats, where they live, how a page finds them

* **Formats:** `.ogg` (Vorbis or Opus), `.wav`, `.mp3` — anything
  `decodeAudioData` takes. Ship `.ogg`.
* **Ownership is by name:** a project's `hall.ogg` replaces the library's
  `hall.wav`. Two formats of one name in one place: the smaller ships.
* **Publishing** (`tools/publish_project.js`, `serve.py`): every format is staged
  (a `.wav`-only stage once published a silent game), and the published index
  carries `audio: { name: file }`.
* **The page fetches exactly the indexed file**, from its tiers in order:
  embedded pack → the project's own clips → the shared library. No 404 per clip;
  a load waits for the index if it is still arriving. Without an index, `.ogg`
  is tried first, then `.wav`, then `.mp3`.
* **The editor hears the project's own clips** through
  `GET /api/project_audio/<project>/<file>` (falls back to the shared library)
  and `GET /api/audio_index?project=<p>`.
* **Single-file builds** (`tools/build_game.py`): with `project.json`
  `audio_boot: [names]`, only those clips are embedded; the rest are written
  beside the page (`<out>/audio/`) and fetched on first play (the page carries
  their index, `BLISS_AUDIO_FILES`). Without `audio_boot` every clip is embedded
  (a page that must open from disk with no server).

### Fetching: one bounded queue

Every clip fetch goes through the clip queue in `shell/bliss_audio.js`: at most 6 in flight
(fixed, not a project setting), the most urgent first. A level's boot used to ask for every
room's music layers and ambience beds at once, 96 requests in flight for a real multi-room
project. Order:

| priority | |
|---|---|
| 0 | what a play request or a group start asks for, and what plays on start in a room that is drawn |
| 1 | the rest of the drawn rooms' clips |
| 2 | everything else the scene names (sleeping rooms) |

"Drawn" is the engine's prediction of the region boundary's rule
(`bliss_render_predicted_drawn`, shared with texture streaming: `docs/lighting.md` ▸ Texture
streaming), since a scene is prewarmed before its first tick has decided which rooms are awake.
A clip already queued moves up when something asks for it sooner.

- **One slot per clip.** The extension guess (`.ogg`, `.wav`, `.mp3` at each base) runs inside
  that one slot.
- **Retries.** A refused, dropped or overloaded request (no status, 408, 429, 5xx) is retried
  with backoff, up to 5 times. A clip that still fails is named in a warning. A clip with no
  file at all, where every URL is a 404, stays silent, as before.
- `audioFetchStats()` reports the queue. Embedded clips (a built page) skip it.

`tests/e2e_texture_streaming.js` gives each of 10 rooms 4 music layers and 4 seasonal beds:

- **Before:** 80 clip requests in flight at once, the first room in the file first.
- **After:** at most 6 in flight, the awake room's layers and spring bed first.

## Not verified: Safari (G12)

Only Chromium-engine browsers (Edge) are tested. Safari has historically not
decoded **Ogg Vorbis** in `decodeAudioData`. Before shipping to Safari: open a
built page there and check `AUDIO.clips` for nulls. If they fail, re-encode the
same masters as **Opus in Ogg** (Safari 17+) or **AAC (.m4a)** — the shells take
any bytes `decodeAudioData` takes, and a name given in two formats ships the
smaller, so adding a second format needs no engine change. (`.m4a` would need
adding to the extension lists in `bliss_audio.js`, `serve.py` and
`publish_project.js`.)

## Verification

* `bliss_smoke` ▸ audio: one-shots from inside every tick allocate nothing and
  leave the tick hash alone; each op's record exact; the ambience bus, loop
  points, falloff and live volume carried; a replay starts at the live volume.
  Looping clips: started, carried, turned down, re-asked and stopped by handle,
  started and stopped from inside every tick of the same hash-checked run, capped
  at 64, forgotten with the world.
* `tests/e2e_audio.js` (editor): the scene's own music on Play, three cycles,
  mute keeps the track's place — failing on Edge before the shells shared one copy.
* `tests/e2e_audio_gaps.js`: G1–G11 (the audio gaps closed in 2026-11) in the
  editor, the published player shell and a built page with a boot set; G13, a
  looping clip with a handle (one voice through a re-ask, carried, ramped, stopped).
* Room gates and reverb: `docs/portals.md` ▸ Verification.

## Streamed clips

A decoded clip is float PCM, about 384 KB a second in stereo at 48 kHz. A 64 s music stem is about 23 MB, and a room's stems and beds come to 170–275 MB.

Long clips therefore STREAM (2026-12-08):
- The clip cache keeps the clip's Ogg Vorbis bytes and its first second decoded (the head).
- A playing voice decodes the rest with WebCodecs (`AudioDecoder`), about 3 s ahead of the context clock.
- Each piece is resampled to the context's rate by one continuous windowed-sinc resampler. It is then placed as a short `AudioBuffer` at an exact context time, right after the previous piece.

What stays the same:
- A start costs what a decoded clip's did, because the head is already there.
- A start group's members still start at one context time and stay in step.
- Loop points hold: the decoder starts over and drops what comes before `loopStart`.

At the clip's own rate, the result is the same as a whole decode to the bit, including every join and loop wrap (`tools/diag/stream_probe.js` in the game repository). At 48 kHz it differs only by the resampler: about 1e-6 RMS.

Which clips stream is set by `project.json` `audio_stream` (see `docs/project-json.md`). By default it is every Ogg Vorbis clip of 200 KB or more. A clip WebCodecs refuses is decoded whole, and `AUDIO.streamStats.fallback` counts it. An impulse response is never streamed (a convolver needs the whole buffer).

`AUDIO.streamStats` counts clips, voices, pieces, `underruns` (a piece placed after its time) and the head decode times.

