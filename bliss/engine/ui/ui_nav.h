// Bliss Engine — UiNav: SPATIAL NAVIGATION over BlissUI, for a D-pad or a stick.
//
// A separate system beside the UI, not part of it: it only READS the solved layout through
// UiSystem's navigation hooks (navigable, visible_rect) and holds nothing of the UI's. Focus
// SNAPS from one interactive element to the next — there is no cursor to steer. What to do
// with the answer (hover it, activate it, draw a ring) is the caller's: UiSystem::nav_hover,
// UiSystem::activate, and a game's own presentation.
//
// THE STOPS are found automatically (UiSystem::navigable): shown, interactive, not clipped
// away, and a button, a text field or an interactive label. A caller narrows them to SCOPES
// (subtrees: a dialog, the open windows) and can override per node: exclude, include, and
// explicit neighbours (Godot's focus_neighbor_*, Unity's explicit navigation).
//
// THE MOVE (W3C CSS Spatial Navigation's distance, which suits grids and lists): from the
// focused box, in a direction, the candidates are those wholly BEYOND its edge (or, failing
// any, whose centre is beyond its centre: a label inside a row); the best has the smallest
//     gap along the axis + 2 x offset across it - the overlap across it.
// With `wrap`, when nothing is beyond, the search comes round from the far side of the scope.
#pragma once

#include "../core/bliss.h"

namespace bliss {

class UiSystem;

enum NavDir : u8 { NAV_UP = 0, NAV_DOWN = 1, NAV_LEFT = 2, NAV_RIGHT = 3 };

struct NavCandidate { i32 node; float rect[4]; };

class UiNav {
public:
    static constexpr int MAX_CANDIDATES = 512;
    static constexpr int MAX_OVERRIDES = 256;

    void init(UiSystem* ui, class EntityPool* ents) { ui_ = ui; ents_ = ents; }
    // every stop in the subtrees of `roots` (nroots 0 = the whole UI), solved order
    int  gather(const i32* roots, int nroots, NavCandidate* out, int cap) const;
    // the best stop from `from` in direction d; -1 if none. A `from` that is not a stop in the
    // scope gives first().
    i32  step(const i32* roots, int nroots, i32 from, NavDir d, bool wrap) const;
    // where focus lands when a scope opens: `prefer` if it is a stop, else the top-left one
    i32  first(const i32* roots, int nroots, i32 prefer) const;
    int  count(const i32* roots, int nroots) const;          // how many stops the scope has

    void link(i32 node, NavDir d, i32 to);   // to = -1 removes
    void exclude(i32 node, bool on);         // never a stop
    void include(i32 node, bool on);         // a stop even if the rule says no (still must be shown)
    void clear_overrides();

private:
    UiSystem* ui_ = nullptr;
    class EntityPool* ents_ = nullptr;
    struct Link { i32 node; u8 dir; i32 to; };
    Link links_[MAX_OVERRIDES] = {};
    int nlinks_ = 0;
    i32 excluded_[MAX_OVERRIDES] = {};
    int nexcluded_ = 0;
    i32 included_[MAX_OVERRIDES] = {};
    int nincluded_ = 0;

    bool is_stop(i32 node) const;
    bool in_scope(i32 node, const i32* roots, int nroots) const;
    i32  best(const NavCandidate* c, int n, i32 from, const float* f, NavDir d) const;
};

} // namespace bliss
