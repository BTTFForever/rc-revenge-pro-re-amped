#!/bin/bash
# Builds the release binaries in the container (tools/release/Containerfile: glibc 2.34, GCC 14, SDL3, static FFmpeg)
# and collects them in dist/rc-revenge-pro/:
#   rc-launcher, rc_revenge_pro (one program for both discs), lib/libSDL3.so.0
# Needs podman, and tools/setup.sh run with the USA disc (the recompiled code and generated headers come from
# your own disc; the release contains the compiled game code, never the disc's files).
#   tools/release/build.sh
# Build folders: build-release, build-release-launcher (ignored by git, like every build*).
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$root"
image=rc-release
[ -d output ] && [ -d decomp/generated/usa ] || { echo "not set up: run tools/setup.sh with your USA disc first" >&2; exit 1; }

podman image exists "$image" || podman build -t "$image" -f tools/release/Containerfile tools/release
run() { podman run --rm --userns=keep-id -v "$root:/src" -w /src "$image" bash -c "$1"; }

run "cmake -S launcher -B build-release-launcher -G Ninja >/dev/null && ninja -C build-release-launcher"
echo "== building the game"
run "cmake -S . -B build-release -G Ninja >/dev/null && ninja -C build-release rc_revenge_pro"

dist="$root/dist/rc-revenge-pro"
rm -rf "$dist"; mkdir -p "$dist/lib"
cp build-release-launcher/rc-launcher "$dist/"
cp build-release/rc_revenge_pro "$dist/"
run "cp -L /opt/deps/lib64/libSDL3.so.0 dist/rc-revenge-pro/lib/ 2>/dev/null || cp -L /opt/deps/lib/libSDL3.so.0 dist/rc-revenge-pro/lib/
     for f in dist/rc-revenge-pro/rc-launcher dist/rc-revenge-pro/rc_revenge_pro; do patchelf --set-rpath '\$ORIGIN/lib' \"\$f\"; strip \"\$f\"; done"

echo "== $dist"
ls -la "$dist" "$dist/lib"
echo "== libraries the binaries need from the system"
for f in "$dist"/rc-launcher "$dist"/rc_revenge_pro; do objdump -p "$f" | awk '/NEEDED/ {print $2}'; done | sort -u | tr '\n' ' '; echo
echo "== newest glibc symbol version used"
for f in "$dist"/rc-launcher "$dist"/rc_revenge_pro "$dist"/lib/*; do objdump -T "$f" | grep -o 'GLIBC_[0-9.]*'; done | sort -uV | tail -1
