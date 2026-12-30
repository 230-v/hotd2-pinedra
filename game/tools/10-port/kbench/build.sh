#!/bin/sh
# tools/10-port/kbench/build.sh x86|arm [NAME] [FLAGS...]: kbench (kbench.c) with this tree's split interpreter and
# translation (build/native/tr: tools/10-port/tr_take.sh first) and port/runtime/pnd_kernel.c, into build/kbench/NAME
# (default kbench.x86 or kbench.arm). clang-16 in the ct-port-arm image, the runtime's flags (native_build.py
# HOST_FLAGS); the translated units are compiled JOBS at a time (default 12). The ARM program is static: copy it with
# the recorded calls (rec_*.bin of a build with SH4_RECORD) wherever it is to run.
cd "$(dirname "$0")/../../.." || exit 1
WHAT=${1:-x86}; NAME=${2:-kbench.$WHAT}; [ $# -ge 1 ] && shift; [ $# -ge 1 ] && shift
JOBS=${JOBS:-12}
TR=build/native/tr
[ -f $TR/sh4.c ] || { echo "kbench/build.sh: no $TR/sh4.c (tools/10-port/tr_take.sh)"; exit 1; }
DEFS="-DPORT_NAOMI=1 -DPORT_RAM_SIZE=0x02000000u -DPORT_VRAM_SIZE=0x01000000u -DPORT_ARAM_SIZE=0x00800000u -DPORT_IMAGE_BASE=0x8C020000u -DPORT_ENTRY=0x0C021000u -DPORT_VBR=0x0C000000u -DPORT_INTERP_STACK=0x0CC00000u -DPORT_ASPECT_W=4 -DPORT_ASPECT_H=3 -DPORT_NAME=\"kbench\" -DPORT_TITLE=\"kbench\""
CF="-std=gnu11 -O2 -g -w -fno-pie -fno-pic $DEFS -I$TR -Iport/runtime -Iport/third_party/sa_numeric $*"
SRC="tools/10-port/kbench/kbench.c port/runtime/pnd_kernel.c port/third_party/sa_numeric/fast.c $TR/sh4.c $TR/sh4_tr.c $TR/sh4_record.c $TR/sh4_tr_gen.c $TR/kobj_gen.c $(ls $TR/tr_*.c | tr '\n' ' ')"
case "$WHAT" in
x86) CC="clang-16"; LD="clang-16 -no-pie";;
arm) CC="clang-16 --target=arm-linux-gnueabihf -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -fsigned-char"; LD="$CC -static -fuse-ld=lld";;
*) echo "build.sh x86|arm [NAME] [FLAGS...]"; exit 2;;
esac
OBJ=build/kbench/obj.$NAME
rm -rf "$OBJ"; mkdir -p "$OBJ"
T0=$(date +%s)
docker run --rm -u $(id -u):$(id -g) -v $PWD:/work -w /work ${PORT_ARM_IMAGE:-ct-port-arm} sh -c "set -e; for f in $SRC; do echo \$f; done | xargs -P $JOBS -I{} sh -c 'o=$OBJ/\$(basename {} .c).o; $CC $CF -c {} -o \$o || { echo FAILED {}; exit 255; }' && $LD $OBJ/*.o -o build/kbench/$NAME -lm" || { echo "kbench/build.sh: failed"; exit 1; }
echo "build/kbench/$NAME: $(($(date +%s) - T0)) s"
