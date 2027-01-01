#!/bin/sh
# run.sh [-e NAME=VALUE ...] ARGS...: arcade House of the Dead 2 on the PC with a virtual display, e.g. ./run.sh --seconds 60 --screenshot-every 300 out/f. data/: game data, never publish
cd "$(dirname "$0")/.." || exit 1
ENVS="-e PND_PIN=0"
while [ "$1" = "-e" ]; do ENVS="$ENVS -e $2"; shift 2; done
exec podman run --rm --init --security-opt label=disable --cap-add SYS_RAWIO -e HOME=/tmp $ENVS -v "$PWD":/work -w /work/hotdarc vo-port sh -c 'Xvfb :99 -screen 0 1280x960x24 -nolisten tcp >/dev/null 2>&1 & sleep 1; DISPLAY=:99 ${BIN:-build/native/hotdarc} --data data "$@"' hotdarc "$@"
