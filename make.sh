#!/bin/sh
# make.sh DISC.gdi: from your own disc image of The House of the Dead 2 (Dreamcast, US release 1.001, its tracks beside it) to house-of-the-dead-2-pinedra-install.zip, ready for the SD card.
# Needs Linux, podman, python3 and zip; about 6 GB of disk and some 10 minutes the first time.
# The zip holds the game's own program, translated from your disc: it is for you alone, do not pass it on.
set -e
[ -f "$1" ] || { sed -n '2,4s/^# *//p' "$0"; exit 1; }
D=$(realpath "$1"); cd "$(dirname "$0")"
podman image exists vo-port || podman build -t vo-port game/port
podman image exists vo-port-arm || podman build -t vo-port-arm game/port/arm
python3 hotd/make_inputs.py "$D"
hotd/build_arm.sh -t
hotd/package.sh house-of-the-dead-2-pinedra-install.zip
