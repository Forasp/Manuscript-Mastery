#include "json.h"

#include <cstdio>
#include <cstring>

namespace mm {

namespace {

struct Parser {
    JDoc& d;
    const char* p;
    const char* end;
    const char* begin;

    bool fail(const char* why) {
        if (!d.error[0]) std::snprintf(d.error, sizeof(d.error), "%s at byte %d", why, int(p - begin));
        return false;
    }
    void ws() {
        while (p < end) {
            if (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') { ++p; continue; }
            // tolerate // line comments: data files are hand-written by designers
            if (*p == '/' && p + 1 < end && p[1] == '/') { while (p < end && *p != '\n') ++p; continue; }
            break;
        }
    }
    int32_t alloc() {
        if (d.count >= d.cap) return -1;
        d.vals[d.count] = JVal{};
        return d.count++;
    }
    bool put_char(char c) {
        if (d.str_used >= d.str_cap) return false;
        d.strs[d.str_used++] = c;
        return true;
    }
    bool put_utf8(uint32_t cp) {
        if (cp < 0x80) return put_char(char(cp));
        if (cp < 0x800) return put_char(char(0xC0 | (cp >> 6))) && put_char(char(0x80 | (cp & 0x3F)));
        if (cp < 0x10000)
            return put_char(char(0xE0 | (cp >> 12))) && put_char(char(0x80 | ((cp >> 6) & 0x3F))) &&
                   put_char(char(0x80 | (cp & 0x3F)));
        return put_char(char(0xF0 | (cp >> 18))) && put_char(char(0x80 | ((cp >> 12) & 0x3F))) &&
               put_char(char(0x80 | ((cp >> 6) & 0x3F))) && put_char(char(0x80 | (cp & 0x3F)));
    }
    static int hexv(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }
    bool string(const char** out) {
        if (p >= end || *p != '"') return fail("expected a string");
        ++p;
        const int32_t start = d.str_used;
        while (p < end && *p != '"') {
            char c = *p++;
            if (c == '\\') {
                if (p >= end) return fail("unterminated escape");
                char e = *p++;
                switch (e) {
                case 'n': c = '\n'; break;
                case 't': c = '\t'; break;
                case 'r': c = '\r'; break;
                case 'b': c = '\b'; break;
                case 'f': c = '\f'; break;
                case 'u': {
                    if (end - p < 4) return fail("short \\u escape");
                    uint32_t cp = 0;
                    for (int i = 0; i < 4; ++i) {
                        int h = hexv(p[i]);
                        if (h < 0) return fail("bad \\u escape");
                        cp = cp * 16 + uint32_t(h);
                    }
                    p += 4;
                    if (!put_utf8(cp)) return fail("string arena full");
                    continue;
                }
                default: c = e; break;   // \" \\ \/
                }
            }
            if (!put_char(c)) return fail("string arena full");
        }
        if (p >= end) return fail("unterminated string");
        ++p;
        if (!put_char('\0')) return fail("string arena full");
        *out = d.strs + start;
        return true;
    }
    bool number(JVal& v) {
        bool neg = false;
        if (*p == '-') { neg = true; ++p; }
        if (p >= end || *p < '0' || *p > '9') return fail("bad number");
        int64_t ip = 0;
        while (p < end && *p >= '0' && *p <= '9') { ip = ip * 10 + (*p - '0'); ++p; }
        int64_t frac = 0, scale = 1000;
        if (p < end && *p == '.') {
            ++p;
            while (p < end && *p >= '0' && *p <= '9') {
                if (scale > 1) { scale /= 10; frac += int64_t(*p - '0') * scale; }
                ++p;
            }
        }
        int exp = 0;
        if (p < end && (*p == 'e' || *p == 'E')) {
            ++p;
            bool eneg = false;
            if (p < end && (*p == '+' || *p == '-')) { eneg = *p == '-'; ++p; }
            while (p < end && *p >= '0' && *p <= '9') { exp = exp * 10 + (*p - '0'); ++p; }
            if (eneg) exp = -exp;
        }
        int64_t m = ip * 1000 + frac;
        for (; exp > 0; --exp) m *= 10;
        for (; exp < 0; ++exp) m /= 10;
        v.type = J_NUM;
        v.milli = neg ? -m : m;
        return true;
    }
    bool value(int32_t* out, int depth) {
        if (depth > 64) return fail("nesting too deep");
        ws();
        if (p >= end) return fail("unexpected end");
        const int32_t i = alloc();
        if (i < 0) return fail("value arena full");
        *out = i;
        const char c = *p;
        if (c == '{' || c == '[') {
            const bool obj = c == '{';
            d.vals[i].type = obj ? J_OBJ : J_ARR;
            ++p;
            ws();
            int32_t prev = -1;
            if (p < end && *p == (obj ? '}' : ']')) { ++p; return true; }
            for (;;) {
                const char* key = nullptr;
                if (obj) {
                    ws();
                    if (!string(&key)) return false;
                    ws();
                    if (p >= end || *p != ':') return fail("expected ':'");
                    ++p;
                }
                int32_t ci = -1;
                if (!value(&ci, depth + 1)) return false;
                d.vals[ci].key = key;
                if (prev < 0) d.vals[i].first = ci; else d.vals[prev].next = ci;
                prev = ci;
                ++d.vals[i].count;
                ws();
                if (p < end && *p == ',') {
                    ++p;
                    ws();
                    if (p < end && *p == (obj ? '}' : ']')) { ++p; return true; }   // trailing comma
                    continue;
                }
                if (p < end && *p == (obj ? '}' : ']')) { ++p; return true; }
                return fail(obj ? "expected ',' or '}'" : "expected ',' or ']'");
            }
        }
        if (c == '"') {
            d.vals[i].type = J_STR;
            return string(&d.vals[i].s);
        }
        if (c == '-' || (c >= '0' && c <= '9')) return number(d.vals[i]);
        if (end - p >= 4 && !std::strncmp(p, "true", 4)) { d.vals[i].type = J_BOOL; d.vals[i].b = true; p += 4; return true; }
        if (end - p >= 5 && !std::strncmp(p, "false", 5)) { d.vals[i].type = J_BOOL; p += 5; return true; }
        if (end - p >= 4 && !std::strncmp(p, "null", 4)) { p += 4; return true; }
        return fail("unexpected character");
    }
};

} // namespace

void json_measure(const char* text, int32_t len, int32_t* vals, int32_t* str_bytes) {
    int64_t v = 1, s = 0;
    for (int32_t i = 0; text && i < len; ++i) {
        const char c = text[i];
        if (c == '"') {                                  // a string or a key: its bytes, then its NUL
            int32_t j = i + 1;
            while (j < len && text[j] != '"') j += (text[j] == '\\' && j + 1 < len) ? 2 : 1;
            s += (j - i - 1) + 1;
            i = j;
        } else if (c == '/' && i + 1 < len && text[i + 1] == '/') {   // a // comment, as ws() skips it
            while (i < len && text[i] != '\n') ++i;
        } else if (c == ',' || c == '{' || c == '[') {
            ++v;
        }
    }
    if (vals) *vals = int32_t(v > 0x7fffffff ? 0x7fffffff : v);
    if (str_bytes) *str_bytes = int32_t(s + 1 > 0x7fffffff ? 0x7fffffff : s + 1);
}

bool json_parse(JDoc& doc, const char* text, int32_t len) {
    doc.count = 0;
    doc.str_used = 0;
    doc.error[0] = 0;
    doc.root = -1;
    if (!doc.vals || !doc.strs || !text) {
        std::snprintf(doc.error, sizeof(doc.error), "no arena");
        return false;
    }
    Parser ps{ doc, text, text + len, text };
    // a UTF-8 byte-order mark is not an error, just noise
    if (len >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) ps.p += 3;
    if (!ps.value(&doc.root, 0)) return false;
    ps.ws();
    if (ps.p != ps.end) return ps.fail("trailing characters");
    return true;
}

const JVal* JDoc::get(const JVal* obj, const char* key) const {
    if (!obj || obj->type != J_OBJ) return nullptr;
    for (const JVal* c = first(obj); c; c = next(c))
        if (c->key && !std::strcmp(c->key, key)) return c;
    return nullptr;
}

const JVal* JDoc::child(const JVal* arr, int32_t i) const {
    if (!arr || (arr->type != J_ARR && arr->type != J_OBJ)) return nullptr;
    const JVal* c = first(arr);
    for (; c && i > 0; --i) c = next(c);
    return c;
}

const char* JDoc::str(const JVal* obj, const char* key, const char* fallback) const {
    const JVal* v = get(obj, key);
    return (v && v->type == J_STR) ? v->s : fallback;
}

int64_t JDoc::num(const JVal* obj, const char* key, int64_t fallback) const {
    const JVal* v = get(obj, key);
    return (v && v->type == J_NUM) ? v->milli / 1000 : fallback;
}

int64_t JDoc::milli(const JVal* obj, const char* key, int64_t fallback) const {
    const JVal* v = get(obj, key);
    return (v && v->type == J_NUM) ? v->milli : fallback;
}

bool JDoc::flag(const JVal* obj, const char* key, bool fallback) const {
    const JVal* v = get(obj, key);
    if (!v) return fallback;
    if (v->type == J_BOOL) return v->b;
    if (v->type == J_NUM) return v->milli != 0;
    return fallback;
}

} // namespace mm
