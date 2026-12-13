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

# The tablet is shared with other sessions (another port's tests): a whole
# device sequence (launch, wait, pull, stop) holds this lock, taken once
# around it, never inside stop.sh. A mkdir lock; its owner file says
# "recomp-new-worl <what> <date> pid <pid>". A lock whose pid is gone (or,
# with no owner file, older than a minute) is moved to a stale name, then
# taken. device_lock waits up to $2 seconds (default 540), then fails.
#   device_lock "android s0 T2 device run" || exit 2; trap device_unlock EXIT; ...
export GTA2_DEVICE_LOCK=${GTA2_DEVICE_LOCK:-/Users/Shared/r1android/device-$GTA2_ANDROID_SERIAL.lock}
device_lock() {
    local what=$1 max=${2:-540} waited=0 owner pid stale
    while true; do
        if mkdir "$GTA2_DEVICE_LOCK" 2>/dev/null; then
            print -r -- "recomp-new-worl $what $(date '+%Y-%m-%d %H:%M:%S') pid $$" > "$GTA2_DEVICE_LOCK/owner"
            return 0
        fi
        owner=$(cat "$GTA2_DEVICE_LOCK/owner" 2>/dev/null || true)
        pid=${owner##* pid }
        stale=
        if [[ -n $owner && $pid == <-> ]]; then
            kill -0 $pid 2>/dev/null || stale="its pid $pid is gone"
        elif [[ -z $owner && -d $GTA2_DEVICE_LOCK && -n $(find "$GTA2_DEVICE_LOCK" -maxdepth 0 -mmin +1 2>/dev/null) ]]; then
            stale="no owner file for over a minute"
        fi
        if [[ -n $stale ]]; then
            print -u2 "device_lock: $GTA2_DEVICE_LOCK ($owner) is stale, $stale: taken over"
            mv "$GTA2_DEVICE_LOCK" "$GTA2_DEVICE_LOCK.stale.$$" 2>/dev/null && rm -rf "$GTA2_DEVICE_LOCK.stale.$$"
            continue
        fi
        if (( waited >= max )); then
            print -u2 "device_lock: $GTA2_DEVICE_LOCK held for ${max} s by: $owner"
            return 1
        fi
        (( waited == 0 )) && print -u2 "device_lock: waiting for $GTA2_DEVICE_LOCK, held by: $owner"
        sleep 5
        (( waited += 5 ))
    done
}
# Gives the lock back, only if this process holds it.
device_unlock() {
    local owner
    owner=$(cat "$GTA2_DEVICE_LOCK/owner" 2>/dev/null || true)
    [[ $owner == "recomp-new-worl "*" pid $$" ]] && rm -rf "$GTA2_DEVICE_LOCK"
    return 0
}
