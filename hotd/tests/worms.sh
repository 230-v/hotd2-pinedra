#!/bin/sh
# worms.sh NAME [VAR=VALUE...]: chapter 1 to behind the worms (pictures 11100 to 12000) on the MiSTer: the pace, and out/NAME.pc, a sample a millisecond of the game's thread
cd "$(dirname "$0")/.."; n=$1; shift; M=../game/tools/m
$M 'cat > /tmp/aim_test.txt' < tests/shooting.txt
./mister.sh $n HOTD_STAGE=1 HOTD_CHEATS=1 AIM_TEST=/tmp/aim_test.txt PND_EVLOG=/tmp/ev.bin PND_PROF=/tmp/pc.bin PND_PROF_GAME=1 "$@" -- --vmu /tmp/hotvmu --seconds ${SECS:-222} --keys "400:S,800:S,1200:S"
# PND_BEND_STATS: see the log
$M 'cat /tmp/ev.bin' > out/$n.ev; $M 'cat /tmp/pc.bin' > out/$n.pc; tail -1 out/$n.log | cut -c1-120; python3 pace.py $n 10500 12300 | cut -c1-190
