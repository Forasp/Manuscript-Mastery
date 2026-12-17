#include "input.h"
#include <cmath>
#include <cstring>

namespace bliss {

namespace {
// the W3C standard mapping's buttons, by index
const char* const PAD_BUTTON_NAMES[17] = {
    "PadA", "PadB", "PadX", "PadY", "PadLB", "PadRB", "PadLT", "PadRT",
    "PadView", "PadMenu", "PadLS", "PadRS", "PadUp", "PadDown", "PadLeft", "PadRight", "PadHome" };
u32 pad_button_code(int i) {
    static u32 codes[17] = {};
    static bool ready = false;
    if (!ready) { for (int k = 0; k < 17; ++k) codes[k] = input_hash(PAD_BUTTON_NAMES[k]); ready = true; }
    return codes[i];
}
// the sticks' direction codes: [stick][up, down, left, right]
const u32* stick_dir_codes(int which) {
    static u32 codes[2][4] = {};
    static bool ready = false;
    if (!ready) {
        const char* n[2][4] = { { "PadLStickUp", "PadLStickDown", "PadLStickLeft", "PadLStickRight" },
                                { "PadRStickUp", "PadRStickDown", "PadRStickLeft", "PadRStickRight" } };
        for (int s = 0; s < 2; ++s) for (int k = 0; k < 4; ++k) codes[s][k] = input_hash(n[s][k]);
        ready = true;
    }
    return codes[which];
}
// the axis codes: MouseX, MouseY (relative), then the sticks' X and Y (absolute)
enum : int { AX_MOUSE_X = 0, AX_MOUSE_Y, AX_LSTICK_X, AX_LSTICK_Y, AX_RSTICK_X, AX_RSTICK_Y, AX_COUNT };
const u32* axis_codes() {
    static u32 codes[AX_COUNT] = {};
    static bool ready = false;
    if (!ready) {
        const char* n[AX_COUNT] = { "MouseX", "MouseY", "PadLStickX", "PadLStickY", "PadRStickX", "PadRStickY" };
        for (int k = 0; k < AX_COUNT; ++k) codes[k] = input_hash(n[k]);
        ready = true;
    }
    return codes;
}
int axis_index(u32 code) {
    const u32* c = axis_codes();
    for (int k = 0; k < AX_COUNT; ++k) if (c[k] == code) return k;
    return -1;
}
// A RADIAL deadzone: inside it the stick is centred; outside, the travel left is rescaled to
// 0..1 so fine control near the centre survives (a per-axis deadzone feels square).
void deadzone(float dz, float& x, float& y) {
    const float m = std::sqrt(x * x + y * y);
    if (m < dz) { x = y = 0.f; return; }
    const float k = ((m > 1.f ? 1.f : m) - dz) / (1.f - dz) / m;
    x *= k; y *= k;
}
} // namespace

const char* nav_verb_name(u8 v) {
    static const char* const N[NAVV_COUNT] = { "Up", "Down", "Left", "Right", "Accept", "Back",
                                               "TabPrev", "TabNext", "Alt1", "Alt2", "Leave" };
    return v < NAVV_COUNT ? N[v] : "";
}

InputSystem::InputSystem() { nav_bind_defaults(); }

u16 InputSystem::register_action(const char* name) {
    for (u32 i = 0; i < action_count_; ++i)
        if (std::strncmp(names_[i], name, NAME_LEN) == 0) return u16(i);
    if (action_count_ >= MAX_ACTIONS) return 0xFFFF;   // full: the name is refused, never written past the table
    std::strncpy(names_[action_count_], name, NAME_LEN - 1);
    return u16(action_count_++);
}

const char* InputSystem::action_name(u16 id) const {
    return id < action_count_ ? names_[id] : "?";
}

void InputSystem::bind(u32 code_hash, u16 action) {
    if (action >= action_count_) return;           // an unregistered id binds nothing
    // one input → one function: rebinding a code replaces its mapping
    for (u32 i = 0; i < binding_count_; ++i)
        if (bindings_[i].code == code_hash) { bindings_[i].action = action; return; }
    BLISS_ASSERT(binding_count_ < MAX_BINDINGS);
    if (binding_count_ >= MAX_BINDINGS) return;
    bindings_[binding_count_++] = { action, code_hash };
}

void InputSystem::push_event(u16 action, u8 type, float value) {
    if (pending_count_ >= MAX_EVENTS) return;
    pending_[pending_count_++] = { action, type, value };
}

void InputSystem::emit_for_code(u32 code, u8 type, float value) {
    for (u32 i = 0; i < binding_count_; ++i)
        if (bindings_[i].code == code) push_event(bindings_[i].action, type, value);
}

// ---- the held codes -----------------------------------------------------------
int InputSystem::held_index(u32 code, u8 src) const {
    for (u32 i = 0; i < held_count_; ++i)
        if (held_[i].code == code && held_[i].src == src && held_[i].direct == 0xFFFF) return int(i);
    return -1;
}
bool InputSystem::code_held_act(u32 code) const {
    for (u32 i = 0; i < held_count_; ++i)
        if (held_[i].code == code && held_[i].act && held_[i].direct == 0xFFFF) return true;
    return false;
}
int InputSystem::nav_verb_of(u32 code) const {
    for (u32 i = 0; i < nav_bind_n_; ++i) if (nav_binds_[i].code == code) return nav_binds_[i].verb;
    return -1;
}

// A code goes down. Its MEANING is decided now and kept until it comes up: while the UI holds
// the controller, a code the nav table reads gives its verb and no action.
void InputSystem::press_code(u32 code, u8 src, float value) {
    if (held_index(code, src) >= 0) return;             // auto-repeat: a code already held emits nothing
    if (held_count_ >= MAX_HELD) return;
    const int v = nav_verb_of(code);
    const bool other = code_held_act(code);             // another source already holds it as an action
    const bool act = !(nav_active_ && v >= 0);
    held_[held_count_++] = { code, value, src, u8(v + 1), act, 0xFFFF };
    if (v >= 0 && nav_down_[v]++ == 0) nav_pending_ |= 1u << v;
    if (act && !other) emit_for_code(code, EV_PRESSED, value);
}
void InputSystem::release_code(u32 code, u8 src) {
    const int i = held_index(code, src);
    if (i < 0) return;
    const Held h = held_[i];
    held_[i] = held_[--held_count_];
    if (h.nav && nav_down_[h.nav - 1]) --nav_down_[h.nav - 1];
    if (h.act && !code_held_act(code)) emit_for_code(code, EV_RELEASED, 0.f);
}
void InputSystem::set_code_value(u32 code, u8 src, float v) {
    const int i = held_index(code, src);
    if (i >= 0) held_[i].value = v;
}
// an analog code with hysteresis: down past `press`, up below `release`, its value tracked between
void InputSystem::analog_code(u32 code, u8 src, float v, float press, float release) {
    const int i = held_index(code, src);
    if (i < 0) { if (v >= press) press_code(code, src, v); }
    else if (v < release) release_code(code, src);
    else held_[i].value = v;
}
void InputSystem::stick_codes(const u32 codes[4], u8 src, float x, float y) {
    analog_code(codes[0], src, y < 0 ? -y : 0.f, DIR_PRESS, DIR_RELEASE);
    analog_code(codes[1], src, y > 0 ? y : 0.f, DIR_PRESS, DIR_RELEASE);
    analog_code(codes[2], src, x < 0 ? -x : 0.f, DIR_PRESS, DIR_RELEASE);
    analog_code(codes[3], src, x > 0 ? x : 0.f, DIR_PRESS, DIR_RELEASE);
}
// a virtual button presses its ACTION, no code in between (it is the action it is labelled with)
void InputSystem::press_direct(u16 action, u8 src) {
    if (action >= action_count_ || held_count_ >= MAX_HELD) return;
    held_[held_count_++] = { 0, 1.f, src, 0, true, action };
    push_event(action, EV_PRESSED, 1.f);
}
void InputSystem::release_direct(u16 action, u8 src) {
    for (u32 i = 0; i < held_count_; ++i)
        if (held_[i].direct == action && held_[i].src == src) {
            held_[i] = held_[--held_count_];
            push_event(action, EV_RELEASED, 0.f);
            return;
        }
}
void InputSystem::release_src(u8 src) {
    for (int i = int(held_count_) - 1; i >= 0; --i) {
        if (u32(i) >= held_count_ || held_[i].src != src) continue;
        if (held_[i].direct != 0xFFFF) release_direct(held_[i].direct, src);
        else release_code(held_[i].code, src);
    }
}

void InputSystem::note_device(InputDevice d) {
    if (d != DEV_KBM) mouse_travel_ = 0.f;
    if (d == device_) return;
    device_ = d;
    ++device_serial_;
}

// ---- keyboard and mouse ----------------------------------------------------------
void InputSystem::feed_key(u32 code, bool down) {
    note_device(DEV_KBM);
    if (down) press_code(code, SRC_KBM, 1.f);
    else release_code(code, SRC_KBM);
}

void InputSystem::feed_button(int button, bool down, float x, float y) {
    if (button < 0 || button > 2) return;
    static const u32 CODES[3] = {
        input_hash("MouseLeft"), input_hash("MouseMiddle"), input_hash("MouseRight") };
    note_device(DEV_KBM);
    cx_ = x; cy_ = y;
    if (down) { buttons_ |= 1u << button; pressed_ |= 1u << button; }
    else { buttons_ &= ~(1u << button); released_ |= 1u << button; }
    if (down) press_code(CODES[button], SRC_KBM, 1.f);
    else release_code(CODES[button], SRC_KBM);
}

void InputSystem::feed_move(float x, float y) {
    // a mouse counts as in use only once it has TRAVELLED: a laptop jitters, a phone reports a
    // stale hover, and neither may take the touch controls away
    if (device_ != DEV_KBM) {
        if (mouse_seen_) mouse_travel_ += std::fabs(x - cx_) + std::fabs(y - cy_);
        if (mouse_travel_ >= MOUSE_WAKE_PX) note_device(DEV_KBM);
    }
    mouse_seen_ = true;
    cx_ = x; cy_ = y;
}

void InputSystem::feed_mouse_delta(float dx, float dy) {
    // relative motion is real travel too: under a pointer lock the cursor never moves, and a
    // player turning the view with the mouse is plainly using it
    if (device_ != DEV_KBM) {
        mouse_travel_ += std::fabs(dx) + std::fabs(dy);
        if (mouse_travel_ >= MOUSE_WAKE_PX) note_device(DEV_KBM);
    }
    mdx_ += dx; mdy_ += dy;
}

void InputSystem::feed_pointer_lock(bool locked) {
    // the lock ended (or never came) while the game still wanted it: the player took the
    // pointer back. The want goes with it, so the game decides when to ask again.
    if (!locked && lock_want_) { lock_want_ = false; lock_lost_pending_ = true; }
    locked_ = locked;
}

void InputSystem::feed_wheel(float dy) {
    static const u32 WHEEL = input_hash("Wheel");
    note_device(DEV_KBM);
    wheel_ += dy;
    emit_for_code(WHEEL, EV_PRESSED, dy);
}

void InputSystem::set_cursor(float x, float y) { cx_ = px_ = x; cy_ = py_ = y; }

void InputSystem::release_keyboard() { release_src(SRC_KBM); }

void InputSystem::release_all() {
    // emit RELEASED for everything held so game state machines close cleanly
    while (held_count_ > 0) {
        const Held& h = held_[held_count_ - 1];
        if (h.direct != 0xFFFF) release_direct(h.direct, h.src);
        else release_code(h.code, h.src);
    }
    released_ |= buttons_; buttons_ = 0;
    for (Pad& p : pads_) { for (bool& d : p.down) d = false; p.stick[0][0] = p.stick[0][1] = p.stick[1][0] = p.stick[1][1] = 0.f; }
    for (Zone& z : zones_) { z.held = z.moved = false; z.kx = z.ky = z.ex = z.ey = 0.f; }
    dragx_ = dragy_ = 0.f;
    tap_n_ = 0;
    free_n_ = 0;
    touch_ptr_down_ = touch_pressed_ = false;
    for (u32& n : nav_down_) n = 0;
    mdx_ = mdy_ = 0.f;                   // motion from before the focus left is not this frame's
}

// ---- gamepads ----------------------------------------------------------------------
void InputSystem::feed_pad_connected(int pad, bool on, int family) {
    if (pad < 0 || pad >= int(MAX_PADS)) return;
    Pad& p = pads_[pad];
    if (!on) {
        release_src(u8(SRC_PAD0 + pad));                    // unplugged: exactly what it held lets go
        p = Pad{};
        return;
    }
    p.on = true; p.family = family;
}

// ---- the player's pad tuning ----------------------------------------------------------
namespace {
float clampf(float v, float lo, float hi) { return v != v ? lo : v < lo ? lo : v > hi ? hi : v; }
// a trigger's travel past its deadzone, rescaled to 0..1
float shape_trigger(float dz, float v) {
    if (v <= dz) return 0.f;
    if (dz <= 0.f) return v > 1.f ? 1.f : v;
    const float t = (v - dz) / (1.f - dz);
    return t > 1.f ? 1.f : t;
}
} // namespace
void InputSystem::shape_stick(const StickTuning& t, float& x, float& y) {
    const float m = std::sqrt(x * x + y * y);
    if (m < t.deadzone || m <= 0.f) { x = y = 0.f; return; }
    // (the defaults — deadzone 0.2, outer 1, curve 1 — are the pre-tuning deadzone, op for op)
    float r = ((m > t.outer ? t.outer : m) - t.deadzone) / (t.outer - t.deadzone);
    if (t.curve != 1.f) r = std::pow(r, t.curve);
    const float k = r / m;
    x *= k; y *= k;
}
void InputSystem::pad_set_tuning(const PadTuning& in) {
    PadTuning t = in;
    for (StickTuning& s : t.stick) {
        s.deadzone = clampf(s.deadzone, 0.f, 0.9f);
        s.outer = clampf(s.outer, s.deadzone + 0.05f, 1.f);
        s.curve = clampf(s.curve, 0.2f, 5.f);
        s.sensitivity = clampf(s.sensitivity, 0.f, 20.f);
    }
    t.trigger_deadzone = clampf(t.trigger_deadzone, 0.f, 0.9f);
    t.trigger_press = clampf(t.trigger_press, t.trigger_deadzone + 0.05f, 1.f);
    if (t.trigger_press < 0.2f) t.trigger_press = 0.2f;   // its release is 0.15 below
    tuning_ = t;
}
float InputSystem::trigger(int which) const {
    if (which < 0 || which > 1) return 0.f;
    float best = 0.f;
    for (const Pad& p : pads_) if (p.on) { const float v = shape_trigger(tuning_.trigger_deadzone, p.trig[which]); if (v > best) best = v; }
    return best;
}

void InputSystem::feed_pad_button(int pad, int index, float value) {
    if (pad < 0 || pad >= int(MAX_PADS) || index < 0 || index > 15) return;   // 16 (Home) is the OS's
    Pad& p = pads_[pad];
    p.on = true;
    const u8 src = u8(SRC_PAD0 + pad);
    const u32 code = pad_button_code(index);
    if (value >= PAD_WAKE) { note_device(DEV_PAD); pad_family_ = p.family; }
    // the TRIGGERS (6 LT, 7 RT) are analog: the player's deadzone shapes their value and
    // trigger_press is where they press (the defaults: no deadzone, BUTTON_PRESS / _RELEASE)
    float press = BUTTON_PRESS, release = BUTTON_RELEASE;
    if (index == 6 || index == 7) {
        p.trig[index - 6] = value;
        value = shape_trigger(tuning_.trigger_deadzone, value);
        if (tuning_.trigger_press != BUTTON_PRESS) { press = tuning_.trigger_press; release = press - 0.15f; }
    }
    if (!p.down[index]) {
        if (value >= press) { p.down[index] = true; press_code(code, src, value); }
    } else if (value < release) {
        p.down[index] = false; release_code(code, src);
    } else set_code_value(code, src, value);
}

void InputSystem::feed_pad_axes(int pad, float lx, float ly, float rx, float ry) {
    if (pad < 0 || pad >= int(MAX_PADS)) return;
    Pad& p = pads_[pad];
    p.on = true;
    const u8 src = u8(SRC_PAD0 + pad);
    if (lx * lx + ly * ly >= PAD_WAKE * PAD_WAKE || rx * rx + ry * ry >= PAD_WAKE * PAD_WAKE) { note_device(DEV_PAD); pad_family_ = p.family; }
    shape_stick(tuning_.stick[0], lx, ly);        // the player's deadzone, outer and curve
    shape_stick(tuning_.stick[1], rx, ry);
    p.stick[0][0] = lx; p.stick[0][1] = ly; p.stick[1][0] = rx; p.stick[1][1] = ry;
    stick_codes(stick_dir_codes(0), src, lx, ly);
    stick_codes(stick_dir_codes(1), src, rx, ry);
}

void InputSystem::stick(int which, float* x, float* y) const {
    float bx = 0.f, by = 0.f, bm = 0.f;
    auto take = [&](float sx, float sy) { const float m = sx * sx + sy * sy; if (m > bm) { bm = m; bx = sx; by = sy; } };
    if (which == 0 || which == 1) {
        for (const Pad& p : pads_) if (p.on) take(p.stick[which][0], p.stick[which][1]);
        const u32 up = stick_dir_codes(which)[0];
        for (const Zone& z : zones_) if (z.live && z.held && z.z.kind == ZONE_STICK && z.z.codes[0] == up) take(z.ex, z.ey);
    }
    if (x) *x = bx;
    if (y) *y = by;
}

// ---- touch -------------------------------------------------------------------------
void InputSystem::zone_let_go(int slot) {
    Zone& z = zones_[slot];
    if (z.held) release_src(u8(SRC_ZONE0 + slot));
    z.held = z.moved = false;
    z.kx = z.ky = z.ex = z.ey = 0.f;
}
// the first zone that wants a contact landing here, taken (-1 none)
int InputSystem::zone_take(u32 id, float x, float y, bool under) {
    for (u32 s = 0; s < MAX_TOUCH_ZONES; ++s) {
        Zone& z = zones_[s];
        const float* r = z.z.rect;
        if (!z.live || z.held || z.z.under_ui != under || x < r[0] || y < r[1] || x > r[0] + r[2] || y > r[1] + r[3]) continue;
        z.held = true; z.contact = id;
        z.x0 = z.lx = x; z.y0 = z.ly = y; z.t0 = now_ms_; z.order = ++touch_order_;
        z.moved = !z.z.taps;
        z.kx = z.ky = z.ex = z.ey = 0.f;
        if (z.z.kind == ZONE_BUTTON) press_direct(z.z.action, u8(SRC_ZONE0 + s));
        else if (z.z.kind == ZONE_STICK) {
            if (z.z.floating) { z.cx = x; z.cy = y; }
            else { z.cx = r[0] + r[2] * 0.5f; z.cy = r[1] + r[3] * 0.5f; feed_touch(id, TOUCH_MOVE, x, y); }
        }
        return int(s);
    }
    return -1;
}
int InputSystem::feed_touch_under(u32 id, float x, float y) {
    const int s = zone_take(id, x, y, true);
    if (s < 0) return -1;
    for (u32 i = 0; i < free_n_; ++i) if (free_[i].id == id) { free_[i] = free_[--free_n_]; break; }
    return s;
}
int InputSystem::feed_touch(u32 id, u8 phase, float x, float y) {
    if (phase == TOUCH_DOWN) {
        note_device(DEV_TOUCH);
        if (const int s = zone_take(id, x, y, false); s >= 0) return s;
        if (free_n_ < MAX_FREE_TOUCHES) free_[free_n_++] = { id, x, y };
        return -1;
    }
    for (u32 s = 0; s < MAX_TOUCH_ZONES; ++s) {
        Zone& z = zones_[s];
        if (!z.live || !z.held || z.contact != id) continue;
        if (phase == TOUCH_MOVE) {
            if (z.z.kind == ZONE_BUTTON) return int(s);     // a button stays pressed while the finger is on it
            if (!z.moved) {
                const float dx = x - z.x0, dy = y - z.y0;
                if (dx * dx + dy * dy < TAP_SLOP_PX * TAP_SLOP_PX) return int(s);
                z.moved = true;
                z.lx = x; z.ly = y;                         // (a drag starts here: no jump by the slop)
            }
            if (z.z.kind == ZONE_DRAG) {
                dragx_ += x - z.lx; dragy_ += y - z.ly;
                z.lx = x; z.ly = y;
                return int(s);
            }
            const float t = z.z.travel > 1.f ? z.z.travel : 1.f;
            float kx = (x - z.cx) / t, ky = (y - z.cy) / t;
            const float m = std::sqrt(kx * kx + ky * ky);
            if (m > 1.f) { kx /= m; ky /= m; }
            z.kx = kx; z.ky = ky;
            float ex = kx, ey = ky;
            deadzone(0.15f, ex, ey);                          // a thumb's tremor is not a push
            z.ex = ex; z.ey = ey;
            stick_codes(z.z.codes, u8(SRC_ZONE0 + s), ex, ey);
            return int(s);
        }
        // up or cancel: let go (one the OS took is no tap)
        if (phase == TOUCH_UP && z.z.taps && z.z.kind != ZONE_BUTTON && !z.moved && tap_n_ < MAX_TAPS)
            taps_[tap_n_++] = { z.x0, z.y0, float(now_ms_ - z.t0) };
        zone_let_go(int(s));
        return int(s);
    }
    for (u32 i = 0; i < free_n_; ++i) {
        if (free_[i].id != id) continue;
        if (phase == TOUCH_MOVE) { free_[i].x = x; free_[i].y = y; }
        else free_[i] = free_[--free_n_];
        break;
    }
    return -1;
}

void InputSystem::feed_touch_pointer(u8 phase, float x, float y) {
    static const u32 POINT = input_hash("TouchPoint");
    note_device(DEV_TOUCH);
    cx_ = x; cy_ = y;
    if (phase == TOUCH_DOWN && !touch_ptr_down_) { touch_ptr_down_ = touch_pressed_ = true; press_code(POINT, SRC_TOUCH_PTR, 1.f); }
    else if ((phase == TOUCH_UP || phase == TOUCH_CANCEL) && touch_ptr_down_) { touch_ptr_down_ = false; release_code(POINT, SRC_TOUCH_PTR); }
}

void InputSystem::touch_zone_set(int slot, const TouchZone& nz) {
    if (slot < 0 || slot >= int(MAX_TOUCH_ZONES)) return;
    Zone& z = zones_[slot];
    // a zone that changes what it IS lets go of its contact; one that only moves keeps it
    if (z.live && z.held && (z.z.kind != nz.kind || z.z.action != nz.action || std::memcmp(z.z.codes, nz.codes, sizeof(nz.codes)) != 0))
        zone_let_go(slot);
    z.z = nz;
    z.live = true;
}
void InputSystem::touch_zone_clear(int slot) {
    if (slot < 0 || slot >= int(MAX_TOUCH_ZONES)) return;
    Zone& z = zones_[slot];
    if (z.held) release_src(u8(SRC_ZONE0 + slot));
    z = Zone{};
}
void InputSystem::touch_zones_clear() { for (u32 s = 0; s < MAX_TOUCH_ZONES; ++s) touch_zone_clear(int(s)); }
bool InputSystem::touch_zone_state(int slot, float* cx, float* cy, float* kx, float* ky, bool* down) const {
    if (slot < 0 || slot >= int(MAX_TOUCH_ZONES) || !zones_[slot].live) return false;
    const Zone& z = zones_[slot];
    if (cx) *cx = z.cx;
    if (cy) *cy = z.cy;
    if (kx) *kx = z.kx;
    if (ky) *ky = z.ky;
    if (down) *down = z.held;
    return true;
}
bool InputSystem::touch_resting(TouchTap* out) const {
    const Zone* best = nullptr;
    for (const Zone& z : zones_)
        if (z.live && z.held && z.z.taps && z.z.kind != ZONE_BUTTON && !z.moved && (!best || z.order > best->order)) best = &z;
    if (best && out) *out = { best->x0, best->y0, float(now_ms_ - best->t0) };
    return best != nullptr;
}
bool InputSystem::touch_at(u32 i, u32* id, float* x, float* y) const {
    if (i >= free_n_) return false;
    if (id) *id = free_[i].id;
    if (x) *x = free_[i].x;
    if (y) *y = free_[i].y;
    return true;
}

// ---- the navigation layer ------------------------------------------------------------
void InputSystem::nav_bind(u32 code, u8 verb) {
    if (verb >= NAVV_COUNT) return;
    for (u32 i = 0; i < nav_bind_n_; ++i) if (nav_binds_[i].code == code) { nav_binds_[i].verb = verb; return; }
    if (nav_bind_n_ < MAX_NAV_BINDINGS) nav_binds_[nav_bind_n_++] = { code, verb };
}
void InputSystem::nav_bind_defaults() {
    nav_bind_n_ = 0;
    const struct { const char* code; u8 verb; } D[] = {
        { "PadUp", NAVV_UP }, { "PadDown", NAVV_DOWN }, { "PadLeft", NAVV_LEFT }, { "PadRight", NAVV_RIGHT },
        { "PadLStickUp", NAVV_UP }, { "PadLStickDown", NAVV_DOWN }, { "PadLStickLeft", NAVV_LEFT }, { "PadLStickRight", NAVV_RIGHT },
        { "ArrowUp", NAVV_UP }, { "ArrowDown", NAVV_DOWN }, { "ArrowLeft", NAVV_LEFT }, { "ArrowRight", NAVV_RIGHT },
        { "PadA", NAVV_ACCEPT }, { "Enter", NAVV_ACCEPT }, { "NumpadEnter", NAVV_ACCEPT },
        { "PadB", NAVV_BACK }, { "Backspace", NAVV_BACK },
        { "PadLB", NAVV_TAB_PREV }, { "PadRB", NAVV_TAB_NEXT }, { "PageUp", NAVV_TAB_PREV }, { "PageDown", NAVV_TAB_NEXT },
        { "PadX", NAVV_ALT1 }, { "PadY", NAVV_ALT2 }, { "PadView", NAVV_LEAVE } };
    for (const auto& d : D) nav_bind(input_hash(d.code), d.verb);
}
bool InputSystem::nav_binding(u32 i, u32* code, u8* verb) const {
    if (i >= nav_bind_n_) return false;
    if (code) *code = nav_binds_[i].code;
    if (verb) *verb = nav_binds_[i].verb;
    return true;
}
bool InputSystem::nav_pressed(u8 v) const { return v < NAVV_COUNT && (nav_pressed_ >> v & 1u); }
bool InputSystem::nav_held(u8 v) const { return v < NAVV_COUNT && nav_down_[v] > 0; }

// ---- the frame -----------------------------------------------------------------------
void InputSystem::swap_frame(double now_ms) {
    if (now_ms >= 0.0) {
        now_ms_ = now_ms;
        // the frame's length, for absolute axes: clamped like the engine's frame (a tab that
        // slept is not a stick held for a minute)
        float s = last_swap_ms_ >= 0.0 ? float((now_ms - last_swap_ms_) / 1000.0) : 0.f;
        frame_s_ = s < 0.f ? 0.f : (s > 0.1f ? 0.1f : s);
        last_swap_ms_ = now_ms;
    }
    fmdx_ = mdx_; fmdy_ = mdy_; mdx_ = mdy_ = 0.f;
    fdragx_ = dragx_; fdragy_ = dragy_; dragx_ = dragy_ = 0.f;
    for (u32 i = 0; i < tap_n_; ++i) ftaps_[i] = taps_[i];
    ftap_n_ = tap_n_; tap_n_ = 0;
    lock_lost_ = lock_lost_pending_; lock_lost_pending_ = false;
    InputEvent* t = current_;
    current_ = pending_;
    current_count_ = pending_count_;
    pending_ = t;
    pending_count_ = 0;
    route_frame();
    fdx_ = cx_ - px_; fdy_ = cy_ - py_;
    px_ = cx_; py_ = cy_;
    fpressed_ = pressed_; freleased_ = released_; pressed_ = released_ = 0;
    fwheel_ = wheel_; wheel_ = 0;
    ftouch_pressed_ = touch_pressed_; touch_pressed_ = false;
    // the nav verbs: what went down since the last frame, and the directions' AUTO-REPEAT
    // (first after nav_first_, then every nav_every_, while held)
    nav_pressed_ = nav_pending_;
    for (u32 v = 0; v <= NAVV_RIGHT; ++v) {
        if (nav_pending_ >> v & 1u) { nav_next_[v] = now_ms_ + nav_first_; continue; }
        if (nav_down_[v] == 0) { nav_next_[v] = 0.0; continue; }
        if (nav_next_[v] > 0.0 && now_ms_ >= nav_next_[v]) {
            nav_pressed_ |= 1u << v;
            nav_next_[v] += nav_every_;
            if (nav_next_[v] < now_ms_) nav_next_[v] = now_ms_ + nav_every_;
        }
    }
    nav_pending_ = 0;
}

bool InputSystem::code_held(u32 code) const {
    for (u32 k = 0; k < held_count_; ++k) if (held_[k].code == code && held_[k].direct == 0xFFFF) return true;
    return false;
}

bool InputSystem::held(u16 action) const { return value(action) > 0.f; }

float InputSystem::value(u16 action) const {
    float best = 0.f;
    for (u32 k = 0; k < held_count_; ++k) {
        const Held& h = held_[k];
        if (!h.act) continue;
        bool mine = h.direct == action;
        if (!mine && h.direct == 0xFFFF)
            for (u32 i = 0; i < binding_count_; ++i)
                if (bindings_[i].code == h.code && bindings_[i].action == action) { mine = true; break; }
        if (mine) { const float v = h.value > 0.f ? h.value : 1e-6f; if (v > best) best = v; }
    }
    return best;
}

// ---- axes ---------------------------------------------------------------------
bool InputSystem::is_axis_code(u32 code) { return axis_index(code) >= 0; }

void InputSystem::axis_set_scale(u16 action, float per_count, float per_second) {
    if (action >= MAX_ACTIONS) return;
    AxisRec& r = axes_[action];
    r.per_count = per_count; r.per_second = per_second; r.scaled = true;
}
void InputSystem::axis_set_player(u16 action, float sensitivity, bool invert) {
    if (action >= MAX_ACTIONS) return;
    if (!(sensitivity >= 0.f)) sensitivity = 0.f;        // NaN and negatives: off, never flipped
    if (sensitivity > 100.f) sensitivity = 100.f;
    axes_[action].sensitivity = sensitivity;
    axes_[action].invert = invert;
}
void InputSystem::axis_reset(u16 action) { if (action < MAX_ACTIONS) axes_[action] = AxisRec{}; }
InputSystem::AxisTuning InputSystem::axis_tuning(u16 action) const {
    AxisTuning t;
    if (action >= MAX_ACTIONS) return t;
    const AxisRec& r = axes_[action];
    t.per_count = r.per_count; t.per_second = r.per_second; t.sensitivity = r.sensitivity; t.invert = r.invert;
    return t;
}
bool InputSystem::is_axis(u16 action) const {
    if (action >= action_count_) return false;
    if (axes_[action].scaled) return true;
    for (u32 i = 0; i < binding_count_; ++i)
        if (bindings_[i].action == action && axis_index(bindings_[i].code) >= 0) return true;
    return false;
}
float InputSystem::axis(u16 action) const {
    if (action >= action_count_) return 0.f;
    float rel = 0.f, abs_ = 0.f;
    for (u32 i = 0; i < binding_count_; ++i) {
        if (bindings_[i].action != action) continue;
        const int k = axis_index(bindings_[i].code);
        if (k < 0) continue;
        if (k == AX_MOUSE_X) { rel += fmdx_; continue; }
        if (k == AX_MOUSE_Y) { rel += fmdy_; continue; }
        const int which = k >= AX_RSTICK_X ? 1 : 0;
        // the UI holds the controller and reads this stick: it is the UI's, as its buttons are
        if (nav_active_) {
            bool nav = false;
            for (int d = 0; d < 4 && !nav; ++d) nav = nav_verb_of(stick_dir_codes(which)[d]) >= 0;
            if (nav) continue;
        }
        float x, y;
        stick(which, &x, &y);
        // the player's look tuning for this stick (PadTuning: the axis output only)
        const StickTuning& st = tuning_.stick[which];
        const bool horiz = (k == AX_LSTICK_X || k == AX_RSTICK_X);
        const float v = (horiz ? x : y) * st.sensitivity;
        abs_ += (horiz ? st.invert_x : st.invert_y) ? -v : v;
    }
    const AxisRec& r = axes_[action];
    const float v = (rel * r.per_count + abs_ * r.per_second * frame_s_) * r.sensitivity;
    return r.invert ? -v : v;
}
float InputSystem::axis_in(InputContext c, u16 action) const {
    return (slot_of(c) >= 0 && would_route(action) == c) ? axis(action) : 0.f;
}

// ---- contexts ----------------------------------------------------------------
int InputSystem::slot_of(InputContext c) const {
    if (c == 0 || c == DROPPED) return -1;
    const u32 slot = (c & 0xFFu) - 1u;
    if (slot >= MAX_CONTEXTS) return -1;
    const Context& x = ctx_[slot];
    return (x.live && x.gen == (c >> 8)) ? int(slot) : -1;
}

InputContext InputSystem::context_push(const char* name, bool modal) {
    for (u32 i = 0; i < MAX_CONTEXTS; ++i) {
        Context& x = ctx_[i];
        if (x.live) continue;
        x.live = true; x.modal = modal; x.order = ++ctx_order_;
        x.claims[0] = x.claims[1] = 0;
        std::strncpy(x.name, name ? name : "", sizeof(x.name) - 1);
        x.name[sizeof(x.name) - 1] = 0;
        return (x.gen << 8) | (i + 1u);
    }
    return 0;
}

void InputSystem::context_remove(InputContext c) {
    const int s = slot_of(c);
    if (s < 0) return;
    // what it owns is dropped, not handed down: the rest of the hold is no one's
    for (u32 a = 0; a < MAX_ACTIONS; ++a) if (owner_[a] == c) owner_[a] = DROPPED;
    for (u32 i = 0; i < current_count_; ++i) if (routed_[i] == c) routed_[i] = 0;
    Context& x = ctx_[s];
    x.live = false; ++x.gen; x.claims[0] = x.claims[1] = 0;
}

void InputSystem::context_raise(InputContext c) {
    const int s = slot_of(c);
    if (s < 0) return;
    if (ctx_[s].order == ctx_order_) return;                // already on top
    ctx_[s].order = ++ctx_order_;
}

void InputSystem::context_claim(InputContext c, u16 action, bool on) {
    const int s = slot_of(c);
    if (s < 0 || action >= MAX_ACTIONS) return;
    const u64 bit = 1ull << (action & 63u);
    if (on) ctx_[s].claims[action >> 6] |= bit; else ctx_[s].claims[action >> 6] &= ~bit;
}

bool InputSystem::context_live(InputContext c) const { return slot_of(c) >= 0; }
const char* InputSystem::context_name(InputContext c) const { const int s = slot_of(c); return s < 0 ? "" : ctx_[s].name; }

InputContext InputSystem::context_top() const {
    int best = -1;
    for (u32 i = 0; i < MAX_CONTEXTS; ++i)
        if (ctx_[i].live && (best < 0 || ctx_[i].order > ctx_[best].order)) best = int(i);
    return best < 0 ? 0 : ((ctx_[best].gen << 8) | u32(best + 1));
}

// The context a PRESS of `action` would be routed to right now: the topmost claimer, unless a
// modal context above it swallows it. Axes have no press, so this is how they are routed.
InputContext InputSystem::would_route(u16 action) const {
    if (action >= MAX_ACTIONS) return 0;
    int best = -1;
    u32 best_order = 0;
    // the highest-ordered context that either claims the action or is modal
    for (u32 i = 0; i < MAX_CONTEXTS; ++i) {
        const Context& x = ctx_[i];
        if (!x.live) continue;
        const bool claims = (x.claims[action >> 6] >> (action & 63u)) & 1u;
        if (!claims && !x.modal) continue;
        if (best < 0 || x.order > best_order) { best = int(i); best_order = x.order; }
    }
    if (best < 0) return 0;
    const Context& x = ctx_[best];
    if (!((x.claims[action >> 6] >> (action & 63u)) & 1u)) return 0;   // a modal one swallowed it
    return (x.gen << 8) | u32(best + 1);
}

void InputSystem::route_frame() {
    // the live contexts, top first
    int order[MAX_CONTEXTS]; int n = 0;
    for (u32 i = 0; i < MAX_CONTEXTS; ++i) if (ctx_[i].live) order[n++] = int(i);
    for (int i = 1; i < n; ++i)
        for (int j = i; j > 0 && ctx_[order[j]].order > ctx_[order[j - 1]].order; --j) { const int t = order[j]; order[j] = order[j - 1]; order[j - 1] = t; }
    for (u32 e = 0; e < current_count_; ++e) {
        const InputEvent& ev = current_[e];
        routed_[e] = 0;
        if (ev.action >= MAX_ACTIONS) continue;
        if (ev.type == EV_PRESSED) {
            InputContext to = 0;
            for (int k = 0; k < n; ++k) {
                const Context& x = ctx_[order[k]];
                const InputContext h = (x.gen << 8) | u32(order[k] + 1);
                if (x.claims[ev.action >> 6] >> (ev.action & 63u) & 1u) { to = h; break; }
                if (x.modal) { to = DROPPED; break; }          // a modal context swallows it
            }
            routed_[e] = to == DROPPED ? 0 : to;
            owner_[ev.action] = to;
        } else {
            const InputContext o = owner_[ev.action];
            routed_[e] = (o == DROPPED) ? 0 : o;
            // the release ends the hold, unless another bound code still holds the action
            if (!held(ev.action)) owner_[ev.action] = 0;
        }
    }
}

InputContext InputSystem::routed_to(u32 i) const {
    if (i >= current_count_) return 0;
    const InputContext c = routed_[i];
    return slot_of(c) >= 0 ? c : 0;
}
bool InputSystem::pressed_in(InputContext c, u16 action) const {
    if (slot_of(c) < 0) return false;
    for (u32 i = 0; i < current_count_; ++i)
        if (current_[i].action == action && current_[i].type == EV_PRESSED && routed_[i] == c) return true;
    return false;
}
bool InputSystem::released_in(InputContext c, u16 action) const {
    if (slot_of(c) < 0) return false;
    for (u32 i = 0; i < current_count_; ++i)
        if (current_[i].action == action && current_[i].type == EV_RELEASED && routed_[i] == c) return true;
    return false;
}
bool InputSystem::held_in(InputContext c, u16 action) const {
    return action < MAX_ACTIONS && slot_of(c) >= 0 && owner_[action] == c && held(action);
}
float InputSystem::value_in(InputContext c, u16 action) const {
    return held_in(c, action) ? value(action) : 0.f;
}
InputContext InputSystem::owner_of(u16 action) const {
    if (action >= MAX_ACTIONS) return 0;
    const InputContext o = owner_[action];
    return slot_of(o) >= 0 ? o : 0;
}

} // namespace bliss
