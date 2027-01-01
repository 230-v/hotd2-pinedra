#!/bin/sh
# package.sh VERSION: from the two built programs (Dreamcast and arcade), hotd2-mister-VERSION.zip, as it goes onto the SD card, and hotd2-pinedra-VERSION.tar.gz (the programs alone, for Pinedra Collection). No game files, no Pinedra files
set -e
export LC_ALL=C TZ=UTC; umask 022
cd "$(dirname "$0")/.."; O=$PWD; N=${1:?a version}; T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; V=$T/zip/games/hotd2; W=$T/zip/games/hotd2arc; C=$T/tar
A=hotd/build/native/hotd.mister; B=hotdarc/build/native/hotdarc.mister; [ -f $A ] && [ -f $B ] || { echo "not built yet: make.sh first"; exit 1; }
lic() { cp LICENSE "$1/LICENSE.txt"; cp LICENSE.LESSER "$1/LICENSE.LESSER.txt"; cp game/port/third_party/sa_numeric/NOTICE.md "$1/NOTICE-sa_numeric.md"; }
mkdir -p $T/zip/Scripts $V/disc $W $C/dc $C/arcade
cp $A $V/hotd2.mister; cp hotd/mister/run.sh "hotd/mister/House of the Dead 2.mgl" hotd/osd.txt game/mister/osd_put.py $V/; cp PLAY.md $V/README.md; lic $V; cp hotd/mister/house-of-the-dead-2.sh $T/zip/Scripts/
cp $B $W/hotd2arc.mister; cp hotdarc/mister/run.sh hotdarc/mister/make_data.py "hotdarc/mister/House of the Dead 2 (Arcade).mgl" hotdarc/osd.txt game/mister/osd_put.py $W/; cp PLAY.md $W/README.md; lic $W
cp hotdarc/mister/house-of-the-dead-2-arcade.script $T/zip/Scripts/house-of-the-dead-2-arcade.sh; echo "$N" > $W/VERSION; cp $B $C/arcade/hotd2arc.mister; cp hotdarc/mister/make_data.py $C/arcade/
echo "Put your own disc image here: the .gdi file and all its tracks." > "$V/disc/PUT YOUR DISC IMAGE HERE.txt"
echo "$N" > $V/VERSION; cp $A $C/dc/hotd2.mister; lic $C
find $T -type f -exec chmod 644 {} +; chmod 755 $T/zip/Scripts/* $V/run.sh $V/hotd2.mister $W/run.sh $W/hotd2arc.mister $C/dc/hotd2.mister $C/arcade/hotd2arc.mister
find $T -exec touch -d '2027-01-01 00:00:00' {} +
rm -f "$O/hotd2-mister-$N.zip" "$O/hotd2-pinedra-$N.tar.gz"
(cd $T/zip; find Scripts games | sort | zip -q -X -9 "$O/hotd2-mister-$N.zip" -@)
tar --sort=name --owner=0 --group=0 --numeric-owner -C $C -cf - . | gzip -9n > "$O/hotd2-pinedra-$N.tar.gz"
sha256sum $A $B "hotd2-mister-$N.zip" "hotd2-pinedra-$N.tar.gz"
