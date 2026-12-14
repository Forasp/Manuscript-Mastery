#include "conditions.h"

#include "json.h"
#include "keepers_order.h"
#include "calendar.h"
#include "ledger.h"
#include "knowledge.h"

#include <cstdio>
#include <cstring>

namespace mm {

static uint32_t name_slot_hash(const char* s) {          // FNV-1a over at most LEN-1 bytes (what strncmp compares)
    uint32_t h = 2166136261u;
    for (int i = 0; i < NameTable::LEN - 1 && s[i]; ++i) { h ^= uint8_t(s[i]); h *= 16777619u; }
    return h;
}

int NameTable::intern(const char* s) {
    if (!s || !*s) return -1;
    const int f = find(s);
    if (f >= 0) return f;
    if (count >= CAP) return -1;
    if (std::snprintf(names[count], LEN, "%s", s) >= LEN) ++truncated;
    uint32_t i = name_slot_hash(names[count]) & (SLOTS - 1);   // the STORED (truncated) name
    while (slot[i]) i = (i + 1) & (SLOTS - 1);
    slot[i] = int32_t(count + 1);
    return count++;
}

int NameTable::find(const char* s) const {
    if (!s) return -1;
    for (uint32_t i = name_slot_hash(s) & (SLOTS - 1);; i = (i + 1) & (SLOTS - 1)) {
        const int k = slot[i] - 1;
        if (k < 0) return -1;
        if (!std::strncmp(names[k], s, LEN - 1)) return k;
    }
}

void NameTable::clear() {
    count = 0;
    truncated = 0;
    std::memset(slot, 0, sizeof(slot));
}

namespace {

int new_node(CondPool& p, CondOp op, int32_t a = 0, int32_t b = 0) {
    if (p.node_count >= CondPool::NODE_CAP) return -1;
    p.nodes[p.node_count] = CondNode{ op, a, b, -1, 0 };
    return p.node_count++;
}

int compile(CondPool& pool, NameTable& names, const LedgerNames& ledger, const JDoc& doc,
            const JVal* v, char* err, int depth) {
    auto fail = [&](const char* why, const char* what) {
        if (!err[0]) std::snprintf(err, 128, "%s%s%s", why, what ? ": " : "", what ? what : "");
        return -1;
    };
    if (depth > 32) return fail("condition nested too deep", nullptr);
    if (!v || v->type == J_NULL) return new_node(pool, C_TRUE);
    if (v->type == J_BOOL) return new_node(pool, v->b ? C_TRUE : C_FALSE);
    if (v->type != J_OBJ) return fail("a condition is an object", nullptr);

    // ---- combinators ----
    const JVal* list = nullptr;
    CondOp comb = C_TRUE;
    int32_t at_least = 0;
    if ((list = doc.get(v, "all"))) comb = C_ALL;
    else if ((list = doc.get(v, "any"))) comb = C_ANY;
    else if ((list = doc.get(v, "of")) && doc.get(v, "count")) { comb = C_COUNT; at_least = int32_t(doc.num(v, "count")); }
    if (comb != C_TRUE) {
        if (list->type != J_ARR) return fail("all/any/of takes a list", nullptr);
        // children first (they allocate nodes), then the node itself
        int32_t tmp[64];
        int n = 0;
        for (const JVal* c = doc.first(list); c; c = doc.next(c)) {
            if (n >= 64) return fail("more than 64 children", nullptr);
            const int k = compile(pool, names, ledger, doc, c, err, depth + 1);
            if (k < 0) return -1;
            tmp[n++] = k;
        }
        if (pool.kid_count + n > CondPool::KID_CAP) return fail("condition pool full", nullptr);
        const int me = new_node(pool, comb, at_least);
        if (me < 0) return fail("condition pool full", nullptr);
        pool.nodes[me].first_kid = pool.kid_count;
        pool.nodes[me].kid_count = n;
        for (int i = 0; i < n; ++i) pool.kids[pool.kid_count++] = tmp[i];
        return me;
    }
    if (const JVal* inner = doc.get(v, "not")) {
        const int k = compile(pool, names, ledger, doc, inner, err, depth + 1);
        if (k < 0) return -1;
        if (pool.kid_count + 1 > CondPool::KID_CAP) return fail("condition pool full", nullptr);
        const int me = new_node(pool, C_NOT);
        if (me < 0) return fail("condition pool full", nullptr);
        pool.nodes[me].first_kid = pool.kid_count;
        pool.nodes[me].kid_count = 1;
        pool.kids[pool.kid_count++] = k;
        return me;
    }

    // ---- leaves ----
    const char* is = doc.str(v, "is", "");
    auto name = [&](const char* key) { return names.intern(doc.str(v, key, "")); };
    if (doc.get(v, "slot")) {
        int q;
        if (!std::strcmp(is, "empty")) q = SQ_EMPTY;
        else if (!std::strcmp(is, "filled")) q = SQ_FILLED;
        else if (!std::strcmp(is, "correct")) q = SQ_CORRECT;
        else if (!std::strcmp(is, "wrong")) q = SQ_WRONG;
        else return fail("slot \"is\" must be empty, filled, correct or wrong", is);
        const int s = name("slot");
        if (s < 0) return fail("slot needs a name", nullptr);
        return new_node(pool, C_SLOT, s, q);
    }
    if (doc.get(v, "item") && doc.get(v, "in")) {
        const int it = name("item"), sl = name("in");
        if (it < 0 || sl < 0) return fail("item/in need names", nullptr);
        return new_node(pool, C_ITEM_IN, it, sl);
    }
    if (doc.get(v, "run")) {
        int bits;
        if (!std::strcmp(is, "ordered")) bits = RUN_ORDERED;
        else if (!std::strcmp(is, "full")) bits = RUN_FULL;
        else if (!std::strcmp(is, "complete")) bits = RUN_COMPLETE;
        else return fail("run \"is\" must be ordered, full or complete", is);
        const int r = name("run");
        if (r < 0) return fail("run needs an id", nullptr);
        return new_node(pool, C_RUN, r, bits);
    }
    if (doc.get(v, "light")) {
        int on;
        if (!std::strcmp(is, "on") || !*is) on = 1;
        else if (!std::strcmp(is, "off")) on = 0;
        else return fail("light \"is\" must be on or off", is);
        const int l = name("light");
        if (l < 0) return fail("light needs a name", nullptr);
        return new_node(pool, C_LIGHT, l, on);
    }
    if (doc.get(v, "room")) {
        const int r = name("room");
        if (r < 0) return fail("room needs an id", nullptr);
        if (doc.get(v, "restored_at_least")) return new_node(pool, C_ROOM_RESTORED, r, int32_t(doc.num(v, "restored_at_least")));
        if (!std::strcmp(is, "unlocked")) return new_node(pool, C_ROOM_UNLOCKED, r);
        if (!std::strcmp(is, "seen")) return new_node(pool, C_ROOM_SEEN, r);
        return fail("room takes restored_at_least, is:unlocked or is:seen", nullptr);
    }
    if (doc.get(v, "books_found")) return new_node(pool, C_BOOKS_FOUND, int32_t(doc.num(v, "books_found")));
    if (doc.get(v, "books_shelved")) return new_node(pool, C_BOOKS_SHELVED, int32_t(doc.num(v, "books_shelved")));
    if (doc.get(v, "door")) {
        const int dn = name("door");
        if (dn < 0) return fail("door needs an id", nullptr);
        if (std::strcmp(is, "open")) return fail("door takes is:open", is);
        return new_node(pool, C_DOOR_OPEN, dn);
    }
    if (doc.get(v, "puzzle")) {
        const int p = name("puzzle");
        if (p < 0) return fail("puzzle needs an id", nullptr);
        return new_node(pool, C_PUZZLE, p);
    }
    if (doc.get(v, "flag")) {
        const int f = name("flag");
        if (f < 0) return fail("flag needs a name", nullptr);
        return new_node(pool, C_FLAG, f);
    }
    if (doc.get(v, "ledger")) {
        const char* key = doc.str(v, "ledger", "");
        const int k = ledger_key(ledger, key);
        if (k < 0) return fail("unknown ledger key", key);
        return new_node(pool, C_LEDGER, k, int32_t(doc.num(v, "at_least")));
    }
    if (doc.get(v, "holding")) {
        const int it = name("holding");
        if (it < 0) return fail("holding needs an item id", nullptr);
        return new_node(pool, C_HOLDING, it);
    }
    if (doc.get(v, "season")) {
        int s;
        if (!season_parse(doc.str(v, "season", ""), &s)) return fail("season must be spring, summer, autumn or winter", doc.str(v, "season", ""));
        return new_node(pool, C_SEASON, s);
    }
    if (doc.get(v, "day_at_least")) return new_node(pool, C_DAY, int32_t(doc.num(v, "day_at_least")));
    if (const JVal* hb = doc.get(v, "hour_between")) {
        if (hb->type != J_ARR || hb->count != 2) return fail("hour_between is [from, to]", nullptr);
        return new_node(pool, C_HOUR, int32_t(jint(doc.child(hb, 0))), int32_t(jint(doc.child(hb, 1))));
    }
    // writing's hour phases (writing/seasons.md): dawn 05-08, day 08-17, dusk 17-20, night 20-05
    if (doc.get(v, "phase")) {
        static const struct { const char* n; int a, b; } ph[] = { { "dawn", 5, 8 }, { "day", 8, 17 }, { "dusk", 17, 20 }, { "night", 20, 5 } };
        const char* p = doc.str(v, "phase", "");
        for (const auto& q : ph) if (!std::strcmp(p, q.n)) return new_node(pool, C_HOUR, q.a, q.b);
        return fail("phase must be dawn, day, dusk or night", p);
    }
    if (doc.get(v, "knows")) {
        const char* k = doc.str(v, "knows", "");
        if (!*k) return fail("knows needs an id", nullptr);
        if (!std::strncmp(k, "part:", 5)) k += 5;                // writing's ability ids: part:<verb or matter>
        return new_node(pool, C_KNOWS, int32_t(fact_hash(k)));
    }
    if (const JVal* mu = doc.get(v, "musings")) {                 // {"musings": "all"} or {"musings": 12}
        if (mu->type == J_STR && !std::strcmp(mu->s, "all")) return new_node(pool, C_MUSINGS, -1);
        if (mu->type == J_NUM) return new_node(pool, C_MUSINGS, int32_t(jint(mu)));
        return fail("musings is \"all\" or a number", nullptr);
    }
    if (const JVal* bm = doc.get(v, "beam")) {       // {"beam": {"window", "target", "hours": [17, 20], "reach": 6, "width": 0.8, "sweep": 40}}
        const int w = names.intern(doc.str(bm, "window", "")), t = names.intern(doc.str(bm, "target", ""));
        const JVal* hs = doc.get(bm, "hours");
        if (w < 0 || t < 0 || !hs || hs->type != J_ARR || hs->count != 2) return fail("beam needs window, target and hours [from, to]", nullptr);
        if (pool.kid_count + 5 > CondPool::KID_CAP) return fail("too many conditions", nullptr);
        const int n = new_node(pool, C_BEAM, w, t);
        if (n < 0) return fail("too many conditions", nullptr);
        int32_t* k = pool.kids + pool.kid_count;
        k[0] = int32_t(doc.child(hs, 0) ? doc.child(hs, 0)->milli : 0);
        k[1] = int32_t(doc.child(hs, 1) ? doc.child(hs, 1)->milli : 0);
        k[2] = int32_t(doc.milli(bm, "reach", 6000));
        k[3] = int32_t(doc.milli(bm, "width", 800));
        k[4] = int32_t(doc.num(bm, "sweep", 0));
        pool.nodes[n].first_kid = pool.kid_count;          // its parameters (kid_count stays 0: not children)
        pool.kid_count += 5;
        return n;
    }
    if (const JVal* en = doc.get(v, "ending")) {                  // {"ending": "any"} or {"ending": "<id>"}
        if (en->type != J_STR || !*en->s) return fail("ending is \"any\" or an ending id", nullptr);
        return new_node(pool, C_ENDING, std::strcmp(en->s, "any") ? int32_t(fact_hash(en->s)) : 0);
    }
    if (const JVal* ar = doc.get(v, "rooms_restored")) {         // {"rooms_restored": "all"}
        if (ar->type != J_STR || std::strcmp(ar->s, "all")) return fail("rooms_restored is \"all\"", nullptr);
        return new_node(pool, C_ALL_ROOMS);
    }
    if (const JVal* lb = doc.get(v, "library")) {                // {"library": "complete"}: the Turning's trigger; or
        if (lb->type == J_NUM) {                                   // {"library": 40}: the house at least 40 % restored
            const int32_t pct = int32_t(lb->milli / 1000);
            if (pct < 0 || pct > 100) return fail("library takes a percent (0..100) or \"complete\"", nullptr);
            return new_node(pool, C_LIBRARY_PCT, pct);
        }
        if (lb->type != J_STR || std::strcmp(lb->s, "complete")) return fail("library is \"complete\" or a percent", nullptr);
        return new_node(pool, C_LIBRARY);
    }
    if (doc.get(v, "rung")) {                                      // {"rung": group, "is": [3, 2, 1, 0, 3]}: a peal
        const int g = name("rung");
        const JVal* is = doc.get(v, "is");
        if (g < 0 || !is || is->type != J_ARR || is->count < 1 || is->count > 16) return fail("rung needs a group and \"is\": 1-16 bells", nullptr);
        if (pool.kid_count + is->count > CondPool::KID_CAP) return fail("too many conditions", nullptr);
        const int n = new_node(pool, C_RUNG, g, int32_t(is->count));
        pool.nodes[n].first_kid = pool.kid_count;              // the sequence (kid_count stays 0: not children)
        for (const JVal* k = doc.first(is); k; k = doc.next(k)) pool.kids[pool.kid_count++] = int32_t(jint(k, -1));
        return n;
    }
    if (doc.get(v, "wheels")) {
        const int g = name("wheels");
        if (g < 0) return fail("wheels needs a group name", nullptr);
        return new_node(pool, C_WHEELS, g);
    }
    if (doc.get(v, "shelved")) {
        const int it = name("shelved");
        if (it < 0) return fail("shelved needs an item id", nullptr);
        return new_node(pool, C_SHELVED, it);
    }
    if (doc.get(v, "read")) {
        const int it = name("read");
        if (it < 0) return fail("read needs an item id", nullptr);
        return new_node(pool, C_READ, it);
    }
    return fail("unknown condition", v->first >= 0 ? doc.at(v->first)->key : "{}");
}

bool eval(const CondPool& p, int i, const Facts& f, int depth) {
    if (i < 0 || i >= p.node_count || depth > 64) return false;
    const CondNode& n = p.nodes[i];
    switch (n.op) {
    case C_TRUE: return true;
    case C_FALSE: return false;
    case C_ALL:
        for (int k = 0; k < n.kid_count; ++k) if (!eval(p, p.kids[n.first_kid + k], f, depth + 1)) return false;
        return true;
    case C_ANY:
        for (int k = 0; k < n.kid_count; ++k) if (eval(p, p.kids[n.first_kid + k], f, depth + 1)) return true;
        return false;
    case C_COUNT: {
        int c = 0;
        for (int k = 0; k < n.kid_count; ++k) if (eval(p, p.kids[n.first_kid + k], f, depth + 1)) ++c;
        return c >= n.a;
    }
    case C_NOT: return n.kid_count == 1 && !eval(p, p.kids[n.first_kid], f, depth + 1);
    case C_SLOT: {
        const int s = f.slot_state(n.a);
        if (s < 0) return false;
        switch (n.b) {
        case SQ_EMPTY: return s == 0;
        case SQ_FILLED: return s != 0;
        case SQ_CORRECT: return s == 1;
        case SQ_WRONG: return s >= 2;
        }
        return false;
    }
    case C_ITEM_IN: return f.item_in_slot(n.a, n.b);
    case C_RUN: return (f.run_state(n.a) & n.b) == n.b;
    case C_LIGHT: return f.light_on(n.a) == (n.b != 0);
    case C_ROOM_RESTORED: return f.room_restoration(n.a) >= n.b;
    case C_ROOM_UNLOCKED: return f.room_unlocked(n.a);
    case C_PUZZLE: return f.puzzle_solved(n.a);
    case C_FLAG: return f.flag(n.a);
    case C_LEDGER: return f.ledger(n.a) >= n.b;
    case C_HOLDING: return f.holding(n.a);
    case C_READ: return f.item_read(n.a);
    case C_SEASON: return f.season() == n.a;
    case C_DAY: return f.day() >= n.a;
    case C_KNOWS: return f.knows(uint32_t(n.a));
    case C_SHELVED: return f.item_shelved(n.a);
    case C_WHEELS: return f.wheels_set(n.a);
    case C_LIBRARY: return f.library_complete();
    case C_LIBRARY_PCT: return f.library_pct() >= n.a;
    case C_RUNG: {
        int32_t last[16];
        const int have = f.rung_tail(n.a, last, 16);
        if (have < n.b) return false;
        for (int i = 0; i < n.b; ++i) if (last[have - n.b + i] != p.kids[n.first_kid + i]) return false;
        return true;
    }
    case C_MUSINGS: return n.a < 0 ? (f.musings_total() > 0 && f.musings_found() >= f.musings_total()) : f.musings_found() >= n.a;
    case C_ALL_ROOMS: return f.all_rooms_restored();
    case C_ROOM_SEEN: return f.room_seen(n.a);
    case C_BOOKS_FOUND: return f.books_found() >= n.a;
    case C_BOOKS_SHELVED: return f.books_shelved() >= n.a;
    case C_DOOR_OPEN: return f.door_open(n.a);
    case C_ENDING: return n.a ? f.ending() == uint32_t(n.a) : f.ending() != 0;
    case C_BEAM: {
        const int32_t* k = p.kids + n.first_kid;
        return f.beam(n.a, n.b, Facts::BeamParams{ k[0], k[1], k[2], k[3], k[4] });
    }
    case C_HOUR: {
        const int h = f.hour();
        return n.a <= n.b ? (h >= n.a && h < n.b) : (h >= n.a || h < n.b);
    }
    }
    return false;
}

} // namespace

int cond_compile(CondPool& pool, NameTable& names, const LedgerNames& ledger, const JDoc& doc, const JVal* v, char* err) {
    err[0] = 0;
    return compile(pool, names, ledger, doc, v, err, 0);
}

bool cond_eval(const CondPool& pool, int root, const Facts& f) { return eval(pool, root, f, 0); }

} // namespace mm
