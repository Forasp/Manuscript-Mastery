// Manuscript Mastery — the component types, the catalogue, and the hooks that run them.
//
// REGISTRATION ORDER IS PART OF THE SAVE CONTRACT: append new types at the end.
//
//   MMPlayer  a body the player moves (the host, or a simulacrum)          sim, saved
//   MMItem    anything that can be picked up; books know their call number sim, saved
//   MMSlot    a HomeSlot: what belongs here, and whether it is there        sim, saved
//   MMRoom    a room: bounds, restoration %, its lock                       sim, saved
//   MMLamp    a light that can be kindled, and snuffed by a curse           sim, saved
//   MMReveal  an object a puzzle shows or hides                             sim, saved
//   MMLibrary the manager: ledger, puzzles, flags                           sim, saved
//   MMHud     which UI nodes the HUD writes                                 presentation
//
// Per tick (all fixed point, all in game hooks the engine gates on Play):
//   commands  -> motion hook: players walk, held items follow the hand, loose items fall/slide
//             -> collision  -> component ticks -> sim hook: slots, runs, rooms, lamps,
//                puzzles, curses (mm_library.cpp)
#include <chrono>
#include <cstdio>
#include "mm_world.h"
#include "mm_physics.h"

#include "../bliss/game/game_registry.h"
#include "../bliss/game/world_api.h"
#include "../bliss/engine/core/prof.h"   // (the tick split by system: the engine profiler's zones, read by the slice)
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

using bliss::ComponentTypeDef;
using bliss::FieldDef;

namespace mm {

// ---- THE FIRST FRAMES, BY PHASE (2026-12-11: a boot probe saw one 24-29 s task in the web build's
// first frames, 2.7 s at round 29): a window opened by each new scene and closed after its first BOOT_TICKS sim ticks.
// Inside it every on_start hook, the parts of slot_start, the game's per-tick passes and the HUD are timed; the gaps
// between the game's own calls are the engine's (and the renderer's) share, so the whole wall time is accounted for.
// mm_debug_boot_phases() in the web build, and one "[mm] boot phases:" line when the window closes. Closed, a phase
// costs one bool test.
static double boot_now_ms() {
#ifdef __EMSCRIPTEN__
    return emscripten_get_now();
#else
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
}
static const char* const BOOT_NAMES[BP_COUNT] = {
    "catalog_boot", "scene_new", "start.player", "start.item", "start.slot", "  slot.rule", "  slot.room", "  slot.grid_build",
    "  slot.grid_find", "  slot.place", "start.room", "start.lamp", "start.reveal", "start.use", "start.door", "start.pet",
    "motion", "sim.ensure_started", "sim.library", "  lib.layout_hash", "  lib.lay_out_mess", "sim.other", "hud", "home_pass",
    "  lib.item_shelved", "    shelved.index",
};
static constexpr int BOOT_TICKS = 5;
static struct Boot {
    bool open = false;
    int sims = 0, scenes = 0;
    double t_new = 0, t_last = 0, gap_ms = 0, gap_max = 0, catalog_ms = -1;
    int gap_at = -1;
    double ms[BP_COUNT] = {};
    int n[BP_COUNT] = {};
    static constexpr int LAPS = 40;
    struct Lap { const char* name; double ms; int n; } laps[LAPS] = {};
    int nlaps = 0;
    char text[4096] = "";
} g_boot;
double boot_clock_ms() { return boot_now_ms(); }
void boot_lap_add(const char* name, double ms) {
    if (!g_boot.open || !name) return;
    for (int i = 0; i < g_boot.nlaps; ++i)
        if (g_boot.laps[i].name == name || !std::strcmp(g_boot.laps[i].name, name)) { g_boot.laps[i].ms += ms; ++g_boot.laps[i].n; return; }
    if (g_boot.nlaps < Boot::LAPS) g_boot.laps[g_boot.nlaps++] = { name, ms, 1 };
}
bool boot_window_open() { return g_boot.open; }
void boot_phase_add(int phase, double ms) {
    if (phase < 0 || phase >= BP_COUNT) return;
    g_boot.ms[phase] += ms;
    ++g_boot.n[phase];
}
BootScope::BootScope(int p) : phase(g_boot.open ? p : -1), t0(phase >= 0 ? boot_now_ms() : 0) {}
void BootScope::end() { if (phase >= 0) { boot_phase_add(phase, boot_now_ms() - t0); phase = -1; } }
BootScope::~BootScope() { end(); }
// a gap between two of the game's calls in the window: time spent outside them (the engine, the renderer, the browser)
static void boot_mark(double now, int at) {
    if (!g_boot.open) return;
    const double gap = now - g_boot.t_last;
    g_boot.gap_ms += gap;
    if (gap > g_boot.gap_max) { g_boot.gap_max = gap; g_boot.gap_at = at; }
}
static void boot_open() {
    const double cat = g_boot.catalog_ms;
    const int scenes = g_boot.scenes + 1;
    g_boot = Boot{};
    g_boot.catalog_ms = cat;
    g_boot.scenes = scenes;
    g_boot.open = true;
    g_boot.t_new = g_boot.t_last = boot_now_ms();
}
static void boot_close() {
    const double wall = g_boot.t_last - g_boot.t_new;
    double inside = 0;
    for (int p = 0; p < BP_COUNT; ++p)
        if (BOOT_NAMES[p][0] != ' ' && p != BP_CATALOG && p != BP_HOME_PASS) inside += g_boot.ms[p];   // (sub-phases are in their parents; the home pass is in the HUD or a hook)
    int len = std::snprintf(g_boot.text, sizeof(g_boot.text),
        "scene %d: %.0f ms from the new scene to the end of sim tick %d; the game's calls %.0f ms, outside them (engine, "
        "renderer) %.0f ms, the longest gap %.0f ms (before %s); catalog_boot %.0f ms at init.",
        g_boot.scenes, wall, g_boot.sims, inside, g_boot.gap_ms, g_boot.gap_max,
        g_boot.gap_at < 0 ? "-" : g_boot.gap_at == 0 ? "the first start hook" : g_boot.gap_at == 1 ? "a motion pass" :
        g_boot.gap_at == 2 ? "a sim pass" : "a HUD frame", g_boot.catalog_ms);
    for (int p = 0; p < BP_COUNT && len < int(sizeof(g_boot.text)) - 64; ++p)
        if (g_boot.n[p] && p != BP_CATALOG)
            len += std::snprintf(g_boot.text + len, sizeof(g_boot.text) - size_t(len), " | %s %.1f ms x%d", BOOT_NAMES[p], g_boot.ms[p], g_boot.n[p]);
    for (int i = 0; i < g_boot.nlaps && len < int(sizeof(g_boot.text)) - 80; ++i)     // (laps: their parent phase by section)
        len += std::snprintf(g_boot.text + len, sizeof(g_boot.text) - size_t(len), " | ~%s %.1f ms x%d", g_boot.laps[i].name, g_boot.laps[i].ms, g_boot.laps[i].n);
    g_boot.open = false;
    if (wall > 500 || g_boot.scenes == 1) std::printf("[mm] boot phases: %s\n", g_boot.text);
}
const char* boot_phases_text() {
    if (g_boot.open) return "(the window is still open: the first sim ticks have not all run)";
    return g_boot.text;
}
// a start hook, timed in the window (and the gap before the first one: the scene's staging in the engine)
template <void (*F)(i32, void*), int P>
static void timed_start(i32 e, void* st) {
    if (!g_boot.open) { F(e, st); return; }
    const double t0 = boot_now_ms();
    if (!g_boot.n[BP_START_PLAYER] && !g_boot.n[BP_START_ITEM] && !g_boot.n[BP_START_SLOT] && !g_boot.n[BP_START_ROOM]) boot_mark(t0, 0);
    F(e, st);
    const double t1 = boot_now_ms();
    boot_phase_add(P, t1 - t0);
    g_boot.t_last = t1;
}

// generated from mm_types.h by the build (src/serial.json)
void mm_describe_serial(bliss::ComponentSystem& cs);
// mm_library.cpp / mm_player.cpp / mm_hud.cpp
void library_sim_tick(u64 tick);
void library_on_scene_new();
void player_motion(u64 tick);
void player_on_start(int e, PlayerState* p);
void hud_frame(int e, HudState* h, float dt_ms);
void item_tick_curses(u64 tick);

struct EmbeddedFile { const char* name; const char* text; int32_t len; };
extern const EmbeddedFile MM_DATA_FILES[];
extern const int MM_DATA_FILE_COUNT;

Types T;

// ---- the catalogue ---------------------------------------------------------------------
static Catalog g_catalog;
static bool g_catalog_ok = false;
static char g_catalog_err[256] = "not loaded";

Catalog& catalog() { return g_catalog; }
i32 T10(i32 tenths) {
    const int hz = game::world_sim_hz() > 0 ? game::world_sim_hz() : 10;
    return i32(i64(tenths) * hz / 10);
}
bool catalog_ok() { return g_catalog_ok; }
const char* catalog_error() { return g_catalog_err; }

static void catalog_boot() {
    g_catalog.clear();
    DataFile files[256];
    int n = 0;
    // the web build's data comes in the engine's data pack (CMakeLists.txt: the host's per-file cap),
    // the same files under the same names; a build without one (native) has them embedded
    const int packed = game::world_data_file_count();
    if (packed > 0) {
        for (int i = 0; i < packed && n < 256; ++i) {
            int len = 0;
            const char* text = game::world_data_file_text(i, &len);
            files[n++] = DataFile{ game::world_data_file_name(i), text, len };
        }
    } else {
        for (int i = 0; i < MM_DATA_FILE_COUNT && n < 256; ++i)
            files[n++] = DataFile{ MM_DATA_FILES[i].name, MM_DATA_FILES[i].text, MM_DATA_FILES[i].len };
    }
    g_catalog_ok = catalog_load_all(g_catalog, files, n, g_catalog_err);
    if (g_catalog_ok)
        std::snprintf(g_catalog_err, sizeof(g_catalog_err), "%d files: %d items, %d rooms, %d puzzles, %d curses",
                      g_catalog.files_loaded, g_catalog.item_count, g_catalog.room_count, g_catalog.puzzle_count,
                      g_catalog.curse_count);
    std::printf("[mm] catalogue: %s%s\n", g_catalog_ok ? "" : "FAILED: ", g_catalog_err);
}

// ---- slot rules: parsed once per distinct text --------------------------------------------
// A slot's rule_idx is the ENGINE STRING-TABLE INDEX of its rule text (the MMSlot `rule` field),
// never an index into a table this process filled in its own order: hashed state must mean the
// same thing on every peer, and a co-op joiner restores the host's snapshot (component state, the
// string table) into a fresh process that has started nothing. The parsed rule is a cache beside
// it, filled lazily from the text whichever process asks.
// KEYED BY THE STRING INDEX ITSELF, not bounded by the table's size (twice a fixed index table fell short of the house: at 8192,
// then at 32768 with the re-cut's 35,809 strings -- every rule text past it, the bedroom's and Novel's collar's among them, was
// never parsed and its slot took nothing, so the collar never woke the cat): an open-addressed map of RULE_CACHE * 2 keys
static constexpr int RULE_CACHE = 4096, RULE_KEYS = RULE_CACHE * 2;
static SlotRule g_rules[RULE_CACHE];
static int32_t g_rule_key[RULE_KEYS];               // a string-table index + 1 (0: free)
static int16_t g_rule_val[RULE_KEYS];               // its cache entry
static int g_rule_count = 0;
static void rule_cache_reset() { g_rule_count = 0; std::memset(g_rule_key, 0, sizeof(g_rule_key)); }
const SlotRule* slot_rule(int idx) {
    if (idx < 0) return nullptr;
    u32 h = (u32(idx) * 2654435761u) % u32(RULE_KEYS);
    for (int probe = 0; probe < RULE_KEYS; ++probe, h = (h + 1) % u32(RULE_KEYS)) {
        if (g_rule_key[h] == idx + 1) return &g_rules[g_rule_val[h]];
        if (g_rule_key[h]) continue;
        if (g_rule_count >= RULE_CACHE) return nullptr;     // (4,096 distinct rule texts: the house has under 2,000)
        SlotRule r;
        char err[128];
        if (!slot_rule_parse(game::W_table().get_str(u32(idx)), g_catalog, &r, err)) r.kind = RULE_BAD;
        g_rules[g_rule_count] = r;
        g_rule_key[h] = idx + 1;
        g_rule_val[h] = int16_t(g_rule_count);
        return &g_rules[g_rule_count++];
    }
    return nullptr;
}
int slot_rule_cache_count() { return g_rule_count; }
// Parse a rule text only to say what is wrong with it (the slot keeps the text's table index).
int slot_rule_intern(const char* text, char* err) {
    SlotRule r;
    err[0] = 0;
    return slot_rule_parse(text, g_catalog, &r, err) ? 0 : -1;
}
// A RUN's or a WHEEL GROUP's id, the same on every peer: the catalogue's name id when the data names
// it (its conditions are compiled against those, at boot, identically everywhere), else a hash of the
// text above any name id (runs and groups no condition names are only ever compared with each other).
static i32 stable_name(const char* s) {
    if (!s || !*s) return -1;
    const int n = g_catalog.names.find(s);
    return n >= 0 ? n : i32(0x40000000u | (fact_hash(s) & 0x3fffffffu));
}

// ---- helpers -----------------------------------------------------------------------------
const char* object_name(int e) {
    if (!game::W_entities().is_object(e)) return "";
    return game::W_table().get_str(game::W_entities().name_idx(e));
}
// FIRST OBJECT BY NAME, INDEXED (boot-time's profile, 2026-11-28: 42 call sites each strcmp'd all ~54k objects, about
// 180 ms in the first seconds of control): a name -> first object map built in one pass, rebuilt whenever the pool's
// high index or object count moves; a hit is checked against the live object (a reused slot renamed is caught), and a
// miss on a fresh map is final. The same answer as the linear scan, in index order
static bool g_find_object_forget = false;
void find_object_forget() { g_find_object_forget = true; }
int find_object(const char* name) {
    if (!name || !*name) return -1;
    auto& ents = game::W_entities();
    static std::unordered_map<std::string, int> first;
    // KEYED ON THE ENGINE'S names_version (a profile of 26472330, 2026-12-11: after 26472330's miss
    // memo the fallback scan was still ~400 ms of the 761 ms first frame -- one strcmp pass per missed name, kept for a
    // slot reused under a new name at the same counts). names_version moves on every rename, reset and restore, and with
    // the counts watched as before, a map built at the current stamps is exact: a miss is final, with no scan or memo
    static u32 stamp_v = 0, stamp_hi = 0xFFFFFFFFu, stamp_n = 0xFFFFFFFFu, stamp_ui = 0xFFFFFFFFu;
    if (g_find_object_forget) { g_find_object_forget = false; stamp_hi = stamp_n = stamp_ui = 0xFFFFFFFFu; }
    // THE UI BAND TOO (bliss 90f1abf's presentation band: a scene whose HUD is marked ui="1" -- every re-author from then on --
    // keeps its UI objects in [ui_base, ui_high_index), past high_index; scanning only the sim band found no HUD node at all:
    // the objective line, "[F] read", every HUD read of e2e_novel; on e2007d8a)
    auto rebuild = [&]() {
        first.clear();
        first.reserve(size_t(ents.object_count()) + 64);
        const int hi = int(ents.high_index());
        for (int e = 1; e < hi; ++e)
            if (ents.is_object(e)) first.emplace(object_name(e), e);   // (emplace keeps the first: the scan's answer)
        for (int e = int(ents.ui_base()), uh = int(ents.ui_high_index()); e < uh; ++e)
            if (ents.is_object(e)) first.emplace(object_name(e), e);
        stamp_hi = ents.high_index();
        stamp_ui = ents.ui_high_index();
        stamp_n = ents.object_count();
        stamp_v = ents.names_version();
    };
    bool fresh = false;
    if (ents.high_index() != stamp_hi || ents.ui_high_index() != stamp_ui || ents.object_count() != stamp_n ||
        ents.names_version() != stamp_v) { rebuild(); fresh = true; }
    auto it = first.find(name);
    if (it == first.end()) return -1;
    if (ents.is_object(it->second) && !std::strcmp(object_name(it->second), name)) return it->second;
    if (fresh) return -1;
    // (a hit that no longer reads back: the string table changed under the same index -- rebuild once and ask again)
    rebuild();
    it = first.find(name);
    return it != first.end() ? it->second : -1;
}
template <class S> S* state_of(int type, int e) {
    if (type < 0 || e < 0) return nullptr;
    return static_cast<S*>(game::W_comps().state(u32(type), e));
}
template PlayerState* state_of<PlayerState>(int, int);
template ItemState* state_of<ItemState>(int, int);
template SlotState* state_of<SlotState>(int, int);
template RoomState* state_of<RoomState>(int, int);
template LampState* state_of<LampState>(int, int);
template RevealState* state_of<RevealState>(int, int);
template UseState* state_of<UseState>(int, int);
template DoorState* state_of<DoorState>(int, int);
template LibraryState* state_of<LibraryState>(int, int);
template HudState* state_of<HudState>(int, int);
template PetState* state_of<PetState>(int, int);

fp milli_fp(i32 m) { return fp::from_ratio(m, 1000); }
i32 fp_milli(fp v) { return i32((__int128(v.raw) * 1000) >> 32); }
Vec3fp world_pos(int e) { return game::W_entities().world(e).pos; }
Quatfp yaw_quat(u32 yaw) { return bliss::q_from_axis_angle(Vec3fp{ fp::from_int(0), fp::from_int(1), fp::from_int(0) }, yaw); }
Vec3fp forward_of(u32 yaw, u32 pitch) {
    const fp cy = bliss::fp_cos(yaw), sy = bliss::fp_sin(yaw);
    const fp cp = bliss::fp_cos(pitch), sp = bliss::fp_sin(pitch);
    return Vec3fp{ cp * sy, -sp, cp * cy };
}
Vec3fp right_of(u32 yaw) {
    return Vec3fp{ -bliss::fp_cos(yaw), fp::from_int(0), bliss::fp_sin(yaw) };
}
u32 name_hash(const char* s) {
    u32 h = 2166136261u;
    while (s && *s) h = (h ^ u32(u8(*s++))) * 16777619u;
    return h ? h : 1u;
}

Vec3fp room_centre(int room) {
    const RoomState* r = T.room >= 0 ? state_of<RoomState>(T.room, room) : nullptr;
    if (r && r->centred) return Vec3fp{ milli_fp(r->centre_x), milli_fp(r->centre_y), milli_fp(r->centre_z) };
    return world_pos(room);
}
int room_root(int room) {          // its root; a room on its own group (centred) is its own; a marker of a scene from before, none (-1)
    const RoomState* r = T.room >= 0 ? state_of<RoomState>(T.room, room) : nullptr;
    if (!r) return -1;
    return r->root >= 0 ? r->root : r->centred ? room : -1;
}
int room_at(const Vec3fp& p) {
    if (T.room < 0) return -1;
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.room), i);
        const auto* r = static_cast<const RoomState*>(comps.instance_state(u32(T.room), i));
        const Vec3fp c = r->centred ? Vec3fp{ milli_fp(r->centre_x), milli_fp(r->centre_y), milli_fp(r->centre_z) } : world_pos(e);
        const Vec3fp d = p - c;
        if (bliss::fp_abs(d.x) <= milli_fp(r->half_x) && bliss::fp_abs(d.y) <= milli_fp(r->half_y) &&
            bliss::fp_abs(d.z) <= milli_fp(r->half_z))
            return e;
    }
    return -1;
}
bool same_room(int a, int b) {
    if (a < 0 || b < 0) return false;
    const int ra = room_at(world_pos(a));
    return ra >= 0 && ra == room_at(world_pos(b));
}
int room_idx_at(const Vec3fp& p) {
    // from the room's id itself, not its resolved index: this is asked from on_start hooks
    // that may run before the room's own
    const RoomState* r = state_of<RoomState>(T.room, room_at(p));
    return r ? g_catalog.find_room(game::W_table().get_str(u32(r->room_id))) : -1;
}

// ---- messages ------------------------------------------------------------------------------
static char g_msgs[8][512];
static int g_msg_kind[8];
static int g_msg_serial = 0;
void message(int kind, const char* fmt, ...) {
    const int slot = g_msg_serial & 7;
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(g_msgs[slot], sizeof(g_msgs[slot]), fmt, ap);
    va_end(ap);
    g_msg_kind[slot] = kind;
    ++g_msg_serial;
}
// WRONG DATA (an id nothing answers to) is a developer's to read: the console, never the screen
void data_fault(const char* fmt, ...) {
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    std::fprintf(stderr, "[data] %s\n", b);
}
// WRITING'S LINE BY KEY (look-texts.yaml messages; the C++ text the fallback), its one {token} filled with value
void say(int kind, const char* key, const char* fallback, const char* token, const char* value) {
    const char* t = g_catalog.message_text(key, fallback);
    const char* at = (token && value) ? std::strstr(t, token) : nullptr;
    if (!at) { message(kind, "%s", t); return; }
    message(kind, "%.*s%s%s", int(at - t), t, value, at + std::strlen(token));
}
// WRITING'S LINE WITH ITS TOKENS (panel-texts.yaml, teaching.yaml: "{ending}. {time}  ({category})"): kv is token, value,
// token, value ...; a token the line lacks is skipped, one the list lacks stays as written
const char* text_of(char* out, size_t n, const char* key, const char* fallback, std::initializer_list<const char*> kv) {
    const char* t = key ? g_catalog.message_text(key, fallback) : fallback;
    size_t o = 0;
    out[0] = 0;
    while (*t && o + 1 < n) {
        bool hit = false;
        if (*t == '{')
            for (auto it = kv.begin(); it != kv.end() && it + 1 != kv.end(); it += 2) {
                const size_t tl = std::strlen(*it);
                if (std::strncmp(t, *it, tl)) continue;
                for (const char* v = it[1] ? it[1] : ""; *v && o + 1 < n; ++v) out[o++] = *v;
                t += tl;
                hit = true;
                break;
            }
        if (!hit) out[o++] = *t++;
    }
    out[o] = 0;
    return out;
}
void say_kv(int kind, const char* key, const char* fallback, std::initializer_list<const char*> kv) {
    char buf[480];
    message(kind, "%s", text_of(buf, sizeof(buf), key, fallback, kv));
}
int message_serial() { return g_msg_serial; }
const char* message_text(int back, int* kind) {
    if (back < 0 || back >= 8 || back >= g_msg_serial) { if (kind) *kind = 0; return ""; }
    const int slot = (g_msg_serial - 1 - back) & 7;
    if (kind) *kind = g_msg_kind[slot];
    return g_msgs[slot];
}

// ---- field tables (the authored prefix of each state struct, in order) ----------------------
static const FieldDef PLAYER_FIELDS[] = {
    // lengths in METRES via UM() (mm_units.h): the defaults follow the world scale
    { "walk_speed", UM(2500), 0, UM(20000), UM(50) },
    { "crouch_speed", UM(700), 0, UM(20000), UM(50) },
    { "eye_height", UM(1600), UM(100), UM(10000), UM(50) },
    { "crouch_eye", UM(1000), UM(100), UM(10000), UM(50) },
    { "reach", UM(2600), UM(100), UM(20000), UM(50) },
    { "hold_dist", UM(800), UM(150), UM(10000), UM(50) },
    { "radius", UM(300), UM(10), UM(5000), UM(10) },
    { "peer", 0, 0, 3000, 1000 },
    { "is_host", 1000, 0, 1000, 1000 },
};
static const FieldDef ITEM_FIELDS[] = {
    { "item_id", 0, 0, 0, 0, bliss::FIELD_STRING },
    { "radius", UM(150), UM(10), UM(5000), UM(10) },
    { "half_h", UM(120), 0, UM(5000), UM(5) },
    { "cover", 0, 0, 4096000, 1000 },             // APPENDED: a cover book's identified layer + 1 (0: none); it starts rubbed
};
static const FieldDef SLOT_FIELDS[] = {
    { "rule", 0, 0, 0, 0, bliss::FIELD_STRING },
    { "run", 0, 0, 0, 0, bliss::FIELD_STRING },
    // (to a million: round 36's slice, a Closed Stack's run is 1,069 volumes and every order past 1000 was clamped to it,
    // so 174 Stack volumes shared one order and shelf_home_slot gave them no home)
    { "order", 0, 0, 1000000000, 1000 },
    { "room", 0, 0, 0, 0, bliss::FIELD_STRING },
    { "radius", UM(200), UM(10), UM(5000), UM(10) },
    // (FP-11: the space a slot has; 0 none -- tools/author_slice.py writes them from the case's rows)
    { "clear_h", 0, 0, UM(5000), UM(1) }, { "clear_w", 0, 0, UM(5000), UM(1) }, { "clear_d", 0, 0, UM(5000), UM(1) },
    { "row_puzzle", 0, 0, 1000, 1000 },          // APPENDED: a puzzle fixture's row of things that are not books (no Mark Shelf)
};
static const FieldDef ROOM_FIELDS[] = {
    { "room_id", 0, 0, 0, 0, bliss::FIELD_STRING },
    { "half_x", UM(4000), UM(100), UM(200000), UM(100) },
    { "half_y", UM(2000), UM(100), UM(200000), UM(100) },
    { "half_z", UM(4000), UM(100), UM(200000), UM(100) },
    { "mess", 0, 0, 1000, 1000 },                 // APPENDED: a seeded run scatters this room's loose items
    { "root", -1, 0, 0, 0, bliss::FIELD_ENTITY },  // APPENDED: the room's subtree: dormant (inactive) while no body is in it
    { "centred", 0, 0, 1000, 1000 },              // APPENDED: the box's middle is centre_x/y/z, not the object's place (room_centre)
    { "centre_x", 0, 0, 0, 0 }, { "centre_y", 0, 0, 0, 0 }, { "centre_z", 0, 0, 0, 0 },
};
static const FieldDef DOOR_FIELDS[] = {
    { "door", 0, 0, 0, 0, bliss::FIELD_STRING },
    { "end", 0, 0, 1000, 1000 },
    { "spawn", UM(1200), UM(100), UM(10000), UM(10) },
    { "radius", UM(900), UM(50), UM(5000), UM(10) },
    { "face", 0, -360000, 360000, 1000 },
    { "audio_class", 0, 0, 0, 0, bliss::FIELD_STRING },   // APPENDED: oak | hidden | iron | curtain | trapdoor
    { "stratum", 0, 0, 4000, 1000 },                       // APPENDED: a single-stratum wing's stratum, else 0
    { "impossible", 0, 0, 1000, 1000 },                    // APPENDED: the fold instead of the through
};
static const FieldDef LAMP_FIELDS[] = {
    { "room", 0, 0, 0, 0, bliss::FIELD_STRING },
    { "fuel", 0, 0, 0, 0, bliss::FIELD_STRING },
    { "cost", 1000, 0, 100000, 1000 },
    { "lit_at_start", 0, 0, 1000, 1000 },
    { "intensity", 1000, 0, 3000, 50 },
    { "dim", 150, 0, 3000, 50 },
    { "radius", UM(250), UM(10), UM(5000), UM(10) },
};
static const FieldDef REVEAL_FIELDS[] = {
    { "shown_at_start", 1000, 0, 1000, 1000 },
};
static const FieldDef USE_FIELDS[] = {
    { "use", 0, 0, 0, 0, bliss::FIELD_STRING },
    { "kind", UK_USE, 0, 4000, 1000 },            // 0 use, 1 station, 2 word wheel, 3 choice, 4 bell
    { "faces", 8000, 1000, 64000, 1000 },
    { "answer", 0, 0, 63000, 1000 },
    { "start", 0, 0, 63000, 1000 },
    { "radius", UM(600), UM(50), UM(5000), UM(10) },
    { "face0", 0, -360000, 360000, 500 },
};
static const FieldDef PET_FIELDS[] = {
    { "collar", 0, 0, 0, 0, bliss::FIELD_STRING },
    { "speed", UM(2400), UM(100), UM(20000), UM(100) },
    { "keep", UM(1300), UM(300), UM(10000), UM(100) },
    { "radius", UM(450), UM(50), UM(5000), UM(10) },
};
static const FieldDef LIBRARY_FIELDS[] = {
    { "debug", 0, 0, 1000, 1000 },
    { "seed", 0, 0, 0, 0 },                       // APPENDED: a run seed for the level as authored (0 = as authored)
};
static const FieldDef HUD_FIELDS[] = {
    { "crosshair", -1, 0, 0, 0, bliss::FIELD_ENTITY },
    { "target", -1, 0, 0, 0, bliss::FIELD_ENTITY },
    { "status", -1, 0, 0, 0, bliss::FIELD_ENTITY },
    { "ledger", -1, 0, 0, 0, bliss::FIELD_ENTITY },
    { "room", -1, 0, 0, 0, bliss::FIELD_ENTITY },
    { "message", -1, 0, 0, 0, bliss::FIELD_ENTITY },
    { "reader", -1, 0, 0, 0, bliss::FIELD_ENTITY },
    { "reader_text", -1, 0, 0, 0, bliss::FIELD_ENTITY },
    { "help", -1, 0, 0, 0, bliss::FIELD_ENTITY },
    { "timer", -1, 0, 0, 0, bliss::FIELD_ENTITY },   // APPENDED
    { "reader_rich", -1, 0, 0, 0, bliss::FIELD_ENTITY },   // APPENDED: the rich-text page
    { "hint", -1, 0, 0, 0, bliss::FIELD_ENTITY },          // APPENDED: the Green Hand's note
    { "spell", -1, 0, 0, 0, bliss::FIELD_ENTITY },         // APPENDED: the spell line
    { "fade", -1, 0, 0, 0, bliss::FIELD_ENTITY },          // APPENDED: the portal fade
    { "edge_l", -1, 0, 0, 0, bliss::FIELD_ENTITY },        // APPENDED: the edge hint's marks
    { "edge_r", -1, 0, 0, 0, bliss::FIELD_ENTITY },
    { "edge_u", -1, 0, 0, 0, bliss::FIELD_ENTITY },
    { "edge_d", -1, 0, 0, 0, bliss::FIELD_ENTITY },
};

// ---- lifecycle ------------------------------------------------------------------------------
// on_attach runs with the authored defaults applied; the runtime half gets its own defaults
// here (the engine zeroes state, it does not run C++ initialisers).
template <class S, int NF>
static void runtime_defaults(i32, void* st) {
    S fresh;
    std::memcpy(reinterpret_cast<char*>(st) + NF * 4, reinterpret_cast<const char*>(&fresh) + NF * 4, sizeof(S) - NF * 4);
}

static const char* str_field(i32 idx) { return game::W_table().get_str(u32(idx)); }

static void player_start(i32 e, void* st) { player_on_start(e, static_cast<PlayerState*>(st)); }

// A CASE'S LABEL (art's case_titles and case_numerals, the two regions of the case's material): the volume's own tiles, or a
// clean label. Set as each item starts, so a game begun, one loaded and a sleeping room all have it; MeshRenderer is not saved
static void case_label(int e, int cat) {
    auto& comps = game::W_comps();
    if (T.mesh < 0 || cat < 0 || g_catalog.label_blank[0] < 1) return;
    int me = comps.has(u32(T.mesh), e) ? e : game::W_entities().first_child(e);   // (or its "~0" child's mesh)
    if (me < 0 || !comps.has(u32(T.mesh), me)) return;
    const char* m = game::W_table().get_str(u32(comps.get_field(u32(T.mesh), me, 0)));
    if (!m || std::strncmp(m, "SM_Book_Case", 12)) return;
    const ItemDef& d = g_catalog.items[cat];
    const bool row = d.label_title >= 1;
    const i32 v[2] = { (row ? d.label_title : g_catalog.label_blank[0]) * 1000, (row ? d.label_numeral : g_catalog.label_blank[1]) * 1000 };
    for (int k = 0; k < 2; ++k)                                                    // (variant2 and variant3)
        if (comps.get_field(u32(T.mesh), me, u32(12 + k)) != v[k]) comps.set_field(u32(T.mesh), me, u32(12 + k), v[k]);
}
static void item_start(i32 e, void* st) {
    auto* it = static_cast<ItemState*>(st);
    it->cat = g_catalog.find_item(str_field(it->item_id));
    if (it->cat < 0) { it->cat = -2; data_fault("%s: unknown item id \"%s\"", object_name(e), str_field(it->item_id)); }
    item_flags_changed();                                 // (item_shelved's index: a catalogue entry set)
    case_label(e, it->cat);
    if (!it->inited) {
        const bliss::Transform& w = game::W_entities().world(e);
        it->home_x = fp_milli(w.pos.x); it->home_y = fp_milli(w.pos.y); it->home_z = fp_milli(w.pos.z);
        it->home_qx = fp_milli(w.rot.x); it->home_qy = fp_milli(w.rot.y); it->home_qz = fp_milli(w.rot.z);
        it->home_qw = fp_milli(w.rot.w);
        it->flags |= IF_HOME_SET;
        if (it->cat >= 0) {
            const ItemDef& d = g_catalog.items[it->cat];
            if (!d.needs_identify || !d.is_book) it->flags |= IF_IDENTIFIED;
            if (d.curse >= 0 && g_catalog.curses[d.curse].trigger == TR_ALWAYS) it->curse_active = 1000;
        }
        it->mode = IM_FALLING;    // settles onto whatever is under it on the first tick
        it->inited = 1;
    }
}

// ITEMS AUTHORED ON A SLOT, FOUND BY CELL: every free item indexed once a start pass in a 1 m grid (instance order kept
// in each cell), so a slot looks at the items near it, not at all of them. A scan per slot was slots x items: at 4,300
// places and 4,700 items it froze the first tick 4.6 s (a joiner's, engine-integration's profile, 2026-11-28). The same
// item wins as before: the lowest instance index within the slot's radius.
namespace {
struct SlotGrid {
    bool built = false;
    std::vector<std::pair<i64, u32>> cells;               // (cell key, item instance index), sorted
};
SlotGrid g_slot_grid;
constexpr i32 SLOT_GRID_MM = 1000;
i64 slot_cell_key(i32 cx, i32 cy, i32 cz) { return (i64(cx) & 0x1FFFFF) | ((i64(cy) & 0x1FFFFF) << 21) | ((i64(cz) & 0x1FFFFF) << 42); }
i32 slot_cell_of(i32 mm) { return mm >= 0 ? mm / SLOT_GRID_MM : -((-mm + SLOT_GRID_MM - 1) / SLOT_GRID_MM); }
void slot_grid_build() {
    auto& comps = game::W_comps();
    g_slot_grid.cells.clear();
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->slot >= 0 || it->mode == IM_HELD) continue;
        const Vec3fp p = world_pos(comps.instance_entity(u32(T.item), i));
        g_slot_grid.cells.push_back({ slot_cell_key(slot_cell_of(fp_milli(p.x)), slot_cell_of(fp_milli(p.y)), slot_cell_of(fp_milli(p.z))), i });
    }
    std::sort(g_slot_grid.cells.begin(), g_slot_grid.cells.end());
    g_slot_grid.built = true;
}
}  // namespace
void slot_grid_reset() { if (g_slot_grid.built) { g_slot_grid.built = false; g_slot_grid.cells.clear(); } }   // free when unbuilt (every tick)

static int g_slot_starts_unreported = 0;           // slot_starts since the last 'seated, and frozen?' count (ensure_started)
static void slot_start(i32 e, void* st) {
    auto* s = static_cast<SlotState*>(st);
    ++g_slot_starts_unreported;
    char err[128];
    {
        BootScope bs(BP_SLOT_RULE);
        slot_rule_intern(str_field(s->rule), err);
        if (err[0]) data_fault("%s: %s", object_name(e), err);
        s->rule_idx = s->rule >= 0 ? s->rule : 0;            // the rule text's string-table index (see slot_rule)
        s->run_name = stable_name(str_field(s->run));
    }
    {
        BootScope bs(BP_SLOT_ROOM);
        const char* rid = str_field(s->room);
        s->room_idx = *rid ? g_catalog.find_room(rid) : room_idx_at(world_pos(e));
    }
    if (!s->inited) {
        // an item authored ON the slot starts in it (the mess and the order are both level data)
        if (s->occupant < 0 && T.item >= 0) {
            auto& comps = game::W_comps();
            const Vec3fp sp = world_pos(e);
            const fp r = milli_fp(s->radius);
            if (!g_slot_grid.built) { BootScope bs(BP_SLOT_GRID_BUILD); slot_grid_build(); }
            BootScope find(BP_SLOT_GRID_FIND);
            const i32 sx = fp_milli(sp.x), sy = fp_milli(sp.y), sz = fp_milli(sp.z), rr = s->radius + 1;
            u32 best = ~0u;
            for (i32 cx = slot_cell_of(sx - rr); cx <= slot_cell_of(sx + rr); ++cx)
                for (i32 cy = slot_cell_of(sy - rr); cy <= slot_cell_of(sy + rr); ++cy)
                    for (i32 cz = slot_cell_of(sz - rr); cz <= slot_cell_of(sz + rr); ++cz) {
                        const i64 key = slot_cell_key(cx, cy, cz);
                        auto at = std::lower_bound(g_slot_grid.cells.begin(), g_slot_grid.cells.end(), std::pair<i64, u32>{ key, 0u });
                        for (; at != g_slot_grid.cells.end() && at->first == key; ++at) {
                            const u32 i = at->second;
                            if (i >= best) break;                 // in instance order: the rest of this cell are later
                            const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
                            if (it->slot >= 0 || it->mode == IM_HELD) continue;
                            if (bliss::fp_length(world_pos(comps.instance_entity(u32(T.item), i)) - sp) > r) continue;
                            best = i;
                        }
                    }
            find.end();
            if (best != ~0u) {
                BootScope bs(BP_SLOT_PLACE);
                const int ie = comps.instance_entity(u32(T.item), best);
                auto* it = static_cast<ItemState*>(comps.instance_state(u32(T.item), best));
                s->occupant = ie;
                it->slot = e;
                it->mode = IM_SLOTTED;
                physics().place(ie, sp, game::W_entities().world(e).rot);
            }
        }
        s->inited = 1;
    }
}

static void room_start(i32 e, void* st) {
    auto* r = static_cast<RoomState*>(st);
    r->room_idx = g_catalog.find_room(str_field(r->room_id));
    if (r->room_idx < 0) data_fault("%s: unknown room id \"%s\"", object_name(e), str_field(r->room_id));
    else if (g_catalog.rooms[r->room_idx].unlock < 0) r->unlocked = 1;
}

// A ROOM THE ENGINE HAS NOT STARTED (the room is its own group: MMRoom sits on the object that carries its Region, and a dormant
// region's own components get no on_start until it wakes): the library's tick starts it, the same start, at once (room_start is
// safe twice: its room's index, and open when it has no lock)
void rooms_start_unstarted() {
    if (T.room < 0) return;
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n; ++i) {
        auto* r = static_cast<RoomState*>(comps.instance_state(u32(T.room), i));
        if (r->room_idx < 0) room_start(comps.instance_entity(u32(T.room), i), r);
    }
}

static void lamp_start(i32 e, void* st) {
    auto* l = static_cast<LampState*>(st);
    const char* rid = str_field(l->room);
    l->room_idx = *rid ? g_catalog.find_room(rid) : room_idx_at(world_pos(e));
    if (!l->inited) { l->lit = l->lit_at_start > 500 ? 1 : 0; l->inited = 1; }
    l->effective = l->lit;
}

static void reveal_start(i32 e, void* st) {
    auto* r = static_cast<RevealState*>(st);
    if (!r->inited) { r->shown = r->shown_at_start > 500 ? 1 : 0; r->inited = 1; }
    game::W_entities().set_active(e, r->shown != 0);
}

static void door_start(i32 e, void* st) {
    auto* d = static_cast<DoorState*>(st);
    const char* id = str_field(d->door);
    d->def = *id ? g_catalog.find_door_hash(fact_hash(id)) : -1;
    if (d->def < 0) { d->def = -2; data_fault("%s: no door \"%s\" in the door graph", object_name(e), id); }
    d->partner = -2;
    d->inited = 1;
}

static void use_start(i32 e, void* st) {
    auto* u = static_cast<UseState*>(st);
    const char* id = str_field(u->use);
    if (u->kind == UK_WHEEL) {
        u->group = stable_name(id);
        if (!u->inited) {
            const bliss::Transform& t = game::W_entities().local(e);
            u->base_qx = fp_milli(t.rot.x); u->base_qy = fp_milli(t.rot.y); u->base_qz = fp_milli(t.rot.z); u->base_qw = fp_milli(t.rot.w);
            u->face = u->start / 1000;
        }
        wheel_pose(e, u);
    } else if (u->kind == UK_BELL) {
        u->group = stable_name(id);
        u->act = *id ? g_catalog.find_action_hash(fact_hash(id)) : -1;   // a gate (the ropes): optional
    } else if (u->kind == UK_CHOICE) {
        if (!u->inited) u->face = u->start / 1000;
        choice_show(e, u);
    } else if (u->kind == UK_USE) {
        u->act = *id ? g_catalog.find_action_hash(fact_hash(id)) : -1;
        if (u->act < 0) data_fault("%s: no use \"%s\" in the data", object_name(e), id);
    }
    u->inited = 1;
}

bool in_world(int e) {
    if (!game::W_entities().active_world(e)) return false;
#if MM_HAVE_REGIONS
    if (game::world_region_frozen(e)) return false;
#endif
    return true;
}

// A dormant room's components have not started (the engine starts them when the room wakes):
// the game's caches (a slot's rule, an item's catalogue entry, a door's graph entry ...) are
// filled here instead, by the same start functions (their `inited` flags keep them idempotent).
// NOTHING LEFT TO START (shell-gaps' profile, 2026-11-28: this walked every item, slot, lamp, reveal, door and use in
// the house every tick): after a full pass that started nothing the walk is skipped, until a world is replaced (a scene
// load or ANY snapshot restore, a joiner's package included, fires on_new: mm_scene_new clears the flag) or the pools'
// sizes change. Process-local, and safe for the hash: what a pass does is a function of synced state alone; the skip
// only spares the walk (a restored joiner's own on_new clears its flag, so it never skips where the host ran)
static bool g_all_started = false;
static u32 g_started_sig = 0;
void started_forget() { g_all_started = false; }
void ensure_started() {
    auto& comps = game::W_comps();
    u32 sig = 0;
    for (int t : { T.item, T.slot, T.lamp, T.reveal, T.door, T.use }) sig = sig * 31u + (t >= 0 ? comps.instance_count(u32(t)) : 0u);
    if (g_all_started && sig == g_started_sig) return;
    int started = 0;
    auto each = [&](int type, auto need, auto start) {
        if (type < 0) return;
        for (u32 i = 0, n = comps.instance_count(u32(type)); i < n; ++i) {
            void* st = comps.instance_state(u32(type), i);
            if (need(st)) { start(comps.instance_entity(u32(type), i), st); ++started; }
        }
    };
    each(T.item, [](void* st) { auto* it = static_cast<ItemState*>(st); return it->cat == -1; },
         [](int e, void* st) { item_start(e, st); });
    each(T.slot, [](void* st) { auto* s = static_cast<SlotState*>(st); return s->rule_idx < 0 && *str_field(s->rule); },
         [](int e, void* st) { slot_start(e, st); });
    // SEATED, AND FROZEN? (physics, round 41's toppled case: six books slotted but unfrozen before any wake). Counted right
    // after the slots seat what was authored on them: a body unfrozen HERE is world_rb_freeze's silent return (the body in
    // neither the pools nor a stored room's record at boot staging); one frozen here and found thawed later is a game tick's
    const int slots_started = g_slot_starts_unreported;
    g_slot_starts_unreported = 0;
    if (slots_started && T.item >= 0 && T.rigid >= 0 && game::world_physics_model() == 1) {
        // (live bodies only: world_rb_frozen on a body in a STORED room unpacks that room's whole record per call -- physics,
        //  round 41's tick growth: asked of every slotted book in the house at each wake, the count made the cost it measures)
        int slotted = 0, stored = 0, thawed = 0, first = -1;
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
            const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
            const int ie = comps.instance_entity(u32(T.item), i);
            if (it->mode != IM_SLOTTED || !comps.has(u32(T.rigid), ie)) continue;
            if (!in_world(ie)) { ++stored; continue; }
            ++slotted;
            if (!game::world_rb_frozen(ie)) { ++thawed; if (first < 0) first = ie; }
        }
        std::printf("[mm] after slot_start (%d slots started): %d slotted bodies live (%d more stored, not asked), %d not frozen%s%s\n",
                    slots_started, slotted, stored, thawed, first >= 0 ? "; the first: " : "", first >= 0 ? object_name(first) : "");
    }
    each(T.lamp, [](void* st) { return static_cast<LampState*>(st)->room_idx < 0; }, [](int e, void* st) { lamp_start(e, st); });
    each(T.reveal, [](void* st) { return !static_cast<RevealState*>(st)->inited; }, [](int e, void* st) { reveal_start(e, st); });
    each(T.door, [](void* st) { return static_cast<DoorState*>(st)->def == -1; },
         [](int e, void* st) { door_start(e, st); });
    each(T.use, [](void* st) {
        auto* u = static_cast<UseState*>(st);
        return !u->inited || ((u->kind == UK_WHEEL || u->kind == UK_BELL) && u->group < 0) || (u->kind == UK_USE && u->act < 0 && *str_field(u->use));
    }, [](int e, void* st) { use_start(e, st); });
    g_started_sig = sig;
    g_all_started = started == 0;
}

static void hud_frame_cb(i32 e, void* st, float dt_ms) {
    if (!g_boot.open) { hud_frame(e, static_cast<HudState*>(st), dt_ms); return; }
    const double t0 = boot_now_ms();
    boot_mark(t0, 3);
    hud_frame(e, static_cast<HudState*>(st), dt_ms);
    g_boot.t_last = boot_now_ms();
    boot_phase_add(BP_HUD, g_boot.t_last - t0);
}
static void pet_start_cb(i32 e, void* st) { pet_on_start(e, static_cast<PetState*>(st)); }

// ---- commands and hooks -----------------------------------------------------------------------
void player_cmd(int op, int e, int a, int b, int c);
void library_cmd(int op, int e, int a, int b, int c, int d);
void body_cmd(int op, int e, int a, int b);
static void mm_cmd(int op, int entity, int a, int b, int c, int d, int, int, int) {
#if defined(MM_PUBLIC_BUILD)
    // THE DEBUG DOOR IS SHUT ON THE PUBLIC SITE (docs/hosting.md): a summoned copy, a body put at a
    // point, a room shelved -- refused in the sim itself, whoever sends them, before a replay records them
    if (op == OP_SUMMON || op == OP_GOTO || op == OP_DEBUG_SHELVE) return;
#endif
    if (!replay_on_cmd(op, entity, a, b, c, d)) return;   // a replay is playing: live commands wait
    if (op == OP_INTENT || op == OP_SUMMON || op == OP_DISMISS || op == OP_GOTO || op == OP_DEBUG_SHELVE || op == OP_UNSTICK) player_cmd(op, entity, a, b, c);
    else if (op == OP_DIFFICULTY || op == OP_NEW_RUN || op == OP_CARRY || op == OP_REFINE || op == OP_SLEEP || op == OP_PAUSE ||
             op == OP_HINT)
        library_cmd(op, entity, a, b, c, d);
    else if ((op >= OP_BAG_PUT && op <= OP_UPGRADE) || op == OP_SETTING || op == OP_TAUGHT || op == OP_HEARD) body_cmd(op, entity, a, b);
    else hands_cmd(op, entity, a, b, c, d);
}

static void mm_motion_body(unsigned long long tick);
static void mm_motion(unsigned long long tick) {
    if (!g_boot.open) { mm_motion_body(tick); return; }
    const double t0 = boot_now_ms();
    boot_mark(t0, 1);
    mm_motion_body(tick);
    g_boot.t_last = boot_now_ms();
    boot_phase_add(BP_MOTION, g_boot.t_last - t0);
}
static void mm_motion_body(unsigned long long tick) {
    // not a Manuscript Mastery scene; or its first tick, before any on_start has run (motion
    // comes before the component pass in a tick)
    copies_restore();                                     // a load's copies are copies again, before anything moves
    replay_motion();                                      // a replay's commands for this tick, first
    const LibraryState* lib = library();
    if (!lib || !lib->started) return;
    { BLISS_PROF_SCOPE("mm.physics_begin"); physics().begin_tick(tick); }
    { BLISS_PROF_SCOPE("mm.player_motion"); player_motion(tick); }
    { BLISS_PROF_SCOPE("mm.physics_step"); physics().step(tick); }   // (the adapter's per-item pass and the engine's step under it)
}

static void mm_sim(unsigned long long tick) {
    if (!library()) return;
    const double t0 = g_boot.open ? boot_now_ms() : 0;
    if (g_boot.open) boot_mark(t0, 2);
    { BLISS_PROF_SCOPE("mm.ensure_started"); BootScope bs(BP_ENSURE_STARTED); ensure_started(); }
    BootScope other(BP_SIM_OTHER);
    absent_copies_leave();                                // (a co-op save loaded alone: its copies leave, setting down)
    slot_grid_reset();                                    // the start pass is over: the next one indexes afresh
    { BLISS_PROF_SCOPE("mm.curses"); item_tick_curses(tick); }
    other.end();
    { BLISS_PROF_SCOPE("mm.library"); BootScope bs(BP_LIBRARY); library_sim_tick(tick); }
    { BootScope bs2(BP_SIM_OTHER);
      { BLISS_PROF_SCOPE("mm.pet"); pet_sim_tick(tick); }
      replay_tick_end(tick); }
    if (g_boot.open) {
        g_boot.t_last = boot_now_ms();
        if (++g_boot.sims >= BOOT_TICKS) boot_close();
    }
}

static void mm_scene_new() {
    boot_open();
    rule_cache_reset();                                   // a new scene: a new string table
    slot_grid_reset();
    started_forget();                                     // a world replaced (a load, a restore): start what it holds
    find_object_forget();                                 // (and its names: a restore may name a slot differently at the same counts)
    physics_select(game::world_physics_model() == 1 ? "advanced" : "simple");
    audio_scene_reset();
    ++g_hands_scene_gen;                                  // the hands' one-shots read changes from the loaded world, not across it
    library_on_scene_new();
    g_boot.t_last = boot_now_ms();
    boot_phase_add(BP_SCENE_NEW, g_boot.t_last - g_boot.t_new);
}

static void mm_register(bliss::ComponentSystem& cs) {
    {   // (timed: the bliss_init profile, 2026-12-10; the boot's "[bliss] init:" line has the whole registration)
        const auto t0 = std::chrono::steady_clock::now();
        catalog_boot();
        g_boot.catalog_ms = double(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count()) / 1000.0;
        std::printf("[mm] init: catalog_boot %.0f ms\n", g_boot.catalog_ms);
    }
    physics_select("simple");
    T.collider = cs.find_type("Collider");
    T.mesh = cs.find_type("MeshRenderer");
    T.light = cs.find_type("Light");
    T.environment = cs.find_type("Environment");
    T.point_light = cs.find_type("PointLight");
    T.spot_light = cs.find_type("SpotLight");
    T.rigid = cs.find_type("RigidBody");
    T.atmosphere = cs.find_type("Atmosphere");
    T.emitter = cs.find_type("ParticleEmitter");          // engine mm/atmosphere (-1 without it)

    ComponentTypeDef p{};
    p.name = "MMPlayer";
    p.fields = PLAYER_FIELDS; p.field_count = 9;
    p.state_size = sizeof(PlayerState);
    p.capacity = 8; p.sim_hashed = true;
    p.on_attach = &runtime_defaults<PlayerState, 9>;
    p.on_start = &timed_start<&player_start, BP_START_PLAYER>;
    T.player = cs.register_type(p);

    ComponentTypeDef it{};
    it.name = "MMItem";
    it.fields = ITEM_FIELDS; it.field_count = u32(sizeof(ITEM_FIELDS) / sizeof(ITEM_FIELDS[0]));   // (counted: a hard 3 dropped the appended "cover")
    it.state_size = sizeof(ItemState);
    it.capacity = 512; it.sim_hashed = true;
    it.on_attach = &runtime_defaults<ItemState, 3>;
    it.on_start = &timed_start<&item_start, BP_START_ITEM>;
    T.item = cs.register_type(it);

    ComponentTypeDef sl{};
    sl.name = "MMSlot";
    sl.fields = SLOT_FIELDS; sl.field_count = 9;
    sl.state_size = sizeof(SlotState);
    sl.capacity = 512; sl.sim_hashed = true;
    sl.on_attach = &runtime_defaults<SlotState, 9>;
    sl.on_start = &timed_start<&slot_start, BP_START_SLOT>;
    T.slot = cs.register_type(sl);

    ComponentTypeDef rm{};
    rm.name = "MMRoom";
    rm.fields = ROOM_FIELDS; rm.field_count = 10;
    rm.state_size = sizeof(RoomState);
    rm.capacity = 32; rm.sim_hashed = true;
    rm.on_attach = &runtime_defaults<RoomState, 10>;
    rm.on_start = &timed_start<&room_start, BP_START_ROOM>;
    T.room = cs.register_type(rm);

    ComponentTypeDef lp{};
    lp.name = "MMLamp";
    lp.fields = LAMP_FIELDS; lp.field_count = 7;
    lp.state_size = sizeof(LampState);
    lp.capacity = 64; lp.sim_hashed = true;
    lp.on_attach = &runtime_defaults<LampState, 7>;
    lp.on_start = &timed_start<&lamp_start, BP_START_LAMP>;
    T.lamp = cs.register_type(lp);

    ComponentTypeDef rv{};
    rv.name = "MMReveal";
    rv.fields = REVEAL_FIELDS; rv.field_count = 1;
    rv.state_size = sizeof(RevealState);
    rv.capacity = 64; rv.sim_hashed = true;
    rv.on_attach = &runtime_defaults<RevealState, 1>;
    rv.on_start = &timed_start<&reveal_start, BP_START_REVEAL>;
    T.reveal = cs.register_type(rv);

    ComponentTypeDef us{};
    us.name = "MMUse";
    us.fields = USE_FIELDS; us.field_count = 7;
    us.state_size = sizeof(UseState);
    us.capacity = 64; us.sim_hashed = true;
    us.on_attach = &runtime_defaults<UseState, 7>;
    us.on_start = &timed_start<&use_start, BP_START_USE>;
    T.use = cs.register_type(us);

    ComponentTypeDef dr{};
    dr.name = "MMDoor";
    dr.fields = DOOR_FIELDS; dr.field_count = 8;
    dr.state_size = sizeof(DoorState);
    dr.capacity = 64; dr.sim_hashed = true;
    dr.on_attach = &runtime_defaults<DoorState, 8>;
    dr.on_start = &timed_start<&door_start, BP_START_DOOR>;
    T.door = cs.register_type(dr);

    ComponentTypeDef lb{};
    lb.name = "MMLibrary";
    lb.fields = LIBRARY_FIELDS; lb.field_count = 2;
    lb.state_size = sizeof(LibraryState);
    lb.capacity = 1; lb.sim_hashed = true; lb.unique_per_scene = true;
    lb.on_attach = &runtime_defaults<LibraryState, 2>;
    T.library = cs.register_type(lb);

    ComponentTypeDef hd{};
    hd.name = "MMHud";
    hd.fields = HUD_FIELDS; hd.field_count = 18;
    hd.state_size = sizeof(HudState);
    hd.capacity = 2; hd.unique_per_scene = true;
    hd.on_attach = &runtime_defaults<HudState, 14>;
    hd.on_frame = &hud_frame_cb;
    T.hud = cs.register_type(hd);

    // APPENDED (the save contract): Novel
    ComponentTypeDef pt{};
    pt.name = "MMPet";
    pt.fields = PET_FIELDS; pt.field_count = 4;
    pt.state_size = sizeof(PetState);
    pt.capacity = 4; pt.sim_hashed = true;
    pt.on_attach = &runtime_defaults<PetState, 4>;
    pt.on_start = &timed_start<&pet_start_cb, BP_START_PET>;
    T.pet = cs.register_type(pt);

    mm_describe_serial(cs);

    game::game_register_cmd_range(OP_FIRST, OP_LAST, &mm_cmd);
    game::game_register_motion_tick(&mm_motion);
    game::game_register_sim_tick(&mm_sim);
    game::game_register_scene_hooks(&mm_scene_new, &replay_scene_loaded);
}

static bool g_registered = (game::game_register_script(&mm_register), true);

} // namespace mm
