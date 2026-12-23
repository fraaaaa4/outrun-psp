// OutRun for the PSP: the console's side. A field of the game, its sound and its picture, 60 times a second.
#include <pspaudio.h>
#include <pspctrl.h>
#include <pspdebug.h>
#include <pspdisplay.h>
#include <pspkernel.h>
#include <psppower.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "frontend/config.hpp"
#include "platform/gfx.hpp"
#include "platform/program.hpp"
#include "romloader.hpp"

PSP_MODULE_INFO("OutRun", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(-1024);
PSP_MAIN_THREAD_STACK_SIZE_KB(256);

namespace {

volatile bool g_leave = false, g_woken = false;
void no_traps() {  // a sum without a result is no reason to stop the program: a new thread stops at one
    unsigned c;
    __asm__ volatile("cfc1 %0, $31" : "=r"(c));
    c &= ~0x0003ff80u;
    __asm__ volatile("ctc1 %0, $31" : : "r"(c));
}
int on_exit(int, int, void*) {
    g_leave = true;
    return 0;
}
int on_power(int, int what, void*) {
    if (what & PSP_POWER_CB_RESUME_COMPLETE) g_woken = true;
    return 0;
}
int callbacks(SceSize, void*) {
    sceKernelRegisterExitCallback(sceKernelCreateCallback("exit", on_exit, nullptr));
    scePowerRegisterCallback(0, sceKernelCreateCallback("power", on_power, nullptr));
    sceKernelSleepThreadCB();
    return 0;
}
uint32_t now() { return sceKernelGetSystemTimeLow(); }

// ---- the sound: made a field at a time, played by a thread from a ring of 4096 samples
constexpr int kRing = 4096, kBlock = 256;
int16_t g_ring[2 * kRing];
volatile unsigned g_put = 0, g_got = 0, g_short = 0;
int play(SceSize, void*) {
    no_traps();
    static int16_t out[2][2 * kBlock] __attribute__((aligned(64)));
    const int channel = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, kBlock, PSP_AUDIO_FORMAT_STEREO);
    int l = 0, r = 0;
    for (int n = 0; !g_leave; n ^= 1) {
        const unsigned have = g_put - g_got, take = have < unsigned(kBlock) ? have : kBlock;
        for (unsigned i = 0; i < take; ++i) {
            const unsigned at = (g_got + i) & (kRing - 1);
            out[n][2 * i] = int16_t(l = g_ring[2 * at]), out[n][2 * i + 1] = int16_t(r = g_ring[2 * at + 1]);
        }
        for (unsigned i = take; i < unsigned(kBlock); ++i)
            l -= l / 32, r -= r / 32, out[n][2 * i] = int16_t(l), out[n][2 * i + 1] = int16_t(r);
        g_short = g_short + (take < unsigned(kBlock));
        g_got = g_got + take;
        sceAudioOutputPannedBlocking(channel, PSP_AUDIO_VOLUME_MAX, PSP_AUDIO_VOLUME_MAX, out[n]);
    }
    sceAudioChRelease(channel);
    return 0;
}
void sound_field() {
    static int16_t s[2 * 1024];
    static uint32_t part = 0;
    const int have = int(g_put - g_got);
    if (have > kRing - 1024) return;  // (ahead: the player catches up)
    part += uint32_t(44100 / 59.94 * 65536);
    int n = int(part >> 16);
    part &= 0xffff;
    n += have < 1100 ? 6 : have > 2200 ? -6 : 0;  // half full, by a hair of the game's own rate
    n = program::sound(s, n);
    for (int i = 0; i < n; ++i) {
        const unsigned at = (g_put + unsigned(i)) & (kRing - 1);
        g_ring[2 * at] = s[2 * i], g_ring[2 * at + 1] = s[2 * i + 1];
    }
    g_put = g_put + unsigned(n);
}

// ---- Select: what a field takes
bool g_numbers = false;
char g_text[2][72];
void overlay(uint32_t fb) {
    pspDebugScreenSetBase(reinterpret_cast<u32*>(0x44000000u + fb));
    for (int i = 0; i < 2; ++i) pspDebugScreenSetXY(0, i), pspDebugScreenPuts(g_text[i]);
}
struct Sums {
    uint32_t game = 0, sound = 0, idle = 0, t0 = 0;
    unsigned fields = 0, shown = 0, late = 0;
    uint64_t wait = 0, draw = 0;
} g_sum;
void count(uint32_t t) {
    if (++g_sum.fields < 60) return;
    const float s = float(t - g_sum.t0) * 1e-6f, f = 1.0f / (1000.0f * float(g_sum.fields));
    std::snprintf(g_text[0], sizeof g_text[0], "fps %2d  late %2u  short %u  idle %4.1f ms",
                  int(float(gfx::g_shown - g_sum.shown) / s + .5f), g_sum.late, g_short, double(float(g_sum.idle) * f));
    std::snprintf(g_text[1], sizeof g_text[1], "game %4.1f  sound %4.1f  picture %4.1f  chip wait %4.1f",
                  double(float(g_sum.game) * f), double(float(g_sum.sound) * f),
                  double(float(gfx::g_draw_us - g_sum.draw) * f), double(float(gfx::g_wait_us - g_sum.wait) * f));
    g_sum = Sums{}, g_sum.t0 = t, g_sum.shown = gfx::g_shown, g_sum.wait = gfx::g_wait_us, g_sum.draw = gfx::g_draw_us;
}

void say(const char* text) {
    pspDebugScreenInit();
    pspDebugScreenPrintf("%s", text);
    while (!g_leave) sceKernelDelayThread(100000);
}

}  // namespace

int main(int argc, char** argv) {
    no_traps();
    scePowerSetClockFrequency(333, 333, 166);
    const SceUID cb = sceKernelCreateThread("callbacks", callbacks, 0x11, 0x1000, 0, nullptr);
    if (cb >= 0) sceKernelStartThread(cb, 0, nullptr);
    std::string folder = argc > 0 ? argv[0] : "ms0:/PSP/GAME/OutRun/";
    folder.resize(folder.rfind('/') + 1);
    rom_folder(folder.c_str()), config.folder(folder.c_str());
    pspDebugScreenInit();
    pspDebugScreenPrintf("OutRun\n\nReading outrun.zip...\n");
    if (!program::start()) {
        std::string text =
            "\n OutRun\n\n The game's files were not found, or not all of them.\n\n"
            " Put outrun.zip (revision B, as MAME names it) in this program's\n folder, next to EBOOT.PBP.\n\n Missing:\n\n";
        int n = 0;
        for (const char* m = rom_missing(); *m;) {  // four in a line
            const char* const end = std::strchr(m, '\n');
            const std::string name(m, end ? std::size_t(end - m) : std::strlen(m));
            text += (' ' + name).append(name.size() < 16 ? 16 - name.size() : 1, ' ');
            if (!(++n & 3)) text += '\n';
            m += name.size() + (end ? 1 : 0);
        }
        text += "\n\n HOME: back to the PSP's menu.\n";
        say(text.c_str());
        sceKernelExitGame();
        return 0;
    }
    gfx::init();
    pspDebugScreenInitEx(reinterpret_cast<void*>(0x04000000u), PSP_DISPLAY_PIXEL_FORMAT_5551, 0);
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
    std::memset(g_ring, 0, sizeof g_ring), g_put = 1600u;
    const SceUID player = sceKernelCreateThread("sound", play, 0x12, 0x2000, 0, nullptr);
    sceKernelStartThread(player, 0, nullptr);

    unsigned next = sceDisplayGetVcount(), skipped = 0;
    while (!g_leave) {
        if (g_woken) {  // from the console's sleep: its speed and its video memory again, and the game waits in its
                        // pause
            g_woken = false;
            scePowerSetClockFrequency(333, 333, 166);
            gfx::lost(), program::hold();
            next = sceDisplayGetVcount();
        }
        const uint32_t t0 = now();
        SceCtrlData pad;
        sceCtrlPeekBufferPositive(&pad, 1);
        static uint32_t held = 0;
        if (pad.Buttons & ~held & PSP_CTRL_SELECT)
            g_numbers = !g_numbers, gfx::g_overlay = g_numbers ? overlay : nullptr;
        held = pad.Buttons;
        program::field(pad.Buttons & ~uint32_t(PSP_CTRL_SELECT), pad.Lx, pad.Ly);
        const uint32_t t1 = now();
        sound_field();
        const uint32_t t2 = now();
        // Behind the display by more than the pictures that wait can hide: this field's is left out, the game's speed
        // stays.
        const int behind = int(sceDisplayGetVcount() - next);
        if (behind > 1 && skipped < 2)
            ++skipped, ++g_sum.late;
        else
            gfx::frame(), skipped = 0;
        const uint32_t t3 = now();
        if (behind > 6) next = sceDisplayGetVcount();
        ++next;
        while (int(sceDisplayGetVcount() - next) < 0) sceDisplayWaitVblankStart();
        if (gfx::waiting() > 1 && !behind)
            sceDisplayWaitVblankStart(), next = sceDisplayGetVcount();  // (no picture more in hand than it takes)
        const uint32_t t4 = now();
        g_sum.game += t1 - t0, g_sum.sound += t2 - t1, g_sum.idle += t4 - t3;
        count(t4);
    }
    gfx::shutdown();
    sceKernelExitGame();
    return 0;
}
