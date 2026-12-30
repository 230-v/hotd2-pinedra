#!/bin/sh
# bench.sh: every workload with each program, million instructions a second:
#   interpreted | translated as it was on 2026-12-12 (a9bench2.base) | with the cheap exact improvements (a9bench2) |
#   the same with a function's registers in locals (a9bench2.locals)
# then the checks: each program's translated run against its interpreted one, strict (the same registers, RAM and store
# queue words). In a folder with the programs, entry_ram.bin and the recorded calls (gunzip rec_*.bin.gz).
cd "$(dirname "$0")" || exit 1
rate() { "$@" 2>&1 | sed -n 's/.*: \([0-9.]*\) million instructions a second$/\1/p' | tail -1; }
./a9bench2 -t off 1000 . 2>&1 | grep "one FTRV"
echo "workload: interpreted, translated as it was, improved, improved with locals (million instructions a second)"
w="the program from its entry, 100 M"
echo "$w: $(rate ./a9bench2.base -q -t off 100000000 .) $(rate ./a9bench2.base -q -t on 100000000 .) $(rate ./a9bench2 -q -t on 100000000 .) $(rate ./a9bench2.locals -q -t on 100000000 .)"
for w in 0c072aa0:20000 0c0750a0:20000 0c072562:20000 0c0752c0:5000 0c075760:20000 0c036806:300; do
  f=rec_${w%%:*}.bin; r=${w#*:}
  [ -f "$f" ] || { echo "$f is not here (gunzip $f.gz)"; continue; }
  echo "$f x $r: $(rate ./a9bench2.base -q -t off -k $f -r $r) $(rate ./a9bench2.base -q -t on -k $f -r $r) $(rate ./a9bench2 -q -t on -k $f -r $r) $(rate ./a9bench2.locals -q -t on -k $f -r $r)"
done
echo "checks (strict: translated against interpreted):"
for p in ./a9bench2 ./a9bench2.locals; do
  echo "$p, the program, 50 M: $($p -q -s 50000000 . 2>&1 | sed -n 's/.*strict: //p')"
  for f in rec_*.bin; do [ -f "$f" ] && echo "$p, $f x 200: $($p -q -s -k $f -r 200 2>&1 | sed -n 's/.*strict: //p')"; done
done
