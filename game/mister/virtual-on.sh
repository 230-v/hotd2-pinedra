#!/bin/bash
# Virtual-On Oratorio Tangram for the MiSTer, from the Scripts menu: the first time it makes the game's data from your own MAME files,
# vonot.zip and naomi.zip, then it starts the game. To remove it: delete this file and the folder games/virtualon.
FAT=/media/fat; D=$FAT/games/virtualon
stop() { echo; echo "$*"; sleep 12; exit 1; }
[ -f "$D/run.sh" ] && [ -f "$D/von.mister" ] || stop "The game's program is missing: unzip the whole release onto the SD card again."
[ -f "$FAT/pinedra/vr2core/Pinedra SPEC VR2.rbf" ] || stop "The Pinedra GPU with its SPEC VR2 core is needed. Install it first, then start this again."
pidof von.mister > /dev/null && stop "Virtual-On is already running."
if [ ! -f "$D/data/rom.bin" ]; then
    roms=
    for d in "$D" "$FAT/games/mame" /media/usb?/games/mame "$FAT/_Arcade/mame"; do
        [ -f "$d/vonot.zip" ] && [ -f "$d/naomi.zip" ] && { roms=$d; break; }
    done
    [ "$roms" ] || stop "Put vonot.zip and naomi.zip (MAME's, as they are) into games/virtualon on the SD card, then start this again."
    [ "$(df -k "$FAT" | awk 'NR == 2 { print $4 }')" -gt 200000 ] || stop "The SD card needs 200 MB free."
    echo "First start: preparing the game from the files in $roms. This takes a minute or two."
    python3 "$D/make_data.py" "$roms" "$D/data" || stop "The game's data could not be made."
    sync; echo "Ready."
fi
echo "Starting Virtual-On. The screen stays black for a few seconds."
# a session of its own: loading the core ends the Scripts screen, and this script with it
setsid sh "$D/run.sh" > /tmp/virtual-on.txt 2>&1 < /dev/null &
sleep 2
