# Master FX, resampling, sample processing (v0.6)

## Master FX (SPEC 9)

Fixed order, on the stereo mix after the patch gain / headroom / patch fade:

```
Drive -> Crush -> Chorus -> Tape -> MultiComb -> [GLITCH pre] -> Delay -> Reverb -> [GLITCH post] -> Limiter
```

Stored in the patch (`"fx"` object, by unit name and parameter key, listed
below). Every unit has
`mix` (0..1, default 0): **mix 0 = the unit is skipped, the signal passes
untouched**. Only Drive (and the saturation of Tape) distort; the limiter
never bends the waveform.

| unit | parameters (default) |
|---|---|
| `drive` | `drive` 0..1 (0.5), `tone` 0..1 (0.7, low-pass after the clipper), `mix` |
| `crush` | `bits` 2..16 (8), `downsample` 1..32 (4), `mix` |
| `chorus` | `rate` 0.05..5 Hz (0.6), `depth` 0..1 (0.5, up to 3 ms), `delay_ms` 2..30 (8), `mix` |
| `tape` | `wow`, `flutter`, `tone`, `saturation`, `hiss`, `age` (the v0.3 `TapeColor`; the speed wobble drives a modulated delay), `mix` |
| `multicomb` | `count` 1..6 (4), `freq` 40..2000 Hz (220), `spread` 1..3 (1.5: frequencies freq .. freq x spread), `feedback` 0..0.97 (0.8), `damping` 0..1 (0.3), `mix`; combs alternate left / right |
| `delay` | `time_ms` 10..2000 (375), `sync` (0), `beats` 0.125..4 (0.75), `feedback` 0..0.95 (0.4), `pingpong` (0), `tone` 0..1 (0.6, low-pass in the loop), `mix` |
| `reverb` | `size` 0..1 (0.6), `damping` 0..1 (0.4), `predelay_ms` 0..100 (10), `width` 0..1 (1), `mix` (Freeverb-style: 8 combs + 4 all-passes per side) |

Mix is a crossfade (dry x (1 - mix) + wet x mix), smoothed over ~10 ms.
Everything runs per sample, so the result does not depend on the block size.

**Modulation** (v0.7, SPEC 19 decision 24): each unit has up to four
targets, matrix destinations `fx_<unit>_p1..p4` (listed in parameters.md):
drive: drive / tone / mix; crush: bits / downsample / mix; chorus: rate /
depth / mix; tape: wow / flutter / age / mix; multicomb: freq / feedback /
damping / mix; delay: time_ms / feedback / tone / mix; reverb: size /
damping / mix. Only global sources reach them (Mono LFOs, aftertouch, mod
wheel, pitch bend, CC, IMU, camera, mic); they are evaluated at every point of
the global 32-sample grid, so the output stays independent of the block size.

**FX shortcuts** (SPEC 9; `EventType::FxBypass`, score `bypass <unit>
on|off`; not stored in the patch): Drive..MultiComb fade their wet part out /
in over 128 samples (one reference buffer, independent of the block size);
Delay and Reverb close / open only their input over 128 samples, so echoes and
the reverb tail die away naturally.

**Cost**: paid once per patch (added to the idle cost of the voice-limit
model), measured with og_bench (`FX <unit> (mix 0.5) + VA saw` minus `VA
saw`): Drive 10, Crush 6.5, Chorus 19.5, Tape 74, MultiComb 2 + 4.3 per comb,
Delay 10, Reverb 45 ns per sample on the reference PC.

## GLITCH position (SPEC 19 decision 21)

`glitch.position` in settings.json (score: `glitch position post|pre`):
`post` (default, as MORPHASE) = after Reverb, before the limiter; `pre` =
before Delay. The recording is always taken at GLITCH's input. A change takes
effect between buffer events (never during one), so it cannot click.

## Resampling (SPEC 8.3)

The app hands the engine two buffers (`Engine::setRecordTarget`); between
`EventType::RecordStart` and `RecordStop` (sample-accurate) the final output
(after the master FX and the limiter) is copied into them.
`recordingToAudio()` turns the take into audio (leading / trailing silence
below -60 dBFS removed); save it with `saveSampleWav()` into `Samples/` and
reference it from a sample zone (Sampler / Tape / Granular). Offline,
`og_render` produces the same thing.

## Sample processing (SPEC 8.2)

`app/sample_edit.h`, non-destructive (every function returns new audio; the
result is saved as a new file, `uniqueSamplePath()`): trim, normalize, fade in
/ out, reverse, gain, pitch (resampling, the length changes), time stretch
(granular overlap-add with WSOLA-style grain alignment, pitch kept),
bit crush. Command line: `og_sample --in in.wav --out out.wav [--trim s e]
[--normalize dB] [--fade in out] [--reverse] [--gain dB] [--pitch st]
[--stretch f [ms]] [--crush bits ds]` (operations in the given order).
