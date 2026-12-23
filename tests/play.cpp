// The whole program on a PC, field by field, with scripted, random or automatic play. See run.hpp for the options.
#include "run.hpp"

#include "engine/oinputs.hpp"
#include "engine/outrun.hpp"
#include "frontend/config.hpp"
#include "main.hpp"
#include "platform/gfx.hpp"
#include "platform/program.hpp"
#include "romloader.hpp"

bool FORCE_AI = false;  // Cannonball's own driver

int main(int argc, char** argv) {
    Run run;
    if (!run.read(argc, argv)) return 2;
    rom_folder(run.folder.c_str());
    config.folder(run.folder.c_str());
    if (!program::start()) return std::printf("missing:\n%s", rom_missing()), 1;
    gfx::init();
    int last = -1;
    for (int f = 1; f <= run.fields; ++f) {
        FORCE_AI = run.drives && outrun.game_state >= GS_START1 && outrun.game_state <= GS_BONUS;
        program::field(run.buttons(f), 0x80, 0x80);
        if (run.sound) {
            static int16_t s[2 * 1024];
            std::fwrite(s, 4, std::size_t(program::sound(s, 735)), run.sound);
        }
        run.before(f);
        gfx::frame();
        run.after(f);
        if (outrun.game_state != last) std::printf("field %d: game_state %d\n", f, last = outrun.game_state);
    }
    std::printf("%d fields\n", run.fields);
}
