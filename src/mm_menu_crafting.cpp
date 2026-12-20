// THE CRAFTING MENU (Y; docs/ui/menus.md): composing a working from a verb and a matter, the recipes this keeper has
// learned, and refining teja into pamor, with the materials beside all three. It draws what mm_menu_data.h reads; what it
// does is the game's own commands (OP_COMPOSE, OP_REFINE), as it was.
//
// IT HINTS AT NOTHING: a verb or a matter not learned is "unknown", a pair not tried says only that, and the recipes not
// learned are a count. The words are writing's (panel-texts crafting_menu).
#include "mm_menu_data.h"
#include "mm_menu_frame.h"
#include "mm_teach.h"
#include "mm_view.h"

#include "../bliss/engine/input/input.h"
#include "../bliss/game/game_actions.h"
#include "../bliss/game/world_api.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace mm {
using namespace menu;

namespace {

enum Tab { COMPOSE = 0, RECIPES, REFINE, TABS };
int g_tab = COMPOSE, g_row = 0;                   // the page; on Compose, the row the arrows are in: 0 the verbs, 1 the matters
bool g_was_up = false, g_by_keys = false;         // (a ring round the arrows' place, once they are used)
RecipeRow g_rows[16];
int g_nrows = 0, g_unlearned = 0, g_rows_age = 0;
constexpr int HIT_TAB = HIT_FIRST, HIT_DO = HIT_FIRST + 8, HIT_PART = HIT_FIRST + 16;      // + the part
constexpr float X = 56.f, Y = 204.f, W = 1268.f, H = 820.f;                              // the page, in the 1920x1080 design
constexpr Rgb WANT = hex(0xF0A37A), FAINT = hex(0xA79F8E), DASHED = hex(0x6B6252), BUTTON = hex(0xD9D1BE), CARD = hex(0x131115), EMPTY = hex(0x3B362E);

const char* word(char* out, size_t cap, const char* key, const char* fall, std::initializer_list<const char*> kv = {}) {
    char k[64];
    std::snprintf(k, sizeof(k), "crafting_menu.%s", key);
    return text_of(out, cap, k, fall, kv);
}
const char* capital(char* s) { if (*s) *s = char(std::toupper(static_cast<unsigned char>(*s))); return s; }
int balance(int key) { return key >= 0 ? int(ledger_balance(key)) : 0; }
float fitted(const char* s, float size, float w, Font f, float spacing = 0.f) {      // the size at which it fits
    const float has = width_of(s, size, f, spacing);
    return has > w ? size * w / has : size;
}
void button(float x, float y, float w, const char* say, bool can) {
    Box b;
    b.bg = accent(); b.bg_a = can ? (hovered() == HIT_DO ? 0.88f : 1.f) : 0.f;
    b.border = accent(); b.border_a = can ? 1.f : 0.38f; b.border_w = 1.f; b.radius = 32.f; b.hit = HIT_DO;
    panel(x, y, w, 64.f, b);
    label(x, y, w, 64.f, say, fitted(say, 21.f, w - 36.f, DISPLAY, 0.04f), can ? INK : BUTTON, CENTER, DISPLAY, 1.f, 500, 0.04f);
}
void sheet(float x, float y, float w, float h, Rgb border, float border_a, float radius = 18.f, float dash = 0.f) {
    Box b;
    b.bg_a = dash > 0.f ? 0.f : 0.9f; b.border = border; b.border_a = border_a; b.border_w = 1.f; b.radius = radius; b.dash = dash;
    panel(x, y, w, h, b);
}

void draw_tabs() {
    static const char* const ID[TABS] = { "compose", "recipes", "refine" };
    static const char* const FALL[TABS] = { "Compose", "Recipes", "Refine" };
    float x = X;
    for (int k = 0; k < TABS; ++k) {
        char nm[32], key[32];
        std::snprintf(key, sizeof(key), "tabs.%s", ID[k]);
        word(nm, sizeof(nm), key, FALL[k]);
        const bool on = k == g_tab, over = hovered() == HIT_TAB + k;
        const float nw = width_of(nm, 21.f, DISPLAY, 0.05f), w = nw + 60.f;
        Box p;
        p.bg = on ? accent() : PANEL; p.bg_a = on ? 1.f : 0.86f; p.border = accent(); p.border_a = on || over ? 1.f : 0.38f; p.border_w = 1.f;
        p.radius = 30.f; p.hit = HIT_TAB + k;
        panel(x, 124.f, w, 60.f, p);
        label(x, 124.f, w, 60.f, nm, 21.f, on ? INK : TEXT_MID, CENTER, DISPLAY, 1.f, 500, 0.05f);
        x += w + 12.f;
    }
}

// ---- the materials: all of them, always ----
void draw_materials() {
    constexpr float AX = 1364.f, AW = 500.f, IX = AX + 28.f, GAP_ = 12.f, CW = (AW - 56.f - 2.f * GAP_) / 3.f, CH = 118.f;
    char b[64];
    sheet(AX, Y, AW, H, accent(), 0.38f);
    label(IX, Y + 28.f, AW - 56.f, 32.f, word(b, sizeof(b), "materials", "Your materials"), 24.f, TEXT_HI, LEFT, DISPLAY, 1.f, 500, 0.04f);
    int key[12];
    const int n = material_keys(key, 12);
    for (int k = 0; k < n; ++k) {
        const float x = IX + float(k % 3) * (CW + GAP_), y = Y + 79.f + float(k / 3) * (CH + GAP_);
        const int has = balance(key[k]);
        Box c;
        c.bg = CARD; c.bg_a = 1.f; c.radius = 12.f; c.border_w = 1.f; c.border = has ? accent() : EMPTY; c.border_a = has ? 0.38f : 1.f;
        panel(x, y, CW, CH, c);
        const char* id = catalog().ledger.name[key[k]];
        const bool counted = !std::strcmp(id, "candle") || !std::strcmp(id, "lamp_oil");      // (the HUD counts these: its own icons)
        std::snprintf(b, sizeof(b), "%s%s", counted ? "res." : "", id);
        const Rgb fg = has ? TEXT_HI : FAINT;
        icon(b, x + CW / 2.f, y + 34.f, 38.f, fg);
        const char* nm = material_name(key[k]);
        label(x, y + CH - 36.f, CW, 24.f, nm, fitted(nm, 19.f, CW - 12.f, BODY), fg, CENTER);
        std::snprintf(b, sizeof(b), "%d", has);
        label(x + CW - 70.f, y + 8.f, 60.f, 28.f, b, 22.f, has ? accent() : FAINT, RIGHT, DISPLAY);
    }
    const Catalog& cat = catalog();
    const int cur[2] = { cat.refine_from, cat.refine_to };
    for (int k = 0; k < 2; ++k) {
        constexpr float PW = (AW - 56.f - 14.f) / 2.f;
        const float x = IX + float(k) * (PW + 14.f), y = Y + H - 24.f - 72.f;
        sheet(x, y, PW, 72.f, accent(), 0.38f, 36.f);
        icon(k ? "res.pamor" : "res.teja", x + 34.f, y + 36.f, 28.f, accent());
        std::snprintf(b, sizeof(b), "%d", balance(cur[k]));
        const float nw = width_of(b, 26.f, DISPLAY);
        label(x + 60.f, y, nw, 72.f, b, 26.f, TEXT_HI, LEFT, DISPLAY);
        label(x + 72.f + nw, y, 90.f, 72.f, cur[k] >= 0 ? cat.ledger.name[cur[k]] : "", 21.f, BUTTON);
    }
}

// ---- compose ----
int parts_of(PartKind kind, int* out, int cap) {
    const SpellBook& b = catalog().spellbook;
    int n = 0;
    for (int i = 0; i < b.part_count && n < cap; ++i) if (b.parts[i].kind == kind) out[n++] = i;
    return n;
}
bool knows(const SpellView& v, int part) { return part >= 0 && spells_knows_part(v, catalog().spellbook.parts[part].hash); }
// the next one known, `dir` along its row (0: the first); the same one if there is no other
int known_from(const SpellView& v, PartKind kind, int from, int dir) {
    int p[16], at = -1;
    const int n = parts_of(kind, p, 16);
    for (int k = 0; k < n; ++k) if (p[k] == from) at = k;
    if (dir == 0 || at < 0) { for (int k = 0; k < n; ++k) if (knows(v, p[k])) return p[k]; return -1; }
    for (int k = at + dir; k >= 0 && k < n; k += dir) if (knows(v, p[k])) return p[k];
    return from;
}

void draw_parts(const SpellView& v, PartKind kind, int chosen, float y) {
    const SpellBook& b = catalog().spellbook;
    int p[16];
    char s[48];
    const int n = parts_of(kind, p, 16);
    const bool here = g_by_keys && g_row == (kind == PART_VERB ? 0 : 1);
    for (int k = 0; k < n; ++k) {
        const float x = X + float(k) * 140.f;
        const bool known = knows(v, p[k]), on = known && p[k] == chosen;
        if (on && here) {
            Box r;
            r.border = TEXT_HI; r.border_w = 2.f; r.radius = 19.f;
            panel(x - 5.f, y - 5.f, 134.f, 134.f, r);
        }
        Box c;
        c.bg = on ? accent() : WELL; c.bg_a = known ? 1.f : 0.f; c.radius = 14.f; c.border_w = 1.f;
        c.border = known ? accent() : DASHED; c.border_a = !known || on || hovered() == HIT_PART + p[k] ? 1.f : 0.38f; c.dash = known ? 0.f : 4.f;
        c.hit = known ? HIT_PART + p[k] : 0;
        panel(x, y, 124.f, 124.f, c);
        const Rgb fg = on ? INK : known ? TEXT_HI : FAINT;
        if (known) std::snprintf(s, sizeof(s), "part.%s", b.parts[p[k]].id);
        icon(known ? s : "menu.unknown", x + 62.f, y + 45.f, 40.f, fg);
        const char* nm = known ? b.parts[p[k]].name : word(s, sizeof(s), "unknown", "unknown");
        label(x, y + 72.f, 124.f, 29.f, nm, fitted(nm, 22.f, 112.f, BODY), fg, CENTER);
    }
}

// Returns whether the pair may be tried
bool draw_compose(const PlayerState* p, const SpellView& v, int verb, int matter) {
    const SpellBook& sb = catalog().spellbook;
    char b[480], c[256], key[64];
    const Rgb acc = accent();
    label(X, Y, 700.f, 30.f, word(b, sizeof(b), "lead", "Set a verb against a matter. Books teach you new ones."), 23.f, TEXT_MID);
    label(X + 700.f, Y, W - 700.f, 30.f, pad() ? word(b, sizeof(b), "keys_pad", "D-pad chooses, A composes, LT and RT change page")
                                               : word(b, sizeof(b), "keys", "Arrows choose, Enter composes, Z and X change page"), 18.f, TEXT_LOW, RIGHT);
    label(X, Y + 51.f, 600.f, 30.f, word(b, sizeof(b), "verbs", "Verbs"), 22.f, acc, LEFT, DISPLAY, 1.f, 500, 0.04f);
    draw_parts(v, PART_VERB, verb, Y + 93.f);
    label(X, Y + 242.f, 600.f, 30.f, word(b, sizeof(b), "matters", "Matters"), 22.f, acc, LEFT, DISPLAY, 1.f, 500, 0.04f);
    draw_parts(v, PART_OBJECT, matter, Y + 284.f);

    // what the two make, as far as this keeper knows
    constexpr float PY = Y + H - 300.f, TX = X + 36.f + 168.f + 36.f, TW = W - 72.f - 168.f - 72.f - 240.f;
    sheet(X, PY, W, 300.f, acc, 0.38f);
    const int st = pair_state(p, verb, matter);
    char sum[120] = "", name[96], say[64], ic[48] = "menu.unknown";
    b[0] = 0;
    if (st == PAIR_UNKNOWN) {
        word(name, sizeof(name), "none", "Nothing to compose yet");
        word(b, sizeof(b), "none_line", "A working takes a verb and a matter. Books teach you both.");
        word(say, sizeof(say), "compose", "Compose");
    } else {
        std::snprintf(sum, sizeof(sum), "%s + %s", sb.parts[verb].name, sb.parts[matter].name);
        capital(sum);
        if (st == PAIR_FOUND) {
            for (int i = 0; i < sb.spell_count; ++i) {
                const SpellDef& s = sb.spells[i];
                if (s.verb != verb || s.object != matter || !spells_knows(v, s.hash)) continue;
                std::snprintf(name, sizeof(name), "%s", s.name);
                std::snprintf(ic, sizeof(ic), "spell.%s", s.id);
                std::snprintf(key, sizeof(key), "spells.%s.line", s.id);
                // (one that no book suggests says so: nothing else does, once it is made here)
                std::snprintf(b, sizeof(b), "%s%s%s", catalog().message_text(key, ""), s.found ? " " : "",
                              s.found ? word(c, sizeof(c), "own_find", "No book taught you this one.") : "");
                break;
            }
            word(say, sizeof(say), "known", "You know this");
        } else if (st == PAIR_FAILED) {
            word(name, sizeof(name), "failed", "Not a working");
            const int dud = sb.find_dud(sb.parts[verb].hash, sb.parts[matter].hash);            // (what the house said when it was tried)
            if (dud >= 0) std::snprintf(b, sizeof(b), "%s", sb.duds[dud].text);
            else word(b, sizeof(b), "failed_line", "You have tried this pair. The house does not answer.");
            word(say, sizeof(say), "tried", "Tried");
        } else {
            word(name, sizeof(name), "untried", "Not tried yet");
            std::snprintf(key, sizeof(key), "parts.%s.line", sb.parts[verb].id);
            std::snprintf(c, sizeof(c), "%s", catalog().message_text(key, ""));
            std::snprintf(key, sizeof(key), "parts.%s.line", sb.parts[matter].id);
            std::snprintf(b, sizeof(b), "%s %s", c, catalog().message_text(key, ""));
            word(say, sizeof(say), "compose", "Compose");
        }
    }
    Box m;
    m.bg = WELL; m.bg_a = 1.f; m.border = acc; m.border_w = 2.f; m.radius = 84.f; m.dash = st == PAIR_FOUND ? 0.f : 6.f;
    panel(X + 36.f, PY + 66.f, 168.f, 168.f, m);
    icon(ic, X + 120.f, PY + 150.f, 84.f, acc);
    const int lines = std::max(1, int(width_of(b, 24.f) * 1.06f / TW) + 1);
    float y = PY + 150.f - ((sum[0] ? 34.f : 0.f) + 42.f + 10.f + float(lines) * 24.f * 1.32f) / 2.f;
    if (sum[0]) { label(TX, y, TW, 30.f, sum, 24.f, acc); y += 34.f; }
    label(TX, y, TW, 42.f, name, fitted(name, 32.f, TW, DISPLAY), TEXT_HI, LEFT, DISPLAY);
    text(TX, y + 52.f, TW, b, 24.f, TEXT);
    button(X + W - 36.f - 240.f, PY + 118.f, 240.f, say, st == PAIR_UNTRIED);
    return st == PAIR_UNTRIED;
}

// ---- recipes ----
void draw_recipes() {
    const int rows = g_nrows + (g_unlearned ? 1 : 0);
    const float gap = rows > 7 ? 10.f : 14.f, h = std::min(104.f, (H - gap * float(std::max(0, rows - 1))) / float(std::max(1, rows)));
    const Rgb acc = accent();
    char b[480], c[160], n0[12], n1[12];
    float y = Y;
    for (int k = 0; k < g_nrows; ++k, y += h + gap) {
        const RecipeRow& r = g_rows[k];
        sheet(X, y, W, h, acc, r.ready ? 1.f : 0.38f, 14.f);
        std::snprintf(b, sizeof(b), "recipe.%s", catalog().actions[r.action].id);
        icon(b, X + 44.f, y + h / 2.f, 46.f, acc);
        label(X + 89.f, y + h / 2.f - 32.f, 400.f, 32.f, r.name, fitted(r.name, 22.f, 400.f, DISPLAY), TEXT_HI, LEFT, DISPLAY);
        const char* room = r.room >= 0 ? catalog().rooms[r.room].name : "";
        std::snprintf(b, sizeof(b), "%s%s%s", r.station, r.station[0] && room[0] ? ", " : "", room);
        label(X + 89.f, y + h / 2.f + 2.f, 400.f, 26.f, b, fitted(b, 19.f, 400.f, BODY), TEXT_LOW);
        // what it takes, in a line or two; and with all of that in hand, what else the station waits for
        const RecipeNeed* miss = nullptr;
        float w[8], total = 0.f;
        char said[8][96];
        for (int i = 0; i < r.need_count; ++i) {
            const RecipeNeed& q = r.needs[i];
            if (q.have < q.need && !miss) miss = &q;
            if (q.thing) { std::snprintf(said[i], sizeof(said[i]), "%s", q.name); capital(said[i]); }
            else {
                std::snprintf(n0, sizeof(n0), "%d", q.have); std::snprintf(n1, sizeof(n1), "%d", q.need);
                word(said[i], sizeof(said[i]), "need", "{name} {have} / {need}", { "{name}", q.name, "{have}", n0, "{need}", n1 });
            }
            w[i] = width_of(said[i], 21.f);
            total += w[i] + 22.f;
        }
        constexpr float NX = X + 511.f, NW = 508.f;
        // (the menu's own words for what else the station wants: what the station says is for one who has not learned it)
        char wk[80], wants[160] = "";
        std::snprintf(wk, sizeof(wk), "crafting_menu.waits.%s", catalog().actions[r.action].id);
        if (!r.done && !r.ready && !miss) std::snprintf(wants, sizeof(wants), "%s", catalog().message_text(wk, ""));
        const bool waits = wants[0];
        const bool two = total - 22.f > NW;
        const float wl = waits && !two ? (width_of(wants, 18.f) * 1.06f > NW ? 2.f : 1.f) * 21.f : 0.f;
        float x = NX, ny = y + h / 2.f - (two ? 27.f : 14.f + wl / 2.f);
        for (int i = 0; i < r.need_count; ++i) {
            if (x > NX && x + w[i] > NX + NW) { x = NX; ny += 27.f; }
            label(x, ny, w[i] + 4.f, 28.f, said[i], fitted(said[i], 21.f, NW, BODY), r.needs[i].have < r.needs[i].need && !r.done ? WANT : TEXT);
            x += w[i] + 22.f;
        }
        if (wl > 0.f) text(NX, ny + 28.f, NW, wants, 18.f, TEXT_LOW, 1.15f);
        if (r.done) word(c, sizeof(c), "done", "Made");
        else if (r.ready) word(c, sizeof(c), "ready", "Ready to make");
        else if (miss) {
            char low[96];
            std::snprintf(low, sizeof(low), "%s", miss->name);
            if (!miss->thing) for (char* s = low; *s; ++s) *s = char(std::tolower(static_cast<unsigned char>(*s)));      // (a thing keeps its own capitals)
            word(c, sizeof(c), "needs", "Needs {name}", { "{name}", low });
        } else word(c, sizeof(c), "not_ready", "Not ready yet");
        label(X + W - 26.f - 190.f, y, 190.f, h, c, fitted(c, 21.f, 190.f, BODY), r.done ? TEXT_LOW : r.ready ? acc : WANT, RIGHT, BODY, 1.f, 600);
    }
    if (g_unlearned) {
        sheet(X, y, W, h, DASHED, 1.f, 14.f, 4.f);
        icon("menu.unknown", X + 44.f, y + h / 2.f, 46.f, TEXT_LOW);
        std::snprintf(n0, sizeof(n0), "%d", g_unlearned);
        const char* s = g_unlearned == 1 ? word(b, sizeof(b), g_nrows ? "more_one" : "first_one", "1 more recipe, not yet learned. The house has it somewhere.")
                                         : word(b, sizeof(b), g_nrows ? "more" : "first", "{n} more recipes, not yet learned. The house has them somewhere.", { "{n}", n0 });
        label(X + 89.f, y, W - 120.f, h, s, 23.f, TEXT_LOW);
    }
}

// ---- refine ---- returns whether it may be done now
bool draw_refine(bool desk) {
    const Catalog& cat = catalog();
    const Rgb acc = accent();
    const float cx = X + W / 2.f;
    char b[320], n[12];
    sheet(X, Y, W, H, acc, 0.38f);
    icon("res.teja", cx - 165.f, Y + 220.f, 128.f, acc);
    icon("res.pamor", cx + 165.f, Y + 220.f, 128.f, acc);
    line(cx - 41.f, Y + 220.f, cx + 37.f, Y + 220.f, 2.5f, acc);
    line(cx + 23.f, Y + 208.f, cx + 37.f, Y + 220.f, 2.5f, acc);
    line(cx + 23.f, Y + 232.f, cx + 37.f, Y + 220.f, 2.5f, acc);
    std::snprintf(b, sizeof(b), "%d %s", int(cat.refine_rate), cat.refine_from >= 0 ? cat.ledger.name[cat.refine_from] : "");
    label(cx - 285.f, Y + 294.f, 240.f, 42.f, b, 30.f, TEXT_HI, CENTER, DISPLAY);
    std::snprintf(b, sizeof(b), "1 %s", cat.refine_to >= 0 ? cat.ledger.name[cat.refine_to] : "");
    label(cx + 45.f, Y + 294.f, 240.f, 42.f, b, 30.f, TEXT_HI, CENTER, DISPLAY);
    text(cx - 330.f, Y + 376.f, 660.f, word(b, sizeof(b), "refine_line",
         "Teja folded into the house, as bright iron is folded into a blade. Pamor opens rooms and buys great upgrades."), 25.f, TEXT, 1.36f, CENTER);
    const int has = balance(cat.refine_from), rate = int(cat.refine_rate);
    const bool can = desk && rate > 0 && has >= rate;
    std::snprintf(n, sizeof(n), "%d", can || !desk ? rate : rate - has);
    if (!desk) word(b, sizeof(b), "refine_away", "Not at the desk");
    else if (can) word(b, sizeof(b), "refine_button", "Refine {n} teja", { "{n}", n });
    else word(b, sizeof(b), "refine_short", "{n} more teja needed", { "{n}", n });
    button(cx - 180.f, Y + 486.f, 360.f, b, can);
    label(cx - 330.f, Y + 580.f, 660.f, 28.f, word(b, sizeof(b), "refine_where", "Only at the circulation desk, in the Vestibule."), 21.f, TEXT_LOW, CENTER);
    return can;
}

uint32_t signature(const PlayerState* p, const SpellView& v, int verb, int matter, bool desk) {
    uint32_t h = 2166136261u;
    auto mix = [&](uint32_t x) { h = (h ^ x) * 16777619u; };
    mix(uint32_t(g_tab)); mix(uint32_t(g_row)); mix(g_by_keys ? 1u : 0u); mix(uint32_t(verb + 1)); mix(uint32_t(matter + 1)); mix(desk ? 1u : 0u);
    mix(uint32_t(pair_state(p, verb, matter)));
    const SpellBook& b = catalog().spellbook;
    for (int k = 0; k < b.part_count; ++k) mix(knows(v, k) ? 1u : 0u);
    int key[12];
    for (int k = 0, n = material_keys(key, 12); k < n; ++k) mix(uint32_t(balance(key[k])));
    mix(uint32_t(balance(catalog().refine_from))); mix(uint32_t(balance(catalog().refine_to)));
    if (g_tab == RECIPES) {
        mix(uint32_t(g_unlearned));
        for (int k = 0; k < g_nrows; ++k) {
            const RecipeRow& r = g_rows[k];
            mix(uint32_t(r.action)); mix(uint32_t(r.room + 1)); mix((r.done ? 1u : 0u) | (r.ready ? 2u : 0u) | (r.waits[0] ? 4u : 0u));
            for (int i = 0; i < r.need_count; ++i) { mix(uint32_t(r.needs[i].have)); for (const char* s = r.needs[i].name; *s; ++s) mix(uint32_t(static_cast<unsigned char>(*s))); }
        }
    }
    const Rgb a = accent();
    mix(uint32_t(a.r * 255.f) << 16 | uint32_t(a.g * 255.f) << 8 | uint32_t(a.b * 255.f));
    return h;
}

} // namespace

void menu_crafting(const bliss::InputSystem& in, int body, PlayerState* p, bool up, int* verb, int* matter, bool* close) {
    if (!up || !p) { g_was_up = false; return; }
    const SpellView v = spell_view(p);
    const SpellBook& sb = catalog().spellbook;
    if (!g_was_up) { g_was_up = true; g_row = 0; g_by_keys = false; g_rows_age = 0; }
    if (*verb >= sb.part_count || !knows(v, *verb)) *verb = known_from(v, PART_VERB, -1, 0);
    if (*matter >= sb.part_count || !knows(v, *matter)) *matter = known_from(v, PART_OBJECT, -1, 0);
    static unsigned short a_prev = 0xFFFF, a_next = 0xFFFF;
    if (a_prev == 0xFFFF) { a_prev = game::game_action_id("PagePrev"); a_next = game::game_action_id("PageNext"); }
    auto key = [&](unsigned short a, int nav) {
        if (game::world_nav_active() && game::world_nav_pressed(nav)) return true;
        for (u32 i = 0; i < in.event_count(); ++i) if (a != 0xFFFF && in.events()[i].action == a && in.events()[i].type == bliss::EV_PRESSED) return true;
        return false;
    };
    const int was_tab = g_tab;
    if (key(a_prev, game::NAV_TAB_PREV_V)) g_tab = (g_tab + TABS - 1) % TABS;
    if (key(a_next, game::NAV_TAB_NEXT_V)) g_tab = (g_tab + 1) % TABS;
    bool act = game::world_nav_active() && game::world_nav_pressed(game::NAV_ACCEPT_V);
    if (g_tab == COMPOSE) {
        const int dir = key(0xFFFF, game::NAV_RIGHT_V) ? 1 : key(0xFFFF, game::NAV_LEFT_V) ? -1 : 0;
        if (key(0xFFFF, game::NAV_UP_V)) { g_row = 0; g_by_keys = true; }
        if (key(0xFFFF, game::NAV_DOWN_V)) { g_row = 1; g_by_keys = true; }
        if (dir) { int* const at = g_row ? matter : verb; *at = known_from(v, g_row ? PART_OBJECT : PART_VERB, *at, dir); g_by_keys = true; }
    }
    const bool desk = at_circulation_desk(body);
    if (g_tab == RECIPES && (g_rows_age-- <= 0 || was_tab != g_tab)) {      // (it looks through every thing in the house: a few times a second is enough)
        g_rows_age = 20;
        g_nrows = recipe_rows(p, body, g_rows, int(sizeof(g_rows) / sizeof(g_rows[0])), &g_unlearned);
    }
    bool dirty = menu::frame(CRAFT, signature(p, v, *verb, *matter, desk));
    if (const int hit = clicked()) {
        dirty = true;
        if (hit == HIT_CLOSE) *close = true;
        else if (hit >= HIT_TAB && hit < HIT_TAB + TABS) { g_tab = hit - HIT_TAB; g_rows_age = 0; }
        else if (hit == HIT_DO) act = true;
        else if (hit >= HIT_PART && hit < HIT_PART + sb.part_count) {
            const int k = hit - HIT_PART;
            const bool is_verb = sb.parts[k].kind == PART_VERB;
            (is_verb ? *verb : *matter) = k;
            g_row = is_verb ? 0 : 1; g_by_keys = false;
            sfx_event("ui.click");
        }
        if (g_tab == RECIPES && g_tab != was_tab) g_nrows = recipe_rows(p, body, g_rows, int(sizeof(g_rows) / sizeof(g_rows[0])), &g_unlearned);
    }
    if (g_tab != was_tab) sfx_event("ui.click");
    const Catalog& cat = catalog();
    if (act && g_tab == COMPOSE && pair_state(p, *verb, *matter) == PAIR_UNTRIED)
        game::world_cmd_game(OP_COMPOSE, body, int(sb.parts[*verb].hash), int(sb.parts[*matter].hash), 0, 0);
    if (act && g_tab == REFINE && desk && cat.refine_rate > 0 && balance(cat.refine_from) >= int(cat.refine_rate)) {
        game::world_cmd_game(OP_REFINE, body, 1, 0, 0, 0);
        char rate[12];
        std::snprintf(rate, sizeof(rate), "%d", int(cat.refine_rate));
        teach(TEACH_first_pamor, { "{rate}", rate });
    }
    if (!dirty || !menu::open()) return;
    char title[48], cw[24];
    menu::begin(word(title, sizeof(title), "title", "Crafting"), word(cw, sizeof(cw), "close", "Close"), pad() ? "B" : "Y");
    draw_tabs();
    draw_materials();
    if (g_tab == COMPOSE) draw_compose(p, v, *verb, *matter);
    else if (g_tab == RECIPES) draw_recipes();
    else draw_refine(desk);
    menu::end();
}

} // namespace mm
