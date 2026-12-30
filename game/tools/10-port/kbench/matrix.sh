#!/bin/sh
# tools/10-port/kbench/matrix.sh PROGRAM [RUNNER] -- RECORDED CALLS...: kbench over the ways a routine can go: each
# recorded call as it is, with every power of FUN_0c072aa0's highlight table (r8 0, 4 ... 40), with the tests of its
# input failing now and then (the ways back), with the core's place nearly full (vertices dropped), without the way
# straight to the core, with sa_numeric's FTRV and FIPR. RUNNER: a prefix such as qemu-arm-static. Prints one line a
# case: how many calls were the same, and every line that was not.
P=$1; shift; RUN=""
[ "$1" != "--" ] && { RUN=$1; shift; }
[ "$1" = "--" ] && shift
R=${REPLAYS:-200}
total=0; bad=0
run() {   # $1 the case's name, then the environment and kbench's options
  name=$1; shift
  out=$(env "$@" 2>&1)
  n=$(echo "$out" | grep -c " x [0-9]*: ")
  s=$(echo "$out" | grep -c "the same (")
  total=$((total + n)); bad=$((bad + n - s))
  echo "$name: $s of $n the same"
  [ "$s" = "$n" ] || echo "$out" | grep -v "the same (" | head -8
}
run "as recorded" $RUN $P -r $R "$@"
for r8 in 0 4 8 12 16 20 24 28 32 36 40; do run "r8=$r8" $RUN $P -r $R -R r8=$(printf %x $r8) "$@"; done
for f in 3 17 60; do run "the tests fail one in $f" PND_NATIVE_KERNEL_FAIL=$f $RUN $P -r $R "$@"; done
run "the place full after 50 vertices" KBENCH_ROOM=50 $RUN $P -r $R "$@"
run "the place full after 3000" KBENCH_ROOM=3000 $RUN $P -r $R "$@"
run "through the store queue's flush" KBENCH_DIRECT=0 $RUN $P -r $R "$@"
run "the queues into system RAM" KBENCH_QACR=ram $RUN $P -r $R "$@"
run "the queues into system RAM, fail one in 11" KBENCH_QACR=ram PND_NATIVE_KERNEL_FAIL=11 $RUN $P -r $R "$@"
run "the TADUMP copy, interrupts at every safe point" KBENCH_RAW=1 KBENCH_IRQ=1 $RUN $P -r $R "$@"
run "interrupts at every safe point, r8=20, fail one in 25" KBENCH_IRQ=1 PND_NATIVE_KERNEL_FAIL=25 $RUN $P -r $R -R r8=14 "$@"
run "sa_numeric" PND_FAST_MATH=0 $RUN $P -r $R "$@"
run "sa_numeric, r8=40, fail one in 9" PND_FAST_MATH=0 PND_NATIVE_KERNEL_FAIL=9 $RUN $P -r $R -R r8=28 "$@"
echo "matrix: $((total - bad)) of $total the same"
