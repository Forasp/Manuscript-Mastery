// ---- ACCESSIBILITY (2026-11-28; game/world_api.h ▸ ACCESSIBILITY, docs/accessibility.md) -------
// ---------------------------------------------------------------------------------------------
// Included by shell/main.cpp in both builds. Everything here is the PLAYER'S and PRESENTATION:
// kept by the shell in the browser (bliss:a11y:<page>), never sim state, never hashed, never on
// the wire — two peers with different settings stay in lockstep (bliss_smoke --accessibility).
//
// CAPTIONS: the game names its sound events ("[a whisper from the held book]", "[a bell, low]");
// the engine keeps the few on screen, oldest first, drops a repeat into the line already showing,
// says where an event came from relative to the camera (left, right, behind) and fades each out;
// the shell draws them in a band ABOVE the bottom edge (project.json "captions": { "y" } — the
// band's lower edge as a fraction of the height, default 0.72: the bottom stays clear).
// Kinds: KEY events (on by default), DETAIL (ambience, footsteps: only when the player asks for
// every sound) and SPEECH (a speaker's words, world_caption_next: shown as KEY is, drawn in the
// project's speech style). The player's mode: 0 off, 1 key events and speech (default), 2 all.
//
// REDUCED MOTION: the engine's own motion is calmed — a light's flicker (a quarter of the depth,
// under half the speed), particles (half the speed, a burst let out over a third of a second
// rather than at once, less turbulence). What only the game moves (head-bob, a camera shake, a
// screen-edge pulse) it reads from world_reduced_motion() and leaves out. Default: the player's
// OS setting (prefers-reduced-motion) until they choose.
//
// READABLE TEXT: the player's minimum text size and text contrast (UiSystem: set_min_text_px,
// set_text_contrast), applied as the UI is drawn.

static int  g_captions_mode = 1;              // 0 off, 1 key events, 2 all
static float g_captions_y = 0.72f;            // the band's lower edge, a fraction of the height
static int  g_captions_max = 3;               // lines at once
static float g_captions_band = 0.f;           // the game's own lower edge for now (world_captions_band); 0: the project's
static float g_captions_keep_clear[4] = {0.f, 0.f, 0.f, 0.f};   // x, y, w, h in CSS px the captions stay under (world_captions_clear_rect); w or h 0: none
struct CaptionLine { u32 id; std::string text; int kind; double left_ms, total_ms; i32 source; int dir; u32 repeats; };
static std::vector<CaptionLine> g_captions;
static u32 g_caption_next = 1;
static u64 g_captions_shown = 0, g_captions_filtered = 0;

// where `source` is from the camera: 0 ahead / none, -1 left, 1 right, 2 behind
static int caption_dir(i32 source) {
    if (source < 0 || !g_entities.alive(source)) return 0;
    const float* eye = game::player_eye();
    const float* b = game::player_camera_basis();      // right(3) up(3) forward(3)
    const Vec3fp& p = g_entities.world(source).pos;
    float d[3] = { p.x.to_float_presentation_only() - eye[0], p.y.to_float_presentation_only() - eye[1],
                   p.z.to_float_presentation_only() - eye[2] };
    const float r = d[0] * b[0] + d[1] * b[1] + d[2] * b[2], f = d[0] * b[6] + d[1] * b[7] + d[2] * b[8];
    if (r * r + f * f < 1e-6f) return 0;
    const float ang = std::atan2(r, f) * 57.29578f;    // 0 ahead, + right
    if (ang > 135.f || ang < -135.f) return 2;
    if (ang > 35.f) return 1;
    if (ang < -35.f) return -1;
    return 0;
}
static void captions_tick(double dt_ms) {
    if (g_captions.empty()) return;
    if (dt_ms < 0) dt_ms = 0;
    if (dt_ms > 250) dt_ms = 250;                      // a tab coming back does not lose them all
    for (auto& c : g_captions) { c.left_ms -= dt_ms; c.dir = caption_dir(c.source); }
    g_captions.erase(std::remove_if(g_captions.begin(), g_captions.end(), [](const CaptionLine& c) { return c.left_ms <= 0; }),
                     g_captions.end());
}

namespace game {
int world_caption(const char* text, int kind, int ms, int source) {
    if (!text || !*text) return 0;
    if (kind != CAPTION_DETAIL && kind != CAPTION_SPEECH) kind = CAPTION_KEY;
    if (g_captions_mode == 0 || (kind == CAPTION_DETAIL && g_captions_mode < 2)) { ++g_captions_filtered; return 0; }
    if (ms <= 0) ms = 3500;
    if (ms > 60000) ms = 60000;
    std::string t(text);
    if (t.size() > 160) t.resize(160);
    // the same caption still showing: it is refreshed, not stacked
    for (auto& c : g_captions)
        if (c.text == t) { c.left_ms = c.total_ms = double(ms); c.source = source; c.dir = caption_dir(source); ++c.repeats; return int(c.id); }
    CaptionLine c{ g_caption_next++, t, kind, double(ms), double(ms), source, caption_dir(source), 0 };
    if (g_caption_next == 0) g_caption_next = 1;
    g_captions.push_back(c);
    // too many: the oldest DETAIL goes first, then the oldest
    while (int(g_captions.size()) > g_captions_max) {
        auto it = std::find_if(g_captions.begin(), g_captions.end(), [](const CaptionLine& x) { return x.kind == CAPTION_DETAIL; });
        g_captions.erase(it != g_captions.end() && it != g_captions.end() - 1 ? it : g_captions.begin());
    }
    ++g_captions_shown;
    return int(c.id);
}
void world_caption_end(int id) {
    for (auto& c : g_captions) if (int(c.id) == id && c.left_ms > 300) c.left_ms = 300;   // fades out
}
int world_caption_next(int id, const char* text, int ms) {
    if (!text || !*text) return 0;
    for (auto& c : g_captions) {
        if (id <= 0 || int(c.id) != id) continue;
        c.text = text;
        if (c.text.size() > 160) c.text.resize(160);
        c.left_ms = double(ms <= 0 ? 3500 : ms > 60000 ? 60000 : ms);
        c.total_ms = c.left_ms + 150.0;                // (up already: it does not fade in again)
        return id;
    }
    return world_caption(text, CAPTION_SPEECH, ms, -1);
}
void world_captions_clear() { g_captions.clear(); }
int  world_captions_mode() { return g_captions_mode; }
void world_captions_band(float y) { g_captions_band = y > 0.f ? (y < 0.1f ? 0.1f : y > 1.f ? 1.f : y) : 0.f; }
void world_captions_clear_rect(float x, float y, float w, float h) {
    const bool none = !(w > 0.f) || !(h > 0.f) || x != x || y != y;     // (NaN counts as none)
    g_captions_keep_clear[0] = none ? 0.f : x; g_captions_keep_clear[1] = none ? 0.f : y;
    g_captions_keep_clear[2] = none ? 0.f : w; g_captions_keep_clear[3] = none ? 0.f : h;
}
void world_captions_set_mode(int mode) {
    g_captions_mode = mode < 0 ? 0 : mode > 2 ? 2 : mode;
    if (g_captions_mode == 0) g_captions.clear();
    else if (g_captions_mode == 1)
        g_captions.erase(std::remove_if(g_captions.begin(), g_captions.end(), [](const CaptionLine& c) { return c.kind == CAPTION_DETAIL; }),
                         g_captions.end());
    shell_req(REQ_A11Y, 0, nullptr);
}
bool world_reduced_motion() { return g_reduced_motion; }
void world_set_reduced_motion(bool on) { g_reduced_motion = on; shell_req(REQ_A11Y, 0, nullptr); }
int  world_ui_text_contrast() { return g_uisys.text_contrast(); }
void world_ui_set_text_contrast(int mode) { g_uisys.set_text_contrast(mode); shell_req(REQ_A11Y, 0, nullptr); }
float world_ui_min_text_px() { return g_uisys.min_text_px(); }
void world_ui_set_min_text_px(float px) { g_uisys.set_min_text_px(px); shell_req(REQ_A11Y, 0, nullptr); }
float world_ui_min_text_floor() { return g_uisys.text_floor_px(); }
void world_ui_set_min_text_floor(float px) { g_uisys.set_text_floor_px(px); }      // (not saved: no REQ_A11Y)
} // namespace game

// ---- the shell's side: drawing the captions, keeping and restoring the settings ----
BLISS_EXPORT int bliss_captions_count() { return int(g_captions.size()); }
BLISS_EXPORT const char* bliss_caption_text(int i) { return (i >= 0 && i < int(g_captions.size())) ? g_captions[usize(i)].text.c_str() : ""; }
// 0..1: full until its last 400 ms, then fading (and fading in over its first 150)
BLISS_EXPORT float bliss_caption_alpha(int i) {
    if (i < 0 || i >= int(g_captions.size())) return 0.f;
    const CaptionLine& c = g_captions[usize(i)];
    const double out = c.left_ms < 400 ? c.left_ms / 400.0 : 1.0, in = (c.total_ms - c.left_ms) < 150 ? (c.total_ms - c.left_ms) / 150.0 : 1.0;
    const double a = out < in ? out : in;
    return float(a < 0 ? 0 : a > 1 ? 1 : a);
}
BLISS_EXPORT int bliss_caption_dir(int i) { return (i >= 0 && i < int(g_captions.size())) ? g_captions[usize(i)].dir : 0; }
BLISS_EXPORT int bliss_caption_kind(int i) { return (i >= 0 && i < int(g_captions.size())) ? g_captions[usize(i)].kind : 0; }
BLISS_EXPORT float bliss_captions_y() { return g_captions_band > 0.f ? g_captions_band : g_captions_y; }
// the game's presentation floor on text, CSS px (world_ui_set_min_text_floor): the shell's captions keep to it too
BLISS_EXPORT float bliss_ui_text_floor() { return g_uisys.text_floor_px(); }
// 1 while the game holds the band somewhere for now (world_captions_band): every kind's own place gives way to it
BLISS_EXPORT int bliss_captions_band_held() { return g_captions_band > 0.f ? 1 : 0; }
// the rect the captions keep clear of (world_captions_clear_rect), CSS px: 0 x, 1 y, 2 w, 3 h; all 0 when none
BLISS_EXPORT float bliss_captions_clear(int i) { return (i >= 0 && i < 4) ? g_captions_keep_clear[i] : 0.f; }
// (the same from the page: tools and tests)
BLISS_EXPORT void bliss_captions_set_clear(float x, float y, float w, float h) { game::world_captions_clear_rect(x, y, w, h); }
BLISS_EXPORT double bliss_captions_stat(int which) { return double(which == 0 ? g_captions_shown : g_captions_filtered); }
// the project's caption band (project.json "captions": { "y", "max_lines" })
BLISS_EXPORT void bliss_captions_configure(float y, int max_lines) {
    if (y == y && y >= 0.3f && y <= 0.95f) g_captions_y = y;
    if (max_lines >= 1 && max_lines <= 6) g_captions_max = max_lines;
}
// the settings, for the shell to keep (REQ_A11Y) and restore (set: a restore, not the game asking)
BLISS_EXPORT int bliss_a11y_get(int k) {
    switch (k) { case 0: return g_captions_mode; case 1: return g_reduced_motion ? 1 : 0; case 2: return g_uisys.text_contrast();
                 case 3: return int(g_uisys.min_text_px() * 10.f + 0.5f); default: return 0; }
}
BLISS_EXPORT void bliss_a11y_set(int captions, int reduced_motion, int contrast, int min_text_px_tenths) {
    if (captions >= 0) { g_captions_mode = captions > 2 ? 2 : captions; if (!g_captions_mode) g_captions.clear(); }
    if (reduced_motion >= 0) g_reduced_motion = reduced_motion != 0;
    if (contrast >= 0) g_uisys.set_text_contrast(contrast);
    if (min_text_px_tenths >= 0) g_uisys.set_min_text_px(float(min_text_px_tenths) / 10.f);
}
// for tools and tests: a caption as a game would ask for one
BLISS_EXPORT int bliss_caption(const char* text, int kind, int ms, int source) { return game::world_caption(text, kind, ms, source); }
// for tools and tests: a setting changed AS A GAME WOULD (the shell is asked to keep it):
// k 0 captions mode, 1 reduced motion, 2 text contrast, 3 minimum text px x10
BLISS_EXPORT void bliss_a11y_world_set(int k, int v) {
    if (k == 0) game::world_captions_set_mode(v);
    else if (k == 1) game::world_set_reduced_motion(v != 0);
    else if (k == 2) game::world_ui_set_text_contrast(v);
    else if (k == 3) game::world_ui_set_min_text_px(float(v) / 10.f);
}
