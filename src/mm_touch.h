// PLAYING BY TOUCH (docs/ui/touch.md): the left half of the screen walks, the right half turns the view, a tap is a click on
// the thing under the finger. Presentation only: what a tap does reaches the sim as the commands a click sends.
#pragma once

namespace bliss { class InputSystem; }

namespace mm {

// Once a frame, before the look and the walk are read. `play`: the keeper has the controls (no menu, no title, no text field)
void touch_frame(bliss::InputSystem& in, bool play);
bool touch_mode();                       // a finger was the last thing used (a key, the mouse or a pad ends it)
bool touch_running();                    // the walking thumb is at the stick's edge
bool touch_crouched();                   // the Crouch button is on: it stays so until pressed again
void touch_draw(const float extra[3]);   // the stick under the thumb and the round buttons, on the play text's layer (menu::play_begin's extra)
void touch_look(const bliss::InputSystem& in, float* yaw, float* pitch);      // radians the drag turns this frame, right and down

// WHERE A FINGER POINTS THE HANDS: through the place it tapped, as the crosshair does through the middle
struct TouchAim {
    bool tap = false;                    // a finger has just tapped the world: take, shelve, open, set down
    bool fresh = false;                  // it has, or had last frame: what was aimed at before does not hold
    float dir[3] = {};
    int yaw = 0, pitch = 0;              // ...the same as a body's look (BAM), for a thing set down there; never both 0
};
TouchAim touch_aim(const bliss::InputSystem& in);           // once a frame, after the camera is placed
float touch_finger();                    // how far round the middle of a fingertip it covers a metre from the eye, in metres

} // namespace mm
