#!/bin/sh
# cover.sh [NAME...]: each machine chosen on the MiSTer and played by the masher for SECS (100) s: out/cov/NAME.log, .work, .miss, .png frames
# (the select screen: two columns, seven rows, Temjin on the left where the cursor starts)
cd "$(dirname "$0")/.."; M="$PWD/tools/m"; cd "$(dirname "$0")/.."; mkdir -p out/cov
# (the last run's menu may still be on its way)
for i in 1 2 3 4 5 6 7 8 9 10; do [ "$($M 'pidof von.mister > /dev/null || cat /tmp/CORENAME')" = MENU ] && break; sleep 2; done
[ "$($M 'cat /tmp/CORENAME')" = MENU ] || { echo "the MiSTer is in use (not at its menu): not run"; exit 1; }
a=$(md5sum < build/native/von.mister); b=$($M 'md5sum < /media/fat/games/virtualon/von.mister')
[ "$a" = "$b" ] || gzip -1 -c build/native/von.mister | $M 'cd /media/fat/games/virtualon && gzip -dc > von.new && chmod 755 von.new && mv von.new von.mister && sync'
way() { case $1 in temjin) ;; apharmd_b) echo R;; grys_vok) echo U;; apharmd_s) echo U R;; stein_vok) echo U U;; specineff) echo U U R;; raiden) echo U U U;; custom) echo U U U R;;
  1080sp) echo D;; apharmd_c) echo D R;; bal_bados) echo D D;; cypher) echo D D R;; angelan) echo D D D;; fei_yen) echo D D D R;; random) echo D D D D;; dordray) echo D D D D R;; esac; }
# MACHINE[:STAGE:ENEMY]: the first mission's stage and opponent, the game's own numbers (hexadecimal; NOTES.md), into its list
[ $# -gt 0 ] || set -- temjin:7:7 apharmd_b:0:0 grys_vok:1:1 apharmd_s:4:2 stein_vok:5:3 specineff:6:5 raiden:8:6 1080sp:9:8 apharmd_c:c:9 bal_bados:d:a cypher:e:c angelan:f:d fei_yen:11:e dordray:12:f temjin:a:11 cypher:14:12 raiden:c:4 fei_yen:7:b
for a; do
  n=${a%%:*}; st=; en=; case $a in *:*:*) st=${a#*:}; en=${st#*:}; st=${st%%:*};; esac; id=$n${st:+_s${st}_e$en}
  K="900:C,960:C,1000:C"; t=1140; for c in $(way $n); do K="$K,$t:${c}x6"; t=$((t+55)); done; K="$K,$((t+60)):Ax8"; f=$((t+60))
  P=; [ -n "$st" ] && P="VON_POKE=$f:$((f+300)):8C1A9708:4:$st,$f:$((f+300)):8C1A9738:4:$en"
  rm -f out/cov/$id.work out/cov/$id.log
  for i in 1 2 3 4 5 6 7 8 9 10; do [ "$($M 'pidof von.mister > /dev/null || cat /tmp/CORENAME')" = MENU ] && break; sleep 2; done
  $M "cd /media/fat/games/virtualon; mkdir -p shots; rm -f shots/vr2shot_* shots/work.txt shots/miss.txt log.txt; export VO_PLAY=$((t+200)) PND_STATS=1500 PND_SPLASH=0 PND_TADUMP_DIR=shots PND_WORK=shots/work.txt SH4_TR_MISSES=shots/miss.txt PND_SLOW_SHOT=1 PND_VR2_SHOT=$((t+50)),$((f+90)),$((f+700)),$((f+1200)),$((f+1800)),$((f+2600)) $P $VARS; sh run.sh --seconds ${SECS:-80} --keys '$K'" 2>/dev/null | tail -1 | sed "s/^/$id: /"
  $M 'cat /media/fat/games/virtualon/log.txt' > out/cov/$id.log; $M 'cat /media/fat/games/virtualon/shots/work.txt' > out/cov/$id.work; $M 'cat /media/fat/games/virtualon/shots/miss.txt; rm -f /media/fat/games/virtualon/shots/miss.txt' > out/cov/$id.miss 2>/dev/null
  rm -rf "out/cov/$id"; mkdir -p "out/cov/$id"; $M 'cd /media/fat/games/virtualon/shots; tar -cf - vr2shot_*.raw; rm -f vr2shot_*' 2>/dev/null | tar -xf - -C out/cov/$id 2>/dev/null
done
