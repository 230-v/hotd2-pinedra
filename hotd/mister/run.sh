#!/bin/sh
# run.sh [args]: The House of the Dead 2 (Dreamcast) on the Pinedra SPEC VR2 core. Loads the core, sets the ARM's clock, runs the game, puts the clock
# back and returns to the menu. Log: log.txt here
# The clock: 1000 MHz, or cpu_mhz=800|1000|1200 in Pinedra Collection's file for this game (pinedra/settings/hotd2.cfg), else a
# clock.txt here with the number in it. VON_MHZ=1200 for a test. (Collection's clock for all games, all.cfg, is not followed yet)
cd "$(dirname "$0")" || exit 1
D=$PWD
pidof hotd2.mister > /dev/null && { echo "run.sh: already running"; exit 1; }
clock() {
    python3 - "$1" 2> /dev/null << 'PY'
import ctypes, sys
try:
    lib = ctypes.CDLL("/media/fat/pinedra/lib/libGL.so.1")
    was = lib.pnd_gl_cpu_mhz()
    want = int(sys.argv[1]) if sys.argv[1].isdigit() else 0
    if want in (800, 1000, 1200) and want != was:
        lib.pnd_gl_cpu_set(want)
    print(was)
except Exception:
    pass
PY
}
# MiSTer's main program makes its command pipe anew whenever it loads a core: a line written at that moment waits on the old
# pipe for ever, so each has 3 seconds
core() { timeout 3 sh -c "echo 'load_core $1' > /dev/MiSTer_cmd"; }
# save states of other games still in memory (/tmp): with little of it left, those that are on the card as well go. One that is in memory alone stays
low() { [ "$(sed -n 's/^MemAvailable: *\([0-9]*\).*/\1/p' /proc/meminfo)" -lt 307200 ]; }
for s in /tmp/*_state[1-4].st; do
    [ -f "$s" ] && low || break
    case $s in /tmp/hotd_*) continue ;; esac
    b=${s##*_}
    n=${b#state}; for c in /media/fat/games/*/save*/$b /media/fat/savestates/*/*_${n%.st}.ss; do [ -f "$c" ] && [ ! "$s" -nt "$c" ] && cmp -s "$s" "$c" && { rm -f "$s"; echo "run.sh: $s leaves the memory, it is on the card"; break; }; done
done
up=
for try in 1 2 3; do
    devmem 0x31000010 32 0
    core "$D/House of the Dead 2.mgl"
    for i in 1 2 3 4 5 6 7 8 9 10 11 12; do
        sleep 1
        [ $(( $(devmem 0x31000010 32) )) = $(( 0x32525650 )) ] && { up=1; break 2; }
    done
done
[ "$up" ] || { echo "run.sh: the SPEC VR2 core did not start"; core /media/fat/menu.rbf; exit 7; }
sleep 1
mhz=${VON_MHZ:-$(sed -n 's/^cpu_mhz=\([0-9]*\).*/\1/p' /media/fat/pinedra/settings/hotd2.cfg 2> /dev/null | tail -n 1)}
[ "$mhz" ] || mhz=$(cat clock.txt 2> /dev/null | tr -cd 0-9)
case $mhz in 800|1000|1200) ;; *) mhz=1000 ;; esac
was=$(clock $mhz)
echo "run.sh: core up; ARM $was -> $(clock 0) MHz"
# Linux keeps 50 ms of every second of a core for ordinary programs, in one piece: where the sound and the drawing's helper leave their core no pause, both stood
# still that long and the picture with them (another game, 2026-12-30). The same share in small pieces while the game runs: 2.5 ms in every 50. Only with PND_FAIR=1: four races did not show that it helps
F=/sys/kernel/debug/sched/fair_server
share() {   # RUNTIME PERIOD, in ns, on both cores
    for c in 0 1; do
        if [ "$1" -lt "$(cat $F/cpu$c/runtime)" ]; then echo "$1" > $F/cpu$c/runtime; echo "$2" > $F/cpu$c/period
        else echo "$2" > $F/cpu$c/period; echo "$1" > $F/cpu$c/runtime; fi
    done 2> /dev/null
}
had=
if [ "${PND_FAIR:-0}" != 0 ]; then
    [ -d /sys/kernel/debug/sched ] || mount -t debugfs none /sys/kernel/debug 2> /dev/null
    [ -f $F/cpu0/period ] && had="$(cat $F/cpu0/runtime) $(cat $F/cpu0/period)" && share 2500000 50000000
fi
back() { [ -z "$was" ] || clock "$was" > /dev/null; was=; [ -z "$had" ] || share $had; had=; }
# another clock chosen in the OSD while the game runs (aim.c writes it down): set at once. Should this script itself be killed outright, the clock goes back all the same once the game is gone
rm -f /tmp/pnd_clock /tmp/hotd2_clock
if [ "$was$had" ]; then
    me=$$ now=$was then=$had
    ( trap '' HUP INT TERM; while kill -0 $me 2> /dev/null; do sleep 1; [ -f /tmp/pnd_clock ] && { n=$(cat /tmp/pnd_clock); rm -f /tmp/pnd_clock; clock "$n" > /dev/null; echo "run.sh: ARM $(clock 0) MHz, by the OSD" >> /tmp/hotd2_clock; }; done
      while pidof hotd2.mister > /dev/null; do sleep 2; done; [ -z "$now" ] || clock "$now" > /dev/null; [ -z "$then" ] || share $then ) > /dev/null 2>&1 < /dev/null &
fi
trap 'kill $pid 2> /dev/null' TERM HUP INT
# whole frames: half frames (fields), the default on an interlaced analog output, flicker while the game is below 60
export PND_SLOW=1 PND_FFST_SPIN="${PND_FFST_SPIN:-40}" PND_SWAP_CORES="${PND_SWAP_CORES:-1}" PND_HOLD="${PND_HOLD:-0}" PND_VR2=1 PND_WAIT_NAP=100 PND_TICK_US="${PND_TICK_US:-4000}" PND_TICK_IDLE_US="${PND_TICK_IDLE_US:-8000}" PND_GAME_RT=4 PND_VR2_FIELD="${PND_VR2_FIELD:-0}"
# the graphics, optimised or original: Pinedra Collection's file for this game, should it have one; else settings.cfg here (von_mips.c)
front() { sed -n "s/^$1=\([a-z]*\).*/\1/p" /media/fat/pinedra/settings/hotd2.cfg 2> /dev/null | tail -n 1; }
export VON_GRAPHICS="${VON_GRAPHICS-$(front graphics)}"
# the game's lines in MiSTer's OSD (osd.txt: crosshairs, what aims, calibration), put there by Pinedra Collection's tool as it does for its own games
# (pinedrad.sh osd_lines, osd_rest); started by Collection itself they are there already. Without the tool: save/aim.cfg alone (aim.c)
if [ -z "$PND_OSD_MAP" ] && [ -f osd.txt ] && [ -f /media/fat/pinedra/pinedra_osd.py ]; then
    lo=$(devmem 0x31000058 32 2> /dev/null); hi=$(devmem 0x3100005C 32 2> /dev/null)
    printf '%s\n' 'P1,Video;' 'P1-,Set in Pinedra Collection;' 'P1-,(Settings: Display);' '-;' 'J,A,B,X,Y,L,R,Select,Start,L2,R2,L3,R3;' 'jn,A,B,X,Y,L,R,Select,Start;' \
        "V,v$(( ${hi:-0} & 0xFFFF )).$(( ${lo:-0} >> 16 & 0xFFFF )).$(( ${lo:-0} & 0xFFFF ));" > /tmp/hotd2_osd_rest
    python3 osd_put.py osd.txt /tmp/hotd2_osd_rest > /tmp/hotd2_osd 2> /tmp/hotd2_osd_err || : > /tmp/hotd2_osd
    while IFS= read -r l; do case $l in PND_OSD_*=*) export "$l" ;; esac; done < /tmp/hotd2_osd
    echo "run.sh: OSD lines: ${PND_OSD_MAP:-none} $(cat /tmp/hotd2_osd_err)"
fi
# "CPU Clock" in the OSD, when it is not at its first choice, goes before the files
[ "$VON_MHZ" ] || case $PND_OSD_CLOCK in 1) clock 800 > /dev/null ;; 2) clock 1200 > /dev/null ;; esac
# the disc's .gdi and its tracks in disc/ here; the memory card is save/vmu.bin
# save states on the card: where MiSTer's own cores have theirs, /media/fat/savestates/House of the Dead 2, or that folder on a drive or the network should it be there (MiSTer's order for its games folders). Not with SAVE=DIR (tests)
if [ -z "$STATE_FILES" ] && [ -z "$SAVE" ]; then
    d=/media/fat/savestates/House\ of\ the\ Dead\ 2
    for r in /media/usb0 /media/usb1 /media/usb2 /media/usb3 /media/usb4 /media/usb5 /media/network /media/fat/cifs; do [ -d "$r/savestates/House of the Dead 2" ] && { d="$r/savestates/House of the Dead 2"; break; }; done
    mkdir -p "$d" && export STATE_FILES="$d/House of the Dead 2"
fi
# the memory card (VMU): where MiSTer's cores have their saves, saves/Dreamcast, or that folder on a drive or the network should it be there. The card of an older version is copied there once, and stays where it was
if [ -z "$SAVE" ] && [ -z "$VMU_FILE" ]; then
    d=/media/fat/saves/Dreamcast
    for r in /media/usb0 /media/usb1 /media/usb2 /media/usb3 /media/usb4 /media/usb5 /media/network /media/fat/cifs; do [ -d "$r/saves/Dreamcast" ] && { d="$r/saves/Dreamcast"; break; }; done
    mkdir -p "$d" && export VMU_FILE="$d/House of the Dead 2" VMU_SHARED="$d/Shared VMU"
    [ -f save/vmu.bin ] && [ ! -f "$VMU_FILE.bin" ] && cp save/vmu.bin "$VMU_FILE.bin.new" && mv "$VMU_FILE.bin.new" "$VMU_FILE.bin"
fi
export VMU_PICK="${VMU_PICK:-/media/fat/config/House of the Dead 2.s0}"
export PND_LOADING="The House of the Dead 2"
SAVE=${SAVE:-save}; mkdir -p "$SAVE"           # (another folder for tests: SAVE=DIR)
while :; do
    ./hotd2.mister --data disc --vmu "$SAVE" --headless "$@" > log.txt 2>&1 &
    pid=$!
    wait $pid; s=$?
    kill -0 $pid 2> /dev/null && { wait $pid; s=$?; }
    case $s in                         # "Reset game" and "Load state" in the OSD (aim.c, state.c): once more
        9) unset STATE_LOAD STATE_REFUSED; echo "run.sh: reset" ;;
        10) unset STATE_REFUSED; export STATE_LOAD="$(cat /tmp/hotd_load)"; echo "run.sh: restore state: $STATE_LOAD" ;;
        2) [ "$STATE_LOAD" ] || break; unset STATE_LOAD; export STATE_REFUSED=1; echo "run.sh: the state could not be loaded: from the beginning" ;;     # (state.c)
        *) break ;;
    esac
done
back
echo "run.sh: the game ended with $s; ARM $(clock 0) MHz"
# back to the menu; 3: another core was loaded already. For some 30 seconds after a core's start MiSTer's main program may still sleep, and then
# the line is lost: again until the menu is there and stays; not if the player has picked another core meanwhile
if [ "$s" != 3 ]; then
    for try in 1 2 3 4 5 6 7 8; do
        core /media/fat/menu.rbf; sleep 5
        case $(cat /tmp/CORENAME 2> /dev/null) in
            MENU) [ "$(tr '\0' ' ' < /proc/$(pidof MiSTer | cut -d' ' -f1)/cmdline 2> /dev/null | grep -c "SPEC VR2")" = 0 ] && break ;;
            "House of the Dead 2") ;;
            *) break ;;
        esac
    done
fi
exit $s
