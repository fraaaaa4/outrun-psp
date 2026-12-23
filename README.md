# OutRun for the PSP

SEGA's 1986 arcade game on the PSP. The game is
[Cannonball](https://github.com/djyt/cannonball), Chris White's rewriting of the arcade program in C++;
the picture, the sound's mixing, the menus and the console's side were written again for the PSP.

**The game's own files are not here.** You need your own `outrun.zip` (revision B, as MAME names it).

## Putting it on the PSP

You need custom firmware (6.60 or 6.61). Copy the folder so that you have

    ms0:/PSP/GAME/OutRun/EBOOT.PBP
    ms0:/PSP/GAME/OutRun/outrun.zip

If something is missing from the zip, the program starts with a list of the files it did not find.

## Controls

|             | TYPE A       | TYPE B       |
|-------------|--------------|--------------|
| Accelerator | X            | R            |
| Brake       | Square       | L            |
| High gear   | R            | Circle       |
| Low gear    | L            | Square       |
| View        | Triangle     | Triangle     |
| Wheel       | Nub or D-pad | Nub or D-pad |

## The menu

- **ARCADE**: the five stages, with the map and the best scores at the end.
- **NONSTOP**: all fifteen stages in one drive.
- **TIME TRIAL**: one stage from the map, 1 to 5 laps against its best time.
- **OPTIONS**: CONTROLS, GEARS (manual, automatic), MOTION, TIME, TRAFFIC, LAPS.

MOTION is SMOOTH (everything moves 60 times a second) or ARCADE (30, as the board did).

The choices are kept in `outrun.cfg`, scores and times in `outrun.sav`, both next to `EBOOT.PBP`.

## How it is drawn

Cannonball makes its picture dot by dot. That is too much work for the PSP's processor, so here the graphics chip
draws all of it (`src/platform/gfx.cpp`):

- the road is rebuilt from the board's road tables as flat strips, one for each of the screen's 272 lines
- the two scrolling backgrounds and the text come from one sheet of 8 x 8 tiles in the video memory
- each sprite is unpacked once, kept in the video memory with 16 colours, and stretched by the chip
- the board's shadows darken a dot once however many overlap: the chip's stencil sees to it
- three pictures take turns, so a slow one does not hold up the game

The music chip (YM2151) is worked out a channel at a time and gives the same samples as Cannonball's; the sample
chip runs in whole numbers.

The board shows 320 x 224. This uses Cannonball's wide view (398 x 224) stretched to 480 x 272, so there is more to
see at the sides and no border.

## Building it

With [pspdev](https://github.com/pspdev/pspdev) installed:

    make

`src/engine`, `src/hwaudio`, `src/hwvideo` and `src/frontend/ttrial.*` are Cannonball's, with small changes.
`src/platform` and `src/psp` are new. `pbp` holds the icon and the background.

`docs/DEVELOPING.md` explains how the program is put together and how to try a change on a PC.

## Credits and licence

Cannonball: Chris White and the Cannonball team, with the YM2151 and SegaPCM code of Jarek Burczynski and the MAME
team. See `LICENSE.txt`: it may be passed on with its source, and not sold.

OutRun is a trademark of SEGA. This project is not affiliated with SEGA in any way.

## AI usage
This port was made by Claude, but with heavy guidance, and testing by me.