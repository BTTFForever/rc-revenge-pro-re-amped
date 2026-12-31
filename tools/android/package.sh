#!/usr/bin/env bash
# Packages the Android app without Gradle (ANDROID_DESIGN.md, stage 2): the Android build tools, the platform's
# android.jar, a JDK, SDL3's Java files and the libraries built in build-app-usa and build-app-eu (either may be missing).
#
#   ANDROID_TOOLS=<folder> tools/android/package.sh [out.apk]
#
# <folder> holds build-tools/android-37.0, platform/android-37.0, android-ndk-r30, sdl3-src/SDL3-*, sdl3-android (SDL3
# installed from an NDK build) and test-key.jks (made here when missing: a test key for one's own phone, never committed).
set -euo pipefail
cd "$(dirname "$0")/../.."
A="${ANDROID_TOOLS:?folder with the Android tools}"
command -v cygpath >/dev/null && A="$(cygpath -m "$A")"
BT="$A/build-tools/android-37.0" JAR="$A/platform/android-37.0/android.jar"
STRIP="$(ls -d "$A"/android-ndk-r30/toolchains/llvm/prebuilt/*/bin | head -1)/llvm-strip"
SDL="$(ls -d "$A"/sdl3-src/SDL3-* | head -1)"
OUT="${1:-build-apk/rc-reamped-test.apk}" W=build-apk/work
mkdir -p "$W" "$(dirname "$OUT")"
rm -rf build-apk/work/classes build-apk/work/gen build-apk/work/lib build-apk/work/dex
mkdir -p "$W/classes" "$W/gen" "$W/lib/arm64-v8a" "$W/dex"

# As jars directly: the .bat wrappers mishandle spaces in paths.
D8() { java -cp "$BT/lib/d8.jar" com.android.tools.r8.D8 "$@"; }
SIGNER() { java -jar "$BT/lib/apksigner.jar" "$@"; }

"$BT/aapt2" compile --dir android/res -o "$W/res.zip"
"$BT/aapt2" link -o "$W/base.apk" -I "$JAR" --manifest android/AndroidManifest.xml --java "$W/gen" \
    --min-sdk-version 29 --target-sdk-version 37 --version-code "$(git rev-list --count HEAD)" \
    --version-name "test-$(git rev-parse --short HEAD)" --debug-mode "$W/res.zip"
find android/java "$W/gen" "$SDL/android-project/app/src/main/java" -name '*.java' | sed 's/.*/"&"/' > "$W/sources.txt"
javac -nowarn -Xlint:-options --release 17 -encoding UTF-8 -classpath "$JAR" -d "$W/classes" "@$W/sources.txt" 2>&1 | grep -v '^Note:' || true
(cd "$W/classes" && jar cf ../classes.jar .)
D8 --release --min-api 29 --lib "$JAR" --output "$W/dex" "$W/classes.jar"

libs=0
for v in usa eu; do
    [ -f "build-app-$v/librc_$v.so" ] || continue
    "$STRIP" --strip-unneeded -o "$W/lib/arm64-v8a/librc_$v.so" "build-app-$v/librc_$v.so"
    libs=$((libs + 1))
done
[ "$libs" -gt 0 ] || { echo "no game library: ninja -C build-app-usa rc_revenge_pro" >&2; exit 1; }
"$STRIP" --strip-unneeded -o "$W/lib/arm64-v8a/libSDL3.so" "$A/sdl3-android/lib/libSDL3.so"

cp "$W/base.apk" "$W/unsigned.apk"
# Stored, not packed: the system maps the libraries straight from the package (extractNativeLibs=false).
(cd "$W" && jar uf0 unsigned.apk -C dex classes.dex lib)
"$BT/zipalign" -f -P 16 4 "$W/unsigned.apk" "$W/aligned.apk"
KEY="$A/test-key.jks"
[ -f "$KEY" ] || keytool -genkeypair -keystore "$KEY" -storepass android -keypass android -alias test -keyalg RSA -keysize 2048 \
    -validity 10000 -dname "CN=Test key" 2>/dev/null
SIGNER sign --ks "$KEY" --ks-pass pass:android --out "$OUT" "$W/aligned.apk"
SIGNER verify --min-sdk-version 29 "$OUT"
echo "$OUT ($(du -m "$OUT" | cut -f1) MB, $libs game version(s))"
