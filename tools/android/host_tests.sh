#!/bin/zsh
# GTA2 on Android (docs/android.md): the checks that run on the Mac, no
# device and no NDK. Run through the machine slot:
#   zsh tools/android/host_tests.sh
# 1. android_sha256 against the FIPS 180-4 vectors (tests/android/), and the
#    log's redirect: lines survive _exit and SIGKILL, the rotation (tests/android/).
# 2. The serial lint: no script here runs a bare adb; every call goes
#    through $ADB, which env.sh pins to the owner's tablet.
# 3. $ADB (an array) runs as a command in a fresh zsh that sources env.sh.
# 4. Parity: every C file of the Mac gta2 target is in the Android build.
# 5. The test pad's line parser (tests/android/android_pad_test.c), and
#    env.sh's tablet_test: only a clean yes or no from the tablet counts.
set -eu
REPO=${0:A:h:h:h}

tmp=$(mktemp -d "${TMPDIR:-/tmp}/gta2-android-host.XXXXXX")
trap 'rm -rf "$tmp"' EXIT INT TERM

cc -std=c17 -Wall -Wextra -Werror -I "$REPO/src/android" \
    "$REPO/tests/android/android_sha256_test.c" "$REPO/src/android/android_sha256.c" \
    -o "$tmp/android_sha256_test"
"$tmp/android_sha256_test"
cc -std=c17 -Wall -Wextra -Werror -I "$REPO/src/android" \
    "$REPO/tests/android/android_log_test.c" "$REPO/src/android/gta2_android_log.c" \
    -o "$tmp/android_log_test"
"$tmp/android_log_test"
cc -std=c17 -Wall -Wextra -Werror -DGTA2_PAD_PARSE_ONLY -I "$REPO/src/android" \
    "$REPO/tests/android/android_pad_test.c" "$REPO/src/android/gta2_android_pad.c" \
    -o "$tmp/android_pad_test"
"$tmp/android_pad_test"

# env.sh after the compile test, which needs nothing from it.
source "$REPO/tools/android/env.sh"

# The pattern and the name are put together so that this file's own lines do not match.
pat='(^|[^$A-Za-z_])'"ad"'b '
what="ad""b lint"
hits=$(cd "$REPO" && grep -nE "$pat" tools/android/*.sh || true)
bad=$(print -r -- "$hits" | grep -vE '^[^:]+:[0-9]+:[[:space:]]*#' \
    | grep -vE '^tools/android/env\.sh:[0-9]+:[[:space:]]*ADB=\(' | grep -v '^$' || true)
if [[ -n $bad ]]; then
    print -r -- "$bad" >&2
    print -r -- "$what: FAIL, the lines above do not go through \$ADB" >&2
    exit 1
fi
print "$what: ok"

# $ADB runs as a command in the scripts' own shell: env.sh sourced in a fresh zsh, then $ADB version (no device needed).
if ! out=$(zsh -f -c 'source "$1" && $ADB version' zsh "$REPO/tools/android/env.sh" 2>&1) \
    || [[ $out != *"Android Debug Bridge"* ]]; then
    print -r -- "$out" >&2
    print -r -- "\$ADB check: FAIL, env.sh's \$ADB does not run as a command in zsh" >&2
    exit 1
fi
print "\$ADB check: ok (${${(f)out}[1]})"

# env.sh's tablet_test with a stand-in for $ADB: only a clean "yes" or "no" from the tablet is an
# answer; an empty reply, a failed adb, an error text or two lines return 2 (push_data.sh then stops).
tablet_case() {
    local reply=$1 rc=$2 want=$3 got=0
    fake_reply=$reply fake_rc=$rc
    tablet_test -d files/gta2/game/player 2>/dev/null || got=$?
    if (( got != want )); then
        print -r -- "tablet_test: FAIL, the reply ${(q)reply} (exit $rc) gave $got, not $want" >&2
        return 1
    fi
}
(
    fake_adb() { print -rn -- "$fake_reply"; return $fake_rc }
    ADB=(fake_adb)
    n=0
    for reply rc want in yes 0 0  no 0 1  $'yes\r\n' 0 0  $'no\r\n' 0 1  '' 1 2  '' 0 2 \
            'run-as: package not debuggable: io.github.gta2recomp' 1 2  'error: device offline' 1 2 \
            $'yes\nno' 0 2  'yes ' 0 2  'YES' 0 2; do
        tablet_case "$reply" $rc $want
        (( ++n ))
    done
    print "tablet_test: $n replies, only a clean yes or no taken"
)

(cd "$REPO" && python3 -I tools/android/check_sources.py)
