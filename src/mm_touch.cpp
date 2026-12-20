// PLAYING BY TOUCH: see mm_touch.h.
#include "mm_touch.h"

#include <cmath>
#include <cstring>

#include "../bliss/engine/input/input.h"
#include "../bliss/game/game_actions.h"
#include "../bliss/game/player.h"
#include "../bliss/game/world_api.h"
#include "mm_menu_frame.h"
#include "mm_play_text.h"
#include "mm_view.h"

namespace mm {
namespace {

enum Slot { WALK = 0, LOOK = 1, LOOK_2 = 2, LOOK_LEFT = 3, CROUCH = 4, TURN_IT = 5, CAST = 6, CAP_0 = 7, CAPS = 9, SLOTS = CAP_0 + CAPS };   // the engine's touch zones this game lays out
constexpr float STICK_TRAVEL = 70.f;     // CSS px from where the thumb landed to the stick's edge
constexpr float RUN_AT = 0.92f;          // of the travel
constexpr float TAP_MS = 300.f;          // longer is a rest, and a rest does nothing
constexpr float TURN = 0.0049f;          // radians per CSS px: a swipe over a phone's right half turns about a third of the way round
constexpr float FINGER_PX = 20.f;        // CSS px from a fingertip's middle to its edge
bool g_laid = false;
bool g_tapped = false;

// THE ROUND BUTTONS by the right thumb, CSS px from the corner of the screen's safe part: Crouch always, Turn while something is
// held, Cast once a spell is chosen. Turn and Cast press their actions; Crouch is held by its key, so here it goes on and off
constexpr float BUTTON = 56.f;
struct Round { int slot; const char* word; const char* action; float right, bottom; };
constexpr Round ROUND[] = { { CROUCH, "Crouch", nullptr, 14.f, 14.f }, { TURN_IT, "Turn", "Rotate", 84.f, 14.f }, { CAST, "Cast", "Cast", 14.f, 84.f } };
bool g_crouched = false, g_crouch_down = false;
bool wanted(const Round& b) {
    const FrameView& v = frame_view();
    if (!touch_mode() || v.reading >= 0) return false;
    return b.slot == CROUCH || (b.slot == TURN_IT && v.holding >= 0) || (b.slot == CAST && v.spell >= 0);
}
void place(const Round& b, float out[2]) {                 // its upper left corner
    float safe[4];
    game::world_safe_area(safe);
    const float* v = game::player_viewport_css();
    out[0] = v[0] - safe[2] - b.right - BUTTON;
    out[1] = v[1] - safe[3] - b.bottom - BUTTON;
}

// THE KEYS DRAWN WHILE PLAYING ARE BUTTONS (play::caps): a finger on "[F] read" reads. Each is pressed where its cap and its word
// stand, and at least TARGET CSS px each way about their middle, the least a fingertip hits surely. The action is the one the
// prompts mean by the key as written; a key with none here (Shift, C: the thumbs have their own) is no button
constexpr float TARGET = 44.f;
const char* action_of_key(const char* key) {
    static const char* const MAP[][2] = {
        { "LMB", "Grab" }, { "E", "Grab" }, { "RMB", "Cast" }, { "Q", "Cast" }, { "F", "Read" }, { "G", "Drop" }, { "R", "Rotate" },
        { "T", "RotateBack" }, { "X", "PageNext" }, { "Z", "PagePrev" }, { "B", "Bag" }, { "H", "Hint" }, { "N", "NextSpell" },
        { "J", "Journal" }, { "P", "Pin" }, { "U", "Upgrade" }, { "Y", "Refine" }, { "L", "RunPanel" }, { "K", "Replay" },
        { "Enter", "SkipText" }, { "Esc", "Pause" }, { "Backspace", "StopVoice" } };
    for (const auto& m : MAP) if (!std::strcmp(key, m[0])) return m[1];
    return nullptr;
}
void lay_caps(bliss::InputSystem& in) {
    const play::Cap* c = nullptr;
    const int n = play::caps(&c);
    for (int i = 0; i < CAPS; ++i) {
        const char* act = i < n ? action_of_key(c[i].key) : nullptr;
        const bliss::u16 id = act ? game::game_action_id(act) : bliss::u16(0xFFFF);
        if (id == 0xFFFF) { in.touch_zone_clear(CAP_0 + i); continue; }
        bliss::TouchZone z;
        z.kind = bliss::ZONE_BUTTON;
        z.action = id;
        const float w = std::fmax(c[i].w, TARGET), h = std::fmax(c[i].h, TARGET);
        z.rect[0] = c[i].x + c[i].w * 0.5f - w * 0.5f; z.rect[1] = c[i].y + c[i].h * 0.5f - h * 0.5f;
        z.rect[2] = w; z.rect[3] = h;
        in.touch_zone_set(CAP_0 + i, z);
    }
}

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
        g_laid = g_crouch_down = false;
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
    for (const Round& b : ROUND) {
        if (!wanted(b)) { in.touch_zone_clear(b.slot); continue; }
        bliss::TouchZone z2;
        z2.kind = bliss::ZONE_BUTTON;
        float at[2];
        place(b, at);
        z2.rect[0] = at[0]; z2.rect[1] = at[1]; z2.rect[2] = z2.rect[3] = BUTTON;
        if (b.action) z2.action = game::game_action_id(b.action);
        in.touch_zone_set(b.slot, z2);
    }
    lay_caps(in);
    bool down = false;
    if (!in.touch_zone_state(CROUCH, nullptr, nullptr, nullptr, nullptr, &down)) down = false;
    if (down && !g_crouch_down) g_crouched = !g_crouched;
    g_crouch_down = down;
    g_laid = true;
}

bool touch_crouched() { return g_laid && touch_mode() && g_crouched; }

void touch_draw(const float extra[3]) {
    using namespace menu;
    if (!g_laid || !touch_mode()) return;
    const float k = extra[2] > 0.f ? extra[2] : 1.f;         // CSS px to one of the layer's; its left and top edge lie at -extra
    const auto X = [&](float x) { return x / k - extra[0]; };
    const auto Y = [&](float y) { return y / k - extra[1]; };
    const auto disc = [&](float cx, float cy, float r, Rgb bg, float bg_a, float line_a) {
        Box b;
        b.bg = bg; b.bg_a = bg_a;
        b.border = accent(); b.border_a = line_a; b.border_w = 1.5f / k;
        b.radius = r / k;
        panel(X(cx - r), Y(cy - r), 2.f * r / k, 2.f * r / k, b);
    };
    const bliss::InputSystem* in = game::player_input();
    float cx = 0.f, cy = 0.f, kx = 0.f, ky = 0.f;
    bool down = false;
    if (in && in->touch_zone_state(WALK, &cx, &cy, &kx, &ky, &down) && down && (kx != 0.f || ky != 0.f)) {
        disc(cx, cy, STICK_TRAVEL, PANEL, 0.3f, touch_running() ? 0.9f : 0.4f);
        disc(cx + kx * STICK_TRAVEL, cy + ky * STICK_TRAVEL, 26.f, TEXT_HI, 0.5f, 0.f);
    }
    for (const Round& b : ROUND) {
        if (!wanted(b)) continue;
        float at[2];
        place(b, at);
        const bool on = b.slot == CROUCH && g_crouched;
        disc(at[0] + BUTTON / 2.f, at[1] + BUTTON / 2.f, BUTTON / 2.f, on ? accent() : PANEL, on ? 0.9f : 0.7f, 0.5f);
        label(X(at[0]), Y(at[1]), BUTTON / k, BUTTON / k, b.word, 13.f / k, on ? INK : TEXT_HI, CENTER, BODY, 1.f, 600);
    }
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
