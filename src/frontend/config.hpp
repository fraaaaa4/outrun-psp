// What can be set, and what is saved: outrun.cfg (the choices, as text) and outrun.sav (records), in the program's folder.
// The names are those of Cannonball's config.hpp, which the engine uses; what a PSP has no use for keeps one value.
#pragma once

#include <vector>

#include "stdint.hpp"

struct music_t {
    int cmd;  // the sound program's command
    const char* title;
};
struct ttrial_settings_t {
    int laps, traffic;
    uint16_t best_times[15];
};
struct video_settings_t {
    static constexpr int hires = 0, fps_count = 0;
};
struct sound_settings_t {
    int rate = 44100;
    int advertise = 1;    // sound in the attract mode
    int preview = 1;      // the music screen plays them
    int music_timer = 0x30;
    std::vector<music_t> music;
};
struct controls_settings_t {
    static constexpr int GEAR_BUTTON = 0, GEAR_PRESS = 1, GEAR_SEPARATE = 2, GEAR_AUTO = 3;
    int gear = GEAR_SEPARATE;
    int steer_speed = 3, pedal_speed = 4;  // how fast the wheel and the pedals follow the buttons
    static constexpr float rumble = 0;
    static constexpr int haptic = 0;
};
struct smartypi_settings_t {
    static constexpr int enabled = 0, ouputs = 0, cabinet = 1;
};
struct engine_settings_t {
    int dip_time = 0;     // 0 easy to 3 hardest
    int dip_traffic = 1;  // 0 to 3
    bool freeplay = true, freeze_timer = false, disable_traffic = false;
    static constexpr int jap = 0;
    int prototype = 0;
    int randomgen = 1, level_objects = 1;
    bool fix_bugs = true, fix_bugs_backup = true, fix_timer = false;
    static constexpr bool layout_debug = false;
    bool hiscore_delete = true;
    int hiscore_timer = 0x30;
    int new_attract = 1;
    bool grippy_tyres = false, offroad = false, bumper = false, turbo = false;
    int car_pal = 0;
};

class Config {
public:
    video_settings_t video;
    sound_settings_t sound;
    controls_settings_t controls;
    engine_settings_t engine;
    ttrial_settings_t ttrial;
    smartypi_settings_t smartypi;
    enum { CABINET_MOVING, CABINET_UPRIGHT, CABINET_MINI };

    uint16_t s16_width = 398, s16_height = 224, s16_x_off = 39;  // the wide picture, in the game's dots
    int fps = 60, tick_fps = 60;  // 60 and 60: smooth; 60 and 30: as the arcade (the road at 60, the rest at 30)
    int cont_traffic = 3;

    // The PSP's own
    int pedals = 0;     // TYPE A (X, Square) or TYPE B (R, L)
    int automatic = 0;  // the gears
    int smooth = 1;

    Config();
    void folder(const char* path);
    void load();
    void save();
    void apply();
    void load_scores(bool original_mode);
    void save_scores(bool original_mode);
    void load_tiletrial_scores();
    void save_tiletrial_scores();
};
extern Config config;
