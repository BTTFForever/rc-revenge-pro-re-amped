#!/bin/bash
# Runs the function checker (decomp/oracle) on this PC and on a phone with the same random inputs: on each machine the
# decompiled functions against their recompiled originals, then the two machines' results against each other.
#   tools/arm_check/oracle.sh usa|eu [options for rc_oracle, e.g. --cases 20 --only a,b]
# Needs rc_oracle in build-decomp / build-android-usa (build-eu / build-android-eu) and RAM dumps (game data, yours only)
# in <build>/dumps: a game run with RC_BOOT_LEVEL=<n> RC_RAMDUMP=<file> writes one. DUMPS="level5" picks some.
# The PC's rc_oracle must come from Clang too (PC_BUILD=<folder>; how: ANDROID_DESIGN.md, section 12): GCC draws the random
# inputs of about 300 functions in another order, so their results cannot be compared.
set -u
cd "$(dirname "$0")/../.."
adb="${ADB:-../android-tools/platform-tools/adb.exe}"; phone="${PHONE:-/data/local/tmp/rc}"; version="$1"; shift
[ "$version" = eu ] && { pc=build-eu; elf=SLES_500.77; disc="Europe"; } || { pc=build-decomp; elf=SLUS_201.53; disc="USA"; }
arm="build-android-$version"; out="build-arm-check/oracle-$version"; mkdir -p "$out"
export MSYS_NO_PATHCONV=1 PATH="/c/msys64/mingw64/bin:$PATH"
arm_strip="$(ls -d "${NDK:-../android-tools/android-ndk-r30}"/toolchains/llvm/prebuilt/*/bin/llvm-strip* | head -1)"
image="$(cygpath -m "$PWD/../RC Revenge Pro ($disc).iso")" # part of the game's setup reads it
here=(); there=()
"$adb" shell "mkdir -p $phone/$version/tmp"
"$adb" push --sync "$image" "$phone/$version/disc.iso" > /dev/null 2>&1 || exit 2
"$arm_strip" -g -o "$out/rc_oracle" "$arm/rc_oracle" || exit 2
"$adb" push "$out/rc_oracle" "game/$version/disc/$elf" tools/oracle_known.txt "$phone/$version/" > /dev/null 2>&1 || exit 2
for dump in "$pc"/dumps/*.bin; do
    [[ " ${DUMPS:-$(basename "$dump" .bin)} " == *" $(basename "$dump" .bin) "* ]] || continue
    here+=(--dump "$dump"); there+=(--dump "$(basename "$dump")")
    "$adb" push --sync "$dump" "$phone/$version/" > /dev/null 2>&1 || exit 2
done
# The PC side has its own settings folder and opens no sound device.
mkdir -p "$out/home"; home="$(cygpath -w "$PWD/$out/home")"
env APPDATA="$home" LOCALAPPDATA="$home" PS2X_AUDIO_MUTE=1 SDL_AUDIO_DRIVER=dummy RC_DISC_IMAGE="$image" RC_ISO="$image" "${PC_BUILD:-$pc}/rc_oracle.exe" --elf "game/$version/disc/$elf" --known tools/oracle_known.txt "${here[@]}" --digests --jobs "${PC_JOBS:-6}" "$@" 2>&1 | tr -d '\r' > "$out/pc.txt" &
"$adb" shell "cd $phone/$version; chmod 755 rc_oracle; RC_DISC_IMAGE=$phone/$version/disc.iso RC_ISO=$phone/$version/disc.iso TMPDIR=$phone/$version/tmp ./rc_oracle --elf $elf --known oracle_known.txt ${there[*]} --digests --jobs ${PHONE_JOBS:-7} $*" 2>&1 | tr -d '\r' > "$out/phone.txt"
wait
for side in pc phone; do echo "$side: $(grep ^summary "$out/$side.txt")"; grep ^digest "$out/$side.txt" | sort > "$out/$side.digests"; done
echo "results: $(comm -12 "$out/pc.digests" "$out/phone.digests" | wc -l) the same on both; $(comm -13 "$out/pc.digests" "$out/phone.digests" | wc -l) of the phone's $(wc -l < "$out/phone.digests") are not the PC's"
# Expected: Rdr_SetupCamera (the system's tan and atan), ResCompType (strcmp's value beyond its sign), FrontEndInit (the
# controller's button names, from SDL).
comm -13 "$out/pc.digests" "$out/phone.digests" | awk '{print $3}' | sort | uniq -c | head -"${LINES_SHOWN:-30}"
