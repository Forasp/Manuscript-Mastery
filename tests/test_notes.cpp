// THE NOTES, TOP RIGHT, ARE SHORT (design ruling, 2026-12-20: short, and only what is seen): every note the game's
// own code writes, and every line of writing's it says by key, is at most two lines of NOTE_CAP characters. A book's
// title is never put in one (writing's titles run to 153 bytes); the note says what happened, the caption only the sound.
// Story text (MSG_PUZZLE: what is looked at, a puzzle's own words) is the centre's, not a note, and is not held to this.
// The rooms' refusals (project/data/rooms/*.json "refuse") are held to it too.
// Called from tests/test_logic.cpp's main, with the shipped catalogue.
#include "logic/catalog.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace {
constexpr int NOTE_CAP = 40;   // characters a line
int g_checks_n = 0, g_fail_n = 0;
#define NCHECK(c) do { ++g_checks_n; if (!(c)) { ++g_fail_n; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

std::string read_all(const std::string& p) {
    std::string s;
    if (FILE* f = std::fopen(p.c_str(), "rb")) {
        char b[65536];
        size_t k;
        while ((k = std::fread(b, 1, sizeof(b), f)) > 0) s.append(b, k);
        std::fclose(f);
    }
    return s;
}
// a C string literal's text, from just past its opening quote; `end` past its closing one
std::string literal(const std::string& s, size_t at, size_t* end) {
    std::string o;
    while (at < s.size() && s[at] != '"') {
        if (s[at] == '\\' && at + 1 < s.size()) {
            const char e = s[at + 1];
            if (e == 'n') { o += '\n'; at += 2; continue; }
            if (e == 'x') { size_t j = at + 2; unsigned v = 0; int d = 0;
                while (j < s.size() && d < 2 && std::isxdigit((unsigned char)s[j])) { v = v * 16 + unsigned(std::isdigit((unsigned char)s[j]) ? s[j] - '0' : (s[j] | 32) - 'a' + 10); ++j; ++d; }
                o += char(v); at = j; continue; }
            o += e; at += 2; continue;
        }
        o += s[at++];
    }
    if (end) *end = at + 1;
    return o;
}
// what a note's line will hold at its longest that the text says: %d and its kin as "99", %s (a name, a reason) as nothing,
// writing's {tokens} likewise ({key:...} as its key's "[H]")
std::string shown(const std::string& t) {
    std::string o;
    for (size_t i = 0; i < t.size(); ++i) {
        if (t[i] == '%' && i + 1 < t.size()) {
            if (t[i + 1] == '%') { o += '%'; ++i; continue; }
            size_t j = i + 1;
            while (j < t.size() && std::strchr("0123456789.-+ l", t[j])) ++j;
            if (j < t.size()) { if (t[j] == 'd' || t[j] == 'u' || t[j] == 'i') o += "99"; i = j; continue; }
        }
        if (t[i] == '{') {
            const size_t e = t.find('}', i);
            if (e != std::string::npos) {
                const std::string tok = t.substr(i + 1, e - i - 1);
                if (tok.rfind("key:", 0) == 0) o += "[H]";
                else if (tok == "n" || tok == "slots") o += "99";
                i = e;
                continue;
            }
        }
        o += t[i];
    }
    return o;
}
int chars(const std::string& l) { int n = 0; for (unsigned char c : l) n += (c & 0xC0) != 0x80; return n; }
// true if fine; prints the note if not
bool fits(const std::string& where, const std::string& text) {
    const std::string s = shown(text);
    int lines = 0;
    bool ok = true;
    for (size_t a = 0; a <= s.size(); ) {
        size_t e = s.find('\n', a);
        if (e == std::string::npos) e = s.size();
        ++lines;
        if (chars(s.substr(a, e - a)) > NOTE_CAP) ok = false;
        a = e + 1;
    }
    if (lines > 2) ok = false;
    if (!ok) std::printf("  note too long (%s): \"%s\"\n", where.c_str(), s.c_str());
    return ok;
}
} // namespace

int test_note_lengths(int* checks, const mm::Catalog& cat) {
    namespace fs = std::filesystem;
    const std::string src = std::string(MM_DATA_DIR) + "/../../src";
    int notes = 0, keyed = 0;
    std::error_code ec;
    for (fs::directory_iterator it(src, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != ".cpp") continue;
        const std::string s = read_all(it->path().string());
        const std::string file = it->path().filename().string();
        for (const char* call : { "message(MSG_", "say(MSG_" }) {
            const bool by_key = call[0] == 's';
            for (size_t at = s.find(call); at != std::string::npos; at = s.find(call, at + 1)) {
                if (at && (std::isalnum((unsigned char)s[at - 1]) || s[at - 1] == '_')) continue;   // (another function's name)
                const size_t comma = s.find(',', at);
                if (comma == std::string::npos) continue;
                const std::string kind = s.substr(at, comma - at);
                if (kind.find("MSG_PUZZLE") != std::string::npos) continue;                  // story text: the centre's
                size_t q = comma + 1;
                while (q < s.size() && s[q] == ' ') ++q;
                if (q >= s.size() || s[q] != '"') continue;                                    // (a text built elsewhere)
                size_t e = 0;
                std::string text = literal(s, q + 1, &e);
                if (by_key) {                                                                  // say(kind, key, fallback, ...)
                    const std::string key = text;
                    size_t f = e;
                    while (f < s.size() && (s[f] == ',' || s[f] == ' ')) ++f;
                    const std::string fallback = (f < s.size() && s[f] == '"') ? literal(s, f + 1, nullptr) : "";
                    text = cat.message_text(key.c_str(), fallback.c_str());
                    ++keyed;
                }
                ++notes;
                NCHECK(fits(file + (by_key ? " say" : ""), text));
            }
        }
    }
    // THE ROOMS' REFUSALS (project/data/rooms/*.json "refuse": a door, an action, a forbidden stack that will not answer
    // yet) are notes too: what is seen, with the clue in it, held to the same two lines
    int refusals = 0;
    for (fs::directory_iterator it(std::string(MM_DATA_DIR) + "/rooms", ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != ".json") continue;
        const std::string s = read_all(it->path().string());
        const std::string file = it->path().filename().string();
        static const char KEY[] = "\"refuse\":";
        for (size_t at = s.find(KEY); at != std::string::npos; at = s.find(KEY, at + 1)) {
            size_t q = at + sizeof(KEY) - 1;
            while (q < s.size() && (s[q] == ' ' || s[q] == '\t')) ++q;
            if (q >= s.size() || s[q] != '"') continue;
            ++refusals;
            NCHECK(fits(file + " refuse", literal(s, q + 1, nullptr)));
        }
    }
    // and writing's own door lines (look-texts.yaml messages "door.<id>", which a door says before its room's refusal)
    int doors = 0;
    for (int i = 0; i < cat.message_count; ++i)
        if (!std::strncmp(cat.messages[i].key, "door.", 5)) { ++doors; NCHECK(fits(std::string(cat.messages[i].key), cat.messages[i].text)); }
    std::printf("  notes: %d checked (%d by writing's key), %d rooms' refusals and %d door lines, cap %d characters a line, two lines\n",
                notes, keyed, refusals, doors, NOTE_CAP);
    NCHECK(refusals >= 40);                                 // the scan found the rooms' refusals
    NCHECK(doors >= 10 || !cat.message_count);              // and writing's door lines (where writing is in the build)
    NCHECK(notes >= 100 && keyed >= 20);                    // the scan found the game's notes
    // the moment the report showed: a book set down where it came from
    const std::string hands = read_all(src + "/mm_hands.cpp");
    NCHECK(hands.find("\"The book suddenly disappears.\"") != std::string::npos);
    NCHECK(hands.find("You set %s down") == std::string::npos);
    *checks += g_checks_n;
    return g_fail_n;
}
