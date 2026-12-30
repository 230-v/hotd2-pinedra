#!/bin/sh
# ab.sh VAR=A VAR=B [MACHINE]: the same scripted play twice each way, alternating: late frames, the worker, the sound
cd "$(dirname "$0")/.."
for v in "$1" "$2" "$1" "$2"; do
  VARS="$v" SECS=${SECS:-70} tools/cover.sh ${3:-temjin}; echo "== $v"; python3 tools/hitch.py ${3:-temjin}
  grep -E 'von_worker: [0-9]|late|underrun|empty' out/cov/${3:-temjin}.log | tail -3 | cut -c1-250
done
