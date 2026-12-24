# og_bench results

- ORIGENESIS v0.98.2
- CPU: unknown
- Compiler: gcc 13.3
- Sample rate 48000 Hz, block 128 frames, 10 s per run, best of 5 (interleaved)
- CM0 columns: this machine's time x 1 (`kCm0SlowdownFactor` in engine/config.h; 1 since v0.98.2, the device's own costs), budget 75 %

| case | voices | ns / sample | x realtime | ns / sample / voice | CM0 load / voice | CM0 max voices |
|---|---|---|---|---|---|---|
| engine idle (no voice) | 0 | 219.4 | 95 | - | idle 1.05 % | - |
| VA saw | 1 | 427.9 | 49 | 208.4 | 1.00 % | 16 (cap) |
| VA pulse + tri, double | 1 | 551.7 | 38 | 332.3 | 1.60 % | 16 (cap) |
| VA saw, SHAPE 30 % | 1 | 526.2 | 40 | 306.8 | 1.47 % | 16 (cap) |
| VA sine, SHAPE 15 % | 1 | 546.4 | 38 | 327.0 | 1.57 % | 16 (cap) |
| VA saw, hard sync | 1 | 503.8 | 41 | 284.3 | 1.36 % | 16 (cap) |
| VA saw, FM config | 1 | 491.9 | 42 | 272.4 | 1.31 % | 16 (cap) |
| VA saw, unison 7 | 1 | 884.0 | 24 | 664.6 | 3.19 % | 16 (cap) |
| FM 4 ops (algo 1), sine | 1 | 660.7 | 32 | 441.2 | 2.12 % | 16 (cap) |
| FM 6 ops (algo 15), sine | 1 | 765.5 | 27 | 546.1 | 2.62 % | 16 (cap) |
| FM 6 ops (algo 15), morph 0.4 | 1 | 1037.2 | 20 | 817.8 | 3.93 % | 16 (cap) |
| Wavetable (frame blend) | 1 | 378.2 | 55 | 158.8 | 0.76 % | 16 (cap) |
| Sampler (loop, crossfade) | 1 | 484.1 | 43 | 264.7 | 1.27 % | 16 (cap) |
| Sampler (loop, stereo sample) | 1 | 592.9 | 35 | 373.4 | 1.79 % | 16 (cap) |
| Tape (wow/flutter/tone/hiss) | 1 | 536.0 | 39 | 316.6 | 1.52 % | 16 (cap) |
| Tape, stereo sample | 1 | 609.0 | 34 | 389.6 | 1.87 % | 16 (cap) |
| Granular (60/s x 200 ms) | 1 | 2269.0 | 9 | 2049.5 | 9.84 % | 7 |
| Granular (200/s x 500 ms, 32 grains) | 1 | 5331.6 | 4 | 5112.2 | 24.54 % | 3 |
| VOICE (vowel a, vibrato) | 1 | 545.5 | 38 | 326.1 | 1.57 % | 16 (cap) |
| VECTOR centre (4 corners) | 1 | 643.5 | 32 | 424.0 | 2.04 % | 16 (cap) |
| VECTOR at corner A (1 corner) | 1 | 408.2 | 51 | 188.7 | 0.91 % | 16 (cap) |
| VECTOR centre, SHAPE 30 % on 4 corners | 1 | 935.9 | 22 | 716.4 | 3.44 % | 16 (cap) |
| VECTOR path (4 points, loop) | 1 | 650.4 | 32 | 431.0 | 2.07 % | 16 (cap) |
| WEST default (FOLD 0.35, 4 stages) | 1 | 948.0 | 22 | 728.5 | 3.50 % | 16 (cap) |
| WEST FOLD 0 | 1 | 938.1 | 22 | 718.7 | 3.45 % | 16 (cap) |
| WEST FOLD 1, 6 stages | 1 | 946.2 | 22 | 726.7 | 3.49 % | 16 (cap) |
| WEST FOLD 1, 6 stages, FM 0.5 + AM 0.5 | 1 | 1026.9 | 20 | 807.5 | 3.88 % | 16 (cap) |
| WEST saw (SHAPE 1), FOLD 1, 6 stages, FM + AM | 1 | 1110.6 | 19 | 891.1 | 4.28 % | 16 (cap) |
| MODAL 8 modes, mallet | 1 | 500.8 | 42 | 281.4 | 1.35 % | 16 (cap) |
| MODAL 16 modes, mallet (default) | 1 | 631.9 | 33 | 412.5 | 1.98 % | 16 (cap) |
| MODAL 24 modes, mallet | 1 | 763.9 | 27 | 544.5 | 2.61 % | 16 (cap) |
| MODAL 32 modes, mallet | 1 | 886.7 | 23 | 667.3 | 3.20 % | 16 (cap) |
| MODAL 16 modes, mono (SPACE 0) | 1 | 568.2 | 37 | 348.8 | 1.67 % | 16 (cap) |
| MODAL 32 modes, mono (SPACE 0) | 1 | 769.3 | 27 | 549.9 | 2.64 % | 16 (cap) |
| MODAL 16 modes, noise | 1 | 631.5 | 33 | 412.1 | 1.98 % | 16 (cap) |
| MODAL 16 modes, bow | 1 | 702.9 | 30 | 483.5 | 2.32 % | 16 (cap) |
| MODAL 32 modes, bow | 1 | 970.5 | 21 | 751.1 | 3.61 % | 16 (cap) |
| MODAL 32 modes, mallet, PIANO (v0.99.18; measured with the row above it re-run: STRING 1121.1, PIANO 1125.9 ns / sample, the same) | 1 | 1125.9 | 19 | - | - | 16 (cap) |
| VOCODER 8 bands, 1 voice | 1 | 1569.0 | 13 | 1349.6 | 6.48 % | 11 |
| VOCODER 12 bands, 1 voice | 1 | 2069.1 | 10 | 1849.6 | 8.88 % | 8 |
| VOCODER 16 bands, 1 voice (default) | 1 | 2568.9 | 8 | 2349.4 | 11.28 % | 6 |
| VOCODER 20 bands, 1 voice | 1 | 3073.5 | 7 | 2854.0 | 13.70 % | 5 |
| VOCODER 16 bands, 4 voices | 4 | 3050.1 | 7 | 707.7 | 3.40 % | 16 (cap) |
| VOCODER 16 bands, 8 voices | 8 | 3688.7 | 6 | 433.7 | 2.08 % | 16 (cap) |
| VOCODER 20 bands, 8 voices | 8 | 4192.8 | 5 | 496.7 | 2.38 % | 16 (cap) |
| VOCODER 16 bands, 8 voices, UNISON 4 | 8 | 4781.6 | 4 | 570.3 | 2.74 % | 16 (cap) |
| VOCODER 16 bands, 8 voices, Filter in SLOT 1 (once) | 8 | 3835.2 | 5 | 452.0 | 2.17 % | 16 (cap) |
| VOCODER 16 bands listening to CH B (VA saw), 4 voices | 4 | 3851.1 | 5 | 907.9 | 4.36 % | 16 (cap) |
| VOICE (breath 0.5, jitter 1, vowel LFO) | 1 | 577.7 | 36 | 358.3 | 1.72 % | 16 (cap) |
| VOICE lyrics (held note, vowel) | 1 | 592.5 | 35 | 373.1 | 1.79 % | 16 (cap) |
| VOICE no lyrics, ARP 1/32 240 BPM (reference) | 1 | 2619.9 | 8 | 2400.4 | 11.52 % | 6 |
| VOICE lyrics, ARP 1/32 240 BPM (consonants) | 1 | 3296.4 | 6 | 3077.0 | 14.77 % | 5 |
| VA saw + filter lp12 | 1 | 519.1 | 40 | 299.6 | 1.44 % | 16 (cap) |
| VA saw + filter lp24 | 1 | 570.1 | 37 | 350.7 | 1.68 % | 16 (cap) |
| VA saw + filter ladder24 | 1 | 595.7 | 35 | 376.2 | 1.81 % | 16 (cap) |
| VA saw + comb | 1 | 541.4 | 38 | 322.0 | 1.55 % | 16 (cap) |
| VA saw + formant | 1 | 549.0 | 38 | 329.6 | 1.58 % | 16 (cap) |
| VA saw + ring | 1 | 501.2 | 42 | 281.8 | 1.35 % | 16 (cap) |
| VA saw + shaper | 1 | 510.3 | 41 | 290.8 | 1.40 % | 16 (cap) |
| VA saw + lp24 + 4 LFOs | 1 | 606.3 | 34 | 386.9 | 1.86 % | 16 (cap) |
| 3 ch VA + lp24 + 16 env + 16 slots | 1 | 1288.7 | 16 | 1069.3 | 5.13 % | 14 |
| 16 voices x 3 ch VA + lp24 + 16 env + 16 slots | 16 | 12007.1 | 2 | 736.7 | 3.54 % | 16 (cap) |
| 3 ch va + lp24 + 16 env + 16 slots | 3 | 5981.4 | 3 | 1920.7 | 9.22 % | 8 |
| 3 ch fm + lp24 + 16 env + 16 slots | 3 | 8920.0 | 2 | 2900.2 | 13.92 % | 5 |
| 3 ch wavetable + lp24 + 16 env + 16 slots | 3 | 2968.9 | 7 | 916.5 | 4.40 % | 16 (cap) |
| 3 ch additive + lp24 + 16 env + 16 slots | 3 | 6524.3 | 3 | 2101.6 | 10.09 % | 7 |
| 3 ch granular + lp24 + 16 env + 16 slots | 3 | 13987.5 | 1 | 4589.3 | 22.03 % | 3 |
| 3 ch sampler + lp24 + 16 env + 16 slots | 3 | 3958.5 | 5 | 1246.4 | 5.98 % | 12 |
| 3 ch tape + lp24 + 16 env + 16 slots | 3 | 3633.3 | 6 | 1138.0 | 5.46 % | 13 |
| 3 ch imagesynth + lp24 + 16 env + 16 slots | 3 | 7378.0 | 3 | 2386.2 | 11.45 % | 6 |
| 3 ch voice + lp24 + 16 env + 16 slots | 3 | 4487.0 | 5 | 1422.5 | 6.83 % | 10 |
| 3 ch vector + lp24 + 16 env + 16 slots | 3 | 5366.4 | 4 | 1715.7 | 8.24 % | 8 |
| 3 ch west + lp24 + 16 env + 16 slots | 3 | 8116.1 | 3 | 2632.2 | 12.63 % | 5 |
| 3 ch modal + lp24 + 16 env + 16 slots | 3 | 5453.9 | 4 | 1744.8 | 8.38 % | 8 |
| 3 ch vocoder + lp24 + 16 env + 16 slots | 3 | 8921.3 | 2 | 2900.6 | 13.92 % | 5 |
| mix: VA + FM + Granular | 3 | 9825.8 | 2 | 3202.1 | 15.37 % | 4 |
| mix: Additive 64 + Sampler + Tape | 3 | 4325.7 | 5 | 1368.8 | 6.57 % | 11 |
| VA + Image Filter 48 bands (per channel) | 1 | 3182.5 | 7 | 2963.1 | 14.22 % | 5 |
| FX drive (mix 0.5) + VA saw | 1 | 581.0 | 36 | 361.5 | 1.74 % | 16 (cap) |
| FX crush (mix 0.5) + VA saw | 1 | 505.5 | 41 | 286.1 | 1.37 % | 16 (cap) |
| FX chorus (mix 0.5) + VA saw | 1 | 560.3 | 37 | 340.9 | 1.64 % | 16 (cap) |
| FX tape (mix 0.5) + VA saw | 1 | 1049.9 | 20 | 830.5 | 3.99 % | 16 (cap) |
| FX multicomb (mix 0.5) + VA saw | 1 | 746.5 | 28 | 527.1 | 2.53 % | 16 (cap) |
| FX delay (mix 0.5) + VA saw | 1 | 570.9 | 36 | 351.5 | 1.69 % | 16 (cap) |
| FX reverb (mix 0.5) + VA saw | 1 | 1328.0 | 16 | 1108.5 | 5.32 % | 13 |
| Speaker path + VA saw (v0.98.3.1; measured apart, see below) | 1 | 657.0 | 32 | 437.6 | 1.09 % above VA saw | 16 (cap) |
| Speaker path with SPEAKER EQ + VA saw (v0.98.3.1) | 1 | 656.3 | 32 | 436.9 | 1.09 % above VA saw | 16 (cap) |
| 4 keys VA + lp24 (no ARP / GLITCH) | 4 | 1599.1 | 13 | 344.9 | 1.66 % | 16 (cap) |
| 4 keys VA + lp24, ARP up 1/32, gate 80 | 4 | 1624.4 | 13 | 351.2 | 1.69 % | 16 (cap) |
| 4 keys VA + lp24, ARP 1/32 + ARP glitch random 100 % | 4 | 1832.6 | 11 | 403.3 | 1.94 % | 16 (cap) |
| 4 keys VA + lp24, GLITCH buffer 100 % (1/32T) | 4 | 1633.6 | 13 | 353.5 | 1.70 % | 16 (cap) |
| 4 keys VA + lp24, GLITCH Chaos wild 100 % (1/32T) | 4 | 1753.5 | 12 | 383.5 | 1.84 % | 16 (cap) |
| 16 voices x 3 ch FM 6 ops | 16 | 14544.4 | 1 | 895.3 | 4.30 % | 16 (cap) |

## Voice limit model

Since v0.4 the voice count of a patch comes from the summed CPU cost of its channels
(`estimateVoices()`, coefficients from `og_bench --calibrate`, see `engine/core/cpu_cost.h`).
The table compares the model with the measurement (per voice, ns per sample on this machine)
and shows the voice count the model gives at 48 kHz (since v0.98.2 the coefficients are the
CardputerZero's, governor performance: the comparison holds when og_bench runs on the device).
The estimate includes the safety margin `kModelMargin` (x1.15), so "error" around
+15 % means the model itself matched the measurement.

| case | estimated ns / voice | measured ns / voice | error | voices (model) |
|---|---|---|---|---|
| VA saw | 232.9 | 208.4 | +12 % | 16 (cap) |
| VA pulse + tri, double | 310.5 | 332.3 | -7 % | 16 (cap) |
| VA saw, SHAPE 30 % | 346.1 | 306.8 | +13 % | 16 (cap) |
| VA sine, SHAPE 15 % | 346.1 | 327.0 | +6 % | 16 (cap) |
| VA saw, hard sync | 310.5 | 284.3 | +9 % | 16 (cap) |
| VA saw, FM config | 310.5 | 272.4 | +14 % | 16 (cap) |
| VA saw, unison 7 | 755.9 | 664.6 | +14 % | 16 (cap) |
| FM 4 ops (algo 1), sine | 468.6 | 441.2 | +6 % | 16 (cap) |
| FM 6 ops (algo 15), sine | 570.3 | 546.1 | +4 % | 16 (cap) |
| FM 6 ops (algo 15), morph 0.4 | 767.6 | 817.8 | -6 % | 16 (cap) |
| Wavetable (frame blend) | 177.3 | 158.8 | +12 % | 16 (cap) |
| Sampler (loop, crossfade) | 298.3 | 264.7 | +13 % | 16 (cap) |
| Sampler (loop, stereo sample) | 420.3 | 373.4 | +13 % | 16 (cap) |
| Tape (wow/flutter/tone/hiss) | 595.6 | 316.6 | +88 % | 16 (cap) |
| Tape, stereo sample | 757.4 | 389.6 | +94 % | 16 (cap) |
| Granular (60/s x 200 ms) | 1892.9 | 2049.5 | -8 % | 7 |
| Granular (200/s x 500 ms, 32 grains) | 4294.2 | 5112.2 | -16 % | 3 |
| VOICE (vowel a, vibrato) | 366.6 | 326.1 | +12 % | 11 |
| VECTOR centre (4 corners) | 479.4 | 424.0 | +13 % | 16 (cap) |
| VECTOR at corner A (1 corner) | 479.4 | 188.7 | +154 % | 16 (cap) |
| VECTOR centre, SHAPE 30 % on 4 corners | 733.0 | 716.4 | +2 % | 16 (cap) |
| VECTOR path (4 points, loop) | 479.4 | 431.0 | +11 % | 16 (cap) |
| WEST default (FOLD 0.35, 4 stages) | 830.2 | 728.5 | +14 % | 16 (cap) |
| WEST FOLD 0 | 830.2 | 718.7 | +16 % | 16 (cap) |
| WEST FOLD 1, 6 stages | 830.2 | 726.7 | +14 % | 16 (cap) |
| WEST FOLD 1, 6 stages, FM 0.5 + AM 0.5 | 922.4 | 807.5 | +14 % | 15 |
| WEST saw (SHAPE 1), FOLD 1, 6 stages, FM + AM | 1009.8 | 891.1 | +13 % | 14 |
| MODAL 8 modes, mallet | 314.8 | 281.4 | +12 % | 16 (cap) |
| MODAL 16 modes, mallet (default) | 463.2 | 412.5 | +12 % | 16 (cap) |
| MODAL 24 modes, mallet | 611.6 | 544.5 | +12 % | 16 (cap) |
| MODAL 32 modes, mallet | 760.0 | 667.3 | +14 % | 16 (cap) |
| MODAL 16 modes, mono (SPACE 0) | 391.9 | 348.8 | +12 % | 16 (cap) |
| MODAL 32 modes, mono (SPACE 0) | 625.1 | 549.9 | +14 % | 16 (cap) |
| MODAL 16 modes, noise | 463.2 | 412.1 | +12 % | 16 (cap) |
| MODAL 16 modes, bow | 544.0 | 483.5 | +13 % | 16 (cap) |
| MODAL 32 modes, bow | 856.2 | 751.1 | +14 % | 15 |
| VOICE (breath 0.5, jitter 1, vowel LFO) | 401.9 | 358.3 | +12 % | 10 |
| VOICE lyrics (held note, vowel) | 472.8 | 373.1 | +27 % | 10 |
| VOICE no lyrics, ARP 1/32 240 BPM (reference) | 366.6 | 2400.4 | -85 % | 11 |
| VOICE lyrics, ARP 1/32 240 BPM (consonants) | 472.8 | 3077.0 | -85 % | 10 |
| VA saw + filter lp12 | 396.8 | 299.6 | +32 % | 16 (cap) |
| VA saw + filter lp24 | 396.8 | 350.7 | +13 % | 16 (cap) |
| VA saw + filter ladder24 | 425.4 | 376.2 | +13 % | 16 (cap) |
| VA saw + comb | 367.3 | 322.0 | +14 % | 16 (cap) |
| VA saw + formant | 366.2 | 329.6 | +11 % | 16 (cap) |
| VA saw + ring | 314.9 | 281.8 | +12 % | 16 (cap) |
| VA saw + shaper | 332.1 | 290.8 | +14 % | 16 (cap) |
| VA saw + lp24 + 4 LFOs | 432.0 | 386.9 | +12 % | 16 (cap) |
| 3 ch VA + lp24 + 16 env + 16 slots | 1196.0 | 1069.3 | +12 % | 11 |
| 16 voices x 3 ch VA + lp24 + 16 env + 16 slots | 1196.0 | 1071.6 | +12 % | 11 |
| 3 ch va + lp24 + 16 env + 16 slots | 2210.7 | 1920.7 | +15 % | 6 |
| 3 ch fm + lp24 + 16 env + 16 slots | 2800.3 | 2900.2 | -3 % | 5 |
| 3 ch wavetable + lp24 + 16 env + 16 slots | 1029.4 | 916.5 | +12 % | 12 |
| 3 ch additive + lp24 + 16 env + 16 slots | 2355.7 | 2101.6 | +12 % | 5 |
| 3 ch granular + lp24 + 16 env + 16 slots | 6667.7 | 6884.0 | -3 % | 2 |
| 3 ch sampler + lp24 + 16 env + 16 slots | 1392.4 | 1246.4 | +12 % | 9 |
| 3 ch tape + lp24 + 16 env + 16 slots | 2284.2 | 1138.0 | +101 % | 6 |
| 3 ch imagesynth + lp24 + 16 env + 16 slots | 11962.8 | 7158.6 | +67 % | 1 |
| 3 ch voice + lp24 + 16 env + 16 slots | 1597.3 | 1422.5 | +12 % | 3 |
| 3 ch vector + lp24 + 16 env + 16 slots | 1935.7 | 1715.7 | +13 % | 7 |
| 3 ch west + lp24 + 16 env + 16 slots | 2988.0 | 2632.2 | +14 % | 4 |
| 3 ch modal + lp24 + 16 env + 16 slots | 2378.6 | 1744.8 | +36 % | 5 |
| mix: VA + FM + Granular | 3004.7 | 3202.1 | -6 % | 4 |
| mix: Additive 64 + Sampler + Tape | 1940.1 | 1368.8 | +42 % | 6 |
| 4 keys VA + lp24 (no ARP / GLITCH) | 396.8 | 344.9 | +15 % | 16 (cap) |
| 4 keys VA + lp24, ARP up 1/32, gate 80 | 396.8 | 351.2 | +13 % | 16 (cap) |
| 4 keys VA + lp24, ARP 1/32 + ARP glitch random 100 % | 396.8 | 403.3 | -2 % | 16 (cap) |
| 4 keys VA + lp24, GLITCH buffer 100 % (1/32T) | 396.8 | 353.5 | +12 % | 16 (cap) |
| 4 keys VA + lp24, GLITCH Chaos wild 100 % (1/32T) | 396.8 | 383.5 | +3 % | 16 (cap) |
| 16 voices x 3 ch FM 6 ops | 2239.9 | 2387.5 | -6 % | 6 |

Paid once (channel-level slots per channel, master FX per patch), measured as the difference to "VA saw":

| case | estimated ns | measured ns | error |
|---|---|---|---|
| VOCODER 8 bands, 1 voice | 1363.6 | 1141.2 | +19 % |
| VOCODER 12 bands, 1 voice | 1940.4 | 1641.2 | +18 % |
| VOCODER 16 bands, 1 voice (default) | 2517.2 | 2141.0 | +18 % |
| VOCODER 20 bands, 1 voice | 3094.1 | 2645.6 | +17 % |
| VOCODER 16 bands, 4 voices | 2517.2 | 2622.2 | -4 % |
| VOCODER 16 bands, 8 voices | 2517.2 | 3260.9 | -23 % |
| VOCODER 20 bands, 8 voices | 3094.1 | 3764.9 | -18 % |
| VOCODER 16 bands, 8 voices, UNISON 4 | 2517.2 | 4353.8 | -42 % |
| VOCODER 16 bands, 8 voices, Filter in SLOT 1 (once) | 2681.1 | 3407.3 | -21 % |
| VOCODER 16 bands listening to CH B (VA saw), 4 voices | 2517.2 | 3423.3 | -26 % |
| 3 ch vocoder + lp24 + 16 env + 16 slots | 8043.3 | 8493.4 | -5 % |
| VA + Image Filter 48 bands (per channel) | 3169.1 | 2754.6 | +15 % |
| FX drive (mix 0.5) + VA saw | 149.0 | 153.1 | -3 % |
| FX crush (mix 0.5) + VA saw | 75.4 | 77.6 | -3 % |
| FX chorus (mix 0.5) + VA saw | 132.1 | 132.4 | -0 % |
| FX tape (mix 0.5) + VA saw | 610.4 | 622.0 | -2 % |
| FX multicomb (mix 0.5) + VA saw | 324.5 | 318.6 | +2 % |
| FX delay (mix 0.5) + VA saw | 142.7 | 143.0 | -0 % |
| FX reverb (mix 0.5) + VA saw | 920.4 | 900.1 | +2 % |

## Patch morph (v0.97.1.4)

The whole engine (`Engine::process`, master FX included) with 8 voices held, ns per output
sample; best of 5 x 1 s. "morphing" runs a 60 s morph during the measurement
(every continuous value of the patch moves; the voices' copies are updated every block of 128). "start block" is the one process() call in which the morph starts (its values
collected, every sounding voice updated), against an ordinary block.

| case | steady ns / sample | morphing ns / sample | extra | ordinary block us | start block us |
|---|---|---|---|---|---|
| VA -> VA | 4943.1 | 4972.7 | +0.6 % | 632.7 | 693.0 |
| FM -> FM | 5873.2 | 6002.5 | +2.2 % | 751.8 | 829.4 |
| VA -> FM (A fades; notes again, steady = the FM patch) | 6735.6 | 6737.5 | +0.0 % | 862.2 | 610.5 |

Memory kept by a morph: the prepared resources (samples / tapes at every level, images)
of factory patches. While a morph runs and while notes started before it sound, the old
patch's resources stay next to the new one's (up to 4 old patches; a fifth stops the
oldest one's voices). The morph's own state is reserved once (8192 values, 192 KB).

| patch | resources |
|---|---|
| 01_VA_Warm_Pad.json | 0.0 MB |
| 05_Wavetable_Motion_Pad.json | 0.0 MB |
| 08_Sampler_Soft_Keys.json | 3.1 MB |
| 09_Tape_Flute.json | 35.8 MB |
| 10_ImageSynth_Ruins.json | 2.0 MB |
| 18_Vocoder_Robot_Choir.json | 0.0 MB |

## Recommended voices per mode (v0.98.2)

Each synthesis mode with its default values on one channel (no slot, no master FX). "model": the voices
`estimateVoices()` allows (budget 75 % of the period, at most 16); then that many notes are played at once
and every `process()` call of 128 frames (2666 us) is timed: the call in which they start ("note on"), and 2 s of them
sounding (mean, worst; the worst of 3 runs). Pass: every call under 100 % of the period.

"model voices": what fits while they sound / when they all start in one call (the smaller is used); "model
us": the estimate of that many voices sounding and of the call in which they start (margin included).

| mode | model voices | model us (steady / note on) | note on us | steady mean us | steady worst us | worst / period |
|---|---|---|---|---|---|---|
| va | 16 (16 / 16) | 505 / 623 | 543 | 454 | 686 | 26 % |
| fm | 16 (16 / 16) | 988 / 1142 | 1214 | 881 | 1032 | 46 % |
| wavetable | 16 (16 / 16) | 391 / 498 | 379 | 307 | 361 | 14 % |
| additive | 16 (16 / 16) | 1297 / 1768 | 1733 | 1100 | 1468 | 65 % |
| granular | 16 (16 / 16) | 1420 / 1560 | 717 | 1060 | 1306 | 49 % |
| sampler | 16 (16 / 16) | 889 / 1010 | 677 | 447 | 666 | 25 % |
| tape | 16 (16 / 16) | 1579 / 1579 | 365 | 993 | 1438 | 54 % |
| imagesynth | 3 (4 / 3) | 1433 / 1560 | 1042 | 831 | 1006 | 39 % |
| voice | 11 (16 / 11) | 544 / 1986 | 2117 | 492 | 681 | 79 % |
| vector | 16 (16 / 16) | 1010 / 1139 | 1002 | 899 | 1038 | 39 % |
| west | 16 (16 / 16) | 1728 / 1842 | 1726 | 1521 | 1730 | 65 % |
| modal | 16 (16 / 16) | 977 / 1325 | 1156 | 866 | 1218 | 46 % |
| vocoder | 16 (16 / 16) | 727 / 838 | 718 | 647 | 817 | 31 % |

## Worst process() call (v0.98.0)

The factory patches (`~/ORIGENESIS/Patches`) with a chord of 4 notes; every `Engine::process()` call is
timed on its own, for blocks of 128 and 256 frames (2667 / 5333 us at 48 kHz). "steady": 2 s after the
chord started (mean, 99th percentile, worst call; the worst of 2 runs). "note on": the call in which the
4 notes start. "switch": the call in which the same patch, prepared again, is handed over while the chord
sounds. "morph start": the call in which a 2 s morph to it starts. No audio thread, nothing else running.
v0.98.2: "voices": the patch's VOICES / what the estimate allows; "model us": the estimate of the chord's
call (margin x 1.15 included), to compare with the steady mean.

| patch | block | voices | model us | steady mean us | p99 us | worst us | worst / period | note on us | switch us | morph start us |
|---|---|---|---|---|---|---|---|---|---|---|
| 01_VA_Warm_Pad.json | 128 | 8 / 14 | 633 | 593 | 653 | 671 | 25 % | 631 | 604 | 225 |
| 01_VA_Warm_Pad.json | 256 | 8 / 14 | 1266 | 1181 | 1253 | 1388 | 26 % | 1269 | 1228 | 397 |
| 02_VA_Acid_Bass.json | 128 | 1 / 31 | 120 | 117 | 143 | 185 | 7 % | 179 | 125 | 114 |
| 02_VA_Acid_Bass.json | 256 | 1 / 31 | 241 | 231 | 287 | 306 | 6 % | 279 | 272 | 177 |
| 03_FM_Electric_Piano.json | 128 | 8 / 25 | 409 | 410 | 505 | 579 | 22 % | 748 | 414 | 221 |
| 03_FM_Electric_Piano.json | 256 | 8 / 25 | 819 | 790 | 851 | 876 | 16 % | 921 | 898 | 381 |
| 04_FM_Glass_Bells.json | 128 | 8 / 21 | 463 | 460 | 528 | 706 | 26 % | 585 | 495 | 224 |
| 04_FM_Glass_Bells.json | 256 | 8 / 21 | 926 | 907 | 991 | 1010 | 19 % | 1010 | 969 | 389 |
| 05_Wavetable_Motion_Pad.json | 128 | 8 / 23 | 421 | 391 | 468 | 545 | 20 % | 443 | 515 | 287 |
| 05_Wavetable_Motion_Pad.json | 256 | 8 / 23 | 842 | 780 | 859 | 876 | 16 % | 852 | 923 | 483 |
| 06_Additive_Morph_Organ.json | 128 | 8 / 12 | 669 | 642 | 750 | 789 | 30 % | 792 | 644 | 283 |
| 06_Additive_Morph_Organ.json | 256 | 8 / 12 | 1338 | 1254 | 1363 | 1445 | 27 % | 1425 | 1296 | 517 |
| 07_Granular_Voice_Cloud.json | 128 | 4 / 11 | 751 | 788 | 952 | 1012 | 38 % | 368 | 908 | 244 |
| 07_Granular_Voice_Cloud.json | 256 | 4 / 11 | 1502 | 1550 | 1713 | 1761 | 33 % | 642 | 1643 | 427 |
| 08_Sampler_Soft_Keys.json | 128 | 8 / 29 | 378 | 302 | 353 | 422 | 16 % | 356 | 385 | 274 |
| 08_Sampler_Soft_Keys.json | 256 | 8 / 29 | 756 | 595 | 684 | 718 | 13 % | 661 | 725 | 452 |
| 09_Tape_Flute.json | 128 | 10 / 19 | 534 | 478 | 536 | 586 | 22 % | 279 | 1233 | 826 |
| 09_Tape_Flute.json | 256 | 10 / 19 | 1067 | 949 | 1009 | 1045 | 20 % | 474 | 1186 | 435 |
| 10_ImageSynth_Ruins.json | 128 | 3 / 4 | 1391 | 1203 | 1602 | 1935 | 73 % | 11668 | 1314 | 268 |
| 10_ImageSynth_Ruins.json | 256 | 3 / 4 | 2782 | 2403 | 3255 | 3499 | 66 % | 2618 | 2506 | 499 |
| 11_ImageFilter_Rhythm_Pad.json | 128 | 6 / 17 | 849 | 790 | 864 | 910 | 34 % | 938 | 898 | 652 |
| 11_ImageFilter_Rhythm_Pad.json | 256 | 6 / 17 | 1699 | 1572 | 1676 | 1759 | 33 % | 1687 | 1708 | 1207 |
| 12_Vector_Tilt_Pad.json | 128 | 8 / 17 | 545 | 541 | 650 | 712 | 27 % | 584 | 540 | 224 |
| 12_Vector_Tilt_Pad.json | 256 | 8 / 17 | 1089 | 1057 | 1125 | 1197 | 22 % | 1125 | 1083 | 389 |
| 13_Vector_Path_Bells.json | 128 | 8 / 22 | 453 | 452 | 503 | 524 | 20 % | 536 | 499 | 254 |
| 13_Vector_Path_Bells.json | 256 | 8 / 22 | 906 | 895 | 977 | 1182 | 22 % | 976 | 905 | 402 |
| 14_West_Tilt_Metal.json | 128 | 6 / 14 | 641 | 606 | 696 | 751 | 28 % | 809 | 691 | 292 |
| 14_West_Tilt_Metal.json | 256 | 6 / 14 | 1282 | 1193 | 1270 | 1433 | 27 % | 1240 | 1229 | 410 |
| 15_West_Wood_Pong.json | 128 | 8 / 13 | 663 | 617 | 671 | 734 | 28 % | 657 | 635 | 201 |
| 15_West_Wood_Pong.json | 256 | 8 / 13 | 1326 | 1243 | 1393 | 1435 | 27 % | 1321 | 1295 | 342 |
| 16_Modal_Tilt_Bell.json | 128 | 8 / 18 | 459 | 439 | 490 | 638 | 24 % | 540 | 453 | 199 |
| 16_Modal_Tilt_Bell.json | 256 | 8 / 18 | 918 | 871 | 941 | 947 | 18 % | 984 | 919 | 361 |
| 17_Modal_Glass_Bow.json | 128 | 8 / 20 | 429 | 408 | 460 | 574 | 22 % | 492 | 436 | 195 |
| 17_Modal_Glass_Bow.json | 256 | 8 / 20 | 858 | 807 | 857 | 950 | 18 % | 942 | 815 | 343 |
| 18_Vocoder_Robot_Choir.json | 128 | 6 / 6 | 832 | 781 | 927 | 979 | 37 % | 7742 | 785 | 513 |
| 18_Vocoder_Robot_Choir.json | 256 | 6 / 6 | 1664 | 1529 | 1603 | 1649 | 31 % | 1851 | 1536 | 974 |
| 19_Vocoder_Mic_Talk.json | 128 | 6 / 34 | 633 | 614 | 667 | 774 | 29 % | 675 | 624 | 546 |
| 19_Vocoder_Mic_Talk.json | 256 | 6 / 34 | 1266 | 1238 | 1400 | 1415 | 27 % | 1310 | 1249 | 1003 |

## Image develop (v0.76)

Time of one develop run (`ImageDeveloper::run`, off the audio thread) on a picture-like
image of 128 rows; best of 5 x 20 runs. CM0 = this machine's time x 1 (1 since v0.98.2: run on the device). The last column is the share of one CM0 core needed to develop
30 times per second (future modulation, SPEC 11.1); over 100 % means 30 / s is not possible.
Settings whose develop changes nothing are skipped (0 ms).

| items | columns | PC ms / run | CM0 ms / run (est.) | CM0 core at 30 / s |
|---|---|---|---|---|
| crop / flip only | 320 | 3.37 | 3.4 | 10 % |
| white balance + exposure | 320 | 18.09 | 18.1 | 54 % |
| tone (contrast, highlights, shadows, whites, blacks) | 320 | 15.09 | 15.1 | 45 % |
| tone curve | 320 | 7.45 | 7.5 | 22 % |
| texture + clarity + dehaze | 320 | 41.76 | 41.8 | 125 % |
| vibrance + saturation | 320 | 7.25 | 7.2 | 22 % |
| noise reduction (luminance + colour) | 320 | 58.30 | 58.3 | 175 % |
| sharpen (with masking) | 320 | 17.90 | 17.9 | 54 % |
| blur 50 | 320 | 35.89 | 35.9 | 108 % |
| vignette + grain | 320 | 15.98 | 16.0 | 48 % |
| **every item** | 320 | 190.99 | 191.0 | 573 % |
| crop / flip only | 1024 | 11.01 | 11.0 | 33 % |
| white balance + exposure | 1024 | 57.33 | 57.3 | 172 % |
| tone (contrast, highlights, shadows, whites, blacks) | 1024 | 47.96 | 48.0 | 144 % |
| tone curve | 1024 | 23.45 | 23.4 | 70 % |
| texture + clarity + dehaze | 1024 | 134.05 | 134.1 | 402 % |
| vibrance + saturation | 1024 | 23.04 | 23.0 | 69 % |
| noise reduction (luminance + colour) | 1024 | 190.34 | 190.3 | 571 % |
| sharpen (with masking) | 1024 | 59.38 | 59.4 | 178 % |
| blur 50 | 1024 | 114.01 | 114.0 | 342 % |
| vignette + grain | 1024 | 50.79 | 50.8 | 152 % |
| **every item** | 1024 | 614.95 | 614.9 | 1845 % |

## Web PAINT (v0.99.4)

One stroke sent from the browser: the changed rectangle (32 painted columns x 128 rows) goes into
the picture and its grid columns are rebuilt (`ImageGrid::rebuildColumns`, a copy of the last
grid first: the playing one is never changed), against building the whole grid again; then the
develop when the slot's settings are not identity (white balance + exposure, tone curve). Saving:
the PNG written (`encodePaintPng`), and read back and built (`loadImageFile` + `build`). On the
HTTP worker, off the audio thread; best of 5 x 20 runs, ms (`og_bench --paint`, on the device).

| columns | file | stroke: rect rebuild | stroke: full rebuild | + develop (WB + exposure + curve) | save: PNG encode | read + build | PNG KB |
|---|---|---|---|---|---|---|---|
| 256 | 256 x 128 | 2.811 | 18.760 | 17.95 | 10.81 | 20.72 | 10 |
| 1024 | 1024 x 512 | 4.228 | 75.044 | 71.24 | 267.94 | 181.09 | 72 |

## Image Filter CURVE (v0.99.7)

SOURCE IMAGE against SOURCE CURVE (48 bands, one VA voice, per channel). A still line works the
band gains out once; with a mono LFO on SHIFT they are worked out again every control period.
On the device: `og_bench --only "Image Filter" --table-only --seconds 5 --repeats 5`, SCHED_FIFO
20 on core 3, governor `performance` (`scripts/agent/bench.sh --governor-performance`), two runs
within 0.1 %. The share is of one core at 48 kHz (20 833 ns a sample), the VA voice and the
engine included. The PC column (Windows, MinGW gcc 13, Release) is for comparison.

| case | device ns / sample | share of a core | PC ns / sample |
|---|---|---|---|
| VA + Image Filter 48 bands (IMAGE, white picture) | 3285.2 | 15.8 % | 587.6 |
| VA + Image Filter CURVE 48 bands, still line | 2493.6 (-24 %) | 12.0 % | 475.8 (-19 %) |
| VA + Image Filter CURVE, LFO on SHIFT | 2974.0 (-9 %) | 14.3 % | 609.3 (+4 %) |

## Material folders (v0.99.8)

Opening one material folder (the picker, SMP FILES, the Web editor's FILES) and the name search
of SMP > MISSING. Test folders from `scripts/agent/make_folders.py` (Samples/Maker/Pack/Drums,
Drums/Deep, Keys and Samples/Many with 3000 small WAV files) in the measurement folder of
`scripts/agent/mem.sh`: `og_bench --material --data ~/og-measure-agent/data`, median of 5, two
runs within 1 %, the page cache warm. "No index" reads every WAV header (the first opening of a
folder), "Index file" reads the folder's file in `Cache/material/`, "In memory" is every later
opening (the listing and one stat of each file). The work runs on a thread of its own; the
interface keeps drawing. The PC column (Windows, MinGW gcc 13, Release, NTFS) is for comparison.

| folder | files | device: no index | device: index file | device: in memory | PC: in memory |
|---|---:|---:|---:|---:|---:|
| Samples | 4 | 5.8 ms | 1.3 ms | 0.84 ms | 1.74 ms |
| Samples/Maker/Pack/Drums | 8 | 10.8 ms | 2.0 ms | 1.45 ms | 2.68 ms |
| Samples/Many | 3000 | 3416 ms | 408 ms | 375 ms | 795 ms |

Search by name over Samples/ (3023 entries, 4 levels): 148 ms on the device, 299 ms on the PC.
A folder link is checked with the listing's own file type on Linux (no extra call for each file):
before that change the same 3000-file folder took 399 ms in memory and the search 185 ms.

## Spectrogram export (v0.77)

Time to analyse 1 s of stereo sound (`analyzeSpectrogram`, off the audio thread, FFT 4096,
Hann window) into a picture of 128 pixel rows; best of 5. CM0 = this machine's time x 1 (1 since v0.98.2: run on the device).

| rows | columns per second | PC ms per second of sound | CM0 ms (est.) |
|---|---|---|---|
| 64 | 50 | 123.6 | 124 |
| 64 | 100 | 251.7 | 252 |
| 128 | 50 | 127.5 | 127 |
| 128 | 100 | 254.5 | 254 |

<!-- manual: kept by og_bench --out -->

## On the device (v0.98.2)

Everything above was measured on the CardputerZero itself (Cortex-A53,
governor `performance`, 1000 MHz), run as `chrt -f 20 taskset -c 3` through a
user service, the way og_zero's audio thread runs:

    systemd-run --user --pipe --wait chrt -f 20 taskset -c 3 og_bench --data ~/ORIGENESIS --out og_bench.md

Since v0.98.2 the cost coefficients of the voice estimate are the device's
own (`og_bench --calibrate` on the device; `kCm0SlowdownFactor` = 1), so the
"CM0" columns are the device's load. Run on a PC, the table is the PC's.
"Recommended voices per mode" is SPEC 5.5's recommended maximum: each mode's
defaults on one channel, as many voices as the estimate allows, played on
the device. The "note on" of a factory patch includes the first touch of
its freshly loaded material (10 Image Synth Ruins' photo, 18's VOICE), which
on a device short of memory waits for pages (SPEC 19 #109, devdocs).
The device's screens, memory and the tour's worst `process()` calls are in
[device.md](device.md).

v0.98.3.1: the speaker path (SPEC 19 #112: (L + R) / 2, the SPEAKER EQ, +3 dB, a
second limiter) measured on the device with `og_bench --only Speaker --seconds 3
--repeats 3` from an SSH shell (governor `ondemand`, no real-time priority),
with "VA saw" at 430.2 ns in the same run: +227 ns a sample, 1.09 % of a core,
the same with the EQ on or off (its filters always run, so switching it
clicks never). Paid once, only while the sound goes to the speaker.

v0.98.5: the Tape Stop (SPEC 10.3) measured on the device with `og_bench
--only "4 keys VA + lp24" --seconds 3 --repeats 3` from an SSH shell
(governor `ondemand`, no real-time priority). The two Tape Stop cases press
and let go every second (STOP / START 4 s), so it reads all the time:

| case (4 keys VA + lp24) | ns / sample | above the case without it | of a core |
|---|---|---|---|
| no ARP / GLITCH (the ring buffer written, idle) | 1621.9 | - | - |
| Tape Stop STOP reading (Hermite) | 1955.9 | +334 | 1.6 % |
| Tape Stop SPINBACK reading + low-pass | 1998.7 | +377 | 1.8 % |

Idle, the Tape Stop only writes its ring buffer: the "no ARP / GLITCH" case
was 1599.1 ns in the v0.98.2 table above and 1621.9 ns here (+23 ns, 0.1 %,
within the run-to-run spread). Memory: 2^19 frames x 2 channels x 4 bytes
= 4 MB, allocated in `prepare()`.

v0.98.8.6: samples kept as 16-bit integers (SPEC 19 #132), measured on the
device against v0.98.8.5.1, the two builds interleaved: `og_bench --only
Sampler|Tape|Granular --table-only --seconds 3 --repeats 3` three times each
as a user service (`chrt -f 20 taskset -c 3`), the best of all runs. The
whole engine, ns per output sample:

| case | v0.98.8.5.1 | v0.98.8.6 | difference |
|---|---|---|---|
| Sampler (loop, crossfade) | 504.4 | 512.9 | +8.5 (+1.7 %) |
| Sampler (loop, stereo sample) | 613.5 | 622.0 | +8.5 (+1.4 %) |
| Tape (wow/flutter/tone/hiss) | 872.0 | 881.1 | +9.1 (+1.0 %) |
| Tape, stereo sample | 1060.2 | 1065.6 | +5.4 (+0.5 %) |
| Granular (60/s x 200 ms) | 2257.8 | 2314.4 | +56.6 (+2.5 %) |
| Granular (200/s x 500 ms, 32 grains) | 5249.2 | 5406.5 | +157.3 (+3.0 %) |
| mix: Additive 64 + Sampler + Tape | 4880.1 | 4926.7 | +46.6 (+1.0 %) |
| mix: VA + FM + Granular | 9553.0 | 9717.4 | +164.4 (+1.7 %) |
| 4 keys VA + lp24, Tape Stop STOP reading (no samples) | 1938.1 | 1937.3 | -0.8 (0.0 %) |

The cost is the integer-to-float conversion of the 4 interpolation taps
(Granular: per grain). At most 0.75 % of a core per voice (Granular, 32
grains); the voice estimate's coefficients are left as they are. Memory of
the material: a quarter of before for the levels a patch needs (2 bytes a
frame instead of 4, the upper levels only where a zone reaches them):
09 Tape Flute 36.0 -> 10.3 MB, a 35-tape MK2 Flute set 25.3 MB
(devdocs/device/v0.98.8.6/).

v0.98.9: the phrase looper (SPEC 10.7, 19 #134), measured on the device as a
user service (`chrt -f 20 taskset -c 3 og_bench --only "4 keys VA + lp24"
--table-only --seconds 3 --repeats 5`):

| case (4 keys VA + lp24) | ns / sample | above the case without it | of a core |
|---|---|---|---|
| no ARP / GLITCH (looper EMPTY) | 1629.2 | - | - |
| Looper PLAY (1 s stereo loop) | 1772.3 | +143.1 | 0.69 % |
| Looper OVERDUB (FEEDBACK 80 %, consolidation + waveform update) | 2094.7 | +465.5 | 2.23 % |

Paid once (after the master FX and GLITCH, before Tape Stop and the limiter),
independent of voice count; while `EMPTY` it returns at once and changes
nothing. Memory: 2 planes x 30 s x 48000 x 2 ch x 2 bytes (Q1.14 `int16_t`) =
11.0 MiB (+11,256 KB in `Engine::memoryRanges()`), allocated and page-touched
once on the app thread when the looper is first used (`Engine::ensureLooper()`).
Under an 80 MB memory-pressure process (`MemAvailable` down to 34 - 42 MB),
allocating the looper while voices play, recording, overdubbing, undoing and
saving WAV produced 0 underruns and 0 calls over 75 % of the 2.67 ms period
(worst `process()` call 0.78 - 1.79 ms, 0 page faults; devdocs/device/v0.98.9/).

v0.98.9.1: overdubbing a 30 s loop again before the background consolidation
of the previous overdub had finished copied the rest of it in one call. Now the
previous overdub's copy goes on in the background (64x real time), the planes
are swapped at once, and a third punch-in in that time waits for it (256x,
0.12 s at most). Measured on the device (`og_bench --looper-burst --repeats 3`,
4 keys VA + lp24 sounding, every 128-frame call timed; period 2667 us):

| case | v0.98.9 worst call | v0.98.9.1 worst call |
|---|---|---|
| re-OVERDUB 0.5 s after the first punch-in | 10432 us (391 %) | 726 us (27 %) |
| three punch-ins 0.5 s apart | 10501 us (394 %) | 728 us (27 %) |
| UNDO, then re-OVERDUB at once | 527 us (20 %) | 559 us (21 %) |
| re-OVERDUB 3 s after the first punch-in (reference) | 607 us (23 %) | 555 us (21 %) |

The per-sample cost is unchanged: PLAY 1781.2 ns / sample (+142.0, 0.68 %),
OVERDUB 2101.2 (+462.0, 2.22 %) over 1639.2 without it. The 80 MB pressure run
(`scripts/agent/mem.sh run looper80 80 looper`, WAV now copied on the worker
thread) gave 0 underruns, worst call 1664 us, 0 page faults
(devdocs/device/v0.98.9.1/).

v0.98.9.2: looper metronome click (`clickLimiter_` kept warm while `CLICK != OFF`
or during `COUNT-IN`) and 0.30 s Q1.14 preroll ring (filled while the looper is
allocated and `QUANTIZE != OFF`), measured on the device (`scripts/agent/bench.sh`,
`chrt -f 20 taskset -c 3`, 3 s x 5 interleaved):

| case (4 keys VA + lp24) | ns / sample | above no ARP / GLITCH | of a core |
|---|---|---|---|
| no ARP / GLITCH (looper unallocated / CLICK OFF) | 1629.3 | - | - |
| Looper preroll (EMPTY, QUANTIZE BEAT) | 1718.1 | +88.8 | 0.43 % |
| Looper PLAY (1 s stereo loop, CLICK OFF) | 1777.3 | +148.0 | 0.71 % |
| Looper PLAY + CLICK ON (ClickSynth + warm clickLimiter_) | 2005.6 | +376.3 (+228.3 over PLAY) | 1.81 % (+1.10 %) |
| Looper OVERDUB (FEEDBACK 80 %) | 2090.6 | +461.3 | 2.21 % |

Extra memory in `LooperStorage`: `preRoll` + `pickup` = 2 x 14,400 stereo Q1.14
frames = 115,200 bytes (112.5 KiB), allocated once in `Engine::ensureLooper()`
(`devdocs/device/v0.98.9.2/REPORT.md`).

v0.98.9.3: MIDI events stamped as they arrive and applied one audio period
later at their own sample (SPEC 10.7, 19 #137). `og_bench --midi-jitter
--seconds 20` on the device (`scripts/agent/bench.sh --midi-jitter`, `chrt -f
20 taskset -c 3`): a real-time paced 128-frame audio loop and a MIDI thread
sending a 240 BPM clock; the click of each beat against the moment its clock
arrived (79 beats per row):

| MIDI events | peak-to-peak | std. dev. | mean latency |
|---|---|---|---|
| at the next chunk's start (v0.98.9.2) | 97 samples (2.03 ms) | 35.8 samples (0.747 ms) | 1.02 ms |
| timestamps (v0.98.9.3) | 3 samples (0.05 ms) | 0.5 samples (0.011 ms) | 2.67 ms |

The looper cases (`--only Looper`) measured within 0.5 % of the v0.98.9.2
table above, so it is unchanged.

v0.99.4: the Web `PAINT` tab end to end on the device (`scripts/agent/panel_bench.ps1
-Scenario paint`: og_zero through `scripts/agent/mem.sh`, 128 x 3 frames, 10 Image Synth
Ruins with C4 held, a new 1024-column picture, strokes of 32 x 128 as `paint.js` sends them,
one in flight, at most 30 / s). Device = the stroke's time on the device (`totalMs`):

| phase | strokes sent / per s | HTTP p50 / p95 / max | device p50 / p95 / max | of which develop p50 |
|---|---|---|---|---|
| identity develop, 20 s | 372 / 18.6 | 55.9 / 71.5 / 204.8 ms | 26.7 / 42.7 / 46.3 ms | - |
| S tone curve, 10 s | 125 / 12.5 | 69.6 / 101.9 / 118.4 ms | 48.0 / 67.0 / 69.1 ms | 25.9 ms |

The commit (PNG 1024 x 512 written) took 301.6 ms on the device. The audio thread: 0 output
underruns, worst `process()` call 2383 us of the 2667 us period, none held up
(`devdocs/device/v0.99.4/REPORT.md`).

## GRAND (on the device, 2026-12-23, v0.99.30 + GRAND)

`og_bench --only GRAND --table-only --seconds 2 --repeats 5`, FIFO 20 on core 3, the clock as delivered (`ondemand`; the bench keeps it at 1000 MHz):

| case | voices | ns / sample | x realtime | ns / sample / voice |
|---|---|---|---|---|
| GRAND, 1 voice | 1 | 1350.0 | 15 | - |
| GRAND, 4 voices | 4 | 2585.3 | 8 | 308.8 |
| GRAND, 8 voices | 8 | 4401.5 | 5 | 381.4 |
| GRAND, 8 voices, Filter in SLOT 1 (once, stereo) | 8 | 4673.7 | 4 | 415.5 |

The start of a voice: 58.5 us (`og_bench --calibrate`). In og_zero at 1000 MHz a chord just struck around C4 takes about 870 ns per sample and voice, a pedalled piece about 560. `estimateVoices()` counts with the first (its margin of 15 % included).

### `--hold-clock` (on the device, 2026-12-23)

og_zero under `ondemand` as delivered, 128 frames (period 2667 us, 75 % = 2000 us), off and on in turn, two runs of each piece: the worst `process()` call and how many were over 75 % of the period. No call over the period but where said, no underrun.

| case | calls | off | on |
|---|---|---|---|
| GRAND, 8 voices, six pieces | 211,000 | 2564 us / 47 | 2492 us / 7 (6 of them before the hold began: a chord after a long silence) |
| GRAND, 6 voices, six pieces | 211,000 | 2191 us / 10 | 2024 us / 1 |
| GRAND, 8 voices, 20 min | 453,000 | 2353 us / 33 | 1752 us / 0 |
| ten heaviest factory patches, one run each | 104,000 | 3358 us / 2411, 12 over the period | 3317 us / 959, 4 over the period (all in 62 Image Synth Ruins) |

Mean clock 841-945 MHz off, 973-998 MHz on (907-947 where a piece has 9 s rests). 20 minutes: at most 61 C off, 63 C on. The core that holds shows as 92 % busy; the display and the Web answers do not get slower. The consumption has not been measured (the gauge reads 0 mA on USB power).
