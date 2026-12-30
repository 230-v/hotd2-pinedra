#!/bin/sh
# profile.sh: what the game's code does in fights, for the MiSTer's compiler: a recording build on the PC (build/native/von.gen), fights
# played by the masher, port/fights.profdata (functions' names and counts, nothing of the ROM's). build_arm.sh uses it when it is there
cd "$(dirname "$0")/.."; mkdir -p out/prof; rm -f out/prof/*.profraw
B="podman run --rm --security-opt label=disable -v $PWD:/work -w /work"
$B -e PORT_TR=1 -e PORT_TR_GEN=1 -e PORT_EXE=von.gen vo-port-pgo python3 tools/10-port/native_build.py | tail -1
one() { K="900:C,960:C,1000:C"; t=1140; for c in $4; do K="$K,$t:${c}x6"; t=$((t+55)); done; f=$((t+60)); K="$K,$f:Ax8"
  timeout 400 ./run.sh -e BIN=build/native/von.gen -e LLVM_PROFILE_FILE=out/prof/$1.profraw -e PND_NO_TA=1 -e VO_PLAY=$((t+200)) -e VON_POKE=$f:$((f+300)):8C1A9708:4:$2,$f:$((f+300)):8C1A9738:4:$3 --data data --headless --fast --seconds ${SECS:-60} --keys "$K" > out/prof/$1.log 2>&1; }
n=0; while read name st en way; do one $name $st $en "$way" & n=$((n+1)); [ $((n % 4)) = 0 ] && wait; done << 'X'
temjin 7 7
bradtos a 11
bradtos2 a 11 D R
apharmd_b 0 0 R
grys_vok 1 1 U
apharmd_s 4 2 U R
stein_vok 5 3 U U
specineff 6 5 U U R
raiden 8 6 U U U
1080sp 9 8 D
apharmd_c c 9 D R
bal_bados d a D D
cypher e c D D R
angelan f d D D D
fei_yen 11 e D D D R
dordray 12 f D D D D R
temjin2 13 10
cypher2 14 12 D D R
raiden2 c 4 U U U
fei_yen2 7 b D D D R
X
wait; for l in out/prof/*.log; do echo "$(basename $l) $(grep -oE '[0-9]+ frames' $l | tail -1)"; done; ls -la out/prof/*.profraw | awk '{print $5,$9}'
$B vo-port-pgo sh -c 'llvm-profdata-16 merge -sparse -o port/fights.profdata out/prof/*.profraw && llvm-profdata-16 show port/fights.profdata | tail -5'; ls -la port/fights.profdata
