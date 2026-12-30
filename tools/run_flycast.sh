#!/bin/sh
# run_flycast.sh OUTDIR EVERY SECONDS  - Virtual-On in the patched Flycast on a virtual display (inside the vo-build container)
export HOME=/work/home XDG_CONFIG_HOME=/work/home/config XDG_DATA_HOME=/work/home/data LIBGL_ALWAYS_SOFTWARE=1 SDL_AUDIODRIVER=dummy
export PND_TADUMP_DIR=$1 PND_TADUMP=$2 PND_ENTRY=0C021000
cp -n /roms/naomi.zip /work/home/data/flycast/ 
Xvfb :9 -screen 0 800x600x24 >/dev/null 2>&1 & X=$!
export DISPLAY=:9; sleep 2
timeout -k 5 $3 /work/build/fc/flycast -config config:pvr.rend=0 -config config:rend.Resolution=480 -config config:rend.WideScreen=no \
  -config audio:backend=null -config config:rend.vsync=no -config config:Dreamcast.HideLegacyNaomiRoms=no $FC_EXTRA /roms/vonot.zip > $1/flycast.log 2>&1 &
F=$!; sleep $(($3 - 4)); python3 - <<'P' 2>/dev/null || true
P
wait $F; kill $X
