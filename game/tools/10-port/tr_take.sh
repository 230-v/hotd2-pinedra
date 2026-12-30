#!/bin/sh
# tr_take.sh [TRANSLATOR_DIR]: the register-level translator's files for this port's build, into build/native/tr/
# (the translator: translator/, with its notes/INTEGRATION.md; its translated functions, translator/gen/, are made
# from the game's image and are not kept in this repository). Run in the repo, on the build server, before a build with PORT_TR=1:
#   sh4.c, sh4_core.h      the port's own interpreter (port/runtime/sh4.c) split in two by the translator's
#                          mk_core.py: run again after every change of port/runtime/sh4.c
#   sh4_tr.h, sh4_tr.c, sh4_record.c           what translated functions are written in (its rt/)
#   sh4_tr_gen.h, sh4_tr_gen.c, tr_00.c ...    the translated functions (its gen/, made from 1ST_READ.BIN)
#   sh4_tr_conf.h          the switches: SH4_TR, SH4_FAST_RAM, and SH4_TR_DEFINES of the environment (e.g.
#                          "SH4_FTRV_DIRECT SH4_TR_LOCALS")
#   COMMIT                 the translator's commit the files were taken at
# tools/10-port/native_build.py with PORT_TR=1 (or TRANSLATOR = 1 in port/port.conf) links these in the place of
# port/runtime/sh4.c: a function without C, or with its C excluded, then runs translated instead of interpreted.
set -e
TR=${1:-translator}
out=build/native/tr
rm -rf "$out"
mkdir -p "$out"
python3 -B "$TR/tools/mk_core.py" port/runtime/sh4.c "$out"
cp "$TR/rt/sh4_tr.h" "$TR/rt/sh4_tr.c" "$TR/rt/sh4_record.c" "$out/"
cp "$TR/gen/sh4_tr_gen.h" "$TR/gen/sh4_tr_gen.c" "$TR"/gen/tr_[0-9][0-9].c "$out/"
{ echo '#define SH4_TR 1'; echo '#define SH4_FAST_RAM 1'; for d in $SH4_TR_DEFINES; do echo "#define $d 1"; done; } > "$out/sh4_tr_conf.h"
git -C "$TR" rev-parse --short HEAD > "$out/COMMIT"
python3 -B tools/10-port/kobj_take.py "$out"   # the model kernel's object path (port/runtime/pnd_kernel.c, pnd_kobj.h)
echo "tr_take: $(ls "$out" | wc -l) files in $out, the translator at $(cat "$out/COMMIT")"
