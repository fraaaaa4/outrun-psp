// The buttons as the engine asks for them (after Cannonball's sdl2/input.hpp).
#pragma once

#include "stdint.hpp"

class Input {
  public:
    enum presses {
        LEFT,
        RIGHT,
        UP,
        DOWN,
        ACCEL,
        BRAKE,
        GEAR1,
        GEAR2,
        START,
        COIN,
        VIEWPOINT,
        PAUSE,
        STEP,
        TIMER,
        MENU,
        KEYS
    };
    enum limits { SW_LEFT, SW_CENTRE, SW_RIGHT };

    bool keys[KEYS] = {}, keys_old[KEYS] = {};
    bool motor_limits[3] = {};  // (a cabinet's)
    int a_motor = 0;

    bool gamepad = false;  // the nub steers now
    int analog = 0;        // 2: it steers, the pedals are buttons
    int a_wheel = 0x80, a_accel = 0, a_brake = 0;

    bool is_pressed(presses p) const { return keys[p]; }
    bool is_pressed_clear(presses p) {
        const bool k = keys[p];
        keys[p] = false;
        return k;
    }
    bool has_pressed(presses p) const { return keys[p] && !keys_old[p]; }
    void frame_done() {
        for (int i = 0; i < KEYS; ++i) keys_old[i] = keys[i];
    }
};
extern Input input;
