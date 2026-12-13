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
set -u
setopt pipefail
source "${0:A:h}/env.sh"
source "${0:A:h}/session.sh"

case ${1:-} in
movie) ;;
*) print -u2 "usage: stage1.sh movie"; exit 2 ;;
esac
mode=$1
(( $# == 1 )) || { print -u2 "usage: stage1.sh movie"; exit 2 }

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

session_open ${(U)mode} $mode
print -l 'GTA2_STATE_LOG=@FILES@/gta2/state.jsonl' > "$D/env.txt"
session_launch "$D/env.txt"
$mode || say "a step missed: straight to the pull and the verdict"
session_pull
session_finish $mode
