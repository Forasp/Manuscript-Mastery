// AUDIO RULES (docs/audio-events.md, docs/audio-coverage.md): the bookkeeping behind the game's
// sound player, kept apart from the engine calls so mm_tests can check it. Presentation only:
// nothing here is read by the simulation, and time is the frame's own clock (ms since start).
//
//   * AudioCooldowns   an event with cooldown_ms does not replay within it
//   * AudioMix         the mixer buses' duck: timed ducks (a stinger) and held states (the reading
//                      panel, the pause card) together, the lower gain winning
//   * AudioLoops       the attached loops that are running, matched by (event, entity) for a stop
//   * stems            which of a room's four layers sound at a restoration, and how fast a room's
//                      music leaves (faster across a change of key)
#pragma once
#include <cstdint>

namespace mm {

struct AudioCues;
struct AudioRoomDef;

struct AudioCooldowns {
    static constexpr int CAP = 64;
    uint32_t hash[CAP] = {};
    int64_t at[CAP] = {};
    int n = 0;
    // True (and remembered) when the event may play now; false inside its cooldown.
    bool allow(uint32_t event, int32_t cooldown_ms, int64_t now_ms);
};

struct AudioMixChange { int bus; int gain_milli; int ramp_ms; };

struct AudioMix {
    static constexpr int BUSES = 6, STATES = 8;
    // a timed duck per bus (the lowest one running wins; it ends when its hold runs out)
    int timed_gain[BUSES] = { 1000, 1000, 1000, 1000, 1000, 1000 };
    float timed_left_ms[BUSES] = {};
    int timed_ramp[BUSES] = {}, timed_release[BUSES] = {};
    // the held states that are on (their gains, copied in when they come on)
    uint32_t state[STATES] = {};
    int16_t state_gain[STATES][BUSES] = {};
    int32_t state_ramp[STATES] = {}, state_release[STATES] = {};
    int nstate = 0;
    int applied[BUSES] = { 1000, 1000, 1000, 1000, 1000, 1000 };   // what the engine was last told
    int next_ramp[BUSES] = {};                                       // how the next change ramps

    void duck(int bus, int gain_milli, int ramp_ms, int hold_ms, int release_ms);
    // On / off by name hash, its gains from the cues; false for a state the data does not have.
    bool set_state(const AudioCues& cues, uint32_t name, bool on);
    bool state_on(uint32_t name) const;
    int target(int bus) const;            // the gain the bus should be at now
    // Advance the timed ducks by dt_ms; write each bus whose gain changes (at most BUSES).
    int update(float dt_ms, AudioMixChange* out);
};

struct AudioLoop {
    uint32_t event = 0;
    int entity = -1;          // the thing it is attached to (-1: none)
    int source = -1;          // an authored AudioSource ("Loop: <event id>"), or -1
    int handle = 0;           // else a looping clip (world_audio_loop_clip): the engine's handle
};

struct AudioLoops {
    static constexpr int CAP = 32;
    AudioLoop loop[CAP];
    int n = 0;
    // A loop of `event` on `entity`; nullptr if it is already running (or the table is full).
    AudioLoop* start(uint32_t event, int entity);
    // Stop the loops of `event` on `entity` (any entity when -1): they are copied to `out` and removed.
    int stop(uint32_t event, int entity, AudioLoop* out, int cap);
};

// A room's layer k sounds at restoration r when r has reached its threshold.
inline bool stem_unlocked(int restoration, int threshold) { return restoration >= threshold; }
// How fast a room's music leaves, entering another: faster when the key changes (two keys never
// sound together at full); a key 0 (unknown, or a room with no music) counts as no change.
int stems_leave_fade_ms(const AudioCues& cues, const AudioRoomDef* from, const AudioRoomDef* to);

// WHICH SEASONS' ROOM TONES ARE WANTED (decoded, not dormant): the clock's season, and on a season's last day the
// next one's too, so a change -- at dawn, or by a jump to the next dawn when a room is restored -- crossfades into a
// tone already decoded rather than one fetched a moment late. (A tone still fading out is wanted while it plays:
// the engine's rule, not this one's.)
bool tone_season_wanted(int season_now, int day_of_season, int days_per_season, int s);

} // namespace mm
