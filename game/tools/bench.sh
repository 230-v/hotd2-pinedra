#!/bin/sh
# bench.sh NAME [VAR=value...]: von.mister to the MiSTer (games/virtualon, as von.mister) and the scripted play there for 85 s: out/NAME.log, .prof
cd "$(dirname "$0")/.."; M="$PWD/tools/m"; N=$1; shift; cd "$(dirname "$0")/.."
[ "$($M 'cat /tmp/CORENAME')" = MENU ] || { echo "the MiSTer is in use (not at its menu): not run"; exit 1; }
a=$(md5sum < build/native/von.mister); b=$($M 'md5sum < /media/fat/games/virtualon/von.mister')
[ "$a" = "$b" ] || gzip -1 -c build/native/von.mister | $M 'cd /media/fat/games/virtualon && gzip -dc > von.new && chmod 755 von.new && mv von.new von.mister && sync'
$M "cd /media/fat/games/virtualon; mkdir -p shots; export VO_PLAY=1300 PND_STATS=300 PND_SPLASH=0 PND_TADUMP_DIR=shots PND_PROF=shots/prof.bin PND_WORK=shots/work.txt $*; sh run.sh --seconds ${SECS:-85} --keys '900:C,1000:C,1100:C'" | tail -1
$M 'cat /media/fat/games/virtualon/log.txt' > out/$N.log; $M 'cat /media/fat/games/virtualon/shots/prof.bin' > out/$N.prof
$M 'cat /media/fat/games/virtualon/shots/work.txt' > out/$N.work
python3 tools/work.py out/$N.work
grep -o 'frames [0-9]*: [0-9.]* fps' out/$N.log | tr '\n' ' '
grep 'sound: the thread late' out/$N.log | wc -l
python3 tools/sim/prof_arm.py out/$N.prof out/arm.nm ${FROM:-1650} ${TO:-2400} > out/$N.txt; head -${L:-30} out/$N.txt; sed -n '/^other/,$p' out/$N.txt
