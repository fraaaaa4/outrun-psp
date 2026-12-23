// OutRun's picture on the PSP's graphics chip. The board's four parts, back to front:
//   the sky's lines of one colour            flat strips
//   two scrolling screens of 8x8 characters   sprites from an atlas (T4, 512 x 512 a page)
//   two roads, a line at a time              flat spans from the road ROM's lines, kept as runs of one value
//   up to 128 zoomed sprites                 one textured rectangle each; their pictures are kept once made
//   a screen of text                         as the scrolling screens
// The game's picture is 398 x 224 dots (Cannonball's wide one); everything is placed in the PSP's 480 x 272 directly.
#include "platform/gfx.hpp"

#include <pspgu.h>
#ifdef __PSP__
#include <pspdisplay.h>
#include <pspge.h>
#include <pspkernel.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "engine/oroad.hpp"
#include "frontend/config.hpp"
#include "video.hpp"

#ifndef __PSP__
extern std::uint8_t g_vram[0x200000];  // (the PC tests' stand-in for the chip has its own)
#endif

namespace gfx {

bool g_smooth_road = true;
int g_dim = 0;
void (*g_overlay)(uint32_t) = nullptr;
unsigned g_shown = 0;
uint64_t g_wait_us = 0, g_draw_us = 0;

namespace {

constexpr int kSrcW = 398, kSrcH = 224;
constexpr float kSx = float(kWidth) / kSrcW, kSy = float(kHeight) / kSrcH;
constexpr uint32_t kFb = kStride * kHeight * 2;  // a picture: 16 bits a dot
// The video memory: three pictures, the characters, the sprites' pictures.
constexpr uint32_t kAtlasAt = kFb * 3, kAtlasPage = 512 * 512 / 2, kAtlasSize = 2 * kAtlasPage;
constexpr uint32_t kCacheAt = kAtlasAt + kAtlasSize, kCacheSize = 0x200000 - kCacheAt;
constexpr uint32_t kVideo = 0x04000000u;

inline uint8_t* video_cpu(uint32_t at) {  // where the processor writes it
#ifdef __PSP__
    return reinterpret_cast<uint8_t*>(0x44000000u + at);
#else
    return g_vram + at;
#endif
}
inline const void* video_ge(uint32_t at) { return reinterpret_cast<const void*>(std::uintptr_t(kVideo + at)); }

uint64_t now_us() {
#ifdef __PSP__
    return sceKernelGetSystemTimeWide();
#else
    return 0;
#endif
}
void write_back(const void* p, std::size_t n) {
#ifdef __PSP__
    sceKernelDcacheWritebackRange(p, unsigned(n));
#else
    (void)p, (void)n;
#endif
}

alignas(64) uint32_t g_list[24 * 1024];
bool g_drawing = false, g_ready = false, g_hidden = false;

// libgu's draw without its call to the system each time: the list goes to the chip when it is finished.
inline void draw(int prim, int type, int count, const void* v) {
    const unsigned a = unsigned(reinterpret_cast<std::uintptr_t>(v));
    sceGuSendCommandi(0x12, type);
    sceGuSendCommandi(0x10, int((a >> 8) & 0xf0000u));
    sceGuSendCommandi(0x01, int(a & 0xffffffu));
    sceGuSendCommandi(0x04, (prim << 16) | count);
}

// ---- corners, one store for everything drawn in a picture
struct Flat {  // GU_COLOR_5551 | GU_VERTEX_16BIT
    uint16_t c;
    int16_t x, y, z;
};
struct Cell {  // GU_TEXTURE_16BIT | GU_VERTEX_16BIT
    uint16_t u, v;
    int16_t x, y, z;
};
struct Zoom {  // GU_TEXTURE_32BITF | GU_VERTEX_32BITF
    float u, v, x, y, z;
};
alignas(64) Flat g_flat[2 * 7000];
alignas(64) Cell g_cells[2 * 6000];
alignas(64) Zoom g_zoom[2 * 128];
int g_nflat = 0, g_ncell = 0, g_nzoom = 0;

inline void rect(int x0, int y0, int x1, int y1, uint16_t c) {
    if (x1 <= x0 || g_nflat + 2 > int(sizeof g_flat / sizeof *g_flat)) return;
    Flat* const f = g_flat + g_nflat;
    f[0] = {c, int16_t(x0), int16_t(y0), 0}, f[1] = {c, int16_t(x1), int16_t(y1), 0};
    g_nflat += 2;
}
void draw_flat(int from) {
    if (g_nflat == from) return;
    sceGuDisable(GU_TEXTURE_2D);
    for (int i = from; i < g_nflat; i += 60000)
        draw(GU_SPRITES, GU_COLOR_5551 | GU_VERTEX_16BIT | GU_TRANSFORM_2D, std::min(60000, g_nflat - i), g_flat + i);
}

// ---- the colours: as the chip reads them, brought up to date between two pictures
alignas(64) uint16_t g_cell_clut[128][16];  // the characters' 128 sets of 8
constexpr uint32_t kShadow = 94u << 24;     // the board darkens to 63%
// The sprites' 128 sets of 16 (0 and 15: nothing). A sprite with a shadow has it where it has 10, and is drawn twice:
// its own dots, then the shadow alone. The board darkens a dot once, however many shadows fall on it: the picture's
// highest bit notes where one lies, and the next one passes it by (the chip's stencil).
alignas(64) uint16_t g_sprite_clut[2][128][16];  // [1]: without 10
alignas(64) uint32_t g_shadow_clut[16];
void colours() {
    bool cells = false, sprites = false;
    for (int w = 0; w < 8; ++w) {
        for (uint32_t m = video.changed[w]; m; m &= m - 1) {
            const int s = w * 32 + __builtin_ctz(m);  // a sixteen of colours
            const uint16_t* const c = video.rgb + s * 16;
            if (s < 0x40) {  // 0x000-0x3ff: characters, two sets of eight
                for (int k = 0; k < 2; ++k)
                    for (int i = 1; i < 8; ++i) g_cell_clut[s * 2 + k][i] = c[k * 8 + i];
                cells = true;
            } else if (s >= 0x80) {
                for (int i = 1; i < 15; ++i) g_sprite_clut[0][s - 0x80][i] = g_sprite_clut[1][s - 0x80][i] = c[i];
                g_sprite_clut[1][s - 0x80][10] = 0;
                sprites = true;
            }
        }
        video.changed[w] = 0;
    }
    if (cells) write_back(g_cell_clut, sizeof g_cell_clut);
    if (sprites) write_back(g_sprite_clut, sizeof g_sprite_clut);
}

// ---- the characters
bool g_atlas_old = true;
void atlas() {  // 64 x 64 of them a page, in the chip's blocks of 16 bytes by 8 lines
    g_atlas_old = false;
    const uint32_t* t = video.tile_layer->tiles;
    for (int i = 0; i < 0x2000; ++i) {
        const int cx = i & 63, cy = i >> 6 & 63;
        auto* d = reinterpret_cast<uint32_t*>(video_cpu(kAtlasAt + uint32_t(i >> 12) * kAtlasPage +
                                                        uint32_t(cy * 2048 + (cx >> 2) * 128 + (cx & 3) * 4)));
        for (int r = 0; r < 8; ++r, ++t) {  // the leftmost dot in the highest four bits -> in the lowest
            uint32_t w = *t;
            w = w >> 16 | w << 16, w = (w >> 8 & 0x00ff00ffu) | (w & 0x00ff00ffu) << 8,
            w = (w >> 4 & 0x0f0f0f0fu) | (w & 0x0f0f0f0fu) << 4;
            d[r * 4] = w;
        }
    }
}

struct Run {
    uint16_t key, u, v, len;  // page * 128 + colours; the first character's place; characters
    int16_t x, y;             // its cell on the screen
};
Run g_runs[3000];
int g_nruns = 0;

// The runs, drawn colour by colour. Neighbours share their edges, rounded once.
void draw_runs(const int16_t* xs, const int16_t* ys) {
    static uint16_t count[256];
    static uint16_t at[256];
    uint8_t keys[256];
    int nk = 0;
    for (int i = 0; i < g_nruns; ++i)
        if (!count[g_runs[i].key]++) keys[nk++] = uint8_t(g_runs[i].key);
    if (!nk) return;
    if (g_ncell + 2 * g_nruns > int(sizeof g_cells / sizeof *g_cells)) {
        for (int i = 0; i < nk; ++i) count[keys[i]] = 0;
        return;
    }
    std::sort(keys, keys + nk);
    int n = g_ncell;
    for (int i = 0; i < nk; ++i) at[keys[i]] = uint16_t(n), n += 2 * count[keys[i]];
    for (int i = 0; i < g_nruns; ++i) {
        const Run& r = g_runs[i];
        Cell* const c = g_cells + at[r.key];
        at[r.key] = uint16_t(at[r.key] + 2);
        c[0] = {r.u, r.v, xs[r.x], ys[r.y], 0};
        c[1] = {uint16_t(r.u + 8 * r.len), uint16_t(r.v + 8), xs[r.x + r.len], ys[r.y + 1], 0};
    }
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(GU_PSM_T4, 0, 0, GU_TRUE);
    sceGuClutMode(GU_PSM_5551, 0, 0xff, 0);
    int page = -1;
    for (int i = 0; i < nk; ++i) {
        const int k = keys[i], m = count[k];
        if (k >> 7 != page) {
            page = k >> 7;
            sceGuTexImage(0, 512, 512, 512, video_ge(kAtlasAt + uint32_t(page) * kAtlasPage));
        }
        sceGuClutLoad(1, g_cell_clut[k & 127]);
        sceGuTexFlush();
        draw(GU_SPRITES, GU_TEXTURE_16BIT | GU_VERTEX_16BIT | GU_TRANSFORM_2D, 2 * m, g_cells + g_ncell);
        g_ncell += 2 * m, count[k] = 0;
    }
}
inline void add_run(int code, int colours, int x, int y) {
    const int key = (code >> 12) * 128 + colours, u = (code & 63) * 8, v = (code >> 6 & 63) * 8;
    if (g_nruns) {
        Run& r = g_runs[g_nruns - 1];
        if (r.key == key && r.y == y && r.x + r.len == x && r.v == v && r.u + 8 * r.len == u) return void(++r.len);
    }
    if (g_nruns < int(sizeof g_runs / sizeof *g_runs))
        g_runs[g_nruns++] = {uint16_t(key), uint16_t(u), uint16_t(v), 1, int16_t(x), int16_t(y)};
}
inline int round_x(float x) { return int(x * kSx + 1024.5f) - 1024; }
inline int round_y(float y) { return int(y * kSy + 1024.5f) - 1024; }

void tile_screen(int k) {  // 1: the back one, 0: the front one
    const hwtiles& t = *video.tile_layer;
    const auto word = [&t](int at) { return uint16_t(t.text_ram[at] << 8 | t.text_ram[at + 1]); };
    const int pages = word(0xe80 + 2 * k);
    int sx = word(0xe98 + 2 * k), sy = word(0xe90 + 2 * k);
    if (sx & 0x8000) sx = word(0xf80 + 0x40 * k);
    if (sy & 0x8000) sy = word(0xf16 + 0x40 * k);
    const int ox = (t.x_clamp - sx) & 0x3ff, oy = sy & 0x1ff, fx = ox & 7, fy = oy & 7;
    const int cols = (kSrcW + fx + 7) / 8, rows = (kSrcH + fy + 7) / 8;
    int16_t xs[64], ys[40];
    for (int i = 0; i <= cols; ++i) xs[i] = int16_t(round_x(float(8 * i - fx)));
    for (int i = 0; i <= rows; ++i) ys[i] = int16_t(round_y(float(8 * i - fy)));
    g_nruns = 0;
    for (int j = 0; j < rows; ++j) {
        const int my = ((oy >> 3) + j) & 63;
        for (int i = 0; i < cols; ++i) {
            const int mx = ((ox >> 3) + i) & 127;
            const int page = pages >> ((my >= 32 ? 8 : 0) + (mx >= 64 ? 4 : 0)) & 15;
            const uint8_t* const p = &t.tile_ram[4096 * page + 128 * (my & 31) + 2 * (mx & 63)];
            const int data = p[0] << 8 | p[1], code = data & 0x1fff;
            if (data & 0x8000 || !code) continue;
            add_run(t.tile_banks[code >> 12] * 0x1000 + (code & 0xfff), data >> 6 & 127, i, j);
        }
    }
    draw_runs(xs, ys);
}
void text_screen() {
    const hwtiles& t = *video.tile_layer;
    static int16_t xs[64], ys[40];
    if (!xs[40])
        for (int i = 0; i < 64; ++i) {
            xs[i] = int16_t(round_x(float(8 * i + config.s16_x_off)));
            if (i < 40) ys[i] = int16_t(round_y(float(8 * i)));
        }
    g_nruns = 0;
    for (int j = 0; j < 28; ++j) {
        const uint8_t* p = &t.text_ram[128 * j + 2 * 24];
        for (int i = 0; i < 40; ++i, p += 2) {
            const int data = p[0] << 8 | p[1], code = data & 0x1ff;
            if (!(data & 0x8000) || !code) continue;
            add_run(t.tile_banks[0] * 0x1000 + code, data >> 9 & 7, i, j);
        }
    }
    draw_runs(xs, ys);
}

// ---- the road
struct Span {
    int16_t from, to;  // dots of the ROM's line of 512
};
struct RoadLine {                 // where the line has each value (3: the ground beside the road, everywhere else)
    uint16_t first[4], count[4];  // of 0, 1, 2 and 7 (the stripe in the middle)
};
RoadLine g_road[256];
Span g_spans[256 * 24];
void road_lines() {
    int n = 0;
    for (int l = 0; l < 256; ++l) {
        const uint8_t* const p = hwroad.roads + 512 * l;  // (the second road's are the same)
        for (int k = 0; k < 4; ++k) {
            const int value = k == 3 ? 7 : k;
            g_road[l].first[k] = uint16_t(n);
            for (int x = 0; x < 512;) {
                if (p[x] != value) {
                    ++x;
                    continue;
                }
                const int from = x;
                while (x < 512 && p[x] == value) ++x;
                if (n < int(sizeof g_spans / sizeof *g_spans)) g_spans[n++] = {int16_t(from), int16_t(x)};
            }
            g_road[l].count[k] = uint16_t(n - g_road[l].first[k]);
        }
    }
}
inline int signed12(int v) { return ((v + 0x800) & 0xfff) - 0x800; }

void road_back() {
    const uint16_t* const ram = hwroad.ramBuff;
    const int control = hwroad.road_control & 3;
    int from = 0, was = -1;
    for (int y = 0; y <= kSrcH; ++y) {
        int c = -1;
        if (y < kSrcH) {
            const int a = ram[y], b = ram[0x100 + y];
            const int first = control < 2 ? a : b, second = control == 1 ? b : control == 2 ? a : 0;
            if (first & 0x800)
                c = first & 0x7f;
            else if (second & 0x800)
                c = second & 0x7f;
        }
        if (y == kSrcH || c != was) {
            if (was >= 0)
                rect(0, round_y(float(from)), kWidth, round_y(float(y)), video.rgb[was | hwroad.color_offset3]);
            from = y, was = c;
        }
    }
}

void road_front() {
    const uint16_t* const ram = hwroad.ramBuff;
    const int control = hwroad.road_control & 3;
    const bool direct = hwroad.road_control & 4;
    const uint16_t* const rgb = video.rgb;
    const int o1 = hwroad.color_offset1, o2 = hwroad.color_offset2, left = 0x5f8 + config.s16_x_off + hwroad.x_offset;
    const auto place = [&](int road, int y, int data) {
        return signed12(ram[(road ? 0x400 : 0x200) + (direct ? (road ? 0x100 + y : y) : data & 0x1ff)] - left);
    };
    for (int r = 0; r < kHeight; ++r) {
        const float fy = (float(r) + .5f) / kSy;
        int y = int(fy);
        const int d[2] = {ram[y], ram[0x100 + y]};
        if (d[0] & d[1] & 0x800) continue;
        if ((control == 0 && d[0] & 0x800) || (control == 3 && d[1] & 0x800)) continue;
        uint16_t c[2][8];
        float at[2];
        const RoadLine* line[2];
        for (int k = 0; k < 2; ++k) {
            const int data = d[k], col = ram[0x600 + (direct ? (k ? 0x100 + y : y) : data & 0x1ff)], s = k * 4,
                      base = k * 8;
            c[k][0] = rgb[o1 ^ base ^ (col >> s & 1)];
            c[k][1] = rgb[o1 ^ (base + 2) ^ (col >> (s + 1) & 1)];
            c[k][2] = rgb[o1 ^ (base + 4) ^ (col >> (s + 2) & 1)];
            c[k][3] = data & 0x200 ? c[k][0] : rgb[o2 ^ (k ? 0x10 : 0) ^ (col >> 8 & 15)];
            c[k][7] = rgb[o1 ^ (base + 6) ^ (col >> (s + 3) & 1)];
            if (data & 0x800) {
                line[k] = nullptr, at[k] = 0;
                continue;
            }
            int index = data >> 1 & 255;
            float h = float(place(k, y, data));
            if (g_smooth_road) {  // between this line of the arcade's and its neighbour, where they belong together
                const float off = fy - float(y) - .5f;
                const int n = off < 0 ? y - 1 : y + 1;
                if (n >= 0 && n < kSrcH) {
                    const int e = ram[k * 0x100 + n], i2 = e >> 1 & 255;
                    const float h2 = float(place(k, n, e)), a = std::fabs(off);
                    if (!(e & 0x800) && std::abs(i2 - index) <= 12 && std::fabs(h2 - h) < 48)
                        index = int(float(index) + float(i2 - index) * a + .5f), h += (h2 - h) * a;
                }
            }
            line[k] = &g_road[index], at[k] = h;
        }
        const auto spans = [&](int k, int value) {
            if (!line[k]) return;
            const int v = value == 7 ? 3 : value;
            const Span *s = g_spans + line[k]->first[v], *const e = s + line[k]->count[v];
            const float o = -at[k] * kSx + 1024.5f;
            for (; s < e; ++s) {
                const int x0 = std::max(int(float(s->from) * kSx + o) - 1024, 0),
                          x1 = std::min(int(float(s->to) * kSx + o) - 1024, kWidth);
                rect(x0, r, x1, r + 1, c[k][value]);
            }
        };
        // Of both roads the board shows one dot; its rule (hwroad.cpp, priority_map) is this order, back to front:
        if (control == 0 || control == 3) {
            const int k = control == 3;
            rect(0, r, kWidth, r + 1, c[k][3]);
            for (int v : {1, 2, 0, 7}) spans(k, v);
        } else if (control == 1) {
            rect(0, r, kWidth, r + 1, c[0][3]);
            spans(1, 1), spans(1, 2), spans(0, 1), spans(0, 2), spans(1, 0), spans(0, 0), spans(1, 7), spans(0, 7);
        } else {
            rect(0, r, kWidth, r + 1, c[1][3]);
            spans(1, 1), spans(1, 2), spans(0, 1), spans(0, 2), spans(0, 0), spans(1, 0), spans(0, 7), spans(1, 7);
        }
    }
}

// ---- the sprites
struct Picture {
    uint32_t key;  // place in the ROM, bank, dots between two lines, read backwards
    uint32_t at;   // in the video memory, or in g_more with the highest bit
    uint16_t rows, stride, width;
    uint16_t next;  // another with the same place in the table
    uint16_t pitch;
};
constexpr int kPictures = 2048;
Picture g_pictures[kPictures];
uint16_t g_table[1024];  // index + 1
int g_npictures = 0;
uint32_t g_used = 0, g_more_used = 0;
constexpr uint32_t kMore = 2u << 20;
alignas(64) uint8_t g_more[kMore];  // what the video memory has no room for

void forget_pictures() {
    g_npictures = 0, g_used = g_more_used = 0;
    std::memset(g_table, 0, sizeof g_table);
}
const Picture* picture(uint32_t addr, int bank, int pitch, bool back, int rows) {
    const uint32_t key = (addr & 0xffff) | uint32_t(bank & 7) << 16 | (back ? 1u << 19 : 0),
                   h = (key * 2654435761u + uint32_t(pitch) * 40503u) >> 22;
    Picture* p = nullptr;
    for (int i = g_table[h]; i && !p; i = g_pictures[i - 1].next)
        if (g_pictures[i - 1].key == key && g_pictures[i - 1].pitch == pitch) p = &g_pictures[i - 1];
    if (p && p->rows >= rows) return p;  // (else it asks for more lines than were made: made again, longer)
    rows = std::min((rows + 7) & ~7, 512);
    const uint32_t* const rom = video.sprite_layer->sprites + 0x10000 * (bank & 3);
    // How wide it is: each line ends after the eight dots whose last but one is 15.
    static uint8_t words[512];
    int w = 1;
    for (int r = 0; r < rows; ++r) {
        uint16_t a = uint16_t(addr + uint32_t(pitch * r));
        int n = 1;
        for (; n < 64; ++n, a = uint16_t(back ? a - 1 : a + 1)) {
            const uint32_t v = rom[a];
            if (back ? (v & 0x0f000000u) == 0x0f000000u : (v & 0xf0u) == 0xf0u) break;
        }
        words[r] = uint8_t(n), w = std::max(w, n);
    }
    const uint32_t stride = uint32_t((w + 3) & ~3) * 4,
                   bytes = stride * uint32_t(rows);  // bytes across: whole blocks of 16
    uint32_t at;
    if (g_used + bytes <= kCacheSize)
        at = kCacheAt + g_used, g_used += bytes;
    else if (g_more_used + bytes <= kMore)
        at = 0x80000000u | g_more_used, g_more_used += bytes;
    else
        return nullptr;
    if (!p) {
        if (g_npictures == kPictures) return nullptr;
        p = &g_pictures[g_npictures++];
        p->next = g_table[h], g_table[h] = uint16_t(g_npictures);
    }
    uint8_t* const to = at & 0x80000000u ? g_more + (at & 0x7fffffffu) : video_cpu(at);
    for (int r = 0; r < rows; ++r) {
        auto* d = reinterpret_cast<uint32_t*>(to + uint32_t(r & ~7) * stride + uint32_t(r & 7) * 16);
        uint16_t a = uint16_t(addr + uint32_t(pitch * r));
        for (int i = 0; i < int(stride / 4); ++i, a = uint16_t(back ? a - 1 : a + 1)) {
            uint32_t v = i < words[r] ? rom[a] : 0;
            if (!back)
                v = v >> 16 | v << 16, v = (v >> 8 & 0x00ff00ffu) | (v & 0x00ff00ffu) << 8,
                v = (v >> 4 & 0x0f0f0f0fu) | (v & 0x0f0f0f0fu) << 4;
            d[(i & ~3) * 8 + (i & 3)] = v;
        }
    }
    if (at & 0x80000000u) write_back(to, bytes);
    p->key = key, p->pitch = uint16_t(pitch), p->at = at, p->rows = uint16_t(rows), p->stride = uint16_t(stride),
    p->width = uint16_t(w * 8);
    return p;
}

int power(int v) {
    int p = 1;
    while (p < v) p <<= 1;
    return p;
}
void sprites() {
    const hwsprites& s = *video.sprite_layer;
    const uint16_t* ram = s.ramBuff;
    const int clip0 = round_x(float(s.x1)), clip1 = round_x(float(s.x2));
    sceGuScissor(clip0, 0, clip1 - clip0, kHeight);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(GU_PSM_T4, 0, 0, GU_TRUE);
    sceGuClutMode(GU_PSM_5551, 0, 0xff, 0);
    sceGuEnable(GU_STENCIL_TEST);
    sceGuStencilFunc(GU_ALWAYS, 0, 0xff);  // a sprite's own dots: no shadow on them yet
    sceGuStencilOp(GU_KEEP, GU_KEEP, GU_REPLACE);
    int colour = -1;
    for (int i = 0; i < 128; ++i, ram += 8) {
        if (ram[0] & 0x8000) break;
        if ((ram[3] >> 12 & 3) != 3 || ram[0] & 0x5000) continue;
        const int height = (ram[5] >> 8) + 1, top = (ram[0] & 0x1ff) - 0x100, down = ram[4] & 0x8000,
                  right = ram[4] & 0x2000;
        const bool back = !(ram[4] & 0x4000);
        const int pitch = ((ram[2] >> 1) | (ram[4] & 0x1000) << 3) >> 8;
        const int shadow = ram[3] >> 14 & 1, set = ram[5] & 0x7f;
        const int vzoom = std::max(ram[3] & 0x7ff, 0x40), hzoom = std::max(ram[4] & 0x7ff, 0x40);
        int x = ram[6];
        if (x < 0x80 && !right) x += 0x200;
        x += config.s16_x_off - 0xbe;
        const int y0 = down ? top : top + 1 - height, y1 = y0 + height;
        if (y1 <= 0 || y0 >= kSrcH) continue;
        const int rows = ((height - 1) * vzoom >> 9) + 1;
        const Picture* p = picture(ram[1], ram[0] >> 9 & 7, pitch, back, rows);
        if (!p) {  // no room: all of them again, from this picture's on
            static int tries = 0;
            if (g_nzoom || tries++ > 8) continue;
            forget_pictures();
            p = picture(ram[1], ram[0] >> 9 & 7, pitch, back, rows);
            if (!p) continue;
        }
        const float w = float(p->width) * 512.0f / float(hzoom), x0 = right ? float(x) : float(x + 1) - w, x1 = x0 + w;
        if (x1 <= 0 || x0 >= kSrcW || g_nzoom + 2 > int(sizeof g_zoom / sizeof *g_zoom)) continue;
        const float vend = std::min(float(height * vzoom) * (1.0f / 512.0f), float(p->rows));
        Zoom* const z = g_zoom + g_nzoom;
        z[0] = {right ? 0.0f : float(p->width), down ? 0.0f : vend, std::floor(x0 * kSx + .5f),
                std::floor(float(y0) * kSy + .5f), 0};
        z[1] = {right ? float(p->width) : 0.0f, down ? vend : 0.0f, std::floor(x1 * kSx + .5f),
                std::floor(float(y1) * kSy + .5f), 0};
        if (z[1].x == z[0].x) z[1].x += 1;  // (never less than a dot)
        if (z[1].y == z[0].y) z[1].y += 1;
        const int c = shadow * 128 + set;
        if (c != colour) sceGuClutLoad(1, g_sprite_clut[shadow][set]), colour = c;
        sceGuTexImage(0, std::min(power(p->width), 512), std::min(power(p->rows), 512), p->stride * 2,
                      p->at & 0x80000000u ? static_cast<const void*>(g_more + (p->at & 0x7fffffffu)) : video_ge(p->at));
        sceGuTexFlush();
        constexpr int kType = GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_2D;
        draw(GU_SPRITES, kType, 2, z);
        if (shadow) {
            sceGuClutMode(GU_PSM_8888, 0, 0xff, 0);
            sceGuClutLoad(2, g_shadow_clut);
            sceGuEnable(GU_BLEND);
            sceGuStencilFunc(GU_NOTEQUAL, 0xff, 0xff);
            draw(GU_SPRITES, kType, 2, z);
            sceGuStencilFunc(GU_ALWAYS, 0, 0xff);
            sceGuDisable(GU_BLEND);
            sceGuClutMode(GU_PSM_5551, 0, 0xff, 0);
            colour = -1;
        }
        g_nzoom += 2;
    }
    sceGuDisable(GU_STENCIL_TEST);
    sceGuScissor(0, 0, kWidth, kHeight);
}

// ---- the pictures' way to the screen
#ifdef __PSP__
// A thread of its own shows them, at the start of the first field after the chip is done with one: a game that comes a
// few milliseconds late to its field, and catches up in the next, does not show it. Three pictures: on show, waiting,
// being drawn.
volatile int g_state[3] = {1, 0, 0};  // 0 free, 1 on show, 2 to be shown
int g_at = 1;
SceUID g_queue = -1, g_free = -1, g_thread = -1;
volatile int g_next[4];
volatile unsigned g_in = 0, g_out = 0;
volatile bool g_stop = false;
int show_thread(SceSize, void*) {
    int shown = 0;
    while (!g_stop) {
        sceKernelWaitSema(g_queue, 1, nullptr);
        if (g_stop || g_out == g_in) continue;
        const int b = g_next[g_out & 3];
        do sceDisplayWaitVblankStart();
        while (g_in - g_out <= 1 && sceGuSync(0, 1) != 0);
        if (g_overlay) g_overlay(uint32_t(b) * kFb);
        sceDisplaySetFrameBuf(reinterpret_cast<void*>(0x44000000u + uint32_t(b) * kFb), kStride,
                              PSP_DISPLAY_PIXEL_FORMAT_5551, PSP_DISPLAY_SETBUF_IMMEDIATE);
        g_state[shown] = 0;
        g_state[b] = 1;
        shown = b;
        g_out = g_out + 1;
        ++g_shown;
        sceKernelSignalSema(g_free, 1);
    }
    sceKernelExitThread(0);
    return 0;
}
void next_picture() {  // one that is neither on show nor waiting for it
    for (;;) {
        for (int i = 0; i < 3; ++i)
            if (!g_state[i]) return void(g_at = i);
        sceKernelWaitSema(g_free, 1, nullptr);
    }
}
#endif

void sync() {
    if (!g_drawing) return;
    const uint64_t t = now_us();
    sceGuSync(0, 0);
    g_wait_us += now_us() - t;
    g_drawing = false;
}

}  // namespace

void init() {
    sceGuInit();
    sceGuStart(GU_DIRECT, g_list);
    sceGuDrawBuffer(GU_PSM_5551, reinterpret_cast<void*>(std::uintptr_t(kFb)), kStride);
    sceGuDispBuffer(kWidth, kHeight, nullptr, kStride);
#ifdef __PSP__
    sceGuOffset(2048 - kWidth / 2, 2048 - kHeight / 2);
    sceGuViewport(2048, 2048, kWidth, kHeight);
    sceGuDepthRange(65535, 0);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_CULL_FACE);
#endif
    sceGuScissor(0, 0, kWidth, kHeight);
    sceGuClearColor(0);
    sceGuClearStencil(0);
    sceGuClear(GU_COLOR_BUFFER_BIT | GU_STENCIL_BUFFER_BIT);
    sceGuFinish();
    sceGuSync(0, 0);
#ifdef __PSP__
    std::memset(video_cpu(0), 0, kFb * 3);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);
    g_queue = sceKernelCreateSema("show_queue", 0, 0, 8, nullptr),
    g_free = sceKernelCreateSema("show_free", 0, 1, 8, nullptr);
    g_thread = sceKernelCreateThread("show", show_thread, 0x11, 0x2000, 0, nullptr);
    sceKernelStartThread(g_thread, 0, nullptr);
#endif
    road_lines();
    g_shadow_clut[10] = kShadow;
    write_back(g_shadow_clut, sizeof g_shadow_clut);
    g_ready = true;
}

void shutdown() {
    if (!g_ready) return;
    sync();
#ifdef __PSP__
    while (g_out != g_in) sceKernelDelayThread(4000);
    g_stop = true;
    sceKernelSignalSema(g_queue, 1);
    sceKernelWaitThreadEnd(g_thread, nullptr);
#endif
    sceGuTerm();
    g_ready = false;
}

void tiles_changed() { g_atlas_old = true; }
void lost() { sync(), g_atlas_old = true, forget_pictures(); }
void hide(bool on) { g_hidden = on; }
int waiting() {
#ifdef __PSP__
    return int(g_in - g_out);
#else
    return 0;
#endif
}

void frame() {
    sync();  // the last list, its corners and colours are free again
    const uint64_t t0 = now_us();
    colours();
    if (g_atlas_old) atlas();
    if (g_more_used > kMore - (256u << 10) || g_npictures > kPictures - 128) forget_pictures();
    g_nflat = g_ncell = g_nzoom = 0;
    sceGuStart(GU_DIRECT, g_list);
#ifdef __PSP__
    const uint64_t t1 = now_us();
    next_picture();
    const uint64_t held = now_us() - t1;
    g_wait_us += held, g_draw_us -= held;
    sceGuDrawBufferList(GU_PSM_5551, reinterpret_cast<void*>(uint32_t(g_at) * kFb), kStride);
#endif
    sceGuScissor(0, 0, kWidth, kHeight);
    sceGuClearColor(0);
    sceGuClearStencil(0);
    sceGuClear(GU_COLOR_BUFFER_BIT | GU_STENCIL_BUFFER_BIT);
    if (video.enabled && !g_hidden) {
        sceGuShadeModel(GU_FLAT);
        sceGuTexWrap(GU_CLAMP, GU_CLAMP);
        sceGuTexFilter(GU_NEAREST, GU_NEAREST);
        sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
        sceGuEnable(GU_ALPHA_TEST);
        sceGuAlphaFunc(GU_GREATER, 0, 0xff);
        sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
        road_back();
        draw_flat(0);
        tile_screen(1), tile_screen(0);
        if (!config.engine.fix_bugs || oroad.horizon_base != ORoad::HORIZON_OFF) {
            const int from = g_nflat;
            road_front();
            draw_flat(from);
        }
        sprites();
        if (g_dim) {
            Flat* f = g_flat + g_nflat;  // a sheet of black over the scene, through its opacity
            struct Sheet {
                uint32_t c;
                int16_t x, y, z, pad;
            };
            auto* s = reinterpret_cast<Sheet*>(f);
            s[0] = {uint32_t(g_dim) << 24, 0, 0, 0, 0}, s[1] = {uint32_t(g_dim) << 24, kWidth, kHeight, 0, 0};
            sceGuDisable(GU_TEXTURE_2D);
            sceGuEnable(GU_BLEND);
            draw(GU_SPRITES, GU_COLOR_8888 | GU_VERTEX_16BIT | GU_TRANSFORM_2D, 2, s);
            sceGuDisable(GU_BLEND);
            g_nflat += 4;
        }
        text_screen();
        sceGuDisable(GU_ALPHA_TEST);
    }
    write_back(g_flat, std::size_t(g_nflat) * sizeof(Flat));
    write_back(g_cells, std::size_t(g_ncell) * sizeof(Cell));
    write_back(g_zoom, std::size_t(g_nzoom) * sizeof(Zoom));
    sceGuFinish();
    g_drawing = true;
#ifdef __PSP__
    g_state[g_at] = 2;
    g_next[g_in & 3] = g_at;
    g_in = g_in + 1;
    sceKernelSignalSema(g_queue, 1);
#endif
    g_draw_us += now_us() - t0;
}

}  // namespace gfx
