#!/bin/sh
# tools/10-port/kbench/wcheck.sh [WCHECK OPTIONS] RECORDING...: wcheck.c (the worker's blocks four at a time against
# ob_blk, bit for bit) built for the ARM (static, the runtime's flags: native_build.py HOST_FLAGS; build/native/tr from
# tools/10-port/tr_take.sh) into build/kbench/wcheck.arm, then run on the recordings (PND_WORKER_REC; paths in this
# tree) under qemu-arm-static (the pinedra-qemu-arm image). Without recordings it only builds.
cd "$(dirname "$0")/../../.." || exit 1
[ -f build/native/tr/sh4_tr.h ] || { echo "wcheck.sh: no build/native/tr/sh4_tr.h (tools/10-port/tr_take.sh)"; exit 1; }
DEFS="-DPORT_NAOMI=1 -DPORT_RAM_SIZE=0x02000000u -DPORT_VRAM_SIZE=0x01000000u -DPORT_ARAM_SIZE=0x00800000u -DPORT_IMAGE_BASE=0x8C020000u -DPORT_ENTRY=0x0C021000u -DPORT_VBR=0x0C000000u -DPORT_INTERP_STACK=0x0CC00000u -DPORT_ASPECT_W=4 -DPORT_ASPECT_H=3 -DPORT_NAME=\"wcheck\" -DPORT_TITLE=\"wcheck\""
CC="clang-16 --target=arm-linux-gnueabihf -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -fsigned-char"
CF="-std=gnu11 -O2 -g -w -fno-pie -fno-pic $DEFS -Iport/arm/include -Iport/runtime -Iport/third_party/sa_numeric -Ibuild/native/tr"
mkdir -p build/kbench
docker run --rm -u "$(id -u):$(id -g)" -v "$PWD":/work -w /work ${PORT_ARM_IMAGE:-ct-port-arm} sh -c \
    "$CC $CF tools/10-port/kbench/wcheck.c -o build/kbench/wcheck.arm -static -fuse-ld=lld -Wl,--unresolved-symbols=ignore-all -lm" ||
    { echo "wcheck.sh: the build failed"; exit 1; }
[ $# -gt 0 ] || exit 0
exec docker run --rm -u "$(id -u):$(id -g)" -v "$PWD":/work -w /work ${QEMU_IMAGE:-pinedra-qemu-arm} qemu-arm-static build/kbench/wcheck.arm "$@"
