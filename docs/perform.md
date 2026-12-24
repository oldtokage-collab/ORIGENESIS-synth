# Performance tools: arpeggiator, STEP, GLITCH (v0.5), Tape Stop (v0.98.5)

SPEC 10.2 / 10.3. The behaviour follows MORPHASE v1.0 as documented in
`devdocs/reference/MORPHASE_REF_ARP.md` and `MORPHASE_REF_GLITCH.md` (SPEC 19
decision 14); this page lists what ORIGENESIS does and where it differs.
All of it is a device setting (`settings.json`), never part of a patch.

Code: `engine/perform/` (`arp.*`, `glitch.*`, `chaos.*`, `perform_types.*`,
`perform_text.*`), wired into `Engine` (`engine/core/engine.cpp`).

## Where it runs

The arpeggiator and the GLITCH grid run **inside the engine on the audio
thread, on the sample clock**. Every action (ARP step, gate end, ratchet hit,
GLITCH grid point, MIDI clock timeout) has an exact sample time; the engine
splits its rendering at those times like at event times. The output is
therefore independent of the block size (tested bit-exact with blocks 128,
61 and 37), and offline renders are reproducible (fixed random seeds).

```
keys / MIDI notes --(keyboard transpose, OctTrn = Input)--> ARP on?  -- no --> voices
                                                              | yes
                                       held / latched / hold -> chord -> steps -> voices (+ MIDI out)
voices -> channel buses -> mix x gain x headroom x patch fade -> GLITCH buffer -> [master FX, v0.6] -> limiter
GLITCH grid -> Chaos overrides -> voices (base values of a few parameters, for the event length)
```

Settings reach the engine as events (`EventType::ArpParam`, `ArpStep`,
`GlitchParam`, `NoteHold`, `GlitchHold`, `KeyTranspose`, `MidiClock`,
`MidiStart`, `MidiContinue`, `MidiStop`), so changes are sample-accurate.
Convenience: `Engine::setArpSettings()`, `setStepPattern()`,
`setGlitchSettings()`, `applySettings()` (app). ARP notes for MIDI out:
`Engine::popMidiOut()` (when `midi_out` is on).

## Arpeggiator

| key | values | default |
|---|---|---|
| `on` | on / off | off |
| `pattern` | up, down, updown, random, order, step | up |
| `latch` | on / off | off |
| `latch_mode` | add, chord | add |
| `rate` | 1/4, 1/8, 1/8t, 1/16, 1/16t, 1/32 | 1/16 |
| `swing` | 0..100 (50 = straight; screen -50..+50) | 50 |
| `gate` | 10..200 % (not STEP) | 80 |
| `octave` | 1..4 (not STEP) | 1 |
| `clock_sync` | on / off | off |
| `oct_trn` | input, output | input |
| `midi_out` | on / off | off |

Behaviour (MORPHASE REF_ARP 1-8): up to 12 chord keys; Order = the order
pressed (latch: the order added), the others low to high; UpDown does not
repeat the end notes; Random picks each step independently; notes above 127
are rests. The first step sounds at once when the chord becomes non-empty;
chord changes keep the position; pattern changes keep the position.
Swing by the running step count (rests included): even steps
`base + base*(swing-50)/150`, odd steps `base - ...`. Gate = step length
(with swing) x gate %; a note still sounding at the same pitch is retriggered
and gets one note-off at the end; at most 24 gate notes.
Latch Add toggles keys in and out; Latch Chord starts a new chord with the
first key after all keys (and held keys) were released. Sustain pedal and note
hold are one path (OR): released keys stay in the chord until both are off;
the ARP notes themselves ignore the pedal. Switching the ARP on or off stops
every voice and clears held keys, the latched chord and the pedal state.
Panic (CC 120 / 123, all notes off) clears held / latched keys and the pedal.

LATCH without the ARP (v0.88, SPEC 19 #69): with `latch` on and the ARP off,
released keys keep their notes sounding; the first key after every key was
released starts a new chord and releases the latched notes; turning `latch`
off releases them. The PLAY screen's LATCH soft key sets `latch` (and
`latch_mode` chord for the ARP). HOLD is note hold (the pedal path), on / off
with each press; Space is the pedal while pressed.

Channel mutes (v0.88, PLAY keys 1 / 2 / 3): `EventType::ChannelMute`, a 5 ms
ramp on the channel's bus, not stored in the patch (a performance state that
survives patch changes).

Keyboard octave / transpose (`EventType::KeyTranspose`, -48..48 semitones):
with `oct_trn` = input it is applied to the keys (remembered per key), with
`output` to the ARP notes at the moment they play.

MIDI clock (`clock_sync`): tempo only, as in MORPHASE: 24 clocks = one beat,
values 20..400 BPM, smoothed `bpm += (new - bpm) x 0.6`; it is used while a
clock arrived within the last 500 ms, otherwise the internal tempo returns.
The phase is not followed. Start: clock count reset, ARP back to the first
step (played at once), GLITCH grid restarts. Continue: the ARP restarts too
(MORPHASE). Stop: the internal tempo returns at once, the ARP keeps playing.
The effective tempo is the engine tempo (LFOs, envelopes, Image Filter sync
use it as well).

### STEP pattern

16 steps (`note` 0 = rest / 1..8 = chord tone low to high, `oct` -2..2, `vel`
1..127, `gate` 10..200 %), `length` 1..16, `wrap` rest / wrap / octave for
chord tones the chord does not have. Default: chord tone 1, 16 times. Rate,
swing and tempo apply; octave and gate do not. Pattern slot files:
`Patterns/<0..7>.json` next to `settings.json` (length, wrap, steps only;
`loadPatternFile` / `savePatternFile` / `patternSlotPath`). Random pattern:
`randomizeStepPattern()` (MORPHASE REF_ARP 3.4).

### ARP glitch

`glitch.arp` = off, ratchet, octave, reverse, rest, random; one decision per
step with the GLITCH probability. Ratchet: `2 + round(amount/50)` hits over
the step, fewer while a hit would be shorter than 15 ms; gate per hit = hit
length x gate % (STEP: the step's gate). Octave: +-12 at random, the other
way if out of range, unchanged if both are. Reverse: the step plays, then the
position goes back `2 + round(amount x 6 / 100)` steps (a new Reverse extends
it). Rest: the step is silent.

## GLITCH

| key | values | default |
|---|---|---|
| `on` | on / off (always-on mode) | off |
| `rate` | 1/8, 1/8t, 1/16, 1/16t, 1/32, 1/32t (decision grid) | 1/16 |
| `prob` | 0..100 % (always-on mode) | 25 |
| `hold_prob` | 0..100 % (while the GLITCH key is held) | 100 |
| `buffer` | off, stutter, reverse, gate, random, tapestop (v0.98.5; random never picks it) | random |
| `chaos` | off, ratio, timbre, wild | ratio |
| `length` | 1/32, 1/16, 1/8 (event length) | 1/16 |
| `amount` | 0..100 % | 50 |
| `arp` | ARP glitch type (above) | off |

Probability = (held ? hold_prob : on ? prob : 0) + the `glitch_prob` matrix
destination (only added, never subtracted; only global sources count, as for
the Image Filter: Mono LFOs, aftertouch, mod wheel, pitch bend, CC, IMU,
camera, mic). The grid runs on the effective tempo with its own phase
(restarted only by MIDI Start); a tempo change keeps the position inside the
current grid step. At a grid point an event starts with that probability if a
voice is sounding and no event is running (grid points during an event are
dropped). Buffer and Chaos both on: 50 / 50.

**Buffer events** (on the mix, before the master FX / limiter): `D` = length
in samples, `N` = 2 / 3 / 4 / 6 / 8 pieces by amount, `F = D / N`. Stutter
repeats the `F` samples before the event, Reverse plays them backwards, Gate
chops the current sound (on / off per piece). Every transition is a 32-sample
linear crossfade (event start / end, joints from where the previous piece
would have continued, gate edges). The recording is a dedicated 4 s ring
buffer of the mix (MORPHASE used its 600 ms delay line); the length guard is
`D + F <= 2 s`; `F >= 64` samples.

**Chaos events**: SPEC 10.3 pool per mode; Chaos `ratio` = tier 1, `timbre` =
tiers 1-2, `wild` = all tiers (MORPHASE names). `1 + floor(amount x 3)`
distinct items of the enabled channels; new values chosen once from the patch
values; the voices use them as the base value (modulation stays on top) from
their next control update (<= 32 samples) until the event ends, then the
patch value returns at once.

| mode | tier 1 | tier 2 | tier 3 |
|---|---|---|---|
| VA | `mod_detune`, `unison_detune` (+-range/2 x A) | filter `cutoff` of the channel's Filter slots (x 2^(+-3A)) | `main_wave`, `mod_wave` (another value) |
| FM | `opN_ratio` of non-fixed, audible operators (x 2^(+-3A)) | `feedback` (upwards only) | `algorithm` (another value) |
| Wavetable | `position` | | |
| Additive | `stretch` | `tilt`, `odd_even` | |
| Granular | `position` | `size_ms`, `density` (x 2^(+-2A)) | |
| Sampler | `speed` (x 2^(+-A)) | `position` (offset, crossfaded jump) | |
| Tape | `speed` | `position` | `dropout` (upwards only) |
| Image Synth | `position` | `spread` | |

Untouched (not in any pool): voice count, glide, envelopes, the matrix, FX.

## Tape Stop (v0.98.5)

The whole master output slows down to a stop, speed and pitch together, and
spins back up when let go (`engine/perform/tape_stop.h`, SPEC 10.3, SPEC 19
#114). A device setting (`settings.json` `tape_stop`), never in the patch.

| key | values | default |
|---|---|---|
| `mode` | stop, brake, spinback | stop |
| `stop_ms` | 50..4000 (BRAKE: a quarter of it, at least 50) | 1000 |
| `start_ms` | 0..4000 (0 = back at once, 5 ms) | 500 |
| `curve` | 0..100 % | 0 |

`keyboard.tape_key` = `hold` (fn + T held) or `toggle`.

- Where: after GLITCH (POST or PRE), before the limiter. The output is always
  written into a 2^19-frame ring (10.9 s at 48 kHz, 4 MB, allocated in
  `prepare()`); idle, the output is the input itself.
- Reading: 4-point Hermite at the speed of the curve; the level follows the
  speed below 0.25 (silent at rest, no clicks near 0). SPINBACK low-passes the
  reading above 1x (two one-poles at 0.42 fs / speed).
- Speed while stopping, `x` = 0..1 of the stop: STOP `1 - x^(1 + 4 curve)`;
  BRAKE `(e^(-5x) - e^-5) / (1 - e^-5)`; SPINBACK 1 -> -3 in the first quarter
  (smoothstep), then -3 -> 0 with the curve. Starting: the stop's curve
  backwards in time.
- Coming back: a reader slower than the writer always ends behind it, so from
  a full stop (silent) the reader jumps to the sound playing now and spins up;
  the last 20 % of START TIME (10..100 ms) crossfades (equal power) into the
  live output. Let go before the stop: the start goes on from the speed there
  (START TIME x (1 - speed)). PANIC (AllSoundOff): 5 ms back to the live output.
- GLITCH `buffer tapestop`: each event stops over its length (at most 2 s) and
  comes back with a 32-sample crossfade; not while the key holds a stop.
- Events: `TapeStop` (value >= 0.5 stop, else start), `TapeSet` (`TapeField`).
  Scores: `tapestop on|off`, `tape mode|stop_ms|start_ms|curve <value>`.

## Scale lock and chord mode (v0.98.4)

SPEC 10.6. Unlike the tools above these are **part of the patch**
(`perf.key`, [patch_format.md](patch_format.md)): PERF > KEY, fn + K / fn + L
on every screen. Code: `engine/perform/key_chord.*` (the tables and the
chain, pure functions), `Engine::keyOn / keyOff` (per key), `ui/key_router`
(the device's keys).

```
device keys --(KeyRouter: SNAP / MAP, then octave and transpose)--+
MIDI in (APPLY TO MIDI IN) / scores --(SNAP / MAP: white keys = degrees)--+--> chord mode -> voice limit
  -> voicing -> VOICE LEADING -> (STRUM) -> ARP on? -> voices
```

- A NoteOn carries where it comes from in `Event::data` (`kNoteFromKeys`,
  `kNoteFromMidi`, `kNoteFromScore`) and, from the keys, the transpose in
  `Event::transpose` (DIATONIC finds the degree before it).
- The engine keeps, per key, the notes the key made (up to 8) and which
  have started (STRUM starts them on the sample clock, `nextPerformTime`);
  the release ends exactly those. A note is counted once per key holding it
  (incl. LATCH): it ends when the last key lets it go. Edits
  (`EventType::KeySet`) change the next keys only.
- A chord with more notes than the patch's voices drops its top notes
  (the root stays). The 2nd.. notes of a chord sing the first one's
  syllable (VOICE), whatever the chord window.
- `EventType::KeyMidiIn`: APPLY TO MIDI IN (`settings.json`
  `perform.key_midi_in`).
- Everything off (the default): one note per key, as before (every patch of
  the tree renders bit for bit as in v0.98.3.1).

## Differences from MORPHASE

| MORPHASE | ORIGENESIS | why |
|---|---|---|
| ARP in the UI loop, step lengths rounded to whole ms | audio thread, fractional sample times | exact timing, block-size invariance (REF_ARP 13 recommends it) |
| GLITCH tape = the 600 ms delay line; guard 550 ms | own 4 s recording of the mix; guard 2 s; master FX come in v0.6 | no delay line yet; memory is not tight |
| Chaos from the next 23 ms block, block-rounded length | from the next 32-sample control update of each voice, exact length | shorter blocks (REF_GLITCH 9) |
| FM Ratio glides over one block | the per-sample ramp of the control period (32 samples) | engine control rate |
| Chaos pool = FM parameters | SPEC 10.3 table per mode, tiers mapped to Ratio / Timbre / Wild | SPEC 10.3 |
| FM Ratio pool: OP1-4, not fixed | all 6 operators, not fixed and level > 0 | 6 operators; silent ones would waste picks |
| IMU / theremin offsets of tempo, swing, gate; CC knobs for ARP values | not yet (MIDI Learn / device mapping in phase B) | no device mapping layer yet |
| Tap tempo in the UI | not in the engine (the app sends `Tempo`) | phase B |
