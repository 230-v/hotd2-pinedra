#!/bin/sh
# stage_pc.sh ADDR VALUE...: the value poked over the first fight's loading (PC), and the stage files read
cd "$(dirname "$0")/.."; A=$1; shift
for v in "$@"; do timeout 100 ./run.sh -e BIN=build/native/von.tr -e PND_SLOW=1 -e VON_READS=1 -e VON_POKE="${FROM:-1150}:1460:$A:${SIZE:-4}:$v" -e VO_PLAY=1180 --data data --seconds ${SECS:-42} --keys "900:C,960:C,1000:C,1140:Ax8" --screenshot-every 50 out/sel/st${v}_ > out/st_$v.log 2>&1 & done; wait
for v in "$@"; do echo "$v: $(python3 tools/reads.py out/st_$v.log | awk '$1>1150' | grep -oE 'Z[A-Z0-9_]+\.(MRG|TEX)' | grep -vE 'GRID|GAMECGM|1C|TEM' | sort -u | tr '\n' ' ') frames $(grep -oE '[0-9]+ frames' out/st_$v.log | tail -1)"; done
