#!/usr/bin/env bash
# Builds the flute tapes of factory patch 09 Tape Flute (v0.96.5). Everything
# is self-made: ORIGENESIS plays a soft flute-like tone (assets/sources/v0.96.5/
# src_flute.json: a triangle with a quiet sine an octave up through a gentle
# low pass, band-limited breath noise with a short chiff, a vibrato that fades
# in) and each note becomes one tape, as one tape per key on a tape keyboard.
#  - 12 tapes, one every 3 semitones from G2 (43) to E5 (76); each is the
#    nearest root of the key played (at most 1 semitone of pitch change).
#  - 8.7 s each (the tape length of the patch is 8 s; a key a semitone above
#    the root reads the tape 6 % faster), mono, 16 bit, peak -3 dBFS.
# Usage: scripts/make_tapes_v0.96.5.sh [build-dir]
set -euo pipefail
cd "$(dirname "$0")/.."
BUILD="${1:-build}"
R="${BUILD}/tools/og_render"
S="${BUILD}/tools/og_sample"
SRC="assets/sources/v0.96.5"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
mkdir -p assets/tapes
for root in 43 46 49 52 55 58 61 64 67 70 73 76; do
  printf '0 note %d 100 8.6\n8.7 end\n' "$root" > "$TMP/note.txt"
  "$R" --patch "$SRC/src_flute.json" --score "$TMP/note.txt" --out "$TMP/flute.wav" --bits 24 --tail 0 --quiet
  "$S" --in "$TMP/flute.wav" --out "assets/tapes/flute_0${root}.wav" --mono --normalize -3 --fade 0 60 --bits 16 > /dev/null
done
ls -l assets/tapes/flute_0*.wav | awk '{s += $5} END {printf "12 tapes, %.1f MB\n", s / 1048576}'
