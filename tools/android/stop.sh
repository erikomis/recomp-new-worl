#!/bin/zsh
# GTA2 on Android (docs/android.md): ends a test run. Force-stops the app,
# then deletes files/env.txt and files/pad.txt, so no test variable or test
# pad survives into the owner's next launch from the launcher.
#   zsh tools/android/stop.sh
set -eu
source "${0:A:h}/env.sh"

$ADB shell am force-stop $PKG
$ADB shell run-as $PKG rm -f files/env.txt files/pad.txt
print "stopped $PKG; files/env.txt and files/pad.txt removed"
