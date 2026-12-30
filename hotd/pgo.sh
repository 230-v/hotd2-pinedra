#!/bin/sh
# pgo.sh gen|record|merge: the MiSTer build by a profile recorded on the MiSTer . gen: the recording build, out/pgo/gen.mister; record: the demonstrations (demo), two players (two)
# and one player in each chapter (c1 to c6) with it; merge: port/mister.profdata, which build_arm.sh goes by. A changed runtime or translation needs no new recording, only loses a little
cd "$(dirname "$0")"; M=../game/tools/m; D=/media/fat/games/hotd2
case $1 in
  gen) PGO=gen ./build_arm.sh || exit 1; mv build/native/hotd.mister out/pgo/gen.mister; ls -la out/pgo/gen.mister ;;
  record) for w in ${W:-demo two c1 c2 c3 c4 c5 c6}; do
      $M 'rm -f /tmp/p.profraw'; A=; K="9:B"
      case $w in one) K="$(python3 -c "print(','.join(k for k in open('tests/one_player.keys').read().strip().split(',') if k not in('1500:S','1800:S')))")";;
        two) K="400:S,800:S,1200:S"; A="AIM_TEST=aim_t1.txt aim2=mouse HOTD_CHEATS=3"; $M "cat > $D/aim_t1.txt" < tests/two_players.txt;; esac
      case $w in c?) K="400:S,800:S,1200:S"; $M "cat > /tmp/aim_test.txt" < ${AIM:-tests/shooting.txt}; A="HOTD_STAGE=${w#c} HOTD_CHEATS=3 AIM_TEST=/tmp/aim_test.txt";; esac     # (chapter N by the shooting test, tests/boss.sh)
      BUILD=out/pgo/gen.mister ./mister.sh rec_$w $A PND_MLOCK=0 LLVM_PROFILE_FILE=/tmp/p.profraw -- --seconds ${SECS:-170} --keys "$K" | tail -1
      $M 'cat /tmp/p.profraw; rm -f /tmp/p.profraw' > out/pgo/$w.profraw; ls -la out/pgo/$w.profraw; tail -1 out/rec_$w.log | cut -c1-110
    done; $M "rm -f $D/aim_t1.txt" ;;
  merge) podman run --rm --security-opt label=disable -v $PWD/..:/work -w /work/hotd vo-port-arm sh -c 'cd out/pgo; llvm-profdata-16 merge -sparse -o ../../port/mister.profdata *.profraw && llvm-profdata-16 show ../../port/mister.profdata | tail -4'; ls -la port/mister.profdata ;;
esac
