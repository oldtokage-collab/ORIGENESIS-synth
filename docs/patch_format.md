# Patch format (JSON, `format` 3)

A patch carries only the sound (SPEC 16). Performance tools (GLITCH, FX
shortcuts, ARP tempo), the pitch-bend range, portamento and device settings
are not stored (they live in `settings.json`, see the end of this page).

The parameters of each synthesis mode and slot type are listed in
[parameters.md](parameters.md) (generated from the code).

- `format` is required. A newer format than the reader supports is read with
  a warning.
- Missing fields keep their defaults; unknown keys are ignored.
- Values out of range are clamped; unknown enum values fall back to the
  default with a warning.
- **Enums are written as numbers** (canonical). When reading, the names in
  the tables below are accepted too, which is convenient for hand-written
  patches. Enum numbers never change: new values are only appended.

```json
{
  "format": 3,
  "name": "Init",
  "voice": {"voices": 8, "mono_mode": 0},
  "master_adsr": {"a": 1, "d": 1, "s": 1, "r": 1},
  "gain_db": 0,
  "seed": 1,
  "channels": [ CHANNEL, CHANNEL, CHANNEL ],
  "envelopes": [ ENVELOPE x 16 ],
  "lfos": [ LFO x 4 ],
  "waves": ["builtin:organ", "", "", "", "", "", "", ""],
  "matrix": [ {"slot": 0, "src": 1, "dest": 4, "amount": 0.5, "via": 0} ],
  "samples": [ SAMPLE ZONE, ... up to 48 ],
  "tables": [ TABLE, ... up to 4 ],
  "images": ["Images/melody.png", "", "", ""],
  "fx": {"drive": {"drive": 0.5, "tone": 0.7, "mix": 0}, "reverb": {"size": 0.6, "mix": 0.3}, ...}
}
```

`fx` (v0.6) holds the master FX settings per unit (see [master_fx.md](master_fx.md));
missing units / keys keep their defaults (mix 0 = off).

`gain_db` (-60..12, default 0) is the patch output gain. The engine adds a
fixed -6 dB master headroom before the limiter (SPEC 19 decision 1).

### Reading older files

- **Format 1 (v0.1):** `voice.porta_mode`, `voice.porta_time_ms` and
  `voice.bend_range` are ignored (performance settings now, SPEC 19
  decision 4). `gain_db` is raised by 6 dB (default -6 -> 0) so the output
  level stays the same with the new fixed headroom. Slot `params` arrays are
  read by position.

## voice

| key | range | default | meaning |
|---|---|---|---|
| `voices` | 1..16 | 8 | Voices used by the patch (1 = mono). Capped by MAX_VOICES and by the voice limit computed from the summed CPU cost of the enabled channels (SPEC 19 decision 10, see benchmarks.md). |
| `mono_mode` | 0 legato, 1 retrigger | 0 | Mono: overlapping notes keep the envelopes (legato) or restart them from their current value (retrigger). |

## master_adsr

Four patch-wide values that scale the points of every envelope by group:
`a` (attack times), `d` (decay times), `s` (levels of sustain-group points; their
times follow `d`), `r` (release times). Times 0..16, sustain 0..4, default 1.

## Channel

| key | range | default | meaning |
|---|---|---|---|
| `enabled` | bool | true if listed | Disabled channels are not processed. |
| `mode` | 0..13 | 0 | 0 va, 1 fm, 2 wavetable, 3 additive, 4 granular, 5 sampler, 6 tape, 7 imagesynth, 8 voice, 9 vector, 10 west, 11 modal, 12 vocoder, 13 grand. The numbers never change; the order on the screens is another one (`engine/core/mode_order.h`). |
| `params` | object | mode defaults | Mode parameters by key (see parameters.md). Enum parameters accept numbers or names. Unknown keys are ignored with a warning. |
| `level` | 0..1 | 0.8 | Linear gain. |
| `pan` | -1..1 | 0 | Constant-power pan (added to the amp pan and the modulation). |
| `mute` | bool | false | |
| `transpose` | -48..48 | 0 | Semitones. |
| `fine` | -100..100 | 0 | Cents. |
| `slots` | 2 x `{"type", "params"}` | off | Processing slots: 0 off, 1 filter, 2 comb, 3 formant, 4 ring, 5 shaper, 6 imagefilter. `params` = object by key (see parameters.md); a slot has up to 16 parameters. Image Filter runs once per channel on the summed channel signal, not per voice. |
| `amp.vel_sens` | 0..1 | 0.5 | Gain = 1 - sens + sens x velocity. |
| `amp.pan` | -1..1 | 0 | |
| `amp.env` | ENVELOPE | ADSR 5 / 300 / 0.7 / 300 | Amp envelope. When the amp envelopes of all enabled channels reach their last point, the voice is freed. Key-up always leads to the end (see "Amp envelopes" below). |

## Envelope

Point 0 is the start value (its time is ignored). Each following point has
the duration of the segment that leads to it (`t`) and the value reached at
its end (`v`).

```json
{
  "unit": 0,            // 0 ms, 1 beats (tempo-synced)
  "bipolar": false,     // values -1..1 instead of 0..1 (not for amp envelopes)
  "sustain": 2,         // point held while the key is down, -1 = none
  "loop_mode": 0,       // 0 off, 1 while held, 2 always
  "loop_start": 0,      // when loop_end is reached, continue from here
  "loop_end": 0,
  "points": [
    {"t": 0, "v": 0},
    {"t": 10, "v": 1, "curve": 0, "slope": 0.2, "group": 1, "vel_t": 0, "vel_v": 0}
  ]
}
```

| point key | range | meaning |
|---|---|---|
| `t` | >= 0 | Segment time in ms (or beats). |
| `v` | 0..1 / -1..1 | Value at the point. |
| `curve` | 0 slope, 1 step, 2 quadratic (v0.71) | Step jumps to `v` at the start of the segment and holds it. Quadratic = 1 - (1 - x)^2 (MORPHASE envelopes: fast first, reaches `v` exactly at the end; `slope` is ignored). |
| `slope` | -1..1 | Curvature: 0 linear, > 0 fast start (exponential-like decay), < 0 slow start. |
| `group` | 0 none, 1 a, 2 d, 3 s, 4 r | Master ADSR group. |
| `vel_t` | -1..1 | Velocity to time: time x 2^(-4 vel_t (velocity - 0.5)). > 0 = harder notes are shorter. |
| `vel_v` | -1..1 | Velocity to value: > 0 = softer notes are lower (1 = fully proportional). |

Short form of a point: `[t, v]` or `[t, v, slope]`.

### Behaviour

- **Sustain:** reaching the sustain point while the key is down holds it.
- **Release:** on key-up the envelope jumps to the segment after the sustain
  point (or after `loop_end` for a "while held" loop) and continues from its
  current value, so there is no jump. Without a sustain point and a "while
  held" loop, key-up does not change the envelope (one-shot).
- **Loops:** when `loop_end` is reached, the envelope continues with the
  segment after `loop_start`, starting from the current value. "Always" loops
  continue after key-up.
- **Retrigger / legato:** a mono retrigger restarts every envelope from its
  current value.
- **Amp envelopes** (SPEC 19 decision 3): key-up always ends the note. An
  "always" loop is left at key-up (the envelope continues after the sustain
  point, or after `loop_end`), and if the last point is reached with a value
  above zero, or the sustain point is the last point, the envelope fades to
  zero over 300 ms x master ADSR `r`. Free envelopes keep the plain
  behaviour ("always" loops keep looping).

### Templates (reading only)

Instead of points, an envelope can be written as a template; the reader
expands it into points:

| template | keys |
|---|---|
| `{"template": "adsr", "a": 5, "d": 300, "s": 0.7, "r": 300}` | ADSR (ms), groups A / S / R |
| `{"template": "perc", "a": 2, "d": 500}` | percussive (no sustain) |
| `{"template": "swell", "a": 1000, "r": 1000}` | slow rise, sustain at 1 |
| `{"template": "gate", "mask": "x.xx.x..", "step_beats": 0.25}` | tempo-synced gate pattern (1..16 steps, loops while held) |
| `{"template": "random", "steps": 8, "step_beats": 0.25, "seed": 1, "bipolar": false}` | random steps, loops always |
| `{"template": "constant", "v": 1}` | one point |

## Modulation matrix

Up to 16 slots. `slot` is optional (default: the next slot).

| key | meaning |
|---|---|
| `src` | Source (number or name, table below). |
| `dest` | Destination. |
| `amount` | -1..1. |
| `via` | Optional second source that multiplies the amount (e.g. the mod wheel). |
| `src_cc`, `via_cc` | CC number when the source / via is `cc`. |

Sources: 0 none, 1-16 env1..env16, 17-20 lfo1..lfo4, 21 velocity (0..1),
22 note ((note-60)/64), 23 aftertouch, 24 modwheel, 25 pitchbend (-1..1),
26 cc, 27 imu_tilt_x, 28 imu_tilt_y, 29 imu_shake, 30 cam_brightness,
31 cam_hue, 32 cam_motion, 33 mic_level, 34 random (-1..1, fixed per note), 35 sustain (0 / 1: the sustain pedal or HOLD down; v0.99.18).

Destinations (amount 1 =): 0 none, 1 pitch (all channels, 24 semitones),
2-5 a_level (1) / a_pan (1) / a_pitch (24 st) / a_fine (100 cents),
6-9 the same for channel B, 10-13 for channel C, 14 level (all channels),
15 pan (all channels), then per channel (A = 16-31, B = 32-47, C = 48-63):
`x_mode1..8` (the mode's modulation targets), `x_slot1_p1..4`,
`x_slot2_p1..4` (the slot type's targets), then 64 `glitch_prob` (v0.5: adds
to the GLITCH probability, amount 1 = +100 %; evaluated from the global
sources only), 65-92 `fx_<unit>_p1..p4` (v0.7: the master FX targets, unit
order drive, crush, chorus, tape, multicomb, delay, reverb; global sources
only) and 93-96 `lfo1_rate`..`lfo4_rate` (v0.7: rate x 2^(3 x amount); Poly
LFOs per voice from any source, Mono LFOs from the global sources). What each target drives, and by how much per amount 1, is
listed in parameters.md.

Channel-level slots (Image Filter) and `glitch_prob` run once for the whole
engine, not per voice: only sources that are the same for every voice reach
them (Mono LFOs, aftertouch, mod wheel, pitch bend, CC, IMU, camera, mic;
SPEC 19 decision 17). Per-voice sources (envelopes, velocity, note, random,
Poly LFOs) count as 0 there.

Enum values are written by name. Scale names (Image Synth `scale`) are the
full names of the v0.5 list ("Minor Pentatonic", "Pelog (approx.)", ...); the
v0.4 names ("minor_pentatonic", "ryukyu", ...) and the short names are still
read.

## LFO

```json
{"wave": 0, "user_wave": 0, "rate_hz": 2, "sync": false, "sync_beats": 1,
 "phase": 0, "key_restart": true, "fade_ms": 0, "poly": true}
```

| key | range | meaning |
|---|---|---|
| `wave` | 0..6 | 0 sine, 1 triangle, 2 saw, 3 square, 4 sample_hold, 5 smooth_random, 6 user (names accepted) |
| `user_wave` | 0..8 | shared wave slot for `user` |
| `rate_hz` | 0.01..50 | free-running rate |
| `sync`, `sync_beats` | bool, 1/16..64 | tempo sync: one cycle = `sync_beats` beats |
| `phase` | 0..1 | start phase |
| `key_restart` | bool | Poly: restart at each note. Mono: restart when a note starts while no key is held. |
| `fade_ms` | 0..10000 | fade-in after the note start (per voice, also for mono LFOs) |
| `poly` | bool | one LFO per voice (true) or one global LFO (false) |

Output is -1..1. A mono LFO gives the same value to every voice at the same
sample.

## Shared wave tables

`waves` holds 8 single-cycle sources: `builtin:<name>` (list in
parameters.md), a WAV (the first 2048 samples) or an image row
(`Images/x.png?row=N`, default: the middle row), or (v0.76) a row of a
developed image slot (`image:N?row=R`, R = 0..127, default 64; see Images
below). Wave slots are used by VA (`main_user`, `mod_user`), FM
(`opN_wave`), Ring (`user`), Shaper (`wave`, as a transfer curve) and the LFO
`user` wave.

## Resource paths

Samples, tables, images and wave files are referenced by name (SPEC 16).
Relative paths are relative to the data folder: on the device the
ORIGENESIS folder (`Samples/x.wav`, `Images/y.png`), in `og_render` the
`--data` folder (default: the folder of the patch file). `builtin:<name>`
sources need no file, `image:N` sources use an image slot of the patch
(v0.76). A missing file leaves the slot empty (Sampler / Tape / Granular are
silent, Wavetable uses the built-in "basic" table); `og_render` stops with an
error instead (v0.74).

v0.99.8: a path is at most 127 bytes (`Samples/Maker/Pack/Drums/kick.wav`:
`Samples/`, `Tapes/` and `Tables/` hold folders 4 levels deep); a longer one
is left empty when the patch is read, with a warning (never cut). On the
device and in the simulator a path is read only when it names a file inside
`Samples/`, `Tapes/`, `Tables/` or `Images/` whose real place (links
followed) is inside that folder: `../`, absolute paths, hidden names and
links leading out are refused (the slot stays empty, SMP > MISSING lists it).
`og_render` and the other tools read paths relative to `--data` as before.

Audio files: WAV, PCM 16 / 24 / 32 bit or float 32, mono or stereo, any
sample rate (converted to the engine rate when the patch is loaded, SPEC
8.1). Images: PNG, JPEG, BMP.

## Sample zones (v0.3)

```json
{"slot": 0, "source": "Samples/epiano_c4.wav", "root": 60, "low": 54, "high": 65,
 "vel_low": 1, "vel_high": 127, "group": 0, "fine": 0, "gain_db": 0}
```

| key | range | meaning |
|---|---|---|
| `slot` | 0..15 | optional (default: the next slot) |
| `source` | text | file or `builtin:sine` / `builtin:pluck` / `builtin:noise` |
| `root` | 0..127 | key at which the sample plays at its own pitch |
| `low`, `high` | 0..127 | key range |
| `vel_low`, `vel_high` | 1..127 | velocity range |
| `group` | 0..3 | Sampler / Tape channels use the zones of their `group` parameter |
| `fine` | -100..100 | cents |
| `gain_db` | -60..12 | |

Zone choice for a note (Sampler, Tape): zones of the group whose velocity
range matches; among those whose key range contains the note, the nearest
root wins; if none contains it, the nearest root of the group is used.
Granular uses one slot directly (`sample` parameter, 1..48; v0.98.8.6: 48 slots, were 16).

## Wave tables (v0.3)

```json
{"slot": 0, "source": "Images/landscape.png", "rows": 64, "dc_remove": true, "normalize": 1}
```

| key | meaning |
|---|---|
| `source` | `builtin:basic` / `pwm` / `harmonics` / `formant`, a WAV (consecutive 2048-sample frames, up to 64; a shorter file is one cycle), an image, or (v0.76) `image:N`: the developed image of image slot N (its 128 rows) |
| `rows` | images: number of rows taken at equal spacing from top to bottom (1..64), one frame each |
| `dc_remove` | images: remove the brightness centre of each row |
| `normalize` | 0 off, 1 row (every frame peaks at 1), 2 global (the loudest frame peaks at 1) |

The Wavetable mode selects a table with its `table` parameter (1..4).

## Images (v0.4)

`images` is an array of up to 4 image files (PNG, JPEG, BMP; empty string =
unused). Image Synth (`image` parameter) and the Image Filter slot (`image`
parameter) select one by number (1..4). A file larger than 1024 x 1024
is shrunk to fit as it is read (v0.98.3.1: the pixels each one covers
averaged, the aspect kept; a camera photo of 3280 x 2464 takes 9 MB instead
of 97 MB); smaller pictures are read as they are. The image is scaled to 128
rows and at most 1024 columns when the patch is loaded; Image Synth reads luma, or red
/ green for its `rgb` stereo setting.

### Develop (v0.76)

An image slot can carry Lightroom-style develop settings (SPEC 11.1). It is
then written as an object instead of a file name; `develop` lists only the
values that differ from the defaults:

```json
"images": [
  {"source": "Images/landscape.png",
   "develop": {"exposure": 0.7, "clarity": 40, "sharpen_amount": 60, "sharpen_direction": 1,
               "tone_curve": [[0, 0], [64, 50], [192, 210], [255, 255]]}},
  "", "", ""
]
```

| key | range | default |
|---|---|---|
| `temp`, `tint`, `contrast`, `highlights`, `shadows`, `whites`, `blacks`, `texture`, `clarity`, `dehaze`, `vibrance`, `saturation` | -100..100 | 0 |
| `exposure` | -5..5 (EV) | 0 |
| `tone_curve` | 2..16 points `[in, out]`, 0..255 | `[[0,0],[255,255]]` |
| `sharpen_amount` | 0..150 | 0 |
| `sharpen_radius` | 0.5..3 | 1 |
| `sharpen_detail` | 0..100 | 25 |
| `sharpen_masking` | 0..100 | 0 |
| `sharpen_direction`, `blur_direction` | 0 both, 1 horizontal (time), 2 vertical (frequency) | 0 |
| `noise_luminance`, `noise_color` | 0..100 | 0 |
| `vignette_amount` | -100..100 | 0 |
| `vignette_midpoint`, `vignette_feather` | 0..100 | 50 |
| `grain_amount` | 0..100 | 0 |
| `grain_size` | 0..100 | 25 |
| `grain_roughness` | 0..100 | 50 |
| `crop_left`, `crop_right`, `crop_top`, `crop_bottom` | 0..100 (% cut from that side) | 0 |
| `flip_horizontal`, `flip_vertical` | true / false | false |
| `blur` | 0..100 | 0 |

Format 2 patches (and slots given as a plain file name) have no develop
settings. When no value changes the image, the slot is used exactly as loaded.
Wave tables, shared waves and Image Synth exports use a developed slot with
`image:N`; a file named directly is never developed. `og_develop` writes the
developed image of a slot as PNG.

Develop presets (`DevelopPresets/<name>.json`, SPEC 11.1):
`{"format": 1, "name": "Dusk", "develop": {...}}`; a preset replaces all
develop settings of a slot. Built-in: Monochrome, High Contrast, Low Key,
High Key, Soft, Gritty Film.

### Rendering Image Synth into a sample

A sample zone `source` of the form

```
imagesynth:<image file or image:N>?key=value&key=value
```

renders the image with Image Synth once, when the patch is loaded, and uses
the result as a sample (SPEC 6.8 "export as a sample"). Keys: any Image Synth
parameter (enum values by name or number, for example `rows=64&mapping=scale`),
`seconds` (length, default: the `duration` parameter) and `normalize` (1 =
peak at -1 dBFS, the default; 0 = as rendered). The note is the `base_key`
parameter, so set the zone's `root` to the same key.

## Lyrics (v0.80)

```json
"lyrics": {"text": "ko n ni chi wa", "end": "loop"}
```

| key | values | default | meaning |
|---|---|---|---|
| `text` | romaji, up to 383 bytes / 64 syllables | `""` | What the VOICE channels sing, one syllable per note-on (SPEC 6.10, [voice.md](voice.md)). Unreadable parts give a load warning and are skipped. |
| `end` | `loop`, `stop` (or 0, 1) | `loop` | After the last syllable: back to the first, or stay on the last. |

One lyrics per patch: every VOICE channel sings the same syllable. Patches
without `lyrics` (or with empty text) sound as in v0.79 (the VOICE `vowel`
parameter sets the vowel).

## Scale lock and chord mode (`perf.key`, v0.98.4)

```json
"perf": {"key": {"lock": 2, "rows": 0, "root": 0, "scale": "Major", "chord": 1, "notes": 3,
                 "chord_type": 0, "voicing": 0, "voice_leading": false, "strum_ms": 0,
                 "strum_dir": 0, "memory": []}}
```

| key | values | default | meaning |
|---|---|---|---|
| `lock` | 0 OFF, 1 SNAP, 2 MAP | 0 | SNAP: a note outside the scale moves to the nearest scale note (a tie goes down). MAP: the keys play the scale's notes in order (MIDI and scores: the white keys play the degrees, the black keys nothing). |
| `rows` | 0 CONTINUE, 1 OCTAVE | 0 | MAP on the device's keys: the Q row goes on from the A row, or plays it an octave up. |
| `root` | 0..11 | 0 | The scale's root above C. |
| `scale` | a scale's name (or number) | `"Major"` | One of the 58 scales of SPEC 10.5. |
| `chord` | 0 OFF, 1 DIATONIC, 2 FIXED, 3 MEMORY | 0 | One key, a chord: every other degree of the scale on the note, a fixed shape, or a learnt shape. |
| `notes` | 3..5 | 3 | DIATONIC: triad, seventh, ninth. |
| `chord_type` | 0 MAJ, 1 MIN, 2 7, 3 MAJ7, 4 MIN7, 5 SUS2, 6 SUS4, 7 POWER, 8 ADD9, 9 DIM, 10 AUG | 0 | FIXED's shape. Not `type`: the patch card always keeps keys named `type`. |
| `voicing` | 0 CLOSE, 1 OPEN, 2 DROP2, 3 SPREAD | 0 | How the notes are spread. |
| `voice_leading` | bool | false | The inversion nearest the chord before. |
| `strum_ms` | 0..100 | 0 | The notes one after another over this time (not with the ARP on). |
| `strum_dir` | 0 UP, 1 DOWN | 0 | Low to high or high to low. |
| `memory` | up to 8 numbers 0..48 | `[]` | MEMORY's shape, semitones above its lowest note. |

The numbers of the enums are stored: append-only. Patches without `perf`
(before v0.98.4) have everything off. More in [perform.md](perform.md).

## settings.json (not part of the patch)

```json
{"format": 2,
 "perform": {"bend_range": 2, "porta_mode": 0, "porta_time_ms": 100, "chord_window_ms": 60,
             "key_midi_in": false},
 "tempo": 120,
 "arp": {"on": false, "pattern": "up", "latch": false, "latch_mode": "add", "rate": "1/16",
         "swing": 50, "gate": 80, "octave": 1, "clock_sync": false, "oct_trn": "input", "midi_out": false},
 "pattern": {"slot": 0, "length": 16, "wrap": "octave",
             "steps": [{"note": 1, "oct": 0, "vel": 100, "gate": 80}, ...16]},
 "glitch": {"on": false, "rate": "1/16", "prob": 25, "hold_prob": 100, "buffer": "random",
            "chaos": "ratio", "length": "1/16", "amount": 50, "arp": "off", "position": "post"}}
```

`porta_mode`: 0 off, 1 always, 2 legato (names accepted). Loading or saving
a patch never changes these (SPEC 19 decision 4). The engine receives them as
events (`EventType::BendRange`, `EventType::Portamento`, and since v0.5
`ArpParam`, `ArpStep`, `GlitchParam`). The `arp`, `pattern` and `glitch`
objects (v0.5) are described in [perform.md](perform.md); enum values are
names (numbers accepted). Format 1 files load with the defaults for them.

STEP pattern slots are separate files `Patterns/<0..7>.json` (next to
`settings.json`): `{"format": 1, "length": 16, "wrap": "octave", "steps":
[...]}`.
