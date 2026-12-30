#!/bin/sh
# build.sh [-t] [-1]: The House of the Dead 2 for the PC: all interpreted (build/native/hotd) and translated (build/native/hotd.tr). -t: translate first; -1: only the translated one.
# Run in port/, so that the links to ../game work
cd "$(dirname "$0")/.." || exit 1
B="podman run --rm --security-opt label=disable -v $PWD:/work -w /work/hotd"
[ "$1" = "-t" ] && { $B vo-port python3 tools/10-port/von_tr.py || exit 1; shift; }
[ "$1" = "-1" ] || true; [ "$1" = "-1" ] || $B vo-port python3 tools/10-port/native_build.py
rm -f build/native/hotd.tr
$B -e PORT_TR=1 -e PORT_EXE=hotd.tr vo-port python3 tools/10-port/native_build.py
