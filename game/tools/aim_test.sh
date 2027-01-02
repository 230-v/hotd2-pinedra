#!/bin/sh
# aim_test.sh: the aiming layer (runtime/aim.c) alone, as both versions have it: guns found, a gun's trigger, stick, d-pad, mouse, the OSD's choices, the border. Needs a C compiler, no game files
set -e
cd "$(dirname "$0")"; T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
for d in "-DPORT_HOTD2 -DPORT_DC" "-DPORT_HOTD2A -DPORT_NAOMI"; do
    ${CC:-cc} -std=gnu11 -g -fsanitize=address,undefined -Wall -Wno-unused-function -I../port/runtime -o "$T/t" aim_test.c -lm -DPORT_ASPECT_W=4 -DPORT_ASPECT_H=3 -DPORT_NAME='"t"' -DPORT_TITLE='"t"' $d && echo "$d" && "$T/t"
done
