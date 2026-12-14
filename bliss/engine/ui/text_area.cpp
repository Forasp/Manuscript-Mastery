// The text area's layout. See text_area.h.
#include "text_area.h"

namespace bliss {

static inline bool cont(char c) { return (u8(c) & 0xC0u) == 0x80u; }
static inline int next_cp(const char* s, int i, int end) {
    if (i >= end) return end;
    ++i;
    while (i < end && cont(s[i])) ++i;
    return i;
}
static inline int prev_cp(const char* s, int i, int floor) {
    if (i <= floor) return floor;
    --i;
    while (i > floor && cont(s[i])) --i;
    return i;
}

float ta_measure(const RichFont& f, const char* s, int len, RichMeasureFn fn, void* user) {
    if (len <= 0) return 0.f;
    if (fn) {
        const float w = fn(f, s, len, user);
        if (w >= 0.f) return w;
    }
    return rich_measure_approx(f, s, len, nullptr);
}

// One hard line [s, e) broken to fit box_w, appended to out.
static void wrap_hard_line(const char* t, int s, int e, const RichFont& f, float box_w, bool wrap,
                           RichMeasureFn fn, void* user, TaLayout& out) {
    auto emit = [&](int a, int b, float w, bool wrapped) {
        TaLine ln; ln.start = a; ln.end = b; ln.w = w; ln.wrapped = wrapped;
        out.lines.push_back(ln);
        if (w > out.content_w) out.content_w = w;
    };
    if (!wrap || box_w <= 1.f || s == e) { emit(s, e, ta_measure(f, t + s, e - s, fn, user), false); return; }
    int line_start = s;
    float line_w = 0.f;           // the content so far, without its trailing spaces
    float pend_space = 0.f;       // the spaces after the last word, counted only if a word follows
    int i = s;
    while (i < e) {
        // a word, then the spaces after it
        int we = i;
        while (we < e && t[we] != ' ') ++we;
        int se = we;
        while (se < e && t[se] == ' ') ++se;
        float ww = ta_measure(f, t + i, we - i, fn, user);
        const float sw = ta_measure(f, t + we, se - we, fn, user);
        if (i > line_start && line_w + pend_space + ww > box_w) {
            emit(line_start, i, line_w, true);    // the spaces before i hang on this line
            line_start = i; line_w = 0.f; pend_space = 0.f;
        }
        // a word wider than the box alone: break it between code points
        while (i == line_start && ww > box_w && we - i > 0) {
            int k = next_cp(t, i, we);            // at least one code point, or nothing moves
            for (int n = next_cp(t, k, we); n <= we; n = next_cp(t, n, we)) {
                if (ta_measure(f, t + i, n - i, fn, user) > box_w) break;
                k = n;
                if (n == we) break;
            }
            if (k >= we) break;                   // the rest of it fits
            emit(i, k, ta_measure(f, t + i, k - i, fn, user), true);
            i = k; line_start = k;
            ww = ta_measure(f, t + i, we - i, fn, user);
        }
        line_w += pend_space + ww;
        pend_space = sw;
        i = se;
    }
    emit(line_start, e, line_w, false);
}

void ta_layout(const char* text, int len, const RichFont& f, float box_w, bool wrap,
               RichMeasureFn fn, void* user, TaLayout& out) {
    out.lines.clear();
    out.content_w = 0.f;
    const char* t = text ? text : "";
    int s = 0;
    for (int i = 0; i <= len; ++i) {
        if (i == len || t[i] == '\n') {
            wrap_hard_line(t, s, i, f, box_w, wrap, fn, user, out);
            s = i + 1;
        }
    }
    if (out.lines.empty()) out.lines.push_back(TaLine{});
}

int ta_line_of(const TaLayout& L, int byte) {
    int lo = 0, hi = int(L.lines.size()) - 1;
    // the last line starting at or before `byte`
    while (lo < hi) {
        const int mid = (lo + hi + 1) / 2;
        if (L.lines[usize(mid)].start <= byte) lo = mid; else hi = mid - 1;
    }
    return lo < 0 ? 0 : lo;
}

float ta_x_of(const char* text, const TaLayout& L, int line, int byte, const RichFont& f,
              RichMeasureFn fn, void* user) {
    if (line < 0 || line >= int(L.lines.size())) return 0.f;
    const TaLine& ln = L.lines[usize(line)];
    int b = byte < ln.start ? ln.start : byte > ln.end ? ln.end : byte;
    return ta_measure(f, text + ln.start, b - ln.start, fn, user);
}

int ta_byte_at(const char* text, const TaLayout& L, int line, float x, const RichFont& f,
               RichMeasureFn fn, void* user) {
    if (L.lines.empty()) return 0;
    if (line < 0) line = 0;
    if (line >= int(L.lines.size())) line = int(L.lines.size()) - 1;
    const TaLine& ln = L.lines[usize(line)];
    const int limit = ln.wrapped ? prev_cp(text, ln.end, ln.start) : ln.end;
    if (x <= 0.f) return ln.start;
    int best = ln.start;
    float prev_w = 0.f;
    for (int i = next_cp(text, ln.start, limit); ; i = next_cp(text, i, limit)) {
        const float w = ta_measure(f, text + ln.start, i - ln.start, fn, user);
        if (w >= x) return (x - prev_w <= w - x) ? best : i;   // the nearer edge of the glyph
        best = i; prev_w = w;
        if (i >= limit) break;
    }
    return best;
}

} // namespace bliss
