#!/bin/zsh
# GTA2 on Android (docs/android.md): ends a test run. Force-stops the app,
# then deletes files/env.txt, files/pad.txt and files/args.txt (the deletes
# run even if the force-stop fails), so no test variable, test pad or test
# argument survives into the owner's next launch from the launcher.
#   zsh tools/android/stop.sh
set -u
source "${0:A:h}/env.sh"

$ADB shell am force-stop $PKG || print -u2 "stop: force-stop of $PKG failed"
if $ADB shell run-as $PKG rm -f files/env.txt files/pad.txt files/args.txt; then
    print "stopped $PKG; files/env.txt, files/pad.txt and files/args.txt removed"
else
    print -u2 "stop: files/env.txt, files/pad.txt or files/args.txt not removed"
    exit 1
fi
