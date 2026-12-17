// PLAYING BY TOUCH: see mm_touch.h.
#include "mm_touch.h"

#include <cmath>
#include <cstring>

#include "../bliss/engine/input/input.h"
#include "../bliss/game/player.h"
#include "../bliss/game/world_api.h"

namespace mm {
namespace {

enum Slot { WALK = 0, LOOK = 1, LOOK_2 = 2, LOOK_LEFT = 3, SLOTS = 4 };   // the engine's touch zones this game lays out
constexpr float STICK_TRAVEL = 70.f;     // CSS px from where the thumb landed to the stick's edge
constexpr float RUN_AT = 0.92f;          // of the travel
constexpr float TAP_MS = 300.f;          // longer is a rest, and a rest does nothing
constexpr float TURN = 0.0049f;          // radians per CSS px: a swipe over a phone's right half turns about a third of the way round
constexpr float FINGER_PX = 20.f;        // CSS px from a fingertip's middle to its edge
bool g_laid = false;
bool g_tapped = false;

bool look_y_inverted() {                 // (the player's own setting for looking up and down)
    for (int i = 0, n = game::world_input_action_count(); i < n; ++i)
        if (!std::strcmp(game::world_input_action_name(i), "LookY")) return game::world_input_axis_inverted(i);
    return false;
}

} // namespace

bool touch_mode() { return game::world_input_device() == game::INPUT_TOUCH; }

// The halves are laid out in play whatever was used last, so the first touch already walks or looks. Under the UI: a button
// drawn over them is pressed, not they. Each half twice, so that a second finger can tap while the first one drags
void touch_frame(bliss::InputSystem& in, bool play) {
    if (!play) {
        if (g_laid) for (int s = 0; s < SLOTS; ++s) in.touch_zone_clear(s);
        g_laid = false;
        return;
    }
    const float* v = game::player_viewport_css();
    const float half = v[0] * 0.5f;
    bliss::TouchZone z;
    z.under_ui = z.taps = true;
    z.rect[0] = 0.f; z.rect[1] = 0.f; z.rect[2] = half; z.rect[3] = v[1];
    z.kind = bliss::ZONE_DRAG;
    in.touch_zone_set(LOOK_LEFT, z);
    z.kind = bliss::ZONE_STICK;
    z.travel = STICK_TRAVEL;
    static const char* const CODES[4] = { "PadLStickUp", "PadLStickDown", "PadLStickLeft", "PadLStickRight" };
    for (int k = 0; k < 4; ++k) z.codes[k] = bliss::input_hash(CODES[k]);
    in.touch_zone_set(WALK, z);
    bliss::TouchZone r;
    r.kind = bliss::ZONE_DRAG;
    r.under_ui = r.taps = true;
    r.rect[0] = half; r.rect[1] = 0.f; r.rect[2] = v[0] - half; r.rect[3] = v[1];
    in.touch_zone_set(LOOK, r);
    in.touch_zone_set(LOOK_2, r);
    g_laid = true;
}

bool touch_running() {
    const bliss::InputSystem* in = game::player_input();
    float kx = 0.f, ky = 0.f;
    bool down = false;
    return g_laid && in && in->touch_zone_state(WALK, nullptr, nullptr, &kx, &ky, &down) && down && kx * kx + ky * ky >= RUN_AT * RUN_AT;
}

void touch_look(const bliss::InputSystem& in, float* yaw, float* pitch) {
    *yaw = in.touch_drag_x() * TURN;
    *pitch = in.touch_drag_y() * TURN;
    if (*pitch != 0.f && look_y_inverted()) *pitch = -*pitch;
}

float touch_finger() {
    const float h = game::player_viewport_css()[1];
    return h > 1.f ? FINGER_PX * 2.f * std::tan(game::player_camera_fov_y() * 0.5f) / h : 0.f;
}

TouchAim touch_aim(const bliss::InputSystem& in) {
    TouchAim a;
    // (the newest of this frame's taps: two in one frame are a slip of the hand)
    if (g_laid)
        for (bliss::u32 i = in.touch_tap_count(); i-- > 0 && !a.tap;) {
            const bliss::TouchTap& t = in.touch_tap(i);
            float from[3];
            a.tap = t.ms <= TAP_MS && game::world_screen_ray(t.x, t.y, from, a.dir);
        }
    a.fresh = a.tap || g_tapped;
    g_tapped = a.tap;
    if (a.tap) {
        constexpr double BAM = 4294967296.0 / 6.283185307179586;
        const auto bam = [](double r) { return int(bliss::u32(bliss::i64(std::llround(r * BAM)))); };
        a.yaw = bam(std::atan2(a.dir[0], a.dir[2]));
        a.pitch = bam(std::atan2(-a.dir[1], std::hypot(a.dir[0], a.dir[2]))) | 1;
    }
    return a;
}

} // namespace mm
