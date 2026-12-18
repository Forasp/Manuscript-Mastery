#pragma once
// THE ROOM'S MOMENTS (round 2, docs/ui/play-text.md): a room's name, large in the middle of the screen for about four seconds, when
// it is restored ("Restored" under a brass rule) and, in the same form without the second line, the first time it is entered.
// No click is needed. It never covers a puzzle, a page or a speech: while one is up it waits, and comes when it is gone.
// Presentation only, on a canvas of its own. It POLLS what the simulation says (the room the keeper is in, its restoration,
// mm::room_seen) rather than taking an event from it: the simulation's milestone step also runs on a load and on a co-op guest's
// side. The first frame of a world takes a baseline and shows nothing.

namespace mm {
namespace moments {

// once a frame, after play::frame (mm_hud.cpp). `body`: the keeper this screen follows; `busy`: a menu, a page, a puzzle or a
// speech has the floor
void frame(float dt_ms, int body, bool busy);

void debug_show(const char* title, const char* line);   // (the tests: a moment as if it had happened)
// for the tests: the moment up now ("" none), its second line, and how many are waiting
const char* debug_title();
const char* debug_line();
int debug_waiting();

} // namespace moments
} // namespace mm
