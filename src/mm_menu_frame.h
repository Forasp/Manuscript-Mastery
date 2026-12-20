// THE FULL-SCREEN MENUS' FRAME (docs/ui/menus.md): what the five menus behind the HUD's medallions share. A canvas of its
// own, authored at 1920x1080 and fitted to the screen, with the ground, the title and the close button; under it the
// menu draws its own nodes every time something it shows has changed.
//
// DRAWN IN ORDER, KEPT BY PLACE. A menu calls panel / label / text / icon in the order they lie, every frame it is dirty;
// the n-th call keeps the n-th node if it is of the same type, so nothing is made anew to move a highlight, and what is
// no longer drawn is hidden. Presentation only: nothing here reaches the sim.
#pragma once

#include "mm_world.h"

namespace bliss { class InputSystem; }

namespace mm {
namespace menu {

struct Rgb { float r, g, b; };
constexpr Rgb hex(unsigned c) { return { float(c >> 16 & 255) / 255.f, float(c >> 8 & 255) / 255.f, float(c & 255) / 255.f }; }
inline constexpr Rgb TEXT_HI = hex(0xF3ECDA), TEXT = hex(0xEFE8D6), TEXT_MID = hex(0xE6DFCC), TEXT_LOW = hex(0xC9C1AE), TEXT_DIM = hex(0xB9B09D),
                     INK = hex(0x15130F), PANEL = hex(0x0A0A0E), WELL = hex(0x15120F), EDGE = hex(0x5B5347), GAP = hex(0x0D0C0E);
enum Font { BODY = 0, DISPLAY = 1, ITALIC = 2 };     // Cormorant, Cinzel, Cormorant's own italic
enum Align { LEFT = 0, CENTER = 1, RIGHT = 2 };

struct Box {                                      // a panel's look; the border lies inside its rectangle, as a CSS box's
    Rgb bg = PANEL; float bg_a = 0.f;
    Rgb border = EDGE; float border_a = 1.f, border_w = 0.f;
    float dash = 0.f;                             // a dash's length, and its gap's (0: a whole line)
    float radius = 0.f, turn = 0.f;              // degrees clockwise about its middle
    const char* image = nullptr; Rgb tint = TEXT; float tint_a = 1.f;
    int hit = 0;                                  // not 0: it takes the pointer, and menu::clicked() / hovered() name it
};

enum Which { NONE = 0, BAG, CRAFT, UPGRADES, RUN, JOURNAL };

// Once a frame. `which` is the menu that should be up (NONE closes it); true when the menu must draw itself now (opened, or
// its `signature` changed, or the pointer moved onto another of its nodes). begin / end bracket the drawing.
bool frame(Which which, uint32_t signature);
void begin(const char* title, const char* close_word, const char* close_key);
void end();
bool open();                                      // a full-screen menu is up

// The text in play (mm_play_text.cpp): the same calls on a layer of its own, between these two, every frame
bool play_begin(float extra[3]);                  // how far the screen reaches past the design at each side and above, and the scale
void play_end();
// the play layer drawn over the held document's view too (which draws only its own canvas: world_ui_beside_exclusive), or not
void play_beside(bool on);
int play_canvas();                                 // the text in play's canvas, -1 none (e2e: its nodes hold its words in pieces)

void panel(float x, float y, float w, float h, const Box& b);
void label(float x, float y, float w, float h, const char* s, float size, Rgb c, Align a = LEFT, Font f = BODY, float alpha = 1.f, int weight = 500,
           float spacing = 0.f);                  // (letter spacing, ems)
// wrapped text, lines `lh` of the size apart; returns the height it takes
float text(float x, float y, float w, const char* s, float size, Rgb c, float lh = 1.32f, Align a = LEFT, Font f = BODY, int weight = 500, bool italic = false);
float text_height(const char* s, float size, float w, float lh = 1.32f, Font f = BODY);     // what text() would take
void icon(const char* id, float cx, float cy, float size, Rgb c, float alpha = 1.f);      // project/sprites/icon_<id>, its dots as underscores
float width_of(const char* s, float size, Font f = BODY, float spacing = 0.f);          // about how wide a label is
void line(float x0, float y0, float x1, float y1, float w, Rgb c);

// THE ONE FIELD a menu may have to write in: over everything else it draws, kept from one drawing to the next (the caret and the
// keys stay in it), hidden when a drawing leaves it out. `value` is given to it when `key` changes. Its node, -1 none
int field(float x, float y, float w, float h, int key, const char* value, int most, float size, float lh, Rgb ink, const char* hint);
int field_node();
int field_key();

inline constexpr int HIT_CLOSE = 1, HIT_FIRST = 16;
int  clicked();                                   // the hit pressed this frame (0 none)
int  hovered();                                   // the hit under the pointer (0 none, or the pointer is not free)
Rgb  accent();                                    // the room's: the HUD's own
bool pad();                                       // a pad is in use: say its buttons

} // namespace menu

// the menus, each called every frame by the keeper's frame hook (mm_player.cpp) with whether it is up
void menu_upgrades(const bliss::InputSystem& in, int body, PlayerState* p, bool up, bool* close);
void menu_journal(const bliss::InputSystem& in, int body, PlayerState* p, bool up, bool* close);
void menu_run(const bliss::InputSystem& in, bool up, bool* close);
void menu_bag(const bliss::InputSystem& in, int body, PlayerState* p, bool up, bool* close);
// `verb` and `matter` are the keeper's chosen words (catalog().spellbook.parts), the HUD's too
void menu_crafting(const bliss::InputSystem& in, int body, PlayerState* p, bool up, int* verb, int* matter, bool* close);
} // namespace mm
