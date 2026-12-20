// The look adapter (mm_look.h).
#include "mm_look.h"
#include "mm_touch.h"
#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

#include "../bliss/engine/input/input.h"
#include "../bliss/game/game_actions.h"
#include "../bliss/game/player.h"
#include "../bliss/game/world_api.h"

namespace mm {

namespace {

float g_sens = 0.0035f;          // radians per CSS pixel
constexpr float KEY_TURN = 2.0f; // radians per second on the look keys

unsigned short A_LOOK_L = 0xFFFF, A_LOOK_R, A_LOOK_U, A_LOOK_D, A_LOOK_DRAG;
void ids() {
    if (A_LOOK_L != 0xFFFF) return;
    A_LOOK_L = game::game_action_id("LookLeft");
    A_LOOK_R = game::game_action_id("LookRight");
    A_LOOK_U = game::game_action_id("LookUp");
    A_LOOK_D = game::game_action_id("LookDown");
    A_LOOK_DRAG = game::game_action_id("LookDrag");
}

class PointerLockLook final : public LookAdapter {
public:
    const char* name() const override { return "pointer lock"; }
    bool sample(const bliss::InputSystem& in, float, LookDelta* out) override {
        if (!game::player_mouse_captured()) return false;
        out->yaw = in.cursor_dx() * g_sens;
        out->pitch = in.cursor_dy() * g_sens;
        out->captured = true;
        return true;
    }
};

class FallbackLook final : public LookAdapter {
public:
    const char* name() const override { return "drag / keys"; }
    bool sample(const bliss::InputSystem& in, float dt, LookDelta* out) override {
        ids();
        float y = 0, p = 0;
        if (in.held(A_LOOK_DRAG) || in.button_down(2)) { y += in.cursor_dx() * g_sens; p += in.cursor_dy() * g_sens; }
        if (in.held(A_LOOK_L)) y -= KEY_TURN * dt;
        if (in.held(A_LOOK_R)) y += KEY_TURN * dt;
        if (in.held(A_LOOK_U)) p -= KEY_TURN * 0.7f * dt;
        if (in.held(A_LOOK_D)) p += KEY_TURN * 0.7f * dt;
        out->yaw = y;
        out->pitch = p;
        out->captured = false;
        return y != 0 || p != 0;
    }
};

#if MM_HAVE_POINTER_LOCK
// The engine's axes: LookX / LookY in degrees (mouse while locked, the right stick always).
class EngineAxisLook final : public LookAdapter {
public:
    const char* name() const override { return game::world_pointer_locked() ? "pointer lock" : "stick / keys (click to look)"; }
    bool sample(const bliss::InputSystem&, float, LookDelta* out) override {
        constexpr float DEG = 3.14159265f / 180.f;
        out->yaw = game::world_input_axis("LookX") * DEG;
        out->pitch = game::world_input_axis("LookY") * DEG;
        out->captured = game::world_pointer_locked();
        return out->yaw != 0 || out->pitch != 0 || out->captured;
    }
};
EngineAxisLook g_axis;
#endif

PointerLockLook g_lock;
FallbackLook g_fallback;
const char* g_mode = "drag / keys";

} // namespace

// NEVER THE REAL MOUSE UNDER A DRIVER (design ruling, 2026-11-28, through the lead: sessions driving game.html in a browser pane
// took pointer lock and pinned his own mouse to the screen's corner): no lock with ?nolock=1 in the URL, or when the page
// is automated (navigator.webdriver). Asked once
static bool lock_allowed() {
#if defined(__EMSCRIPTEN__)
    static int allowed = -1;
    if (allowed < 0)
        allowed = EM_ASM_INT({
            try {
                // (?nolock=1 wins; an automated page asks only with ?lock=1, as shell/game.html's PLOCK.blocked: the
                //  lock e2e's stub (tests/e2e_ui_pointer.js), never a real lock: tests/lib/no_real_pointer_lock.js)
                if (typeof location !== 'undefined' && /[?&]nolock=1(&|$)/.test(location.search)) return 0;
                if (typeof navigator !== 'undefined' && navigator.webdriver &&
                    !(typeof location !== 'undefined' && /[?&]lock=1(&|$)/.test(location.search))) return 0;
            } catch (e) {}
            return 1;
        });
    return allowed == 1;
#else
    return true;
#endif
}

bool look_click_takes_lock(bool clicked) {
#if MM_HAVE_POINTER_LOCK
    if (clicked && !game::world_pointer_locked() && !touch_mode() && lock_allowed()) { game::world_pointer_lock(true); return true; }
#endif
    (void)clicked;
    return false;
}

void look_release_lock() {
#if MM_HAVE_POINTER_LOCK
    const bliss::InputSystem* in = game::player_input();
    if (game::world_pointer_locked() || (in && in->pointer_lock_wanted())) game::world_pointer_lock(false);
#endif
}

void look_request_lock() {
#if MM_HAVE_POINTER_LOCK
    if (!game::world_pointer_locked() && !touch_mode() && lock_allowed()) game::world_pointer_lock(true);   // (a finger needs no pointer)
#endif
}

bool look_captured() {
#if MM_HAVE_POINTER_LOCK && defined(__EMSCRIPTEN__)
    return game::world_pointer_locked() || touch_mode();
#else
    return true;
#endif
}

bool look_lock_lost() {
#if MM_HAVE_POINTER_LOCK
    return game::world_pointer_lock_lost();
#else
    return false;
#endif
}

LookDelta look_sample(const bliss::InputSystem& in, float dt) {
    LookDelta d;
#if MM_HAVE_POINTER_LOCK
    {
        LookDelta a;
        g_axis.sample(in, dt, &a);
        g_mode = g_axis.name();
        LookDelta k;                                // the look keys still work beside the axes
        g_fallback.sample(in, dt, &k);
        a.yaw += k.yaw;                             // unlocked: keys, the stick and right-drag
        a.pitch += k.pitch;
        float ty, tp;                               // a finger dragging (zero without one)
        touch_look(in, &ty, &tp);
        a.yaw += ty;
        a.pitch += tp;
        if (touch_mode() && game::world_pointer_locked()) look_release_lock();
        return a;
    }
#endif
    if (g_lock.sample(in, dt, &d)) { g_mode = g_lock.name(); return d; }
    g_mode = g_fallback.name();
    g_fallback.sample(in, dt, &d);
    return d;
}

const char* look_mode() { return g_mode; }
void look_set_sensitivity(float r) { if (r > 0) g_sens = r; }

} // namespace mm
