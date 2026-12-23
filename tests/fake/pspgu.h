// The parts of pspgu that gfx.cpp uses, for the PC: drawn in software into an emulated video memory
// (softge.cpp).
#pragma once
#include <cstdint>
#include <cstddef>
enum { GU_DIRECT };
enum { GU_PSM_5650, GU_PSM_5551, GU_PSM_4444, GU_PSM_8888, GU_PSM_T4, GU_PSM_T8 };
enum {
    GU_ALPHA_TEST,
    GU_DEPTH_TEST,
    GU_SCISSOR_TEST,
    GU_STENCIL_TEST,
    GU_BLEND,
    GU_CULL_FACE,
    GU_TEXTURE_2D = 9,
    GU_DITHER = 11
};
struct ScePspIVector4 {
    int v[4];
};
struct ScePspIMatrix4 {
    ScePspIVector4 x, y, z, w;
};
void sceGuSetDither(const ScePspIMatrix4*);
enum { GU_NEVER, GU_ALWAYS, GU_EQUAL, GU_NOTEQUAL, GU_LESS, GU_LEQUAL, GU_GREATER, GU_GEQUAL };
enum { GU_FLAT, GU_SMOOTH };
enum { GU_NEAREST, GU_LINEAR };
enum { GU_REPEAT, GU_CLAMP };
enum { GU_TFX_MODULATE, GU_TFX_DECAL, GU_TFX_BLEND, GU_TFX_REPLACE, GU_TFX_ADD };
enum { GU_TCC_RGB, GU_TCC_RGBA };
enum { GU_KEEP, GU_ZERO, GU_REPLACE };
enum { GU_ADD, GU_SUBTRACT, GU_REVERSE_SUBTRACT, GU_MIN, GU_MAX, GU_ABS };
enum { GU_SRC_COLOR, GU_ONE_MINUS_SRC_COLOR, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, GU_DST_COLOR = 0, GU_FIX = 10 };
enum { GU_POINTS, GU_LINES, GU_LINE_STRIP, GU_TRIANGLES, GU_TRIANGLE_STRIP, GU_TRIANGLE_FAN, GU_SPRITES };
enum {
    GU_TEXTURE_16BIT = 2,
    GU_TEXTURE_32BITF = 3,
    GU_COLOR_5650 = 4 << 2,
    GU_COLOR_5551 = 5 << 2,
    GU_COLOR_8888 = 7 << 2,
    GU_VERTEX_16BIT = 2 << 7,
    GU_VERTEX_32BITF = 3 << 7,
    GU_TRANSFORM_2D = 1 << 23
};
enum { GU_FALSE, GU_TRUE };
typedef int SceUID;
std::uint64_t sceKernelGetSystemTimeWide();
inline void sceKernelDcacheWritebackRange(const void*, unsigned) {}
inline void sceKernelDcacheWritebackInvalidateRange(const void*, unsigned) {}
inline void sceGuInit() {}
inline void sceGuTerm() {}
void sceGuStart(int, void*);
inline int sceGuFinish() { return 0; }
inline int sceGuSync(int, int) { return 0; }
void sceGuDrawBuffer(int, void*, int);
void sceGuDrawBufferList(int, void*, int);
void sceGuDispBuffer(int, int, void*, int);
void sceGuSwapBuffers();
inline void sceGuDisplay(int) {}
inline void sceDisplayWaitVblankStart() {}
inline void sceGuOffset(int, int) {}
inline void sceGuViewport(int, int, int, int) {}
void sceGuScissor(int, int, int, int);
void sceGuEnable(int);
void sceGuDisable(int);
inline void sceGuShadeModel(int) {}
enum { GU_CALLBACK_SIGNAL = 1, GU_CALLBACK_FINISH = 4 };
inline void sceGuSetCallback(int, void (*)(int)) {}
void sceGuTexFlush_();
inline void sceGuTexFlush() { sceGuTexFlush_(); }
inline void sceGuTexWrap(int, int) {}
void sceGuTexFilter(int, int);
void sceGuTexMode(int, int, int, int);
void sceGuTexImage(int, int, int, int, const void*);
void sceGuTexFunc(int, int);
void sceGuClutMode(unsigned, unsigned, unsigned, unsigned);
void sceGuClutLoad(int, const void*);
void sceGuAlphaFunc(int, int, int);
void sceGuBlendFunc(int, int, int, unsigned, unsigned);
void sceGuStencilFunc(int, int, int);
void sceGuStencilOp(int, int, int);
void* sceGuGetMemory(int);
void sceGuDrawArray(int, int, int, const void*, const void*);
void sceGuSendCommandi(int, int);
enum { GU_COLOR_BUFFER_BIT = 1, GU_STENCIL_BUFFER_BIT = 2 };
inline void sceGuClearStencil(unsigned) {}
void sceGuClearColor(unsigned);
void sceGuClear(int);
inline void sceGuDepthBuffer(void*, int) {}
inline void sceGuDepthRange(int, int) {}
inline void sceGuDepthFunc(int) {}
inline void sceGuFrontFace(int) {}
enum { GU_CW, GU_CCW };
