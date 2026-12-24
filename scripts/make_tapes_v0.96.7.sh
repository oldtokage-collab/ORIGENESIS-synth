#!/usr/bin/env bash
# v0.96.7: the flute tapes of factory patch 09 Tape Flute made again, aged
# like a 1960s tape set (replaces the tapes of v0.96.5; same names, same
# roots). Everything is self-made: ORIGENESIS plays
# assets/sources/v0.96.7/src_flute_old.json and each note becomes one tape.
# Baked into each tape: a narrow band (a high pass at 240 Hz, a duller low
# pass, the master Tape FX's tone), light tape saturation and a noise floor
# (the master Tape FX, mix 1), a small upward scoop of the pitch as the note
# starts (about 10 .. 30 cents in 110 ms), and per tape a different amount of
# breath, brightness, attack and scoop (a fixed table below: the same tapes
# every run).
#  - 12 tapes, one every 3 semitones from G2 (43) to E5 (76), 8.7 s, mono,
#    16 bit, peak -3 dBFS, DC removed (the master Tape FX leaves a little).
# Usage: scripts/make_tapes_v0.96.7.sh [build-dir]
set -euo pipefail
cd "$(dirname "$0")/.."
BUILD="${1:-build}"
R="${BUILD}/tools/og_render"
S="${BUILD}/tools/og_sample"
SRC="assets/sources/v0.96.7/src_flute_old.json"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
mkdir -p assets/tapes
#      root cutoff attack breath scoop (x24 semitones of pitch at the start)
TABLE="43 1050 170 0.42 -0.0125
46 1250 130 0.30 -0.0080
49 1150 150 0.38 -0.0105
52 1350 120 0.26 -0.0060
55 1100 160 0.40 -0.0120
58 1300 140 0.31 -0.0090
61 1200 120 0.35 -0.0070
64 1400 150 0.28 -0.0110
67 1150 130 0.37 -0.0085
70 1300 160 0.30 -0.0125
73 1250 120 0.34 -0.0065
76 1150 140 0.29 -0.0095"
while read -r root cutoff attack breath scoop; do
  sed "s/@CUTOFF@/$cutoff/; s/@ATTACK@/$attack/; s/@BREATH@/$breath/; s/@SCOOP@/$scoop/" "$SRC" > "$TMP/src.json"
  printf '0 note %d 100 8.6\n8.7 end\n' "$root" > "$TMP/note.txt"
  "$R" --patch "$TMP/src.json" --score "$TMP/note.txt" --out "$TMP/flute.wav" --bits 24 --tail 0 --quiet
  "$S" --in "$TMP/flute.wav" --out "assets/tapes/flute_0${root}.wav" --mono --dc-block --normalize -3 --fade 0 60 --bits 16 > /dev/null
done <<< "$TABLE"
ls -l assets/tapes/flute_0*.wav | awk '{s += $5} END {printf "12 tapes, %.1f MB\n", s / 1048576}'
