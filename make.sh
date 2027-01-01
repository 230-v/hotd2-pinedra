#!/bin/sh
# make.sh [VERSION]: the two programs (Dreamcast and arcade) from this source, and the two files of a release: hotd2-mister-VERSION.zip (for the SD card) and hotd2-pinedra-VERSION.tar.gz (for Pinedra Collection)
# No game files are needed: the programs hold nothing of the game. Linux with podman and zip; the first time it makes the build containers (Debian's packages are fetched).
set -e
cd "$(dirname "$0")"
podman image exists vo-port || podman build -t vo-port game/port
podman image exists vo-port-arm || podman build -t vo-port-arm game/port/arm
hotd/build_arm.sh -t
hotdarc/build_arm.sh -t
hotd/package.sh "${1:-test}"
