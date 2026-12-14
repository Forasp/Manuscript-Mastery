// THE ENDINGS' GRADE (First Playable, fp-engine 2026-12-08): the screen grade and the lamps' wave at the endings and the
// Turning, from the Advanced lighting session's timings (side notes endings/MOMENTS.md; engine mm/endings: world_grade,
// world_grade_reset, world_light_wave). PRESENTATION ONLY: it watches the library's own state each frame (the ending
// tried, the Turning) and is never read back into the sim. The grade covers the 3D picture; text, HUD and menus are
// drawn over it, so the green and the pencil keep their colour. The staging (the cards, the books' fall, the lines) is
// the game's already (mm_library.cpp turn_the_wheel); this is only the light.
//
//   * HOLD THE WHEEL (tried, any time): ~8 s held -- the colour drains, the light doubles, a fainter second image a
//     hand's width over ("two turns on one page"), the motes freeze; then all of it eases home.
//   * THE TURNING (the house complete and an ending committed): the lamps go out room by room toward the keeper over
//     6 s, the colour goes from 2.5 s, black at 6-8 s (TURNING_BEAT_MS in mm_player.cpp is 9 s; the host then begins
//     the next turn). WRITE BACK first warms the page (the ledger's cut) for 4 s; TURN TOGETHER has no dark at all:
//     the light swells warm and holds.
//   * AFTER THE TURNING: everything reset, and up from black over 2.5 s in the new turn.
#include "mm_world.h"
#include "mm_view.h"

#include "../bliss/game/world_api.h"

#include <cstring>

namespace mm {

namespace {

struct Beat { double at_ms; const char* key; float v; int ms; };   // key nullptr: world_grade_reset(ms)
constexpr int BEATS_CAP = 24;
Beat g_beats[BEATS_CAP];
int g_nbeats = 0;
double g_clock = 0.0;                     // the moment's own time (frames, not the wall clock)
bool g_live = false;
int g_seen_ending = 0, g_seen_turning = 0;
bool g_dark = false;                      // the Turning took the light: the next turn fades up
bool g_synced = false;                    // the first frame only takes the state as it is (a load mid-ending plays nothing)

void G(double at, const char* k, float v, int ms) { if (g_nbeats < BEATS_CAP) g_beats[g_nbeats++] = { at, k, v, ms }; }
void reset_at(double at, int ms) { G(at, nullptr, 0.f, ms); }
void start() { g_nbeats = 0; g_clock = 0.0; g_live = true; }
bool is(u32 ending, const char* id) { return ending && ending == fact_hash(id); }

void hold_the_wheel() {
    start();
    G(0, "saturation", 0.35f, 1200); G(0, "exposure", 1.9f, 1200);
    G(0, "ghost_dx", 0.014f, 0); G(0, "ghost_dy", 0.004f, 0); G(0, "ghost", 0.55f, 1200);
    G(0, "particle_time", 0.f, 400);
    reset_at(8000, 1500);
}

void the_turning(u32 ending) {
    start();
    if (is(ending, "turn-together")) {                // no wave: the light swells warm and holds while the books lift
        G(0, "exposure", 1.3f, 2500); G(0, "tint_r", 1.05f, 2500); G(0, "tint_g", 1.02f, 2500); G(0, "tint_b", 0.92f, 2500);
        G(0, "edge", 0.35f, 2500);
        reset_at(7000, 2000);
        return;
    }
    double t = 0;
    if (is(ending, "write-back")) {                   // the ledger's page: warm, its edges darkening; then the dark
        G(0, "tint_r", 1.08f, 1500); G(0, "tint_g", 1.0f, 1500); G(0, "tint_b", 0.86f, 1500);
        G(0, "edge", 0.65f, 1500); G(0, "exposure", 1.15f, 1500);
        reset_at(2000, 1000);
        t = 2500;                                     // (the dark compressed after it: black by 8.5 s, inside the 9 s beat)
    }
    if (const int keeper = body_for_slot(0); keeper >= 0) {   // the lamps out from the far rooms toward the keeper
        const float* p = game::world_render_pos(keeper);
        // (scheduled now for its own start: a wave is the engine's, timed from the call)
        if (t <= 0) game::world_light_wave(p[0], p[1], p[2], 60.f * float(UNITS_PER_METRE), 2.f * float(UNITS_PER_METRE), 6000, 700, 0.f);
        else G(t, "@wave", 0.f, 0);
    }
    G(t + (t > 0 ? 1500 : 2500), "saturation", 0.75f, 3500);
    G(t + (t > 0 ? 4000 : 6000), "exposure", 0.f, 2000);
    g_dark = true;
}

void fade_up() {
    game::world_light_wave_clear(0);
    game::world_grade_reset(0);
    game::world_grade("exposure", 0.f, 0);
    start();
    G(50, "exposure", 1.f, 2500);
    g_dark = false;
}

} // namespace

// each frame (mm_hud.cpp, beside the audio)
void moments_frame(float dt_ms) {
    const LibraryState* lib = library();
    if (!lib) return;
    if (!g_synced) { g_synced = true; g_seen_ending = lib->ending; g_seen_turning = lib->turning; }
    if (lib->ending != g_seen_ending) {
        const int was = g_seen_ending;
        g_seen_ending = lib->ending;
        if (is(u32(lib->ending), "hold-the-wheel") && was != lib->ending && !lib->turning) hold_the_wheel();
    }
    if (lib->turning != g_seen_turning) {
        g_seen_turning = lib->turning;
        if (lib->turning) the_turning(u32(lib->ending));
    }
    // the next turn (the bridge room, or a load): out of the dark the Turning left
    if (!lib->turning && g_dark) fade_up();
    if (!g_live) return;
    g_clock += double(dt_ms);
    int keep = 0;
    for (int i = 0; i < g_nbeats; ++i) {
        const Beat& b = g_beats[i];
        if (b.at_ms > g_clock) { g_beats[keep++] = b; continue; }
        if (!b.key) game::world_grade_reset(b.ms);
        else if (!std::strcmp(b.key, "@wave")) {
            if (const int keeper = body_for_slot(0); keeper >= 0) {
                const float* p = game::world_render_pos(keeper);
                game::world_light_wave(p[0], p[1], p[2], 60.f * float(UNITS_PER_METRE), 2.f * float(UNITS_PER_METRE), 6000, 700, 0.f);
            }
        } else game::world_grade(b.key, b.v, b.ms);
    }
    g_nbeats = keep;
    if (!g_nbeats) g_live = false;
}

} // namespace mm
