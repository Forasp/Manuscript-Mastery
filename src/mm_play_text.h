#pragma once
// THE TEXT ON SCREEN WHILE PLAYING (docs/ui/play-text.md): every word on a plate, none straight on the room. The held thing's pill at the
// top, the prompt over the crosshair with its keys as caps. Drawn with the menus' calls (mm_menu_frame.h) on a layer of its own
#include <cstddef>

namespace mm {
namespace play {

// what the hover says, as mm_hud.cpp writes it: "Title      [KEY] act   [KEY] act" (or the keys on the line after). "" hides it. `marker_top`: the
// pale book's top in a gap, a fraction of the height from the top, kept clear of; below 0 none
void prompt(const char* line, float marker_top);
// the held thing, in the same form; "" nothing held
void held(const char* line);
// a line of teaching under the held thing's pill ("" none)
void tip(const char* line);
// draws what was said this frame; nothing while `hidden` (a page, the journal or a menu has the floor)
void frame(bool hidden);

// the words drawn now, a line each, as one would read them: for the tests
const char* debug_text();

// ---- the parts, by themselves (tests/test_logic.cpp) ----
struct Key { char cap[24]; char act[64]; };
struct Line { char title[256]; Key keys[4]; int key_count; };
void split(const char* line, Line* out);

} // namespace play
} // namespace mm
