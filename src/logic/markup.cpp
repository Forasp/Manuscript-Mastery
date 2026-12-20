#include "markup.h"
#include "catalog.h"

#include <cstring>

namespace mm {

namespace {

struct Out {
    char* p; int cap; int n = 0;
    void put(const char* s, int len = -1) {
        if (len < 0) len = int(std::strlen(s));
        for (int i = 0; i < len && n < cap - 1; ++i) p[n++] = s[i];
    }
    void ch(char c) { if (n < cap - 1) p[n++] = c; }
    void end() { if (cap > 0) p[n < cap ? n : cap - 1] = 0; }
};

bool starts(const char* s, const char* pre) { return !std::strncmp(s, pre, std::strlen(pre)); }

// Inline marks of one line. rich: tags; else plain.
void inline_line(Out& o, const char* s, int len, bool rich, bool& in_b, bool& in_i, bool& in_s) {
    for (int k = 0; k < len; ++k) {
        const char* c = s + k;
        if (len - k >= 2 && c[0] == '*' && c[1] == '*') { if (rich) o.put(in_b ? "</b>" : "<b>"); in_b = !in_b; ++k; continue; }
        if (c[0] == '*') { if (rich) o.put(in_i ? "</i>" : "<i>"); in_i = !in_i; continue; }
        if (len - k >= 2 && c[0] == '~' && c[1] == '~') { if (rich) o.put(in_s ? "</color>" : "<color=#7a7064>"); in_s = !in_s; ++k; continue; }
        if (len - k >= 5 && starts(c, "{cut}")) { o.put(rich ? "<color=#2a2420>\xE2\x96\xAE\xE2\x96\xAE\xE2\x96\xAE\xE2\x96\xAE</color>" : "\xE2\x96\xAE\xE2\x96\xAE\xE2\x96\xAE\xE2\x96\xAE"); k += 4; continue; }
        if (len - k >= 11 && starts(c, "{illegible}")) { o.put(rich ? "<color=#8a8070>~~~</color>" : "~~~"); k += 10; continue; }
        if (rich && c[0] == '<') { o.put("&lt;"); continue; }
        if (rich && c[0] == '>') { o.put("&gt;"); continue; }
        if (rich && c[0] == '&') { o.put("&amp;"); continue; }
        o.ch(c[0]);
    }
}

int convert(const char* src, char* out, int cap, bool rich) {
    Out o{ out, cap };
    if (!src || cap <= 0) { o.end(); return 0; }
    bool in_b = false, in_i = false, in_s = false;
    bool para_open = false, first_para = true, quote = false;
    const char* p = src;
    auto close_para = [&]() {
        if (!para_open) return;
        if (rich) { if (in_s) o.put("</color>"); if (in_i) o.put("</i>"); if (in_b) o.put("</b>"); }
        in_b = in_i = in_s = false;
        o.put("\n\n");
        para_open = false;
        quote = false;
    };
    while (*p) {
        const char* e = std::strchr(p, '\n');
        const int len = e ? int(e - p) : int(std::strlen(p));
        // trim the line's trailing \r and spaces
        int L = len;
        while (L > 0 && (p[L - 1] == '\r' || p[L - 1] == ' ')) --L;
        int lead = 0;
        while (lead < L && p[lead] == ' ') ++lead;
        const char* s = p + lead;
        const int sl = L - lead;
        if (sl == 0) close_para();
        else if (sl == 3 && starts(s, "---")) {
            close_para();
            o.put(rich ? "<pagebreak>" : "\n");
        } else if (starts(s, "{hand:") && std::memchr(s, '}', size_t(sl))) {
            // a margin note in a known hand: its own paragraph, in that hand's style
            close_para();
            const char* close = static_cast<const char*>(std::memchr(s, '}', size_t(sl)));
            const int idl = int(close - (s + 6));
            if (rich) {
                o.put("<p=hand_");
                for (int k = 0; k < idl; ++k) o.ch(s[6 + k]);
                o.put(">");
            }
            inline_line(o, close + 1, int(s + sl - (close + 1)), rich, in_b, in_i, in_s);
            para_open = true;
            close_para();
        } else if (starts(s, "## ") || starts(s, "# ")) {
            close_para();
            const bool sub = s[1] == '#';
            const int skip = sub ? 3 : 2;
            if (rich) o.put(sub ? "<p=subheading>" : "<p=heading>");
            inline_line(o, s + skip, sl - skip, rich, in_b, in_i, in_s);
            para_open = true;
            close_para();
        } else {
            const bool q = starts(s, "> ") || (sl == 1 && s[0] == '>');
            if (para_open && q != quote) close_para();
            if (!para_open) {
                // (an italic headnote above the text, "*as set down by...*", keeps the drop cap for the text's own first
                // paragraph: writing's proofread 2026-11-28 #4)
                const bool headnote = !q && first_para && sl > 1 && (s[0] == '*' || s[0] == '_') && s[1] != s[0] &&
                                      (s[sl - 1] == '*' || s[sl - 1] == '_');
                // (a text that opens on a number, "8. Poems, chiefly...", takes no drop cap: the cap took the "8" alone and left ". Poems"
                //  beside it -- the director's picture of Rintoul's Catalogue IV, 2026-12-20)
                int lead = 0;
                while (lead < sl && (s[lead] == '*' || s[lead] == '_')) ++lead;
                const bool number = lead < sl && s[lead] >= '0' && s[lead] <= '9';
                if (rich) o.put(q ? "<p=quote>" : headnote ? "<p=body>" : (first_para ? (number ? "<p=plain>" : "<p=first>") : "<p=body>"));
                if (!q && !headnote) first_para = false;
                para_open = true;
                quote = q;
            } else {
                o.ch(rich ? '\n' : ' ');                      // a line break (verse); the fallback just wraps
            }
            const int skip = q ? (sl > 1 ? 2 : 1) : 0;
            inline_line(o, s + skip, sl - skip, rich, in_b, in_i, in_s);
        }
        if (!e) break;
        p = e + 1;
    }
    close_para();
    // no trailing blank lines
    while (o.n > 0 && o.p[o.n - 1] == '\n') --o.n;
    o.end();
    return o.n;
}

} // namespace

int markup_to_rich(const char* src, char* out, int cap) { return convert(src, out, cap, true); }
int markup_to_plain(const char* src, char* out, int cap) { return convert(src, out, cap, false); }

int text_with_notes(const Catalog& cat, int item, uint32_t mask, char* out, int cap, bool hand_tags) {
    if (cap <= 0) return 0;
    const char* t = cat.item_text(item);
    const ItemDef* d = (item >= 0 && item < cat.item_count) ? &cat.items[item] : nullptr;
    int w = 0;
    auto put = [&](const char* s, int n) { for (int i = 0; i < n && w < cap - 1; ++i) out[w++] = s[i]; };
    auto notes_after = [&](int para) {
        if (!d) return;
        for (int k = 0; k < d->note_count && k < 32; ++k) {
            if (!(mask >> k & 1u)) continue;
            const MarginNote& nt = cat.notes[d->note_first + k];
            if (nt.after != para) continue;
            if (w > 0) put("\n\n", 2);
            if (hand_tags) {
                put("{hand:", 6);
                put(nt.hand, int(std::strlen(nt.hand)));
                put("}", 1);
            } else {
                put("> *", 3);
                const char* lab = cat.hand_label(nt.hand);
                put(lab, int(std::strlen(lab)));
                put(":* ", 3);
            }
            const char* nx = cat.note_text(d->note_first + k);
            for (; *nx && w < cap - 1; ++nx) out[w++] = *nx == '\n' ? ' ' : *nx;
        }
    };
    notes_after(0);
    int para = 0;
    const char* p = t;
    while (*p) {
        // one block: up to a blank line
        const char* e = p;
        while (*e && !(e[0] == '\n' && e[1] == '\n')) ++e;
        const bool turn = (e - p == 3 && !std::strncmp(p, "---", 3));
        if (w > 0) put("\n\n", 2);
        put(p, int(e - p));
        if (!turn) notes_after(++para);
        while (*e == '\n') ++e;
        p = e;
    }
    out[w] = 0;
    return w;
}

} // namespace mm
