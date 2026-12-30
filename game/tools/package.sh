#!/bin/sh
# package.sh OUT.zip: both versions as they go onto the SD card (game/build/native/von.mister, dcvo/build/native/dcvo.mister). No game files, no Pinedra files.
set -e
cd "$(dirname "$0")/../.."; O=$(realpath "$1"); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
V=$T/games/virtualon; mkdir -p $T/Scripts $V/dc/disc
cp game/mister/virtual-on.sh game/mister/virtual-on-dreamcast.sh $T/Scripts/
cp game/mister/run.sh game/mister/Virtual-On.mgl game/mister/make_data.py $V/; cp game/mister/PLAY.md $V/README.md
cp game/build/native/von.mister $V/; cp dcvo/build/native/dcvo.mister $V/dc/von.mister
cp ref/pinedra-vr2/COPYING $V/LICENSE.txt; cp ref/pinedra-vr2/COPYING.LESSER $V/LICENSE.LESSER.txt; cp game/port/third_party/sa_numeric/NOTICE.md $V/NOTICE-sa_numeric.md
echo "Put your own disc image here: the .gdi file and all its tracks." > "$V/dc/disc/PUT YOUR DISC IMAGE HERE.txt"
chmod 755 $T/Scripts/* $V/run.sh $V/von.mister $V/dc/von.mister
rm -f "$O"; cd $T; zip -q -X -9 -r "$O" Scripts games; unzip -l "$O"; ls -la "$O"
