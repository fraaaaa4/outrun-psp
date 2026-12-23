// The PSP's graphics chip on a PC: the calls of pspgu that gfx.cpp uses, drawn dot by dot in software into 2 MB of video
// memory. It answers to the same rules as the chip where they matter for the picture (which dots a triangle covers, the
// order of the tests, blending in 8 bits, 5551 with its stencil bit), and it can count what a picture costs.
//   ge_save(name)     the picture as a .ppm
//   ge_count(on)      between on and off: draws, dots and texture fetches by kind, printed at the end
//   g_ge_off          true: lists are read but nothing is drawn (long runs without pictures are much faster)
#include "fake/pspgu.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <map>
#include <string>
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
alignas(64) u8 g_vram[0x200000];
bool g_ge_off = false;
int g_ge_words = 0;
unsigned g_ge_dots = 0, g_ge_prims = 0, g_ge_calls = 0;
namespace {
struct {
    int psm;
    u32 at;
    int stride;
} draw, disp;
int sc[4] = {0, 0, 480, 272}, region_w = 480, region_h = 272;
bool on[16];
bool blocks_ = false;
int filter = 0, tpsm = 0, tw = 1, th = 1, ts = 1, tfunc = GU_TFX_REPLACE;
const u8* tex = nullptr;
u16 clut[512];
int clut_psm = GU_PSM_5551;
int afunc = GU_ALWAYS, aref = 0, bop = 0, bs = 0, bd = 0;
u32 fs = 0, fd = 0;
int sref = 0, sfunc = GU_ALWAYS;
u32 colour = 0xffffffff;
int dither[4][4] = {}, twice = 1;
int vtype = 0;
u32 base = 0;
const u8* corners = nullptr;
alignas(64) u8 mem[2 << 20];
int used = 0, words = 0, most = 0;
void bad(const char* w) {
    static int n = 0;
    if (n++ < 20) std::fprintf(stderr, "GE: bad %s\n", w);
}
const u8* resolve(const void* p) {
    const auto a = reinterpret_cast<std::uintptr_t>(p);
    return a >= 0x04000000 && a < 0x04200000 ? g_vram + (a - 0x04000000) : static_cast<const u8*>(p);
}
// What a picture asks of the chip (GESTAT): dots by state, and what its 8 KB texture cache has to fetch (64 blocks of
// 16 bytes x 8 lines, LRU).
struct Stat {
    unsigned draws = 0, prims = 0, dots = 0, tried = 0, blocks = 0, lines = 0, corners = 0;
};
std::map<std::string, Stat> g_stat;
bool g_count = false;
Stat* st = nullptr;
Stat dummy;
struct Block {
    const u8* a = nullptr;
    unsigned used = 0, rows = 0;
} cache[64];
unsigned tick_ = 0;
void fetched(const u8* p) {
    const std::size_t o = std::size_t(p - tex);
    const int row = ts * (tpsm == GU_PSM_T4 ? 1 : tpsm == GU_PSM_T8 ? 2 : tpsm == GU_PSM_8888 ? 8 : 4) / 2;
    const std::size_t y = o / row, x = o % row;
    const u8* const a = tex + (y & ~std::size_t(7)) * row + (x & ~std::size_t(15));
    Block* l = &cache[0];
    for (Block& b : cache) {
        if (b.a == a) {
            b.used = ++tick_;
            if (!(b.rows >> (y & 7) & 1)) b.rows |= 1u << (y & 7), ++st->lines;
            return;
        }
        if (b.used < l->used) l = &b;
    }
    *l = {a, ++tick_, 1u << (y & 7)}, ++st->blocks, ++st->lines;
}
struct C {
    float r, g, b, a;
};
C of5551(u16 w) {
    return {(w & 31) * 255.f / 31, (w >> 5 & 31) * 255.f / 31, (w >> 10 & 31) * 255.f / 31, w & 0x8000 ? 255.f : 0.f};
}
C of8888(u32 w) { return {float(w & 255), float(w >> 8 & 255), float(w >> 16 & 255), float(w >> 24)}; }
C look(int i) {
    if (clut_psm == GU_PSM_8888) {
        u32 w;
        std::memcpy(&w, clut + 2 * i, 4);
        return of8888(w);
    }
    return of5551(clut[i]);
}
C texel(int u, int v) {
    u = std::clamp(u, 0, tw - 1), v = std::clamp(v, 0, th - 1);
    if (g_count)
        fetched(tex + (tpsm == GU_PSM_T4 ? v * ts / 2 + u / 2
                                         : (v * ts + u) * (tpsm == GU_PSM_T8     ? 1
                                                           : tpsm == GU_PSM_8888 ? 4
                                                                                 : 2)));
    if (blocks_) {
        const int bits = tpsm == GU_PSM_T4 ? 4 : tpsm == GU_PSM_T8 ? 8 : 0, row = ts * bits / 8, x = u * bits / 8;
        if (!bits) bad("blocks");
        const u8 b = tex[(v & ~7) * row + (x & ~15) * 8 + (v & 7) * 16 + (x & 15)];
        return look(bits == 8 ? b : u & 1 ? b >> 4 : b & 15);
    }
    if (tpsm == GU_PSM_T4) {
        const u8 b = tex[v * ts / 2 + u / 2];
        return look(u & 1 ? b >> 4 : b & 15);
    }
    if (tpsm == GU_PSM_T8) return look(tex[v * ts + u]);
    if (tpsm == GU_PSM_8888) {
        u32 w;
        std::memcpy(&w, tex + (v * ts + u) * 4, 4);
        return of8888(w);
    }
    u16 w;
    std::memcpy(&w, tex + (v * ts + u) * 2, 2);
    if (tpsm == GU_PSM_5650) return {(w & 31) * 255.f / 31, (w >> 5 & 63) * 255.f / 63, (w >> 11) * 255.f / 31, 255.f};
    return of5551(w);
}
C sample(float u, float v) {
    if (!filter) return texel(int(std::floor(u)), int(std::floor(v)));
    u -= .5f, v -= .5f;
    const int x = int(std::floor(u)), y = int(std::floor(v));
    const float a = u - x, b = v - y;
    const C p = texel(x, y), q = texel(x + 1, y), r = texel(x, y + 1), s = texel(x + 1, y + 1);
    const auto m = [&](float P, float Q, float R, float S) {
        return (P * (1 - a) + Q * a) * (1 - b) + (R * (1 - a) + S * a) * b;
    };
    return {m(p.r, q.r, r.r, s.r), m(p.g, q.g, r.g, s.g), m(p.b, q.b, r.b, s.b), m(p.a, q.a, r.a, s.a)};
}
void dot(int x, int y, float u, float v, const C& vc) {
    if (x < sc[0] || y < sc[1] || x >= sc[0] + sc[2] || y >= sc[1] + sc[3] || x < 0 || y < 0 || x >= region_w ||
        y >= region_h)
        return;
    ++g_ge_dots;
    if (g_count) ++st->dots;
    C c = vc;
    if (on[GU_TEXTURE_2D]) {
        const C t = sample(u, v);
        if (tfunc == GU_TFX_REPLACE)
            c = t;
        else
            c = {std::min(255.f, t.r * vc.r / 255 * twice), std::min(255.f, t.g * vc.g / 255 * twice),
                 std::min(255.f, t.b * vc.b / 255 * twice), t.a * vc.a / 255};
    }
    if (on[GU_ALPHA_TEST] && afunc == GU_GREATER && !(int(c.a + .5f) > aref)) return;
    u8* const p = g_vram + draw.at + (y * draw.stride + x) * (draw.psm == GU_PSM_8888 ? 4 : 2);
    C d;
    u32 w32 = 0;
    u16 w16 = 0;
    if (draw.psm == GU_PSM_8888)
        std::memcpy(&w32, p, 4), d = of8888(w32);
    else if (draw.psm == GU_PSM_5551)
        std::memcpy(&w16, p, 2), d = of5551(w16);
    else {
        std::memcpy(&w16, p, 2);
        d = {(w16 & 31) * 255.f / 31, (w16 >> 5 & 63) * 255.f / 63, (w16 >> 11) * 255.f / 31, 0};
    }
    if (draw.psm == GU_PSM_5551 && on[GU_STENCIL_TEST]) {
        const int v = w16 & 0x8000 ? 255 : 0;
        if (sfunc == GU_NOTEQUAL ? v == sref : sfunc != GU_ALWAYS) return;
    }
    if (on[GU_BLEND]) {
        const auto f = [&](int k, u32 fix, int ch) -> float {
            if (k == GU_FIX) return float(fix >> (8 * ch) & 255) / 255;
            if (k == GU_DST_COLOR && fix == fs)
                return (ch == 0 ? d.r : ch == 1 ? d.g : d.b) / 255;  // (as the source's factor)
            if (k == GU_SRC_ALPHA) return c.a / 255;
            if (k == GU_ONE_MINUS_SRC_ALPHA) return 1 - c.a / 255;
            std::fprintf(stderr, "blend factor %d\n", k), std::exit(4);
        };
        const auto mix = [&](float s, float t, int ch) {
            const float a = s * f(bs, fs, ch), b = t * f(bd, fd, ch);
            return bop == GU_ADD ? a + b : bop == GU_SUBTRACT ? a - b : b - a;
        };
        c.r = mix(c.r, d.r, 0), c.g = mix(c.g, d.g, 1), c.b = mix(c.b, d.b, 2);
    }
    const auto q = [](float v, int m) { return u32(std::clamp(int(v * m / 255 + .5f), 0, m)); };
    if (draw.psm == GU_PSM_8888) {
        const u32 a = on[GU_STENCIL_TEST] ? u32(sref) : w32 >> 24;
        w32 = q(c.r, 255) | q(c.g, 255) << 8 | q(c.b, 255) << 16 | a << 24, std::memcpy(p, &w32, 4);
    } else if (draw.psm == GU_PSM_5551) {
        w16 = u16(q(c.r, 31) | q(c.g, 31) << 5 | q(c.b, 31) << 10 |
                  (on[GU_STENCIL_TEST] ? (sref ? 0x8000 : 0) : w16 & 0x8000)),
        std::memcpy(p, &w16, 2);
    } else if (on[GU_DITHER]) {  // the 4 x 4 matrix added before the low bits are cut
        const float d = float(dither[y & 3][x & 3]);
        const auto k = [d](float v, int cut) { return u32(std::clamp(int(v + .5f) + int(d), 0, 255) >> cut); };
        w16 = u16(k(c.r, 3) | k(c.g, 2) << 5 | k(c.b, 3) << 11), std::memcpy(p, &w16, 2);
    } else
        w16 = u16(q(c.r, 31) | q(c.g, 63) << 5 | q(c.b, 31) << 11), std::memcpy(p, &w16, 2);
}
struct V {
    float u, v, x, y;
    C c;
};
void tri(const V& a, const V& b, const V& c, const C& flat, bool smooth) {
    const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    if (std::fabs(area) < 1e-6f) return;
    const int x0 = std::max<int>(sc[0], std::floor(std::min({a.x, b.x, c.x}))),
              x1 = std::min<int>(sc[0] + sc[2] - 1, std::ceil(std::max({a.x, b.x, c.x})));
    const int y0 = std::max<int>(sc[1], std::floor(std::min({a.y, b.y, c.y}))),
              y1 = std::min<int>(sc[1] + sc[3] - 1, std::ceil(std::max({a.y, b.y, c.y})));
    const auto edge = [](const V& p, const V& q, float x, float y) {
        return (q.x - p.x) * (y - p.y) - (q.y - p.y) * (x - p.x);
    };
    const auto top_left = [area](const V& p, const V& q) {
        const float dx = (q.x - p.x) * (area > 0 ? 1 : -1), dy = (q.y - p.y) * (area > 0 ? 1 : -1);
        return dy < 0 || (dy == 0 && dx > 0);
    };
    const bool t0 = top_left(b, c), t1 = top_left(c, a), t2 = top_left(a, b);
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            const float px = x + .5f, py = y + .5f;
            const float w0 = edge(b, c, px, py) / area, w1 = edge(c, a, px, py) / area, w2 = edge(a, b, px, py) / area;
            if (w0 < 0 || w1 < 0 || w2 < 0 || (w0 == 0 && !t0) || (w1 == 0 && !t1) || (w2 == 0 && !t2)) continue;
            const C k = smooth ? C{a.c.r * w0 + b.c.r * w1 + c.c.r * w2, a.c.g * w0 + b.c.g * w1 + c.c.g * w2,
                                   a.c.b * w0 + b.c.b * w1 + c.c.b * w2, a.c.a * w0 + b.c.a * w1 + c.c.a * w2}
                               : flat;
            dot(x, y, a.u * w0 + b.u * w1 + c.u * w2, a.v * w0 + b.v * w1 + c.v * w2, k);
        }
}
void run(int prim, int count) {
    if (g_count) {
        char k[160];
        const bool vr = tex >= g_vram && tex < g_vram + sizeof g_vram;
        std::snprintf(k, sizeof k, "%s %-6s %s%s%s %s%s", draw.psm == GU_PSM_8888 ? "to wide  " : "to screen",
                      prim == GU_SPRITES ? "sprite"
                      : prim == GU_LINES ? "line"
                                         : "strip",
                      on[GU_TEXTURE_2D] ? tpsm == GU_PSM_T4     ? "T4   "
                                          : tpsm == GU_PSM_T8   ? "T8   "
                                          : tpsm == GU_PSM_8888 ? "8888 "
                                                                : "5551 "
                                        : "flat ",
                      on[GU_TEXTURE_2D] ? vr        ? blocks_ ? "vram blocks " : "vram "
                                          : blocks_ ? "ram blocks "
                                                    : "ram  "
                                        : "     ",
                      filter && on[GU_TEXTURE_2D] ? "linear" : "      ", on[GU_BLEND] ? "blend " : "      ",
                      tfunc == GU_TFX_REPLACE ? "" : "modulate");
        st = &g_stat[k];
        ++st->draws;
        st->corners += count;
        st->prims += prim == GU_SPRITES ? count / 2 : prim == GU_TRIANGLE_STRIP ? count - 2 : count / 2;
    }
    static std::vector<V> v;
    v.resize(count);
    const u8* p = corners;
    ++g_ge_calls, g_ge_prims += prim == GU_SPRITES ? count / 2 : prim == GU_TRIANGLE_STRIP ? count - 2 : count / 2;
    const bool hasc = (vtype & 0x1c) == GU_COLOR_8888, has16 = (vtype & 0x1c) == GU_COLOR_5551;
    for (V& t : v) {
        t = {};
        t.c = of8888(colour);
        if ((vtype & 3) == 3)
            std::memcpy(&t.u, p, 8), p += 8;
        else if ((vtype & 3) == 2) {
            u16 s[2];
            std::memcpy(s, p, 4), p += 4, t.u = s[0], t.v = s[1];
        }
        if (has16) {
            u16 c;
            std::memcpy(&c, p, 2), p += 2;
            t.c = of5551(c);
        }
        if (hasc) {
            u32 c;
            std::memcpy(&c, p, 4), p += 4, t.c = of8888(c);
        }
        if ((vtype & 0x180) == GU_VERTEX_32BITF)
            std::memcpy(&t.x, p, 8), p += 12;
        else {
            std::int16_t s[3];
            std::memcpy(s, p, 6), p += 6, t.x = s[0], t.y = s[1];
            if (hasc) p += 2;
        }
    }
    corners = p;
    if (g_ge_off && draw.stride != 1024) return;  // (what is kept in video memory is always drawn)
    if (prim == GU_SPRITES)
        for (int i = 0; i + 1 < count; i += 2) {
            const V &a = v[i], &b = v[i + 1];
            const float x0 = std::min(a.x, b.x), x1 = std::max(a.x, b.x), y0 = std::min(a.y, b.y),
                        y1 = std::max(a.y, b.y);
            for (int y = std::max<int>(std::ceil(y0 - .5f), sc[1]); y + .5f < y1 && y < sc[1] + sc[3]; y++)
                for (int x = std::max<int>(std::ceil(x0 - .5f), sc[0]); x + .5f < x1 && x < sc[0] + sc[2]; x++)
                    dot(x, y, a.u + (b.u - a.u) * (x + .5f - a.x) / (b.x - a.x),
                        a.v + (b.v - a.v) * (y + .5f - a.y) / (b.y - a.y), b.c);
        }
    else if (prim == GU_TRIANGLE_STRIP)
        for (int i = 0; i + 2 < count; i++) tri(v[i], v[i + 1], v[i + 2], v[i + 2].c, hasc);
    else if (prim == GU_LINES)
        for (int i = 0; i + 1 < count; i += 2) {
            const float dx = v[i + 1].x - v[i].x, dy = v[i + 1].y - v[i].y;
            const int n = std::max(1, int(std::max(std::fabs(dx), std::fabs(dy))));
            if (n > 4000) continue;
            for (int k = 0; k <= n; k++) dot(int(v[i].x + dx * k / n), int(v[i].y + dy * k / n), 0, 0, v[i].c);
        }
    else
        std::fprintf(stderr, "prim %d\n", prim), std::exit(4);
}
}  // namespace
std::uint64_t sceKernelGetSystemTimeWide() {
    return std::uint64_t(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}
void sceGuSetDither(const ScePspIMatrix4* m) {
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) dither[y][x] = (&m->x)[y].v[x];
}
void ge_count(bool on_) {
    g_count = on_;
    if (!on_) {
        std::printf("%-52s %6s %6s %7s %7s %7s\n", "", "draws", "prims", "dots", "blocks", "lines");
        Stat t;
        for (auto& [k, v] : g_stat) {
            std::printf("%-52s %6u %6u %7u %7u %7u\n", k.c_str(), v.draws, v.prims, v.dots, v.blocks, v.lines);
            t.dots += v.dots, t.blocks += v.blocks, t.lines += v.lines, t.draws += v.draws, t.prims += v.prims;
        }
        std::printf("%-52s %6u %6u %7u %7u %7u\n", "all", t.draws, t.prims, t.dots, t.blocks, t.lines);
        g_stat.clear();
    }
}
void sceGuStart(int, void*) {
    if (words > most) most = words, std::fprintf(stderr, words > 60000 ? "GE: list of %d words\n" : "", words);
    g_ge_words = most, words = 0, used = 0, g_ge_dots = g_ge_prims = g_ge_calls = 0;
}
void sceGuDrawBuffer(int psm, void* p, int s) { draw = {psm, u32(reinterpret_cast<std::uintptr_t>(p)), s}; }
void sceGuDrawBufferList(int psm, void* p, int s) { draw = {psm, u32(reinterpret_cast<std::uintptr_t>(p)), s}; }
void sceGuDispBuffer(int, int, void* p, int s) { disp = {GU_PSM_5650, u32(reinterpret_cast<std::uintptr_t>(p)), s}; }
void sceGuSwapBuffers() { std::swap(draw, disp); }
void sceGuScissor(int x, int y, int w, int h) { sc[0] = x, sc[1] = y, sc[2] = w, sc[3] = h; }
void sceGuEnable(int k) { on[k] = true; }
void sceGuDisable(int k) { on[k] = false; }
void sceGuTexFilter(int m, int) { filter = m; }
void sceGuTexFlush_() {
    for (Block& b : cache) b = {};
}
void sceGuTexMode(int p, int, int, int sw) { tpsm = p, blocks_ = sw != 0; }
void sceGuTexImage(int, int w, int h, int s, const void* p) {
    words += 4;
    if (std::uintptr_t(p) & 15) bad("texture");
    if ((w & (w - 1)) || (h & (h - 1)) || w > 512 || h > 512) bad("texture size");
    if (s * (tpsm == 4 ? 4 : tpsm == 5 ? 8 : tpsm == 3 ? 32 : 16) % 128) bad("stride");
    tw = w, th = h, ts = s, tex = resolve(p);
}
void sceGuTexFunc(int f, int) { tfunc = f, twice = 1; }
void sceGuClutMode(unsigned p, unsigned, unsigned, unsigned) { clut_psm = p; }
void sceGuClutLoad(int n, const void* p) {
    words += 3;
    if (std::uintptr_t(p) & 15) bad("clut");
    std::memcpy(clut, p, n * 32);
}
void sceGuAlphaFunc(int f, int r, int) { afunc = f, aref = r; }
void sceGuBlendFunc(int o, int s, int d, unsigned a, unsigned b) { bop = o, bs = s, bd = d, fs = a, fd = b; }
void sceGuStencilFunc(int f, int r, int) { sref = r, sfunc = f; }
void sceGuStencilOp(int, int, int) {}
void* sceGuGetMemory(int n) {
    void* p = mem + used + 4;
    used += (n + 15 + 4) & ~15;
    words += n / 4 + 3;
    if (used > int(sizeof mem)) std::exit(5);
    return p;
}
void sceGuDrawArray(int prim, int t, int n, const void*, const void* p) {
    words += 5, vtype = t, corners = static_cast<const u8*>(p), run(prim, n);
}
void sceGuSendCommandi(int c, int a) {
    ++words;
    if (c == 0x12)
        vtype = a;
    else if (c == 0x10)
        base = u32(a);
    else if (c == 0x01)
        corners = reinterpret_cast<const u8*>(std::uintptr_t((base & 0xf0000u) << 8 | u32(a)));
    else if (c == 0x55)
        colour = (colour & 0xff000000) | u32(a);
    else if (c == 0x58)
        colour = (colour & 0xffffff) | u32(a) << 24;
    else if (c == 0xc9)
        tfunc = a & 7, twice = a & 0x10000 ? 2 : 1;
    else if (c == 0x16)
        region_w = (a & 1023) + 1, region_h = (a >> 10 & 1023) + 1;
    else if (c == 0x04)
        run(a >> 16 & 7, a & 0xffff);
    else
        std::fprintf(stderr, "command %x\n", c), std::exit(4);
}
// The finished frame (the buffer just drawn), as a PPM.
bool ge_save(const char* name) {
    FILE* f = std::fopen(name, "wb");
    if (!f) return false;
    std::fprintf(f, "P6 480 272 255\n");
    for (int y = 0; y < 272; y++)
        for (int x = 0; x < 480; x++) {
            u16 w;
            std::memcpy(&w, g_vram + draw.at + (y * draw.stride + x) * 2, 2);
            std::fputc((w & 31) * 255 / 31, f), std::fputc((w >> 5 & 31) * 255 / 31, f),
                std::fputc((w >> 10 & 31) * 255 / 31, f);
        }
    return std::fclose(f) == 0;
}

void ge_raw(FILE* f) {
    static unsigned char o[480 * 272 * 3];
    unsigned char* q = o;
    for (int y = 0; y < 272; y++)
        for (int x = 0; x < 480; x++) {
            u16 w;
            std::memcpy(&w, g_vram + draw.at + (y * draw.stride + x) * 2, 2);
            *q++ = (w & 31) * 255 / 31, *q++ = (w >> 5 & 63) * 255 / 63, *q++ = (w >> 11) * 255 / 31;
        }
    std::fwrite(o, 1, sizeof o, f);
}

static unsigned g_clear = 0;
void sceGuClearColor(unsigned c) { g_clear = c; }
void sceGuClear(int) {
    if (g_ge_off) return;
    const u16 w = 0;
    for (int y = 0; y < 272; ++y)
        for (int x = 0; x < 480; ++x) std::memcpy(g_vram + draw.at + (y * draw.stride + x) * 2, &w, 2);
}
