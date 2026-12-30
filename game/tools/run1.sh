#!/bin/sh
# run1.sh NAME MACHINE:STAGE:ENEMY [VAR=value...]: one fight on the MiSTer (cover.sh), kept as out/var/NAME, its figures in a line
cd "$(dirname "$0")/.."; n=$1; w=$2; shift 2; mkdir -p out/var
rm -f out/var/$n.work out/var/$n.log "out/cov/$(echo $w | awk -F: '{print $1"_s"$2"_e"$3}').work"; VARS="$*" SECS=${SECS:-75} tools/cover.sh $w > /dev/null; i=out/cov/$(echo $w | awk -F: '{print $1"_s"$2"_e"$3}')
[ -s $i.work ] || { echo "$n: THE GAME DID NOT RUN: $(tail -c 300 $i.log)"; exit 1; }
cp $i.work out/var/$n.work; cp $i.log out/var/$n.log
echo "$(python3 tools/runs.py out/var/$n.work) | sound late: $(grep -c 'thread late' out/var/$n.log); $(grep -oE '[0-9]+ frames dropped.*' out/var/$n.log | tail -1)"
