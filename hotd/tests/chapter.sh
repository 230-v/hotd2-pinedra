#!/bin/sh
# chapter.sh N [NAME [VAR=VALUE...]]: chapter N on the MiSTer with lives kept full, one player shooting about: out/NAME.ev, a sheet of pictures out/NAME.png
cd "$(dirname "$0")/.."; c=$1; n=${2:-c$1}; shift; [ $# -gt 0 ] && shift
./mister.sh $n HOTD_STAGE=$c PND_EVLOG=shots/ev.bin PND_VR2_SHOT=${SHOTS:-1250,1400,1500,1700,1900,2100,2300,2500,2700,2900,3100,3300,3500,3700,3900,4100} "VON_POKE=1200:99999:0C27A5CE:2:5" "$@" -- --seconds ${SECS:-95} --keys "$(cat tests/play.keys)"
../game/tools/m 'cat /media/fat/games/hotd2/shots/ev.bin' > out/$n.ev; grep -a "a new game at" out/$n.log; tail -1 out/$n.log | cut -c1-110; echo "missed $(wc -l < out/$n.miss)"; python3 tests/sheet.py $n out/$n.png; python3 pace.py $n 1300 99999 | cut -c1-200
