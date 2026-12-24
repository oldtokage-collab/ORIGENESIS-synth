#!/usr/bin/env python3
"""Key-to-sound latency for patches that ring on (v0.98.2.1).

latency.py waits for the note's band to rise above a quarter of its peak,
which a bell still ringing from the last press never lets happen. This one
takes, for every press of a note key, the first sharp rise of the energy
between 1.5 and 8 kHz after the key event: the 1 ms frame whose energy is 6 dB
over the mean of the 5 ms before it (a new strike over the old ring). The
key's own click comes some 25 ms before the event and is not searched.

    python3 latency_onset.py ~/ORIGENESIS/mic_record [scan]

`scan`: the note key's MSC_SCAN (default 32, the A key). Uses latency.py's
reading of the recording (same folder).
"""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from latency import load  # noqa: E402


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    x, info = load(sys.argv[1])
    scan = int(sys.argv[2]) if len(sys.argv) > 2 else 32
    rate = info["rate"]
    st = np.array(info["stamps"], dtype=np.float64)
    slope, icpt = np.polyfit(st[:, 0], st[:, 1], 1)
    f_of = lambda t: (t - icpt) / slope
    fr = rate // 1000  # 1 ms frames
    half = rate // 5   # 0.2 s on each side of the event: little memory (the device has little)
    rows = []
    for k_scan, tev, th in info["keys"]:
        if k_scan != scan:
            continue
        fe = int(f_of(tev))
        if fe - half < 0 or fe + half > len(x):
            continue
        seg = x[fe - half:fe + half].astype(np.float64)
        spec = np.fft.rfft(seg)
        freqs = np.fft.rfftfreq(len(seg), 1.0 / rate)
        spec[(freqs < 1500) | (freqs > 8000)] = 0  # 1.5 .. 8 kHz
        hb = np.fft.irfft(spec, len(seg))
        n = len(hb) // fr
        e = (hb[: n * fr].reshape(n, fr) ** 2).mean(axis=1) + 1e-14
        k0 = half // fr
        found = None
        # From 2 ms after the event (nothing can sound sooner: the output
        # buffer alone is 5 ms); a rise of 6 dB over the 5 ms before, held
        # for 3 ms (not a passing spike).
        for k in range(k0 + 2, min(k0 + 80, n - 3)):
            base = e[k - 5:k].mean()
            if e[k] > 4.0 * base and min(e[k + 1], e[k + 2]) > 2.0 * base:
                found = k
                break
        ev_ms = 1000.0 * (found - k0) * fr / rate if found is not None else None
        rows.append((tev, 1000.0 * (th - tev), ev_ms))
    print("| # | event -> handled ms | event -> sound ms |")
    print("|---|---|---|")
    for i, (_, h, s) in enumerate(rows, 1):
        print("| %d | %.1f | %s |" % (i, h, "%.1f" % s if s is not None else "-"))
    got = np.array([s for _, _, s in rows if s is not None])
    hd = np.array([h for _, h, _ in rows])
    if len(got):
        print("\n- key event -> sound: median %.1f ms, min %.1f, max %.1f (%d of %d presses)"
              % (np.median(got), got.min(), got.max(), len(got), len(rows)))
    print("- key event -> handled: median %.1f ms, max %.1f ms" % (np.median(hd), hd.max()))
    return 0


if __name__ == "__main__":
    sys.exit(main())
