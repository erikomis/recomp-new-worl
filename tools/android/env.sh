# GTA2 on Android (docs/android.md): the paths and names every script in
# tools/android sources. Each value can be set in the environment first.
# Every device call goes through $ADB (an array), pinned to the owner's tablet, so a
# second device (an emulator, a phone) is never touched; host_tests.sh's
# lint keeps it so.
REPO=${${(%):-%x}:A:h:h:h}
export REPO

export ANDROID_HOME=${ANDROID_HOME:-/Users/Shared/r1android/toolchains/sdk}
export ANDROID_NDK=${ANDROID_NDK:-$ANDROID_HOME/ndk/30.0.16248370}
export BT=${BT:-$ANDROID_HOME/build-tools/35.0.1}
export NDK_BIN=${NDK_BIN:-$ANDROID_NDK/toolchains/llvm/prebuilt/darwin-x86_64/bin}

export GTA2_ANDROID_SRC=${GTA2_ANDROID_SRC:-$HOME/Android/src}
export GTA2_ANDROID_SERIAL=${GTA2_ANDROID_SERIAL:-HND2UPL6}
# An array, so zsh runs it as a command with its words: $ADB shell ... or "${ADB[@]}" shell ...
# (zsh does not split a scalar). Arrays are not exported: every script sources this file.
typeset -ga ADB
ADB=(adb -s "$GTA2_ANDROID_SERIAL")
export PKG=io.github.gta2recomp

export GTA2_ANDROID_BUILD=${GTA2_ANDROID_BUILD:-$REPO/build-android}
export PCRECOMP=${PCRECOMP:-/Users/erik-martins/Desktop/pcrecomp}
export GTA2_GAME=${GTA2_GAME:-/Users/erik-martins/Desktop/recomp-new-worl/gta2-game/extracted}
