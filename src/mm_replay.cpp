// REPLAY FILES (GDD §4.13): a run is a pure function of its scene and its command stream (the seed
// comes in as OP_NEW_RUN, NG+'s carry as OP_CARRY), so a replay is that stream, written down.
//
// RECORDING. A run's scene load (request_run in mm_player.cpp arms it) starts a recording: every
// game command that EXECUTES, with the index of its tick counted from the scene load (the command
// phase of local tick k runs before the motion of tick k). A quick load ends it (the world it
// records is gone), and so does a drop-in session (other peers' commands are not this run's).
// Every 10 s of sim, and once at the run's end, a CHECKPOINT keeps the world's state hash. When the
// run finishes the file is written to "mm/replay.mmr" (the frame does it: files are presentation).
//
// PLAYBACK. The recorded scene is loaded and each command is put back into the tick it ran in, at
// the start of the game's motion pass: the first game code after the engine's command phase, so a
// command lands exactly where it did. Live commands are dropped while it plays (the player watches;
// the camera follows the body). Each checkpoint is compared as it passes: the replay is verified to
// its end, or it says the tick where it parted from the recording and stops.
//
// The engine's state hash mixes in the absolute tick, which a scene load does not reset, so a
// checkpoint keeps the hash with that last step undone (h * P^-1 ^ tick, FNV's prime being odd).
//
// File: "MMR1", version, sim Hz, scene id[96], entry count, checkpoint count; entries {k, op, e, a,
// b, c, d} as 7 x i32; checkpoints {k, pad, hash lo, hash hi}.
#include "mm_world.h"
#include "mm_view.h"
#include "logic/knowledge.h"

#include "../bliss/game/game_registry.h"
#include "../bliss/game/world_api.h"

#include <cstdio>
#include <cstring>
#include <vector>

extern "C" {
unsigned bliss_state_hash_lo();
unsigned bliss_state_hash_hi();
}

namespace mm {

namespace {

struct Entry { i32 k, op, e, a, b, c, d; };
struct Check { i32 k, pad; u32 lo, hi; };
struct Header { char magic[4]; i32 version, hz; char scene[96]; i32 entries, checks; };

std::vector<Entry> g_rec, g_play;
std::vector<Check> g_rec_checks, g_play_checks;
char g_rec_scene[96] = "", g_play_scene[96] = "";
bool g_rec_armed = false, g_recording = false, g_rec_ended = false, g_rec_saved = false;
bool g_play_armed = false, g_playing = false, g_injecting = false;
size_t g_play_i = 0, g_play_c = 0;
i32 g_k = 0;                      // ticks since the scene loaded (motion passes begun)
std::vector<unsigned char> g_buf;

constexpr u64 FNV_P = 1099511628211ULL;
constexpr u64 inverse_odd(u64 a) { u64 x = a; for (int i = 0; i < 6; ++i) x *= 2 - a * x; return x; }
constexpr u64 FNV_P_INV = inverse_odd(FNV_P);
static_assert(FNV_P * FNV_P_INV == 1, "FNV prime inverse");

// the state hash at the end of the engine tick before this one, the tick taken back out
u64 untick_hash(unsigned long long tick) {
    const u64 h = (u64(bliss_state_hash_hi()) << 32) | bliss_state_hash_lo();
    return (h * FNV_P_INV) ^ u64(tick - 1);
}

int hz() { return game::world_sim_hz() > 0 ? game::world_sim_hz() : 30; }

void say_time(i32 k, char* out, int cap) { run_time_format(k, hz(), out, cap); }

void stop_playing(const char* why) {
    if (!g_playing && !g_play_armed) return;
    g_playing = g_play_armed = false;
    if (why && *why) message(MSG_INFO, "%s", why);
}

} // namespace

// ---- recording ------------------------------------------------------------------------------
void replay_arm_record() { g_rec_armed = true; }
void replay_stop_recording() { g_rec_armed = false; g_recording = false; }

// The game's command hook asks first: false drops the command (a live one while a replay plays).
bool replay_on_cmd(int op, int e, int a, int b, int c, int d) {
    if (g_playing && !g_injecting) return false;
    if (g_recording && !g_injecting) {
        if (game::world_net_active()) { g_recording = false; return true; }   // a session: not this run's stream
        g_rec.push_back(Entry{ g_k, op, e, a, b, c, d });
    }
    return true;
}

// A scene finished loading: a run's recording starts, or an armed replay begins.
void replay_scene_loaded() {
    g_k = 0;
    if (g_play_armed) {
        g_play_armed = false;
        g_playing = true;
        g_play_i = g_play_c = 0;
        g_recording = g_rec_armed = false;
        message(MSG_INFO, "Replay: watching the run (%d commands).", int(g_play.size()));
        return;
    }
    g_playing = false;
    g_recording = g_rec_armed && !game::world_net_active();
    g_rec_armed = false;
    if (g_recording) {
        g_rec.clear();
        g_rec_checks.clear();
        g_rec_ended = g_rec_saved = false;
        std::snprintf(g_rec_scene, sizeof(g_rec_scene), "%s", game::world_scene_id(0));
    }
}

// The start of the game's motion pass: this tick's recorded commands go back in, then the count moves on.
void replay_motion() {
    const i32 k = g_k++;
    if (!g_playing) return;
    g_injecting = true;
    while (g_play_i < g_play.size() && g_play[g_play_i].k <= k) {
        const Entry& en = g_play[g_play_i++];
        if (en.k == k) game::game_dispatch_cmd_hook(en.op, en.e, en.a, en.b, en.c, en.d, 0, 0, 1000);
    }
    g_injecting = false;
}

// The end of the game's sim pass: checkpoints (the state at the end of the previous tick).
void replay_tick_end(unsigned long long tick) {
    const i32 j = g_k - 1;                          // this tick's index; the hash is of tick j - 1
    if (j < 1) return;
    if (g_recording) {
        const LibraryState* lib = library();
        const bool end_now = g_rec_ended;           // the tick after the run ended: its state is hashed now
        if (j % (hz() * 10) == 0 || end_now) {
            const u64 h = untick_hash(tick);
            g_rec_checks.push_back(Check{ j, 0, u32(h), u32(h >> 32) });
        }
        if (end_now) g_recording = false;           // the run is over: the frame writes the file
        if (lib && lib->run_end && !g_rec_ended) g_rec_ended = true;
    }
    if (g_playing) {
        while (g_play_c < g_play_checks.size() && g_play_checks[g_play_c].k < j) ++g_play_c;
        if (g_play_c < g_play_checks.size() && g_play_checks[g_play_c].k == j) {
            const Check& ck = g_play_checks[g_play_c++];
            const u64 h = untick_hash(tick);
            if (u32(h) != ck.lo || u32(h >> 32) != ck.hi) {
                char t[32];
                say_time(j, t, sizeof(t));
                char why[96];
                std::snprintf(why, sizeof(why), "Replay: it parted from the recording by %s.", t);
                stop_playing(why);
                return;
            }
        }
        if (g_play_i >= g_play.size() && g_play_c >= g_play_checks.size()) {
            char t[32];
            say_time(j, t, sizeof(t));
            char why[96];
            std::snprintf(why, sizeof(why), "Replay: verified to the end (%s). The keys are yours.", t);
            stop_playing(why);
        }
    }
}

// ---- files ----------------------------------------------------------------------------------
bool replay_save(const char* path) {
    if (g_rec.empty() && g_rec_checks.empty()) return false;
    Header hd{};
    std::memcpy(hd.magic, "MMR1", 4);
    hd.version = 1;
    hd.hz = hz();
    std::snprintf(hd.scene, sizeof(hd.scene), "%s", g_rec_scene);
    hd.entries = i32(g_rec.size());
    hd.checks = i32(g_rec_checks.size());
    g_buf.resize(sizeof(Header) + g_rec.size() * sizeof(Entry) + g_rec_checks.size() * sizeof(Check));
    unsigned char* w = g_buf.data();
    std::memcpy(w, &hd, sizeof(hd)); w += sizeof(hd);
    if (!g_rec.empty()) { std::memcpy(w, g_rec.data(), g_rec.size() * sizeof(Entry)); w += g_rec.size() * sizeof(Entry); }
    if (!g_rec_checks.empty()) std::memcpy(w, g_rec_checks.data(), g_rec_checks.size() * sizeof(Check));
    game::world_file_write(path, g_buf.data(), int(g_buf.size()));
    game::world_persist_flush();
    return true;
}

bool replay_play(const char* path, bool load) {
    if (game::world_net_active()) { message(MSG_WARN, "A replay plays alone, not in a session."); return false; }
    const int n = game::world_file_size(path);
    if (n < int(sizeof(Header))) { message(MSG_WARN, "No replay yet: finish a run and it is kept."); return false; }
    g_buf.resize(size_t(n));
    game::world_file_read(path, g_buf.data(), n);
    Header hd;
    std::memcpy(&hd, g_buf.data(), sizeof(hd));
    const size_t need = sizeof(Header) + size_t(hd.entries) * sizeof(Entry) + size_t(hd.checks) * sizeof(Check);
    if (std::memcmp(hd.magic, "MMR1", 4) || hd.version != 1 || hd.entries < 0 || hd.checks < 0 || need != size_t(n)) {
        message(MSG_WARN, "That replay cannot be read.");
        return false;
    }
    if (hd.hz != hz()) { message(MSG_WARN, "That replay ran at %d Hz; this game runs at %d.", int(hd.hz), hz()); return false; }
    g_play.resize(size_t(hd.entries));
    g_play_checks.resize(size_t(hd.checks));
    const unsigned char* r = g_buf.data() + sizeof(Header);
    if (hd.entries) std::memcpy(g_play.data(), r, g_play.size() * sizeof(Entry));
    r += g_play.size() * sizeof(Entry);
    if (hd.checks) std::memcpy(g_play_checks.data(), r, g_play_checks.size() * sizeof(Check));
    std::memcpy(g_play_scene, hd.scene, sizeof(g_play_scene));
    g_play_scene[sizeof(g_play_scene) - 1] = 0;
    g_play_armed = true;
    g_recording = g_rec_armed = false;
    if (load) game::world_scene_go(g_play_scene);
    return true;
}

bool replay_playing() { return g_playing; }
bool replay_recording() { return g_recording; }
int replay_recorded() { return int(g_rec.size()); }
int replay_checkpoints() { return int(g_rec_checks.size()); }

// Each frame (presentation): a finished run's recording goes to its file, once.
void replay_frame() {
    if (g_rec_ended && !g_recording && !g_rec_saved) {
        g_rec_saved = true;
        if (replay_save("mm/replay.mmr")) message(MSG_INFO, "The run's replay is kept (K plays it).");
    }
}

} // namespace mm
