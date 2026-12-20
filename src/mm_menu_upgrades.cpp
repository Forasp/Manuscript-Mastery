// THE UPGRADES MENU (U): every working's steps as a tree, five branches of them (docs/ui/menus.md). A working stands at
// the foot of its own line and its steps climb from it, the last a diamond; the side panel says what the chosen step does,
// what it changes, and what it costs. Buying is the game's own command (OP_UPGRADE), as it was.
//
// NOTHING NAMES WHAT IS NOT FOUND: a working this body does not know is a question mark, its steps too, and no string of
// its own is given to any node. The words are writing's (panel-texts upgrade_tree, upgrades.<id>.effect and .card).
#include "mm_menu_frame.h"
#include "mm_view.h"
#include "logic/knowledge.h"

#include "../bliss/engine/input/input.h"
#include "../bliss/game/game_actions.h"
#include "../bliss/game/world_api.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace mm {
using namespace menu;

namespace {

struct Branch { const char* id; const char* icon; const char* spells[5]; };
// (tools/check_upgrade_cards.py reads this table: every spell with upgrades stands on one branch)
const Branch BRANCHES[] = {
    { "light", "part.light", { "kindle", "gleam", "unveil", "douse" } },
    { "order", "part.seek", { "sift", "gather", "beckon", "recall", "mark" } },
    { "carrying", "part.lift", { "hoist", "satchel", "levitate" } },
    { "keeping", "part.guard", { "mend", "settle", "ward", "fasten", "quell" } },
    { "novel", "spell.novel", { "novel-fetch", "novel-nose" } },
};
constexpr int NBRANCH = int(sizeof(BRANCHES) / sizeof(BRANCHES[0])), COLS = 5, STEPS = SpellDef::UPGRADE_CAP;
// NOVEL'S TRICKS are steps of Novel's own that teach a working of their own: each is the foot of a line here, bought there
constexpr int NOVEL = 4;

enum State { TAKEN, READY, SHORT, LOCKED, UNKNOWN };
struct Col {
    int spell = -1;                               // -1: no such column
    bool found = false;                           // its name may be said
    int buy_spell = -1, buy = -1;                 // (Novel) the upgrade that teaches it, when it is not yet bought
    int n = 0;
    State st[STEPS] = {};
};
struct Tree { Col col[COLS]; int cols = 0, taken = 0, total = 0; bool named = true; };

int g_branch = 0, g_col = 0, g_step = -1;         // the chosen step, -1 the working itself
bool g_was_up = false;
constexpr int HIT_TAB = HIT_FIRST, HIT_TAKE = HIT_FIRST + 8, HIT_NODE = HIT_FIRST + 16;   // + col * 16 + step + 1

const Ledger* purse() { const LibraryState* lib = library(); return lib ? reinterpret_cast<const Ledger*>(lib->ledger) : nullptr; }
State state_of_step(const SpellDef& s, const SpellView& v, int k) {
    switch (spells_can_upgrade(s, v, k)) {
    case UP_OWNED: return TAKEN;
    case UP_OK: return purse() && ledger_can_afford(*purse(), s.upgrades[k].cost) ? READY : SHORT;
    case UP_NEEDS: return LOCKED;
    default: return UNKNOWN;
    }
}
Tree tree_of(int b, const SpellView& v) {
    const SpellBook& sb = catalog().spellbook;
    Tree t;
    const int nv = sb.find_spell("novel");
    const bool novel = nv >= 0 && spells_knows(v, sb.spells[nv].hash);
    t.named = b != NOVEL || novel;
    for (int c = 0; c < COLS; ++c) {
        const int si = BRANCHES[b].spells[c] ? sb.find_spell(BRANCHES[b].spells[c]) : -1;
        if (si < 0) continue;
        const SpellDef& s = sb.spells[si];
        Col& k = t.col[t.cols++];
        k.spell = si;
        k.n = s.upgrade_count;
        k.found = spells_knows(v, s.hash);
        if (b == NOVEL && novel)
            for (int u = 0; u < sb.spells[nv].upgrade_count; ++u)
                if (sb.spells[nv].upgrades[u].teaches == s.hash) {
                    ++t.total;
                    if (state_of_step(sb.spells[nv], v, u) == TAKEN) ++t.taken;
                    else { k.found = true; k.buy_spell = nv; k.buy = u; }
                }
        if (b == NOVEL && !novel) ++t.total;
        for (int u = 0; u < k.n; ++u) {
            k.st[u] = k.buy >= 0 ? LOCKED : state_of_step(s, v, u);
            ++t.total;
            if (k.st[u] == TAKEN) ++t.taken;
        }
    }
    return t;
}

void amounts(const Amounts& c, char* out, size_t cap) {
    size_t o = 0;
    out[0] = 0;
    for (int k = 0; k < c.n && o + 40 < cap; ++k) {
        const char* nm = catalog().ledger.name[c.key[k]];
        o += size_t(std::snprintf(out + o, cap - o, "%s%d ", k ? " + " : "", int(c.amount[k])));
        for (const char* p = nm; *p && o + 1 < cap; ++p) out[o++] = *p == '_' ? ' ' : *p;
        out[o] = 0;
    }
    if (!c.n) std::snprintf(out, cap, "%s", "free");
}
const char* word(char* out, size_t cap, const char* key, const char* fall, std::initializer_list<const char*> kv = {}) {
    char k[64];
    std::snprintf(k, sizeof(k), "upgrade_tree.%s", key);
    return text_of(out, cap, k, fall, kv);
}
// an upgrade's card, "symbol | label | now | with this"
struct Card { char part[4][64] = {}; };
Card card_of(const SpellUpgrade& u) {
    Card c;
    char key[64];
    std::snprintf(key, sizeof(key), "upgrades.%s.card", u.id);
    const char* t = catalog().message_text(key, "");
    for (int k = 0; k < 4 && *t; ++k) {
        size_t o = 0;
        while (*t && !(t[0] == ' ' && t[1] == '|')) { if (o + 1 < sizeof(c.part[k])) c.part[k][o++] = *t; ++t; }
        c.part[k][o] = 0;
        if (*t) t += 2;
        while (*t == ' ') ++t;
    }
    if (!c.part[0][0]) std::snprintf(c.part[0], sizeof(c.part[0]), "star");
    if (!c.part[1][0]) std::snprintf(c.part[1], sizeof(c.part[1]), "%s", u.name);
    return c;
}
const char* icon_of(const SpellDef& s) {
    static char buf[48];
    if (s.effect == SE_SATCHEL) return "menu.satchel";
    std::snprintf(buf, sizeof(buf), "spell.%s", s.id);
    return buf;
}

// WHERE THE TREE STANDS, in the 1920x1080 design: its box is at (56, 204)
struct Spot { float x, y, size; bool left; };
constexpr float OX = 56.f, OY = 204.f, ROOT_Y = OY + 600.f;
float root_x(const Tree& t, int c) {
    const float gap = t.cols >= 5 ? 232.f : t.cols == 4 ? 296.f : t.cols == 3 ? 400.f : 480.f;
    return OX + 600.f + (float(c) - float(t.cols - 1) / 2.f) * gap;
}
Spot spot(const Tree& t, int c, int j) {
    const float off = float(c) - float(t.cols - 1) / 2.f, rx = root_x(t, c);
    const int n = t.col[c].n;
    if (j == n - 1) return { rx + off * 22.f, OY + 82.f, 74.f, false };
    if (n > 4) { const bool left = j % 2 == 0; return { rx + (left ? -58.f : 58.f), ROOT_Y - 92.f - float(j) * 48.f, 62.f, left }; }
    return { rx + off * 5.f * float(j + 1) + (j % 2 ? 20.f : -20.f), n == 3 ? ROOT_Y - 130.f - float(j) * 125.f : ROOT_Y - 118.f - float(j) * 112.f, 62.f, false };
}

void choose_first(const Tree& t) {                // the first step that can be taken; else the branch's first step
    g_col = 0; g_step = t.cols && t.col[0].n ? 0 : -1;
    for (int c = 0; c < t.cols; ++c) {
        const Col& k = t.col[c];
        if (k.buy >= 0) { if (purse() && ledger_can_afford(*purse(), catalog().spellbook.spells[k.buy_spell].upgrades[k.buy].cost)) { g_col = c; g_step = -1; return; } continue; }
        for (int u = 0; u < k.n; ++u) if (k.st[u] == READY) { g_col = c; g_step = u; return; }
    }
}

// the steps' own heights are the same from line to line but for the satchel's eight: across, the nearest in height
void step_across(const Tree& t, int dir) {
    const int c = g_col + dir;
    if (c < 0 || c >= t.cols) return;
    const float y = g_step < 0 ? ROOT_Y : spot(t, g_col, g_step).y;
    int best = -1;
    float d = std::fabs(ROOT_Y - y);
    for (int j = 0; j < t.col[c].n; ++j) if (std::fabs(spot(t, c, j).y - y) < d) { d = std::fabs(spot(t, c, j).y - y); best = j; }
    g_col = c; g_step = best;
}

void ring(float cx, float cy, float size, float radius, float turn) {     // the chosen node's: a gap, then white
    Box b;
    b.bg = GAP; b.bg_a = 1.f; b.border = TEXT_HI; b.border_w = 2.f; b.radius = radius; b.turn = turn;
    panel(cx - size / 2.f - 6.f, cy - size / 2.f - 6.f, size + 12.f, size + 12.f, b);
}
void glow(float cx, float cy, float size) {
    Box b;
    b.image = "menu_glow"; b.tint = accent(); b.tint_a = 0.34f;
    const float s = size / 0.62f;
    panel(cx - s / 2.f, cy - s / 2.f, s, s, b);
}
void medal(float cx, float cy, float size, const char* ic, float ic_size, Rgb fg, bool found, int hit) {
    Box b;
    b.bg = WELL; b.bg_a = 1.f; b.radius = size / 2.f; b.hit = hit;
    b.border = found ? accent() : hex(0x7A7262); b.border_w = 2.f; b.dash = found ? 0.f : 5.f;
    panel(cx - size / 2.f, cy - size / 2.f, size, size, b);
    Box in;
    if (found) { in.border = accent(); in.border_a = 0.38f; in.border_w = 1.f; in.radius = size / 2.f - 6.f; panel(cx - size / 2.f + 6.f, cy - size / 2.f + 6.f, size - 12.f, size - 12.f, in); }
    icon(ic, cx, cy, ic_size, fg);
}

void draw_tabs(const SpellView& v) {
    float x = 56.f;
    for (int b = 0; b < NBRANCH; ++b) {
        const Tree t = tree_of(b, v);
        char key[40], nm[48], count[24];
        std::snprintf(key, sizeof(key), "branches.%s", BRANCHES[b].id);
        if (t.named) word(nm, sizeof(nm), key, BRANCHES[b].id);
        else word(nm, sizeof(nm), "unknown", "Not yet found");
        std::snprintf(count, sizeof(count), "%d / %d", t.taken, t.total);
        const bool on = b == g_branch, over = hovered() == HIT_TAB + b;
        const float nw = width_of(nm, 21.f, DISPLAY, 0.05f), cw = width_of(count, 20.f), w = 20.f + 26.f + 12.f + nw + 12.f + cw + 24.f;
        Box p;
        p.bg = on ? accent() : PANEL; p.bg_a = on ? 1.f : 0.86f; p.border = accent(); p.border_a = on || over ? 1.f : 0.38f; p.border_w = 1.f;
        p.radius = 30.f; p.hit = HIT_TAB + b;
        panel(x, 124.f, w, 60.f, p);
        const Rgb fg = on ? INK : TEXT_MID;
        icon(t.named ? BRANCHES[b].icon : "menu.unknown", x + 33.f, 154.f, 26.f, fg);
        label(x + 58.f, 124.f, nw, 60.f, nm, 21.f, fg, LEFT, DISPLAY, 1.f, 500, 0.05f);
        label(x + 70.f + nw, 124.f, cw, 60.f, count, 20.f, fg, LEFT, BODY, on ? 1.f : 0.85f, on ? 600 : 500);
        x += w + 12.f;
    }
}

void draw_tree(const Tree& t) {
    const SpellBook& sb = catalog().spellbook;
    const Rgb acc = accent();
    char b[96];
    // the lines first, under everything
    auto link = [&](float x0, float y0, float x1, float y1, bool on) { line(x0, y0, x1, y1, on ? 4.f : 2.f, on ? acc : EDGE); };
    const float cx = OX + 600.f, bar = OY + 706.f;
    link(cx, OY + 788.f, cx, bar, true);
    for (int pass = 0; pass < 2; ++pass)                 // (the lit ones over the dim)
        for (int c = 0; c < t.cols; ++c) {
            const bool lit = t.col[c].found && t.col[c].buy < 0;
            if (lit != (pass == 1)) continue;
            link(cx, bar, root_x(t, c), bar, lit);
            link(root_x(t, c), bar, root_x(t, c), ROOT_Y, lit);
        }
    for (int c = 0; c < t.cols; ++c) {
        float px = root_x(t, c), py = ROOT_Y;
        for (int j = 0; j < t.col[c].n; ++j) { const Spot s = spot(t, c, j); link(px, py, s.x, s.y, t.col[c].st[j] == TAKEN); px = s.x; py = s.y; }
    }
    medal(cx, OY + 788.f, 92.f, t.named ? BRANCHES[g_branch].icon : "menu.unknown", 44.f, acc, true, 0);
    for (int c = 0; c < t.cols; ++c) {
        const Col& k = t.col[c];
        const SpellDef& s = sb.spells[k.spell];
        const float rx = root_x(t, c);
        const int hit = HIT_NODE + c * 16;
        const bool can = k.buy >= 0 && purse() && ledger_can_afford(*purse(), sb.spells[k.buy_spell].upgrades[k.buy].cost);
        if (g_col == c && g_step < 0) ring(rx, ROOT_Y, 88.f, 50.f, 0.f);
        else if (can) glow(rx, ROOT_Y, 88.f);
        medal(rx, ROOT_Y, 88.f, k.found ? icon_of(s) : "menu.unknown", 44.f, k.found ? acc : hex(0xA79F8E), k.found, hit);
        char price[24] = "";
        if (k.buy >= 0) std::snprintf(price, sizeof(price), "%d", int(sb.spells[k.buy_spell].upgrades[k.buy].cost.amount[0]));
        const char* nm = !k.found ? word(b, sizeof(b), "unknown", "Not yet found") : k.buy >= 0 ? word(b, sizeof(b), "new_trick", "New: {n} teja", { "{n}", price }) : s.name;
        const float nw = width_of(nm, 19.f, DISPLAY, 0.03f) + 20.f;
        Box plate;
        plate.bg = hex(0x110F0F); plate.bg_a = 1.f; plate.radius = 4.f;
        panel(rx - nw / 2.f, ROOT_Y + 50.f, nw, 28.f, plate);
        label(rx - 120.f, ROOT_Y + 50.f, 240.f, 28.f, nm, 19.f, k.found ? TEXT_HI : TEXT_DIM, CENTER, DISPLAY, 1.f, 500, 0.03f);
        for (int j = 0; j < k.n; ++j) {
            const Spot at = spot(t, c, j);
            const bool top = j == k.n - 1, un = !k.found, sel = g_col == c && g_step == j, over = hovered() == hit + j + 1;
            const State st = un ? UNKNOWN : k.st[j];
            const Card card = un ? Card{} : card_of(s.upgrades[j]);
            const float rad = top ? 14.f : at.size / 2.f, turn = top ? 45.f : 0.f;
            if (sel) ring(at.x, at.y, at.size, top ? 18.f : at.size / 2.f + 6.f, turn);
            else if (st == READY) glow(at.x, at.y, top ? at.size * 1.25f : at.size);
            Box n;
            n.bg = st == TAKEN ? acc : st == READY ? hex(0x2A2219) : st == SHORT ? WELL : hex(0x121012); n.bg_a = 1.f;
            n.border = st == TAKEN || st == READY ? acc : over ? TEXT_LOW : st == SHORT ? hex(0x8D7C56) : EDGE; n.border_w = 2.f;
            n.radius = rad; n.turn = turn; n.hit = hit + j + 1;
            panel(at.x - at.size / 2.f, at.y - at.size / 2.f, at.size, at.size, n);
            char ic[32];
            std::snprintf(ic, sizeof(ic), "menu.%s", un ? "unknown" : card.part[0]);
            icon(ic, at.x, at.y, 30.f, st == TAKEN ? INK : st == READY ? TEXT_HI : st == SHORT ? TEXT_MID : hex(0xA79F8E));
            if (un) continue;
            // its words beside it: what it gives, and its price until it is taken
            const float lw = top ? (t.cols > 3 ? 132.f : 170.f) : 120.f, lx = top ? at.x + 62.f : at.left ? at.x - 161.f : at.x + 41.f;
            const float y0 = top ? at.y - 24.f : at.y - 21.f;
            const Rgb tc = st == LOCKED ? TEXT_DIM : TEXT_HI;
            const float h = text(lx, y0, lw, top ? s.upgrades[j].name : card.part[1], 19.f, tc, 1.15f, at.left ? RIGHT : LEFT, BODY, 600);
            if (st != TAKEN) { amounts(s.upgrades[j].cost, b, sizeof(b)); text(lx, y0 + h, lw, b, 18.f, st == READY ? acc : TEXT_DIM, 1.15f, at.left ? RIGHT : LEFT); }
        }
    }
}

// THE CHOSEN ONE, in the side panel. Returns whether Enter would take it
bool draw_chosen(const Tree& t, const SpellView& v) {
    const SpellBook& sb = catalog().spellbook;
    const Col& k = t.col[g_col];
    const SpellDef& s = sb.spells[k.spell];
    const Rgb acc = accent();
    constexpr float X = 1396.f, Y = 204.f, PW = 468.f, IX = X + 36.f, IW = PW - 72.f;
    char b[480], c1[96], c2[96];
    Box p;
    p.bg_a = 0.9f; p.border = acc; p.border_a = 0.38f; p.border_w = 1.f; p.radius = 18.f;
    panel(X, Y, PW, 820.f, p);
    const bool root = g_step < 0, offer = root && k.buy >= 0;
    const SpellDef& of = offer ? sb.spells[k.buy_spell] : s;
    const SpellUpgrade* u = offer ? &of.upgrades[k.buy] : root ? nullptr : &s.upgrades[g_step];
    const State st = !k.found ? UNKNOWN : u ? state_of_step(of, v, offer ? k.buy : g_step) : TAKEN;
    const State shown = k.found && !root && k.buy >= 0 ? LOCKED : st;
    const Card card = k.found && u && !offer ? card_of(*u) : Card{};
    char ic[48];
    if (!k.found) std::snprintf(ic, sizeof(ic), "menu.unknown");
    else if (root) std::snprintf(ic, sizeof(ic), "%s", icon_of(s));
    else std::snprintf(ic, sizeof(ic), "menu.%s", card.part[0]);
    medal(IX + 48.f, Y + 84.f, 96.f, ic, 48.f, acc, true, 0);
    // over the name: the branch, or which step of what
    char over[96], key[64];
    if (!k.found || root) {
        std::snprintf(key, sizeof(key), "branches.%s", BRANCHES[g_branch].id);
        if (t.named) word(over, sizeof(over), key, ""); else over[0] = 0;
    } else {
        std::snprintf(c1, sizeof(c1), "%d", g_step + 1); std::snprintf(c2, sizeof(c2), "%d", k.n);
        word(over, sizeof(over), "step", "{name}, step {n} of {of}", { "{name}", s.name, "{n}", c1, "{of}", c2 });
    }
    const char* name = !k.found ? word(b, sizeof(b), "unknown", "Not yet found") : root ? s.name : u->name;
    const float nh = text(IX + 116.f, Y + 73.f, IW - 116.f, name, 28.f, TEXT_HI, 1.2f, LEFT, DISPLAY);
    label(IX + 116.f, Y + 46.f, IW - 116.f, 26.f, over, 20.f, acc);
    float y = Y + (nh > 70.f ? 73.f + nh + 26.f : 158.f);
    const char* says;
    char sk[80];
    if (!k.found) says = !root ? word(b, sizeof(b), "unknown_step", "This belongs to something you have not found yet.")
                       : s.verb >= 0 ? word(b, sizeof(b), "unknown_root", "A working you have not found yet. Its name and its branch appear once you compose it.")
                                     : word(b, sizeof(b), "unknown_ability", "Something you have not found yet. Its name and its branch appear once you find it.");
    else { std::snprintf(sk, sizeof(sk), root ? "spells.%s.line" : "upgrades.%s.effect", root ? s.id : u->id); says = catalog().message_text(sk, root ? "" : u->name); }
    // (a number keeps its unit: "50 ft" is never broken over two lines)
    char kept[480];
    size_t at = 0;
    for (const char* c = says; *c && at + 3 < sizeof(kept); ++c)
        if (c > says && c[0] == ' ' && c[-1] >= '0' && c[-1] <= '9' && c[1] == 'f' && c[2] == 't') { kept[at++] = '\xC2'; kept[at++] = '\xA0'; }
        else kept[at++] = *c;
    kept[at] = 0;
    y += text(IX, y, IW, kept, 25.f, TEXT);
    if (card.part[2][0]) {                                // now, against with this
        y += 26.f;
        // ("now" is true of the next step only: one taken, or still locked, says "before". A long cost, "2 teja + 1 lamp oil",
        //  takes width from the other half)
        const bool next = shown == READY || shown == SHORT;
        const float need0 = width_of(card.part[2], 21.f, DISPLAY) + 40.f, need1 = std::max(width_of(card.part[3], 21.f, DISPLAY) + 40.f, 116.f);
        const float left = std::max(IW / 2.f, std::min(need0, IW - need1));
        Box o;
        o.border = acc; o.border_a = 0.38f; o.border_w = 1.f; o.radius = 12.f; o.bg = acc;
        Box half;
        half.bg = acc; half.bg_a = 0.18f; half.radius = 11.f;
        panel(IX + left, y + 1.f, IW - left - 1.f, 78.f, half);
        panel(IX, y, IW, 80.f, o);
        auto half_of = [&](float x, float w, const char* head, const char* value, Rgb hc, Rgb vc) {
            const float room = w - 36.f, vw = width_of(value, 21.f, DISPLAY);
            label(x + 18.f, y + 14.f, room, 24.f, head, 18.f, hc);
            label(x + 18.f, y + 38.f, room, 28.f, value, vw > room ? 21.f * room / vw : 21.f, vc, LEFT, DISPLAY);
        };
        half_of(IX, left, next ? word(b, sizeof(b), "now", "Now") : word(b, sizeof(b), "before", "Before"), card.part[2], TEXT_LOW, TEXT_MID);
        half_of(IX + left, IW - left, word(b, sizeof(b), "with_this", "With this"), card.part[3], TEXT_MID, TEXT_HI);
        y += 80.f;
    }
    auto fact = [&](const char* head, const char* body) {
        if (!*body) return;
        y += 18.f;
        label(IX, y, IW, 24.f, head, 18.f, acc);
        y += 24.f;
        y += text(IX, y, IW, body, 22.f, TEXT_MID, 1.3f);
    };
    if (k.found && root) {
        std::snprintf(sk, sizeof(sk), "spells.%s.handles", s.id);
        fact(word(c1, sizeof(c1), "good_for", "Good for"), catalog().message_text(sk, ""));
        if (s.verb >= 0 && s.object >= 0) {
            std::snprintf(b, sizeof(b), "%s + %s", sb.parts[s.verb].name, sb.parts[s.object].name);
            fact(word(c1, sizeof(c1), "made_of", "Made of"), b);
            amounts(spells_params(s, v).cost, b, sizeof(b));
            fact(word(c1, sizeof(c1), "cast_cost", "Each cast costs"), b);
        }
    } else if (k.found) {
        std::snprintf(sk, sizeof(sk), "spells.%s.line", s.id);
        fact(word(c1, sizeof(c1), "about", "About {name}", { "{name}", s.name }), catalog().message_text(sk, ""));
        if (g_step + 1 < k.n) {
            amounts(s.upgrades[g_step + 1].cost, c2, sizeof(c2));
            word(b, sizeof(b), "next_line", "{name}: {cost}", { "{name}", s.upgrades[g_step + 1].name, "{cost}", c2 });
            fact(word(c1, sizeof(c1), "next", "Next on this branch"), b);
        }
    }
    // the price, and the button that says why when it cannot be taken
    const float by = Y + 820.f - 28.f - 24.f - 14.f - 64.f;
    char say[96];
    bool can = false;
    if (shown == UNKNOWN) word(say, sizeof(say), "unknown_button", "Unknown");
    else if (!u) word(say, sizeof(say), "known", "Already yours");
    else if (shown == TAKEN) word(say, sizeof(say), "taken", "Taken");
    else {
        const int cur = u->cost.n ? u->cost.key[0] : 0, has = purse() ? int(ledger_get(*purse(), cur)) : 0;
        amounts(u->cost, c1, sizeof(c1));
        label(IX, by - 42.f, IW, 28.f, word(b, sizeof(b), "costs", "Costs {cost}", { "{cost}", c1 }), 22.f, TEXT_MID);
        std::snprintf(c1, sizeof(c1), "%d", has);
        label(IX, by - 42.f, IW, 28.f, word(b, sizeof(b), "have", "You have {n}", { "{n}", c1 }), 20.f, TEXT_LOW, RIGHT);
        if (shown == READY) { can = true; word(say, sizeof(say), "take", "Take it"); }
        else if (shown == SHORT) {
            std::snprintf(c1, sizeof(c1), "%d", int(u->cost.amount[0]) - has);
            word(say, sizeof(say), "more", "{n} more {cur} needed", { "{n}", c1, "{cur}", catalog().ledger.name[cur] });
        } else word(say, sizeof(say), "needs", "Needs {name} first", { "{name}", g_step > 0 ? s.upgrades[g_step - 1].name : s.name });
    }
    Box bt;
    bt.bg = acc; bt.bg_a = can ? (hovered() == HIT_TAKE ? 0.88f : 1.f) : 0.f; bt.border = acc; bt.border_a = can ? 1.f : 0.38f; bt.border_w = 1.f; bt.radius = 32.f; bt.hit = HIT_TAKE;
    panel(IX, by, IW, 64.f, bt);
    const float sw = width_of(say, 21.f, DISPLAY, 0.04f);
    label(IX, by, IW, 64.f, say, sw > IW - 40.f ? 21.f * (IW - 40.f) / sw : 21.f, can ? INK : hex(0xD9D1BE), CENTER, DISPLAY, 1.f, 500, 0.04f);
    label(IX, by + 78.f, IW, 24.f, pad() ? word(b, sizeof(b), "keys_pad", "D-pad moves, A takes, LT and RT change branch")
                                        : word(b, sizeof(b), "keys", "Arrows move, Enter takes, Z and X change branch"), 18.f, TEXT_LOW, CENTER);
    return can;
}

void draw_purse() {
    // (left of the close button, whose width is the frame's)
    char b[24];
    const float close_w = 48.f + width_of("Close", 20.f) + width_of("U", 16.f, DISPLAY);
    float x = 1864.f - close_w - 14.f;
    for (int k = 1; k >= 0; --k) {
        const char* nm = k ? "pamor" : "teja";
        const int key = ledger_key(catalog().ledger, nm);
        std::snprintf(b, sizeof(b), "%d", key >= 0 ? int(ledger_balance(key)) : 0);
        const float cw = width_of(b, 24.f, DISPLAY), nw = width_of(nm, 20.f), w = 22.f + 24.f + 10.f + cw + 10.f + nw + 22.f;
        x -= w;
        Box p;
        p.bg_a = 0.86f; p.border = accent(); p.border_a = 0.38f; p.border_w = 1.f; p.radius = 24.f;
        panel(x, 42.f, w, 48.f, p);
        icon(k ? "res.pamor" : "res.teja", x + 34.f, 66.f, 24.f, accent());
        label(x + 56.f, 42.f, cw, 48.f, b, 24.f, TEXT_HI, LEFT, DISPLAY);
        label(x + 66.f + cw, 42.f, nw, 48.f, nm, 20.f, hex(0xD9D1BE));
        x -= 14.f;
    }
}

uint32_t signature(const SpellView& v) {
    uint32_t h = 2166136261u;
    auto mix = [&](uint32_t x) { h = (h ^ x) * 16777619u; };
    mix(uint32_t(g_branch)); mix(uint32_t(g_col)); mix(uint32_t(g_step + 1));
    for (int k = 0; k < v.spells_cap; ++k) mix(uint32_t(v.spells[k]));
    for (int k = 0; k < v.upgrades_cap; ++k) mix(uint32_t(v.upgrades[k]));
    if (const Ledger* l = purse()) { mix(uint32_t(l->v[0])); mix(uint32_t(l->v[1])); }
    const Rgb a = accent();
    mix(uint32_t(a.r * 255.f) << 16 | uint32_t(a.g * 255.f) << 8 | uint32_t(a.b * 255.f));
    return h;
}

} // namespace

void menu_upgrades(const bliss::InputSystem& in, int body, PlayerState* p, bool up, bool* close) {
    if (!up || !p) { g_was_up = false; return; }
    const SpellView v = spell_view(p);
    Tree t = tree_of(g_branch, v);
    if (!g_was_up) { g_was_up = true; choose_first(t); }
    static unsigned short a_prev = 0xFFFF, a_next = 0xFFFF;
    if (a_prev == 0xFFFF) { a_prev = game::game_action_id("PagePrev"); a_next = game::game_action_id("PageNext"); }      // (the keys that turn a book's pages)
    auto key = [&](unsigned short a, int verb) {
        if (game::world_nav_active() && game::world_nav_pressed(verb)) return true;
        for (u32 i = 0; i < in.event_count(); ++i) if (a != 0xFFFF && in.events()[i].action == a && in.events()[i].type == bliss::EV_PRESSED) return true;
        return false;
    };
    const int was_branch = g_branch;
    if (key(a_prev, game::NAV_TAB_PREV_V)) g_branch = (g_branch + NBRANCH - 1) % NBRANCH;
    if (key(a_next, game::NAV_TAB_NEXT_V)) g_branch = (g_branch + 1) % NBRANCH;
    bool take = game::world_nav_active() && game::world_nav_pressed(game::NAV_ACCEPT_V);
    // (the frame's press is this frame's: read once it has been run, below; a press on a node chooses it)
    auto go = [&](int b) { g_branch = b; t = tree_of(b, v); choose_first(t); };
    if (g_branch != was_branch) { go(g_branch); sfx_event("ui.click"); }
    if (key(0xFFFF, game::NAV_UP_V) && g_step + 1 < t.col[g_col].n) ++g_step;
    if (key(0xFFFF, game::NAV_DOWN_V) && g_step >= 0) --g_step;
    if (key(0xFFFF, game::NAV_LEFT_V)) step_across(t, -1);
    if (key(0xFFFF, game::NAV_RIGHT_V)) step_across(t, 1);
    bool dirty = menu::frame(UPGRADES, signature(v));
    if (const int hit = clicked()) {
        dirty = true;
        if (hit == HIT_CLOSE) *close = true;
        else if (hit >= HIT_TAB && hit < HIT_TAB + NBRANCH) { if (hit - HIT_TAB != g_branch) { go(hit - HIT_TAB); sfx_event("ui.click"); } }
        else if (hit == HIT_TAKE) take = true;
        else if (hit >= HIT_NODE) { const int c = (hit - HIT_NODE) / 16, j = (hit - HIT_NODE) % 16 - 1; if (c < t.cols && j < t.col[c].n) { g_col = c; g_step = j; sfx_event("ui.click"); } }
    }
    if (take) {
        const Col& k = t.col[g_col];
        const SpellBook& sb = catalog().spellbook;
        const int si = g_step < 0 ? k.buy_spell : k.spell, u = g_step < 0 ? k.buy : g_step;
        if (k.found && si >= 0 && u >= 0 && !(g_step >= 0 && k.buy >= 0) && state_of_step(sb.spells[si], v, u) == READY)
            game::world_cmd_game(OP_UPGRADE, body, int(sb.spells[si].hash), u, 0, 0);
    }
    if (!dirty || !menu::open()) return;
    char title[48], cw[24];
    menu::begin(word(title, sizeof(title), "title", "Upgrades"), word(cw, sizeof(cw), "close", "Close"), pad() ? "B" : "U");
    draw_purse();
    draw_tabs(v);
    draw_tree(t);
    draw_chosen(t, v);
    menu::end();
}

} // namespace mm
