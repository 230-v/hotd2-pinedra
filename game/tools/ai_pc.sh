#!/bin/sh
# ai_pc.sh NAME [PARAMS [STAGE:ENEMY [SECS]]]: the seeing player (von_ai.c) on the PC as Temjin: out/ai/NAME.log
cd "$(dirname "$0")/.."; P=; [ -n "$3" ] && P="-e VON_POKE=1200:1500:8C1A9708:4:${3%%:*},1200:1500:8C1A9738:4:${3#*:}"
timeout $((${4:-120} + 40)) ./run.sh -e BIN=build/native/von.tr -e PND_SLOW=1 -e VON_AI=1220 ${LOG:+-e VON_AI_LOG=1} ${2:+-e VON_AI_P=$2} $P ${FAST:+-e PND_NO_TA=1} ${ROUNDS:+-e VON_AI_ROUNDS=$ROUNDS} --data data ${FAST:+--headless --fast} --seconds ${4:-120} --keys "900:C,960:C,1000:C,1040:C,1140:Ax8" ${SHOTS:+--screenshot-every $SHOTS out/ai/$1_} > out/ai/$1.log 2>&1
echo "$1: $(grep '^ai:' out/ai/$1.log)"
