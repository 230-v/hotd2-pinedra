# The House of the Dead 2 on the MiSTer (Pinedra SPEC VR2)

*The House of the Dead 2* running on the MiSTer's own processor, with Pinedra's SPEC VR2 core drawing the graphics. Two versions in one download:

- **Dreamcast** (US release, 1.001): the one to play. Near 60 pictures a second, with short dips where a chapter loads.
- **Arcade** (NAOMI, MAME's `hotd2`): an **early version**. It is playable, but slower in crowded places and less tested. Its known faults are listed in [PLAY.md](PLAY.md#the-arcade-version-what-is-not-right-yet).

**Not tested:** a CRT and a real light gun. Both may work; reports are welcome.

## Install and play

1. Unzip `hotd2-mister-VERSION.zip` onto the SD card.
2. Dreamcast: put your own disc image of the US release (1.001), the `.gdi` file with its tracks, into `games/hotd2/disc`. Start **house-of-the-dead-2** from the MiSTer's Scripts menu.
3. Arcade: put your own MAME files `hotd2.zip` and `hod2bios.zip` into `games/mame`. Start **house-of-the-dead-2-arcade**.

Pinedra with its SPEC VR2 core (0.3.0 or later) has to be on the MiSTer. The controls and the menu (light gun, save states, memory card, cheats): **[PLAY.md](PLAY.md)**.

## No game code

This repository and its downloads contain no game code or data. You supply your own disc or ROMs; the programs translate the game's code for the MiSTer's processor while it runs (`game/translator/rt/sh4_jit.c`, and `game/port/runtime/aica_jit.h` for the sound processor). Some of the busiest routines are written by hand (`game/translator/rt/day_kernel.c`, `arc_kernel.c`). No game, BIOS or Pinedra files are included.

## Build it

On Linux with podman and zip; no game files are needed:

    ./make.sh

It makes the zip for the SD card and the package for Pinedra Collection. For a build on the PC, from your own disc: `hotd/make_inputs.py DISC.gdi` once, then `hotd/build.sh -t`.

## What is where

- `hotd/`: the Dreamcast version's own part: settings, build, tests (`tests/`, `check_hand.sh` for the hand-written routines against the interpreter, `pgo.sh` for the recorded profile)
- `hotdarc/`: the arcade version's own part, built the same way
- `game/`: the runtime and the translator; this game's routines are in `game/translator/rt/day_kernel.c`, the aiming layer is `game/port/runtime/aim.c`, the memory card `game/port/runtime/dc_maple.c`
- `NOTES.md`: what was found on the way

## Whose is what

- Our own work here is under the GNU General Public License, version 3 or later (`LICENSE`).
- Much of `game/` comes from an earlier port, partly changed, and is used with permission; the licence above does not cover it.
- `game/port/runtime/naomi_cipher.c` is from [Flycast](https://github.com/flyinghead/flycast) (GPL-2.0-or-later). The core and the device layer are [Pinedra's](https://github.com/pinedra-collection/pinedra-gpu-spec-vr2) (GPL-3.0, LGPL-3.0). `game/port/third_party` and the OpenGL headers carry their own notices.
- `game/translator/rt/von_kernel.c` and `day_kernel.c` were written by hand after the original games' routines.
- The House of the Dead 2 is Sega's. This project has nothing to do with Sega.
