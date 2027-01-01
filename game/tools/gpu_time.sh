#!/bin/sh
# gpu_time.sh V.bin OUTDIR: gpu_variants.py's frames timed on the MiSTer's core (tools/sim/gpu_time.py), their pictures into OUTDIR
cd "$(dirname "$0")/.."; M=tools/m; [ "$($M 'cat /tmp/CORENAME')" = MENU ] || { echo "the MiSTer is in use"; exit 1; }
tar -chf - -C "$(dirname "$1")" "$(basename "$1")" -C "$PWD/tools/sim" gpu_time.py -C "$PWD/../ref/pinedra-vr2/tools/vr2" selftest.py | $M 'rm -f /tmp/gt/*; mkdir -p /tmp/gt && tar -xf - -C /tmp/gt'
$M "devmem 0x31000010 32 0; timeout 3 sh -c \"echo 'load_core /media/fat/games/virtualon/another game.mgl' > /dev/MiSTer_cmd\"
for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15; do sleep 1; [ \$(( \$(devmem 0x31000010 32) )) = \$(( 0x32525650 )) ] && break; done; sleep 1
cd /tmp/gt; python3 gpu_time.py $(basename "$1") 5; timeout 3 sh -c \"echo 'load_core /media/fat/menu.rbf' > /dev/MiSTer_cmd\"; sleep 6"
mkdir -p "$2"; $M 'cd /tmp/gt; tar -cf - *.raw | gzip -1' | gzip -dc | tar -xf - -C "$2"; $M 'rm -f /tmp/gt/*; rmdir /tmp/gt; cat /tmp/CORENAME'; echo
