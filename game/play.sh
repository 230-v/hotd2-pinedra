#!/bin/bash
# play.sh: Virtual-On in a window on this desktop, with sound. Extra arguments go to the program.
cd "$(dirname "$0")" || exit 1
RT=${XDG_RUNTIME_DIR:-/run/user/$(id -u)}
A=(--rm --init --network none --security-opt label=disable --cap-add SYS_RAWIO -e HOME=/tmp -e PND_PIN=0
   -e DISPLAY="$DISPLAY" -v /tmp/.X11-unix:/tmp/.X11-unix -v "$PWD":/work -w /work)
[ -n "$XAUTHORITY" ] && A+=(-e XAUTHORITY=/tmp/xauth -v "$XAUTHORITY":/tmp/xauth:ro)
[ -S "$RT/pulse/native" ] && A+=(-e PULSE_SERVER=unix:/tmp/pulse -v "$RT/pulse/native":/tmp/pulse)
[ -d /dev/dri ] && A+=(--device /dev/dri)
[ -d /dev/input ] && A+=(-v /dev/input:/dev/input:ro -v /run/udev:/run/udev:ro)
cat <<'T'
Virtual-On keys
  5 coin      Enter start      9 service    F2 test menu
  left stick   arrow keys      left weapon  A    left turbo  Q
  right stick  I J K L         right weapon S    right turbo W
Gamepad: the two sticks, triggers = weapons, shoulders = turbo, X (left button) = coin, Start.
Close the window to stop.
T
exec podman run "${A[@]}" --group-add keep-groups vo-port ${BIN:-build/native/von.tr} --data data "$@"
