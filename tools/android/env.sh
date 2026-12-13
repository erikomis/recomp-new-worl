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

# tablet_test <test words>: runs "[ <test words> ]" in the app's folder on the tablet (run-as), where
# it prints "yes" or "no". Returns 0 for yes and 1 for no. Any other answer (adb or run-as failed, the
# tablet went away) is never read as "no": it says so on stderr and returns 2, and the caller stops
# (exit 2). So a failed call cannot send player/ over the owner's saves, nor a default ini over theirs.
#   tablet_test -d files/gta2/game/player
tablet_test() {
    local out
    out=$($ADB shell run-as $PKG sh -c "'[ $* ] && echo yes || echo no'" </dev/null | tr -d '\r' || true)
    case $out in
    yes) return 0 ;;
    no) return 1 ;;
    esac
    print -u2 -r -- "tablet_test: [ $* ] on the tablet answered '$out', not yes or no"
    return 2
}

# test_vars_gone: 0 when neither files/env.txt nor files/pad.txt is on the tablet. Anything else (a file
# still there, or an answer that is not a clean "no") returns 1 with a line on stderr: smoke.sh then
# never reports SMOKE PASS, because the owner's next launcher start would read those files.
test_vars_gone() {
    local f
    for f in files/env.txt files/pad.txt; do
        tablet_test -e $f 2>/dev/null
        (( $? == 1 )) || { print -u2 -r -- "$f may still be on the tablet (run tools/android/stop.sh)"; return 1 }
    done
    return 0
}

# device_lock_held: 0 when env.sh's device lock is held by this process or one of its ancestors (the
# device sequence that runs this script), else 1 with a line on stderr. A live lock of another
# process, even another of this repo's, does not count. The input and screenshot scripts check it
# instead of taking the lock themselves, which would wait on their own caller's lock.
device_lock_held() {
    local owner pid p=$$ i
    owner=$(cat "$GTA2_DEVICE_LOCK/owner" 2>/dev/null || true)
    pid=${owner##* pid }
    if [[ $owner == "recomp-new-worl "* && $pid == <-> ]]; then
        # Up the parent chain from this shell; ps answers nothing once the chain has ended.
        for (( i = 0; i < 64; i++ )); do
            [[ $p == $pid ]] && return 0
            (( p > 1 )) || break
            p=$(ps -o ppid= -p $p 2>/dev/null | tr -d ' ')
            [[ $p == <-> ]] || break
        done
    fi
    print -u2 -r -- "the device lock $GTA2_DEVICE_LOCK is not held by this process or its callers (owner: ${owner:-none}): take it with device_lock first"
    return 1
}
