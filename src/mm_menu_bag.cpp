// THE BAG (B; docs/ui/menus.md): its places as cards, what the hands hold under them, and the chosen thing beside them with
// its whole name. Putting in and taking out are the game's own commands (OP_BAG_PUT, OP_BAG_TAKE), as they were; a button
// that would be refused is off and says why. The words are writing's (panel-texts bag_menu).
//
// A BOOK NOT YET READ keeps its secret: who wrote it and when would tell its stratum, which is the cataloguing puzzle.
#include "mm_menu_frame.h"
#include "mm_view.h"
#include "mm_world.h"

#include "../bliss/engine/input/input.h"
#include "../bliss/game/game_actions.h"
#include "../bliss/game/world_api.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace mm {
using namespace menu;

namespace {

int g_at = 0;                                     // the chosen place; HANDS: what the hands hold
bool g_was_up = false;
constexpr int HANDS = -1, HIT_TAKE = HIT_FIRST, HIT_PUT = HIT_FIRST + 1, HIT_HANDS = HIT_FIRST + 2, HIT_PLACE = HIT_FIRST + 16;
constexpr float X = 56.f, Y = 170.f, W = 1270.f, GAP_ = 20.f;
constexpr Rgb FAINT = hex(0xA79F8E), BUTTON = hex(0xD9D1BE), CARD = hex(0x131115), CHOSEN = hex(0x2A2219);

const char* word(char* out, size_t cap, const char* key, const char* fall, std::initializer_list<const char*> kv = {}) {
    char k[64];
    std::snprintf(k, sizeof(k), "bag_menu.%s", key);
    return text_of(out, cap, k, fall, kv);
}
const ItemState* state_at(int e) { return e >= 0 ? state_of<ItemState>(T.item, e) : nullptr; }
const ItemDef* def_at(int e) { const ItemState* it = state_at(e); return it && it->cat >= 0 ? &catalog().items[it->cat] : nullptr; }
const char* name_at(int e) { const ItemDef* d = def_at(e); return d ? item_title_of(*d) : object_name(e); }
const char* icon_at(int e) { const ItemDef* d = def_at(e); return d ? item_bag_icon(*d, *state_at(e)) : "item"; }
int stacked(const PlayerState* p) { int n = 0; for (i32 e : p->stack_items) n += e >= 0; return n; }

// how many lines `s` takes in `w`, broken at its spaces
int lines_in(const char* s, float size, float w, Font f) {
    int lines = 1;
    float at = 0.f;
    const float space = width_of(" ", size, f);
    char one[96];
    while (*s) {
        size_t k = 0;
        while (*s && *s != ' ' && k < sizeof(one) - 1) one[k++] = *s++;
        one[k] = 0;
        const float ww = width_of(one, size, f);
        if (at > 0.f && at + ww > w) { ++lines; at = 0.f; }
        at += ww;
        while (*s == ' ') { at += space; ++s; }
    }
    return lines;
}
// a name cut at a word so it takes no more than `most` lines. A volume is told by its name's end (", III.10"): that stays,
// and the ellipsis goes before it
void shorten(const char* s, float size, float w, int most, char* out, size_t cap) {
    std::snprintf(out, cap, "%s", s);
    if (lines_in(out, size, w, BODY) <= most) return;
    const char* end = s + std::strlen(s);
    const char* tail = std::strrchr(s, ',');
    if (!tail || end - tail > 14) tail = end;
    for (const char* cut = tail; cut > s;) {
        do --cut; while (cut > s && *cut != ' ');
        const char* stop = cut;
        while (stop > s && (stop[-1] == ',' || stop[-1] == ':' || stop[-1] == ' ')) --stop;
        std::snprintf(out, cap, "%.*s\xE2\x80\xA6%s", int(stop - s), s, tail);
        if (lines_in(out, size, w * 0.97f, BODY) <= most) return;
    }
}
void button(float x, float y, float w, float h, float size, const char* say, bool can, int hit) {
    Box b;
    b.bg = accent(); b.bg_a = can ? (hovered() == hit ? 0.88f : 1.f) : 0.f;
    b.border = accent(); b.border_a = can ? 1.f : 0.38f; b.border_w = 1.f; b.radius = h / 2.f; b.hit = hit;
    panel(x, y, w, h, b);
    const float sw = width_of(say, size, DISPLAY, 0.04f);
    label(x, y, w, h, say, sw > w - 36.f ? size * (w - 36.f) / sw : size, can ? INK : BUTTON, CENTER, DISPLAY, 1.f, 500, 0.04f);
}
void sheet(float x, float y, float w, float h, float radius, float border_a = 0.38f) {
    Box b;
    b.bg_a = 0.9f; b.border = accent(); b.border_a = border_a; b.border_w = 1.f; b.radius = radius;
    panel(x, y, w, h, b);
}

// why the held thing cannot go in; "" when it can
const char* put_refused(PlayerState* p, int body, char* out, size_t cap) {
    if (p->held < 0) return word(out, cap, "put_nothing", "Nothing to put in");
    if (p->bag_slots <= 0) return word(out, cap, "no_bag", "You have no bag yet");
    const ItemDef* d = def_at(p->held);
    if ((d && d->bulky) || !item_can_bag(p->held, body)) return word(out, cap, "put_wont", "It won’t go in the bag");
    const BagView bv = bag_view(p);
    if (!bag_has_room(bv)) return word(out, cap, "put_full", "The bag is full");
    return "";
}

void draw_places(const PlayerState* p, const int* items, int n) {
    // twelve places are all a satchel ever has; should it hold more, they are drawn smaller
    const int slots = std::min(int(p->bag_slots), MM_BAG_CAP), cells = std::max(12, slots), cols = cells > 12 ? 5 : 4, rows = (cells + cols - 1) / cols;
    const float cw = (W - GAP_ * float(cols - 1)) / float(cols), ch = (736.f - GAP_ * float(rows - 1)) / float(rows);
    char b[320];
    for (int k = 0; k < cells; ++k) {
        const float x = X + float(k % cols) * (cw + GAP_), y = Y + float(k / cols) * (ch + GAP_), cx = x + cw / 2.f, iy = y + ch * 0.28f;
        const bool full = k < n, locked = k >= slots, on = full && k == g_at;
        Box c;
        c.radius = 16.f; c.bg = on ? CHOSEN : CARD; c.bg_a = full ? 1.f : 0.f;
        c.border = full ? accent() : EDGE; c.border_a = !full || on || hovered() == HIT_PLACE + k ? 1.f : 0.38f; c.border_w = on ? 2.f : 1.f; c.dash = full ? 0.f : 4.f;
        c.hit = full ? HIT_PLACE + k : 0;
        panel(x, y, cw, ch, c);
        const Rgb fg = full ? TEXT_HI : FAINT;
        if (full) icon(icon_at(items[k]), cx, iy, 76.f, fg);
        else if (locked) icon("menu.lock", cx, iy, 70.f, fg);
        else { line(cx - 14.f, iy, cx + 14.f, iy, 3.f, fg); line(cx, iy - 14.f, cx, iy + 14.f, 3.f, fg); }
        if (full) shorten(name_at(items[k]), 21.f, cw - 40.f, 3, b, sizeof(b));
        else if (!locked) word(b, sizeof(b), "empty", "Empty");
        else if (slots > 0) word(b, sizeof(b), "locked", "Needs a satchel upgrade");
        else b[0] = 0;                                    // (no bag yet: what it is called is not told)
        if (!b[0]) continue;
        const float high = float(lines_in(b, 21.f, cw - 40.f, BODY)) * 21.f * 1.18f;
        text(x + 20.f, y + ch - 56.f - high / 2.f, cw - 40.f, b, 21.f, fg, 1.18f, CENTER);
    }
}

void draw_hands(PlayerState* p, int body) {
    constexpr float HY = 944.f, HH = 92.f;
    char a[320], b[320], n[12];
    sheet(X, HY, W, HH, 46.f, g_at == HANDS ? 1.f : 0.38f);
    const char* head = word(a, sizeof(a), "in_hands", "In your hands");
    const float hw = width_of(head, 21.f);
    label(X + 28.f, HY, hw + 4.f, HH, head, 21.f, accent());
    if (p->held >= 0) {
        Box h;
        h.hit = HIT_HANDS;
        panel(X + 28.f, HY + 10.f, W - 350.f, HH - 20.f, h);       // (the thing itself can be pressed: it is shown beside)
    }
    const float tx = X + 28.f + hw + 20.f, tw = X + W - 300.f - tx;
    const int more = stacked(p);
    std::snprintf(n, sizeof(n), "%d", more);
    char tail[64] = "";
    if (p->held >= 0 && more) word(tail, sizeof(tail), "more", ", and {n} more", { "{n}", n });
    char name[320];
    if (p->held < 0) word(name, sizeof(name), "nothing", "Nothing");
    else shorten(name_at(p->held), 24.f, tw - width_of(tail, 24.f), 1, name, sizeof(name));
    std::snprintf(b, sizeof(b), "%s%s", name, tail);
    label(tx, HY, tw, HH, b, 24.f, p->held >= 0 ? TEXT_HI : TEXT_LOW);
    const char* no = put_refused(p, body, a, sizeof(a));
    button(X + W - 28.f - 242.f, HY + 18.f, 242.f, 56.f, 19.f, no[0] ? no : word(a, sizeof(a), "put", "Put it in the bag"), !no[0], HIT_PUT);
}

void draw_chosen(PlayerState* p, const int* items, int n, int body) {
    constexpr float PX = 1396.f, PW = 468.f, PH = 866.f, IX = PX + 36.f, IW = PW - 72.f;
    const Rgb acc = accent();
    char b[480];
    sheet(PX, Y, PW, PH, 18.f);
    const int e = g_at == HANDS ? p->held : g_at < n ? items[g_at] : -1;
    const ItemDef* d = def_at(e);
    const ItemState* it = state_at(e);
    Box m;
    m.bg = WELL; m.bg_a = 1.f; m.border = acc; m.border_w = 2.f; m.radius = 95.f; m.dash = e < 0 ? 6.f : 0.f;
    panel(PX + PW / 2.f - 95.f, Y + 40.f, 190.f, 190.f, m);
    if (e >= 0) icon(icon_at(e), PX + PW / 2.f, Y + 135.f, 100.f, acc);
    const char* name = e >= 0 ? name_at(e) : p->bag_slots > 0 ? word(b, sizeof(b), "none", "Nothing in the bag") : word(b, sizeof(b), "no_bag", "You have no bag yet");
    const float size = lines_in(name, 26.f, IW, DISPLAY) > 5 ? 21.f : 26.f;      // (the longest titles: whole, in smaller letters)
    float y = Y + 258.f;
    y += text(IX, y, IW, name, size, TEXT_HI, 1.25f, LEFT, DISPLAY);
    if (d && d->is_book) {
        const bool secret = d->needs_identify && !(it->flags & IF_IDENTIFIED);
        if (secret) word(b, sizeof(b), "unread", "Read it to learn who wrote it, and when.");
        else std::snprintf(b, sizeof(b), "%s%s%s", d->author, d->author[0] && d->era[0] ? ". " : "", d->era);
        if (b[0]) y += 12.f + text(IX, y + 12.f, IW, b, 22.f, secret ? TEXT_LOW : BUTTON);
        char cn[64];
        if (call_text_of(*d, *it, cn, sizeof(cn)) > 0) {
            label(IX, y + 24.f, IW, 25.f, word(b, sizeof(b), "spine", "On the spine"), 19.f, acc);
            label(IX, y + 49.f, IW, 36.f, cn, 28.f, TEXT_HI);
        }
    } else if (d) {
        const Catalog::Look* L = catalog().look_of(1, it->cat);
        if (L && L->examine[0]) text(IX, y + 22.f, IW, L->examine, 24.f, TEXT, 1.34f);
    }
    const float by = Y + PH - 28.f - 24.f - 14.f - 64.f;
    char say[96];
    bool can;
    int hit;
    if (g_at == HANDS) {
        const char* no = put_refused(p, body, say, sizeof(say));
        can = !no[0]; hit = HIT_PUT;
        if (can) word(say, sizeof(say), "put", "Put it in the bag");
    } else {
        can = e >= 0 && p->held < 0; hit = HIT_TAKE;
        if (e >= 0 && !can) word(say, sizeof(say), "take_full", "Your hands are full"); else word(say, sizeof(say), "take", "Take it out");
    }
    button(IX, by, IW, 64.f, 21.f, say, can, hit);
    label(IX, by + 78.f, IW, 24.f, pad() ? word(b, sizeof(b), "keys_pad", "D-pad moves, A takes out or puts in")
                                        : word(b, sizeof(b), "keys", "Arrows move, Enter takes out, P puts in"), 18.f, TEXT_LOW, CENTER);
}

uint32_t signature(const PlayerState* p, const int* items, int n) {
    uint32_t h = 2166136261u;
    auto mix = [&](uint32_t x) { h = (h ^ x) * 16777619u; };
    auto thing = [&](int e) { mix(uint32_t(e + 1)); if (const ItemState* it = state_at(e)) { mix(uint32_t(it->cat)); mix(uint32_t(it->flags)); } };
    mix(uint32_t(g_at + 1)); mix(uint32_t(p->bag_slots)); mix(uint32_t(n));
    for (int k = 0; k < n; ++k) thing(items[k]);
    thing(p->held); mix(uint32_t(stacked(p)));
    const Rgb a = accent();
    mix(uint32_t(a.r * 255.f) << 16 | uint32_t(a.g * 255.f) << 8 | uint32_t(a.b * 255.f));
    return h;
}

} // namespace

void menu_bag(const bliss::InputSystem& in, int body, PlayerState* p, bool up, bool* close) {
    if (!up || !p) { g_was_up = false; return; }
    int items[MM_BAG_CAP], at[MM_BAG_CAP], n = 0;                // what is in it, and each one's place in the bag's own array
    for (int k = 0; k < MM_BAG_CAP; ++k) if (p->bag_items[k] >= 0) { items[n] = p->bag_items[k]; at[n++] = k; }
    if (!g_was_up) { g_was_up = true; g_at = n || p->held < 0 ? 0 : HANDS; }
    static unsigned short a_put = 0xFFFF;
    if (a_put == 0xFFFF) a_put = game::game_action_id("Pin");    // (P)
    auto nav = [&](int verb) { return game::world_nav_active() && game::world_nav_pressed(verb); };
    bool take = false, put = false;
    for (u32 i = 0; i < in.event_count(); ++i) if (a_put != 0xFFFF && in.events()[i].action == a_put && in.events()[i].type == bliss::EV_PRESSED) put = true;
    const int cols = std::min(int(p->bag_slots), MM_BAG_CAP) > 12 ? 5 : 4;
    if (g_at != HANDS && g_at >= n) g_at = n ? n - 1 : p->held >= 0 ? HANDS : 0;      // (the bag closes up as a thing leaves it)
    if (g_at == HANDS && p->held < 0) g_at = 0;
    if (nav(game::NAV_LEFT_V) && g_at > 0) --g_at;
    if (nav(game::NAV_RIGHT_V) && g_at != HANDS && g_at + 1 < n) ++g_at;
    if (nav(game::NAV_UP_V)) { if (g_at == HANDS) { if (n) g_at = (n - 1) / cols * cols; } else if (g_at >= cols) g_at -= cols; }
    if (nav(game::NAV_DOWN_V) && g_at != HANDS) {
        if (g_at / cols < (n - 1) / cols) g_at = std::min(g_at + cols, n - 1);
        else if (p->held >= 0) g_at = HANDS;
    }
    if (nav(game::NAV_ACCEPT_V)) (g_at == HANDS ? put : take) = true;
    bool dirty = menu::frame(BAG, signature(p, items, n));
    if (const int hit = clicked()) {
        dirty = true;
        if (hit == HIT_CLOSE) *close = true;
        else if (hit == HIT_TAKE) take = true;
        else if (hit == HIT_PUT) put = true;
        else if (hit == HIT_HANDS) { g_at = HANDS; sfx_event("ui.click"); }
        else if (hit >= HIT_PLACE && hit < HIT_PLACE + n) { g_at = hit - HIT_PLACE; sfx_event("ui.click"); }
    }
    char no[96];
    if (put && !put_refused(p, body, no, sizeof(no))[0]) game::world_cmd_game(OP_BAG_PUT, body, -1, 0, 0, 0);
    else if (take && g_at >= 0 && g_at < n && p->held < 0) game::world_cmd_game(OP_BAG_TAKE, body, at[g_at], 0, 0, 0);
    if (!dirty || !menu::open()) return;
    char title[48], cw[24], b[96], c0[12], c1[12];
    menu::begin(word(title, sizeof(title), "title", "Bag"), word(cw, sizeof(cw), "close", "Close"), "B");
    std::snprintf(c0, sizeof(c0), "%d", n);
    std::snprintf(c1, sizeof(c1), "%d", int(p->bag_slots));
    label(X, 118.f, 900.f, 32.f, p->bag_slots > 0 ? word(b, sizeof(b), "count", "{n} of {slots} places filled", { "{n}", c0, "{slots}", c1 })
                                                  : word(b, sizeof(b), "no_bag", "You have no bag yet"), 24.f, TEXT_MID);
    draw_places(p, items, n);
    draw_hands(p, body);
    draw_chosen(p, items, n, body);
    menu::end();
}

} // namespace mm
