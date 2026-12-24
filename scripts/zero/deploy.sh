#!/usr/bin/env bash
# Cross-builds the device programs (og_zero, og_bench, og_render) for aarch64
# and copies them to the Cardputer Zero (docs/device.md).
#
#   scripts/zero/deploy.sh [--data] [--no-build] [--no-copy]
#
#   --data      also copy the factory data (patches, samples, tapes, images,
#               tables) to ~/ORIGENESIS/ on the device; files of the same name
#               are replaced, everything else there is left alone
#
# The languages (lang/ -> ~/ORIGENESIS/Lang/) are copied every time, with or
# without --data (v0.99.6): they belong to the program (its strings), and a
# program newer than its language files shows the keys of the new strings.
# Only the four files of the program are replaced; other files there stay.
#   --no-build  copy what build-zero/ holds
#   --no-copy   build and check only
#
# The device: OG_ZERO_HOST (user@address), or the first line of
# scripts/zero/host.local (not in Git). Key login is expected.
#
# The build is scripts/zero/build.sh. On Windows (Git Bash) it runs inside WSL
# (OG_WSL_DISTRO, default Ubuntu-24.04); on Linux it runs here. The device is
# Debian 13 (glibc 2.41) and the cross compiler's glibc must not be newer, so
# build on a distribution that is older (Ubuntu 24.04 has 2.39).
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
DISTRO=${OG_WSL_DISTRO:-Ubuntu-24.04}
TARGETS="og_zero og_bench og_render og_camera"
DATA=0; BUILD=1; COPY=1
for a in "$@"; do
  case "$a" in
    --data) DATA=1 ;;
    --no-build) BUILD=0 ;;
    --no-copy) COPY=0 ;;
    *) echo "usage: scripts/zero/deploy.sh [--data] [--no-build] [--no-copy]" >&2; exit 2 ;;
  esac
done

HOST=${OG_ZERO_HOST:-}
if [ -z "$HOST" ] && [ -f "$ROOT/scripts/zero/host.local" ]; then
  HOST=$(head -n 1 "$ROOT/scripts/zero/host.local" | tr -d '\r\n ')
fi

# v0.98.1: the device's ALSA headers and library for the cross build, copied
# once from the device into ~/og-build/sysroot-zero (WSL's home on Windows).
# Not in Git; the same version as on the device.
fetch_alsa() {
  [ -n "$HOST" ] || { echo "no ALSA for the cross build yet, and no device to copy it from (OG_ZERO_HOST)" >&2; exit 1; }
  echo "copying the device's ALSA headers and library for the cross build ..."
  ssh -o BatchMode=yes -o ConnectTimeout=20 "$HOST" \
    'cd / && tar -chf - usr/include/alsa usr/include/sys/asoundlib.h usr/lib/aarch64-linux-gnu/libasound.so.2.0.0' 2>/dev/null |
    "$@" 'mkdir -p ~/og-build/sysroot-zero && cd ~/og-build/sysroot-zero && tar -xf - &&
          cd usr/lib/aarch64-linux-gnu && ln -sf libasound.so.2.0.0 libasound.so.2 && ln -sf libasound.so.2.0.0 libasound.so'
}
# v0.98.6.3: libdbus (BLE-MIDI talks to BlueZ), the same way.
fetch_dbus() {
  [ -n "$HOST" ] || { echo "no libdbus for the cross build yet, and no device to copy it from (OG_ZERO_HOST)" >&2; exit 1; }
  echo "copying the device's libdbus headers and library for the cross build ..."
  ssh -o BatchMode=yes -o ConnectTimeout=20 "$HOST"     'cd / && tar -chf - usr/include/dbus-1.0 usr/lib/aarch64-linux-gnu/dbus-1.0/include usr/lib/aarch64-linux-gnu/libdbus-1.so.3' 2>/dev/null |
    "$@" 'mkdir -p ~/og-build/sysroot-zero && cd ~/og-build/sysroot-zero && tar -xf -'
}
# v0.98.10.1: libcamera for og_camera: the headers from libcamera-dev (the
# .deb in ~/og-build/debs/, fetched once from the device's package source with
# `apt-get download libcamera-dev`; not installed anywhere) and the device's
# libcamera.so / libcamera-base.so, the same version.
fetch_camera() {
  [ -n "$HOST" ] || { echo "no libcamera for the cross build yet, and no device to copy it from (OG_ZERO_HOST)" >&2; exit 1; }
  echo "copying the device's libcamera and unpacking libcamera-dev for the cross build ..."
  ssh -o BatchMode=yes -o ConnectTimeout=20 "$HOST" \
    'cd / && tar -chf - usr/lib/aarch64-linux-gnu/libcamera.so.0.8.0 usr/lib/aarch64-linux-gnu/libcamera-base.so.0.8.0' 2>/dev/null |
    "$@" 'set -e; cd ~/og-build/sysroot-zero && tar -xf - && deb=$(ls ~/og-build/debs/libcamera-dev_*_arm64.deb 2>/dev/null | head -n 1) &&
          if [ -z "$deb" ]; then echo "no libcamera-dev .deb in ~/og-build/debs (on the device: apt-get download libcamera-dev, then copy it there)" >&2; exit 1; fi &&
          dpkg-deb -x "$deb" . && cd usr/lib/aarch64-linux-gnu && ln -sf libcamera.so.0.8.0 libcamera.so.0.8 && ln -sf libcamera-base.so.0.8.0 libcamera-base.so.0.8'
}
# v0.99.22: libjpeg62-turbo for scaled JPEG decoding (Cards and Images), same
# pattern as libcamera-dev above.
fetch_jpeg() {
  [ -n "$HOST" ] || { echo "no libjpeg for the cross build yet, and no device to copy it from (OG_ZERO_HOST)" >&2; exit 1; }
  echo "copying the device's libjpeg and unpacking libjpeg62-turbo-dev for the cross build ..."
  ssh -o BatchMode=yes -o ConnectTimeout=20 "$HOST" \
    'cd / && tar -chf - usr/lib/aarch64-linux-gnu/libjpeg.so.62.3.0' 2>/dev/null |
    "$@" 'set -e; cd ~/og-build/sysroot-zero && tar -xf - && deb=$(ls ~/og-build/debs/libjpeg62-turbo-dev_*_arm64.deb 2>/dev/null | head -n 1) &&
          if [ -z "$deb" ]; then echo "no libjpeg62-turbo-dev .deb in ~/og-build/debs (on the device: apt-get download libjpeg62-turbo-dev, then copy it there)" >&2; exit 1; fi &&
          dpkg-deb -x "$deb" . && cd usr/lib/aarch64-linux-gnu && ln -sf libjpeg.so.62.3.0 libjpeg.so.62 && ln -sf libjpeg.so.62.3.0 libjpeg.so'
}
if [ "$BUILD" = 1 ]; then
  if command -v wsl.exe > /dev/null 2>&1; then
    MSYS_NO_PATHCONV=1 wsl.exe -d "$DISTRO" -e bash -c 'test -f ~/og-build/sysroot-zero/usr/include/libcamera/libcamera/libcamera.h && test -e ~/og-build/sysroot-zero/usr/lib/aarch64-linux-gnu/libcamera.so.0.8' ||
      fetch_camera env MSYS_NO_PATHCONV=1 wsl.exe -d "$DISTRO" -e bash -c
    MSYS_NO_PATHCONV=1 wsl.exe -d "$DISTRO" -e bash -c 'test -f ~/og-build/sysroot-zero/usr/include/jpeglib.h && test -e ~/og-build/sysroot-zero/usr/lib/aarch64-linux-gnu/libjpeg.so.62' ||
      fetch_jpeg env MSYS_NO_PATHCONV=1 wsl.exe -d "$DISTRO" -e bash -c
    MSYS_NO_PATHCONV=1 wsl.exe -d "$DISTRO" -e bash -c 'test -f ~/og-build/sysroot-zero/usr/include/alsa/asoundlib.h' ||
      fetch_alsa env MSYS_NO_PATHCONV=1 wsl.exe -d "$DISTRO" -e bash -c
    MSYS_NO_PATHCONV=1 wsl.exe -d "$DISTRO" -e bash -c 'test -f ~/og-build/sysroot-zero/usr/lib/aarch64-linux-gnu/libdbus-1.so.3' ||
      fetch_dbus env MSYS_NO_PATHCONV=1 wsl.exe -d "$DISTRO" -e bash -c
  else
    test -f ~/og-build/sysroot-zero/usr/include/alsa/asoundlib.h || fetch_alsa bash -c
    test -f ~/og-build/sysroot-zero/usr/lib/aarch64-linux-gnu/libdbus-1.so.3 || fetch_dbus bash -c
    test -f ~/og-build/sysroot-zero/usr/include/libcamera/libcamera/libcamera.h || fetch_camera bash -c
    test -f ~/og-build/sysroot-zero/usr/include/jpeglib.h || fetch_jpeg bash -c
  fi
fi

if [ "$BUILD" = 1 ]; then
  if command -v wsl.exe > /dev/null 2>&1; then
    # /c/dev/x (Git Bash) -> /mnt/c/dev/x (WSL)
    DRIVE=$(echo "$ROOT" | cut -c2 | tr 'A-Z' 'a-z')
    WROOT="/mnt/$DRIVE$(echo "$ROOT" | cut -c3-)"
    # shellcheck disable=SC2086
    MSYS_NO_PATHCONV=1 wsl.exe -d "$DISTRO" -e bash "$WROOT/scripts/zero/build.sh" $TARGETS 2>&1 |
      tr -d '\000' | grep -v "systemd user session" || { echo "the build failed" >&2; exit 1; }
  else
    # shellcheck disable=SC2086
    bash "$ROOT/scripts/zero/build.sh" $TARGETS
  fi
  for t in $TARGETS; do
    [ -f "$ROOT/build-zero/$t" ] || { echo "the build did not make $t" >&2; exit 1; }
  done
fi

[ "$COPY" = 1 ] || exit 0
if [ -z "$HOST" ]; then
  echo "no device: set OG_ZERO_HOST=user@address or write it to scripts/zero/host.local" >&2
  exit 1
fi
SSH="ssh -o BatchMode=yes -o ConnectTimeout=20"

# Programs, the start script and the fonts (part of the program, next to it).
$SSH "$HOST" 'mkdir -p ~/ORIGENESIS/bin/assets/fonts'
# shellcheck disable=SC2086
( cd "$ROOT/build-zero" && tar -cf - $TARGETS ) | $SSH "$HOST" 'tar -C ~/ORIGENESIS/bin -xf -'
( cd "$ROOT/scripts/zero" && tar -cf - run.sh launch.sh og_session.sh origenesis.desktop latency.py latency_onset.py origenesis-usb-midi origenesis-usb-midi.service origenesis-ble-setup origenesis-ble-conn origenesis-ble-conn.service install.sh uninstall.sh origenesis-governor origenesis-perf.service og_camera_vc4.yaml ) | $SSH "$HOST" 'tar -C ~/ORIGENESIS/bin -xf -'
# v0.98.3: the launcher entry (its Exec is this folder) and its icon.
( cd "$ROOT/assets/launcher" && tar -cf - origenesis_100.png ) | $SSH "$HOST" 'tar -C ~/ORIGENESIS/bin -xf -'
$SSH "$HOST" 'cd ~/ORIGENESIS/bin && sed -i "s|@BIN@|$PWD|" origenesis.desktop'
( cd "$ROOT/assets/fonts" && tar -cf - . ) | $SSH "$HOST" 'tar -C ~/ORIGENESIS/bin/assets/fonts -xf -'
# v0.99.0: Web editor static assets under bin/web/ (served from disk; never touches user data).
$SSH "$HOST" 'rm -rf ~/ORIGENESIS/bin/web && mkdir -p ~/ORIGENESIS/bin/web'
( cd "$ROOT/assets/web" && tar -cf - . ) | $SSH "$HOST" 'tar -C ~/ORIGENESIS/bin/web -xf -'
# v0.98.13: read-only factory seed inside bin/factory/ for Factory Reset (never
# touches user data under ~/ORIGENESIS/Patches/, Samples/, etc.).
$SSH "$HOST" 'rm -rf ~/ORIGENESIS/bin/factory && mkdir -p ~/ORIGENESIS/bin/factory/{Patches,Samples,Tapes,Images,Tables,Lang}'
copy_factory() {
  ( cd "$ROOT/$1" && tar -cf - . ) | $SSH "$HOST" "tar -C ~/ORIGENESIS/bin/factory/$2 -xf -"
}
copy_factory patches/factory Patches
copy_factory assets/samples Samples
copy_factory assets/tapes Tapes
copy_factory assets/images Images
copy_factory assets/tables Tables
copy_factory lang Lang
$SSH "$HOST" 'cd ~/ORIGENESIS/bin && chmod +x og_zero og_bench og_render og_camera run.sh launch.sh og_session.sh origenesis-usb-midi origenesis-ble-setup origenesis-ble-conn install.sh uninstall.sh origenesis-governor'

if [ "$DATA" = 1 ]; then
  copy() {  # source folder -> folder under ~/ORIGENESIS
    ( cd "$ROOT/$1" && tar -cf - . ) | $SSH "$HOST" "mkdir -p ~/ORIGENESIS/$2 && tar -C ~/ORIGENESIS/$2 -xf -"
    echo "data: $1 -> ~/ORIGENESIS/$2"
  }
  copy patches/factory Patches
  copy assets/samples Samples
  copy assets/tapes Tapes
  copy assets/images Images
  copy assets/tables Tables
fi
# v0.99.6: the program's strings, every time (see the top).
( cd "$ROOT/lang" && tar -cf - . ) | $SSH "$HOST" "mkdir -p ~/ORIGENESIS/Lang && tar -C ~/ORIGENESIS/Lang -xf -"
echo "languages: lang -> ~/ORIGENESIS/Lang"
echo "deployed to $HOST:~/ORIGENESIS/bin   (start: ssh -t $HOST ORIGENESIS/bin/run.sh)"
