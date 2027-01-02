# Playing The House of the Dead 2 on the MiSTer

The Dreamcast game (US release) and the arcade game. No game files are included.
This page is about the Dreamcast version; what is different in the arcade version stands at the end.

**You need**

- a MiSTer with **Pinedra** and its **SPEC VR2** core 0.3.0 or later (`/media/fat/pinedra`). No Pinedra files are included here.
- your own disc image of the US release (1.001): the `.gdi` file and all its tracks. About 1.2 GB free.
- a pad, a mouse or a light gun for each player

**Install**

1. Unzip `hotd2-mister-VERSION.zip` onto the root of the SD card, so that its `Scripts` and `games` folders join the ones there.
2. Put the `.gdi` file and all its tracks into `games/hotd2/disc`.
3. On the MiSTer open the **Scripts** menu and choose **house-of-the-dead-2**. The screen can stay black for a few seconds, then "Loading..." appears.

**Controls**

| | Pad | Mouse | Light gun |
|---|---|---|---|
| aim | stick or d-pad | move | point |
| shoot, choose | A | left button | trigger |
| reload | B or R | right button | shoot beside the picture, or the gun's right mouse button |
| faster crosshair | X | | |
| crosshair to the middle | L | | |
| start, pause | Start | Start on the pad | Start |

The second player joins with Start.

**A Sinden light gun**: choose *Input*, *Sinden Border: On* for the white border its camera needs. The line only switches the border; what each player aims with stays as chosen in *Player 1* and *Player 2* (*Auto* finds the gun). MiSTer does not run the Sinden's own software: that has to be set up first. MiSTer cannot tell the mouse buttons of two guns apart and they count as player 1's, so with two guns set the second one's buttons to a joystick's.

**A pad's stick and d-pad** both aim. The game has no dead zone for the stick; MiSTer has a small one of its own (`deadzone` in `MiSTer.ini`). *Pad Aims* leaves one of the two: *Analogue* or *D-pad*. On the Dreamcast version *Both* with *Pad* (or *Auto* without a gun) is the Dreamcast's own controller, with the game's own aiming; *Analogue* and *D-pad* move this port's crosshair.

**The menu** (MiSTer's OSD, while the game runs; it needs Pinedra Collection's `pinedra` folder on the card)

| Line | What it does |
|---|---|
| Input | what each player aims with, the crosshairs, a light gun's calibration (five shots), the aiming speed, stick or d-pad, the white border for a Sinden gun |
| Cheats | *Blood*, *Chapter*, *Invincible*, *One Hit Kills* (*Some*: bosses keep their normal strength), *Unlock All*: all items in Original Mode, all of Training and Boss Mode's medals, Free Play in the game's options. Your own save is not changed by it. All off to begin with. |
| VMU | the memory card: *This Game* (a card of its own), *Shared* (one for all games that use it) or *My File*, a card image of yours. *Save VMU* writes it at once; the game's own saves are written by themselves a second later. |
| Savestate Slot, Save state, Restore state | four save states. On a keyboard: Alt-F1 to F4 save, F1 to F4 restore. *Savestates to SD: Off* keeps them in memory only, until the MiSTer is switched off. |
| FPS Counter | the frame rate, on the screen |
| CPU Clock | the speed of the MiSTer's processor: 1000 MHz (the default), 800 or 1200. It changes at once, the game goes on. 1200 is not needed, and not every MiSTer is stable with it |
| Pause | the game stands still until you switch it off again |
| Reset | starts the game again |

**Where things are kept**

- The memory card: `saves/Dreamcast/House of the Dead 2.bin`. It is a plain image of a whole VMU (128 KB), as VMU tools and emulators use it, so saves from a real Dreamcast can be brought over and back.
- Save states: `savestates/House of the Dead 2`.

Both are on the SD card, or in that same folder on a USB drive or network share if it exists there.

**To quit**, open the MiSTer's menu and load another core. The processor's clock goes back to normal by itself.

# The arcade version

**You need** MAME's `hotd2.zip` (The House of the Dead 2, USA) and `hod2bios.zip`, your own files, in `games/mame` on the SD card, a USB drive or the network share. About 220 MB free on the SD card.

Start **house-of-the-dead-2-arcade** from the Scripts menu. At the first start it prepares its data from the two files, with a bar on the screen: about a minute. It asks for nothing after that.

**Controls** as above, and **Y** puts in a coin: two credits a game, then Start.

**The menu** is the same but for the memory card, which the arcade machine has not, and *Unlock All*. It also has the region (USA, Japan, Export, Australia, Korea; another choice starts the game again). Save states are in `savestates/Arcade`.

## The arcade version: what to know

- **Speed.** Two places fall below 60 pictures a second for some seconds: the library in chapter 1 (about 40 to 45) and the room behind the bars in chapter 2 (about 50, for a moment under 40). The game itself slows down with them.
- **A CRT and a real light gun**: not tested.
