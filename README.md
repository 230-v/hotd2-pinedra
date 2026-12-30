# The House of the Dead 2 on the MiSTer (Pinedra SPEC VR2)

The Dreamcast version of *The House of the Dead 2* (US release, 1.001) running on the MiSTer's own processor, with Pinedra's SPEC VR2 core drawing the graphics. Work in progress.

**State, 2026-12-30:** all six chapters play through. 56 to 59 pictures a second on average in each chapter and with two players, with the ARM at 1000 MHz (what the start script sets; back to its usual 800 afterwards); short dips where a chapter loads and in a few crowded scenes. Measured with simulated shooting; a person has played chapter 1, nobody yet the whole game, and it has not been tried with a real light gun.

No game, BIOS or Pinedra files are included, and no ready-made program: it would hold the game's translated code.

## Build

You need Linux with podman, python3 and zip, and your own disc image (US release 1.001: the `.gdi` file with its tracks beside it):

    ./make.sh "/path/to/House of the Dead 2.gdi"

That makes `house-of-the-dead-2-pinedra-install.zip`. It holds the game's own program, translated from your disc: keep it to yourself.

For work on the port: `hotd/make_inputs.py DISC.gdi` once, then `hotd/build.sh -t` (PC) or `hotd/build_arm.sh -t` (MiSTer).

## Play

You need a MiSTer with Pinedra and its SPEC VR2 core 0.3.0 or later.

1. Unzip `house-of-the-dead-2-pinedra-install.zip` onto the SD card.
2. Put your disc image (the `.gdi` and all its tracks) into `games/hotd2/disc/`.
3. Start **house-of-the-dead-2** from the MiSTer's Scripts menu. The memory card is kept in `games/hotd2/save/`.

Aim with a light gun, a mouse or a pad's stick, for one or two players. The MiSTer's menu (OSD) has:

- **Savestates**: four slots, on the SD card or only in memory (faster, gone when the MiSTer is switched off). Alt-F1 to F4 save, F1 to F4 restore; saving also works while paused.
- **Input**: pad, light gun or mouse for each player, crosshairs, calibration, aiming speed.
- **Cheats**, all off to begin with: *Blood Colour* (red), *Start at Chapter*, *Invincible*, *One Hit Kills* (*Some*: bosses keep their normal strength; *All*: bosses too).
- **Pause** and **Reset**.

Coming from an older build: the Cheats page has a new order, so look through your choices once.

## What is where

- `hotd/`: this game's own part: settings, build, tests (`tests/`, `check_hand.sh` for the hand-written routines against the interpreter, `pgo.sh` for the recorded profile)
- `game/`: the runtime and the translator; this game's routines are in `game/translator/rt/day_kernel.c`, the aiming layer is `game/port/runtime/aim.c`

## Whose is what

- Our own work here is under the GNU General Public License, version 3 or later (`LICENSE`).
- Most of `game/` is not ours: it comes from another author's earlier NAOMI port, some of it changed. It stays its author's, and the licence above does not cover it. (Before this repository is made public, its author is to be asked about this use of it.)
- `game/port/runtime/naomi_cipher.c` is from [Flycast](https://github.com/flyinghead/flycast) (GPL-2.0-or-later). The core and the device layer are [Pinedra's](https://github.com/pinedra-collection/pinedra-gpu-spec-vr2) (GPL-3.0, LGPL-3.0).
- The House of the Dead 2 is Sega's. This project has nothing to do with Sega.
