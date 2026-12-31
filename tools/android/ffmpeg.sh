#!/usr/bin/env bash
# Builds the Android app's FFmpeg: what tools/release/ffmpeg-windows.sh builds for Windows (7.1.1 from ffmpeg.org, signature
# checked, static, the movies' MPEG-2 decoder and swscale only), with the NDK for arm64.
#
#   ANDROID_TOOLS=<folder> tools/android/ffmpeg.sh        into <folder>/ffmpeg-android; in MSYS2's bash on Windows
#
# Needs make, gpg and a compiler for this computer (gcc).
set -euo pipefail
export TMPDIR=/tmp TMP=/tmp TEMP=/tmp # not Windows TEMP: configure cannot use a C: path
A="${ANDROID_TOOLS:?folder with the Android tools}"
command -v cygpath >/dev/null && A="$(cygpath -u "$A")"
version=7.1.1
key=FCF986EA15E6E293A5644F10B4322F04D67658D8 # FFmpeg release signing key <ffmpeg-devel@ffmpeg.org>
bin="$(ls -d "$A"/android-ndk-r30/toolchains/llvm/prebuilt/*/bin | head -1)"
work="$(mktemp -d /tmp/rc-ffmpeg.XXXXXX)" # no spaces: FFmpeg's configure cannot have them
echo "work folder: $work"
cd "$work"
for f in "releases/ffmpeg-$version.tar.xz" "releases/ffmpeg-$version.tar.xz.asc" ffmpeg-devel.asc; do
    [ -f "$A/dl/ffmpeg/${f##*/}" ] || curl -fsSL --create-dirs -o "$A/dl/ffmpeg/${f##*/}" "https://ffmpeg.org/$f"
    cp "$A/dl/ffmpeg/${f##*/}" .
done
export GNUPGHOME="$work/gnupg"
mkdir gnupg; chmod 700 gnupg 2>/dev/null || true
gpg -q --batch --import ffmpeg-devel.asc
gpg --batch --status-fd 1 --verify "ffmpeg-$version.tar.xz.asc" "ffmpeg-$version.tar.xz" 2>/dev/null | grep -q "VALIDSIG $key" || {
    echo "ffmpeg-$version.tar.xz: no valid signature by $key" >&2; exit 1; }
gpgconf --kill gpg-agent 2>/dev/null || true
echo "signature good"
tar -xJf "ffmpeg-$version.tar.xz"
# The NDK's folder may have spaces in its name; these have none.
mkdir tools
printf '#!/bin/sh\nexec "%s/clang" --target=aarch64-linux-android29 "$@"\n' "$bin" > tools/cc
for t in ar nm ranlib strip; do printf '#!/bin/sh\nexec "%s/llvm-%s" "$@"\n' "$bin" "$t" > "tools/$t"; done
chmod +x tools/*
cd "ffmpeg-$version"
./configure --prefix="$work/out" --enable-cross-compile --target-os=android --arch=aarch64 --cc="$work/tools/cc" \
    --ar="$work/tools/ar" --nm="$work/tools/nm" --ranlib="$work/tools/ranlib" --strip="$work/tools/strip" --host-cc=gcc \
    --enable-static --disable-shared --enable-pic --disable-autodetect --disable-programs --disable-doc --disable-network \
    --disable-everything --disable-avdevice --disable-avfilter --disable-avformat --disable-swresample --disable-postproc \
    --disable-debug --enable-decoder=mpeg2video --enable-parser=mpegvideo
make -j6 >make.log 2>&1 || { tail -20 make.log; exit 1; }
make install >/dev/null
mkdir -p "$A/ffmpeg-android"
cp -r "$work/out/include" "$work/out/lib" COPYING.LGPLv2.1 "$A/ffmpeg-android/"
echo "FFmpeg $version installed in $A/ffmpeg-android"
