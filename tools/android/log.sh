#!/bin/zsh
# GTA2 on Android (docs/android.md): the game's log.
#   zsh tools/android/log.sh      prints files/log/gta2-last.log (the last or the running launch)
#   zsh tools/android/log.sh -f   follows the log live on logcat (tag GTA2)
set -eu
source "${0:A:h}/env.sh"

if [[ ${1:-} == -f ]]; then
    exec $ADB logcat -s GTA2
fi
$ADB exec-out run-as $PKG cat files/log/gta2-last.log
