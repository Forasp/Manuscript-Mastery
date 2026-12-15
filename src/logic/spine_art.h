// WHICH TURN SHOWS A HELD BOOK'S SPINE UPRIGHT (design ruling, 2026-12-13: the held stack's spines toward the player, readable). A book
// held on the stack sockets faces its -Z spine to the eye turned 180 degrees about the stack's up (SPINE_UP) or about its
// across (SPINE_ACROSS, front cover up); which one reads upright depends on which way the spine art runs in its texture.
// Chosen by the book's MESH and its AUTHORED material (a held cover swapped in at run time keeps its source's turn).
// mm_tests walks every book of cover_variants.json and binding_variants.json through it: none may be SPINE_UNKNOWN.
#pragma once

#include <cstring>

namespace mm {

enum SpineTurn : unsigned char { SPINE_UNKNOWN = 0, SPINE_UP, SPINE_ACROSS, SPINE_FLAT };

inline bool spine_ends_with(const char* s, const char* tail) {
    const size_t n = std::strlen(s), m = std::strlen(tail);
    return n >= m && !std::strcmp(s + n - m, tail);
}

// THE TABLE (fp-art-ui, 2026-12-13: every family shares one layout -- the book's head at the top of the texture, a vertical
// title reading head to tail -- and the octavo, quarto and volume meshes all map the head toward it; so ONE seating reads
// upright for every book (the lead: one rule, not per-family turns). It is built from the pose known to render right -- a
// book on its shelf, spine out at -Z, head up (a playtest screenshot 28: the shelved titles read head to tail) -- turned 90
// degrees about the axis toward the viewer so the head goes to the player's LEFT, front cover up: on the stack sockets
// (+X up, +Y to the keeper's left, +Z to the eye) that is 180 degrees about the stack's across (SPINE_ACROSS). The stand-ins,
// which carry no rotation of their own, read upside down under the other turn; the held Register's upright read under it is
// what e2e_hands 5d/5e explain (its pose logged; the Register drawn as a stand-in).
//   SM_Doc_*                         a sheet: flat on the stack
//   SM_Book_* with "..._covers_..."  the cover atlases, plain and hero (the Short Keys, the Register): across
//   SM_Book_* with no cover          the plain books (a cloth or leather base, no title): across
//   SM_Vol_*  with "bind_..."        the bound volumes: across
//   SM_Book_CaseBox                  its label is lettered along the box, the other way up: up
// A family not listed stays UNKNOWN, so mm_tests asks for its art's direction before it ships
inline SpineTurn spine_turn(const char* mesh, const char* material) {
    if (!mesh) return SPINE_UNKNOWN;
    const char* mat = material ? material : "";
    if (!std::strncmp(mesh, "SM_Doc_", 7)) return SPINE_FLAT;
    if (!std::strcmp(mesh, "SM_Book_CaseBox")) return SPINE_UP;
    if (!std::strncmp(mesh, "SM_Book_", 8))
        return (std::strstr(mat, "_covers_") || !*mat || !std::strncmp(mat, "plain_", 6)) ? SPINE_ACROSS : SPINE_UNKNOWN;
    if (!std::strncmp(mesh, "SM_Vol_", 7)) return !std::strncmp(mat, "bind_", 5) ? SPINE_ACROSS : SPINE_UNKNOWN;
    return SPINE_UNKNOWN;
}

} // namespace mm
