#include "romloader.hpp"

#include <dirent.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct Entry {
    uint32_t crc, size;
    std::string file;       // a loose file
    uint32_t at = 0, packed = 0;  // or a place in the archive
    int method = 0;
    bool in_zip = false;
};
std::string g_folder = "./", g_missing;
std::vector<Entry> g_entries;
std::vector<uint8_t> g_zip;
bool g_looked = false;

uint32_t crc32(const uint8_t* p, std::size_t n) {
    static uint32_t table[256];
    if (!table[1])
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = c & 1 ? 0xedb88320u ^ c >> 1 : c >> 1;
            table[i] = c;
        }
    uint32_t c = ~0u;
    while (n--) c = table[(c ^ *p++) & 255] ^ c >> 8;
    return ~c;
}

// ---- inflate (RFC 1951)
struct Bits {
    const uint8_t *p, *end;
    uint32_t hold = 0;
    int have = 0;
    void need(int n) {
        while (have < n) hold |= uint32_t(p < end ? *p : 0) << have, ++p, have += 8;
    }
    uint32_t take(int n) {
        if (!n) return 0;
        need(n);
        const uint32_t v = hold & ((1u << n) - 1);
        hold >>= n, have -= n;
        return v;
    }
};
struct Huffman {
    uint16_t count[16], symbol[288], fast[512];  // fast: symbol << 4 | length for codes of 9 bits and less
    void make(const uint8_t* lengths, int n) {
        std::memset(count, 0, sizeof count), std::memset(fast, 0, sizeof fast);
        for (int i = 0; i < n; ++i) ++count[lengths[i]];
        count[0] = 0;
        uint16_t at[16] = {}, code[16] = {};
        for (int i = 1; i < 15; ++i) at[i + 1] = uint16_t(at[i] + count[i]), code[i + 1] = uint16_t((code[i] + count[i]) << 1);
        for (int i = 0; i < n; ++i) {
            const int l = lengths[i];
            if (!l) continue;
            symbol[at[l]++] = uint16_t(i);
            uint32_t c = code[l]++, r = 0;
            if (l > 9) continue;
            for (int k = 0; k < l; ++k) r = r << 1 | (c >> k & 1);
            for (; r < 512; r += 1u << l) fast[r] = uint16_t(i << 4 | l);
        }
    }
    int read(Bits& b) const {
        b.need(15);
        if (const int f = fast[b.hold & 511]) return b.hold >>= f & 15, b.have -= f & 15, f >> 4;
        int code = 0, first = 0, index = 0;
        for (int l = 1; l < 16; ++l) {
            code |= int(b.take(1));
            if (code - count[l] < first) return symbol[index + (code - first)];
            index += count[l], first = (first + count[l]) << 1, code <<= 1;
        }
        return -1;
    }
};
bool inflate(const uint8_t* in, std::size_t n, uint8_t* out, std::size_t size) {
    static const uint16_t kLen[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const uint8_t kLenBits[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const uint16_t kDist[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static Huffman lit, dist;
    Bits b{in, in + n};
    std::size_t o = 0;
    for (bool last = false; !last;) {
        last = b.take(1);
        const int type = int(b.take(2));
        uint8_t len[320] = {};
        if (type == 0) {
            b.hold = 0, b.p -= b.have / 8, b.have = 0;
            const uint32_t k = b.take(16);
            b.take(16);
            for (uint32_t i = 0; i < k && o < size; ++i) out[o++] = uint8_t(b.take(8));
            continue;
        }
        if (type == 3) return false;
        if (type == 1) {
            for (int i = 0; i < 288; ++i) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            lit.make(len, 288);
            std::memset(len, 5, 30);
            dist.make(len, 30);
        } else {
            static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            const int nl = int(b.take(5)) + 257, nd = int(b.take(5)) + 1, nc = int(b.take(4)) + 4;
            for (int i = 0; i < nc; ++i) len[order[i]] = uint8_t(b.take(3));
            lit.make(len, 19);
            uint8_t all[320] = {};
            for (int i = 0; i < nl + nd;) {
                const int s = lit.read(b);
                if (s < 0) return false;
                if (s < 16) { all[i++] = uint8_t(s); continue; }
                const uint8_t v = s == 16 && i ? all[i - 1] : 0;
                int k = s == 16 ? 3 + int(b.take(2)) : s == 17 ? 3 + int(b.take(3)) : 11 + int(b.take(7));
                while (k-- && i < nl + nd) all[i++] = v;
            }
            lit.make(all, nl), dist.make(all + nl, nd);
        }
        for (;;) {
            const int s = lit.read(b);
            if (s < 0 || b.p > b.end + 8) return false;
            if (s == 256) break;
            if (s < 256) {
                if (o >= size) return false;
                out[o++] = uint8_t(s);
                continue;
            }
            if (s > 285) return false;
            std::size_t l = kLen[s - 257] + b.take(kLenBits[s - 257]);
            const int ds = dist.read(b);
            if (ds < 0 || ds > 29) return false;
            const std::size_t d = kDist[ds] + b.take(ds < 4 ? 0 : (ds >> 1) - 1);
            if (d > o || o + l > size) return false;
            for (; l--; ++o) out[o] = out[o - d];
        }
    }
    return o == size;
}

bool read_file(const std::string& path, std::vector<uint8_t>& out, long most) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    const bool ok = n > 0 && n <= most;
    if (ok) out.resize(std::size_t(n)), out.resize(std::fread(out.data(), 1, out.size(), f));
    std::fclose(f);
    return ok;
}
uint32_t le(const uint8_t* p, int n) {
    uint32_t v = 0;
    for (int i = n; i--;) v = v << 8 | p[i];
    return v;
}
bool open_zip(const std::string& path) {
    std::vector<uint8_t> z;
    if (!read_file(path, z, 8 << 20) || z.size() < 22) return false;
    std::size_t e = z.size() - 22;
    while (e && le(&z[e], 4) != 0x06054b50) --e;
    if (le(&z[e], 4) != 0x06054b50) return false;
    std::size_t at = le(&z[e + 16], 4);
    std::vector<Entry> found;
    bool ours = false;
    for (int i = int(le(&z[e + 10], 2)); i-- && at + 46 <= z.size() && le(&z[at], 4) == 0x02014b50;) {
        Entry n;
        n.in_zip = true, n.method = int(le(&z[at + 10], 2)), n.crc = le(&z[at + 16], 4), n.packed = le(&z[at + 20], 4), n.size = le(&z[at + 24], 4);
        const uint32_t local = le(&z[at + 42], 4);
        if (local + 30 <= z.size()) {
            n.at = local + 30 + le(&z[local + 26], 2) + le(&z[local + 28], 2);
            if (n.at + n.packed <= z.size()) found.push_back(n);
        }
        ours |= n.crc == 0x1f6cadad;  // (the main program's first file)
        at += 46 + le(&z[at + 28], 2) + le(&z[at + 30], 2) + le(&z[at + 32], 2);
    }
    if (!ours) return false;
    g_zip.swap(z);
    g_entries.insert(g_entries.end(), found.begin(), found.end());
    return true;
}
void look() {
    g_looked = true;
    if (open_zip(g_folder + "outrun.zip")) return;
    for (const char* sub : {"", "roms/"}) {
        const std::string base = g_folder + sub;
        DIR* d = opendir(base.c_str());
        if (!d) continue;
        std::vector<std::string> names;
        while (dirent* e = readdir(d)) names.push_back(e->d_name);
        closedir(d);
        for (const auto& n : names) {
            const std::size_t dot = n.rfind('.');
            if (dot != std::string::npos && (n.substr(dot) == ".zip" || n.substr(dot) == ".ZIP") && open_zip(base + n)) return;
        }
        for (const auto& n : names) {
            std::vector<uint8_t> b;
            if (n[0] == '.' || !read_file(base + n, b, 0x20000) || (b.size() != 0x8000 && b.size() != 0x10000 && b.size() != 0x20000)) continue;
            Entry e;
            e.crc = crc32(b.data(), b.size()), e.size = uint32_t(b.size()), e.file = base + n;
            g_entries.push_back(e);
        }
    }
}

}  // namespace

void rom_folder(const char* path) { g_folder = path; }
const char* rom_missing() { return g_missing.c_str(); }

RomLoader::RomLoader() : rom(nullptr), length(0), loaded(false) {}
RomLoader::~RomLoader() { delete[] rom; }

void RomLoader::init(uint32_t n) {
    delete[] rom;
    length = n, rom = new uint8_t[n]();
}
void RomLoader::unload() {
    delete[] rom;
    rom = nullptr;
}
void RomLoader::set(const uint8_t* data, uint32_t size) {
    init(size);
    std::memcpy(rom, data, size), loaded = true;
}
int RomLoader::load_crc32(const char* name, int offset, int size, uint32_t crc, uint8_t interleave, bool verbose) {
    if (!g_looked) look();
    for (const Entry& e : g_entries) {
        if (e.crc != crc || e.size != uint32_t(size)) continue;
        std::vector<uint8_t> b(e.size);
        if (!e.in_zip) {
            if (!read_file(e.file, b, size)) continue;
        } else if (e.method == 0) std::memcpy(b.data(), &g_zip[e.at], b.size());
        else if (e.method != 8 || !inflate(&g_zip[e.at], e.packed, b.data(), b.size())) continue;
        if (b.size() != e.size || crc32(b.data(), b.size()) != crc) continue;
        for (int i = 0; i < size; ++i) rom[i * interleave + offset] = b[std::size_t(i)];
        return loaded = true, 0;
    }
    if (verbose) g_missing += name, g_missing += '\n';
    return loaded = false, 1;
}
void rom_done() {  // (the archive is not needed any more)
    std::vector<uint8_t>().swap(g_zip);
    g_entries.clear();
}
