// Bliss Engine — input system (generic-event model).
//
// The engine does exactly one thing with input: map raw device codes to
// game-registered ACTIONS and deliver generic PRESSED / RELEASED events.
// No gestures, no modifier syntax, no click-vs-drag — all of that is game
// logic, built game-side from these primitives plus the helpers below
// (cursor position, per-frame cursor delta, held state).
//
//   bind("KeyW" → Forward)          W down  → Forward PRESSED
//                                   W up    → Forward RELEASED
//   bind("Wheel" → Zoom)            notch   → Zoom PRESSED, value = ±delta
//
// A binding is exactly code → action, nothing else — and each code binds to
// AT MOST ONE action (bind() replaces): dual-use keys are the game
// function's own logic (StopOrBack decides by selection state), never two
// bindings. A function may have several inputs. Wheel delta rides in
// `value` because the DEVICE produced it — bindings carry no config data. Codes are FNV-1a hashes of DOM-style strings ("KeyW",
// "MouseLeft", "Wheel") — both sides hash identically, no tables to sync.
//
// INPUT CONTEXTS (2026-10-03): who an action belongs to right now. A game is
// several things that want the same keys at different moments — walking, a
// vehicle, a menu, a map — and an action read straight off events()/held()
// belongs to all of them at once, so each one has to guess whether a click is
// its own. (Fallen Empire's captain stood up from the gunner seat and every
// click fired their pistol.) A context is one of those things: it is pushed
// when it starts wanting input, CLAIMS the actions it handles, and is removed
// when it stops. Routing, done once per frame in swap_frame():
//   - a PRESSED goes to the topmost context that claims its action; a MODAL
//     context takes every press that reaches it, claimed or not (and drops
//     what it does not claim), so nothing beneath sees it;
//   - the context that took the press OWNS the action until its RELEASED, which
//     goes to the owner and nowhere else; held_in() is held AND owned;
//   - removing a context drops what it owns: the rest of that hold belongs to
//     no one, so the context that is now on top never sees a button that was
//     pressed for something else — it waits for a fresh press;
//   - pushing a context does not take a held action from its owner.
// A press that no context takes is unrouted (routed_to() is 0). Without any
// contexts nothing changes: events() and held() report everything, as before.
// Rebinding is untouched: contexts route ACTIONS, the table binds codes to them.
//
// DEVICES (2026-10-05, docs: Fallen Empire touch-and-controller-design.md). Three
// more sources feed the same codes-to-actions table:
//   - GAMEPADS (the W3C standard mapping): buttons are codes "PadA".."PadRight",
//     the sticks are DIRECTION codes "PadLStickUp".. with a radial deadzone. A
//     code carries an ANALOG VALUE (a key is 1): value(action) is how far it is
//     pushed, and the raw stick vector is stick().
//   - TOUCH: a contact that starts in a VIRTUAL ZONE the game laid out is that
//     zone's until it lifts — a virtual stick emits the pad's stick codes, a
//     virtual button presses its action. Any other contact is a FREE touch: the
//     shell offers it to the UI, and if the UI declines, it is the pointer
//     (code "TouchPoint", never "MouseLeft", so a tap is not a click-to-fire).
//     A DRAG ZONE reads relative motion (touch_drag_x/y: turning a view); a zone with
//     `taps` tells a finger that stayed where it landed from one that moved, and a
//     zone `under_ui` is offered only what the UI declined, so it may fill the screen.
//   - the DEVICE IN USE: the last device that did something real (a key, a mouse
//     that travelled, a touch, a pad past its drift). A game switches what it
//     shows on it.
//
// THE NAVIGATION LAYER. UI navigation is not a gameplay action: it has its own
// small vocabulary (NavVerb) and its OWN binding table, beside the action table.
// Its verbs are always reported; while the UI HOLDS THE CONTROLLER
// (nav_set_active), the codes the nav table reads stop producing actions — the
// UI eats them, exactly as a focused text field eats keystrokes. A press keeps
// the meaning it had when it went down until it comes up. One code still binds
// to at most one action and at most one nav verb: two layers, not two bindings.
//
// AXES (2026-11-25). Some inputs are not pressed, they are MOVED: a mouse turning a
// first-person view, a stick steering a camera. Six AXIS CODES bind to actions like any
// other code (one code, one action):
//   RELATIVE  "MouseX" "MouseY"           pointer motion (movementX/Y, CSS px). It keeps
//                                          counting while the pointer is LOCKED and the cursor
//                                          stands still — that is what mouse-look is.
//   ABSOLUTE  "PadLStickX" "PadLStickY"   a stick's position after the deadzone, -1..1, y
//             "PadRStickX" "PadRStickY"   down (the pads' and the virtual sticks': stick()).
// axis(action) is the frame's signed amount: relative codes give delta x per_count, absolute
// ones position x per_second x the frame's seconds — so a mouse and a stick turn the same
// camera, each at its natural rate — times the player's sensitivity, negated when inverted.
// per_count / per_second are the PROJECT's (its action table); sensitivity / invert are the
// PLAYER's (a settings screen; the shell keeps them like key rebinds). Axis codes press
// nothing: no events, and held()/value() never see them.
//
// THE PLAYER'S PAD TUNING (2026-11-28). How a stick and a trigger FEEL is the player's, set on a
// settings screen and kept by the shell like key rebinds (never sim state, never on the wire: a
// tuning changes what this machine's pad produces, and what it produces reaches the sim only as
// the commands the game sends, so lockstep cannot tell). Per stick (0 left, 1 right):
//   deadzone     radial, of the full throw: inside it the stick is centred (default 0.20)
//   outer        the throw at which the stick counts as fully pushed (1 = the rim); past
//                `deadzone` the magnitude is rescaled to 0..1 over deadzone..outer
//   curve        the response: that 0..1 magnitude raised to `curve` (1 linear; 2 gentle near
//                the centre for fine aim; 0.5 eager). The direction is kept.
//   sensitivity, invert_x, invert_y    the stick's AXIS output only (axis() of its absolute
//                codes, "PadRStickX".. — the look), on top of the action's own player
//                sensitivity / invert: the pad's look tuned apart from the mouse's. The
//                stick's direction codes and stick() are not inverted (menus, walking).
// Per trigger pair: `trigger_deadzone` (a resting trigger's drift: below it, 0; above, rescaled
// to 0..1) and `trigger_press` (the travel at which "PadLT"/"PadRT" press; they release 0.15
// below it). trigger(which) is the analog travel after the deadzone, pressed or not.
// The defaults are exactly the behaviour before tuning existed.
//
// POINTER LOCK (2026-11-25). The game ASKS for it; the shell performs it, because only a
// browser can, and a browser grants it only just after the player pressed something and takes
// it back on Escape, a tab switch or a blur. A lock that ends WITHOUT THE GAME ASKING clears
// the request and is reported for one frame (pointer_lock_lost), so the game shows its pause
// screen and asks again when it wants the pointer back.
#pragma once

#include "../core/bliss.h"

namespace bliss {

inline u32 input_hash(const char* s) {
    u32 h = 2166136261u;
    while (*s) h = (h ^ u8(*s++)) * 16777619u;
    return h;
}

enum : u8 { EV_PRESSED = 0, EV_RELEASED = 1 };

struct InputEvent {
    u16 action;
    u8 type;         // EV_PRESSED / EV_RELEASED
    float value;     // wheel delta on wheel-bound actions; an analog code's value at the press; else 1/0
};

// A context handle: 0 is none; a removed context's handle goes stale and is
// refused by every call (the slot carries a generation).
using InputContext = u32;

enum InputDevice : u8 { DEV_KBM = 0, DEV_TOUCH = 1, DEV_PAD = 2 };
enum : u8 { TOUCH_DOWN = 0, TOUCH_MOVE = 1, TOUCH_UP = 2, TOUCH_CANCEL = 3 };
enum : u8 { ZONE_STICK = 0, ZONE_BUTTON = 1, ZONE_DRAG = 2 };

// The nav layer's verbs (see the header).
enum NavVerb : u8 {
    NAVV_UP = 0, NAVV_DOWN, NAVV_LEFT, NAVV_RIGHT,   // snap focus
    NAVV_ACCEPT, NAVV_BACK,                          // activate / go back
    NAVV_TAB_PREV, NAVV_TAB_NEXT,                    // previous / next tab or page
    NAVV_ALT1, NAVV_ALT2,                            // a screen's two extra buttons
    NAVV_LEAVE,                                      // give the controller back to the game
    NAVV_COUNT
};
const char* nav_verb_name(u8 v);                     // "Up", "Accept", ...; "" out of range

// A VIRTUAL CONTROL the game lays out on a touch screen. Presentation: never saved,
// hashed or put on the wire; the game rewrites it whenever its layout changes.
struct TouchZone {
    u8    kind = ZONE_STICK;
    float rect[4] = {};          // where a contact may START: x, y, w, h (CSS px)
    float travel = 60.f;         // stick: the knob's travel radius, CSS px
    bool  floating = true;       // stick: the centre is where the thumb lands, not the rect's centre
    u32   codes[4] = {};         // stick: the up, down, left, right codes it emits (e.g. PadLStickUp..)
    u16   action = 0xFFFF;       // button: the ACTION it presses
    bool  under_ui = false;      // offered a contact only once the UI has declined it (feed_touch_under)
    bool  taps = false;          // stick, drag: nothing moves until the finger has travelled TAP_SLOP_PX; one
                                 // that lifts before that is a touch_tap
};
// A finger that lifted where it landed, and how long it rested there: the game says what is a tap
// and what is a hold. Milliseconds by the frames' clock (swap_frame), so 0 within one frame.
struct TouchTap { float x = 0.f, y = 0.f, ms = 0.f; };

class InputSystem {
public:
    // Names are registered once per page and keep their id (game_actions.h): every
    // table a page has loaded (the built-in one, a project's) shares this space.
    static constexpr u32 MAX_ACTIONS = 128;
    static constexpr u32 MAX_BINDINGS = 192;
    static constexpr u32 MAX_EVENTS = 128;
    static constexpr u32 NAME_LEN = 28;
    static constexpr u32 MAX_HELD = 96;
    static constexpr u32 MAX_PADS = 4;
    static constexpr u32 MAX_TOUCH_ZONES = 24;
    static constexpr u32 MAX_FREE_TOUCHES = 10;
    static constexpr u32 MAX_TAPS = 8;
    static constexpr float TAP_SLOP_PX = 10.f;   // a finger is not still: less than this is no drag
    static constexpr u32 MAX_NAV_BINDINGS = 64;
    // the stick deadzone (radial, of the full throw) and the direction codes' hysteresis
    static constexpr float STICK_DEADZONE = 0.20f;
    static constexpr float DIR_PRESS = 0.35f, DIR_RELEASE = 0.25f;
    static constexpr float BUTTON_PRESS = 0.5f, BUTTON_RELEASE = 0.35f;
    // a device counts as IN USE past these (no drift, no jitter)
    static constexpr float PAD_WAKE = 0.5f, MOUSE_WAKE_PX = 4.f;

    InputSystem();

    // ---- setup (from the game's action table / Controls.be) ----
    u16 register_action(const char* name);        // idempotent by name; 0xFFFF when full
    u32 action_count() const { return action_count_; }
    const char* action_name(u16 id) const;
    void clear_bindings() { binding_count_ = 0; }
    void bind(u32 code_hash, u16 action);   // replaces any binding on this code

    // ---- raw device feed (shell forwards verbatim) ----
    void feed_key(u32 code, bool down);
    void feed_button(int button, bool down, float x, float y);   // 0/1/2
    void feed_move(float x, float y);
    void feed_wheel(float dy);
    void release_all();                  // focus loss: every device lets go
    void release_keyboard();             // a UI text field took the keyboard: every key it held lets go
    // GAMEPADS (the shell polls once per frame, before the frame). `index` is the W3C
    // standard mapping's button index 0..16; `value` 0..1 (the triggers are analog).
    void feed_pad_button(int pad, int index, float value);
    void feed_pad_axes(int pad, float lx, float ly, float rx, float ry);   // -1..1, y down
    void feed_pad_connected(int pad, bool on, int family);  // off releases what it held
    int  pad_family() const { return pad_family_; }          // 0 generic/Xbox, 1 PlayStation, 2 Nintendo
    // TOUCH. Returns the zone that took the contact (>= 0), or -1: a free touch.
    int  feed_touch(u32 id, u8 phase, float x, float y);
    // A free touch the UI declined, offered to the zones `under_ui`: the zone that took it, or -1
    // (it stays free). Its moves and its end then go through feed_touch like any other's.
    int  feed_touch_under(u32 id, float x, float y);
    // A free touch the UI declined is the POINTER: it moves the cursor and presses
    // the code "TouchPoint" (phase TOUCH_DOWN / MOVE / UP).
    void feed_touch_pointer(u8 phase, float x, float y);
    // A touch the UI holds: the cursor is where the finger is (a game that reads a slider under it),
    // and nothing is pressed.
    void feed_touch_cursor(float x, float y) { cx_ = x; cy_ = y; }

    // ---- per-frame (engine) ----
    void swap_frame(double now_ms = -1.0);   // publish events; latch cursor delta; nav repeat

    // ---- game-side consumption ----
    const InputEvent* events() const { return current_; }
    u32 event_count() const { return current_count_; }
    bool held(u16 action) const;         // any bound code currently down (for the action)
    float value(u16 action) const;       // 0..1: the largest value among its held codes (a key is 1)
    float cursor_x() const { return cx_; }
    float cursor_y() const { return cy_; }
    float cursor_dx() const { return fdx_; }     // movement over last frame
    float cursor_dy() const { return fdy_; }
    void set_cursor(float x, float y);           // the game moves the cursor (a pad-driven reticle)
    // RAW DEVICE STATE, bound or not: mouse buttons 0 left / 1 middle / 2 right held now,
    // pressed or released during the last frame, the wheel's travel over the last frame, and
    // whether any raw code (input_hash("KeyF"), "ShiftLeft", ...) is down. For tools and
    // viewers that read the devices directly rather than through a game's action table.
    bool button_down(int b) const { return b >= 0 && b < 3 && (buttons_ >> b & 1u); }
    bool button_pressed(int b) const { return b >= 0 && b < 3 && (fpressed_ >> b & 1u); }
    bool button_released(int b) const { return b >= 0 && b < 3 && (freleased_ >> b & 1u); }
    // the pointer went down in the world during the last frame: the left button, or a finger no zone and no UI took
    bool pointer_pressed() const { return button_pressed(0) || ftouch_pressed_; }
    float wheel() const { return fwheel_; }
    bool code_held(u32 code) const;
    // The raw stick vector after the deadzone, -1..1 (y down): `which` 0 left, 1 right. The
    // largest among the pads and the virtual sticks that emit that stick's codes.
    void stick(int which, float* x, float* y) const;

    // ---- axes (see the header) ----
    struct AxisTuning {
        float per_count = 1.f;     // the project's: output per count of a relative code (a CSS px)
        float per_second = 1.f;    // the project's: output per second at full deflection
        float sensitivity = 1.f;   // the player's multiplier
        bool  invert = false;      // the player's
    };
    void feed_mouse_delta(float dx, float dy);          // the shell: movementX/Y, on every move
    void axis_set_scale(u16 action, float per_count, float per_second);   // the project's
    void axis_set_player(u16 action, float sensitivity, bool invert);     // the player's
    void axis_reset(u16 action);                        // back to 1, 1, 1, not inverted
    AxisTuning axis_tuning(u16 action) const;
    bool  is_axis(u16 action) const;                    // bound to an axis code, or given a scale
    float axis(u16 action) const;                       // this frame's signed amount
    float axis_in(InputContext c, u16 action) const;    // axis(), when c is where a press of it would go
    float mouse_dx() const { return fmdx_; }            // relative motion over the last frame, bound or not
    float mouse_dy() const { return fmdy_; }
    float frame_seconds() const { return frame_s_; }    // the last frame's length (swap_frame clocks), <= 0.1
    static bool is_axis_code(u32 code);

    // ---- the player's pad tuning (see the header) ----
    struct StickTuning {
        float deadzone = STICK_DEADZONE;
        float outer = 1.f;
        float curve = 1.f;
        float sensitivity = 1.f;
        bool  invert_x = false, invert_y = false;
    };
    struct PadTuning {
        StickTuning stick[2];
        float trigger_deadzone = 0.f;
        float trigger_press = BUTTON_PRESS;
    };
    void pad_set_tuning(const PadTuning& t);            // clamped into sane ranges
    const PadTuning& pad_tuning() const { return tuning_; }
    void pad_reset_tuning() { tuning_ = PadTuning{}; }
    // the analog travel of the left (0) / right (1) trigger after the deadzone, 0..1: the
    // largest among the connected pads, pressed or not (a throttle, a brake)
    float trigger(int which) const;
    // the shaping a stick's raw (x, y) goes through (deadzone, outer, curve): what
    // feed_pad_axes applies, for tools and tests
    static void shape_stick(const StickTuning& t, float& x, float& y);

    // ---- pointer lock (see the header) ----
    void pointer_lock_request(bool on) { lock_want_ = on; }   // the game: want the pointer / give it back
    bool pointer_lock_wanted() const { return lock_want_; }
    void feed_pointer_lock(bool locked);                // the shell: what the browser did (a refusal is false)
    bool pointer_locked() const { return locked_; }
    bool pointer_lock_lost() const { return lock_lost_; }     // last frame: ended without the game asking

    // ---- the device in use ----
    InputDevice device() const { return device_; }
    u32 device_serial() const { return device_serial_; }   // bumps on every change

    // ---- touch zones (the game's virtual controls) ----
    void touch_zone_set(int slot, const TouchZone& z);
    void touch_zone_clear(int slot);     // and lets go of the contact it holds
    void touch_zones_clear();
    // for drawing: the stick's centre and knob offset (-1..1), whether a contact holds it
    bool touch_zone_state(int slot, float* cx, float* cy, float* kx, float* ky, bool* down) const;
    // the drag zones' motion over the last frame, CSS px, all of them together
    float touch_drag_x() const { return fdragx_; }
    float touch_drag_y() const { return fdragy_; }
    // the fingers that lifted where they landed during the last frame (zones with `taps`)
    u32  touch_tap_count() const { return ftap_n_; }
    const TouchTap& touch_tap(u32 i) const { return ftaps_[i < ftap_n_ ? i : 0]; }
    // a finger resting on a zone with `taps`, not yet a drag: where, and for how long (a preview
    // of what a tap there would do). The newest one; false when there is none
    bool touch_resting(TouchTap* out) const;
    // free contacts (not a zone's): for a game's gestures (pinch, drag)
    u32  touch_count() const { return free_n_; }
    bool touch_at(u32 i, u32* id, float* x, float* y) const;

    // ---- the navigation layer (see the header) ----
    void nav_bind(u32 code, u8 verb);    // replaces any nav binding on this code
    void nav_clear_bindings() { nav_bind_n_ = 0; }
    void nav_bind_defaults();            // console conventions: D-pad/left stick/arrows, A/Enter, B/Backspace, LB/RB, X/Y, View
    u32  nav_binding_count() const { return nav_bind_n_; }
    bool nav_binding(u32 i, u32* code, u8* verb) const;
    void nav_set_active(bool on) { nav_active_ = on; }
    bool nav_active() const { return nav_active_; }
    bool nav_pressed(u8 verb) const;     // this frame; directions also on auto-repeat
    bool nav_held(u8 verb) const;
    // USE UP this frame's press of a verb (nav_pressed reads false for it until the next one): a
    // UI that acted on it, so the game behind does not act on it too
    void nav_consume(u8 verb) { if (verb < 32) nav_pressed_ &= ~(1u << verb); }
    void nav_set_repeat(float first_ms, float every_ms) { nav_first_ = first_ms; nav_every_ = every_ms; }

    // ---- contexts (routing; see the header comment) ----
    static constexpr u32 MAX_CONTEXTS = 16;
    InputContext context_push(const char* name, bool modal = false);   // on top; 0 when full
    void context_remove(InputContext c);                // wherever it is; drops what it owns
    void context_raise(InputContext c);                 // to the top, keeping its claims and holds
    void context_claim(InputContext c, u16 action, bool on = true);
    bool context_live(InputContext c) const;
    const char* context_name(InputContext c) const;
    InputContext context_top() const;                   // the topmost live context, or 0
    InputContext routed_to(u32 event_index) const;      // who events()[i] went to (0: no one)
    bool pressed_in(InputContext c, u16 action) const;  // a press of `action` routed to c this frame
    bool released_in(InputContext c, u16 action) const;
    bool held_in(InputContext c, u16 action) const;     // held, and the press was c's
    float value_in(InputContext c, u16 action) const;   // value(), and only if c owns the hold
    InputContext owner_of(u16 action) const;            // who holds `action` (0: no one)

private:
    struct Binding { u16 action; u32 code; };
    // a code held down by one source. `act`: it produced an action press (and so
    // will produce its release); `nav`: the nav verb it gave + 1 (0 none);
    // `direct`: a virtual button's action (code 0)
    enum : u8 { SRC_KBM = 0, SRC_PAD0 = 1, SRC_TOUCH_PTR = 5, SRC_ZONE0 = 6 };
    struct Held { u32 code; float value; u8 src; u8 nav; bool act; u16 direct; };

    void emit_for_code(u32 code, u8 type, float value);
    void push_event(u16 action, u8 type, float value);
    int  held_index(u32 code, u8 src) const;
    bool code_held_act(u32 code) const;                // held by any source that produced its action
    void press_code(u32 code, u8 src, float value);
    void release_code(u32 code, u8 src);
    void release_src(u8 src);
    void set_code_value(u32 code, u8 src, float v);
    void analog_code(u32 code, u8 src, float v, float press, float release);
    void stick_codes(const u32 codes[4], u8 src, float x, float y);
    void press_direct(u16 action, u8 src);
    void release_direct(u16 action, u8 src);
    int  nav_verb_of(u32 code) const;
    void note_device(InputDevice d);
    void route_frame();
    int slot_of(InputContext c) const;                 // -1 when stale or 0
    InputContext would_route(u16 action) const;        // where a press of `action` would go now (0 none)

    struct Context {
        char name[24] = {};
        u32 gen = 0;                                    // bumps on removal: stale handles fail
        u32 order = 0;                                  // push order (higher = above)
        bool live = false, modal = false;
        u64 claims[2] = { 0, 0 };                       // one bit per action (MAX_ACTIONS = 128)
    };
    Context ctx_[MAX_CONTEXTS];
    u32 ctx_order_ = 0;
    // who owns each action's current hold: a handle, 0 no one, DROPPED a removed owner's
    // hold (owned by no one until it is let go)
    static constexpr InputContext DROPPED = 0xFFFFFFFFu;
    InputContext owner_[MAX_ACTIONS] = {};
    InputContext routed_[MAX_EVENTS] = {};

    char names_[MAX_ACTIONS][NAME_LEN] = {};
    u32 action_count_ = 0;
    Binding bindings_[MAX_BINDINGS];
    u32 binding_count_ = 0;

    InputEvent buf_a_[MAX_EVENTS], buf_b_[MAX_EVENTS];
    InputEvent* pending_ = buf_a_;
    InputEvent* current_ = buf_b_;
    u32 pending_count_ = 0, current_count_ = 0;

    Held held_[MAX_HELD] = {};
    u32 held_count_ = 0;
    float cx_ = 0, cy_ = 0;              // live cursor
    float px_ = 0, py_ = 0;              // cursor at last swap
    float fdx_ = 0, fdy_ = 0;            // published per-frame delta
    u32 buttons_ = 0, pressed_ = 0, released_ = 0, fpressed_ = 0, freleased_ = 0;
    float wheel_ = 0, fwheel_ = 0;

    // devices
    InputDevice device_ = DEV_KBM;
    u32 device_serial_ = 0;
    float mouse_travel_ = 0.f;
    bool mouse_seen_ = false;
    int pad_family_ = 0;
    struct Pad { bool on = false; int family = 0; bool down[17] = {}; float stick[2][2] = {}; float trig[2] = {}; };
    PadTuning tuning_;
    Pad pads_[MAX_PADS];
    // touch
    struct Zone { TouchZone z; bool live = false; bool held = false; u32 contact = 0;
                  float cx = 0, cy = 0, kx = 0, ky = 0, ex = 0, ey = 0;      // ex/ey: after the deadzone
                  float x0 = 0, y0 = 0, lx = 0, ly = 0; double t0 = 0; u32 order = 0; bool moved = false; };   // where it landed, where it was last
    int  zone_take(u32 id, float x, float y, bool under);
    void zone_let_go(int slot);                             // and its codes or its action with it
    Zone zones_[MAX_TOUCH_ZONES];
    struct Free { u32 id; float x, y; };
    Free free_[MAX_FREE_TOUCHES] = {};
    u32 free_n_ = 0;
    bool touch_ptr_down_ = false;
    bool touch_pressed_ = false, ftouch_pressed_ = false;
    u32 touch_order_ = 0;
    float dragx_ = 0.f, dragy_ = 0.f, fdragx_ = 0.f, fdragy_ = 0.f;
    TouchTap taps_[MAX_TAPS], ftaps_[MAX_TAPS];
    u32 tap_n_ = 0, ftap_n_ = 0;

    // axes and the pointer
    struct AxisRec { float per_count = 1.f, per_second = 1.f, sensitivity = 1.f; bool invert = false, scaled = false; };
    AxisRec axes_[MAX_ACTIONS];
    float mdx_ = 0, mdy_ = 0, fmdx_ = 0, fmdy_ = 0;
    double last_swap_ms_ = -1.0;
    float frame_s_ = 0.f;
    bool lock_want_ = false, locked_ = false, lock_lost_pending_ = false, lock_lost_ = false;

    // the nav layer
    struct NavBinding { u32 code; u8 verb; };
    NavBinding nav_binds_[MAX_NAV_BINDINGS] = {};
    u32 nav_bind_n_ = 0;
    bool nav_active_ = false;
    u32 nav_down_[NAVV_COUNT] = {};      // held codes giving each verb
    u32 nav_pending_ = 0, nav_pressed_ = 0;   // press bits since the last swap / published
    double nav_next_[NAVV_COUNT] = {};   // the next repeat, per direction
    float nav_first_ = 380.f, nav_every_ = 110.f;
    double now_ms_ = 0.0;
};

} // namespace bliss
