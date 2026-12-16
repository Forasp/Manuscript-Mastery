// THE TEXT ON SCREEN WHILE PLAYING: see mm_play_text.h.
#include "mm_play_text.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "mm_menu_frame.h"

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
void key(const Key& k, float x, float cy, float size) {
    const float w = cap_width(k.cap);
    Box b = plate(8.f);
    b.bg = CAP; b.bg_a = 0.9f;
    panel(x, cy - CAP_H / 2.f, w, CAP_H, b);
    label(x, cy - CAP_H / 2.f, w, CAP_H, k.cap, CAP_SIZE, accent(), CENTER, DISPLAY);
    if (k.act[0]) label(x + w + CAP_GAP, cy - CAP_H / 2.f, width_of(k.act, size) + 8.f, CAP_H, k.act, size, TEXT_MID);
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

void draw_held() {
    Line l;
    split(g_held.c_str(), &l);
    say(g_held);
    constexpr float SIZE = 23.f, KEYS = 20.f, GAP = 24.f, PAD = 26.f, HIGH = 62.f, TOP = 32.f, MOST = 760.f;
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

void draw_tip() {
    constexpr float SIZE = 20.f, PAD = 22.f, LINE = 26.f;
    std::string t[2];
    const int n = in_lines(g_tip.c_str(), SIZE, 700.f, 2, t);
    float tw = 0.f;
    for (int i = 0; i < n; ++i) tw = std::fmax(tw, width_of(t[i].c_str(), SIZE));
    const float w = tw + 2 * PAD, h = float(n) * LINE + 18.f, x = MIDDLE - w / 2.f, y = g_held.empty() ? 32.f : 104.f;
    panel(x, y, w, h, plate(14.f));
    for (int i = 0; i < n; ++i) label(x, y + 9.f + float(i) * LINE, w, LINE, t[i].c_str(), SIZE, TEXT_MID, CENTER);
    say(g_tip);
}

void draw_prompt() {
    Line l;
    split(g_prompt.c_str(), &l);
    say(g_prompt);
    constexpr float SIZE = 28.f, LINE = 33.6f, KEYS = 21.f, GAP = 26.f, PAD = 28.f, MOST = 820.f;
    std::string t[2];
    const int n = in_lines(l.title, SIZE, MOST - 2 * PAD, 2, t);
    float tw = 0.f, kw = 0.f;
    for (int i = 0; i < n; ++i) tw = std::fmax(tw, width_of(t[i].c_str(), SIZE));
    for (int i = 0; i < l.key_count; ++i) kw += (i ? GAP : 0.f) + key_width(l.keys[i], KEYS);
    const float w = std::fmin(MOST, std::fmax(tw, kw) + 2 * PAD), th = float(n) * LINE, h = 16.f + th + (l.key_count ? (n ? 12.f : 0.f) + CAP_H : 0.f) + 18.f;
    float y = 344.f;
    if (g_marker_top >= 0.f) y = std::fmin(y, g_marker_top * 1080.f - 24.f - h);         // clear of the pale book in the gap
    if (y < 104.f) y = 104.f;                                                           // (and of the pill)
    const float x = MIDDLE - w / 2.f;
    panel(x, y, w, h, plate(16.f));
    for (int i = 0; i < n; ++i) label(x, y + 16.f + float(i) * LINE, w, LINE, t[i].c_str(), SIZE, TEXT_HI, CENTER, BODY, 1.f, 600);
    float at = MIDDLE - kw / 2.f;
    const float cy = y + h - 18.f - CAP_H / 2.f;
    for (int i = 0; i < l.key_count; ++i) { if (i) at += GAP; key(l.keys[i], at, cy, KEYS); at += key_width(l.keys[i], KEYS); }
}

} // namespace

void prompt(const char* line, float marker_top) { g_prompt = line ? line : ""; g_marker_top = marker_top; }
void held(const char* line) { g_held = line ? line : ""; }
void tip(const char* line) { g_tip = line ? line : ""; }

void frame(bool hidden) {
    g_said.clear();
    float extra[2];
    if (!play_begin(extra)) return;
    if (!hidden) {
        if (!g_held.empty()) draw_held();
        if (!g_tip.empty()) draw_tip();
        if (!g_prompt.empty()) draw_prompt();
    }
    play_end();
}
const char* debug_text() { return g_said.c_str(); }

} // namespace play
} // namespace mm
