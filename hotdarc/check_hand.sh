#!/bin/sh
# check_hand.sh STATE SECONDS [EVERY]: the routines by hand (day_kernel.c) against the translation from a saved state on (states/STATE.st), one call of EVERY; B=1 builds first
cd "$(dirname "$0")" || exit 1
if [ "$B" ]; then
  c=build/native/tr/sh4_tr_conf.h; echo '#define SH4_TR_CHECK 1' >> $c
  podman run --rm --security-opt label=disable -v "$(cd .. && pwd)":/work -w /work/hotdarc -e PORT_TR=1 -e PORT_TEXT=0x50000000 -e PORT_EXE=hotdarc.chk vo-port python3 tools/10-port/native_build.py 2>&1 | grep -i " error\|^link\|undefined"
  sed -i '/SH4_TR_CHECK/d' $c
fi
./run.sh $X -e BIN=build/native/hotdarc.chk -e STATE_LOAD=states/$1.st -e HOTD_CHEATS=1 -e AIM_TEST=out/shooting.txt -e VON_NATIVE=1 -e SH4_TR_CHECK=1 -e SH4_TR_CHECK_EVERY=${3:-37} --seconds ${2:-40} > out/chk_$1.log 2>&1
for a in 0C0C2D60 0C0C3100 0C0C3AC0 0C0C32A0 0C0C33E0 0C0C38C0 0C0C5160 0C0C55C0 0C0C1DB0 0C0C1F0C; do echo $a the same $(grep -a -c "by hand $a, .*the same" out/chk_$1.log), differs $(grep -a -c "by hand $a, .*DIFF" out/chk_$1.log), too many writes $(grep -a -c "by hand $a, .*too many" out/chk_$1.log); done
grep -a -B6 DIFF out/chk_$1.log | head -${L:-30} | cut -c1-170; tail -1 out/chk_$1.log | cut -c1-200
