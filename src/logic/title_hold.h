// HOW LONG THE TITLE STAYS UP FOR THE ROOM BEHIND IT (2026-12-16; docs/lighting.md > Are the regions in?). The title goes when all of the room is in:
// a player let in sooner turned round and saw plain shapes with no textures. It does not wait for ever: it goes when nothing
// new has come for STALL_MS, or after MOST_MS, and what is still missing comes in as the player looks.
// Presentation only; time is the frame's own clock. A hidden tab draws no frames, so a long gap between two asks counts
// as one second of waiting (and a machine that draws slower than that still gives up).
#pragma once

namespace mm {

struct TitleHold {
    static constexpr double STALL_MS = 8000.0, MOST_MS = 30000.0, GAP_MS = 1000.0;
    double began = 0.0, moved = 0.0, asked = 0.0;
    int done = 0, total = 0, shown = -1;
    void begin(double now_ms) { *this = TitleHold{}; began = moved = asked = now_ms; }
    // asked each frame: true when the title may go. `in` is the engine's answer, done and total its counts
    bool over(double now_ms, bool in, int done_now, int total_now) {
        if (const double gap = now_ms - asked; gap > GAP_MS) { began += gap - GAP_MS; moved += gap - GAP_MS; }
        asked = now_ms;
        if (done_now != done || total_now != total) { done = done_now; total = total_now; moved = now_ms; }
        // the percentage only climbs, though the total can grow as rooms wake, and 100 is the title gone
        if (total > 0) {
            int p = int((long long)done * 100 / total);
            if (p > 99) p = 99;
            if (p > shown) shown = p;
        }
        return in || now_ms - moved > STALL_MS || now_ms - began > MOST_MS;
    }
    int percent() const { return shown; }               // -1: nothing counted yet
};

}  // namespace mm
