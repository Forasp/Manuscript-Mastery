// PLAYING BY TOUCH (docs/ui/touch.md): the left half of the screen walks, the right half turns the view, a tap is a click on
// the thing under the finger. Presentation only: what a tap does reaches the sim as the commands a click sends.
#pragma once

namespace bliss { class InputSystem; }

namespace mm {

// Once a frame, before the look and the walk are read. `play`: the keeper has the controls (no menu, no title, no text field)
void touch_frame(bliss::InputSystem& in, bool play);
bool touch_mode();                       // a finger was the last thing used (a key, the mouse or a pad ends it)
bool touch_running();                    // the walking thumb is at the stick's edge
void touch_look(const bliss::InputSystem& in, float* yaw, float* pitch);      // radians the drag turns this frame, right and down

// WHERE A FINGER POINTS THE HANDS: through the place it touches, as the crosshair does through the middle
struct TouchAim {
    bool on = false;                     // a finger rests on the world, or has just tapped it
    bool tap = false;                    // ...it tapped: take, shelve, open
    bool fresh = false;                  // it is another finger than last frame's: what was aimed at before does not hold
    float dir[3] = {};
};
TouchAim touch_aim(const bliss::InputSystem& in);           // once a frame, after the camera is placed

} // namespace mm
