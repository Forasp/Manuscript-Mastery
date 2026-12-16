// THE SAVE'S VERSION (the lead, 2026-12-07): a save is the world's changes, kept by ids the catalogue gives (name ids, fact
// hashes); when a build changes what those ids MEAN, an older save would load and silently move flags, knowledge and
// conditions between things -- so it is refused, with a sentence for the player, and never loaded.
//   2: the name table holds 79 bytes (was 47: sibling volumes shared one name id) and a place fact's id is whole (was cut
//      at 55: 586 books' knowledge hashed a cut id). Saves before it carry no version (0).
// Bump MM_SAVE_VERSION whenever ids a save holds change meaning; a co-op world carries it too (LibraryState.save_version),
// so a host and a joiner of different versions part with the same sentence.
#pragma once

namespace mm {

// 3 (game core, 2026-12-11; design ruling: "Saves are not backwards compatible (this needs fixing moving forward)"): books and shelf
//    slots are saved by their own keys (mm_save_compat.cpp), and EVERY OLDER SAVE LOADS: its version's migrations run after
//    the load (mm_save_compat.cpp save_after_load), then the reconciliation with this build's house. Only a save NEWER
//    than the build is refused here (and bytes the engine cannot read at all: corrupt, or another game's).
// 4 (game core, 2026-12-13): THE OBJECTIVES (LibraryState.objectives_done). A save before it is caught up on load: every
//    objective whose condition already holds is marked done, in order and quietly, its effects paid (Mark Shelf learned
//    by a keeper who has shelved ten books) -- mm_save_compat.cpp migrate_to_v4
// 5: THE NARRATION (PlayerState.voice_heard, voice_version). A save before it has heard nothing and has no
//    version settled, which is what its zeros say: mm_save_compat.cpp migrate_to_v5 only makes sure of it
constexpr int MM_SAVE_VERSION = 5;

// the version file's bytes ("2") as a version; 0 for none, empty or anything else
inline int save_version_of(const unsigned char* b, int n) {
    int v = 0, k = 0;
    for (; b && k < n && k < 9 && b[k] >= '0' && b[k] <= '9'; ++k) v = v * 10 + (b[k] - '0');
    return (b && k > 0 && k == n) ? v : 0;
}

// nullptr: this build loads it; else the sentence the player is shown, and the save is not loaded
inline const char* save_version_refusal(int v) {
    if (v <= MM_SAVE_VERSION) return nullptr;            // older and this one: loaded, and migrated (never refused for age)
    return "This save is from a newer version of the game and can't be loaded here.";
}

// AN EXPORTED SAVE (game core, 2026-12-08: save export and import, First Playable): the quick save as one file the player
// keeps -- another browser, another machine. The engine's export wraps it (its game, a checksum); inside, this header and
// then the world's bytes as mm/quick.sav holds them:
//   "MMSAVE 1\n" "version <n>\n" "scene <id>\n" "note <day|season>\n" "\n" <bytes>
// save_pack_header writes the header (its length; 0 when it does not fit); save_unpack reads one back: the offset of the
// world's bytes, or -1 when it is not such a file. An older or newer version reads fine here and is refused by
// save_version_refusal, as a quick save is.
inline int save_pack_header(char* out, int cap, int version, const char* scene, const char* note) {
    int n = 0;
    auto put = [&](const char* s) { for (; s && *s; ++s) { if (n + 1 >= cap) { n = cap; return; } out[n++] = *s; } };
    char v[16];
    int k = 0, x = version < 0 ? 0 : version;
    char d[12]; int dn = 0;
    do { d[dn++] = char('0' + x % 10); x /= 10; } while (x && dn < 11);
    while (dn) v[k++] = d[--dn];
    v[k] = 0;
    put("MMSAVE 1\nversion "); put(v); put("\nscene "); put(scene); put("\nnote "); put(note); put("\n\n");
    if (n >= cap) return 0;
    out[n] = 0;
    return n;
}
inline int save_unpack(const unsigned char* b, int n, int* version, char* scene, int scene_cap, char* note, int note_cap) {
    static const char MAGIC[] = "MMSAVE 1\n";
    const int mn = int(sizeof(MAGIC)) - 1;
    if (!b || n < mn) return -1;
    for (int i = 0; i < mn; ++i) if (b[i] != static_cast<unsigned char>(MAGIC[i])) return -1;
    if (version) *version = 0;
    if (scene && scene_cap > 0) scene[0] = 0;
    if (note && note_cap > 0) note[0] = 0;
    int at = mn;
    for (int lines = 0; lines < 16; ++lines) {
        int end = at;
        while (end < n && b[end] != '\n') ++end;
        if (end >= n) return -1;                                  // no blank line: not a whole header
        if (end == at) return at + 1;                             // the blank line: the world's bytes follow
        auto value = [&](const char* key, char* out, int cap) {
            int k = 0;
            while (key[k] && at + k < end && b[at + k] == static_cast<unsigned char>(key[k])) ++k;
            if (key[k]) return false;
            if (out && cap > 0) {
                int o = 0;
                for (int i = at + k; i < end && o + 1 < cap; ++i) out[o++] = char(b[i]);
                out[o] = 0;
            }
            return true;
        };
        char v[12];
        if (value("version ", v, int(sizeof(v)))) {
            int len = 0;
            while (v[len]) ++len;
            if (version) *version = save_version_of(reinterpret_cast<const unsigned char*>(v), len);
        } else if (!value("scene ", scene, scene_cap)) value("note ", note, note_cap);
        at = end + 1;
    }
    return -1;
}

}  // namespace mm
