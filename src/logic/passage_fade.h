// THROUGH A DOOR: BLACK UNTIL THE ROOM IS THERE (2026-12-17; docs/lighting.md > Are the regions in?). A door sets the player down in another room, and the
// screen comes up from black. It stays black until all of that room is in, or for MOST_MS, so nobody arrives among furniture
// that is not drawn yet. A room that is in already costs the few frames it takes to be told so.
// Presentation only: the house, and the run's clock, go on meanwhile. Time is the frame's own clock; a hidden tab draws no
// frames, so a long gap between two counts as one second.
#pragma once

namespace mm {

struct PassageFade {
    static constexpr double MOST_MS = 4000.0, GAP_MS = 1000.0;
    double waited = 0.0, last = 0.0;
    float fade = 0.f;                                   // 1 black, 0 clear
    int frames = 0;
    bool waiting = false;
    void begin(double now_ms) { *this = PassageFade{}; waiting = true; fade = 1.f; last = now_ms; }
    // is the room to be asked about this frame? Not in the first: whose room it is can be a frame behind the body
    bool asks() const { return waiting && frames > 0; }
    // each frame, with the answer (false when it was not asked); up_ms: how long it takes to come up. What the screen shows
    float step(double now_ms, float dt_ms, bool in, float up_ms) {
        if (waiting) {
            const double gap = now_ms - last;
            waited += gap > GAP_MS ? GAP_MS : gap > 0.0 ? gap : 0.0;
            last = now_ms;
            const bool asked = asks();
            ++frames;
            if (!(asked && in) && waited <= MOST_MS) return fade = 1.f;
            waiting = false;
        }
        fade = fade > 0.f ? fade - dt_ms / up_ms : 0.f;
        if (fade < 0.f) fade = 0.f;
        return fade;
    }
};

}  // namespace mm
