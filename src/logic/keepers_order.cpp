#include "keepers_order.h"

#include <cstdio>
#include <cstring>

namespace mm {

namespace {

const char* const ROMAN[5] = { "0", "I", "II", "III", "IV" };
const char* const STRATUM_NAMES[5] = { "Attested", "Legendary", "Divergent", "Projected", "Severed" };
const char* const CLASS_NAMES[10] = {
    "Catalogues & Keys", "Mind & Dream", "Gods & Rites", "Peoples & Customs", "Tongues & Ciphers",
    "Star & Number", "Arts of Making", "Arts of Wonder", "Letters", "Chronicle & Chart",
};

// Split into at most 6 tokens on the accepted separators. Each token is copied (NUL-ended).
int tokenize(const char* s, char tok[6][16]) {
    int n = 0, len = 0;
    auto flush = [&]() {
        if (len > 0) { tok[n][len] = 0; ++n; len = 0; }
    };
    for (const unsigned char* p = (const unsigned char*)s; *p; ++p) {
        const unsigned char c = *p;
        const bool middot = (c == 0xC2 && p[1] == 0xB7);
        if (middot || c == ' ' || c == '\t' || c == '|' || c == '/' || c == ';' || c == ',') {
            flush();
            if (middot) ++p;
            if (n >= 6) return -1;
            continue;
        }
        if (n >= 6) return -1;
        if (len >= 15) return -1;
        tok[n][len++] = char(c);
    }
    flush();
    return n;
}

bool parse_stratum(const char* t, int8_t* out) {
    for (int i = 0; i < 5; ++i)
        if (!std::strcmp(t, ROMAN[i])) { *out = int8_t(i); return true; }
    // lower-case Roman numerals are accepted too
    char up[8] = {};
    for (int i = 0; t[i] && i < 7; ++i) up[i] = (t[i] >= 'a' && t[i] <= 'z') ? char(t[i] - 32) : t[i];
    for (int i = 1; i < 5; ++i)
        if (!std::strcmp(up, ROMAN[i])) { *out = int8_t(i); return true; }
    return false;
}

int cmp_i(int a, int b) { return a < b ? -1 : (a > b ? 1 : 0); }

} // namespace

const char* stratum_roman(int s) { return (s >= 0 && s < 5) ? ROMAN[s] : "?"; }
const char* stratum_name(int s) { return (s >= 0 && s < 5) ? STRATUM_NAMES[s] : "Unknown"; }
const char* class_name(int k) { return (k >= 0 && k < 10) ? CLASS_NAMES[k] : "Unknown"; }

bool call_parse(const char* s, CallNumber* out, const char** err) {
    auto bad = [&](const char* why) { if (err) *err = why; return false; };
    if (!s) return bad("no text");
    char tok[6][16] = {};
    const int n = tokenize(s, tok);
    if (n < 0) return bad("too many parts");
    if (n < 3) return bad("need stratum, class.division and mark");
    if (n > 4) return bad("too many parts");
    CallNumber c;
    if (!parse_stratum(tok[0], &c.stratum)) return bad("stratum must be 0, I, II, III or IV");
    // class.division
    const char* cd = tok[1];
    if (cd[0] < '0' || cd[0] > '9') return bad("class must be a digit 0-9");
    c.klass = int8_t(cd[0] - '0');
    if (cd[1] == 0) c.division = 0;
    else if (cd[1] == '.') {
        const char* d = cd + 2;
        if (d[0] < '0' || d[0] > '9') return bad("division must be digits");
        int v = (d[0] - '0') * 10;
        if (d[1]) {
            if (d[1] < '0' || d[1] > '9' || d[2]) return bad("division is at most two digits");
            v += d[1] - '0';
        }
        c.division = int16_t(v);
    } else return bad("class must be one digit");
    // mark
    const char* m = tok[2];
    if (std::strlen(m) != 3) return bad("mark must be three letters");
    for (int i = 0; i < 3; ++i) {
        char ch = m[i];
        if (ch >= 'a' && ch <= 'z') ch = char(ch - 32);
        if (ch < 'A' || ch > 'Z') return bad("mark must be three letters");
        c.mark[i] = ch;
    }
    c.mark[3] = 0;
    // form
    if (n == 4) {
        const char* f = tok[3];
        if (f[1]) return bad("form is one letter");
        const char fl = (f[0] >= 'A' && f[0] <= 'Z') ? char(f[0] + 32) : f[0];
        if (fl != FORM_QUARTO && fl != FORM_FOLIO && fl != FORM_SCROLL && fl != FORM_TABLET && fl != FORM_CODEX_CASE)
            return bad("form must be q, f, s, t or c");
        c.form = fl;
    }
    *out = c;
    if (err) *err = nullptr;
    return true;
}

static int format_with(const CallNumber& c, char* out, int cap, const char* sep, char dot) {
    if (!out || cap <= 0) return 0;
    int n;
    if (c.form) n = std::snprintf(out, size_t(cap), "%s%s%d%c%02d%s%s%s%c", stratum_roman(c.stratum), sep, c.klass, dot,
                                  c.division, sep, c.mark, sep, c.form);
    else n = std::snprintf(out, size_t(cap), "%s%s%d%c%02d%s%s", stratum_roman(c.stratum), sep, c.klass, dot, c.division,
                           sep, c.mark);
    return n < 0 ? 0 : (n >= cap ? cap - 1 : n);
}

int call_format(const CallNumber& c, char* out, int cap) { return format_with(c, out, cap, " \xC2\xB7 ", '.'); }
int call_format_ascii(const CallNumber& c, char* out, int cap) { return format_with(c, out, cap, " | ", '.'); }

int shelf_order_cmp(const ShelfKey& a, const ShelfKey& b) {
    int r = cmp_i(a.call.stratum, b.call.stratum);
    if (r) return r;
    r = cmp_i(a.call.klass, b.call.klass);
    if (r) return r;
    r = cmp_i(a.call.division, b.call.division);
    if (r) return r;
    // divergence year: only meaningful in the divergent strata, earliest first
    const bool ad = a.has_div && stratum_has_divergence(a.call.stratum);
    const bool bd = b.has_div && stratum_has_divergence(b.call.stratum);
    if (ad != bd) return ad ? 1 : -1;
    if (ad && bd) {
        r = cmp_i(a.div_year, b.div_year);
        if (r) return r;
    }
    r = std::strncmp(a.call.mark, b.call.mark, 3);
    if (r) return r < 0 ? -1 : 1;
    return cmp_i(a.set_index, b.set_index);
}

bool LayoutRoom::holds(const CallNumber& c) const {
    if (!(strata_mask >> c.stratum & 1u)) return false;
    for (int i = 0; i < nranges; ++i)
        if (ranges[i].klass == c.klass && c.division >= ranges[i].div_lo && c.division <= ranges[i].div_hi) return true;
    return false;
}

bool room_keeps(const LayoutRoom* rooms, int nrooms, int32_t room, const CallNumber& c) {
    for (int i = 0; i < nrooms; ++i)
        if (rooms[i].room == room && rooms[i].holds(c)) return true;
    if (c.form != FORM_SCROLL && c.form != FORM_TABLET) return false;
    for (int i = 0; i < nrooms; ++i)                      // a room that holds it sends its rolls here
        if (!rooms[i].forbidden && rooms[i].special_store == room && rooms[i].holds(c)) return true;
    return false;
}

bool shelf_range_parse(const char* s, ShelfRange* out) {
    if (!s) return false;
    auto num = [](const char*& p, int* v, int* digits) {
        *v = 0; *digits = 0;
        while (*p >= '0' && *p <= '9') { *v = *v * 10 + (*p - '0'); ++p; ++*digits; }
    };
    const char* p = s;
    int k, kd;
    num(p, &k, &kd);
    if (kd != 1) return false;
    ShelfRange r;
    r.klass = int8_t(k);
    if (!*p) { *out = r; return true; }              // a whole class
    auto div = [&](int* d) {
        if (*p != '.') return false;
        ++p;
        int dd;
        num(p, d, &dd);
        if (dd == 1) *d *= 10;                       // ".4" is .40
        return dd == 1 || dd == 2;
    };
    int lo, hi;
    if (!div(&lo)) return false;
    hi = lo;
    if (*p == '-') {
        ++p;
        int k2, kd2;
        num(p, &k2, &kd2);
        if (kd2 != 1 || k2 != k || !div(&hi)) return false;
    }
    if (*p || lo > hi) return false;
    r.div_lo = int16_t(lo);
    r.div_hi = int16_t(hi);
    *out = r;
    return true;
}

int shelf_ranges_parse(const char* s, ShelfRange* out, int cap) {
    if (!s || cap < 1) return 0;
    if (shelf_range_parse(s, out)) return 1;
    const char* dash = std::strchr(s, '-');
    if (!dash) return 0;
    char a[16], b[16];
    const size_t la = size_t(dash - s);
    if (la >= sizeof(a) || std::strlen(dash + 1) >= sizeof(b)) return 0;
    std::memcpy(a, s, la);
    a[la] = 0;
    std::strcpy(b, dash + 1);
    ShelfRange lo, hi;
    if (!shelf_range_parse(a, &lo) || !shelf_range_parse(b, &hi) || lo.klass >= hi.klass) return 0;
    int n = 0;
    for (int k = lo.klass; k <= hi.klass; ++k) {
        if (n >= cap) return 0;
        out[n].klass = int8_t(k);
        out[n].div_lo = k == lo.klass ? lo.div_lo : 0;
        out[n].div_hi = k == hi.klass ? hi.div_hi : 99;
        ++n;
    }
    return n;
}

Destination call_destination(const CallNumber& c, const LayoutRoom* rooms, int nrooms) {
    Destination d;
    if (c.stratum == STRATUM_IV) {                       // rule 1
        d.kind = DEST_FORBIDDEN;
        d.bay = BAY_FORBIDDEN;
        for (int i = 0; i < nrooms; ++i)
            if (rooms[i].forbidden) { d.room = rooms[i].room; break; }
        return d;
    }
    for (int i = 0; i < nrooms; ++i)                      // rule 3: class.division picks the room
        if (!rooms[i].forbidden && rooms[i].holds(c)) { d.room = rooms[i].room; break; }
    if (d.room < 0) return d;                            // DEST_UNKNOWN: no room shelves this class
    if (call_is_oversize(c)) {                            // rule 2: the room's oversize storage
        d.kind = DEST_OVERSIZE;
        d.bay = BAY_OVERSIZE;
        if (c.form == FORM_SCROLL || c.form == FORM_TABLET)  // ... or its special storage, for scrolls and tablets
            for (int i = 0; i < nrooms; ++i)
                if (rooms[i].room == d.room) { if (rooms[i].special_store >= 0) d.room = rooms[i].special_store; break; }
        return d;
    }
    d.kind = DEST_SHELF;                                 // rule 4: stratum picks the bay
    d.bay = c.stratum;
    return d;
}

bool bay_parse(const char* s, int8_t* out) {
    if (!s || !*s) return false;
    if (!std::strcmp(s, "*")) { *out = BAY_ANY; return true; }
    if (!std::strcmp(s, "oversize")) { *out = BAY_OVERSIZE; return true; }
    if (!std::strcmp(s, "forbidden")) { *out = BAY_FORBIDDEN; return true; }
    return parse_stratum(s, out);
}

uint8_t run_state(const ShelfKey* keys, const bool* present, const bool* section_ok, int n) {
    bool ordered = true, full = true, sections = true;
    int last = -1;
    for (int i = 0; i < n; ++i) {
        if (!present[i]) { full = false; continue; }
        if (section_ok && !section_ok[i]) sections = false;
        if (last >= 0 && shelf_order_cmp(keys[last], keys[i]) > 0) ordered = false;
        last = i;
    }
    uint8_t s = 0;
    if (ordered) s |= RUN_ORDERED;
    if (full) s |= RUN_FULL;
    if (ordered && full && sections && n > 0) s |= RUN_COMPLETE;
    return s;
}

bool run_slot_in_order(const ShelfKey* keys, const bool* present, int n, int i) {
    if (i < 0 || i >= n || !present[i]) return false;
    for (int j = i - 1; j >= 0; --j)
        if (present[j]) { if (shelf_order_cmp(keys[j], keys[i]) > 0) return false; break; }
    for (int j = i + 1; j < n; ++j)
        if (present[j]) { if (shelf_order_cmp(keys[i], keys[j]) > 0) return false; break; }
    return true;
}

} // namespace mm
