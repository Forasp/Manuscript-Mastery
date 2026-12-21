#pragma once
// THE TEXT ON SCREEN WHILE PLAYING (docs/ui/play-text.md): every word on a plate, none straight on the room. The held thing's pill at the
// top, the prompt over the crosshair with its keys as caps. Drawn with the menus' calls (mm_menu_frame.h) on a layer of its own
#include <cstddef>

namespace mm {
namespace play {

// what the hover says, as mm_hud.cpp writes it: "Title      [KEY] act   [KEY] act" (or the keys on the line after). "" hides it. `marker_top`: the
// pale book's top in a gap, a fraction of the height from the top, kept clear of; below 0 none
void prompt(const char* line, float marker_top);
void quiet(bool on);                               // the prompt fades out while on (its keys still work): something has the middle of the screen
bool quieted();
// the held thing, in the same form; "" nothing held
void held(const char* line);
// A MESSAGE (MsgKind: mm_world.h): a card on the right, at most three, the newest at the bottom, a symbol and a short second line. The same words
// again while their card is up, or just gone, count up on it. A story's words, said by what the keeper looks at, stand in full
// under the crosshair instead. `over_menu`: it answers a menu, and shows over it
void message(int kind, const char* text, bool over_menu);
// a card of its own making: an objective done
void note(int kind, const char* icon, const char* title, const char* second);
void skip();                                      // the cards up now are read (Enter)
bool messages_up();
// what F says of a thing: a card under the crosshair, up while the keeper looks at `entity` (or holds it); asked for again it goes
void examine(const char* name, const char* text, int entity);
// a line of teaching ("" none): a card of the noted kind, alone. tip_waits: not now, something else is up
void tip(const char* line);
// THE READING VIEW'S KEYS (the director, 2026-12-20: "while a book is open, we should keep it visible, and have it include the hotkeys for
// next/previous page/book"): the keys that apply now, "[Z] previous page   [X] next page   [F] close", drawn on the bottom-edge plate while
// a book is held open; "" for none
void reading_keys(const char* line);
const char* reading_keys_now();       // (tests)
float reading_lift();                 // how far the held book is raised for a caption under it (tests)
bool tip_waits();
// the two chips under the room's name: the objective with its count, the spell chosen with its symbol, its cost and its key ("" none)
void objective(const char* text, const char* count);
void spell(const char* icon, const char* name, const char* cost, const char* key);

// draws what was said this frame. `page`: a page, the journal or a menu has the floor, so nothing of the world's; `menu`: a menu holds the screen
void frame(float dt_ms, bool page, bool menu);

// the words drawn now, a line each, as one would read them: for the tests
const char* debug_text();
const float* debug_plate();
float debug_pill_foot();
const float* debug_pill();          // the held pill as last drawn: x y w h in the design (tests)
float captions_band();               // in play, the captions' foot (a part of the screen's height): just above the aim's prompt along the bottom
bool narrow_now();                   // the last frame's screen was narrow: the pill under the band, the captions along the bottom              // the held pill's bottom when a narrow screen sets it under the top band (-1: at the top)          // the prompt's plate: x, y, w, h in the 1920x1080 design

// THE KEYS DRAWN THIS FRAME, for a finger (touch controls): the pill's, the prompt's and the spell chip's, each where its cap and its word stand, in
// CSS pixels, with the key as it was written ("LMB", "F"; a pad's button while a pad is in use). None while a page or a menu has the floor
struct Cap { float x, y, w, h; char key[24]; };
int caps(const Cap** out);

// ---- the parts, by themselves (tests/test_logic.cpp) ----
struct Key { char cap[24]; char act[64]; char key[24]; };      // key: as it was written ("LMB"), cap: as it is drawn ("Click")
struct Line { char title[256]; Key keys[4]; int key_count; };
void split(const char* line, Line* out);

} // namespace play
} // namespace mm
