// The registry (see game_registry.h): what game code registered, dispatched.
#include "game_registry.h"
#include "world_api.h"

#include <chrono>
#include <cstdio>

namespace game {

PresentationTypes TYPES;

static void (*g_script_regs[32])(bliss::ComponentSystem&);
static int g_script_reg_count = 0;
void game_register_script(void (*fn)(bliss::ComponentSystem&)) {
    if (fn && g_script_reg_count < 32) g_script_regs[g_script_reg_count++] = fn;
}
void game_components_register(bliss::ComponentSystem& cs) {
    // (each registration timed: the boot's "[bliss] init:" line has their sum; the slow ones are named here, by their
    //  order of registration, the lead's bliss_init profile 2026-12-10)
    using clk = std::chrono::steady_clock;
    auto ms = [](clk::time_point a, clk::time_point b) { return double(std::chrono::duration_cast<std::chrono::microseconds>(b - a).count()) / 1000.0; };
    char line[384]; int n = std::snprintf(line, sizeof(line), "[bliss] init: game registrations --");
    clk::time_point t = clk::now();
    game_env_register(cs);
    n += std::snprintf(line + n, sizeof(line) - size_t(n), " env %.0f", ms(t, clk::now()));
    for (int i = 0; i < g_script_reg_count; ++i) {
        t = clk::now();
        g_script_regs[i](cs);
        const double d = ms(t, clk::now());
        if (n < int(sizeof(line))) n += std::snprintf(line + n, sizeof(line) - size_t(n), ", #%d %.0f", i, d);
    }
    std::printf("%s\n", line);
}

struct CmdRange { int lo, hi; GameCmdHook fn; };
static CmdRange g_cmd_ranges[8];
static int g_cmd_range_count = 0;
void game_register_cmd_range(int lo, int hi, GameCmdHook fn) {
    if (fn && 0 <= lo && lo <= hi && hi <= 255 && g_cmd_range_count < 8)   // one byte on the wire
        g_cmd_ranges[g_cmd_range_count++] = { lo, hi, fn };
}
bool game_dispatch_cmd_hook(int op, int entity, int a, int b, int c, int d, int e, int f, int g) {
    for (int i = 0; i < g_cmd_range_count; ++i)
        if (op >= g_cmd_ranges[i].lo && op <= g_cmd_ranges[i].hi) {
            g_cmd_ranges[i].fn(op, entity, a, b, c, d, e, f, g);
            return true;
        }
    return false;
}
void game_cmd(int op, int entity, int a, int b, int c, int d, int e, int f, int g) {
    game_dispatch_cmd_hook(op, entity, a, b, c, d, e, f, g);   // an op nobody claimed is ignored
}

static GameTickHook g_tick_hooks[8];
static int g_tick_hook_count = 0;
void game_register_sim_tick(GameTickHook fn) {
    if (!fn) return;
    for (int i = 0; i < g_tick_hook_count; ++i) if (g_tick_hooks[i] == fn) return;
    if (g_tick_hook_count < 8) g_tick_hooks[g_tick_hook_count++] = fn;
}
void game_sim_tick(bliss::u64 tick) {
    for (int i = 0; i < g_tick_hook_count; ++i) g_tick_hooks[i](tick);
}

static GameTickHook g_motion_hooks[8];
static int g_motion_hook_count = 0;
void game_register_motion_tick(GameTickHook fn) {
    if (!fn) return;
    for (int i = 0; i < g_motion_hook_count; ++i) if (g_motion_hooks[i] == fn) return;
    if (g_motion_hook_count < 8) g_motion_hooks[g_motion_hook_count++] = fn;
}
void game_motion_tick(unsigned long long tick) {
    for (int i = 0; i < g_motion_hook_count; ++i) g_motion_hooks[i](tick);
}

static GameSceneHook g_on_new[8], g_on_finish[8];
static int g_scene_hook_count = 0;
void game_register_scene_hooks(GameSceneHook on_new, GameSceneHook on_finish) {
    if (g_scene_hook_count < 8) { g_on_new[g_scene_hook_count] = on_new; g_on_finish[g_scene_hook_count] = on_finish; ++g_scene_hook_count; }
}
void game_on_scene_new() { for (int i = 0; i < g_scene_hook_count; ++i) if (g_on_new[i]) g_on_new[i](); }
void game_on_scene_finish() { for (int i = 0; i < g_scene_hook_count; ++i) if (g_on_finish[i]) g_on_finish[i](); }

static GamePeerHook g_peer_hooks[8];
static int g_peer_hook_count = 0;
void game_register_peer_hook(GamePeerHook fn) {
    if (!fn) return;
    for (int i = 0; i < g_peer_hook_count; ++i) if (g_peer_hooks[i] == fn) return;
    if (g_peer_hook_count < 8) g_peer_hooks[g_peer_hook_count++] = fn;
}
void game_peer_event(int slot, bool joined, unsigned long long tick) {
    for (int i = 0; i < g_peer_hook_count; ++i) g_peer_hooks[i](slot, joined, tick);
}

static GamePageHook g_page_hooks[8];
static int g_page_hook_count = 0;
void game_register_page_hook(GamePageHook fn) {
    if (!fn) return;
    for (int i = 0; i < g_page_hook_count; ++i) if (g_page_hooks[i] == fn) return;
    if (g_page_hook_count < 8) g_page_hooks[g_page_hook_count++] = fn;
}
int game_page_hook_count() { return g_page_hook_count; }
void game_page_event(int event) {
    for (int i = 0; i < g_page_hook_count; ++i) g_page_hooks[i](event);
}

} // namespace game
