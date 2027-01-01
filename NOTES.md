# The House of the Dead 2 (Dreamcast, USA, MK-51002 V1.001) on the MiSTer: notes, begun 2026-12-29
- disc: the player's own copy (.7z, original untouched), unpacked in disc/, gdi/ is what the emulator reads. 35 files, 1ST_READ.BIN 812,268 bytes; libraries of 1999 (ADX 5.56), no Windows CE.
- Pad: d-pad/stick sight, A shoot, B or R reload, X faster sight, L centre.
- Start: without a save three START presses (create the save, saved, warning), with a save two. The messages come every time: skip them in the port.
- Then START in the opening, START at the title, START on "Arcade mode".
- Waiting loop: 0C01B78A-0C01B794 called from 0C01B892-0C01B898 (512 polls of the byte 0C1E54FC); idle.txt.
- Work, opening and demos (interpreter, real clock), 16,545 3D pictures: SH-4 instructions a picture less the waiting: median 0.53 M, 90 % 1.21, 99 % 2.13; FTRV median 6,462, 99 % 20,454. One picture per V-blank (60/s) nearly always.
  (another Dreamcast game's fights: median 1.84, 99 % 3.98; another game's demo 1.36 / 2.05.) A few single pictures of 150-546 M are loading.
- Measuring player: PND_KEYS=600:8:8,1200:8:8,1800:8:8,2200:8:8,2500:8:8 PND_PLAY=2700 PND_PLAY_KIND=h reaches Arcade mode and shoots (sweeps, does not aim). Other timings end in the demos: check the pictures.
- Real play (Arcade mode, chapter 1 until Continue?, renders 2900-6900 of measure/frames_arcade_play.csv, pictures checked): median 1.09 M, 90 % 1.41, 99 % 2.09; FTRV 15,398 / 26,105; 2 of 4,001 over one V-blank (loading). One chapter's first half only.
- Port: hotd/ (links to the shared runtime; PORT_HOTD2 in game.h). 2026-12-29: first PC build, everything interpreted: the card messages, saving (hotd/save/vmu.bin), whole opening, title and demo's start look right (`./hotd/run.sh --seconds 100 --keys 400:S,800:S,1200:S --screenshot-every 150 out/c`). No sound heard (no sound output there). Not on the MiSTer yet.
- Next: record functions (SH4_PROF, tools/funcs.py), translate (von_tr.py), compare with the interpreter, build for the MiSTer; skip the card messages; Arcade mode in the port; sound.
- Arcade: the player's hotd2.zip in arcade/: all 21 game parts match MAME 0.289's hotd2 (USA). Its own BIOS (hod2bios.zip) is separate; see what was missing below.
- Dreamcast code modules: PRG.AFS holds two (515,744 and 52,988 bytes), hotd/tr/prg0.bin, prg1.bin; loaded about 0C430000-0C4C0000 by their pointers (exact place: not yet known). The recorder (SH4_PROF) reached only 4 MB: widened to 16.
- The modules lie at 0C42E180, one at a time: prg1 at start (card messages), prg0 the game. 0C023D48 starts loading one; their first address is called when it is there (0C01F504). The game's own addresses are 0C (as the arcade games), so all bases are 0C010000.
- Translated (2026-12-29): main 2,512 functions, prg0 1,067, prg1 132, 317 entries from a run's misses; Arcade mode to the garden on the PC, pictures right. Sound program: only words that ran more than 50 times in two runs (blank RAM ran up to 28 times).
- To see: sound translated? the check against the interpreter (hotd/check.sh); MiSTer: hotd/mister/ prepared, nothing sent.

## 2026-12-29, evening: speed and aiming
- Speed: the 3D library is one other Dreamcast games have too, here a little older. 0C040360 (plain and lit; not the shiny kind), 0C047368, 0C03FAC0, 0C03FC1C use `day_kernel.c` ("hand" in port/tr.json). `hotd/check_hand.sh -b 110 23`: 16,341 calls the same, 0 differ. PND_VB_HOLD, VON_MIPS_VQ, VON_SLOTS and the sound's turns are the other games' now by default. MiSTer, frames 2000-3400: late pictures 22.2 % -> 1.1 % (p2 -> h1). Two players shooting (a3, 2150-2650): 11.8 % late, 48 fps at the worst: to look at.
- Pauses over 1.5 s left (h1): frames 65, 66 (6.3 s), 146, 945, 949 (5.3 s), 1049 (7.1 s), 1354, 1473 (3.0 s), 2811, 3193, 3674 (3.3 s).
- Aiming: `runtime/aim.c`, `aim.h` (any game), `dc_maple.c` (a Dreamcast gun: region byte 1, the US program refuses others: "PERIPHERAL AT PORT A..."; the place through the game's own calibration table backwards, gun_back). AIM=0: plain pads. AIM_TEST=FILE, AIM_LOG=N, DC_GUN, DC_GUN_AT for tests. Settings: `hotd/osd.txt` (MiSTer's OSD, by Pinedra Collection's pinedra_osd.py; run.sh puts it there), save/aim.cfg (calibrations). A setting in the environment goes before the OSD's.
- The game reads a gun only when its trigger is pulled, one a picture; two triggers at once lost player 1's shot (as on the console): aim.c sends player 2's a picture later.
- Start in play is PAUSE: no pictures at all until Start again. Not a hang (looked like one for an hour).
- Tested with made-up input: nine places within 2 pixels; five-shot calibration of a wrongly scaled gun; reload by button, right mouse button, shot off the picture; two players. Not tested: any real gun, mouse or pad; choosing the OSD's lines by hand; the picture's width changed; wide or cropped pictures; the crosshair still shows in films.
- Next: a real wider view is separate work; two mice cannot be told apart (MiSTer merges them).

## 2026-12-29, night: the loading pauses
- Cause: game.h named 0C01B78E/0C01B88C as "the wait". It is the background unpacking (512 steps a turn). With nothing to unpack (byte 0C1E54FC is 0) it is a wait; during a load it is the work, and the port napped in it. Now GAME_WAIT_IF: nap only when the byte is 0. The V-blank wait 0C01F18A is GAME_WAIT2.
- MiSTer: 6.3 s -> 1.5 s, 5.4 s -> 1.7 s; the rest is mostly unpacking, disc reads are a few ms a second.
- The "7 s pause" (h1 frame 1049, l0 1505) was the test's own Start press = the game's pause, not a load.
- Tried, removed: V-blanks closer together while loading (never applied once).
- Naming only 0C01F18A as the wait gave 29.5 fps in play: always check the pace in play after a change of the wait.
- build_arm.sh deletes the old program first and says FAILED (an old build had been timed as a new one); after a change of sh4.c use -t.
- DC_DISC_LOG=1 prints reads a second.
- Installed on the MiSTer: hotd2.mister md5 34dfb84d5777ea24d931927395d8e205.

## 2026-12-29, night: two players, the profile-guided build
- `pgo.sh gen|record|merge` (demos, one player, two players, 170 s each on the MiSTer) -> port/mister.profdata, which build_arm.sh takes by itself.
- `tests/two_players.sh NAME`: the two-player test (input made by tests/two_players.py). Pictures 2150-2450: 48.1 fps (a3) -> 53.2 (loading fix) -> 58.6 and 58.8 (profile). 2150-2750 late 1.7 to 2.0 %.
- One player, 2000-3400: 57.8 fps with 4 screenshots in it, 2.3 % late; no gain seen there against 58.6. Largest routine left: 0C03FFA0 (1.2 to 1.6 ms a picture), not hand-written.
- Only the first streets and the library were measured. Installed: md5 e2d2e55283704cb7336daae8a313fdf4.

## 2026-12-29, night: building at the install (so that a release holds none of Sega's translated code)
- Compiling the 44 translated units with clang-16: 212 s of CPU on the PC (Ryzen 9850X3D), up to 366 MB a unit; O1 without profile 141 s. So not on the MiSTer (2 x 800 MHz, about 330 MB free). Ruled out.
- Debian bullseye's clang-16 for armhf does start on the MiSTer (glibc 2.31; needs libzstd, icu, xml2 beside it), if it is ever wanted.
- Left to try: a translator of our own that writes ARM code directly from the player's disc, without a C compiler.

## Missing sound effects (found and mended 2026-12-30)
- Until then no gunshot, reload or menu sound was ever played (6 sounds started in 55 s of shooting; now 83 for the same input; on the MiSTer 207 and 299 in about a minute and a half of chapters 1 and 2).
- Cause: Sega's sound library asks the sound processor before it copies a bank of sounds into sound RAM, looks for the answer (A08000B4) at most 4 million times (seconds on a Dreamcast, a few
  milliseconds here) and otherwise leaves the bank out without a word. The first bank (id 27, at 10000) was lost, and the driver finds the others (1A, 1B, 1C) only by walking on from it.
- Mended in the shared code: `GAME_SOUND_WAIT(at)` in game.h names these loops, sh4.c's safe point calls `pnd_sound_wait()` there (aica.c: 256 instructions of the sound processor, or a 0.1 ms nap when
  it has not started). A newer build of the same library, in another game, lost its bank too: same mending, its own addresses.
- Any new Dreamcast game with this library ("AM2/AICAsoundDrv", banks "DTPK") needs its own GAME_SOUND_WAIT. To check: PORT_DEBUG_KEYON=1 and count "keyon"; PND_ARM_PROF=FILE writes FILE.ram, look for DTPK at 10000.

## Sound smoothing (2026-12-29)
- aica.c: samples are interpolated as the real chip does (`between`), on for this game, off for others unless PND_AICA_LINE=1. No loss of speed on the MiSTer (chapters 1 and 2).

## Chapter select, tests, speeds (2026-12-29)
- `HOTD_STAGE=1..6`, or the OSD line "Start at chapter" (osd.txt), read when a new game starts (day_kernel.c von_k_01babc). The crosshair is hidden in films (byte 0C2786D0 == 4).
- hotd/tests/: chapter.sh N (lives kept full), two_players.sh, sheet.py, listen.py. Memory: lives 0C27A5CE, chapter 0C2786C0 (0-5).
- Speeds with the new recording, pictures a second in play: chapter 1 56-58, but 38 at the axe zombies (graphics core 19 ms); 2 57-59; 3 56-59; 4 55-57, one scene 43; 5 57-59; 6 38-54 (core and game).
- The memory card messages come only at the very first start and go away by themselves. The disc has no title or menu tune: silence there is right.

## Cheats in the OSD, and the last speed work (2026-12-30, night)

- **OSD page "Cheats"** (`hotd/osd.txt`, `[Cheats]`): "Invincible" and "One hit kills", Off by default, for both players, may change while playing. Code: `hotd_cheats` and `von_k_01944c` (`game/translator/rt/day_kernel.c`; the second is in `hotd/port/tr.json`, "hand"). For tests `HOTD_CHEATS=1|2|3`, `HOTD_CHEATS_SAY=1` prints every shot (kind of enemy, health, the shot's own damage).
  - Lives: halfwords 0C27A5CE (P1), 0C27A6FE (P2). A lost one is given back at the next picture; the last is made two.
  - Damage: 0C019640; the enemy's record is at *(0C27B054), its health the halfword at +118h, its kind at +1F0h. The game has "one hit" itself: 0C27DF94 (P2 0C27DFA8) = -1.0, but reads it in Original Mode only (0C278690 = 1). The published CodeBreaker code (0C27DF96 = BF80) therefore does nothing in Arcade Mode; ours works in both, at the same place.
  - Checked on the MiSTer by setting the OSD's option word during play (bits 40, 41): at once on, lives stay at 3. Not yet switched by hand in the OSD.
- **Shiny shapes' routine by hand** (0C040360, `von_k_01d6c0`): about 45,000 calls, 1 in 23 compared, 0 differ.
- **Compressed textures' level choice** (`von_mips.c`, D adjust 4 for this game; VON_MIPS_DVQ): chapter 1's axe zombies 30-38 -> 55-57 pictures a second.
- **Overlap** (`PND_VR2_OVERLAP`, 6000 us here): the core draws chapter 6's blade fight in 6 to 9 ms but ended 17 to 19 after STARTRENDER; the game now goes on meanwhile. Late pictures because of the core: 0 in chapters 1, 4, 6; no write into texture memory had to wait. What is left there is the game's own time (lists ready 18 to 24 ms in the worst moments: 43-52 pictures a second; chapter 4's one scene 45).
- `gpu_variants2.py` (tools/sim): variants of saved pictures for the core's time. `hotd/tests/long_play.py`: random input for long runs.
- **Later: input delay** (2026-12-30, from github.com/kuzearcade/MidasPinedra docs/sdk-request-refresh-timing.md: a request to the SDK for refresh times, so that a game reads its controls as late as it can). Not needed for our runtime, which can read the core's refresh count itself. To do after the slow spots: measure press/aim to picture here, then try reading the controls later in light scenes. For a port on the GL driver (Trails): see whether the request was accepted.

## Boss programs, chapter averages, lamps (night of 2026-12-30)
- Six more programs (second AFS of the disc) are loaded beside prg0 at 0C4AC0C0, one a boss: hotd/tr/boss0-5, "sub" in hotd/port/tr.json; found again at every load
  (von_blocks.c von_sub_find, forgotten at von_sub_gone). Before that they were interpreted (38 million steps a PC run, now 0.35 million).
- MiSTer averages with both cheats and random shooting: chapter 1 59.0, 2 59.2, 3 59.2, 4 56.2, 5 59.3, 6 58.7. Chapter 4's worst: pictures 3400 to 4300, 38 to 45 a second,
  all the game's own time (19.2 ms a picture there).
- That time: strips lit by lamps, 0C043DE0 (whole) and 0C044260 (cut at the near plane), called by 0C043A60 alone. By hand in day_kernel.c (lamps_go), on the second core.
  Checked with hotd/check_hand.sh; what differs is rounding (about 1e-4 in a colour, 0.2 of a pixel far off the screen).
  A strip's place is a multiple of 32, not of 64 (a header is 32 bytes): the first try asked for 64 and left many calls to the translation.
- Registers in locals for these routines ("locals" in tr.json): no gain (19.35 ms against 19.18), taken out again.

## The blade fight, off-screen strips, models changed too early (2026-12-30, 04:00 to 05:15)
- **Chapter 6's blade fight (pictures 2800 to 4000): 45 to 52 -> 59.5 pictures a second.** Three causes, found with PND_EVLOG (new events in pnd_speed.c: 24 the game thread's own time, 25/26 forced rests, 27/28 how
  often it was stopped, 29 the core's real end; reading them: hotd/out/evcpu.py):
  1. The game's own work: hand routines for strips cut at the near plane, 0C0406C0 (strips) and 0C040B60 (single triangles), run on the second core as the lamp-lit ones are.
  2. `pvr_ta_list_init` tied each of the game's two list addresses to one buffer; a picture still being drawn made the list init two pictures later wait (6 ms a picture, asleep). Where pictures overlap the oldest
     of the four buffers is taken now.
  3. More than half of the corners sent there belong to strips wholly off the screen. The core sets up each of their triangles (100 to 200 clocks) before it drops it: 20 ms a picture, of which it counts only 8 (its
     count is the drawing alone). `unseen()` in day_kernel.c marks each corner of such a strip as the last of a strip: no triangle. Checked on two saved pictures (out/ta_same.py): the visible triangles
     are the same, in order. PND_ALL_STRIPS=1 turns it off. A wide picture (more than 640 across) would need its ROOM changed.
- PND_TICK_US 1000 or 2000 instead of 4000: no gain (the ticker's time costs as much).
- **Models changed before the second core had read them** (corners a few pixels off): the routines that bend models wait now: 0C02C400 and its four sisters (`bent`), 0C020688, and the unpacker 0C01B88C. Two-core check with the
  delayed core, 28,000 pictures a chapter: 0 differ in 1, 2, 5, 6; in 3 and 4 one small model for a second by less than 1/100 pixel (left).
- MiSTer: chapter 4 59.3, chapter 1 59.1, two players with both cheats 59.3 (worst stretch 58.8). Chapter starts (1600 to 1900) still 45 to 55: loading, not measured further.
- 2026-12-30, PC: Original Mode (items, both cheats), Boss Mode, the rankings and the options page open and play. Training Mode too. With VON_WORKER_CHECK=1 the PC's PICTURES are wrong (black walls): the check's own doing,
  the same build without it is right; use that mode for its count only. Boss Mode: 60 pictures (one second, Judgment's introduction) with one detail up to 0.03 pixel off.

## 2026-12-30: slow spots, the OSD, the controller screen
- **The worms of chapter 1**: 30 to 38 pictures a second before, 59.5 now. The routine that bends a part of a model in place (0C020688) waited for everything sent to the second core; now each job keeps the range of corners it
  reads, and a bend waits only for a job that reads what it writes (`day_kernel.c`; PND_BENT_WIDE=1 and PND_BEND_ALL=1: the rules before). `hotd/tests/worms.sh`, `hotd/pcprof.py`, `hotd/tests/ab.sh`.
- Open: the zombies at the window (chapter 1, about picture 5,100 to 5,500) need 17 to 19 ms a picture for some two seconds. One model later in the chapter is up to 0.1 pixel off, with the old rule too.
- The game's controller screen waited for a second player: the keyboard always counted as one. Now only once a key was pressed.
- OSD: Video first, then our lines and pages (gun calibration on its own, chapter choice under Cheats), "Reset game" last (`game/mister/osd_put.py`); the program ends with 9 and run.sh starts it again. Not yet tried on the MiSTer by hand.
- build_arm.sh copies `translator/rt/*.c` only with -t.
- `hotd/tests/middle.py`: shots about the middle of the picture (`shooting.txt`'s crosshair gets stuck in a corner).

## 2027-01-01: the built-in translator, the memory card, the cheat that unlocks everything

- The program holds none of the game's code any more: sh4_jit.c translates it while it runs (about 75 ms in all at the start of chapter 1). Save states of the older program load.
- A new or much-changed scene can still stop for a third of a second to a second and a half while the game unpacks it; the same as with the code translated beforehand.
- The memory card is a raw VMU image. 19 saves from real consoles were looked at, US ones put on a card: the game takes them (free play, all items). The save: 0xE00 bytes, its data at 0x680; a fresh save's header says 1,920 bytes of data, a later one's 384: the game's own doing, and its check sum covers just as many.
- The table at 0x0C279614 in memory is that data. At 0x5A5 the credits (0xFF: free play), at 0x5A9 twenty medals of 0 to 5, at 0x5BD the 33 kinds of items, at 0x5DE the extras' bits. "Unlock Everything" holds the last three full while it is on; what goes to the card keeps the player's own (dc_maple.c, un_).
