// ---- THE READING VIEW (2026-11-30; docs/reading.md) ------------------------------------------------
// ---------------------------------------------------------------------------------------------
// Included by shell/main.cpp in BOTH builds. Reading a book should feel like reading a page of a
// book, not a HUD panel: a page background (an open spread, a scroll, a tablet) with the text laid
// out INTO it, in a period serif, in ink that multiplies the paper. HELD (design ruling, 2026-11-30: art's
// cut-outs), the book is held up in front of the camera, the world going on behind it, a little
// dimmed and blurred, the book breathing; or full screen, CONTAIN or COVER.
//
// A LAYOUT is data (docs/reading.md ▸ Layouts; a project's assets/reading/<name>.json, published into
// the index and defined by the shell at boot, or world_reading_define): the background's sprite
// and its size in pixels, the text rects ON it in those pixels (a book: the left and right pages;
// a page: one; a scroll: the one tall window between the rolled ends), and the type (family,
// size, ink, line height, alignment, indent, a drop cap, the multiply). Two are built in, "book"
// and "scroll", on a procedural parchment the shells paint (sprites "@parchment_spread" and
// "@parchment_scroll"), so a game reads before art's backgrounds arrive.
//
// THE VIEW is ordinary UI: a canvas fitted to the screen with the background's size as its
// reference (so a rect in image pixels is a rect in reference px, and the type scales with the
// page), a backdrop, the background, and a UiRichText per page rect (a scroll's in a UiScroll).
// While it is open it is the ONLY canvas laid out and drawn (UiSystem::set_exclusive): the HUD is
// hidden, untouched, and comes back as it was. It does not touch the pointer lock: a game that
// wants the cursor for clicks on the pages releases it (world_pointer_lock(false)) when it opens.
// Presentation only: nothing here is sim state, hashed or sent.

struct ReadingLayout {
    std::string name, image, font;
    int kind = 0;                       // READING_BOOK / READING_PAGE / READING_SCROLL
    float iw = 1600, ih = 1000;         // the background's pixels
    int pages = 2;
    float rect[2][4] = {};              // x, y, w, h in the background's pixels
    float size = 22, line_height = 1.45f, para_space = 8, indent = 22, margin = 0;
    int align = 3, drop = 3;            // RichAlign; a drop cap's lines (0 none)
    float ink[4] = { 0.17f, 0.11f, 0.06f, 1 };
    bool multiply = true;
    float backdrop[4] = { 0.05f, 0.04f, 0.035f, 0.92f };
    int fit = 0;                        // game::READING_FIT_CONTAIN / _COVER / _HELD
    float rule_pitch[2] = { 0, 0 }, rule_first[2] = { 0, 0 };   // a ruled page's grid, image px
    // HELD: the height (x the form's scale) and the centre's drop, fractions of the screen's height;
    // the world's blur (px at 1080 lines); the sway (x the default); the hands' grips (image fractions)
    float hold = 0.8f, hold_y = 0.04f, scale = 1, blur = 2.5f, sway = 1;
    float grip[2][2] = { { 0.03f, 0.6f }, { 0.97f, 0.6f } };
};
static std::vector<ReadingLayout> g_read_layouts;
struct ReadingView {
    bool open = false;
    int layout = -1;
    i32 canvas = -1, backdrop = -1, page_img = -1, viewport = -1;
    i32 text[2] = { -1, -1 };
    int at = 0;                         // book: the spread (left page 2 at); page: the page
    int prev_exclusive = -1;
    double t = 0;                       // HELD: seconds open (display time), the sway's clock
    u32 rev[2] = { 0, 0 };              // each page's layout as reading_show last placed the spread on it
};
static ReadingView g_read;

static const char* const READING_SERIF = "\"IM Fell English\", \"EB Garamond\", Garamond, \"Palatino Linotype\", \"Book Antiqua\", Georgia, serif";

static int reading_find(const char* name) {
    for (usize i = 0; i < g_read_layouts.size(); ++i) if (g_read_layouts[i].name == (name ? name : "")) return int(i);
    return -1;
}
static void reading_builtins() {
    if (reading_find("book") < 0) {
        ReadingLayout b;
        b.name = "book"; b.image = "@parchment_spread"; b.kind = 0; b.iw = 1600; b.ih = 1000; b.pages = 2;
        const float r[2][4] = { { 150, 120, 560, 760 }, { 890, 120, 560, 760 } };
        std::memcpy(b.rect, r, sizeof r);
        b.font = READING_SERIF;
        g_read_layouts.push_back(b);
    }
    if (reading_find("scroll") < 0) {
        ReadingLayout s;
        s.name = "scroll"; s.image = "@parchment_scroll"; s.kind = 2; s.iw = 900; s.ih = 1400; s.pages = 1;
        const float r[4] = { 140, 230, 620, 940 };
        std::memcpy(s.rect[0], r, sizeof r);
        s.font = READING_SERIF; s.drop = 2;
        s.size = 30;                    // a tall image fitted to a wide screen is drawn small: larger type
        g_read_layouts.push_back(s);
    }
}

namespace game {

bool world_reading_define(const ReadingLayoutDef& d) {
    if (!d.name || !d.name[0] || d.image_w <= 0 || d.image_h <= 0) return false;
    reading_builtins();
    ReadingLayout L;
    L.name = d.name; L.image = d.image ? d.image : ""; L.font = (d.font && d.font[0]) ? d.font : READING_SERIF;
    L.kind = d.kind < 0 ? 0 : d.kind > 2 ? 2 : d.kind;
    L.iw = d.image_w; L.ih = d.image_h;
    L.pages = L.kind == READING_BOOK ? 2 : 1;
    for (int p = 0; p < L.pages; ++p) for (int k = 0; k < 4; ++k) L.rect[p][k] = d.rect[p][k];
    if (L.kind == READING_BOOK && d.rect[1][2] <= 0) return false;              // a book has two pages
    if (d.size > 0) L.size = d.size;
    if (d.line_height > 0) L.line_height = d.line_height;
    if (d.para_space >= 0) L.para_space = d.para_space;
    if (d.indent >= 0) L.indent = d.indent;
    L.margin = d.margin > 0 ? d.margin : 0;
    L.align = d.align < 0 ? 3 : d.align > 3 ? 3 : d.align;
    L.drop = d.drop_cap < 0 ? 0 : d.drop_cap > 8 ? 8 : d.drop_cap;
    if (d.ink[3] > 0) for (int k = 0; k < 4; ++k) L.ink[k] = d.ink[k];
    L.multiply = d.multiply;
    L.fit = d.fit == READING_FIT_COVER ? 1 : 0;
    for (int p = 0; p < 2; ++p) {
        L.rule_pitch[p] = d.rule_pitch[p] > 1.f ? d.rule_pitch[p] : 0.f;
        L.rule_first[p] = d.rule_first[p];
    }
    if (d.fit == READING_FIT_HELD) {
        L.fit = READING_FIT_HELD;
        const float dim[4] = { 0.03f, 0.025f, 0.02f, 0.18f };            // the world behind, only a little dimmed
        std::memcpy(L.backdrop, dim, sizeof dim);
        if (d.hold > 0) L.hold = d.hold > 1.2f ? 1.2f : d.hold;
        if (d.hold_y >= -0.5f && d.hold_y != -1.f) L.hold_y = d.hold_y > 0.5f ? 0.5f : d.hold_y;
        if (d.scale > 0) L.scale = d.scale > 2.f ? 2.f : d.scale;
        if (d.blur >= 0) L.blur = d.blur > 24.f ? 24.f : d.blur;
        if (d.sway >= 0) L.sway = d.sway > 4.f ? 4.f : d.sway;
        for (int g = 0; g < 2; ++g)
            if (d.grip[g][0] >= 0 && d.grip[g][1] >= 0) { L.grip[g][0] = d.grip[g][0]; L.grip[g][1] = d.grip[g][1]; }
    }
    if (d.backdrop[3] >= 0) for (int k = 0; k < 4; ++k) L.backdrop[k] = d.backdrop[k];
    const int at = reading_find(d.name);
    if (at >= 0) g_read_layouts[usize(at)] = L; else g_read_layouts.push_back(L);
    return true;
}

bool world_reading_is_open() { return g_read.open; }

void world_reading_close() {
    if (!g_read.open) return;
    g_uisys.remove(g_read.canvas);
    g_uisys.set_exclusive(g_read.prev_exclusive >= 0 && g_uisys.valid(g_read.prev_exclusive) ? g_read.prev_exclusive : -1);
    g_read = ReadingView{};
}

static void reading_show() {
    const ReadingLayout& L = g_read_layouts[usize(g_read.layout)];
    if (L.kind == READING_SCROLL) return;
    const int count = g_uisys.rich_page_count(g_read.text[0]);
    if (L.kind == READING_BOOK) {
        const int last = count > 0 ? (count - 1) / 2 : 0;
        if (g_read.at > last) g_read.at = last;
        if (g_read.at < 0) g_read.at = 0;
        g_uisys.rich_set_page(g_read.text[0], 2 * g_read.at);
        const bool right = 2 * g_read.at + 1 < count;        // an odd page count leaves the last right page blank
        g_uisys.set(g_read.text[1], UIF_VISIBLE, right ? 1.f : 0.f);
        if (right) g_uisys.rich_set_page(g_read.text[1], 2 * g_read.at + 1);
    } else {
        if (g_read.at > count - 1) g_read.at = count - 1;
        if (g_read.at < 0) g_read.at = 0;
        g_uisys.rich_set_page(g_read.text[0], g_read.at);
    }
    for (int p = 0; p < 2; ++p) g_read.rev[p] = g_read.text[p] >= 0 ? g_uisys.rich_rev(g_read.text[p]) : 0;
}

bool world_reading_open(const char* layout, const char* markup, int page) {
    reading_builtins();
    const int li = reading_find(layout && layout[0] ? layout : "book");
    if (li < 0) return false;
    world_reading_close();
    const ReadingLayout& L = g_read_layouts[usize(li)];
    ReadingView v;
    v.layout = li;
    v.prev_exclusive = g_uisys.exclusive();
    v.canvas = g_uisys.add(-1, UI_CANVAS);
    if (v.canvas < 0) return false;
    // the background's pixels ARE the reference: fitted to the screen (scale_mode 2000), whole
    g_uisys.set(v.canvas, UIF_REF_W, L.iw);
    g_uisys.set(v.canvas, UIF_REF_H, L.ih);
    g_uisys.set(v.canvas, UIF_SCALE_MODE, 2.f);
    auto box = [](i32 e, float x, float y, float w, float h) {          // anchored at the parent's top-left
        g_uisys.set(e, UIF_ANCHOR_MIN_X, 0); g_uisys.set(e, UIF_ANCHOR_MIN_Y, 0);
        g_uisys.set(e, UIF_ANCHOR_MAX_X, 0); g_uisys.set(e, UIF_ANCHOR_MAX_Y, 0);
        g_uisys.set(e, UIF_OFFSET_L, x); g_uisys.set(e, UIF_OFFSET_T, y);
        g_uisys.set(e, UIF_OFFSET_R, -(x + w)); g_uisys.set(e, UIF_OFFSET_B, -(y + h));
    };
    auto plain = [](i32 e, float r, float g, float b, float a) {
        g_uisys.set(e, UIF_BG_R, r); g_uisys.set(e, UIF_BG_G, g); g_uisys.set(e, UIF_BG_B, b); g_uisys.set(e, UIF_BG_A, a);
        g_uisys.set(e, UIF_BORDER_W, 0); g_uisys.set(e, UIF_RADIUS, 0);
    };
    // the room behind the page, dimmed: the whole screen
    v.backdrop = g_uisys.add(v.canvas, UI_PANEL);
    g_uisys.set(v.backdrop, UIF_ANCHOR_MAX_X, 1); g_uisys.set(v.backdrop, UIF_ANCHOR_MAX_Y, 1);
    g_uisys.set(v.backdrop, UIF_OFFSET_R, 0); g_uisys.set(v.backdrop, UIF_OFFSET_B, 0);
    plain(v.backdrop, L.backdrop[0], L.backdrop[1], L.backdrop[2], L.backdrop[3]);
    // the background, its own size, centred
    v.page_img = g_uisys.add(v.canvas, UI_PANEL);
    g_uisys.set(v.page_img, UIF_ANCHOR_MIN_X, 0.5f); g_uisys.set(v.page_img, UIF_ANCHOR_MIN_Y, 0.5f);
    g_uisys.set(v.page_img, UIF_ANCHOR_MAX_X, 0.5f); g_uisys.set(v.page_img, UIF_ANCHOR_MAX_Y, 0.5f);
    g_uisys.set(v.page_img, UIF_OFFSET_L, -L.iw / 2); g_uisys.set(v.page_img, UIF_OFFSET_T, -L.ih / 2);
    g_uisys.set(v.page_img, UIF_OFFSET_R, -L.iw / 2); g_uisys.set(v.page_img, UIF_OFFSET_B, -L.ih / 2);
    plain(v.page_img, 0, 0, 0, 0);
    g_uisys.set_image(v.page_img, L.image.c_str());
    const u32 t_rich = u32(g_uisys.type_rich());
    auto text_node = [&](i32 parent, int p) {
        const i32 e = g_uisys.add(parent, UI_RICH);
        if (e < 0) return e;
        g_comps.set_field(t_rich, e, 1, i32(g_table.add_str_side(L.font.c_str())));
        g_uisys.set(e, UIF_RICH_SIZE, L.size);
        g_uisys.set(e, UIF_RICH_R, L.ink[0]); g_uisys.set(e, UIF_RICH_G, L.ink[1]);
        g_uisys.set(e, UIF_RICH_B, L.ink[2]); g_uisys.set(e, UIF_RICH_A, L.ink[3]);
        g_uisys.set(e, UIF_RICH_ALIGN, float(L.align));
        const bool ruled = L.rule_pitch[p] > 0.f && L.kind != READING_SCROLL;
        g_uisys.set(e, UIF_RICH_LINE_HEIGHT, ruled ? L.rule_pitch[p] / L.size : L.line_height);
        g_uisys.set(e, UIF_RICH_PARA_SPACE, ruled ? 0.f : L.para_space);
        g_uisys.set(e, UIF_RICH_INDENT, L.indent);
        g_uisys.set(e, UIF_RICH_DROP, float(L.drop));
        g_uisys.set(e, UIF_RICH_BLEND, L.multiply ? 1.f : 0.f);
        g_uisys.set_text(e, markup ? markup : "");
        return e;
    };
    const float m = L.margin;
    if (L.kind == READING_SCROLL) {
        // the window between the rolled ends scrolls; the text in it is one long page, as tall as it runs
        const float* r = L.rect[0];
        v.viewport = g_uisys.add(v.page_img, UI_SCROLL);
        box(v.viewport, r[0] + m, r[1] + m, r[2] - 2 * m, r[3] - 2 * m);
        v.text[0] = text_node(v.viewport, 0);
        box(v.text[0], 0, 0, r[2] - 2 * m, 1000000.f);                    // laid out tall, then cut to its text (reading_frame)
    } else {
        for (int p = 0; p < L.pages; ++p) {
            const float* r = L.rect[p];
            v.text[p] = text_node(v.page_img, p);
            box(v.text[p], r[0] + m, r[1] + m, r[2] - 2 * m, r[3] - 2 * m);
        }
    }
    if (v.text[0] < 0 || (L.kind == READING_BOOK && v.text[1] < 0)) { g_uisys.remove(v.canvas); return false; }
    v.at = page < 0 ? 0 : (L.kind == READING_BOOK ? page / 2 : page);
    v.open = true;
    g_read = v;
    g_uisys.set_exclusive(v.canvas);
    g_uisys.solve(g_ui_vw, g_ui_vh);                                      // laid out now: page counts are known
    reading_show();
    return true;
}

int world_reading_page() {
    if (!g_read.open) return -1;
    const ReadingLayout& L = g_read_layouts[usize(g_read.layout)];
    if (L.kind == READING_SCROLL) return int(g_uisys.get(g_read.viewport, UIF_SCROLL_Y));
    return L.kind == READING_BOOK ? 2 * g_read.at : g_read.at;
}
int world_reading_page_count() {
    if (!g_read.open) return 0;
    const ReadingLayout& L = g_read_layouts[usize(g_read.layout)];
    return L.kind == READING_SCROLL ? 1 : g_uisys.rich_page_count(g_read.text[0]);
}
void world_reading_goto(int page) {
    if (!g_read.open) return;
    const ReadingLayout& L = g_read_layouts[usize(g_read.layout)];
    if (L.kind == READING_SCROLL) { g_uisys.set(g_read.viewport, UIF_SCROLL_Y, float(page < 0 ? 0 : page)); return; }
    g_read.at = L.kind == READING_BOOK ? page / 2 : page;
    reading_show();
}
void world_reading_turn(int dir) {
    if (!g_read.open || !dir) return;
    const ReadingLayout& L = g_read_layouts[usize(g_read.layout)];
    if (L.kind == READING_SCROLL) {                                       // most of a window, so a line carries over
        const float view = L.rect[0][3] - 2 * L.margin;
        float y = g_uisys.get(g_read.viewport, UIF_SCROLL_Y) + float(dir) * view * 0.85f;
        g_uisys.set(g_read.viewport, UIF_SCROLL_Y, y < 0 ? 0 : y);       // the far end is clamped by solve
        return;
    }
    g_read.at += dir > 0 ? 1 : -1;
    reading_show();
}

int world_reading_drive() {
    if (!g_read.open) return 0;
    const InputSystem& in = g_engine.input();
    const ReadingLayout& L = g_read_layouts[usize(g_read.layout)];
    int r = 0;
    const int before = world_reading_page();
    if (in.nav_pressed(NAVV_RIGHT) || in.nav_pressed(NAVV_TAB_NEXT)) world_reading_turn(1);
    if (in.nav_pressed(NAVV_LEFT) || in.nav_pressed(NAVV_TAB_PREV)) world_reading_turn(-1);
    if (L.kind == READING_SCROLL) {
        const float line = L.size * L.line_height;
        if (in.nav_pressed(NAVV_DOWN)) g_uisys.set(g_read.viewport, UIF_SCROLL_Y, g_uisys.get(g_read.viewport, UIF_SCROLL_Y) + 3 * line);
        if (in.nav_pressed(NAVV_UP)) {
            const float y = g_uisys.get(g_read.viewport, UIF_SCROLL_Y) - 3 * line;
            g_uisys.set(g_read.viewport, UIF_SCROLL_Y, y < 0 ? 0 : y);
        }
    } else if (in.button_pressed(0) && !in.pointer_locked()) {
        // a click on the left half of the background turns back, on the right half forward
        const float* pr = g_uisys.rect_of(g_read.page_img);
        if (pr && in.cursor_x() >= pr[0] && in.cursor_x() <= pr[0] + pr[2] && in.cursor_y() >= pr[1] && in.cursor_y() <= pr[1] + pr[3])
            world_reading_turn(in.cursor_x() < pr[0] + pr[2] * 0.5f ? -1 : 1);
    }
    if (world_reading_page() != before) r = 1;
    if (in.nav_pressed(NAVV_BACK)) r = -1;
    return r;
}

// THE HANDS' HOOK: the image's rect as last laid out (UI px) and its grips on it
bool world_reading_placement(ReadingPlacement& out) {
    out = ReadingPlacement{};
    if (!g_read.open) return false;
    const ReadingLayout& L = g_read_layouts[usize(g_read.layout)];
    const float* pr = g_uisys.rect_of(g_read.page_img);
    if (!pr) return false;
    out.held = L.fit == READING_FIT_HELD;
    for (int k = 0; k < 4; ++k) out.rect[k] = pr[k];
    for (int g = 0; g < 2; ++g) {
        out.grip[g][0] = pr[0] + L.grip[g][0] * pr[2];
        out.grip[g][1] = pr[1] + L.grip[g][1] * pr[3];
    }
    return true;
}

} // namespace game

// Once a frame, before the UI is laid out: the fit (or the held book's place, swaying), a ruled
// page's first baseline, and a scroll's text cut to the height it runs, so the window scrolls to its
// last line and no further. dt_ms: display time, for the sway.
static void reading_frame(double dt_ms) {
    if (!g_read.open) return;
    const ReadingLayout& L = g_read_layouts[usize(g_read.layout)];
    // A PAGE LAID OUT AGAIN (FP-2/FP-3, 2026-12-13: the director's held book showed both pages, only the left, only the right
    // or none, a different one each time): the spread was placed once, on open, goto and turn, from the page count of
    // that moment; a web font landing, a measure invalidated or the box moving lays the pages out again with another
    // count, and the right page's visibility and each node's page stayed what the old count said. Placed again here
    // whenever either page's layout has moved since (rich_page_count lays it out first, so this sees the new count).
    if (L.kind != game::READING_SCROLL) {
        bool moved = false;
        for (int p = 0; p < 2; ++p)
            if (g_read.text[p] >= 0) { g_uisys.rich_page_count(g_read.text[p]); moved |= g_uisys.rich_rev(g_read.text[p]) != g_read.rev[p]; }
        if (moved) game::reading_show();
    }
    g_read.t += (dt_ms > 0 && dt_ms < 100 ? dt_ms : 0) / 1000.0;
    // THE FIT, for this screen: CONTAIN, the whole image; COVER, the screen filled, but never so far
    // that a text rect comes nearer its edge than 4% (the image is centred: a rect's farthest edge
    // from the centre bounds the scale). The canvas is in fit mode, so its reference is set to the screen at that scale; the
    // player's UI scale (which every canvas takes) is divided out, so the page always fits.
    if (L.fit == game::READING_FIT_HELD) {
        // HELD: the cut-out at hold x scale of the screen's height (its aspect kept, never wider than
        // 96% of the screen), centred a little low, breathing: a slow bob and a slower sway, still
        // under reduced motion. The text rects are children of the image, so they go with it.
        const float vw = g_ui_vw > 1 ? g_ui_vw : 1, vh = g_ui_vh > 1 ? g_ui_vh : 1;
        const float s = std::fmin(L.hold * L.scale * vh / L.ih, 0.96f * vw / L.iw);
        const float ps = g_uisys.player_scale() > 0 ? g_uisys.player_scale() : 1.f;
        const float rw = vw * ps / s, rh = vh * ps / s;
        if (std::fabs(g_uisys.get(g_read.canvas, UIF_REF_W) - rw) > 0.01f) g_uisys.set(g_read.canvas, UIF_REF_W, rw);
        if (std::fabs(g_uisys.get(g_read.canvas, UIF_REF_H) - rh) > 0.01f) g_uisys.set(g_read.canvas, UIF_REF_H, rh);
        const double tau = 6.283185307179586;
        const float a = game::world_reduced_motion() ? 0.f : L.sway;
        const float bob = a * 0.006f * vh * float(std::sin(tau * g_read.t / 4.6));          // breathing, ~4.6 s
        const float sway = a * 0.004f * vh * float(std::sin(tau * g_read.t / 7.3 + 1.0));   // a slow drift, ~7.3 s
        const float dx = sway / s, dy = (L.hold_y * vh + bob) / s;                          // screen px to the image's
        const float ox[4] = { -L.iw / 2 + dx, -L.ih / 2 + dy, -L.iw / 2 - dx, -L.ih / 2 - dy };
        const int f[4] = { UIF_OFFSET_L, UIF_OFFSET_T, UIF_OFFSET_R, UIF_OFFSET_B };
        for (int k = 0; k < 4; ++k)
            if (std::fabs(g_uisys.get(g_read.page_img, f[k]) - ox[k]) > 0.001f) g_uisys.set(g_read.page_img, f[k], ox[k]);
    } else {
        const float vw = g_ui_vw > 1 ? g_ui_vw : 1, vh = g_ui_vh > 1 ? g_ui_vh : 1;
        float s = std::fmin(vw / L.iw, vh / L.ih);
        if (L.fit == game::READING_FIT_COVER) {
            float cover = std::fmax(vw / L.iw, vh / L.ih);
            float dx = 1, dy = 1;                                         // the rects' reach from the centre, image px
            for (int p = 0; p < L.pages; ++p) {
                const float* r = L.rect[p];
                dx = std::fmax(dx, std::fmax(std::fabs(r[0] - L.iw / 2), std::fabs(r[0] + r[2] - L.iw / 2)));
                dy = std::fmax(dy, std::fmax(std::fabs(r[1] - L.ih / 2), std::fabs(r[1] + r[3] - L.ih / 2)));
            }
            const float keep = 0.92f;                                     // the text no nearer the screen's edge than 4%
            cover = std::fmin(cover, std::fmin(vw * keep / (2 * dx), vh * keep / (2 * dy)));
            s = std::fmax(s, cover);                                     // never less than the whole image
        }
        const float ps = g_uisys.player_scale() > 0 ? g_uisys.player_scale() : 1.f;
        const float rw = vw * ps / s, rh = vh * ps / s;
        if (std::fabs(g_uisys.get(g_read.canvas, UIF_REF_W) - rw) > 0.01f) g_uisys.set(g_read.canvas, UIF_REF_W, rw);
        if (std::fabs(g_uisys.get(g_read.canvas, UIF_REF_H) - rh) > 0.01f) g_uisys.set(g_read.canvas, UIF_REF_H, rh);
    }
    // A RULED PAGE: its first baseline moved down onto the next rule (the line height is the pitch,
    // so the rest follow). The baseline's place in the box does not depend on the box's height, so
    // this settles in one step and stays.
    if (L.kind != game::READING_SCROLL) {
        for (int p = 0; p < L.pages; ++p) {
            if (L.rule_pitch[p] <= 0.f || g_read.text[p] < 0) continue;
            const RichLayout* R = g_uisys.rich_layout_of(g_read.text[p]);
            if (!R || R->frags.empty()) continue;
            float b0 = 1e30f;
            for (const RichFrag& f : R->frags) if (f.line == 0 && !(f.flags & RICH_FRAG_DROP)) b0 = std::fmin(b0, f.y);
            if (b0 >= 1e29f) continue;
            const float top = L.rect[p][1] + L.margin;                      // the rect's own top
            const float pitch = L.rule_pitch[p];
            float k = std::ceil((top + b0 - L.rule_first[p]) / pitch - 1e-4f);
            const float want_top = L.rule_first[p] + k * pitch - b0;       // the box's top, its first baseline on a rule
            if (std::fabs(g_uisys.get(g_read.text[p], UIF_OFFSET_T) - want_top) > 0.01f)
                g_uisys.set(g_read.text[p], UIF_OFFSET_T, want_top);
        }
        return;
    }
    const RichLayout* R = g_uisys.rich_layout_of(g_read.text[0]);
    if (!R) return;
    float bottom = 0;
    for (const RichFrag& f : R->frags) if (f.y > bottom) bottom = f.y;
    const float h = bottom + L.size * L.line_height;                       // the last line's descent and a line of air
    const float want = -(h);
    if (std::fabs(g_uisys.get(g_read.text[0], UIF_OFFSET_B) - want) > 0.5f) g_uisys.set(g_read.text[0], UIF_OFFSET_B, want);
}

// ---- exports: the shell defines the published layouts; tests and tools drive the view ----
// bliss_reading_define(name, kind, image, font, nums, n): nums = image_w, image_h, then the two
// rects (x, y, w, h each; a page's or scroll's second is 0s), size, line_height, para_space, indent,
// margin, align, drop_cap, multiply, ink rgba, backdrop rgba (a backdrop alpha < 0 keeps the default),
// and (optional, n >= 31) fit, rule pitch left / right, first rule left / right (image px).
// (optional, n >= 41) hold, hold_y, scale, blur, sway, left grip x, y, right grip x, y (READING_FIT_HELD).
BLISS_EXPORT int bliss_reading_define(const char* name, int kind, const char* image, const char* font, const float* nums, int n) {
    if (!nums || n < 26) return 0;
    game::ReadingLayoutDef d{};
    d.name = name; d.kind = kind; d.image = image; d.font = font;
    d.image_w = nums[0]; d.image_h = nums[1];
    for (int k = 0; k < 4; ++k) { d.rect[0][k] = nums[2 + k]; d.rect[1][k] = nums[6 + k]; }
    d.size = nums[10]; d.line_height = nums[11]; d.para_space = nums[12]; d.indent = nums[13]; d.margin = nums[14];
    d.align = int(nums[15]); d.drop_cap = int(nums[16]); d.multiply = nums[17] >= 0.5f;
    for (int k = 0; k < 4; ++k) { d.ink[k] = nums[18 + k]; d.backdrop[k] = nums[22 + k]; }
    if (n >= 31) {                                    // appended: fit, then each page's rule pitch and first rule
        d.fit = int(nums[26]);
        d.rule_pitch[0] = nums[27]; d.rule_pitch[1] = nums[28];
        d.rule_first[0] = nums[29]; d.rule_first[1] = nums[30];
    }
    if (n >= 41) {                                    // appended: the held book
        d.hold = nums[31]; d.hold_y = nums[32]; d.scale = nums[33]; d.blur = nums[34]; d.sway = nums[35];
        d.grip[0][0] = nums[36]; d.grip[0][1] = nums[37]; d.grip[1][0] = nums[38]; d.grip[1][1] = nums[39];
        (void)nums[40];                               // (reserved)
    }
    return game::world_reading_define(d) ? 1 : 0;
}
// a page's buffer for bliss_reading_define's numbers (the shells have no malloc)
static float g_read_scratch[48];
BLISS_EXPORT float* bliss_reading_scratch() { return g_read_scratch; }
BLISS_EXPORT int bliss_reading_open(const char* layout, const char* markup, int page) { return game::world_reading_open(layout, markup, page) ? 1 : 0; }
BLISS_EXPORT void bliss_reading_close() { game::world_reading_close(); }
BLISS_EXPORT int bliss_reading_is_open() { return game::world_reading_is_open() ? 1 : 0; }
BLISS_EXPORT int bliss_reading_page() { return game::world_reading_page(); }
BLISS_EXPORT int bliss_reading_page_count() { return game::world_reading_page_count(); }
BLISS_EXPORT void bliss_reading_turn(int dir) { game::world_reading_turn(dir); }
BLISS_EXPORT void bliss_reading_goto(int page) { game::world_reading_goto(page); }
// the view's nodes, for a shell or a test: 0 canvas, 1 backdrop, 2 background, 3 viewport, 4/5 the text
BLISS_EXPORT int bliss_reading_node(int k) {
    const i32 v[6] = { g_read.canvas, g_read.backdrop, g_read.page_img, g_read.viewport, g_read.text[0], g_read.text[1] };
    return (k >= 0 && k < 6) ? v[k] : -1;
}
// the shells' part of a HELD view: 0 held (1/0), 1 the world's blur now, CSS px at this screen's height
BLISS_EXPORT float bliss_reading_fx(int k) {
    if (!g_read.open) return 0;
    const ReadingLayout& L = g_read_layouts[usize(g_read.layout)];
    const bool held = L.fit == game::READING_FIT_HELD;
    if (k == 0) return held ? 1.f : 0.f;
    if (k == 1) return held ? L.blur * (g_ui_vh > 1 ? g_ui_vh : 1080.f) / 1080.f : 0.f;
    return 0;
}
// world_reading_placement for a shell or a test: out[0] held, [1..4] rect, [5..8] the grips
BLISS_EXPORT int bliss_reading_placement(float* out) {
    game::ReadingPlacement p;
    if (!out || !game::world_reading_placement(p)) return 0;
    out[0] = p.held ? 1.f : 0.f;
    for (int k = 0; k < 4; ++k) out[1 + k] = p.rect[k];
    out[5] = p.grip[0][0]; out[6] = p.grip[0][1]; out[7] = p.grip[1][0]; out[8] = p.grip[1][1];
    return 1;
}
// the ink's blend of a rich node, for the shells' drawRich (1 = multiply)
BLISS_EXPORT int bliss_ui_rich_blend(int n) { return g_uisys.get(n, UIF_RICH_BLEND) >= 0.5f ? 1 : 0; }
