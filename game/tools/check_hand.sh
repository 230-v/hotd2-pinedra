#!/bin/sh
# FROM=FRAME check_hand.sh [SECONDS] [EVERY]: the routines written by hand (von_kernel.c) against the interpreter in the scripted play, one call in EVERY (needs tools/check_build.sh)
cd "$(dirname "$0")/.." || exit 1
./run.sh -e BIN=build/native/von.chk -e VO_PLAY=1300 -e VON_NATIVE=1 -e SH4_TR_CHECK=1 -e SH4_TR_CHECK_FROM=${FROM:-0} -e SH4_TR_CHECK_EVERY=${2:-37} --data data --seconds ${1:-150} --keys "900:C,1000:C,1100:C" > out/chk_n.log 2>&1
for a in 0C024780 0C024880 0C024950 0C025360 0C025CF0 0C023966 0C0245C2 0C0246C0 0C039B30 0C0360D0; do echo $a the same $(grep -c "by hand $a, .*the same" out/chk_n.log), differs $(grep -c "by hand $a, .*DIFF" out/chk_n.log), too many writes $(grep -c "by hand $a, .*too many" out/chk_n.log); done
grep -B6 DIFF out/chk_n.log | head -${L:-20}
