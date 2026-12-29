// ---- THE DOCUMENT VIEW, PROVED (bliss_smoke --docview; 2026-11-30) ---------------------------------
// ---------------------------------------------------------------------------------------------
// Included by shell/main.cpp before main(). Through the world API a game calls:
//   1. a spread opens over a HUD: the HUD's canvas is not in the draw list while it is open, the
//      view's background and both pages are, the ink multiplies; closing brings the HUD back;
//   2. a spread's pages: the left page even, the right the next, a turn moves a spread, goto lands
//      on the spread holding the page, an odd page count leaves the last right page blank;
//   3. a scroll: its text is cut to the height it runs, a turn scrolls most of a window, many
//      turns stop at the last line;
//   4. world_docview_drive: Right (an arrow key) turns, Back asks to close;
//   5. a layout of the game's own (its image, its rects in its pixels) lays its pages where it says;
//   6. none of it is sim state: the tick hash is the same with the view open as not;
//   7. TURNING PAGES (2026-12-19): a short text is one spread with no page mark and a turn either way returns 0 and
//      calls the game's end hook with the direction; a long text shows "n / m", a turn returns 1 and moves the mark;
//      past its last spread the hook fires and may open another text (at its first page, or at its last with a page
//      past the end), drive included; the mark's format is the game's ("" none, a stray % harmless); a keep_next
//      heading starts the next page rather than end one alone;
//   8. A SPREAD WITH UNEQUAL RECTS (2026-12-20): paged through from first to last, its pages show every word of a long
//      text once, in order (nothing skipped or repeated at a page or a spread), and the count is the pages shown; the
//      same with ruled pages whose rects start at different heights.

static int docview_test() {
    using namespace game;
    if (!bliss_init()) { std::fprintf(stderr, "docview: init failed\n"); return 1; }
    auto fail = [](const std::string& w) { std::fprintf(stderr, "docview: FAILED: %s\n", w.c_str()); return 1; };
    scene_new("Docview");
    const int hud = world_ui_add(-1, UI_CANVAS);
    const int label = world_ui_add(hud, UI_TEXT);
    world_ui_set_text(label, "HUD");
    scene_finish();
    g_engine.reset_sim();
    bliss_set_viewport(1600, 1000, 1);
    bliss_frame(16.0);
    auto drawn = [](int node) {
        bliss_ui_draw_list();
        const int n = bliss_ui_draw_count();
        for (int i = 0; i < n; ++i) if (int(g_ui_draw[usize(i) * UI_DRAW_FLOATS + 22]) == node) return true;
        return false;
    };
    if (!drawn(label)) return fail("the HUD is not drawn before the view opens");

    // a long text: paragraphs enough for many pages
    std::string text;
    for (int p = 0; p < 40; ++p) {
        text += "<i>Paragraph " + std::to_string(p + 1) + ".</i> The long survey of the northern line was written out twice by hand, once "
                "in the field and once again at the desk in the evening, and both copies were kept in a hand that grew smaller as "
                "the years went on, until the last entries could be read only with a strong light held close to the page.\n\n";
    }

    // ---- 1 and 2: a spread ----
    if (!world_docview_open("spread", text.c_str(), 0)) return fail("the built-in spread did not open");
    bliss_frame(16.0);
    const int left = bliss_docview_node(4), right = bliss_docview_node(5), bg = bliss_docview_node(2);
    if (!world_docview_is_open() || left < 0 || right < 0 || bg < 0) return fail("the view's nodes");
    if (drawn(label)) return fail("the HUD is drawn while the view is open");
    if (!drawn(left) || !drawn(right) || !drawn(bg)) return fail("the page and its two text rects are not drawn");
    if (std::strcmp(g_uisys.image_of(bg), "@paper_spread") != 0) return fail("the built-in spread's background is not the placeholder paper");
    if (!bliss_ui_rich_blend(left) || !bliss_ui_rich_blend(right)) return fail("the ink does not multiply");
    const int count = world_docview_page_count();
    if (count < 6) return fail("40 paragraphs made only " + std::to_string(count) + " pages");
    if (world_docview_page() != 0 || g_uisys.rich_page(left) != 0 || g_uisys.rich_page(right) != 1) return fail("the first spread is not pages 0 and 1");
    world_docview_turn(1);
    if (world_docview_page() != 2 || g_uisys.rich_page(left) != 2 || g_uisys.rich_page(right) != 3) return fail("a turn did not move a spread");
    world_docview_turn(-1);
    world_docview_turn(-1);
    if (world_docview_page() != 0) return fail("a turn back past the first spread did not stop there");
    world_docview_goto(5);
    if (world_docview_page() != 4) return fail("goto 5 did not land on the spread 4-5");
    world_docview_goto(count + 10);
    const int last_left = ((count - 1) / 2) * 2;
    if (world_docview_page() != last_left) return fail("goto past the end did not stop at the last spread");
    const bool right_shown = g_uisys.get(right, UIF_VISIBLE) > 0.5f;
    if (right_shown != (last_left + 1 < count)) return fail("the last right page's blankness does not match the page count");
    world_docview_close();
    bliss_frame(16.0);
    if (world_docview_is_open() || !drawn(label) || g_uisys.valid(left)) return fail("closing did not bring the HUD back and take the view away");

    // ---- 3: a scroll ----
    if (!world_docview_open("scroll", text.c_str(), 0)) return fail("the built-in scroll did not open");
    for (int k = 0; k < 4; ++k) bliss_frame(16.0);
    const int stext = bliss_docview_node(4), view = bliss_docview_node(3);
    const float* tr = g_uisys.rect_of(stext);
    const float* vr = g_uisys.rect_of(view);
    if (!tr || !vr || tr[3] <= vr[3] || tr[3] > 200000.f) return fail("the scroll's text was not cut to the height it runs");
    if (world_docview_page_count() != 1 || world_docview_page() != 0) return fail("a scroll is one page, at the top");
    world_docview_turn(1);
    bliss_frame(16.0);
    const int y1 = world_docview_page();
    if (y1 <= 0) return fail("a turn did not scroll the scroll");
    for (int k = 0; k < 200; ++k) { world_docview_turn(1); bliss_frame(16.0); }
    const int y_end = world_docview_page();
    world_docview_turn(1);
    bliss_frame(16.0);
    const float text_h = -g_uisys.get(stext, UIF_OFFSET_B);              // the text's height, reference px
    const float view_h = 940.f;                                          // the built-in scroll's window
    if (world_docview_page() != y_end || float(y_end) > text_h - view_h + 1.f || float(y_end) < text_h - view_h - 1.f)
        return fail("the scroll did not stop at its last line: at " + std::to_string(world_docview_page()) + " (was " +
                    std::to_string(y_end) + "), text " + std::to_string(int(text_h)) + " in a window of " + std::to_string(int(view_h)));
    world_docview_close();

    // ---- 4: the drive ----
    world_docview_open("spread", text.c_str(), 0);
    bliss_frame(16.0);
    bliss_input_key(input_hash("ArrowRight"), 1);
    bliss_frame(16.0);
    if (world_docview_drive() != 1 || world_docview_page() != 2) return fail("Right did not turn the page");
    bliss_input_key(input_hash("ArrowRight"), 0);
    bliss_frame(16.0);
    bliss_input_key(input_hash("Backspace"), 1);
    bliss_frame(16.0);
    if (world_docview_drive() != -1) return fail("Back did not ask to close");
    bliss_input_key(input_hash("Backspace"), 0);
    world_docview_close();

    // ---- 5: a layout of the game's own ----
    DocviewLayoutDef d;
    d.name = "wide"; d.kind = DOCVIEW_SPREAD; d.image = "wide_background"; d.image_w = 2000; d.image_h = 1250;
    const float rr[2][4] = { { 200, 150, 700, 950 }, { 1100, 150, 700, 950 } };
    std::memcpy(d.rect, rr, sizeof rr);
    d.size = 26; d.drop_cap = 0; d.multiply = false;
    if (!world_docview_define(d)) return fail("world_docview_define refused a spread");
    if (!world_docview_open("wide", "A short text.", 0)) return fail("the game's own layout did not open");
    bliss_frame(16.0);
    const float* bgr = g_uisys.rect_of(bliss_docview_node(2));
    const float* lr = g_uisys.rect_of(bliss_docview_node(4));
    const float s = 1000.f / 1250.f;                                      // fitted to the 1600 x 1000 view by height
    if (!bgr || !lr || std::fabs(bgr[3] - 1000.f) > 1.f || std::fabs(lr[0] - (bgr[0] + 200 * s)) > 1.f || std::fabs(lr[2] - 700 * s) > 1.f)
        return fail("the game's rects are not where its image pixels put them");
    if (bliss_ui_rich_blend(bliss_docview_node(4))) return fail("multiply off was not honoured");
    if (std::strcmp(g_uisys.image_of(bliss_docview_node(2)), "wide_background") != 0) return fail("the game's background sprite");
    world_docview_close();

    // ---- 5b: COVER : the screen filled, every text rect kept on it, at 16:10, 21:9, 4:3 ----
    {
        DocviewLayoutDef c;
        c.name = "cover"; c.kind = DOCVIEW_SPREAD; c.image = "A_1"; c.image_w = 1792; c.image_h = 1024; c.fit = DOCVIEW_FIT_COVER;
        const float n[2][4] = { { 0.0953f, 0.1032f, 0.4471f, 0.8304f }, { 0.544f, 0.1036f, 0.8779f, 0.8339f } };
        for (int q = 0; q < 2; ++q) { c.rect[q][0] = n[q][0] * 1792; c.rect[q][1] = n[q][1] * 1024; c.rect[q][2] = (n[q][2] - n[q][0]) * 1792; c.rect[q][3] = (n[q][3] - n[q][1]) * 1024; }
        if (!world_docview_define(c) || !world_docview_open("cover", text.c_str(), 0)) return fail("the cover layout");
        const float screens[3][2] = { { 1280, 800 }, { 1680, 720 }, { 1024, 768 } };
        for (const auto& sc : screens) {
            bliss_set_viewport(sc[0], sc[1], 1);
            for (int k = 0; k < 3; ++k) bliss_frame(16.0);
            const float* bgr = g_uisys.rect_of(bliss_docview_node(2));
            const bool fills = bgr[2] >= sc[0] - 1.f || bgr[3] >= sc[1] - 1.f;
            for (int q = 0; q < 2; ++q) {
                const float* r = g_uisys.rect_of(bliss_docview_node(4 + q));
                const float ex = bgr[0] + n[q][0] * bgr[2], ey = bgr[1] + n[q][1] * bgr[3];
                if (r[0] < -0.5f || r[1] < -0.5f || r[0] + r[2] > sc[0] + 0.5f || r[1] + r[3] > sc[1] + 0.5f)
                    return fail("at " + std::to_string(int(sc[0])) + "x" + std::to_string(int(sc[1])) + " a text rect left the screen");
                if (std::fabs(r[0] - ex) > 1.f || std::fabs(r[1] - ey) > 1.f)
                    return fail("at " + std::to_string(int(sc[0])) + "x" + std::to_string(int(sc[1])) + " a text rect left its place on the image");
            }
            if (!fills) return fail("cover did not fill the screen in either direction");
            if (sc[0] / sc[1] > 1792.f / 1024.f + 0.01f && bgr[3] <= sc[1] + 0.5f && bgr[2] < sc[0] - 1.f)
                return fail("a wide screen was not covered as far as the text allows");
        }
        world_docview_close();
        bliss_set_viewport(1600, 1000, 1);
        bliss_frame(16.0);
    }
    // ---- 5c: a RULED page: the line height is the pitch and the first baseline sits on a rule ----
    {
        DocviewLayoutDef r;
        r.name = "ruled"; r.kind = DOCVIEW_SPREAD; r.image = "D_1"; r.image_w = 1792; r.image_h = 1024;
        const float rr[2][4] = { { 273, 121, 550, 705 }, { 971, 125, 535, 706 } };
        std::memcpy(r.rect, rr, sizeof rr);
        r.size = 21; r.drop_cap = 0;
        r.rule_pitch[0] = 31.2f; r.rule_pitch[1] = 29.94f;
        r.rule_first[0] = 90.8f; r.rule_first[1] = 100.2f;
        if (!world_docview_define(r) || !world_docview_open("ruled", text.c_str(), 0)) return fail("the ruled layout");
        for (int k = 0; k < 4; ++k) bliss_frame(16.0);
        for (int q = 0; q < 2; ++q) {
            const int node = bliss_docview_node(4 + q);
            const RichLayout* RL = g_uisys.rich_layout_of(node);
            if (!RL) return fail("no layout on a ruled page");
            float b0 = 1e30f, b1 = 1e30f;
            for (const RichFrag& f : RL->frags) { if (f.line == 0) b0 = std::fmin(b0, f.y); if (f.line == 1) b1 = std::fmin(b1, f.y); }
            const float top = g_uisys.get(node, UIF_OFFSET_T);
            const float pitch = r.rule_pitch[q], first = r.rule_first[q];
            const float k = (top + b0 - first) / pitch;
            if (std::fabs(k - std::round(k)) * pitch > 0.6f) return fail("a ruled page's first baseline is off its rule by " + std::to_string((k - std::round(k)) * pitch) + " px");
            if (top < rr[q][1] - 0.01f || top - rr[q][1] > pitch) return fail("a ruled page's box moved more than a rule");
            if (std::fabs((b1 - b0) - pitch) > 0.6f) return fail("a ruled page's lines are not a rule apart (" + std::to_string(b1 - b0) + ")");
        }
        world_docview_close();
    }
    // ---- 5d: HELD : the cut-out at hold x scale of the screen's height, its aspect kept,
    // centred a little low, the rects on it, the world only dimmed, breathing unless motion is reduced,
    // a small form smaller than a large one, never wider than the screen, and the hands' grips ----
    {
        DocviewLayoutDef h;
        h.name = "held"; h.kind = DOCVIEW_SPREAD; h.image = "H_1"; h.image_w = 1598; h.image_h = 988; h.fit = DOCVIEW_FIT_HELD;
        const float n[2][4] = { { 0.0922f, 0.1011f, 0.4491f, 0.8381f }, { 0.5441f, 0.1011f, 0.887f, 0.8381f } };
        for (int q = 0; q < 2; ++q) { h.rect[q][0] = n[q][0] * 1598; h.rect[q][1] = n[q][1] * 988; h.rect[q][2] = (n[q][2] - n[q][0]) * 1598; h.rect[q][3] = (n[q][3] - n[q][1]) * 988; }
        h.sway = 0;                                                          // still, to measure it
        if (!world_docview_define(h) || !world_docview_open("held", text.c_str(), 0)) return fail("the held layout");
        const float W = 1280, H = 800;
        bliss_set_viewport(W, H, 1);
        for (int k = 0; k < 3; ++k) bliss_frame(16.0);
        game::DocviewPlacement P;
        if (!world_docview_placement(P) || !P.held) return fail("no held placement");
        const float* bgr = P.rect;
        if (std::fabs(bgr[3] - 0.8f * H) > 1.f) return fail("held: the document is " + std::to_string(bgr[3] / H) + " of the screen's height, not 0.8");
        if (std::fabs(bgr[2] / bgr[3] - 1598.f / 988.f) > 0.005f) return fail("held: the cut-out's aspect was not kept");
        if (std::fabs(bgr[0] + bgr[2] / 2 - W / 2) > 1.f || std::fabs(bgr[1] + bgr[3] / 2 - (H / 2 + 0.04f * H)) > 1.f)
            return fail("held: not centred a little low (centre " + std::to_string(bgr[0] + bgr[2] / 2) + ", " + std::to_string(bgr[1] + bgr[3] / 2) + ")");
        // (a spread's two text boxes share the narrower width: ▸ 8)
        const float shared_w = std::fmin(n[0][2] - n[0][0], n[1][2] - n[1][0]) * bgr[2];
        for (int q = 0; q < 2; ++q) {
            const float* r = g_uisys.rect_of(bliss_docview_node(4 + q));
            if (std::fabs(r[0] - (bgr[0] + n[q][0] * bgr[2])) > 1.f || std::fabs(r[1] - (bgr[1] + n[q][1] * bgr[3])) > 1.f ||
                std::fabs(r[2] - shared_w) > 1.f)
                return fail("held: a text rect is not on its place on the cut-out");
        }
        if (P.grip[0][0] > bgr[0] + 0.05f * bgr[2] || P.grip[1][0] < bgr[0] + 0.95f * bgr[2]) return fail("held: the grips are not at the document's edges");
        if (g_uisys.get(bliss_docview_node(1), UIF_BG_A) > 0.3f) return fail("held: the world behind is hidden, not dimmed");
        if (!(bliss_docview_fx(0) > 0.5f) || std::fabs(bliss_docview_fx(1) - 2.5f * H / 1080.f) > 0.01f) return fail("held: the shell's blur");
        // breathing: the document moves between frames; reduced motion stills it
        h.sway = -1;
        world_docview_define(h);
        world_docview_open("held", text.c_str(), 0);
        bliss_frame(16.0);
        float lo = 1e9f, hi = -1e9f;
        for (int k = 0; k < 160; ++k) { bliss_frame(33.0); world_docview_placement(P); lo = std::fmin(lo, P.rect[1]); hi = std::fmax(hi, P.rect[1]); }
        if (hi - lo < 2.f || hi - lo > 0.02f * H) return fail("held: the bob is " + std::to_string(hi - lo) + " px");
        world_set_reduced_motion(true);
        bliss_frame(33.0);
        world_docview_placement(P);
        const float y0 = P.rect[1];
        for (int k = 0; k < 40; ++k) bliss_frame(33.0);
        world_docview_placement(P);
        world_set_reduced_motion(false);
        if (std::fabs(P.rect[1] - y0) > 0.01f || std::fabs(P.rect[1] + P.rect[3] / 2 - (H / 2 + 0.04f * H)) > 1.f) return fail("held: reduced motion did not still the document");
        // RAISED (world_docview_lift): 0.1 of the screen higher; a lift past the top stops at it; kept by an open over the open, 0 after a close
        world_set_reduced_motion(true);
        world_docview_lift(0.1f);
        for (int k = 0; k < 2; ++k) bliss_frame(33.0);
        world_docview_placement(P);
        if (std::fabs((y0 - P.rect[1]) - 0.1f * H) > 1.f) return fail("held: a lift of 0.1 raised it " + std::to_string((y0 - P.rect[1]) / H));
        world_docview_lift(0.2f);
        for (int k = 0; k < 2; ++k) bliss_frame(33.0);
        world_docview_placement(P);
        if (P.rect[1] < -0.5f) return fail("held: lifted past the screen's top (" + std::to_string(P.rect[1]) + ")");
        world_docview_open("held", "Another.", 0);
        for (int k = 0; k < 2; ++k) bliss_frame(33.0);
        world_docview_placement(P);
        if (P.rect[1] > y0 - 0.05f * H) return fail("held: an open over the open dropped the lift");
        world_docview_close();
        world_docview_open("held", "Again.", 0);
        for (int k = 0; k < 2; ++k) bliss_frame(33.0);
        world_docview_placement(P);
        world_set_reduced_motion(false);
        if (std::fabs(P.rect[1] - y0) > 1.f) return fail("held: the lift outlived the close");
        world_docview_close();
        // one at 0.75 of the other's 0.88 is smaller; a large one on a 4:3 screen is held no wider than 96% of it
        h.name = "small"; h.scale = 0.75f; h.sway = 0;
        world_docview_define(h);
        world_docview_open("small", "A small one.", 0);
        for (int k = 0; k < 2; ++k) bliss_frame(16.0);
        world_docview_placement(P);
        if (std::fabs(P.rect[3] - 0.8f * 0.75f * H) > 1.f) return fail("held: the form's scale was not applied");
        world_docview_close();
        h.name = "held_wide"; h.scale = 1.3f;
        world_docview_define(h);
        bliss_set_viewport(1024, 768, 1);
        world_docview_open("held_wide", "A large one.", 0);
        for (int k = 0; k < 2; ++k) bliss_frame(16.0);
        world_docview_placement(P);
        if (P.rect[2] > 0.96f * 1024 + 1.f || P.rect[0] < 0) return fail("held: a large document was held wider than the screen");
        world_docview_close();
        if (bliss_docview_fx(1) != 0.f) return fail("held: the blur outlived the view");
        bliss_set_viewport(1600, 1000, 1);
        bliss_frame(16.0);
    }

    // ---- 5e: A PAGE LAID OUT AGAIN (2026-12-13): a web font landing after the view opened changes every width, so the
    // page count; the spread follows it (the right page shown or hidden, each node on its page) in the next frame ----
    {
        static float wide = 1.f;                                         // the "font": a width per byte, x wide
        struct M { static float fn(const bliss::RichFont& f, const char*, int len, void*) { return float(len) * f.size * 0.5f * wide; } };
        g_uisys.set_measure(&M::fn, nullptr);
        std::string some;                                                // a little over half a built-in spread's page at wide 1
        for (int p = 0; p < 4; ++p) some += "The surveyor wrote every figure out twice, once in the field and once at the desk by the window.\n\n";
        if (!world_docview_open("spread", some.c_str(), 0)) return fail("relayout: the spread did not open");
        bliss_frame(16.0);
        const int l = bliss_docview_node(4), r = bliss_docview_node(5);
        if (world_docview_page_count() != 1 || g_uisys.get(r, UIF_VISIBLE) > 0.5f)
            return fail("relayout: the short text is not one page with the right page blank (" + std::to_string(world_docview_page_count()) + " pages)");
        wide = 3.f; g_uisys.rich_invalidate();                           // the face lands: three times as wide
        bliss_frame(16.0);
        const int n2 = world_docview_page_count();
        if (n2 < 2) return fail("relayout: three times as wide is still one page");
        if (g_uisys.get(r, UIF_VISIBLE) < 0.5f || g_uisys.rich_page(l) != 0 || g_uisys.rich_page(r) != 1)
            return fail("relayout: the spread did not follow the new count (right shown " + std::to_string(g_uisys.get(r, UIF_VISIBLE)) +
                        ", pages " + std::to_string(g_uisys.rich_page(l)) + "/" + std::to_string(g_uisys.rich_page(r)) + " of " + std::to_string(n2) + ")");
        world_docview_goto(n2 - 1);                                      // the last spread, then the text shrinks under it
        wide = 1.f; g_uisys.rich_invalidate();
        bliss_frame(16.0);
        if (world_docview_page() != 0 || g_uisys.rich_page(l) != 0 || g_uisys.get(r, UIF_VISIBLE) > 0.5f)
            return fail("relayout: back to one page, the view did not come back to the first spread with the right page blank");
        world_docview_close();
        g_uisys.set_measure(nullptr, nullptr);                           // the built-in approximation again
        bliss_frame(16.0);
    }

    // ---- 7: TURNING PAGES ----
    {
        struct EndLog { int calls = 0, dir = 0; const char* open_text = nullptr; int open_page = 0; };
        static EndLog E;
        E = EndLog{};
        const DocviewEndFn hook = [](int dir, void*) {
            ++E.calls; E.dir = dir;
            if (E.open_text) world_docview_open("spread", E.open_text, E.open_page);
        };
        world_docview_on_end(hook, nullptr);
        auto mark_text = [] { const int m = bliss_docview_node(6); const char* t = m >= 0 ? g_uisys.text_of(m) : nullptr; return std::string(t ? t : ""); };
        auto mark_shown = [] { const int m = bliss_docview_node(6); return m >= 0 && g_uisys.get(m, UIF_VISIBLE) > 0.5f; };
        // a short text: as it was, one spread, no mark; a turn either way is the hook's
        world_docview_open("spread", "A short text that fits one page.", 0);
        bliss_frame(16.0);
        if (world_docview_page_count() != 1 || mark_shown()) return fail("a short text shows a page mark");
        if (world_docview_turn(1) != 0 || E.calls != 1 || E.dir != 1) return fail("a turn past a short text's end did not call the hook with +1");
        if (world_docview_turn(-1) != 0 || E.calls != 2 || E.dir != -1) return fail("a turn before a short text's start did not call the hook with -1");
        if (world_docview_page() != 0 || !world_docview_is_open()) return fail("a turn past the end moved or closed the view");
        // a long text: the mark, moving with the turns
        world_docview_open("spread", text.c_str(), 0);
        bliss_frame(16.0);
        const int views = (world_docview_page_count() + 1) / 2;
        if (!mark_shown() || mark_text() != "1 / " + std::to_string(views)) return fail("the long text's mark is '" + mark_text() + "', not 1 / " + std::to_string(views));
        if (world_docview_turn(1) != 1 || mark_text() != "2 / " + std::to_string(views)) return fail("a turn did not return 1 and move the mark to 2");
        world_docview_page_mark("page %d of %d");
        if (mark_text() != "page 2 of " + std::to_string(views)) return fail("the game's own mark format: '" + mark_text() + "'");
        world_docview_page_mark("50% read, %d/%d %s");
        if (mark_text() != "50% read, 2/" + std::to_string(views) + " %s") return fail("a stray % in the format: '" + mark_text() + "'");
        world_docview_page_mark("");
        if (mark_shown()) return fail("an empty format still shows a mark");
        world_docview_page_mark("%d / %d");
        // past the last spread: the hook opens the next text at its first page
        world_docview_goto(1 << 30);
        E.calls = 0; E.open_text = "The next document, short."; E.open_page = 0;
        if (world_docview_turn(1) != 0 || E.calls != 1 || !world_docview_is_open() || world_docview_page_count() != 1 || mark_shown())
            return fail("the hook's text did not open in place past the last spread");
        // and before the first: the previous one at its last spread
        E.calls = 0; E.open_text = text.c_str(); E.open_page = 1 << 30;
        if (world_docview_turn(-1) != 0 || E.calls != 1 || world_docview_page() != ((world_docview_page_count() - 1) / 2) * 2 ||
            mark_text() != std::to_string(views) + " / " + std::to_string(views))
            return fail("the hook's text did not open at its last spread: page " + std::to_string(world_docview_page()) + ", mark '" + mark_text() + "'");
        // the drive: Right at the last spread runs the hook, which opens another; the drive says so and stops
        E.calls = 0; E.open_text = "Opened by the drive."; E.open_page = 0;
        bliss_input_key(input_hash("ArrowRight"), 1);
        bliss_frame(16.0);
        const int dr = world_docview_drive();
        bliss_input_key(input_hash("ArrowRight"), 0);
        bliss_frame(16.0);
        if (dr != 1 || E.calls != 1 || world_docview_page_count() != 1) return fail("the drive past the end did not run the hook and say so");
        // a closed view: 0, no hook
        world_docview_close();
        E.calls = 0;
        if (world_docview_turn(1) != 0 || E.calls != 0) return fail("a turn with no view open called the hook");
        world_docview_on_end(nullptr, nullptr);
        // a scroll's ends: the hook at the top and at the bottom
        world_docview_open("scroll", text.c_str(), 0);
        for (int k = 0; k < 4; ++k) bliss_frame(16.0);
        world_docview_on_end(hook, nullptr);
        E = EndLog{};
        if (world_docview_turn(-1) != 0 || E.calls != 1 || E.dir != -1) return fail("a scroll at its top did not call the hook");
        int guard = 0;
        while (world_docview_turn(1) == 1 && ++guard < 400) bliss_frame(16.0);
        if (guard >= 400 || E.calls != 2 || E.dir != 1) return fail("a scroll at its bottom did not call the hook");
        world_docview_on_end(nullptr, nullptr);
        world_docview_close();

        // THE TEXT CHANGED IN PLACE: the same view (its nodes, its sway's clock), the same page; a shorter text, its last
        world_docview_open("held", text.c_str(), 0);
        for (int k = 0; k < 3; ++k) bliss_frame(16.0);
        world_docview_turn(1);
        const int st_canvas = bliss_docview_node(0), st_left = bliss_docview_node(4);
        const double st_t = g_doc.t;
        const u32 st_opens = g_doc_opens;
        std::string text2 = text;
        for (usize i = text2.find("survey"); i != std::string::npos; i = text2.find("survey", i + 1)) text2.replace(i, 6, "record");
        E = EndLog{};
        world_docview_on_end(hook, nullptr);
        if (!world_docview_set_text(text2.c_str())) return fail("set_text refused an open view");
        if (bliss_docview_node(0) != st_canvas || bliss_docview_node(4) != st_left || g_doc_opens != st_opens || g_doc.t != st_t || E.calls)
            return fail("set_text opened the view again");
        if (world_docview_page() != 2) return fail("set_text did not keep the page: " + std::to_string(world_docview_page()));
        if (std::string(g_uisys.text_of(st_left)) != text2) return fail("set_text did not change the text");
        world_docview_set_text("A short replacement.");
        if (world_docview_page() != 0 || world_docview_page_count() != 1 || mark_shown()) return fail("a shorter text did not land on its last page");
        world_docview_on_end(nullptr, nullptr);
        world_docview_close();
        if (world_docview_set_text("x")) return fail("set_text with no view open");

        // KEEP WITH THE NEXT: a heading that would end page 0 alone starts page 1 (ten lines of 10 px to a page)
        RichBase rb; rb.size = 10; rb.line_height = 1.f; rb.para_after = 0;
        auto page_of = [&](const char* markup, const char* word) {
            RichLayout out;
            rich_layout(markup, rb, 400.f, 100.f, nullptr, rich_measure_approx, nullptr, out);
            const usize at = out.plain.find(word);
            for (usize pg = 0; pg < out.pages.size(); ++pg)
                for (int f = out.pages[pg].frag_begin; f < out.pages[pg].frag_end; ++f)
                    if (usize(out.frags[usize(f)].start) <= at && at < usize(out.frags[usize(f)].start + out.frags[usize(f)].len)) return int(pg);
            return -1;
        };
        std::string body8;
        for (int k = 0; k < 8; ++k) body8 += "Line " + std::to_string(k) + ".\n\n";
        const std::string plain_h = body8 + "<p>Heading\n\nOne.\n\nTwo.\n\nThree.";
        const std::string kept_h = body8 + "<p keep_next>Heading\n\nOne.\n\nTwo.\n\nThree.";
        const std::string run_h = body8 + "<p keep_next>Heading\n\n<p keep_next>Byline\n\nOne.\n\nTwo.";
        const std::string fits_h = "<p keep_next>Heading\n\nOne.\n\nTwo.";
        if (page_of(plain_h.c_str(), "Heading") != 0) return fail("the heading test's text is not laid out as planned");
        if (page_of(kept_h.c_str(), "Heading") != 1 || page_of(kept_h.c_str(), "One") != 1) return fail("a keep_next heading ended page 0 alone");
        if (page_of(run_h.c_str(), "Heading") != 1 || page_of(run_h.c_str(), "Byline") != 1) return fail("a keep_next run was split from its text");
        if (page_of(fits_h.c_str(), "Heading") != 0) return fail("a keep_next heading with room moved");
    }

    // ---- 8: A SPREAD WITH UNEQUAL RECTS ----
    {
        // a long text of numbered words, a few paragraphs, so lines wrap and pages break everywhere
        std::string src;
        std::vector<std::string> words;
        for (int k = 0; k < 2400; ++k) {
            char w[16]; std::snprintf(w, sizeof w, "w%04d", k);
            words.push_back(w);
            src += w;
            const bool para = k % 97 == 96, joined = !para && k % 7 == 3;
            src += para ? "\n\n" : (joined ? " and " : " ");
            if (joined) words.push_back("and");
        }
        // the words a text node shows on its current page, in order
        auto shown = [](int node, std::vector<std::string>& out) {
            if (node < 0 || g_uisys.get(node, UIF_VISIBLE) < 0.5f) return;
            const RichLayout* R = g_uisys.rich_layout_of(node);
            const int pg = g_uisys.rich_page(node);
            if (!R || pg < 0 || pg >= int(R->pages.size())) return;
            std::string t;
            for (int f = R->pages[usize(pg)].frag_begin; f < R->pages[usize(pg)].frag_end; ++f) {
                const RichFrag& F = R->frags[usize(f)];
                if (F.flags & RICH_FRAG_DROP) { t += R->plain.substr(usize(F.start), usize(F.len)); continue; }   // (a drop cap joins its word)
                t += ' '; t += R->plain.substr(usize(F.start), usize(F.len));
            }
            std::string w;
            for (char ch : t + " ") { if (ch == ' ' || ch == '\n') { if (!w.empty()) out.push_back(w); w.clear(); } else w += ch; }
        };
        auto page_through = [&](const char* name) -> std::string {
            if (!world_docview_open(name, src.c_str(), 0)) return std::string("did not open ") + name;
            for (int k = 0; k < 4; ++k) bliss_frame(16.0);
            std::vector<std::string> seen;
            int views = 0;
            for (int guard = 0; guard < 400; ++guard) {
                shown(bliss_docview_node(4), seen);
                shown(bliss_docview_node(5), seen);
                ++views;
                if (!world_docview_turn(1)) break;
                for (int k = 0; k < 2; ++k) bliss_frame(16.0);
            }
            const int count = world_docview_page_count();
            world_docview_close();
            if (views != (count + 1) / 2) return std::string(name) + ": " + std::to_string(views) + " spreads shown, the count says " + std::to_string(count) + " pages";
            if (views < 3) return std::string(name) + ": only " + std::to_string(views) + " spreads: the text is not long enough to test";
            usize i = 0;
            for (; i < seen.size() && i < words.size(); ++i)
                if (seen[i] != words[i]) break;
            if (i != words.size() || seen.size() != words.size())
                return std::string(name) + ": the pages do not show the text once, in order: word " + std::to_string(i) + " is '" +
                       (i < seen.size() ? seen[i] : std::string("(none)")) + "', want '" + (i < words.size() ? words[i] : std::string("(end)")) +
                       "' (" + std::to_string(seen.size()) + " shown of " + std::to_string(words.size()) + ")";
            return "";
        };
        DocviewLayoutDef u;
        u.name = "uneven"; u.kind = DOCVIEW_SPREAD; u.image = "uneven_bg"; u.image_w = 1600; u.image_h = 1000;
        const float ur[2][4] = { { 140, 110, 600, 780 }, { 880, 140, 540, 720 } };   // the right page narrower and shorter, lower
        std::memcpy(u.rect, ur, sizeof ur);
        u.size = 22; u.drop_cap = 0;
        if (!world_docview_define(u)) return fail("world_docview_define refused the uneven spread");
        if (const std::string e = page_through("uneven"); !e.empty()) return fail(e);
        DocviewLayoutDef rl = u;
        rl.name = "uneven_ruled";
        rl.rule_pitch[0] = 31.f; rl.rule_pitch[1] = 31.f; rl.rule_first[0] = 137.f; rl.rule_first[1] = 151.f;
        if (!world_docview_define(rl)) return fail("world_docview_define refused the ruled uneven spread");
        if (const std::string e = page_through("uneven_ruled"); !e.empty()) return fail(e);
        // the two boxes are one size: the narrower width and the shorter height, each at its rect's top left
        world_docview_open("uneven", src.c_str(), 0);
        bliss_frame(16.0);
        const float* a = g_uisys.rect_of(bliss_docview_node(4));
        const float* b = g_uisys.rect_of(bliss_docview_node(5));
        if (!a || !b || std::fabs(a[2] - b[2]) > 0.5f || std::fabs(a[3] - b[3]) > 0.5f) return fail("a spread's two text boxes differ in size");
        world_docview_close();
    }

    // ---- 6: presentation only ----
    auto run = [&](bool read) {
        g_engine.reset_sim();
        u64 last = 0;
        for (int k = 0; k < 30; ++k) {
            if (read && k == 3) world_docview_open("held", text.c_str(), 0);   // held: its sway is display time, not the sim's
            if (read && k > 3) world_docview_turn(k % 2 ? 1 : -1);
            bliss_frame(16.0);
            last = (u64(bliss_state_hash_hi()) << 32) | bliss_state_hash_lo();
        }
        world_docview_close();
        return last;
    };
    const u64 a = run(false), b = run(true);
    if (!a || a != b) return fail("the view moved the tick hash");
    std::printf("docview OK: a spread of %d pages (spreads, goto, the last right page), the HUD hidden and back, a scroll cut to its text "
                "and stopped at its end, Right and Back, a game's own layout at its image pixels, cover, ruled pages, held (placed, "
                "breathing, stilled, sized by form, grips), turning pages (the end hook both ways, the mark, opening at the last, "
                "the drive, a scroll's ends, keep_next, the text changed in place), a spread with unequal rects showing every word once (plain "
                "and ruled), hash %016llx\n",
                count, (unsigned long long)a);
    return 0;
}
