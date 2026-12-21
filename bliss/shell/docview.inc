// ---- THE DOCUMENT VIEW (2026-11-30; docs/docview.md) -----------------------------------------------
// ---------------------------------------------------------------------------------------------
// Included by shell/main.cpp in BOTH builds. A document shown as a document, not a HUD panel: a background
// (an open spread, a sheet, a long strip, a screen) with the text laid out INTO it, in ink that multiplies the
// paper. HELD (design ruling, 2026-11-30), it is held up in front of the camera, the world going on behind it, a
// little dimmed and blurred, the document breathing; or full screen, CONTAIN or COVER.
//
// A LAYOUT is data (docs/docview.md ▸ Layouts; a project's assets/docview/<name>.json, published into
// the index and defined by the shell at boot, or world_docview_define): the background's sprite
// and its size in pixels, the text rects ON it in those pixels (a spread: the left and right pages;
// a single: one; a scroll: one tall window), and the type (family, size, ink, line height, alignment, indent,
// a drop cap, the multiply). Three are built in, "spread", "single" and "scroll", on a procedural paper the
// shells paint (sprites "@paper_spread" and "@paper_single"), so a project reads before its backgrounds arrive.
// WHAT KINDS OF DOCUMENT A GAME HAS, their sizes in the hand and their typefaces are the project's
// (project.json "docview"; docs/docview.md ▸ Forms and fonts).
//
// THE VIEW is ordinary UI: a canvas fitted to the screen with the background's size as its
// reference (so a rect in image pixels is a rect in reference px, and the type scales with the
// page), a backdrop, the background, and a UiRichText per page rect (a scroll's in a UiScroll).
// While it is open it is the ONLY canvas laid out and drawn (UiSystem::set_exclusive): the HUD is
// hidden, untouched, and comes back as it was. It does not touch the pointer lock: a game that
// wants the cursor for clicks on the pages releases it (world_pointer_lock(false)) when it opens.
// Presentation only: nothing here is sim state, hashed or sent.

struct DocviewLayout {
    std::string name, image, font;
    int kind = 0;                       // DOCVIEW_SPREAD / DOCVIEW_SINGLE / DOCVIEW_SCROLL
    float iw = 1600, ih = 1000;         // the background's pixels
    int pages = 2;
    float rect[2][4] = {};              // x, y, w, h in the background's pixels
    float size = 22, line_height = 1.45f, para_space = 8, indent = 22, margin = 0;
    int align = 3, drop = 3;            // RichAlign; a drop cap's lines (0 none)
    float ink[4] = { 0.17f, 0.11f, 0.06f, 1 };
    bool multiply = true;
    float backdrop[4] = { 0.05f, 0.04f, 0.035f, 0.92f };
    int fit = 0;                        // game::DOCVIEW_FIT_CONTAIN / _COVER / _HELD
    float rule_pitch[2] = { 0, 0 }, rule_first[2] = { 0, 0 };   // a ruled page's grid, image px
    // HELD: the height (x the form's scale) and the centre's drop, fractions of the screen's height;
    // the world's blur (px at 1080 lines); the sway (x the default); the hands' grips (image fractions)
    float hold = 0.8f, hold_y = 0.04f, scale = 1, blur = 2.5f, sway = 1;
    float grip[2][2] = { { 0.03f, 0.6f }, { 0.97f, 0.6f } };
};
static std::vector<DocviewLayout> g_doc_layouts;
struct DocviewView {
    bool open = false;
    int layout = -1;
    i32 canvas = -1, backdrop = -1, page_img = -1, viewport = -1;
    i32 text[2] = { -1, -1 };
    i32 mark = -1;                      // the page mark (a rich node under the page; none on a scroll)
    std::string mark_text;              // what it shows now ("" hidden)
    int at = 0;                         // spread: which one (left page 2 at); single: the page
    int prev_exclusive = -1;
    double t = 0;                       // HELD: seconds open (display time), the sway's clock
    u32 rev[2] = { 0, 0 };              // each page's layout as docview_show last placed the spread on it
};
static DocviewView g_doc;
static float g_doc_lift = 0.f;            // world_docview_lift: the held document raised, a fraction of the screen's height
static std::string g_doc_mark_fmt = "%d / %d";              // world_docview_page_mark
static u32 g_doc_opens = 0;                                  // views opened, so a drive sees its hook open another
static game::DocviewEndFn g_doc_end_fn = nullptr;            // world_docview_on_end
static void* g_doc_end_user = nullptr;

static const char* const DOCVIEW_SERIF = "Georgia, \"Palatino Linotype\", \"Times New Roman\", serif";

static int docview_find(const char* name) {
    for (usize i = 0; i < g_doc_layouts.size(); ++i) if (g_doc_layouts[i].name == (name ? name : "")) return int(i);
    return -1;
}
static void docview_builtins() {
    if (docview_find("spread") < 0) {
        DocviewLayout b;
        b.name = "spread"; b.image = "@paper_spread"; b.kind = 0; b.iw = 1600; b.ih = 1000; b.pages = 2;
        const float r[2][4] = { { 150, 120, 560, 760 }, { 890, 120, 560, 760 } };
        std::memcpy(b.rect, r, sizeof r);
        b.font = DOCVIEW_SERIF;
        g_doc_layouts.push_back(b);
    }
    for (const char* name : { "single", "scroll" }) {
        if (docview_find(name) >= 0) continue;
        DocviewLayout s;
        s.name = name; s.image = "@paper_single"; s.kind = std::strcmp(name, "scroll") ? 1 : 2; s.iw = 900; s.ih = 1400; s.pages = 1;
        const float r[4] = { 140, 230, 620, 940 };
        std::memcpy(s.rect[0], r, sizeof r);
        s.font = DOCVIEW_SERIF; s.drop = 2;
        s.size = 30;                    // a tall image fitted to a wide screen is drawn small: larger type
        g_doc_layouts.push_back(s);
    }
}

namespace game {

bool world_docview_define(const DocviewLayoutDef& d) {
    if (!d.name || !d.name[0] || d.image_w <= 0 || d.image_h <= 0) return false;
    docview_builtins();
    DocviewLayout L;
    L.name = d.name; L.image = d.image ? d.image : ""; L.font = (d.font && d.font[0]) ? d.font : DOCVIEW_SERIF;
    L.kind = d.kind < 0 ? 0 : d.kind > 2 ? 2 : d.kind;
    L.iw = d.image_w; L.ih = d.image_h;
    L.pages = L.kind == DOCVIEW_SPREAD ? 2 : 1;
    for (int p = 0; p < L.pages; ++p) for (int k = 0; k < 4; ++k) L.rect[p][k] = d.rect[p][k];
    if (L.kind == DOCVIEW_SPREAD && d.rect[1][2] <= 0) return false;              // a spread has two pages
    if (d.size > 0) L.size = d.size;
    if (d.line_height > 0) L.line_height = d.line_height;
    if (d.para_space >= 0) L.para_space = d.para_space;
    if (d.indent >= 0) L.indent = d.indent;
    L.margin = d.margin > 0 ? d.margin : 0;
    L.align = d.align < 0 ? 3 : d.align > 3 ? 3 : d.align;
    L.drop = d.drop_cap < 0 ? 0 : d.drop_cap > 8 ? 8 : d.drop_cap;
    if (d.ink[3] > 0) for (int k = 0; k < 4; ++k) L.ink[k] = d.ink[k];
    L.multiply = d.multiply;
    L.fit = d.fit == DOCVIEW_FIT_COVER ? 1 : 0;
    for (int p = 0; p < 2; ++p) {
        L.rule_pitch[p] = d.rule_pitch[p] > 1.f ? d.rule_pitch[p] : 0.f;
        L.rule_first[p] = d.rule_first[p];
    }
    if (d.fit == DOCVIEW_FIT_HELD) {
        L.fit = DOCVIEW_FIT_HELD;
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
    const int at = docview_find(d.name);
    if (at >= 0) g_doc_layouts[usize(at)] = L; else g_doc_layouts.push_back(L);
    return true;
}

bool world_docview_is_open() { return g_doc.open; }

static void docview_close_quiet() {               // (open's: one view replacing another keeps the lift)
    if (!g_doc.open) return;
    g_uisys.remove(g_doc.canvas);
    g_uisys.set_exclusive(g_doc.prev_exclusive >= 0 && g_uisys.valid(g_doc.prev_exclusive) ? g_doc.prev_exclusive : -1);
    g_doc = DocviewView{};
}
void world_docview_close() {
    docview_close_quiet();
    g_doc_lift = 0.f;                                 // (kept while one view replaces another, 0 again when the view closes)
}

static void docview_show() {
    const DocviewLayout& L = g_doc_layouts[usize(g_doc.layout)];
    if (L.kind == DOCVIEW_SCROLL) return;
    const int count = g_uisys.rich_page_count(g_doc.text[0]);
    if (L.kind == DOCVIEW_SPREAD) {
        const int last = count > 0 ? (count - 1) / 2 : 0;
        if (g_doc.at > last) g_doc.at = last;
        if (g_doc.at < 0) g_doc.at = 0;
        g_uisys.rich_set_page(g_doc.text[0], 2 * g_doc.at);
        const bool right = 2 * g_doc.at + 1 < count;        // an odd page count leaves the last right page blank
        g_uisys.set(g_doc.text[1], UIF_VISIBLE, right ? 1.f : 0.f);
        if (right) g_uisys.rich_set_page(g_doc.text[1], 2 * g_doc.at + 1);
    } else {
        if (g_doc.at > count - 1) g_doc.at = count - 1;
        if (g_doc.at < 0) g_doc.at = 0;
        g_uisys.rich_set_page(g_doc.text[0], g_doc.at);
    }
    for (int p = 0; p < 2; ++p) g_doc.rev[p] = g_doc.text[p] >= 0 ? g_uisys.rich_rev(g_doc.text[p]) : 0;
    // THE PAGE MARK: shown only while there is more than one view to turn to
    const int views = L.kind == DOCVIEW_SPREAD ? (count + 1) / 2 : count;
    std::string want;
    if (views > 1 && !g_doc_mark_fmt.empty()) {
        char buf[96];
        std::snprintf(buf, sizeof(buf), g_doc_mark_fmt.c_str(), g_doc.at + 1, views);
        want = buf;
    }
    if (g_doc.mark >= 0 && want != g_doc.mark_text) {
        g_doc.mark_text = want;
        g_uisys.set_text(g_doc.mark, want.c_str());
        g_uisys.set(g_doc.mark, UIF_VISIBLE, want.empty() ? 0.f : 1.f);
    }
}

bool world_docview_open(const char* layout, const char* markup, int page) {
    docview_builtins();
    const int li = docview_find(layout && layout[0] ? layout : "spread");
    if (li < 0) return false;
    docview_close_quiet();
    const DocviewLayout& L = g_doc_layouts[usize(li)];
    DocviewView v;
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
    // the world behind the page, dimmed: the whole screen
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
        const bool ruled = L.rule_pitch[p] > 0.f && L.kind != DOCVIEW_SCROLL;
        g_uisys.set(e, UIF_RICH_LINE_HEIGHT, ruled ? L.rule_pitch[p] / L.size : L.line_height);
        g_uisys.set(e, UIF_RICH_PARA_SPACE, ruled ? 0.f : L.para_space);
        g_uisys.set(e, UIF_RICH_INDENT, L.indent);
        g_uisys.set(e, UIF_RICH_DROP, float(L.drop));
        g_uisys.set(e, UIF_RICH_BLEND, L.multiply ? 1.f : 0.f);
        g_uisys.set_text(e, markup ? markup : "");
        return e;
    };
    const float m = L.margin;
    if (L.kind == DOCVIEW_SCROLL) {
        // the window scrolls; the text in it is one long page, as tall as it runs
        const float* r = L.rect[0];
        v.viewport = g_uisys.add(v.page_img, UI_SCROLL);
        box(v.viewport, r[0] + m, r[1] + m, r[2] - 2 * m, r[3] - 2 * m);
        v.text[0] = text_node(v.viewport, 0);
        box(v.text[0], 0, 0, r[2] - 2 * m, 1000000.f);                    // laid out tall, then cut to its text (docview_frame)
    } else {
        // A SPREAD'S PAGES SHARE ONE TEXT BOX (2026-12-20: the end of a right page was never shown). Each page's node lays the
        // WHOLE text out in its own box and shows its own page 2k or 2k+1; the count is the left node's. In boxes of different
        // sizes the two paginate differently: a narrower right page wrapped more lines, so what the left's count put on page
        // 2k+1 ran past the right page's box onto a page 2k+2 never shown, and at every spread lines were skipped or repeated.
        // So both get the same box, the narrower width and the shorter height of the two rects, each at its own rect's top left
        // (a ruled spread's heights are set again with its rules: docview_frame)
        float bw = L.rect[0][2], bh = L.rect[0][3];
        for (int p = 1; p < L.pages; ++p) { bw = std::fmin(bw, L.rect[p][2]); bh = std::fmin(bh, L.rect[p][3]); }
        bw -= 2 * m; bh -= 2 * m;
        for (int p = 0; p < L.pages; ++p) {
            const float* r = L.rect[p];
            v.text[p] = text_node(v.page_img, p);
            box(v.text[p], r[0] + m, r[1] + m, bw, bh);
        }
    }
    if (v.text[0] < 0 || (L.kind == DOCVIEW_SPREAD && v.text[1] < 0)) { g_uisys.remove(v.canvas); return false; }
    if (L.kind != DOCVIEW_SCROLL) {
        // THE PAGE MARK: centred under the text rects, a line of small type in the page's ink, kept on the image
        float x0 = L.rect[0][0], x1 = L.rect[0][0] + L.rect[0][2], bot = L.rect[0][1] + L.rect[0][3];
        for (int p = 1; p < L.pages; ++p) {
            x0 = std::fmin(x0, L.rect[p][0]); x1 = std::fmax(x1, L.rect[p][0] + L.rect[p][2]);
            bot = std::fmax(bot, L.rect[p][1] + L.rect[p][3]);
        }
        const float ms = L.size * 0.72f, mh = ms * 1.8f;
        const float my = std::fmin(bot + L.size * 0.2f, L.ih - mh);
        v.mark = g_uisys.add(v.page_img, UI_RICH);
        if (v.mark >= 0) {
            g_comps.set_field(t_rich, v.mark, 1, i32(g_table.add_str_side(L.font.c_str())));
            g_uisys.set(v.mark, UIF_RICH_SIZE, ms);
            g_uisys.set(v.mark, UIF_RICH_R, L.ink[0]); g_uisys.set(v.mark, UIF_RICH_G, L.ink[1]);
            g_uisys.set(v.mark, UIF_RICH_B, L.ink[2]); g_uisys.set(v.mark, UIF_RICH_A, L.ink[3] * 0.8f);
            g_uisys.set(v.mark, UIF_RICH_ALIGN, 1.f);                    // centred
            g_uisys.set(v.mark, UIF_RICH_LINE_HEIGHT, 1.2f);
            g_uisys.set(v.mark, UIF_RICH_PARA_SPACE, 0.f);
            g_uisys.set(v.mark, UIF_RICH_INDENT, 0.f);
            g_uisys.set(v.mark, UIF_RICH_DROP, 0.f);
            g_uisys.set(v.mark, UIF_RICH_BLEND, L.multiply ? 1.f : 0.f);
            g_uisys.set(v.mark, UIF_VISIBLE, 0.f);
            box(v.mark, x0, my, x1 - x0, mh);
        }
    }
    v.at = page < 0 ? 0 : (L.kind == DOCVIEW_SPREAD ? page / 2 : page);
    v.open = true;
    g_doc = v;
    ++g_doc_opens;
    g_uisys.set_exclusive(v.canvas);
    g_uisys.solve(g_ui_vw, g_ui_vh);                                      // laid out now: page counts are known
    docview_show();
    return true;
}

int world_docview_page() {
    if (!g_doc.open) return -1;
    const DocviewLayout& L = g_doc_layouts[usize(g_doc.layout)];
    if (L.kind == DOCVIEW_SCROLL) return int(g_uisys.get(g_doc.viewport, UIF_SCROLL_Y));
    return L.kind == DOCVIEW_SPREAD ? 2 * g_doc.at : g_doc.at;
}
int world_docview_page_count() {
    if (!g_doc.open) return 0;
    const DocviewLayout& L = g_doc_layouts[usize(g_doc.layout)];
    return L.kind == DOCVIEW_SCROLL ? 1 : g_uisys.rich_page_count(g_doc.text[0]);
}
void world_docview_goto(int page) {
    if (!g_doc.open) return;
    const DocviewLayout& L = g_doc_layouts[usize(g_doc.layout)];
    if (L.kind == DOCVIEW_SCROLL) { g_uisys.set(g_doc.viewport, UIF_SCROLL_Y, float(page < 0 ? 0 : page)); return; }
    g_doc.at = L.kind == DOCVIEW_SPREAD ? page / 2 : page;
    docview_show();
}
void world_docview_on_end(DocviewEndFn fn, void* user) { g_doc_end_fn = fn; g_doc_end_user = user; }
bool world_docview_set_text(const char* markup) {
    if (!g_doc.open) return false;
    for (int p = 0; p < 2; ++p)
        if (g_doc.text[p] >= 0) g_uisys.set_text(g_doc.text[p], markup ? markup : "");
    g_uisys.solve(g_ui_vw, g_ui_vh);                                      // laid out now: the new page count is known
    docview_show();                                                       // the same page, or the new text's last
    return true;
}
void world_docview_page_mark(const char* fmt) {
    // (two %d at most, and nothing else with a %: the format is the game's text, not a printf of its choosing)
    std::string f = fmt ? fmt : "";
    int ds = 0;
    for (usize i = 0; i < f.size(); ++i)
        if (f[i] == '%') {
            if (i + 1 < f.size() && f[i + 1] == 'd' && ds < 2) { ++ds; ++i; }
            else if (i + 1 < f.size() && f[i + 1] == '%') ++i;
            else { f.insert(i, 1, '%'); ++i; }                            // a stray % shown as itself
        }
    g_doc_mark_fmt = f;
    if (g_doc.open) docview_show();
}
// past the first or last page: the game's hook (it may open another text or close), then 0
static int docview_end(int dir) {
    if (g_doc_end_fn) g_doc_end_fn(dir > 0 ? 1 : -1, g_doc_end_user);
    return 0;
}
int world_docview_turn(int dir) {
    if (!g_doc.open || !dir) return 0;
    const DocviewLayout& L = g_doc_layouts[usize(g_doc.layout)];
    if (L.kind == DOCVIEW_SCROLL) {                                       // most of a window, so a line carries over
        const float view = L.rect[0][3] - 2 * L.margin;
        const float now = g_uisys.get(g_doc.viewport, UIF_SCROLL_Y);
        const float run = -g_uisys.get(g_doc.text[0], UIF_OFFSET_B);      // the text's height (docview_frame cuts it)
        if (dir < 0 && now <= 0.5f) return docview_end(dir);
        if (dir > 0 && run > 1.f && run < 999999.f && now >= run - view - 0.5f) return docview_end(dir);
        float y = now + float(dir) * view * 0.85f;
        g_uisys.set(g_doc.viewport, UIF_SCROLL_Y, y < 0 ? 0 : y);       // the far end is clamped by solve
        return 1;
    }
    const int count = g_uisys.rich_page_count(g_doc.text[0]);
    const int last = L.kind == DOCVIEW_SPREAD ? (count > 0 ? (count - 1) / 2 : 0) : (count > 0 ? count - 1 : 0);
    if ((dir < 0 && g_doc.at <= 0) || (dir > 0 && g_doc.at >= last)) return docview_end(dir);
    g_doc.at += dir > 0 ? 1 : -1;
    docview_show();
    return 1;
}

int world_docview_drive() {
    if (!g_doc.open) return 0;
    const InputSystem& in = g_engine.input();
    const DocviewLayout& L = g_doc_layouts[usize(g_doc.layout)];
    int r = 0;
    const int before = world_docview_page();
    const u32 opens = g_doc_opens;
    // (a turn past an end runs the game's hook, which may open another text or close: then this drive is done)
    const auto replaced = [&] { return !g_doc.open || g_doc_opens != opens; };
    if (in.nav_pressed(NAVV_RIGHT) || in.nav_pressed(NAVV_TAB_NEXT)) world_docview_turn(1);
    if (replaced()) return g_doc.open ? 1 : 0;
    if (in.nav_pressed(NAVV_LEFT) || in.nav_pressed(NAVV_TAB_PREV)) world_docview_turn(-1);
    if (replaced()) return g_doc.open ? 1 : 0;
    if (L.kind == DOCVIEW_SCROLL) {
        const float line = L.size * L.line_height;
        if (in.nav_pressed(NAVV_DOWN)) g_uisys.set(g_doc.viewport, UIF_SCROLL_Y, g_uisys.get(g_doc.viewport, UIF_SCROLL_Y) + 3 * line);
        if (in.nav_pressed(NAVV_UP)) {
            const float y = g_uisys.get(g_doc.viewport, UIF_SCROLL_Y) - 3 * line;
            g_uisys.set(g_doc.viewport, UIF_SCROLL_Y, y < 0 ? 0 : y);
        }
    } else if (in.button_pressed(0) && !in.pointer_locked()) {
        // a click on the left half of the background turns back, on the right half forward
        const float* pr = g_uisys.rect_of(g_doc.page_img);
        if (pr && in.cursor_x() >= pr[0] && in.cursor_x() <= pr[0] + pr[2] && in.cursor_y() >= pr[1] && in.cursor_y() <= pr[1] + pr[3])
            world_docview_turn(in.cursor_x() < pr[0] + pr[2] * 0.5f ? -1 : 1);
        if (replaced()) return g_doc.open ? 1 : 0;
    }
    if (world_docview_page() != before) r = 1;
    if (in.nav_pressed(NAVV_BACK)) r = -1;
    return r;
}

void world_docview_lift(float frac) { g_doc_lift = frac < 0.f ? 0.f : frac > 0.2f ? 0.2f : frac; }
// THE HANDS' HOOK: the image's rect as last laid out (UI px) and its grips on it
bool world_docview_placement(DocviewPlacement& out) {
    out = DocviewPlacement{};
    if (!g_doc.open) return false;
    const DocviewLayout& L = g_doc_layouts[usize(g_doc.layout)];
    const float* pr = g_uisys.rect_of(g_doc.page_img);
    if (!pr) return false;
    out.held = L.fit == DOCVIEW_FIT_HELD;
    for (int k = 0; k < 4; ++k) out.rect[k] = pr[k];
    for (int g = 0; g < 2; ++g) {
        out.grip[g][0] = pr[0] + L.grip[g][0] * pr[2];
        out.grip[g][1] = pr[1] + L.grip[g][1] * pr[3];
    }
    return true;
}

} // namespace game

// Once a frame, before the UI is laid out: the fit (or the held document's place, swaying), a ruled
// page's first baseline, and a scroll's text cut to the height it runs, so the window scrolls to its
// last line and no further. dt_ms: display time, for the sway.
static void docview_frame(double dt_ms) {
    if (!g_doc.open) return;
    const DocviewLayout& L = g_doc_layouts[usize(g_doc.layout)];
    // A PAGE LAID OUT AGAIN (2026-12-13: a held spread showed both pages, only the left, only the right
    // or none, a different one each time): the spread was placed once, on open, goto and turn, from the page count of
    // that moment; a web font landing, a measure invalidated or the box moving lays the pages out again with another
    // count, and the right page's visibility and each node's page stayed what the old count said. Placed again here
    // whenever either page's layout has moved since (rich_page_count lays it out first, so this sees the new count).
    if (L.kind != game::DOCVIEW_SCROLL) {
        bool moved = false;
        for (int p = 0; p < 2; ++p)
            if (g_doc.text[p] >= 0) { g_uisys.rich_page_count(g_doc.text[p]); moved |= g_uisys.rich_rev(g_doc.text[p]) != g_doc.rev[p]; }
        if (moved) game::docview_show();
    }
    g_doc.t += (dt_ms > 0 && dt_ms < 100 ? dt_ms : 0) / 1000.0;
    // THE FIT, for this screen: CONTAIN, the whole image; COVER, the screen filled, but never so far
    // that a text rect comes nearer its edge than 4% (the image is centred: a rect's farthest edge
    // from the centre bounds the scale). The canvas is in fit mode, so its reference is set to the screen at that scale; the
    // player's UI scale (which every canvas takes) is divided out, so the page always fits.
    if (L.fit == game::DOCVIEW_FIT_HELD) {
        // HELD: the cut-out at hold x scale of the screen's height (its aspect kept, never wider than
        // 96% of the screen), centred a little low, breathing: a slow bob and a slower sway, still
        // under reduced motion. The text rects are children of the image, so they go with it.
        const float vw = g_ui_vw > 1 ? g_ui_vw : 1, vh = g_ui_vh > 1 ? g_ui_vh : 1;
        const float s = std::fmin(L.hold * L.scale * vh / L.ih, 0.96f * vw / L.iw);
        const float ps = g_uisys.player_scale() > 0 ? g_uisys.player_scale() : 1.f;
        const float rw = vw * ps / s, rh = vh * ps / s;
        if (std::fabs(g_uisys.get(g_doc.canvas, UIF_REF_W) - rw) > 0.01f) g_uisys.set(g_doc.canvas, UIF_REF_W, rw);
        if (std::fabs(g_uisys.get(g_doc.canvas, UIF_REF_H) - rh) > 0.01f) g_uisys.set(g_doc.canvas, UIF_REF_H, rh);
        const double tau = 6.283185307179586;
        const float a = game::world_reduced_motion() ? 0.f : L.sway;
        const float bob = a * 0.006f * vh * float(std::sin(tau * g_doc.t / 4.6));          // breathing, ~4.6 s
        const float sway = a * 0.004f * vh * float(std::sin(tau * g_doc.t / 7.3 + 1.0));   // a slow drift, ~7.3 s
        // (raised by world_docview_lift, never past the screen's top: the document's top is at 0.5 + hold_y - half its height)
        const float most = std::fmax(0.f, 0.5f + L.hold_y - 0.5f * s * L.ih / vh);
        const float dx = sway / s, dy = ((L.hold_y - std::fmin(g_doc_lift, most)) * vh + bob) / s;   // screen px to the image's
        const float ox[4] = { -L.iw / 2 + dx, -L.ih / 2 + dy, -L.iw / 2 - dx, -L.ih / 2 - dy };
        const int f[4] = { UIF_OFFSET_L, UIF_OFFSET_T, UIF_OFFSET_R, UIF_OFFSET_B };
        for (int k = 0; k < 4; ++k)
            if (std::fabs(g_uisys.get(g_doc.page_img, f[k]) - ox[k]) > 0.001f) g_uisys.set(g_doc.page_img, f[k], ox[k]);
    } else {
        const float vw = g_ui_vw > 1 ? g_ui_vw : 1, vh = g_ui_vh > 1 ? g_ui_vh : 1;
        float s = std::fmin(vw / L.iw, vh / L.ih);
        if (L.fit == game::DOCVIEW_FIT_COVER) {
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
        if (std::fabs(g_uisys.get(g_doc.canvas, UIF_REF_W) - rw) > 0.01f) g_uisys.set(g_doc.canvas, UIF_REF_W, rw);
        if (std::fabs(g_uisys.get(g_doc.canvas, UIF_REF_H) - rh) > 0.01f) g_uisys.set(g_doc.canvas, UIF_REF_H, rh);
    }
    // A RULED PAGE: its first baseline moved down onto the next rule (the line height is the pitch,
    // so the rest follow). The baseline's place in the box does not depend on the box's height, so
    // this settles in one step and stays.
    // A spread's pages keep ONE height (▸ A SPREAD'S PAGES SHARE ONE TEXT BOX, world_docview_open): each box moved down onto its
    // rules ends no lower than its rect, and both hold the same number of rules (with one pitch: the same height)
    if (L.kind != game::DOCVIEW_SCROLL) {
        float want[2] = { 0, 0 };
        bool ruled[2] = { false, false };
        for (int p = 0; p < L.pages; ++p) {
            if (L.rule_pitch[p] <= 0.f || g_doc.text[p] < 0) continue;
            const RichLayout* R = g_uisys.rich_layout_of(g_doc.text[p]);
            if (!R || R->frags.empty()) continue;
            float b0 = 1e30f;
            for (const RichFrag& f : R->frags) if (f.line == 0 && !(f.flags & RICH_FRAG_DROP)) b0 = std::fmin(b0, f.y);
            if (b0 >= 1e29f) continue;
            const float top = L.rect[p][1] + L.margin;                      // the rect's own top
            const float pitch = L.rule_pitch[p];
            float k = std::ceil((top + b0 - L.rule_first[p]) / pitch - 1e-4f);
            want[p] = L.rule_first[p] + k * pitch - b0;                     // the box's top, its first baseline on a rule
            ruled[p] = true;
        }
        if (ruled[0] || ruled[1]) {
            // the lines each page's box can hold below its top, and the fewest of them: every page holds that many
            int lines = 1 << 30;
            for (int p = 0; p < L.pages; ++p) {
                if (!ruled[p]) continue;
                const float bottom = L.rect[p][1] + L.rect[p][3] - L.margin;
                lines = std::min(lines, int(std::floor((bottom - want[p]) / L.rule_pitch[p] + 1e-4f)));
            }
            if (lines < 1) lines = 1;
            for (int p = 0; p < L.pages; ++p) {
                if (!ruled[p]) continue;
                const float h = lines * L.rule_pitch[p] + 0.02f;              // (a hair over: the last line fits, not one more)
                if (std::fabs(g_uisys.get(g_doc.text[p], UIF_OFFSET_T) - want[p]) > 0.01f)
                    g_uisys.set(g_doc.text[p], UIF_OFFSET_T, want[p]);
                if (std::fabs(g_uisys.get(g_doc.text[p], UIF_OFFSET_B) + (want[p] + h)) > 0.01f)
                    g_uisys.set(g_doc.text[p], UIF_OFFSET_B, -(want[p] + h));
            }
        }
        return;
    }
    const RichLayout* R = g_uisys.rich_layout_of(g_doc.text[0]);
    if (!R) return;
    float bottom = 0;
    for (const RichFrag& f : R->frags) if (f.y > bottom) bottom = f.y;
    const float h = bottom + L.size * L.line_height;                       // the last line's descent and a line of air
    const float want = -(h);
    if (std::fabs(g_uisys.get(g_doc.text[0], UIF_OFFSET_B) - want) > 0.5f) g_uisys.set(g_doc.text[0], UIF_OFFSET_B, want);
}

// ---- exports: the shell defines the published layouts; tests and tools drive the view ----
// bliss_docview_define(name, kind, image, font, nums, n): nums = image_w, image_h, then the two
// rects (x, y, w, h each; a page's or scroll's second is 0s), size, line_height, para_space, indent,
// margin, align, drop_cap, multiply, ink rgba, backdrop rgba (a backdrop alpha < 0 keeps the default),
// and (optional, n >= 31) fit, rule pitch left / right, first rule left / right (image px).
// (optional, n >= 41) hold, hold_y, scale, blur, sway, left grip x, y, right grip x, y (DOCVIEW_FIT_HELD).
BLISS_EXPORT int bliss_docview_define(const char* name, int kind, const char* image, const char* font, const float* nums, int n) {
    if (!nums || n < 26) return 0;
    game::DocviewLayoutDef d{};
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
    if (n >= 41) {                                    // appended: the held document
        d.hold = nums[31]; d.hold_y = nums[32]; d.scale = nums[33]; d.blur = nums[34]; d.sway = nums[35];
        d.grip[0][0] = nums[36]; d.grip[0][1] = nums[37]; d.grip[1][0] = nums[38]; d.grip[1][1] = nums[39];
        (void)nums[40];                               // (reserved)
    }
    return game::world_docview_define(d) ? 1 : 0;
}
// a page's buffer for bliss_docview_define's numbers (the shells have no malloc)
static float g_doc_scratch[48];
BLISS_EXPORT float* bliss_docview_scratch() { return g_doc_scratch; }
BLISS_EXPORT int bliss_docview_open(const char* layout, const char* markup, int page) { return game::world_docview_open(layout, markup, page) ? 1 : 0; }
BLISS_EXPORT int bliss_docview_set_text(const char* markup) { return game::world_docview_set_text(markup) ? 1 : 0; }
BLISS_EXPORT void bliss_docview_close() { game::world_docview_close(); }
BLISS_EXPORT int bliss_docview_is_open() { return game::world_docview_is_open() ? 1 : 0; }
BLISS_EXPORT int bliss_docview_page() { return game::world_docview_page(); }
BLISS_EXPORT int bliss_docview_page_count() { return game::world_docview_page_count(); }
BLISS_EXPORT int bliss_docview_turn(int dir) { return game::world_docview_turn(dir); }
BLISS_EXPORT void bliss_docview_page_mark(const char* fmt) { game::world_docview_page_mark(fmt); }
BLISS_EXPORT void bliss_docview_goto(int page) { game::world_docview_goto(page); }
// the view's nodes, for a shell or a test: 0 canvas, 1 backdrop, 2 background, 3 viewport, 4/5 the text, 6 the page mark
BLISS_EXPORT int bliss_docview_node(int k) {
    const i32 v[7] = { g_doc.canvas, g_doc.backdrop, g_doc.page_img, g_doc.viewport, g_doc.text[0], g_doc.text[1], g_doc.mark };
    return (k >= 0 && k < 7) ? v[k] : -1;
}
// the shells' part of a HELD view: 0 held (1/0), 1 the world's blur now, CSS px at this screen's height
BLISS_EXPORT float bliss_docview_fx(int k) {
    if (!g_doc.open) return 0;
    const DocviewLayout& L = g_doc_layouts[usize(g_doc.layout)];
    const bool held = L.fit == game::DOCVIEW_FIT_HELD;
    if (k == 0) return held ? 1.f : 0.f;
    if (k == 1) return held ? L.blur * (g_ui_vh > 1 ? g_ui_vh : 1080.f) / 1080.f : 0.f;
    return 0;
}
// world_docview_placement for a shell or a test: out[0] held, [1..4] rect, [5..8] the grips
BLISS_EXPORT int bliss_docview_placement(float* out) {
    game::DocviewPlacement p;
    if (!out || !game::world_docview_placement(p)) return 0;
    out[0] = p.held ? 1.f : 0.f;
    for (int k = 0; k < 4; ++k) out[1 + k] = p.rect[k];
    out[5] = p.grip[0][0]; out[6] = p.grip[0][1]; out[7] = p.grip[1][0]; out[8] = p.grip[1][1];
    return 1;
}
// the ink's blend of a rich node, for the shells' drawRich (1 = multiply)
BLISS_EXPORT int bliss_ui_rich_blend(int n) { return g_uisys.get(n, UIF_RICH_BLEND) >= 0.5f ? 1 : 0; }
