#!/bin/zsh
# GTA2 on Android (docs/android.md): a fresh start of the app on the tablet.
#   zsh tools/android/launch.sh [ENVFILE]
# Wakes the screen, force-stops the app, pushes ENVFILE as files/env.txt (or,
# without one, deletes files/env.txt, so no test variable lingers), starts
# io.github.gta2recomp/.GTA2Activity and prints "launched pid <n>".
# tools/android/stop.sh ends a test run.
set -eu
setopt pipefail
source "${0:A:h}/env.sh"

envfile=${1:-}
[[ -z $envfile || -f $envfile ]] || { print -u2 "launch: no file $envfile"; exit 1 }

$ADB shell input keyevent KEYCODE_WAKEUP
$ADB shell am force-stop $PKG
if [[ -n $envfile ]]; then
    $ADB exec-in run-as $PKG sh -c 'cat > files/env.txt' < "$envfile"
else
    $ADB shell run-as $PKG rm -f files/env.txt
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
