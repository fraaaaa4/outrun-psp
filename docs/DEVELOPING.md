# Working on the port

What you need to know before changing something: what is Cannonball's and what is new, how a field of the game goes
by, how the picture is made, and how to test.

## The idea

[Cannonball](https://github.com/djyt/cannonball) is OutRun's program rewritten in C++. The port keeps its engine and
replaces what was too slow for the PSP or belonged to a PC: the picture, the frontend, the way the sound chips are
worked out.

| Where | What |
|---|---|
| `src/engine/` | the game, Cannonball's: `outrun.cpp` is its main loop, one file for each part (`oroad`, `osprites`, `otraffic`, `ohiscore`...) |
| `src/hwvideo/`, `src/hwaudio/` | the board's memory and sound chips; `ym2151.cpp` and `segapcm.cpp` are faster and give the same samples |
| `src/frontend/ttrial.*` | Cannonball's time trial |
| `src/platform/program.cpp` | everything that is ours: main menu, options, pause, controls, saving |
| `src/platform/gfx.cpp` | the picture, by the PSP's graphics chip |
| `src/platform/romloader.cpp` | the ROMs out of `outrun.zip`, by checksum |
| `src/platform/config.cpp`, `input.hpp` | what the engine expects of Cannonball's settings and buttons |
| `src/psp/main.cpp` | everything that needs the PSP: threads, buttons, sound output, the pace |
| `tests/` | the same game on a PC |

`program.hpp` is the whole interface between the console and the game.

## A field

For each of the 60 fields a second `main.cpp` calls `program::field(buttons, nub_x, nub_y)`, then `program::sound()`,
then `gfx::frame()`.

The arcade game thinks 30 times a second. With MOTION on SMOOTH the engine moves everything 60 times and does its
slower decisions every second field (`cannonball::tick_frame`); with ARCADE it moves 30 times. The buttons are kept
between two of those ticks, so a short press is not lost.

`outrun.game_state` (the `GS_` names in `outrun.hpp`) says where the game is: attract mode, music, race, map, best
scores. Most of what `program.cpp` does asks that first. `controls()` turns the PSP's buttons into the wheel and
pedals the engine knows; while a name is entered it turns each press of the D-pad into exactly one letter.

If the PSP is late, pictures are left out, never fields: the game keeps its speed.

## The picture

Cannonball fills a picture dot by dot. `gfx.cpp` reads the same memory (tile maps, road tables, sprite list, palette)
and draws with the graphics chip:

- **Road**: flat strips from the road tables, one for each of the screen's 272 lines, each part of the line in its
  colour.
- **Backgrounds, text**: from one sheet of 8 x 8 characters in video memory.
- **Sprites**: unpacked the first time they are needed, 16 colours each, kept in video memory until the room is used
  up.
- **Shadows**: the stencil bit sees to it that a dot gets dark only once.
- Three frame buffers take turns; the `show` thread puts each on the screen at the display's next field.

## Adding an option

1. `src/platform/program.cpp`: a line in the page's list and its left/right step.
2. The same file: write it to and read it from `outrun.cfg`.
3. If it is in the pause too, it is the same variable: the two pages must never disagree.

## Trying a change without a PSP

`tests/` builds the whole game for a PC. Everything above `src/psp/main.cpp` is the same code; `tests/softge.cpp`
stands for the graphics chip, dot by dot.

    cd tests && make
    ./play 3000 -d FOLDER -auto -s 2400            # the machine drives; field 2400's picture as field_02400.ppm
    ./play 900 -d FOLDER -k 200:206:4000 -e 100    # Cross held from field 200 to 206; every 100th picture
    ./play 60000 -d FOLDER -r 7                    # random buttons, seed 7
    make CHECK=1 && ./play-check 9000 -d FOLDER -r 7      # the same with the compiler's checks for bad memory use and sums

FOLDER holds `outrun.zip` or the loose ROM files. `./play` alone lists the options.
`-count FIELD` prints how many dots and textures that picture asks of the graphics chip.

Before a release: random buttons with several seeds, `play-check`, then the emulator, then a real console. In that
order they take seconds, a minute, minutes, and somebody's patience.

## What a real PSP does and an emulator does not

Each of these has cost somebody an evening. PPSSPP runs a program that breaks these rules; the console stops.

- **Sums without a result.** A new thread traps on division by zero, overflow and invalid floating point operations.
  `no_traps()` in `main.cpp` switches that off, in `main` and in every thread that calculates.
- **The vector unit** may only be used by threads made with `THREAD_ATTR_VFPU`.
- **Stacks.** The stack pointer has to stay inside the stack the thread was made with. A second stack for a coroutine
  is a piece of the thread's own (a local array in `main`), never memory from `malloc`.
- **Alignment.** A 32-bit read from an address that does not divide by 4 ends the program.
- **`-lpspuser` in LIBS.** psp-g++ adds it by itself at the end. Named twice, the table of system calls comes out
  overlapping, and the program may or may not start.
- **`-Wl,--gc-sections`** removes parts of that table too.
- **The caches.** The graphics chip and the sound read memory, not the processor's cache:
  `sceKernelDcacheWritebackRange` before they are given something. What the processor writes to the video memory goes
  through 0x44000000, past the cache.
- **Sleep.** After it the clock is back at its default speed and the video memory is lost: see `on_power` and
  `gfx::lost()`.
- **Speed.** An emulator says nothing about it. Press Select on the console: `game`, `sound` and `picture` are
  milliseconds of the 16.7 a field has, `late` counts the pictures left out in the last second.
