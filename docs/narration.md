# The narration

Flett's narration: 258 recorded lines, 178 minutes, spoken at moments in the house. One full run can bring 245 of them; 11 lines have a second version, heard on the next run instead, and New Game Plus has two of its own.

## Where things are

| What | Where |
|---|---|
| When a line may speak: the places, the events, the gates, the timing | `project/data/voice_rules.json`, by hand |
| The lines: clip, length, timed captions; the works that bring them | `project/data/voice_lines.json`, generated |
| The clips | `project/assets/audio/vo_flett_*.ogg` (Ogg Opus, mono, 32 kbps, -20 LUFS; 41 MB) |
| The encoder and caption timer | `audio/tools/voice_lines.py` |
| The rules themselves, engine-free | `src/logic/narration.h`, `.cpp` |
| What happens in the house, the switch, the key | `src/mm_voice.cpp` |
| One long sound held by a handle (the engine's) | `world_audio_shot_2d`, `bliss/docs/audio.md` |

## When it speaks

- **A book:** a volume of one of 87 works is closed after at least 3 s of reading. It brings the work's next line.
- **Shelving:** after ten minutes without a line, putting one of those volumes in its place brings its next line too, read or not.
- **A place:** the keeper stands by it for a couple of seconds, once an arrival. An arrival is new after a minute away, and a game begun beside a place has not come to it yet. Second lines need a later visit.
- **Entering a room** (a place with `"entrance": true` and no `near`): by any door, wherever the keeper walks next. It comes 2 to 4 s after the journey's fade and the message that came with the room. A game continued in the room brings it too, if none of its lines has been heard; so does the next time in, if the keeper left before its turn. Every room has one but the Vestibule, where the letter's line is that speech, the keeper's own wing, and the Loop Stack and the Returns, which have no line for it yet.
- **A place in a room that has spoken** waits `timing.spot_gap_ms` (three minutes) after the room's speech, and then for the next arrival there. It never queues behind it.
- **An event:** the letter of appointment is set down, a night is slept in the keeper's bed, an ending is tried, or New Game Plus finishes its first room.

A triggered line plays at once, unless something holds it back. **Never** while the keeper is reading, in a menu, at a puzzle (and 12 s after), or under a curse.

**One voice at a time.** A line triggered while another sounds, or is held, waits for the whole of it and follows 8 s after its end. Waiting lines keep the order of their triggers, and the same line never waits twice. Up to four may wait; an ending always finds room. A line that finds none stays unheard and can come again. So does a place's line when the keeper leaves its room before its turn. A line is heard once a run, and one that only waited has not been heard.

Volumes of one set closed quickly bring their lines one after another: three take about two to two and three-quarter minutes.

**The letter:** nothing else speaks while a new game's keeper still holds it.

**The Turning:** when an ending turns the house, a line already begun is finished, lines that only waited are let go, and the ending's follows. The dark lasts until it has been said: up to 130 s at the most, and it gives up at four minutes.

**Silent on purpose:** the keeper's own wing, and for three minutes after the strongest evidence is read (`quiet_books`).

**Act IV's works** say nothing until their own Stack has been entered, wherever their volumes turn up.

**A line the keeper interrupts** (a book opened, a menu) is held, and goes on from the phrase it was in. Held for over two minutes, it is let go: it counts as heard if more than half of it was, and else may come again. A place's line held, or not yet begun aloud (its clip still coming), when the keeper is already in another room stops there, on the same terms, and is not taken up in the wrong room. A place's line once begun aloud plays to its end as the keeper walks on, even if its sound stalls for a moment.

**Second versions:** a run plays the first version of every pair, or the second of every pair. The browser remembers which the last run played, because a new game has no save to ask.

## Easy to change

In `voice_rules.json`:

| To | Change |
|---|---|
| Stop shelving from bringing lines | `shelving_after_quiet`: false |
| Start with the narration off | `on_by_default`: false |
| Let the Turning cut an ending's line short | `turning_waits`: false |
| Change the pause between two lines, or the ten quiet minutes | `timing.follow_ms`, `timing.quiet_ms` (ms) |
| Let more lines wait, or fewer | `queue` |
| Move a place | its `near` (object names in the scene) and `radius_mm` |

The music and the rooms go down under a line by `mix_states.narration` in `audio_cues.json`.

## For the player

Settings has **Narration** (on or off) and **Voice** (its level). **Backspace** stops the line, or View on a pad once no message is up. The captions follow the **Captions** setting, on by default. The switch and the level are kept in the browser.

## The save

`PlayerState.voice_heard` holds the ids heard this run, hashed, so lines may be added or reordered. `voice_version` holds which versions the run plays. Both came with save version 5; an older save has heard nothing. In co-op Flett speaks to the whole house (`docs/multiplayer.md`): each page watches its own keeper as alone, and a line one page begins it tells the others (`OP_HEARD` with `b` = `HEARD_SAY`, applied at a tick), which say it at once unless a line already sounds there. Such a line is not stopped for being in another room, and only its sayer marks it heard. What the house has heard is the host's body's record (alone, the keeper's own), so the save is unchanged and older saves load as before.

## A line recorded again

    python audio/tools/voice_lines.py --src <the recording folder>

It encodes only what changed, times the captions again, and fails if a line is reached by no rule or by two, or if a trigger is new to it. `--check` tests the data without the recordings.

## Tests

- `mm_tests` (`tests/test_narration.cpp`): the queue, triggers and pauses and endings in any order, the gates, the versions, the switch, the key, the endings; and that the scene has every object the rules name.
- `MM_SLICE_VOICE_ONLY=1 mm_slice` (`tests/slice_voice.inc`): the same in the house, with what a save keeps and older saves. About a minute.
- `node tests/e2e_narration.js`: in Edge: the sound, the captions, the journal over it, the key, Settings, two lines following each other.
