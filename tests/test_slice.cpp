// THE VERTICAL SLICE, HEADLESS (PLAN §8 M4): the authored slice scene (project/scenes/slice.bsb,
// made through the op protocol by tools/author_slice.py from art's kit and writing's rooms 1-3 at
// the ruled scale) loaded into a native build of the engine with the game compiled in, under the
// project's own settings (30 Hz, the caps, the ADVANCED physics model), and PLAYED through game
// commands:
//
//   the three rooms as separate, distant places and their locks; PORTAL doors (locked, then
//   through, and back); DORMANT rooms (only the occupied one is active); every slice book a RIGID
//   BODY with a home that takes it, frozen when shelved, a body again when taken and dropped;
//   walls that stop you, the twin stairs walked up to the gallery, the loft ladder; the puzzles of
//   all three tiers in each room; the ledger's materials; restoration to 100 % lighting the
//   rooms; and a save that loads back to the same state and replays to the same hash.
//
//   build/native/mm_slice        exit code = number of failures
#include "no_dialogs.h"     // never a dialog: a failure prints and exits
#include "mm_world.h"
#include "mm_physics.h"
#include "mm_view.h"
#include "mm_teach.h"
#include "logic/slot_rules.h"
#include "logic/calendar.h"
#include "logic/keepers_order.h"

#include <algorithm>
#include "../bliss/game/game_registry.h"
#include "../bliss/game/world_api.h"
#include "../bliss/engine/core/prof.h"   // (the census's tick split: the engine profiler's zones)

#include <cmath>
#include <fstream>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <unordered_map>
#include <cstring>
#include <string>
#include <unordered_set>
#include <functional>
#include <map>
#include <set>
#include <tuple>
#include <vector>
#include <array>
#include <atomic>
#include <chrono>
#include <thread>

extern "C" {
unsigned char* bliss_bsb_buffer();
int bliss_bsb_load_as(int byte_len, const char* id);
int bliss_init();
int bliss_init_config(int persist_mb, int sim_mb, int asset_mb, int frame_mb, int debug_mb);
int bliss_get_cap(const char* name);
double bliss_physics_heap_bytes();
int bliss_physics_stat(int i);
void bliss_set_profiling(int on);
void bliss_set_physics_full_gather(int on);
int bliss_entity_parked(int e);
int bliss_parked_count();
void bliss_set_sim_hz(int hz);
int bliss_sim_hz();
void bliss_set_physics_model(int m);
int bliss_set_cap(const char* name, int value);
int bliss_object_count();
void bliss_frame(double dt_ms);
float* bliss_ui_draw_list();            // (lays the UI out at the viewport now)
int bliss_serialize();
const unsigned char* bliss_serialized();
int bliss_deserialize_now(const unsigned char* data, int len);
unsigned bliss_state_hash_lo();
unsigned bliss_state_hash_hi();
int bliss_snapshot_write();
unsigned char* bliss_snapshot_buffer();
int bliss_snapshot_restore(int byte_len);
unsigned bliss_current_tick();
int bliss_render_region_wanted(int e);
}

using namespace mm;

static int g_fail = 0, g_checks = 0;
// THE SCENE'S CAPS (project.json caps.strings and caps.colliders, per project since engine
// mm/scene-capacity): mm_slice fails when the slice scene uses more than 90 % of either
// project.json's caps (raised 2026-11-28 for art's set dressing and the director's "every room 200+")
// (THE RE-CUT, design ruling 2026-11-28: 1,000+ volumes a room, ~23k: project.json's caps, docs/scale.md)
static constexpr int SCENE_STRINGS = 65536, SCENE_COLLIDERS = 16384, SCENE_OBJECTS = 262144, SCENE_ITEMS = 40960, SCENE_RENDERS = 196608;
// CHECKS BY LINE (2026-12-10: which checks run fewer times in the fast slice, and why): each check counts
// under its own line; at exit, every line that ran is printed with its count (also the harness ticks and the
// verdict sweeps, which run once per 100 ticks)
static int g_line_n[16384];
#define CHECK(c) do { ++g_checks; ++g_line_n[__LINE__ & 16383]; if (!(c)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { ++g_checks; ++g_line_n[__LINE__ & 16383]; long long _a = (long long)(a), _b = (long long)(b); if (_a != _b) { ++g_fail; \
    std::printf("FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, _a, _b); } } while (0)

// FAIL FAST (2026-12-03: round 39's gate failed its quick save, then sat silent for 20 minutes in the next checks):
// each section of main opens with SECTION(label). If a check has failed, the run stops there (MM_SLICE_KEEP_GOING=1 runs on:
// what follows a failure is mostly walked on the state the failure left). A watchdog thread names a section that runs past
// 2 minutes, every 2 minutes, and past MM_SLICE_SECTION_TIMEOUT seconds (default 1800) ends the run with exit 4.
static std::atomic<const char*> g_section{ "start" };
static std::atomic<long long> g_section_t0{ 0 };
static long long slice_now_s() { return (long long)std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static void slice_watchdog_start() {
    const char* t = std::getenv("MM_SLICE_SECTION_TIMEOUT");
    const long long limit = t && *t ? std::atoll(t) : 1800;
    g_section_t0 = slice_now_s();
    std::thread([limit]() {
        long long told = 0;
        for (;;) {
            std::this_thread::sleep_for(std::chrono::seconds(10));
            const long long in = slice_now_s() - g_section_t0.load();
            const char* s = g_section.load();
            if (in >= limit) {
                std::printf("FAIL mm_slice: %lld s in section '%s' (past MM_SLICE_SECTION_TIMEOUT %lld s): stopping; %d checks, %d failed so far\n",
                            in, s, limit, g_checks, g_fail);
                std::fflush(stdout);
                std::_Exit(4);
            }
            if (in >= 120 && in / 120 != told) { told = in / 120; std::printf("mm_slice: still in section '%s', %lld s\n", s, in); std::fflush(stdout); }
            if (in < 120) told = 0;
        }
    }).detach();
}
#define SECTION(label) do { \
    if (g_fail > 0 && !(std::getenv("MM_SLICE_KEEP_GOING") && *std::getenv("MM_SLICE_KEEP_GOING") == '1')) { \
        std::printf("mm_slice: stopping before section '%s': %d of %d checks failed in '%s' (MM_SLICE_KEEP_GOING=1 runs on)\n", \
                    label, g_fail, g_checks, g_section.load()); \
        return g_fail; } \
    if (const char* until_ = std::getenv("MM_SLICE_UNTIL"); until_ && *until_ && std::strncmp(label, until_, std::strlen(until_)) == 0) { \
        std::printf("mm_slice: stopping before section '%s' (MM_SLICE_UNTIL): %d of %d checks failed\n", label, g_fail, g_checks); \
        return g_fail; } \
    std::printf("mm_slice: section '%s' (the last took %lld s)\n", label, slice_now_s() - g_section_t0.load()); \
    g_section = label; g_section_t0 = slice_now_s(); } while (0)

static std::vector<unsigned char> g_bsb;
static bool load_scene() {
    std::memcpy(bliss_bsb_buffer(), g_bsb.data(), g_bsb.size());
    return bliss_bsb_load_as(int(g_bsb.size()), "slice") != 0;
}
static double g_tick_ms = 0; static long long g_tick_n = 0;   // (the time in the engine's frames: shelve_room's profile)
// THE TICK SPLIT (round 41: a tick grew 28 -> 243 ms over the slice; every candidate measured in one run): each
// frame's engine profiler zones (the engine's own and the game's mm.*) and the physics counts, summed until the next census
struct ZoneAcc { double ms = 0; double calls = 0; };
static std::map<std::string, ZoneAcc> g_zone_acc;
static double g_phys_acc[6] = {};                         // live bodies, awake, solver bodies, deferred (settle budget), woken, budget hits
static double g_split_wall = 0; static long long g_split_n = 0;
static long long g_verdict_checked = 0, g_verdict_bad = 0;
static struct CheckLinesAtExit {
    ~CheckLinesAtExit() {
        int lines = 0, once = 0;
        for (int l = 0; l < 16384; ++l) if (g_line_n[l]) { ++lines; if (g_line_n[l] == 1) ++once; }
        std::printf("mm_slice: checks by line: %d lines ran (%d of them once); %lld harness ticks\n", lines, once, g_split_n);
        for (int l = 0; l < 16384; ++l) if (g_line_n[l] > 1) std::printf("  check line %d: %d\n", l, g_line_n[l]);
        std::fflush(stdout);
    }
} g_check_lines_at_exit;
static void verdict_cross_check(const char* when);
static void split_after_frame(double wall_ms) {
    if (!bliss::Profiler::instance().enabled) return;
    bliss::ProfZoneStat z[bliss::Profiler::MAX_ZONES];
    const bliss::u32 nz = bliss::Profiler::instance().snapshot(z, bliss::Profiler::MAX_ZONES);
    for (bliss::u32 i = 0; i < nz; ++i) { ZoneAcc& a = g_zone_acc[z[i].name]; a.ms += z[i].total_ms; a.calls += z[i].calls; }
    static const int ST[6] = { 0, 1, 15, 14, 8, 10 };
    for (int k = 0; k < 6; ++k) g_phys_acc[k] += bliss_physics_stat(ST[k]);
    g_split_wall += wall_ms; ++g_split_n;
    if (g_split_n % 100 == 0) verdict_cross_check("every 100 ticks");
}
static void ticks(int n) {   // tenths of a second
    for (int i = 0; i < n; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        bliss_frame(100.0);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        g_tick_ms += ms; ++g_tick_n;
        split_after_frame(ms);
    }
}
static u64 hash() { return (u64(bliss_state_hash_hi()) << 32) | bliss_state_hash_lo(); }
static void run_to(unsigned t) {
    const double dt = 1000.0 / double(bliss_sim_hz() > 0 ? bliss_sim_hz() : 30);
    for (int guard = 0; bliss_current_tick() < t && guard < 100000; ++guard) bliss_frame(dt);
}
// A CO-OP JOINER (PLAN M5): the host's SNAPSHOT restored into a process whose game caches start empty
// (the scene loaded afresh, nothing started, no tick run) must run on to the same hash as the host.
// Hashed state that indexes a table the process filled in its own order breaks this; the save
// round trip at the end of the test never sees it (it compares two loads with each other).
// per hashed component type: a digest of every instance's state (what differs when a joiner's hash does not agree)
static std::vector<std::vector<u64>> state_digests() {
    auto& comps = game::W_comps();
    std::vector<std::vector<u64>> out(comps.type_count());
    for (u32 t = 0; t < comps.type_count(); ++t) {
        const auto& def = comps.type(t);
        if (!def.sim_hashed) continue;
        for (u32 i = 0, n = comps.instance_count(t); i < n; ++i) {
            const unsigned char* b = static_cast<const unsigned char*>(comps.instance_state(t, i));
            u64 h = 1469598103934665603ull;
            for (u32 k = 0; k < def.state_size; ++k) { h ^= b[k]; h *= 1099511628211ull; }
            out[t].push_back(h);
        }
    }
    return out;
}
static void digests_compare(const std::vector<std::vector<u64>>& a, const std::vector<std::vector<u64>>& b) {
    auto& comps = game::W_comps();
    int shown = 0;
    for (u32 t = 0; t < a.size() && t < b.size(); ++t) {
        if (a[t].size() != b[t].size()) { std::printf("  (diverged: %s count %d vs %d)\n", comps.type(t).name, int(a[t].size()), int(b[t].size())); continue; }
        for (size_t i = 0; i < a[t].size() && shown < 12; ++i)
            if (a[t][i] != b[t][i]) {
                ++shown;
                std::printf("  (diverged: %s instance %d, object %s)\n", comps.type(t).name, int(i), object_name(comps.instance_entity(t, u32(i))));
            }
    }
}

static bool snapshot_agrees(int ahead, const char* when) {
    const int n = bliss_snapshot_write();
    if (n <= 0) { std::printf("  (snapshot %s: write failed; the snapshot buffer, save_kb, is %d KB)\n", when, bliss_get_cap("save_kb")); return false; }
    const std::vector<unsigned char> snap(bliss_snapshot_buffer(), bliss_snapshot_buffer() + n);
    const unsigned t0 = bliss_current_tick();
    run_to(t0 + unsigned(ahead));
    const u64 host = hash();
    const auto host_states = state_digests();
    load_scene();                                            // the joiner's process: caches empty
    std::memcpy(bliss_snapshot_buffer(), snap.data(), snap.size());
    if (!bliss_snapshot_restore(n)) { std::printf("  (snapshot %s: restore refused)\n", when); return false; }
    run_to(t0 + unsigned(ahead));
    if (hash() != host) {
        std::printf("  (snapshot %s: the joiner's hash %016llx at tick %u, the host's %016llx)\n", when,
                    (unsigned long long)hash(), t0 + unsigned(ahead), (unsigned long long)host);
        digests_compare(host_states, state_digests());          // which component differs
    }
    return hash() == host;
}

// NO PRESENTATION WRITES SIM STATE (the lead, 2026-12-20: "[bliss] FATAL DESIGN ERROR: an on_frame callback moved the sim hash" was only
// printed, in GitHub's native log on main; such a write desyncs co-op): the engine latches it, and every run's end fails on it, naming
// the callback when the engine found it (ComponentSystem::frame_hash_culprit)
static void purity_check();
static void purity_check() {
    static bool told = false;
    if (told) return;
    told = true;
    const bool bad = game::W_comps().frame_hash_violation();
    if (bad) std::printf("  (an on_frame callback moved the sim hash: %s)\n", game::W_comps().frame_hash_culprit()[0] ? game::W_comps().frame_hash_culprit() : "which one not found yet");
    CHECK(!bad);
}
static int E(const char* name) {
    int e = find_object(name);
    // THE ROOM IS ITS OWN GROUP (MMRoom on the room's group; no "Room: <title>" marker): "Room: <title>" is the group of that title
    // with an MMRoom (X gives its box's middle)
    if (e < 0 && !std::strncmp(name, "Room: ", 6) && T.room >= 0) {
        auto& comps = game::W_comps();
        for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n && e < 0; ++i)
            if (const int re = comps.instance_entity(u32(T.room), i); !std::strcmp(object_name(re), name + 6)) e = re;
    }
    if (e < 0) std::printf("  (no object \"%s\")\n", name);
    return e;
}
static PlayerState* P(int e) { return state_of<PlayerState>(T.player, e); }
static ItemState* I(int e) { return state_of<ItemState>(T.item, e); }
static SlotState* S(int e) { return state_of<SlotState>(T.slot, e); }
static UseState* U(int e) { return state_of<UseState>(T.use, e); }
static LampState* L(int e) { return state_of<LampState>(T.lamp, e); }
// METRES (the slice is authored in them; the world scale is mm_units.h's)
static float X(int e, int axis) {          // (a room: its box's middle, room_centre)
    if (T.room >= 0 && state_of<RoomState>(T.room, e)) { const Vec3fp c = room_centre(e); return fp_milli(axis == 0 ? c.x : axis == 1 ? c.y : c.z) / 1000.f / float(UNITS_PER_METRE); }
    return game::world_get_world_pos_milli(e, axis) / 1000.f / float(UNITS_PER_METRE);
}
static int mu(float metres) { return int(metres * float(UNITS_PER_METRE) * 1000.f + (metres >= 0 ? 0.5f : -0.5f)); }
static bool active(int e) { return e >= 0 && game::W_entities().active_world(e); }
static i32 bal(const char* key) { return ledger_balance(ledger_key(catalog().ledger, key)); }
static bool flag(const char* f) {
    const u32 h = name_hash(f);
    for (int i = 0; i < MM_FLAG_CAP; ++i) if (u32(library()->flags[i]) == h) return true;
    return false;
}

static int g_pl = -1;
namespace mm { void look_set(int yaw_milli, int pitch_milli); }
namespace mm { const char* display_name(int e); }    // (the hover's name: mm_hud.cpp)
static void put_player3(float x, float y, float z, float yaw_deg = 0) {
    game::world_set_pos_milli(g_pl, mu(x), mu(y), mu(z));
    P(g_pl)->vy = 0;
    const u32 yaw = u32(double(yaw_deg) / 360.0 * 4294967296.0);
    game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, false), int(yaw), 0, 0);
    ticks(1);
}
static void put_player(float x, float z, float yaw_deg = 0) { put_player3(x, 0, z, yaw_deg); }
static int room_of(int e) { return room_at(world_pos(e)); }
// a room nobody is in sleeps (engine regions, or the active flag without them)
static bool dormant(const char* room_id) {
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i) {
        const auto* r = static_cast<const RoomState*>(comps.instance_state(u32(T.room), i));
        if (r->room_idx >= 0 && !std::strcmp(catalog().rooms[r->room_idx].id, room_id)) return !r->occupied;
    }
    return false;
}
static void walk(int f, int s, float yaw_deg, int n) {
    const u32 yaw = u32(double(yaw_deg) / 360.0 * 4294967296.0);
    game::world_cmd_game(OP_INTENT, g_pl, pack_intent(f, s, false), int(yaw), 0, 0);
    ticks(n);
    game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, false), int(yaw), 0, 0);
    ticks(1);
}
// stand beside a thing (so it is within reach): a step from it toward the middle of its room, on its
// floor (the gallery's, the loft's, or the ground)
static void go_to(int e) {
    const int re = room_of(e);
    const float ex = X(e, 0), ez = X(e, 2);
    float dx = (re >= 0 ? X(re, 0) : ex) - ex, dz = (re >= 0 ? X(re, 2) : ez) - ez;
    const float len = std::sqrt(dx * dx + dz * dz);
    if (len > 0.01f) { dx /= len; dz /= len; } else { dz = -1; }
    // its floor: the storey (3 m each: a gallery, a loft, a landing of the Long Stair) it stands on
    const float y = X(e, 1) > 2.6f ? 3.0f * std::floor((X(e, 1) + 0.4f) / 3.0f) : 0.0f;
    // A CLEAR SPOT (an idle keeper now gets the ground check every tick, and one set inside a bookcase climbs out onto
    // its top -- the slice's 78 "out of reach" on the idle-gravity branch): 0.9 m off toward the room's centre as before,
    // unless the keeper's body would stand in something there; then the other way, then either side
    // (and with FLOOR under it, within a step: "the other way" from a book on a wall is through the wall, outside the
    //  house, where a keeper falls through nothing -- the keep-going run on 1ac1cc75: keepers 1.3 to 4.1 m under the
    //  floor by the chart hooks and the letter cards. The room is woken first, the keeper stood at the old spot, so its
    //  colliders are there to ask)
    put_player3(ex + dx * 0.9f, y, ez + dz * 0.9f);
    ticks(1);
    auto clear = [&](float px, float pz) {
        for (float h : { 0.4f, 1.0f, 1.6f })
            if (physics().overlaps_static(Vec3fp{ milli_fp(mu(px)), milli_fp(mu(y + h)), milli_fp(mu(pz)) }, milli_fp(mu(0.28f)))) return false;
        game::WorldPhysHit g{};
        return game::world_phys_raycast(Vec3fp{ milli_fp(mu(px)), milli_fp(mu(y + 0.38f)), milli_fp(mu(pz)) },
                                        Vec3fp{ fp::from_int(0), fp::from_int(-1), fp::from_int(0) }, milli_fp(mu(0.8f)), 1u, &g, -1);
    };
    // (and the keeper STAYS there: stood on it for three ticks, still at the storey's height)
    auto stays = [&](float px, float pz) {
        put_player3(px, y, pz);
        ticks(3);
        return std::fabs(X(g_pl, 1) - y) < 0.1f;
    };
    // ALL ROUND IT, THE ROOM'S SIDE FIRST. Four spots at one distance were not enough: beside the Ash Stack's wide, angled
    // cases all four stood in a case's own panels, and the keeper went to the first of them all the same and climbed the
    // panel (its top, 2.4 m, is where three shelvings found the keeper). Sixteen ways at five distances, and only where the
    // eye is within the hands' reach of the thing
    static const float DIST[] = { 0.9f, 1.1f, 1.3f, 0.7f, 1.5f };
    const float reach = float(P(g_pl)->reach) / 1000.f / UNITS_PER_METRE, rise = X(e, 1) - (y + 1.6f);
    float bx = ex + dx * 0.9f, bz = ez + dz * 0.9f, bd = 0.9f;
    int turn = -1;                                              // sixteenths of a turn from the room's side; -1 none found
    for (float d : DIST) {
        if (d != 0.9f && d * d + rise * rise > (reach - 0.1f) * (reach - 0.1f)) continue;
        for (int k = 0; k < 16 && turn < 0; ++k) {
            const int t = (k & 1) ? (k + 1) / 2 : -(k / 2);     // 0, 1, -1, 2, -2 .. 8
            const float a = float(t) * 6.2831853f / 16.f, c = std::cos(a), n = std::sin(a);
            const float px = ex + (dx * c - dz * n) * d, pz = ez + (dx * n + dz * c) * d;
            if (!clear(px, pz) || !stays(px, pz)) continue;
            turn = t < 0 ? -t : t; bx = px; bz = pz; bd = d;
        }
        if (turn >= 0) break;
    }
    static int told = 0, none = 0;
    if (turn < 0)                                               // (every one of these said: a silent one cost a round)
        std::printf("  (go_to %s: NOWHERE TO STAND round it at height %.1f -- the spot on the room's side all the same; %d so far)\n", object_name(e), y, ++none);
    else if ((turn > 0 || bd != 0.9f) && told++ < 400)
        std::printf("  (go_to %s: not the spot on the room's side at height %.1f: %d/16 of a turn round, %.1f m off)\n", object_name(e), y, turn, double(bd));
    put_player3(bx, y, bz);
}
static void use(int e) { go_to(e); game::world_cmd_game(OP_GRAB, g_pl, e, 0, 0, 0); ticks(1); }
// a dropped thing set on the floor at the keeper's feet: where a drop lands depends on what the room has near the hand
// (the Vestibule's volumes and cases), and Novel's fetch is about the fetch, not about climbing a case top
static void set_down_at_feet(int item) {
    const Vec3fp at = world_pos(g_pl) + Vec3fp{ fp::from_int(0), milli_fp(mu(0.05f)), fp::from_int(0) };
    physics().teleport(item, at, game::W_entities().world(item).rot);
    ticks(10);
}
static void fetch(int item) {
    if (P(g_pl)->held >= 0) { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(1); }
    ItemState* it = I(item);
    if (it->mode == IM_SLOTTED) { go_to(item); game::world_cmd_game(OP_GRAB, g_pl, item, 0, 0, 0); ticks(1); return; }
    // brought to the keeper's hand (a body: teleported, then taken)
    const Vec3fp hand = world_pos(g_pl) + Vec3fp{ fp::from_int(0), milli_fp(mu(1.0f)), milli_fp(mu(0.4f)) };
    item_to_room_of(item, g_pl);
    physics().teleport(item, hand, game::W_entities().world(item).rot);
    ticks(1);
    game::world_cmd_game(OP_GRAB, g_pl, item, 0, 0, 0);
    ticks(1);
    if (P(g_pl)->held != item && it->mode == IM_FALLING) {     // knocked off the hand by furniture it landed in: once more
        physics().teleport(item, hand + Vec3fp{ fp::from_int(0), milli_fp(mu(0.3f)), fp::from_int(0) }, game::W_entities().world(item).rot);
        game::world_cmd_game(OP_GRAB, g_pl, item, 0, 0, 0);
        ticks(1);
    }
    if (P(g_pl)->held != item)
        std::printf("  (fetch: %s not taken: at %.2f %.2f %.2f active %d parent %d (keeper's room root %d), keeper at %.2f %.2f %.2f, mode %d)\n",
                    object_name(item), X(item, 0), X(item, 1), X(item, 2), active(item) ? 1 : 0,
                    game::W_entities().parent(item), room_of(g_pl) >= 0 ? room_root(room_of(g_pl)) : -9,
                    X(g_pl, 0), X(g_pl, 1), X(g_pl, 2), int(it->mode));
}
static void place(int slot) {
    go_to(slot);                                             // before the slot, hand on it
    bring_held_along(P(g_pl), g_pl);                         // (the test walks between rooms without a door)
    ticks(1);
    game::world_cmd_game(OP_PLACE, g_pl, slot, 0, 0, 0);
    ticks(1);
}
static void through(const char* door) { use(E(door)); ticks(2); }
// how soon the page fetches a room: 0 it is drawn, 1 and up it is ahead (1 the likeliest), -1 not at all
static int wanted(const char* room) {
    const int re = room_entity_idx(catalog().find_room(room));
    return re >= 0 ? bliss_render_region_wanted(room_root(re)) : -2;   // (the room's subtree: its own group, or an old scene's root field)
}
// every item in the scene by catalogue id
static int item_named(const char* id) {
    // a book cut into VOLUMES: its id names its primary volume (catalogue find_item)
    const int ci = catalog().find_item(id);
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->cat >= 0 && it->cat == ci) return comps.instance_entity(u32(T.item), i);
    }
    std::printf("  (no item \"%s\")\n", id);
    return -1;
}
// every volume of a book (writing/works/volumes.json), in series order; a whole book is its own one volume
static std::vector<int> volumes_of(const char* id) {
    std::vector<std::pair<int, int>> v;
    const uint32_t h = fact_hash(id);
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->cat < 0) continue;
        const ItemDef& d = catalog().items[it->cat];
        if (d.book_hash == h || (!d.book_hash && !std::strcmp(d.id, id))) v.push_back({ d.set_index, comps.instance_entity(u32(T.item), i) });
    }
    std::sort(v.begin(), v.end());
    std::vector<int> out;
    for (auto& x : v) out.push_back(x.second);
    return out;
}
static ShelfKey key_of(int item) {
    ShelfKey k{};
    const ItemState* it = I(item);
    if (it && it->cat >= 0) {
        const ItemDef& d = catalog().items[it->cat];
        k.call = d.call; k.has_div = d.has_div; k.div_year = d.div_year; k.set_index = d.set_index;
    }
    return k;
}
static bool takes(const SlotState* s, int item) {
    const ItemState* it = I(item);
    const SlotRule* r = slot_rule(s->rule_idx);
    return r && it && it->cat >= 0 && slot_rule_accepts(*r, catalog(), catalog().items[it->cat]);
}
// its HOME: a slot whose rule takes it, at its place in the run (the Keeper's Order: the books the
// run takes, in shelf order, fill its slots left to right), -1
static int home_of(int item, bool shelf_only = false) {
    auto& comps = game::W_comps();
    int first = -1;
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        const int se = comps.instance_entity(u32(T.slot), i);
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        if (!takes(s, item)) continue;
        const SlotRule* r = slot_rule(s->rule_idx);
        if (r && r->kind == RULE_ID) {                        // a hook, a well, a cage place: named for this one
            if (!shelf_only) return se;
            continue;                                         // asked for its shelf (the Catalogue's volumes, off the lectern)
        }
        if (s->run_name < 0) { if (s->occupant < 0 || s->occupant == item) return se; continue; }
        if (first < 0) first = se;
    }
    if (first < 0) return -1;
    const SlotState* s0 = S(first);
    std::vector<std::pair<int, int>> run;                 // (order, slot) of the run
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        if (s->run_name == s0->run_name) run.push_back({ s->order, comps.instance_entity(u32(T.slot), i) });
    }
    std::sort(run.begin(), run.end());
    // the named places (RULE_ID slots), found once (round 41's gate: 'every room restored' 1819 s against the 1800 s limit,
    // ~0.45 s a book -- every book the run takes was checked against all ~32,000 slots for a named place; there are a few)
    std::vector<const SlotState*> named_slots;
    if (!shelf_only)
        for (u32 k = 0, m = comps.instance_count(u32(T.slot)); k < m; ++k) {
            const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), k));
            const SlotRule* r = slot_rule(s->rule_idx);
            if (r && r->kind == RULE_ID && s->room_idx >= 0) named_slots.push_back(s);   // (one that counts toward no room -- the Return
                                                  // Rite's lip, Adele Rochat's second diary's place -- leaves the book in its run, as the game)
        }
    std::vector<int> books;                               // what the run takes, in shelf order
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int ie = comps.instance_entity(u32(T.item), i);
        const ItemState* it = I(ie);
        const SlotState* at = (it && it->mode == IM_SLOTTED && ie != item) ? S(it->slot) : nullptr;
        if (at && at->run_name != s0->run_name && at->status == SLOT_CORRECT) continue;   // home elsewhere (Wen's shelf)
        if (!takes(s0, ie)) continue;
        bool named_home = false;                          // a place named for it (the Register Case): not this run's
        for (const SlotState* s : named_slots) if (takes(s, ie)) { named_home = true; break; }
        if (!named_home || ie == item) books.push_back(ie);
    }
    std::sort(books.begin(), books.end(), [](int a, int b) {
        const int c = shelf_order_cmp(key_of(a), key_of(b));
        return c != 0 ? c < 0 : a < b;
    });
    const size_t rank = size_t(std::find(books.begin(), books.end(), item) - books.begin());
    return rank < run.size() ? run[rank].second : first;
}
static bool shelve_one(const char* id, bool shelf_only);
// SHELVE a book: every one of its volumes, each to its home (a whole book is one)
static bool shelve(const char* id, bool shelf_only = false) {
    const std::vector<int> vols = volumes_of(id);
    if (vols.size() <= 1) return shelve_one(id, shelf_only);
    bool ok = true;
    for (int e : vols) ok = shelve_one(catalog().items[I(e)->cat].id, shelf_only) && ok;
    return ok;
}
// A WALKED BOOK'S PLACE, WHEN ANOTHER BOOK STANDS IN IT (round 41's re-gate on ec7f0bbb: in the Loop Stack 23 walked volumes,
// and the Return Rite, found their home_of slot holding another Loop book -- a stray set in its Stack from the room it was
// found in -- "Something is already shelved there"). Two candidates, both printed: the test's home_of and the game's own
// home (shelf_home_slot, the one pass the set books use) disagree in that run; or the occupant was set where its home was
// then and the run's homes have moved since (the item pool changed). The game takes a book in any slot its rule takes, so
// the book goes to the game's home when that is empty, else to the run's nearest empty slot that takes it
static int g_home_taken = 0;
// WHO PUT IT THERE (round 41's Loop Stack: attribute every occupant): each place the slice's shelving makes,
// with its path, the section and the harness tick; a book in a slot with no record was put there by something else (a
// puzzle's own place, the game: auto-sort, a station, a curse's return)
struct PlacedBy { std::string how; long long tick = 0; int slot = -1; };
static std::unordered_map<int, PlacedBy> g_placed_by;
static void note_placed(int b, int slot, const char* how) {
    PlacedBy& r = g_placed_by[b];
    r.how = std::string(how) + " in '" + std::string(g_section.load()).substr(0, 40) + "'";
    r.tick = g_tick_n; r.slot = slot;
}
static std::string placed_by(int b, int slot) {
    const auto it = g_placed_by.find(b);
    if (it == g_placed_by.end()) return "no record of the slice's shelving placing it (a puzzle's own place, or the game)";
    char buf[64];
    std::snprintf(buf, sizeof buf, ", tick %lld%s", it->second.tick, it->second.slot == slot ? "" : ", into another slot then");
    return it->second.how + buf;
}
static int walk_home(int b, bool shelf_only) {
    const int h = home_of(b, shelf_only);
    const SlotState* hs = h >= 0 ? S(h) : nullptr;
    // the game's own home first (round 41's re-gate on 94cef137: home_of ranked one or two books more than the game's one
    // pass in the Loop Stack -- 877000 against 876000 -- and a walked book sent one place on stood in its neighbour's home)
    if (hs && hs->run_name >= 0) {
        const int g0 = shelf_home_slot(b);
        const SlotState* g0s = g0 >= 0 ? S(g0) : nullptr;
        if (g0s && g0s->run_name == hs->run_name && (g0s->occupant < 0 || g0s->occupant == b)) return g0;
    }
    if (!hs || hs->occupant < 0 || hs->occupant == b || hs->run_name < 0) return h;
    const int occ = hs->occupant;
    const int g = shelf_home_slot(b), go = shelf_home_slot(occ);
    const SlotState* gs = g >= 0 ? S(g) : nullptr;
    const SlotState* gos = go >= 0 ? S(go) : nullptr;
    int pick = (gs && gs->run_name == hs->run_name && (gs->occupant < 0 || gs->occupant == b)) ? g : -1;
    if (pick < 0) {                                   // the run's nearest empty slot (by order) that takes it
        auto& comps = game::W_comps();
        int best_d = 0x7fffffff;
        for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
            const auto* s2 = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
            if (s2->run_name != hs->run_name || s2->occupant >= 0 || !takes(s2, b)) continue;
            const int d = std::abs(s2->order - hs->order);
            if (d < best_d) { best_d = d; pick = comps.instance_entity(u32(T.slot), i); }
        }
    }
    const ItemState* oi = I(occ);
    if (g_home_taken++ < 40)
        std::printf("  (walked home taken: %s's home_of slot (order %d) holds %s (%s there; the game's home for it: order %d%s); "
                    "the game's home for %s: order %d%s%s; it goes to order %d; the occupant placed by: %s)\n",
                    catalog().items[I(b)->cat].id, int(hs->order), oi && oi->cat >= 0 ? catalog().items[oi->cat].id : "?",
                    oi && oi->slot >= 0 && S(oi->slot) && S(oi->slot)->status == SLOT_CORRECT ? "correct" : "not correct",
                    gos ? int(gos->order) : -1, gos ? (gos->run_name == hs->run_name ? ", this run" : ", another run") : " (none)",
                    catalog().items[I(b)->cat].id, gs ? int(gs->order) : -1,
                    gs ? (gs->run_name == hs->run_name ? ", this run" : ", another run") : " (none)",
                    g == h ? " (agrees with home_of)" : " (home_of differs)", pick >= 0 && S(pick) ? int(S(pick)->order) : -1,
                    placed_by(occ, h).c_str());
    return pick >= 0 ? pick : h;
}
static bool shelve_one(const char* id, bool shelf_only) {
    const int b = item_named(id);
    const int h = b >= 0 ? walk_home(b, shelf_only) : -1;
    if (b < 0 || h < 0) { std::printf("  (no home for %s)\n", id); return false; }
    if (I(b)->mode == IM_SLOTTED && I(b)->slot == h) return true;
    fetch(b);
    const bool held = P(g_pl)->held == b;
    place(h);
    ticks(2);
    const bool ok = I(b)->mode == IM_SLOTTED && I(b)->slot == h;
    if (ok) note_placed(b, h, "walked (shelve)");
    if (!ok) {
        int kind = 0;
        const SlotState* hs = S(h);
        const int occ = hs ? hs->occupant : -1;
        std::printf("  (shelving %s failed: held after fetch %d, mode %d, active %d, slot %s at %.1f %.1f %.1f, keeper at %.1f %.1f %.1f; "
                    "the slot holds %s; the last word: \"%s\")\n",
                    id, held ? 1 : 0, int(I(b)->mode), active(b) ? 1 : 0, object_name(h), X(h, 0), X(h, 1), X(h, 2),
                    X(g_pl, 0), X(g_pl, 1), X(g_pl, 2), occ >= 0 && I(occ) && I(occ)->cat >= 0 ? catalog().items[I(occ)->cat].id : "nothing",
                    message_text(0, &kind));
    }
    return ok;
}
static int room_pct(const char* id) {
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i) {
        const auto* r = static_cast<const RoomState*>(comps.instance_state(u32(T.room), i));
        if (r->room_idx >= 0 && !std::strcmp(catalog().rooms[r->room_idx].id, id)) return r->restoration;
    }
    return -1;
}
static bool room_open(const char* id) {
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i) {
        const auto* r = static_cast<const RoomState*>(comps.instance_state(u32(T.room), i));
        if (r->room_idx >= 0 && !std::strcmp(catalog().rooms[r->room_idx].id, id)) return r->unlocked != 0;
    }
    return false;
}
static bool solved(const char* puzzle) {
    const int i = catalog().find_puzzle_name(catalog().names.find(puzzle));
    return i >= 0 && bit_get(reinterpret_cast<const uint32_t*>(library()->solved_bits), i);
}
static void learn(const char* spell_or_fact, int how) {    // how: 0 knowledge, 2 spell part, 3 spell
    game::world_cmd_game(OP_CARRY, g_pl, how, int(fact_hash(spell_or_fact)), 0, 0);
    ticks(1);
}

static const char* const SLICE_BOOKS[] = {
    // the Vestibule
    "letter-of-appointment", "a-short-key-to-the-order", "book-drop-ledger", "index-to-the-aviary-library",
    "pinakes-continued", "register-of-keepers-first", "register-of-keepers-second", "register-of-keepers-third",
    "register-of-keepers-fourth", "register-of-keepers-fifth", "register-of-keepers-sixth", "register-of-keepers-seventh",
    "register-of-keepers-eighth", "register-of-keepers-ninth", "register-of-keepers-tenth", "register-of-keepers-eleventh",
    "loop-diary-of-a-june-snow",
    // the Reading Room
    "qasida-of-the-lamp", "the-falconers-word", "the-night-sonnets", "the-lay-of-the-drowned-bell",
    "the-lampwrights-almanac-of-verse", "tulls-table-talk", "the-saltmarsh-romance", "the-widows-wake",
    "odes-from-the-standing-city", "on-the-light-of-reading", "the-glass-orchard", "the-cartographers-daughter",
    "goodnight-seawall",
    // the Bindery
    "wens-five-threads-1", "wens-five-threads-2", "wens-five-threads-3", "wens-five-threads-4", "wens-five-threads-5",
    "the-papermakers-questions", "inks-of-the-unwritten-world", "against-the-engine", "on-the-repair-of-burned-books",
    "self-repairing-bindings-service-manual", "of-books-that-bind", "bindery-offcut-list",
};
static const char* const ORD[] = { "first", "second", "third", "fourth", "fifth", "sixth", "seventh", "eighth", "ninth",
                                   "tenth", "eleventh" };
static const char* const ACT1_ROOMS[] = { "long-stair", "map-gallery", "chandlery", "scriptorium", "chronicle-stacks" };
static const char* const ACT2_ROOMS[] = { "orrery", "still-room", "cipher-cabinet", "dream-gallery", "memory-theatre" };
static const char* const ACT3_ROOMS[] = { "counting-house", "hearth-hall", "lens-room" };
static const char* const ACT3B_ROOMS[] = { "automaton-workshop", "chapel-of-rites", "music-room", "little-theatre", "catalogue-hall", "keepers-quarters" };
static const char* const ACT4_ROOMS[] = { "cellar-archive", "tablet-vault", "ash-stack", "lead-stack", "loop-stack" };
static const char* const ACT5_ROOMS[] = { "returns", "lodestone-stack", "flett-shelves", "own-timeline-wing" };

static void grant(const char* key, int n) {
    Amounts a;
    a.add(ledger_key(catalog().ledger, key), n);
    ledger_grant(a);
}
// every book (writing's "room") of a room, in the scene
static std::vector<int> books_of(const char* room) {
    std::vector<int> v;
    const int ri = catalog().find_room(room);
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->cat >= 0 && catalog().items[it->cat].home_room == ri && ri >= 0) v.push_back(comps.instance_entity(u32(T.item), i));
    }
    return v;
}
// take it up, open it (reading it through), close it and set it down
static void read_book(int item) {
    fetch(item);
    game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
    ticks(1);
    game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
    game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
    ticks(2);
}
static void kindle(int lamp) {
    go_to(lamp);
    game::world_cmd_game(OP_CAST, g_pl, int(fact_hash("kindle")), lamp, 0, 0);
    ticks(2);
}
static bool body_has(CurseKind k) {
    PlayerState* p = P(g_pl);
    const CurseView cv{ p->curse_def, p->curse_src, p->curse_ticks };
    return curse_has_kind(cv, catalog().curses, catalog().curse_count, k);
}
static void turn_to(const char* wheel, int face) {
    const int w = E(wheel);
    for (int k = 0; k < 30 && U(w) && U(w)->face != face; ++k) use(w);
}
static float dist(int a, int b) {
    const float dx = X(a, 0) - X(b, 0), dy = X(a, 1) - X(b, 1), dz = X(a, 2) - X(b, 2);
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
// set a thing down on a station (a recipe's inputs are the loose things lying within its reach)
static void set_by(int station, int item) {
    fetch(item);
    game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
    ticks(1);
    physics().teleport(item, world_pos(station) + Vec3fp{ fp::from_int(0), milli_fp(mu(0.1f)), fp::from_int(0) }, game::W_entities().world(item).rot);
    ticks(10);
}
static int flags_set() {
    int n = 0;
    for (int i = 0; i < MM_FLAG_CAP; ++i) n += library()->flags[i] != 0;
    return n;
}
// THE HOUSE'S CENSUS after each room's shelving (round 41: a tick grew from 28 ms to 243 ms over the slice, ~12 ms
// for every room's ~1000 books set; which candidate): the items by mode, how many of each are not frozen in physics (a
// shelved book awake is simulated every tick), and the process's working set (memory growth)
#ifdef _WIN32
extern "C" __declspec(dllimport) void* __stdcall GetCurrentProcess(void);
struct MmProcMem { unsigned long cb, faults; size_t peak_ws, ws, qpp, qp, qpnp, qnp, pagefile, peak_pagefile; };
extern "C" __declspec(dllimport) int __stdcall K32GetProcessMemoryInfo(void* proc, MmProcMem* out, unsigned long cb);
#endif
// THE KEPT VERDICT, CROSS-CHECKED (round 41: the slot-verdict cache made safe): every occupied slot's rule asked
// afresh of its book, against the status the game set from its kept verdict (WRONG = not accepted; CORRECT or MISORDERED =
// accepted); every 100 harness ticks and at each room's census. A mismatch fails
static void verdict_cross_check(const char* when) {
    auto& comps = game::W_comps();
    int bad = 0, checked = 0;
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        if (s->occupant < 0 || s->status == SLOT_EMPTY) continue;
        const ItemState* it = I(s->occupant);
        const SlotRule* rule = slot_rule(s->rule_idx);
        const bool fresh = it && it->cat >= 0 && rule && slot_rule_accepts(*rule, catalog(), catalog().items[it->cat]);
        const bool kept = s->status != SLOT_WRONG;
        ++checked;
        if (fresh != kept && bad++ < 5)
            std::printf("  (verdict %s: %s in %s: asked afresh %d, the game kept %d (status %d))\n", when,
                        it && it->cat >= 0 ? catalog().items[it->cat].id : "?", object_name(comps.instance_entity(u32(T.slot), i)),
                        int(fresh), int(kept), int(s->status));
    }
    g_verdict_checked += checked;
    g_verdict_bad += bad;
    CHECK_EQ(bad, 0);
}
static void house_census(const char* when) {
    verdict_cross_check(when);
    auto& comps = game::W_comps();
    int n[5] = {}, awake[5] = {};
    for (u32 i = 0, m = comps.instance_count(u32(T.item)); i < m; ++i) {
        const int ie = comps.instance_entity(u32(T.item), i);
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        const int md = it->mode >= 0 && it->mode < 5 ? int(it->mode) : 0;
        ++n[md];
        if (in_world(ie) && !game::world_rb_frozen(ie)) ++awake[md];
    }
    double ws_mb = -1, peak_mb = -1;
#ifdef _WIN32
    MmProcMem pm{};
    pm.cb = sizeof(pm);
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pm, sizeof(pm))) { ws_mb = double(pm.ws) / 1048576.0; peak_mb = double(pm.peak_ws) / 1048576.0; }
#endif
    std::printf("    (census %s: loose %d (%d not frozen), slotted %d (%d not frozen), held %d, falling %d (%d), bagged %d; working set %.0f MB (peak %.0f); a tick %.0f ms)\n",
                when, n[IM_LOOSE], awake[IM_LOOSE], n[IM_SLOTTED], awake[IM_SLOTTED], n[IM_HELD], n[IM_FALLING], awake[IM_FALLING], n[IM_BAGGED],
                ws_mb, peak_mb, g_tick_n ? g_tick_ms / double(g_tick_n) : 0.0);
    std::printf("    (verdicts %s: %lld slot verdicts asked afresh so far, %lld differed from the game's kept one)\n", when,
                g_verdict_checked, g_verdict_bad);
    // THE SPLIT since the last census, per harness tick (one bliss_frame of 100 ms: three sim steps at 30 Hz): every zone
    // of 0.1 ms or more, largest first. Zones nest (sim.tick holds game.*, phys.*, comps.tick; mm.physics_step holds
    // phys.step when the advanced model steps through the adapter; mm.library holds mm.lib.*; mm.cond holds mm.item_read),
    // so the "unaccounted" line is the wall less the frame's outermost zones only
    if (g_split_n > 0) {
        const double f = double(g_split_n);
        std::printf("    (split %s: %lld ticks, %.1f ms a tick; bodies live %.0f, awake %.0f, stepped %.0f, deferred by the settle budget %.1f, woken %.1f, awake-budget hits %.2f)\n",
                    when, g_split_n, g_split_wall / f, g_phys_acc[0] / f, g_phys_acc[1] / f, g_phys_acc[2] / f, g_phys_acc[3] / f, g_phys_acc[4] / f, g_phys_acc[5] / f);
        std::vector<std::pair<double, std::string>> zs;
        for (const auto& kv : g_zone_acc) if (kv.second.ms / f >= 0.1) zs.push_back({ kv.second.ms, kv.first });
        std::sort(zs.begin(), zs.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (const auto& z : zs)
            std::printf("      %-40s %8.2f ms a tick, %8.1f calls\n", z.second.c_str(), z.first / f, g_zone_acc[z.second].calls / f);
        // the outermost: sim.tick and the frame's own passes (anything not inside the sim tick)
        static const char* const OUTER[] = { "sim.tick", "comps.frame", "anim.frame", "scene.update_world_frame", "scene.cache_world",
                                             "render.build_instances", "render.build_sprites", "render.cache_sprites", "ui.solve",
                                             "view.export_entities", "net.catch_up" };
        double outer = 0;
        for (const char* o : OUTER) { auto it = g_zone_acc.find(o); if (it != g_zone_acc.end()) outer += it->second.ms; }
        std::printf("      %-40s %8.2f ms a tick (the wall less the outermost zones)\n", "unaccounted", (g_split_wall - outer) / f);
    }
    g_zone_acc.clear();
    for (double& v : g_phys_acc) v = 0;
    g_split_wall = 0; g_split_n = 0;
}
// SET, NOT WALKED (design ruling, 2026-12-10: the Lodestone and Lead Stacks walked every book, 11 minutes): a book put into its home
// from the room's own pass as a keeper's place would (place_in_slot), for the 19 in 20 a stack's loop does not walk.
// False when it has no home in a run there or the place is taken (the caller walks it instead)
static bool set_at_home(int b, const std::vector<int>& homes) {
    auto& comps = game::W_comps();
    const i32 k = comps.instance_index(u32(T.item), b);
    const int h = k >= 0 && size_t(k) < homes.size() ? homes[size_t(k)] : -1;
    const SlotState* hs = h >= 0 ? S(h) : nullptr;
    const SlotRule* r = hs ? slot_rule(hs->rule_idx) : nullptr;
    if (!hs || !r || r->kind == RULE_ID || hs->occupant >= 0 || P(g_pl)->held == b) return false;
    place_in_slot_now(g_pl, b, h);
    note_placed(b, h, "set by a stack's loop (1 in 20 walked)");
    return I(b)->mode == IM_SLOTTED && I(b)->slot == h;
}

static int shelve_room(const char* room) {
    int missing = 0, done = 0, set = 0, walked = 0;
    const long long t0 = slice_now_s();
    const double tick_ms0 = g_tick_ms; const long long tick_n0 = g_tick_n;
    double walk_ms = 0, set_ms = 0;
    // EVERY BOOK'S HOME FROM ONE PASS (10e846f0's targeted run: a place was 0.15 ms, yet a room took 340-470 s -- home_of
    // scans every slot and the run's items per book; the one pass is checked against shelf_home_slot_one in "the slice's
    // books"). A named place (RULE_ID) and a book with a call still ask home_of and are walked
    // THE ROOM'S OWN PASS (design ruling, 2026-12-10; the slice's timing: two whole-house passes a room were 122 of 172 minutes):
    // this room's runs only -- the scene budget compares it, book for book, with the whole house's
    std::vector<int> homes;
    const int room_i = catalog().find_room(room);
    shelf_home_slots_all(homes, room_i);
    bool displaced = false;                                   // a walked book whose place held another: re-homing wanted
    auto& comps = game::W_comps();
    for (int b : books_of(room)) {
        if (++done % 200 == 0) { std::printf("    (shelving %s: %d books looked at, %lld s)\n", room, done, slice_now_s() - t0); std::fflush(stdout); }
        const ItemState* it = I(b);
        if (it->mode == IM_SLOTTED && S(it->slot) && S(it->slot)->status == SLOT_CORRECT) continue;
        const ItemDef& d = catalog().items[it->cat];
        if (d.found_room >= 0 && d.found_room != d.home_room && !room_unlocked_idx(d.found_room)) continue;   // waits (rooms.md rule)
        // its shelf when it has one (the Return Rite's id place is the Returns' slot lip: an ending, not its home)
        const i32 k = comps.instance_index(u32(T.item), b);
        const int h1 = k >= 0 && size_t(k) < homes.size() ? homes[size_t(k)] : -1;
        const SlotRule* r1 = h1 >= 0 && S(h1) ? slot_rule(S(h1)->rule_idx) : nullptr;
        // (a book with a call too, round 41's gate: they went through home_of twice, ~0.45 s a book over the whole item pool,
        //  and a room's shelving ran past the gate's 1800 s; a slot is right by its rule, and the one pass is the game's own
        //  answer, so its shelf is the place; one in 20 is still walked, home_of's way)
        if (done % 20 != 0 && r1 && r1->kind != RULE_ID && S(h1)->occupant < 0 && P(g_pl)->held != b) {
            const auto c0 = std::chrono::steady_clock::now();
            place_in_slot_now(g_pl, b, h1);
            note_placed(b, h1, "set by shelve_room's one pass");
            set_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - c0).count();
            if (++set % 50 == 0) ticks(1);
            if (!(I(b)->mode == IM_SLOTTED && I(b)->slot == h1)) { std::printf("  (setting %s in its place failed)\n", d.id); ++missing; }
            continue;
        }
        const bool shelf_only = d.has_call && home_of(b, true) >= 0;
        // ONE IN 20 WALKED, THE REST SET (4949d4d4's targeted run: a walked shelving is ~0.7 s of the full house's ticks a
        // book, and a room has ~1000; 'every room restored' ran 2500 s for three rooms): every 20th book, and any whose
        // place holds something else, is fetched and placed by the keeper; the rest go into their own empty place as a
        // keeper's place would (place_in_slot), a tick every 50
        const int h = home_of(b, shelf_only);
        const SlotState* hs = h >= 0 ? S(h) : nullptr;
        if ((hs && hs->occupant >= 0) || (h1 >= 0 && S(h1) && S(h1)->occupant >= 0)) displaced = true;
        if (done % 20 != 0 && hs && hs->occupant < 0 && P(g_pl)->held != b) {
            const auto c0 = std::chrono::steady_clock::now();
            place_in_slot_now(g_pl, b, h);
            note_placed(b, h, "set by shelve_room's home_of");
            set_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - c0).count();
            if (++set % 50 == 0) ticks(1);
            if (!(I(b)->mode == IM_SLOTTED && I(b)->slot == h)) { std::printf("  (setting %s in its place failed)\n", d.id); ++missing; }
            continue;
        }
        const auto w0 = std::chrono::steady_clock::now();
        if (!shelve(d.id, shelf_only)) ++missing;
        walk_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - w0).count(); ++walked;
    }
    // EVERY BOOK AT THE GAME'S OWN HOME (round 41's re-gate on 94cef137: every Loop Stack book shelved, yet the room stood at
    // 89 % -- a walked book sent past its home took a neighbour's, the neighbour went to the nearest empty place, and the run
    // was out of order). Each book of the room not at its home (shelf_home_slot's one pass, asked afresh) goes there; a book
    // standing in it is moved on to its own home in turn, the chain followed until a place was empty. A displaced book with no
    // home of its own in a run is not moved, and the chain stops, named
    // (only when the loop walked a book into a taken place, design ruling 2026-12-10: round 43 moved none in 28 rooms)
    if (!displaced) std::printf("    (re-homing %s: nothing displaced, not run)\n", room);
    else {
        std::vector<int> homes2;
        shelf_home_slots_all(homes2, room_i);
        auto home2 = [&](int e) -> int {
            const i32 k = comps.instance_index(u32(T.item), e);
            const int h = k >= 0 && size_t(k) < homes2.size() ? homes2[size_t(k)] : -1;
            const SlotState* hs = h >= 0 ? S(h) : nullptr;
            const SlotRule* r = hs ? slot_rule(hs->rule_idx) : nullptr;
            return hs && r && r->kind != RULE_ID && hs->run_name >= 0 ? h : -1;
        };
        int moved = 0, chains = 0, longest = 0, stopped = 0;
        for (int b : books_of(room)) {
            const ItemDef& d = catalog().items[I(b)->cat];
            if (d.found_room >= 0 && d.found_room != d.home_room && !room_unlocked_idx(d.found_room)) continue;
            int cur = b, len = 0;
            while (cur >= 0 && len < 4096) {
                const int h = home2(cur);
                const ItemState* ci = I(cur);
                if (h < 0 || !ci || P(g_pl)->held == cur || (ci->mode == IM_SLOTTED && ci->slot == h)) break;
                int occ = S(h)->occupant;
                if (occ >= 0 && !(I(occ) && I(occ)->mode == IM_SLOTTED && I(occ)->slot == h)) occ = -1;   // it left
                if (occ >= 0 && (home2(occ) < 0 || home2(occ) == h)) {
                    if (stopped++ < 10)
                        std::printf("  (re-homing %s: its home (order %d) holds %s, which has no other home in a run: left)\n",
                                    catalog().items[ci->cat].id, int(S(h)->order), catalog().items[I(occ)->cat].id);
                    break;
                }
                const int from = ci->mode == IM_SLOTTED ? ci->slot : -1;
                place_in_slot_now(g_pl, cur, h);
                if (from >= 0 && from != h && S(from) && S(from)->occupant == cur) const_cast<SlotState*>(S(from))->occupant = -1;
                note_placed(cur, h, "re-homed by shelve_room");
                ++moved; ++len;
                cur = occ != cur ? occ : -1;
            }
            if (len) { ++chains; if (len > longest) longest = len; }
        }
        std::printf("    (re-homing %s: %d books moved to the game's own home, in %d chains (the longest %d), %d stopped)\n",
                    room, moved, chains, longest, stopped);
    }
    // EVERY BOOK OF THE ROOM WITH A HOME IN A RUN STANDS AT IT (2026-12-10: re-homing now runs only when a walked
    // book met a taken place; this is the guard it gave): counted against the room's own pass, must be 0
    {
        int away = 0;
        for (int b : books_of(room)) {
            const ItemDef& d = catalog().items[I(b)->cat];
            if (d.found_room >= 0 && d.found_room != d.home_room && !room_unlocked_idx(d.found_room)) continue;   // waits
            const i32 k = comps.instance_index(u32(T.item), b);
            const int h = k >= 0 && size_t(k) < homes.size() ? homes[size_t(k)] : -1;
            const SlotRule* r = h >= 0 && S(h) ? slot_rule(S(h)->rule_idx) : nullptr;
            if (!r || r->kind == RULE_ID || S(h)->run_name < 0) continue;
            if ((I(b)->mode == IM_SLOTTED && I(b)->slot == h) || P(g_pl)->held == b) continue;
            if (away++ < 5) std::printf("  (%s: %s is not at its home (order %d): mode %d, slot %d)\n", room, d.id, int(S(h)->order / 1000),
                                        int(I(b)->mode), I(b)->slot);
        }
        std::printf("    (%s: %d books with a home in a run not at it)\n", room, away);
        CHECK_EQ(away, 0);
    }
    ticks(3);
    // THE PROFILE (12-04: is the cost the place itself, or the harness's ticks?)
    {
        const long long tn = g_tick_n - tick_n0;
#ifdef NDEBUG
        const char* build = "release";
#else
        const char* build = "Debug";
#endif
        std::printf("    (shelving %s, profiled (a %s build): %d walked, %.0f ms each (of it %.0f ms a frame x %.1f frames); %d set, %.3f ms each (the place alone))"
                    "\n", room, build, walked, walked ? walk_ms / walked : 0.0, tn ? (g_tick_ms - tick_ms0) / double(tn) : 0.0,
                    walked ? double(tn) / walked : 0.0, set, set ? set_ms / set : 0.0);
    }
    if (set) std::printf("    (shelving %s: %d set in place, the rest walked, %lld s)\n", room, set, slice_now_s() - t0);
    house_census(room);
    return missing;
}

// NOTHING LOOSE AUTHORED INSIDE SOMETHING STATIC (round 41: round 40's gate's scan found 41 loose bodies in a
// static by more than 15 mm -- Flett's chair in the Study bookcase, the buttery's stores in a drawer cabinet, a letter in a
// reading chair's seat -- and the solver shoves each one out when it wakes): every loose thing in the house, books and
// props alike, shown (an MMReveal not yet given is not in the world), its collider's centre clear of static geometry by its
// least half-extent less 15 mm (a sphere there would meet a static only if the box is 15 mm or more into it)
static int check_inside_statics(const char* when) {
    auto& comps = game::W_comps();
    static int col_t = -2, f_hx = -1;
    if (col_t == -2) {
        col_t = comps.find_type("Collider");
        if (col_t >= 0) {
            const bliss::ComponentTypeDef& td = comps.type(u32(col_t));
            for (u32 i = 0; i < td.field_count; ++i) if (td.fields[i].name && !std::strcmp(td.fields[i].name, "half_x")) f_hx = int(i);
        }
    }
    if (col_t < 0 || f_hx < 0) { std::printf("  (%s: no Collider half_x field: the inside-static check cannot run)\n", when); return -1; }
    // waking each room steps its bodies (round 41's run: the six toppled-case books stood turned in their slots at the
    // spine-out check after it): the world is put back after, and a slotted thing the wake moved is named
    std::vector<unsigned char> before;
    if (const int sn = bliss_snapshot_write(); sn > 0) before.assign(bliss_snapshot_buffer(), bliss_snapshot_buffer() + sn);
    std::vector<std::pair<int, bliss::Transform>> slotted;
    std::vector<bliss::Transform> slot_was;                    // (each one's slot as it stood then)
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i)
        if (const auto* sit = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i)); sit->mode == IM_SLOTTED) {
            const int e = comps.instance_entity(u32(T.item), i);
            slotted.push_back({ e, game::W_entities().world(e) });
            slot_was.push_back(sit->slot >= 0 ? game::W_entities().world(sit->slot) : bliss::Transform{});
        }
    int inside = 0, looked = 0;
    for (int ri = 0; ri < catalog().room_count; ++ri) {
        std::vector<int> mine;
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
            const int e = comps.instance_entity(u32(T.item), i);
            const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
            if (it->cat < 0 || it->mode != IM_LOOSE || e == P(g_pl)->held) continue;
            if (T.reveal >= 0) if (const auto* rv = state_of<RevealState>(T.reveal, e); rv && !rv->shown) continue;
            if (room_idx_at(world_pos(e)) != ri) continue;
            mine.push_back(e);
        }
        if (mine.empty()) continue;
        for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i)      // in the room: its geometry awake
            if (static_cast<const RoomState*>(comps.instance_state(u32(T.room), i))->room_idx == ri) {
                const int re = comps.instance_entity(u32(T.room), i);
                put_player(X(re, 0), X(re, 2));
                ticks(2);
            }
        for (int e : mine) {
            for (int c = game::W_entities().first_child(e); c >= 0; c = game::W_entities().next_sibling(c)) {
                if (!comps.has(u32(col_t), c)) continue;
                const i32 h = std::min({ comps.get_field(u32(col_t), c, u32(f_hx)), comps.get_field(u32(col_t), c, u32(f_hx + 1)),
                                         comps.get_field(u32(col_t), c, u32(f_hx + 2)) });
                const i32 r = std::max(h - UM(15), UM(3));
                ++looked;
                if (physics().overlaps_static(game::W_entities().world(c).pos, milli_fp(r))) {
                    if (inside++ < 12) std::printf("  (%s: a loose thing inside something static: %s in %s at %.2f %.2f %.2f)\n", when,
                                                   catalog().items[I(e)->cat].id, catalog().rooms[ri].id, X(c, 0), X(c, 1), X(c, 2));
                }
                break;
            }
        }
    }
    std::printf("inside statics (%s): %d of %d loose things\n", when, inside, looked);
    int shifted = 0;
    for (size_t si = 0; si < slotted.size(); ++si) {
        const int e = slotted[si].first;
        const bliss::Transform& w0 = slotted[si].second;
        const bliss::Transform& w = game::W_entities().world(e);
        const Vec3fp a0 = bliss::q_rotate(w0.rot, Vec3fp{ fp::from_int(1), fp::from_int(0), fp::from_int(0) });
        const Vec3fp a1 = bliss::q_rotate(w.rot, Vec3fp{ fp::from_int(1), fp::from_int(0), fp::from_int(0) });
        const float moved = fp_milli(bliss::fp_length(w.pos - w0.pos)) / 1000.f;
        if (moved > 0.02f || std::abs(fp_milli(a0.x * a1.x + a0.y * a1.y + a0.z * a1.z)) < 966) {
            if (shifted++ < 8) {
                std::printf("  (%s: woken, a slotted thing off its pose: %s moved %.3f m, mode %d, in %s)\n", when, catalog().items[I(e)->cat].id,
                            moved, int(I(e)->mode), catalog().rooms[std::max(0, room_idx_at(world_pos(e)))].id);
                // (404e2332's run: the toppled case's six, 0.13-0.26 m, authored upright or at the slot's pose alike: where from, and to)
                const int se = I(e)->slot;
                const auto q = [](const Quatfp& r) { return std::array<int, 4>{ fp_milli(r.x), fp_milli(r.y), fp_milli(r.z), fp_milli(r.w) }; };
                const auto q0 = q(w0.rot), q1 = q(w.rot);
                std::printf("    (from %.3f %.3f %.3f rot %d %d %d %d to %.3f %.3f %.3f rot %d %d %d %d; frozen %d",
                            fp_milli(w0.pos.x) / 1000.f, fp_milli(w0.pos.y) / 1000.f, fp_milli(w0.pos.z) / 1000.f, q0[0], q0[1], q0[2], q0[3],
                            fp_milli(w.pos.x) / 1000.f, fp_milli(w.pos.y) / 1000.f, fp_milli(w.pos.z) / 1000.f, q1[0], q1[1], q1[2], q1[3],
                            game::world_rb_frozen(e) ? 1 : 0);
                if (se >= 0) {
                    const bliss::Transform& sw = game::W_entities().world(se);
                    const int cs = game::W_entities().parent(se);
                    const auto qs = q(sw.rot), qc = q(game::W_entities().world(cs).rot);
                    const bliss::Transform& sv = slot_was[si];
                    const auto qv = q(sv.rot);
                    std::printf("; its slot %s at %.3f %.3f %.3f rot %d %d %d %d (before the wake %.3f %.3f %.3f rot %d %d %d %d), under %s at "
                                "%.3f %.3f %.3f rot %d %d %d %d", object_name(se), X(se, 0), X(se, 1), X(se, 2), qs[0], qs[1], qs[2], qs[3],
                                fp_milli(sv.pos.x) / 1000.f, fp_milli(sv.pos.y) / 1000.f, fp_milli(sv.pos.z) / 1000.f, qv[0], qv[1], qv[2], qv[3],
                                object_name(cs), X(cs, 0), X(cs, 1), X(cs, 2), qc[0], qc[1], qc[2], qc[3]);
                }
                std::printf(")\n");
            }
        }
    }
    std::printf("inside statics (%s): %d slotted things off their pose after their rooms woke (the world is put back after)\n", when, shifted);
    if (!before.empty()) {
        std::memcpy(bliss_snapshot_buffer(), before.data(), before.size());
        if (!bliss_snapshot_restore(int(before.size()))) {                // (as a joiner would: a fresh scene, then the state)
            load_scene();
            std::memcpy(bliss_snapshot_buffer(), before.data(), before.size());
            CHECK(bliss_snapshot_restore(int(before.size())));
        }
        g_pl = E("Librarian");
    }
    return inside;
}

// a room short of 100 %: which of its slots are not correct, and what is in them (a diagnosis line per slot)
static void report_room(const char* room) {
    const int ri = catalog().find_room(room);
    auto& comps = game::W_comps();
    int shown = 0;
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n && shown < 12; ++i) {
        const int se = comps.instance_entity(u32(T.slot), i);
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        if (s->room_idx != ri || s->status == SLOT_CORRECT) continue;
        const ItemState* it = s->occupant >= 0 ? I(s->occupant) : nullptr;
        std::printf("    (%s: slot %s run %s order %d status %d, holds %s)\n", room, game::W_table().get_str(u32(s->rule)),
                    game::W_table().get_str(u32(s->run)), int(s->order), int(s->status),
                    it && it->cat >= 0 ? catalog().items[it->cat].id : "nothing");
        ++shown;
    }
}

// THE MESS (design ruling, 2026-11-27b: "really should be laying horizontal ... a handful of piles"; 2026-11-27c: "I don't mean
// jenga stacks of vertical books"): every strewn book lies FLAT, its thinnest axis within 45 degrees of the vertical (no
// spine, no long edge, no end up; a scroll's long axis within 45 degrees of the floor); a room of a dozen strewn books or more has three piles at least (a group of four or
// more, each within 40 cm of another: lay_out_mess's groups); a PILE is a low heap, no more than half a metre from its
// lowest book to its highest, and wider than it is tall; every strewn book within reach of the floor under it
//
// REACTION MASS'S OWN: its volumes have five times the bulk of any other room's, so its heaps may stand 1.05 m (every other
// room's half a metre), and its floor is laid by a table (tools/rm_floor.py). Its walls are no rectangle: a floor pass once laid
// 166 of its books behind them, and every check here passed. A point on its floor, in engine metres (tools/rm_shell.py in_floor):
static bool on_reaction_mass_floor(float ex, float ez) {
    const float x = 8000.f - ex, y = ez + 7.5f, e = 0.03f, k = 0.70710678f;
    if (y >= -e && y <= 8.f + e && std::fabs(x) <= 8.f + e && (std::fabs(x) + y) * k <= 8.f + e) return true;   // the hub, half an octagon
    static const float WING[5][4] = { { 8.f, 1.65f, 1.f, 0.f }, { 8.f * 0.70710678f, 8.f * 0.70710678f, 0.70710678f, 0.70710678f }, { 0.f, 8.f, 0.f, 1.f },
                                      { -8.f * 0.70710678f, 8.f * 0.70710678f, -0.70710678f, 0.70710678f }, { -8.f, 1.65f, -1.f, 0.f } };
    for (const auto& w : WING) {                               // a wing: 7 m on from its mouth's middle, 3.3 m wide
        const float dx = x - w[0], dy = y - w[1], along = dx * w[2] + dy * w[3], across = -dx * w[3] + dy * w[2];
        if (along >= -e && along <= 7.f + e && std::fabs(across) <= 1.65f + e) return true;
    }
    return false;
}
static void check_mess(const char* when, bool settle = false) {
    auto& comps = game::W_comps();
    auto v3 = [](float x, float y, float z) { return Vec3fp{ milli_fp(mu(x)), milli_fp(mu(y)), milli_fp(mu(z)) }; };
    // settling moves the house's loose things (a book on a gallery shelf top falls): the slice's world is put back after
    std::vector<unsigned char> before;
    if (settle) {
        const int sn = bliss_snapshot_write();
        if (sn > 0) before.assign(bliss_snapshot_buffer(), bliss_snapshot_buffer() + sn);
    }
    int on_end = 0, rooms_short = 0, too_high = 0, tall_piles = 0, narrow_piles = 0, piles_all = 0, inside = 0, outside = 0;
    float tallest = 0.f;
    for (int ri = 0; ri < catalog().room_count; ++ri) {
        std::vector<int> mine;
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
            const int e = comps.instance_entity(u32(T.item), i);
            const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
            if (it->cat < 0 || !catalog().items[it->cat].is_book || it->mode != IM_LOOSE) continue;
            if (room_idx_at(world_pos(e)) != ri) continue;     // every book lying in it (a stray too)
            mine.push_back(e);
        }
        if (mine.empty()) continue;
        for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i)      // in the room: its geometry awake
            if (static_cast<const RoomState*>(comps.instance_state(u32(T.room), i))->room_idx == ri) {
                const int re = comps.instance_entity(u32(T.room), i);
                put_player(X(re, 0), X(re, 2));
                ticks(2);
            }
        if (settle) {                                         // AFTER THE PHYSICS SETTLES: every strewn book woken, 4 s
            const bool probe = std::getenv("MM_PROBE_SETTLE") != nullptr;
            std::vector<float> u0(mine.size()), y0(mine.size());
            std::vector<int> near(mine.size(), 0), bad_at(mine.size(), -1);
            if (probe)
                for (size_t i = 0; i < mine.size(); ++i) {
                    y0[i] = X(mine[i], 1);
                    u0[i] = fp_milli(physics().cast_static(v3(X(mine[i], 0), X(mine[i], 1) + 0.01f, X(mine[i], 2)), v3(0, -1, 0), milli_fp(mu(8.0f)))) / 1000.f;
                    for (size_t j = 0; j < mine.size(); ++j)
                        near[i] += std::hypot(X(mine[i], 0) - X(mine[j], 0), X(mine[i], 2) - X(mine[j], 2)) < 0.4f ? 1 : 0;
                }
            for (int e : mine) game::world_rb_wake(e);
            for (int t = 0; t < 40; ++t) {
                ticks(1);
                if (probe)
                    for (size_t i = 0; i < mine.size(); ++i) {
                        if (bad_at[i] >= 0) continue;
                        const Vec3fp ax = bliss::q_rotate(game::W_entities().world(mine[i]).rot, Vec3fp{ fp::from_int(1), fp::from_int(0), fp::from_int(0) });
                        if (std::abs(fp_milli(ax.y)) < 866 || X(mine[i], 1) < y0[i] - 0.3f) bad_at[i] = t;
                    }
            }
            if (probe) {
                int lone = 0, piled = 0, shown = 0;
                for (size_t i = 0; i < mine.size(); ++i) {
                    if (bad_at[i] < 0) continue;
                    (near[i] >= 4 ? piled : lone)++;
                    if (shown++ < 5)
                        std::printf("probe settle %s: %s went at tick %d: %s, %d near, %.3f m of static under it before, from y %.3f to %.3f\n",
                                    catalog().rooms[ri].id, catalog().items[I(mine[i])->cat].id, bad_at[i], near[i] >= 4 ? "piled" : "alone",
                                    near[i], u0[i], y0[i], X(mine[i], 1));
                }
                if (lone + piled) std::printf("probe settle %s: %d went wrong (%d alone, %d piled) of %d\n", catalog().rooms[ri].id, lone + piled, lone, piled, int(mine.size()));
            }
        }
        // ON ITS END OR EDGE: tipped more than 45 degrees off lying flat (a book on its end or edge stands near 90; one
        // resting across a neighbour's edge, 30 or so, is lying in the mess). A scroll is round: lying is its long axis
        // (the body's z) along the floor, whichever way it has rolled
        static int col_t = -2, f_hx = -1;
        if (col_t == -2) {
            col_t = comps.find_type("Collider");
            if (col_t >= 0) {
                const bliss::ComponentTypeDef& td = comps.type(u32(col_t));
                for (u32 i = 0; i < td.field_count; ++i) if (td.fields[i].name && !std::strcmp(td.fields[i].name, "half_x")) f_hx = int(i);
            }
        }
        for (int e : mine) {
            const ItemDef& d = catalog().items[I(e)->cat];
            // its thinnest axis: a bound book's own x (its thickness); a document's, and Flett's wrapped first letter's, y
            const bool sheet = !std::strcmp(d.kind, "document") || !std::strcmp(d.id, "flett-letters-1");
            bool round = false;
            if (!sheet && col_t >= 0 && f_hx >= 0)
                for (int c = game::W_entities().first_child(e); c >= 0; c = game::W_entities().next_sibling(c))
                    if (comps.has(u32(col_t), c)) {
                        const i32 hx = comps.get_field(u32(col_t), c, u32(f_hx)), hy = comps.get_field(u32(col_t), c, u32(f_hx + 1)),
                                  hz = comps.get_field(u32(col_t), c, u32(f_hx + 2));
                        round = std::abs(hx - hy) * 20 < hx && hz > 2 * hx;      // a scroll: a round section, long along z
                        break;
                    }
            const Vec3fp ax = bliss::q_rotate(game::W_entities().world(e).rot,
                                              round ? Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(1) }
                                              : sheet ? Vec3fp{ fp::from_int(0), fp::from_int(1), fp::from_int(0) }
                                                      : Vec3fp{ fp::from_int(1), fp::from_int(0), fp::from_int(0) });
            const int up = std::abs(fp_milli(ax.y));
            if (round ? up > 707 : up < 707) {
                if (on_end++ < 6) std::printf("  (%s: on its end or edge among the mess: %s in %s, its %s axis %.2f up)\n", when, d.id,
                                              catalog().rooms[ri].id, round ? "long" : "thin", up / 1000.f);
            }
            const float under = fp_milli(physics().cast_static(v3(X(e, 0), X(e, 1) + 0.05f, X(e, 2)), v3(0, -1, 0), milli_fp(mu(8.0f)))) / 1000.f;
            if (under > 1.25f) {
                ++too_high;
                std::printf("  (%s: a strewn book %.2f m above what is under it, in %s)\n", when, under, catalog().rooms[ri].id);
            }
            // INSIDE A STATIC (physics, 2026-11-28: three books authored part-way into a stair ramp and two unknown
            // statics trembled when woken): from 1 cm above its origin, nothing static may already be there
            // (cast from 30 cm above it: a static surface standing more than 1.5 cm above its base is one it lies inside;
            //  from 1 cm above, a cast starting in a floor tile's top or a book's own rug read as inside)
            //  (a book set on furniture on purpose, more than 45 cm above its storey's floor (the Great Lectern, a case top),
            //  is the author's placement, not the strewn mess)
            const float storey_h = X(e, 1) - 3.0f * std::floor((X(e, 1) + 0.4f) / 3.0f);
            if (storey_h < 0.45f &&
                300 - fp_milli(physics().cast_static(v3(X(e, 0), X(e, 1) + 0.30f, X(e, 2)), v3(0, -1, 0), milli_fp(mu(8.0f)))) > 15) {
                if (inside++ < 6) std::printf("  (%s: a strewn book inside something static: %s in %s at %.2f %.2f %.2f)\n", when, d.id,
                                              catalog().rooms[ri].id, X(e, 0), X(e, 1), X(e, 2));
            }
        }
        const bool reaction = !std::strcmp(catalog().rooms[ri].id, "reaction-mass");
        if (reaction)
            for (int e : mine)
                if (!on_reaction_mass_floor(X(e, 0), X(e, 2)) && outside++ < 6)
                    std::printf("  (%s: a strewn book outside the walls: %s in %s at %.2f %.2f)\n", when,
                                catalog().items[I(e)->cat].id, catalog().rooms[ri].id, X(e, 0), X(e, 2));
        // the groups (single linkage at 40 cm, as the seeded mess groups them)
        const size_t n = mine.size();
        std::vector<int> grp(n);
        for (size_t i = 0; i < n; ++i) grp[i] = int(i);
        std::function<int(int)> root = [&](int i) { return grp[i] == i ? i : grp[i] = root(grp[i]); };
        for (size_t i = 0; i < n; ++i)
            for (size_t j = i + 1; j < n; ++j)
                if (std::hypot(X(mine[i], 0) - X(mine[j], 0), X(mine[i], 2) - X(mine[j], 2)) <= 0.4f) {
                    const int a = root(int(i)), b = root(int(j));
                    if (a != b) grp[std::max(a, b)] = std::min(a, b);
                }
        int piles = 0;
        for (size_t g = 0; g < n; ++g) {
            if (root(int(g)) != int(g)) continue;
            int m = 0;
            float hi = 0.f, wide = 0.f;
            for (size_t i = 0; i < n; ++i) {
                if (root(int(i)) != int(g)) continue;
                ++m;
                // its height: above the floor (static) under it, so a book on a chair beside a heap is not the heap's
                hi = std::max(hi, fp_milli(physics().cast_static(v3(X(mine[i], 0), X(mine[i], 1) + 0.01f, X(mine[i], 2)), v3(0, -1, 0),
                                                                 milli_fp(mu(3.0f)))) / 1000.f - 0.01f);
                for (size_t j = 0; j < n; ++j)
                    if (root(int(j)) == int(g)) wide = std::max(wide, std::hypot(X(mine[i], 0) - X(mine[j], 0), X(mine[i], 2) - X(mine[j], 2)));
            }
            if (m < 4) continue;
            ++piles; ++piles_all;
            const float height = hi + 0.03f, across = wide + 0.2f;      // (half a book's thickness; a book's own breadth)
            tallest = std::max(tallest, height);
            if (height > (reaction ? 1.05f : 0.5f)) {
                ++tall_piles;
                std::printf("  (%s: a pile %.2f m high in %s, %d books:", when, height, catalog().rooms[ri].id, m);
                for (size_t i = 0; i < n; ++i)
                    if (root(int(i)) == int(g))
                        std::printf(" %s %.2f@%.2f,%.2f%s", catalog().items[I(mine[i])->cat].id,
                                    fp_milli(physics().cast_static(v3(X(mine[i], 0), X(mine[i], 1) + 0.01f, X(mine[i], 2)), v3(0, -1, 0), milli_fp(mu(3.0f)))) / 1000.f,
                                    X(mine[i], 0), X(mine[i], 2), I(mine[i])->mode == IM_LOOSE ? "" : "*");
                std::printf(")\n");
            }
            if (across <= height) { ++narrow_piles; std::printf("  (%s: a pile %.2f m across and %.2f m high in %s)\n", when, across, height, catalog().rooms[ri].id); }
        }
        if (n >= 12 && piles < 3) {
            ++rooms_short;
            std::printf("  (%s: the mess in %s: %d strewn, %d piles)\n", when, catalog().rooms[ri].id, int(n), piles);
        }
    }
    if (!before.empty()) {
        std::memcpy(bliss_snapshot_buffer(), before.data(), before.size());
        if (!bliss_snapshot_restore(int(before.size()))) {                // (as a joiner would: a fresh scene, then the state)
            load_scene();
            std::memcpy(bliss_snapshot_buffer(), before.data(), before.size());
            CHECK(bliss_snapshot_restore(int(before.size())));
        }
        g_pl = E("Librarian");
    }
    std::printf("the mess (%s): %d on end or edge, %d piles (the tallest %.2f m), %d too tall, %d narrower than tall, "
                "%d rooms short of piles, %d out of reach\n", when, on_end, piles_all, tallest, tall_piles, narrow_piles, rooms_short, too_high);
    // (physics mapped round 18's 63 to their colliders: stair ramps, table legs, posts, walls, the scribes' desk; the
    //  authoring now keeps out of every floor-level proxy, so it fails again)
    if (inside) std::printf("the mess (%s): %d strewn books inside something static\n", when, inside);
    CHECK_EQ(inside, 0);
    CHECK_EQ(outside, 0);
    CHECK_EQ(on_end, 0);
    CHECK_EQ(tall_piles, 0);
    CHECK_EQ(narrow_piles, 0);
    CHECK_EQ(rooms_short, 0);
    CHECK_EQ(too_high, 0);
}

// A QUICK SAVE LOADS AS IF NEVER SAVED (2026-12-03, the co-op soak's quick load moved books). The save is
// what quick_save writes (world_serialize), taken with books knocked into the air and the keeper holding
// the letter; the load is what quick_load does once the shell has the scene (the scene built afresh, the
// save laid over it). For 90 ticks after, every hashed component must be what the run that never saved
// has. Three fields used not to come back: MMPlayer eye_cur (the eye height a held book floats at: it came
// back 0.8 m low), MMLibrary tick_count (what runs every N ticks changed phase) and MMPlayer curse_src's
// default (0, written as no object, back as -1). The world is put back as it was after.
static bool quick_save_round_trip() {
    using namespace game;
    auto step1 = []() { const unsigned t0 = bliss_current_tick(); for (int g = 0; g < 8 && bliss_current_tick() == t0; ++g) bliss_frame(1000.0 / 30.0); };
    const int before = bliss_snapshot_write();
    if (before <= 0) { std::printf("  (quick save: snapshot failed; save_kb %d KB)\n", bliss_get_cap("save_kb")); return false; }
    const std::vector<unsigned char> as_was(bliss_snapshot_buffer(), bliss_snapshot_buffer() + before);
    for (int k = 0; k < 90; ++k) step1();                    // the house settles, the letter is put in the keeper's hand
    // ten loose books nearest the keeper, knocked up and sideways
    const u32 TI = u32(T.item);
    std::vector<std::pair<float, int>> near;
    for (u32 i = 0, n = W_comps().instance_count(TI); i < n; ++i) {
        const int e = W_comps().instance_entity(TI, i);
        const ItemState* it = I(e);
        if (!it || it->mode == IM_HELD || it->mode == IM_BAGGED || !active(e)) continue;
        const float d = std::hypot(X(e, 0) - X(g_pl, 0), X(e, 2) - X(g_pl, 2));
        if (d < 15) near.push_back({ d, e });
    }
    std::sort(near.begin(), near.end());
    for (size_t k = 0; k < near.size() && k < 10; ++k)
        world_rb_add_impulse(near[k].second, { fp::from_ratio(300 * (int(k % 3) - 1), 1000), fp::from_ratio(900, 1000), fp::from_ratio(200, 1000) });
    step1(); step1();
    const int n = world_serialize();
    bool ok = n > 0;
    std::vector<unsigned char> save;
    if (ok) save.assign(world_serialized(), world_serialized() + n);
    const int N = 90;
    std::vector<std::vector<std::vector<u64>>> kept;
    for (int k = 0; ok && k < N; ++k) { step1(); kept.push_back(state_digests()); }
    if (ok) {
        load_scene();
        ok = bliss_deserialize_now(save.data(), n) != 0;
        if (!ok) std::printf("  (quick save: the load was refused: %s)\n", world_serial_error());
    }
    g_pl = E("Librarian");
    for (int k = 0; ok && k < N; ++k) {
        step1();
        const auto d = state_digests();
        if (d != kept[size_t(k)]) {
            std::printf("  (quick save: %d ticks after the load the world is not the one that never saved)\n", k + 1);
            digests_compare(kept[size_t(k)], d);
            ok = false;
        }
    }
    load_scene();                                            // the world as it was before the check
    std::memcpy(bliss_snapshot_buffer(), as_was.data(), as_was.size());
    if (!bliss_snapshot_restore(before)) { std::printf("  (quick save: the world could not be put back)\n"); ok = false; }
    g_pl = E("Librarian");
    ticks(1);                                                // (the load's pending fold of absent copies runs here, not on the next join)
    return ok;
}

// THE FULL HOUSE'S QUICK SAVE LOADS BACK (2026-12-04: the house's saves are 11-14 MB, quick_load read into a fixed
// 4 MB and said "No quick save yet."; the round trip above never touched the file): the game's own quick save, read back as
// quick_load reads it, laid over a fresh build -- the tick it was made at, and a book moved after it is back where it lay
static bool quick_load_full_house() {
    using namespace game;
    const int before = bliss_snapshot_write();
    if (before <= 0) return false;
    const std::vector<unsigned char> as_was(bliss_snapshot_buffer(), bliss_snapshot_buffer() + before);
    int book = -1;
    float best = 1e9f;
    for (u32 i = 0, n = W_comps().instance_count(u32(T.item)); i < n; ++i) {
        const int e = W_comps().instance_entity(u32(T.item), i);
        const ItemState* it = I(e);
        if (!it || it->mode == IM_HELD || it->mode == IM_BAGGED || it->mode == IM_SLOTTED || !active(e)) continue;
        const float d = std::hypot(X(e, 0) - X(g_pl, 0), X(e, 2) - X(g_pl, 2));
        if (d < best) { best = d; book = e; }
    }
    bool ok = book >= 0;
    if (!ok) std::printf("  (quick load: no loose thing near the keeper)\n");
    const float bx = ok ? X(book, 0) : 0, by = ok ? X(book, 1) : 0, bz = ok ? X(book, 2) : 0;
    const unsigned t_saved = bliss_current_tick();
    quick_save_now();
    // THE SAVE'S VERSION (2026-12-07): the save writes it beside itself, and this build would load it
    if (quick_save_version_now() != MM_SAVE_VERSION || quick_load_refused()) {
        std::printf("  (quick load: the save's version reads %d, want %d; refused: %s)\n", quick_save_version_now(), MM_SAVE_VERSION,
                    quick_load_refused() ? quick_load_refused() : "no");
        ok = false;
    }
    const unsigned char* data = nullptr;
    const int n = ok ? quick_save_bytes(&data) : 0;
    if (ok && n <= 0) { std::printf("  (quick load: no save read back from mm/quick.sav)\n"); ok = false; }
    if (ok) {
        std::printf("quick save of the full house: %d bytes (%.1f MB)\n", n, n / 1048576.0);
        const std::vector<unsigned char> save(data, data + n);
        physics().teleport(book, Vec3fp{ milli_fp(mu(bx + 1.0f)), milli_fp(mu(by + 0.5f)), milli_fp(mu(bz)) }, W_entities().world(book).rot);
        ticks(20);                                             // the world plays on from the save
        load_scene();
        ok = bliss_deserialize_now(save.data(), n) != 0;
        if (!ok) std::printf("  (quick load: the save was refused: %s)\n", world_serial_error());
    }
    g_pl = E("Librarian");
    if (ok && (!library() || library()->save_version != MM_SAVE_VERSION)) {    // the version came back with the world
        std::printf("  (quick load: the loaded world's save_version %d, want %d)\n", library() ? library()->save_version : -1, MM_SAVE_VERSION);
        ok = false;
    }
    {   // AN OLDER SAVE LOADS (design ruling, 2026-12-11: saves load in every later build): its version file says 1, or it has none
        // (every save before version 2) -- neither is refused; only a NEWER one is
        const unsigned char one[] = { '1' };
        game::world_file_write("mm/quick.ver", one, 1);
        const char* no1 = quick_load_refused();
        game::world_file_delete("mm/quick.ver");
        const char* no0 = quick_load_refused();
        char v[12];
        int vn = std::snprintf(v, sizeof(v), "%d", MM_SAVE_VERSION + 1);
        game::world_file_write("mm/quick.ver", reinterpret_cast<const unsigned char*>(v), vn);
        const char* newer = quick_load_refused();
        vn = std::snprintf(v, sizeof(v), "%d", MM_SAVE_VERSION);
        game::world_file_write("mm/quick.ver", reinterpret_cast<const unsigned char*>(v), vn);
        if (no1 || no0 || !newer || !std::strstr(newer, "newer version") || quick_load_refused()) {
            std::printf("  (quick load: a version-1 save: %s; one with no version: %s; a newer one: %s; this version's: %s)\n",
                        no1 ? no1 : "loads", no0 ? no0 : "loads", newer ? newer : "LOADS", quick_load_refused() ? quick_load_refused() : "loads");
            ok = false;
        }
    }
    {   // A SAVE THIS BUILD CANNOT READ IS REFUSED BEFORE ANYTHING CHANGES (2026-12-08): this version's file
        // beside bytes the engine will not read -- the title's Continue says so and keeps the title up
        const unsigned char* d = nullptr;
        const int sn = quick_save_bytes(&d);
        const std::vector<unsigned char> keep(d, d + (sn > 0 ? sn : 0));
        const unsigned char junk[] = { 'n', 'o', 't', ' ', 'a', ' ', 's', 'a', 'v', 'e' };
        game::world_file_write("mm/quick.sav", junk, int(sizeof(junk)));
        const char* bad = quick_load_refused();
        if (!keep.empty()) game::world_file_write("mm/quick.sav", keep.data(), int(keep.size()));
        std::printf("  (quick load: an unreadable save: %s)\n", bad ? bad : "LOADS");
        if (!bad || !std::strstr(bad, "can't be read") || keep.empty() || quick_load_refused()) ok = false;
    }
    if (ok) {
        if (bliss_current_tick() != t_saved) { std::printf("  (quick load: tick %u, saved at %u)\n", bliss_current_tick(), t_saved); ok = false; }
        const float moved = std::sqrt((X(book, 0) - bx) * (X(book, 0) - bx) + (X(book, 1) - by) * (X(book, 1) - by) + (X(book, 2) - bz) * (X(book, 2) - bz));
        if (moved > 0.02f) { std::printf("  (quick load: %s is %.2f m from where it lay at the save)\n", object_name(book), moved); ok = false; }
    }
    load_scene();                                            // the world as it was before the check
    std::memcpy(bliss_snapshot_buffer(), as_was.data(), as_was.size());
    if (!bliss_snapshot_restore(before)) { std::printf("  (quick load: the world could not be put back)\n"); ok = false; }
    g_pl = E("Librarian");
    ticks(1);
    return ok;
}

// A CO-OP SAVE LOADED ALONE (2026-12-03; physics' quick-load soak): a copy that held a book at the save is not there
// at the load -- it leaves as a leaving joiner does, and the book lands where it stood: not held, in the world, near it
static bool absent_copy_on_load() {
    using namespace game;
    const int before = bliss_snapshot_write();
    if (before <= 0) return false;
    const std::vector<unsigned char> as_was(bliss_snapshot_buffer(), bliss_snapshot_buffer() + before);
    bool ok = simulacrum_join(1) >= 0;
    if (!ok) std::printf("  (a co-op load: simulacrum_join(1) refused)\n");
    ticks(2);
    const int sim = body_for_slot(1);
    if (ok && sim < 0) std::printf("  (a co-op load: no body for slot 1 after the join)\n");
    ok = ok && sim >= 0;
    int book = -1;
    float best = 1e9f;
    for (u32 i = 0, n = W_comps().instance_count(u32(T.item)); ok && i < n; ++i) {
        const int e = W_comps().instance_entity(u32(T.item), i);
        const ItemState* it = I(e);
        if (!it || it->mode != IM_LOOSE || !active(e) || it->cat < 0 || !catalog().items[it->cat].is_book) continue;
        const float dd = std::hypot(X(e, 0) - X(g_pl, 0), X(e, 2) - X(g_pl, 2));
        if (dd < best) { best = dd; book = e; }
    }
    if (ok && book < 0) std::printf("  (a co-op load: no loose, active book in the world)\n");
    ok = ok && book >= 0;
    if (ok) {
        world_cmd_game(OP_GOTO, sim, int(X(book, 0) * 1000) + 600, int(X(book, 1) * 1000), int(X(book, 2) * 1000), 0);
        ticks(2);
        world_cmd_game(OP_GRAB, sim, book, 0, 0, 0);
        ticks(4);
        ok = P(sim) && P(sim)->held == book;
        if (!ok) std::printf("  (a co-op load: the copy did not take the book)\n");
    }
    const float sx = ok ? X(sim, 0) : 0.f, sz = ok ? X(sim, 2) : 0.f;
    std::vector<unsigned char> save;
    if (ok) {
        const int n = world_serialize();
        ok = n > 0;
        if (!ok) std::printf("  (a co-op load: the save failed: %s)\n", world_serial_error());
        if (ok) save.assign(world_serialized(), world_serialized() + n);
    }
    if (ok) {
        load_scene();
        ok = bliss_deserialize_now(save.data(), int(save.size())) != 0;
        if (!ok) std::printf("  (a co-op load: the load was refused: %s)\n", world_serial_error());
        {                                                    // (as loaded, before the first tick: what the save brought back)
            const ItemState* it0 = I(book);
            const int b1 = body_for_slot(1);
            std::printf("  (a co-op load, as loaded: copy body %d holding %d; the book mode %d holder %d active %d)\n",
                        b1, b1 >= 0 && P(b1) ? P(b1)->held : -9, it0 ? int(it0->mode) : -9, it0 ? it0->holder : -9, int(active(book)));
        }
        ticks(4);
        g_pl = E("Librarian");
        const ItemState* it = I(book);
        const bool gone = body_for_slot(1) < 0;
        const bool down = it && it->mode != IM_HELD && it->holder < 0 && active(book);
        const float off = std::hypot(X(book, 0) - sx, X(book, 2) - sz);
        std::printf("a co-op save loaded alone: the copy %s, its book %s, %.2f m from where it stood (mode %d holder %d active %d)\n",
                    gone ? "left" : "STILL HERE", down ? "set down" : "STILL HELD", off,
                    it ? int(it->mode) : -9, it ? it->holder : -9, int(active(book)));
        ok = ok && gone && down && off < 1.5f;
    }
    load_scene();
    std::memcpy(bliss_snapshot_buffer(), as_was.data(), as_was.size());
    if (!bliss_snapshot_restore(before)) { std::printf("  (a co-op load: the world could not be put back)\n"); ok = false; }
    g_pl = E("Librarian");
    ticks(1);                                                // (the load's pending fold of absent copies runs here, not on the next join)
    return ok;
}

// FLOOR ROOMS (2026-12-03, opt-in: MM_FLOOR_ROOMS=1): the loose books of each room, with only that room awake (every other Region held
// dormant, as when one player is in it): any book that sinks more than 0.3 m below its start and below its floor.
// A book whose tree is the awake room's but whose floor belongs to a dormant one (the room-ownership bug) falls here.
static void floor_rooms() {
    using namespace game;
    const float UPM = float(UNITS_PER_METRE);
    auto v3 = [](float x, float y, float z) { return Vec3fp{ milli_fp(mu(x)), milli_fp(mu(y)), milli_fp(mu(z)) }; };
    auto step1 = []() { const unsigned t0 = bliss_current_tick(); for (int g = 0; g < 8 && bliss_current_tick() == t0; ++g) bliss_frame(1000.0 / 30.0); };
    const int TR = W_comps().find_type("Region");
    if (TR < 0) { std::printf("FLOORROOMS: no Region type\n"); return; }
    std::vector<int> regions;
    for (u32 i = 0; i < W_comps().instance_count(u32(TR)); ++i) regions.push_back(W_comps().instance_entity(u32(TR), i));
    const u32 TI = u32(T.item);
    const int SETTLE = std::getenv("MM_FR_TICKS") ? std::atoi(std::getenv("MM_FR_TICKS")) : 120;
    int total_books = 0, total_sunk = 0;
    auto under = [&](int e, int root) { for (int p = e; p >= 0 && p != 0; p = W_entities().parent(p)) if (p == root) return true; return false; };
    for (size_t r = 0; r < regions.size(); ++r) {
        for (size_t j = 0; j < regions.size(); ++j) world_region_set_control(regions[j], j == r ? 1000 : 2000);
        step1(); step1();
        struct B { int e; float x, y, z, floor_top; };
        std::vector<B> books;
        for (u32 i = 0, n = W_comps().instance_count(TI); i < n; ++i) {
            const int e = W_comps().instance_entity(TI, i);
            const ItemState* it = I(e);
            if (!it || it->mode == IM_HELD || it->mode == IM_BAGGED || it->mode == IM_SLOTTED || !active(e)) continue;
            if (!under(e, regions[r])) continue;                       // this room's books (its tree)
            B b{ e, X(e, 0), X(e, 1), X(e, 2), -999.f };
            WorldPhysHit h;
            if (world_phys_raycast(v3(b.x, b.y + 0.3f, b.z), v3(0, -1, 0), milli_fp(mu(40.f)), 1u, &h, -1)) b.floor_top = b.y + 0.3f - fp_milli(h.t) / 1000.f / UPM;
            books.push_back(b);
        }
        int sunk = 0;
        for (int k = 0; k < SETTLE; ++k) step1();
        for (const B& b : books)
            if (X(b.e, 1) < b.y - 0.3f && X(b.e, 1) < b.floor_top - 0.2f) {
                if (sunk < 5) std::printf("FLOORROOMS:   %s: %s (e %d) sank from %.3f to %.3f at %.2f %.2f (floor top seen %.3f)\n",
                                          object_name(regions[r]), object_name(b.e), b.e, b.y, X(b.e, 1), b.x, b.z, b.floor_top);
                ++sunk;
            }
        total_books += int(books.size()); total_sunk += sunk;
        if (sunk) std::printf("FLOORROOMS: %s: %d of %zu loose books sank\n", object_name(regions[r]), sunk, books.size());
    }
    CHECK_EQ(total_sunk, 0);
    std::printf("FLOORROOMS: %zu rooms, one awake at a time for %d ticks: %d of %d loose books sank\n", regions.size(), SETTLE, total_sunk, total_books);
}

// THE HEARTH HALL'S BANNOCKS (hinted): bere meal, salt and buttermilk on the girdle, the recipe read. The hearth lit before
// (section 15, or MM_SLICE_JUMP=hearth-hall alone)
static void hearth_bannocks() {
    // hearth-hall.bannocks (hinted): bere meal, salt and buttermilk on the girdle, the recipe read
    use(E("Salt Bin"));
    CHECK(bal("salt") >= 1);
    const int girdle = E("The Girdle"), meal = item_named("hearth-hall.bere-meal"), milk = item_named("hearth-hall.buttermilk");
    // A CROWDED STATION (round 41: the station took the first 16 loose things in reach, whatever they were): 40 loose things
    // earlier in entity order than the meal laid round the girdle first; it must still find the two it can use
    {
        auto& comps = game::W_comps();
        const i32 meal_k = comps.instance_index(u32(T.item), meal);
        int crowd = 0;
        for (u32 i = 0, m = comps.instance_count(u32(T.item)); i < m && crowd < 40 && i32(i) < meal_k; ++i) {
            const int ie = comps.instance_entity(u32(T.item), i);
            const auto* st = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
            if (ie == meal || ie == milk || st->mode != IM_LOOSE || !in_world(ie) || room_of(ie) != room_of(girdle)) continue;
            const float a = float(crowd) * 0.157f, r = 0.35f + 0.012f * float(crowd);
            item_to_room_of(ie, girdle);
            physics().teleport(ie, world_pos(girdle) + Vec3fp{ milli_fp(mu(r * std::cos(a))), milli_fp(mu(0.15f)), milli_fp(mu(r * std::sin(a))) },
                               game::W_entities().world(ie).rot);
            ++crowd;
        }
        ticks(10);
        std::printf("  (girdle crowded: %d loose things earlier in entity order than the meal laid in its reach)\n", crowd);
    }
    set_by(girdle, meal);
    set_by(girdle, milk);
    // EVERY CANDIDATE AT ONCE (round 41's two re-gates, the first runs to reach this: the girdle never baked; it can be
    // the keeper out of reach, the meal or milk off the girdle or not loose, the recipe's needs (the fire, the read,
    // already baked), the salt): printed at each use while it has not baked
    const int recipe_book = item_named("for-you-if-you-ever-eat"), kitchen = item_named("a-kitchen-book-of-the-northern-isles");
    auto girdle_diag = [&](const char* when) {
        if (flag("bannocks-baked")) return;
        const UseState* gu = U(girdle);
        const int ai = catalog().find_action_hash(fact_hash("hearth-hall.bannocks"));
        std::printf("  (girdle %s: the last word \"%s\"; the keeper %.2f m from it (reach %.2f + its radius %.2f); salt %d, hearth-lit %d, "
                    "needs %d; the recipe read %d, the kitchen book read %d; held %d, reading %d)\n", when, message_text(0, nullptr), dist(g_pl, girdle),
                    float(P(g_pl)->reach) / 1000.f, gu ? float(gu->radius) / 1000.f : -1.f, int(bal("salt")), int(flag("hearth-lit")),
                    ai >= 0 ? int(world_cond(catalog().actions[ai].needs)) : -1,
                    recipe_book >= 0 ? int((I(recipe_book)->flags & IF_READ) != 0) : -1, kitchen >= 0 ? int((I(kitchen)->flags & IF_READ) != 0) : -1,
                    int(P(g_pl)->held), int(P(g_pl)->reading));
        {   // WHAT LIES IN THE GIRDLE'S REACH (the jump-in: both inputs 0.64-0.71 m off, loose, yet "Nothing on the press makes
            // anything yet."; the station took the first 16 loose things in reach): how many, and where the meal and milk fall
            auto& comps = game::W_comps();
            int n = 0, at_meal = -1, at_milk = -1;
            std::string first;
            for (u32 i = 0, m = comps.instance_count(u32(T.item)); i < m; ++i) {
                const int ie = comps.instance_entity(u32(T.item), i);
                const auto* st = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
                if (!in_world(ie) || (st->flags & IF_SPENT) || (st->mode != IM_LOOSE && st->mode != IM_FALLING)) continue;
                if (dist(ie, girdle) > (gu ? float(gu->radius) / 1000.f : 1.4f)) continue;
                if (ie == meal) at_meal = n;
                if (ie == milk) at_milk = n;
                if (n < 24) { first += n ? ", " : ""; first += catalog().items[st->cat].id; }
                ++n;
            }
            std::printf("    (in its reach, loose: %d; the meal %d-th, the buttermilk %d-th (the old station took the first 16); %s)\n",
                        n, at_meal, at_milk, first.c_str());
        }
        for (int it : { meal, milk })
            std::printf("    %s: in the world %d, mode %d, flags 0x%x, %.2f m from the girdle (at %.2f %.2f %.2f; the girdle %.2f %.2f %.2f), room %d (the girdle's %d)\n",
                        catalog().items[I(it)->cat].id, int(in_world(it)), int(I(it)->mode), unsigned(I(it)->flags), dist(it, girdle),
                        X(it, 0), X(it, 1), X(it, 2), X(girdle, 0), X(girdle, 1), X(girdle, 2), room_of(it), room_of(girdle));
    };
    girdle_diag("set by it, before any use");
    use(girdle);
    girdle_diag("used before the recipe is read");
    CHECK(!flag("bannocks-baked"));                       // nobody's recipe read yet
    read_book(recipe_book);
    girdle_diag("the recipe read, before the use");
    use(girdle);
    ticks(2);
    girdle_diag("used with the recipe read");
    CHECK(flag("bannocks-baked"));
    CHECK(solved("hearth-hall.bannocks"));
    CHECK(active(E("Bannocks on the Girdle")));
    CHECK((I(meal)->flags & IF_SPENT) && (I(milk)->flags & IF_SPENT));
}

// ---- 27. the Loop Stack: Fasten (no ribbon); the New Year's page; the bare sill; the year turns ----
// (a function of its own, so a run can jump in at it: loop_stack_jump_in)
static void section_loop_stack() {
        through("Iron Door (lead stack)");
        through("Iron Door: Loop");
        CHECK(room_of(g_pl) == E("Room: Cellar Archive"));          // Fasten not known: the door holds (design ruling)
        // recursive: a Loop book set down outside its Stack (a stray, found before Fasten) is back where it was picked
        // up, until Fasten is known
        auto out_and_back = [&](int b) {
            fetch(b);
            const float x0 = float(I(b)->home_x) / 1000.f / float(UNITS_PER_METRE), z0 = float(I(b)->home_z) / 1000.f / float(UNITS_PER_METRE);
            put_player(X(g_pl, 0) + 2.0f, X(g_pl, 2));
            bring_held_along(P(g_pl), g_pl);
            ticks(1);
            game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
            ticks(2);
            const float d = std::sqrt((X(b, 0) - x0) * (X(b, 0) - x0) + (X(b, 2) - z0) * (X(b, 2) - z0));
            return d;
        };
        const int d1 = item_named("diary-of-adele-rochat-1");
        CHECK(out_and_back(d1) < 0.3f);
        {   // THE BAG COUNTS AS HELD (design ruling, 2026-11-27; writing forbidden.md): a Loop book will not go in a bag, until Fasten
            if (P(g_pl)->bag_slots < 1) P(g_pl)->bag_slots = 4;
            fetch(d1);
            game::world_cmd_game(OP_BAG_PUT, g_pl, 0, 0, 0, 0);
            ticks(2);
            CHECK(I(d1)->mode != IM_BAGGED && P(g_pl)->held == d1);
            game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
            ticks(2);
        }
        learn("fasten", 3);
        // handled once its Stack is FOUND and Fasten known (the Closed Stacks ruling): through the door that opens on
        // Fasten, and back out to the Cellar to set the stray down outside its Stack
        through("Iron Door: Loop");
        CHECK(room_of(g_pl) == E("Room: Loop Stack"));
        ticks(2);
        through("Iron Door (loop stack)");
        CHECK(room_of(g_pl) == E("Room: Cellar Archive"));
        CHECK(out_and_back(d1) > 1.0f);
        fetch(d1);
        game::world_cmd_game(OP_BAG_PUT, g_pl, 0, 0, 0, 0);
        ticks(2);
        CHECK(I(d1)->mode == IM_BAGGED);                          // handled: it goes in
        game::world_cmd_game(OP_BAG_TAKE, g_pl, -1, 0, 0, 0);
        ticks(1);
        game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
        ticks(2);
        through("Iron Door: Loop");                                  // Fasten known: the door opens on it
        CHECK(room_of(g_pl) == E("Room: Loop Stack"));
        ticks(2);
        CHECK(room_open("loop-stack"));
        // new-year (E): the later diary on the desk, its New Year's page torn
        use(E("The New Year's Page"));
        CHECK(!flag("new-year-torn"));
        const int d2 = item_named("diary-of-adele-rochat-2");
        fetch(d2); place(E("Diary Desk")); ticks(1);
        use(E("The New Year's Page"));
        ticks(2);
        CHECK(flag("new-year-torn") && !solved("loop-stack.new-year"));   // torn: the book's 31 December has it sewn back in
        CHECK(I(d2)->flags & IF_PAGE_OUT);
        fetch(d2);                                                   // MEND it, in the hand (Mend known since the Bindery)
        game::world_cmd_game(OP_CAST, g_pl, int(fact_hash("mend")), d2, 0, 0);
        ticks(2);
        CHECK(flag("diary-of-adele-rochat-2.sewn") && !(I(d2)->flags & IF_PAGE_OUT));
        CHECK(solved("loop-stack.new-year"));
        CHECK(shelve("diary-of-adele-rochat-2", true));
        // snowless-sill (H): the card on the clear sill read, and put back
        read_book(item_named("the-rite-card"));
        ticks(1);
        CHECK(!solved("loop-stack.snowless-sill"));
        CHECK(shelve("the-rite-card"));
        ticks(2);
        CHECK(solved("loop-stack.snowless-sill"));
        // year-turns (S): every Loop book shelved, the two flung out on the night (the June diary, the almanac) too
        CHECK_EQ(shelve_room("loop-stack"), 0);
        ticks(2);
        CHECK_EQ(room_pct("loop-stack"), 100);
        CHECK(solved("loop-stack.year-turns") && flag("year-turned"));
        CHECK(!active(E("Loop Snow")));                           // the snow melted off the sills, and stays melted
}
// JUMP IN AT THE LOOP STACK (round 41: a try at room 27 cost the full gate, 112 minutes): every run writes the world
// as section 27 begins (rooms 1-26 really played, the strays really set) to MM_SLICE_SAVE_LOOP, else build/slice-snapshots/
// 27-loop-stack.snap; MM_SLICE_FROM_LOOP=<that file> loads the scene, puts that world back (as a joiner would) and plays
// section 27 alone, with its room checks. A snapshot is only good for the build whose components wrote it
static const char* loop_snap_path() {
    const char* e = std::getenv("MM_SLICE_SAVE_LOOP");
    return e && *e ? e : MM_PROJECT_DIR "/../build/slice-snapshots/27-loop-stack.snap";
}
static void snapshot_save_to(const char* what, const char* path) {
    const int n = bliss_snapshot_write();
    if (n <= 0) { std::printf("  (%s snapshot: write failed; save_kb %d KB)\n", what, bliss_get_cap("save_kb")); return; }
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    FILE* f = std::fopen(path, "wb");
    if (!f) { std::printf("  (%s snapshot: cannot write %s)\n", what, path); return; }
    const size_t w = std::fwrite(bliss_snapshot_buffer(), 1, size_t(n), f);
    std::fclose(f);
    std::printf("  (%s snapshot: %d bytes to %s%s; tick %lld)\n", what, n, path, w == size_t(n) ? "" : " -- SHORT WRITE", g_tick_n);
}
static bool snapshot_restore_from(const char* where, const char* path) {
    std::vector<unsigned char> snap;
    if (FILE* f = std::fopen(path, "rb")) {
        unsigned char buf[65536];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) snap.insert(snap.end(), buf, buf + n);
        std::fclose(f);
    }
    std::printf("mm_slice: jumping in at %s from %s (%zu bytes)\n", where, path, snap.size());
    CHECK(!snap.empty());
    if (snap.empty()) return false;
    std::memcpy(bliss_snapshot_buffer(), snap.data(), snap.size());
    const bool ok = bliss_snapshot_restore(int(snap.size()));
    CHECK(ok);
    g_pl = E("Librarian");
    ticks(2);
    return ok;
}
static void loop_stack_save() { snapshot_save_to("loop-stack", loop_snap_path()); }
static int loop_stack_jump_in(const char* path) {
    if (!snapshot_restore_from("the Loop Stack", path)) return g_fail;
    std::printf("mm_slice: section '27 (jumped in)': loop-stack at %d %%\n", room_pct("loop-stack"));
    g_section = "27 (jumped in)"; g_section_t0 = slice_now_s();
    section_loop_stack();
    for (const char* r : ACT4_ROOMS) CHECK_EQ(room_pct(r), 100);
    if (room_pct("loop-stack") != 100) report_room("loop-stack");
    purity_check(); std::printf("mm_slice: %d checks, %d failed (jumped in at the Loop Stack)\n", g_checks, g_fail);
    return g_fail;
}

// JUMP IN AT THE TURNING (round 41's gate on 64267074: its one failure was in the Turning, 173 minutes in): every
// run writes the world as the Turning section begins (rooms 1-31 played, the wheel turned) to MM_SLICE_SAVE_TURNING, else
// build/slice-snapshots/turning.snap; MM_SLICE_FROM_TURNING=<that file> puts that world back and plays the rest from the
// Turning on (the bridge into NG+, the late joiner, save/load/replay, the NG+ handover, a seeded mess). A snapshot is only
// good for the build whose components wrote it
static int slice_from_turning();
static int old_saves_load();
static void rooms_started_far();
static void house_slot_ids();
static void shelf_id_rows();
static void flett_gallery_reseat();
// AN IDLE KEEPER FALLS WHEN THE FLOOR GOES (found by the trapdoor check): the keeper and a co-op
// copy stand still on the closed Undercroft trapdoor, then it opens as its puzzle opens it (vestibule.trapdoor-opens:
// the leaf deactivated, the open one activated) with no key pressed by either. Both must drop down the shaft -- gravity
// and the ground check were applied only while a body walked, so they hung in the air until a key was pressed
// EVERY PLACE THE GAME PUTS A KEEPER IS ON THE GROUND (the idle fall's gate review): a door's arrival point (its threshold,
// `spawn` in front along its -Z, at the door's own height: mm_hands.cpp's through) and the keeper's start must have
// floor under them within a step -- else a keeper arriving there drops (and before the idle fall, hung in the air until
// a key was pressed). Each one that has not is named, with how far down the floor is
static void arrivals_survey() {
    auto& comps = game::W_comps();
    // (stood there, as a traveller is: the room under it wakes with a body in it -- a sleeping room has no colliders to
    //  ask -- and a keeper with no floor under it drops within the ticks)
    auto floor_gap = [&](const Vec3fp& at, float* gap) {
        const float ax = float(fp_milli(at.x)) / 1000.f / UNITS_PER_METRE, ay = float(fp_milli(at.y)) / 1000.f / UNITS_PER_METRE,
                    az = float(fp_milli(at.z)) / 1000.f / UNITS_PER_METRE;
        put_player3(ax, ay, az, 0);
        ticks(15);                                            // (half a second: a fall of over a metre)
        *gap = ay - X(g_pl, 1);
        return *gap < 0.3f;
    };
    int doors = 0, bad = 0;
    for (u32 i = 0, n = T.door >= 0 ? comps.instance_count(u32(T.door)) : 0; i < n; ++i) {
        const int e = comps.instance_entity(u32(T.door), i);
        const auto* d = static_cast<const DoorState*>(comps.instance_state(u32(T.door), i));
        bool paired = false;                                   // an arrival only where the other end exists
        for (u32 j = 0; j < n && !paired; ++j) {
            const auto* o = static_cast<const DoorState*>(comps.instance_state(u32(T.door), j));
            paired = j != i && o->door == d->door && o->end != d->end;
        }
        if (!paired) continue;
        ++doors;
        const bliss::Transform& w = game::W_entities().world(e);
        const Vec3fp back = bliss::q_rotate(w.rot, Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(-1) });
        Vec3fp at = w.pos + back * milli_fp(d->spawn);
        at.y = w.pos.y;
        float gap = 0.f;
        if (!floor_gap(at, &gap)) {
            ++bad;
            std::printf("  (an arrival in the air: through to %s, the keeper arrives at %.2f %.2f %.2f and drops %.2f m in half a second)\n",
                        object_name(e), float(fp_milli(at.x)) / 1000.f / UNITS_PER_METRE, float(fp_milli(at.y)) / 1000.f / UNITS_PER_METRE,
                        float(fp_milli(at.z)) / 1000.f / UNITS_PER_METRE, gap);
        }
    }
    put_player(X(E("Room: Vestibule"), 0), X(E("Room: Vestibule"), 2));
    ticks(2);
    std::printf("arrivals: %d door arrivals, %d with no floor under them\n", doors, bad);
    CHECK_EQ(bad, 0);                                          // no door puts the keeper in the air
}
// A KEEPER AGAINST A BOOKCASE STAYS ON THE FLOOR (the ground check's ray hits at once when it starts inside something solid,
// which reads as ground a step up; and a case's shelves are less than a step apart: each tick a step, and the keeper is on
// the case's top). Walked into the Vestibule's cases
// at five angles and left standing there, a keeper never leaves the floor; and one PUT inside a case, as a load onto a moved
// layout could, is not lifted while still
static void pressed_to_case_check() {
    auto& comps = game::W_comps();
    const int vest = E("Room: Vestibule");
    std::vector<int> low;
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        const int se = comps.instance_entity(u32(T.slot), i);
        const SlotRule* r = slot_rule(S(se)->rule_idx);
        if (r && r->kind == RULE_SHELF && X(se, 1) < 1.2f && room_of(se) == vest) low.push_back(se);
    }
    CHECK(low.size() >= 20);
    if (low.size() < 20) return;
    int presses = 0, touched = 0;
    float high = 0.f, put_high = 0.f;
    for (int k = 0; k < 8; ++k) {
        const int se = low[low.size() * size_t(k) / 8];
        for (int a = -60; a <= 60; a += 30) {
            go_to(se);
            const float x0 = X(g_pl, 0), z0 = X(g_pl, 2);
            const float yaw = std::atan2(X(se, 0) - x0, X(se, 2) - z0) * 57.29578f + float(a);
            walk(1, 0, yaw, 40);                               // into it, sliding along it, for over a second
            const float moved = std::hypot(X(g_pl, 0) - x0, X(g_pl, 2) - z0);
            if (moved < 2.5f) ++touched;                       // (a free walk of 40 ticks is over 3 m: it met the case)
            high = std::max(high, X(g_pl, 1));
            ticks(20);                                         // and left there, no key pressed
            high = std::max(high, X(g_pl, 1));
            ++presses;
        }
        put_player3(X(se, 0), 0.f, X(se, 2));                  // put inside the case
        ticks(20);
        put_high = std::max(put_high, X(g_pl, 1));
    }
    std::printf("a keeper pressed to the Vestibule's cases: %d presses (%d stopped by one), the highest %.3f m; put inside one and still, %.3f m\n",
                presses, touched, high, put_high);
    CHECK(touched > presses / 2);
    CHECK(high < 0.39f);                                       // (a step up at most: a plinth, a book on the floor)
    CHECK(put_high < 0.07f);                                   // (no step up without a key: not the plinth, not a shelf)
    put_player(X(vest, 0), X(vest, 2));
    ticks(2);
}
static void idle_fall_check() {
    // (standing at every door's arrival takes hours of the house's day: the clock is put back as these end, so a later check
    //  that waits for an hour -- the dusk line's beam -- starts from the hour it always has)
    struct ClockKept {
        decltype(LibraryState::clock_ticks) at = library()->clock_ticks;
        ~ClockKept() {
            LibraryState* lib = library();
            std::printf("the idle keeper's checks: the house's clock ran from %02d:00 to %02d:00, and is put back\n", int(clock_now(clock_rules(), at).hour),
                        int(clock_now(clock_rules(), lib->clock_ticks).hour));
            lib->clock_ticks = at;
        }
    } kept;
    arrivals_survey();
    pressed_to_case_check();
    const int td = E("Undercroft Trapdoor"), open_leaf = E("Undercroft Trapdoor (open)");
    CHECK(td >= 0 && open_leaf >= 0 && active(td) && !active(open_leaf));
    if (td < 0 || open_leaf < 0) return;
    CHECK(simulacrum_join(1) >= 0);
    ticks(2);
    const int sim = body_for_slot(1);
    CHECK(sim >= 0);
    if (sim < 0) return;
    put_player3(X(td, 0), 0.3f, X(td, 2) + 1.2f, 0);              // the keeper on the leaf (it runs 1.8 m from its hinge)
    game::world_set_pos_milli(sim, mu(X(td, 0)), mu(0.3f), mu(X(td, 2) + 0.6f));   // the copy beside it, idle too
    P(sim)->vy = 0;
    game::world_cmd_game(OP_INTENT, sim, pack_intent(0, 0, false), 0, 0, 0);
    ticks(10);
    const float k0 = X(g_pl, 1), s0 = X(sim, 1);
    CHECK(k0 > -0.1f && s0 > -0.1f);                              // the closed leaf holds them both
    object_shown_set(td, false);                                  // the trapdoor opens under them
    object_shown_set(open_leaf, true);
    ticks(60);                                                    // two seconds, nobody touching a key
    const float k1 = X(g_pl, 1), s1 = X(sim, 1);
    // (the shaft open under the leaf? A scene whose Vestibule ground is one box over its floor covers the shaft too, and
    //  the keepers rightly stand on it: then the trapdoor's fall cannot be checked here, and the mid-air check below
    //  carries the fix alone)
    game::WorldPhysHit under{};
    const bool floored = game::world_phys_raycast(Vec3fp{ milli_fp(mu(X(td, 0))), milli_fp(mu(0.3f)), milli_fp(mu(X(td, 2) + 0.9f)) },
                                                  Vec3fp{ fp::from_int(0), fp::from_int(-1), fp::from_int(0) }, milli_fp(mu(1.0f)), 1u, &under, -1);
    std::printf("an idle keeper over the opened trapdoor: the keeper %.2f m -> %.2f m, the co-op copy %.2f m -> %.2f m%s\n", k0, k1, s0, s1,
                floored ? " (the shaft is floored in this scene: the Vestibule's ground covers it -- not checked)" : "");
    // (each leaves the leaf's height for what is under it: the shaft holds the hatch spiral, whose top tread is only a step
    //  down by the hinge -- a trial merge with the opened shaft: the keeper 2.23 m down, the copy 0.13 m onto the spiral)
    if (!floored) {
        CHECK(k1 < k0 - 0.1f);
        CHECK(s1 < s0 - 0.1f);
    }
    // (put back: the trapdoor closed, the copy gone, the keeper in the Vestibule)
    object_shown_set(open_leaf, false);
    object_shown_set(td, true);
    simulacrum_leave(1);
    put_player(X(E("Room: Vestibule"), 0), X(E("Room: Vestibule"), 2));
    ticks(2);
    // LET GO IN MID-AIR (any scene): the keeper 3 m above the Vestibule's floor with no key pressed must come down
    put_player3(X(E("Room: Vestibule"), 0), 3.0f, X(E("Room: Vestibule"), 2), 0);
    const float a0 = X(g_pl, 1);
    ticks(45);
    const float a1 = X(g_pl, 1);
    std::printf("an idle keeper let go 3 m up in the Vestibule: %.2f m -> %.2f m\n", a0, a1);
    CHECK(a1 < a0 - 1.0f);
    put_player(X(E("Room: Vestibule"), 0), X(E("Room: Vestibule"), 2));
    ticks(2);
}
#include "slice_stuck.inc"
#include "slice_labels.inc"
#include "slice_lid.inc"
#include "slice_reach.inc"
#include "slice_walk.inc"
#include "slice_names.inc"
#include "slice_prompts.inc"
// WHAT THE CROSSHAIR IS ON IS WHAT IS PICKED, and a book is in the hands at its own size (the v0.1.2 playtest: a red book
// lying on a case box was offered while the box was squarely under the crosshair; case boxes stood inside each other)
namespace mm { char hold_form_of(int e); const char* reading_layout_of(int e); }   // (mm_player.cpp)
static void pick_and_size_check() {
    auto& comps = game::W_comps();
    auto& ents = game::W_entities();
    // ---- REACTION MASS'S VOLUMES (art's SM_Vol_X_<Style>_<mm>): 300 mm tall, 220 deep, as thick as the name's last number ----
    {
        int book = -1, f_mesh = -1;
        const bliss::ComponentTypeDef& td = comps.type(u32(T.mesh));
        for (u32 i = 0; i < td.field_count; ++i) if (td.fields[i].name && !std::strcmp(td.fields[i].name, "mesh")) f_mesh = int(i);
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n && book < 0; ++i) {
            const int e = comps.instance_entity(u32(T.item), i);
            if (comps.has(u32(T.mesh), e) && I(e)->cat >= 0 && catalog().items[I(e)->cat].is_book) book = e;
        }
        CHECK(book >= 0 && f_mesh >= 0);
        if (book >= 0 && f_mesh >= 0) {
            const i32 was = comps.get_field(u32(T.mesh), book, u32(f_mesh));
            for (const auto& [mesh, mm] : std::vector<std::pair<const char*, int>>{ { "SM_Vol_X_Plated_35", 35 }, { "SM_Vol_X_Strapped_20", 20 },
                                                                                    { "SM_Vol_X_Cased_55", 55 }, { "SM_Vol_X_FieldManual_15", 15 } }) {
                comps.set_field(u32(T.mesh), book, u32(f_mesh), i32(game::W_table().add_str(mesh)));
                i32 h = 0, d = 0, w = 0;
                CHECK(book_fit_size(book, &h, &d, &w));
                if (h != 300 || d != 220 || w != mm) std::printf("  (%s sizes %d x %d x %d mm)\n", mesh, h, d, w);
                CHECK(h == 300 && d == 220 && w == mm);
                CHECK_EQ(int(hold_form_of(book)), int('q'));                    // held as the quarto, every style
                CHECK(!std::strcmp(reading_layout_of(book), "reading_quarto"));   // read on the quarto's page
            }
            comps.set_field(u32(T.mesh), book, u32(f_mesh), was);
        }
    }
    // ---- every item has its box, none past the ray's bound; every book's size in the hands is its box's ----
    {
        int none = 0, wrong = 0, books = 0, table = 0;
        float far_ = 0.f;
        std::unordered_set<std::string> kinds;
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
            const int e = comps.instance_entity(u32(T.item), i);
            ItemBox b;
            if (!item_box(e, &b)) {                         // (a room asleep keeps no bodies: there the shelves' table is the size)
                if (in_world(e) && none++ < 5) std::printf("  (no box: %s)\n", object_name(e));
                const char* m = game::W_table().get_str(u32(comps.get_field(u32(T.mesh), e, 0)));
                i32 h = 0, d = 0, w = 0;
                if ((!std::strncmp(m, "SM_Book_", 8) || !std::strncmp(m, "SM_Vol_", 7)) && book_fit_size(e, &h, &d, &w)) {
                    float t = 0, tall = 0;
                    held_size(e, &t, &tall);
                    ++table;
                    if ((std::fabs(t - float(w) / 1000.f) > 0.0015f || std::fabs(tall - float(h) / 1000.f) > 0.0015f) && wrong++ < 8)
                        std::printf("  (%s, asleep, is held as %.0f x %.0f mm, want %d x %d)\n", m, t * 1000, tall * 1000, w, h);
                }
                continue;
            }
            const float h[3] = { b.half.x.to_float_presentation_only(), b.half.y.to_float_presentation_only(), b.half.z.to_float_presentation_only() };
            const float up = ents.local(b.body).pos.y.to_float_presentation_only();
            const float r = std::sqrt(h[0] * h[0] + (up + h[1]) * (up + h[1]) + h[2] * h[2]);
            if (r > far_) far_ = r;
            const char* m = game::W_table().get_str(u32(comps.get_field(u32(T.mesh), e, 0)));
            if (std::strncmp(m, "SM_Book_", 8) && std::strncmp(m, "SM_Vol_", 7)) continue;
            ++books;
            float t = 0, tall = 0;
            held_size(e, &t, &tall);
            const bool ok = std::fabs(t - 2 * h[0]) < 0.0015f && std::fabs(tall - 2 * h[1]) < 0.0015f;
            if (kinds.insert(m).second) std::printf("  (%s: %.0f mm thick, %.0f tall)\n", m, t * 1000, tall * 1000);
            {   // the two agree: a book is one size with its room awake or asleep
                i32 hh = 0, dd = 0, ww = 0;
                if (book_fit_size(e, &hh, &dd, &ww) && (std::fabs(float(ww) - 2000 * h[0]) > 4.f || std::fabs(float(hh) - 2000 * h[1]) > 4.f) && wrong++ < 8)
                    std::printf("  (%s: the shelves' table says %d x %d mm, its box %.0f x %.0f)\n", m, ww, hh, h[0] * 2000, h[1] * 2000);
            }
            if (!ok && wrong++ < 8) std::printf("  (%s is held as %.0f x %.0f mm, its box %.0f x %.0f)\n", m, t * 1000, tall * 1000, h[0] * 2000, h[1] * 2000);
        }
        std::printf("items' boxes: %d in the world without, the furthest reach %.2f m; %d books of %d meshes held by their boxes and %d asleep by the table, %d not at their own size\n", none, far_, books, int(kinds.size()), table, wrong);
        CHECK_EQ(none, 0); CHECK(far_ < 2.4f); CHECK_EQ(wrong, 0);
    }
    const int vest = E("Room: Vestibule");
    put_player(X(vest, 0), X(vest, 2));
    ticks(4);
    // ---- the playtest's pile: a case box lying down, a book lying on it, the crosshair on the box ----
    {
        int box = -1, red = -1;
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n && (box < 0 || red < 0); ++i) {
            const int e = comps.instance_entity(u32(T.item), i);
            const ItemState* it = I(e);
            if (it->mode != IM_LOOSE || !active(e) || !in_world(e) || P(g_pl)->held == e) continue;
            const char* m = game::W_table().get_str(u32(comps.get_field(u32(T.mesh), e, 0)));
            if (box < 0 && !std::strcmp(m, "SM_Book_CaseBox")) box = e;
            else if (red < 0 && !std::strncmp(m, "SM_Vol_Octavo_36", 16)) red = e;
        }
        CHECK(box >= 0 && red >= 0);
        if (box >= 0 && red >= 0) {
            const float x = X(g_pl, 0), z = X(g_pl, 2) - 1.2f;
            const float s = 0.70710678f;                    // laid on its side: its height along +X, its thickness up
            const Quatfp lying{ fp::from_int(0), fp::from_int(0), milli_fp(-707), milli_fp(707) };
            ents.local(box).rot = lying; ents.local(red).rot = lying;
            physics().teleport(box, Vec3fp{ milli_fp(mu(x - 0.16f)), milli_fp(mu(0.05f)), milli_fp(mu(z)) }, lying);
            physics().teleport(red, Vec3fp{ milli_fp(mu(x + 0.02f)), milli_fp(mu(0.118f)), milli_fp(mu(z)) }, lying);
            (void)s;
            ticks(1);
            ItemBox b;
            CHECK(item_box(box, &b));
            const float* c = game::world_render_pos(b.body);
            int right = 0, old_right = 0, n = 0;
            for (int k = -6; k <= 6; ++k) {                 // along the box's front face, the side the keeper sees
                const float eye[3] = { x, 1.6f, z + 1.2f }, at[3] = { c[0] + 0.022f * float(k), c[1], c[2] + 0.11f };
                float d[3] = { at[0] - eye[0], at[1] - eye[1], at[2] - eye[2] };
                const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                for (float& v : d) v /= l;
                RayHit h;
                ++n;
                if (physics().raycast(eye, d, 2.5f, Q_ITEMS | Q_STATIC, -1, &h) && h.entity == box) ++right;
                else std::printf("  (line %d met %s, what %u at %.2f m; box at %.2f %.2f %.2f, eye %.2f %.2f %.2f)\n", k, h.entity >= 0 ? object_name(h.entity) : "-", h.what, h.dist, c[0], c[1], c[2], eye[0], eye[1], eye[2]);
                float bt = 1e9f; int be = -1;                // as it was: a sphere round each one's origin
                for (int e : { box, red }) {
                    const float* p = game::world_render_pos(e);
                    const float r = float(I(e)->radius) / 1000.f, ox = eye[0] - p[0], oy = eye[1] - p[1], oz = eye[2] - p[2];
                    const float q = ox * d[0] + oy * d[1] + oz * d[2], disc = q * q - (ox * ox + oy * oy + oz * oz - r * r);
                    if (disc >= 0 && -q - std::sqrt(disc) < bt) { bt = -q - std::sqrt(disc); be = e; }
                }
                old_right += be == box;
            }
            std::printf("the pile: the crosshair on the case box's face, the box picked %d of %d times (by the old spheres %d)\n", right, n, old_right);
            CHECK_EQ(right, n);
        }
    }
    // ---- the whole mess, against a slow second way: a point carried along the line until it is in a box ----
    {
        struct B { int e; float c[3], r; bliss::Quatfp q; Vec3fp half; };
        std::vector<B> all;
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
            const int e = comps.instance_entity(u32(T.item), i);
            if (I(e)->mode == IM_HELD || !in_world(e)) continue;
            ItemBox b;
            if (!item_box(e, &b)) continue;
            const float* c = game::world_render_pos(b.body);
            if (std::hypot(c[0] - X(g_pl, 0), c[2] - X(g_pl, 2)) > 4.5f) continue;
            all.push_back({ e, { c[0], c[1], c[2] }, bliss::fp_length(b.half).to_float_presentation_only(), ents.world(b.body).rot, b.half });
        }
        const float eye[3] = { X(g_pl, 0), X(g_pl, 1) + 1.6f, X(g_pl, 2) };
        int lines = 0, agree = 0, on = 0, old_agree = 0;
        for (int a = 0; a < 180; ++a) for (int p = 0; p < 16; ++p) {
            const float ya = float(a) * 0.0349066f + 0.013f, pi = -0.30f - 0.05f * float(p);
            const float d[3] = { std::sin(ya) * std::cos(pi), std::sin(pi), std::cos(ya) * std::cos(pi) };
            std::vector<const B*> near_;
            for (const B& b : all) {
                const float r[3] = { b.c[0] - eye[0], b.c[1] - eye[1], b.c[2] - eye[2] }, t = r[0] * d[0] + r[1] * d[1] + r[2] * d[2];
                if (r[0] * r[0] + r[1] * r[1] + r[2] * r[2] - t * t < (b.r + 0.01f) * (b.r + 0.01f) && t > -b.r) near_.push_back(&b);
            }
            int truth = -1;
            for (float t = 0.f; t < 4.f && truth < 0; t += 0.002f)
                for (const B* b : near_) {
                    const Vec3fp l = bliss::q_rotate(bliss::q_conjugate(b->q), Vec3fp{ milli_fp(mu(eye[0] + d[0] * t - b->c[0])), milli_fp(mu(eye[1] + d[1] * t - b->c[1])),
                                                                                       milli_fp(mu(eye[2] + d[2] * t - b->c[2])) });
                    if (bliss::fp_abs(l.x) <= b->half.x && bliss::fp_abs(l.y) <= b->half.y && bliss::fp_abs(l.z) <= b->half.z) { truth = b->e; break; }
                }
            RayHit h;
            const int got = physics().raycast(eye, d, 4.f, Q_ITEMS, -1, &h) ? h.entity : -1;
            float bt = 4.f; int be = -1;
            for (const B& b : all) {
                const float* q0 = game::world_render_pos(b.e);
                const float r = float(I(b.e)->radius) / 1000.f, ox = eye[0] - q0[0], oy = eye[1] - q0[1], oz = eye[2] - q0[2];
                const float q = ox * d[0] + oy * d[1] + oz * d[2], disc = q * q - (ox * ox + oy * oy + oz * oz - r * r);
                if (disc >= 0 && -q - std::sqrt(disc) > 0 && -q - std::sqrt(disc) < bt) { bt = -q - std::sqrt(disc); be = b.e; }
            }
            ++lines; agree += got == truth; if (truth >= 0) { ++on; old_agree += be == truth; }
        }
        std::printf("the mess: %d lines of sight, %d on a thing; the ray and the slow way agree on %d; of those on a thing the old spheres had %d right\n", lines, on, agree, old_agree);
        CHECK(on > 100);
        CHECK(agree * 1000 >= lines * 985);                  // (the slow way steps 2 mm: an edge grazed between two steps)
        // ---- what it costs, a frame: the aim's ray ----
        const auto t0 = std::chrono::steady_clock::now();
        for (int k = 0; k < 400; ++k) {
            const float ya = float(k) * 0.0157f, d[3] = { std::sin(ya) * 0.9f, -0.43589f, std::cos(ya) * 0.9f };
            RayHit h;
            physics().raycast(eye, d, 2.5f, Q_ITEMS, -1, &h);
        }
        const double now_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 400.0;
        const auto t1 = std::chrono::steady_clock::now();    // (as it was: each thing's sphere)
        float sink = 0.f;
        for (int k = 0; k < 400; ++k) {
            const float ya = float(k) * 0.0157f, d[3] = { std::sin(ya) * 0.9f, -0.43589f, std::cos(ya) * 0.9f };
            for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
                const int e = comps.instance_entity(u32(T.item), i);
                if (!in_world(e)) continue;
                const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
                const float* q0 = game::world_render_pos(e);
                const float r = float(it->radius) / 1000.f, ox = eye[0] - q0[0], oy = eye[1] - q0[1], oz = eye[2] - q0[2];
                const float q = ox * d[0] + oy * d[1] + oz * d[2], disc = q * q - (ox * ox + oy * oy + oz * oz - r * r);
                if (disc >= 0) sink += std::sqrt(disc);
            }
        }
        std::printf("the aim's ray over the room's things: %.3f ms each (the spheres: %.3f ms%s; %d things near)\n", now_ms,
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count() / 400.0, sink < 0 ? " " : "", int(all.size()));
    }
}
#include "slice_menus.inc"
#include "slice_door.inc"
#include "slice_flung.inc"
static const char* turning_snap_path() {
    const char* e = std::getenv("MM_SLICE_SAVE_TURNING");
    return e && *e ? e : MM_PROJECT_DIR "/../build/slice-snapshots/turning.snap";
}

// THE ENDING'S STATE MACHINE, logged (round 41): each ending set, by whom, and the rule that applied. The rules
// (mm_library.cpp FX_END_RUN): writing #15 (design ruling, 2026-11-27; GDD 2026-11-27 "Endings in turn"): while the run is open a
// later try supersedes the last; the house complete (design ruling, 2026-12-02; docs/game-core.md): the wheel waits and the next
// ending tried commits -- the run ends on it and the wheel turns; the run over (run_end): nothing changes the ending
static const char* ending_name(i32 h) {
    if (!h) return "(none)";
    const int ei = catalog().find_ending_hash(u32(h));
    return ei >= 0 ? catalog().endings[ei].id : "(unnamed)";
}
static void ending_log(const char* who) {
    const LibraryState* lib = library();
    std::printf("  (ending: %s; ending %s, run_end %d, wheel_ready %d, turning %d)\n", who, ending_name(lib->ending),
                int(lib->run_end), int(lib->wheel_ready), int(lib->turning));
}
static void ending_try(const char* who, const char* id) {
    LibraryState* lib = library();
    const i32 before = lib->ending;
    const bool over = lib->run_end != 0, ready = lib->wheel_ready != 0 && !lib->turning;
    const Effect fx{ FX_END_RUN, i32(fact_hash(id)), 0 };
    apply_effect_list(&fx, 1);
    const char* rule = over ? "refused, the run is over" : ready ? "committed, the wheel was ready (the run ends, the wheel turns)"
                                                                 : "superseded, the run is open";
    std::printf("  (ending: %s tries %s -- %s: %s -> %s; run_end %d, wheel_ready %d, turning %d)\n", who, id, rule,
                ending_name(before), ending_name(lib->ending), int(lib->run_end), int(lib->wheel_ready), int(lib->turning));
}

#include "slice_voice.inc"
#include "slice_gains.inc"
#include "slice_play.inc"
#include "slice_hold.inc"
#include "slice_mark.inc"
#include "slice_read_along.inc"
#include "slice_shelf_fixtures.inc"
#include "slice_row_fit.inc"
#include "slice_looks.inc"
#include "slice_moving.inc"
#include "slice_wake.inc"
#include "slice_autosave.inc"
#include "slice_doors.inc"
#include "slice_craft.inc"
#include "slice_journal.inc"
// ======================================================================================================== THE SECTION RUNNER
// (design ruling, 2026-12-10: most changes need a few sections, not 3 hours.) Each top-level section of main is a SECTION_BLOCK(N, label),
// N counted from 1 in file order. A FULL run writes a checkpoint at each section's start -- the world as a SAVE
// (world_serialize: the session's changes, by name, so a later build still loads it; a snapshot would only load on the build
// that took it) -- to build/slice-checkpoints/NN.sav, with NN.txt holding its label. MM_SLICE_SECTIONS=27,31 or 13-18 (or a
// mix, "4,13-18") runs only those: at the first wanted section, and after any gap, the scene is built again and the section's
// checkpoint laid over it; past the last wanted the run stops. MM_SLICE_NO_CHECKPOINTS=1 writes none.
// STALENESS: a checkpoint is the full run's world at that point. A section run proves a change to that section's own code or
// data; a change upstream of it (an earlier room, the scene) is run from the earliest section it touches. Full runs stay at
// merge and nightly (docs/test-map.md).
static std::vector<std::pair<int, int>> g_want;           // MM_SLICE_SECTIONS: inclusive ranges; empty = every section
static int g_want_last = 0, g_ran_last = 0;
static const char* checkpoint_dir() { return MM_PROJECT_DIR "/../build/slice-checkpoints"; }
static bool section_wanted(int n) {
    if (g_want.empty()) return true;
    for (const auto& r : g_want) if (n >= r.first && n <= r.second) return true;
    return false;
}
static void sections_parse() {
    const char* w = std::getenv("MM_SLICE_SECTIONS");
    if (!w || !*w) return;
    for (const char* c = w; *c;) {
        char* e = nullptr;
        const long a = std::strtol(c, &e, 10);
        long b = a;
        if (e && *e == '-') { c = e + 1; b = std::strtol(c, &e, 10); }
        if (e == c && a == 0) break;
        if (a > 0 && b >= a) { g_want.push_back({ int(a), int(b) }); if (int(b) > g_want_last) g_want_last = int(b); }
        c = e;
        while (*c == ',' || *c == ' ') ++c;
    }
    std::printf("mm_slice: sections %s only (from their checkpoints in %s)\n", w, checkpoint_dir());
}
static void checkpoint_write(int n, const char* label) {
    if (const char* no = std::getenv("MM_SLICE_NO_CHECKPOINTS"); no && *no == '1') return;
    std::error_code ec;
    std::filesystem::create_directories(checkpoint_dir(), ec);
    const int len = game::world_serialize();
    if (len <= 0) { std::printf("  (checkpoint %d: the world did not serialize: %s)\n", n, game::world_serial_error()); return; }
    char path[512];
    std::snprintf(path, sizeof(path), "%s/%02d.sav", checkpoint_dir(), n);
    if (FILE* f = std::fopen(path, "wb")) { std::fwrite(game::world_serialized(), 1, size_t(len), f); std::fclose(f); }
    std::snprintf(path, sizeof(path), "%s/%02d.txt", checkpoint_dir(), n);
    if (FILE* f = std::fopen(path, "wb")) { std::fprintf(f, "%s\n", label); std::fclose(f); }
}
static bool checkpoint_load(int n, const char* label) {
    char path[512];
    std::snprintf(path, sizeof(path), "%s/%02d.txt", checkpoint_dir(), n);
    char was[512] = "";
    if (FILE* f = std::fopen(path, "rb")) { if (!std::fgets(was, sizeof(was), f)) was[0] = 0; std::fclose(f); }
    if (char* nl = std::strchr(was, '\n')) *nl = 0;
    if (std::strcmp(was, label)) {
        std::printf("FAIL mm_slice: checkpoint %02d is '%s', this build's section %d is '%s': run the full slice to refresh them\n",
                    n, was[0] ? was : "(none)", n, label);
        return false;
    }
    std::snprintf(path, sizeof(path), "%s/%02d.sav", checkpoint_dir(), n);
    std::vector<unsigned char> data;
    if (FILE* f = std::fopen(path, "rb")) {
        unsigned char buf[65536];
        size_t k;
        while ((k = std::fread(buf, 1, sizeof(buf), f)) > 0) data.insert(data.end(), buf, buf + k);
        std::fclose(f);
    }
    if (data.empty() || !load_scene() || !bliss_deserialize_now(data.data(), int(data.size()))) {
        std::printf("FAIL mm_slice: checkpoint %02d did not load: %s\n", n, game::world_serial_error());
        return false;
    }
    g_pl = E("Librarian");                                    // (the harness's own: found again by name)
    ticks(1);
    std::printf("mm_slice: checkpoint %02d loaded (%zu bytes)\n", n, data.size());
    return true;
}
enum SectionGo { SG_RUN = 0, SG_SKIP, SG_STOP };
static int section_go(int n, const char* label) {
    if (g_fail > 0 && !(std::getenv("MM_SLICE_KEEP_GOING") && *std::getenv("MM_SLICE_KEEP_GOING") == '1')) {
        std::printf("mm_slice: stopping before section %d '%s': %d of %d checks failed in '%s' (MM_SLICE_KEEP_GOING=1 runs on)\n",
                    n, label, g_fail, g_checks, g_section.load());
        return SG_STOP;
    }
    if (const char* until_ = std::getenv("MM_SLICE_UNTIL"); until_ && *until_ && std::strncmp(label, until_, std::strlen(until_)) == 0) {
        std::printf("mm_slice: stopping before section '%s' (MM_SLICE_UNTIL): %d of %d checks failed\n", label, g_fail, g_checks);
        return SG_STOP;
    }
    if (!g_want.empty()) {
        if (n > g_want_last) { std::printf("mm_slice: past the last section wanted (%d): %d of %d checks failed\n", g_want_last, g_fail, g_checks); return SG_STOP; }
        if (!section_wanted(n)) return SG_SKIP;
        if (g_ran_last != n - 1 && !checkpoint_load(n, label)) { ++g_fail; return SG_STOP; }
    } else checkpoint_write(n, label);
    g_ran_last = n;
    std::printf("mm_slice: section '%s' (the last took %lld s) [%d]\n", label, slice_now_s() - g_section_t0.load(), n);
    g_section = label; g_section_t0 = slice_now_s();
    return SG_RUN;
}
// (a top-level section: its statements run only when section_go says so; a failure before it stops main as SECTION did)
#define SECTION_BLOCK(n, label) if (const int sg_ = section_go(n, label); sg_ == SG_STOP) return g_fail; else if (sg_ == SG_RUN)

// FLETT'S BOOKS, BY SHELF ID (the director, 2026-12-21: "manually specify which book goes into which spot on the shelf"): the fixture's twelve
// -- ten put right, two shelved wrong, from across the climb -- picked the same way when it is written and when it is read
static std::vector<std::string> flett_fixture_books() {
    std::vector<std::string> out;
    const int fr = catalog().find_room("flett-shelves");
    std::vector<std::string> all;
    for (int i = 0; i < catalog().item_count; ++i)
        if (catalog().items[i].home_room == fr && catalog().items[i].is_book) all.push_back(catalog().items[i].id);
    std::sort(all.begin(), all.end());
    for (size_t k = 0; k < 12 && !all.empty(); ++k) out.push_back(all[(k * all.size()) / 12]);
    return out;
}
// FLETT'S OLD PLACES, LOADED: a save from before its rows (each book a named place, "slot:id:<book>"): the ten put right are home on
// their year's row and still put right, the two shelved wrong are shelved again in the room, none set loose. And a save from the rows'
// first order (v0123_flett_rows.sav, cases in the layout's order, rings mixed): the climb re-laid ring by ring, the same
static void flett_old_places(const char* file = MM_PROJECT_DIR "/../tests/fixtures/saves/v0123_flett_places.sav") {
    const std::vector<unsigned char> old = stuck_file(file);
    CHECK(old.size() > 1000);
    if (old.size() <= 1000) return;
    CHECK(load_scene() && bliss_deserialize_now(old.data(), int(old.size())) != 0);
    g_pl = E("Librarian");
    const SaveLoadReport r = save_after_load(5);
    ticks(3);
    const std::vector<std::string> ids = flett_fixture_books();
    int home = 0, shelved = 0, loose = 0;
    for (size_t k = 0; k < ids.size(); ++k) {
        const int e = item_named(ids[k].c_str());
        const ItemState* it = e >= 0 ? I(e) : nullptr;
        if (!it) continue;
        const bool in = it->mode == IM_SLOTTED && it->slot >= 0 && S(it->slot);
        if (k < 10 && in && it->slot == shelf_home_slot(e)) ++home;   // (in its own place: the room may sleep, its verdict not yet taken)
        else if (k < 10) {
            const int h = shelf_home_slot(e);
            std::printf("  (flett: %s not home: mode %d, in %s (rule %s), its home %s holds %s, claimed %d)\n", ids[k].c_str(), int(it->mode),
                        in ? object_name(it->slot) : "-", in ? game::W_table().get_str(u32(S(it->slot)->rule)) : "-", h >= 0 ? object_name(h) : "-",
                        h >= 0 && S(h)->occupant >= 0 ? catalog().items[I(S(h)->occupant)->cat].id : "nobody", int((it->flags & IF_SHELVE_CLAIMED) != 0));
        }
        if (in) ++shelved;
        if (it->mode == IM_LOOSE || it->mode == IM_FALLING) ++loose;
    }
    std::printf("flett's old places (%s): %d of 10 home on their row, %d of 12 shelved, %d loose; the load set %d loose, re-homed %d, put right %d -> %d\n",
                std::strrchr(file, '/') + 1, home, shelved, loose, r.loosened, r.rehomed, r.correct_before, r.correct_after);
    CHECK_EQ(home, 10);
    CHECK_EQ(loose, 0);
    CHECK_EQ(r.loosened, 0);
}
// REACTION MASS'S OLD PLACES, LOADED: a v0.1.22 save's ten put-right volumes, whose named places are gone, are taken home to their
// chapter's shelf (the re-laid house's path, relaid_rehome): none set loose, the ten still put right
static void reaction_mass_old_places() {
    // v0.1.22: each volume a named place ("id:<volume>"); v0.1.23: shelf runs filled from the bottom row up (the author:
    // top row first since). Each save's ten put-right volumes come home to this build's places: none loose
    for (const char* file : { "v0122_reaction_mass.sav", "v0123_reaction_mass.sav" }) {
        const std::vector<unsigned char> old = stuck_file((std::string(MM_PROJECT_DIR "/../tests/fixtures/saves/") + file).c_str());
        CHECK(old.size() > 1000);
        if (old.size() <= 1000) continue;
        CHECK(load_scene() && bliss_deserialize_now(old.data(), int(old.size())) != 0);
        g_pl = E("Librarian");
        const SaveLoadReport r = save_after_load(5);
        ticks(3);                                          // (a slot's verdict is the next tick's)
        int home = 0, loose = 0, at_home = 0, here = 0;   // (here: those of the ten this build still has -- the re-cut volumes)
        for (int v = 1; v <= 10; ++v) {
            char id[96];
            std::snprintf(id, sizeof(id), "reaction-mass-1-01-paradise-lost-1.v%d", v);
            const int e = item_named(id);
            const ItemState* it = e >= 0 ? I(e) : nullptr;
            if (!it) continue;
            ++here;
            if (it->mode == IM_SLOTTED && it->slot >= 0 && S(it->slot) && S(it->slot)->status == SLOT_CORRECT) ++home;
            if (it->mode == IM_SLOTTED && it->slot >= 0 && it->slot == shelf_home_slot(e)) ++at_home;
            if (it->mode == IM_LOOSE || it->mode == IM_FALLING) ++loose;
        }
        std::printf("reaction mass's old places (%s): %d of %d put right on their shelf (%d in their own place), %d loose; the load set "
                    "%d loose, put right %d -> %d\n", file, home, here, at_home, loose, r.loosened, r.correct_before, r.correct_after);
        CHECK(here >= 9);
        CHECK_EQ(home, here);
        CHECK_EQ(loose, 0);
        CHECK_EQ(r.loosened, 0);
    }
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    slice_watchdog_start();
    sections_parse();
#ifdef NDEBUG
    // ASSERTS ARE PART OF THE TEST (design ruling, 2026-12-10: the gate builds optimised, RelWithDebInfo with -DNDEBUG stripped in
    // CMakeLists): a build that compiled assert() away fails here, loudly
    std::printf("FAIL: built with NDEBUG -- assert() is off; configure RelWithDebInfo (CMakeLists strips it) or Debug\n");
    return 2;
#endif
    bliss_set_profiling(1);   // (the census's tick split: every room's zones; a clock read per zone)
    teach_set_enabled(false);   // (presentation's OP_TAUGHT would make the one-process late-join snapshots disagree)
    if (std::getenv("MM_FRAME_DIAGNOSE")) game::W_comps().diagnose_frame_hash(true);   // (each on_frame pass hashed from the start: purity_check)
    {
        FILE* f = std::fopen(MM_PROJECT_DIR "/scenes/slice.bsb", "rb");
        if (!f) { std::printf("no slice.bsb: author it with tools/author_slice.py\n"); return 1; }
        unsigned char buf[65536];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) g_bsb.insert(g_bsb.end(), buf, buf + n);
        std::fclose(f);
    }
    // the project's settings: its sim rate (or MM_SIM_HZ) and the advanced physics model
    int hz = 30;
    if (const char* env = std::getenv("MM_SIM_HZ")) hz = std::atoi(env);
    bliss_set_sim_hz(hz > 0 ? hz : 30);
    bliss_set_physics_model(1);
    {
        const struct { const char* k; int v; } caps[] = { { "entities", SCENE_OBJECTS }, { "colliders", SCENE_COLLIDERS }, { "collider_pairs", 32768 },
            { "strings", SCENE_STRINGS }, { "strings_kb", 4096 }, { "scene_kb", 49152 }, { "save_kb", 49152 },
            { "physics_bodies", 2048 }, { "physics_colliders", 16384 }, { "physics_pairs", 16384 }, { "physics_solver_colliders", 4096 },   // (physics' awake-sized solver, 2026-12-02)
            { "component:MMRoom", 64 }, { "component:Attach", 64 }, { "component:RigidBody", 12288 },
            { "scene_roots", 4096 }, { "renders", SCENE_RENDERS }, { "component:MMItem", SCENE_ITEMS }, { "component:MMSlot", SCENE_ITEMS },
            { "component:MMUse", 256 }, { "component:MMDoor", 160 }, { "component:MMLamp", 384 }, { "component:MMReveal", 256 },
            { "component:AudioSource", 768 }, { "component:PointLight", 768 },
            { "component:ConvexHull", 2048 }, { "component:SpriteRenderer", 64 } };   // (2026-12-08: SpriteRenderer; save_kb 32768 -> 49152, batch gate 728c7f72: the full house's snapshot is ~37.5 MB, a co-op join package's too)
        for (const auto& c : caps) CHECK(bliss_set_cap(c.k, c.v));
    }
    // the project's heaps (project.json "heaps", MB): the advanced model's solver buffers at these
    // caps come from the sim heap, and a heap too small for them leaves physics OFF
    CHECK(bliss_init_config(8, 256, 4, 4, 4));             // (2026-12-08: asset 32 -> 4, debug 8 -> 4)
    CHECK(bliss_init());
    // PHYSICS RESIDENCY (design ruling 2026-11-30; project.json "residency", applied by the shells): only rooms with a player keep
    // their physics -- the slice plays with it on, as the game does
    game::world_residency_set(true, 90);
    std::printf("sim rate: %d Hz, physics: %s\n", bliss_sim_hz(), game::world_physics_model() ? "advanced" : "simple");
    CHECK(catalog_ok());
    std::printf("catalogue: %s\n", catalog_error());
    CHECK(load_scene());
    ticks(3);
    CHECK(bliss_physics_heap_bytes() > 0.0);               // the solver's buffers fit the sim heap (physics is ON)
    std::printf("advanced physics: %.1f MB of the sim heap\n", bliss_physics_heap_bytes() / (1024.0 * 1024.0));
    CHECK(library() && library()->started);
    autosave_enable(false);                                  // (the slice's own saves only; MM_SLICE_AUTOSAVE_ONLY tests it)
    if (const char* fo = std::getenv("MM_SLICE_IDLE_FALL_ONLY"); fo && *fo == '1') {   // (the idle fall alone: seconds)
        g_pl = E("Librarian");
        idle_fall_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* dh = std::getenv("MM_SLICE_DOOR"); dh && *dh == '1') {   // (a door's black, alone: seconds)
        g_pl = E("Librarian");
        door_hold_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* tr = std::getenv("MM_SLICE_TRAPS"); tr && *tr == '1') {   // (every low piece in the house, walked over)
        g_pl = E("Librarian");
        CHECK_EQ(house_traps(), 0);
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* th = std::getenv("MM_SLICE_THROWN_ONLY"); th && *th == '1') {   // (a v0.1.5 New Game Plus, its thrown things brought home)
        thrown_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* rc = std::getenv("MM_SLICE_REACH"); rc && *rc == '1') {   // (every item in the house, looked for from where a keeper walks)
        g_pl = E("Librarian");
        ticks(20);
        lost_and_found();
        if (const char* ss = std::getenv("MM_SLICE_REACH_SEEDS"); ss && *ss) {   // ...on floors the run's seed has shuffled: "1,2,3"
            int bad = 0;
            for (const char* c = ss; *c; c = std::strchr(c, ',') ? std::strchr(c, ',') + 1 : "") {
                CHECK(load_scene());
                g_pl = E("Librarian");
                ticks(3);
                std::unordered_map<int, Vec3fp> was;
                auto& cs = game::W_comps();
                for (u32 i = 0; i < cs.instance_count(u32(T.item)); ++i) {
                    const int e = cs.instance_entity(u32(T.item), i);
                    if (I(e)->mode == IM_LOOSE || I(e)->mode == IM_FALLING) was[e] = world_pos(e);
                }
                shuffle_house(i32(std::strtoul(c, nullptr, 10)));
                const int b = house_reach();
                // (and it IS shuffled, room by room: not the authored floor, which the check passes too)
                std::map<std::string, std::pair<int, int>> by;
                int moved = 0, all = 0;
                for (const auto& [e, p] : was) {
                    const Vec3fp d = world_pos(e) - p;
                    const bool m = std::hypot(stuck_f(d.x), stuck_f(d.z)) > 0.5f;
                    auto& r = by[room_at(p) >= 0 ? object_name(room_at(p)) : "-"];
                    ++r.second; r.first += m; ++all; moved += m;
                }
                for (const auto& [nm, r] : by) std::printf("  (seed %s: %s: %d of %d things moved)\n", std::string(c, std::strcspn(c, ",")).c_str(), nm.c_str(), r.first, r.second);
                std::printf("reach: seed %d: %d of %d things moved\n", int(std::strtoul(c, nullptr, 10)), moved, all);
                CHECK(moved * 5 > all);                      // (a drift of hundreds finds no place so large and stays)
                int still = 0;
                for (const auto& [nm, r] : by) still += r.first == 0 && r.second > 20;
                CHECK(still <= 1);                           // (the Vestibule: its box goes down to the Undercroft, and it has never been shuffled)
                std::printf("reach: seed %d: %d out of reach\n", int(std::strtoul(c, nullptr, 10)), b);
                bad += b;
            }
            CHECK_EQ(bad, 0);
            purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
            return g_fail;
        }
        CHECK_EQ(house_reach(), 0);
        // ...and in a save from before any of it was put right (v0.1.2's), loaded as the game loads one
        const std::vector<unsigned char> old = stuck_file(MM_PROJECT_DIR "/../tests/fixtures/saves/v012_stuck_in_chair.sav");
        CHECK(!old.empty() && load_scene() && bliss_deserialize_now(old.data(), int(old.size())) != 0);
        save_after_load(0);
        g_pl = E("Librarian");
        game::world_cmd_game(OP_PAUSE, g_pl, 0, 0, 0, 0);
        ticks(3);
        CHECK_EQ(house_reach(), 0);
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* ld = std::getenv("MM_SLICE_LID_ONLY"); ld && *ld == '1') {   // (the Book Drop's lid: seconds)
        g_pl = E("Librarian");
        drop_lid_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* vo = std::getenv("MM_SLICE_VOICE_ONLY"); vo && *vo == '1') {   // (the narration: a minute)
        voice_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* jr = std::getenv("MM_SLICE_JOURNAL_ONLY"); jr && *jr == '1') {   // (the journal's contents: seconds)
        journal_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* cr = std::getenv("MM_SLICE_CRAFT_ONLY"); cr && *cr == '1') {   // (the crafting menu's data: seconds)
        craft_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* wk = std::getenv("MM_SLICE_WALK_ONLY"); wk && (*wk == '1' || *wk == '2')) {   // (the house on foot, and the table moved since; 2: the table alone)
        moved_table_check();
        if (*wk == '1') house_walk();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* py = std::getenv("MM_SLICE_PLAY_ONLY"); py && *py == '1') {   // (the text in play: seconds)
        play_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    // A CLOSE LOOK (the director's playtest, 2026-12-23: Reaction Mass's pedestal note "should probably just zoom the camera in when
    // you inspect it, rather than picking up the note card"): F reads the fixed note where it lies, with the camera's close look on
    // and no page; a grab leaves it in its place; F again ends it. Seconds
    if (const char* cl = std::getenv("MM_SLICE_CLOSE_LOOK_ONLY"); cl && *cl == '1') {
        CHECK(load_scene());
        g_pl = E("Librarian");
        ticks(10);
        const int note = item_named("the-unfinished-shelves");
        CHECK(note >= 0);
        if (note >= 0) {
            const int slot0 = I(note)->slot;
            CHECK(I(note)->mode == IM_SLOTTED && slot0 >= 0);
            CHECK(catalog().items[I(note)->cat].fixed);
            go_to(note);
            const int held0 = P(g_pl)->held;                  // (the keeper may already hold something: the letter)
            CHECK(held0 != note);
            game::world_cmd_game(OP_GRAB, g_pl, note, 0, 0, 0);
            ticks(3);
            CHECK_EQ(P(g_pl)->held, held0);                   // (never taken)
            CHECK(I(note)->mode == IM_SLOTTED && I(note)->slot == slot0);
            game::world_cmd_game(OP_READ, g_pl, note, 0, 0, 0);
            ticks(2);
            CHECK_EQ(P(g_pl)->reading, note);
            CHECK_EQ(read_close_look(P(g_pl)), note);
            CHECK(I(note)->mode == IM_SLOTTED && I(note)->slot == slot0);
            game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
            ticks(2);
            CHECK_EQ(P(g_pl)->reading, -1);
            CHECK_EQ(read_close_look(P(g_pl)), -1);
            std::printf("a close look: the pedestal note read where it lies, never taken, the look ended by F\n");
        }
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* ho = std::getenv("MM_SLICE_HOLD_ONLY"); ho && *ho == '1') {   // (the things that are no books, in the hands)
        hold_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* lk = std::getenv("MM_SLICE_LOOKS_ONLY"); lk && *lk == '1') {   // (what a puzzle's thing says, before and after)
        looks_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* wk = std::getenv("MM_SLICE_WAKE_ONLY"); wk && *wk == '1') {   // (the waking lines: only in the bedroom)
        wake_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* as = std::getenv("MM_SLICE_AUTOSAVE_ONLY"); as && *as == '1') {   // (the autosave's four moments)
        autosave_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* mv = std::getenv("MM_SLICE_MOVING_ONLY"); mv && *mv == '1') {   // (a disturbed pile's books, taken with one in hand)
        moving_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* dr = std::getenv("MM_SLICE_DOORS_ONLY"); dr && *dr == '1') {   // (what a locked door offers and says)
        doors_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* mk = std::getenv("MM_SLICE_MARK_ONLY"); mk && *mk == '1') {   // (Mark Shelf's steps: seconds)
        mark_check();
        spent_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* ra = std::getenv("MM_SLICE_READ_ALONG_ONLY"); ra && *ra == '1') {   // (reading along a shelf's row: seconds)
        read_along_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* gn = std::getenv("MM_SLICE_GAINS_ONLY"); gn && *gn == '1') {   // (the "+1" by the counters: seconds)
        gains_check();
        colours_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* lb = std::getenv("MM_SLICE_LABELS_ONLY"); lb && *lb == '1') {   // (the cases' labels: seconds)
        g_pl = E("Librarian");
        labels_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* nm = std::getenv("MM_SLICE_NAMES_ONLY"); nm && *nm == '1') {   // (what the hover calls things, the chair's drawer, a board let go: seconds)
        g_pl = E("Librarian");
        names_check();
        chair_drawer_check();
        board_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* pr = std::getenv("MM_SLICE_PROMPTS_ONLY"); pr && *pr == '1') {   // (what hung in older saves, and every prompt looked at: seconds)
        strays_check();
        wheels_check();
        CHECK(load_scene());
        g_pl = E("Librarian");
        prompts_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* mn = std::getenv("MM_SLICE_MENUS_ONLY"); mn && *mn == '1') {   // (the menus before and after a load: seconds)
        g_pl = E("Librarian");
        menus_after_load_check();
        unfound_names_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* fl = std::getenv("MM_SLICE_FLUNG_ONLY"); fl && *fl == '1') {   // (a box taken from under a book: seconds)
        flung_check();
        flung_heaps();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* sk = std::getenv("MM_SLICE_STUCK_ONLY"); sk && *sk == '1') {   // (the same, checked: seconds)
        g_pl = E("Librarian");
        stuck_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* so = std::getenv("MM_SLICE_STUCK_REPRO"); so && *so == '1') {   // (the toppled chair's trap, and a save made in it)
        g_pl = E("Librarian");
        std::printf("mm_slice: %d walks ended stuck\n", stuck_repro());
        return 0;
    }
    if (const char* po = std::getenv("MM_SLICE_PICK_ONLY"); po && *po == '1') {   // (the pick and the sizes alone: seconds)
        g_pl = E("Librarian");
        pick_and_size_check();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    // REACTION MASS'S OLD PLACES (v0.1.22 laid each volume a named place, "id:<volume>", saved as "slot:id:<volume>"; its chapter
    // cases are shelves now, runs reaction-mass.P-C): MM_SLICE_MAKE_RM_FIXTURE=<path> writes a save with ten of Baldr's volumes
    // put right, from a build whose scene still has the named places (tests/fixtures/saves/v0122_reaction_mass.txt)
    // FLETT'S FIXTURE (before its rows: each book a named place): MM_SLICE_MAKE_FLETT_FIXTURE=<path> -- flett_fixture_books' first ten
    // put right, the last two each set in the next one's place (shelved wrong)
    if (const char* mk = std::getenv("MM_SLICE_MAKE_FLETT_FIXTURE"); mk && *mk) {
        CHECK(load_scene());
        g_pl = E("Librarian");
        ticks(10);
        const std::vector<std::string> ids = flett_fixture_books();
        int put = 0, wrong = 0;
        for (size_t k = 0; k < 10 && k < ids.size(); ++k) put += shelve_one(ids[k].c_str(), false) ? 1 : 0;
        for (size_t k = 10; k < ids.size(); ++k) {
            const int b = item_named(ids[k].c_str());
            const int other = item_named(ids[k == 10 ? 11 : 10].c_str());
            const int h = other >= 0 ? shelf_home_slot(other) : -1;
            if (b >= 0 && h >= 0 && S(h)->occupant < 0 && hands_shelve(g_pl, b, h)) ++wrong;
            ticks(2);
        }
        ticks(5);
        const int len = game::world_serialize();
        CHECK(put == 10 && wrong >= 1 && len > 0);
        if (FILE* f = len > 0 ? std::fopen(mk, "wb") : nullptr) { std::fwrite(game::world_serialized(), 1, size_t(len), f); std::fclose(f); }
        std::printf("flett fixture: %d put right, %d shelved wrong, %d bytes to %s\nmm_slice: %d checks, %d failed\n", put, wrong, len, mk, g_checks, g_fail);
        return g_fail;
    }
    if (const char* mk = std::getenv("MM_SLICE_MAKE_RM_FIXTURE"); mk && *mk) {
        CHECK(load_scene());
        g_pl = E("Librarian");
        ticks(10);
        int put = 0;
        for (int v = 1; v <= 10; ++v) {
            char id[96];
            std::snprintf(id, sizeof(id), "reaction-mass-1-01-paradise-lost-1.v%d", v);
            put += shelve_one(id, false) ? 1 : 0;
        }
        ticks(5);
        const int len = game::world_serialize();
        CHECK(put == 10 && len > 0);
        if (FILE* f = len > 0 ? std::fopen(mk, "wb") : nullptr) { std::fwrite(game::world_serialized(), 1, size_t(len), f); std::fclose(f); }
        std::printf("reaction mass fixture: %d of Baldr's volumes put right, %d bytes to %s\nmm_slice: %d checks, %d failed\n", put, len, mk,
                    g_checks, g_fail);
        return g_fail;
    }
    if (const char* ro = std::getenv("MM_SLICE_RM_OLD_ONLY"); ro && *ro == '1') {     // (Reaction Mass's v0.1.22 fixture alone)
        reaction_mass_old_places();
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* fx = std::getenv("MM_SLICE_SHELF_FIXTURES_OUT"); fx && *fx) return shelf_fixtures_write(fx);   // (#250's two saves: seconds)
    if (const char* rf = std::getenv("MM_SLICE_ROW_FIT_ONLY"); rf && *rf == '1') return row_fit_check();   // (#279: every row holds its books: seconds)
    if (const char* os = std::getenv("MM_SLICE_OLD_SAVES_ONLY"); os && *os == '1') {   // (old saves alone: seconds, not a run)
        CHECK(load_scene());
        house_slot_ids();
        shelf_id_rows();
        old_saves_load();
        rooms_started_far();
        flett_gallery_reseat();
        reaction_mass_old_places();
        flett_old_places();
        flett_old_places(MM_PROJECT_DIR "/../tests/fixtures/saves/v0123_flett_rows.sav");
        purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    if (const char* from = std::getenv("MM_SLICE_FROM_LOOP"); from && *from) return loop_stack_jump_in(from);
    if (const char* from = std::getenv("MM_SLICE_FROM_TURNING"); from && *from)
        return snapshot_restore_from("the Turning", from) ? slice_from_turning() : g_fail;
    // THE LOCALS LATER SECTIONS SHARE (the section runner, design ruling 2026-12-10): found once the scene is up, before any section
    const bool triage = [] { const char* bo = std::getenv("MM_SLICE_BUDGET_ONLY"); return bo && *bo == '2'; }();
    const int key = item_named("vestibule.bindery-key");
    const int lid = E("Lectern Case Lid");
    SECTION_BLOCK(1, "THE SCENE'S BUDGET: the next wall, seen coming (fails above 90 %)") {
    // ---- THE SCENE'S BUDGET: the next wall, seen coming (fails above 90 %) ----
    {
        // the engine's scene string table (shell/main.cpp TABLE_ENTRIES) and the collider cap set above
        const unsigned strings = game::W_table().count(), colliders = game::W_comps().instance_count(u32(T.collider));
        std::printf("scene budget: %u of %d strings (%d %%), %u of %d colliders (%d %%)\n", strings, SCENE_STRINGS,
                    int(strings * 100 / SCENE_STRINGS), colliders, SCENE_COLLIDERS, int(colliders * 100 / SCENE_COLLIDERS));
        CHECK(strings * 10 <= unsigned(SCENE_STRINGS) * 9);
        CHECK(colliders * 10 <= unsigned(SCENE_COLLIDERS) * 9);
        // the object pool and the book pools (project.json caps: the Counting House's volumes took the house past 32768)
        const unsigned objects = unsigned(bliss_object_count()), items = game::W_comps().instance_count(u32(T.item)),
                       slots = game::W_comps().instance_count(u32(T.slot));
        std::printf("scene budget: %u of %d objects (%u %%), %u of %d items (%u %%), %u of %d slots (%u %%)\n", objects, SCENE_OBJECTS,
                    objects * 100 / SCENE_OBJECTS, items, SCENE_ITEMS, items * 100 / SCENE_ITEMS, slots, SCENE_ITEMS, slots * 100 / SCENE_ITEMS);
        CHECK(objects * 10 <= unsigned(SCENE_OBJECTS) * 9 && items * 10 <= unsigned(SCENE_ITEMS) * 9 && slots * 10 <= unsigned(SCENE_ITEMS) * 9);
        // THE RENDERS (round 26: the scene asked 31,553 MeshRenderers of a 24,000 cap and was saved clipped at exactly the
        // cap: ~2,400 volumes, their bands and numerals, had no mesh): at the cap is clipped, so under 90 %
        const unsigned renders = T.mesh >= 0 ? game::W_comps().instance_count(u32(T.mesh)) : 0;
        std::printf("scene budget: %u of %d renders (%u %%)\n", renders, SCENE_RENDERS, renders * 100 / SCENE_RENDERS);
        CHECK(renders * 10 <= unsigned(SCENE_RENDERS) * 9);
        // EVERY PLACE ON A BOOKCASE IS ON A RUN (v0.1.22, Reaction Mass: its cases' 953 places were each a named place with no run,
        // so Mark Shelf, reading along the row and the shelf's order had nothing to go by -- "Mark Shelf finds no shelf"): a
        // slot standing on a bookcase, counting toward a room, has a run. And a room the catalogue homes books in has slots
        {
            auto& comps = game::W_comps();
            const Catalog& cat = catalog();
            const int f_mesh = [&] { const bliss::ComponentTypeDef& td = comps.type(u32(T.mesh));
                for (u32 i = 0; i < td.field_count; ++i) if (td.fields[i].name && !std::strcmp(td.fields[i].name, "mesh")) return int(i);
                return -1; }();
            std::vector<int> per_room(size_t(cat.room_count), 0), books_in(size_t(cat.room_count), 0);
            int runless = 0, runless_rm = 0;   // (the house's count printed; Reaction Mass's must be 0. Flett's year places: its own)
            for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
                const int e = comps.instance_entity(u32(T.slot), i);
                const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
                if (s->room_idx >= 0 && s->room_idx < cat.room_count) ++per_room[size_t(s->room_idx)];
                if (s->room_idx < 0 || s->run_name >= 0) continue;
                const int pe = game::W_entities().parent(e);
                const char* mesh = pe >= 0 && f_mesh >= 0 && comps.has(u32(T.mesh), pe)
                    ? game::W_table().get_str(u32(comps.get_field(u32(T.mesh), pe, u32(f_mesh)))) : "";
                if (std::strncmp(mesh ? mesh : "", "SM_Bookcase", 11)) continue;
                if (runless < 5) std::printf("  (a place on a bookcase with no run: %s, under %s, %s)\n", object_name(e), object_name(pe),
                                             cat.rooms[s->room_idx].id);
                ++runless;
                runless_rm += !std::strcmp(cat.rooms[s->room_idx].id, "reaction-mass");
            }
            for (int i = 0; i < cat.item_count; ++i)
                if (cat.items[i].is_book && cat.items[i].home_room >= 0 && cat.items[i].home_room < cat.room_count) ++books_in[size_t(cat.items[i].home_room)];
            int bare = 0;
            for (int r = 0; r < cat.room_count; ++r)
                if (!cat.rooms[r].test && books_in[size_t(r)] > 0 && per_room[size_t(r)] == 0) { std::printf("  (%s: %d books, no slot)\n", cat.rooms[r].id, books_in[size_t(r)]); ++bare; }
            std::printf("slots: %d places on bookcases with no run (%d in Reaction Mass); %d rooms with books and no slot\n", runless,
                        runless_rm, bare);
            CHECK_EQ(runless_rm, 0);
            CHECK_EQ(bare, 0);
        }
        // EVERY HULL COLLIDER HAS ITS HULL (physics, 2026-11-28: the ConvexHull pool of 512 refused 299 of 811 hulls when the
        // scene was authored, silently; each read as its box, and the Catalogue Hall's grand-stair ramp was a solid 3 m block)
        {
            auto& comps = game::W_comps();
            const int hull_t = comps.find_type("ConvexHull");
            int wanted = 0, missing = 0;
            for (u32 i = 0, n = comps.instance_count(u32(T.collider)); i < n; ++i) {
                const int e = comps.instance_entity(u32(T.collider), i);
                if (comps.get_field(u32(T.collider), e, 2) != 3000) continue;     // (field 2: shape; 3000 a convex hull)
                ++wanted;
                if (hull_t < 0 || !comps.has(u32(hull_t), e)) {
                    if (missing < 5) std::printf("  (hull collider without its hull: %s)\n", object_name(e));
                    ++missing;
                }
            }
            std::printf("scene budget: %d hull colliders, %d without their hull\n", wanted, missing);
            CHECK_EQ(missing, 0);
        }
        // EVERY BOOK IN THE DATA IS IN THE HOUSE, WITH A HOME (2026-12-02; art's dressing review: three rooms'
        // 3,250 volumes were never imported as volumes, so those rooms could not reach 100 % and the house never completed)
        {
            const Catalog& cat = catalog();
            auto& comps = game::W_comps();
            std::vector<int> placed(size_t(cat.item_count), 0);
            int homeless = 0;
            std::vector<int> homes;                                // (every item's home from one pass: shelf_home_slot per
            const auto hp0 = std::chrono::steady_clock::now();     //  item was ~10^9 rule checks, round 39's gate's hang)
            shelf_home_slots_all(homes);
            // (the game's own pass: shelf_home_slot runs it at the first held book after a load and when the pools change --
            //  the player's one-off hitch, timed here in this build)
            std::printf("scene budget: the whole house's home pass took %.0f ms\n",
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - hp0).count());
            // EACH ROOM'S OWN PASS IS THE WHOLE HOUSE'S ANSWER (design ruling, 2026-12-10: shelve_room asks the room's own pass; this is
            // the check that the shortcut holds): for every book whose whole-house home is a place in a run (named places are
            // walked home_of's way), the room's pass gives the same place
            {
                const Catalog& cc = catalog();
                const u32 n = comps.instance_count(u32(T.item));
                std::vector<std::vector<u32>> by_room(size_t(cc.room_count));
                for (u32 i = 0; i < n; ++i) {
                    const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
                    if (it->cat < 0 || it->cat >= cc.item_count || i >= homes.size() || homes[i] < 0) continue;
                    const ItemDef& d = cc.items[it->cat];
                    const SlotState* hs = S(homes[i]);
                    const SlotRule* r = hs ? slot_rule(hs->rule_idx) : nullptr;
                    if (!d.is_book || d.home_room < 0 || !r || r->kind == RULE_ID || hs->run_name < 0) continue;
                    by_room[size_t(d.home_room)].push_back(i);
                }
                int compared = 0, differ = 0;
                double room_ms = 0;
                for (int ri = 0; ri < cc.room_count; ++ri) {
                    if (by_room[size_t(ri)].empty()) continue;
                    std::vector<int> mine;
                    const auto r0 = std::chrono::steady_clock::now();
                    shelf_home_slots_all(mine, ri);
                    room_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - r0).count();
                    for (u32 i : by_room[size_t(ri)]) {
                        ++compared;
                        if (i < mine.size() && mine[i] == homes[i]) continue;
                        if (differ++ < 5) {
                            const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
                            std::printf("  (the room's own pass differs: %s in %s: whole house slot %d, the room's %d)\n",
                                        cc.items[it->cat].id, cc.rooms[ri].id, homes[i], i < mine.size() ? mine[i] : -9);
                        }
                    }
                }
                std::printf("scene budget: each room's own home pass against the whole house's: %d books compared, %d differ "
                            "(the room passes %.0f ms in all)\n", compared, differ, room_ms);
                CHECK(compared > 20000);
                CHECK_EQ(differ, 0);
            }
            for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
                const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
                if (it->cat < 0 || it->cat >= cat.item_count) continue;
                ++placed[size_t(it->cat)];
                const ItemDef& d = cat.items[it->cat];
                if (d.is_book && d.has_call && d.home_room >= 0 && !cat.rooms[d.home_room].test &&
                    homes[i] < 0) {
                    if (homeless < 5) std::printf("  (a book with no home in the house: %s)\n", d.id);
                    ++homeless;
                }
            }
            {   // (the one pass gives shelf_home_slot's answer: 200 items, evenly through the pool, checked against it)
                const u32 n = comps.instance_count(u32(T.item));
                int differ = 0;
                for (u32 k = 0; k < 200 && n; ++k) {
                    const u32 i = u32((u64(k) * n) / 200);
                    const int one = shelf_home_slot_one(comps.instance_entity(u32(T.item), i));
                    if (one != homes[i]) {
                        if (differ < 5) std::printf("  (home of %s: one pass %d, shelf_home_slot %d)\n",
                                                    object_name(comps.instance_entity(u32(T.item), i)), homes[i], one);
                        ++differ;
                    }
                }
                CHECK_EQ(differ, 0);
                // THE NAMED PLACES, NOW BY INDEX (2026-12-10, mm_hands.cpp): one named book in ten checked against
                // the per-item scan (all of them would cost the ~30 s the index saves)
                int named = 0, ndiff = 0;
                for (u32 i = 0; i < n && i < homes.size(); ++i) {
                    const SlotState* hs = homes[i] >= 0 ? S(homes[i]) : nullptr;
                    const SlotRule* r = hs ? slot_rule(hs->rule_idx) : nullptr;
                    if (!r || r->kind != RULE_ID || named++ % 10 != 0) continue;
                    const int one = shelf_home_slot_one(comps.instance_entity(u32(T.item), i));
                    if (one != homes[i] && ndiff++ < 5)
                        std::printf("  (named home of %s: one pass %d, shelf_home_slot %d)\n", object_name(comps.instance_entity(u32(T.item), i)), homes[i], one);
                }
                std::printf("scene budget: %d books at a named place, one in ten checked against the per-item scan: %d differ\n", named, ndiff);
                CHECK(named > 500);
                CHECK_EQ(ndiff, 0);
            }
            {   // ONE NAME, ONE THING WITH SAVED STATE (2026-12-11, with saves that load in every later build): a save
                // finds an object by its path of names and its count among same-named siblings, so two siblings of one name
                // that keep state (a lamp lit, a door open, a reveal shown) trade it when one is added or moved. Books and
                // shelf slots are keyed by the game (mm_save_compat.cpp); the rest is counted here, and art renames them.
                // (26 on 2026-12-11 -- rooms' "Lamp"s, the Lens Room's two "Quist's Ribbon" -- renamed by art's unique names, with
                //  the save rename map in mm_save_compat.cpp): none allowed now
                constexpr int NAME_LINT_BASELINE = 0;
                std::map<std::pair<int, std::string>, int> group;
                std::set<int> seen;
                for (const int t : { T.door, T.lamp, T.use, T.pet, T.room, T.reveal, T.library, T.player }) {
                    if (t < 0) continue;
                    for (u32 i = 0, n = comps.instance_count(u32(t)); i < n; ++i) {
                        const int e = comps.instance_entity(u32(t), i);
                        if (!seen.insert(e).second || comps.has(u32(T.item), e) || comps.has(u32(T.slot), e)) continue;
                        ++group[{ game::W_entities().parent(e), object_name(e) }];
                    }
                }
                int offenders = 0;
                for (const auto& g : group) {
                    if (g.second < 2) continue;
                    if (offenders++ < 30) std::printf("  (same-named siblings with saved state: \"%s\" x%d under %s)\n", g.first.second.c_str(), g.second,
                                                      g.first.first >= 0 ? object_name(g.first.first) : "the root");
                }
                std::printf("scene budget: %d groups of same-named siblings with saved state (at most %d)\n", offenders, NAME_LINT_BASELINE);
                CHECK(offenders <= NAME_LINT_BASELINE);
            }
            {   // EVERY ITEM IN THE TREE OF THE ROOM IT LIES IN (from late-join's residency soak: a book authored in
                // one room's subtree but standing in another sleeps with the first, its floor absent, and slides away)
                int stray = 0;
                const u32 n = comps.instance_count(u32(T.item));
                for (u32 i = 0; i < n; ++i) {
                    const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
                    if (it->mode == IM_HELD || it->mode == IM_BAGGED) continue;
                    const int e = comps.instance_entity(u32(T.item), i);
                    const int re = room_at(world_pos(e));
                    const RoomState* rs = state_of<RoomState>(T.room, re);
                    if (!rs) continue;                                     // (between rooms: no room claims the point)
                    const int want = rs->root >= 0 ? rs->root : re;
                    // (the room's root an ancestor: round 39's triage walked to the very top, an unnamed scene node above
                    // every room's root, and counted 32,630 of 32,631 items stray)
                    bool under = false;
                    int top = e;
                    for (int q = e; q >= 0; q = game::W_entities().parent(q)) { top = q; if (q == want) { under = true; break; } }
                    if (!under) {
                        if (stray < 5) std::printf("  (an item in another room's tree: %s (e %d) at %.2f %.2f %.2f in %s, tree %s)\n",
                                                   it->cat >= 0 ? cat.items[it->cat].id : "?", e, X(e, 0), X(e, 1), X(e, 2),
                                                   object_name(re), object_name(top));
                        ++stray;
                    }
                }
                std::printf("scene budget: %d items in another room's tree\n", stray);
                CHECK_EQ(stray, 0);
            }
            int missing = 0, books = 0;
            std::vector<int> per_room(size_t(cat.room_count), 0);
            for (int c = 0; c < cat.item_count; ++c) {
                const ItemDef& d = cat.items[c];
                if (!d.is_book || d.home_room < 0 || cat.rooms[d.home_room].test) continue;
                ++books;
                if (placed[size_t(c)]) continue;
                if (missing < 5) std::printf("  (a book in the data with no object in the house: %s, room %s)\n", d.id, cat.rooms[d.home_room].id);
                ++missing;
                ++per_room[size_t(d.home_room)];
            }
            for (int r = 0; r < cat.room_count; ++r)
                if (per_room[size_t(r)]) std::printf("  (%s: %d of its books not in the house)\n", cat.rooms[r].id, per_room[size_t(r)]);
            std::printf("scene budget: %d books in the data, %d not in the house, %d with no home\n", books, missing, homeless);
            CHECK_EQ(missing, 0);
            CHECK_EQ(homeless, 0);
        }
        // EVERY SLOT'S RULE PARSES (the re-cut, 2026-11-30: the rule cache was a table of 32,768 string indices and the house
        // has 35,809 strings; every rule text past it -- the bedroom's, Novel's collar's -- had no rule, its slot took nothing)
        {
            auto& comps = game::W_comps();
            int slots = 0, ruleless = 0;
            for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
                const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
                ++slots;
                const SlotRule* r = slot_rule(s->rule_idx);
                if (!r || r->kind == RULE_BAD) {
                    if (ruleless < 5) std::printf("  (a slot whose rule does not parse: %s, rule \"%s\" at string %d)\n",
                                                  object_name(comps.instance_entity(u32(T.slot), i)),
                                                  game::W_table().get_str(u32(s->rule_idx)), s->rule_idx);
                    ++ruleless;
                }
            }
            std::printf("scene budget: %d slots, %d whose rule does not parse (%d distinct rules)\n", slots, ruleless, slot_rule_cache_count());
            CHECK_EQ(ruleless, 0);
        }
    }
    // (MM_SLICE_BUDGET_ONLY=1: the scene's budgets and homes only -- a quick check of a re-authored house, minutes not hours)
    if (const char* bo = std::getenv("MM_SLICE_BUDGET_ONLY"); bo && *bo == '1') {
        std::printf("mm_slice (budget only): %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    CHECK(snapshot_agrees(30, "at the start"));           // a joiner dropping in on a fresh game
    g_pl = -1;
    if (!(library() && library()->started))
        std::printf("  (scene: Library object %d, Night %d, Vestibule %d, Room: Vestibule %d, Librarian %d, %u items, %u rooms)\n",
                    find_object("Library"), find_object("Night"), find_object("Vestibule"), find_object("Room: Vestibule"),
                    find_object("Librarian"),
                    unsigned(game::W_comps().instance_count(u32(T.item))), unsigned(game::W_comps().instance_count(u32(T.room))));
    if (!(library() && library()->started))
        for (const char* tn : { "MeshRenderer", "Collider", "ConvexHull", "PointLight", "AudioSource", "Region", "AudioReverb", "MMLamp",
                                "MMItem", "MMSlot", "MMRoom", "MMLibrary", "MMPlayer", "RigidBody", "MMReveal" }) {
            const int tid = game::W_comps().find_type(tn);
            std::printf("    %s: type %d, %u instances\n", tn, tid, tid >= 0 ? unsigned(game::W_comps().instance_count(u32(tid))) : 0u);
        }
    g_pl = E("Librarian");
    CHECK(g_pl >= 0);
    CHECK(physics().name() != nullptr);
    if (std::getenv("MM_FLOOR_ROOMS")) {                  // the opt-in floor lane (physics' survey: one room awake at a time)
        floor_rooms();
        std::printf("mm_slice (floor rooms): %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    CHECK(quick_save_round_trip());
    CHECK(absent_copy_on_load());
    CHECK(quick_load_full_house());
    // (MM_SLICE_BUDGET_ONLY=2: the budgets, then the two quick-load checks, then out -- their triage in minutes)
    //  ... and since 2026-12-03 (the run table's 3,275 unjudged places were found only by a booked gate) the quick
    //  data-integrity sections too: the slice's books and the shelf runs, every 'activate' names an object, one thing one home
    //  ... and (round 40: the gate found 10 unreachable places, 13 strewn books in statics, 5 on end) every home
    //  slot reachable, no text cut short, the mess as authored and settled, row outlines and spines out
    // MM_SLICE_JUMP=hearth-hall (round 41: the bannocks' diagnostics without three hours to reach room 15): the door
    // paid, the hearth laid and lit, the bannocks, then out. Not the slice's story (nothing before it is done), only the girdle
    if (const char* jump = std::getenv("MM_SLICE_JUMP"); jump && !std::strcmp(jump, "hearth-hall")) {
        SECTION("JUMP: the Hearth Hall's bannocks alone");
        learn("kindle", 3);
        if (bal("renown") < 5) grant("renown", 5 - bal("renown"));
        library_set_flag("hearth-open");                  // (its door also wants the library 25 % restored: a fresh house is not)
        through("Hearth Hall Door");
        std::printf("  (jump: hearth-open %d, in the Hearth Hall %d)\n", int(flag("hearth-open")), int(room_of(g_pl) == E("Room: Hearth Hall")));
        for (const char* what : { "ash", "kindling", "turf", "log" }) {
            char id[40];
            std::snprintf(id, sizeof(id), "hearth-hall.%s", what);
            CHECK(shelve(id));
        }
        ticks(2);
        kindle(E("Hearth Fire"));
        ticks(2);
        // (the jump's fresh house: the full slice lights it in section 15; here, if the Kindle did not take, say why and light
        //  it by its flag -- the jump is for the girdle)
        if (!flag("hearth-lit")) {
            std::printf("  (jump: the Kindle did not light the hearth: lay-the-hearth solved %d, the last word \"%s\"; lit by its flag)\n",
                        int(solved("hearth-hall.lay-the-hearth")), message_text(0, nullptr));
            library_set_flag("hearth-lit");
        }
        hearth_bannocks();
        std::printf("mm_slice (jump: hearth-hall): %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    // (const bool triage: hoisted above the first section -- the section runner)
    if (!triage) {
    SECTION("the letter in your hands at New Game");
    // THE LETTER IN YOUR HANDS AT NEW GAME (design ruling, 2026-11-28): the keeper starts holding the letter of appointment; set
    // down here, so what follows begins with empty hands as it was written
    {
        for (int k = 0; k < 10 && P(g_pl) && P(g_pl)->held < 0; ++k) ticks(1);
        const int letter = item_named("letter-of-appointment");
        CHECK(letter >= 0 && P(g_pl) && P(g_pl)->held == letter);
        if (P(g_pl) && P(g_pl)->held >= 0) { game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(2); }
    }
    }   // (!triage)
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(2, "NO DOOR INTO A LOCKED ROOM") {
    // ---- NO DOOR INTO A LOCKED ROOM (2026-12-03: the bot's Vestibule run walked into the Cellar Archive at 28 %:
    // the Undercroft's lock was flag:bag, the room's rule the bag AND the house at 45 %). The bag found at New Game, the
    // house far from 45 %: the door's own lock holds, the room's does not, and the keeper stays in the Vestibule. Then the
    // whole house: every door end into a room still locked keeps the keeper out, whether its own lock refuses or the room's
    // (round 40: writing's e61ce121 gave the Undercroft door the room's own rule, so now its own lock refuses). The world is
    // put back after.
    {
        using namespace game;
        const int before = bliss_snapshot_write();
        CHECK(before > 0);
        const std::vector<unsigned char> as_was(bliss_snapshot_buffer(), bliss_snapshot_buffer() + (before > 0 ? before : 0));
        const int cellar = catalog().find_room("cellar-archive");
        CHECK(cellar >= 0 && !room_unlocked_idx(cellar));
        library_set_flag("bag");
        ticks(2);
        CHECK(cellar >= 0 && !room_unlocked_idx(cellar));        // the bag alone: the house is not 45 % restored
        auto& comps = W_comps();
        int tried = 0, let_in = 0, undercroft = 0;
        for (u32 i = 0, n = comps.instance_count(u32(T.door)); i < n; ++i) {
            const int de = comps.instance_entity(u32(T.door), i);
            const auto* d = static_cast<const DoorState*>(comps.instance_state(u32(T.door), i));
            if (!d || d->def < 0 || !active(de)) continue;
            const DoorDef& dd = catalog().doors[d->def];
            const int far_room = dd.room[d->end > 500 ? 0 : 1];
            if (far_room < 0 || dd.room[0] == dd.room[1] || room_unlocked_idx(far_room)) continue;   // (its own lock or the room's: either keeps the keeper out)
            undercroft += !std::strcmp(dd.id, "vestibule-undercroft") ? 1 : 0;
            go_to(de);                                             // at the door (the test's own walk, between rooms without one)
            const int at = room_idx_at(world_pos(g_pl));
            world_cmd_game(OP_GRAB, g_pl, de, 0, 0, 0);
            ticks(3);
            ++tried;
            const int now_idx = room_idx_at(world_pos(g_pl));
            if ((now_idx == far_room && at != far_room) || room_unlocked_idx(far_room)) {
                if (let_in < 5) std::printf("  (door %s end %d let the keeper into %s, a locked room)\n", dd.id, d->end > 500 ? 1 : 0, catalog().rooms[far_room].id);
                ++let_in;
            }
        }
        std::printf("no door into a locked room: %d door ends into a locked room, %d let the keeper in\n", tried, let_in);
        CHECK(undercroft >= 1);                                    // the Vestibule's Undercroft door was among them
        CHECK_EQ(let_in, 0);
        load_scene();
        std::memcpy(bliss_snapshot_buffer(), as_was.data(), as_was.size());
        CHECK(bliss_snapshot_restore(before));
        g_pl = E("Librarian");
        ticks(1);                                                  // (the load's pending fold of absent copies runs now)
        CHECK(!flag("bag"));
    }
    // ---- A BOOK ONLY WHERE IT FITS (FP-11, the playtest 2026-12-13: a folio was offered and shelved on an octavo row).
    // Every slot's clear space (MMSlot clear_h / clear_d / clear_w, from author_slice) takes the book whose home it is: no
    // book's home is too small for it. And a folio held at an empty slot too short for it is refused (it stays in the
    // hands, the slot empty). The world is put back after
    {
        using namespace game;
        auto& comps = W_comps();
        int sized = 0, homes = 0, misfit = 0;
        for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i)
            sized += static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i))->clear_h > 0 ? 1 : 0;
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
            const int e = comps.instance_entity(u32(T.item), i);
            const int home = shelf_home_slot(e);
            if (home < 0) continue;
            ++homes;
            if (!slot_fits(home, e)) {
                if (misfit < 8) std::printf("  (FP-11: %s's home is too small for it)\n", catalog().items[I(e)->cat].id);
                ++misfit;
            }
        }
        CHECK_EQ(misfit, 0);
        int folio = -1, small = -1;
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n && folio < 0; ++i) {
            const int e = comps.instance_entity(u32(T.item), i);
            i32 h = 0, d = 0, w = 0;
            if (I(e)->mode == IM_LOOSE && book_fit_size(e, &h, &d, &w) && h >= 400) folio = e;
        }
        for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n && small < 0; ++i) {
            const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
            const int se = comps.instance_entity(u32(T.slot), i);
            if (s->occupant < 0 && s->clear_h > 0 && s->clear_h < UM(400) && in_world(se)) small = se;
        }
        bool refused = false;
        if (sized && folio >= 0 && small >= 0) {
            const int before = bliss_snapshot_write();
            const std::vector<unsigned char> as_was(bliss_snapshot_buffer(), bliss_snapshot_buffer() + (before > 0 ? before : 0));
            CHECK(!slot_fits(small, folio));
            if (P(g_pl)->held >= 0) { world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(1); }
            go_to(small);
            hands_take(P(g_pl), g_pl, folio, true);
            world_cmd_game(OP_PLACE, g_pl, small, 0, 0, 0);
            ticks(2);
            refused = P(g_pl)->held == folio && S(small)->occupant < 0;
            CHECK(refused);
            load_scene();
            std::memcpy(bliss_snapshot_buffer(), as_was.data(), as_was.size());
            CHECK(bliss_snapshot_restore(before));
            g_pl = E("Librarian");
            ticks(1);
        }
        std::printf("a book only where it fits: %d of %d slots sized; %d books' homes, %d too small; a folio at a short slot %s\n",
                    sized, int(comps.instance_count(u32(T.slot))), homes, misfit,
                    !sized ? "(the scene has no sizes yet)" : refused ? "refused" : "NOT refused");
        CHECK(sized > 0);                                          // (the scene is authored with them)
    }
    // ---- THE OBJECTIVES AND MARK SHELF (design ruling, 2026-12-13; project/data/objectives.json). At New Game the first is the first
    // book (the letter in hand is no book), and the HUD has its line. Ten books taken up and shelved home: the tutorial is
    // done in the director's order (each one note), every keeper knows Mark Shelf, and the route's first objective is current. Mark
    // Shelf marks a shelf at its slot or at a book on it, moves to another, and comes off cast again on the marked one. The
    // world is put back after.
    {
        using namespace game;
        CHECK(catalog().objective_count >= 3);
        CHECK(find_object("HUD Objective") >= 0 && find_object("HUD Objective Note") >= 0);
        const int first = objective_current();
        CHECK(first >= 0 && !std::strcmp(catalog().objectives[first].id, "tutorial.first-book"));
        const int before = bliss_snapshot_write();
        CHECK(before > 0);
        const std::vector<unsigned char> as_was(bliss_snapshot_buffer(), bliss_snapshot_buffer() + (before > 0 ? before : 0));
        auto& comps = W_comps();
        const int here = room_idx_at(world_pos(g_pl));
        const int serial0 = objective_serial();
        int shelved = 0;
        for (int pass = 0; pass < 2 && shelved < 10; ++pass)           // (this room's books first, then any)
            for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n && shelved < 10; ++i) {
                const int e = comps.instance_entity(u32(T.item), i);
                const ItemState* it = I(e);
                if (!it || it->cat < 0 || !catalog().items[it->cat].is_book || it->mode != IM_LOOSE) continue;
                if (pass == 0 && room_idx_at(world_pos(e)) != here) continue;
                const int home = shelf_home_slot(e);
                if (home < 0 || !S(home) || S(home)->occupant >= 0 || (I(e)->flags & IF_SHELVE_CLAIMED)) continue;
                if (P(g_pl)->held >= 0) { world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(1); }
                if (!hands_take(P(g_pl), g_pl, e, true)) continue;
                if (hands_shelve(g_pl, e, home) && (I(e)->flags & IF_SHELVE_CLAIMED)) ++shelved;
                ticks(1);
            }
        CHECK_EQ(shelved, 10);
        ticks(T10(12));                                            // (the objectives step twice a second)
        const LibraryState* lib = library();
        int tut_done = 0;
        for (int k = 0; k < 3; ++k)
            for (int j = 0; j < 96 && lib; ++j) tut_done += lib->objectives_done[j] == i32(catalog().objectives[k].hash) ? 1 : 0;
        CHECK_EQ(tut_done, 3);
        CHECK(objective_serial() - serial0 >= 3);                  // each its own note
        const int now = objective_current();
        CHECK(now > 2 || now == -1);
        int knowing = 0, bodies = 0;
        for (u32 i = 0, n = comps.instance_count(u32(T.player)); i < n; ++i) {
            if (!in_world(comps.instance_entity(u32(T.player), i))) continue;      // (the template joiners are made from)
            ++bodies;
            SpellView sv = spell_view(static_cast<PlayerState*>(comps.instance_state(u32(T.player), i)));
            knowing += spells_knows(sv, fact_hash("mark")) ? 1 : 0;
        }
        CHECK(bodies > 0 && knowing == bodies);
        // MARK SHELF: at a slot (its shelf), at a book on another shelf (moved), again on it (off)
        const u32 mark = fact_hash("mark");
        // (two of this room's shelf slots on different shelves; the second shelf's target is a book on it when there is one,
        //  else the slot itself -- on e2007d8a: the Vestibule had no two shelved books on two shelves at this point)
        int slot_a = -1, slot_b = -1;
        for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n && (slot_a < 0 || slot_b < 0); ++i) {
            const int se = comps.instance_entity(u32(T.slot), i);
            const SlotState* ss = S(se);
            if (!ss || ss->clear_h <= 0 || room_idx_at(world_pos(se)) != here) continue;   // (a shelf slot: it has a row)
            if (slot_a < 0) slot_a = se;
            else if (!same_shelf_row(slot_a, se)) slot_b = se;
        }
        const int book_b = slot_b >= 0 && S(slot_b)->occupant >= 0 ? S(slot_b)->occupant : slot_b;
        CHECK(slot_a >= 0 && slot_b >= 0);
        if (slot_a >= 0 && slot_b >= 0) {
            go_to(slot_a);
            world_cmd_game(OP_CAST, g_pl, int(mark), slot_a, 0, 0);
            ticks(2);
            CHECK(P(g_pl)->mark_slot >= 0 && same_shelf_row(P(g_pl)->mark_slot, slot_a));
            ticks(T10(6));                                         // "Mark a shelf." is done: the route's first is current
            const int after_mark = objective_current();
            CHECK(after_mark > 3 || after_mark == -1);
            go_to(book_b);
            world_cmd_game(OP_CAST, g_pl, int(mark), book_b, 0, 0);
            ticks(2);
            CHECK(P(g_pl)->mark_slot >= 0 && same_shelf_row(P(g_pl)->mark_slot, slot_b));
            world_cmd_game(OP_CAST, g_pl, int(mark), book_b, 0, 0);
            ticks(2);
            CHECK_EQ(P(g_pl)->mark_slot, -1);
        }
        std::printf("objectives: %d of %d; first %s; ten books shelved, the tutorial %d/3 done (%d notes), now %s; Mark Shelf known "
                    "by %d of %d keepers, marked and moved and taken off\n", catalog().objective_count, catalog().objective_count,
                    first >= 0 ? catalog().objectives[first].id : "-", tut_done, objective_serial() - serial0,
                    now >= 0 ? catalog().objectives[now].id : "(all done)", knowing, bodies);
        load_scene();
        std::memcpy(bliss_snapshot_buffer(), as_was.data(), as_was.size());
        CHECK(bliss_snapshot_restore(before));
        g_pl = E("Librarian");
        ticks(1);
        CHECK(objective_current() == first);
    }

    if (!triage) {
    SECTION("a joiner dropping in WHILE the host carries a book (e2e_coop4, 2026...");
    // ---- a joiner dropping in WHILE the host carries a book (e2e_coop4, 2026-11-28: a joiner that
    //      arrived mid-carry put the keeper and the book elsewhere on its first ticks, and the host
    //      resynced it): the snapshot taken with the book swinging into the hand, then mid-walk ----
    {
        int book = -1;
        for (u32 i = 0, n = game::W_comps().instance_count(u32(T.item)); i < n && book < 0; ++i) {
            const int e = game::W_comps().instance_entity(u32(T.item), i);
            if (active(e) && room_of(e) == room_of(g_pl)) book = e;
        }
        CHECK(book >= 0);
        if (book >= 0) {
            use(book);                                         // beside it, OP_GRAB, a frame
            CHECK(P(g_pl) && P(g_pl)->held == book);
            CHECK(snapshot_agrees(30, "mid-carry: the book swinging into the hand"));
            go_to(E("Room: Vestibule"));                       // the keeper moved, the book follows the hand
            CHECK(snapshot_agrees(30, "mid-carry: the keeper just moved, the book following"));
            game::world_cmd_game(OP_GRAB, g_pl, book, 0, 0, 0);   // let it go again (a grab of the held thing drops it)
            ticks(10);
        }
    }
    // audio's cue file (project/data/audio_cues.json) is read by its schema, not mistaken for rooms
    {
        const AudioEventDef* grab = catalog().audio.event(fact_hash("item.grab"));
        CHECK(grab && grab->nvar == 3);
        const AudioEventDef* placed = catalog().audio.event(fact_hash("item.place_correct"));
        CHECK(placed && placed->where == AW_POSITION && placed->ref_mm == 1000 && placed->then_clip >= 0);
        const AudioEventDef* curse = catalog().audio.event(fact_hash("curse.trigger"));
        CHECK(curse && curse->nduck == 1 && curse->duck[0].mixer == 5 && curse->duck[0].gain_milli == 600);
        const AudioRoomDef* vest = catalog().audio.room(fact_hash("vestibule"));
        CHECK(vest && vest->footstep == fact_hash("footstep.stone") && vest->layer_at[1] == 33 && vest->bed[AUTUMN][1] >= 0);
        CHECK(catalog().find_room("vestibule") >= 0);
        const AudioEventDef* through = catalog().audio.event(fact_hash("portal.through"));   // the portal sequence
        CHECK(through && through->nvar == 3);
        CHECK(catalog().audio.event(fact_hash("portal.oak.close")) && catalog().audio.event(fact_hash("portal.oak.open")));
    }

    }   // (!triage)
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(3, "the slice's 42 books are all in the scene, and every one that is sh...") {
    // ---- the slice's 42 books are all in the scene, and every one that is shelved has a home that takes it ----
    {
        int present = 0, homed = 0, shelvable = 0, vols = 0;
        for (const char* id : SLICE_BOOKS) {
            const std::vector<int> vs = volumes_of(id);
            if (vs.empty()) continue;
            ++present;
            for (int e : vs) {
                ++vols;
                const ItemDef& d = catalog().items[I(e)->cat];
                if (d.forbidden) continue;                 // the loop diary: a teaser, not shelvable yet
                ++shelvable;
                if (home_of(e) >= 0 || I(e)->mode == IM_SLOTTED) ++homed;
                else std::printf("  (no home slot takes %s)\n", d.id);
            }
        }
        CHECK_EQ(present, 42);
        CHECK(vols > 80);                                  // VOLUMES: the Vestibule and the Reading Room cut into theirs
        CHECK_EQ(homed, shelvable);
        std::printf("slice books: 42 as %d volumes\n", vols);
        // and every home slot is somebody's: a room can reach 100 %
        auto& comps = game::W_comps();
        int orphan = 0;
        // (once per distinct rule, not per slot: 32,635 slots x 32,631 items was ~10^9 rule checks, round 39's gate's
        //  second silent 20 minutes; the house has ~1,400 distinct rules)
        std::unordered_map<int, bool> rule_takes;
        for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
            const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
            const SlotRule* r = slot_rule(s->rule_idx);
            auto found = rule_takes.find(s->rule_idx);
            if (found == rule_takes.end()) {
                bool takes = false;
                for (u32 j = 0, m = comps.instance_count(u32(T.item)); j < m && !takes; ++j) {
                    const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), j));
                    takes = r && it->cat >= 0 && slot_rule_accepts(*r, catalog(), catalog().items[it->cat]);
                }
                found = rule_takes.emplace(s->rule_idx, takes).first;
            }
            const bool any = found->second;
            if (!any && s->room_idx < 0 && r && r->kind == RULE_KIND) continue;   // a holding place (the toppled case, drawer four)
            if (!any) { ++orphan; std::printf("  (slot %s takes nothing in the scene: rule %d)\n", object_name(comps.instance_entity(u32(T.slot), i)), s->rule_idx); }
        }
        CHECK_EQ(orphan, 0);
        ticks(1);
        CHECK_EQ(runs_overflowed(), 0);                       // every shelf run is judged (the run table's caps)
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(4, "EVERY HOME SLOT REACHABLE (the playtest 2026-11-27b #2: 'not all...") {
    // ---- EVERY HOME SLOT REACHABLE (the playtest 2026-11-27b #2: "not all of these books have reachable shelves"): for
    // every shelf place a book of the house calls home, room by room (the keeper standing in it, so its geometry is awake):
    // its open side (the way with the most free air), a place to stand 0.6 m out that way on a floor or a gallery, the
    // place free to stand in, the slot within the hands' reach of the eye there, and nothing between the eye and the slot
    {
        auto& comps = game::W_comps();
        auto v3 = [](float x, float y, float z) { return Vec3fp{ milli_fp(mu(x)), milli_fp(mu(y)), milli_fp(mu(z)) }; };
        auto cast = [&](float ox, float oy, float oz, float dx, float dy, float dz, float max) {
            const float l = std::sqrt(dx * dx + dy * dy + dz * dz);
            return fp_milli(physics().cast_static(v3(ox, oy, oz), v3(dx / l, dy / l, dz / l), milli_fp(mu(max)))) / 1000.f;
        };
        const float eye_h = P(g_pl)->eye_height / 1000.f, reach = P(g_pl)->reach / 1000.f;
        int bad = 0, total = 0, walked = 0;
        // ONE WALK A CELL (round 40's gate: the walk took 30 min, ~15 casts for each of 31,368 places): the places of one run
        // within the same 0.2 m along the floor and 0.1 m in height share their standing and their reach, so the casts run
        // once a cell and every place in it takes that verdict (each still counted, and named if it fails)
        struct Verdict { const char* why; float floor_y, to_slot, best; };
        std::map<std::tuple<int, int, int, int>, Verdict> cells;
        for (int ri = 0; ri < catalog().room_count; ++ri) {
            const int re = [&] { for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i)
                                     if (static_cast<const RoomState*>(comps.instance_state(u32(T.room), i))->room_idx == ri)
                                         return comps.instance_entity(u32(T.room), i);
                                 return -1; }();
            if (re < 0) continue;
            put_player(X(re, 0), X(re, 2));
            ticks(2);
            int room_bad = 0;
            for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
                const int se = comps.instance_entity(u32(T.slot), i);
                const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
                const SlotRule* r = slot_rule(s->rule_idx);
                if (s->room_idx != ri || !r || r->kind == RULE_ID || r->kind == RULE_KIND || s->run_name < 0) continue;   // shelf places
                ++total;
                const float sx = X(se, 0), sy = X(se, 1), sz = X(se, 2);
                const auto cell_key = std::make_tuple(s->run_name, int(std::floor(sx / 0.2f)), int(std::floor(sy / 0.1f)), int(std::floor(sz / 0.2f)));
                if (auto hit = cells.find(cell_key); hit != cells.end()) {
                    if (hit->second.why) {
                        if (room_bad < 4 || room_bad % 20 == 0) std::printf("  (unreachable %s place %s #%d at %.2f %.2f %.2f: %s; stand at %.2f, eye %.2f m from it, open %.2f m)\n",
                                                      catalog().rooms[ri].id, game::W_table().get_str(u32(s->run)), int(s->order / 1000), sx, sy, sz, hit->second.why,
                                                      hit->second.floor_y, hit->second.to_slot, hit->second.best);
                        ++room_bad;
                    }
                    continue;
                }
                ++walked;
                // its open sides: of eight ways, those with free air at the slot's height (up to 2 m), the most open first
                std::pair<float, int> ways[8];
                for (int k = 0; k < 8; ++k) {
                    const float a = float(k) * 0.785398f;
                    ways[k] = { -cast(sx, sy + 0.05f, sz, std::sin(a), 0, std::cos(a), 2.0f), k };
                }
                std::sort(ways, ways + 8);
                const float best = -ways[0].first;
                // a place to stand on its open side (0.6, 0.9 or 1.2 m out), the eye standing or crouched (C): the
                // first that works; the reason the nearest one fails, when none does
                const char* why = nullptr;
                float floor_y = 0, to_slot = 0;
                const float eyes[2] = { eye_h, P(g_pl)->crouch_eye / 1000.f };
                for (int wi = 0; wi < 8 && (wi == 0 || why); ++wi)
                for (float out : { 0.6f, 0.9f, 1.2f }) {
                    if (wi > 0 && -ways[wi].first < 0.5f) break;           // a side with no air to stand in
                    const float wa = float(ways[wi].second) * 0.785398f, bx = std::sin(wa), bz = std::cos(wa);
                    const float px = sx + bx * out, pz = sz + bz * out;
                    const float down = cast(px, sy + 0.3f, pz, 0, -1, 0, 6.0f);
                    const char* w = nullptr;
                    floor_y = sy + 0.3f - down;
                    if (best < 0.5f) w = "boxed in (no open side)";
                    else if (down >= 5.99f) w = "nothing to stand on below";
                    else if (physics().overlaps_static(v3(px, floor_y + 0.9f, pz), milli_fp(mu(0.25f)))) w = "no room to stand";
                    else {
                        w = "out of reach";
                        for (float eh : eyes) {
                            const float ex = px, ey = floor_y + eh, ez = pz;
                            to_slot = std::sqrt((sx - ex) * (sx - ex) + (sy - ey) * (sy - ey) + (sz - ez) * (sz - ez));
                            if (to_slot > reach) continue;
                            if (cast(ex, ey, ez, sx - ex, sy - ey, sz - ez, to_slot) < to_slot - 0.45f) { w = "something in the way"; continue; }
                            w = nullptr;
                            break;
                        }
                    }
                    if (!w) { why = nullptr; break; }
                    if (!why) why = w;                         // the nearest stance's reason
                }
                cells[cell_key] = Verdict{ why, floor_y, to_slot, best };
                if (why) {
                    if (room_bad < 4 || room_bad % 20 == 0) {
                        std::printf("  (unreachable %s place %s #%d at %.2f %.2f %.2f: %s; stand at %.2f, eye %.2f m from it, open %.2f m)\n",
                                    catalog().rooms[ri].id, game::W_table().get_str(u32(s->run)), int(s->order / 1000), sx, sy, sz, why,
                                    floor_y, to_slot, best);
                        // WHAT IS IN THE WAY, BY NAME (batch gate 728c7f72: the Reading Room's 173 gallery places, "no room to
                        // stand", open 0.5-0.78 m, where the scene's own colliders leave 1.5 m of walkway): the open side's
                        // ray and the nearest stance's ray down, each with the object it meets
                        const float wa = float(ways[0].second) * 0.785398f, bx = std::sin(wa), bz = std::cos(wa);
                        auto hit_of = [&](float ox, float oy, float oz, float dx, float dy, float dz, float max, char* buf, size_t n) {
                            const float o3[3] = { ox, oy, oz }, d3[3] = { dx, dy, dz };
                            RayHit h;
                            if (physics().raycast(o3, d3, max, Q_ALL, -1, &h) && h.entity >= 0) {
                                const int par = game::W_entities().parent(h.entity);
                                std::snprintf(buf, n, "%s (of %s) at %.2f m, %.2f %.2f %.2f", object_name(h.entity), par >= 0 ? object_name(par) : "-",
                                              h.dist, h.x, h.y, h.z);
                            } else std::snprintf(buf, n, "nothing within %.1f m", max);
                        };
                        char side[192], below[192];
                        hit_of(sx, sy + 0.05f, sz, bx, 0, bz, 2.0f, side, sizeof(side));
                        hit_of(sx + bx * 0.6f, sy + 0.3f, sz + bz * 0.6f, 0, -1, 0, 6.0f, below, sizeof(below));
                        std::printf("    (its open side, %d of 8: %s; below the stance 0.6 m out: %s)\n", ways[0].second, side, below);
                    }
                    ++room_bad;
                }
            }
            if (room_bad) std::printf("unreachable places in %s: %d\n", catalog().rooms[ri].id, room_bad);
            bad += room_bad;
        }
        std::printf("shelf places: %d, unreachable %d\n", total, bad);
        CHECK(total > 1000);
        CHECK_EQ(bad, 0);                                     // every shelf place in the house can be reached
        // NO SHOWN TEXT CUT SHORT (design ruling, playtest 2026-11-27d: "kept in the Margin; before the" cut at 32): not one string the
        // catalogue loaded was cut to fit its field
        {
            const char* first = "";
            const int cut = catalog_truncations(&first);
            if (cut) std::printf("  (catalogue strings cut to fit: %d, the first: %s)\n", cut, first);
            CHECK_EQ(cut, 0);
        }
        CHECK_EQ(check_inside_statics("as authored"), 0);
        check_mess("as authored");
        check_mess("settled", true);                        // (design ruling: "after physics settles", not only as authored)
        // EVERY HELD BOOK LIGHTS ITS ROW (design ruling, playtest 2026-11-27c: "some of the books don't seem to highlight any shelves"):
        // every book with a home slot has an outline frame for that slot's row (src/mm_player.cpp row_frame_at)
        {
            // (by the home slots themselves, not book by book: shelf_home_slot per book scanned every slot and every item, ~32k x
            //  64k, and this block took round 40's A/B past its hour; a book's frame is its home's, and every run place and named
            //  place is some book's home: "the slice's books"' orphan check)
            int homed = 0, framed = 0, unframed = 0, marked = 0;
            std::map<std::string, int> on;                        // what the unframed slots stand on
            for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
                const int slot = comps.instance_entity(u32(T.slot), i);
                const auto* ss = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
                const SlotRule* r = slot_rule(ss->rule_idx);
                if (!r || (ss->run_name < 0 && r->kind != RULE_ID)) continue;   // a home: a run's place or a named place
                ++homed;
                if (row_frame_kind(slot) >= 0) { ++framed; continue; }
                const int cs = game::W_entities().parent(slot);
                const char* m = cs > 0 && T.mesh >= 0 && comps.has(u32(T.mesh), cs) ? game::W_table().get_str(u32(comps.get_field(u32(T.mesh), cs, 0))) : nullptr;
                // a fixture's slot (not a case's row): the pale book stands in it instead (src/mm_player.cpp); a CASE's
                // row with no frame is the failure
                const bool a_case = m && (std::strstr(m, "Bookcase") || std::strstr(m, "RegisterCase") || std::strstr(m, "LedgerBay"));
                if (!a_case) { ++marked; continue; }
                ++unframed;
                char key[160];
                std::snprintf(key, sizeof(key), "%s (%s)", m, ss->room_idx >= 0 ? catalog().rooms[ss->room_idx].id : "no room");
                std::string k(key);
                if (!on.count(k)) std::printf("  (no outline for its row: %s, e.g. %s)\n", key, object_name(slot));
                ++on[k];
            }
            for (const auto& kv : on) std::printf("  (unframed: %d on %s)\n", kv.second, kv.first.c_str());
            std::printf("row outlines: %d home slots, %d framed, %d marked on a fixture, %d on a case unframed\n",
                        homed, framed, marked, unframed);
            CHECK(homed > 2000);
            CHECK_EQ(unframed, 0);
        }
        // SPINE OUT, ON EVERY CASE (design ruling, playtest 2026-11-27c: "in this shelf, books are being put sideways", the Register
        // Case; the ledger bays' slots were turned too): every slot on a case (a bookcase, the Register Case, a ledger bay)
        // faces as its case does, so a book set in it shows its spine (its own -z) out of the case's front; and every book
        // standing in one lies across the row (its thickness, its own x, along the case's x: THE BOOK CONVENTION)
        {
            int slots = 0, turned = 0, books_in = 0, across = 0;
            auto& ents = game::W_entities();
            for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
                const int s = comps.instance_entity(u32(T.slot), i);
                const int cs = ents.parent(s);
                const char* m = cs > 0 && T.mesh >= 0 && comps.has(u32(T.mesh), cs) ? game::W_table().get_str(u32(comps.get_field(u32(T.mesh), cs, 0))) : nullptr;
                if (!m || !(std::strstr(m, "Bookcase") || std::strstr(m, "RegisterCase") || std::strstr(m, "LedgerBay"))) continue;
                ++slots;
                if (std::abs(fp_milli(ents.local(s).rot.w)) < 999) {
                    if (turned++ < 4) std::printf("  (a slot turned on its case: %s on %s, in %s)\n", object_name(s), m,
                                                  catalog().rooms[std::max(0, static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i))->room_idx)].id);
                }
                const int occ = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i))->occupant;
                if (occ >= 0) {
                    ++books_in;
                    const Vec3fp bx = bliss::q_rotate(ents.world(occ).rot, Vec3fp{ fp::from_int(1), fp::from_int(0), fp::from_int(0) });
                    const Vec3fp cx = bliss::q_rotate(ents.world(cs).rot, Vec3fp{ fp::from_int(1), fp::from_int(0), fp::from_int(0) });
                    const int dot = fp_milli(bx.x * cx.x + bx.y * cx.y + bx.z * cx.z);
                    if (std::abs(dot) < 966) {
                        if (across++ < 4) {
                            const bliss::Transform& bw = ents.world(occ);
                            const bliss::Transform& sw = ents.world(s);
                            const bliss::Transform& cw = ents.world(cs);
                            auto q4 = [](const Quatfp& q) { return std::array<int, 4>{ fp_milli(q.x), fp_milli(q.y), fp_milli(q.z), fp_milli(q.w) }; };
                            const auto bq = q4(bw.rot), sq = q4(sw.rot), cq = q4(cw.rot), lq = q4(ents.local(occ).rot);
                            std::printf("  (a book not across its row: %s on %s; the book at %.3f %.3f %.3f rot %d %d %d %d (local %d %d %d %d, "
                                        "parent %d, mode %d, frozen %d); its slot %s at %.3f %.3f %.3f rot %d %d %d %d; the case %s at %.3f %.3f %.3f "
                                        "rot %d %d %d %d)\n", catalog().items[I(occ)->cat].id, m,
                                        X(occ, 0), X(occ, 1), X(occ, 2), bq[0], bq[1], bq[2], bq[3], lq[0], lq[1], lq[2], lq[3], ents.parent(occ),
                                        int(I(occ)->mode), game::world_rb_frozen(occ) ? 1 : 0, object_name(s), X(s, 0), X(s, 1), X(s, 2),
                                        sq[0], sq[1], sq[2], sq[3], object_name(cs), X(cs, 0), X(cs, 1), X(cs, 2), cq[0], cq[1], cq[2], cq[3]);
                        }
                    }
                }
            }
            std::printf("spine out: %d case slots, %d turned; %d books standing in them, %d not across the row\n", slots, turned, books_in, across);
            CHECK(slots > 2000);
            CHECK_EQ(turned, 0);
            CHECK_EQ(across, 0);
        }
        put_player(X(E("Room: Vestibule"), 0), X(E("Room: Vestibule"), 2));
        ticks(2);
        int unstarted = 0;
        for (u32 j = 0, m = comps.instance_count(u32(T.item)); j < m; ++j)
            if (static_cast<const ItemState*>(comps.instance_state(u32(T.item), j))->cat < 0) {
                if (unstarted++ < 3) std::printf("  (item %s: cat %d)\n", object_name(comps.instance_entity(u32(T.item), j)),
                                                 static_cast<const ItemState*>(comps.instance_state(u32(T.item), j))->cat);
            }
        CHECK_EQ(unstarted, 0);
    }

    if (!triage) {
    SECTION("the rooms: separate, distant places; only the occupied one is awake");
    // ---- the rooms: separate, distant places; only the occupied one is awake ----
    CHECK(room_open("vestibule"));
    CHECK(!room_open("reading-room"));
    CHECK(!room_open("bindery"));
    CHECK(room_of(g_pl) == E("Room: Vestibule"));
    CHECK(!dormant("vestibule"));
    CHECK(dormant("reading-room") && dormant("bindery"));
    CHECK(!in_world(item_named("qasida-of-the-lamp")));     // a book in a dormant room is out of the world
    CHECK(std::fabs(X(E("Room: Reading Room"), 0) - X(E("Room: Vestibule"), 0)) > 200.f);
    {                                                       // the letter sits in its rack: 1 of the room's places
        int total = 0;
        auto& rc = game::W_comps();
        for (u32 i = 0, n = rc.instance_count(u32(T.room)); i < n; ++i) {
            const auto* r = static_cast<const RoomState*>(rc.instance_state(u32(T.room), i));
            if (r->room_idx >= 0 && !std::strcmp(catalog().rooms[r->room_idx].id, "vestibule")) total = r->slots_total;
        }
        CHECK(total > 40);                                  // VOLUMES: the registers and the shelves, one place a volume
        CHECK_EQ(room_pct("vestibule"), 100 * 1 / (total > 0 ? total : 1));
        std::printf("vestibule: %d places\n", total);
    }
    CHECK(std::strcmp(physics().name(), "advanced") == 0);

    }   // (!triage)
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(5, "NO HOVER IS A COLLIDER'S NAME (round 43's shots: 'COL_FourPoster_Post_1  [F] examine')") {
    // ---- NO HOVER IS A COLLIDER'S NAME: every collider proxy in the house (art's COL_* / UCX_* children, ~12,900) is named on
    // the crosshair by the thing it belongs to, never by its own name ----
    {
        int proxies = 0, raw = 0;
        for (int e = 0, hi = int(game::W_entities().high_index()); e < hi; ++e) {
            if (!game::W_entities().is_object(e)) continue;
            const char* n = object_name(e);
            if (!n || (std::strncmp(n, "COL_", 4) && std::strncmp(n, "UCX_", 4))) continue;
            ++proxies;
            const char* shown = display_name(e);
            if (!std::strncmp(shown, "COL_", 4) || !std::strncmp(shown, "UCX_", 4)) {
                if (raw++ < 10) std::printf("  (a hover named by its collider: %s, in %d)\n", n, room_of(e));
            }
        }
        std::printf("  (collider proxies: %d, named by their own collider: %d)\n", proxies, raw);
        CHECK(proxies > 0);
        CHECK_EQ(raw, 0);
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(6, "EVERY 'activate' NAMES AN OBJECT IN THE HOUSE (round 23: three book...") {
    // ---- EVERY "activate" NAMES AN OBJECT IN THE HOUSE (round 23: three books had gained their volume numbers, "Reckonings,
    //      I", and the sea-chest, the desk and the margin folio opened on nothing) ----
    {
        const Catalog& cat = catalog();
        int missing = 0;
        for (int pi = 0; pi < cat.puzzle_count; ++pi) {
            const PuzzleDef& pz = cat.puzzles[pi];
            const int ri = pz.room >= 0 ? cat.find_room(cat.names.at(pz.room)) : -1;
            if (ri >= 0 && cat.rooms[ri].test) continue;            // (the graybox's own)
            for (int k = 0; k < pz.effect_count; ++k)
                if (pz.effects[k].kind == FX_ACTIVATE && find_object(cat.names.at(pz.effects[k].target)) < 0) {
                    std::printf("  (%s activates %s: no such object)\n", pz.id, cat.names.at(pz.effects[k].target));
                    ++missing;
                }
        }
        CHECK_EQ(missing, 0);
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(7, "EVERY NAME IN THE PUZZLE DATA RESOLVES (2026-12-03: the re-cut split works...") {
    // ---- EVERY NAME IN THE PUZZLE DATA RESOLVES (2026-12-03: the re-cut split works into volumes, and the Dream
    //      Gallery's case opened on "The Book of the Still Hour", which no longer exists): every condition and effect of the
    //      house's puzzles, rooms, uses and recipes, doors, arrivals and margin notes names an object in the scene, an item
    //      (or a book, which means its primary volume), a room or a puzzle that is there; and every step `needs` and `books`
    //      the loader dropped. A name that resolves to nothing fails silently in the game: its condition is never true ----
    {
        const Catalog& cat = catalog();
        int bad = 0;
        auto miss = [&](const char* owner, const char* what, int name) {
            std::printf("  (%s: %s \"%s\" names nothing)\n", owner, what, name >= 0 ? cat.names.at(name) : "?");
            ++bad;
        };
        auto obj = [&](const char* owner, const char* what, int name) { if (name < 0 || find_object(cat.names.at(name)) < 0) miss(owner, what, name); };
        auto itm = [&](const char* owner, const char* what, int name) { if (cat.find_item_name(name) < 0) miss(owner, what, name); };
        std::function<void(const char*, int)> cond = [&](const char* owner, int root) {
            if (root < 0 || root >= cat.conds.node_count) return;
            const CondNode& n = cat.conds.nodes[root];
            switch (n.op) {
            case C_ALL: case C_ANY: case C_NOT: case C_COUNT:
                for (int k = 0; k < n.kid_count; ++k) cond(owner, cat.conds.kids[n.first_kid + k]);
                break;
            case C_HOLDING: itm(owner, "holding", n.a); break;
            case C_READ: itm(owner, "read", n.a); break;
            case C_SHELVED: itm(owner, "shelved", n.a); break;
            case C_ITEM_IN: itm(owner, "item in a slot", n.a); obj(owner, "its slot", n.b); break;
            case C_SLOT: obj(owner, "slot", n.a); break;
            case C_LIGHT: obj(owner, "lamp", n.a); break;
            case C_BEAM: obj(owner, "beam window", n.a); obj(owner, "beam target", n.b); break;
            case C_ROOM_RESTORED: case C_ROOM_UNLOCKED: if (cat.find_room(cat.names.at(n.a)) < 0) miss(owner, "room", n.a); break;
            case C_PUZZLE: if (cat.find_puzzle_name(n.a) < 0) miss(owner, "puzzle", n.a); break;
            default: break;
            }
        };
        auto effects = [&](const char* owner, const Effect* fx, int count) {
            for (int k = 0; k < count; ++k) {
                if (fx[k].kind == FX_ACTIVATE || fx[k].kind == FX_DEACTIVATE) obj(owner, "activates", fx[k].target);
                else if (fx[k].kind == FX_LIGHT) obj(owner, "lights", fx[k].target);
                else if (fx[k].kind == FX_TEAR) itm(owner, "tears", fx[k].target);
                else if (fx[k].kind == FX_UNLOCK_ROOM && cat.find_room(cat.names.at(fx[k].target)) < 0) miss(owner, "unlocks room", fx[k].target);
            }
        };
        for (int pi = 0; pi < cat.puzzle_count; ++pi) {
            const PuzzleDef& pz = cat.puzzles[pi];
            const int ri = pz.room >= 0 ? cat.find_room(cat.names.at(pz.room)) : -1;
            if (ri >= 0 && cat.rooms[ri].test) continue;            // (the graybox's own)
            cond(pz.id, pz.when);
            effects(pz.id, pz.effects, pz.effect_count);
            effects(pz.id, pz.again, pz.again_count);
            if (pz.prompt_object >= 0) obj(pz.id, "prompt object", pz.prompt_object);
        }
        for (int ri = 0; ri < cat.room_count; ++ri) if (!cat.rooms[ri].test) cond(cat.rooms[ri].id, cat.rooms[ri].unlock);
        for (int ai = 0; ai < cat.action_count; ++ai) { cond(cat.actions[ai].id, cat.actions[ai].needs); effects(cat.actions[ai].id, cat.actions[ai].effects, cat.actions[ai].effect_count); }
        for (int di = 0; di < cat.door_count; ++di) cond(cat.doors[di].id, cat.doors[di].lock);
        for (int ii = 0; ii < cat.item_count; ++ii) cond(cat.items[ii].id, cat.items[ii].arrive);
        for (int ni = 0; ni < cat.note_count; ++ni) cond(cat.notes[ni].item >= 0 ? cat.items[cat.notes[ni].item].id : "a margin note", cat.notes[ni].when);
        for (int u = 0; u < cat.unresolved_count; ++u) { std::printf("  (%s: names nothing)\n", cat.unresolved[u]); ++bad; }
        // THE JOURNAL'S SOURCES (source_of credits each fact's first teaching book): a fact a puzzle step needs
        // must be taught by a book that is in the house (else the step's hint and the journal's credit name nobody); every
        // other fact with no teacher here is listed, not failed (not every fact is a book's to teach)
        {
            std::vector<char> taught(size_t(cat.fact_count), 0);
            auto& comps = game::W_comps();
            for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
                const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
                if (it->cat < 0) continue;
                const ItemDef& d = cat.items[it->cat];
                if (d.implicit_place >= 0 && d.implicit_place < cat.fact_count) taught[size_t(d.implicit_place)] = 1;
                for (int t = 0; t < d.teach_count; ++t) if (d.teaches[t] >= 0 && d.teaches[t] < cat.fact_count) taught[size_t(d.teaches[t])] = 1;
            }
            int untaught = 0;
            for (int pi = 0; pi < cat.puzzle_count; ++pi) {
                const PuzzleDef& pz = cat.puzzles[pi];
                const int ri = pz.room >= 0 ? cat.find_room(cat.names.at(pz.room)) : -1;
                if (ri >= 0 && cat.rooms[ri].test) continue;
                for (int k = 0; k < pz.step_count; ++k)
                    for (int q = 0; q < 3; ++q) {
                        const int fi = pz.step_needs[k][q];
                        if (fi >= 0 && !taught[size_t(fi)]) { std::printf("  (%s step %d needs %s: no book in the house teaches it)\n", pz.id, k + 1, cat.facts[fi].id); ++bad; taught[size_t(fi)] = 2; }
                    }
            }
            for (int fi = 0; fi < cat.fact_count; ++fi) if (!taught[size_t(fi)]) ++untaught;
            std::printf("journal sources: %d of %d facts have a teaching book in the house (MM_SLICE_VERBOSE=1 lists the rest)\n", cat.fact_count - untaught, cat.fact_count);
            if (std::getenv("MM_SLICE_VERBOSE")) for (int fi = 0; fi < cat.fact_count; ++fi) if (!taught[size_t(fi)]) std::printf("    untaught: %s\n", cat.facts[fi].id);
        }
        std::printf("puzzle data: every name resolves (%d do not)\n", bad);
        CHECK_EQ(bad, 0);
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(8, "ONE THING, ONE HOME (2026-11-28: the hook and the Study's...") {
    // ---- ONE THING, ONE HOME (2026-11-28: the hook and the Study's peg both wanted the one oilskin, and one room
    //      always sat at 99 %): no item is named by two places that count toward a room ----
    {
        auto& comps = game::W_comps();
        std::vector<std::pair<std::string, int>> named;
        for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
            const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
            const SlotRule* r = slot_rule(s->rule_idx);
            if (r && r->kind == RULE_ID && s->room_idx >= 0) named.push_back({ r->text, comps.instance_entity(u32(T.slot), i) });
        }
        std::sort(named.begin(), named.end());
        int twice = 0;
        for (size_t k = 1; k < named.size(); ++k)
            if (named[k].first == named[k - 1].first) {
                std::printf("  (%s has two homes: %s and %s)\n", named[k].first.c_str(), object_name(named[k - 1].second), object_name(named[k].second));
                ++twice;
            }
        CHECK_EQ(twice, 0);
        // A PUZZLE'S PLACE IS NOT A HOME (engine audit's bot, round 29: shelf_home_slot gave these their uncounted puzzle
        // places, the lectern, the desk, the lip, ahead of their shelf runs): each one's home counts toward a room
        for (const char* id : { "the-complete-catalogue-1", "the-survey-folio", "diary-of-adele-rochat-2", "the-return-rite" }) {
            const int it = item_named(id);
            const int h = it >= 0 ? shelf_home_slot(it) : -1;
            if (h < 0 || !S(h) || S(h)->room_idx < 0)
                std::printf("  (%s: its home %s counts toward no room)\n", id, h >= 0 ? object_name(h) : "(none)");
            CHECK(h >= 0 && S(h) && S(h)->room_idx >= 0);
        }
    }

    if (triage) {
        std::printf("mm_slice (triage: budget, quick load, data, reach, the mess): %d checks, %d failed\n", g_checks, g_fail);
        return g_fail;
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(9, "books are rigid bodies: a home slot freezes them, taking one thaws...") {
    // ---- books are rigid bodies: a home slot freezes them, taking one thaws it, dropped it falls ----
    {
        const int b = item_named("a-short-key-to-the-order");
        CHECK(game::W_comps().has(u32(T.rigid), b));
        put_player(-2.0f, 2.0f);
        fetch(b);
        CHECK_EQ(P(g_pl)->held, b);
        CHECK(!game::world_rb_frozen(b));
        game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);    // let go
        ticks(30);
        CHECK(I(b)->mode == IM_LOOSE || I(b)->mode == IM_FALLING);
        CHECK(X(b, 1) < 0.35f);                               // on the floor
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(10, "SHELVING, SHOWN (the playtest 2026-11-27): held, a book's hands t...") {
    // ---- SHELVING, SHOWN (the playtest 2026-11-27): held, a book's hands take the free slot nearest the crosshair
    // (a few centimetres off is still that slot, though the case stands in front of it), and the pale marker book
    // stands in the gap ----
    {
        const int b = item_named("a-short-key-to-the-order");
        const int s = home_of(b);
        CHECK(s >= 0);
        fetch(b);
        CHECK_EQ(P(g_pl)->held, b);
        go_to(s);
        ticks(2);
        CHECK(!shelving_taught());
        const float ex = X(g_pl, 0), ey = X(g_pl, 1) + P(g_pl)->eye_cur / 1000.f, ez = X(g_pl, 2);
        const float dx = X(s, 0) - ex, dy = X(s, 1) + 0.04f - ey, dz = X(s, 2) - ez;      // 4 cm above the slot's point
        const float yaw = std::atan2(dx, dz), pitch = std::atan2(-dy, std::sqrt(dx * dx + dz * dz));
        look_set(int(yaw * 1000.f), int(pitch * 1000.f));
        ticks(2);
        CHECK(frame_view().what == Q_SLOTS);
        CHECK_EQ(frame_view().target, s);
        const int marker = find_object("Shelf Marker Octavo") >= 0 ? E("Shelf Marker Octavo") : E("Shelf Marker");   // the held volume's form
        CHECK(marker >= 0 && std::fabs(X(marker, 0) - X(s, 0)) < 0.01f && std::fabs(X(marker, 2) - X(s, 2)) < 0.01f);
        // THE ROW OUTLINE (design ruling, playtest 2026-11-27b): the book's own place, as the sim reckons it, is the test's; one of
        // art's frames stands at that row's front edge, at the row's height, within its case's width
        CHECK_EQ(shelf_home_slot(b), s);
        // UP CLOSE THE MARKER SPEAKS (2026-11-28): within 1.8 m the frame hides; from across the floor it shows
        CHECK(row_frame_shown() < 0);
        {
            float ax = X(g_pl, 0) - X(s, 0), az = X(g_pl, 2) - X(s, 2);
            const float l = std::hypot(ax, az) > 1e-3f ? std::hypot(ax, az) : 1.f;
            ax /= l; az /= l;
            put_player3(X(s, 0) + ax * 2.6f, X(g_pl, 1), X(s, 2) + az * 2.6f);
            ticks(2);
            if (P(g_pl)->held != b) fetch(b);                // (a teleport can leave the hold behind)
            ticks(40);                                       // (the row is looked up twice a second)
            CHECK_EQ(P(g_pl)->held, b);
        }
        const int frame = row_frame_shown();
        if (frame < 0)
            std::printf("  (row frame: none; held %d (want %d), keeper %.2f %.2f, slot %.2f %.2f, home %d)\n", P(g_pl)->held, b,
                        X(g_pl, 0), X(g_pl, 2), X(s, 0), X(s, 2), shelf_home_slot(b));
        CHECK(frame >= 0);
        if (frame >= 0) {
            CHECK(std::fabs(X(frame, 1) - X(s, 1)) < 0.05f);                          // the row's own shelf top
            CHECK(std::hypot(X(frame, 0) - X(s, 0), X(frame, 2) - X(s, 2)) < 0.8f);   // within its case
        }
        go_to(s);                                                              // back at the row, aimed at the gap again
        ticks(2);
        {
            const float ex2 = X(g_pl, 0), ey2 = X(g_pl, 1) + P(g_pl)->eye_cur / 1000.f, ez2 = X(g_pl, 2);
            const float dx2 = X(s, 0) - ex2, dy2 = X(s, 1) + 0.04f - ey2, dz2 = X(s, 2) - ez2;
            look_set(int(std::atan2(dx2, dz2) * 1000.f), int(std::atan2(-dy2, std::sqrt(dx2 * dx2 + dz2 * dz2)) * 1000.f));
            ticks(2);
        }
        game::world_cmd_game(OP_PLACE, g_pl, frame_view().target, 0, 0, 0);   // what [LMB] sends
        ticks(3);
        CHECK(I(b)->mode == IM_SLOTTED && I(b)->slot == s);
        CHECK(shelving_taught());
        fetch(b);                                                              // back off the shelf for the tests below
        game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
        ticks(3);
        CHECK_EQ(row_frame_shown(), -1);                                      // nothing held: no outline
        // CARRY A STACK (design ruling, playtest 2026-11-27d #6): a book taken while one is held tucks the held one under it; the
        // top one set down brings the next up; the stack counts as held (as the bag does); economy.json's cap holds
        {
            std::vector<int> loose;
            for (int x : books_of("vestibule"))
                if (I(x)->mode == IM_LOOSE && x != b && (int)loose.size() < 2) loose.push_back(x);
            CHECK_EQ(int(loose.size()), 2);
            if (loose.size() == 2) {
                fetch(b);
                CHECK_EQ(P(g_pl)->held, b);
                go_to(loose[0]);
                game::world_cmd_game(OP_GRAB, g_pl, loose[0], 0, 0, 0); ticks(2);
                CHECK_EQ(P(g_pl)->held, loose[0]);
                CHECK_EQ(P(g_pl)->stack_items[0], b);
                CHECK(I(b)->mode == IM_BAGGED && I(b)->holder == g_pl);       // held, as the bag holds: out of the world
                go_to(loose[1]);
                game::world_cmd_game(OP_GRAB, g_pl, loose[1], 0, 0, 0); ticks(2);
                CHECK_EQ(P(g_pl)->held, loose[1]);
                CHECK_EQ(P(g_pl)->stack_items[1], loose[0]);
                game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(3);    // set the top one down
                CHECK(I(loose[1])->mode != IM_HELD);
                CHECK_EQ(P(g_pl)->held, loose[0]);                             // the next up into the hands
                CHECK_EQ(P(g_pl)->stack_items[1], -1);
                game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(3);
                CHECK_EQ(P(g_pl)->held, b);
                game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(3);
                CHECK_EQ(P(g_pl)->held, -1);                                   // empty hands, an empty stack
                CHECK(P(g_pl)->stack_items[0] == -1 && I(b)->mode != IM_BAGGED);
                CHECK_EQ(catalog().hand_stack, 4);                             // design ruling: "fixed at 4"
            }
        }
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(11, "MOVEMENT (the playtest 2026-11-27): a walk of 2.5 m/s, a Shift-he...") {
    // ---- MOVEMENT (the playtest 2026-11-27): a walk of 2.5 m/s, a Shift-held sprint of 4.5, Shift bound by default ----
    {
        const int hall = E("Room: Vestibule");
        put_player(X(hall, 0) - 3.f, X(hall, 2), 90);
        game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, false), 0, 0, 0);
        ticks(1);
        const auto metres_in_a_second = [](bool sprint) {
            const float x0 = X(g_pl, 0), z0 = X(g_pl, 2);
            const u32 yaw = u32(90.0 / 360.0 * 4294967296.0);
            game::world_cmd_game(OP_INTENT, g_pl, pack_intent(1, 0, false, sprint), int(yaw), 0, 0);
            ticks(5);                                                          // half a second (clear of the desk)
            game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, false), int(yaw), 0, 0);
            ticks(1);
            return 2.f * std::hypot(X(g_pl, 0) - x0, X(g_pl, 2) - z0);
        };
        const float walked = metres_in_a_second(false);
        put_player(X(hall, 0) - 3.f, X(hall, 2), 90);
        const float sprinted = metres_in_a_second(true);
        std::printf("movement: walk %.2f m/s, sprint %.2f m/s\n", walked, sprinted);
        CHECK(walked > 2.3f && walked < 2.7f);
        CHECK(sprinted > 4.2f && sprinted < 4.8f);
        std::string pj;                                                        // Sprint is Shift by default (project.json)
        if (FILE* f = std::fopen(MM_PROJECT_DIR "/project.json", "rb")) {
            char buf[4096]; size_t n;
            while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) pj.append(buf, n);
            std::fclose(f);
        }
        const size_t at = pj.find("\"Sprint\"");
        CHECK(at != std::string::npos && pj.find("ShiftLeft", at) != std::string::npos && pj.find("ShiftLeft", at) < at + 120);
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(12, "walls stop you; a portal door is a door, not a hole") {
    // ---- walls stop you; a portal door is a door, not a hole ----
    put_player(0, 6.6f, 0);
    walk(1, 0, 0, 40);                                      // north, into the wall by the doors
    CHECK(X(g_pl, 2) < 7.9f);
    put_player(8.4f, 1.0f, 90);
    walk(1, 0, 90, 40);                                     // west (yaw 90 faces +X): the Book Drop's wall
    CHECK(X(g_pl, 0) < 9.9f);

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(13, "a grand stair: walked up to its landing (art's block-out: from the...") {
    // ---- a grand stair: walked up to its landing (art's block-out: from the south wall, north) ----
    {
        const int stair = E("Vestibule Stair_Grand_3m 1");
        put_player3(X(stair, 0), 0.25f, X(stair, 2) + 0.4f, 0);
        walk(1, 0, 0, 14);                                  // part way up (2.5 m/s)
        CHECK(X(g_pl, 1) > 0.6f && X(g_pl, 1) < 2.6f);
        CHECK(!possession_safe_ground(P(g_pl), g_pl));     // SAFE GROUND (forbidden.md): no episode on the stairs
        walk(1, 0, 0, 20);
        CHECK(X(g_pl, 1) > 2.8f);
        CHECK(X(g_pl, 2) > X(stair, 2) + 4.5f);
        CHECK(!possession_safe_ground(P(g_pl), g_pl));     // nor at the head of them (a gallery's edge)
        // each landing leads onto its side gallery (art's playtest fixes, dac97dd / b547a9b: the joins are walkable)
        for (int st = 1; st <= 2; ++st) {
            char nm[48];
            std::snprintf(nm, sizeof nm, "Vestibule Stair_Grand_3m %d", st);
            const int sx = E(nm);
            put_player3(X(sx, 0), 0.25f, X(sx, 2) + 0.4f, 0);
            walk(1, 0, 0, 25);                                       // up, and a step north along the landing
            walk(1, 0, X(sx, 0) > 0 ? 90.f : 270.f, 25);              // toward the side wall
            CHECK(X(g_pl, 1) > 2.8f && std::fabs(X(g_pl, 0)) > 8.6f);   // on the side gallery (x beyond 8.6 m)
        }
        // THE READING ROOM'S STAIR (art c981108: it dead-ended against the north railing): up onto the north gallery,
        // along it to a corner, and down the side gallery's length, all at gallery height
        {
            int sx = -1;
            for (int e = 0, hi = int(game::W_entities().high_index()); e < hi && sx < 0; ++e) { const char* n = object_name(e); if (n && !std::strcmp(n, "Reading Room Stair_Grand_3m 1")) sx = e; }
            CHECK(sx >= 0);
            if (sx >= 0) {
                put_player3(X(sx, 0), 0.25f, X(sx, 2) + 0.4f, 0);
                walk(1, 0, 0, 30);                                       // up and onto the north gallery
                CHECK(X(g_pl, 1) > 2.8f && X(g_pl, 2) > X(sx, 2) + 6.0f);
                walk(1, 0, 270, 20);                                     // along it to the east corner
                const float zc = X(g_pl, 2);
                walk(1, 0, 180, 20);                                     // and down the side gallery
                CHECK(X(g_pl, 1) > 2.8f && X(g_pl, 2) < zc - 3.0f);
            }
        }
        auto named = [](const char* want) {
            for (int e = 0, hi = int(game::W_entities().high_index()); e < hi; ++e) { const char* n = object_name(e); if (n && !std::strcmp(n, want)) return e; }
            return -1;
        };
        // THE SCRIPTORIUM'S STAIR (art a3d0ff3: the south railing had crossed the stair head): up from the floor to the
        // south gallery (the stair climbs south), along it to each side gallery and up that one; then down again
        {
            const int sx = named("Scriptorium Stair_Grand_3m 1");
            CHECK(sx >= 0);
            if (sx >= 0) {
                const float x0 = X(sx, 0), z0 = X(sx, 2);
                put_player3(x0, 0.25f, z0 - 0.4f, 180);
                walk(1, 0, 180, 30);                                     // up and onto the south gallery
                CHECK(X(g_pl, 1) > 2.8f && X(g_pl, 2) < z0 - 5.0f);
                walk(1, 0, 0, 3);                                        // off the wall: its cases stand along it
                const float zs = X(g_pl, 2);
                auto sat = [&](const char* w) { std::printf("  (scriptorium walk %s: x %.2f z %.2f (from the stair %.2f, %.2f) at height %.2f)\n",
                                                            w, X(g_pl, 0), X(g_pl, 2), X(g_pl, 0) - x0, X(g_pl, 2) - z0, X(g_pl, 1)); };
                sat("up");
                walk(1, 0, 270, 40);                                     // east along it to the corner
                sat("east");
                walk(1, 0, 90, 4);                                       // a metre off the wall (its cases stand there)
                walk(1, 0, 0, 20);                                       // and up the east side gallery
                sat("east gallery");
                CHECK(X(g_pl, 1) > 2.8f && X(g_pl, 2) > zs + 3.0f);
                put_player3(x0, 3.05f, zs, 90);
                walk(1, 0, 90, 40);                                      // west along it to the other corner
                sat("west");
                walk(1, 0, 270, 4);
                walk(1, 0, 0, 20);                                       // and up the west side gallery
                sat("west gallery");
                CHECK(X(g_pl, 1) > 2.8f && X(g_pl, 2) > zs + 3.0f);
                put_player3(x0, 3.05f, zs, 0);
                walk(1, 0, 0, 40);                                       // down the stair from its head
                CHECK(X(g_pl, 1) < 0.1f && X(g_pl, 2) > z0 - 1.0f);
                // A KEEPER STANDING STILL ON THE STAIR STAYS PUT (an idle body now gets the ground
                // check every tick): on the ramp's foot (the toe's edge), half-way up, and at its head (the gallery's lip),
                // after a step of settling, 5 s idle must not creep, slide or jitter -- every sample within 1 mm of the first
                auto idle_still = [&](const char* where, int up_ticks) {
                    put_player3(x0, 0.25f, z0 - 0.4f, 180);
                    if (up_ticks) walk(1, 0, 180, up_ticks);
                    ticks(3);
                    const float x1 = X(g_pl, 0), y1 = X(g_pl, 1), z1 = X(g_pl, 2);
                    float worst = 0.f;
                    for (int k = 0; k < 15; ++k) {
                        ticks(bliss_sim_hz() / 3);                       // 15 samples over 5 s
                        const float d = std::max({ std::fabs(X(g_pl, 0) - x1), std::fabs(X(g_pl, 1) - y1), std::fabs(X(g_pl, 2) - z1) });
                        worst = std::max(worst, d);
                    }
                    std::printf("  (an idle keeper on the scriptorium stair, %s: at height %.3f m, the most it moved in 5 s %.1f mm)\n",
                                where, y1, worst * 1000.f);
                    CHECK(worst <= 0.001f);
                };
                idle_still("the ramp's foot", 0);
                idle_still("half-way up the ramp", 12);
                idle_still("the stair's head", 30);
                put_player(x0, z0 + 2.0f);
                ticks(2);
            }
        }
        // THE CHRONICLE STACKS' STAIR HALL (art ffd99e0: a landing at each storey, joined to the east gallery): floor ->
        // flight 1 -> the 3 m landing -> the east gallery, then round the corners to the N, W and S galleries; the 3 m
        // landing -> flight 2 -> the 6 m landing -> the east gallery at 6 m, and round; then all the way down. Positions
        // in art's layout metres from the room's centre (flight 1 stands at x 10, y -10.5; east is the engine's -X)
        {
            const int s1 = named("Chronicle Stacks Stair_Grand_3m 1");
            CHECK(s1 >= 0);
            if (s1 >= 0) {
                const float cx = X(s1, 0) + 10.0f, cz = X(s1, 2) + 10.5f;
                auto bx = [&] { return cx - X(g_pl, 0); };               // art's x (east +)
                auto by = [&] { return X(g_pl, 2) - cz; };               // art's y (north +)
                auto at = [&](const char* where) { std::printf("  (chronicle walk %s: x %.2f y %.2f at height %.2f)\n", where, bx(), by(), X(g_pl, 1)); };
                put_player3(cx - 10.0f, 0.25f, cz - 10.1f, 0);
                walk(1, 0, 0, 25);                                       // up flight 1 onto the 3 m landing
                at("walk 0/25");
                CHECK(X(g_pl, 1) > 2.8f && by() > -5.1f && by() < -1.1f);
                walk(1, 0, 270, 15);                                     // east onto the east gallery
                at("walk 270/15");
                CHECK(X(g_pl, 1) > 2.8f && bx() > 12.4f);
                walk(1, 0, 0, 80);                                       // north along it to the corner
                at("walk 0/80");
                CHECK(X(g_pl, 1) > 2.8f && by() > 12.4f);
                walk(1, 0, 180, 4);                                      // a metre off the wall (its cases stand there)
                walk(1, 0, 90, 110);                                     // west along the north gallery
                at("walk 90/110");
                CHECK(X(g_pl, 1) > 2.8f && bx() < -12.4f);
                walk(1, 0, 270, 4);
                walk(1, 0, 180, 110);                                    // south along the west gallery
                at("walk 180/110");
                CHECK(X(g_pl, 1) > 2.8f && by() < -12.4f);
                walk(1, 0, 0, 4);
                walk(1, 0, 270, 100);                                    // and east along the south gallery
                at("walk 270/100");
                CHECK(X(g_pl, 1) > 2.8f && bx() > 9.0f);
                put_player3(cx - 10.35f, 3.05f, cz - 3.1f, 0);           // the 3 m landing
                walk(1, 0, 0, 34);                                       // up flight 2 onto the 6 m landing
                at("walk 0/34");
                CHECK(X(g_pl, 1) > 5.8f && by() > 4.3f && by() < 8.3f);
                walk(1, 0, 270, 15);                                     // east onto the east gallery at 6 m
                at("walk 270/15");
                CHECK(X(g_pl, 1) > 5.8f && bx() > 12.4f);
                walk(1, 0, 0, 80);                                       // round: north, then west
                at("walk 0/80");
                walk(1, 0, 180, 4);
                walk(1, 0, 90, 110);
                at("walk 90/110");
                CHECK(X(g_pl, 1) > 5.8f && bx() < -12.4f && by() > 12.35f);
                put_player3(cx - 10.0f, 6.05f, cz + 4.9f, 180);          // the 6 m landing, at the head of flight 2
                walk(1, 0, 180, 90);                                     // all the way down: flight 2, the landing, flight 1
                CHECK(X(g_pl, 1) < 0.1f && by() < -10.0f);
            }
        }
        // THE UNDERCROFT TRAPDOOR (the design ruling, playtest 2026-11-27b #9): closed over the shaft (walkable) until the
        // Undercroft unlocks
        {
            const int td = E("Undercroft Trapdoor");
            CHECK(td >= 0 && active(td) && !active(E("Undercroft Trapdoor (open)")));
            if (td >= 0) {
                put_player3(X(td, 0), 0.3f, X(td, 2) + 0.9f, 0);   // on the leaf (it runs 1.8 m from its hinge)
                ticks(10);
                CHECK(X(g_pl, 1) > -0.1f);                         // it holds the keeper up
            }
            put_player(X(E("Room: Vestibule"), 0), X(E("Room: Vestibule"), 2));
            ticks(2);
            idle_fall_check();                                     // ... and when it opens, an idle keeper falls
            {   // (the Book Drop's lid: it loads, so the world is put back after)
                const int n = bliss_snapshot_write();
                CHECK(n > 0);
                const std::vector<unsigned char> was(bliss_snapshot_buffer(), bliss_snapshot_buffer() + (n > 0 ? n : 0));
                drop_lid_check();
                CHECK(load_scene());
                ticks(20);
                g_pl = E("Librarian");
                lost_and_found();
                CHECK_EQ(house_reach(), 0);                  // (every item in the house, within a keeper's reach)
                thrown_check();
                if (n > 0) { std::memcpy(bliss_snapshot_buffer(), was.data(), was.size()); CHECK(bliss_snapshot_restore(n)); }
                g_pl = E("Librarian");
            }
            {   // (a box taken from under a heap: it loads, so the world is put back after)
                const int n = bliss_snapshot_write();
                CHECK(n > 0);
                const std::vector<unsigned char> was(bliss_snapshot_buffer(), bliss_snapshot_buffer() + (n > 0 ? n : 0));
                flung_check();
                flung_heaps();
                if (n > 0) { std::memcpy(bliss_snapshot_buffer(), was.data(), was.size()); CHECK(bliss_snapshot_restore(n)); }
                g_pl = E("Librarian");
            }
            {   // (the cases' labels: it loads, so the world is put back after)
                const int n = bliss_snapshot_write();
                CHECK(n > 0);
                const std::vector<unsigned char> was(bliss_snapshot_buffer(), bliss_snapshot_buffer() + (n > 0 ? n : 0));
                labels_check();
                if (n > 0) { std::memcpy(bliss_snapshot_buffer(), was.data(), was.size()); CHECK(bliss_snapshot_restore(n)); }
                g_pl = E("Librarian");
            }
            {   // (the menus before and after a load: it loads, so the world is put back after)
                const int n = bliss_snapshot_write();
                CHECK(n > 0);
                const std::vector<unsigned char> was(bliss_snapshot_buffer(), bliss_snapshot_buffer() + (n > 0 ? n : 0));
                menus_after_load_check();
                if (n > 0) { std::memcpy(bliss_snapshot_buffer(), was.data(), was.size()); CHECK(bliss_snapshot_restore(n)); }
                g_pl = E("Librarian");
            }
            {   // (through a door, black until the room is in: it loads, so the world is put back after)
                const int n = bliss_snapshot_write();
                CHECK(n > 0);
                const std::vector<unsigned char> was(bliss_snapshot_buffer(), bliss_snapshot_buffer() + (n > 0 ? n : 0));
                door_hold_check();
                if (n > 0) { std::memcpy(bliss_snapshot_buffer(), was.data(), was.size()); CHECK(bliss_snapshot_restore(n)); }
                g_pl = E("Librarian");
            }
            {   // (the narration: it loads, so the world is put back after)
                const int n = bliss_snapshot_write();
                CHECK(n > 0);
                const std::vector<unsigned char> was(bliss_snapshot_buffer(), bliss_snapshot_buffer() + (n > 0 ? n : 0));
                voice_check();
                if (n > 0) { std::memcpy(bliss_snapshot_buffer(), was.data(), was.size()); CHECK(bliss_snapshot_restore(n)); }
                g_pl = E("Librarian");
            }
            {   // (the toppled chair and "I'm stuck": it loads a save of its own, so the world is put back after)
                const int n = bliss_snapshot_write();
                CHECK(n > 0);
                const std::vector<unsigned char> was(bliss_snapshot_buffer(), bliss_snapshot_buffer() + (n > 0 ? n : 0));
                stuck_check();
                if (n > 0) { std::memcpy(bliss_snapshot_buffer(), was.data(), was.size()); CHECK(bliss_snapshot_restore(n)); }
                g_pl = E("Librarian");
            }
            {   // (the pick, and the sizes in the hands: it lays a pile of its own, so the world is put back after)
                const int n = bliss_snapshot_write();
                CHECK(n > 0);
                const std::vector<unsigned char> was(bliss_snapshot_buffer(), bliss_snapshot_buffer() + (n > 0 ? n : 0));
                pick_and_size_check();
                if (n > 0) { std::memcpy(bliss_snapshot_buffer(), was.data(), was.size()); CHECK(bliss_snapshot_restore(n)); }
                g_pl = E("Librarian");
            }
        }
        // THE THRESHOLDS' BRASS RINGS (the playtest 2026-11-27b #10): hidden, and shown only with the debug line on
        {
            std::vector<int> rings;
            for (int e = 1, hi = int(game::W_entities().high_index()); e < hi; ++e)
                if (game::W_entities().is_object(e) && !std::strcmp(object_name(e), "Portal Threshold")) rings.push_back(e);
            CHECK(!rings.empty());
            int shown = 0;
            for (int e : rings) shown += game::W_entities().active_self(e) ? 1 : 0;
            CHECK_EQ(shown, 0);
            library()->debug = 1000;
            ticks(1);
            shown = 0;
            for (int e : rings) shown += game::W_entities().active_self(e) ? 1 : 0;
            CHECK_EQ(shown, int(rings.size()));
            library()->debug = 0;
            ticks(1);
        }
        // THE ORRERY'S GALLERY (art c9dd955: the Reading Room's fix): up the stair (art's x 5.35, y 1.45, climbing north)
        // onto the north gallery, round the east corner, along the south gallery, round the west corner and back north
        {
            const int st = named("Orrery Stair_Grand_3m 1");
            CHECK(st >= 0);
            if (st >= 0) {
                const float cx = X(st, 0) + 5.35f, cz = X(st, 2) - 1.45f;
                auto bx = [&] { return cx - X(g_pl, 0); };
                auto by = [&] { return X(g_pl, 2) - cz; };
                auto at = [&](const char* where) { std::printf("  (orrery walk %s: x %.2f y %.2f at height %.2f)\n", where, bx(), by(), X(g_pl, 1)); };
                put_player3(cx - 5.35f, 0.25f, cz + 1.85f, 0);
                walk(1, 0, 0, 30);                                       // up onto the north gallery
                at("up");
                CHECK(X(g_pl, 1) > 2.8f && by() > 6.9f);
                walk(1, 0, 180, 2);                                      // off the wall's cases
                walk(1, 0, 270, 30);                                     // east along it to the corner
                at("east");
                CHECK(X(g_pl, 1) > 2.8f && bx() > 8.9f);
                walk(1, 0, 90, 2);
                walk(1, 0, 180, 70);                                     // round it and down the east gallery
                at("south");
                CHECK(X(g_pl, 1) > 2.8f && by() < -7.9f);
                walk(1, 0, 0, 2);
                walk(1, 0, 90, 90);                                      // along the south gallery to the west corner
                at("west");
                CHECK(X(g_pl, 1) > 2.8f && bx() < -8.9f);
                walk(1, 0, 270, 2);
                walk(1, 0, 0, 70);                                       // round it and up the west gallery
                at("north");
                CHECK(X(g_pl, 1) > 2.8f && by() > 5.0f);
            }
        }
        // THE COUNTING HOUSE AND THE CATALOGUE HALL (art 9e35e718: the Reading Room's treatment). Art's layout metres from
        // each room's centre (east is the engine's -X), from its stair's own place
        {
            const int st = named("Counting House Stair_Grand_3m 1");          // art (-5.85, -1.55), climbing north
            CHECK(st >= 0);
            if (st >= 0) {
                const float cx = X(st, 0) - 5.85f, cz = X(st, 2) + 1.55f;
                auto bx = [&] { return cx - X(g_pl, 0); };
                auto by = [&] { return X(g_pl, 2) - cz; };
                auto at = [&](const char* w) { std::printf("  (counting house walk %s: x %.2f y %.2f at height %.2f)\n", w, bx(), by(), X(g_pl, 1)); };
                put_player3(cx + 5.85f, 0.25f, cz - 1.15f, 0);
                walk(1, 0, 0, 24);                                       // up the stair onto the landing
                at("landing");
                CHECK(X(g_pl, 1) > 2.8f && by() > 3.85f);
                walk(1, 0, 0, 24);                                       // on onto the north gallery, up to its cases (past
                                                                         // y 7.85: short of it, east runs into the landing's railing)
                walk(1, 0, 270, 40);                                     // and east along it, behind the clerk's desk at x -2
                at("north gallery");
                std::printf("counting house: the north gallery from the landing %s\n", X(g_pl, 1) > 2.8f && bx() > 0.0f ? "walked" : "NOT reached");
                put_player3(cx + 5.85f, 3.05f, cz + 5.85f, 90);          // the landing again
                walk(1, 0, 90, 20);                                      // west onto the west gallery (past x -7.85: short of
                                                                         // it, south runs into the landing's 0.75 m railing)
                walk(1, 0, 270, 3);                                      // off the wall
                walk(1, 0, 180, 24);                                     // and south down it
                at("west gallery");
                std::printf("counting house: the west gallery from the landing %s\n", X(g_pl, 1) > 2.8f && bx() < -7.9f && by() < 3.0f ? "walked" : "NOT reached");
            }
        }
        {
            const int st = named("Catalogue Hall Stair_Grand_3m 1");          // art (-16, -6.95), climbing south
            CHECK(st >= 0);
            if (st >= 0) {
                const float cx = X(st, 0) - 16.0f, cz = X(st, 2) + 6.95f;
                auto bx = [&] { return cx - X(g_pl, 0); };
                auto by = [&] { return X(g_pl, 2) - cz; };
                auto at = [&](const char* w) { std::printf("  (catalogue hall walk %s: x %.2f y %.2f at height %.2f)\n", w, bx(), by(), X(g_pl, 1)); };
                put_player3(cx + 16.0f, 0.25f, cz - 6.55f, 180);
                walk(1, 0, 180, 30);                                     // up the stair onto the south gallery
                at("south gallery");
                if (X(g_pl, 1) < 2.8f) {                                 // (round 26: held at the foot; say what is there)
                    auto& comps = game::W_comps();
                    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
                        const int ie = comps.instance_entity(u32(T.item), i);
                        const float dx = X(ie, 0) - X(g_pl, 0), dz = X(ie, 2) - X(g_pl, 2);
                        if (dx * dx + dz * dz < 2.0f * 2.0f)
                            std::printf("  (stair foot: %s %s at %.2f %.2f %.2f, mode %d)\n", object_name(ie), catalog().items[I(ie)->cat].id,
                                        X(ie, 0), X(ie, 1), X(ie, 2), int(I(ie)->mode));
                    }
                    std::printf("  (stair foot: keeper at %.2f %.2f %.2f, the stair at %.2f %.2f)\n", X(g_pl, 0), X(g_pl, 1), X(g_pl, 2),
                                X(st, 0), X(st, 2));
                }
                CHECK(X(g_pl, 1) > 2.8f && by() < -12.4f);
                walk(1, 0, 0, 3);                                        // off the wall
                walk(1, 0, 270, 80);                                     // east along it
                at("east along");
                CHECK(X(g_pl, 1) > 2.8f && bx() > 0.0f);
                put_player3(cx + 16.0f, 3.05f, cz - 13.6f, 90);
                walk(1, 0, 90, 20);                                      // west to the corner
                walk(1, 0, 270, 3);
                walk(1, 0, 0, 30);                                       // and north up the west gallery (to its portal gap)
                at("west gallery");
                CHECK(X(g_pl, 1) > 2.8f && bx() < -17.4f && by() > -8.0f);
            }
        }
        const int hall = E("Room: Vestibule");
        put_player(X(hall, 0), X(hall, 2), 0);
        CHECK(X(g_pl, 1) < 0.1f);
        CHECK(possession_safe_ground(P(g_pl), g_pl));      // the hall's floor is safe ground
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(14, "a locked portal: the Reading Room doors before the primer is shelved") {
    // ---- a locked portal: the Reading Room doors before the primer is shelved ----
    {
        const int before = P(g_pl)->travels;
        through("Reading Room Doors");
        CHECK_EQ(P(g_pl)->travels, before);
        CHECK(room_of(g_pl) == E("Room: Vestibule"));
        through("Outer Doors");                               // sealed until after the ending
        CHECK(room_of(g_pl) == E("Room: Vestibule"));
        through("Long Stair Door");                           // its corridor dark: the Long Stair stays shut
        CHECK(room_of(g_pl) == E("Room: Vestibule"));
        CHECK(!flag("long-stair-open"));
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(15, "vestibule.primer-door (explicit): the Short Key on its shelf opens...") {
    // ---- vestibule.primer-door (explicit): the Short Key on its shelf opens the way, once the Vestibule is a quarter
    //      restored (design ruling, 2026-11-27: the first room opens the second at about 25 %) ----
    CHECK(shelve("a-short-key-to-the-order"));
    ticks(3);
    if (room_pct("vestibule") < 25) {
        CHECK(!solved("vestibule.primer-door"));                  // the key alone is not enough
        for (int b : books_of("vestibule")) {
            if (room_pct("vestibule") >= 25) break;
            const ItemState* it = I(b);
            if (it->mode == IM_SLOTTED && S(it->slot) && S(it->slot)->status == SLOT_CORRECT) continue;
            bool story = false;                                   // the hall's own story books wait for their sections
            const ItemDef& sd = catalog().items[it->cat];
            for (const char* sid : SLICE_BOOKS)
                story |= !std::strcmp(sd.id, sid) || (sd.book_hash && sd.book_hash == fact_hash(sid));
            if (story) continue;
            shelve(catalog().items[it->cat].id);
            ticks(1);
        }
        ticks(3);
        CHECK(room_pct("vestibule") >= 25);
    }
    CHECK(solved("vestibule.primer-door"));
    CHECK(flag("reading-room-open"));
    CHECK(room_open("reading-room"));
    {
        const int key = item_named("a-short-key-to-the-order");
        CHECK(game::world_rb_frozen(key));                    // shelved: snapped, static
        const int before = P(g_pl)->travels;
        through("Reading Room Doors");
        CHECK_EQ(P(g_pl)->travels, before + 1);
        CHECK(room_of(g_pl) == E("Room: Reading Room"));
        CHECK(dormant("vestibule") && !dormant("reading-room"));
        CHECK(!in_world(key));                                // the Vestibule sleeps, its books with it
        CHECK(in_world(item_named("qasida-of-the-lamp")));
        // arrived in front of the Vestibule Doors, facing into the room
        const int vd = E("Vestibule Doors");
        CHECK(std::fabs(X(g_pl, 0) - X(vd, 0)) < 0.2f && X(g_pl, 2) > X(vd, 2) + 1.0f);
        // and back
        through("Vestibule Doors");
        CHECK(room_of(g_pl) == E("Room: Vestibule"));
        CHECK(!dormant("vestibule") && dormant("reading-room"));
        CHECK(game::world_rb_frozen(key));                    // still in its slot after the sleep
        // THE ROOMS BEHIND THE DOORS ARE FETCHED AHEAD (next_rooms_frame), twice a second: those this room's doors open on
        ticks(30);
        CHECK_EQ(wanted("vestibule"), 0);
        CHECK_EQ(wanted("reading-room"), 1);                  // (open, and the keeper stands at its door)
        CHECK(wanted("keepers-bedroom") > 1);                 // (open too, further off)
        CHECK_EQ(wanted("bindery"), -1);                      // (two doors away)
        through("Reading Room Doors");
        ticks(30);
        CHECK_EQ(wanted("reading-room"), 0);
        CHECK_EQ(wanted("vestibule"), 1);                     // (the way back)
        CHECK_EQ(wanted("keepers-bedroom"), -1);              // (let go of: not behind a door of this room)
        through("Vestibule Doors");
        CHECK(room_of(g_pl) == E("Room: Vestibule"));
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(16, "PHYSICS RESIDENCY: a book carried through a door goes with the keep...") {
    // ---- PHYSICS RESIDENCY: a book carried through a door goes with the keeper into the room that wakes; set down
    //      there, it sleeps with that room and is where it lay when the room wakes again ----
    {
        int bk = -1;
        auto& comps = game::W_comps();
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n && bk < 0; ++i) {
            const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
            const int e = comps.instance_entity(u32(T.item), i);
            // (a plain book: a Forbidden one -- a Loop book -- set down out of its room goes back where it was found, by
            //  design; physics, 12-04: that was the 'drop after the door' left at the Vestibule's hand spot)
            if (it->mode == IM_LOOSE && it->cat >= 0 && catalog().items[it->cat].is_book && !catalog().items[it->cat].forbidden && in_world(e) &&
                room_of(e) == E("Room: Vestibule"))
                bk = e;
        }
        CHECK(bk >= 0);
        if (bk >= 0) {
            fetch(bk);
            CHECK_EQ(P(g_pl)->held, bk);
            through("Reading Room Doors");
            CHECK(room_of(g_pl) == E("Room: Reading Room") && dormant("vestibule"));
            CHECK_EQ(P(g_pl)->held, bk);                      // still in hand
            CHECK(in_world(bk));                              // with the keeper, not stored with the Vestibule
            // CARRIED THROUGH THE PORTAL (12-04: residency's portal-transfer contract): the held book is in the
            // keeper's hand in the new room, its pose and its owner both, on the far side of the door
            {
                const float dx = X(bk, 0) - X(g_pl, 0), dy = X(bk, 1) - X(g_pl, 1), dz = X(bk, 2) - X(g_pl, 2);
                const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (!(d < 2.5f && room_of(bk) == E("Room: Reading Room")))
                    std::printf("  (through the door: the held book %.2f m from the keeper, at %.2f %.2f %.2f, room %d (Reading Room %d), parent %d)\n",
                                d, X(bk, 0), X(bk, 1), X(bk, 2), room_of(bk), E("Room: Reading Room"), game::W_entities().parent(bk));
                CHECK(d < 2.5f);
                CHECK(room_of(bk) == E("Room: Reading Room"));
            }
            game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
            // (the drop's trace, tick by tick: 3b29725c's run had the book in the keeper's hand and the Reading Room's
            //  before the drop, and back at the Vestibule's hand spot, stored with the Vestibule, after it)
            for (int k = 0; k < 60; ++k) {
                if (k < 4 || k == 10 || k == 59)
                    std::printf("  (the drop, tick %d: at %.2f %.2f %.2f, room %d, in world %d, mode %d)\n", k, X(bk, 0), X(bk, 1), X(bk, 2),
                                room_of(bk), in_world(bk) ? 1 : 0, int(I(bk)->mode));
                ticks(1);
            }
            if (!(P(g_pl)->held != bk && in_world(bk) && room_of(bk) == E("Room: Reading Room")))
                std::printf("  (the drop after the door: held %d, in world %d, room %d (Reading Room %d), at %.2f %.2f %.2f, keeper at %.2f %.2f %.2f)\n",
                            P(g_pl)->held == bk ? 1 : 0, in_world(bk) ? 1 : 0, room_of(bk), E("Room: Reading Room"),
                            X(bk, 0), X(bk, 1), X(bk, 2), X(g_pl, 0), X(g_pl, 1), X(g_pl, 2));
            CHECK(P(g_pl)->held != bk && in_world(bk) && room_of(bk) == E("Room: Reading Room"));
            const float bx = X(bk, 0), by = X(bk, 1), bz = X(bk, 2);
            through("Vestibule Doors");
            CHECK(dormant("reading-room") && !in_world(bk));  // stored with the Reading Room
            ticks(120);
            through("Reading Room Doors");
            ticks(5);
            CHECK(in_world(bk));
            CHECK(std::fabs(X(bk, 0) - bx) < 0.01f && std::fabs(X(bk, 1) - by) < 0.01f && std::fabs(X(bk, 2) - bz) < 0.01f);
            // (back to the Vestibule, where it came from)
            fetch(bk);
            through("Vestibule Doors");
            game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
            ticks(30);
            CHECK(room_of(bk) == E("Room: Vestibule") && in_world(bk));
        }
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(17, "vestibule.drop-wakes (silent): the ledger shelved, something comes...") {
    // ---- vestibule.drop-wakes (silent): the ledger shelved, something comes through the Book Drop ----
    const int seawall = item_named("goodnight-seawall");
    CHECK(I(seawall) && !(I(seawall)->flags & IF_ARRIVED));
    CHECK(shelve("book-drop-ledger"));
    ticks(3);
    CHECK(flag("drop-awake"));
    CHECK(active(seawall));

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(18, "vestibule.register-gap (hinted): eleven registers home, in order") {
    // ---- vestibule.register-gap (hinted): eleven registers home, in order ----
    // (const int key: hoisted above the first section -- the section runner)
    CHECK(!active(key));
    const i32 candles = bal("candle");
    for (int n = 0; n < 11; ++n) {                       // each register's VOLUMES, in the case's slots in order
        char id[48];
        std::snprintf(id, sizeof(id), "register-of-keepers-%s", ORD[n]);
        CHECK(shelve(id));
        for (int b : volumes_of(id)) CHECK(I(b)->mode == IM_SLOTTED);
    }
    ticks(3);
    CHECK(solved("vestibule.register-gap"));
    CHECK(flag("bindery-key"));
    CHECK(active(key));
    CHECK_EQ(bal("candle"), candles + 2);

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(19, "into the Reading Room") {
    // ---- into the Reading Room ----
    through("Reading Room Doors");
    CHECK(room_of(g_pl) == E("Room: Reading Room"));

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(20, "reading-room.lectern-case (explicit): three word wheels to THE / RE...") {
    // ---- reading-room.lectern-case (explicit): three word wheels to THE / READER / STAYS ----
    // (const int lid: hoisted above the first section -- the section runner)
    CHECK(active(lid));
    {
        const int w1 = E("Word Wheel 1"), w2 = E("Word Wheel 2"), w3 = E("Word Wheel 3");
        CHECK(U(w1) && U(w1)->face == 3);
        const bliss::Quatfp before = game::W_entities().local(w1).rot;
        use(w1);
        CHECK_EQ(U(w1)->face, 4);
        {   // it turned (q and -q are one turn: compare the rotation, not the numbers)
            const bliss::Quatfp now = game::W_entities().local(w1).rot;
            const float dot = std::fabs((before.x * now.x + before.y * now.y + before.z * now.z + before.w * now.w).to_float_presentation_only());
            CHECK(dot < 0.99f);
        }
        for (int k = 0; k < 4; ++k) use(w1);
        for (int k = 0; k < 3; ++k) use(w2);
        CHECK(!solved("reading-room.lectern-case"));
        for (int k = 0; k < 2; ++k) use(w3);
        ticks(2);
        CHECK_EQ(U(w1)->face, 0); CHECK_EQ(U(w2)->face, 0); CHECK_EQ(U(w3)->face, 0);
    }
    CHECK(solved("reading-room.lectern-case"));
    CHECK(!active(lid));
    CHECK(flag("lectern-open"));

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(21, "reading-room.gallery-reach (hinted): Beckon a book down from the ga...") {
    // ---- reading-room.gallery-reach (hinted): Beckon a book down from the gallery ----
    {
        const int sonnets = item_named("the-night-sonnets");
        CHECK(X(sonnets, 1) > 4.f);                          // up on the gallery bay's top shelf
        learn("draw", 2); learn("book", 2);
        game::world_cmd_game(OP_COMPOSE, g_pl, int(fact_hash("draw")), int(fact_hash("book")), 0, 0);
        ticks(1);
        put_player(X(sonnets, 0), X(sonnets, 2) - 3.4f, 0);
        game::world_cmd_game(OP_CAST, g_pl, int(fact_hash("beckon")), sonnets, 0, 0);
        ticks(2);
        CHECK_EQ(P(g_pl)->held, sonnets);
        place(home_of(sonnets));
        // (writing's VOLUMES cut the sonnets in two: "shelved" is every volume of the series, the other one too)
        CHECK(shelve("the-night-sonnets"));
        ticks(2);
        if (!solved("reading-room.gallery-reach"))
        {
            int kind = 0;
            const int hs = home_of(sonnets);
            const SlotState* ss = hs >= 0 ? S(hs) : nullptr;
            std::printf("  (gallery-reach: held %d, sonnets mode %d slot %d at %.2f %.2f %.2f; home slot %d at %.2f %.2f %.2f holding %d; "
                        "keeper at %.2f %.2f %.2f; the last word: \"%s\")\n",
                        P(g_pl)->held, int(I(sonnets)->mode), I(sonnets)->slot, X(sonnets, 0), X(sonnets, 1), X(sonnets, 2), hs,
                        hs >= 0 ? X(hs, 0) : 0.f, hs >= 0 ? X(hs, 1) : 0.f, hs >= 0 ? X(hs, 2) : 0.f, ss ? ss->occupant : -9,
                        X(g_pl, 0), X(g_pl, 1), X(g_pl, 2), message_text(0, &kind));
        }
        CHECK(solved("reading-room.gallery-reach"));
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(22, "the oil cupboard") {
    // ---- the oil cupboard ----
    {
        const i32 oil = bal("lamp_oil");
        use(E("Oil Cupboard"));
        CHECK_EQ(bal("lamp_oil"), oil + 7);
        use(E("Oil Cupboard"));                               // once only
        CHECK_EQ(bal("lamp_oil"), oil + 7);
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(23, "reading-room.dusk-line (silent): the desk at the window, the low li...") {
    // ---- reading-room.dusk-line (silent): the desk at the window, the low light at dusk ----
    {
        const int desk = item_named("reading-room.desk");
        const int spot = E("Desk by the Window");
        fetch(desk);
        place(spot);
        ticks(2);
        CHECK(I(desk)->mode == IM_SLOTTED && I(desk)->slot == spot);
        CHECK(!solved("reading-room.dusk-line"));
        LibraryState* lib = library();
        int guard = 0;
        while (clock_now(clock_rules(), lib->clock_ticks).hour != 18 && guard++ < 200000) lib->clock_ticks += T10(10);
        ticks(3);
        CHECK(solved("reading-room.dusk-line"));
        CHECK(active(E("Soot Writing (one line)")));
        CHECK(!active(E("Soot Writing")));
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(24, "reading-room.lamp-writing (silent): six carrel lamps lit, the desk...") {
    // ---- reading-room.lamp-writing (silent): six carrel lamps lit, the desk at the window, the sonnets home ----
    for (int n = 1; n <= 6; ++n) {
        char nm[24];
        std::snprintf(nm, sizeof(nm), "Reading Lamp %d", n);
        use(E(nm));
    }
    ticks(3);
    CHECK(solved("reading-room.lamp-writing"));
    CHECK(active(E("Soot Writing")));

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(25, "reading-room.passage (explicit): both passage lamps, Kindle known,...") {
    // ---- reading-room.passage (explicit): both passage lamps, Kindle known, the key: the Bindery door ----
    {
        learn("kindle", 3);
        const int l1 = E("Passage Lamp 1"), l2 = E("Passage Lamp 2");
        CHECK(!L(l1)->lit && !L(l2)->lit);
        use(l1);
        use(l2);
        ticks(2);
        CHECK(L(l1)->lit && L(l2)->lit);
        CHECK(solved("reading-room.passage"));
        CHECK(room_open("bindery"));
        CHECK(game::W_comps().get_field(u32(T.point_light), l1, 0) == 1000);   // its light follows it
        through("Bindery Door");
        CHECK(room_of(g_pl) == E("Room: Bindery"));
        CHECK(dormant("reading-room") && !dormant("bindery"));
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(26, "the drying loft: its ladder takes you up, and down") {
    // ---- the drying loft: its ladder takes you up, and down ----
    through("Loft Ladder (foot)");
    CHECK(X(g_pl, 1) > 2.8f);
    through("Loft Ladder (top)");
    CHECK(X(g_pl, 1) < 0.3f);

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(27, "the Bindery: materials, the press, the satchel, Wen's five threads,...") {
    // ---- the Bindery: materials, the press, the satchel, Wen's five threads, the niche ----
    {
        use(E("Thread Drawers"));
        use(E("Glue Pot"));
        use(E("Leather Offcut"));
        CHECK_EQ(bal("binding_thread"), 1);
        CHECK_EQ(bal("paste"), 1);
        CHECK_EQ(bal("leather"), 1);
        CHECK(!active(E("Leather Offcut")));
        const int satchel = item_named("bindery.satchel");
        const int bed = E("Press Bed");
        go_to(bed);
        physics().teleport(satchel, world_pos(bed) + Vec3fp{ fp::from_int(0), milli_fp(mu(0.1f)), fp::from_int(0) },
                           game::W_entities().world(satchel).rot);
        ticks(10);
        use(bed);
        ticks(2);
        CHECK(flag("bag"));
        ticks(2);
        // THE UNDERCROFT TRAPDOOR (the design ruling, playtest 2026-11-27b #9): it opens with the Undercroft, which wants the bag
        // AND the house 45 % restored (the director's door graph): with the bag alone it stays shut
        CHECK(library_pct_now() >= 45 || (active(E("Undercroft Trapdoor")) && !active(E("Undercroft Trapdoor (open)"))));
        CHECK(P(g_pl)->bag_slots >= 4);
        CHECK(!active(satchel));                              // used up
        CHECK_EQ(bal("binding_thread"), 0);
        CHECK(solved("bindery.satchel"));
    }
    {
        for (int n = 1; n <= 5; ++n) {
            char id[40], slot[16];
            std::snprintf(id, sizeof(id), "wens-five-threads-%d", n);
            std::snprintf(slot, sizeof(slot), "Wen %d", n);
            fetch(item_named(id));
            place(E(slot));
        }
        ticks(3);
        CHECK(solved("bindery.five-threads"));
        CHECK(flag("five-threads"));
        CHECK_EQ(bal("binding_thread"), 3);
    }
    {
        const int carto = item_named("the-cartographers-daughter");
        CHECK(catalog().items[I(carto)->cat].torn);
        const int bed = E("Press Bed");
        // it lives in the Reading Room: carried through (the test hands it over the way a portal would)
        item_to_room_of(carto, g_pl);
        go_to(bed);
        physics().teleport(carto, world_pos(bed) + Vec3fp{ fp::from_int(0), milli_fp(mu(0.1f)), fp::from_int(0) },
                           game::W_entities().world(carto).rot);
        ticks(10);
        use(bed);
        CHECK(!(I(carto)->flags & IF_MENDED));                // not before the recipe is known
        learn("recipe-mended-book", 0);
        // thread AND paste (wens-five-threads-3: "one length of binding thread, one measure of paste"): the pot's second
        use(E("Glue Pot"));
        CHECK_EQ(bal("paste"), 1);
        go_to(bed);
        use(bed);
        ticks(2);
        CHECK(I(carto)->flags & IF_MENDED);
        CHECK_EQ(bal("paste"), 0);
        CHECK(flag("first-mend"));
        CHECK(solved("bindery.press"));
        CHECK_EQ(bal("binding_thread"), 2);
    }
    {
        const int handle = E("Press Handle");
        use(handle);                                     // by hand (writing 9e08284: the manual's reveals-slot is cut)
        ticks(2);
        CHECK(flag("niche-open"));
        CHECK(!active(E("Standing Press")));
        CHECK(active(E("Standing Press (moved)")));
        CHECK(solved("bindery.hidden-niche"));
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(28, "every room restored: the desk lamp, the hearth and the skylight lig...") {
    // ---- every room restored: the desk lamp, the hearth and the skylight light themselves ----
    {
        int missing = 0;
        for (const char* id : SLICE_BOOKS) {
            const int b = item_named(id);
            if (b < 0 || (catalog().items[I(b)->cat].forbidden)) continue;
            if (I(b)->mode == IM_SLOTTED) {
                const SlotState* s = S(I(b)->slot);
                if (s && s->status == SLOT_CORRECT) continue;
            }
            if (!shelve(id)) ++missing;
        }
        CHECK_EQ(missing, 0);
        std::printf("  (every room restored: the slice's books shelved by %lld s)\n", slice_now_s() - g_section_t0.load());
        // VOLUMES: the rest of the two rooms' works (writing's 40 and 42), every volume to its place
        int left = 0;
        for (const char* rm : { "vestibule", "reading-room", "bindery" }) {   // (and the Bindery's new works)
            const long long t0 = slice_now_s();
            const size_t n = books_of(rm).size();
            const int m = shelve_room(rm);
            std::printf("  (every room restored: %s, %zu books, %d not shelved, %lld s)\n", rm, n, m, slice_now_s() - t0);
            left += m;
        }
        CHECK_EQ(left, 0);
        CHECK(shelve("vestibule.porters-coat"));                    // (the hook's own coat; the oilskin's home is the Study's peg)
        ticks(4);
        CHECK_EQ(room_pct("vestibule"), 100);
        CHECK_EQ(room_pct("reading-room"), 100);
        CHECK_EQ(room_pct("bindery"), 100);
        CHECK(solved("vestibule.first-fresh-note"));
        CHECK(L(E("Desk Lamp"))->lit);
        CHECK(L(E("Hearth"))->lit);
        CHECK(L(E("Skylight"))->lit);
    }

    // (the porter's cot is retired, art 74faa98: the keeper's bed is the sleep, in the bedroom section)
    CHECK(find_object("The Cot (sleep)") < 0);             // (find_object: its absence is the point, nothing to print)
    std::printf("== rooms 4-8 (Act I and room 8)\n");    // (progress for a gate's log: the long middle of the slice starts)

    // ====================================================================== ROOMS 4-8 (Act I and room 8)
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(29, "all their books are in the scene (writing keeps adding works), each...") {
    // ---- all their books are in the scene (writing keeps adding works), each with a home; the rooms are far away and asleep ----
    {
        int total = 0, homed = 0;
        for (const char* r : ACT1_ROOMS)
            for (int b : books_of(r)) {
                ++total;
                if (I(b)->mode == IM_SLOTTED || shelf_home_slot(b) >= 0 || home_of(b) >= 0) ++homed;   // the one pass first (home_of per book: ~0.2 s, 1100 s for rooms 17-22)
                else std::printf("  (no home slot takes %s)\n", catalog().items[I(b)->cat].id);
            }
        CHECK(total >= 60);
        CHECK_EQ(homed, total);
        for (const char* r : ACT1_ROOMS) CHECK(dormant(r) && !room_open(r));
        CHECK(std::fabs(X(E("Room: Chronicle Stacks"), 0) - X(E("Room: Vestibule"), 0)) > 1500.f);
    }
    grant("pamor", 20);
    grant("teja", 40);
    grant("lamp_oil", 6);
    {   // REFINING AT THE CIRCULATION DESK (design ruling, 2026-11-28; writing c0ef92e4): its use ([LMB] refine) folds 10 teja into a
        // pamor; away from it Y's Enter is refused
        int desk = -1;
        auto& comps = game::W_comps();
        for (u32 i = 0, n = comps.instance_count(u32(T.use)); i < n && desk < 0; ++i)
            if (!std::strcmp(object_name(comps.instance_entity(u32(T.use), i)), "Circulation Desk")) desk = comps.instance_entity(u32(T.use), i);
        CHECK(desk >= 0);
        if (desk >= 0) {
            const i32 t0 = bal("teja"), p0 = bal("pamor");
            use(desk);
            ticks(2);
            CHECK_EQ(bal("teja"), t0 - 10);
            CHECK_EQ(bal("pamor"), p0 + 1);
            go_to(E("Long Stair Door"));
            ticks(1);
            if (!at_circulation_desk(g_pl)) {
                game::world_cmd_game(OP_REFINE, g_pl, 1, 0, 0, 0);
                ticks(1);
                CHECK_EQ(bal("teja"), t0 - 10);
            }
        }
        grant("teja", 10);
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(30, "the Long Stair's door: the east lobby lamp kindled, and 2 pamor (a...") {
    // ---- the Long Stair's door: the east lobby lamp kindled, and 2 pamor (a door opening paid at the door) ----
    {
        through("Long Stair Door");
        CHECK(room_of(g_pl) == E("Room: Vestibule"));         // the corridor is dark
        use(E("East Lobby Lamp"));
        CHECK(L(E("East Lobby Lamp"))->lit);
        const i32 pamor = bal("pamor");
        through("Long Stair Door");
        CHECK(flag("long-stair-open"));
        CHECK_EQ(bal("pamor"), pamor - 2);
        CHECK(room_of(g_pl) == E("Room: Long Stair"));
        CHECK(!dormant("long-stair") && dormant("vestibule"));
        ticks(2);
        CHECK(room_open("long-stair"));
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(31, "long-stair.toppled-case (explicit): EMPTY BEFORE MOVING; then the w...") {
    // ---- long-stair.toppled-case (explicit): EMPTY BEFORE MOVING; then the way up ----
    {
        through("Flight 1 (foot)");
        CHECK(X(g_pl, 1) > 2.8f && X(g_pl, 1) < 3.4f);        // landing 1
        through("Flight 2 (foot)");
        CHECK(X(g_pl, 1) < 3.4f);                             // the case lies across the flight
        use(E("Toppled Case"));
        CHECK(!flag("stair-clear"));                          // still full
        for (int n = 1; n <= 6; ++n) {
            char nm[24];
            std::snprintf(nm, sizeof(nm), "Toppled Case %d", n);
            const int s = E(nm);
            const int b = S(s)->occupant;
            CHECK(b >= 0);
            if (b >= 0) CHECK(shelve(catalog().items[I(b)->cat].id));
        }
        use(E("Toppled Case"));
        ticks(2);
        CHECK(flag("stair-clear"));
        CHECK(solved("long-stair.toppled-case"));
        CHECK(!active(E("Toppled Case")) && active(E("Landing Case (upright)")));
        through("Flight 2 (foot)");
        CHECK(X(g_pl, 1) > 5.8f && X(g_pl, 1) < 6.4f);        // landing 2
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(32, "long-stair.seventh-step (hinted): Tull's hidey-hole, a strap for th...") {
    // ---- long-stair.seventh-step (hinted): Tull's hidey-hole, a strap for the satchel ----
    {
        const i32 slots = P(g_pl)->bag_slots;
        use(E("The Seventh Step"));
        ticks(2);
        CHECK(solved("long-stair.seventh-step"));
        CHECK_EQ(P(g_pl)->bag_slots, slots);   // (rooms give no bag slots: the director, 2026-11-28, all from the U tree)
        CHECK(item_named("long-stair.spectacles") >= 0);
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(33, "long-stair.stair-of-argument (silent): every landing case its own d...") {
    // ---- long-stair.stair-of-argument (silent): every landing case its own division, the Disputations in order ----
    {
        CHECK(!flag("stair-argued"));
        CHECK_EQ(shelve_room("long-stair"), 0);
        CHECK(solved("long-stair.stair-of-argument"));
        CHECK(flag("stair-argued"));
        CHECK(active(E("Stair Windows (bright)")));
        CHECK_EQ(room_pct("long-stair"), 100);
        // the flights, up to landing 4
        through("Flight 3 (foot)");
        through("Flight 4 (foot)");
        CHECK(X(g_pl, 1) > 11.8f && X(g_pl, 1) < 12.4f);
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(34, "the Map Gallery, through the stair's top door") {
    // ---- the Map Gallery, through the stair's top door ----
    through("Map Gallery Door");
    CHECK(room_of(g_pl) == E("Room: Map Gallery"));
    ticks(2);
    CHECK(room_open("map-gallery"));
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(35, "map-gallery.globe-date (explicit): 1611, the year the world turned:...") {
    // ---- map-gallery.globe-date (explicit): 1611, the year the world turned: 6 / 1 / 1 under the engraved 1 ----
    {
        const int spy = item_named("map-gallery.spyglass");
        CHECK(!active(spy));
        const i32 pamor = bal("pamor");
        turn_to("Date Wheel 1", 6);
        turn_to("Date Wheel 2", 1);
        CHECK(!solved("map-gallery.globe-date"));
        turn_to("Date Wheel 3", 1);
        ticks(2);
        CHECK(solved("map-gallery.globe-date"));
        CHECK(flag("globe-set") && active(spy));
        CHECK_EQ(bal("pamor"), pamor + 2);
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(36, "map-gallery.drawer-four (hinted): the folio chart out of the drawer...") {
    // ---- map-gallery.drawer-four (hinted): the folio chart out of the drawer and onto the oversize shelves ----
    {
        const int chart = item_named("a-chart-of-the-drowned-coast");
        CHECK(I(chart)->mode == IM_SLOTTED && I(chart)->slot == E("Drawer Four"));
        CHECK(active(E("Drawer Four (stuck)")));
        CHECK(shelve("a-chart-of-the-drowned-coast"));
        ticks(2);
        CHECK(solved("map-gallery.drawer-four"));
        CHECK(!active(E("Drawer Four (stuck)")));
        CHECK(active(item_named("map-gallery.tulls-map")));
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(37, "map-gallery.one-coast (silent): the five Selvar sheets hung in orde...") {
    // ---- map-gallery.one-coast (silent): the five Selvar sheets hung in order on the chart rail ----
    {
        CHECK(!L(E("Selvar Light"))->lit);
        for (int n = 1; n <= 5; ++n) {
            char id[24];
            std::snprintf(id, sizeof(id), "selvar-coast-%d", n);
            CHECK(shelve(id));
        }
        ticks(2);
        CHECK(solved("map-gallery.one-coast"));
        CHECK(L(E("Selvar Light"))->lit);
        CHECK(active(E("Rail Card (pencil)")));
        CHECK_EQ(shelve_room("map-gallery"), 0);
        CHECK_EQ(room_pct("map-gallery"), 100);
        through("Map Gallery Loft Ladder (foot)");
        {   // (the ladder's top: where the keeper arrives, and what is under it -- the idle-gravity gate found the keeper
            //  under 2.8 m here, the first time a keeper standing still there gets the ground check)
            const int top = E("Map Gallery Loft Ladder (top)");
            game::WorldPhysHit under{};
            const bool floor = game::world_phys_raycast(Vec3fp{ milli_fp(mu(X(g_pl, 0))), milli_fp(mu(X(g_pl, 1) + 0.5f)), milli_fp(mu(X(g_pl, 2))) },
                                                        Vec3fp{ fp::from_int(0), fp::from_int(-1), fp::from_int(0) }, milli_fp(mu(6.0f)), 1u, &under, -1);
            std::printf("  (the loft ladder: the keeper at %.2f %.2f %.2f; the top door at %.2f %.2f %.2f; the floor under the keeper %s %.2f m down)\n",
                        X(g_pl, 0), X(g_pl, 1), X(g_pl, 2), top >= 0 ? X(top, 0) : 0.f, top >= 0 ? X(top, 1) : 0.f, top >= 0 ? X(top, 2) : 0.f,
                        floor ? "found" : "NOT found within 6 m:", floor ? float(fp_milli(under.t)) / 1000.f / UNITS_PER_METRE - 0.5f : 6.f);
        }
        CHECK(X(g_pl, 1) > 2.8f);
        through("Map Gallery Loft Ladder (top)");
        CHECK(X(g_pl, 1) < 0.3f);
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(38, "back down the stair and through the house to the Bindery") {
    // ---- back down the stair and through the house to the Bindery ----
    through("Long Stair Top Door");
    CHECK(room_of(g_pl) == E("Room: Long Stair"));
    through("Flight 4 (head)");
    through("Flight 3 (head)");
    through("Flight 2 (head)");
    through("Flight 1 (head)");
    CHECK(X(g_pl, 1) < 0.4f);
    through("Long Stair Foot Door");
    CHECK(room_of(g_pl) == E("Room: Vestibule"));
    through("Reading Room Doors");
    through("Bindery Door");
    CHECK(room_of(g_pl) == E("Room: Bindery"));

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(39, "the Chandlery's door: wax in the cracks (the drying lines) and Kind...") {
    // ---- the Chandlery's door: wax in the cracks (the drying lines) and Kindle known ----
    {
        through("Chandlery Door");
        CHECK(room_of(g_pl) == E("Room: Bindery"));           // the draught: no wax yet
        use(E("Drying Lines"));
        CHECK_EQ(bal("wax"), 1);
        through("Chandlery Door");
        CHECK(flag("chandlery-sealed"));
        CHECK_EQ(bal("wax"), 0);
        CHECK(room_of(g_pl) == E("Room: Chandlery"));
        ticks(2);
        CHECK(room_open("chandlery"));
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(40, "chandlery.dipping-rack (explicit): Kindle the vat's coals, the reci...") {
    // ---- chandlery.dipping-rack (explicit): Kindle the vat's coals, the recipe read, one candle ----
    {
        const int station = E("Wax Vat Station");
        const i32 candles = bal("candle");
        use(E("Dipping Rack"));
        use(E("Wax Vat (old wax)"));
        CHECK_EQ(bal("wick"), 1);
        CHECK_EQ(bal("wax"), 1);
        use(station);
        CHECK(!flag("candles"));                              // the vat is cold and the dipping unknown
        use(E("Vat Fire"));
        CHECK(!L(E("Vat Fire"))->lit);                        // no match lights it: it wants Kindle
        kindle(E("Vat Fire"));
        CHECK(L(E("Vat Fire"))->lit);
        read_book(item_named("the-dipping-book"));
        use(station);
        ticks(2);
        CHECK(flag("candles"));
        CHECK_EQ(bal("candle"), candles + 1);
        CHECK(solved("chandlery.dipping-rack"));
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(41, "chandlery.good-spares (hinted): the brazier under the mould shelf,...") {
    // ---- chandlery.good-spares (hinted): the brazier under the mould shelf, then the candles come free ----
    {
        const i32 candles = bal("candle");
        use(E("Candle Mould"));
        CHECK(!flag("good-spares"));
        kindle(E("Mould Shelf Brazier"));
        use(E("Candle Mould"));
        ticks(2);
        CHECK(solved("chandlery.good-spares"));
        CHECK_EQ(bal("candle"), candles + 4);
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(42, "chandlery.four-flames (silent): a candle of each stratum's wax on t...") {
    // ---- chandlery.four-flames (silent): a candle of each stratum's wax on the tree ----
    {
        const int t0 = E("Candle Tree 0"), t1 = E("Candle Tree I"), t2 = E("Candle Tree II"), t3 = E("Candle Tree III");
        kindle(t1);
        CHECK(!L(t1)->lit);                                   // the spell does not light a holder: a candle does
        use(t0);
        CHECK(L(t0)->lit);
        use(t1);
        CHECK(!L(t1)->lit);                                   // its wax unknown
        for (int vol : volumes_of("wax-of-the-first-bees")) read_book(vol);
        use(t1);
        // OF SPARKS (scatters, opened): the loose things near it fly off
        const int sparks = item_named("of-sparks"), near = item_named("the-hearth-and-the-forge");
        fetch(sparks);
        item_to_room_of(near, g_pl);
        // (a clear spot 0.85 m off, the side with open floor beyond it: the 10e846f0 gate's scatter moved it less than 0.3 m
        //  from a fixed +x+z spot by the candle tree -- furniture or a wall there leaves it nowhere to fly)
        Vec3fp spot = world_pos(g_pl) + Vec3fp{ milli_fp(mu(0.6f)), milli_fp(mu(0.3f)), milli_fp(mu(0.6f)) };
        for (float sx : { 0.6f, -0.6f })
            for (float sz : { 0.6f, -0.6f }) {
                const Vec3fp p = world_pos(g_pl) + Vec3fp{ milli_fp(mu(sx)), milli_fp(mu(0.3f)), milli_fp(mu(sz)) };
                const Vec3fp far = world_pos(g_pl) + Vec3fp{ milli_fp(mu(sx * 2.5f)), milli_fp(mu(0.3f)), milli_fp(mu(sz * 2.5f)) };
                if (!physics().overlaps_static(p, milli_fp(mu(0.2f))) && !physics().overlaps_static(far, milli_fp(mu(0.3f)))) {
                    spot = p;
                    goto spot_found;
                }
            }
        spot_found:
        physics().teleport(near, spot, game::W_entities().world(near).rot);
        ticks(10);
        const float before = dist(near, sparks);
        // (8e55d64e's run: not moved at all, 1.63 m before and after: why the curse did not throw it, when it does not)
        const int was_reading = P(g_pl)->reading, was_held = P(g_pl)->held, flags0 = int(I(sparks)->flags), still0 = int(I(sparks)->still);
        const float flat = std::hypot(X(near, 0) - X(sparks, 0), X(near, 2) - X(sparks, 2));
        game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
        ticks(1);                                             // (a command runs on the next tick: a30f07ee's lines read it before)
        const Vec3fp v_near = physics().velocity(near);
        const int opened = (I(sparks)->flags & IF_OPENED_HELD) ? 1 : 0, reading1 = P(g_pl)->reading;
        ticks(14);
        game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
        if (!(dist(near, sparks) > before + 0.3f)) {
            // the curse fired or not, and does a push land at all (the engine's or the curse's): a push of the curse's own
            // size, by hand, and where it goes; and any whispering thing that would hush the book
            std::printf("  (of sparks: the physics model %d, the near one a body %d)\n", game::world_physics_model(),
                        T.rigid >= 0 && game::W_comps().has(u32(T.rigid), near) ? 1 : 0);
            auto& comps_ = game::W_comps();
            for (u32 i = 0, n = comps_.instance_count(u32(T.item)); i < n; ++i) {
                const auto* ot = static_cast<const ItemState*>(comps_.instance_state(u32(T.item), i));
                if (ot->cat < 0) continue;
                const ItemDef& od = catalog().items[ot->cat];
                if (ot->curse_active && od.curse >= 0 && catalog().curses[od.curse].kind == CK_WHISPER)
                    std::printf("  (of sparks: whispering: %s, mode %d, holder %d, still %d)\n", od.id, int(ot->mode), ot->holder, int(ot->still));
            }
            const Vec3fp p0 = world_pos(near);
            physics().impulse(near, Vec3fp{ milli_fp(3000), milli_fp(1500), fp::from_int(0) });
            const Vec3fp v1 = physics().velocity(near);
            {   // (physics' question: in the query world at all? parked, inactive, under a frozen region)
                const int par = game::W_entities().parent(near);
                std::printf("  (of sparks: the near one parked %d, region %d, active_world %d, its parent %d parked %d active_world %d; "
                            "%d parked in all)\n", bliss_entity_parked(near), game::world_region_of(near),
                            game::W_entities().active_world(near) ? 1 : 0, par, par >= 0 ? bliss_entity_parked(par) : -1,
                            par >= 0 && game::W_entities().active_world(par) ? 1 : 0, bliss_parked_count());
            }
            // (404e2332's run: 6.63 m/s at once, mode 3, moved 0.00 m: tick by tick, is it stepped -- the solver's counts, the
            //  settle budget's deferred, the gather's budgets hit -- and what lies against it)
            for (int t = 0; t < 15; ++t) {
                ticks(1);
                if (t < 4 || t == 14) {
                    const Vec3fp v = physics().velocity(near);
                    std::printf("  (of sparks: tick %d: at %.3f %.3f %.3f, %.2f m/s, mode %d, frozen %d, asleep %d, held %d; the pass: %d live bodies, "
                                "%d awake, %d stepped, %d deferred, budgets hit %d (bodies %d, colliders %d))\n", t + 1, X(near, 0), X(near, 1), X(near, 2),
                                fp_milli(bliss::fp_length(v)) / 1000.f, int(I(near)->mode), game::world_rb_frozen(near) ? 1 : 0,
                                game::world_rb_asleep(near) ? 1 : 0, game::world_rb_held(near) ? 1 : 0, bliss_physics_stat(0), bliss_physics_stat(1),
                                bliss_physics_stat(15), bliss_physics_stat(14), bliss_physics_stat(10), bliss_physics_stat(11), bliss_physics_stat(12));
                }
            }
            std::printf("  (of sparks: pushed by hand: %.2f m/s at once, mode %d, then moved %.2f m)\n", fp_milli(bliss::fp_length(v1)) / 1000.f,
                        int(I(near)->mode), fp_milli(bliss::fp_length(world_pos(near) - p0)) / 1000.f);
            {
                int shown = 0;
                for (u32 i = 0, n = comps_.instance_count(u32(T.item)); i < n && shown < 6; ++i) {
                    const int oe = comps_.instance_entity(u32(T.item), i);
                    const auto* ot = static_cast<const ItemState*>(comps_.instance_state(u32(T.item), i));
                    if (oe == near || ot->cat < 0 || !active(oe)) continue;
                    const float dd = fp_milli(bliss::fp_length(world_pos(oe) - world_pos(near))) / 1000.f;
                    if (dd > 0.35f) continue;
                    ++shown;
                    std::printf("  (of sparks: by it, %.2f m off: %s at %.3f %.3f %.3f, mode %d, frozen %d)\n", dd, catalog().items[ot->cat].id,
                                X(oe, 0), X(oe, 1), X(oe, 2), int(ot->mode), game::world_rb_frozen(oe) ? 1 : 0);
                }
            }
            // A/B: the same push with every body in the solver (the pass as before 2026-11-28)
            {
                bliss_set_physics_full_gather(1);
                const Vec3fp p1 = world_pos(near);
                physics().impulse(near, Vec3fp{ milli_fp(3000), milli_fp(1500), fp::from_int(0) });
                ticks(10);
                std::printf("  (of sparks: pushed again with the full gather: moved %.2f m, mode %d)\n",
                            fp_milli(bliss::fp_length(world_pos(near) - p1)) / 1000.f, int(I(near)->mode));
                bliss_set_physics_full_gather(0);
            }
            std::printf("  (of sparks: held %d (sparks %d), reading %d then %d, its flags %d (opened in hand now %d), still %d; "
                        "%.2f m apart on the floor's plane (the curse's 1.5 m); the near one's flags %d, %.2f m/s after the open)\n",
                        was_held, sparks, was_reading, reading1, flags0, opened, still0, flat, int(I(near)->flags),
                        fp_milli(bliss::fp_length(v_near)) / 1000.f);
            // (a body in a stored room's record takes an impulse into the record (bliss 0f326d2): which region each is in)
            const int rn = game::world_region_of(near), rs = game::world_region_of(sparks), rk = game::world_region_of(g_pl);
            std::printf("  (of sparks: regions: the near one %d (resident %d, awake %d, frozen %d), sparks %d (resident %d), the keeper %d; "
                        "residency %s; the near one asleep %d)\n", rn, game::world_region_resident(rn) ? 1 : 0,
                        game::world_region_awake(rn) ? 1 : 0, game::world_region_frozen(near) ? 1 : 0, rs,
                        game::world_region_resident(rs) ? 1 : 0, rk, game::world_residency_on() ? "on" : "off",
                        game::world_rb_asleep(near) ? 1 : 0);
            {   // its home room against where it lies and the room it is parented to (a teleport may leave a body
                // registered with its home room's region)
                const ItemDef& nd = catalog().items[I(near)->cat];
                int home_region = -1;
                for (u32 i = 0, n = game::W_comps().instance_count(u32(T.room)); i < n; ++i) {
                    const auto* rs_ = static_cast<const RoomState*>(game::W_comps().instance_state(u32(T.room), i));
                    if (rs_->room_idx == nd.home_room) {
                        const int rr = room_root(game::W_comps().instance_entity(u32(T.room), i));
                        if (rr >= 0) home_region = game::world_region_of(rr);
                    }
                }
                std::printf("  (of sparks: the near one's home room %s (region %d, resident %d), lies in room %d, its parent entity %d (region %d))\n",
                            nd.home_room >= 0 ? catalog().rooms[nd.home_room].id : "-", home_region,
                            game::world_region_resident(home_region) ? 1 : 0, room_idx_at(world_pos(near)), game::W_entities().parent(near), game::world_region_of(game::W_entities().parent(near)));
            }
            for (int k = 0; k < MM_BAG_CAP; ++k)
                if (const ItemState* b = state_of<ItemState>(T.item, P(g_pl)->bag_items[k]); b && b->cat >= 0)
                    std::printf("  (of sparks: in the bag: %s, curse_active %d)\n", catalog().items[b->cat].id, int(b->curse_active));
        }
        if (!(dist(near, sparks) > before + 0.3f))
            std::printf("  (of sparks: %s from %.2f m to %.2f m; it is at %.2f %.2f %.2f, mode %d, room %d; the keeper at %.2f %.2f %.2f)\n",
                        catalog().items[I(near)->cat].id, before, dist(near, sparks), X(near, 0), X(near, 1), X(near, 2), int(I(near)->mode),
                        room_idx_at(world_pos(near)), X(g_pl, 0), X(g_pl, 1), X(g_pl, 2));
        CHECK(dist(near, sparks) > before + 0.3f);
        game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
        ticks(2);
        use(t2);
        read_book(item_named("lumen-wick-specification"));    // a book in volumes is read once any volume is
        const i32 slots = P(g_pl)->bag_slots;
        use(t3);
        ticks(2);
        CHECK(L(t2)->lit && L(t3)->lit);
        CHECK(solved("chandlery.four-flames"));
        CHECK_EQ(P(g_pl)->bag_slots, slots);   // (its bag reward cut: writing d3525626, the satchel tree in U instead)
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(43, "(the lamplighter's pole's extends-reach boon is cut: the director, 2026-11-2...") {
    // ---- (the lamplighter's pole's extends-reach boon is cut: the director, 2026-11-27) the Chandlery restored ----
    {
        CHECK_EQ(shelve_room("chandlery"), 0);
        CHECK_EQ(room_pct("chandlery"), 100);
        CHECK(L(E("Chandlery Hearth"))->lit);                 // at 100 % the hearth stays lit by itself
        through("Chandlery Loft Ladder (foot)");
        CHECK(X(g_pl, 1) > 2.8f);
        through("Chandlery Loft Ladder (top)");
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(44, "the Scriptorium: back through the Bindery and the Reading Room, up...") {
    // ---- the Scriptorium: back through the Bindery and the Reading Room, along the gallery to its far door ----
    through("Bindery Back Door");
    through("Passage Door");
    CHECK(room_of(g_pl) == E("Room: Reading Room"));
    {
        if (bal("renown") < 2) grant("renown", 2);
        const i32 pamor = bal("pamor");
        through("Scriptorium Door");
        CHECK(flag("scriptorium-open"));
        CHECK_EQ(bal("pamor"), pamor - 3);
        CHECK(room_of(g_pl) == E("Room: Scriptorium"));
        ticks(2);
        CHECK(room_open("scriptorium"));
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(45, "scriptorium.damaged-key (explicit): the copybook's wards in iron in...") {
    // ---- scriptorium.damaged-key (explicit): the copybook's wards in iron ink on a blank card ----
    {
        const int station = E("Scribes' Desk Station");
        use(E("Ink Cupboard"));
        use(E("Card Box"));
        CHECK_EQ(bal("key_card"), 1);
        use(station);
        CHECK(!flag("press-open"));
        read_book(item_named("a-copybook-of-hands"));
        const i32 slots = P(g_pl)->bag_slots;
        use(station);
        ticks(2);
        CHECK(solved("scriptorium.damaged-key"));
        CHECK(!active(E("Press Door (locked)")) && active(E("Press Door (open)")));
        CHECK_EQ(P(g_pl)->bag_slots, slots);   // (its bag reward cut: writing d3525626, the satchel tree in U instead)
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(46, "scriptorium.fourth-seat (hinted)") {
    // ---- scriptorium.fourth-seat (hinted) ----
    use(E("Fourth Seat"));
    ticks(2);
    CHECK(solved("scriptorium.fourth-seat"));
    CHECK(active(E("Green Note on the Desk")));
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(47, "the whispering grammar (whispers): CURSES ACT ONLY WHILE HELD (design ruling,...") {
    // ---- the whispering grammar (whispers): CURSES ACT ONLY WHILE HELD (design ruling, 2026-11-27): in the hand it hushes what
    // is read near it; set down, it is only a book ----
    {
        const int gram = item_named("the-whispering-grammar"), other = item_named("birdspeech-dictionary");
        fetch(gram);
        CHECK(I(gram)->curse_active);
        item_to_room_of(other, g_pl);                          // the dictionary on the floor at the keeper's feet
        physics().teleport(other, world_pos(g_pl) + Vec3fp{ milli_fp(mu(0.4f)), milli_fp(mu(0.1f)), fp::from_int(0) },
                           game::W_entities().world(other).rot);
        ticks(5);
        game::world_cmd_game(OP_READ, g_pl, other, 0, 0, 0);    // read where it lies, the grammar in hand
        ticks(1);
        game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
        ticks(1);
        CHECK(!(I(other)->flags & IF_READ));                    // hushed: nothing held still
        game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);    // set down beside it
        ticks(2);
        game::world_cmd_game(OP_READ, g_pl, other, 0, 0, 0);    // now it reads
        ticks(1);
        game::world_cmd_game(OP_READ, g_pl, -1, 0, 0, 0);
        ticks(1);
        CHECK(I(other)->flags & IF_READ);
        CHECK(shelve("the-whispering-grammar"));
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(48, "the dictionary that sorts (auto-sort, shelved): its neighbours set...") {
    // ---- the dictionary that sorts (auto-sort, shelved): its neighbours set themselves in order ----
    {
        const int dict = item_named("a-dictionary-that-sorts");
        const int home = home_of(dict);
        const SlotState* hs = S(home);
        std::vector<std::pair<int, int>> run;
        auto& comps = game::W_comps();
        for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
            const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
            if (s->run_name == hs->run_name) run.push_back({ s->order, comps.instance_entity(u32(T.slot), i) });
        }
        std::sort(run.begin(), run.end());
        size_t k = 0;
        while (k < run.size() && run[k].second != home) ++k;
        CHECK(k + 2 < run.size());
        if (k + 2 < run.size()) {
            // two neighbours (of the six it sorts) that the shelf order tells apart (VOLUMES: a run can hold books
            // whose keys tie, and two of those swapped are not misordered)
            int sa = -1, sb = -1, a = -1, b = -1;
            // THE BOOKS WHOSE HOME THE GAME'S ONE PASS PUTS THERE (round 41's two re-gates: home_of's ideal is not where the sort
            // sets a book -- the sort keeps the run's order, the one pass is that order -- and at this point of the slice the
            // Scriptorium's books are not shelved yet (shelve_room comes after four-inks), so the run around it is empty: the
            // second re-gate's dump, every slot from 99000 to 110000 empty). One cached lookup per item, no home_of per slot
            std::unordered_map<int, int> home_book;
            {
                std::unordered_map<int, bool> in_run;
                for (const auto& r : run) in_run[r.second] = true;
                for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
                    const int ie = comps.instance_entity(u32(T.item), i);
                    const int h = shelf_home_slot(ie);
                    if (h >= 0 && in_run.count(h) && !home_book.count(h)) home_book[h] = ie;
                }
            }
            auto book_at = [&](int slot) { auto f = home_book.find(slot); return f == home_book.end() ? -1 : f->second; };
            // a book whose key no other on the run's stretch shares (the sort puts tied books by entity: they may trade places)
            auto unique_near = [&](int x, size_t j) {
                const size_t from = j > 12 ? j - 12 : 0, to = j + 12 < run.size() ? j + 12 : run.size() - 1;
                for (size_t q = from; q <= to; ++q) {
                    const int y = book_at(run[q].second);
                    if (y >= 0 && y != x && shelf_order_cmp(key_of(x), key_of(y)) == 0) return false;
                }
                return true;
            };
            // past the dictionary's own volumes (it is a set now), and within the six it sorts: three each side of its own slot
            // (auto_sort_around: count/2 below, the rest above)
            const uint32_t dict_book = catalog().items[I(dict)->cat].book_hash;
            auto is_dict = [&](int it) { const ItemDef& d = catalog().items[I(it)->cat]; return it == dict || (dict_book && d.book_hash == dict_book); };
            size_t last = k;
            while (last + 1 < run.size() && book_at(run[last + 1].second) >= 0 && is_dict(book_at(run[last + 1].second))) ++last;
            for (size_t j = last + 1; j + 1 < run.size() && j + 1 <= k + 3 && sa < 0; ++j) {
                const int x = book_at(run[j].second), y = book_at(run[j + 1].second);
                if (x >= 0 && y >= 0 && !is_dict(x) && !is_dict(y) && shelf_order_cmp(key_of(x), key_of(y)) < 0 &&
                    unique_near(x, j) && unique_near(y, j + 1)) {
                    sa = run[j].second; sb = run[j + 1].second; a = x; b = y;
                }
            }
            for (size_t j = k >= 3 ? k - 3 : 0; j + 1 < k && sa < 0; ++j) {     // else the three below it
                const int x = book_at(run[j].second), y = book_at(run[j + 1].second);
                if (x >= 0 && y >= 0 && !is_dict(x) && !is_dict(y) && shelf_order_cmp(key_of(x), key_of(y)) < 0 &&
                    unique_near(x, j) && unique_near(y, j + 1)) {
                    sa = run[j].second; sb = run[j + 1].second; a = x; b = y;
                }
            }
            CHECK(a >= 0 && b >= 0);
            // WHAT THE RUN HOLDS AROUND IT (round 41's re-gate, three candidates told apart in one run: (a) the slice's
            // fast shelving set a book in another slot than home_of's; (b) a book not settled -- its mode, frozen state, pose
            // off its slot; (c) the sort itself): each slot by order, its book, that book's home by home_of and by the game's one
            // pass, its status, mode, frozen, and how far it lies from its slot
            const size_t lo_ = k > 3 ? k - 3 : 0, hi_ = last + 8 < run.size() ? last + 8 : run.size() - 1;
            auto order_of = [&](int slot) { return slot >= 0 && S(slot) ? int(S(slot)->order) : -1; };
            auto dump = [&](const char* when, bool homes) {
                std::printf("  (auto-sort %s: the dictionary's place order %d, its last volume's %d; a %s, b %s)\n", when, order_of(home),
                            order_of(run[last].second), a >= 0 ? catalog().items[I(a)->cat].id : "-", b >= 0 ? catalog().items[I(b)->cat].id : "-");
                for (size_t q = lo_; q <= hi_; ++q) {
                    const int sl = run[q].second, o = S(sl)->occupant;
                    if (o < 0) {
                        const int hb = book_at(sl);
                        std::printf("    order %d: empty (the one pass's home of %s%s)\n", order_of(sl), hb >= 0 ? catalog().items[I(hb)->cat].id : "none",
                                    hb >= 0 && hb == a ? " [a]" : hb >= 0 && hb == b ? " [b]" : "");
                        continue;
                    }
                    const float off = float(fp_milli(bliss::fp_length(world_pos(o) - world_pos(sl)))) / 1000.f;
                    std::printf("    order %d: %s%s, status %d, mode %d, frozen %d, %.3f off its slot", order_of(sl), catalog().items[I(o)->cat].id,
                                o == a ? " [a]" : o == b ? " [b]" : "", int(S(sl)->status), int(I(o)->mode), game::world_rb_frozen(o) ? 1 : 0, off);
                    if (homes) std::printf(", home_of order %d, one-pass order %d", order_of(home_of(o)), order_of(shelf_home_slot_one(o)));
                    std::printf("\n");
                }
            };
            dump("before the swap", true);
            if (a >= 0 && b >= 0) {
                for (int sl : { sa, sb })                       // the two places empty first
                    if (S(sl)->occupant >= 0) {
                        fetch(S(sl)->occupant);
                        game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
                        ticks(2);
                    }
                hands_shelve(g_pl, a, sb);                    // the two the wrong way round
                hands_shelve(g_pl, b, sa);
                ticks(2);
                if (!(S(sa)->status == SLOT_MISORDERED || S(sb)->status == SLOT_MISORDERED))
                    std::printf("  (auto-sort swap: %s in %d (status %d, holds %s), %s in %d (status %d, holds %s); cmp %d)\n",
                                catalog().items[I(a)->cat].id, int(S(sb)->order), int(S(sb)->status),
                                S(sb)->occupant >= 0 ? catalog().items[I(S(sb)->occupant)->cat].id : "nothing",
                                catalog().items[I(b)->cat].id, int(S(sa)->order), int(S(sa)->status),
                                S(sa)->occupant >= 0 ? catalog().items[I(S(sa)->occupant)->cat].id : "nothing",
                                shelf_order_cmp(key_of(a), key_of(b)));
                CHECK(S(sa)->status == SLOT_MISORDERED || S(sb)->status == SLOT_MISORDERED);
                dump("swapped", false);
                CHECK(shelve("a-dictionary-that-sorts"));
                ticks(2);
                dump("after the dictionary is shelved", false);
                CHECK(I(a)->slot == sa && I(b)->slot == sb);
                CHECK(S(sa)->status == SLOT_CORRECT && S(sb)->status == SLOT_CORRECT);
            }
        }
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(49, "scriptorium.four-inks (silent): one ink of each stratum in the rack...") {
    // ---- scriptorium.four-inks (silent): one ink of each stratum in the rack (one from the Bindery, one made) ----
    {
        read_book(item_named("etruscan-grammar"));
        const int oak = item_named("scriptorium.ink-oak-copper");
        CHECK(!active(oak));
        use(E("Scribes' Desk Station"));
        ticks(2);
        CHECK(active(oak));
        for (const char* ink : { "scriptorium.ink-iron-gall", "scriptorium.ink-cuttlefish", "scriptorium.ink-oak-copper", "scriptorium.ink-lumen" })
            CHECK(shelve(ink));
        ticks(2);
        CHECK(solved("scriptorium.four-inks"));
        CHECK(flag("never-dry"));
        CHECK_EQ(shelve_room("scriptorium"), 0);
        CHECK_EQ(room_pct("scriptorium"), 100);
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(50, "the Chronicle Stacks: rooms 1-7 at least half restored, and 4 pamor...") {
    // ---- the Chronicle Stacks: rooms 1-7 at least half restored, and 4 pamor, at the Long Stair's landing 3 ----
    through("Reading Room Gallery Door");
    CHECK(room_of(g_pl) == E("Room: Reading Room"));
    through("Vestibule Doors");
    through("Long Stair Door");
    through("Flight 1 (foot)");
    through("Flight 2 (foot)");
    through("Flight 3 (foot)");
    CHECK(X(g_pl, 1) > 8.8f && X(g_pl, 1) < 9.4f);
    {
        const i32 pamor = bal("pamor");
        through("Chronicle Stacks Door");
        CHECK(flag("chronicle-open"));
        CHECK_EQ(bal("pamor"), pamor - 4);
        CHECK(room_of(g_pl) == E("Room: Chronicle Stacks"));
        ticks(2);
        CHECK(room_open("chronicle-stacks"));
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(51, "chronicle-stacks.the-bundle (hinted): the letter on the chair, unti...") {
    // ---- chronicle-stacks.the-bundle (hinted): the letter on the chair, untied and read ----
    {
        const int l1 = item_named("flett-letters-1");
        CHECK(dist(l1, E("Reading Chair")) < 0.8f);
        read_book(l1);
        ticks(2);
        CHECK(solved("chronicle-stacks.the-bundle"));
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(52, "chronicle-stacks.the-cage (explicit): its own call number, 0 / 9 /...") {
    // ---- chronicle-stacks.the-cage (explicit): its own call number, 0 / 9 / 4 / 7 ----
    {
        const int l3 = item_named("flett-letters-3");
        CHECK(!active(l3) && active(E("Cage Door")));
        turn_to("Lock Wheel 1", 0);
        turn_to("Lock Wheel 2", 9);
        turn_to("Lock Wheel 3", 4);
        CHECK(!solved("chronicle-stacks.the-cage"));
        turn_to("Lock Wheel 4", 7);
        ticks(2);
        CHECK(solved("chronicle-stacks.the-cage"));
        CHECK(!active(E("Cage Door")) && active(l3));
        CHECK(I(l3)->mode == IM_SLOTTED);                     // inside, but out of order
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(53, "the fall of a city (attracts, carried): loose books near it are dra...") {
    // ---- the fall of a city (attracts, carried): loose books near it are drawn in ----
    {
        const int city = item_named("the-fall-of-a-city"), loose = item_named("annals-of-a-small-abbey");
        fetch(city);
        item_to_room_of(loose, g_pl);
        physics().teleport(loose, world_pos(g_pl) + Vec3fp{ milli_fp(mu(1.5f)), milli_fp(mu(0.1f)), fp::from_int(0) },
                           game::W_entities().world(loose).rot);
        ticks(20);
        const float flat = std::hypot(X(loose, 0) - X(city, 0), X(loose, 2) - X(city, 2));
        if (!(flat < 1.0f)) std::printf("  (attract: %.2f m across from the book in hand, set down 1.5 m off)\n", flat);
        CHECK(flat < 1.0f);                                   // drawn in from 1.5 m
        game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
        ticks(2);
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(54, "chronicle-stacks.letters-in-order (silent): the six letters in the...") {
    // ---- chronicle-stacks.letters-in-order (silent): the six letters in the cage in volume order ----
    {
        const i32 slots = P(g_pl)->bag_slots;
        for (int n = 1; n <= 6; ++n) {
            char id[24], slot[16];
            std::snprintf(id, sizeof(id), "flett-letters-%d", n);
            std::snprintf(slot, sizeof(slot), "Cage Slot %d", n);
            const int letter = item_named(id), occ = S(E(slot))->occupant;
            if (occ >= 0 && occ != letter) {                  // another letter in its place: take that one out first
                fetch(occ);
                game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
                ticks(2);
            }
            CHECK(shelve(id));
        }
        ticks(2);
        if (!solved("chronicle-stacks.letters-in-order"))
            for (int n = 1; n <= 6; ++n) {
                char slot[16];
                std::snprintf(slot, sizeof(slot), "Cage Slot %d", n);
                const SlotState* cs = S(E(slot));
                const ItemState* it = cs && cs->occupant >= 0 ? I(cs->occupant) : nullptr;
                const ItemDef* d = it && it->cat >= 0 ? &catalog().items[it->cat] : nullptr;
                std::printf("    (%s: status %d order %d holds %s set_index %d call %d.%d %s)\n", slot, cs ? int(cs->status) : -1,
                            cs ? int(cs->order) : -1, d ? d->id : "nothing", d ? int(d->set_index) : -1, d ? int(d->call.klass) : 0,
                            d ? int(d->call.division) : 0, d ? d->call.mark : "");
            }
        CHECK(solved("chronicle-stacks.letters-in-order"));
        CHECK(L(E("Cage Lamp"))->lit);
        CHECK(active(E("Pencil Note on the Chair Arm")));
        CHECK_EQ(P(g_pl)->bag_slots, slots);   // (rooms give no bag slots: the director, 2026-11-28, all from the U tree)
    }
    // (the lighthouse's reveals-slot boon is cut: the director, 2026-11-27)
    CHECK(shelve("the-lighthouse-lives"));
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(55, "every room of the five restored: the stacks' lamps come on") {
    // ---- every room of the five restored: the stacks' lamps come on ----
    {
        CHECK_EQ(shelve_room("chronicle-stacks"), 0);
        CHECK_EQ(room_pct("chronicle-stacks"), 100);
        CHECK(L(E("Stacks Lamp 1"))->lit && L(E("Stacks Lamp 4"))->lit);
        for (const char* r : ACT1_ROOMS) { if (room_pct(r) < 100) report_room(r); CHECK_EQ(room_pct(r), 100); }
        CHECK(dormant("long-stair") && dormant("scriptorium") && !dormant("chronicle-stacks"));
    }

    // ====================================================================== ROOMS 9-13 (Act II: The Keeper)
    {
        int total = 0, homed = 0;
        for (const char* r : ACT2_ROOMS)
            for (int b : books_of(r)) {
                ++total;
                if (I(b)->mode == IM_SLOTTED || shelf_home_slot(b) >= 0 || home_of(b) >= 0) ++homed;   // the one pass first (home_of per book: ~0.2 s, 1100 s for rooms 17-22)
                else std::printf("  (no home slot takes %s)\n", catalog().items[I(b)->cat].id);
            }
        std::printf("rooms 9-13: %d books\n", total);
        CHECK(total >= 50);                                   // writing's books of rooms 9-13, the Orrery in volumes (the Loop almanac, found in the Orrery, is the Loop Stack's)
        CHECK_EQ(homed, total);
        for (const char* r : ACT2_ROOMS) CHECK(dormant(r) && !room_open(r));
    }
    grant("pamor", 30);
    if (bal("renown") < 4) grant("renown", 4 - bal("renown"));

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(56, "9. the Orrery: through the Map Gallery's globe-end door (renown 3,...") {
    // ---- 9. the Orrery: through the Map Gallery's globe-end door (renown 3, 4 pamor) ----
    {
        const i32 pamor = bal("pamor");
        through("Orrery Door");
        CHECK(flag("orrery-open"));
        CHECK_EQ(bal("pamor"), pamor - 4);
        CHECK(room_of(g_pl) == E("Room: Orrery"));
        ticks(2);
        CHECK(room_open("orrery"));
        // orrery.under-the-sky (hinted): pushed out from under the case onto its circle
        CHECK(!active(E("The Orrery")));
        use(E("The Orrery (shoved aside)"));
        ticks(2);
        CHECK(solved("orrery.under-the-sky"));
        CHECK(active(E("The Orrery")) && !active(E("The Orrery (shoved aside)")));
        // orrery.set-the-arms (explicit): 2 November 1937, the house each arm points into
        const int houses[5] = { 7, 5, 1, 11, 10 };
        const i32 pam = bal("pamor");
        for (int n = 1; n <= 5; ++n) {
            char nm[24];
            std::snprintf(nm, sizeof(nm), "Orrery Arm %d", n);
            if (n == 5) CHECK(!solved("orrery.set-the-arms"));
            turn_to(nm, houses[n - 1]);
        }
        ticks(2);
        CHECK(solved("orrery.set-the-arms"));
        CHECK(flag("arms-set"));
        CHECK_EQ(bal("pamor"), pam + 2);
        // orrery.turning (silent): under its sky, every shelvable almanac home, at dusk: the wound key
        {
            LibraryState* lb = library();                     // a morning (no cot to sleep it to dawn any more)
            int g = 0;
            while (clock_now(clock_rules(), lb->clock_ticks).hour != 9 && g++ < 200000) lb->clock_ticks += T10(10);
            ticks(1);
        }
        CHECK_EQ(shelve_room("orrery"), 0);
        CHECK(!solved("orrery.turning"));
        LibraryState* lib = library();
        int guard = 0;
        while (clock_now(clock_rules(), lib->clock_ticks).hour != 18 && guard++ < 200000) lib->clock_ticks += T10(10);
        ticks(3);
        CHECK(solved("orrery.turning"));
        CHECK(flag("wound-key") && active(E("Wound Key (clock door)")));
        CHECK_EQ(room_pct("orrery"), 100);
        // from then on its outer ring is the house's season dial (writing #5): a quarter turn a season
        auto ring_deg = []() {
            const Quatfp q = game::W_entities().local(E("Orrery Season Ring")).rot;
            return std::atan2(q.y.to_float_presentation_only(), q.w.to_float_presentation_only()) * 2.f * 57.29578f;
        };
        const float before = ring_deg();
        lib->clock_ticks += i32(clock_rules().day_ticks) * clock_rules().days_per_season;
        ticks(1);
        float turned = ring_deg() - before;
        if (turned < 0) turned += 360.f;
        CHECK(turned > 88.f && turned < 93.f);
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(57, "10. the Still Room: the Chandlery's flue door (the arms set, Kindle...") {
    // ---- 10. the Still Room: the Chandlery's flue door (the arms set, Kindle known) ----
    {
        through("Still Room Door");
        CHECK(room_of(g_pl) == E("Room: Still Room"));
        ticks(2);
        CHECK(room_open("still-room"));
        // still-room.lens-spirit (explicit): the cracked alembic mended, the recipe read, two flowers and salt
        const int still = E("The Still");
        use(E("Drying Racks"));
        use(E("Salt Crock"));
        CHECK_EQ(bal("pressed_flower"), 2);
        CHECK(bal("salt") >= 1);
        use(still);
        CHECK(!flag("lens-spirit"));
        use(E("Alembic 2"));
        CHECK(!flag("alembic-mended"));                       // Mend not known yet
        learn("mend", 3);
        use(E("Alembic 2"));
        CHECK(flag("alembic-mended") && !active(E("Alembic Crack")));
        read_book(item_named("the-art-of-distilling-simples"));
        kindle(E("Alembic Fire 2"));
        use(still);
        ticks(2);
        CHECK(flag("lens-spirit"));
        CHECK(solved("still-room.lens-spirit"));
        // still-room.three-alembics (silent): all three running, the lemon-juice writing comes up
        CHECK(!active(E("Lemon-Juice Writing")));
        kindle(E("Alembic Fire 1"));
        kindle(E("Alembic Fire 3"));
        ticks(2);
        CHECK(solved("still-room.three-alembics"));
        CHECK(active(E("Lemon-Juice Writing")));
        // still-room.keepers-drawers (hinted): every herb in its keeper's drawer: a gusset for the satchel
        const i32 slots = P(g_pl)->bag_slots;
        for (const char* h : { "still-room.herb-rue", "still-room.herb-tansy", "still-room.herb-comfrey", "still-room.herb-balm" }) CHECK(shelve(h));
        ticks(2);
        CHECK(solved("still-room.keepers-drawers"));
        CHECK_EQ(P(g_pl)->bag_slots, slots);   // (its bag reward cut: writing d3525626, the satchel tree in U instead)
        // the seed press: Darby's lamp oil
        const i32 oil = bal("lamp_oil");
        use(E("Seed Press"));
        CHECK_EQ(bal("lamp_oil"), oil);
        read_book(item_named("of-seeds-and-their-oils"));
        use(E("Seed Press"));
        CHECK_EQ(bal("lamp_oil"), oil + 1);
        CHECK_EQ(shelve_room("still-room"), 0);
        CHECK_EQ(room_pct("still-room"), 100);
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(58, "11. the Cipher Cabinet: the Scriptorium's press door (the cipher ca...") {
    // ---- 11. the Cipher Cabinet: the Scriptorium's press door (the cipher card, renown 4) ----
    {
        through("Cipher Cabinet Door");
        CHECK(flag("renown-4"));
        CHECK(room_of(g_pl) == E("Room: Cipher Cabinet"));
        ticks(2);
        CHECK(room_open("cipher-cabinet"));
        // cipher-cabinet.jaladri-lock (explicit): netra samudra turangga bumi
        const int tiles[4] = { 2, 4, 6, 1 };
        for (int n = 1; n <= 4; ++n) {
            char nm[24];
            std::snprintf(nm, sizeof(nm), "Jaladri Tile %d", n);
            turn_to(nm, tiles[n - 1]);
        }
        ticks(2);
        CHECK(solved("cipher-cabinet.jaladri-lock"));
        CHECK(!active(E("Jaladri's Door")));
        // cipher-cabinet.seventh-note (hinted): the sheet read with the wheel at its first setting
        read_book(item_named("the-seventh-sheet"));
        ticks(2);
        CHECK(!solved("cipher-cabinet.seventh-note"));        // the wheel is not at its first setting
        turn_to("The Cipher Wheel", 0);
        ticks(2);
        CHECK(solved("cipher-cabinet.seventh-note"));
        CHECK(active(E("The Chair (pushed in)")) && !active(E("The Chair Nobody Sits In")));
        // cipher-cabinet.twenty-six (silent): the letter-cards in the bell-ringers' order
        const char* bell = "GOUEALRNMIDTHBKWSFCPVYXQZJ";
        for (int n = 0; n < 26; ++n) {
            char id[40];
            std::snprintf(id, sizeof(id), "cipher-cabinet.card-%c", bell[n]);
            if (n == 25) CHECK(!solved("cipher-cabinet.twenty-six"));
            CHECK(shelve(id));
        }
        ticks(2);
        CHECK(solved("cipher-cabinet.twenty-six"));
        CHECK_EQ(shelve_room("cipher-cabinet"), 0);
        CHECK_EQ(room_pct("cipher-cabinet"), 100);
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(59, "12. the Dream Gallery: the Long Stair's fourth landing (renown 4, 3...") {
    // ---- 12. the Dream Gallery: the Long Stair's fourth landing (renown 4, 3 pamor) ----
    {
        const i32 pamor = bal("pamor");
        through("Dream Gallery Door");
        CHECK(flag("dream-open"));
        CHECK_EQ(bal("pamor"), pamor - 3);
        CHECK(room_of(g_pl) == E("Room: Dream Gallery"));
        ticks(2);
        CHECK(room_open("dream-gallery"));
        // dream-gallery.sleeping-lock (explicit): The Locked Dream read, and a night in your own bed (no nap)
        const int still = item_named("the-book-of-the-still-hour");
        CHECK(!active(still));
        read_book(item_named("the-locked-dream"));
        ticks(2);
        CHECK(!solved("dream-gallery.sleeping-lock"));
        use(E("The Keeper's Bed"));
        ticks(2);
        CHECK(solved("dream-gallery.sleeping-lock"));
        CHECK(active(still));
        through("Bedroom Door (inside)");                    // back to the Vestibule
        // dream-gallery.blank-panel (hinted): Flett's logged dreams shelved: the twelfth panel paints itself
        CHECK(!active(E("Painted Panel (twelfth)")));
        CHECK(shelve("dreams-logged"));
        ticks(2);
        CHECK(solved("dream-gallery.blank-panel"));
        CHECK(flag("panel-painted") && active(E("Painted Panel (twelfth)")));
        // dream-gallery.the-woken (silent): every book written after waking, home
        CHECK_EQ(shelve_room("dream-gallery"), 0);
        CHECK(solved("dream-gallery.the-woken"));
        CHECK_EQ(room_pct("dream-gallery"), 100);
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(60, "13. the Memory Theatre: under the painted panel") {
    // ---- 13. the Memory Theatre: under the painted panel ----
    {
        through("Twelfth Panel Door");
        CHECK(room_of(g_pl) == E("Room: Memory Theatre"));
        ticks(2);
        CHECK(room_open("memory-theatre"));
        through("Tier Ladder 1 (foot)");                      // the tiers: ladders are portals
        CHECK(X(g_pl, 1) > 2.4f && X(g_pl, 1) < 3.0f);                // the first tier, 2.6 m up (art 8548316a)
        through("Tier Ladder 1 (top)");
        CHECK(X(g_pl, 1) < 0.4f);
        // THE TIERS' GALLERIES: up each ladder in turn, and on foot along that tier's gallery from the ladder's head
        // (west along the north gallery), at that tier's height
        for (int k = 1; k <= 7; ++k) {
            char lad[40];
            std::snprintf(lad, sizeof(lad), "Tier Ladder %d (foot)", k);
            if (E(lad) < 0) { std::printf("  (memory tier %d: no %s)\n", k, lad); CHECK(false); continue; }
            through(lad);
            ticks(20);                                         // the portal journey done
            const float x0 = X(g_pl, 0), z0 = X(g_pl, 2), y0 = X(g_pl, 1);
            walk(1, 0, 90, 16);                                // west along the gallery, 4 m
            const float moved = std::hypot(X(g_pl, 0) - x0, X(g_pl, 2) - z0);
            if (!(moved > 3.0f && X(g_pl, 1) > y0 - 0.2f)) {
                std::printf("  (memory tier %d: from the ladder head at height %.2f, %.2f m along to height %.2f; ladder at %.2f %.2f, head at %.2f %.2f",
                            k, y0, moved, X(g_pl, 1), X(E(lad), 0), X(E(lad), 2), x0, z0);
                for (float dir : { 0.f, 90.f, 180.f, 270.f }) {       // which ways it goes at all from there
                    put_player3(x0, y0 + 0.02f, z0, dir);
                    walk(1, 0, dir, 8);
                    std::printf("; yaw %d: %.2f m, height %.2f", int(dir), std::hypot(X(g_pl, 0) - x0, X(g_pl, 2) - z0), X(g_pl, 1));
                }
                std::printf(")\n");
            }
            // art 8548316a: the tiers 2.6 m apart (2.3 m clear under each deck): the keeper walks along each from its ladder
            const bool walked = y0 > 2.6f * k - 0.2f && moved > 3.0f && X(g_pl, 1) > y0 - 0.2f;
            std::printf("memory tier %d: %s\n", k, walked ? "walked" : "NOT walkable");
            CHECK(walked);
        }
        {   // the control: on the theatre's own floor, from its middle, each way
            const int mt = E("Room: Memory Theatre");
            for (float dir : { 0.f, 90.f, 180.f, 270.f }) {
                put_player3(X(mt, 0), 0.05f, X(mt, 2), dir);
                walk(1, 0, dir, 8);
                std::printf("memory theatre floor, yaw %d: %.2f m, height %.2f\n", int(dir), std::hypot(X(g_pl, 0) - X(mt, 0), X(g_pl, 2) - X(mt, 2)), X(g_pl, 1));
            }
        }
        put_player(X(E("Room: Memory Theatre"), 0), X(E("Room: Memory Theatre"), 2));
        // memory-theatre.lost-speech (explicit): Sarto's seven images, one a tier
        for (const char* im : { "lamp", "key", "ship", "bell", "thread", "gate" }) {
            char id[48];
            std::snprintf(id, sizeof(id), "memory-theatre.image-%s", im);
            CHECK(shelve(id));
        }
        CHECK(!solved("memory-theatre.lost-speech"));
        CHECK(shelve("memory-theatre.image-hand"));
        ticks(2);
        CHECK(solved("memory-theatre.lost-speech"));
        CHECK(active(E("The Speech (on the stage)")));
        // memory-theatre.pencil-card (hinted) and theatre-complete (silent): the verb seek
        CHECK(!flag("theatre-complete"));
        CHECK(shelve("where-id-put-you"));
        ticks(2);
        CHECK(solved("memory-theatre.pencil-card"));
        CHECK(solved("memory-theatre.theatre-complete"));
        CHECK_EQ(shelve_room("memory-theatre"), 0);
        CHECK_EQ(room_pct("memory-theatre"), 100);
    }
    for (const char* r : ACT2_ROOMS) CHECK_EQ(room_pct(r), 100);

    // ====================================================================== ROOMS 14-16 (the end of Act II, the start of Act III)
    {
        int total = 0, homed = 0;
        for (const char* r : ACT3_ROOMS)
            for (int b : books_of(r)) {
                ++total;
                if (I(b)->mode == IM_SLOTTED || shelf_home_slot(b) >= 0 || home_of(b) >= 0) ++homed;   // the one pass first (home_of per book: ~0.2 s, 1100 s for rooms 17-22)
                else std::printf("  (no home slot takes %s)\n", catalog().items[I(b)->cat].id);
            }
        std::printf("rooms 14-16: %d books\n", total);
        CHECK(total >= 39);                                   // writing's books of rooms 14-16, the Counting House in volumes (art 05f91a89) (the Survey folio, found in the Counting House, is the Lead Stack's)
        CHECK_EQ(homed, total);
        for (const char* r : ACT3_ROOMS) CHECK(dormant(r) && !room_open(r));
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(61, "14. the Counting House: the Chronicle Stacks' east door (5 pamor)") {
    // ---- 14. the Counting House: the Chronicle Stacks' east door (5 pamor) ----
    {
        const i32 pamor = bal("pamor");
        through("Counting House Door");
        CHECK(flag("counting-open"));
        CHECK_EQ(bal("pamor"), pamor - 5);
        CHECK(room_of(g_pl) == E("Room: Counting House"));
        ticks(2);
        CHECK(room_open("counting-house"));
        // counting-house.balance (explicit): the widow's 47 ducats in the left pan; 62 is not 47
        CHECK(active(E("Strongroom Grille")));
        for (const char* w : { "32", "16", "8", "4", "2" }) {
            char id[40];
            std::snprintf(id, sizeof(id), "counting-house.weight-%s", w);
            CHECK(shelve(id));
        }
        ticks(2);
        CHECK(!solved("counting-house.balance"));
        fetch(item_named("counting-house.weight-16"));        // the sixteen out, the one in
        game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
        ticks(2);
        CHECK(shelve("counting-house.weight-1"));
        ticks(2);
        CHECK(solved("counting-house.balance"));
        CHECK(flag("strongroom") && !active(E("Strongroom Grille")));
        // counting-house.green-tallies (hinted): the coffer's figures are your own green tallies, 1-4-1-2
        const i32 pam = bal("pamor");
        const int tallies[4] = { 1, 4, 1, 2 };
        for (int n = 1; n <= 4; ++n) {
            char nm[24];
            std::snprintf(nm, sizeof(nm), "Coffer Figure %d", n);
            if (n == 4) CHECK(!solved("counting-house.green-tallies"));
            turn_to(nm, tallies[n - 1]);
        }
        ticks(2);
        CHECK(solved("counting-house.green-tallies"));
        CHECK_EQ(bal("pamor"), pam + 3);
        CHECK(active(E("A Loose Leaf (ruled)")));
        // counting-house.earliest-survey (silent): the II bay's surveys home, its first place left empty
        CHECK(!solved("counting-house.earliest-survey"));
        CHECK_EQ(shelve_room("counting-house"), 0);
        ticks(2);
        CHECK(S(E("The Earliest Place"))->occupant < 0);
        CHECK(solved("counting-house.earliest-survey"));
        CHECK(flag("lead-foreshadowed") && active(E("Earliest Place Glow")));
        CHECK_EQ(room_pct("counting-house"), 100);
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(62, "15. the Hearth Hall: the Chronicle Stacks' north door (renown 5)") {
    // ---- 15. the Hearth Hall: the Chronicle Stacks' north door (renown 5) ----
    {
        if (bal("renown") < 5) {
            through("Hearth Hall Door");
            CHECK(!flag("hearth-open"));                      // the door does not know you yet
            // ... and says what it wants, in the director's words (2026-12-26): the renown still needed, nothing else
            char why[480], want[64];
            std::snprintf(want, sizeof(want), "Need %d more Renown to open.", int(5 - bal("renown")));
            door_reason(E("Hearth Hall Door"), why, sizeof(why));
            if (std::strcmp(why, want)) std::printf("  (the Hearth Hall door says \"%s\", want \"%s\")\n", why, want);
            CHECK(!std::strcmp(why, want));
            grant("renown", 5 - bal("renown"));
        }
        through("Hearth Hall Door");
        CHECK(flag("hearth-open"));
        CHECK(room_of(g_pl) == E("Room: Hearth Hall"));
        ticks(2);
        CHECK(room_open("hearth-hall"));
        // hearth-hall.lay-the-hearth (explicit): ash, kindling, turf and the log in their places, then Kindle
        for (const char* what : { "ash", "kindling", "turf", "log" }) {
            char id[40];
            std::snprintf(id, sizeof(id), "hearth-hall.%s", what);
            CHECK(shelve(id));
        }
        ticks(2);
        CHECK(!solved("hearth-hall.lay-the-hearth"));
        kindle(E("Hearth Fire"));
        ticks(2);
        CHECK(solved("hearth-hall.lay-the-hearth"));
        CHECK(flag("hearth-lit"));
        hearth_bannocks();                                    // (a function: MM_SLICE_JUMP=hearth-hall runs it alone)
        // hearth-hall.festival-table (silent): the eight places laid, each with its custom's object
        for (const char* what : { "loaf", "feast-candle", "sword", "green-quill", "feast-lamp-1", "feast-lamp-2", "feast-lamp-3" }) {
            char id[40];
            std::snprintf(id, sizeof(id), "hearth-hall.%s", what);
            CHECK(shelve(id));
        }
        ticks(2);
        CHECK(!solved("hearth-hall.festival-table"));
        CHECK(shelve("hearth-hall.feast-lamp-4"));
        ticks(2);
        CHECK(solved("hearth-hall.festival-table"));
        CHECK(active(E("The Eighth Chair (turned out)")) && !active(E("The Eighth Chair")));
        CHECK(shelve("for-you-if-you-ever-eat"));             // the card back on its hook
        CHECK_EQ(shelve_room("hearth-hall"), 0);
        CHECK_EQ(room_pct("hearth-hall"), 100);
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(63, "16. the Lens Room: the Orrery's dome stair (renown 6, the Ninth's r...") {
    // ---- 16. the Lens Room: the Orrery's dome stair (renown 6, the Ninth's register home) ----
    {
        if (bal("renown") < 6) grant("renown", 6 - bal("renown"));
        CHECK(shelve("register-of-keepers-ninth"));
        through("Lens Room Stair");
        CHECK(flag("lens-open"));
        CHECK(room_of(g_pl) == E("Room: Lens Room"));
        ticks(2);
        CHECK(room_open("lens-room"));
        // lens-room.grind (explicit): a glass blank on the bench, lens-spirit, Doesburg's prescription
        const int bench = E("The Lens Bench"), blank = item_named("lens-room.glass-blank");
        const i32 slots = P(g_pl)->bag_slots;
        set_by(bench, blank);
        use(bench);
        CHECK(!flag("stratum-lens"));
        read_book(item_named("the-grinders-prescriptions"));
        use(bench);
        ticks(2);
        CHECK(flag("stratum-lens"));
        CHECK(solved("lens-room.grind"));
        CHECK_EQ(P(g_pl)->bag_slots, slots);   // (rooms give no bag slots: the director, 2026-11-28, all from the U tree)
        CHECK(I(blank)->flags & IF_SPENT);
        // lens-room.quists-shelf (hinted): the three still Rotterdam books shelved together
        CHECK(active(E("Quist's Ribbon")));
        for (const char* b : { "the-children-s-lumen-primer", "light-that-remembers-faces" }) CHECK(shelve(b));
        ticks(2);
        CHECK(!solved("lens-room.quists-shelf"));
        CHECK(shelve("lumen-engineering-handbook"));
        ticks(2);
        CHECK(solved("lens-room.quists-shelf"));
        CHECK(!active(E("Quist's Ribbon")));
        // lens-room.projection (silent): three lenses true down the bench into the dark room
        CHECK(!active(E("The Projection")));
        for (int n = 1; n <= 3; ++n) {
            char nm[16];
            std::snprintf(nm, sizeof(nm), "Lens %d", n);
            if (n == 3) CHECK(!solved("lens-room.projection"));
            turn_to(nm, 0);
        }
        ticks(2);
        CHECK(solved("lens-room.projection"));
        CHECK(active(E("The Projection")));
        CHECK_EQ(shelve_room("lens-room"), 0);
        CHECK_EQ(room_pct("lens-room"), 100);
    }
    for (const char* r : ACT3_ROOMS) CHECK_EQ(room_pct(r), 100);

    // ====================================================================== THE KEEPER'S BEDROOM AND NOVEL (GDD §4.15)
    {
        const int pet = E("Novel");
        PetState* nv = state_of<PetState>(T.pet, pet);
        CHECK(nv != nullptr);
        auto room_is = [](int e, const char* id) { return room_idx_at(world_pos(e)) == catalog().find_room(id); };
        auto near = [](int a, int b, float m) { return dist(a, b) < m; };
        // open from the start: the Vestibule's bedroom door takes you there
        CHECK(room_open("keepers-bedroom"));
        through("Bedroom Door");
        CHECK(room_is(g_pl, "keepers-bedroom"));
        CHECK(!dormant("keepers-bedroom"));
        // the bed: eight hours (the cot in the porter's alcove still sleeps to dawn)
        {
            const i64 before = library()->clock_ticks;
            use(E("The Keeper's Bed"));
            const i64 slept = i64(library()->clock_ticks) - before, eight = i64(clock_rules().day_ticks) * 8 / 24;
            CHECK(slept >= eight && slept <= eight + T10(10));     // and the few ticks of play round it
        }
        // the stuffed calico cat, and the collar from the Long Stair's first landing
        CHECK(nv && nv->mode == PM_STUFFED);
        CHECK(active(E("Novel (stuffed)")) && !active(E("Novel Form 0")));
        // THE CAT BACK ON THE PILLOW (writing 1cf7e036, aired-on-the-second): LMB on the stuffed calico sets it there
        {
            const int nov = E("Novel");
            go_to(nov);
            game::world_cmd_game(OP_GRAB, g_pl, nov, 0, 0, 0);
            ticks(2);
            CHECK(flag("cat-on-pillow"));
            const int p1 = E("Bed: Pillow 1");
            CHECK(std::hypot(X(nov, 0) - X(p1, 0), X(nov, 2) - X(p1, 2)) < 0.3f);
        }
        const int collar = item_named("novel-collar");
        CHECK(collar >= 0 && room_is(collar, "long-stair"));
        fetch(collar);
        CHECK_EQ(P(g_pl)->held, collar);
        place(E("Novel Collar Slot"));
        ticks(2);
        CHECK(nv->mode != PM_STUFFED);
        CHECK(!active(E("Novel (stuffed)")) && active(E("Novel Form 0")) && active(E("Novel Collar")));
        CHECK(!active(collar) && (I(collar)->flags & IF_SPENT));
        { SpellView sv = spell_view(P(g_pl)); CHECK(spells_knows(sv, fact_hash("novel"))); }
        // its look: art's skinned calico, its clip picked from the cat's hashed state (engine mm/skinning); and its Follower
        const int form0 = E("Novel Form 0");
        const int anim_t = game::W_comps().find_type("Animator");
        CHECK(anim_t >= 0 && game::W_comps().has(u32(anim_t), form0));
        CHECK(!std::strcmp(pet_clip(pet), "petted"));             // it wakes leaning into your hand
        ticks(2);
        CHECK_EQ(game::world_follower_leader(pet), g_pl);         // alone, its leader is the keeper
        nv->decide_t = 1 << 30;                                   // (its own mind held still: the follow is what is tested)
        // it follows: across the room, and through the door after you
        ticks(40);
        put_player(X(E("Room: Keeper's Bedroom"), 0) - 4.0f, -2.0f);
        {
            const u32 yaw = u32(90.0 / 360.0 * 4294967296.0);
            game::world_cmd_game(OP_INTENT, g_pl, pack_intent(1, 0, false), int(yaw), 0, 0);
            bool walked = false;
            for (int k = 0; k < 30; ++k) {
                ticks(1);
                walked |= !std::strcmp(pet_clip(pet), "walk");
            }
            game::world_cmd_game(OP_INTENT, g_pl, pack_intent(0, 0, false), int(yaw), 0, 0);
            CHECK(walked);
        }
        ticks(40);
        CHECK(near(pet, g_pl, 2.6f));
        through("Bedroom Door (inside)");
        CHECK(room_is(g_pl, "vestibule"));
        CHECK(room_is(pet, "vestibule") && near(pet, g_pl, 1.6f));   // its Follower: through the door beside you, at once
        walk(1, 0, 180, 20);
        ticks(30);
        CHECK(room_is(pet, "vestibule"));
        CHECK(near(pet, g_pl, 2.6f));
        // petting
        const int pets = nv->pets;
        use(pet);
        CHECK_EQ(nv->pets, pets + 1);
        CHECK_EQ(nv->mode, PM_PETTED);
        ticks(40);
        // its tree: currency teaches it tricks
        grant("teja", 60); grant("pamor", 4);
        const i32 teja0 = bal("teja");
        game::world_cmd_game(OP_UPGRADE, g_pl, int(fact_hash("novel")), 0, 0, 0); ticks(1);
        CHECK_EQ(bal("teja"), teja0 - 6);
        { SpellView sv = spell_view(P(g_pl)); CHECK(spells_knows(sv, fact_hash("novel-fetch"))); }
        // FETCH: Wen's second thread, off its shelf and on the floor; the first in hand; Novel brings the second
        const int v2 = item_named("wens-five-threads-2"), v1 = item_named("wens-five-threads-1");
        fetch(v2);
        CHECK_EQ(P(g_pl)->held, v2);
        game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(1);
        set_down_at_feet(v2);                                    // on the floor where the keeper stands (not on what is near)
        fetch(v1);
        CHECK_EQ(P(g_pl)->held, v1);
        walk(1, 0, 0, 25);
        ticks(30);
        CHECK(room_is(pet, "bindery"));
        // (FETCH OF ITS OWN ACCORD, design ruling 2026-11-28: no cast; now and then it goes for the next volume of the set in hand)
        // (now and then: up to 150 s of the house, past a cooldown or a petting the run leaves it in)
        for (int k = 0; k < 1500 && nv->mode != PM_FETCH && nv->mode != PM_RETURN; ++k) ticks(1);
        if (!((nv->mode == PM_FETCH && nv->target == v2) || (nv->mode == PM_RETURN && nv->carrying == v2)))
            std::printf("  (Novel's fetch: mode %d, target %d, carrying %d (v2 %d); v2 at %.2f %.2f %.2f, mode %d; the keeper at %.2f %.2f %.2f; Novel at %.2f %.2f %.2f)\n",
                        int(nv->mode), nv->target, nv->carrying, v2, X(v2, 0), X(v2, 1), X(v2, 2), int(I(v2)->mode), X(g_pl, 0), X(g_pl, 1), X(g_pl, 2), X(pet, 0), X(pet, 1), X(pet, 2));
        CHECK((nv->mode == PM_FETCH && nv->target == v2) || (nv->mode == PM_RETURN && nv->carrying == v2));
        for (int k = 0; k < 400 && nv->mode != PM_FOLLOW && nv->mode != PM_SIT; ++k) ticks(1);
        CHECK(nv->carrying < 0 && nv->cool_fetch > 0);
        ticks(10);
        CHECK(near(v2, g_pl, 2.0f) && I(v2)->mode != IM_BAGGED && active(v2));
        CHECK(nv->mode != PM_FETCH);                              // its cooldown
        CHECK(shelve("wens-five-threads-1") && shelve("wens-five-threads-2"));
        ticks(2);
        if (room_pct("bindery") < 100) report_room("bindery");
        CHECK_EQ(room_pct("bindery"), 100);
        // THE NOSE (passive): the sea-glass in the bedroom's mess is a secret until it is in a hand
        game::world_cmd_game(OP_UPGRADE, g_pl, int(fact_hash("novel")), 1, 0, 0); ticks(1);
        { SpellView sv = spell_view(P(g_pl)); CHECK(spells_knows(sv, fact_hash("novel-nose"))); }
        const int glass = item_named("keepers-bedroom.sea-glass");
        put_player(X(glass, 0) + 2.5f, X(glass, 2));
        for (int k = 0; k < 120 && nv->mode != PM_NOSE; ++k) ticks(1);
        CHECK_EQ(nv->mode, PM_NOSE);
        CHECK_EQ(nv->target, glass);
        for (int k = 0; k < 80; ++k) ticks(1);
        CHECK(near(pet, glass, 1.0f));
        fetch(glass);                                             // found: it is in a hand
        ticks(3);
        CHECK(nv->mode != PM_NOSE && nv->cool_nose > 0);
        place(E("Keepsake 1"));
        CHECK(S(E("Keepsake 1"))->occupant == glass);
        // (MOUSER and LAP CAT: cut, design ruling 2026-11-28; the tree is Fetch and the Nose)
        CHECK_EQ(catalog().spellbook.spells[catalog().spellbook.find_spell("novel")].upgrade_count, 2);
        // ---- THE REST OF NOVEL'S TREE (writing/novel.md): the minors change its numbers, the majors what it does ----
        grant("teja", 300); grant("pamor", 30);
        {
            static const struct { const char* spell; int n; } TREE[] = { { "novel-fetch", 3 }, { "novel-nose", 3 } };
            for (const auto& t : TREE)
                for (int k = 0; k < t.n; ++k) { game::world_cmd_game(OP_UPGRADE, g_pl, int(fact_hash(t.spell)), k, 0, 0); ticks(1); }
            auto params = [&](const char* id) {
                const SpellBook& sb = catalog().spellbook;
                return spells_params(sb.spells[sb.find_spell(id)], spell_view(P(g_pl)));
            };
            const SpellParams f = params("novel-fetch"), n = params("novel-nose");
            std::printf("Novel's tree: fetch cooldown %d (major %d), nose %d m / %d (major %d)\n",
                        int(f.duration), int(f.major), int(n.range), int(n.duration), int(n.major));
            CHECK(f.duration == 400 && f.major);                  // Quick paws, Quicker paws; Long errands
            CHECK(n.range > 8000 && n.duration == 600 && n.major);  // Keen nose, Patient nose; Whiskers
        }
        // LONG ERRANDS: Wen's fourth thread left in the Vestibule, the third in hand in the bedroom: Novel goes and gets it
        {
            const int w3 = item_named("wens-five-threads-3"), w4 = item_named("wens-five-threads-4");
            through("Bedroom Door (inside)");
            fetch(w4);
            game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(1);
            set_down_at_feet(w4);
            through("Bedroom Door");
            CHECK(room_is(g_pl, "keepers-bedroom") && !room_is(w4, "keepers-bedroom"));
            // (PHYSICS RESIDENCY: the Vestibule is stored, its physics with it; the fourth thread is out of the world until
            // Novel brings it, and comes back into the world at the keeper's side)
            CHECK(dormant("vestibule") && !in_world(w4));
            for (int k = 0; k < 4000 && nv->cool_fetch > 0; ++k) ticks(1);
            fetch(w3);
            for (int k = 0; k < 600 && nv->mode != PM_FETCH && nv->mode != PM_RETURN; ++k) ticks(1);
            CHECK((nv->mode == PM_FETCH && nv->target == w4) || (nv->mode == PM_RETURN && nv->carrying == w4));   // another room
            for (int k = 0; k < 1500 && nv->mode != PM_FOLLOW && nv->mode != PM_SIT; ++k) ticks(1);
            ticks(10);
            CHECK(near(w4, g_pl, 2.5f) && !room_is(w4, "vestibule"));   // brought to the keeper (at the third's shelf, in the Bindery)
            CHECK(in_world(w4) && dormant("vestibule"));                // in the world again; its room still stored
            ticks(30);
            CHECK(near(w4, g_pl, 2.5f));                                // and a second on, it lies there (not through the floor)
            CHECK(shelve("wens-five-threads-3") && shelve("wens-five-threads-4"));
        }
        // WHISKERS: nothing hidden near, and Novel's ears turn toward a room where something is
        {
            I(glass)->flags &= ~IF_FOUND;                         // the sea-glass, unfound again for this: a secret in the bedroom
            through("Bedroom Door (inside)");                     // the Vestibule
            for (int k = 0; k < 4000 && nv->cool_nose > 0; ++k) ticks(1);
            bool far = false, nosed = false;
            for (int k = 0; k < 400 && !far && !nosed; ++k) {
                ticks(1);
                int kind = 0;
                far |= std::strstr(message_text(0, &kind), "Novel's ears turn toward") != nullptr;
                nosed |= nv->mode == PM_NOSE;
            }
            std::printf("Whiskers: %s\n", far ? message_text(0, nullptr) : nosed ? "(a secret near: the nose)" : "(nothing)");
            CHECK(far || nosed);
            if (nosed) for (int k = 0; k < 600 && nv->mode == PM_NOSE; ++k) ticks(1);
            I(glass)->flags |= IF_FOUND;
            through("Bedroom Door");
        }
        // ITS OWN MIND (design ruling, 2026-11-28): let be, it wanders, grooms or sleeps now and then, by the sim's seeded roll
        {
            nv->decide_t = 1;
            bool own = false;
            for (int k = 0; k < 1500 && !own; ++k) { ticks(1); own = nv->mode == PM_WANDER || nv->mode == PM_GROOM || nv->mode == PM_SLEEP; }
            CHECK(own);
            std::printf("Novel, let be: mode %d\n", int(nv->mode));
        }
        // WAKING (writing/novel.md): a night in the bed, and Novel awake: a waking line of its own
        {
            use(E("The Keeper's Bed"));
            ticks(2);
            int kind = 0;
            bool novel_line = false;
            for (int k = 0; k < 4; ++k) novel_line |= std::strstr(message_text(k, &kind), "You wake") != nullptr &&
                                                      std::strstr(message_text(k, &kind), "Novel") != nullptr;
            CHECK(novel_line);
            // A WOKEN ONE SLEEPS AT THE FOOT OF THE BED (writing's of-the-wakeful-collar; art's SOCKET_CatFoot): the night in
            // the bed, and Novel curled up there (the four-poster's scene; the old bed has no such socket)
            const int foot = find_object("Novel Sleeps: Foot of the Bed");
            if (foot >= 0) {
                const int nov = E("Novel");
                CHECK(room_is(nov, "keepers-bedroom"));
                CHECK(nv->mode == PM_SLEEP && std::hypot(X(nov, 0) - X(foot, 0), X(nov, 2) - X(foot, 2)) < 0.3f);
                std::printf("Novel at bedtime: mode %d, %.2f m from the foot of the bed\n", int(nv->mode),
                            std::hypot(X(nov, 0) - X(foot, 0), X(nov, 2) - X(foot, 2)));
            } else {
                std::printf("Novel at bedtime: no \"Novel Sleeps: Foot of the Bed\" in the scene (not re-authored with it yet)\n");
            }
        }
        // the bedroom's choices (art's variants): the bedspread, and the rug from bare boards
        CHECK(active(E("The Bedspread Option: Patchwork")) && !active(E("The Bedspread Option: Indigo")));
        use(E("The Bedspread"));
        CHECK(!active(E("The Bedspread Option: Patchwork")) && active(E("The Bedspread Option: Indigo")));
        CHECK(active(E("The Rug Option: Bare Boards")));
        use(E("The Rug"));
        CHECK(active(E("The Rug Option: Turkey Red")) && !active(E("The Rug Option: Bare Boards")));
        CHECK(active(E("Picture 1 Option: Bare Wall")) && active(E("The Footstool Option: None")));
        use(E("Picture 1")); use(E("The Footstool"));
        CHECK(active(E("Picture 1 Option: Harbour")) && active(E("The Footstool Option: Footstool")));
        // a small mess, put right: the bedroom at 100 %, the bed made
        const struct { const char* item; const char* slot; } HOME[] = {
            { "keepers-bedroom.pillow-1", "Bed: Pillow 1" }, { "keepers-bedroom.pillow-2", "Bed: Pillow 2" },
            { "keepers-bedroom.nightshirt", "Wardrobe Peg 1" }, { "keepers-bedroom.cardigan", "Wardrobe Peg 2" },
            { "keepers-bedroom.slipper-l", "Bedside: Slipper 1" }, { "keepers-bedroom.slipper-r", "Bedside: Slipper 2" },
            { "keepers-bedroom.jug", "Washstand: Jug" }, { "keepers-bedroom.basin", "Washstand: Basin" },
            { "keepers-bedroom.candlestick", "Nightstand: Candlestick" }, { "keepers-bedroom.hearth-brush", "Hearth: Brush" } };
        for (const auto& h : HOME) { fetch(item_named(h.item)); place(E(h.slot)); }
        for (const char* doc : { "the-keepers-room-card", "aired-on-the-second", "the-furnishings-list" })   // writing's documents
            CHECK(shelve(doc));
        ticks(3);
        CHECK_EQ(room_pct("keepers-bedroom"), 100);
        for (int k = 0; k < T10(30) && !solved("keepers-bedroom.made"); ++k) ticks(1);   // (the cat settles on the pillow)
        CHECK(solved("keepers-bedroom.made"));
        // CHANGELING (join + name, found by experiment): Novel is a hare now
        learn("join", 2); learn("name", 2);
        game::world_cmd_game(OP_COMPOSE, g_pl, int(fact_hash("join")), int(fact_hash("name")), 0, 0); ticks(1);
        ticks(40);
        game::world_cmd_game(OP_CAST, g_pl, int(fact_hash("changeling")), pet, 0, 0); ticks(2);
        CHECK_EQ(nv->species, 1);
        CHECK(active(E("Novel Form 1")) && !active(E("Novel Form 0")));
        CHECK(game::W_comps().has(u32(anim_t), E("Novel Form 1")));   // art's skinned hare, playing the clip of what it does
        std::printf("Novel: %d petted, species %d, at %.1f %.1f %.1f\n", int(nv->pets), int(nv->species), X(pet, 0), X(pet, 1), X(pet, 2));
        nv->cool_fetch = 1 << 30;                                 // (the rest of the slice: no fetching under the test's feet)
        nv->decide_t = 1 << 30;
    }

    // ====================================================================== ROOMS 17-22 (Act III: writing/rooms.md; on hold: #9 the reader, #12 the calling)
    {
        int total = 0, homed = 0;
        for (const char* r : ACT3B_ROOMS)
            for (int b : books_of(r)) {
                ++total;
                if (I(b)->mode == IM_SLOTTED || shelf_home_slot(b) >= 0 || home_of(b) >= 0) ++homed;   // the one pass first (home_of per book: ~0.2 s, 1100 s for rooms 17-22)
                else std::printf("  (no home slot takes %s)\n", catalog().items[I(b)->cat].id);
            }
        std::printf("rooms 17-22: %d books\n", total);
        CHECK(total >= 70);
        CHECK_EQ(homed, total);
        for (const char* r : ACT3B_ROOMS) CHECK(dormant(r) && (!room_open(r) || !std::strcmp(r, "automaton-workshop")));   // the wound key opened it
    }
    grant("renown", 12); grant("candle", 16); grant("teja", 40);
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(64, "17. the Automaton Workshop: the Orrery's clock door, the wound key") {
    // ---- 17. the Automaton Workshop: the Orrery's clock door, the wound key ----
    {
        through("Automaton Workshop Door");
        CHECK(room_of(g_pl) == E("Room: Automaton Workshop"));
        ticks(2);
        CHECK(room_open("automaton-workshop"));
        // returns-model (H): the latch is particular until the card under the bell is read
        use(E("The Returns Model"));
        CHECK(!flag("returns-model-open"));
        read_book(item_named("the-returns-model-card"));
        use(E("The Returns Model"));
        ticks(2);
        CHECK(solved("automaton-workshop.returns-model") && active(E("Flett's Line (the model)")));
        // impossible-hour (S): every clock at the thirteenth hour
        for (int k = 1; k <= 5; ++k) {
            char nm[40];
            std::snprintf(nm, sizeof(nm), "Wall Clock %d Hour", k);
            if (k == 5) CHECK(!solved("automaton-workshop.impossible-hour"));
            turn_to(nm, 12);
        }
        ticks(2);
        CHECK(solved("automaton-workshop.impossible-hour") && active(E("Pencil on the Clock Wall")));
        CHECK_EQ(shelve_room("automaton-workshop"), 0);
        ticks(2);
        CHECK_EQ(room_pct("automaton-workshop"), 100);
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(65, "18. the Chapel of Rites: the Hearth Hall's alcove door (renown 7)") {
    // ---- 18. the Chapel of Rites: the Hearth Hall's alcove door (renown 7) ----
    {
        through("Chapel of Rites Door");
        CHECK(room_of(g_pl) == E("Room: Chapel of Rites"));
        ticks(2);
        CHECK(flag("chapel-open") && room_open("chapel-of-rites"));
        // shrine (E): the offerings in the plaque's order: the tuning fork
        CHECK(!active(item_named("chapel-of-rites.tuning-fork")));
        const char* const OFF[][2] = { { "chapel-of-rites.water", "Offering: Water" }, { "chapel-of-rites.salt", "Offering: Salt" },
                                       { "chapel-of-rites.blank-page", "Offering: Blank Page" }, { "chapel-of-rites.wick", "Offering: Lit Wick" },
                                       { "chapel-of-rites.closed-book", "Offering: Closed Book" } };
        for (const auto& o : OFF) { fetch(item_named(o[0])); place(E(o[1])); }
        ticks(2);
        CHECK(solved("chapel-of-rites.shrine") && flag("tuning-fork"));
        CHECK(active(item_named("chapel-of-rites.tuning-fork")) && L(E("Shrine Lamp"))->lit);
        // rite-for-the-missing (H): the bookmarked rite read, the bookmark on the empty plinth
        fetch(item_named("chapel-of-rites.flett-bookmark"));
        place(E("Cenotaph Plinth"));
        ticks(2);
        CHECK(!solved("chapel-of-rites.rite-for-the-missing"));
        read_book(item_named("rites-for-the-not-found"));
        ticks(2);
        CHECK(solved("chapel-of-rites.rite-for-the-missing") && active(E("Cenotaph Inscription")));
        // candles (S): the eleven of the registers; the next of the long row lights green by itself
        for (int k = 1; k <= 11; ++k) {
            char nm[40];
            std::snprintf(nm, sizeof(nm), "Memorial Candle %d", k);
            if (k == 11) CHECK(!solved("chapel-of-rites.candles"));
            kindle(E(nm));
        }
        ticks(2);
        CHECK(solved("chapel-of-rites.candles") && L(E("The Next Candle"))->lit);
        CHECK_EQ(shelve_room("chapel-of-rites"), 0);
        ticks(2);
        CHECK_EQ(room_pct("chapel-of-rites"), 100);
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(66, "19. the Music Room: the tuning fork opens the bell door") {
    // ---- 19. the Music Room: the tuning fork opens the bell door ----
    {
        through("Music Room Door (bell)");
        CHECK(room_of(g_pl) == E("Room: Music Room"));
        ticks(2);
        CHECK(room_open("music-room"));
        // drowned-peal (E): ropes first; then Grandmother, Ebb, Morrow, Small, Grandmother
        use(E("Grandmother"));
        CHECK(library()->rung_n == 0);                        // knotted: it does not ring
        use(E("The Bell Ropes"));
        CHECK(flag("ropes-untied"));
        use(E("Small")); use(E("Grandmother")); use(E("Ebb")); use(E("Morrow"));   // a wrong start, then the peal
        CHECK(!solved("music-room.drowned-peal"));
        use(E("Small")); use(E("Grandmother"));
        ticks(2);
        CHECK(solved("music-room.drowned-peal"));
        CHECK(active(item_named("the-test-pressing")));
        // quiet-tune (H): the record whose run-out groove matches the sleeve, wound, the needle set
        fetch(item_named("music-room.record-b114"));
        place(E("Gramophone Turntable"));
        use(E("Gramophone Crank"));
        CHECK(!flag("quiet-tune"));
        fetch(item_named("music-room.record-b114"));
        game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(2);
        fetch(item_named("music-room.record-k3417"));
        place(E("Gramophone Turntable"));
        const i32 pamor = bal("pamor");
        use(E("Gramophone Crank"));
        ticks(2);
        CHECK(solved("music-room.quiet-tune") && bal("pamor") == pamor + 2);
        // key-rack (S): the seventh score in the dais drawer, by hand (writing 9e08284); seven scores under their signatures
        CHECK(active(item_named("music-room.score-fsharp")));
        const char* const KEYS[][2] = { { "c", "C" }, { "g", "G" }, { "d", "D" }, { "a", "A" }, { "e", "E" }, { "b", "B" }, { "fsharp", "F Sharp" } };
        for (const auto& k : KEYS) {
            char id[40], clip[40];
            std::snprintf(id, sizeof(id), "music-room.score-%s", k[0]);
            std::snprintf(clip, sizeof(clip), "Rack Clip: %s", k[1]);
            fetch(item_named(id));
            place(E(clip));
        }
        ticks(2);
        CHECK(solved("music-room.key-rack") && flag("room-hums"));
        CHECK_EQ(shelve_room("music-room"), 0);
        ticks(2);
        CHECK_EQ(room_pct("music-room"), 100);
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(67, "20. the Little Theatre: the green-room door (renown 8)") {
    // ---- 20. the Little Theatre: the green-room door (renown 8) ----
    {
        through("Little Theatre Door (green room)");
        CHECK(room_of(g_pl) == E("Room: Little Theatre"));
        ticks(2);
        CHECK(room_open("little-theatre"));
        // stage-the-wake (E): the props as the list says, the clock at a quarter past four
        const char* const PROPS[][2] = { { "little-theatre.delft", "Stage: Dresser" }, { "little-theatre.bread", "Stage: Table 1" },
                                         { "little-theatre.whiskey", "Stage: Table 2" }, { "little-theatre.port", "Stage: Table 3" } };
        for (const auto& pp : PROPS) { fetch(item_named(pp[0])); place(E(pp[1])); }
        CHECK(!solved("little-theatre.stage-the-wake"));
        const i32 pamor = bal("pamor");
        turn_to("Stage Clock", 4);
        ticks(2);
        CHECK(solved("little-theatre.stage-the-wake") && bal("pamor") == pamor + 2);
        // portraits (H): I to XI on their hooks; the Seventh's stays empty
        for (int k = 1; k <= 11; ++k) {
            if (k == 7) continue;
            char id[40], hook[40];
            std::snprintf(id, sizeof(id), "little-theatre.portrait-%d", k);
            std::snprintf(hook, sizeof(hook), "Portrait Hook %d", k);
            fetch(item_named(id));
            place(E(hook));
        }
        ticks(2);
        CHECK(solved("little-theatre.portraits") && active(E("The Eleventh Canvas (pencil)")));
        CHECK(find_object("Portrait Hook 7") < 0);
        // footlights (S): every float kindled: the lighthouse cloth flies in
        CHECK(!active(E("The Lighthouse Cloth")));
        for (int k = 1; k <= 9; ++k) {
            char nm[16];
            std::snprintf(nm, sizeof(nm), "Float %d", k);
            kindle(E(nm));
        }
        ticks(2);
        CHECK(solved("little-theatre.footlights") && active(E("The Lighthouse Cloth")));
        CHECK_EQ(shelve_room("little-theatre"), 0);
        ticks(2);
        CHECK_EQ(room_pct("little-theatre"), 100);
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(68, "21. the Catalogue Hall: the Vestibule's gallery north door (renown...") {
    // ---- 21. the Catalogue Hall: the Vestibule's gallery north door (renown 9, Act II half restored) ----
    {
        through("Gallery North Door");
        CHECK(room_of(g_pl) == E("Room: Catalogue Hall"));
        ticks(2);
        CHECK(flag("catalogue-open") && room_open("catalogue-hall"));
        // reassemble (E): the four volumes on the lectern in order: the Quarters' key
        for (int k = 1; k <= 4; ++k) {
            char id[40], at[40];
            std::snprintf(id, sizeof(id), "the-complete-catalogue-%d", k);
            std::snprintf(at, sizeof(at), "Lectern: Volume %d", k);
            fetch(item_named(id));
            place(E(at));
        }
        ticks(2);
        CHECK(solved("catalogue-hall.reassemble") && flag("quarters-key"));
        // circle (H): four rolling cases back along their scrapes: the card, the stub, a pocket for the satchel
        const int bag = P(g_pl)->bag_slots;
        for (int k = 1; k <= 4; ++k) {
            char id[40], at[40];
            std::snprintf(id, sizeof(id), "catalogue-hall.case-%d", k);
            std::snprintf(at, sizeof(at), "Case Socket %d", k);
            fetch(item_named(id));
            place(E(at));
        }
        ticks(2);
        CHECK(solved("catalogue-hall.circle") && active(item_named("the-card-at-the-centre")) && active(E("Flett's Pencil Stub")));
        CHECK_EQ(P(g_pl)->bag_slots, bag);   // (rooms give no bag slots: the director, 2026-11-28)
        // both-names (S): the Catalogue mended (reassemble) and the hall at 75 % (2026-11-28: ~223 volumes; the director's gate range
        // 75-100); here the volumes go off the lectern into their case (0.90) and the hall is filled
        for (int k = 1; k <= 4; ++k) {
            char id[40];
            std::snprintf(id, sizeof(id), "the-complete-catalogue-%d", k);
            CHECK(shelve(id, true));
        }
        CHECK_EQ(shelve_room("catalogue-hall"), 0);
        ticks(3);
        CHECK_EQ(room_pct("catalogue-hall"), 100);
        CHECK(solved("catalogue-hall.both-names") && active(E("Both Names (green)")));
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(69, "22. the Keepers' Study: the small door, the lectern's key") {
    // ---- 22. the Keepers' Study: the small door, the lectern's key ----
    {
        through("Keepers' Study Door (small)");
        CHECK(room_of(g_pl) == E("Room: Keepers' Study"));
        ticks(2);
        CHECK(room_open("keepers-quarters"));
        // sea-chest (E): SELVAR on the six dials
        CHECK(!active(item_named("the-letter-drafts")));
        for (int k = 0; k < 6; ++k) {
            char nm[24];
            std::snprintf(nm, sizeof(nm), "Chest Dial %d", k + 1);
            turn_to(nm, "SELVAR"[k] - 'A');
        }
        ticks(2);
        if (!solved("keepers-quarters.sea-chest")) {          // (round 22: it did not open; say why)
            std::printf("  (sea-chest: held %d, fit %d, stack %d %d, faces", P(g_pl)->held, int(P(g_pl)->fit), int(P(g_pl)->stack_items[0]), int(P(g_pl)->stack_items[1]));
            for (int k = 0; k < 6; ++k) {
                char nm[24];
                std::snprintf(nm, sizeof(nm), "Chest Dial %d", k + 1);
                const int w = find_object(nm);
                std::printf(" %d/%d", w >= 0 && U(w) ? int(U(w)->face) : -9, int("SELVAR"[k] - 'A'));
            }
            std::printf(", last message: %s)\n", message_text(0, nullptr));
        }
        CHECK(solved("keepers-quarters.sea-chest") && active(item_named("the-letter-drafts")) && active(item_named("flett-reckonings")));
        // oilskin (H): from the Vestibule's stand to its own peg: the lamp-room key; it opens the desk
        const int oil = item_named("vestibule.oilskin");
        fetch(oil);
        place(E("Oilskin Peg (quarters)"));
        ticks(2);
        CHECK(solved("keepers-quarters.oilskin") && active(item_named("keepers-quarters.lamp-room-key")));
        CHECK(!flag("desk-open"));
        fetch(item_named("keepers-quarters.lamp-room-key"));
        place(E("Flett's Desk Lock"));
        ticks(2);
        CHECK(flag("desk-open") && active(item_named("the-last-leaf")));
        // kettle (S): the rooms as the note for the relief says: the kettle boils
        fetch(item_named("keepers-quarters.kettle")); place(E("On the Range"));
        fetch(item_named("keepers-quarters.chair")); place(E("Chair by the Window"));
        CHECK(!solved("keepers-quarters.kettle"));
        kindle(E("Sill Lamp"));
        ticks(2);
        CHECK(solved("keepers-quarters.kettle") && active(E("Lamp lit (on the glass)")));
        CHECK_EQ(shelve_room("keepers-quarters"), 0);
        ticks(2);
        CHECK_EQ(room_pct("keepers-quarters"), 100);
        CHECK_EQ(room_pct("vestibule"), 100);                       // (the oilskin's home is here, the hook keeps the porter's coat)
    }
    for (const char* r : ACT3B_ROOMS) CHECK_EQ(room_pct(r), 100);

    // ====================================================================== ROOMS 23-27 (Act IV: the Cellar Archive, the Tablet Vault, the Closed Stacks)
    {
        int total = 0, homed = 0;
        for (const char* r : ACT4_ROOMS)
            for (int b : books_of(r)) {
                ++total;
                if (I(b)->mode == IM_SLOTTED || shelf_home_slot(b) >= 0 || home_of(b) >= 0) ++homed;   // the one pass first (home_of per book: ~0.2 s, 1100 s for rooms 17-22)
                else std::printf("  (no home slot takes %s)\n", catalog().items[I(b)->cat].id);
            }
        std::printf("rooms 23-27: %d books\n", total);
        CHECK(total >= 45);                                     // (the four anteroom cards cut, the iron-door plate in)
        CHECK_EQ(homed, total);
        // a Severed book is shelved only in its own Closed Stack (rule 1: never the graybox's test vault)
        CHECK(room_of(home_of(item_named("the-salt-edict"))) == E("Room: Ash Stack"));
        CHECK(room_of(home_of(item_named("the-survey-folio"), true)) == E("Room: Lead Stack"));
        CHECK(room_of(home_of(item_named("loop-diary-of-a-june-snow"))) == E("Room: Loop Stack"));
        // Flett's letter lies among the Pyre's books and is shelved in the Chronicle Stacks
        CHECK(room_of(item_named("the-letter-that-came-back")) == E("Room: Ash Stack"));
        CHECK(room_of(home_of(item_named("the-letter-that-came-back"))) == E("Room: Chronicle Stacks"));
    }
    grant("renown", 14); grant("teja", 120);
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(70, "23. the Cellar Archive: the Undercroft stair (the satchel), the flo...") {
    // ---- 23. the Cellar Archive: the Undercroft stair (the satchel), the flooded aisle, chest 117, the high window ----
    {
        { const int st = E("Undercroft Stair");                   // down the stairwell to its door (3 m below the floor)
          go_to(st); put_player3(X(g_pl, 0), -3.0f, X(g_pl, 2)); game::world_cmd_game(OP_GRAB, g_pl, st, 0, 0, 0); ticks(2); }
        CHECK(room_of(g_pl) == E("Room: Cellar Archive"));
        ticks(2);
        CHECK(room_open("cellar-archive"));
        // ...and with it the trapdoor in the Bindery floor (it opens with the Undercroft, not before)
        CHECK(!active(E("Undercroft Trapdoor")) && active(E("Undercroft Trapdoor (open)")));
        through("Vault Arch");                                       // past the flooded aisle: not yet
        CHECK(room_of(g_pl) == E("Room: Cellar Archive") && !flag("tablets-open"));
        // flooded-aisle (E): the pump in the housing, a can of water to prime it, the handle
        use(E("Pump Handle"));
        CHECK(!flag("pump-worked"));
        fetch(item_named("automaton-workshop.hand-pump"));
        place(E("Pump Housing"));
        const int can = item_named("cellar-archive.water-can");
        fetch(can); place(E("The Flood's Edge")); ticks(2);
        CHECK(solved("cellar-archive.can-filled"));
        fetch(can); place(E("Prime Cup")); ticks(1);
        use(E("Pump Handle"));
        ticks(2);
        CHECK(solved("cellar-archive.flooded-aisle") && flag("aisle-pumped") && !active(E("Flood Water")));
        // chest-117 (H): the crowbar to the nailed lid
        CHECK(!active(E("A Child\xE2\x80\x99s Notebook")));
        fetch(item_named("cellar-archive.crowbar"));
        place(E("Chest 117 Lid")); ticks(2);
        CHECK(solved("cellar-archive.chest-117") && active(E("A Child\xE2\x80\x99s Notebook")) && active(E("A Note in Chest 117")));
        // high-window (S): Tull's loose chests stacked into a stair
        for (int k = 1; k <= 4; ++k) {
            char id[48], nm[32];
            std::snprintf(id, sizeof(id), "cellar-archive.tea-chest-%d", k);
            std::snprintf(nm, sizeof(nm), "Chest Stair %d", k);
            if (k == 4) CHECK(!solved("cellar-archive.high-window"));
            fetch(item_named(id)); place(E(nm));
        }
        ticks(2);
        CHECK(solved("cellar-archive.high-window") && active(E("Daylight (the high window)")));
        CHECK_EQ(shelve_room("cellar-archive"), 0);
        ticks(2);
        CHECK_EQ(room_pct("cellar-archive"), 100);
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(71, "24. the Tablet Vault: renown 10 past the drained aisle; the cords,...") {
    // ---- 24. the Tablet Vault: renown 10 past the drained aisle; the cords, the trays, the vault lamp ----
    {
        through("Vault Arch");
        CHECK(room_of(g_pl) == E("Room: Tablet Vault"));
        ticks(2);
        CHECK(room_open("tablet-vault"));
        static const char* const CORD[] = { "straw", "ochre", "rust", "green" };
        for (int k = 0; k < 4; ++k) {
            char id[40], nm[32];
            std::snprintf(id, sizeof(id), "tablet-vault.cord-%s", CORD[k]);
            std::snprintf(nm, sizeof(nm), "End Tray: Cord %d", k + 1);
            if (k == 3) CHECK(!solved("tablet-vault.cords"));
            fetch(item_named(id)); place(E(nm));
        }
        ticks(2);
        CHECK(solved("tablet-vault.cords"));
        kindle(E("Vault Lamp"));                                     // lit before the trays are full: nothing shows yet
        CHECK(L(E("Vault Lamp")) && L(E("Vault Lamp"))->lit && !solved("tablet-vault.lamp"));
        const i32 bag = P(g_pl)->bag_slots;
        CHECK_EQ(shelve_room("tablet-vault"), 0);                    // the longest note lies unseen in its niche
        ticks(3);
        CHECK_EQ(room_pct("tablet-vault"), 100);
        CHECK(solved("tablet-vault.trays") && flag("trays-filled"));
        CHECK_EQ(P(g_pl)->bag_slots, bag);                                 // (its bag reward cut: 2 teja instead, writing d3525626)
        CHECK(solved("tablet-vault.lamp") && active(E("The Longest Note")));
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(72, "25. the Ash Stack: Ward; Douse handles its books (design ruling, 2026-11-27:...") {
    // ---- 25. the Ash Stack: Ward; Douse handles its books (design ruling, 2026-11-27: no anterooms, no tongs); salt; the cool letter; the cooling ----
    {
        through("Vault Arch (cellar)");
        through("Iron Door: Ash");
        CHECK(room_of(g_pl) == E("Room: Cellar Archive"));          // its spell not known yet (design ruling: the Stacks open on them)
        learn("douse", 3);
        learn("ward", 3);
        through("Iron Door: Ash");
        CHECK(room_of(g_pl) == E("Room: Ash Stack"));
        ticks(2);
        CHECK(room_open("ash-stack"));
        {   // Novel's place (writing/novel.md): just inside the iron door, sitting, while the keeper is in the Stack
            const int cat = pet_entity(), spot = E("Novel's Place");
            const PetState* ps = state_of<PetState>(T.pet, cat);
            auto at_spot = [&]() { return std::hypot(X(cat, 0) - X(spot, 0), X(cat, 2) - X(spot, 2)) < 0.5f; };
            for (int k = 0; k < 600 && !(ps && ps->mode == PM_SIT && at_spot()); ++k) ticks(1);
            CHECK(ps && ps->mode == PM_SIT && at_spot() && room_of(cat) == E("Room: Ash Stack"));
        }
        const int edict = item_named("the-salt-edict");
        const int hz2 = game::world_sim_hz() * 2;
        // DOUSE COOLS A WORK FOR GOOD (2026-11-28: once per work, like Quell and Fasten): knowing Douse is not
        // enough; cast on the edict, it and every volume of its work are cool, and the keeper can hold it
        CHECK(!(I(edict)->flags & IF_DISPELLED));
        go_to(edict);
        grant("teja", 200);
        game::world_cmd_game(OP_CAST, g_pl, int(fact_hash("douse")), edict, 0, 0);
        ticks(2);
        CHECK(I(edict)->flags & IF_DISPELLED);
        fetch(edict);
        ticks(hz2);
        CHECK(P(g_pl)->held == edict);
        game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0);
        ticks(2);
        {   // the rest of the Stack's hot strays, each doused where it lies (its work cools with it)
            for (int b : books_of("ash-stack")) {
                const ItemState* it = I(b);
                if (it->cat < 0 || catalog().items[it->cat].forbidden != FB_HOT || (it->flags & IF_DISPELLED)) continue;
                go_to(b);
                game::world_cmd_game(OP_CAST, g_pl, int(fact_hash("douse")), b, 0, 0);
                ticks(1);
            }
            int warm = 0;
            for (int b : books_of("ash-stack")) {
                const ItemState* it = I(b);
                if (it->cat >= 0 && catalog().items[it->cat].forbidden == FB_HOT && !(it->flags & IF_DISPELLED)) ++warm;
            }
            CHECK_EQ(warm, 0);
        }
        // bank (E): a line of salt along each row of trench lips
        const int scoop = item_named("ash-stack.salt-scoop");
        fetch(scoop); place(E("Salt Line: South Trenches")); ticks(2);
        CHECK(solved("ash-stack.salt-south") && !solved("ash-stack.bank"));
        fetch(scoop); place(E("Salt Line: North Trenches")); ticks(2);
        CHECK(solved("ash-stack.bank") && flag("ash-banked"));
        // the-cool-letter (H): picked up by hand
        fetch(item_named("the-letter-that-came-back"));
        ticks(2);
        CHECK(solved("ash-stack.the-cool-letter"));
        CHECK(shelve("the-letter-that-came-back"));
        CHECK_EQ(shelve_room("ash-stack"), 0);
        ticks(2);
        CHECK_EQ(room_pct("ash-stack"), 100);
        CHECK(solved("ash-stack.cooling") && flag("ash-cooled"));
        CHECK(!active(E("Ash Glow")) && active(E("Ash Cool Light")));   // the red glow out, a plain light up
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(73, "26. the Lead Stack: the Counting House restored; the Release signed...") {
    // ---- 26. the Lead Stack: the Counting House restored; the Release signed; Levitate; the Margin's folio ----
    {
        through("Iron Door (ash stack)");
        through("Iron Door: Lead");
        CHECK(room_of(g_pl) == E("Room: Cellar Archive"));          // Levitate not known yet
        learn("levitate", 3);
        through("Iron Door: Lead");
        CHECK(room_of(g_pl) == E("Room: Lead Stack"));
        ticks(2);
        CHECK(room_open("lead-stack"));
        // the Index of Places is not lifted here: Levitate known (the iron door's price, the director's door graph) handles a Lead
        // stray once its Stack is found (the Closed Stacks ruling), and it must be READ where it lies (margin-folio)
        const int idx = item_named("the-index-of-places");
        use(E("Signature Line: Keeper of the Records"));
        CHECK(!flag("release-signed"));                              // the charter unread
        read_book(item_named("the-clerks-release"));
        use(E("Signature Line: Clerk"));
        CHECK(!flag("release-signed"));
        use(E("Signature Line: Keeper of the Records"));
        ticks(2);
        CHECK(solved("lead-stack.release") && flag("release-signed"));
        // margin-folio (H): the index read where it lies, then the last volume at its folio
        use(E("The Last Volume"));
        CHECK(!flag("margin-opened"));
        go_to(idx);
        game::world_cmd_game(OP_READ, g_pl, idx, 0, 0, 0); ticks(1);
        game::world_cmd_game(OP_READ, g_pl, idx, 0, 0, 0); ticks(1);
        use(E("The Last Volume"));
        ticks(2);
        if (!solved("lead-stack.margin-folio"))              // (round 22: it did not open; say why)
            std::printf("  (margin-folio: held %d, fit %d, stack %d, index read %d, last message: %s)\n", P(g_pl)->held, int(P(g_pl)->fit),
                        int(P(g_pl)->stack_items[0]), int((I(idx)->flags & IF_READ) != 0), message_text(0, nullptr));
        CHECK(solved("lead-stack.margin-folio") && active(E("The Survey: the Entry for the Margin, 1")));
        // level (S): every ledger lifted under Levitate onto its shelf, the Counting House's folio too
        int missing = 0, n_lead = 0, set_lead = 0;
        const int lead_idx = catalog().find_room("lead-stack");
        std::vector<int> lead_homes;
        shelf_home_slots_all(lead_homes, lead_idx);
        for (int b : books_of("lead-stack")) {
            const ItemState* it = I(b);
            if (it->mode == IM_SLOTTED && S(it->slot) && S(it->slot)->status == SLOT_CORRECT && S(it->slot)->room_idx == lead_idx) continue;
            // ONE IN 20 LIFTED AND WALKED (design ruling, 2026-12-10), Levitate cast for it; the rest set in their place
            if (++n_lead % 20 != 0 && set_at_home(b, lead_homes)) { if (++set_lead % 50 == 0) ticks(1); continue; }
            game::world_cmd_game(OP_CAST, g_pl, int(fact_hash("levitate")), -1, 0, 0);
            ticks(1);
            if (!shelve(catalog().items[it->cat].id, catalog().items[it->cat].has_call)) ++missing;   // a ledger to its shelf
        }
        std::printf("  (the Lead Stack: %d ledgers set, the rest lifted and walked)\n", set_lead);
        CHECK_EQ(missing, 0);
        ticks(3);
        CHECK_EQ(room_pct("lead-stack"), 100);
        CHECK(solved("lead-stack.level") && flag("floor-level"));
        CHECK(!active(E("Lead Floor (bowed)")) && active(E("Lead Floor (level)")));   // the floor lies level
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(74, "27. the Loop Stack: Fasten (no ribbon); the New Year's page; the ba...") {
    loop_stack_save();
    section_loop_stack();
    for (const char* r : ACT4_ROOMS) CHECK_EQ(room_pct(r), 100);

    // ====================================================================== ROOMS 28-31 (the Returns, the Lodestone Stack, Flett's shelves, the wing)
    {
        int total = 0, homed = 0;
        for (const char* r : ACT5_ROOMS)
            for (int b : books_of(r)) {
                ++total;
                if (I(b)->mode == IM_SLOTTED || shelf_home_slot(b) >= 0 || home_of(b) >= 0) ++homed;   // the one pass first (home_of per book: ~0.2 s, 1100 s for rooms 17-22)
                else std::printf("  (no home slot takes %s)\n", catalog().items[I(b)->cat].id);
            }
        std::printf("rooms 28-31: %d books\n", total);
        CHECK(total >= 70);
        CHECK_EQ(homed, total);
        CHECK(flag("three-stacks"));                              // the house's: the Ash, Lead and Loop Stacks restored
        CHECK(!room_open("own-timeline-wing") && !room_open("returns"));
    }
    // (lib5: library() at each use -- the section runner loads a checkpoint, and the pointer moves with it)
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(75, "29. the Lodestone Stack: the first Lodestone book at night; its doo...") {
    // ---- 29. the Lodestone Stack: the first Lodestone book at night; its door found by possession; Quell (the director's #17: no dead chain) ----
    {
        const int prom = item_named("a-promenade-in-twelve-directions");
        // (it may have come already, on a night since the three Stacks were restored: arriving is for good)
        int guard = 0;
        while (clock_now(clock_rules(), library()->clock_ticks).hour != 23 && guard++ < 200000) library()->clock_ticks += T10(10);
        ticks(2);
        CHECK(active(prom));                                      // come in at the Drop
        through("Vault Arch");
        CHECK(room_of(g_pl) == E("Room: Tablet Vault"));
        // QUELL OPENS IT (design ruling, 2026-11-27, option b): the Minority Report, which teaches Quell, lies by the filings wall
        const int report = item_named("the-commissioners-minority-report");
        CHECK(report >= 0 && room_of(report) == E("Room: Tablet Vault"));
        // THE FILINGS WALL READS AS A WALL (2026-12-08, the readability pass): the room's plain panelling
        // shows across the threshold; the frame and the leaves are the open state
        CHECK(E("Filings Wall Face") >= 0 && E("Filings Door") >= 0);
        CHECK(game::W_entities().active_self(E("Filings Wall Face")) && !game::W_entities().active_self(E("Filings Door")));
        through("The Filings Wall");
        CHECK(room_of(g_pl) == E("Room: Tablet Vault") && !flag("filings-door"));   // a wall, until Quell is known
        fetch(prom);
        CHECK(P(g_pl)->held == prom);
        through("The Filings Wall");                              // the stray in hand is a cue, not a key
        CHECK(!flag("filings-door"));
        if (library_pct_now() < 60) std::printf("  (the house at %d %%: the filings door wants 60)\n", library_pct_now());
        learn("quell", 3);
        through("The Filings Wall");                              // Quell known (and the house past 60 %): it opens
        CHECK(solved("lodestone-stack.filings-door") && flag("filings-door"));
        ticks(1);
        {   // the filings run aside: the door is there (the reveals' own state: the vault may be dormant behind the keeper)
            const RevealState* face = state_of<RevealState>(T.reveal, E("Filings Wall Face"));
            const RevealState* door = state_of<RevealState>(T.reveal, E("Filings Door"));
            CHECK(face && door && face->shown == 0 && door->shown == 1);
        }
        CHECK(room_of(g_pl) == E("Room: Lodestone Stack"));
        ticks(2);
        CHECK(room_open("lodestone-stack"));
        game::world_cmd_game(OP_PLACE, g_pl, -1, 0, 0, 0); ticks(1);
        // QUELL (the director's #17): cast on a possessed book in hand, its curse is gone until the ending; then it goes home quietly
        learn("quell", 3);
        grant("teja", 200);
        int missing = 0, n_lode = 0, set_lode = 0, quelled = 0;
        std::vector<int> lode_homes;
        shelf_home_slots_all(lode_homes, catalog().find_room("lodestone-stack"));
        for (int b : books_of("lodestone-stack")) {
            const ItemState* it = I(b);
            if (it->mode == IM_SLOTTED && S(it->slot) && S(it->slot)->status == SLOT_CORRECT) continue;
            // ONE IN 20 FETCHED, QUELLED AND WALKED (design ruling, 2026-12-10: the Quell cast keeps its walk); the rest, never carried,
            // set in their place (a curse acts on its carrier: a set book has none)
            if (++n_lode % 20 != 0 && set_at_home(b, lode_homes)) { if (++set_lode % 50 == 0) ticks(1); continue; }
            ++quelled;
            fetch(b);
            if (catalog().items[it->cat].curse >= 0) {
                game::world_cmd_game(OP_CAST, g_pl, int(fact_hash("quell")), b, 0, 0);
                ticks(1);
                CHECK(I(b)->flags & IF_DISPELLED);
            }
            if (!shelve(catalog().items[it->cat].id)) ++missing;
        }
        std::printf("  (the Lodestone Stack: %d set, %d fetched, Quelled and walked)\n", set_lode, quelled);
        CHECK(quelled >= 20);                                     // (the Quell casts still run: one book in 20 and more)
        CHECK_EQ(missing, 0);
        CHECK_EQ(P(g_pl)->possess_t, 0);                          // nothing has the keeper
        ticks(2);
        CHECK_EQ(room_pct("lodestone-stack"), 100);
        CHECK(solved("lodestone-stack.the-hum"));
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(76, "30. Flett's shelves: C-26 known; every copy at its year's mark; the...") {
    // ---- 30. Flett's shelves: C-26 known; every copy at its year's mark; the lamp ----
    {
        through("Keepers' Study Door (small)");
        read_book(item_named("the-last-leaf"));                   // C-26 (the portraits' catalogue and the rite for the missing carry it too)
        CHECK(flag("clue:C-26"));
        CHECK(shelve("the-last-leaf"));
        through("Flett's Shelves Door (study)");
        CHECK(room_of(g_pl) == E("Room: Flett's Shelves"));
        ticks(2);
        CHECK(room_open("flett-shelves"));
        kindle(E("The Lamp-Room Lamp"));                           // lit early: the lamp waits for the spiral
        CHECK(!solved("flett-shelves.the-lamp"));
        CHECK_EQ(shelve_room("flett-shelves"), 0);
        ticks(2);
        CHECK_EQ(room_pct("flett-shelves"), 100);
        CHECK(solved("flett-shelves.by-year") && solved("flett-shelves.the-lamp"));
        through("The Study Door (shelves)");
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(77, "28. the Returns: your register (C-29) in the door's slot; the endin...") {
    // ---- 28. the Returns: your register (C-29) in the door's slot; the endings, one a turn ----
    {
        const int reg = item_named("the-register-begun");
        CHECK(flag("clue:C-29") && active(reg));                  // the rite card read; it came in at the Drop
        through("Drop-Wall Door");
        CHECK(room_of(g_pl) == E("Room: Vestibule"));              // sealed since the night
        fetch(reg); place(E("returns.door-slot")); ticks(2);
        CHECK(solved("returns.register-lock") && flag("returns-open"));
        through("Drop-Wall Door");
        CHECK(room_of(g_pl) == E("Room: The Returns"));
        ticks(2);
        CHECK(room_open("returns"));
        use(E("The Slot"));                                        // the flap won't give
        CHECK(!flag("ending-reached"));
        use(E("The Ledger: Your Last Page"));
        CHECK(!flag("laid-last-page"));                            // the ledger is face down on the boards
        read_book(item_named("the-ledger-of-returns"));
        CHECK(shelve("the-ledger-of-returns"));
        CHECK(!active(E("The Ledger: Your Whole Book")));          // Turn together: every musing and every room first
        use(E("The Ledger: Your Last Page"));
        ticks(2);
        CHECK(solved("returns.write-back") && flag("wrote-back") && flag("ending-reached"));
        CHECK(library()->ending == i32(fact_hash("write-back")) && library()->run_end == 0);   // tried: the run ends when the wheel turns
        // THE ENDINGS ARE NOT EXCLUSIVE (design ruling, 2026-11-27, writing #15): the ribboned rite at the slot's lip holds the wheel
        const int rite = item_named("the-return-rite");
        fetch(rite); place(E("The Slot's Lip")); ticks(2);
        CHECK(solved("returns.hold-the-wheel") && library()->ending == i32(fact_hash("hold-the-wheel")));
        CHECK(active(E("Oh. There you are. (pencil)")) && active(E("The Clean Cup, Poured")));
        use(E("The Ledger: Your Last Page"));                      // the last page laid again: write back is the last tried
        ticks(2);
        CHECK(library()->ending == i32(fact_hash("write-back")));
        fetch(rite); ticks(2);                                     // the lip empty, and the rite set there afresh: tried again
        place(E("The Slot's Lip")); ticks(2);
        CHECK(library()->ending == i32(fact_hash("hold-the-wheel")));
        use(E("The Ledger: Your Last Page"));
        ticks(2);
        CHECK(library()->ending == i32(fact_hash("write-back")) && library()->run_end == 0);
        CHECK(shelve("the-return-rite", true));                    // the rite home to its shelf in the Loop Stack
        CHECK_EQ(room_pct("loop-stack"), 100);
        // the room's home places: the chair facing the slot, the tray, the cards
        fetch(item_named("returns.chair-item")); place(E("Chair Facing the Slot"));
        static const char* const TRAY[] = { "teapot", "mug", "cup" };
        static const char* const TRAYS[] = { "Tray: Teapot", "Tray: Mug", "Tray: Cup" };
        for (int k = 0; k < 3; ++k) {
            char id[32];
            std::snprintf(id, sizeof(id), "returns.%s", TRAY[k]);
            fetch(item_named(id)); place(E(TRAYS[k]));
        }
        CHECK_EQ(shelve_room("returns"), 0);
        ticks(2);
        CHECK_EQ(room_pct("returns"), 100);
        through("The Only Door");
    }
    }   // (SECTION_BLOCK)
    SECTION_BLOCK(78, "31. your timeline's wing: the outer doors open after the ending; it...") {
    // ---- 31. your timeline's wing: the outer doors open after the ending; its last shelf completes the library ----
    {
        CHECK(!solved("house.turning"));
        through("Outer Doors");
        CHECK(room_of(g_pl) == E("Room: Your Timeline's Wing"));
        ticks(2);
        CHECK(room_open("own-timeline-wing"));
        CHECK_EQ(shelve_room("own-timeline-wing"), 0);
        ticks(3);
        CHECK_EQ(room_pct("own-timeline-wing"), 100);
        for (const char* r : ACT5_ROOMS) CHECK_EQ(room_pct(r), 100);
        {
            const Catalog& cat = catalog();
            for (int i = 0; i < cat.room_count; ++i)
                if (!cat.rooms[i].test && !cat.rooms[i].bonus && room_pct(cat.rooms[i].id) < 100)
                    std::printf("  (library: %s at %d %%)\n", cat.rooms[i].id, room_pct(cat.rooms[i].id));
        }
        // THE WHEEL WAITS (design ruling, 2026-12-02; the bot's run: returns.offer-turn-together needs every room restored, and the
        // last shelf used to end the run there, so Turn together could never land): the house complete ends nothing
        CHECK(solved("house.turning") && library()->wheel_ready == 1 && flag("wheel-ready"));
        CHECK(library()->turning == 0 && library()->run_end == 0);
        CHECK(!solved("returns.last-beat") && !active(E("It came. (pencil, beside your page)")));
        // ...and the keeper commits: the last page laid once more, the run ends on it and the wheel turns
        use(E("The Ledger: Your Last Page"));
        ticks(2);
        CHECK(library()->turning == 1 && flag("wheel-turned"));
        ending_log("the keeper lays the last page with the house complete (use: The Ledger: Your Last Page) -- committed");
        CHECK(library()->run_end > 0 && library()->ending == i32(fact_hash("write-back")));
        CHECK(solved("returns.last-beat") && active(E("It came. (pencil, beside your page)")));
    }

    }   // (SECTION_BLOCK)
    SECTION_BLOCK(79, "portal door classes (design ruling, 2026-11-26): oak, hidden, iron, curtain,...") {
    // ---- portal door classes (design ruling, 2026-11-26): oak, hidden, iron, curtain, trapdoor; colour only into a single-stratum wing ----
    {
        int curtains = 0, traps = 0, hidden = 0, oak = 0, coloured = 0;
        auto& comps = game::W_comps();
        for (u32 i = 0, n = comps.instance_count(u32(T.door)); i < n; ++i) {
            const auto* d = static_cast<const DoorState*>(comps.instance_state(u32(T.door), i));
            const char* id = game::W_table().get_str(u32(d->door));
            const char* c = door_class(d);
            if (!std::strcmp(id, "dream-memory")) { CHECK(!std::strcmp(c, "curtain")); ++curtains; }
            if (std::strchr(id, '.')) { CHECK(!std::strcmp(c, "trapdoor")); ++traps; }
            if (!std::strcmp(id, "longstair-dream") && d->end > 500) { CHECK(!std::strcmp(c, "curtain")); ++hidden; }
            if (!std::strcmp(id, "vestibule-reading")) { CHECK(!std::strcmp(c, "oak")); ++oak; }
            if (d->stratum) { ++coloured; CHECK_EQ(int(d->stratum / 1000), 4); }    // only the Closed Stacks are a single stratum
        }
        CHECK(curtains == 2 && hidden == 1 && oak == 2 && traps >= 8);   // art's door_class on its portals wins
        // the cellar's three iron doors, the four Stacks' own doors and the filings wall (art tints both sides)
        CHECK_EQ(coloured, 8);
    }

    }   // (SECTION_BLOCK)
    snapshot_save_to("turning", turning_snap_path());
    return slice_from_turning();
}

// OLD SAVES LOAD (design ruling, 2026-12-11: "Saves are not backwards compatible (this needs fixing moving forward)"; the
// proof): every fixture under tests/fixtures/saves -- world saves written by earlier builds, each with a note of the build
// -- laid over this build's house as the game's own quick load lays one: the scene built fresh, the bytes applied, then
// save_after_load (the save's version's migrations, the reconciliation). Each must load; come back at version
// MM_SAVE_VERSION; give back the keeper, and the book in their hand held by them; leave no slot and no book disagreeing
// about which holds which; every room's restoration in 0..100; and play on for 300 ticks with all of that still so
// FLETT'S GALLERY CASES STOOD 0.2 M FURTHER IN (#198, the 1.2 m way, 2026-12-19): a save from before has the books shelved in them
// where their slots were. Books seated on the galleries are put back 0.2 m toward the well, as such a save has them, and the load's
// repair (save_after_load: reseat_shelved) must stand each on its slot again, as the old saves' "astray" check asks of every book
static void flett_gallery_reseat() {
    auto& comps = game::W_comps();
    const int fr = catalog().find_room("flett-shelves");
    std::vector<int> slots;
    double cx = 0, cz = 0;
    for (u32 i = 0, n = T.slot >= 0 ? comps.instance_count(u32(T.slot)) : 0; i < n; ++i) {
        const int s = comps.instance_entity(u32(T.slot), i);
        const Vec3fp p = world_pos(s);
        if (room_idx_at(p) != fr || fp_milli(p.y) < 2900) continue;
        slots.push_back(s);
        cx += fp_milli(p.x); cz += fp_milli(p.z);
    }
    CHECK(slots.size() > 100);
    if (slots.empty()) return;
    cx /= double(slots.size()); cz /= double(slots.size());          // the ring's centre: the galleries' slots stand round it
    std::vector<std::pair<int, int>> seated;                         // (book, slot)
    size_t k = 0;
    for (int b : books_of("flett-shelves")) {
        if (seated.size() >= 12) break;
        if (I(b)->mode == IM_SLOTTED) continue;
        for (; k < slots.size(); k += 37) {                          // (spread round the three rings)
            const auto* ss = state_of<SlotState>(T.slot, slots[k]);
            if (!ss || ss->occupant >= 0) continue;
            place_in_slot_now(g_pl, b, slots[k]);
            if (I(b)->mode == IM_SLOTTED && I(b)->slot == slots[k]) { seated.push_back({ b, slots[k] }); k += 37; }
            break;
        }
        if (k >= slots.size()) k = (k % 37) + 1;
    }
    CHECK(seated.size() >= 6);
    ticks(2);                                                        // (a place is where it stands only after a tick)
    for (auto [b, s] : seated) {                                     // back where a save from before has it: 0.2 m nearer the well
        const bliss::Transform w = game::W_entities().world(b);
        const double dx = fp_milli(w.pos.x) - cx, dz = fp_milli(w.pos.z) - cz, r = std::sqrt(dx * dx + dz * dz);
        const Vec3fp to{ w.pos.x - milli_fp(i32(200.0 * dx / r)), w.pos.y, w.pos.z - milli_fp(i32(200.0 * dz / r)) };
        if (in_world(b)) physics().teleport(b, to, w.rot); else game::W_entities().local(b).pos = to;
    }
    ticks(1);
    const SaveLoadReport rep = save_after_load(MM_SAVE_VERSION);
    ticks(2);
    int home = 0;
    for (auto [b, s] : seated) {
        const Vec3fp d = world_pos(b) - world_pos(s);
        const i64 mx = fp_milli(d.x), my = fp_milli(d.y), mz = fp_milli(d.z);
        const bool at = I(b)->mode == IM_SLOTTED && I(b)->slot == s && mx * mx + my * my + mz * mz <= 30 * 30;
        home += at;
        if (!at) std::printf("  (flett: %s %lld mm from its slot %s)\n", object_name(b), (long long)std::sqrt(double(mx * mx + my * my + mz * mz)), object_name(s));
    }
    std::printf("flett's gallery cases moved since the save: %d of %zu books seated 0.2 m in from their slots stand on them again (%d re-seated)\n",
                home, seated.size(), rep.reseated);
    CHECK_EQ(home, int(seated.size()));
}

// A SAVE MADE IN A FAR ROOM, LOADED (the room is its own group: a dormant region's MMRoom gets no on_start, so the library's tick starts
// it, rooms_start_unstarted): the keeper stood in Reaction Mass, every other room asleep, saved, loaded fresh -- after one tick every
// room is started (its room_idx) and the keeper is still in Reaction Mass
static void rooms_started_far() {
    CHECK(load_scene());
    g_pl = E("Librarian");
    const int rm = E("Room: Reaction Mass");
    CHECK(rm >= 0);
    if (rm < 0) return;
    put_player(X(rm, 0), X(rm, 2));
    ticks(20);
    CHECK_EQ(room_of(g_pl), rm);
    const int len = game::world_serialize();
    CHECK(len > 0);
    std::vector<unsigned char> blob(game::world_serialized(), game::world_serialized() + (len > 0 ? len : 0));
    CHECK(load_scene() && bliss_deserialize_now(blob.data(), int(blob.size())) != 0);
    g_pl = E("Librarian");
    save_after_load(1);
    ticks(1);
    auto& comps = game::W_comps();
    int unstarted = 0, rooms = 0;
    for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i) {
        ++rooms;
        if (static_cast<const RoomState*>(comps.instance_state(u32(T.room), i))->room_idx < 0) ++unstarted;
    }
    std::printf("a save made in Reaction Mass, loaded: %d rooms, %d not started; the keeper in %s\n", rooms, unstarted,
                room_of(g_pl) >= 0 ? object_name(room_of(g_pl)) : "-");
    CHECK(rooms > 30);
    CHECK_EQ(unstarted, 0);
    CHECK_EQ(room_of(g_pl), E("Room: Reaction Mass"));
}

// EVERY SLOT A SAVE ID OF ITS OWN, AND EVERY SHELF SLOT A RUN (2026-12-20: live v0.1.22's Reaction Mass had 953 slots rule
// "id:<volume>", run "", order 0 -- Mark Shelf found no shelf, the row being the run). A slot is saved as "slot:<run>#<order>", else
// "slot:<rule>" (mm_save_compat.cpp mm_uid_key), under its parent's id: two siblings of one key fall back, both, to the path of names
// (world_serial.inc uid_children): stable while their names differ (Toppled Case 1..6), a count among same-named ones if not, which a
// re-laid case moves -- so no two slots under one parent share both a key and a name. A "shelf:" slot homes
// along its run, so has one; an "id:" slot on a case is in a shelf row (a run: Shelf IDs, the director 2026-12-21 -- Mark, the outline and
// reading along work on it) unless it is a puzzle's place (row_puzzle): one that is neither fails.
// On the scene as authored, before any load
// SHELF IDS AT WORK (the director, 2026-12-21): a Flett row's places are in a row (Mark Shelf, outline), the Register Case's are not (its order
// is the puzzle); two of a Flett row's books, set in their places side by side, read along to each other; each is put right there
static void shelf_id_rows() {
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(5);
    auto& comps = game::W_comps();
    int flett = 0, reg = -1, a = -1, b = -1;
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.slot), i);
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        const char* run = game::W_table().get_str(u32(s->run));
        if (run && !std::strcmp(run, "flett-shelves.1")) {           // (its first two places by order)
            ++flett;
            if (a < 0 || s->order < S(a)->order) { b = a; a = e; }
            else if (b < 0 || s->order < S(b)->order) b = e;
        }
        if (run && !std::strcmp(run, "vestibule.registers") && reg < 0) reg = e;
    }
    std::printf("shelf ids: flett-shelves.1 has %d places (#0 %d, #1 %d); the Register Case's first %d\n", flett, a, b, reg);
    CHECK(flett > 10 && a >= 0 && b >= 0 && reg >= 0);
    if (a < 0 || b < 0 || reg < 0) return;
    CHECK(slot_in_row(a) && slot_in_row(b));
    // A PUZZLE'S ROW OF BOOKS IS A ROW (the director, 2026-12-24): the Register Case is marked, glows and is outlined like any other;
    // only a puzzle fixture holding things that are not books is passed by (row_puzzle). Every run of named places, listed
    CHECK(slot_in_row(reg));
    CHECK(row_frame_kind(reg) >= 0);
    {
        struct Run { int places = 0, books = 0, puzzle = 0; };
        std::map<std::string, Run> runs;
        for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
            const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
            const char* run = game::W_table().get_str(u32(s->run));
            const char* rule = game::W_table().get_str(u32(s->rule));
            if (!run || !*run || !rule || std::strncmp(rule, "id:", 3) || !std::strncmp(run, "flett-shelves.", 14)) continue;
            Run& r = runs[run];
            ++r.places;
            const int it = item_named(rule + 3);
            const ItemState* is = it >= 0 ? state_of<ItemState>(T.item, it) : nullptr;
            const bool book = is && is->cat >= 0 && catalog().items[is->cat].is_book;
            r.books += book;
            r.puzzle += s->row_puzzle >= 500;
            CHECK(book == (s->row_puzzle < 500));                      // (books: a row; anything else: passed by)
        }
        for (const auto& [run, r] : runs)
            std::printf("  run %s: %d places, %d books, %d puzzle-only -> Mark Shelf %s\n", run.c_str(), r.places, r.books, r.puzzle,
                        r.puzzle ? "passes it by" : "marks it");
    }
    {   // Mark Shelf on the Register Case: cast, marked; the shelf's glow is the mark's
        learn("mark", 3);
        go_to(reg);
        ticks(1);
        CHECK_EQ(mark_next(P(g_pl), reg), int(MARK_SHELF));
        CHECK(std::strstr(mark_offer_at(P(g_pl), reg), "mark this shelf"));   // (the hover offers it, as on any shelf)
        std::printf("  the Register Slot's hover offers:%s\n", mark_offer_at(P(g_pl), reg));
        game::world_cmd_game(OP_CAST, g_pl, int(fact_hash("mark")), reg, 0, 0);
        ticks(2);
        CHECK(P(g_pl)->mark_slot >= 0 && same_shelf_row(P(g_pl)->mark_slot, reg));
        CHECK_EQ(int(P(g_pl)->mark_what), int(MARK_SHELF));
        P(g_pl)->mark_slot = -1;
        P(g_pl)->mark_what = MARK_OLD;
        // the Counting House's lead, a book first on its row in no run of its own: aimed at, its shelf is marked as anywhere on it
        const int lead = E("The Earliest Place");
        CHECK(lead >= 0 && !slot_in_row(lead));
        if (lead >= 0) {
            go_to(lead);
            ticks(1);
            CHECK(std::strstr(mark_offer_at(P(g_pl), lead), "mark this shelf"));
            std::printf("  the Earliest Place's hover offers:%s\n", mark_offer_at(P(g_pl), lead));
            game::world_cmd_game(OP_CAST, g_pl, int(fact_hash("mark")), lead, 0, 0);
            ticks(2);
            CHECK(P(g_pl)->mark_slot >= 0 && same_shelf_row(P(g_pl)->mark_slot, lead) && slot_in_row(P(g_pl)->mark_slot));
            CHECK_EQ(int(P(g_pl)->mark_what), int(MARK_SHELF));
            std::printf("  Mark Shelf on the Counting House's lead: its shelf marked (%d)\n", P(g_pl)->mark_slot);
            P(g_pl)->mark_slot = -1;
            P(g_pl)->mark_what = MARK_OLD;
        }
    }
    // the books the two places name, set there
    const auto book_of = [&](int slot) {
        const char* rule = game::W_table().get_str(u32(S(slot)->rule));
        return rule && !std::strncmp(rule, "id:", 3) ? item_named(rule + 3) : -1;
    };
    const int ba = book_of(a), bb = book_of(b);
    CHECK(ba >= 0 && bb >= 0);
    if (ba < 0 || bb < 0) return;
    CHECK_EQ(shelf_home_slot(ba), a);
    go_to(a);
    CHECK(hands_shelve(g_pl, ba, a) && hands_shelve(g_pl, bb, b));
    ticks(3);
    CHECK(S(a)->status == SLOT_CORRECT && S(b)->status == SLOT_CORRECT);
    const int dir = shelf_row_step(ba, 1) == bb ? 1 : -1;
    CHECK_EQ(shelf_row_step(ba, dir), bb);
    CHECK_EQ(shelf_row_step(bb, -dir), ba);
    {
        std::vector<int> regs;
        for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n && regs.size() < 2; ++i) {
            const int e = comps.instance_entity(u32(T.slot), i);
            if (e != reg && !same_shelf_row(e, reg)) continue;
            if (const int b = book_of(e); b >= 0 && hands_shelve(g_pl, b, e)) regs.push_back(b);
        }
        ticks(2);
        CHECK(regs.size() == 2);
        if (regs.size() == 2) CHECK(shelf_row_step(regs[0], 1) == regs[1] || shelf_row_step(regs[0], -1) == regs[1]);
    }
    std::printf("shelf ids: %s and %s put right in flett-shelves.1#0 and #1, read along to each other\n", catalog().items[I(ba)->cat].id, catalog().items[I(bb)->cat].id);
    {   // EVERY FLETT BOOK HOME, NONE OUT OF ORDER (the #306 gate: 30 books in their own places read "out of order", the room at 97 %):
        // a row of named places is in order when each book is in its own place, whatever the call numbers say
        const int missing = shelve_room("flett-shelves");
        ticks(5);
        int mis = 0, flett_slots = 0;
        for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
            const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
            const char* run = game::W_table().get_str(u32(s->run));
            if (!run || std::strncmp(run, "flett-shelves.", 14)) continue;
            ++flett_slots;
            mis += s->status == SLOT_MISORDERED;
        }
        std::printf("  flett shelved whole: %d missing, %d of %d places out of order, the room at %d %%\n", missing, mis, flett_slots, room_pct("flett-shelves"));
        CHECK_EQ(missing, 0);
        CHECK_EQ(mis, 0);                                      // (the room's 100 % takes its puzzles too: section 30 checks that)
    }
}
static void house_slot_ids() {
    auto& comps = game::W_comps();
    static int f_mesh = -2;
    if (f_mesh == -2 && T.mesh >= 0) {
        f_mesh = -1;
        const bliss::ComponentTypeDef& td = comps.type(u32(T.mesh));
        for (u32 i = 0; i < td.field_count; ++i) if (td.fields[i].name && !std::strcmp(td.fields[i].name, "mesh")) f_mesh = int(i);
    }
    const auto mesh_of = [&](int e) -> const char* {
        if (T.mesh < 0 || f_mesh < 0 || e < 0 || !comps.has(u32(T.mesh), e)) return "";
        const char* m = game::W_table().get_str(u32(comps.get_field(u32(T.mesh), e, u32(f_mesh))));
        return m ? m : "";
    };
    std::unordered_map<std::string, int> seen;
    std::map<std::string, int> idless;                    // room: "id:" slots on a case with no run
    int dup = 0, runless = 0, slots = 0;
    for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.slot), i);
        const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
        const char* run = game::W_table().get_str(u32(s->run));
        const char* rule = game::W_table().get_str(u32(s->rule));
        char key[256];
        if (run && *run) std::snprintf(key, sizeof(key), "slot:%s#%d", run, int(s->order));
        else std::snprintf(key, sizeof(key), "slot:%s", rule ? rule : "");
        ++slots;
        const int parent = game::W_entities().parent(e);
        const std::string scoped = std::to_string(parent) + "/" + key + "/" + object_name(e);
        if (const auto [it, fresh] = seen.emplace(scoped, e); !fresh && ++dup <= 8)
            std::printf("  (two slots under %s, both \"%s\", save as \"%s\")\n", object_name(parent), object_name(e), key);
        const char* m = mesh_of(parent);
        const bool on_case = !std::strncmp(m, "SM_Bookcase", 11) || !std::strncmp(m, "SM_LedgerBay", 12) || !std::strncmp(m, "SM_RegisterCase", 15);
        if (on_case && !(run && *run)) {
            if (rule && !std::strncmp(rule, "shelf:", 6)) {
                if (++runless <= 8) std::printf("  (a shelf slot with no run: %s, rule \"%s\", on %s)\n", object_name(e), rule, object_name(parent));
            } else if (s->row_puzzle < 500 && rule && !std::strncmp(rule, "id:", 3)) {
                // (a place on a row's shelf with no run of its own -- the Counting House's lead -- is marked with that row)
                bool on_row = false;
                for (u32 j = 0; j < n && !on_row; ++j) {
                    const int o = comps.instance_entity(u32(T.slot), j);
                    on_row = o != e && same_shelf_row(o, e) && slot_in_row(o);
                }
                if (on_row) continue;
                const int re = room_at(world_pos(e));
                if (++idless[re >= 0 ? object_name(re) : "-"] <= 3)
                    std::printf("  (an id: place on a case in no row and no puzzle's: %s, rule \"%s\", on %s)\n", object_name(e), rule ? rule : "", object_name(parent));
            }
        }
    }
    std::printf("slots: %d; %d share a save id and a name with a sibling; %d shelf slots with no run\n", slots, dup, runless);
    int idl = 0;
    for (const auto& [room, n] : idless) { std::printf("  (%s: %d id: places on its cases in no row and no puzzle's)\n", room.c_str(), n); idl += n; }
    CHECK(slots > 1000);
    CHECK_EQ(dup, 0);
    CHECK_EQ(runless, 0);
    CHECK_EQ(idl, 0);
}
static int old_saves_load() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::path(MM_PROJECT_DIR) / ".." / "tests" / "fixtures" / "saves";
    std::vector<fs::path> files;
    std::error_code ec;
    for (const auto& de : fs::directory_iterator(dir, ec)) if (de.path().extension() == ".sav") files.push_back(de.path());
    std::sort(files.begin(), files.end());
    std::printf("old saves: %zu fixtures in %s\n", files.size(), dir.string().c_str());
    CHECK(files.size() >= 3);
    auto& comps = game::W_comps();
    auto disagree = [&]() {
        int bad = 0;
        for (u32 i = 0, n = comps.instance_count(u32(T.slot)); i < n; ++i) {
            const auto* s = static_cast<const SlotState*>(comps.instance_state(u32(T.slot), i));
            if (s->occupant < 0) continue;
            const ItemState* it = comps.has(u32(T.item), s->occupant) ? I(s->occupant) : nullptr;
            if (!it || it->mode != IM_SLOTTED || it->slot != comps.instance_entity(u32(T.slot), i)) ++bad;
        }
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
            const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
            if (it->mode != IM_SLOTTED) continue;
            const SlotState* s = it->slot >= 0 && comps.has(u32(T.slot), it->slot) ? S(it->slot) : nullptr;
            if (!s || s->occupant != comps.instance_entity(u32(T.item), i)) ++bad;
        }
        return bad;
    };
    for (const fs::path& f : files) {
        std::vector<unsigned char> data;
        if (FILE* fp = std::fopen(f.string().c_str(), "rb")) {
            unsigned char buf[65536];
            size_t k;
            while ((k = std::fread(buf, 1, sizeof(buf), fp)) > 0) data.insert(data.end(), buf, buf + k);
            std::fclose(fp);
        }
        const std::string name = f.filename().string();
        // A Git LFS pointer (the fixture was never fetched) is told apart from a corrupt save by its content,
        // not its size: pointers are ~130 bytes. Fetch them with: git lfs pull --include="tests/fixtures/saves/*.sav"
        static const char kLfsPointer[] = "version https://git-lfs";
        if (data.size() >= sizeof(kLfsPointer) - 1 && std::memcmp(data.data(), kLfsPointer, sizeof(kLfsPointer) - 1) == 0) {
            std::printf("  (old save %s: fixture not fetched (LFS pointer): run git lfs pull --include=\"tests/fixtures/saves/*.sav\")\n", name.c_str());
            CHECK(false); continue;
        }
        if (data.size() < 64) { std::printf("  (old save %s: %zu bytes -- too short to be a save)\n", name.c_str(), data.size()); CHECK(false); continue; }
        CHECK(load_scene());
        const int built_rooms = int(comps.instance_count(u32(T.room)));   // (the house as this build makes it: 32 today)
        // THE TITLE'S NEW GAME PLUS, FROM THIS SAVE (the public-build review): the fixture as the quick save -- the row is
        // offered -- and the choice made; the load lands below (the slice lays the bytes itself), then NG+ is decided
        game::world_file_write("mm/quick.sav", data.data(), int(data.size()));
        CHECK(title_row_enabled(2));
        title_ngplus_arm();
        const bool ok = bliss_deserialize_now(data.data(), int(data.size())) != 0;
        if (!ok) { std::printf("  (old save %s: refused: %s)\n", name.c_str(), game::world_serial_error()); CHECK(ok); continue; }
        g_pl = E("Librarian");
        const SaveLoadReport rep = save_after_load(0);
        CHECK(library() && library()->save_version == MM_SAVE_VERSION);
        CHECK(g_pl >= 0);
        {   // ... the load has landed: a finished run (the one after the ending) begins NG+ carrying THIS save's keeper; an
            // unfinished one (the start, checkpoint 40, r41) says so and changes nothing
            const LibraryState* lb = library();
            const bool finished = run_finished(lb);
            const bool want = name.find("after-ending") != std::string::npos;
            const int wn0 = game::world_serialize();
            const std::vector<unsigned char> w0(game::world_serialized(), game::world_serialized() + (wn0 > 0 ? wn0 : 0));
            const int said0 = message_serial();
            const int got = title_ngplus_landed(1000.0);
            const bool told = message_serial() > said0 && std::strstr(message_text(0, nullptr), "ending");
            const int wn1 = game::world_serialize();
            const bool same = wn1 == wn0 && wn0 > 0 && !std::memcmp(game::world_serialized(), w0.data(), size_t(wn0));
            const bool carries = got == 1 && run_ngplus_pending() && run_pending_carries_exemplar();
            std::printf("  (old save %s: run_end %d, turned %d, ending %d -- %s; the title's NG+ %s%s)\n", name.c_str(),
                        lb ? int(lb->run_end) : -1, lb ? int(lb->turned) : -1, lb ? int(lb->ending) : -1,
                        finished ? "finished" : "unfinished",
                        got == 1 ? "begins" : got == 0 ? "says an ending is needed" : "was not waited on",
                        got == 1 ? (carries ? ", carrying this save's keeper" : ", NOT carrying this save's keeper")
                                 : (same ? ", the world unchanged" : ", THE WORLD CHANGED"));
            CHECK(finished == want);
            if (want) CHECK(carries);
            else { CHECK_EQ(got, 0); CHECK(told); CHECK(same); CHECK(!run_ngplus_pending()); }
            run_pending_drop();
        }
        const PlayerState* p = g_pl >= 0 ? P(g_pl) : nullptr;
        const int held = p ? p->held : -1;
        const bool held_ok = held < 0 || (comps.has(u32(T.item), held) && I(held)->mode == IM_HELD && I(held)->holder == g_pl);
        CHECK(held_ok);
        const int bad0 = disagree();
        CHECK_EQ(bad0, 0);
        // (rooms are started by their tick -- room_idx, then the restoration it counts: read after one, as a player's first
        //  frame after a load would show them; -1 before it, the save-compat run on 2c0b6961)
        const int renown0 = int(bal("renown"));
        int miles0 = 0, laid0 = 0, bits0 = 0;
        for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i) {
            const auto* rs = static_cast<const RoomState*>(comps.instance_state(u32(T.room), i));
            miles0 += rs->milestones != 0; laid0 += rs->mess_run != 0; bits0 += [](u32 m) { int k = 0; for (; m; m &= m - 1) ++k; return k; }(u32(rs->milestones));
        }
        ticks(1);
        // (the rooms the HOUSE has -- its MMRoom objects, not the catalogue's list, which names rooms no scene builds: those
        //  read -1, "no such room", b6c5fce9's run); each started (its room_idx) and its restoration in 0..100
        int lo = 101, hi = -1, sum = 0, nrooms = 0, unstarted = 0;
        for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i) {
            const auto* rs = static_cast<const RoomState*>(comps.instance_state(u32(T.room), i));
            if (rs->room_idx < 0) { ++unstarted; continue; }
            const int pc = rs->restoration;
            if (pc < lo) lo = pc;
            if (pc > hi) hi = pc;
            sum += pc;
            ++nrooms;
        }
        // THE ROOMS' OWN SAVED STATE CAME BACK (it was on the "Room: <title>" markers a save from before 2026-12-21 names: mm_uid_takeover):
        // a load pays nothing -- milestones lost with the marker were reached again and paid twice, renown 267 -> 508 -- and the rooms
        // a New Game Plus has laid stay laid (lost, they were shuffled again, books through the floor)
        {
            int miles1 = 0, laid1 = 0, bits1 = 0;
            for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i) {
                const auto* rs = static_cast<const RoomState*>(comps.instance_state(u32(T.room), i));
                miles1 += rs->milestones != 0; laid1 += rs->mess_run != 0; bits1 += [](u32 m) { int k = 0; for (; m; m &= m - 1) ++k; return k; }(u32(rs->milestones));
            }
            std::printf("  (old save %s: renown %d as loaded, %d a tick on; %d rooms with milestones as loaded, %d a tick on (%d milestones, %d); "
                        "%d rooms laid as loaded, %d a tick on)\n", name.c_str(), renown0, int(bal("renown")), miles0, miles1, bits0, bits1, laid0, laid1);
            // (renown only for a milestone NEW a tick on -- the load's re-homing may lift a room past one, and that is paid once --
            //  never for one the save had: a milestone kept is never paid again)
            CHECK(int(bal("renown")) == renown0 || bits1 > bits0);
            CHECK(miles1 >= miles0);
            CHECK(laid1 >= laid0);                         // (every fixture: a room laid stays laid)
            if (name.find("ngplus_thrown") != std::string::npos) CHECK(laid0 >= 5);
            if (name.find("after-ending") != std::string::npos) CHECK(miles0 >= 31);
        }
        // (every room the build makes is there after the load, started: the catalogue's graybox test rooms -- gb.annex,
        //  gb.hall, gb.vault -- are no scene's of the house and are not counted)
        CHECK_EQ(unstarted, 0);
        CHECK_EQ(nrooms, built_rooms);
        CHECK(nrooms > 0 && lo >= 0 && hi <= 100);
        // THE LAMPS LIT IN THE SAVE ARE LIT NOW (art's renames, "Lamp"#k -> "Lamp k+1": a save from before finds each lamp by
        // its old name through mm_save_compat's rename map) -- the start's checkpoint has none of the player's lit; later ones do
        int lit = 0, plain_lit = 0, plain = 0;
        for (u32 i = 0, n = T.lamp >= 0 ? comps.instance_count(u32(T.lamp)) : 0; i < n; ++i) {
            const char* nm = object_name(comps.instance_entity(u32(T.lamp), i));
            const bool renamed = !std::strncmp(nm, "Lamp ", 5) && nm[5] >= '0' && nm[5] <= '9';
            plain += renamed;
            if (static_cast<const LampState*>(comps.instance_state(u32(T.lamp), i))->lit) { ++lit; plain_lit += renamed; }
        }
        std::printf("  (old save %s: %d lamps lit after the load, %d of the %d renamed \"Lamp N\")\n", name.c_str(), lit, plain_lit, plain);
        // (checkpoint 40, the Chandlery, and the one after the ending have the player's lamps lit: the renamed ones must come
        //  back lit -- 2026-12-11)
        if (plain && (name.find("-40-") != std::string::npos || name.find("after-ending") != std::string::npos)) CHECK(plain_lit > 0);
        // A PLAYER'S SHELVED BOOKS STAY SHELVED (the public-build review): what the save had on its shelves, it has after the load,
        // re-homed or shelved again in its room where the layout moved -- but for the six Stray Leaves folios FP-11 moved
        // (nowhere their size fits in their room, if no place is free)
        std::printf("  (old save %s: shelved %d before the load, %d after; put right %d before, %d after; %d re-homed, %d shelved "
                    "again in their room, %d set loose)\n", name.c_str(), rep.shelved_before, rep.shelved_after, rep.correct_before,
                    rep.correct_after, rep.rehomed, rep.reshelved, rep.loosened);
        CHECK(rep.correct_after >= rep.correct_before);             // (every book put right stays put right)
        CHECK(rep.shelved_after >= rep.shelved_before - 6);
        CHECK(rep.loosened <= 6);
        // THE SHELF FILL (#250: the big rooms' bare cases cut, the runs spread over every case): the two saves written on the house
        // before it keep every book shelved and every one put right, and set none loose; the bagged book stays in the bag
        if (name.rfind("shelf-fill-", 0) == 0) {
            CHECK(rep.shelved_after >= rep.shelved_before);
            CHECK_EQ(rep.loosened, 0);
            if (name.find("-mid") != std::string::npos) {
                int bagged = 0;
                for (int k = 0; p && k < MM_BAG_CAP; ++k) bagged += p->bag_items[k] >= 0;
                CHECK(bagged >= 1);
                CHECK(held >= 0);
            }
        }
        // AND EACH STANDS WHERE ITS SLOT IS NOW, turned as it is (the registers' and Wen's slots moved: a save from before has
        // their books at the old places, over the shelf's edge and across the bays)
        int astray = 0, seated = 0;
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
            const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
            if (it->mode != IM_SLOTTED || it->slot < 0 || !comps.has(u32(T.slot), it->slot)) continue;
            ++seated;
            const bliss::Transform &a = game::W_entities().world(comps.instance_entity(u32(T.item), i)), &b = game::W_entities().world(it->slot);
            const Vec3fp d = a.pos - b.pos;
            const i64 mx = fp_milli(d.x), my = fp_milli(d.y), mz = fp_milli(d.z);
            const i64 dot = (i64(fp_milli(a.rot.x)) * fp_milli(b.rot.x) + i64(fp_milli(a.rot.y)) * fp_milli(b.rot.y) +
                             i64(fp_milli(a.rot.z)) * fp_milli(b.rot.z) + i64(fp_milli(a.rot.w)) * fp_milli(b.rot.w)) / 1000;
            // (to the quaternions' own lengths: a pose kept to thousandths is not quite of length 1, as save_compat's reseat_shelved)
            const i64 len = i64(std::sqrt(double(i64(fp_milli(a.rot.x)) * fp_milli(a.rot.x) + i64(fp_milli(a.rot.y)) * fp_milli(a.rot.y) + i64(fp_milli(a.rot.z)) * fp_milli(a.rot.z) + i64(fp_milli(a.rot.w)) * fp_milli(a.rot.w)) *
                                          double(i64(fp_milli(b.rot.x)) * fp_milli(b.rot.x) + i64(fp_milli(b.rot.y)) * fp_milli(b.rot.y) + i64(fp_milli(b.rot.z)) * fp_milli(b.rot.z) + i64(fp_milli(b.rot.w)) * fp_milli(b.rot.w))) / 1000.0);
            if (mx * mx + my * my + mz * mz <= 30 * 30 && (dot * 1000 >= 996 * len || dot * 1000 <= -996 * len)) continue;
            if (++astray <= 5) std::printf("  (old save %s: %s is not at its slot, %s)\n", name.c_str(),
                                           object_name(comps.instance_entity(u32(T.item), i)), object_name(it->slot));
        }
        std::printf("  (old save %s: %d shelved books at their slots, %d astray)\n", name.c_str(), seated - astray, astray);
        CHECK_EQ(astray, 0);
        // THE OBJECTIVES CAUGHT UP (save version 4): a save from before them past the tutorial (checkpoint 40, the Chandlery,
        // and the one after the ending) has the tutorial done and Mark Shelf known; the start's has the first book still to do
        {
            const int cur = objective_current();
            const bool knows_mark = p && spells_knows(spell_view(const_cast<PlayerState*>(p)), fact_hash("mark"));
            std::printf("  (old save %s: %d objectives caught up, now %s; Mark Shelf %s)\n", name.c_str(), rep.objectives_caught_up,
                        cur >= 0 ? catalog().objectives[cur].id : "(all done)", knows_mark ? "known" : "not known");
            if (rep.from < 4 && (name.find("-40-") != std::string::npos || name.find("after-ending") != std::string::npos)) {
                CHECK(rep.objectives_caught_up >= 3 && (cur > 2 || cur < 0));
                CHECK(knows_mark);
            }
            if (name.find("-01-start") != std::string::npos) CHECK(cur >= 0 && cur <= 2);
        }
        ticks(300);
        const int bad1 = disagree();
        CHECK_EQ(bad1, 0);
        CHECK(library() && library()->started);
        std::printf("old save %s: loaded (%zu bytes) from version %d; the keeper %d, holding %s; rooms %d..%d %% (mean %d); "
                    "the layout %s; %d hashes renamed, %d slots emptied, %d books re-homed, %d re-seated, %d set loose, "
                    "%d hand/stack/bag entries let go; after 300 ticks %d disagreeing\n", name.c_str(), data.size(), rep.from, g_pl,
                    held >= 0 ? catalog().items[I(held)->cat].id : "nothing", lo, hi, nrooms ? sum / nrooms : 0,
                    rep.layout_changed ? "changed since" : "the same", rep.hashes_renamed, rep.slots_emptied, rep.rehomed, rep.reseated,
                    rep.loosened, rep.hands_cleared, bad1);
        // THE UNDERCROFT SHAFT, OPEN IN A SAVE THAT HAS IT OPEN (for the ground cut round the
        // shaft): the save after the ending has the Cellar Archive unlocked, so the trapdoor's leaf is put away (its collider,
        // COL_Trapdoor_Shaft, a child of it, with it) and a keeper stepping onto the shaft's cell goes down it -- the Vestibule's
        // ground no longer covers the cell (author_slice ground_boxes)
        if (name.find("after-ending") != std::string::npos) {
            const int leaf = E("Undercroft Trapdoor"), hatch = E("Vestibule Stair_Spiral_Iron_Hatch 1");
            const bool open = leaf >= 0 && !game::W_entities().active_world(leaf);
            CHECK(open);
            if (hatch >= 0 && open) {
                // (he falls only while he moves: player_motion's move_character is the keeper's gravity, and a body standing
                //  still is not moved -- an earlier gate set him there and waited, and he stood on air at 0.05. So he walks:
                //  15 ticks along -z from 0.6 m +x +z of the spiral's column, clear of the column and 0.1 m inside the shaft's
                //  walls, over the ramp 1.7 to 0.8 m down; the first version walked +z and left the 2 m cell onto the floor)
                const float top = X(hatch, 1) + 3.0f;                     // the Vestibule's floor, over the shaft
                put_player3(X(hatch, 0) + 0.6f, top + 0.05f, X(hatch, 2) + 0.6f);
                walk(1, 0, 180.f, 15);
                const float y = X(g_pl, 1);
                std::printf("  (old save %s: the trapdoor open; a keeper walking onto the shaft's cell at %.2f is at %.2f after 15 ticks)\n",
                            name.c_str(), top, y);
                CHECK(y < top - 0.5f);                                    // down the open shaft, not held at the floor
            }
        }
    }
    // ... and with no quick save the title's Continue and New Game Plus rows are not offered
    game::world_file_delete("mm/quick.sav");
    CHECK(!title_row_enabled(0));
    CHECK(!title_row_enabled(2));
    std::printf("old saves: with no quick save, Continue %s and New Game Plus %s\n", title_row_enabled(0) ? "OFFERED" : "not offered",
                title_row_enabled(2) ? "OFFERED" : "not offered");
    return g_fail;
}
static int slice_from_turning() {
    SECTION("THE TURNING and the bridge into NG+ (GDD §4.13, §6.1; writing's mys...");
    // ---- THE TURNING and the bridge into NG+ (GDD §4.13, §6.1; writing's mystery.md, After the Turning) ----
    {
        // the library completed above (rooms 1-31: the wing's last shelf) and the wheel turned (seasons never turn it):
        // the host has asked for NG+, carrying the ending into the bridge. Set aside here (the checks below run on this
        // turn); THE HANDOVER is played at the end of this test
        LibraryState* lib = library();
        CHECK(solved("house.turning") && lib->turning == 1);
        // (the Turning's held moment, TURNING_BEAT_MS 9 s, before the host asks for the next turn: waited by time, at any rate)
        for (int k = 0; k < T10(200) && !run_ngplus_pending(); ++k) ticks(1);
        CHECK(run_ngplus_pending() && run_pending_turned() == i32(fact_hash("write-back")));
        run_pending_drop();
        lib->turning = 0;
        // a turn begun at a Turning (NG+ carries OP_CARRY 7): the house's card in the rack, the first green note on the
        // desk, and the margins green only
        CHECK(!active(E("Spine First (green note)")));
        const ItemDef& letter = catalog().items[catalog().find_item("letter-of-appointment")];
        CHECK(!std::strcmp(letter.turned_title, "The Keeper") && letter.turned_text >= 0);   // writing's turned version (the house's card)
        game::world_cmd_game(OP_CARRY, g_pl, 7, int(fact_hash("write-back")), 0, 0);
        ticks(3);
        CHECK(flag("turned") && lib->turned == i32(fact_hash("write-back")));
        CHECK(solved("house.bridge") && active(E("Spine First (green note)")));
        CHECK(std::strstr(catalog().text.data() + letter.turned_text, "Begin where you are"));
        int pencil_book = -1;                                 // a book with a pencil musing in its margin not yet found
        {
            const Catalog& cat = catalog();
            auto& comps = game::W_comps();
            for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n && pencil_book < 0; ++i) {
                const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
                if (it->cat < 0) continue;
                const ItemDef& d = cat.items[it->cat];
                for (int k = 0; k < d.note_count; ++k) {
                    const MarginNote& nt = cat.notes[d.note_first + k];
                    bool found = false;
                    for (int m = 0; m < MM_MUSING_CAP; ++m) found |= u32(lib->musings[m]) == nt.hash;
                    if (nt.musing && nt.when < 0 && !found) { pencil_book = comps.instance_entity(u32(T.item), i); break; }
                }
            }
        }
        if (pencil_book >= 0) {
            const int before = musings_found_count();
            read_book(pencil_book);
            CHECK_EQ(musings_found_count(), before);           // the pencil is wiped: only green shows
        }
        // writing #15 (design ruling, 2026-11-27): the endings are not exclusive: a later try supersedes; once the run has ended
        // (the wheel turned) nothing changes it
        // (with the house complete the wheel waits, and the first ending tried commits -- section 31 checks that; the
        // superseding is the open run's rule, so the wheel is not ready here)
        const i32 run_end = lib->run_end, wheel_ready = lib->wheel_ready;
        ending_log("writing #15's check begins (the wheel turned in section 31)");
        lib->run_end = 0;
        lib->wheel_ready = 0;
        ending_log("the check opens the run again, the wheel not ready");
        ending_try("the check", "write-back");
        CHECK(flag("ending-reached") && lib->ending == i32(fact_hash("write-back")));
        ending_try("the check", "hold-the-wheel");
        CHECK(lib->ending == i32(fact_hash("hold-the-wheel")));
        ending_try("the check", "write-back");
        CHECK(lib->ending == i32(fact_hash("write-back")));
        lib->run_end = run_end ? run_end : 1;
        ending_try("the check, the run over", "hold-the-wheel");
        CHECK(lib->ending == i32(fact_hash("write-back")));    // the run over: the ending stands
        lib->run_end = run_end;
        lib->wheel_ready = wheel_ready;
        ending_log("the check puts the run back");
        lib->turned = 0;                                      // (the rest of this run is not a turned one)
    }

    // the library's flags (puzzles' and the clues found) against their table: room for six more rooms
    std::printf("flags: %d of %d set\n", flags_set(), MM_FLAG_CAP);
    CHECK(flags_set() * 10 <= MM_FLAG_CAP * 9);

    SECTION("a joiner dropping in late, every room played: the host's snapshot r...");
    // ---- a joiner dropping in late, every room played: the host's snapshot runs on to the same hash ----
    CHECK(snapshot_agrees(30, "after rooms 1-8"));
    g_pl = E("Librarian");

    SECTION("save, load, replay");
    // ---- save, load, replay ----
    {
        ticks(2);
        const u64 h0 = hash();
        CHECK(bliss_serialize() > 0);
        const int n = bliss_serialize();
        std::vector<unsigned char> save(bliss_serialized(), bliss_serialized() + n);
        const i32 teja = bal("teja");
        load_scene();
        ticks(1);
        CHECK(bliss_deserialize_now(save.data(), int(save.size())) != 0);
        (void)h0;
        CHECK_EQ(bal("teja"), teja);
        CHECK(flag("bag") && flag("five-threads") && flag("lamp-writing"));
        CHECK(!active(E("Standing Press")));
        ticks(20);
        const u64 a = hash();
        load_scene();
        ticks(1);
        bliss_deserialize_now(save.data(), int(save.size()));
        ticks(20);
        CHECK_EQ(hash(), a);
    }

    SECTION("THE NG+ HANDOVER, end to end (GDD §4.13): the library complete, the...");
    // ---- THE NG+ HANDOVER, end to end (GDD §4.13): the library complete, the wheel turns, the host reloads the house
    // (the shell's scene change is the test's load_scene) and the new turn begins at the bridge with what was carried ----
    {
        LibraryState* lib = library();
        CHECK(lib->ending == i32(fact_hash("write-back")));
        const i32 bag = P(g_pl)->bag_slots;
        auto identified = [] {                                // books whose call number shows whole
            int n = 0;
            auto& comps = game::W_comps();
            for (u32 i = 0, m = comps.instance_count(u32(T.item)); i < m; ++i) {
                const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
                if (it->cat >= 0 && catalog().items[it->cat].has_call && (it->flags & (IF_IDENTIFIED | IF_SHELVE_CLAIMED))) ++n;
            }
            return n;
        };
        const int known_calls = identified();
        CHECK(known_calls > 100);
        lib->turning = 1;                                     // (the save restored above is the completed library)
        ticks(2);
        CHECK(!run_ngplus_pending());                          // the Turning's held moment first (the last shelf's beat)
        // A TURNING UNDER WAY, SAVED PAUSED AND LOADED (Save and quit in its nine seconds): it waits while the house is
        // paused, for longer than the beat, and goes on when the pause comes off
        {
            lib->paused = 1;
            const int n = bliss_serialize();
            const std::vector<unsigned char> mid(bliss_serialized(), bliss_serialized() + (n > 0 ? n : 0));
            load_scene();
            CHECK(n > 0 && bliss_deserialize_now(mid.data(), n) != 0);
            g_pl = E("Librarian");
            lib = library();
            CHECK(lib->turning == 1 && lib->paused == 1);
            ticks(T10(120));
            CHECK(!run_ngplus_pending());
            game::world_cmd_game(OP_PAUSE, g_pl, 0, 0, 0, 0);
            ticks(2);
            CHECK(lib->paused == 0 && lib->turning == 1);
            game::world_cmd_game(OP_PAUSE, g_pl, 0, 0, 0, 0);     // (taken off again, as a load does: a house that runs is not paused by it)
            ticks(2);
            CHECK_EQ(lib->paused, 0);
        }
        for (int k = 0; k < T10(200) && !run_ngplus_pending(); ++k) ticks(1);   // (9 s, by time: 92 ticks was 3 s at 30 Hz)
        CHECK(run_ngplus_pending() && run_pending_turned() == i32(fact_hash("write-back")));
        load_scene();                                         // the house as built: the next turn's mess
        g_pl = E("Librarian");
        ticks(6);
        lib = library();
        CHECK(!run_ngplus_pending());                          // taken up by the new scene
        CHECK(lib->ngplus >= 1 && lib->ending == 0 && lib->turning == 0);
        CHECK(flag("turned") && lib->turned == i32(fact_hash("write-back")));
        CHECK(solved("house.bridge") && active(E("Spine First (green note)")));
        CHECK(room_pct("vestibule") < 100 && !room_open("own-timeline-wing") && !room_open("returns"));
        CHECK(!flag("ending-reached") && !flag("three-stacks"));
        CHECK_EQ(P(g_pl)->bag_slots, bag);                     // the bag carried
        { SpellView sv = spell_view(P(g_pl)); CHECK(spells_knows(sv, fact_hash("kindle")) && spells_knows(sv, fact_hash("levitate"))); }   // carried
        // REMEMBERED CALL NUMBERS (OP_CARRY 8): what was catalogued last turn shows its call number whole, unread
        int now_known = 0;
        {
            auto& comps = game::W_comps();
            for (u32 i = 0, m = comps.instance_count(u32(T.item)); i < m; ++i) {
                const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
                if (it->cat >= 0 && catalog().items[it->cat].has_call && (it->flags & IF_IDENTIFIED)) ++now_known;
            }
        }
        CHECK(now_known >= known_calls);
        {
            const ItemState* leaf = I(item_named("the-last-leaf"));
            CHECK(leaf && (leaf->flags & IF_IDENTIFIED) && !(leaf->flags & IF_READ));
        }
        CHECK(text_quick());                                  // NG+: the Text setting's Auto is Quick
        std::printf("NG+: turn %d begun at the Turning (write-back), bag %d, %d call numbers remembered\n", int(lib->ngplus),
                    int(P(g_pl)->bag_slots), now_known);
    }

    // A SEEDED RUN'S MESS (a new game from the menu: lay_out_mess moves the floor's groups whole): still flat, still heaps
    {
        LibraryState* lib = library();
        if (!lib->run_seed) lib->run_seed = 0x5eed1e;
        lib->mess_done = 0;
        {   // (laid room by room as each is live: clear the marks so the keeper's room is laid again)
            auto& comps = game::W_comps();
            for (u32 r = 0, nr = comps.instance_count(u32(T.room)); r < nr; ++r)
                static_cast<RoomState*>(comps.instance_state(u32(T.room), r))->mess_run = 0;
        }
        ticks(3);
        CHECK(lib->mess_done);
        check_mess("a seeded run", true);
    }

    // PHYSICS' HIGH-WATER MARKS (stats 23-27: solver bodies, solver colliders, pairs, live colliders, live bodies): what the
    // caps must hold -- physics_colliders at about 1.5 x stat 26 (physics' handoff, 2026-11-30)
    std::printf("physics peaks: solver bodies %d, solver colliders %d, pairs %d, live colliders %d, live bodies %d\n",
                bliss_physics_stat(23), bliss_physics_stat(24), bliss_physics_stat(25), bliss_physics_stat(26), bliss_physics_stat(27));
    old_saves_load();                                       // (last: it lays other builds' saves over the house)
    purity_check(); std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail;
}
