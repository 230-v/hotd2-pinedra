#!/bin/sh
# by the profile recorded on the MiSTer (port/mister.profdata, pgo.sh); PGO=gen: a recording build; PGO=: without
# build_arm.sh [-t]: Arcade House of the Dead 2 for the MiSTer: build/native/hotdarc.mister. -t: its translator's parts first (after a change of sh4.c, the routines by hand or the translator): no code of the game's is in it, that is translated while the game runs (sh4_jit.c)
cd "$(dirname "$0")/.." || exit 1
[ -n "${PGO+x}" ] || { [ -f hotdarc/port/mister.profdata ] && PGO=port/mister.profdata; }
[ -n "${PGO+x}" ] || { [ -f hotd/port/mister.profdata ] && PGO=../hotd/port/mister.profdata; }    # (the Dreamcast version's, for what the two share)
B="podman run --rm --network none --security-opt label=disable -v $PWD:/work -w /work/hotdarc"
rm -f hotdarc/build/native/hotdarc.arm hotdarc/build/native/hotdarc.mister      # (a build that fails leaves none: an old one was timed as the new, 2026-12-29)
[ "$1" = "-t" ] && { $B -e VON_JIT=1 vo-port-arm python3 -B tools/10-port/von_tr.py || exit 1; }
$B -e PORT_TR=1 -e PORT_ARM=1 -e PORT_TR_THUMB=1 -e PORT_PGO=$PGO -e PORT_EXE=hotdarc.arm $([ "$PGO" = gen ] && echo vo-port-arm-pgo || echo vo-port-arm) python3 tools/10-port/native_build.py | tail -1
$B vo-port-arm sh -c '(llvm-strip-16 -o build/native/hotdarc.mister build/native/hotdarc.arm || llvm-objcopy --strip-all build/native/hotdarc.arm build/native/hotdarc.mister) 2>/dev/null; (llvm-nm-16 -n build/native/hotdarc.arm || llvm-nm -n build/native/hotdarc.arm) 2>/dev/null > out/arm.nm'
[ -s hotdarc/build/native/hotdarc.mister ] || { echo "build_arm.sh: FAILED, no program"; exit 1; }
