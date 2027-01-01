#!/bin/sh
# by the profile recorded on the MiSTer (port/mister.profdata, pgo.sh); PGO=gen: a recording build; PGO=: without
# build_arm.sh [-t]: The House of the Dead 2 for the MiSTer: build/native/hotd.mister. -t: its translator's parts first (after a change of sh4.c, the routines by hand or the translator): no code of the game's is in it, that is translated while the game runs (sh4_jit.c)
cd "$(dirname "$0")/.." || exit 1
[ -n "${PGO+x}" ] || { [ -f hotd/port/mister.profdata ] && PGO=port/mister.profdata; }
B="podman run --rm --network none --security-opt label=disable -v $PWD:/work -w /work/hotd"
rm -f hotd/build/native/hotd.arm hotd/build/native/hotd.mister      # (a build that fails leaves none: an old one was timed as the new, 2026-12-29)
[ "$1" = "-t" ] && { $B -e VON_JIT=1 vo-port-arm python3 -B tools/10-port/von_tr.py || exit 1; }
$B -e PORT_TR=1 -e PORT_ARM=1 -e PORT_TR_THUMB=1 -e PORT_PGO=$PGO -e PORT_EXE=hotd.arm $([ "$PGO" = gen ] && echo vo-port-arm-pgo || echo vo-port-arm) python3 tools/10-port/native_build.py | tail -1
$B vo-port-arm sh -c '(llvm-strip-16 -o build/native/hotd.mister build/native/hotd.arm || llvm-objcopy --strip-all build/native/hotd.arm build/native/hotd.mister) 2>/dev/null; (llvm-nm-16 -n build/native/hotd.arm || llvm-nm -n build/native/hotd.arm) 2>/dev/null > out/arm.nm'
[ -s hotd/build/native/hotd.mister ] || { echo "build_arm.sh: FAILED, no program"; exit 1; }
