#!/bin/sh
# package.sh OUT.zip: the built program and what starts it, as they go onto the SD card. No game files, no Pinedra files
set -e
cd "$(dirname "$0")/.."; O=$(realpath "$1"); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; V=$T/games/hotd2
[ -f hotd/build/native/hotd.mister ] || { echo "nothing is built yet: make.sh first"; exit 1; }
mkdir -p $T/Scripts $V/disc; cp hotd/build/native/hotd.mister $V/hotd2.mister; cp hotd/mister/run.sh "hotd/mister/House of the Dead 2.mgl" hotd/osd.txt game/mister/osd_put.py $V/; cp hotd/mister/house-of-the-dead-2.sh $T/Scripts/
cp LICENSE $V/LICENSE.txt; cp game/port/third_party/sa_numeric/NOTICE.md $V/NOTICE-sa_numeric.md
echo "Put your own disc image here: the .gdi file and all its tracks." > "$V/disc/PUT YOUR DISC IMAGE HERE.txt"
chmod 755 $T/Scripts/* $V/run.sh $V/hotd2.mister
rm -f "$O"; cd $T; zip -q -X -9 -r "$O" Scripts games; unzip -l "$O"
