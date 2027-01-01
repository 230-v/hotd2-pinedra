#!/bin/sh
# build.sh [-t] [-1]: arcade House of the Dead 2 for the PC: interpreted (build/native/hotdarc) and translated (hotdarc.tr). -t: translate first; -1: only the translated one; -0: only the interpreted one
cd "$(dirname "$0")/.." || exit 1
B="podman run --rm --security-opt label=disable -v $PWD:/work -w /work/hotdarc"
[ "$1" = "-t" ] && { $B vo-port python3 tools/10-port/von_tr.py || exit 1; shift; }
[ "$1" = "-1" ] || $B vo-port python3 tools/10-port/native_build.py
[ "$1" = "-0" ] || $B -e PORT_TR=1 -e PORT_EXE=hotdarc.tr vo-port python3 tools/10-port/native_build.py
