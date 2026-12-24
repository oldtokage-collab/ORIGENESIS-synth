#!/usr/bin/env python3
"""Key-to-sound latency of og_zero, measured with the device's own microphone
(v0.98.1). Runs on the device (needs numpy, which Raspberry Pi OS has).

  ORIGENESIS/bin/run.sh --mic-record 25          # tap a note key firmly, about once a second
  python3 ORIGENESIS/bin/latency.py ~/ORIGENESIS/mic_record

og_zero --mic-record writes <base>.wav (the microphone, float, mono) and
<base>.txt: "rate", then "stamp <frame> <seconds>" (a capture frame and the
monotonic time the card had it), then "key <scan> <event s> <handled s>" for
every key press (the kernel's time of the key event, and when the program
handed its note on: v0.98.2, the key thread when it routed the key, else the
frame that handed it to the app; `og_zero --no-key-thread` reads the keys
between frames as before, to compare). v0.98.6: a MIDI note is a key numbered
1000 + the note, its event and handled times both when og_zero's MIDI thread
read it (and sent it to the engine); "click" is then the MIDI keyboard's key.

For every key press it finds, in the recording:
  click  the key's own sound (the mechanical click, a broadband transient)
         just before the key event;
  sound  the first moment the note is heard after the key event: the band
         around the note's pitch staying above a quarter of the note's peak
         (-12 dB, and 20 dB over the noise) for 5 ms. A patch with an instant
         attack measures the program, not the patch.
and prints click -> event (the keyboard: the key's travel, debounce, I2C),
event -> sound (the program, the buffers, the codec and the speaker) and
click -> sound (what the player feels). The speaker must be on (no
headphones); the sound reaches the microphone 1 cm away in under 0.1 ms.
"""
import sys

import numpy as np


def load(base):
    info = {"stamps": [], "keys": []}
    with open(base + ".txt") as f:
        for line in f:
            w = line.split()
            if not w:
                continue
            if w[0] == "rate":
                info["rate"] = int(w[1])
            elif w[0] == "stamp":
                info["stamps"].append((int(w[1]), float(w[2])))
            elif w[0] == "key":
                info["keys"].append((int(w[1]), float(w[2]), float(w[3])))
    raw = open(base + ".wav", "rb").read()
    data = raw.find(b"data")
    x = np.frombuffer(raw[data + 8:], dtype="<f4").astype(np.float64)
    return x, info


def envelope(x, rate, ms):
    n = max(1, int(rate * ms / 1000.0))
    k = np.ones(n) / n
    return np.sqrt(np.convolve(x * x, k, mode="same"))


def bandpass(x, rate, f0, q=4.0):
    # RBJ band-pass biquad, run in numpy-friendly chunks of Python (fine for
    # a recording of a minute).
    w = 2 * np.pi * f0 / rate
    a = np.sin(w) / (2 * q)
    b0, b2 = a, -a
    a0, a1, a2 = 1 + a, -2 * np.cos(w), 1 - a
    b0, b2, a1, a2 = b0 / a0, b2 / a0, a1 / a0, a2 / a0
    try:
        from scipy.signal import lfilter
        return lfilter([b0, 0.0, b2], [1.0, a1, a2], x)
    except ImportError:
        pass
    y = np.zeros_like(x)
    x1 = x2 = y1 = y2 = 0.0
    for i in range(len(x)):
        v = b0 * x[i] + b2 * x2 - a1 * y1 - a2 * y2
        x2, x1, y2, y1 = x1, x[i], y1, v
        y[i] = v
    return y


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    x, info = load(sys.argv[1])
    rate = info["rate"]
    st = np.array(info["stamps"], dtype=np.float64)
    if len(st) < 2 or not info["keys"]:
        print("no stamps or no key presses in the recording")
        return 1
    # frame -> monotonic seconds (a straight line through the card's stamps)
    slope, icpt = np.polyfit(st[:, 0], st[:, 1], 1)
    resid = st[:, 1] - (slope * st[:, 0] + icpt)
    t_of = lambda frame: slope * frame + icpt
    f_of = lambda t: (t - icpt) / slope
    print("recording %.1f s at %d Hz (clock %.6f s per frame, stamps fit within %.2f ms)"
          % (len(x) / rate, rate, slope, 1000 * np.max(np.abs(resid))))

    # The note's pitch: the strongest peak 30..200 ms after the presses.
    spec = np.zeros(8192 // 2 + 1)
    for _, tev, _ in info["keys"]:
        f = int(f_of(tev) + 0.03 * rate)
        seg = x[f:f + 8192]
        if len(seg) == 8192:
            spec += np.abs(np.fft.rfft(seg * np.hanning(8192)))
    freqs = np.fft.rfftfreq(8192, 1.0 / rate)
    band = (freqs > 150) & (freqs < 6000)
    f0 = freqs[band][np.argmax(spec[band])]
    print("the note: %.0f Hz" % f0)
    hp = np.diff(x, prepend=0.0)  # the click: what is left above the low end
    click = envelope(hp, rate, 0.5)

    rows = []
    for scan, tev, thandled in info["keys"]:
        fe = int(f_of(tev))
        if fe < int(0.2 * rate) or fe + int(0.3 * rate) > len(x):
            continue
        # sound: 20 dB over the band's level in the 150 ms before the event
        # (the filter runs on the half second around the press only)
        w0 = fe - int(0.2 * rate)
        tone = envelope(bandpass(x[w0:fe + int(0.3 * rate)], rate, f0), rate, 1.0)
        at = fe - w0
        noise = np.median(tone[at - int(0.15 * rate):at]) + 1e-9
        after = tone[at:at + int(0.25 * rate)]
        # The note is long, the click is short: the first moment the band
        # stays above a quarter of the note's peak (and 20 dB over the noise)
        # for 5 ms.
        thr = max(noise * 10.0, 0.25 * after.max())
        above = after > thr
        run = int(0.005 * rate)
        ts = None
        if above.any():
            c = np.convolve(above.astype(np.int32), np.ones(run, dtype=np.int32), mode="valid")
            hit = np.nonzero(c == run)[0]
            if len(hit):
                ts = t_of(fe + hit[0])
        # click: the highest high-passed level in the 60 ms before the event
        # (to 5 ms after), its onset where it first reaches half of that
        lo, hi = fe - int(0.06 * rate), fe + int(0.005 * rate)
        seg = click[lo:hi]
        floor = np.median(click[fe - int(0.3 * rate):fe - int(0.1 * rate)]) + 1e-9
        tc = None
        if seg.max() > floor * 6.0:
            on = np.nonzero(seg >= seg.max() * 0.5)[0][0]
            tc = t_of(lo + on)
        rows.append((scan, tc, tev, thandled, ts))

    def ms(a, b):
        return "%6.1f" % (1000 * (b - a)) if a is not None and b is not None else "     -"

    print("\n| # | key | click -> event ms | event -> handled ms | event -> sound ms | click -> sound ms |")
    print("|---|---|---|---|---|---|")
    ce, es, cs, eh = [], [], [], []
    for i, (scan, tc, tev, th, ts) in enumerate(rows):
        print("| %d | %d | %s | %s | %s | %s |" % (i + 1, scan, ms(tc, tev), ms(tev, th), ms(tev, ts), ms(tc, ts)))
        if tc is not None:
            ce.append(1000 * (tev - tc))
        eh.append(1000 * (th - tev))
        if ts is not None:
            es.append(1000 * (ts - tev))
            if tc is not None:
                cs.append(1000 * (ts - tc))

    def summ(name, v):
        if v:
            print("- %s: median %.1f ms, min %.1f, max %.1f (%d presses)" % (name, np.median(v), min(v), max(v), len(v)))
        else:
            print("- %s: not found" % name)

    print()
    summ("click -> key event (the keyboard)", ce)
    summ("key event -> handled by the program's frame", eh)
    summ("key event -> sound (the program, buffers, codec, speaker)", es)
    summ("click -> sound (what the player feels)", cs)
    return 0


if __name__ == "__main__":
    sys.exit(main())
