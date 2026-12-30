#!/bin/sh
# check.sh [-b] [SECONDS] [CALLS]: The House of the Dead 2's translated code against the interpreter, the first CALLS calls of every function. -b: translate and build the checking program first
cd "$(dirname "$0")" || exit 1
B="podman run --rm --security-opt label=disable -v $(cd .. && pwd):/work -w /work/hotd"
if [ "$1" = -b ]; then shift
  $B vo-port python3 tools/10-port/von_tr.py > /dev/null || exit 1
  c=build/native/tr/sh4_tr_conf.h; echo '#define SH4_TR_CHECK 1' >> $c
  $B -e PORT_TR=1 -e PORT_TEXT=0x50000000 -e PORT_EXE=hotd.chk vo-port python3 tools/10-port/native_build.py 2>&1 | grep -E ' error|link|undefined' | tail -12
  sed -i '/SH4_TR_CHECK/d' $c
fi
./run.sh -e BIN=build/native/hotd.chk -e VON_NATIVE=0 -e SH4_TR_CHECK=${2:-20} -e SH4_TR_CHECK_LOG=1 -e SH4_TR_CHECK_SKIP=$SKIP -e SH4_TR_CHECK_FROM=${FROM:-0} --seconds ${1:-300} --screenshot-every 600 out/k --keys "$(cat out/keys.txt)" > out/chk.log 2>&1
grep -iE 'check|differ' out/chk.log | sed 's/[0-9A-F]\{8\}/X/g' | cut -c1-60 | sort | uniq -c | sort -nr | head -12; tail -2 out/chk.log | cut -c1-250
