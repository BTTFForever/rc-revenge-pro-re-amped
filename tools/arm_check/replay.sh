#!/bin/bash
# Replays frame recordings (.rcfr, docs/TESTING.md) on this PC and on a phone, and compares what they print.
#   tools/arm_check/replay.sh "<consumer and options>" [name pattern]     e.g. "lists", "vif --vu1 lean" 'usa-level-*'
# Needs build-decomp/rc_replay.exe, rc_replay in $PHONE and the recordings in $PHONE/data as <version>-<name>.rcfr.
# Recordings are game data: only on your own phone, never committed. Times, paths and memory figures are not compared.
set -u
cd "$(dirname "$0")/../.."
adb="${ADB:-../android-tools/platform-tools/adb.exe}"; phone="${PHONE:-/data/local/tmp/rc}"; corpus="${RC_CORPUS:-../corpus}"
what="$1"; pattern="${2:-*}"; tag="$(echo "$what" | tr -c 'a-z0-9\n' _)"; out="build-arm-check/replay-$tag"
rm -rf "$out"; mkdir -p "$out/pc" "$out/phone"
export MSYS_NO_PATHCONV=1 PATH="/c/msys64/mingw64/bin:$PATH"
names=(); for f in "$corpus"/*/*/clip.rcfr; do d="$(dirname "$f")"; n="$(basename "$(dirname "$d")")-$(basename "$d")"
    [[ "$n" == $pattern ]] && names+=("$n"); done
one='n=$1; shift; rel=${n%%-*}/${n#*-}; build-decomp/rc_replay.exe "$CORPUS/$rel/clip.rcfr" "$@" > "$OUT/pc/$n.txt" 2>&1; echo "exit $?" >> "$OUT/pc/$n.txt"'
( CORPUS="$corpus" OUT="$out" bash -c "printf '%s\n' ${names[*]} | xargs -P ${PC_JOBS:-4} -I{} bash -c '$one' _ {} --consumer $what" ) &
"$adb" shell "cd $phone; chmod 755 rc_replay; rm -rf o; mkdir o; echo ${names[*]} | tr ' ' '\n' | xargs -n 1 -P ${PHONE_JOBS:-4} sh -c './rc_replay data/\$0.rcfr --consumer $what > o/\$0.txt 2>&1; echo \"exit \$?\" >> o/\$0.txt'"
"$adb" pull "$phone/o/." "$out/phone/" > /dev/null; wait
clean() { tr -d '\r' < "$1" | grep -vE "^lists: threads|^dump |[0-9] ms|ms\)|[0-9.]+ s$|(median|mean|time a|times)|frames a second|quadwords a second" ; }
same=0; differ=0; failed=0
for n in "${names[@]}"; do
    clean "$out/pc/$n.txt" > "$out/a"; clean "$out/phone/$n.txt" > "$out/b"
    grep -q "^exit 0" "$out/phone/$n.txt" || failed=$((failed + 1))
    if [ -s "$out/a" ] && cmp -s "$out/a" "$out/b"; then same=$((same + 1)); else differ=$((differ + 1)); echo "differs: $n"; diff "$out/a" "$out/b" | head -${LINES_SHOWN:-4}; fi
done
echo "$what: $same of ${#names[@]} recordings the same on both, $differ differ; $failed did not end with exit 0 on the phone"
[ $differ = 0 ]
