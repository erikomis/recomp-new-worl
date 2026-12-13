#!/bin/zsh
# GTA2 on Android (docs/android.md): the smoke test, from boot to walking, on
# the owner's tablet. One command:
#   zsh tools/android/smoke.sh
# Evidence goes to work/android/smoke-<YYYYmmdd-HHMMSS>/, judged there by
# tools/android/smoke_check.py into result.txt. Progress goes to stderr (and
# run.txt); stdout gets result.txt's last line only. Exit 0 on SMOKE PASS, 1
# on SMOKE FAIL, 2 when the smoke could not run: the device unavailable or
# locked, the tablet in use by its owner, the device lock held elsewhere, or
# the app or its game files not on the tablet.
#
# 1. Preflight, holding env.sh's device_lock for the whole run (released by
#    the exit trap). The tablet must be asleep or dozing, or show this app or
#    the launcher; another app in front of an awake tablet is its owner using
#    it: waited for up to 9 minutes, never closed. Then KEYCODE_WAKEUP and
#    wm dismiss-keyguard (KEYCODE_MENU after it, which dismisses a keyguard
#    without a PIN on this tablet); a keyguard still showing ends the smoke
#    with the locked line below, exit 2, not a game FAIL.
# 2. Start: an env file (state log, test pad, HLE_PRESENTTRACE=1), the old
#    state log deleted, launch.sh (which goes HOME first). From here on the
#    exit trap runs stop.sh, which deletes files/env.txt, files/pad.txt and
#    files/pad.tmp and needs no lock.
# 3. Frontend (<= 120 s); the intro waits for a press: pad A, then
#    frontend.png at the menu.
# 4. pad A every 5 s until in game (<= 8 presses), 3 s, game.png.
# 5. Walk: the stick up for 10 s; walk.png and dumpsys audio at 5 s; the log's
#    line counts at its start and end in walk_lines.txt.
# 6. Esc by key.sh, the quit prompt (<= 8 s), quit.png.
# 7. Pull the log, the app's pid (alive.txt), the state, logcat of the app's pid, its uid and the ini;
#    stop.sh; then env.txt and pad.txt must be gone from the tablet (else SMOKE FAIL: cleanup, exit 1); the verdict. A missed wait goes straight to 7, so a failure
#    still leaves its evidence.
set -u
setopt pipefail
zmodload zsh/datetime
source "${0:A:h}/env.sh"
TOOLS=${0:A:h}

LOCKED='SMOKE FAIL: device locked (unlock the tablet)'
IN_USE='SMOKE FAIL: tablet in use (another app in front for 9 minutes, left alone)'

D=$REPO/work/android/smoke-$(date +%Y%m%d-%H%M%S)
mkdir -p "$D" || { print -u2 "smoke: cannot make $D"; exit 2 }
say() { print -r -- "$(date +%H:%M:%S) $*" | tee -a "$D/run.txt" >&2 }
# The smoke could not run: the line is result.txt's last, and stdout's.
cannot() { print -r -- "$1" > "$D/result.txt"; say "$1"; print -r -- "$1"; exit 2 }

started=0 stopped=0 pid=
stop_app() {
    (( started && ! stopped )) || return 0
    stopped=1
    zsh "$TOOLS/stop.sh" >> "$D/run.txt" 2>&1 || say "stop.sh failed (see run.txt)"
    $ADB shell run-as $PKG rm -f files/gta2/state.jsonl </dev/null >/dev/null 2>&1
    say "files/ after the stop: $($ADB shell run-as $PKG ls files </dev/null 2>&1 | tr -s '\r\n' ' ')"
}
cleanup() { stop_app; device_unlock }

say "smoke: evidence in $D"
device_lock "android s0 smoke" || cannot "SMOKE FAIL: device busy (the device lock $GTA2_DEVICE_LOCK stayed held)"
trap cleanup EXIT
trap 'exit 130' INT TERM HUP

# --- 1. Preflight ---
state=$($ADB get-state </dev/null 2>&1 | tr -d '\r')
[[ $state == device ]] || cannot "SMOKE FAIL: device unavailable (get-state of $GTA2_ANDROID_SERIAL: ${state:-nothing})"
[[ $($ADB shell pm path $PKG </dev/null 2>&1) == *package:* ]] \
    || cannot "SMOKE FAIL: not set up ($PKG is not installed: tools/android/package_apk.sh)"
tablet_test -f files/gta2/game/gta2.exe
case $? in
0) ;;
1) cannot "SMOKE FAIL: not set up (no files/gta2/game/gta2.exe on the tablet: tools/android/push_data.sh)" ;;
*) cannot "SMOKE FAIL: device unavailable (cannot tell whether files/gta2/game/gta2.exe is on the tablet)" ;;
esac

home=$($ADB shell cmd package resolve-activity --brief -c android.intent.category.HOME -a android.intent.action.MAIN \
    </dev/null 2>/dev/null | tr -d '\r' | tail -1)
home=${home%%/*}
for (( waited = 0; ; waited += 30 )); do
    wake=$($ADB shell dumpsys power </dev/null | grep -o 'mWakefulness=[A-Za-z]*' | head -1 | cut -d= -f2)
    top=$($ADB shell dumpsys activity activities </dev/null | grep -m1 -E 'topResumedActivity|ResumedActivity' \
        | grep -oE '[A-Za-z0-9_.]+/[A-Za-z0-9_.$]+' | head -1)
    say "tablet: ${wake:-unknown}, in front: ${top:-nothing}"
    [[ -n $wake ]] || cannot "SMOKE FAIL: device unavailable (dumpsys power gave no wakefulness)"
    if [[ $wake != Awake || -z $top || ${top%%/*} == $PKG || ( -n $home && ${top%%/*} == $home ) ]]; then
        break
    fi
    (( waited < 540 )) || cannot "$IN_USE"
    (( waited == 0 )) && say "the owner is using the tablet (${top%%/*} in front): waiting, up to 9 minutes"
    sleep 30
done

$ADB shell input keyevent KEYCODE_WAKEUP </dev/null
sleep 1
keyguard() { $ADB shell dumpsys window </dev/null | grep -o 'isKeyguardShowing=[a-z]*' | head -1 | cut -d= -f2 }
kg=$(keyguard)
say "keyguard showing after the wake-up: ${kg:-unknown}"
if [[ $kg == true ]]; then
    $ADB shell wm dismiss-keyguard </dev/null
    sleep 1
    kg=$(keyguard)
    say "keyguard showing after wm dismiss-keyguard: ${kg:-unknown}"
fi
if [[ $kg == true ]]; then
    $ADB shell input keyevent KEYCODE_MENU </dev/null
    sleep 1
    kg=$(keyguard)
    say "keyguard showing after KEYCODE_MENU: ${kg:-unknown}"
fi
[[ $kg == false ]] || cannot "$LOCKED"

# --- 2. Start ---
print -l 'GTA2_STATE_LOG=@FILES@/gta2/state.jsonl' 'GTA2_PAD_FILE=@FILES@/pad.txt' 'HLE_PRESENTTRACE=1' > "$D/env.txt"
$ADB shell run-as $PKG rm -f files/gta2/state.jsonl </dev/null
started=1
out=$(zsh "$TOOLS/launch.sh" "$D/env.txt" 2>&1)
print -r -- "$out" >> "$D/run.txt"
[[ $out =~ 'launched pid ([0-9]+)' ]] && pid=$match[1]
if [[ -n $pid ]]; then say "launch: pid $pid"; else say "launch: failed (see run.txt)"; fi

check() { python3 -I "$TOOLS/smoke_check.py" "$@" }
pull_state() { $ADB exec-out run-as $PKG cat files/gta2/state.jsonl </dev/null > "$D/state.jsonl" 2>/dev/null || true }
# wait_state SECS frontend|game|quit: the state log, pulled every 2 s, until an entry matches.
wait_state() {
    local i
    for (( i = 0; i <= $1; i += 2 )); do
        pull_state
        check state "$D/state.jsonl" $2 && { say "state: $2 after ~${i} s"; return 0 }
        sleep 2
    done
    say "state: no $2 in $1 s"
    return 1
}
pad() { zsh "$TOOLS/pad.sh" "$@" 2>&1 | tee -a "$D/run.txt" >&2 }
key() { zsh "$TOOLS/key.sh" "$@" 2>&1 | tee -a "$D/run.txt" >&2 }
shot() { zsh "$TOOLS/shot.sh" "$D/$1" 2>&1 | tee -a "$D/run.txt" >&2 }
# sleep_until T0 SECS: sleeps until SECS after $EPOCHREALTIME T0 (not at all when that is past).
sleep_until() { local left=$(( $2 - (EPOCHREALTIME - $1) )); (( left > 0 )) && sleep $left; return 0 }
log_lines() { $ADB shell run-as $PKG wc -l files/log/gta2-last.log </dev/null | tr -d '\r' | awk '{print $1}' }

play() {
    [[ -n $pid ]] || return 1
    # --- 3. Frontend; the intro has no picture and waits for a press ---
    wait_state 120 frontend || return 1
    pad a 250 || return 1
    sleep 5
    shot frontend.png || return 1
    # --- 4. Into the game ---
    local presses=0
    while ! check state "$D/state.jsonl" game; do
        (( presses < 8 )) || { say "state: no game after 8 presses of A"; return 1 }
        pad a 250 || return 1
        (( ++presses ))
        sleep 5
        pull_state
    done
    say "state: game after $presses presses of A"
    sleep 3
    shot game.png || return 1
    # --- 5. Walk ---
    local first t0 states_first
    first=$(log_lines)
    pull_state
    states_first=$(check count "$D/state.jsonl")
    [[ $first == <-> ]] || { say "the log's line count: '$first'"; return 1 }
    t0=$EPOCHREALTIME
    pad up 10000 || return 1
    sleep_until $t0 5
    shot walk.png
    $ADB shell dumpsys audio </dev/null > "$D/audio.txt" 2>&1
    sleep_until $t0 10.5
    print -r -- "$first $(log_lines)" > "$D/walk_lines.txt"
    pull_state
    print -r -- "$states_first $(check count "$D/state.jsonl")" > "$D/walk_states.txt"
    say "walk: log lines $(<"$D/walk_lines.txt")"
    # --- 6. Keyboard ---
    key esc || return 1
    local i
    for (( i = 1; i <= 8; i++ )); do
        sleep 1
        pull_state
        check state "$D/state.jsonl" quit && break
    done
    (( i <= 8 )) && say "state: quit after ~$i s" || say "state: no quit in 8 s"
    shot quit.png
}
play || say "a step missed: straight to the pull and the verdict"

# --- 7. Pull and judge ---
pull_state
# Still alive before our own stop: the pid from launch against pidof now.
print -r -- "${pid} $($ADB shell pidof $PKG </dev/null 2>/dev/null | tr -d '\r' | awk '{print $1}')" > "$D/alive.txt"
zsh "$TOOLS/log.sh" > "$D/gta2.log" 2>>"$D/run.txt" || say "log.sh failed"
[[ -n $pid ]] && $ADB logcat -d --pid=$pid </dev/null > "$D/logcat.txt" 2>>"$D/run.txt"
$ADB shell cmd package list packages -U $PKG </dev/null | tr -d '\r' > "$D/uid.txt"
$ADB exec-out run-as $PKG cat files/gta2/gta2-android.ini </dev/null > "$D/ini.txt" 2>>"$D/run.txt"
stop_app
check verdict "$D" > "$D/result.txt"
rc=$?
# The cleanup must have worked: a test variable left on the tablet reaches the owner's next launch.
if ! test_vars_gone 2>>"$D/run.txt"; then
    print -r -- "check cleanup: FAIL (files/env.txt or files/pad.txt may still be on the tablet: run tools/android/stop.sh)" >> "$D/result.txt"
    print -r -- "SMOKE FAIL: cleanup (test files may remain on the tablet)" >> "$D/result.txt"
    rc=1
fi
if (( rc > 1 )); then
    print -r -- "SMOKE FAIL: smoke_check.py verdict ended with exit $rc" >> "$D/result.txt"
    rc=1
fi
cat "$D/result.txt" >> "$D/run.txt"
grep -v '^SMOKE ' "$D/result.txt" >&2
tail -1 "$D/result.txt"
exit $rc
