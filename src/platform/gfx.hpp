// The picture, by the PSP's graphics chip: from what the game left in the memory of the arcade board's own chips.
#pragma once

#include "stdint.hpp"

namespace gfx {

constexpr int kWidth = 480, kHeight = 272, kStride = 512;

void init();
void shutdown();
void tiles_changed();  // the 8x8 characters are others now
void frame();          // draws what the video memory says now, to be shown at the next field
void lost();           // the video memory is not what it was (the console slept)
void hide(bool);       // nothing but black (while the game loads)
int waiting();         // pictures done or being done, not yet on show

extern bool g_smooth_road;              // the road in all of the PSP's 272 lines, not the arcade's 224
extern int g_dim;                       // 0 to 255: the scene darker behind the text (the pause)
extern void (*g_overlay)(uint32_t fb);  // text over the finished picture (its place in the video memory)
extern unsigned g_shown;                // pictures shown
extern uint64_t g_wait_us, g_draw_us;   // the processor's wait for the chip; its own work for the picture

}  // namespace gfx
