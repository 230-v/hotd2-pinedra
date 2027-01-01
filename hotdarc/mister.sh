#!/bin/sh
# mister.sh NAME [VAR=VALUE...] -- ARGS: the arcade House of the Dead 2 on the MiSTer (a changed build is sent first): out/NAME.log, .work, .miss and its pictures out/NAME/. BUILD=FILE: that program
[ "$MLOCK" ] || { export MLOCK=1; exec flock "$HOME/.cache/mister-tests.lock" "$0" "$@"; }     # one test at a time on the MiSTer (two at once spoilt each other, 2026-12-30)
cd "$(dirname "$0")"; M=../game/tools/m; n=$1; shift; V=; while [ "$1" != -- ]; do V="$V $1"; shift; done; shift
for i in 1 2 3 4 5 6 7 8 9 10; do [ "$($M 'pidof von.mister hotd2.mister hotd2arc.mister > /dev/null || cat /tmp/CORENAME')" = MENU ] && break; sleep 2; done
[ "$($M 'cat /tmp/CORENAME')" = MENU ] || { echo "the MiSTer is in use (not at its menu): not run"; exit 1; }
D=${DIR:-/media/fat/games/hotd2arc}; B=${BUILD:-build/native/hotdarc.mister}
[ "$(md5sum < $B)" = "$($M "md5sum < $D/hotd2arc.mister")" ] || gzip -1 -c $B | $M "cd $D && gzip -dc > new && chmod 755 new && mv new hotd2arc.mister && sync"
for f in mister/run.sh mister/make_data.py osd.txt ../game/mister/osd_put.py; do g=$D/$(basename $f); [ "$(md5sum < $f)" = "$($M "md5sum < $g" < /dev/null)" ] || $M "cat > $g.new && mv $g.new $g" < $f; done     # (the menu and the start script too)
E=; [ "$EV" = 1 ] && { $M "rm -f /tmp/evpipe; mkfifo /tmp/evpipe" < /dev/null; rm -f out/$n.ev; $M "cat /tmp/evpipe" < /dev/null > out/$n.ev & E=$!; V="$V PND_EVLOG=/tmp/evpipe"; }
rm -f out/$n.log; $M "rm -f /tmp/ev.bin; cd $D; mkdir -p shots; rm -f shots/*; export PND_STATS=${PND_STATS:-0} PND_SPLASH=0 PND_TADUMP_DIR=shots PND_WORK=shots/work.txt SH4_TR_MISSES=shots/miss.txt $V; sh run.sh $*" | tail -1
$M "cat $D/log.txt" > out/$n.log; $M "cat $D/shots/work.txt" > out/$n.work 2>/dev/null; $M "cat $D/shots/miss.txt" > out/$n.miss 2>/dev/null
[ "$E" ] && { sleep 1; kill $E 2>/dev/null; $M "rm -f /tmp/evpipe" < /dev/null; }
rm -rf out/$n; mkdir -p out/$n; $M "cd $D/shots; tar -cf - vr2shot_*; rm -f vr2shot_*" 2>/dev/null | tar -xf - -C out/$n 2>/dev/null; ls out/$n | wc -l
grep "stopped answering\|not done after" out/$n.log | cut -c1-160 | sed "s/^/HANG: /"
