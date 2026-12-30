#!/bin/bash
# Virtual-On Oratorio Tangram, the Dreamcast version, for the MiSTer, from the Scripts menu. It plays your own disc image: the .gdi and its tracks in
# games/virtualon/dc/disc. Its memory card is games/virtualon/dc/save/vmu.bin. To remove it: delete this file and the folder games/virtualon/dc.
FAT=/media/fat; D=$FAT/games/virtualon
stop() { echo; echo "$*"; sleep 12; exit 1; }
[ -f "$D/run.sh" ] && [ -f "$D/dc/von.mister" ] || stop "The game's program is missing: unzip the whole release onto the SD card again."
[ -f "$FAT/pinedra/vr2core/Pinedra SPEC VR2.rbf" ] || stop "The Pinedra GPU with its SPEC VR2 core is needed. Install it first, then start this again."
pidof von.mister > /dev/null && stop "Virtual-On is already running."
ls "$D"/dc/disc/*.gdi > /dev/null 2>&1 || stop "Put your disc image (the .gdi file and all its tracks) into games/virtualon/dc/disc on the SD card, then start this again."
echo "Starting Virtual-On (Dreamcast). The screen stays black for a few seconds."
# a session of its own: loading the core ends the Scripts screen, and this script with it
setsid sh "$D/run.sh" dc > /tmp/virtual-on.txt 2>&1 < /dev/null &
sleep 2
