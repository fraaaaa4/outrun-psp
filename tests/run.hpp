// What the test programs have in common: the command line, the pictures, the scripted buttons.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

bool ge_save(const char* name);  // softge.cpp
void ge_count(bool on);
extern bool g_ge_off;

struct Run {
    struct Key {
        int from, to;
        unsigned buttons;  // as sceCtrl gives them: 4000 Cross, 2000 Circle, 1000 Triangle, 8000 Square, 8 Start,
                           // 100 L, 200 R, 10 up, 20 right, 40 down, 80 left
    };
    int fields = 0, every = 0, count = -1;
    std::string folder = "./", out = "field_";
    std::vector<Key> keys;
    std::vector<int> shots;
    bool drives = false;
    unsigned seed = 0;
    std::FILE* sound = nullptr;

    static void usage() {
        std::puts(
            "play FIELDS [options]\n"
            "  -d folder        where the game's zip and the saved files are (default: here)\n"
            "  -k from:to:HEX   hold these buttons from one field to another; may be repeated\n"
            "  -s field         save this field's picture; may be repeated\n"
            "  -e n             save every n-th picture\n"
            "  -o prefix        the pictures' names (default field_): PREFIXnnnnn.ppm\n"
            "  -auto            the machine drives\n"
            "  -r seed          random buttons, to look for crashes\n"
            "  -w file          the sound, 16 bit stereo at 44100, without a header\n"
            "  -count field     what this field's picture asks of the graphics chip");
    }
    bool read(int argc, char** argv) {
        if (argc < 2 || (fields = std::atoi(argv[1])) <= 0) return usage(), false;
        for (int i = 2; i < argc; ++i) {
            const std::string a = argv[i];
            if (a == "-auto") {
                drives = true;
                continue;
            }
            if (i + 1 >= argc) return usage(), false;
            const char* const v = argv[++i];
            Key k;
            if (a == "-d")
                folder = std::string(v) + "/";
            else if (a == "-k" && std::sscanf(v, "%d:%d:%x", &k.from, &k.to, &k.buttons) == 3)
                keys.push_back(k);
            else if (a == "-s")
                shots.push_back(std::atoi(v));
            else if (a == "-e")
                every = std::atoi(v);
            else if (a == "-o")
                out = v;
            else if (a == "-r")
                seed = unsigned(std::atoi(v));
            else if (a == "-w")
                sound = std::fopen(v, "wb");
            else if (a == "-count")
                count = std::atoi(v);
            else
                return usage(), false;
        }
        std::srand(seed);
        return true;
    }

    unsigned buttons(int field) const {
        unsigned b = 0;
        for (const Key& k : keys)
            if (field >= k.from && field < k.to) b |= k.buttons;
        return b | random();
    }
    // A handful of random buttons, held for a random while
    unsigned random() const {
        static const unsigned all[] = {0x4000, 0x4000, 0x4000, 0x4000, 0x2000, 0x1000, 0x8000,
                                       0x100,  0x200,  8,      0x10,   0x20,   0x40,   0x80};
        static unsigned held = 0;
        if (!seed) return 0;
        if (std::rand() % 12 == 0) {
            held = 0;
            for (int n = std::rand() % 4; n; --n) held |= all[std::rand() % 14];
        }
        return held;
    }
    bool wants(int field) const {
        bool shot = every && field % every == 0;
        for (const int s : shots) shot |= s == field;
        return shot;
    }
    // Round the drawing of a field's picture
    void before(int field) const {
        g_ge_off = !wants(field) && field != count;
        if (field == count) ge_count(true);
    }
    void after(int field) const {
        if (field == count) ge_count(false);
        if (!wants(field)) return;
        char name[32];
        std::snprintf(name, sizeof name, "%05d.ppm", field);
        ge_save((out + name).c_str());
    }
};
