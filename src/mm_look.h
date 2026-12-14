// THE LOOK ADAPTER: where mouse-look comes from.
//
// First-person look wants pointer lock and raw mouse deltas. Today only the EDITOR shell locks
// the pointer (bliss/shell/editor.html: movementX/Y drive a virtual cursor and
// bliss_set_mouse_captured reports the lock); the game shell's pointer lock is being built on
// an engine branch. So look input sits behind this interface:
//
//   * PointerLockLook — when the shell reports the pointer captured (player_mouse_captured),
//     the cursor delta IS the mouse motion. This is what the editor's Play mode gives today and
//     what the game shell will give when its pointer lock lands; nothing here changes then.
//   * FallbackLook — no lock: hold the right mouse button and drag, or use the look keys
//     (arrows by default).
//
//   * EngineAxisLook — when the engine has pointer lock (engine branch mm/pointer-lock; CMake
//     defines MM_HAVE_POINTER_LOCK): the project's LookX / LookY axis actions (mouse while locked,
//     the right stick always), in degrees per the project's scale and the player's sensitivity.
//     A click asks for the lock (look_click_takes_lock); Escape or a tab switch loses it.
//
// Presentation only: the result turns the local camera at once and reaches the simulation as
// the yaw/pitch carried by the next intent command.
#pragma once

namespace bliss { class InputSystem; }

namespace mm {

struct LookDelta {
    float yaw = 0, pitch = 0;      // radians this frame (+yaw turns right, +pitch looks down)
    bool captured = false;         // was this from a locked pointer?
};

class LookAdapter {
public:
    virtual ~LookAdapter() = default;
    virtual const char* name() const = 0;
    virtual bool sample(const bliss::InputSystem& in, float dt_sec, LookDelta* out) = 0;   // false: no input
};

// The adapter in use: pointer lock when the shell has captured the pointer, else the fallback.
LookDelta look_sample(const bliss::InputSystem& in, float dt_sec);
const char* look_mode();                   // "pointer lock" / "drag / keys" (for the HUD)
// A click while the pointer is free: ask for the lock and report that the click was spent on it
// (it must not also take a book). Always false without engine pointer lock.
bool look_click_takes_lock(bool clicked);
// THE MOUSE IS THE UI'S WHILE A MENU IS OPEN (design ruling, 2026-12-10): give the pointer back (the cursor shows, hover and
// clicks reach the UI) / ask for it again as the last menu closes (the closing press is the browser's gesture)
void look_release_lock();
void look_request_lock();
// The lock ended without the game asking (Escape, a tab switch): true for one frame.
bool look_lock_lost();
// The view is the player's: the pointer is captured (always true without engine pointer lock: native, tests)
bool look_captured();
void look_set_sensitivity(float radians_per_px);

} // namespace mm
