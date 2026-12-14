#include "curses.h"

#include <cstring>

namespace mm {

namespace {
struct NameVal { const char* n; int v; };
template <int N>
bool lookup(const NameVal (&t)[N], const char* s, int* out) {
    if (!s) return false;
    for (int i = 0; i < N; ++i)
        if (!std::strcmp(t[i].n, s)) { *out = t[i].v; return true; }
    return false;
}
// both spellings: the game's own ("flee") and the writing schema's ("flees")
// DESIGN RULING (2026-11-27): these curses and boons are kept, every curse acting only while the book is held; the
// cut ones (rewrites-card; the boons reveals-slot, lightens, lights-room, extends-reach) do not parse at all
const NameVal KINDS[] = { { "flee", CK_FLEE }, { "flees", CK_FLEE }, { "heavy", CK_HEAVY }, { "darken", CK_DARKEN },
                          { "darkens", CK_DARKEN }, { "repel", CK_REPEL }, { "repels", CK_REPEL },
                          // writing/books/SCHEMA.md vocabulary (rooms 4-8)
                          { "scatters", CK_SCATTER }, { "scatter", CK_SCATTER }, { "attracts", CK_ATTRACT },
                          { "attract", CK_ATTRACT }, { "whispers", CK_WHISPER }, { "whisper", CK_WHISPER },
                          { "auto-sort", CK_AUTO_SORT }, { "grants", CK_GRANTS },
                          // (rewrites-card is CUT: the director, 2026-11-27, "not something I ever signed off on"; the importer drops it)
                          { "possess", CK_POSSESS }, { "possesses", CK_POSSESS }, { "possession", CK_POSSESS } };
const NameVal TRIGGERS[] = { { "open", TR_OPEN }, { "carry", TR_CARRY }, { "misshelve", TR_MISSHELVE },
                             { "shelve", TR_SHELVE }, { "always", TR_ALWAYS }, { "read_complete", TR_READ_COMPLETE } };
// "ends" in the writing schema: shelve | ward | mend | counter:<spell> | never
const NameVal REMEDIES[] = { { "none", RM_NONE }, { "never", RM_NONE }, { "shelve", RM_SHELVE }, { "ward", RM_WARD },
                             { "mend", RM_WARD } };
} // namespace

bool curse_kind_parse(const char* s, CurseKind* out) {
    int v; if (!lookup(KINDS, s, &v)) return false; *out = CurseKind(v); return true;
}
bool curse_trigger_parse(const char* s, CurseTrigger* out) {
    int v; if (!lookup(TRIGGERS, s, &v)) return false; *out = CurseTrigger(v); return true;
}
bool curse_remedy_parse(const char* s, CurseRemedy* out) {
    if (s && !std::strncmp(s, "counter:", 8)) { *out = RM_WARD; return true; }   // a counter-spell: not built yet
    int v; if (!lookup(REMEDIES, s, &v)) return false; *out = CurseRemedy(v); return true;
}

bool possess_act_parse(const char* s, uint8_t* bit) {
    static const NameVal A[] = { { "walk", POSSESS_WALK }, { "grab", POSSESS_GRAB }, { "drop", POSSESS_DROP },
                                 { "unshelve", POSSESS_UNSHELVE }, { "throw", POSSESS_THROW } };
    int v;
    if (!lookup(A, s, &v)) return false;
    *bit = uint8_t(v);
    return true;
}

int curse_count(const CurseView& b) {
    int n = 0;
    for (int i = 0; i < CURSE_SLOTS; ++i) if (b.def[i] > 0) ++n;
    return n;
}

bool curse_add(CurseView& b, int def_index, int32_t src, int32_t ticks) {
    if (def_index < 0) return false;
    const int32_t d = def_index + 1;
    for (int i = 0; i < CURSE_SLOTS; ++i)
        if (b.def[i] == d && b.src[i] == src) {
            // a refresh: untimed wins over timed, otherwise the longer remainder
            if (b.ticks[i] != 0 && (ticks == 0 || ticks > b.ticks[i])) b.ticks[i] = ticks;
            return true;
        }
    for (int i = 0; i < CURSE_SLOTS; ++i)
        if (b.def[i] <= 0) { b.def[i] = d; b.src[i] = src; b.ticks[i] = ticks; return true; }
    return false;
}

int curse_remove_source(CurseView& b, int32_t src, int def_index) {
    int n = 0;
    for (int i = 0; i < CURSE_SLOTS; ++i) {
        if (b.def[i] <= 0 || b.src[i] != src) continue;
        if (def_index >= 0 && b.def[i] != def_index + 1) continue;
        b.def[i] = 0; b.src[i] = -1; b.ticks[i] = 0;
        ++n;
    }
    return n;
}

bool curse_has_kind(const CurseView& b, const CurseDef* defs, int ndefs, CurseKind k) {
    for (int i = 0; i < CURSE_SLOTS; ++i) {
        const int d = b.def[i] - 1;
        if (d >= 0 && d < ndefs && defs[d].kind == k) return true;
    }
    return false;
}

int curse_tick(CurseView& b) {
    int n = 0;
    for (int i = 0; i < CURSE_SLOTS; ++i) {
        if (b.def[i] <= 0 || b.ticks[i] <= 0) continue;
        if (--b.ticks[i] == 0) { b.def[i] = 0; b.src[i] = -1; ++n; }
    }
    return n;
}

int32_t curse_speed_milli(const CurseView& b, const CurseDef* defs, int ndefs) {
    int64_t m = 1000;
    bool lighten = false;
    int64_t bonus = 1000;
    for (int i = 0; i < CURSE_SLOTS; ++i) {
        const int d = b.def[i] - 1;
        if (d < 0 || d >= ndefs) continue;
        if (defs[d].kind == CK_LIGHTEN) { lighten = true; if (defs[d].magnitude > bonus) bonus = defs[d].magnitude; }
    }
    for (int i = 0; i < CURSE_SLOTS; ++i) {
        const int d = b.def[i] - 1;
        if (d < 0 || d >= ndefs || defs[d].kind != CK_HEAVY || lighten) continue;
        m = m * defs[d].magnitude / 1000;
    }
    if (lighten) m = m * bonus / 1000;
    if (m < 100) m = 100;
    if (m > 4000) m = 4000;
    return int32_t(m);
}

void curse_split(const CurseView& host, CurseView& sim) {
    for (int i = 0; i < CURSE_SLOTS; ++i) { sim.def[i] = host.def[i]; sim.src[i] = host.src[i]; sim.ticks[i] = host.ticks[i]; }
}

void curse_merge(CurseView& host, CurseView& sim) {
    for (int i = 0; i < CURSE_SLOTS; ++i) {
        if (sim.def[i] > 0) curse_add(host, sim.def[i] - 1, sim.src[i], sim.ticks[i]);
        sim.def[i] = 0; sim.src[i] = -1; sim.ticks[i] = 0;
    }
}

} // namespace mm
