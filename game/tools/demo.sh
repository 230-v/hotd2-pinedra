#!/bin/sh
# demo.sh NAME [VAR=value...]: von.mister (as it is on the MiSTer) through the game's own demonstration for SECS (150) s, no input: out/NAME.log, .prof, .work
cd "$(dirname "$0")/.."; M="$PWD/tools/m"; N=$1; shift; cd "$(dirname "$0")/.."
$M "cd /media/fat/games/virtualon; mkdir -p shots; export PND_STATS=300 PND_SPLASH=0 PND_TADUMP_DIR=shots PND_PROF=shots/prof.bin PND_WORK=shots/work.txt $*; sh run.sh --seconds ${SECS:-150}" | tail -1
$M 'cat /media/fat/games/virtualon/log.txt' > out/$N.log; $M 'cat /media/fat/games/virtualon/shots/prof.bin' > out/$N.prof; $M 'cat /media/fat/games/virtualon/shots/work.txt' > out/$N.work
