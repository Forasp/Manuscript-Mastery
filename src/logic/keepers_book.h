#pragma once
// THE KEEPER'S OWN BOOK: what a keeper wrote in each room's page, which pages hold nothing they have not seen, and which puzzles they
// have come across. It is the player's, not the world's: no peer needs it, so it is never simulated or sent. It is kept beside the save
// as text, written when the player saves, and goes with an exported save as one line of its header (which older builds pass over)
#include <cstdint>
#include <cstdio>
#include <map>
#include <set>
#include <string>

namespace mm {

struct KeepersBook {
    static constexpr int NOTE_MAX = 1000;                     // characters a room's notes hold (a code point counts as one)
    struct Page { std::string note; uint32_t seen = 0; };     // seen: what the page held when it was last looked at (a hash), 0 never
    std::map<std::string, Page> pages;                        // by room id
    std::set<std::string> met;                                // puzzle ids

    void clear() { pages.clear(); met.clear(); }
    bool empty() const { return pages.empty() && met.empty(); }

    // what may be kept of a text: no control characters but the line end, whole characters only, NOTE_MAX of them
    static std::string fit(const char* s) {
        std::string out;
        int n = 0;
        for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s ? s : ""); *p && n < NOTE_MAX;) {
            const int len = *p < 0x80 ? 1 : (*p & 0xE0) == 0xC0 ? 2 : (*p & 0xF0) == 0xE0 ? 3 : (*p & 0xF8) == 0xF0 ? 4 : 0;
            bool ok = len > 0 && !(len == 1 && ((*p < 32 && *p != '\n') || *p == 127));
            for (int k = 1; ok && k < len; ++k) ok = (p[k] & 0xC0) == 0x80;
            if (!ok) { ++p; continue; }
            out.append(reinterpret_cast<const char*>(p), size_t(len));
            p += len;
            ++n;
        }
        return out;
    }
    static std::string escape(const std::string& s) {         // on one line
        std::string o;
        for (char c : s) { if (c == '\\') o += "\\\\"; else if (c == '\n') o += "\\n"; else o += c; }
        return o;
    }
    static std::string unescape(const std::string& s) {
        std::string o;
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] != '\\' || i + 1 >= s.size()) { o += s[i]; continue; }
            ++i;
            o += s[i] == 'n' ? '\n' : s[i];
        }
        return o;
    }

    std::string pack() const {
        std::string o = "MMBOOK 1\n";
        for (const auto& [room, p] : pages) {
            if (!p.note.empty()) o += "note " + room + " " + escape(p.note) + "\n";
            char h[16];
            std::snprintf(h, sizeof(h), "%08x", unsigned(p.seen));
            if (p.seen) o += "seen " + room + " " + h + "\n";
        }
        for (const std::string& m : met) o += "met " + m + "\n";
        return o;
    }
    // false, and empty, when these bytes are no such book; a line it does not know is passed over
    bool unpack(const std::string& b) {
        clear();
        if (b.rfind("MMBOOK 1\n", 0) != 0) return false;
        size_t at = 9;
        while (at < b.size()) {
            size_t end = b.find('\n', at);
            if (end == std::string::npos) end = b.size();
            const std::string line = b.substr(at, end - at);
            at = end + 1;
            const size_t a = line.find(' ');
            if (a == std::string::npos) continue;
            const std::string key = line.substr(0, a), rest = line.substr(a + 1);
            if (key == "met") { if (!rest.empty()) met.insert(rest); continue; }
            const size_t c = rest.find(' ');
            if (c == std::string::npos) continue;
            if (key == "note") pages[rest.substr(0, c)].note = fit(unescape(rest.substr(c + 1)).c_str());
            else if (key == "seen") { unsigned v = 0; if (std::sscanf(rest.c_str() + c + 1, "%x", &v) == 1) pages[rest.substr(0, c)].seen = v; }
        }
        return true;
    }

    // ---- in an exported save's header (save_version.h): one line before its blank line ----
    static void into_header(std::string& head, const std::string& packed) {
        if (head.size() < 2 || packed.empty()) return;
        head.insert(head.size() - 1, "book " + escape(packed) + "\n");
    }
    static std::string from_header(const unsigned char* b, int n) {
        int at = 0;
        for (int lines = 0; lines < 16 && at < n; ++lines) {
            int end = at;
            while (end < n && b[end] != '\n') ++end;
            if (end == at) break;
            if (end - at > 5 && !std::string(reinterpret_cast<const char*>(b + at), 5).compare("book "))
                return unescape(std::string(reinterpret_cast<const char*>(b + at + 5), size_t(end - at - 5)));
            at = end + 1;
        }
        return {};
    }
};

}  // namespace mm
