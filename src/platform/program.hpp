// The program round the game: a field of the PSP's 60 a second at a time. No PSP headers: the PC tests run it too.
#pragma once

#include "stdint.hpp"

namespace program {

// The PSP's buttons, as sceCtrl gives them
enum Button : uint32_t {
    kSelect = 1,
    kStart = 8,
    kUp = 0x10,
    kRight = 0x20,
    kDown = 0x40,
    kLeft = 0x80,
    kL = 0x100,
    kR = 0x200,
    kTriangle = 0x1000,
    kCircle = 0x2000,
    kCross = 0x4000,
    kSquare = 0x8000
};

bool start();  // the ROMs, the settings; false: something is missing (rom_missing)
void field(uint32_t buttons, int nub_x, int nub_y);
int sound(int16_t* out, int samples);  // the next of the sound, stereo at 44100 Hz (735 a field, at most 1024)

void hold();  // into the pause, if there is a race
extern bool g_paused;
extern int g_old_sound;  // (tests)

}  // namespace program
