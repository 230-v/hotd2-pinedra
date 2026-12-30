# Playing Virtual-On on the MiSTer

There are two versions, and you can install either or both: the **arcade** game and the **Dreamcast** game (which also has two players on a split screen).

**You need**

- a MiSTer with **Pinedra** and its **SPEC VR2** core installed (`/media/fat/pinedra`). No Pinedra files are included here.
- SPEC VR2 core **0.3.0 or later** (its `beta-20261228` release). Older ones, such as the 0.2.3 in Pinedra's release of 2026-12-26, start the games too but can freeze. If yours is older, get it from [its release page](https://github.com/pinedra-collection/pinedra-gpu-spec-vr2/releases), and put its `.rbf` in place of `pinedra/vr2core/Pinedra SPEC VR2.rbf`, with that same name. Keep a copy of the old one.
- for the arcade version: `vonot.zip` and `naomi.zip` from a current MAME set, exactly as they are: do not unzip or rename them. About 500 MB free on the SD card.
- for the Dreamcast version: your own disc image of the US release, the `.gdi` file and all its tracks. About 1.4 GB free.
- a pad with two sticks (tested with a DualSense)

No game files are included.

**Install**

1. Unzip `virtual-on-pinedra-install.zip` onto the root of the SD card, so that its `Scripts` and `games` folders join the ones there.
2. Arcade: put `vonot.zip` and `naomi.zip` into `games/virtualon` (or `games/mame`).
3. Dreamcast: put the `.gdi` file and all its tracks into `games/virtualon/dc/disc`.
4. On the MiSTer open the **Scripts** menu and choose **virtual-on** (arcade) or **virtual-on-dreamcast**.

The arcade version's first start prepares the game's data, which takes a minute or two. After that it goes straight to the game; the screen can stay black for up to 20 seconds first.

**Controls, arcade version**

| Pad | Game |
|---|---|
| Square | insert a coin |
| Options | start |
| left and right stick | the cabinet's two sticks |
| L2 / R2 | left / right weapon; both together: centre weapon |
| L1 / R1 | turbo: with a direction, dash |

| Move | How |
|---|---|
| walk | both sticks the same way |
| turn | one stick up, the other down |
| jump (also turns you to your opponent) | both sticks outwards |
| crouch, or cut a jump short | both sticks inwards |

**Controls, Dreamcast version** (the game's own type A)

| Pad | Game |
|---|---|
| d-pad | walk |
| left stick left and right | turn |
| left stick up or down | centre weapon |
| L2 / R2 (or L1 / R1) | left / right weapon |
| Square / Circle | turbo: with a direction, dash |
| Triangle | jump (also turns you to your opponent) |
| Cross | crouch; choose in menus |
| Options | start |

For two players choose Versus. It has been tested with two played-back pads, not yet with two real ones.

**To quit**, open the MiSTer's menu and load another core. The processor's clock goes back to normal by itself.

**Good to know**

- The processor runs at 1000 MHz while you play. For 1200, put a file `clock.txt` containing `1200` into `games/virtualon`.
- **Frame rate display.** It follows Pinedra Collection's own setting, *Performance overlay*.
- **Graphics.** *Pinedra optimised* (the default) draws distant surfaces from smaller copies of their textures: faster, and a little softer far away. *Like the arcade* draws every texture as the original does, in both versions; the boss Bradtos then runs at about 30 frames a second instead of 60. It is chosen before the game starts: a line `graphics=original` (or `graphics=optimised`) in `games/virtualon/settings.cfg` (Dreamcast: `games/virtualon/dc/settings.cfg`), or in `pinedra/settings/virtualon.cfg`, where Pinedra Collection would keep it.
- Not quite at full speed: the first seconds of a fight.
- Dreamcast version: the opening film shows about 26 new pictures a second of its 30; its sound is right.
- Arcade version: two players (two linked cabinets) is not supported. The ending has not been tested.
- Dreamcast version: newer than the arcade one. All 14 machines and the whole game with its ending have been played through by the test player. Loading stops the picture for 0.3 to 1.4 seconds; much of that is the pace of the original disc drive. Its memory card is `games/virtualon/dc/save/vmu.bin`: settings, scores and replays are kept there (choose Port A, Socket 1). Copy that file to keep a backup.
- If one does not start, look at `games/virtualon/log.txt` (arcade) or `games/virtualon/dc/log.txt` (Dreamcast).
- To remove them, delete `Scripts/virtual-on.sh`, `Scripts/virtual-on-dreamcast.sh` and `games/virtualon`.

This project has nothing to do with Sega. Virtual-On is Sega's.
