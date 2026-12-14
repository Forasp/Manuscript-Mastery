#include "slot_rules.h"

#include "catalog.h"

#include <cstdio>
#include <cstring>

namespace mm {

namespace {

bool starts(const char* s, const char* p, const char** rest) {
    const size_t n = std::strlen(p);
    if (std::strncmp(s, p, n)) return false;
    *rest = s + n;
    return true;
}

// Split a call pattern into up to 4 tokens on whitespace / middle dots / '|'.
int split4(const char* s, char tok[4][16]) {
    int n = 0, len = 0;
    for (const unsigned char* p = (const unsigned char*)s;; ++p) {
        const unsigned char c = *p;
        const bool middot = c == 0xC2 && p[1] == 0xB7;
        if (!c || middot || c == ' ' || c == '|' || c == '\t') {
            if (len) { tok[n][len] = 0; ++n; len = 0; }
            if (!c) break;
            if (middot) ++p;
            continue;
        }
        if (n >= 4 || len >= 15) return -1;
        tok[n][len++] = char(c);
    }
    return n;
}

} // namespace

bool slot_rule_parse(const char* s, const Catalog& cat, SlotRule* out, char* err) {
    err[0] = 0;
    SlotRule r;
    const char* rest = nullptr;
    auto bad = [&](const char* why) { std::snprintf(err, 128, "rule \"%s\": %s", s, why); out->kind = RULE_BAD; return false; };
    if (!s || !*s || !std::strcmp(s, "any")) { *out = r; return true; }
    if (starts(s, "shelf:", &rest)) {
        const char* slash = std::strchr(rest, '/');
        const char* slash2 = slash ? std::strchr(slash + 1, '/') : nullptr;
        char room[32] = {};
        const size_t rl = slash ? size_t(slash - rest) : std::strlen(rest);
        if (rl == 0 || rl >= sizeof(room)) return bad("shelf:<room>/<bay>");
        std::memcpy(room, rest, rl);
        r.kind = RULE_SHELF;
        r.room = cat.find_room(room);
        if (r.room < 0) return bad("no such room in the data");
        r.bay = BAY_ANY;
        char bay[16] = {};
        if (slash) {
            const size_t bl = slash2 ? size_t(slash2 - slash - 1) : std::strlen(slash + 1);
            if (bl == 0 || bl >= sizeof(bay)) return bad("bay must be 0, I-IV, oversize, forbidden or *");
            std::memcpy(bay, slash + 1, bl);
        }
        if (slash && !bay_parse(bay, &r.bay)) return bad("bay must be 0, I-IV, oversize, forbidden or *");
        if (slash2) {
            // shelf:<room>/<bay>/<form>[/<class>]: a bay of one class (your timeline's wing: ten class bays)
            const char* slash3 = std::strchr(slash2 + 1, '/');
            char f[4] = {};
            const size_t fl = slash3 ? size_t(slash3 - slash2 - 1) : std::strlen(slash2 + 1);
            if (fl == 0 || fl >= sizeof(f)) return bad("a row's form is o, q, f, s, t, c or *");
            std::memcpy(f, slash2 + 1, fl);
            if (!std::strcmp(f, "*")) r.shelf_form = -1;
            else if (!std::strcmp(f, "o")) r.shelf_form = 0;
            else if (f[0] && !f[1] && std::strchr("qfstc", f[0])) r.shelf_form = int8_t(f[0]);
            else return bad("a row's form is o, q, f, s, t, c or *");
            if (slash3) {                                 // a class (the wing's bays) or a class.division (a landing)
                const char* k = slash3 + 1;
                if (k[0] < '0' || k[0] > '9' || (k[1] && k[1] != '.')) return bad("a bay's class is a digit, or class.division");
                r.klass = int8_t(k[0] - '0');
                if (k[1] == '.') {
                    CallNumber tmp;
                    char probe[32];
                    std::snprintf(probe, sizeof(probe), "0 %s AAA", k);
                    if (!call_parse(probe, &tmp)) return bad("bad division");
                    r.division = tmp.division;
                }
            }
        }
        *out = r;
        return true;
    }
    if (starts(s, "call:", &rest)) {
        char tok[4][16] = {};
        const int n = split4(rest, tok);
        if (n < 1) return bad("call:<stratum> <class.division> <mark> <form>");
        r.kind = RULE_CALL;
        if (std::strcmp(tok[0], "*")) {
            int8_t st;
            if (!bay_parse(tok[0], &st) || st > STRATUM_IV || st < 0) return bad("stratum must be 0, I-IV or *");
            r.stratum = st;
        }
        if (n >= 2 && std::strcmp(tok[1], "*")) {
            const char* t = tok[1];
            if (t[0] < '0' || t[0] > '9') return bad("class must be a digit or *");
            r.klass = int8_t(t[0] - '0');
            if (t[1] == '.' && std::strcmp(t + 2, "*")) {
                CallNumber tmp;
                char probe[32];
                std::snprintf(probe, sizeof(probe), "0 %s AAA", t);
                if (!call_parse(probe, &tmp)) return bad("bad division");
                r.division = tmp.division;
            } else if (t[1] && t[1] != '.') return bad("class must be one digit");
        }
        if (n >= 3 && std::strcmp(tok[2], "*")) {
            if (std::strlen(tok[2]) != 3) return bad("mark must be three letters or *");
            for (int i = 0; i < 3; ++i) {
                char c = tok[2][i];
                if (c >= 'a' && c <= 'z') c = char(c - 32);
                if (c < 'A' || c > 'Z') return bad("mark must be three letters or *");
                r.mark[i] = c;
            }
        }
        if (n >= 4 && std::strcmp(tok[3], "*")) {
            if (!std::strcmp(tok[3], "-") || !std::strcmp(tok[3], "o")) r.form = 0;
            else if (!tok[3][1] && std::strchr("qfstc", tok[3][0])) r.form = int8_t(tok[3][0]);
            else return bad("form must be q, f, s, t, c, - (octavo) or *");
        }
        *out = r;
        return true;
    }
    if (starts(s, "id:", &rest)) {
        if (!*rest) return bad("id:<item id>");
        r.kind = RULE_ID;
        std::snprintf(r.text, sizeof(r.text), "%s", rest);
        if (cat.find_item(r.text) < 0) return bad("no such item in the data");
        *out = r;
        return true;
    }
    if (starts(s, "kind:", &rest)) {
        if (!*rest) return bad("kind:<kind>");
        r.kind = RULE_KIND;
        std::snprintf(r.text, sizeof(r.text), "%s", rest);
        *out = r;
        return true;
    }
    return bad("must start shelf:, call:, id:, kind: or be any");
}

bool slot_rule_accepts(const SlotRule& r, const Catalog& cat, const ItemDef& it) {
    if (r.kind == RULE_SHELF && it.has_call) return slot_rule_accepts(r, cat, it, item_destination(cat, it));
    return slot_rule_accepts(r, cat, it, Destination{});
}
bool slot_rule_accepts(const SlotRule& r, const Catalog& cat, const ItemDef& it, const Destination& known) {
    (void)cat;
    switch (r.kind) {
    case RULE_ANY: return true;
    case RULE_BAD: return false;
    case RULE_ID: return !std::strcmp(r.text, it.id);
    case RULE_KIND: return !std::strcmp(r.text, it.kind);
    case RULE_SHELF: {
        if (!it.has_call) return false;
        const Destination& d = known;
        if (d.kind == DEST_UNKNOWN || d.room != r.room) return false;
        if (r.shelf_form >= 0) {                          // a row cut for one form
            const char f = it.call.form == FORM_CODEX_CASE ? FORM_QUARTO : it.call.form;
            if (f != char(r.shelf_form)) return false;
        }
        if (r.klass >= 0 && it.call.klass != r.klass) return false;
        if (r.division >= 0 && it.call.division != r.division) return false;
        return r.bay == BAY_ANY || r.bay == d.bay;
    }
    case RULE_CALL: {
        if (!it.has_call) return false;
        const CallNumber& c = it.call;
        if (r.stratum >= 0 && c.stratum != r.stratum) return false;
        if (r.klass >= 0 && c.klass != r.klass) return false;
        if (r.division >= 0 && c.division != r.division) return false;
        if (r.mark[0] && std::strncmp(r.mark, c.mark, 3)) return false;
        if (r.form >= 0 && c.form != char(r.form)) return false;
        return true;
    }
    }
    return false;
}

} // namespace mm
