// THE TEXT ON SCREEN WHILE PLAYING: see mm_play_text.h.
#include "mm_play_text.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../bliss/engine/ui/ui.h"
#include "../bliss/game/world_api.h"
#include "mm_menu_frame.h"
#include "mm_touch.h"
#include "mm_view.h"

namespace mm {
namespace play {

// "[LMB] take" from "Title      [LMB] take   [F] read": a key opens with a bracket after two spaces or a line end, so a title may hold one
void split(const char* s, Line* out) {
    *out = Line{};
    const auto key_at = [](const char* from, const char* p) {
        if (*p != '[' || !std::strchr(p, ']')) return false;
        return p == from || p[-1] == '\n' || (p - from >= 2 && p[-1] == ' ' && p[-2] == ' ');
    };
    const char* p = s;
    while (*p && !key_at(s, p)) ++p;
    int n = int(p - s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\n')) --n;
    std::snprintf(out->title, sizeof(out->title), "%.*s", n, s);
    while (*p && out->key_count < int(std::size(out->keys))) {
        Key& k = out->keys[out->key_count];
        const char* close = std::strchr(p, ']');
        const std::string cap(p + 1, close);
        std::snprintf(k.cap, sizeof(k.cap), "%s", cap == "LMB" ? "Click" : cap == "RMB" ? "Right click" : cap.c_str());
        std::snprintf(k.key, sizeof(k.key), "%s", cap.c_str());
        const char* a = close + 1;
        while (*a == ' ') ++a;
        const char* e = a;
        while (*e && !key_at(s, e)) ++e;
        int m = int(e - a);
        while (m > 0 && (a[m - 1] == ' ' || a[m - 1] == '\n')) --m;
        std::snprintf(k.act, sizeof(k.act), "%.*s", m, a);
        ++out->key_count;
        p = e;
    }
}

namespace {

using namespace menu;
constexpr float MIDDLE = 960.f;
constexpr Rgb CAP = hex(0x121114);
std::string g_prompt, g_held, g_tip, g_said;
float g_marker_top = -1.f;
std::vector<Cap> g_caps;                          // (caps)
float g_screen[3] = { 0.f, 0.f, 1.f };            // the design's left and top edge on the screen, and its scale, this frame
float g_plate[4] = {};                            // the prompt's plate, as last drawn (tests)

Box plate(float radius) {
    Box b;
    b.bg = PANEL; b.bg_a = 0.82f;
    b.border = accent(); b.border_a = 0.38f; b.border_w = 1.f;
    b.radius = radius;
    return b;
}
// a key's cap and its word: how wide, and drawn from x, its cap 34 high about `cy`
constexpr float CAP_H = 34.f, CAP_SIZE = 16.f, CAP_GAP = 10.f;
float cap_width(const char* cap) { return std::fmax(34.f, width_of(cap, CAP_SIZE, DISPLAY) + 22.f); }
float key_width(const Key& k, float size) { return cap_width(k.cap) + (k.act[0] ? CAP_GAP + width_of(k.act, size) : 0.f); }
void key(const Key& k, float x, float cy, float size, float a = 1.f) {
    const float w = cap_width(k.cap);
    Box b = plate(8.f);
    b.bg = CAP; b.bg_a = 0.9f * a; b.border_a *= a;
    panel(x, cy - CAP_H / 2.f, w, CAP_H, b);
    label(x, cy - CAP_H / 2.f, w, CAP_H, k.cap, CAP_SIZE, accent(), CENTER, DISPLAY, a);
    if (k.act[0]) label(x + w + CAP_GAP, cy - CAP_H / 2.f, width_of(k.act, size) + 8.f, CAP_H, k.act, size, TEXT_MID, LEFT, BODY, a);
    if (a < 0.5f) return;                                  // (fading out: not a key to touch)
    Cap c{ (x + g_screen[0]) * g_screen[2], (cy - CAP_H / 2.f + g_screen[1]) * g_screen[2], key_width(k, size) * g_screen[2], CAP_H * g_screen[2], {} };
    std::snprintf(c.key, sizeof(c.key), "%s", k.key);
    g_caps.push_back(c);
}
// a title in at most `most` lines of `max` wide. What does not fit ends in an ellipsis, and a set's volume keeps its number after it: it is told
// by its name's end ("..., III.19")
int in_lines(const char* s, float size, float max, int most, std::string out[2]) {
    int n = 0;
    const char* p = s;
    while (*p && n < most) {
        std::string line;
        while (*p) {
            const char* e = p;
            while (*e && *e != ' ') ++e;
            const std::string more = line.empty() ? std::string(p, e) : line + " " + std::string(p, e);
            if (!line.empty() && width_of(more.c_str(), size) > max) break;
            line = more;
            p = e;
            while (*p == ' ') ++p;
        }
        out[n++] = line;
    }
    if (n && (*p || width_of(out[n - 1].c_str(), size) > max)) {
        std::string& l = out[n - 1];
        const char* c = std::strrchr(s, ',');
        std::string tail = "\xE2\x80\xA6";
        if (c && std::strlen(c) <= 14) tail += c;
        const float room = max - width_of(tail.c_str(), size);
        while (!l.empty() && width_of(l.c_str(), size) > room) {
            const size_t sp = l.rfind(' ');
            if (sp != std::string::npos) { l.resize(sp); continue; }
            do l.pop_back(); while (!l.empty() && (static_cast<unsigned char>(l.back()) & 0xC0) == 0x80);      // (one long word: by letters)
            if (!l.empty() && static_cast<unsigned char>(l.back()) >= 0xC0) l.pop_back();
        }
        while (!l.empty() && std::strchr(",;:. ", l.back())) l.pop_back();
        l += tail;
    }
    return n;
}
void say(const std::string& line) {                       // (as it was given, for the tests)
    if (!g_said.empty()) g_said += "\n";
    g_said += line;
}

// (by touch there is no mouse: its buttons are named for what a finger does with the cap, which is a button too, mm_touch.cpp)
void for_touch(Line& l) {
    if (!touch_mode()) return;
    for (int i = 0; i < l.key_count; ++i)
        if (!std::strcmp(l.keys[i].key, "LMB")) std::snprintf(l.keys[i].cap, sizeof(l.keys[i].cap), "Tap");
        else if (!std::strcmp(l.keys[i].key, "RMB")) std::snprintf(l.keys[i].cap, sizeof(l.keys[i].cap), "Cast");
}

// A NARROW SCREEN (a phone, or a large UI scale): under about 1500 design px across, the top band cannot hold the medallions, the held
// pill and the almanac side by side. The corners keep their places and the pill drops under them, centred; the prompt keeps below it
bool narrow(const float extra[3]) { return 1920.f + 2.f * extra[0] < 1500.f; }
float band_foot(const float extra[3]) {                   // the lower of the two corner groups' bottoms, in the design
    static int nodes[2] = { -1, -1 }, stamp = -1;
    if (stamp != hud_stamp()) { stamp = hud_stamp(); nodes[0] = find_object("HUD Resource 0"); nodes[1] = find_object("HUD Room Progress"); }
    float foot = 232.f - extra[1], r[4];
    for (const int n : nodes) if (n >= 0 && game::world_ui_rect(n, r) && r[3] > 0.f) foot = std::fmax(foot, (r[1] + r[3]) / extra[2] - extra[1]);
    return foot;
}
float g_pill_foot = -1.f;                                 // the held pill's bottom this frame, when it stands under the band (-1 not)
void draw_held(const float extra[3]) {
    Line l;
    split(g_held.c_str(), &l);
    for_touch(l);
    say(g_held);
    constexpr float SIZE = 23.f, KEYS = 20.f, GAP = 24.f, PAD = 26.f, HIGH = 62.f, MOST = 760.f;
    const bool low = narrow(extra);
    const float TOP = low ? band_foot(extra) + 12.f : 32.f - extra[1];   // (from the screen's top edge, wherever the layer's scale puts it)
    g_pill_foot = low ? TOP + HIGH : -1.f;
    float keys = 0.f;
    for (int i = 0; i < l.key_count; ++i) keys += GAP + key_width(l.keys[i], KEYS);
    std::string t[2];
    in_lines(l.title, SIZE, MOST - 2 * PAD - keys, 1, t);
    const float tw = width_of(t[0].c_str(), SIZE), w = PAD + tw + keys + PAD, x = MIDDLE - w / 2.f;
    panel(x, TOP, w, HIGH, plate(31.f));
    label(x + PAD, TOP, tw + 16.f, HIGH, t[0].c_str(), SIZE, TEXT_HI, LEFT, BODY, 1.f, 600);
    float at = x + PAD + tw;
    for (int i = 0; i < l.key_count; ++i) { at += GAP; key(l.keys[i], at, TOP + HIGH / 2.f, KEYS); at += key_width(l.keys[i], KEYS); }
}

// ---- the cards on the right ----
struct Card { int kind = 0, count = 1; std::string icon, title, second; float age_ms = 0.f; bool over_menu = false; };
std::vector<Card> g_cards;
struct Centre { std::string head, body; int entity = -1; float left_ms = 0.f, away_ms = 0.f; };
Centre g_examine, g_story;
std::string g_goal, g_goal_count, g_spell_icon, g_spell, g_spell_cost, g_spell_key;
constexpr Rgb WARN = hex(0xF0A37A), SECOND = hex(0xD9D1BE);
constexpr size_t CARDS = 3;
constexpr float JUST_GONE_MS = 4000.f;
std::string g_gone; float g_gone_ms = 1e9f;       // the last card that went, for the same words again

bool warning(int kind) { return kind == MSG_WARN || kind == MSG_CURSE; }
const char* icon_of(int kind) {
    switch (kind) {
    case MSG_WARN: return "menu.warn";
    case MSG_CURSE: return "marker.curse";
    case MSG_BOON: return "marker.boon";
    case MSG_PUZZLE: return "journal.lore";
    case MSG_GAIN: return "item";
    default: return "journal.note";
    }
}
float hold_ms(const Card& c) {                            // a long line stays long enough to read; New Game Plus's quick text, less
    const float n = float(c.title.size() + c.second.size());
    return text_quick() ? 2000.f + n * 12.f : 5000.f + n * 35.f;
}
void add(Card&& c) {
    for (Card& q : g_cards) if (q.title == c.title && q.second == c.second && q.kind == c.kind) { ++q.count; q.age_ms = 0.f; return; }
    if (g_gone == c.title && g_gone_ms < JUST_GONE_MS) c.count = 2;
    g_cards.push_back(std::move(c));
    while (g_cards.size() > CARDS) g_cards.erase(g_cards.begin());
}
// one card at (x, y), the height it takes
float draw_card(const Card& c, float x, float y) {
    constexpr float WIDE = 430.f, ICON = 30.f, TX = 64.f, TW = WIDE - TX - 22.f;
    const Rgb hue = warning(c.kind) ? WARN : accent();
    std::string t = c.title;
    if (c.count > 1) t += "  (" + std::to_string(c.count) + ")";
    const float th = text_height(t.c_str(), 22.f, TW, 1.24f), sh = c.second.empty() ? 0.f : text_height(c.second.c_str(), 19.f, TW, 1.24f);
    const float h = 14.f + th + sh + 16.f;
    Box b = plate(14.f);
    b.bg_a = 0.84f; b.border = hue; b.border_a = 1.f;
    panel(x, y, WIDE, h, b);
    icon(c.icon.empty() ? icon_of(c.kind) : c.icon.c_str(), x + 18.f + ICON / 2.f, y + h / 2.f, ICON, hue);
    text(x + TX, y + 14.f, TW, t.c_str(), 22.f, TEXT_HI, 1.24f);
    if (!c.second.empty()) text(x + TX, y + 14.f + th, TW, c.second.c_str(), 19.f, SECOND, 1.24f);
    say(c.second.empty() ? t : t + "\n" + c.second);
    return h;
}
void draw_cards(bool page, bool menu, const float extra[2]) {
    const float x = 1450.f + extra[0];
    float y = 272.f - extra[1];
    if (g_pill_foot >= 0.f) y = std::fmax(y, g_pill_foot + 12.f);
    bool any = false;
    for (const Card& c : g_cards) if (!menu || c.over_menu) { y += draw_card(c, x, y) + 12.f; any = true; }
    if (any || page || g_tip.empty() || tip_waits()) return;
    Card c;
    c.title = g_tip;
    draw_card(c, x, y);
}

// ---- under the crosshair: what F says of a thing, or a story's words ----
void draw_centre(const Centre& c) {
    constexpr float WIDE = 760.f, PAD = 36.f, W_TEXT = WIDE - 2 * PAD;
    const float size = c.body.size() > 260 ? 24.f : 28.f, head = c.head.empty() ? 0.f : 33.f;
    const float th = text_height(c.body.c_str(), size, W_TEXT, 1.32f), h = 24.f + head + th + 28.f, x = MIDDLE - WIDE / 2.f, y = 590.f;
    panel(x, y, WIDE, h, plate(16.f));
    if (head > 0.f) label(x, y + 20.f, WIDE, 28.f, c.head.c_str(), 19.f, accent(), CENTER, DISPLAY, 1.f, 500, 0.05f);
    text(x + PAD, y + 24.f + head, W_TEXT, c.body.c_str(), size, TEXT_HI, 1.32f, CENTER, BODY, 500, true);
    say(c.head.empty() ? c.body : c.head + ": " + c.body);
}

// ---- under the room's name: what to do, and the spell chosen ----
void draw_chips(const float extra[3]) {
    const float x = 46.f - extra[0];
    float y = 276.f - extra[1];
    if (g_pill_foot >= 0.f) y = std::fmax(y, g_pill_foot + 12.f);   // (a narrow screen: under the pill that stands under the band)
    {   // (and under the room's role chips, which a small screen's text floor makes taller: the task line stood against them)
        static int chip = -1, stamp = -1;
        if (stamp != hud_stamp()) { stamp = hud_stamp(); chip = find_object("HUD Room Chip 0"); }
        float r[4];
        if (chip >= 0 && game::world_ui_get(chip, bliss::UIF_VISIBLE) > 0.5f && game::world_ui_rect(chip, r) && r[3] > 0.f)
            y = std::fmax(y, (r[1] + r[3]) / extra[2] - extra[1] + 14.f);
    }
    if (!g_goal.empty()) {
        constexpr float SIZE = 21.f, LINE = 25.6f, MOST = 430.f;
        const float cw = g_goal_count.empty() ? 0.f : 14.f + width_of(g_goal_count.c_str(), 20.f);
        std::string t[2];
        const int n = in_lines(g_goal.c_str(), SIZE, MOST - 54.f - 20.f - cw, 2, t);
        float tw = 0.f;
        for (int i = 0; i < n; ++i) tw = std::fmax(tw, width_of(t[i].c_str(), SIZE));
        const float w = 54.f + tw + cw + 20.f, h = 11.f + float(n) * LINE + 12.f;
        panel(x, y, w, h, plate(14.f));
        icon("hud.objective", x + 28.f, y + h / 2.f, 24.f, accent());
        for (int i = 0; i < n; ++i) label(x + 54.f, y + 11.f + float(i) * LINE, tw + 8.f, LINE, t[i].c_str(), SIZE, TEXT_HI);
        if (cw > 0.f) label(x + 54.f + tw + 14.f, y, cw + 8.f, h, g_goal_count.c_str(), 20.f, accent());
        say(g_goal + (g_goal_count.empty() ? "" : "  " + g_goal_count));
        y += h + 12.f;
    }
    if (!g_spell.empty()) {
        const float nw = width_of(g_spell.c_str(), 20.f), cw = g_spell_cost.empty() ? 0.f : 12.f + width_of(g_spell_cost.c_str(), 18.f);
        const float kw = g_spell_key.empty() ? 0.f : 12.f + cap_width(g_spell_key.c_str()), lead = g_spell_icon.empty() ? 18.f : 52.f, w = lead + nw + cw + kw + 18.f;
        panel(x, y, w, 52.f, plate(26.f));
        if (!g_spell_icon.empty()) icon(g_spell_icon.c_str(), x + 27.f, y + 26.f, 26.f, accent());
        label(x + lead, y, nw + 8.f, 52.f, g_spell.c_str(), 20.f, TEXT_HI);
        if (cw > 0.f) label(x + lead + nw + 12.f, y, cw + 8.f, 52.f, g_spell_cost.c_str(), 18.f, SECOND);
        if (kw > 0.f) { Key k{}; std::snprintf(k.cap, sizeof(k.cap), "%s", g_spell_key.c_str()); std::snprintf(k.key, sizeof(k.key), "%s", k.cap); key(k, x + lead + nw + cw + 12.f, y + 26.f, 20.f); }
        say("Spell: " + g_spell + (g_spell_cost.empty() ? "" : "  (" + g_spell_cost + ")"));
    }
}

// THE COUNTERS at the top right, where the HUD really has them (design coordinates): their left end, their top, and their foot with the "+1" under it
struct Edge { float left = 1e9f, top = 0.f, foot = 0.f; };
Edge counters(const float extra[3]) {
    static int node = -1, stamp = -1;
    if (stamp != hud_stamp()) { stamp = hud_stamp(); node = find_object("HUD Resource 0"); }
    Edge e;
    float r[4];
    if (node < 0 || !game::world_ui_rect(node, r) || r[2] <= 0.f) return e;
    e.left = r[0] / extra[2] - extra[0];
    e.top = r[1] / extra[2] - extra[1];
    e.foot = (r[1] + r[3]) / extra[2] - extra[1] + 30.f;
    return e;
}
// QUIET: while something has the middle of the screen to itself (a room's name, large), the prompt fades out; its keys still work
bool g_quiet = false;
float g_prompt_a = 1.f;
void draw_prompt(const float extra[3]) {
    const float a = g_prompt_a;
    if (a < 0.01f) return;
    Line l;
    split(g_prompt.c_str(), &l);
    for_touch(l);
    say(g_prompt);
    constexpr float SIZE = 28.f, LINE = 33.6f, KEYS = 21.f, GAP = 26.f, PAD = 28.f, MOST = 820.f, APART = 16.f, ROOM_NAME = 490.f;
    const Edge c = counters(extra);
    std::string t[2];
    int n = 0;
    float kw = 0.f, w = 0.f, h = 0.f, x = 0.f, y = 0.f;
    for (int i = 0; i < l.key_count; ++i) kw += (i ? GAP : 0.f) + key_width(l.keys[i], KEYS);
    // (aimed high, the plate rises to stand clear of the pale book, level with the counters: there it is no wider than what lies between them
    //  and the room's name, and stands that much to the left)
    const float beside = c.left - APART - ROOM_NAME;
    const bool low = narrow(extra);
    const float floor_ = (g_pill_foot >= 0.f ? g_pill_foot : band_foot(extra)) + 16.f;
    for (const float most : { MOST, std::fmax(beside, 420.f) }) {
        t[0].clear(); t[1].clear();
        n = in_lines(l.title, SIZE, most - 2 * PAD, 2, t);
        float tw = 0.f;
        for (int i = 0; i < n; ++i) tw = std::fmax(tw, width_of(t[i].c_str(), SIZE));
        w = std::fmin(most, std::fmax(tw, kw) + 2 * PAD);
        h = 16.f + float(n) * LINE + (l.key_count ? (n ? 12.f : 0.f) + CAP_H : 0.f) + 18.f;
        y = 344.f;
        if (g_marker_top >= 0.f) y = std::fmin(y, g_marker_top * (1080.f + 2.f * extra[1]) - extra[1] - 24.f - h);   // clear of the pale book in the gap
        if (y < 104.f - extra[1]) y = 104.f - extra[1];                                 // (and of the pill)
        if (low && y < floor_) {                                  // (a narrow screen: never over the pill or the band; pushed up past them, under the crosshair)
            // (and never over the crosshair itself: just under it, so a caption stack along the bottom clears it on a short screen)
            y = g_marker_top < 0.f && floor_ + h <= 540.f - 16.f ? floor_ : 552.f;
            x = MIDDLE - w / 2.f;
            break;
        }
        x = MIDDLE - w / 2.f;
        const bool level = y < c.foot + APART && y + h > c.top - APART && x + w > c.left - APART;
        if (!level) break;
        x = c.left - APART - w;
        if (w <= beside) break;
    }
    g_plate[0] = x; g_plate[1] = y; g_plate[2] = w; g_plate[3] = h;
    Box pb = plate(16.f);
    pb.bg_a *= a; pb.border_a *= a;
    panel(x, y, w, h, pb);
    for (int i = 0; i < n; ++i) label(x, y + 16.f + float(i) * LINE, w, LINE, t[i].c_str(), SIZE, TEXT_HI, CENTER, BODY, a, 600);
    float at = x + w / 2.f - kw / 2.f;
    const float cy = y + h - 18.f - CAP_H / 2.f;
    for (int i = 0; i < l.key_count; ++i) { if (i) at += GAP; key(l.keys[i], at, cy, KEYS, a); at += key_width(l.keys[i], KEYS); }
}

} // namespace

void prompt(const char* line, float marker_top) { g_prompt = line ? line : ""; g_marker_top = marker_top; }
void quiet(bool on) { g_quiet = on; }
bool quieted() { return g_quiet; }
void held(const char* line) { g_held = line ? line : ""; }
void tip(const char* line) { g_tip = line ? line : ""; }
void objective(const char* text, const char* count) { g_goal = text ? text : ""; g_goal_count = count ? count : ""; }
void spell(const char* icon, const char* name, const char* cost, const char* key) {
    g_spell_icon = icon ? icon : ""; g_spell = name ? name : ""; g_spell_cost = cost ? cost : ""; g_spell_key = key ? key : "";
}

static bool looked_at(int e) {
    const FrameView& v = frame_view();
    const PlayerState* p = state_of<PlayerState>(T.player, v.player);
    return e >= 0 && (v.target == e || v.looked_at == e || (p && p->held == e));
}
void message(int kind, const char* text, bool over_menu) {
    if (!text || !*text) return;
    Card c;
    c.kind = kind;
    c.over_menu = over_menu;
    if (*text == '\x01') if (const char* e = std::strchr(text, '\x02')) { c.icon.assign(text + 1, e); text = e + 1; }
    const char* nl = std::strchr(text, '\n');
    c.title = nl ? std::string(text, nl) : text;
    if (nl) c.second = nl + 1;
    const FrameView& v = frame_view();
    if (kind == MSG_PUZZLE && !over_menu && (v.target >= 0 || v.looked_at >= 0)) {       // (a story told by what is looked at: every word, under the crosshair)
        g_story = Centre{};
        g_story.body = nl ? c.title + " " + c.second : c.title;
        g_story.left_ms = text_quick() ? 2500.f + float(g_story.body.size()) * 15.f : 5000.f + float(g_story.body.size()) * 45.f;
        g_examine = Centre{};
        return;
    }
    add(std::move(c));
}
void note(int kind, const char* icon, const char* title, const char* second) {
    Card c;
    c.kind = kind; c.icon = icon ? icon : ""; c.title = title ? title : ""; c.second = second ? second : "";
    add(std::move(c));
}
void skip() { g_cards.clear(); g_story = Centre{}; }
bool messages_up() { return !g_cards.empty() || g_story.left_ms > 0.f; }
void examine(const char* name, const char* text, int entity) {
    if (g_examine.entity == entity && !g_examine.body.empty()) { g_examine = Centre{}; return; }
    g_examine = Centre{};
    g_examine.head = name ? name : "";
    g_examine.body = text ? text : "";
    g_examine.entity = entity;
    g_story = Centre{};
}
bool tip_waits() { return messages_up() || !g_examine.body.empty() || voice_speaking() || hud_prompt_puzzle() >= 0; }

void frame(float dt_ms, bool page, bool menu) {
    g_said.clear();
    g_caps.clear();
    static int gen = -1;                                  // (another world: what was said in the last one goes with it, but for an answer to a menu)
    if (gen != g_hands_scene_gen) {
        gen = g_hands_scene_gen;
        for (size_t i = 0; i < g_cards.size();) if (g_cards[i].over_menu) ++i; else g_cards.erase(g_cards.begin() + long(i));
        g_examine = g_story = Centre{};
        g_gone.clear();
    }
    // what is up grows old only while it can be seen
    g_gone_ms += dt_ms;
    for (size_t i = 0; i < g_cards.size();) {
        Card& c = g_cards[i];
        if (!menu || c.over_menu) c.age_ms += dt_ms;
        if (c.age_ms < hold_ms(c)) { ++i; continue; }
        g_gone = c.title;
        g_gone_ms = 0.f;
        g_cards.erase(g_cards.begin() + long(i));
    }
    if (!page && g_story.left_ms > 0.f && (g_story.left_ms -= dt_ms) <= 0.f) g_story = Centre{};
    if (!g_examine.body.empty()) {                        // (a glance aside is forgiven for a third of a second)
        g_examine.away_ms = looked_at(g_examine.entity) && !page ? 0.f : g_examine.away_ms + dt_ms;
        if (g_examine.away_ms > 330.f) g_examine = Centre{};
    }
    g_prompt_a = g_quiet ? std::fmax(0.f, g_prompt_a - dt_ms / 250.f) : std::fmin(1.f, g_prompt_a + dt_ms / 250.f);   // (a quarter second each way)
    float extra[3];
    if (!play_begin(extra)) return;
    for (int k = 0; k < 3; ++k) g_screen[k] = extra[k];
    g_pill_foot = -1.f;
    if (!page) {
        if (!g_held.empty()) draw_held(extra);             // (first: on a narrow screen the chips and the cards stand under it)
        draw_chips(extra);
        if (!g_prompt.empty()) draw_prompt(extra);
        if (!g_examine.body.empty()) draw_centre(g_examine);
        else if (g_story.left_ms > 0.f) draw_centre(g_story);
        touch_draw(extra);
    }
    draw_cards(page, menu, extra);
    play_end();
}
const char* debug_text() { return g_said.c_str(); }
const float* debug_plate() { return g_plate; }
bool narrow_now() { return narrow(g_screen); }
float debug_pill_foot() { return g_pill_foot; }
int caps(const Cap** out) { *out = g_caps.data(); return int(g_caps.size()); }

} // namespace play
} // namespace mm
