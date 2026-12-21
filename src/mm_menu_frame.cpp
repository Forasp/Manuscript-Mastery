// THE FULL-SCREEN MENUS' FRAME: see mm_menu_frame.h.
#include "mm_menu_frame.h"
#include "mm_play_text.h"
#include "mm_view.h"

#include "../bliss/engine/ui/ui.h"
#include "../bliss/game/world_api.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace mm {
void hud_accent(float out[3]);                    // mm_hud.cpp: the room's accent, as the medallions wear it
namespace menu {
namespace {

constexpr float W = 1920.f, H = 1080.f;
struct Node { int id, type, hit; float a[26]; char image[48]; };
// A LAYER the drawing calls draw on: its nodes, kept by place. The menus' is g_menu; the text in play has its own (play_begin)
struct Layer { std::vector<Node> nodes; int stage = -1; size_t at = 0; };
Layer g_menu, g_play;
Layer* g_to = &g_menu;
std::vector<Node>& g_nodes = g_menu.nodes;
int& g_stage = g_menu.stage;
int g_canvas = -1, g_hud = -1, g_stamp = -1;
int g_play_canvas = -1, g_play_stamp = -1;
float g_least = 0.f;                                      // while the play layer draws: the smallest size a word is drawn at, in its units
int g_over = -1, g_field = -1, g_field_key = -1;      // the field to write in, on a layer over the rest (the menus')
bool g_field_drawn = false;
Which g_which = NONE;
uint32_t g_sig = 0;
int g_hover = 0, g_hover_drawn = 0, g_click = 0, g_press_was = -1;
bool g_input_pad = false;

void set(int e, int f, float v) { game::world_ui_set(e, f, v); }
void rgb(int e, int f, Rgb c, float a) { set(e, f, c.r); set(e, f + 1, c.g); set(e, f + 2, c.b); set(e, f + 3, a); }

void shut() {
    auto& ents = game::W_entities();
    if (g_canvas >= 0 && g_stamp == hud_stamp() && ents.is_object(g_canvas)) {
        if (game::world_ui_focus() >= 0) game::world_ui_set_focus(-1);
        game::world_ui_remove(g_canvas);
    }
    if (g_hud >= 0 && g_stamp == hud_stamp() && ents.is_object(g_hud)) set(g_hud, bliss::UIF_VISIBLE, 1.f);
    g_canvas = g_stage = g_hud = g_over = g_field = g_field_key = -1;
    g_nodes.clear();
}

bool build() {
    g_stamp = hud_stamp();
    g_canvas = game::world_ui_add(-1, bliss::UI_CANVAS);
    if (g_canvas < 0) return false;
    set(g_canvas, bliss::UIF_REF_W, W); set(g_canvas, bliss::UIF_REF_H, H); set(g_canvas, bliss::UIF_SCALE_MODE, 2.f);
    // the ground covers the whole screen, whatever its shape; the stage is the design's 1920x1080, in its middle
    const int ground = game::world_ui_add(g_canvas, bliss::UI_PANEL);
    g_stage = game::world_ui_add(g_canvas, bliss::UI_PANEL);
    if (ground < 0 || g_stage < 0) { shut(); return false; }
    for (int f : { bliss::UIF_ANCHOR_MIN_X, bliss::UIF_ANCHOR_MIN_Y, bliss::UIF_OFFSET_L, bliss::UIF_OFFSET_T, bliss::UIF_OFFSET_R, bliss::UIF_OFFSET_B,
                   bliss::UIF_BORDER_W, bliss::UIF_BORDER_A, bliss::UIF_RADIUS }) set(ground, f, 0.f);
    set(ground, bliss::UIF_ANCHOR_MAX_X, 1.f); set(ground, bliss::UIF_ANCHOR_MAX_Y, 1.f);
    rgb(ground, bliss::UIF_BG_R, hex(0x100E0F), 1.f);
    game::world_ui_set_image(ground, "menu_ground");
    set(ground, bliss::UIF_INTERACTIVE, 1.f);             // (a click between the menu's nodes is the menu's, never the world's)
    for (int f : { bliss::UIF_ANCHOR_MIN_X, bliss::UIF_ANCHOR_MIN_Y, bliss::UIF_ANCHOR_MAX_X, bliss::UIF_ANCHOR_MAX_Y }) set(g_stage, f, 0.5f);
    set(g_stage, bliss::UIF_OFFSET_L, -W / 2); set(g_stage, bliss::UIF_OFFSET_T, -H / 2);
    set(g_stage, bliss::UIF_OFFSET_R, -W / 2); set(g_stage, bliss::UIF_OFFSET_B, -H / 2);     // (measured inward)
    set(g_stage, bliss::UIF_BG_A, 0.f); set(g_stage, bliss::UIF_BORDER_W, 0.f); set(g_stage, bliss::UIF_BORDER_A, 0.f);
    g_over = game::world_ui_add(g_canvas, bliss::UI_PANEL);      // (where the stage is, and over it: the field's)
    for (int f : { bliss::UIF_ANCHOR_MIN_X, bliss::UIF_ANCHOR_MIN_Y, bliss::UIF_ANCHOR_MAX_X, bliss::UIF_ANCHOR_MAX_Y }) set(g_over, f, 0.5f);
    set(g_over, bliss::UIF_OFFSET_L, -W / 2); set(g_over, bliss::UIF_OFFSET_T, -H / 2);
    set(g_over, bliss::UIF_OFFSET_R, -W / 2); set(g_over, bliss::UIF_OFFSET_B, -H / 2);
    for (int f : { bliss::UIF_BG_A, bliss::UIF_BORDER_W, bliss::UIF_BORDER_A, bliss::UIF_INTERACTIVE }) set(g_over, f, 0.f);
    // THE HUD STANDS ASIDE: it would show through nothing, and cost its drawing
    const int med = find_object("HUD Menu");
    g_hud = med >= 0 ? game::W_entities().parent(med) : -1;
    if (g_hud >= 0) set(g_hud, bliss::UIF_VISIBLE, 0.f);
    return true;
}

// the n-th node drawn: kept when it is of this type, else it and all after it are made again (their order is their depth)
Node* take(int type) {
    if (g_to->stage < 0) return nullptr;
    if (g_to->at < g_to->nodes.size() && g_to->nodes[g_to->at].type != type) {
        for (size_t k = g_to->at; k < g_to->nodes.size(); ++k) game::world_ui_remove(g_to->nodes[k].id);
        g_to->nodes.resize(g_to->at);
    }
    if (g_to->at == g_to->nodes.size()) {
        Node n{};
        n.id = game::world_ui_add(g_to->stage, type);
        if (n.id < 0) return nullptr;
        n.type = type;
        for (float& v : n.a) v = -1e9f;
        for (int f : { bliss::UIF_ANCHOR_MIN_X, bliss::UIF_ANCHOR_MIN_Y, bliss::UIF_ANCHOR_MAX_X, bliss::UIF_ANCHOR_MAX_Y, bliss::UIF_INTERACTIVE })
            set(n.id, f, 0.f);
        g_to->nodes.push_back(n);
    }
    return &g_to->nodes[g_to->at++];
}
// a field written only when it changes (a node keeps what it was given)
void put(Node& n, int slot, int field, float v) {
    if (n.a[slot] == v) return;
    n.a[slot] = v;
    set(n.id, field, v);
}
void place(Node& n, float x, float y, float w, float h) {
    put(n, 0, bliss::UIF_VISIBLE, 1.f);
    put(n, 1, bliss::UIF_OFFSET_L, x); put(n, 2, bliss::UIF_OFFSET_T, y);
    put(n, 3, bliss::UIF_OFFSET_R, -(x + w)); put(n, 4, bliss::UIF_OFFSET_B, -(y + h));     // (measured inward)
}
void colour(Node& n, int slot, int field, Rgb c, float a) {
    put(n, slot, field, c.r); put(n, slot + 1, field + 1, c.g); put(n, slot + 2, field + 2, c.b); put(n, slot + 3, field + 3, a);
}

} // namespace

bool frame(Which which, uint32_t signature) {
    g_click = 0;
    // (under what a menu shows, along the bottom; in play just above the aim's prompt, which has the screen's bottom edge -- mm_play_text.cpp)
    game::world_captions_band(which == NONE ? play::captions_band() : 0.985f);
    if (g_canvas >= 0 && (g_stamp != hud_stamp() || !game::W_entities().is_object(g_canvas))) {   // (a load took it)
        g_canvas = g_stage = g_hud = g_over = g_field = g_field_key = -1;
        g_nodes.clear();
        g_which = NONE;
    }
    if (which != g_which) {
        // (from one menu to another the nodes are kept: they are redrawn as the new one's)
        if (which == NONE) { shut(); g_which = NONE; return false; }
        if (g_canvas < 0 && !build()) { shut(); g_which = NONE; return false; }
        g_which = which;
        g_sig = ~signature;
        g_press_was = game::world_ui_pressed();           // (the press that opened it is not a press in it)
        g_hover = 0;
    }
    if (which == NONE) return false;
    game::world_view_covered();                            // (the ground is opaque: the 3D view is not drawn this frame)
    const auto hit_of = [](int e) {
        for (int up = 0; up < 2 && e >= 0; ++up, e = game::W_entities().parent(e))
            for (size_t k = 0; k < g_nodes.size(); ++k) if (g_nodes[k].id == e && g_nodes[k].hit) return g_nodes[k].hit;
        return 0;
    };
    g_hover = game::world_pointer_locked() ? 0 : hit_of(game::world_ui_hover());
    const int live = game::world_ui_pressed(), pr = live >= 0 ? live : game::world_ui_pressed_since();
    if (pr >= 0 && pr != g_press_was) g_click = hit_of(pr);
    g_press_was = live;
    const bool now_pad = game::world_input_device() == game::INPUT_PAD;
    const bool dirty = signature != g_sig || g_hover != g_hover_drawn || now_pad != g_input_pad;
    g_sig = signature;
    g_hover_drawn = g_hover;
    g_input_pad = now_pad;
    return dirty;
}

void begin(const char* title, const char* close_word, const char* close_key) {
    g_to->at = 0;
    if (g_to == &g_menu) g_field_drawn = false;
    label(56.f, 36.f, 900.f, 60.f, title, 42.f, TEXT_HI, LEFT, DISPLAY, 1.f, 500, 0.08f);
    const float ww = width_of(close_word, 20.f), kw = width_of(close_key, 16.f, DISPLAY), w = 20.f + ww + 8.f + kw + 20.f;
    Box b;
    b.border = accent(); b.border_a = g_hover == HIT_CLOSE ? 1.f : 0.38f; b.border_w = 1.f; b.radius = 24.f; b.hit = HIT_CLOSE;
    b.bg = accent(); b.bg_a = g_hover == HIT_CLOSE ? 0.18f : 0.f;
    panel(1864.f - w, 42.f, w, 48.f, b);
    label(1864.f - w + 20.f, 42.f, ww + 8.f, 48.f, close_word, 20.f, TEXT_MID);
    label(1864.f - 20.f - kw, 42.f, kw + 8.f, 48.f, close_key, 16.f, accent(), LEFT, DISPLAY);
}

void end() {
    for (size_t k = g_to->at; k < g_to->nodes.size(); ++k) { put(g_to->nodes[k], 0, bliss::UIF_VISIBLE, 0.f); g_to->nodes[k].hit = 0; }
    if (g_to == &g_menu) {                                  // (the menus' field: shown while a menu draws it)
        if (g_field >= 0) set(g_field, bliss::UIF_VISIBLE, g_field_drawn ? 1.f : 0.f);
        if (!g_field_drawn) g_field_key = -1;
    }
}

int field(float x, float y, float w, float h, int key, const char* value, int most, float size, float lh, Rgb ink, const char* hint) {
    if (g_over < 0) return -1;
    if (g_field < 0) {
        g_field = game::world_ui_add(g_over, bliss::UI_TEXTAREA);
        if (g_field < 0) return -1;
        for (int f : { bliss::UIF_ANCHOR_MIN_X, bliss::UIF_ANCHOR_MIN_Y, bliss::UIF_ANCHOR_MAX_X, bliss::UIF_ANCHOR_MAX_Y, bliss::UIF_BG_A,
                       bliss::UIF_BORDER_W, bliss::UIF_BORDER_A }) set(g_field, f, 0.f);
        set(g_field, bliss::UIF_INTERACTIVE, 1.f); set(g_field, bliss::UIF_TA_WRAP, 1.f); set(g_field, bliss::UIF_TEXT_WEIGHT, 600.f);
        set(g_field, bliss::UIF_SEL_R, 0.72f); set(g_field, bliss::UIF_SEL_G, 0.60f); set(g_field, bliss::UIF_SEL_B, 0.36f);
        game::world_ui_set_font(g_field, "Cormorant Italic");
    }
    g_field_drawn = true;
    set(g_field, bliss::UIF_OFFSET_L, x); set(g_field, bliss::UIF_OFFSET_T, y);
    set(g_field, bliss::UIF_OFFSET_R, -(x + w)); set(g_field, bliss::UIF_OFFSET_B, -(y + h));
    set(g_field, bliss::UIF_TEXT_SIZE, size); set(g_field, bliss::UIF_TA_LINE_HEIGHT, lh); set(g_field, bliss::UIF_MAX_LEN, float(most));
    rgb(g_field, bliss::UIF_FG_R, ink, 1.f);
    game::world_ui_set_placeholder(g_field, hint);
    if (key != g_field_key) { g_field_key = key; game::world_ui_set_text(g_field, value); }
    return g_field;
}
int field_node() { return g_field; }
int field_key() { return g_field_key; }

// THE TEXT IN PLAY (mm_play_text.cpp) is drawn with the same calls on a canvas of its own, under the menus and over the HUD, every frame:
// a node is written only where it changes. *extra: how far the screen reaches past the design's 1920x1080 at each side, and above, and the scale
void play_beside(bool on) {
    // (asked again every frame while on: the engine ties it to the exclusive canvas it was set with, and the next book along a shelf
    //  opens a new one)
    static bool was = false;
    if (on && g_play_canvas >= 0) game::world_ui_beside_exclusive(g_play_canvas);
    else if (was) game::world_ui_beside_exclusive(-1);
    was = on && g_play_canvas >= 0;
}
bool play_begin(float extra[3]) {
    auto& ents = game::W_entities();
    if (g_play_canvas >= 0 && (g_play_stamp != hud_stamp() || !ents.is_object(g_play_canvas))) { g_play_canvas = g_play.stage = -1; g_play.nodes.clear(); }
    if (g_play_canvas < 0) {
        g_play_stamp = hud_stamp();
        g_play_canvas = game::world_ui_add(-1, bliss::UI_CANVAS);
        if (g_play_canvas < 0) return false;
        set(g_play_canvas, bliss::UIF_REF_W, W); set(g_play_canvas, bliss::UIF_REF_H, H); set(g_play_canvas, bliss::UIF_SCALE_MODE, 2.f);
        g_play.stage = game::world_ui_add(g_play_canvas, bliss::UI_PANEL);
        if (g_play.stage < 0) { game::world_ui_remove(g_play_canvas); g_play_canvas = -1; return false; }
        for (int f : { bliss::UIF_ANCHOR_MIN_X, bliss::UIF_ANCHOR_MIN_Y, bliss::UIF_ANCHOR_MAX_X, bliss::UIF_ANCHOR_MAX_Y }) set(g_play.stage, f, 0.5f);
        set(g_play.stage, bliss::UIF_OFFSET_L, -W / 2); set(g_play.stage, bliss::UIF_OFFSET_T, -H / 2);
        set(g_play.stage, bliss::UIF_OFFSET_R, -W / 2); set(g_play.stage, bliss::UIF_OFFSET_B, -H / 2);
        set(g_play.stage, bliss::UIF_BG_A, 0.f); set(g_play.stage, bliss::UIF_BORDER_W, 0.f); set(g_play.stage, bliss::UIF_BORDER_A, 0.f);
        set(g_play.stage, bliss::UIF_INTERACTIVE, 0.f);
    }
    // (a full-screen menu up: the whole layer stands aside, as the HUD does, and nothing of it is drawn or takes a click)
    static int shown = -1, shown_of = -1;
    const int show = open() ? 0 : 1;
    if (show != shown || shown_of != g_play_canvas) { shown = show; shown_of = g_play_canvas; set(g_play_canvas, bliss::UIF_VISIBLE, float(show)); }
    if (!show) return false;
    extra[0] = extra[1] = 0.f;
    extra[2] = 1.f;
    float r[4];
    if (game::world_ui_rect(g_play_canvas, r) && r[2] > 0.f && r[3] > 0.f) {
        // (the player's own UI scale enlarges the layer past the fit, so the screen holds that much less of it)
        const float s = game::world_ui_scale(), k = std::fmin(r[2] / W, r[3] / H) * (s > 0.f ? s : 1.f);
        extra[0] = (r[2] / k - W) / 2.f;
        extra[1] = (r[3] / k - H) / 2.f;
        extra[2] = k;
#if defined(MM_HAVE_TEXT_FLOOR)
        // THE DRAWN FLOOR, in this layer's units (fp-tests at 844x390, UI scale 1.6: the held pill's name ran under its CLICK key): the
        // engine draws no word under the game's small-screen floor or the player's minimum (grown by the UI scale), so a word is
        // measured at least that large here too, and its plate and the keys beside it make room (width_of)
        const float fl = std::fmax(game::world_ui_min_text_floor(), game::world_ui_min_text_px() * (s > 0.f ? s : 1.f));
        g_least = fl > 0.f && k > 0.f ? fl / k : 0.f;
#endif
    }
    g_to = &g_play;
    g_play.at = 0;
    return true;
}
void play_end() { end(); g_to = &g_menu; g_least = 0.f; }
int play_canvas() { return g_play_canvas; }

bool open() { return g_which != NONE && g_canvas >= 0; }

void panel(float x, float y, float w, float h, const Box& b) {
    Node* n = take(bliss::UI_PANEL);
    if (!n) return;
    const float in = b.border_w / 2.f;                    // (the engine's border runs along the rectangle's edge, half outside it)
    place(*n, x + in, y + in, w - b.border_w, h - b.border_w);
    colour(*n, 5, bliss::UIF_BG_R, b.bg, b.bg_a);
    colour(*n, 9, bliss::UIF_BORDER_R, b.border, b.border_w > 0.f ? b.border_a : 0.f);
    put(*n, 13, bliss::UIF_BORDER_W, b.border_w);
    put(*n, 14, bliss::UIF_RADIUS, b.radius > in ? b.radius - in : 0.f);
    put(*n, 15, bliss::UIF_ROTATION, b.turn);
    put(*n, 21, bliss::UIF_BORDER_DASH, b.dash);
    put(*n, 16, bliss::UIF_INTERACTIVE, b.hit ? 1.f : 0.f);
    n->hit = b.hit;
    const char* im = b.image ? b.image : "";
    if (std::strcmp(n->image, im)) { std::snprintf(n->image, sizeof(n->image), "%s", im); game::world_ui_set_image(n->id, n->image); }
    if (b.image) colour(*n, 17, bliss::UIF_IMG_R, b.tint, b.tint_a);
}

void icon(const char* id, float cx, float cy, float size, Rgb c, float alpha) {
    char nm[48] = "icon_";
    int k = 5;
    for (const char* s = id; *s && k < 47; ++s) nm[k++] = *s == '.' ? '_' : *s;
    nm[k] = 0;
    Box b;
    b.image = nm; b.tint = c; b.tint_a = alpha;
    // (the sprites keep a sixteenth of their side clear all round)
    const float s = size * 16.f / 14.f;
    panel(cx - s / 2.f, cy - s / 2.f, s, s, b);
}

void label(float x, float y, float w, float h, const char* s, float size, Rgb c, Align a, Font f, float alpha, int weight, float spacing) {
    Node* n = take(bliss::UI_TEXT);
    if (!n) return;
    place(*n, x - 8.f, y, w + 16.f, h);                   // (a label keeps 8 px clear at each end)
    colour(*n, 5, bliss::UIF_FG_R, c, alpha);
    put(*n, 9, bliss::UIF_TEXT_SIZE, size);
    put(*n, 10, bliss::UIF_ALIGN, float(a));
    put(*n, 11, bliss::UIF_TEXT_WEIGHT, float(weight));
    put(*n, 13, bliss::UIF_LETTER_SPACING, spacing);
    if (n->a[12] != float(f)) { n->a[12] = float(f); game::world_ui_set_font(n->id, f == DISPLAY ? "Cinzel" : f == ITALIC ? "Cormorant Italic" : "Cormorant"); }
    const char* was = game::world_ui_text(n->id);
    if (!was || std::strcmp(was, s)) game::world_ui_set_text(n->id, s);
}

// how many lines `s` takes in `w`, by width_of's measure, broken at spaces as the engine's layout breaks them
static int lines_of(const char* s, float size, float w, Font f) {
    int lines = 1;
    float at = 0.f;
    char word[96];
    const float space = width_of(" ", size, f);
    while (*s) {
        if (*s == '\n') { ++lines; at = 0.f; ++s; continue; }
        size_t k = 0;
        while (*s && *s != ' ' && *s != '\n' && k < sizeof(word) - 1) word[k++] = *s++;
        word[k] = 0;
        const float ww = width_of(word, size, f);
        if (at > 0.f && at + ww > w) { ++lines; at = 0.f; }
        at += ww;
        while (*s == ' ') { at += space; ++s; }
    }
    return lines;
}

float text_height(const char* s, float size, float w, float lh, Font f) { return float(lines_of(s, size, w, f)) * size * lh; }
float text(float x, float y, float w, const char* s, float size, Rgb c, float lh, Align a, Font f, int weight, bool italic) {
    Node* n = take(bliss::UI_RICH);
    const float high = float(lines_of(s, size, w, f)) * size * lh;
    if (!n) return high;
    static bool styled = false;
    if (!styled) {
        styled = true;
        game::world_ui_text_style("menu_body", "drop=0 indent=0 after=0 font=Cormorant");
        game::world_ui_text_style("menu_display", "drop=0 indent=0 after=0 font=Cinzel");
        game::world_ui_text_style("menu_italic", "drop=0 indent=0 after=0 font=\"Cormorant Italic\"");
    }
    place(*n, x, y, w, high + size * lh);                 // (a line to spare: the measure is an estimate, and a line cut off is worse)
    colour(*n, 5, bliss::UIF_RICH_R, c, 1.f);
    put(*n, 9, bliss::UIF_RICH_SIZE, size);
    put(*n, 10, bliss::UIF_RICH_ALIGN, float(a));
    put(*n, 11, bliss::UIF_RICH_LINE_HEIGHT, lh);
    put(*n, 12, bliss::UIF_RICH_WEIGHT, float(weight));
    put(*n, 16, bliss::UIF_RICH_ITALIC, italic ? 1.f : 0.f);
    put(*n, 13, bliss::UIF_RICH_INDENT, 0.f); put(*n, 14, bliss::UIF_RICH_DROP, 0.f); put(*n, 15, bliss::UIF_RICH_PARA_SPACE, 0.f);
    static char rich[2048];
    std::snprintf(rich, sizeof(rich), "<p=%s>%s", f == DISPLAY ? "menu_display" : f == ITALIC ? "menu_italic" : "menu_body", s);
    const char* was = game::world_ui_text(n->id);
    if (!was || std::strcmp(was, rich)) game::world_ui_set_text(n->id, rich);
    return high;
}

void line(float x0, float y0, float x1, float y1, float w, Rgb c) {
    const float dx = x1 - x0, dy = y1 - y0, len = std::sqrt(dx * dx + dy * dy);
    Box b;
    b.bg = c; b.bg_a = 1.f; b.radius = w / 2.f;
    b.turn = std::atan2(dy, dx) * 57.29578f;
    panel((x0 + x1) / 2.f - len / 2.f, (y0 + y1) / 2.f - w / 2.f, len, w, b);    // (turned about its middle)
}

// The two faces' widths, thousandths of the size, ' ' to '~' (Cormorant at 500, Cinzel at 500; art/tools/font_widths.py).
// Anything past ASCII is taken as an 'o': a dash, a curly quote, an accent
#include "mm_menu_widths.inc"
float width_of(const char* s, float size, Font f, float spacing) {
    if (size < g_least) size = g_least;                   // (drawn no smaller than the floor: play_begin)
    const short* t = f == DISPLAY ? WIDTHS_CINZEL : WIDTHS_CORMORANT;
    int sum = 0;
    const int gap = int(spacing * 1000.f);
    for (; *s; ++s) {
        const unsigned char u = static_cast<unsigned char>(*s);
        if ((u & 0xC0) == 0x80) continue;                 // (a letter's later bytes)
        sum += t[u >= 32 && u < 127 ? u - 32 : 'o' - 32] + gap;
    }
    return float(sum) * size / 1000.f;
}

int clicked() { return g_click; }
int hovered() { return g_hover; }
bool pad() { return g_input_pad; }
Rgb accent() { float a[3]; hud_accent(a); return { a[0], a[1], a[2] }; }

} // namespace menu
} // namespace mm
