#!/bin/bash
# The House of the Dead 2, the Dreamcast version, for the MiSTer, from the Scripts menu. It plays your own disc image: the .gdi and its tracks in
# games/hotd2/disc. Its memory card is saves/Dreamcast/House of the Dead 2.bin. To remove it: delete this file and the folder games/hotd2.
FAT=/media/fat; D=$FAT/games/hotd2
stop() { echo; echo "$*"; sleep 12; exit 1; }
[ -f "$D/run.sh" ] && [ -f "$D/hotd2.mister" ] && [ -f "$D/House of the Dead 2.mgl" ] || stop "The game's program is missing from games/hotd2."
[ -f "$FAT/pinedra/vr2core/Pinedra SPEC VR2.rbf" ] || stop "The Pinedra GPU with its SPEC VR2 core is needed. Install it first, then start this again."
pidof hotd2.mister > /dev/null && stop "The House of the Dead 2 is already running."
ls "$D"/disc/*.gdi > /dev/null 2>&1 || stop "Put your disc image (the .gdi file and all its tracks) into games/hotd2/disc on the SD card, then start this again."
echo "Starting The House of the Dead 2 (Dreamcast). The screen stays black for a few seconds."
# a session of its own: loading the core ends the Scripts screen, and this script with it
setsid sh "$D/run.sh" > /tmp/hotd2.txt 2>&1 < /dev/null &
sleep 2
