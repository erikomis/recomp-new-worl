#!/bin/zsh
# GTA2 on Android (docs/android.md): the stage-1 device tests, one mode a run.
#   zsh tools/android/stage1.sh MODE
# Evidence goes to work/android/<MODE>-<YYYYmmdd-HHMMSS>/, judged there by
# tools/android/smoke_check.py into result.txt. Progress goes to stderr (and
# run.txt); stdout gets result.txt's last line only. Exit 0 on PASS, 1 on
# FAIL, 2 when the run could not happen (the smoke's exit-2 cases: the device
# unavailable or locked, the tablet in use, the device lock held elsewhere, the
# app or its game files not on the tablet). The preflight, the lock and the
# cleanup are session.sh's, as smoke.sh's.
#
# movie: the intro plays with picture and sound and ends by itself. The env
#   holds only GTA2_STATE_LOG; there is no pad file and no key or touch input
#   at any point. Launch, wait for the intro (frontend page 8, <= 60 s), then
#   from there: +20 s movie-20.png and dumpsys audio (audio-intro.txt), +60 s
#   movie-60.png; the menu (page 0, <= 150 s), then +5 s menu.png and
#   audio-menu.txt; pull; "check movie" judges.
#
# f10: the F10 menu at the tablet's density, and Back as Esc. The env holds the
#   state log and the pad file. Launch, the frontend (<= 120 s), Enter (it skips
#   the intro), the menu page (page 0, <= 30 s), 3 s, menu0.png. F10, 2 s,
#   f10.png. Back, 2 s, closed.png (the menu closed, the frontend still there).
#   Pad A every 5 s until the game (<= 8 presses), 3 s, Back, the quit prompt
#   (<= 8 s), quit.png; pull; "check f10" judges.
set -u
setopt pipefail
source "${0:A:h}/env.sh"
source "${0:A:h}/session.sh"

case ${1:-} in
movie|f10) ;;
*) print -u2 "usage: stage1.sh movie|f10"; exit 2 ;;
esac
mode=$1
(( $# == 1 )) || { print -u2 "usage: stage1.sh movie|f10"; exit 2 }

movie() {
    [[ -n $pid ]] || return 1
    local t0
    wait_state page=8 60 || return 1
    t0=$EPOCHREALTIME
    sleep_until $t0 20
    shot movie-20.png
    $ADB shell dumpsys audio </dev/null > "$D/audio-intro.txt" 2>&1
    sleep_until $t0 60
    shot movie-60.png
    wait_state page=0 150 || return 1
    sleep 5
    shot menu.png
    $ADB shell dumpsys audio </dev/null > "$D/audio-menu.txt" 2>&1
}

f10() {
    [[ -n $pid ]] || return 1
    local presses=0
    wait_state frontend 120 || return 1
    key enter || return 1
    wait_state page=0 30 || return 1
    sleep 3
    shot menu0.png || return 1
    key f10 || return 1
    sleep 2
    shot f10.png || return 1
    key back || return 1
    sleep 2
    shot closed.png || return 1
    while ! check state "$D/state.jsonl" game; do
        (( presses < 8 )) || { say "state: no game after 8 presses of A"; return 1 }
        pad a 250 || return 1
        (( ++presses ))
        sleep 5
        pull_state
    done
    say "state: game after $presses presses of A"
    sleep 3
    key back || return 1
    wait_state quit 8 || return 1
    shot quit.png || return 1
}

session_open ${(U)mode} $mode
if [[ $mode == f10 ]]; then
    print -l 'GTA2_STATE_LOG=@FILES@/gta2/state.jsonl' 'GTA2_PAD_FILE=@FILES@/pad.txt' > "$D/env.txt"
else
    print -l 'GTA2_STATE_LOG=@FILES@/gta2/state.jsonl' > "$D/env.txt"
fi
session_launch "$D/env.txt"
$mode || say "a step missed: straight to the pull and the verdict"
session_pull
session_finish $mode
