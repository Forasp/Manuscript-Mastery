#include "knowledge.h"

#include "catalog.h"

#include <cstdio>
#include <cstring>

namespace mm {

const char* difficulty_name(int d) {
    switch (d) {
    case DIFF_EASY: return "Easy";
    case DIFF_NORMAL: return "Normal";
    case DIFF_HARD: return "Hard";
    }
    return "?";
}

bool fact_kind_parse(const char* s, FactKind* out) {
    static const struct { const char* n; FactKind k; } T[] = {
        { "placement", FK_PLACEMENT }, { "stratum-tell", FK_STRATUM_TELL }, { "puzzle", FK_PUZZLE },
        { "curse-remedy", FK_CURSE_REMEDY }, { "recipe", FK_RECIPE }, { "other", FK_OTHER } };
    for (const auto& t : T) if (s && !std::strcmp(s, t.n)) { *out = t.k; return true; }
    return false;
}

uint32_t fact_hash(const char* id) {
    uint32_t h = 2166136261u;
    while (id && *id) h = (h ^ uint32_t(uint8_t(*id++))) * 16777619u;
    return h ? h : 1u;
}

namespace {
bool set_has(const int32_t* s, int cap, uint32_t h) {
    for (int i = 0; i < cap; ++i) if (uint32_t(s[i]) == h) return true;
    return false;
}
// 1 added, 0 present, -1 full
int set_add(int32_t* s, int cap, uint32_t h) {
    if (!h) return 0;
    if (set_has(s, cap, h)) return 0;
    for (int i = 0; i < cap; ++i) if (s[i] == 0) { s[i] = int32_t(h); return 1; }
    return -1;
}
} // namespace

bool knowledge_knows(const KnowledgeView& k, uint32_t f) { return set_has(k.known, k.known_cap, f); }
bool knowledge_in_journal(const KnowledgeView& k, uint32_t f) { return set_has(k.journal, k.journal_cap, f); }

int knowledge_read(KnowledgeView& k, const uint32_t* facts, int n, int difficulty) {
    int fresh = 0;
    for (int i = 0; i < n; ++i) {
        if (set_add(k.known, k.known_cap, facts[i]) == 1) ++fresh;
        if (difficulty != DIFF_HARD) set_add(k.journal, k.journal_cap, facts[i]);
    }
    return fresh;
}

bool knowledge_pin(KnowledgeView& k, uint32_t f) { return set_add(k.journal, k.journal_cap, f) >= 0; }

int knowledge_count(const int32_t* s, int cap) {
    int n = 0;
    for (int i = 0; i < cap; ++i) if (s[i]) ++n;
    return n;
}

int hint_pick(const KnowledgeView& k, const uint32_t* facts, int n, int difficulty) {
    if (difficulty == DIFF_HARD || n <= 0) return -1;
    if (difficulty == DIFF_EASY) return 0;
    for (int i = 0; i < n; ++i) if (knowledge_knows(k, facts[i])) return i;
    return -1;
}

void difficulty_set(DifficultyState& s, int d) {
    if (d < DIFF_EASY || d > DIFF_HARD) return;
    s.current = d;
    if (d < s.lowest) s.lowest = d;
}

void ngplus_carry(const CarryState& from, CarryState& to) {
    auto copy = [](const int32_t* a, int na, int32_t* b, int nb) {
        for (int i = 0; i < nb; ++i) b[i] = i < na ? a[i] : 0;
    };
    copy(from.known, from.known_cap, to.known, to.known_cap);
    copy(from.journal, from.journal_cap, to.journal, to.journal_cap);
    copy(from.abilities, from.abilities_cap, to.abilities, to.abilities_cap);
    *to.bag = *from.bag;
    for (int i = 0; i < to.ledger_keys; ++i) to.ledger[i] = 0;        // currency and renown do not carry
}

bool split_record(SplitView& s, uint32_t room, int32_t tick) {
    for (int i = 0; i < s.cap; ++i) if (uint32_t(s.room[i]) == room) return false;
    for (int i = 0; i < s.cap; ++i)
        if (s.room[i] == 0) { s.room[i] = int32_t(room); s.tick[i] = tick; return true; }
    return false;
}

int32_t split_of(const SplitView& s, uint32_t room) {
    for (int i = 0; i < s.cap; ++i) if (uint32_t(s.room[i]) == room) return s.tick[i];
    return -1;
}

int run_time_format(int64_t ticks, int hz, char* out, int cap) {
    if (hz <= 0) hz = 10;
    if (ticks < 0) ticks = 0;
    const int64_t tenths = ticks * 10 / hz;
    const int64_t m = tenths / 600, s = (tenths / 10) % 60, t = tenths % 10;
    const int n = std::snprintf(out, size_t(cap), "%lld:%02lld.%lld", (long long)m, (long long)s, (long long)t);
    return n < 0 ? 0 : n;
}

// PCG32: the same generator as the engine's (fp.h), here without the engine
void mess_seed(MessRng& r, uint32_t run_seed, uint32_t room_hash) {
    r.state = 0;
    r.inc = (uint64_t(room_hash) << 1) | 1u;
    mess_next(r);
    r.state += (uint64_t(run_seed) << 32) ^ room_hash ^ 0x9E3779B97F4A7C15ull;
    mess_next(r);
}
uint32_t mess_next(MessRng& r) {
    const uint64_t old = r.state;
    r.state = old * 6364136223846793005ULL + r.inc;
    const uint32_t xs = uint32_t(((old >> 18) ^ old) >> 27);
    const uint32_t rot = uint32_t(old >> 59);
    return (xs >> rot) | (xs << ((32 - rot) & 31));
}
int32_t mess_range(MessRng& r, int32_t lo, int32_t hi) {
    if (hi <= lo) return lo;
    const uint64_t span = uint64_t(int64_t(hi) - lo + 1);
    return int32_t(lo + int64_t(uint64_t(mess_next(r)) * span >> 32));
}

int coverage_check(const Catalog& cat, char (*report)[160], int cap) {
    int problems = 0;
    auto note = [&](const char* fmt, const char* a, const char* b) {
        if (problems < cap && report) std::snprintf(report[problems], 160, fmt, a, b);
        ++problems;
    };
    // the room order index of a room (data order); -1 none
    auto order_of = [&](int room) { return room; };
    for (int f = 0; f < cat.fact_count; ++f) {
        const FactDef& fd = cat.facts[f];
        if (!fd.needed) continue;                                // nothing asks for it
        const int need_order = fd.needed_in >= 0 ? order_of(fd.needed_in) : 1 << 30;
        bool taught = false;
        for (int i = 0; i < cat.item_count && !taught; ++i) {
            const ItemDef& it = cat.items[i];
            const bool teaches = it.implicit_place == f ||
                [&] { for (int t = 0; t < it.teach_count; ++t) if (it.teaches[t] == f) return true; return false; }();
            if (!teaches) continue;
            const int r = it.found_room >= 0 ? it.found_room : it.home_room;
            if (r < 0 || order_of(r) <= need_order) taught = true;
        }
        if (!taught)
            note("fact %s is needed in %s but no book reachable by then teaches it", fd.id,
                 fd.needed_in >= 0 ? cat.rooms[fd.needed_in].id : "(any room)");
    }
    return problems;
}

EdgeHint edge_hint(float right_deg, float up_deg, int32_t difficulty, float half_fov_x, float half_fov_y) {
    if (difficulty >= DIFF_HARD) return EDGE_NONE;
    if (right_deg > half_fov_x) return EDGE_RIGHT;
    if (right_deg < -half_fov_x) return EDGE_LEFT;
    if (up_deg > half_fov_y) return EDGE_UP;
    if (up_deg < -half_fov_y) return EDGE_DOWN;
    return EDGE_NONE;
}

} // namespace mm
