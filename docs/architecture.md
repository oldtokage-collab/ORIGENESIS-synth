# Engine architecture (v0.7)

> Comments and documents here name some files that are not in this repository:
> `SPEC` and `UI_SPEC` (the specification, in Japanese), `devdocs/` (notes and
> measurements), `renders/`, `scripts/agent/`, `scripts/render_*`, `scripts/screens_*`
> and `tools/grand_proto`. They belong to the development of the versions before
> v1.0; nothing here needs them.

```
app thread                             audio thread (Engine::process)
----------                             ------------------------------
Engine::setPatch(patch, loader)
  preparePatch(): sanitize, plan, load + convert
  images / samples / tables / waves --[SPSC: PreparedPatch*]-->  15 ms fade-out, then swap pointer,
                                                    stop voices, replay deferred notes
Engine::collectGarbage() <--[SPSC: old PreparedPatch*]--
Engine::postEvent(e)     --[SPSC: Event]------------>  applied at Event::frame
Engine::setPerformSettings() (events)  ---------->  bend range, portamento
Engine::setExternal()    --[atomics]---------------->  IMU / camera / mic values
Engine::stats()          <--[atomics]-----------------  voices, steals, limiter, swaps, grains
microphone (phase C)     --process(..., input)------>  live-input ring buffer (4 s)
```

`process()` never allocates, locks, does I/O or throws (SPEC 4.3). The tests
`engine.process_does_not_allocate` and `engine.v02_block_invariance_and_no_alloc`
count heap calls during `process()`. Mode / slot scratch memory (delay lines
etc.) is one pool allocated in `prepare()`.

## Signal flow

```
Voice (x MAX_VOICES)
 ├─ channel A: mode -> slot 1 -> slot 2 -> amp (env x level x vel x pan) ─┐
 ├─ channel B: ...                                                         ├─> channel buses A / B / C
 └─ channel C: ...                                                         ┘
channel buses -> channel-level slots (Image Filter) -> mix x patch gain x headroom (-6 dB)
             -> [patch-change fade] -> Drive -> Crush -> Chorus -> Tape -> MultiComb
             -> [GLITCH pre] -> Delay -> Reverb -> [GLITCH post] -> limiter -> output (-> recording, SPEC 8.3)
```

- The fixed -6 dB headroom (SPEC 19 decision 1) keeps the limiter an
  emergency device; in the v0.2 listening files it never works.
- Channel-level slots (Image Filter, SPEC 6.9) run once per channel on the
  summed bus, after each event segment, with their control on a global
  32-sample grid, so the output does not depend on the block size.

## Performance tools (v0.5)

The arpeggiator, the STEP patterns and GLITCH (`engine/perform/`, see
[perform.md](perform.md)) run inside `Engine::process()` on the sample clock.
The event loop of a block renders up to the next event, ARP action (step,
gate end, ratchet hit), GLITCH grid point or MIDI clock timeout, whichever
comes first, so everything happens at its exact sample whatever the block
size. Keys go through the keyboard transpose and, with the ARP on, into the
ARP chord; the ARP plays the voices. GLITCH Chaos overrides reach the voices
through `EngineShared::chaos` (applied at their control updates); the buffer
events process the mix in place before the limiter. A global modulation
evaluation (`Engine::evaluateGlobalMods()`, only voice-independent sources)
drives the Image Filter targets, the `glitch_prob` destination, the master FX
targets and the Mono LFO rates (v0.7), always at points of the global
32-sample grid (block-size invariant). Mono LFO rate changes rebase the LFO
clock so the phase stays continuous; Poly LFO rates follow the per-voice
matrix of the previous control period.

## Common interface of modes and slots

Every synthesis mode and processing slot type is a parameter table
(`ParamLayout`, `engine/core/params.h`) plus plain functions, registered in
`engine/modes/registry.cpp` / `engine/proc/registry.cpp`:

| | mode (`ModeOps`, `modes/mode.h`) | slot (`ProcOps`, `proc/proc.h`) |
|---|---|---|
| note start | `noteOn(state, ctx)` | `reset(state, ctx)` |
| every 32 samples | `control(state, ctx)` | `control(state, ctx)` |
| every chunk | `render(state, res, l, r, n)` -> mono / stereo | `process(state, res, l, r or nullptr, n)` |
| state | `ModeVoiceState` (2 KB, trivially copyable) + work memory | `ProcState` (512 B) + work memory |

The patch stores parameters by key; reading / writing / sanitizing JSON,
the matrix targets (`x_mode1..8`, `x_slotN_p1..4`), `og_params` and the
consistency test all work from the tables. See [adding_a_mode.md](adding_a_mode.md).

Implemented: modes VA, FM (v0.2), Wavetable (v0.3), Additive (v0.4), VECTOR,
WEST, MODAL (v0.96), GRAND (v0.99.32), VOICE (v0.79), VOCODER (v0.96), Sampler,
Tape, Granular (v0.3), Image Synth (v0.4), in the order the screens show them
(`engine/core/mode_order.h`; patches store the numbers of `SynthMode`); slots Filter, Comb, Formant, Ring,
Shaper (v0.2), Image Filter (v0.4). Additive and Image Synth share
`SineBank` (`engine/core/sine_bank.h`): recurrence oscillators reseeded from
a 32-bit phase every control period, rendered four at a time.

## Voice count (v0.4)

The number of voices of a patch is computed when the patch is prepared, from
the summed CPU cost of its enabled channels (SPEC 19 decision 10): every mode
and slot reports `cpuCost(params)` in ns per sample on the reference PC, the
engine adds the per-voice baseline, envelopes and LFOs, and fits as many
voices into the CM0 budget as possible (`estimateVoices()`, coefficients in
`engine/core/cpu_cost.h`, method in [benchmarks.md](benchmarks.md)).

## Resources (v0.4)

Samples, multi-frame wave tables and shared single-cycle waves are named in
the patch (`samples[48]`, `tables[4]`, `waves[8]`, `images[4]`) and loaded by the app's
`ResourceLoader` (WAV, PNG / JPEG / BMP) inside `preparePatch()`, off the
audio thread: samples are converted to the engine rate and get octave mip
levels, tables get per-octave band-limited mipmaps, images become tables row
by row, and patch images become `ImageGrid`s (128 rows) for Image Synth /
Image Filter. An `imagesynth:` sample source renders an image with Image
Synth into a sample at this point. They are owned by the `PreparedPatch` and freed with it. The live
input (microphone) is a ring buffer the engine fills at the start of every
block before the voices run; Granular reads only past samples, so the result
does not depend on the block size.

`Engine::process()` runs with flush-to-zero (`DenormalGuard`) so silent,
decaying filter states never fall into the slow denormal range.

## Control rate

Each voice updates its control values every 32 samples (counted from its own
note-on, so the output does not depend on the block size):

1. amp envelopes and the free envelopes in use advance by 32 samples (values
   at the end of the period),
2. LFOs (poly: per voice phase; mono: global clock `phase(t)` evaluated at the
   same absolute time by every voice), modulation sources and the matrix,
3. portamento,
4. per channel: gains (L / R) and pitch; the mode targets / slot targets are
   applied to the live parameters, then `control()` of the mode and slots
   compute their own per-sample ramps.

Events are applied at their exact sample: `process()` splits the block at
event times.

## Voices

- Allocation: a free voice, otherwise steal the oldest releasing voice, then
  the oldest sustained (pedal) one, then the oldest held one; 3 ms steal fade.
- Mono (`voices = 1`): note stack (last note priority), legato or retrigger.
  Portamento (off / always / legato) and the bend range are performance
  settings (SPEC 19 decision 4).
- A voice is freed when the amp envelopes of all enabled channels have
  finished. Amp envelopes always reach their end after key-up (SPEC 19
  decision 3): "always" loops are left, and a non-zero end fades out over
  300 ms x master ADSR release.

## Patch change

When a new patch arrives while voices sound, the output fades out over 15 ms
(SPEC 19 decision 2); then the voices stop, the pointers are swapped (the old
patch goes to the garbage queue) and note events received during the fade
are applied to the new patch. Without sounding voices the swap is immediate.

## Output limiter

Gain only (SPEC 9). The required gain `min(1, ceiling / |x|)` is
min-filtered over a 1.5 ms look-ahead, held for 250 ms, released over 400 ms
and smoothed with a 1.5 ms moving average. The output never exceeds the
ceiling (-1 dBFS), and below the ceiling it is bit-identical to the delayed
input.

## Screen data (v0.88)

`Engine::display()` (core/display_tap.h) is what the UI shows of the sound,
without locks:

- Capture: MORPHASE's one-slot mailbox. The UI asks for N frames (up to
  4096), with or without a trigger (rising zero crossing of the mix, for a
  still scope). The audio thread fills one capture (output L / R after the
  limiter, and each channel's mono mix before the master FX) and marks it
  full; nothing more is captured until the UI releases it, so screens that
  do not show the sound cost nothing.
- Peaks of each channel and of the output since the UI last read them.
- The STEP position and the notes held (ARP chord, or voices whose key /
  pedal / HOLD / LATCH is still on), as of the last block.
- What each channel's newest sounding voice shows (v0.90, `ModeDisplay`):
  the play position (Sampler, Tape, Granular, Image Synth), the grains
  (Granular), the modulated main value (WT position, ADD morph, VOICE
  vowel). Each mode fills it in its optional `ModeOps::display`, once per
  block and only while the UI reads the screen data (the peaks' idle
  rule); `touch()` keeps it on.

The UI (ui/synth.h) is the engine's only event producer; the simulator
(platform/sdl) runs `process()` on the miniaudio thread. Since v0.98.0 the
audio output is an `AudioDriver` of platform/common; the device (og_zero)
runs `NullAudio`, the engine against the clock without sound, until its sound
output in v0.98.1.

## Append-only enums

Everything stored by number (modes, slot types, curves, loop modes, ADSR
groups, mono / portamento modes, LFO waves, matrix sources and destinations,
enum parameter values) is append-only. Range checks use the `isValid*()`
helpers and the lookup tables, never ad-hoc comparisons. Parameter keys are
stored in patches and are never renamed.

## Directories

| dir | contents |
|---|---|
| `engine/core` | engine, voice, patch, parameters, events, SPSC queue, FFT, wave tables, DSP helpers |
| `engine/mod` | multi-point envelope, LFO, modulation matrix, source / destination tables |
| `engine/modes` | synthesis modes (all eight), offline note render, and the registry |
| `engine/proc` | processing slots (Filter, Comb, Formant, Ring, Shaper, Image Filter) and the registry |
| `engine/fx` | master FX chain, FX parameters, output limiter, tape character |
| `engine/perform` | arpeggiator, STEP patterns, GLITCH (buffer, Chaos), setting names |
| `app` | patch JSON, settings.json, atomic file save |
| `tools/common` | score parser, WAV I/O, audio analysis, offline render |
| `tools/og_render`, `tools/og_bench`, `tools/og_params` | command-line tools |
| `platform/common` | shared by the simulator and the device (v0.98.0): Session (start-up, the frame), audio drivers (miniaudio, NullAudio), changed rectangle + RGB565 |
| `platform/sdl`, `platform/zero` | the PC simulator og_sim; the device program og_zero (DRM / fbdev panel, evdev keys; docs/device.md) |
| `tests` | unit tests (`ctest --test-dir build`) |

## Editing while the sound plays (v0.89)

The UI keeps its own copy of the patch (ui/synth.h). A numeric, choice or
switch parameter goes to the engine as `EventType::ParamSet` (channel, slot
or mode, index, value): the audio thread writes it into the playing
patch and into the copies the sounding voices read (`Voice::setLiveParam`),
clamped to the parameter's range; no fade. During a patch-change fade the
event waits with the note events and lands in the new patch. A wave table
or envelope reference, a mode change or a channel switched on / off hand
the whole patch over (prepared on the UI thread, swapped with the short
fade). After an edit the UI estimates the voice count again and sends it
(`EventType::VoiceLimit`); without the resources a Sampler / Tape counts as
stereo, so the estimate is never lower than the engine's own.

Lyrics (v0.90) are not a patch change: `Engine::setLyrics()` copies them on
the UI thread and hands the pointer to the audio thread (a small SPSC
queue). At the start of the next block the audio thread takes them, puts
the previous copy on the garbage queue (freed by `collectGarbage()` on the
UI thread) and starts the lyrics from the first syllable. The syllable
being sung finishes; the next note sings the first new one. A patch change
brings back the patch's own lyrics.

The AMP values (v0.91: level, pan, transpose, fine, the amp's velocity
sensitivity and pan, the patch-wide master ADSR) are fields of the patch;
core/amp_params.h describes them once (range, default, label, unit) and
sets them on the UI's copy and, through `EventType::AmpSet`, on the playing
patch. The voices read them every control period, so sounding notes follow
without a fade. A slot parameter goes as `ParamSet` (v0.89); a slot type or
SWAP hands the patch over.

## Slot curves for the screen (v0.91)

`ProcOps` has three optional functions for the SLOT pages, never called on
the audio thread: `responseDb` (Filter, Comb, Formant: the level of a steady
sine after the slot, from the same coefficients as the DSP; the TPT filters
are the bilinear transforms of their analog prototypes, so the prototype
evaluated at the pre-warped frequency is exact), `shape` (Ring: the
modulator's gain over a period; Shaper: the transfer curve) and `position`
(Image Filter: how far it reads through the picture, from the channel-level
state). The test `slots.curves_match_the_dsp` runs sines through the DSP and
compares. `DisplayTap::channelView()` gives the AMP / SLOT pages the
newest sounding voice's amp envelope position and its live (modulated) slot
parameters, measured like `modeDisplay()` only while the UI looks.

## Modulation edits (v0.92)

core/mod_edit.h gives the fields of an envelope point, an LFO and a matrix
slot's amount one setter for the UI's copy of the patch and for the playing
patch (`EventType::EnvSet` / `LfoSet` / `MatrixSet`). The voices' envelope
runners read the points from the playing patch at every segment; a runner
held at its sustain point follows that point's level when it changes (over
about 5 ms; unchanged, the level is the one it reached, so renders are bit
for bit the same). An LFO change rebases the Mono LFO clocks, so their phase
stays continuous. A matrix amount is changed in place only while the slot
stays active (source, destination and a non-zero amount), since the matrix
plan (the active slots, the envelopes and LFOs the voices run) is built when
the patch is prepared; any other matrix or envelope-structure change hands
the patch over. `DisplayTap::modView()` gives the MOD pages the newest
voice's free-envelope positions and source values and the LFO phases.

## The screens and the design mockups (v0.93)

The screens follow the design mockups (devdocs/ui_mockups/, 3x; UI_SPEC
says how). The soft key icons are the mockups' SVG paths, drawn by
ui/icons.cpp (M L H V C S Q A Z) into the 11 px box. The channel screens'
layout lives in ui/channel_draw.cpp; `ModeDisplay::heads` gives the tape
heads (every sounding voice's note and position of a channel), measured
like the rest of the screen data only while the UI looks. `og_compare`
puts a mockup and a screenshot side by side
(devdocs/screens/vX.Y/compare_<screen>.png).

## Performance and FX screens (v0.94)

ARP, STEP and GLITCH are machine settings (app/settings.h): `Synth` sends
them to the engine and, with a settings folder (the data folder in og_sim),
writes `settings.json` and the STEP pattern slot (`Patterns/<n>.json`) as
they change. An FX parameter goes to the playing patch as an event
(`EventType::FxSet`; the master FX read the patch every 32 samples, so no
hand-over); DRY bypasses the seven units through the existing
`EventType::FxBypass` and restores the states kept before. `DisplayTap::
perfView()` gives the PERF and FX screens the ARP notes played, the GLITCH
state (the event count, its kind, the Chaos overrides moving), the
limiter's lowest gain and the output peaks per channel since the last read,
measured only while the UI looks.

## Languages, patch meta and thumbnails (v0.95)

ui/i18n.h holds the sentences of the screens: `Lang/<code>.json` of the data
folder (the repository's `lang/`), English always read as the fallback,
`tr("id")` / `trf("id", {args})` on the UI thread. Fonts::setCjkFirst() puts
the language's CJK face first; `Face::Text` is that face, and a character a
face lacks is looked up in JP / SC / TC in that order (read from disk on
first need). widgets: fitText(), wrapText() and drawToast() keep text in its
box. The patch `meta` (app/patch_meta.h) is read and written next to the
patch JSON by the app layer; the engine's Patch never carries it. Synth keeps
the folder's library (name, meta, facts, file time), the ★ list and the
author (settings.json), saves the playing patch (savePatch) and plays another
patch while SPACE is held (auditionPatch / endAudition, both through
Engine::setPatch). Thumbnails (app/thumbnail.h) render the patch offline in
their own Engine; the PATCH screen runs one at a time on a thread while the
engine has no active voice and stops it through an atomic flag when a note
starts.

## Cards and user waves on the device (v0.95.1)

Patch cards draw their text through `og::CardTextRenderer` (app/patch_card.h);
ui/card_text.h implements it with the UI's Fonts (white text in a canvas of
its own, laid on the card as coverage), so names in any script show; without
one the 5 x 7 dot font draws. The card's meta (category, tags, author) rides
in the chunk JSON and in the QR's compact JSON (`meta`, taken out before the
patch is read). The PATCH screen exports a card in two steps: the sound and
its spectrogram on a thread (`renderSpectrogramImage()`), then the picture,
QR and PNG on the UI thread, where the glyph cache lives. User waves are the
patch's `waves[]` sources; changing one hands the patch over (a short fade);
`Synth::auditionWave()` plays one on a temporary VA patch until SPACE is let
go, like the patch audition.
