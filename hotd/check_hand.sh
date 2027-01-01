#!/bin/sh
# X="-e HOTD_STAGE=6 -e VON_POKE=..." KEYS=FILE check_hand.sh [-b] [SECONDS] [EVERY]: the routines by hand (von_kernel.c) against the interpreter in a race, one call in EVERY. -b: translate and build the checking program first
cd "$(dirname "$0")" || exit 1
cp ../game/translator/rt/*.c build/native/tr/ 2>/dev/null
B="podman run --rm --security-opt label=disable -v $(cd .. && pwd):/work -w /work/hotd"
if [ "$1" = -b ]; then shift
  $B vo-port python3 tools/10-port/von_tr.py > /dev/null || exit 1
  c=build/native/tr/sh4_tr_conf.h; echo '#define SH4_TR_CHECK 1' >> $c
  $B -e PORT_TR=1 -e PORT_TEXT=0x50000000 -e PORT_EXE=hotd.chk vo-port python3 tools/10-port/native_build.py 2>&1 | grep -E ' error|link|undefined' | tail -12
  sed -i '/SH4_TR_CHECK/d' $c
fi
./run.sh $X -e BIN=build/native/hotd.chk -e VON_NATIVE=1 -e SH4_TR_CHECK=1 -e SH4_TR_CHECK_FROM=${FROM:-0} -e SH4_TR_CHECK_EVERY=${2:-37} --seconds ${1:-150} --keys "$(cat ${KEYS:-tests/play.keys})" > out/chk.log 2>&1
for a in 0C01B6F8 0C01B88C 0C040D60 0C0406C0 0C040B60 0C043DE0 0C044260 0C040360 0C047368 0C03FAC0 0C03FC1C; do echo $a the same $(grep -c "by hand $a, .*the same" out/chk.log), differs $(grep -c "by hand $a, .*DIFF" out/chk.log), too many writes $(grep -c "by hand $a, .*too many" out/chk.log); done
grep -B6 DIFF out/chk.log | head -${L:-20}; tail -1 out/chk.log | cut -c1-200
