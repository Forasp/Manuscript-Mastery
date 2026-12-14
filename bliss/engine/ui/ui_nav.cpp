// UiNav — see ui_nav.h.
#include "ui_nav.h"
#include "ui.h"
#include "../scene/entity.h"

#include <cmath>

namespace bliss {

static int find(const i32* a, int n, i32 v) { for (int i = 0; i < n; ++i) if (a[i] == v) return i; return -1; }

bool UiNav::is_stop(i32 e) const {
    if (find(excluded_, nexcluded_, e) >= 0) return false;
    if (ui_->navigable(e)) return true;
    float r[4];
    return find(included_, nincluded_, e) >= 0 && ui_->visible_rect(e, r);
}

bool UiNav::in_scope(i32 e, const i32* roots, int nroots) const {
    if (nroots <= 0) return true;
    for (i32 a = e; a >= 0 && a != EntityPool::ROOT && ents_->is_object(a); a = ents_->parent(a))
        if (find(roots, nroots, a) >= 0) return true;
    return false;
}

int UiNav::gather(const i32* roots, int nroots, NavCandidate* out, int cap) const {
    if (!ui_) return 0;
    int n = 0;
    for (int i = 0; i < ui_->count() && n < cap; ++i) {
        const i32 e = ui_->at(i);
        if (!in_scope(e, roots, nroots) || !is_stop(e)) continue;
        out[n].node = e;
        if (!ui_->visible_rect(e, out[n].rect)) continue;
        ++n;
    }
    return n;
}

int UiNav::count(const i32* roots, int nroots) const {
    static NavCandidate c[MAX_CANDIDATES];
    return gather(roots, nroots, c, MAX_CANDIDATES);
}

i32 UiNav::best(const NavCandidate* c, int n, i32 from, const float* f, NavDir d) const {
    const bool horiz = d == NAV_LEFT || d == NAV_RIGHT;
    const float fx0 = f[0], fy0 = f[1], fx1 = f[0] + f[2], fy1 = f[1] + f[3];
    const float fcx = f[0] + f[2] * 0.5f, fcy = f[1] + f[3] * 0.5f;
    for (int pass = 0; pass < 2; ++pass) {
        i32 pick = -1; float pick_s = 1e30f;
        for (int i = 0; i < n; ++i) {
            if (c[i].node == from) continue;
            const float* r = c[i].rect;
            const float x0 = r[0], y0 = r[1], x1 = r[0] + r[2], y1 = r[1] + r[3];
            const float cx = r[0] + r[2] * 0.5f, cy = r[1] + r[3] * 0.5f;
            float gap;
            bool beyond;
            if (pass == 0) {                                  // wholly beyond the edge
                switch (d) {
                    case NAV_RIGHT: beyond = x0 >= fx1 - 2.f; gap = x0 - fx1; break;
                    case NAV_LEFT:  beyond = x1 <= fx0 + 2.f; gap = fx0 - x1; break;
                    case NAV_DOWN:  beyond = y0 >= fy1 - 2.f; gap = y0 - fy1; break;
                    default:        beyond = y1 <= fy0 + 2.f; gap = fy0 - y1; break;
                }
            } else {                                          // the centre beyond the centre
                switch (d) {
                    case NAV_RIGHT: beyond = cx > fcx + 1.f; gap = cx - fcx; break;
                    case NAV_LEFT:  beyond = cx < fcx - 1.f; gap = fcx - cx; break;
                    case NAV_DOWN:  beyond = cy > fcy + 1.f; gap = cy - fcy; break;
                    default:        beyond = cy < fcy - 1.f; gap = fcy - cy; break;
                }
            }
            if (!beyond) continue;
            if (gap < 0) gap = 0;
            const float orth = horiz ? std::fabs(cy - fcy) : std::fabs(cx - fcx);
            const float lo = horiz ? (y0 > fy0 ? y0 : fy0) : (x0 > fx0 ? x0 : fx0);
            const float hi = horiz ? (y1 < fy1 ? y1 : fy1) : (x1 < fx1 ? x1 : fx1);
            const float overlap = hi > lo ? hi - lo : 0.f;
            const float score = gap + 2.f * orth - overlap;
            if (score < pick_s) { pick_s = score; pick = c[i].node; }
        }
        if (pick >= 0) return pick;
    }
    return -1;
}

i32 UiNav::step(const i32* roots, int nroots, i32 from, NavDir d, bool wrap) const {
    static NavCandidate c[MAX_CANDIDATES];
    const int n = gather(roots, nroots, c, MAX_CANDIDATES);
    if (n == 0) return -1;
    int fi = -1;
    for (int i = 0; i < n; ++i) if (c[i].node == from) fi = i;
    if (fi < 0) return first(roots, nroots, -1);
    // an explicit neighbour wins
    for (int i = 0; i < nlinks_; ++i)
        if (links_[i].node == from && links_[i].dir == d) {
            for (int k = 0; k < n; ++k) if (c[k].node == links_[i].to) return links_[i].to;
            break;                                            // the link points at no stop now: score instead
        }
    const float* f = c[fi].rect;
    i32 pick = best(c, n, from, f, d);
    if (pick >= 0 || !wrap) return pick;
    // WRAP: a virtual box just past the scope's far edge, on the same row or column
    float bx0 = 1e30f, by0 = 1e30f, bx1 = -1e30f, by1 = -1e30f;
    for (int i = 0; i < n; ++i) {
        const float* r = c[i].rect;
        if (r[0] < bx0) bx0 = r[0]; if (r[1] < by0) by0 = r[1];
        if (r[0] + r[2] > bx1) bx1 = r[0] + r[2]; if (r[1] + r[3] > by1) by1 = r[1] + r[3];
    }
    float v[4] = { f[0], f[1], f[2], f[3] };
    switch (d) {
        case NAV_RIGHT: v[0] = bx0 - f[2] - 4.f; break;
        case NAV_LEFT:  v[0] = bx1 + 4.f; break;
        case NAV_DOWN:  v[1] = by0 - f[3] - 4.f; break;
        default:        v[1] = by1 + 4.f; break;
    }
    pick = best(c, n, -1, v, d);
    return pick == from ? -1 : pick;
}

i32 UiNav::first(const i32* roots, int nroots, i32 prefer) const {
    static NavCandidate c[MAX_CANDIDATES];
    const int n = gather(roots, nroots, c, MAX_CANDIDATES);
    if (n == 0) return -1;
    for (int i = 0; i < n; ++i) if (c[i].node == prefer) return prefer;
    // the top row (within a few px of the topmost), then its leftmost
    float top = 1e30f;
    for (int i = 0; i < n; ++i) if (c[i].rect[1] < top) top = c[i].rect[1];
    i32 pick = -1; float left = 1e30f;
    for (int i = 0; i < n; ++i)
        if (c[i].rect[1] <= top + 4.f && c[i].rect[0] < left) { left = c[i].rect[0]; pick = c[i].node; }
    return pick;
}

void UiNav::link(i32 node, NavDir d, i32 to) {
    for (int i = 0; i < nlinks_; ++i)
        if (links_[i].node == node && links_[i].dir == d) {
            if (to < 0) links_[i] = links_[--nlinks_]; else links_[i].to = to;
            return;
        }
    if (to >= 0 && nlinks_ < MAX_OVERRIDES) links_[nlinks_++] = { node, u8(d), to };
}
static void set_member(i32* a, int& n, i32 v, bool on, int cap) {
    const int i = find(a, n, v);
    if (on && i < 0 && n < cap) a[n++] = v;
    else if (!on && i >= 0) a[i] = a[--n];
}
void UiNav::exclude(i32 node, bool on) { set_member(excluded_, nexcluded_, node, on, MAX_OVERRIDES); }
void UiNav::include(i32 node, bool on) { set_member(included_, nincluded_, node, on, MAX_OVERRIDES); }
void UiNav::clear_overrides() { nlinks_ = nexcluded_ = nincluded_ = 0; }

} // namespace bliss
