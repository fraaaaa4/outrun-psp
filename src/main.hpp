// What the engine asks of the program round it (after Cannonball's main.hpp).
#pragma once

#include "globals.hpp"

class Audio {
public:
    void clear_wav() {}  // (Cannonball's own tracks from files: not here)
};

namespace cannonball {
extern Audio audio;
extern bool tick_frame;  // this field steps the parts of the game that run 30 times a second
extern int fps_counter;
extern int state;
enum { STATE_BOOT, STATE_INIT_MENU, STATE_MENU, STATE_INIT_GAME, STATE_GAME, STATE_QUIT };
}  // namespace cannonball
