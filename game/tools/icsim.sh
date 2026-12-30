#!/bin/sh
# icsim.sh NAME: von.mister under qemu-arm with the instruction cache modelled over a fight's 300 frames: out/NAME.ic, read with tools/sim/ic.py
cd "$(dirname "$0")/.."
podman run --rm --init --security-opt label=disable --cap-add SYS_RAWIO -e PND_PIN=0 -e PND_SOUND=0 -e PND_NO_TA=1 -e PND_STATS=300 -e PND_WAIT_NAP=100 -e VO_PLAY=1300 -v $PWD:/work -w /work vo-qemu sh -c '
gcc -shared -fPIC -O2 -o /tmp/ic.so tools/sim/icache_plugin.c || exit 1
rm -f /tmp/on; qemu-arm -plugin /tmp/ic.so,f=/tmp/on build/native/von.mister --data data --headless --seconds 900 --keys "900:C,1000:C,1100:C" > /tmp/log 2>&1 & p=$!
w() { n=0; while ! grep -q "frames $1:" /tmp/log; do sleep 0.5; n=$((n+1)); [ $n -gt 900 ] && { tail -3 /tmp/log; break; }; kill -0 $p || break; done; }
w 1500; touch /tmp/on; w 1800; rm /tmp/on; sleep 1; pkill -TERM qemu-arm; sleep 8; pkill -9 qemu-arm; cp /tmp/on.out out/'$1'.ic; grep "fps" /tmp/log | tail -2'
python3 tools/sim/ic.py out/$1.ic
