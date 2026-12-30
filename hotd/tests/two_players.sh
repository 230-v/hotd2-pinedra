#!/bin/sh
# two_players.sh NAME [VAR=VALUE...]: the two-player test on the MiSTer, out/NAME.ev for pace.py
cd "$(dirname "$0")/.."; n=$1; shift; M=../game/tools/m; D=/media/fat/games/hotd2
$M "cat > $D/aim_t1.txt" < tests/two_players.txt
./mister.sh $n PND_EVLOG=shots/ev.bin AIM_TEST=aim_t1.txt aim2=mouse "$@" -- --seconds 85 --keys "400:S,800:S,1200:S"
$M "cat $D/shots/ev.bin" > out/$n.ev; $M "cat $D/shots/p.bin 2>/dev/null" > out/$n.prof; $M "rm -f $D/aim_t1.txt"; [ -s out/$n.prof ] || rm -f out/$n.prof
