#include "frontend/config.hpp"

#include <cstdio>
#include <cstring>
#include <string>

#include "engine/audio/osoundint.hpp"
#include "engine/ohiscore.hpp"

Config config;
static std::string g_folder = "./";

Config::Config() {
    sound.music = {{sound::MUSIC_MAGICAL, "MAGICAL SOUND SHOWER"}, {sound::MUSIC_BREEZE, "PASSING BREEZE"}, {sound::MUSIC_SPLASH, "SPLASH WAVE"}};
    ttrial.laps = 5, ttrial.traffic = 3;
    for (auto& t : ttrial.best_times) t = 0x11d0;  // (1'15"00)
}
void Config::folder(const char* path) { g_folder = path; }
void Config::apply() {
    fps = 60, tick_fps = smooth ? 60 : 30;
    controls.gear = automatic ? controls_settings_t::GEAR_AUTO : controls_settings_t::GEAR_SEPARATE;
}

// ---- the choices
namespace {
struct Choice {
    const char* name;
    int* at;
    int lo, hi;
};
int g_traffic, g_time;  // 0 to 3, 4: none, no limit
const Choice* choices() {
    static const Choice list[] = {
        {"pedals", &config.pedals, 0, 1},   {"automatic", &config.automatic, 0, 1}, {"smooth", &config.smooth, 0, 1},
        {"time", &g_time, 0, 4},            {"traffic", &g_traffic, 0, 4},          {"attract_sound", &config.sound.advertise, 0, 1},
        {"laps", &config.ttrial.laps, 1, 5}, {"free_traffic", &config.cont_traffic, 0, 3}, {nullptr, nullptr, 0, 0}};
    return list;
}
}  // namespace
void Config::load() {
    g_time = engine.freeze_timer ? 4 : engine.dip_time, g_traffic = engine.disable_traffic ? 4 : engine.dip_traffic;
    if (std::FILE* f = std::fopen((g_folder + "outrun.cfg").c_str(), "r")) {
        char line[80], name[40];
        int v;
        while (std::fgets(line, sizeof line, f))
            if (std::sscanf(line, " %39[a-z_] = %d", name, &v) == 2)
                for (const Choice* c = choices(); c->name; ++c)
                    if (!std::strcmp(c->name, name) && v >= c->lo && v <= c->hi) *c->at = v;
        std::fclose(f);
    }
    engine.freeze_timer = g_time == 4, engine.dip_time = g_time & 3;
    engine.disable_traffic = g_traffic == 4, engine.dip_traffic = g_traffic & 3;
    apply();
}
void Config::save() {
    g_time = engine.freeze_timer ? 4 : engine.dip_time, g_traffic = engine.disable_traffic ? 4 : engine.dip_traffic;
    if (std::FILE* f = std::fopen((g_folder + "outrun.cfg").c_str(), "w")) {
        for (const Choice* c = choices(); c->name; ++c) std::fprintf(f, "%s = %d\n", c->name, *c->at);
        std::fclose(f);
    }
}

// ---- the records: three parts, each with a sum; a part that does not add up is left as it was
namespace {
struct Records {
    char mark[8];
    struct Table {
        score_entry e[OHiScore::NO_SCORES];
        uint32_t set;
    } table[2];
    uint16_t times[16];
    uint32_t sum;
} g_rec;
uint32_t sum_of(const Records& r) {
    uint32_t h = 2166136261u;
    const auto* p = reinterpret_cast<const uint8_t*>(&r);
    for (std::size_t i = 0; i < offsetof(Records, sum); ++i) h = (h ^ p[i]) * 16777619u;
    return h;
}
void read_records() {
    static bool done = false;
    if (done) return;
    done = true;
    Records r;
    if (std::FILE* f = std::fopen((g_folder + "outrun.sav").c_str(), "rb")) {
        if (std::fread(&r, sizeof r, 1, f) == 1 && !std::memcmp(r.mark, "OUTRUN1", 8) && r.sum == sum_of(r)) g_rec = r;
        std::fclose(f);
    }
}
void write_records() {
    std::memcpy(g_rec.mark, "OUTRUN1", 8);
    g_rec.sum = sum_of(g_rec);
    if (std::FILE* f = std::fopen((g_folder + "outrun.sav").c_str(), "wb")) std::fwrite(&g_rec, sizeof g_rec, 1, f), std::fclose(f);
}
}  // namespace
void Config::load_scores(bool original) {
    read_records();
    const auto& t = g_rec.table[original ? 0 : 1];
    if (t.set)
        for (int i = 0; i < OHiScore::NO_SCORES; ++i) ohiscore.scores[i] = t.e[i];
}
void Config::save_scores(bool original) {
    read_records();
    auto& t = g_rec.table[original ? 0 : 1];
    for (int i = 0; i < OHiScore::NO_SCORES; ++i) {
        score_entry e;
        std::memset(&e, 0, sizeof e);  // (no stray bytes between its parts)
        const score_entry& s = ohiscore.scores[i];
        e.score = s.score, e.initial1 = s.initial1, e.initial2 = s.initial2, e.initial3 = s.initial3, e.maptiles = s.maptiles, e.time = s.time;
        std::memcpy(&t.e[i], &e, sizeof e);
    }
    t.set = 1;
    write_records();
}
void Config::load_tiletrial_scores() {
    read_records();
    for (int i = 0; i < 15; ++i) ttrial.best_times[i] = g_rec.times[i] ? g_rec.times[i] : 0x11d0;
}
void Config::save_tiletrial_scores() {
    read_records();
    for (int i = 0; i < 15; ++i) g_rec.times[i] = ttrial.best_times[i];
    write_records();
}
