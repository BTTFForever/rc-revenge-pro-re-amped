#!/bin/bash
# Builds num_check for this PC and for ARM64, runs both (the second on the connected phone) and compares them.
#   ANDROID_TOOLS=<folder with platform-tools and android-ndk-*> tools/arm_check/run.sh
# Needs g++ on PATH and a phone that `adb devices` lists. Exit 0 when every checksum agrees.
set -eu
root="$(cd "$(dirname "$0")/../.." && pwd)"; cd "$root"
tools="${ANDROID_TOOLS:-$root/../android-tools}"
adb="$tools/platform-tools/adb"
clang="$(ls -d "$tools"/android-ndk-*/toolchains/llvm/prebuilt/*/bin | tail -1)/clang++"
out="build-arm-check"; mkdir -p "$out"
flags="-std=c++20 -ffp-contract=off -fwrapv -fno-strict-aliasing -Ithird_party/ps2recomp/ps2xRuntime/include -Ithird_party/ps2recomp/ps2xIOP/include -Idecomp/vu1"
g++ $flags -O1 -mavx2 -msse4.2 -static tools/arm_check/num_check.cpp -o "$out/num_check_pc" &
"$clang" --target=aarch64-linux-android29 $flags -O2 -fsigned-char -frounding-math -DUSE_SSE2NEON -DSSE2NEON_PRECISE_MINMAX=1 -Ithird_party/sse2neon/include \
    -static-libstdc++ tools/arm_check/num_check.cpp -o "$out/num_check_arm64"
wait
export MSYS_NO_PATHCONV=1 # (Git Bash) leave the phone's paths alone
dir=/data/local/tmp/rc
"$adb" shell "mkdir -p $dir"
(cd "$out" && "$adb" push num_check_arm64 $dir/num_check >/dev/null)
"$out/num_check_pc" | tr -d '\r' | grep -v '^raw_' > "$out/pc.txt" &
"$adb" shell "chmod 755 $dir/num_check && $dir/num_check" | tr -d '\r' | grep -v '^raw_' > "$out/arm64.txt"
wait
if diff "$out/pc.txt" "$out/arm64.txt"; then
    echo "ok: $(wc -l < "$out/pc.txt") checksums agree"
else
    echo "DIFFERENT (< PC, > ARM64); num_check --show <op> lists the operands"; exit 1
fi
