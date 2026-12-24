#!/usr/bin/env bash
# Builds the v0.4 pictures (all self-made, generated here with Python).
#  - assets/images/melody.png       a drawn piano roll for Image Synth (64 rows)
#  - assets/images/sweeps.png       glissandi and clouds in red / green (stereo)
#  - assets/images/filter_bars.png  rhythmic band patterns for Image Filter
# Usage: scripts/make_assets_v0.4.sh
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p assets/images
python3 - <<'PY'
import math, random, struct, zlib

def png(path, w, h, pixel):
    rows = []
    for y in range(h):
        row = bytearray([0])
        for x in range(w):
            r, g, b = pixel(x, y)
            row += bytes(int(max(0.0, min(1.0, c)) * 255 + 0.5) for c in (r, g, b))
        rows.append(bytes(row))
    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff)
    data = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + \
           chunk(b"IDAT", zlib.compress(b"".join(rows), 9)) + chunk(b"IEND", b"")
    open(path, "wb").write(data)

# 1. Piano roll: 64 rows (row 0 = top = highest), 256 columns = 8 bars of 16ths.
#    With mapping "scale" (minor pentatonic) each row is a scale degree.
random.seed(4)
W, H = 256, 64
melody = [12, 14, 15, 17, 15, 14, 12, 10, 12, 15, 17, 19, 17, 15, 14, 12]  # degrees from the bottom
bass = [0, 0, 3, 3, 5, 5, 3, 3]
cells = {}
for i, d in enumerate(melody):          # 16 notes of 16 columns each
    for x in range(i * 16, i * 16 + 13):
        fade = 1.0 - 0.5 * (x - i * 16) / 13
        cells[(x, H - 1 - d)] = max(cells.get((x, H - 1 - d), 0), fade)
        cells[(x, H - 1 - d - 7)] = max(cells.get((x, H - 1 - d - 7), 0), 0.35 * fade)  # soft octave below
for i, d in enumerate(bass):            # 8 bass notes of 32 columns
    for x in range(i * 32, i * 32 + 30):
        cells[(x, H - 1 - d)] = max(cells.get((x, H - 1 - d), 0), 0.8)
png("assets/images/melody.png", W, H, lambda x, y: (cells.get((x, y), 0.0),) * 3)

# 2. Sweeps: rising / falling glissandi (red = left, green = right) and a
#    soft noise cloud in the middle.
W, H = 320, 128
def sweeps(x, y):
    u, v = x / W, y / H
    r = g = 0.0
    up = 0.85 - 0.7 * u                    # rising line (y decreases)
    down = 0.15 + 0.7 * u                  # falling line
    r += math.exp(-((v - up) * 60) ** 2)
    g += math.exp(-((v - down) * 60) ** 2)
    harm = 0.85 - 0.7 * u * 0.5            # a softer parallel line
    r += 0.5 * math.exp(-((v - harm) * 90) ** 2)
    g += 0.5 * math.exp(-((v - harm) * 90) ** 2)
    cloud = math.exp(-(((u - 0.5) * 5) ** 2 + ((v - 0.5) * 4) ** 2))
    n = random.random()
    r += 0.35 * cloud * n
    g += 0.35 * cloud * random.random()
    return (min(1, r), min(1, g), 0.0)
random.seed(9)
png("assets/images/sweeps.png", W, H, sweeps)

# 3. Filter bars: 16 steps across; each step opens a different group of
#    bands; a slow diagonal band moves through all of them. Red / green
#    alternate steps for stereo.
W, H = 256, 64
pattern = [0, 3, 1, 2, 0, 2, 1, 3, 0, 3, 2, 1, 0, 1, 2, 3]
def bars(x, y):
    step = x * 16 // W
    inner = (x % (W // 16)) / (W // 16)
    gate = 1.0 if inner < 0.7 else 0.05
    group = pattern[step]
    band = 1.0 if (y // 16) == (3 - group) else 0.1
    diag = math.exp(-(((y / H) - (1 - x / W)) * 8) ** 2) * 0.6
    v = min(1.0, gate * band + diag)
    left = v if step % 2 == 0 else v * 0.4
    right = v if step % 2 == 1 else v * 0.4
    return (left, right, 0.0)
png("assets/images/filter_bars.png", W, H, bars)
PY
ls -la assets/images
