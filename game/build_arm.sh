#!/bin/sh
# build_arm.sh [-t]: the MiSTer's program: build/native/von.arm (with symbols; out/arm.nm) and von.mister (stripped). -t: translate first
cd "$(dirname "$0")" || exit 1
[ "$1" = "-t" ] && { python3 tools/10-port/von_tr.py || exit 1; shift; }
B="podman run --rm --security-opt label=disable -v $PWD:/work -w /work"
$B -e PORT_TR=1 -e PORT_ARM=1 -e PORT_TR_THUMB=1 -e PORT_TR_OPT="$PORT_TR_OPT" -e PORT_TR_USE="$PORT_TR_USE" -e PORT_EXE=von.arm vo-port-arm python3 tools/10-port/native_build.py | tail -1
$B vo-port-arm sh -c '(llvm-strip-16 -o build/native/von.mister build/native/von.arm || llvm-objcopy --strip-all build/native/von.arm build/native/von.mister) 2>/dev/null; (llvm-nm-16 -n build/native/von.arm || llvm-nm -n build/native/von.arm) 2>/dev/null > out/arm.nm'
