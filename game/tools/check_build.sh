#!/bin/sh
# check_build.sh [arm]: the program that checks itself (SH4_TR_CHECK) from the units in build/native/tr: build/native/von.chk (or von.chkarm)
cd "$(dirname "$0")/.." || exit 1
c=build/native/tr/sh4_tr_conf.h; grep -q SH4_TR_CHECK $c || echo '#define SH4_TR_CHECK 1' >> $c
if [ "$1" = arm ]; then x="-e PORT_ARM=1 -e PORT_TR_THUMB=1 -e PORT_EXE=von.chkarm vo-port-arm"; else x="-e PORT_EXE=von.chk vo-port"; fi
podman run --rm --security-opt label=disable -v $PWD:/work -w /work -e PORT_TR=1 $x python3 tools/10-port/native_build.py 2>&1 | grep -E 'error|link|undefined' | tail -12
sed -i '/SH4_TR_CHECK/d' $c
