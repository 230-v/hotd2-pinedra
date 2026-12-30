#!/bin/sh
# tools/validate.sh [RECORDS_DIR]: translated code against the interpreter, register for register. What it runs:
#   1  the split interpreter against the port's own sh4.c (ref/): the same end state (this machine's gcc)
#   2  x86 (clang): the program from its entry, strict, translation on and off: the same registers and RAM;
#      every recorded call of RECORDS_DIR 300 times, strict, on and off: the same registers, RAM, store queue words;
#      the first calls of every translated function reached, each beside the interpreter: registers and every write
#   3  the same with the ARM build under qemu-arm (the pinedra-qemu-arm image)
#   2 and 3 also for the build with a function's registers in locals (-DSH4_TR_LOCALS)
# The programs are built first (a9bench2/build.sh). RECORDS_DIR (default porttree/rec): rec_*.bin of a port built with
# SH4_RECORD. A recorded call that does not return in this program (it waits for a device or uses the port's own memory)
# is named and left out.
cd "$(dirname "$0")/.." || exit 1
REC=${1:-porttree/rec}
export JOBS=${JOBS:-8}
say() { echo "validate: $*"; }
ORIG=1 a9bench2/build.sh host a9bench2.orig >/dev/null && a9bench2/build.sh host a9bench2.cad -DSH4_ORIG_CADENCE -DSH4_FAST_RAM >/dev/null || exit 1
a=$(build/a9bench2.orig -q -t off 200000000 ref/a9bench | grep -E "digest of|RAM" | sed 's/the whole register file [0-9a-f]*, //' | tr '\n' ' ')
b=$(build/a9bench2.cad -q -t off 200000000 ref/a9bench | grep -E "digest of|RAM" | sed 's/the whole register file [0-9a-f]*, //' | tr '\n' ' ')
[ "$a" = "$b" ] && say "1 the split interpreter and the port's own: the same registers and RAM after 200 million instructions" || say "1 DIFFERENT: $a / $b"
F="-DSH4_TR -DSH4_FAST_RAM -DSH4_SQ_INLINE -DSH4_FTRV_DIRECT"
a9bench2/build.sh x86 a9bench2.x86 $F >/dev/null && a9bench2/build.sh x86 a9bench2.x86.check $F -DSH4_TR_CHECK >/dev/null &&
a9bench2/build.sh x86 a9bench2.x86.locals $F -DSH4_TR_LOCALS >/dev/null && a9bench2/build.sh x86 a9bench2.x86.locals.check $F -DSH4_TR_LOCALS -DSH4_TR_CHECK >/dev/null &&
a9bench2/build.sh arm a9bench2 $F >/dev/null && a9bench2/build.sh arm a9bench2.check $F -DSH4_TR_CHECK >/dev/null &&
a9bench2/build.sh arm a9bench2.locals $F -DSH4_TR_LOCALS >/dev/null && a9bench2/build.sh arm a9bench2.locals.check $F -DSH4_TR_LOCALS -DSH4_TR_CHECK >/dev/null || exit 1
good=""
for f in $(find "$REC" -name "rec_*.bin" | sort); do
  [ -f "$f" ] || continue
  if build/a9bench2.x86 -q -t off -k "$f" -r 2 2>&1 | grep -q "done:"; then good="$good $f"; else say "left out: $f does not return here, interpreted or not"; fi
done
QEMU="docker run --rm -u $(id -u):$(id -g) -e SH4_TR_CHECK_LOG=1 -v $PWD:/work -w /work pinedra-qemu-arm qemu-arm-static"
suite() {  # $1 the name, $2 the command prefix, $3 the plain program, $4 the check program, $5 entry instructions, $6 replays
  o=$($2 $3 -q -s $5 ref/a9bench 2>&1 | grep "strict:"); say "$1 the program from its entry: ${o#a9bench2: strict: }"
  n=0; same=0; tot=0
  for f in $good; do
    o=$($2 $3 -q -s -k $f -r $6 2>&1 | grep "strict:"); n=$((n+1))
    case "$o" in *"registers the same, RAM the same"*) same=$((same+1));; *) say "$1 DIFFERENT: $f: $o";; esac
    tot=$((tot + $(echo "$o" | sed 's/.*strict: \([0-9]*\) and.*/\1/')))
  done
  say "$1 recorded calls, $6 times each, strict: $same of $n the same (registers, RAM, store queue words); $tot instructions"
  : > tmp/checks.txt
  for f in $good; do SH4_TR_CHECK_LOG=1 $2 $4 -q -t on -c 4 -k $f -r 40 2>&1 | grep "sh4_tr: check" >> tmp/checks.txt; done
  SH4_TR_CHECK_LOG=1 $2 $4 -q -t on -c 3 $5 ref/a9bench 2>&1 | grep "sh4_tr: check" >> tmp/checks.txt
  say "$1 calls beside the interpreter: $(grep -c . tmp/checks.txt) calls of $(awk '{print $3}' tmp/checks.txt | sort -u | grep -c .) functions, $(grep -c DIFFERS tmp/checks.txt) differ, $(awk '{s+=$4} END {print s}' tmp/checks.txt) writes compared"
}
mkdir -p tmp
suite "2 x86:" "" build/a9bench2.x86 build/a9bench2.x86.check 600000000 300
suite "2 x86, registers in locals:" "" build/a9bench2.x86.locals build/a9bench2.x86.locals.check 300000000 100
suite "3 ARM (qemu-arm):" "$QEMU" build/a9bench2 build/a9bench2.check 150000000 50
suite "3 ARM (qemu-arm), registers in locals:" "$QEMU" build/a9bench2.locals build/a9bench2.locals.check 100000000 30
