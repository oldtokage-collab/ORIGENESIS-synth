# og_uibench results

- ORIGENESIS v0.97.1
- Full redraw of the 320 x 170 canvas (header, body, soft keys), 300 frames per run, best of 5
- PLAY with sound: the init patch with three notes held; each frame takes a new capture from the
  engine (FFT for Spectrum / Spectrogram). The engine runs between frames, untimed (og_bench)
- CH screens with sound: the graph follows the sounding voice (ModeDisplay). WT / ADD: the init
  patch switched to the mode; GRAN / SAMP / IMG / VOICE: patches from assets/patches
- Budget at 30 fps: 33.3 ms per frame; the column shows the share of that budget on this PC
  (the device is expected to be several times slower: to be measured on it, UI_SPEC 18)

| screen | us / frame | share of 33.3 ms |
|---|---|---|
| PLAY, silent | 571 | 1.71 % |
| PLAY Scope, 3 notes | 1329 | 3.99 % |
| PLAY Scope, A B C overlay | 832 | 2.49 % |
| PLAY Stereo, 3 notes | 664 | 1.99 % |
| PLAY Spectrum (FFT 2048), 3 notes | 1448 | 4.34 % |
| PLAY Spectrogram (FFT 1024), 3 notes | 2217 | 6.65 % |
| PLAY Spectrogram (FFT 8192, v0.98.3.1; this PC: 2039 us, the device 8906 us against 6420 - 6491 us with FFT 1024), 3 notes | 2039 | 6.12 % |
| CH A page column | 1606 | 4.82 % |
| CH A SOURCE VA (waveform, rows) | 1617 | 4.85 % |
| CH A SOURCE FM (algorithm, rows) | 1053 | 3.16 % |
| CH A FM operator page | 1231 | 3.69 % |
| CH A SOURCE WT (frames), 3 notes | 791 | 2.37 % |
| CH A SOURCE ADD (partials), 3 notes | 986 | 2.96 % |
| CH A SOURCE GRAN (sample, grains), 3 notes | 1684 | 5.05 % |
| CH A SOURCE SAMP (sample, loop), 3 notes | 1231 | 3.69 % |
| CH A SOURCE IMG (picture), 3 notes | 1470 | 4.41 % |
| CH A SOURCE VECTOR (plane, path), 3 notes | 1586 | 4.76 % |
| CH A SOURCE WEST (fold curve, gate), 3 notes | 2353 | 7.06 % |
| CH A SOURCE MODAL (resonances), 3 notes | 1140 | 3.42 % |
| CH A SOURCE VOCODER (bands), 3 notes | 1392 | 4.18 % |
| CH A VOICE (lyrics, vowels, table), 3 notes | 1234 | 3.70 % |
| CH A VOICE lyrics entry | 1226 | 3.68 % |
| CH A SLOT 1 FILTER (response, live), 3 notes | 1269 | 3.81 % |
| CH A SLOT 1 COMB (response), 3 notes | 1456 | 4.37 % |
| CH A SLOT 1 SHAPER (curve, sine), 3 notes | 1264 | 3.79 % |
| CH A SLOT 1 IMG FLT (picture), 3 notes | 1328 | 3.98 % |
| CH A AMP (envelope, rows), 3 notes | 1228 | 3.68 % |
| MOD ENV (envelope, POINT, ADSR), 3 notes | 1273 | 3.82 % |
| MOD LFO (wave, rows), 3 notes | 1156 | 3.47 % |
| MOD MATRIX (16 slots), 3 notes | 765 | 2.30 % |
| MOD ENV, the page buttons focused | 1293 | 3.88 % |
| PERF ARP (roll, rows), ARP on, 3 notes | 859 | 2.58 % |
| PERF STEP (16 steps, rows), 3 notes | 941 | 2.82 % |
| PERF GLITCH (output, Chaos pool), 3 notes | 1078 | 3.23 % |
| FX pads, 3 notes | 1416 | 4.25 % |
| FX DELAY (echoes, rows), 3 notes | 1074 | 3.22 % |
| FX LIMITER (GR history, meters), 3 notes | 874 | 2.62 % |
| PATCH LIST (thumbnail, rows), 3 notes | 1445 | 4.33 % |
| PATCH SAVE (name, categories, destination) | 1095 | 3.29 % |
| PATCH CARD (preview, facts) | 1262 | 3.79 % |
| PATCH WAVES (8 frames, panel) | 426 | 1.28 % |
| IMG catalog (pictures, details), 3 notes | 1482 | 4.45 % |
| IMG BASIC (picture, histogram, rows), 3 notes | 3172 | 9.52 % |
| IMG BASIC, EXPOSURE changed every frame (develop + draw) | 9296 | 27.89 % |
| IMG BASIC, CLARITY changed every frame (develop + draw) | 8383 | 25.15 % |
| IMG CURVE (histogram, curve), 3 notes | 3457 | 10.37 % |
| IMG CROP (whole picture, frame), 3 notes | 3239 | 9.72 % |
| SET page open | 677 | 2.03 % |

Glyphs in the cache after the run: 412
