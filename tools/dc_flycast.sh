#!/bin/sh
# dc_flycast.sh DISC_FOLDER OUTDIR EVERY SECONDS [NAME=VALUE...]: a Dreamcast disc (its .gdi) in the measuring Flycast (flycast_tadump.py, flycast_prof.py), on a
# virtual display; no BIOS file (Flycast's own). PND_PLAY=N, PND_PROF_DIR=/out, PND_IDLE=... as for the arcade game. OUTDIR gets the pictures and frames.csv
cd "$(dirname "$0")/.." || exit 1
disc=$(realpath "$1"); mkdir -p "$2"; out=$(realpath "$2"); every=$3; secs=$4; shift 4; e=; for v; do e="$e -e $v"; done   # (@ stands for a space)
h=$PWD/game/out/dc/home/$(basename "$out"); mkdir -p "$h"
exec podman run --rm --init --security-opt label=disable -v "$PWD":/work:ro -v "$disc":/disc:ro -v "$out":/out -v "$h":/home/fc -w /out $e localhost/vo-build sh -c '
export HOME=/home/fc XDG_CONFIG_HOME=/home/fc/config XDG_DATA_HOME=/home/fc/data LIBGL_ALWAYS_SOFTWARE=1 SDL_AUDIODRIVER=dummy PND_TADUMP_DIR=/out PND_TADUMP='$every'
mkdir -p $XDG_CONFIG_HOME/flycast $XDG_DATA_HOME/flycast; Xvfb :9 -screen 0 800x600x24 >/dev/null 2>&1 & sleep 2
DISPLAY=:9 timeout -k 5 '$secs' /work/build/fc/flycast -config config:pvr.rend=0 -config config:rend.Resolution=480 -config config:rend.WideScreen=no -config audio:backend=null -config config:rend.vsync=no $(echo "$FC_EXTRA" | tr @ " ") "$(ls /disc/*.gdi)" > /out/flycast.log 2>&1'
