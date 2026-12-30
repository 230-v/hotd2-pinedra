#!/bin/sh
# a9bench2/build.sh WHAT [NAME] [FLAGS...]: the benchmark and check program, in ../build/.
#   WHAT   host     this machine's compiler (gcc), for work on the translator: fast to build
#          x86      clang-16 in the port's ARM image, for this machine: the figures to compare with a9bench.x86
#          arm      clang-16 for the MiSTer's Cortex-A9 (static), as a9bench is built
#   NAME   the program's name in ../build/ (default a9bench2.WHAT)
#   FLAGS  -DSH4_TR (enter translated code) -DSH4_TR_LOCALS (the register file in locals) -DSH4_TR_CHECK (the check)
#          -DSH4_FAST_RAM (a RAM address first in rd and wr) -DSH4_ORIG_CADENCE (the interpreter's loop as it came)
#          -DSA_NUMERIC_CONSOLE (sa_numeric with the console's bits, as the port's port.conf asks)
#          ORIG=1 in the environment: the port's own sh4.c (ref/), nothing of this tree's but the benchmark
#          FLOATLIB=host in the environment: hostfloat.c in sa_numeric's place (a measurement, not the console's bits)
#          RT=DIR REF=DIR in the environment: the split interpreter of another naomi-port (mk_core.py's output) and that port's tree
# The translated units (gen/tr_*.c) are compiled JOBS at a time (default 8).
cd "$(dirname "$0")/.." || exit 1
WHAT=${1:-host}; NAME=${2:-a9bench2.$WHAT}; [ $# -ge 1 ] && shift; [ $# -ge 1 ] && shift
FLAGS="$*"
JOBS=${JOBS:-8}
DEFS="-DPORT_NAOMI=1 -DPORT_RAM_SIZE=0x02000000u -DPORT_VRAM_SIZE=0x01000000u -DPORT_ARAM_SIZE=0x00800000u -DPORT_IMAGE_BASE=0x8C020000u -DPORT_ENTRY=0x0C021000u -DPORT_VBR=0x0C000000u -DPORT_INTERP_STACK=0x0CC00000u -DPORT_ASPECT_W=4 -DPORT_ASPECT_H=3 -DPORT_NAME=\"a9bench2\" -DPORT_TITLE=\"a9bench2\""
RT=${RT:-rt}; REF=${REF:-ref}                    # another split interpreter and the port it came from (a newer naomi-port)
GEN=${GEN:-gen}                                  # another translation (sh4tr.py's output folder)
INC="-I$RT -I$GEN -I$REF/port/runtime -I$REF/port/third_party/sa_numeric"
OPT="${OPT:--O2}"
CF="-std=gnu11 $OPT -w -fno-pie -fno-pic -ffp-contract=off $DEFS $INC $FLAGS"
OBJ=build/obj.$NAME
rm -rf "$OBJ"; mkdir -p "$OBJ"
FLOATSRC=$REF/port/third_party/sa_numeric/fast.c
[ "$FLOATLIB" = host ] && FLOATSRC=a9bench2/hostfloat.c
if [ -n "$ORIG" ]; then
  SRC="a9bench2/bench2.c $REF/port/runtime/sh4.c $FLOATSRC"; CF="$CF -DORIG"
else
  SRC="a9bench2/bench2.c $RT/sh4.c rt/sh4_tr.c rt/sh4_record.c $FLOATSRC"
  case " $FLAGS " in *" -DSH4_TR "*) SRC="$SRC $GEN/sh4_tr_gen.c $(ls $GEN/tr_*.c | tr '\n' ' ')";; esac
fi
case "$WHAT" in
host) CC="gcc"; LD="gcc -no-pie"; RUN="sh -c";;
x86)  CC="clang-16"; LD="clang-16 -no-pie"; RUN="docker run --rm -u $(id -u):$(id -g) -v $PWD:/work -w /work ${PORT_ARM_IMAGE:-ct-port-arm} sh -c";;
arm)  CC="clang-16 --target=arm-linux-gnueabihf -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -fsigned-char"; LD="$CC -static -fuse-ld=lld"; RUN="docker run --rm -u $(id -u):$(id -g) -v $PWD:/work -w /work ${PORT_ARM_IMAGE:-ct-port-arm} sh -c";;
*) echo "build.sh host|x86|arm [NAME] [FLAGS...]"; exit 2;;
esac
T0=$(date +%s)
$RUN "set -e; for f in $SRC; do echo \$f; done | xargs -P $JOBS -I{} sh -c 'o=$OBJ/\$(basename {} .c).o; $CC $CF -c {} -o \$o || { echo FAILED {}; exit 255; }' && $LD $OBJ/*.o -o build/$NAME -lm" || { echo "build.sh: failed"; exit 1; }
echo "build/$NAME: $(($(date +%s) - T0)) s; $(ls -la build/$NAME | awk '{print $5}') bytes"
