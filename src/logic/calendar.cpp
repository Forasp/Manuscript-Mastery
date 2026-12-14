#include "calendar.h"

#include "knowledge.h"

#include <cstdio>
#include <cstring>

namespace mm {

const char* season_name(int s) {
    static const char* const N[4] = { "Spring", "Summer", "Autumn", "Winter" };
    return (s >= 0 && s < 4) ? N[s] : "?";
}
const char* season_key(int s) {
    static const char* const N[4] = { "spring", "summer", "autumn", "winter" };
    return (s >= 0 && s < 4) ? N[s] : "?";
}
bool season_parse(const char* s, int* out) {
    for (int i = 0; i < 4; ++i) if (s && !std::strcmp(s, season_key(i))) { *out = i; return true; }
    return false;
}

int64_t clock_start(const ClockRules& r) { return int64_t(r.day_ticks) * r.dawn_milli / 1000; }

ClockNow clock_now(const ClockRules& r, int64_t t) {
    ClockNow n;
    const int64_t dt = r.day_ticks > 0 ? r.day_ticks : 12000;
    if (t < 0) t = 0;
    const int64_t days = t / dt;
    const int64_t into = t % dt;
    n.day = int32_t(days);
    const int64_t per = r.days_per_season > 0 ? r.days_per_season : 7;
    const int64_t cal = days + (r.start_day > 0 ? r.start_day : 0);
    n.season = int32_t((cal / per) % 4);
    n.year = int32_t(cal / (per * 4));
    n.day_of_season = int32_t(cal % per);
    n.time_milli = int32_t(into * 1000 / dt);
    const int64_t minutes = into * 24 * 60 / dt;
    n.hour = int32_t(minutes / 60);
    n.minute = int32_t(minutes % 60);
    return n;
}

int64_t clock_next_dawn(const ClockRules& r, int64_t t) {
    const int64_t dt = r.day_ticks > 0 ? r.day_ticks : 12000;
    const int64_t dawn = dt * r.dawn_milli / 1000;
    int64_t next = (t / dt) * dt + dawn;
    if (next <= t) next += dt;
    return next;
}

int64_t clock_after_hours(const ClockRules& r, int64_t t, int hours) {
    const int64_t dt = r.day_ticks > 0 ? r.day_ticks : 12000;
    return t + dt * (hours < 0 ? 0 : hours) / 24;
}

bool clock_dawn_between(const ClockRules& r, int64_t from, int64_t to) {
    return to > from && clock_next_dawn(r, from) <= to;
}

int bag_count(const BagView& b) {
    int n = 0;
    for (int i = 0; i < b.cap; ++i) if (b.items[i] >= 0) ++n;
    return n;
}
bool bag_has_room(const BagView& b) { return bag_count(b) < (*b.slots < b.cap ? *b.slots : b.cap); }
bool bag_put(BagView& b, int32_t item) {
    if (item < 0 || !bag_has_room(b)) return false;
    for (int i = 0; i < b.cap; ++i) if (b.items[i] == item) return false;
    for (int i = 0; i < b.cap; ++i) if (b.items[i] < 0) { b.items[i] = item; return true; }
    return false;
}
int32_t bag_take(BagView& b, int index) {
    if (index < 0 || index >= b.cap || b.items[index] < 0) return -1;
    const int32_t it = b.items[index];
    for (int i = index; i + 1 < b.cap; ++i) b.items[i] = b.items[i + 1];   // close up: order is kept
    b.items[b.cap - 1] = -1;
    return it;
}
int32_t bag_last(const BagView& b) {
    for (int i = b.cap - 1; i >= 0; --i) if (b.items[i] >= 0) return b.items[i];
    return -1;
}
void bag_grow(BagView& b, int32_t slots) {
    if (slots > b.cap) slots = b.cap;
    if (slots > *b.slots) *b.slots = slots;
}
int bag_collate(BagView& into, BagView& from, int32_t* overflow, int cap) {
    int over = 0;
    for (int i = 0; i < from.cap; ++i) {
        const int32_t it = from.items[i];
        if (it < 0) continue;
        from.items[i] = -1;
        if (!bag_put(into, it) && over < cap) overflow[over++] = it;
    }
    return over;
}

uint32_t run_categories(const RunRecord& r) {
    if (!r.finished) return 0;
    uint32_t c = CAT_ANY;
    if (r.books_total > 0 && r.books_catalogued >= r.books_total) c |= CAT_ALL_BOOKS;
    if (r.rooms_total > 0 && r.rooms_restored >= r.rooms_total) c |= CAT_ALL_ROOMS;
    if (r.ending) c |= CAT_ENDING;
    return c;
}

int run_category_label(const RunRecord& r, uint32_t cat, const char* ending_name, char* out, int cap) {
    const char* what = cat == CAT_ANY ? "Any%" : cat == CAT_ALL_BOOKS ? "All Books" : cat == CAT_ALL_ROOMS ? "All Rooms" : nullptr;
    char ending[64];
    if (!what) { std::snprintf(ending, sizeof(ending), "Ending: %s", ending_name && *ending_name ? ending_name : "?"); what = ending; }
    // (a run with no seed is the house as built: "no seed", not "random seed": writing's proofread #11)
    const int n = std::snprintf(out, size_t(cap), "%s \xC2\xB7 %s \xC2\xB7 %s%s", what, difficulty_name(r.lowest_difficulty),
                                r.set_seed ? "set seed" : !r.seed ? "no seed" : "random seed", r.ngplus ? " \xC2\xB7 NG+" : "");
    return n < 0 ? 0 : n;
}

} // namespace mm
