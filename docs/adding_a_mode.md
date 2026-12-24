# Adding a synthesis mode

This is the procedure for adding a synthesis mode (in v0.4: Additive and
Image Synth). Complete examples: VA and FM (`engine/modes/va.cpp`,
`fm.cpp`), Wavetable (resource tables), Sampler / Tape (sample zones, key-up
handling, engine-wide key count) and Granular (live input, engine-wide grain
limit).

A mode is **a parameter table plus four plain functions**, registered in one
line of `engine/modes/registry.cpp`. Once registered, the engine, the patch
reader / writer, sanitizing, the modulation matrix, `og_params` and `og_bench`
pick it up without further changes.

## 1. What the engine does for you

For every voice and every enabled channel, the voice:

1. copies the channel's parameters into a per-voice *live* array at note-on,
2. once per **control period** (32 samples) applies the matrix destinations
   `X_mode1..8` to the parameters your layout marks as targets, computes the
   channel pitch (note + transpose + fine + bend + portamento + pitch
   modulation) and the 16 free envelope values, and calls your `control()`,
3. calls your `render()` for each chunk (a chunk is never longer than the
   rest of the current control period; blocks are split at events),
4. runs the two processing slots on your output, then applies the amp
   envelope, level, velocity and pan with per-sample ramps, and sums into the
   channel bus.

So a mode only produces the raw sound of one voice, at the given pitch.

## 2. Files to touch

| file | change |
|---|---|
| `engine/modes/<mode>.cpp` | new: the mode (parameters, state, functions, `ModeOps`) |
| `engine/modes/registry.cpp` | one line: `extern const ModeOps k<Mode>ModeOps;` and the entry in the table (indexed by the `SynthMode` value) |
| `engine/core/mode_order.h` | where the mode is shown: its place in `kModeOrder`, the one table MODE, the patch filter, the Web Editor and `docs/parameters.md` follow (the build stops when a mode is missing; the order itself is in the test `mode_order.every_mode_once_in_the_decided_order`). It has nothing to do with the stored number, which is always the next one at the end of `SynthMode` |
| `engine/CMakeLists.txt` | add the source file |
| `tests/test_<mode>.cpp` + `tests/CMakeLists.txt` | tests (see §8) |
| `tools/og_bench/main.cpp` | benchmark cases for the mode's main settings |
| `assets/patches/vX.Y/`, `assets/scores/vX.Y/`, `scripts/render_vX.Y.sh` | listening files |
| `docs/parameters.md` | regenerate: `build/tools/og_params --out docs/parameters.md` (it also lists the mode's `mode1..8` destinations) |
| `app/card_defaults.inc` | append the mode's defaults to the patch card snapshot: `build/tools/og_card --update-defaults` (v0.79; the test `card.defaults_snapshot` fails until you do) |
| `CHANGELOG.md`, `VERSION` | as usual |

Keep the registry change to the single line of your mode so that two sessions
adding different modes do not conflict. If you need resources (samples,
images), see §6: append new fields at the **end** of the structures and use
new JSON keys, so parallel work merges cleanly.

## 3. The parameter table

```cpp
namespace og {
namespace {

const char* const kInterpNames[] = {"linear", "cubic"};      // enum values: append-only
enum P { Position, Interp, Table, kCount };                  // index order: free to change

const ParamDesc kParams[kCount] = {
    pFloat("position", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f, /*chaos=*/true),
    pEnum("interp", kInterpNames, 2, 0),
    pWaveRef("table"),
};
// Matrix targets: X_mode1..X_mode8 -> parameter index (-1 = unused).
const ParamLayout kLayout = {kParams, kCount, {Position, -1, -1, -1, -1, -1, -1, -1}};
```

- **`key` is stored in patches.** Never rename a key; add a new one instead.
- **Enum values are stored by number.** Name lists are append-only.
- The parameter *index* is internal (patches use keys), so the order may change.
- Builders (`engine/core/params.h`): `pFloat`, `pInt`, `pEnum`, `pBool`,
  `pEnvRef` (0 = none, 1..16 = free envelope), `pWaveRef` (0 = none,
  1..8 = shared wave table slot).
- `ParamScale::Log` parameters must have `min > 0`; modulation multiplies by
  `2^(amount x modRange)` (octaves). `Linear` adds `amount x modRange`.
- Mark the parameters of the GLITCH Chaos pool (SPEC 10.3) with `chaos = true`
  **and** list them with their tier and jump kind in `engine/perform/chaos.cpp`
  (`chaosPool()`); the test `glitch.chaos_pools_and_values` checks that both
  agree. Chaos overrides the parameter in the live parameters the mode reads in
  `control()`, so the mode must read it there (not only in `noteOn()`).
- At most `kMaxModeParams` (96) parameters per mode, 8 matrix targets. Only
  Float / Int parameters can be targets.
- One target may move another parameter while a switch parameter is on
  (v0.96.2): `altTarget` (the target), `altParam` (the parameter moved
  instead), `altWhen` (the Bool / Enum parameter that switches, on at >= 0.5)
  after the targets in the layout. WEST uses it for mode4 (MOD RATIO, or MOD
  FREQ with TRACK FIXED). Code that maps a target to a parameter calls
  `ParamLayout::target(k, params)`.
- The meaning of `mode1..8` per mode is listed by `og_params`; describe it in
  the CHANGELOG too.

`EnvRef` parameters are found automatically: the free envelopes they name are
run per voice and their values arrive in `ModeContext::env` (FM uses this for
its operator envelopes).

## 4. State and functions

```cpp
struct State {          // trivially copyable, <= kModeStateBytes (2048)
  double phase;
  double inc, dinc;     // per-sample ramp, computed in control()
  bool fresh;
};

size_t workFloats(double sampleRate);                       // scratch memory per voice-channel
void noteOn(ModeVoiceState& st, const ModeContext& ctx);    // ctx.legato: keep sounding
void control(ModeVoiceState& st, const ModeContext& ctx);   // once per control period
bool render(ModeVoiceState& st, const PatchResources& res, float* l, float* r, int n);
float cpuCost(const float* params);   // ns per sample per voice on the reference PC
bool stereoOut(const float* params);  // true if render() can return stereo

}  // namespace

extern const ModeOps kWavetableModeOps = {
    "wavetable", &kLayout, cpuCost, /*implemented=*/true,
    workFloats, noteOn, control, render, stereoOut,
};
}  // namespace og
```

- `ModeVoiceState::as<State>()` gives the state. Initialize everything in
  `noteOn()` unless `ctx.legato` is true (mono legato / retrigger: keep the
  phase and the sound going).
- `ModeContext` (`engine/modes/mode.h`): sample rate, tempo, note, velocity,
  `pitch` (semitones, C4 = 60, value at the **end** of the period), `period`
  (32), `params` (live, modulated), `env` (16 free envelope values),
  `res` (resources), `seed` (deterministic per note), and since v0.3:
  `held` (key or pedal still down; the mode sees key-up through it),
  `heldKeys` (keys held over all voices), `time` (absolute sample index of
  the period start), `patchSeed` (`Patch::seed`, for per-key variation),
  `live` (microphone ring buffer), `shared` + `slot` (engine-wide counters,
  e.g. the Granular grain total).
- `control()` computes **targets for the end of the period** and per-sample
  increments `(target - current) / period`. On the first call after a
  non-legato note-on, jump to the target (no ramp from zero).
- `render()` writes `n` samples to `l` and returns `false` (mono), or writes
  `l` and `r` and returns `true` (stereo). The processing slots and the amp
  handle both.
- `modeNoteToInc(semitones, sampleRate)` converts pitch to a phase increment.

## 5. Rules

**Real time** (SPEC 4.3): `control()` and `render()` never allocate, lock,
do I/O or throw. Large buffers (delay lines, grain buffers) come from
`ModeVoiceState::work` (`workSize` floats), allocated by the engine in
`prepare()` from your `workFloats(sampleRate)`; the largest value of all
modes is allocated for every voice and channel, so keep it modest.
`tests/alloc_guard.h` checks this.

**Block size invariance:** the output must not depend on how the host splits
blocks. Keep ramps as per-sample accumulators in the state and continue from
the accumulated value; never recompute "start + step x n" at the end of a
chunk (float rounding differs). The engine test renders with different block
sizes and compares bit for bit.

**Per sample:** no virtual calls, no function pointers. A `switch` per block
is fine; per sample prefer templates (FM: one loop per algorithm) or simple
branches.

**Level:** keep one voice within about +-1 (peaks up to ~1.5 for
DC-free asymmetric waves are fine). The channel level, amp, the fixed -6 dB
master headroom and the limiter (an emergency device) do the rest. Do not
distort unless the mode is meant to (SPEC 9).

**Denormals:** `Engine::process()` runs with flush-to-zero (`DenormalGuard`),
so decaying filter states do not slow down; do not rely on denormals.

**DC:** remove DC your synthesis creates (FM 1:1 ratios, hard sync) with a
one-pole high-pass at ~5 Hz (see `fm.cpp`, `va.cpp`).

**Aliasing:** band-limit what you can: `MipWave` (`engine/core/wavetable.h`)
gives per-octave mipmaps; `MipWave::levelFor(inc)` selects the level.

**Determinism:** use `ctx.seed` for randomness (xorshift, `og::Rng`), never
`rand()` or time.

**Pitch:** use `ctx.pitch`, not `ctx.note`: it includes bend, glide and pitch
modulation. Use `ctx.note` only for key-based choices (multi-sample zones,
key tracking of levels).

## 6. Resources (samples, images, wave tables)

Resources are resolved off the audio thread in `preparePatch()` and reach
the audio thread only through the patch pointer swap. What exists (v0.4):

| patch field | resource (`PatchResources`) | modes read it with |
|---|---|---|
| `waves[8]` (`WaveSlot`) | `waves`: single-cycle `MipWave` | `res.wave(ref)` (`pWaveRef`) |
| `samples[16]` (`SampleSlot`) | `samples`: `SampleZone` (engine-rate `SampleData` with octave mip levels + key / velocity range, root, group, fine, gain) | `res.sample(ref)`, `res.findZone(group, key, velocity)` |
| `tables[4]` (`TableSlot`) | `tables`: `WavetableData` (up to 64 frames x 2048, per-octave mipmaps) | `res.table(ref)` |
| `images[4]` (`ImageSlot`) | `images`: `ImageGrid` (128 rows x up to 1024 columns; luma, red, green planes) | `res.image(ref)` |

Sources are `builtin:<name>` (no file) or paths handed to the app's
`ResourceLoader` (`loadAudio`, `loadImage`, `loadWave`; the file loader in
`app/resource_loader.*` decodes WAV and PNG / JPEG / BMP). Engine-side
helpers in `engine/core/resources.h`: `resample()`, `SampleData`,
`hermite()`, `sampleLevelFor()`, `WavetableData`, `ImageData`,
`tableFromImage()`, `tableFromAudio()`.

To add a new kind of resource (images were added this way in v0.4):

1. Add a fixed-size reference array at the **end** of `Patch` (file names,
   like `TableSlot`) and its own JSON key in `app/patch_json.cpp`.
2. Add a pointer array at the end of `PatchResources` and owning storage at
   the end of `PreparedPatch`; resolve it in `preparePatch()` with
   `ResourceLoader::loadImage()` (already implemented; `ImageData` holds
   0..1 pixels, gray or RGB).
3. Modes reference it with an `Int` parameter (slot number).

Never load or free on the audio thread.

## 7. CPU cost and voice count

Since v0.4 the voice count of a patch is computed from the summed cost of its
enabled channels (SPEC 19 decision 10, `estimateVoices()` in
`engine/core/patch.cpp`). A mode takes part through two functions:

- `cpuCost(params, res)`: ns per sample for one voice of this mode on the
  reference PC, as a function of the parameters that change the work (unison
  voices, operators, partials, grains, rows ...). Count the worst case of the
  parameters (for example all partials below Nyquist). `res` (since v0.5) are
  the loaded resources or nullptr when unknown: Sampler / Tape count mono
  samples cheaper (SPEC 19 decision 16) and the expensive case when nullptr.
- `stereoOut(params, res)`: `true` if `render()` can return stereo with these
  parameters. The voice-level processing slots then run twice, and the model
  doubles their cost. When unsure, return `true` (safe side).

To get the numbers: add cases to `tools/og_bench/main.cpp` (one in the normal
table, and pairs that differ in one feature in `runCalibration()`), run
`og_bench --calibrate`, put the differences into `cpuCost()`, then check the
"Voice limit model" table of `og_bench --out docs/benchmarks.md`: the estimate
(which includes the x1.15 margin) should be at or above the measurement.
Processing slots have the same `cpuCost(params)` in `ProcOps`.

## 8. Tests

Use the helpers in `tests/test_v02.cpp` (`runMode()` runs a mode directly
without the engine) and `tests/test_v03.cpp` (`renderWith()` with a
`MemoryLoader` for resources, `peakHz()` for pitch). At least:

- every parameter at its default renders finite, bounded audio;
- the pitch is right (`ctx.pitch` 69 -> 440 Hz), including legato;
- extreme parameter values stay finite and bounded;
- matrix targets move what they should;
- a full-engine render with the mode is identical with block sizes 128 and 37;
- `process()` does not allocate with the mode active (see
  `engine.v02_block_invariance_and_no_alloc`).

The parameter-table consistency test (`params.layouts_are_consistent`) checks
every registered mode automatically.

## 9. Channel-level processing (Image Filter)

Processing slots run per voice, except those for which `isChannelLevelProc()`
is true (Image Filter, SPEC 6.9). The voice skips them; the engine runs them
on the summed channel bus in `Engine::processChannelLevel()` after each event
segment, with one state per channel and slot. Their matrix targets are driven
by the global sources only (`Engine::evaluateGlobalMods()`, SPEC 19 decision
17). Their `control()` runs on a
global 32-sample grid (so the result does not depend on the block size);
`ProcContext::time` is the sample index and `resetTime` the time of the first
note-on after silence. Their cost is paid once per channel, not per voice.

## 10. A mode with a channel-level stage (VOCODER)

The VOCODER (v0.96.4, SPEC 6.14) is the one mode whose sound is not finished
per voice: its `render()` gives only the carrier, and
`Engine::processVocoder()` runs the analysis / synthesis stage
(`engine/modes/vocoder.h`) once per channel on the mono sum of the voices,
then both processing slots, then LEVEL and PAN. The voice therefore sums a
VOCODER channel without LEVEL / PAN and skips its slots; the stage's matrix
targets, like those of §9, follow the global sources only. A channel another
channel's VOCODER listens to also adds its voices to a mono tap
(`ChannelBuses::tap`) before its LEVEL / PAN / MUTE. The stage's cost goes
into `VoiceEstimate::channelNs` (`vocoder::stageCost()`), not into
`cpuCost()`.

## 11. A mode with a third bus, and voices that end by themselves (GRAND)

GRAND (`engine/modes/grand.*`) is the piano. Its strings run per voice, its
soundboard (72 resonances) once per channel in `Engine::processGrand()`, then
both slots (in stereo), WIDTH, LEVEL and PAN. For it `ModeOps` has three more
functions at its end; they are `nullptr` for every other mode, which then
runs as before:

- `renderSend(st, res, l, r, send, n)` replaces `render()`: `l` / `r` go past
  the soundboard, `send` goes into it (`ChannelBuses::board`).
- `finished(st)`: the note has died away. When every channel of a voice says
  so, the voice is freed, also while the key or the pedal is down.
- `loudness(st)`: how loud the note is now (power). When the voices run out,
  `Engine::startGrandNote()` gives up the quietest note (released ones first,
  then those the pedal holds, then the held ones; the lowest note and those
  younger than 0.2 s only when there is no other) and fades it over 45 ms on
  one of two spare voices, so that the new note does not wait.

`ModeContext::keyPitch` is the pitch of the key without glide, bend and
modulation: GRAND chooses its table by it. Its tables (`grand_tables.inc`)
are written by `tools/grand_proto` (`grand_full export`), not by hand, and
`grand_full engine` measures the engine against the prototype key by key.

Its `display()` fills `ModeDisplay::level` and `age` for one voice; the engine
copies them with the velocity and the held key of every sounding voice into
`headLevel`, `headAge`, `headVel` and `headHeld`. Both pictures (`ui/channel_grand.cpp`,
`drawGrandViz()` in `assets/web/panel.js`) draw from these and from
`ui::grandPlan()`.

GRAND is the one mode with an amp of its own (`grand::pianoAmpEnv()`): the
dampers are in the model, so any other envelope would cut or lower the tail.
`Synth::setChannelMode()` swaps it in and out where the mode is chosen on a
screen; a patch file simply holds it. `randomizeChannel()` with `keepMode` moves
only its knobs.

A parameter that is a performance state and must not be stored (the
VOCODER's FREEZE) is wrapped in `transient(...)`: the patch writer leaves it
out, the reader ignores it, and it is not in the card defaults.
