#!/usr/bin/env bash
# Cross-builds the device programs for aarch64. Runs on Linux (on Windows:
# inside WSL, started by scripts/zero/deploy.sh).
#
#   scripts/zero/build.sh [targets...]      default: og_zero og_bench og_render og_camera
#
# Needs g++-aarch64-linux-gnu, cmake and ninja-build. The build folder is
# ~/og-build/aarch64, or OG_BUILD_DIR (on the Linux file system: building on
# /mnt/c is slow);
# the programs are copied to build-zero/ of the source tree.
#
# The device is Debian 13 with glibc OG_ZERO_GLIBC (2.41). libstdc++ and
# libgcc are linked into the programs; every program is checked for the newest
# glibc symbol it needs, and the build fails when the device does not have it.
# v0.98.10.1: og_camera uses the device's libstdc++ (libcamera's), checked
# against OG_ZERO_GLIBCXX (3.4.33, GCC 14) the same way.
set -euo pipefail
SRC=$(cd "$(dirname "$0")/../.." && pwd)
MAX=${OG_ZERO_GLIBC:-2.41}
MAXCXX=${OG_ZERO_GLIBCXX:-3.4.33}
TARGETS=${*:-og_zero og_bench og_render og_camera}
# OG_BUILD_DIR: another build folder (store-deb: scripts/store/build_deb.sh
# builds in its own, so a second source tree never shares this one's cache).
B=${OG_BUILD_DIR:-$HOME/og-build/aarch64}
# v0.98.1: the device's ALSA headers and library (scripts/zero/deploy.sh
# copies them from the device when they are missing).
ALSA_ROOT=${OG_ALSA_ROOT:-$HOME/og-build/sysroot-zero}
if [ ! -f "$ALSA_ROOT/usr/include/alsa/asoundlib.h" ]; then
  echo "no ALSA for the device in $ALSA_ROOT (scripts/zero/deploy.sh copies it from the device)" >&2
  exit 1
fi
mkdir -p "$B" "$SRC/build-zero"
cmake -S "$SRC" -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$SRC/cmake/toolchains/aarch64-linux-gnu.cmake" \
  -DOG_ALSA_ROOT="$ALSA_ROOT" \
  -DOG_BUILD_SIM=OFF -DOG_BUILD_TESTS=OFF \
  -DOG_STATIC_CXX_RUNTIME=ON -DOG_NO_BUILD_PATHS=ON -DCMAKE_EXE_LINKER_FLAGS="" > "$B/configure.log" 2>&1 || { tail -20 "$B/configure.log"; exit 1; }
# shellcheck disable=SC2086
cmake --build "$B" --target $TARGETS > "$B/build.log" 2>&1 || { grep -E "error|FAILED" -A3 "$B/build.log" | head -40; exit 1; }
echo "build: $(grep -c "warning:" "$B/build.log" || true) warnings ($B/build.log)"
for t in $TARGETS; do
  f=$(find "$B" -type f -name "$t" | head -n 1)
  need=$(aarch64-linux-gnu-objdump -T "$f" | grep -oE "GLIBC_[0-9.]+" | sort -Vu | tail -n 1 | sed "s/GLIBC_//")
  libs=$(aarch64-linux-gnu-readelf -d "$f" | grep NEEDED | sed "s/.*\[//;s/\]//" | tr "\n" " ")
  echo "$t: needs glibc $need (the device has $MAX); libraries: $libs"
  if [ "$(printf "%s\n%s\n" "$need" "$MAX" | sort -V | tail -n 1)" != "$MAX" ]; then
    echo "$t needs a glibc newer than the device has: build on an older distribution" >&2
    exit 1
  fi
  needcxx=$(aarch64-linux-gnu-objdump -T "$f" | { grep -oE "GLIBCXX_[0-9.]+" || true; } | sort -Vu | tail -n 1 | sed "s/GLIBCXX_//")
  if [ -n "$needcxx" ]; then
    echo "$t: needs libstdc++ GLIBCXX $needcxx (the device has $MAXCXX)"
    if [ "$(printf "%s\n%s\n" "$needcxx" "$MAXCXX" | sort -V | tail -n 1)" != "$MAXCXX" ]; then
      echo "$t needs a libstdc++ newer than the device has" >&2
      exit 1
    fi
  fi
  # v0.99.37: nothing of this PC in a program that goes to others: no folder, no user name.
  if strings -a "$f" | grep -E "/home/|/mnt/|/Users/|$(id -un)" >&2; then
    echo "$t names folders of this PC (OG_NO_BUILD_PATHS, CMakeLists.txt)" >&2
    exit 1
  fi
  cp "$f" "$SRC/build-zero/$t"
done
