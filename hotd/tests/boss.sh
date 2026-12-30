#!/bin/sh
# boss.sh N SECONDS [NAME [VAR=VALUE...]]: chapter N on the MiSTer with both cheats and random shooting (tests/shooting.txt, by tests/long_play.py), as far as its boss: the pace per 900 pictures
cd "$(dirname "$0")/.."; c=$1; s=$2; n=${3:-boss$c}; shift 2; [ $# -gt 0 ] && shift
../game/tools/m "cat > /tmp/aim_test.txt" < tests/shooting.txt
./mister.sh $n HOTD_STAGE=$c HOTD_CHEATS=3 AIM_TEST=/tmp/aim_test.txt PND_EVLOG=shots/ev.bin PND_VR2_SHOT=${SHOTS:-9000,12000,15000,17000,18000,19000,20000} "$@" -- --seconds $s --keys "400:S,800:S,1200:S"
../game/tools/m 'cat /media/fat/games/hotd2/shots/ev.bin' > out/$n.ev; tail -1 out/$n.log | cut -c1-110; echo "missed $(wc -l < out/$n.miss)"; python3 pace.py $n 1300 99999 | cut -c1-170
