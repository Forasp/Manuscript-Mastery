// Rich text: markup → paragraphs → lines → pages. See rich_text.h for the model and the markup.
#include "rich_text.h"

#include <cstdlib>
#include <cstring>

namespace bliss {

// ---- the fallback measurer -------------------------------------------------------------
// Deterministic advances by character class (em fractions), so a layout with no host font still
// breaks lines where a proportional font roughly would, and every machine agrees.
static float approx_advance(u32 cp) {
    if (cp == ' ' || cp == 0xA0) return 0.28f;
    if (cp < 0x80) {
        const char c = char(cp);
        if (std::strchr("il.,:;'!|jI`", c)) return 0.27f;
        if (c == 'm' || c == 'w') return 0.78f;
        if (c == 'M' || c == 'W') return 0.86f;
        if (c >= 'A' && c <= 'Z') return 0.66f;
        if (c >= '0' && c <= '9') return 0.55f;
        if (c == '-') return 0.33f;
        return 0.52f;
    }
    if (cp == 0xAD) return 0.f;                       // a soft hyphen is invisible
    return 0.6f;
}
static u32 utf8_decode(const char* s, int len, int* i) {
    const u8 c = u8(s[*i]);
    int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
    if (*i + n > len) n = 1;
    u32 cp = n == 1 ? c : n == 2 ? (c & 0x1Fu) : n == 3 ? (c & 0x0Fu) : (c & 0x07u);
    for (int k = 1; k < n; ++k) cp = (cp << 6) | (u8(s[*i + k]) & 0x3Fu);
    *i += n;
    return cp;
}
float rich_measure_approx(const RichFont& f, const char* s, int len, void*) {
    float em = 0.f;
    int chars = 0;
    for (int i = 0; i < len; ++chars) em += approx_advance(utf8_decode(s, len, &i));
    float k = f.size;
    if (f.weight >= 600) k *= 1.06f;
    if (f.italic) k *= 0.98f;
    const float w = em * k + f.spacing * float(chars);
    return w > 0.f ? w : 0.f;
}

const RichIcon* RichLayout::icon_at(int byte) const {
    for (const RichIcon& ic : icons) if (ic.byte == byte) return &ic;
    return nullptr;
}

int RichLayout::link_at(int page, float x, float y) const {
    if (links.empty() || page < 0 || page >= int(pages.size())) return -1;
    for (int k = pages[usize(page)].frag_begin; k < pages[usize(page)].frag_end; ++k) {
        const RichFrag& f = frags[usize(k)];
        if (f.style < 0 || f.style >= int(styles.size())) continue;
        const RichStyle& st = styles[usize(f.style)];
        if (st.link < 0) continue;
        // (the glyphs' box: the size in force above the baseline, a quarter of it below; a little to spare at the ends)
        if (x >= f.x - 1.f && x <= f.x + f.w + 1.f && y >= f.y - st.size && y <= f.y + st.size * 0.3f) return st.link;
    }
    return -1;
}

// the object replacement character (U+FFFC, EF BF BC) an inline icon stands as in the plain text
static bool is_icon_bytes(const char* s, int n) {
    return n == 3 && u8(s[0]) == 0xEF && u8(s[1]) == 0xBF && u8(s[2]) == 0xBC;
}

int RichLayout::page_of_byte(int byte) const {
    int lo = 0, hi = int(pages.size()) - 1;
    if (hi <= 0) return 0;
    while (lo < hi) {                                   // the last page that starts at or before it
        const int mid = (lo + hi + 1) / 2;
        if (pages[size_t(mid)].byte_begin <= byte) lo = mid; else hi = mid - 1;
    }
    return lo;
}

namespace {

// ---- attributes ------------------------------------------------------------------------
struct Inline {
    bool has_b = false, b = false, has_i = false, i = false, has_u = false, u = false;
    bool has_size = false, size_pct = false; float size = 0.f;
    bool has_color = false; float rgba[4] = { 1, 1, 1, 1 };
    bool has_font = false; std::string font;
    bool has_w = false; int w = 400;
    bool has_ls = false; float ls = 0.f;
};
struct ParaAttrs {
    bool has_align = false; int align = RICH_LEFT;
    bool has_indent = false; float indent = 0.f;
    bool has_before = false; float before = 0.f;
    bool has_after = false; float after = 0.f;
    bool has_lh = false; float lh = 1.3f;
    bool has_drop = false; int drop = 0;
    bool has_dropcolor = false; float dropcolor[4] = { 1, 1, 1, 1 };
    bool has_dropfont = false; std::string dropfont;
    bool has_keep = false; bool keep = true;
    bool has_keep_next = false; bool keep_next = false;
};

inline bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r'; }
inline int hexv(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}
bool parse_color(const char* s, int n, float out[4]) {
    if (n > 0 && s[0] == '#') { ++s; --n; }
    int v[8]; if (n != 3 && n != 4 && n != 6 && n != 8) return false;
    for (int k = 0; k < n; ++k) if ((v[k] = hexv(s[k])) < 0) return false;
    if (n <= 4) {
        for (int k = 0; k < 3; ++k) out[k] = float(v[k] * 17) / 255.f;
        out[3] = n == 4 ? float(v[3] * 17) / 255.f : 1.f;
    } else {
        for (int k = 0; k < 3; ++k) out[k] = float(v[2 * k] * 16 + v[2 * k + 1]) / 255.f;
        out[3] = n == 8 ? float(v[6] * 16 + v[7]) / 255.f : 1.f;
    }
    return true;
}
bool keyis(const char* k, int kn, const char* lit) { return int(std::strlen(lit)) == kn && !std::strncmp(k, lit, size_t(kn)); }
float num(const char* s, int n) { std::string t(s, size_t(n)); return float(std::atof(t.c_str())); }

// One key[=value] pair into the two attribute sets. Unknown keys are ignored.
void apply_pair(const char* k, int kn, const char* v, int vn, Inline* in, ParaAttrs* pa) {
    if (in) {
        if (keyis(k, kn, "b")) { in->has_b = true; in->b = !(vn == 1 && v[0] == '0'); return; }
        if (keyis(k, kn, "i")) { in->has_i = true; in->i = !(vn == 1 && v[0] == '0'); return; }
        if (keyis(k, kn, "u")) { in->has_u = true; in->u = !(vn == 1 && v[0] == '0'); return; }
        if (keyis(k, kn, "size") && vn > 0) {
            in->has_size = true; in->size_pct = v[vn - 1] == '%';
            in->size = num(v, in->size_pct ? vn - 1 : vn); return;
        }
        if (keyis(k, kn, "color") && parse_color(v, vn, in->rgba)) { in->has_color = true; return; }
        if (keyis(k, kn, "font")) { in->has_font = true; in->font.assign(v, size_t(vn)); return; }
        if (keyis(k, kn, "w") && vn > 0) { in->has_w = true; in->w = int(num(v, vn)); return; }
        if (keyis(k, kn, "ls") && vn > 0) { const float q = num(v, vn); in->has_ls = true; in->ls = q < -0.5f ? -0.5f : q > 2.f ? 2.f : q; return; }
    }
    if (pa) {
        if (keyis(k, kn, "align")) {
            pa->has_align = true;
            pa->align = keyis(v, vn, "center") ? RICH_CENTER : keyis(v, vn, "right") ? RICH_RIGHT
                      : keyis(v, vn, "justify") ? RICH_JUSTIFY : RICH_LEFT;
            return;
        }
        if (keyis(k, kn, "indent")) { pa->has_indent = true; pa->indent = num(v, vn); return; }
        if (keyis(k, kn, "before")) { pa->has_before = true; pa->before = num(v, vn); return; }
        if (keyis(k, kn, "after")) { pa->has_after = true; pa->after = num(v, vn); return; }
        if (keyis(k, kn, "lh")) { pa->has_lh = true; pa->lh = num(v, vn); return; }
        if (keyis(k, kn, "drop")) { pa->has_drop = true; pa->drop = int(num(v, vn)); return; }
        if (keyis(k, kn, "dropcolor") && parse_color(v, vn, pa->dropcolor)) { pa->has_dropcolor = true; return; }
        if (keyis(k, kn, "dropfont")) { pa->has_dropfont = true; pa->dropfont.assign(v, size_t(vn)); return; }
        if (keyis(k, kn, "keep")) { pa->has_keep = true; pa->keep = !(vn == 1 && v[0] == '0'); return; }
        if (keyis(k, kn, "keep_next")) { pa->has_keep_next = true; pa->keep_next = !(vn == 1 && v[0] == '0'); return; }
    }
}
// "key=value key2=\"quoted value\" b" into the attribute sets.
void parse_attrs(const char* s, int n, Inline* in, ParaAttrs* pa) {
    int i = 0;
    while (i < n) {
        while (i < n && is_space(s[i])) ++i;
        const int k0 = i;
        while (i < n && !is_space(s[i]) && s[i] != '=') ++i;
        const int kn = i - k0;
        if (!kn) { ++i; continue; }
        const char* v = ""; int vn = 0;
        if (i < n && s[i] == '=') {
            ++i;
            if (i < n && (s[i] == '"' || s[i] == '\'')) {
                const char q = s[i++]; const int v0 = i;
                while (i < n && s[i] != q) ++i;
                v = s + v0; vn = i - v0; if (i < n) ++i;
            } else {
                const int v0 = i;
                while (i < n && !is_space(s[i])) ++i;
                v = s + v0; vn = i - v0;
            }
        }
        apply_pair(s + k0, kn, v, vn, in, pa);
    }
}
void merge_para(ParaAttrs& into, const ParaAttrs& p) {
    if (p.has_align) { into.has_align = true; into.align = p.align; }
    if (p.has_indent) { into.has_indent = true; into.indent = p.indent; }
    if (p.has_before) { into.has_before = true; into.before = p.before; }
    if (p.has_after) { into.has_after = true; into.after = p.after; }
    if (p.has_lh) { into.has_lh = true; into.lh = p.lh; }
    if (p.has_drop) { into.has_drop = true; into.drop = p.drop; }
    if (p.has_dropcolor) { into.has_dropcolor = true; for (int k = 0; k < 4; ++k) into.dropcolor[k] = p.dropcolor[k]; }
    if (p.has_dropfont) { into.has_dropfont = true; into.dropfont = p.dropfont; }
    if (p.has_keep) { into.has_keep = true; into.keep = p.keep; }
    if (p.has_keep_next) { into.has_keep_next = true; into.keep_next = p.keep_next; }
}

// ---- the parse -------------------------------------------------------------------------
struct Seg { int style, start, len; };
enum : u8 { IT_TEXT = 0, IT_BREAK = 1 };
struct Item { u8 kind; int style, start, len; };
struct Para {
    ParaAttrs pa;
    Inline base;                 // a named paragraph style's inline attributes
    bool page_break = false;
    std::vector<Item> items;
};

struct Builder {
    const RichBase& base;
    const RichStyleSheet* sheet;
    RichLayout& out;
    std::vector<Para> paras;
    struct Frame { std::string tag; Inline in; int link = -1; };
    std::vector<Frame> stack;
    bool pending_break = false;
    bool space_pending = false;  // a collapsed run of white space waits to be written
    bool para_open = false;

    Builder(const RichBase& b, const RichStyleSheet* s, RichLayout& o) : base(b), sheet(s), out(o) {}

    int family_index(const std::string& f) {
        for (size_t k = 0; k < out.families.size(); ++k) if (out.families[k] == f) return int(k);
        out.families.push_back(f);
        return int(out.families.size()) - 1;
    }
    void apply_inline(const Inline& in, RichStyle& st) {
        if (in.has_b) st.weight = in.b ? 700 : 400;
        if (in.has_w) st.weight = in.w < 100 ? 100 : in.w > 900 ? 900 : in.w;
        if (in.has_i) st.italic = in.i;
        if (in.has_ls) st.spacing = in.ls;
        if (in.has_u) st.underline = in.u;
        if (in.has_size && in.size > 0.f) st.size = in.size_pct ? st.size * in.size / 100.f : in.size;
        if (st.size < 1.f) st.size = 1.f;
        if (in.has_color) { st.r = in.rgba[0]; st.g = in.rgba[1]; st.b = in.rgba[2]; st.a = in.rgba[3]; }
        if (in.has_font) st.family = family_index(in.font);
    }
    RichStyle base_style() const {
        RichStyle st;
        st.family = 0; st.size = base.size; st.weight = base.weight; st.italic = base.italic;
        st.r = base.r; st.g = base.g; st.b = base.b; st.a = base.a;
        return st;
    }
    int intern(const RichStyle& st) {
        for (size_t k = 0; k < out.styles.size(); ++k) {
            const RichStyle& o = out.styles[k];
            if (o.family == st.family && o.size == st.size && o.weight == st.weight && o.italic == st.italic &&
                o.underline == st.underline && o.spacing == st.spacing && o.r == st.r && o.g == st.g && o.b == st.b && o.a == st.a &&
                o.link == st.link)
                return int(k);
        }
        out.styles.push_back(st);
        return int(out.styles.size()) - 1;
    }
    int current_style() {
        RichStyle st = base_style();
        if (!paras.empty()) apply_inline(paras.back().base, st);
        for (const Frame& f : stack) { apply_inline(f.in, st); if (f.link >= 0) st.link = f.link; }
        return intern(st);
    }
    Para& para() {
        if (!para_open) {
            paras.emplace_back();
            paras.back().page_break = pending_break;
            pending_break = false;
            para_open = true;
            space_pending = false;
            if (paras.size() > 1) out.plain.push_back('\n');   // paragraphs are separated in the plain text
        }
        return paras.back();
    }
    void end_para() { para_open = false; space_pending = false; }
    // one code point of visible text (already decoded from markup/entities)
    void put(const char* bytes, int n) {
        Para& p = para();
        if (space_pending) {
            space_pending = false;
            emit(p, " ", 1);
        }
        emit(p, bytes, n);
    }
    void emit(Para& p, const char* bytes, int n) {
        const int st = current_style();
        const int at = int(out.plain.size());
        out.plain.append(bytes, size_t(n));
        if (!p.items.empty() && p.items.back().kind == IT_TEXT && p.items.back().style == st &&
            p.items.back().start + p.items.back().len == at) { p.items.back().len += n; return; }
        p.items.push_back({ IT_TEXT, st, at, n });
    }
    // an inline icon: one U+FFFC in the plain text, recorded with its sprite
    void put_icon(const std::string& name, float scale, float px, bool tint) {
        Para& p = para();
        if (space_pending) { space_pending = false; emit(p, " ", 1); }
        RichIcon ic;
        ic.byte = int(out.plain.size());
        ic.name = name;
        ic.scale = scale > 0.05f ? (scale < 20.f ? scale : 20.f) : 1.f;
        ic.px = px > 0.f ? (px < 2000.f ? px : 2000.f) : 0.f;
        ic.tint = tint;
        out.icons.push_back(ic);
        emit(p, "\xEF\xBF\xBC", 3);
    }
    // <icon=NAME key=value ...>: the name (quotes allowed), then scale= and tint=
    void icon_tag(const char* s, int n) {
        int i = 0;
        if (i < n && s[i] == '=') ++i;
        while (i < n && is_space(s[i])) ++i;
        std::string name;
        if (i < n && (s[i] == '"' || s[i] == '\'')) {
            const char q = s[i++];
            while (i < n && s[i] != q) name.push_back(s[i++]);
            if (i < n) ++i;
        } else while (i < n && !is_space(s[i])) name.push_back(s[i++]);
        float scale = 1.f, px = 0.f; bool tint = true;
        while (i < n) {
            while (i < n && is_space(s[i])) ++i;
            const int k0 = i;
            while (i < n && s[i] != '=' && !is_space(s[i])) ++i;
            const int kn = i - k0;
            if (i < n && s[i] == '=') {
                ++i;
                const int v0 = i;
                while (i < n && !is_space(s[i])) ++i;
                if (keyis(s + k0, kn, "scale")) scale = num(s + v0, i - v0);
                else if (keyis(s + k0, kn, "size")) {          // size=20 (px) or size=120% (of the size in force)
                    const int vn = i - v0;
                    if (vn > 1 && s[v0 + vn - 1] == '%') scale = num(s + v0, vn - 1) / 100.f;
                    else px = num(s + v0, vn);
                }
                else if (keyis(s + k0, kn, "tint")) tint = num(s + v0, i - v0) != 0.f;
            }
        }
        if (!name.empty()) put_icon(name, scale, px, tint);
    }
    void space() {
        // white space collapses to one, and none at the start of a paragraph or after a break
        if (!para_open) return;
        const Para& p = paras.back();
        if (p.items.empty() || p.items.back().kind == IT_BREAK) return;
        space_pending = true;
    }
    void line_break() {
        Para& p = para();
        space_pending = false;
        const int at = int(out.plain.size());
        out.plain.push_back('\n');
        p.items.push_back({ IT_BREAK, current_style(), at, 1 });
    }
    void open_para_tag(const char* attrs, int n) {
        // <p> starts a paragraph: close an open one that has content
        if (para_open && !paras.back().items.empty()) end_para();
        Para& p = para();
        // <p=name ...>: the name, then attributes that override it
        int i = 0;
        if (n > 0 && attrs[0] == '=') {
            int j = 1;
            while (j < n && !is_space(attrs[j])) ++j;
            if (sheet) if (const char* def = sheet->lookup(attrs + 1, j - 1)) parse_attrs(def, int(std::strlen(def)), &p.base, &p.pa);
            i = j;
        }
        ParaAttrs over; Inline inl;
        parse_attrs(attrs + i, n - i, &inl, &over);
        merge_para(p.pa, over);
        // inline attributes written on the <p> become the paragraph's own base
        Inline& b = p.base;
        if (inl.has_b) { b.has_b = true; b.b = inl.b; }
        if (inl.has_i) { b.has_i = true; b.i = inl.i; }
        if (inl.has_u) { b.has_u = true; b.u = inl.u; }
        if (inl.has_size) { b.has_size = true; b.size = inl.size; b.size_pct = inl.size_pct; }
        if (inl.has_color) { b.has_color = true; for (int k = 0; k < 4; ++k) b.rgba[k] = inl.rgba[k]; }
        if (inl.has_font) { b.has_font = true; b.font = inl.font; }
        if (inl.has_w) { b.has_w = true; b.w = inl.w; }
        if (inl.has_ls) { b.has_ls = true; b.ls = inl.ls; }
    }
    void push_frame(const char* tag, int tn, const char* rest, int rn) {
        Frame f; f.tag.assign(tag, size_t(tn));
        if (keyis(tag, tn, "b")) { f.in.has_b = true; f.in.b = true; }
        else if (keyis(tag, tn, "i")) { f.in.has_i = true; f.in.i = true; }
        else if (keyis(tag, tn, "u")) { f.in.has_u = true; f.in.u = true; }
        else if (keyis(tag, tn, "s")) {
            // <s=name>
            const char* v = rest; int vn = rn;
            if (vn > 0 && v[0] == '=') { ++v; --vn; }
            while (vn > 0 && is_space(v[vn - 1])) --vn;
            if (sheet) if (const char* def = sheet->lookup(v, vn)) parse_attrs(def, int(std::strlen(def)), &f.in, nullptr);
        } else {
            // <size=..> <color=..> <font=..> <w=..>: the tag's own value
            const char* v = rest; int vn = rn;
            if (vn > 0 && v[0] == '=') { ++v; --vn; }
            while (vn > 0 && is_space(v[vn - 1])) --vn;
            if (vn >= 2 && (v[0] == '"' || v[0] == '\'') && v[vn - 1] == v[0]) { ++v; vn -= 2; }
            apply_pair(tag, tn, v, vn, &f.in, nullptr);
        }
        stack.push_back(f);
    }
    // <a href=URL> / <a=URL>: a link span, in the sheet's "link" style or underlined in a link blue
    void open_link(const char* s, int n) {
        int i = 0;
        while (i < n && is_space(s[i])) ++i;
        if (i < n && s[i] == '=') ++i;
        else if (n - i >= 4 && !std::strncmp(s + i, "href", 4)) {
            i += 4;
            while (i < n && is_space(s[i])) ++i;
            if (i < n && s[i] == '=') ++i;
        }
        while (i < n && is_space(s[i])) ++i;
        std::string v;
        if (i < n && (s[i] == '"' || s[i] == '\'')) { const char q = s[i++]; while (i < n && s[i] != q) v.push_back(s[i++]); }
        else while (i < n && !is_space(s[i])) v.push_back(s[i++]);
        Frame f; f.tag = "a";
        if (const char* def = sheet ? sheet->lookup("link", 4) : nullptr) parse_attrs(def, int(std::strlen(def)), &f.in, nullptr);
        else { f.in.has_u = true; f.in.u = true; f.in.has_color = true;
               f.in.rgba[0] = 0x4f / 255.f; f.in.rgba[1] = 0x8e / 255.f; f.in.rgba[2] = 0xf7 / 255.f; f.in.rgba[3] = 1.f; }
        f.link = int(out.links.size());
        out.links.push_back(v);
        stack.push_back(f);
    }
    void pop_frame(const char* tag, int tn) {
        for (int k = int(stack.size()) - 1; k >= 0; --k)
            if (keyis(tag, tn, stack[size_t(k)].tag.c_str()) && int(stack[size_t(k)].tag.size()) == tn) {
                stack.erase(stack.begin() + k);
                return;
            }
    }
    // A tag at s[0] == '<'. Returns the bytes consumed, or 0 when it is not a known tag (the '<'
    // is then literal text).
    int tag(const char* s, int n) {
        int e = 1;
        while (e < n && s[e] != '>' && s[e] != '<' && s[e] != '\n') ++e;
        if (e >= n || s[e] != '>') return 0;
        const char* body = s + 1; int bn = e - 1;
        const bool close = bn > 0 && body[0] == '/';
        if (close) { ++body; --bn; }
        int tn = 0;
        while (tn < bn && body[tn] != '=' && !is_space(body[tn])) ++tn;
        const char* t = body;
        auto known = [&](const char* lit) { return keyis(t, tn, lit); };
        const bool inline_tag = known("b") || known("i") || known("u") || known("size") || known("color") ||
                                known("font") || known("w") || known("s");
        if (close) {
            if (inline_tag || known("a")) { pop_frame(t, tn); return e + 1; }
            if (known("p")) { end_para(); return e + 1; }
            return 0;
        }
        if (inline_tag) { push_frame(t, tn, body + tn, bn - tn); return e + 1; }
        if (known("a")) { open_link(body + tn, bn - tn); return e + 1; }
        if (known("icon") || known("img")) { icon_tag(body + tn, bn - tn); return e + 1; }
        if (known("p")) { open_para_tag(body + tn, bn - tn); return e + 1; }
        if (known("br") || known("br/")) { line_break(); return e + 1; }
        if (known("pagebreak") || known("pagebreak/")) { end_para(); pending_break = true; return e + 1; }
        return 0;
    }
    // An entity at s[0] == '&'. Returns bytes consumed (0 = literal '&').
    int entity(const char* s, int n) {
        int e = 1;
        while (e < n && e < 12 && s[e] != ';') ++e;
        if (e >= n || s[e] != ';') return 0;
        const char* b = s + 1; const int bn = e - 1;
        u32 cp = 0;
        if (keyis(b, bn, "lt")) cp = '<'; else if (keyis(b, bn, "gt")) cp = '>';
        else if (keyis(b, bn, "amp")) cp = '&'; else if (keyis(b, bn, "quot")) cp = '"';
        else if (keyis(b, bn, "nbsp")) cp = 0xA0; else if (keyis(b, bn, "shy")) cp = 0xAD;
        else if (bn > 1 && b[0] == '#') {
            cp = (b[1] == 'x' || b[1] == 'X') ? u32(std::strtoul(std::string(b + 2, size_t(bn - 2)).c_str(), nullptr, 16))
                                              : u32(std::strtoul(std::string(b + 1, size_t(bn - 1)).c_str(), nullptr, 10));
            if (cp == 0 || cp > 0x10FFFF) return 0;
        } else return 0;
        char buf[4]; int k = 0;
        if (cp < 0x80) buf[k++] = char(cp);
        else if (cp < 0x800) { buf[k++] = char(0xC0 | (cp >> 6)); buf[k++] = char(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { buf[k++] = char(0xE0 | (cp >> 12)); buf[k++] = char(0x80 | ((cp >> 6) & 0x3F)); buf[k++] = char(0x80 | (cp & 0x3F)); }
        else { buf[k++] = char(0xF0 | (cp >> 18)); buf[k++] = char(0x80 | ((cp >> 12) & 0x3F)); buf[k++] = char(0x80 | ((cp >> 6) & 0x3F)); buf[k++] = char(0x80 | (cp & 0x3F)); }
        put(buf, k);
        return e + 1;
    }
    void run(const char* s) {
        const int n = int(std::strlen(s));
        int i = 0;
        while (i < n) {
            const char c = s[i];
            if (c == '<') { const int k = tag(s + i, n - i); if (k) { i += k; continue; } put(s + i, 1); ++i; continue; }
            if (c == '&') { const int k = entity(s + i, n - i); if (k) { i += k; continue; } put(s + i, 1); ++i; continue; }
            if (c == '\f') { end_para(); pending_break = true; ++i; continue; }
            if (c == '\n') {
                // a blank line (only white space between two newlines) ends the paragraph
                int j = i + 1;
                while (j < n && is_space(s[j])) ++j;
                if (j < n && s[j] == '\n') {
                    while (j < n && (s[j] == '\n' || is_space(s[j]))) ++j;
                    end_para();
                    i = j;
                    continue;
                }
                if (para_open) line_break();
                ++i;
                continue;
            }
            if (is_space(c)) { space(); ++i; continue; }
            int k = i; utf8_decode(s, n, &k);
            put(s + i, k - i);
            i = k;
        }
    }
};

// ---- measuring ---------------------------------------------------------------------------
struct Measurer {
    const RichLayout& L;
    RichMeasureFn fn; void* user;
    std::vector<float> space_w, hyphen_w;   // per style, -1 = not measured
    float width(int style, const char* s, int n) {
        const RichStyle& st = L.styles[size_t(style)];
        if (is_icon_bytes(s, n)) {                       // an inline icon: a square, scale x the size in force
            const RichIcon* ic = L.icon_at(int(s - L.plain.data()));
            return ic ? ic->size(st.size) : st.size;
        }
        RichFont f{ L.families[size_t(st.family)].c_str(), st.size, st.weight, st.italic, st.spacing * st.size };
        float w = fn ? fn(f, s, n, user) : -1.f;
        if (!(w >= 0.f)) w = rich_measure_approx(f, s, n, nullptr);
        return w;
    }
    float space(int style) {
        if (space_w.size() <= size_t(style)) space_w.resize(size_t(style) + 1, -1.f);
        if (space_w[size_t(style)] < 0.f) space_w[size_t(style)] = width(style, " ", 1);
        return space_w[size_t(style)];
    }
    // the size a segment makes its line (an icon scaled past its text, its own)
    float size_of(int style, int start, int len) const {
        const float z = L.styles[size_t(style)].size;
        if (is_icon_bytes(L.plain.data() + start, len)) if (const RichIcon* ic = L.icon_at(start)) return ic->size(z) > z ? ic->size(z) : z;
        return z;
    }
    float hyphen(int style) {
        if (hyphen_w.size() <= size_t(style)) hyphen_w.resize(size_t(style) + 1, -1.f);
        if (hyphen_w[size_t(style)] < 0.f) hyphen_w[size_t(style)] = width(style, "-", 1);
        return hyphen_w[size_t(style)];
    }
};

// A CHUNK is what a line may not break inside: a word (possibly in several styles), or the
// piece of one up to a hyphen or a soft hyphen.
struct Chunk {
    std::vector<Seg> segs;
    std::vector<float> seg_w;
    float w = 0.f;
    float glue = 0.f; int glue_style = -1;  // the space after it, if any
    bool soft = false;                      // it ends at a soft hyphen
    float soft_w = 0.f;
    bool forced = false;                    // a line break follows it
    float size = 0.f;                       // the largest size in it
};
struct Line { int c0, c1; float natural; int glues; float size; bool last; bool hyphen; };

void chunks_of(const Para& p, const RichLayout& L, Measurer& M, std::vector<Chunk>& out) {
    out.clear();
    Chunk cur;
    auto seg_add = [&](int style, int start, int len) {
        if (len <= 0) return;
        if (!cur.segs.empty() && cur.segs.back().style == style && cur.segs.back().start + cur.segs.back().len == start &&
            !is_icon_bytes(L.plain.data() + cur.segs.back().start, cur.segs.back().len))
            cur.segs.back().len += len;
        else cur.segs.push_back({ style, start, len });
    };
    auto finish = [&]() {
        if (cur.segs.empty() && !cur.forced) { cur = Chunk(); return; }
        cur.w = 0.f; cur.size = 0.f;
        cur.seg_w.clear();
        for (const Seg& s : cur.segs) {
            const float w = M.width(s.style, L.plain.data() + s.start, s.len);
            cur.seg_w.push_back(w);
            cur.w += w;
            const float z = M.size_of(s.style, s.start, s.len);
            if (z > cur.size) cur.size = z;
        }
        if (cur.soft && !cur.segs.empty()) cur.soft_w = M.hyphen(cur.segs.back().style);
        out.push_back(cur);
        cur = Chunk();
    };
    for (const Item& it : p.items) {
        if (it.kind == IT_BREAK) {
            if (!cur.segs.empty()) { cur.forced = true; finish(); }
            else if (!out.empty() && !out.back().forced) { out.back().forced = true; out.back().glue = 0.f; }
            else { Chunk c; c.forced = true; c.size = L.styles[size_t(it.style)].size; out.push_back(c); }   // an empty line
            continue;
        }
        const char* s = L.plain.data();
        int i = it.start;
        const int end = it.start + it.len;
        int run = i;                                    // start of the pending bytes in this item
        while (i < end) {
            int k = i;
            const u32 cp = utf8_decode(s, end, &k);
            if (cp == ' ') {
                seg_add(it.style, run, i - run);
                if (!cur.segs.empty()) { cur.glue_style = it.style; cur.glue = M.space(it.style); finish(); }
                run = k;
            } else if (cp == 0xFFFC && L.icon_at(i)) {     // an inline icon: a segment of its own
                seg_add(it.style, run, i - run);
                cur.segs.push_back({ it.style, i, k - i });
                run = k;
            } else if (cp == 0xAD) {                     // soft hyphen: a break point, never drawn
                seg_add(it.style, run, i - run);
                if (!cur.segs.empty()) { cur.soft = true; finish(); }
                run = k;
            } else if (cp == '-' || cp == 0x2013 || cp == 0x2014) {
                seg_add(it.style, run, k - run);         // the dash stays on this line
                finish();
                run = k;
            }
            i = k;
        }
        seg_add(it.style, run, end - run);
    }
    finish();
}

// Split chunk c so its first part fits `avail`: by code points, at least one. False when it
// could not be split (one code point), and the caller lets it overflow.
bool split_chunk(std::vector<Chunk>& cs, size_t c, float avail, const RichLayout& L, Measurer& M) {
    Chunk& ch = cs[c];
    // walk code points across the segments until the width passes avail
    float w = 0.f;
    for (size_t si = 0; si < ch.segs.size(); ++si) {
        const Seg sg = ch.segs[si];
        const char* s = L.plain.data();
        int i = sg.start;
        const int end = sg.start + sg.len;
        while (i < end) {
            int k = i; utf8_decode(s, end, &k);
            const float wi = M.width(sg.style, s + sg.start, k - sg.start);
            const bool first = si == 0 && i == sg.start;
            if (!first && w + wi > avail) {
                // break before byte i of segment si
                Chunk a, b;
                a.segs.assign(ch.segs.begin(), ch.segs.begin() + long(si));
                if (i > sg.start) a.segs.push_back({ sg.style, sg.start, i - sg.start });
                b.segs.push_back({ sg.style, i, end - i });
                b.segs.insert(b.segs.end(), ch.segs.begin() + long(si) + 1, ch.segs.end());
                b.glue = ch.glue; b.glue_style = ch.glue_style; b.soft = ch.soft; b.forced = ch.forced;
                auto measure = [&](Chunk& x) {
                    x.w = 0.f; x.size = 0.f; x.seg_w.clear();
                    for (const Seg& q : x.segs) {
                        const float qw = M.width(q.style, L.plain.data() + q.start, q.len);
                        x.seg_w.push_back(qw); x.w += qw;
                        const float z = M.size_of(q.style, q.start, q.len);
                        if (z > x.size) x.size = z;
                    }
                    if (x.soft && !x.segs.empty()) x.soft_w = M.hyphen(x.segs.back().style);
                };
                measure(a); measure(b);
                cs[c] = a;
                cs.insert(cs.begin() + long(c) + 1, b);
                return true;
            }
            i = k;
            if (i >= end) w += M.width(sg.style, s + sg.start, sg.len);
        }
    }
    return false;
}

} // namespace

void rich_layout(const char* markup, const RichBase& base, float box_w, float box_h,
                 const RichStyleSheet* sheet, RichMeasureFn measure, void* user, RichLayout& out) {
    out.plain.clear(); out.icons.clear(); out.families.clear(); out.styles.clear(); out.frags.clear(); out.pages.clear();
    out.families.push_back(base.family);
    Builder B(base, sheet, out);
    B.run(markup ? markup : "");
    // the node's own first-paragraph drop cap
    if (base.drop_lines >= 2 && !B.paras.empty() && !B.paras[0].pa.has_drop) {
        B.paras[0].pa.has_drop = true; B.paras[0].pa.drop = base.drop_lines;
    }
    if (box_w < 1.f) box_w = 1.f;
    if (box_h < 1.f) box_h = 1.f;

    Measurer M{ out, measure, user, {}, {} };
    RichPage page;
    page.byte_begin = 0;
    float y = 0.f;
    int line_on_page = 0;
    bool page_has = false;
    auto new_page = [&]() {
        page.frag_end = int(out.frags.size());
        page.lines = line_on_page;
        if (page.frag_end > page.frag_begin) page.byte_end = out.frags.back().start + out.frags.back().len;
        out.pages.push_back(page);
        page = RichPage();
        page.frag_begin = page.frag_end = int(out.frags.size());
        page.byte_begin = page.byte_end = out.pages.back().byte_end;
        y = 0.f; line_on_page = 0; page_has = false;
    };

    std::vector<Chunk> cs;
    std::vector<Line> lines;
    bool held_run = false;                          // a keep_next run already found room on this page
    for (size_t pi = 0; pi < B.paras.size(); ++pi) {
        Para& P = B.paras[pi];
        if (P.page_break && page_has) new_page();
        const int align = P.pa.has_align ? P.pa.align : base.align;
        const float lh = P.pa.has_lh && P.pa.lh > 0.1f ? P.pa.lh : base.line_height;
        const float indent = P.pa.has_indent ? P.pa.indent : base.indent;
        const float before = P.pa.has_before ? P.pa.before : 0.f;
        const float after = P.pa.has_after ? P.pa.after : base.para_after;
        const bool keep = P.pa.has_keep ? P.pa.keep : true;
        int drop = P.pa.has_drop ? P.pa.drop : 0;
        if (drop > 12) drop = 12;

        chunks_of(P, out, M, cs);
        const bool keep_next = P.pa.has_keep_next && P.pa.keep_next;
        if (cs.empty()) {                           // an empty paragraph keeps its spacing only
            if (page_has) y += before + after;
            held_run = held_run && keep_next;
            continue;
        }
        // the paragraph's body size: its first chunk's
        const float body = cs[0].size > 0.f ? cs[0].size : base.size;
        const float body_lh = body * lh;

        // ---- THE DROP CAP: the first letter (and an opening quote before it), out of the text
        RichFrag dropf{}; bool has_drop = false; float drop_w = 0.f;
        if (drop >= 2 && !cs[0].segs.empty()) {
            Seg& s0 = cs[0].segs[0];
            int k = s0.start;
            const int end = s0.start + s0.len;
            u32 cp = utf8_decode(out.plain.data(), end, &k);
            if ((cp == '"' || cp == '\'' || cp == 0x201C || cp == 0x2018 || cp == 0xAB) && k < end) utf8_decode(out.plain.data(), end, &k);
            RichStyle ds = out.styles[size_t(s0.style)];
            ds.size = float(drop - 1) * body_lh / 0.7f + body;
            if (P.pa.has_dropcolor) { ds.r = P.pa.dropcolor[0]; ds.g = P.pa.dropcolor[1]; ds.b = P.pa.dropcolor[2]; ds.a = P.pa.dropcolor[3]; }
            if (P.pa.has_dropfont) ds.family = B.family_index(P.pa.dropfont);
            ds.underline = false;
            ds.italic = false;                      // a cap is roman, as in a printed book (an italic's swash overhangs the text)
            const int dst = B.intern(ds);
            const float dw = M.width(dst, out.plain.data() + s0.start, k - s0.start);
            dropf = RichFrag{ 0.f, 0.f, dw, dst, s0.start, k - s0.start, RICH_FRAG_DROP, 0 };
            // the gap after it grows with the cap: a big serif's arm reaches past its advance (a T's,
            // an F's) and would cover the next letter (2026-11-30, the held document view's shots)
            drop_w = dw + body * 0.25f + ds.size * 0.05f;
            has_drop = true;
            s0.len -= k - s0.start; s0.start = k;
            if (s0.len <= 0) cs[0].segs.erase(cs[0].segs.begin());
            // re-measure the first chunk without its letter
            Chunk& c0 = cs[0];
            c0.w = 0.f; c0.seg_w.clear();
            for (const Seg& q : c0.segs) { const float qw = M.width(q.style, out.plain.data() + q.start, q.len); c0.seg_w.push_back(qw); c0.w += qw; }
        }

        // ---- LINES: greedy, first fit
        lines.clear();
        {
            size_t c = 0;
            while (c < cs.size()) {
                const int li = int(lines.size());
                const float inset = (li == 0 && !has_drop ? indent : 0.f) + (has_drop && li < drop ? drop_w : 0.f);
                const float avail = box_w - inset > 1.f ? box_w - inset : 1.f;
                Line L{ int(c), int(c), 0.f, 0, 0.f, false, false };
                float w = 0.f;
                while (c < cs.size()) {
                    const Chunk& ch = cs[c];
                    const float lead = L.c1 > L.c0 ? cs[size_t(L.c1 - 1)].glue : 0.f;
                    const float need = w + lead + ch.w + (ch.soft ? ch.soft_w : 0.f);
                    if (L.c1 > L.c0 && need > avail) break;
                    // one chunk wider than the whole line: break it by characters (if it has more than one)
                    if (L.c1 == L.c0 && ch.w > avail && split_chunk(cs, c, avail, out, M)) continue;
                    w += lead + ch.w;
                    ++L.c1;
                    if (ch.size > L.size) L.size = ch.size;
                    ++c;
                    if (ch.forced) break;
                }
                L.natural = w;
                for (int k = L.c0; k + 1 < L.c1; ++k) if (cs[size_t(k)].glue > 0.f) ++L.glues;
                L.hyphen = cs[size_t(L.c1 - 1)].soft && c < cs.size();
                L.last = c >= cs.size() || cs[size_t(L.c1 - 1)].forced;
                if (L.size <= 0.f) L.size = body;
                lines.push_back(L);
            }
        }
        const int nl = int(lines.size());
        std::vector<float> lh_px(static_cast<size_t>(nl));
        for (int k = 0; k < nl; ++k) lh_px[size_t(k)] = lines[size_t(k)].size * lh;

        // ---- PAGES: keep a drop cap's lines together; no orphan, no widow
        if (page_has) y += before;
        // KEEP WITH THE NEXT (keep_next, a heading): the paragraph, any keep_next paragraphs straight after it (a line
        // each, at the base size) and two lines of the text that follows must fit below it, or it starts the next page.
        // Measured once, at the run's first paragraph; a run taller than a whole page is left to break as it falls
        if (keep_next && page_has && !held_run) {
            float need = after;
            for (int k = 0; k < nl; ++k) need += lh_px[size_t(k)];
            const float base_line = base.size * base.line_height;
            for (size_t q = pi + 1; q < B.paras.size() && B.paras[q].pa.has_keep_next && B.paras[q].pa.keep_next; ++q)
                need += base_line + (B.paras[q].pa.has_before ? B.paras[q].pa.before : 0.f)
                      + (B.paras[q].pa.has_after ? B.paras[q].pa.after : base.para_after);
            need += 2.f * base_line;
            if (y + need > box_h + 0.01f && need <= box_h) new_page();
        }
        held_run = keep_next;
        auto fits = [&](int from, int count) {
            float h = 0.f;
            for (int k = from; k < from + count && k < nl; ++k) h += lh_px[size_t(k)];
            return y + h <= box_h + 0.01f;
        };
        if (page_has) {
            const int together = has_drop ? (drop < nl ? drop : nl) : (keep && nl >= 2 ? 2 : 1);
            if (!fits(0, together)) new_page();
        }
        const float para_top = y;
        float drop_base = 0.f;
        int drop_at = -1;                           // the cap's fragment, placed with the first line
        for (int k = 0; k < nl; ++k) {
            const Line& L = lines[size_t(k)];
            const float h = lh_px[size_t(k)];
            bool brk = page_has && y + h > box_h + 0.01f;
            // widow: the paragraph's last line must not start a page alone
            if (!brk && keep && page_has && nl >= 3 && k == nl - 2 && k >= 2 && !fits(k, 2)) brk = true;
            if (brk) new_page();
            const float baseline = y + (h - L.size) * 0.5f + L.size * 0.8f;
            if (has_drop && k == (drop - 1 < nl - 1 ? drop - 1 : nl - 1)) drop_base = baseline;
            // ---- place the line's fragments
            const float inset = (k == 0 && !has_drop ? indent : 0.f) + (has_drop && k < drop ? drop_w : 0.f);
            const float avail = box_w - inset;
            float x = inset, extra = 0.f;
            const float natural = L.natural + (L.hyphen ? cs[size_t(L.c1 - 1)].soft_w : 0.f);
            if (align == RICH_CENTER) x += (avail - natural) * 0.5f;
            else if (align == RICH_RIGHT) x += avail - natural;
            else if (align == RICH_JUSTIFY && !L.last && L.glues > 0 && avail > natural) extra = (avail - natural) / float(L.glues);
            const bool merge = extra == 0.f;
            if (has_drop && k == 0) {                // the cap first; its baseline is known later
                drop_at = int(out.frags.size());
                out.frags.push_back(dropf);
                page_has = true;
            }
            for (int c = L.c0; c < L.c1; ++c) {
                const Chunk& ch = cs[size_t(c)];
                for (size_t si = 0; si < ch.segs.size(); ++si) {
                    const Seg& sg = ch.segs[si];
                    const float sw = ch.seg_w[si];
                    // run on from the previous fragment: same style, contiguous bytes (a single space
                    // between them included), not justified
                    const bool icon = is_icon_bytes(out.plain.data() + sg.start, sg.len) && out.icon_at(sg.start);
                    if (merge && !icon && !out.frags.empty() && int(out.frags.size()) > page.frag_begin) {
                        RichFrag& pf = out.frags.back();
                        const int gap = sg.start - (pf.start + pf.len);
                        if (pf.line == line_on_page && pf.style == sg.style && pf.flags == 0 &&
                            (gap == 0 || (gap == 1 && out.plain[size_t(pf.start + pf.len)] == ' '))) {
                            pf.len = sg.start + sg.len - pf.start;
                            pf.w = x + sw - pf.x;
                            x += sw;
                            continue;
                        }
                    }
                    out.frags.push_back(RichFrag{ x, baseline, sw, sg.style, sg.start, sg.len, u16(icon ? RICH_FRAG_ICON : 0), line_on_page });
                    if (!page_has) { page.byte_begin = sg.start; }
                    page_has = true;
                    x += sw;
                }
                if (c + 1 < L.c1) x += ch.glue + (ch.glue > 0.f ? extra : 0.f);
            }
            if (L.hyphen && !out.frags.empty()) out.frags.back().flags |= RICH_FRAG_HYPHEN;
            if (L.c1 == L.c0 || cs[size_t(L.c0)].segs.empty()) page_has = true;   // an empty line still occupies the page
            y += h;
            ++line_on_page;
        }
        if (drop_at >= 0) {
            // the cap sits at the left of its first line, its baseline on the drop-th line's
            if (nl < drop) { y = para_top + float(drop) * body_lh; drop_base = para_top + float(drop - 1) * body_lh + (body_lh - body) * 0.5f + body * 0.8f; }
            RichFrag& df = out.frags[size_t(drop_at)];
            df.y = drop_base;
            // the cap's line is its first line's on that page
            for (size_t f = size_t(drop_at) + 1; f < out.frags.size(); ++f) { df.line = out.frags[f].line; break; }
        }
        y += after;
    }
    // the last page
    page.frag_end = int(out.frags.size());
    page.lines = line_on_page;
    if (page.frag_end > page.frag_begin) {
        page.byte_end = 0;
        for (int f = page.frag_begin; f < page.frag_end; ++f) {
            const int e = out.frags[size_t(f)].start + out.frags[size_t(f)].len;
            if (e > page.byte_end) page.byte_end = e;
        }
    }
    if (page.frag_end > page.frag_begin || out.pages.empty()) out.pages.push_back(page);
    // page byte ranges from their fragments (the first one's start, the last one's end)
    for (RichPage& pg : out.pages) {
        if (pg.frag_end <= pg.frag_begin) continue;
        int lo = out.frags[size_t(pg.frag_begin)].start, hi = 0;
        for (int f = pg.frag_begin; f < pg.frag_end; ++f) {
            const RichFrag& fr = out.frags[size_t(f)];
            if (fr.start < lo) lo = fr.start;
            if (fr.start + fr.len > hi) hi = fr.start + fr.len;
        }
        pg.byte_begin = lo; pg.byte_end = hi;
    }
}

} // namespace bliss
