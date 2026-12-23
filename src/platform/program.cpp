#include "platform/program.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "engine/audio/osoundint.hpp"
#include "engine/oferrari.hpp"
#include "engine/ohiscore.hpp"
#include "engine/ohud.hpp"
#include "engine/oinitengine.hpp"
#include "engine/oinputs.hpp"
#include "engine/olevelobjs.hpp"
#include "engine/ologo.hpp"
#include "engine/omusic.hpp"
#include "engine/opalette.hpp"
#include "engine/oroad.hpp"
#include "engine/osprites.hpp"
#include "engine/ostats.hpp"
#include "engine/otiles.hpp"
#include "engine/outrun.hpp"
#include "frontend/config.hpp"
#include "frontend/ttrial.hpp"
#include "main.hpp"
#include "platform/gfx.hpp"
#include "platform/input.hpp"
#include "roms.hpp"
#include "video.hpp"

Input input;

namespace cannonball {
Audio audio;
bool tick_frame = true;
int fps_counter = 0;
int state = STATE_BOOT;
}  // namespace cannonball

namespace program {

bool g_paused = false;
int g_old_sound = 0;

namespace {

using cannonball::state;

int g_frame = 0;
uint32_t g_hit = 0, g_held = 0;  // buttons pressed in this field; held
uint32_t g_mute = 0;             // held since the last screen's choice: not this one's until they are let go
uint32_t g_kept = 0;             // pressed since the game last looked
void mute() { g_mute = g_held, g_kept = 0; }
TTrial* g_trial = nullptr;

// ---- the choices, one list for the main menu's OPTIONS and for the pause: the same words, the same settings
struct Line {
    const char* name;
    const char* (*value)();
    void (*change)(int by);
};
const char* const kLevels[5] = {"EASY", "NORMAL", "HARD", "HARDEST", nullptr};
int cycle(int v, int by, int n) { return ((v + by) % n + n) % n; }
const Line kControls = {"CONTROLS", [] { return config.pedals ? "TYPE B" : "TYPE A"; },
                        [](int) { config.pedals ^= 1; }};
const Line kGears = {"GEARS", [] { return config.automatic ? "AUTOMATIC" : "MANUAL"; },
                     [](int) { config.automatic ^= 1; }};
const Line kMotion = {"MOTION", [] { return config.smooth ? "SMOOTH" : "ARCADE"; }, [](int) { config.smooth ^= 1; }};
const Line kTime = {"TIME", [] { return config.engine.freeze_timer ? "NO LIMIT" : kLevels[config.engine.dip_time]; },
                    [](int by) {
                        const int v = cycle(config.engine.freeze_timer ? 4 : config.engine.dip_time, by, 5);
                        config.engine.freeze_timer = v == 4, config.engine.dip_time = v & 3;
                    }};
const Line kTraffic = {"TRAFFIC",
                       [] { return config.engine.disable_traffic ? "NONE" : kLevels[config.engine.dip_traffic]; },
                       [](int by) {
                           const int v = cycle(config.engine.disable_traffic ? 4 : config.engine.dip_traffic, by, 5);
                           config.engine.disable_traffic = v == 4, config.engine.dip_traffic = v & 3;
                       }};
const Line kLaps = {"LAPS",
                    [] {
                        static char s[2];
                        return s[0] = char('0' + config.ttrial.laps), static_cast<const char*>(s);
                    },
                    [](int by) { config.ttrial.laps = 1 + cycle(config.ttrial.laps - 1, by, 5); }};

void beep() {  // (the pause is silent)
    if (!g_paused) osoundint.queue_sound(sound::BEEP1);
}
void text(int x, int y, const char* s, int colour) {
    ohud.blit_text_new(uint16_t(x), uint16_t(y), s, uint16_t(colour));
}
void centre(int y, const char* s, int colour) { text(20 - int(std::strlen(s)) / 2, y, s, colour); }
void car(int x, int y) {
    video.write_text32(ohud.translate(uint16_t(x), uint16_t(y)), roms.rom0.read32(TILES_MINICARS1));
}

struct Page {
    const char* const* names;  // null where the line is a setting
    const Line* const* lines;
    int n;
};
void draw_page(const Page& p, int cursor, int top) {
    for (int i = 0; i < p.n; ++i) {
        const int y = top + 2 * i;
        const Line* const l = p.lines ? p.lines[i] : nullptr;
        if (!l) {
            centre(y, p.names[i], OHud::GREEN);
            if (i == cursor) car(20 - int(std::strlen(p.names[i])) / 2 - 3, y);
            continue;
        }
        text(11, y, l->name, OHud::GREEN), text(21, y, l->value(), OHud::PINK);
        if (i == cursor) car(8, y);
    }
}
// What the buttons do now, under the list
void draw_buttons(int y) {
    centre(y, config.pedals ? "R ACCELERATOR   L BRAKE" : "X ACCELERATOR   SQUARE BRAKE", OHud::GREY);
    if (config.automatic)
        centre(y + 2, "TRIANGLE VIEW", OHud::GREY);
    else
        centre(y + 2, config.pedals ? "CIRCLE HIGH   SQUARE LOW   TRIANGLE VIEW" : "R HIGH   L LOW   TRIANGLE VIEW",
               OHud::GREY);
}
// Up and down, a change or a choice: 0, -1 or 1 (left, right) or 2 (X)
int page_input(int& cursor, int n) {
    static int nub = 0, wait = 0;
    uint32_t hit = g_hit;
    const int s = input.a_wheel < 0x60   ? kLeft
                  : input.a_wheel > 0xa0 ? kRight
                                         : 0;  // (the nub: once, then again and again)
    if (s != nub)
        nub = s, wait = 24, hit |= uint32_t(s);
    else if (s && --wait < 0)
        wait = 8, hit |= uint32_t(s);
    if (hit & (kUp | kDown)) cursor = cycle(cursor, hit & kUp ? -1 : 1, n), beep();
    return hit & (kCross | kStart) ? 2 : hit & kLeft ? -1 : hit & kRight ? 1 : 0;
}
void changed() {
    config.apply();
    config.save();
    beep();
}

// ---- the main menu, over the logo and the road
constexpr int16_t kLogoY = -60;
constexpr uint16_t kHorizon = 0x3a0;
constexpr int kIdle = 40 * 60;  // fields until the demonstration
enum { kMain, kOptions } g_page = kMain;
int g_cursor = 0, g_idle = 0;
bool g_in_trial = false, g_kept_time = false;

const char* const kMainNames[] = {"ARCADE", "NONSTOP", "TIME TRIAL", "OPTIONS"};
const char* const kOptionNames[] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, "BACK"};
const Line* const kOptionLines[] = {&kControls, &kGears, &kMotion, &kTime, &kTraffic, &kLaps, nullptr};
const Page kMainPage = {kMainNames, nullptr, 4}, kOptionPage = {kOptionNames, kOptionLines, 7};

void menu_start() {
    if (outrun.ttrial.new_high_score) outrun.ttrial.new_high_score = false, g_trial->update_best_time();
    outrun.select_course(false, config.engine.prototype != 0);
    video.enabled = true;
    video.sprite_layer->set_x_clip(false);
    video.sprite_layer->reset();
    video.clear_text_ram();
    video.tile_layer->restore_tiles();
    ologo.enable(kLogoY);
    oroad.stage_lookup_off = 9;
    oinitengine.init_road_seg_master();
    opalette.setup_sky_palette();
    opalette.setup_ground_color();
    opalette.setup_road_centre();
    opalette.setup_road_stripes();
    opalette.setup_road_side();
    opalette.setup_road_colour();
    otiles.setup_palette_hud();
    oroad.init();
    oroad.road_ctrl = ORoad::ROAD_R0;
    oroad.horizon_set = 1;
    oroad.horizon_base = kHorizon + 0x100;
    oinitengine.rd_split_state = OInitEngine::SPLIT_NONE;
    oinitengine.car_increment = 0;
    oinitengine.change_width = 0;
    outrun.game_state = GS_INIT;
    osoundint.has_booted = true;
    osoundint.init();
    g_page = kMain, g_idle = 0, g_in_trial = false;
    state = cannonball::STATE_MENU;
}
enum Start { kDemo, kMusic };
void game_start(int mode, Start how) {
    config.engine.fix_bugs = config.engine.fix_bugs_backup;
    outrun.cannonball_mode = mode;
    if (mode == Outrun::MODE_CONT)
        outrun.custom_traffic = uint8_t(config.engine.disable_traffic ? 0 : config.engine.dip_traffic + 2);
    osoundint.queue_clear();
    cannonball::tick_frame = true;
    outrun.init();
    if (how == kMusic) {  // straight to the choice of the music, as with a coin
        outrun.init_attract();
        oroad.horizon_set = 1;  // (or the road's first turn would bring it into the picture)
        ostats.credits = 1;
        outrun.game_state = GS_INIT_MUSIC;
    }
    mute();
    state = cannonball::STATE_GAME;
}
void menu_road() {  // the road comes up, then rolls
    if (oroad.horizon_base > kHorizon) {
        oroad.horizon_base = std::max<int>(oroad.horizon_base - 1, kHorizon);
    } else {
        constexpr uint32_t speed = 50u << 16;
        oinitengine.car_increment = std::min(oinitengine.car_increment + (1u << 14), speed);
        const uint32_t step = 0x12f * (oinitengine.car_increment >> 16);
        oroad.road_pos_change = step;
        oroad.road_pos += step;
        if (oroad.road_pos >> 16 > ROAD_END) oroad.road_pos = 0;
        oinitengine.update_road();
        oinitengine.set_granular_position();
        oroad.road_width_bak = oroad.road_width >> 16;
        oroad.car_x_bak = -oroad.road_width_bak;
        oinitengine.car_x_pos = oroad.car_x_bak;
    }
    if (g_frame & 1) {
        if (g_page == kMain) ologo.tick();
        osprites.sprite_copy();
        osprites.update_sprites();
    }
    oroad.tick();
}
void menu_tick() {
    if (g_in_trial) {  // the map, to choose a stage
        if (!cannonball::tick_frame) return;
        if (g_hit & kCircle) return menu_start();
        const int r = g_trial->tick();
        if (r == TTrial::INIT_GAME)
            game_start(Outrun::MODE_TTRIAL, kDemo);
        else if (r == TTrial::BACK_TO_MENU)
            menu_start();
        return;
    }
    video.clear_text_ram();
    const Page& page = g_page == kMain ? kMainPage : kOptionPage;
    const int go = page_input(g_cursor, page.n);
    if (g_held || go) g_idle = 0;
    if (g_page == kMain) {
        if (go == 2) {
            beep();
            switch (g_cursor) {
            case 0: return game_start(Outrun::MODE_ORIGINAL, kMusic);
            case 1: return game_start(Outrun::MODE_CONT, kMusic);
            case 2:
                config.ttrial.traffic = config.engine.disable_traffic ? 0 : config.engine.dip_traffic + 2;
                g_in_trial = true;
                mute();
                g_trial->init();
                return;
            default: g_page = kOptions, g_cursor = 0, ologo.disable();
            }
        } else if (++g_idle > kIdle)
            return game_start(Outrun::MODE_ORIGINAL, kDemo);
    } else {
        const Line* const l = kOptionLines[g_cursor];
        if (l && go)
            l->change(go < 0 ? -1 : 1), changed();
        else if ((!l && go == 2) || g_hit & kCircle)
            g_page = kMain, g_cursor = 3, ologo.enable(kLogoY), beep();
    }
    if (g_page == kMain)
        draw_page(kMainPage, g_cursor, 16);
    else
        ohud.blit_text_big(3, "OPTIONS"), draw_page(kOptionPage, g_cursor, 7), draw_buttons(23);
    menu_road();
}

// ---- the pause: over the race, which stands still
const char* const kPauseNames[] = {"CONTINUE", "RESTART", nullptr, nullptr, nullptr, "MAIN MENU"};
const Line* const kPauseLines[] = {nullptr, nullptr, &kControls, &kGears, &kMotion, nullptr};
const Page kPausePage = {kPauseNames, kPauseLines, 6};
uint8_t g_text[0x1000];  // the race's own text meanwhile
int g_pause_cursor = 0;

bool can_pause() {
    if (state != cannonball::STATE_GAME) return false;
    const int s = outrun.game_state;
    return (s >= GS_START1 && s <= GS_INGAME) || s == GS_BONUS;
}
void pause(bool on) {
    if (on == g_paused) return;
    g_paused = on, gfx::g_dim = on ? 150 : 0;
    uint8_t* const t = video.tile_layer->text_ram;
    if (on) {
        std::memcpy(g_text, t, sizeof g_text);
        std::memset(t, 0, 0xe00);  // (the scroll registers behind it stay)
        g_pause_cursor = 0;
    } else
        std::memcpy(t, g_text, 0xe00);
}
void restart() {
    if (outrun.cannonball_mode == Outrun::MODE_TTRIAL) {
        outrun.ttrial.current_lap = 0, outrun.ttrial.overtakes = outrun.ttrial.crashes = outrun.ttrial.vehicle_cols = 0;
        outrun.ttrial.new_high_score = false;
    }
    osoundint.queue_clear();
    osoundint.queue_sound(sound::RESET);
    ostats.init(outrun.cannonball_mode == Outrun::MODE_TTRIAL);
    ostats.credits = 1;
    outrun.game_state = GS_INIT_GAME;
}
void pause_tick() {
    mute();
    const int go = page_input(g_pause_cursor, kPausePage.n);
    const Line* const l = kPauseLines[g_pause_cursor];
    if (l && go)
        l->change(go < 0 ? -1 : 1), changed();
    else if (g_hit & kCircle || (g_hit & kStart) || (go == 2 && g_pause_cursor == 0)) {
        g_mute = g_hit & (kCircle | kStart);  // (the gas held through the pause goes on)
        return pause(false);
    } else if (go == 2) {
        const bool again = g_pause_cursor == 1;
        pause(false);
        if (again) return restart();
        state = cannonball::STATE_INIT_MENU;
        return;
    }
    std::memset(video.tile_layer->text_ram, 0, 0xe00);
    ohud.blit_text_big(6, "PAUSE");
    draw_page(kPausePage, g_pause_cursor, 10);
    draw_buttons(23);
}

// ---- the buttons as the game's controls
void controls(uint32_t b, int nub) {
    const bool race = can_pause() || (state == cannonball::STATE_GAME && outrun.game_state >= GS_START1 &&
                                      outrun.game_state <= GS_BONUS);
    bool* const k = input.keys;
    k[Input::LEFT] = b & kLeft, k[Input::RIGHT] = b & kRight, k[Input::UP] = b & kUp, k[Input::DOWN] = b & kDown;
    k[Input::ACCEL] = b & (config.pedals && race ? kR : kCross);
    k[Input::BRAKE] = b & (config.pedals && race ? kL : kSquare);
    k[Input::GEAR1] = b & (config.pedals ? kSquare : kL);  // low
    k[Input::GEAR2] = b & (config.pedals ? kCircle : kR);  // high
    k[Input::VIEWPOINT] = b & kTriangle;
    k[Input::START] = b & (race ? 0u : kStart | kCross);
    k[Input::MENU] = false;
    // The nub is the wheel where it is used; the arrows are where they are.
    const int d = nub - 128, a = std::abs(d);
    if (a > 28)
        input.gamepad = true, input.analog = 2;
    else if (b & (kLeft | kRight))
        input.gamepad = false, input.analog = 0;
    constexpr int kReach = 0x38;  // the wheel's way to each side
    int w = a <= 28 ? 0 : std::min((a - 28) * kReach / 78, kReach);
    w = (w * w / kReach + w) / 2;  // finer near the middle
    input.a_wheel = 0x80 + (d < 0 ? -w : w);
    // Where a name is entered the arrows go from letter to letter: one for each press, on and on when held (the wheel
    // all the way for eight fields is a letter)
    if (state == cannonball::STATE_GAME && outrun.game_state == GS_BEST2) {
        static uint32_t was = 0;
        static int left = 0, wait = 0;
        const uint32_t now = b & (kLeft | kRight | kUp | kDown);
        if (now && now != was)
            left = 4, wait = 10;
        else if (now && wait && !--wait)
            left = 4;
        else if (now && !wait && !left)
            left = 4;
        was = now;
        static int foot =
            0;  // (each press of X, short or long, takes a letter: the foot goes down all the way, and comes up again)
        static bool down = false;
        const bool x = k[Input::ACCEL];
        if (x && !down) foot = 14;
        down = x;
        k[Input::ACCEL] = foot && --foot > 7;
        if (left) {
            static bool back = false;
            if (now) back = now & (kLeft | kDown);
            --left;
            k[Input::LEFT] = k[Input::RIGHT] = false;
            input.gamepad = true, input.analog = 2, input.a_wheel = back ? 0x80 - kReach : 0x80 + kReach;
        }
    }
}

}  // namespace

bool start() {
    config.load();
    if (!roms.load_revb_roms(false)) return false;
    rom_done();
    omusic.load_widescreen_map();
    video.init(&roms);
    osoundint.init();
    g_trial = new TTrial(config.ttrial.best_times);
    config.load_tiletrial_scores();
    state = cannonball::STATE_INIT_MENU;
    return true;
}

void field(uint32_t buttons, int nub_x, int) {
    g_hit = buttons & ~g_held, g_held = buttons;
    ++g_frame;
    cannonball::tick_frame = g_frame & 1;
    // (the game looks at its controls every second field: a press between two is not lost)
    g_mute &= buttons;
    g_kept |= buttons & ~g_mute;
    if (cannonball::tick_frame) controls(g_kept, nub_x), g_kept = 0;

    if (state == cannonball::STATE_INIT_MENU) oinputs.init(), menu_start();
    if (g_paused) return pause_tick();
    if (can_pause() && g_hit & kStart) return pause(true), g_hit = 0, pause_tick();
    if (cannonball::tick_frame) oinputs.tick(), oinputs.do_gear();
    if (state == cannonball::STATE_MENU)
        menu_tick();
    else if (state == cannonball::STATE_GAME) {
        // Out of the demonstration, or of the scores once the name is there
        const bool over = outrun.game_state < GS_INIT_MUSIC || (outrun.game_state == GS_BEST2 && ohiscore.done());
        if (over && g_hit & (kStart | kCross | kCircle))
            state = cannonball::STATE_INIT_MENU;
        else
            outrun.tick(cannonball::tick_frame);
        if (outrun.game_state == GS_GAMEOVER && outrun.ttrial.new_high_score && !g_kept_time)
            g_kept_time = true, g_trial->update_best_time();
        if (outrun.game_state < GS_GAMEOVER) g_kept_time = false;
    }
    if (cannonball::tick_frame) input.frame_done();
    osoundint.tick();
}

void hold() {
    if (!g_paused && can_pause()) pause(true);
}

int sound(int16_t* out, int n) {
    static int32_t sum[2 * 1024];
    static bool quiet = false;
    const bool fading = g_paused && !quiet;
    if (g_paused && quiet) return std::memset(out, 0, std::size_t(n) * 4), n;  // the chips stand still too
    quiet = g_paused;
    std::memset(sum, 0, std::size_t(n) * 8);
#ifndef __PSP__
    if (g_old_sound) {  // (the tests': 1 Cannonball's own way, 2 its samples only, to compare with)
        osoundint.pcm->stream_update();
        for (int i = 0; i < 2 * n; ++i) sum[i] = osoundint.pcm->get_buffer()[i];
        if (g_old_sound == 2)
            osoundint.ym->mix(sum, n);
        else {
            osoundint.ym->stream_update();
            for (int i = 0; i < 2 * n; ++i) sum[i] += osoundint.ym->get_buffer()[i];
        }
    } else
#endif
        osoundint.pcm->mix(sum, n), osoundint.ym->mix(sum, n);
    for (int i = 0; i < 2 * n; ++i) out[i] = int16_t(std::clamp(sum[i], int32_t(-32768), int32_t(32767)));
    if (fading)
        for (int i = 0; i < 2 * n; ++i) out[i] = int16_t(out[i] * (2 * n - i) / (2 * n));
    return n;
}

}  // namespace program
