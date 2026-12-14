#include "data_pack.h"
#include "save_file.h"
#include <cstring>

namespace bliss {

namespace {
void put16(std::vector<u8>& o, u32 v) { o.push_back(u8(v)); o.push_back(u8(v >> 8)); }
void put32(std::vector<u8>& o, u32 v) { for (int k = 0; k < 4; ++k) o.push_back(u8(v >> (8 * k))); }
u32 get16(const u8* p) { return u32(p[0]) | (u32(p[1]) << 8); }
u32 get32(const u8* p) { return u32(p[0]) | (u32(p[1]) << 8) | (u32(p[2]) << 16) | (u32(p[3]) << 24); }
} // namespace

std::vector<u8> data_pack_payload(const std::vector<std::pair<std::string, std::vector<u8>>>& files) {
    std::vector<u8> o;
    o.push_back('B'); o.push_back('D'); o.push_back('P'); o.push_back('1');
    put32(o, u32(files.size()));
    for (const auto& f : files) {
        const usize n = f.first.size() > 0xFFFF ? 0xFFFF : f.first.size();
        put16(o, u32(n));
        o.insert(o.end(), f.first.begin(), f.first.begin() + long(n));
        put32(o, u32(f.second.size()));
    }
    for (const auto& f : files) { o.insert(o.end(), f.second.begin(), f.second.end()); o.push_back(0); }
    return o;
}

bool data_pack_parse(const std::vector<u8>& p, std::vector<DataPackEntry>& out, std::string& err) {
    out.clear();
    const usize n = p.size();
    if (n < 8 || std::memcmp(p.data(), "BDP1", 4) != 0) { err = "not a data pack"; return false; }
    const u32 count = get32(p.data() + 4);
    if (count > 1000000) { err = "a data pack claiming too many files"; return false; }
    usize at = 8;
    std::vector<DataPackEntry> idx(count);
    for (u32 i = 0; i < count; ++i) {
        if (at + 2 > n) { err = "a data pack cut short (its index)"; return false; }
        const u32 nl = get16(p.data() + at); at += 2;
        if (at + nl + 4 > n) { err = "a data pack cut short (its index)"; return false; }
        idx[i].name.assign(reinterpret_cast<const char*>(p.data() + at), nl); at += nl;
        idx[i].len = get32(p.data() + at); at += 4;
    }
    for (u32 i = 0; i < count; ++i) {
        if (at + idx[i].len + 1 > n || p[at + idx[i].len] != 0) { err = "a data pack cut short (a body)"; return false; }
        idx[i].offset = u32(at);
        at += idx[i].len + 1;
    }
    if (at != n) { err = "a data pack with bytes past its last body"; return false; }
    out.swap(idx);
    return true;
}

bool data_pack_open(const u8* file, usize n, std::vector<u8>& payload, std::string& err) {
    SaveFileInfo info;
    const int r = save_file_decode(file, n, &info, &payload);
    if (r != SAVEF_OK) { err = std::string("the data pack: ") + save_file_error_text(r); return false; }
    if (info.label != "bliss data pack") { err = "a save file, not a data pack"; payload.clear(); return false; }
    return true;
}

} // namespace bliss
