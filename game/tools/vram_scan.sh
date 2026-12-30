#!/bin/sh
# vram_scan.sh: on the PC, the texture memory that 18 fights, machine select and the demo ever use (every 6th frame): what von_mips.c may take
cd "$(dirname "$0")/.."; mkdir -p out/scan; rm -f out/scan/*
podman run --rm --security-opt label=disable -v $PWD:/work -w /work -e PORT_TR=1 -e PORT_TR_GEN=1 -e PORT_EXE=von.gen vo-port-pgo python3 tools/10-port/native_build.py | tail -1
one() { K="900:C,960:C,1000:C"; t=1140; for c in $4; do K="$K,$t:${c}x6"; t=$((t+55)); done; f=$((t+60)); K="$K,$f:Ax8"
  timeout 300 ./run.sh -e BIN=build/native/von.gen -e LLVM_PROFILE_FILE=/dev/null -e PND_VRAM_SCAN=6 -e VO_PLAY=$((t+200)) -e VON_POKE=$f:$((f+300)):8C1A9708:4:$2,$f:$((f+300)):8C1A9738:4:$3 --data data --headless --fast --seconds 75 --keys "$K" > out/scan/$1.log 2>&1; }
timeout 300 ./run.sh -e BIN=build/native/von.gen -e LLVM_PROFILE_FILE=/dev/null -e PND_VRAM_SCAN=6 --data data --headless --fast --seconds 150 > out/scan/attract.log 2>&1 &
n=1; while read name st en way; do one $name $st $en "$way" & n=$((n+1)); [ $((n % 4)) = 0 ] && wait; done << 'E'
temjin 7 7
bradtos a 11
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
cypher2 14 12 D D R
raiden2 c 4 U U U
fei_yen2 7 b D D D R
E
wait
python3 - <<'E'
import glob,os
tot=[False]*512; free={}
for f in sorted(glob.glob('out/scan/*.log')):
    L=[l.split() for l in open(f,errors='replace') if l.startswith('vram_scan')]
    if not L: print(os.path.basename(f),'no scan:',open(f,errors='replace').read()[-150:].replace('\n',' | ')); continue
    m=L[-1][2]; tot=[a or c=='#' for a,c in zip(tot,m)]
    print('%-16s frames %6d  used in 590000-8BFFFF: %s  in DC0000-FFFFFF: %s'%(os.path.basename(f),int(L[-1][1]),m[0x590000>>15:0x8C0000>>15].count('#'),m[0xDC0000>>15:].count('#')))
s=None; print('never held anything:')
for i in range(513):
    if i<512 and not tot[i]: s=i if s is None else s
    elif s is not None:
        if i-s>=4: print('  %06X-%06X  %d KB'%(s<<15,i<<15,(i-s)*32))
        s=None
E
