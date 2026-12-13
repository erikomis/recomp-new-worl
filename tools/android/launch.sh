#!/bin/zsh
# GTA2 on Android (docs/android.md): a fresh start of the app on the tablet.
#   zsh tools/android/launch.sh [ENVFILE]
# Wakes the screen and goes HOME (never force-stopping another app), force-
# stops this app, then pushes ENVFILE as files/env.txt and checks it arrived;
# without ENVFILE it deletes files/env.txt and files/args.txt, so no test
# variable or argument lingers. Starts io.github.gta2recomp/.GTA2Activity and
# prints "launched pid <n>". tools/android/stop.sh ends a test run.
# Runs only inside a device sequence that holds env.sh's device_lock (and has
# passed smoke.sh's "who is in front" preflight): without the lock it exits 2
# before touching the tablet, as key.sh, shot.sh and pad.sh do.
set -eu
setopt pipefail
source "${0:A:h}/env.sh"

envfile=${1:-}
[[ -z $envfile || -f $envfile ]] || { print -u2 "launch: no file $envfile"; exit 1 }

device_lock_held || exit 2
$ADB shell input keyevent KEYCODE_WAKEUP </dev/null
$ADB shell input keyevent KEYCODE_HOME </dev/null
$ADB shell am force-stop $PKG </dev/null
if [[ -n $envfile ]]; then
    # files/ exists only once the app has run: made here. exec-in gives back no exit code, and it can
    # return before cat on the tablet has written the file (which then ends with EIO): the copy is read
    # back until it matches, for up to 5 s.
    $ADB exec-in run-as $PKG sh -c 'mkdir -p files && cat > files/env.txt' < "$envfile"
    same=0
    for i in {1..20}; do
        if $ADB exec-out run-as $PKG cat files/env.txt 2>/dev/null | cmp -s - "$envfile"; then same=1; break; fi
        sleep 0.25
    done
    (( same )) || { print -u2 "launch: files/env.txt on the tablet is not $envfile"; exit 1 }
else
    $ADB shell run-as $PKG rm -f files/env.txt files/args.txt
fi
# The pid from ActivityManager's "Start proc <pid>:io.github.gta2recomp/..." line, logged from this start on:
# the process can end before a pidof sees it (no game data: it lives a fraction of a second).
since=$($ADB shell date "'+%m-%d %H:%M:%S.000'" | tr -d '\r')
out=$($ADB shell am start -n $PKG/.GTA2Activity 2>&1)
print -r -- "$out"
[[ $out != *Error* ]] || { print -u2 "launch: am start failed"; exit 1 }
for i in {1..20}; do
    line=$($ADB logcat -d -T "$since" -s ActivityManager:I | grep -E "Start proc [0-9]+:$PKG/" | tail -1 || true)
    if [[ $line =~ "Start proc ([0-9]+):" ]]; then
        print "launched pid $match[1]"
        exit 0
    fi
    sleep 0.5
done
print -u2 "launch: no process of $PKG started in 10 s"
exit 1
