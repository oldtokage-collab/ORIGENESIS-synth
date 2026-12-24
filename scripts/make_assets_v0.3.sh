#!/usr/bin/env bash
# Builds the v0.3 listening material. Everything is self-made:
#  - samples / tapes / live input: synthesized with og_render from the
#    patches in assets/sources/v0.3 (no third-party recordings),
#  - wave table WAV and images: generated below with Python (numpy-free).
# Usage: scripts/make_assets_v0.3.sh [build-dir]
set -euo pipefail
cd "$(dirname "$0")/.."
BUILD="${1:-build}"
R="${BUILD}/tools/og_render"
SRC="assets/sources/v0.3"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
mkdir -p assets/samples assets/tapes assets/tables assets/images assets/input

render() {  # patch score out
  "$R" --patch "$SRC/$1" --score "$SRC/$2" --out "$TMP/$3" --bits 16 --quiet
}
render src_epiano.json  note_c3_short.txt epiano_c3.wav
render src_epiano.json  note_c4_short.txt epiano_c4.wav
render src_epiano.json  note_c5_short.txt epiano_c5.wav
render src_strings.json note_c3_long.txt  strings_c3.wav
render src_strings.json note_c4_long.txt  strings_c4.wav
render src_strings.json note_c5_long.txt  strings_c5.wav
render src_voice.json   phrase_voice.txt  voice_phrase.wav
render src_bells.json   melody_bells.txt  bells_melody.wav

python3 - "$TMP" <<'PY'
import math, struct, sys, wave, zlib
tmp = sys.argv[1]

def to_mono(src, dst):
    with wave.open(src) as w:
        n, ch, sr = w.getnframes(), w.getnchannels(), w.getframerate()
        data = struct.unpack("<%dh" % (n * ch), w.readframes(n))
    mono = [int((data[i * ch] + data[i * ch + 1]) / 2) for i in range(n)]
    with wave.open(dst, "wb") as o:
        o.setnchannels(1); o.setsampwidth(2); o.setframerate(sr)
        o.writeframes(struct.pack("<%dh" % n, *mono))

for name in ("epiano_c3", "epiano_c4", "epiano_c5", "voice_phrase"):
    to_mono(f"{tmp}/{name}.wav", f"assets/samples/{name}.wav")
for name in ("strings_c3", "strings_c4", "strings_c5"):
    to_mono(f"{tmp}/{name}.wav", f"assets/tapes/{name}.wav")
to_mono(f"{tmp}/bells_melody.wav", "assets/input/bells_melody.wav")

# Wave table WAV (the common format: consecutive 2048-sample frames).
# 32 frames: a sine whose odd harmonics grow, then a "sync-like" sweep.
N, F = 2048, 32
frames = []
for f in range(F):
    t = f / (F - 1)
    cyc = []
    for i in range(N):
        p = i / N
        if t < 0.5:
            k = t * 2
            s = sum(math.sin(2 * math.pi * h * p) * (k ** (h / 4)) / h for h in range(1, 16, 2))
        else:
            k = (t - 0.5) * 2
            ratio = 1 + 4 * k
            s = math.sin(2 * math.pi * ((p * ratio) % 1.0)) * (1 - p)
        cyc.append(s)
    peak = max(abs(v) for v in cyc) or 1
    frames += [v / peak for v in cyc]
with wave.open("assets/tables/sweep_table.wav", "wb") as o:
    o.setnchannels(1); o.setsampwidth(2); o.setframerate(48000)
    o.writeframes(struct.pack("<%dh" % len(frames), *[int(v * 32000) for v in frames]))

# Self-made picture: a landscape (sky gradient, sun, three mountain ridges,
# water) as PNG. Each row becomes one wave table frame.
W, H = 320, 160
def ridge(x, base, amp, f1, f2, ph):
    return base + amp * (0.6 * math.sin(f1 * x + ph) + 0.4 * math.sin(f2 * x + 2 * ph))
rows = []
for y in range(H):
    row = bytearray([0])
    for x in range(W):
        u = x / W
        r = g = b = 0.0
        # sky
        r, g, b = 0.25 + 0.5 * y / H, 0.35 + 0.3 * y / H, 0.85 - 0.3 * y / H
        # sun
        if (u - 0.72) ** 2 * 4 + ((y - 38) / H) ** 2 * 4 < 0.004:
            r, g, b = 1.0, 0.92, 0.6
        for base, amp, f1, f2, ph, col in ((70, 18, 9, 23, 0.3, (0.45, 0.45, 0.55)),
                                          (88, 14, 14, 31, 1.7, (0.3, 0.35, 0.4)),
                                          (104, 10, 21, 47, 2.9, (0.15, 0.2, 0.22))):
            if y > ridge(u * 6.283, base, amp, f1 / 6, f2 / 6, ph):
                r, g, b = col
        if y > 120:  # water with ripples
            d = (y - 120) / 40
            r, g, b = 0.1, 0.2 + 0.1 * math.sin(u * 60 + y * 0.7), 0.35 + 0.25 * d
        row += bytes(int(max(0, min(1, c)) * 255) for c in (r, g, b))
    rows.append(bytes(row))
def chunk(tag, data):
    c = struct.pack(">I", len(data)) + tag + data
    return c + struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff)
png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0)) + \
      chunk(b"IDAT", zlib.compress(b"".join(rows), 9)) + chunk(b"IEND", b"")
# v0.92.1: assets/images/landscape.png is the author's photo (factory patch 10,
# scripts/photos_v0.91.1.sh); the drawn landscape is no longer written over it.
# open("assets/images/landscape.png", "wb").write(png)

# Self-made stripes: soft bumps at the top, narrow pulses at the bottom.
W, H = 256, 128
rows = []
for y in range(H):
    t = y / (H - 1)
    row = bytearray([0])
    for x in range(W):
        u = x / W
        width = 0.5 - 0.42 * t
        v = 0.5 + 0.5 * math.cos(2 * math.pi * u) if t < 0.2 else (1.0 if (u % 0.25) < width * 0.5 else 0.15)
        g = int(max(0, min(255, round(v * 255))))
        row += bytes([g, int(g * (1 - t * 0.5)), int(255 - g * t)])
    rows.append(bytes(row))
png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0)) + \
      chunk(b"IDAT", zlib.compress(b"".join(rows), 9)) + chunk(b"IEND", b"")
open("assets/images/stripes.png", "wb").write(png)
PY
du -ch assets/samples assets/tapes assets/tables assets/images assets/input | tail -1
