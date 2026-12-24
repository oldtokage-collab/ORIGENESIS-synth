#!/usr/bin/env bash
# Takes the pictures of the Store listing again: store/screenshots/*.png, exactly
# 320 x 170 (the device's screen, 1:1, no frame), in English.
#
#   store/make_screenshots.sh [build-dir]     needs og_uishot (cmake --build build --target og_uishot)
#
# og_uishot runs the synth itself without a window, so what shows is what plays.
# Runs in bash on Linux and in Git Bash, on a scratch copy of the factory data.
set -euo pipefail
cd "$(dirname "$0")/.."
SHOT="${1:-build}/tools/og_uishot"
[ -x "$SHOT" ] || [ -x "$SHOT.exe" ] || { echo "build og_uishot first" >&2; exit 1; }
TMP="$(mktemp -d)"
trap 'rm -rf -- "$TMP"' EXIT
mkdir -p "$TMP/data" "$TMP/out" store/screenshots
cp -r patches/factory "$TMP/data/Patches"
cp -r lang "$TMP/data/Lang"
for d in Samples Tapes Images Tables; do cp -r "assets/${d,,}" "$TMP/data/$d"; done

shot() {  # <patch number> <name> <keys>
  "$SHOT" --fonts assets/fonts --out "$TMP/out" --data "$TMP/data" --lang en --patch "$1" \
    --cpu 24 --battery 100 --volume speaker:-6 "$2=$3"
  cp "$TMP/out/$2_1x.png" "store/screenshots/$2.png"
}
CHORD=midi:90:60:100,midi:90:64:90,midi:90:67:80

shot 1 01_grand_piano "tab,midi:90:48:100,midi:90:55:90,midi:90:64:100,midi:90:72:110,wait:300"
shot 1 02_play_step "5,tab,tab,tab,tab,tab,4,c,c,c,c,c,esc,c,enter,x,x,x,x,x,x,x,x,c,enter,wait:200,shift+tab,shift+tab,shift+tab,shift+tab,shift+tab,down:a,down:d,down:g,down:k,wait:1100"
shot 62 03_image_synth "tab,6,$CHORD,wait:1500"
shot 43 04_wavetable "tab,5,$CHORD,wait:500"
shot 33 05_singing_voice "tab,$CHORD,wait:700"
shot 1 06_looper "fn+q,wait:100,down:a,wait:500,down:d,wait:500,down:g,wait:900,up:a,up:d,up:g,fn+q,wait:600,tab,tab,tab,tab,tab,esc,c,c,c,c,c,enter,wait:200"
ls -l store/screenshots
