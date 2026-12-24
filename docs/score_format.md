# Score format (og_render performance data)

A score is a plain text file. One command per line; `#` at the start of a
line or after whitespace starts a comment.

```
# comment
tempo 120          # initial tempo in BPM (before any event)
unit beats         # times are in beats (default: seconds)

0     arp on on               # v0.5: arpeggiator / GLITCH settings
0     glitch prob 40
0     note C4,E4,G4 100 1.5   # notes with velocity and duration
0.5   cc 1 64                 # mod wheel to the middle
1     bend -0.5               # pitch bend, -1..1
2     on  A3 90               # note on (velocity optional, default 100)
3     off A3                  # note off
3     sustain on              # sustain pedal
4     at 80                   # channel aftertouch 0..127
4     tempo 140               # tempo change from this time on
4     bendrange 12            # pitch-bend range (performance setting)
4     porta legato 80         # portamento off|always|legato [ms]
5     alloff                  # release every voice
6     patch other.json        # patch change (path relative to the score)
8     end                     # optional: render exactly up to here
```

## Directives (no time)

| directive | meaning |
|---|---|
| `tempo <bpm>` | Initial tempo (20..400). Must come before the first event. Sent to the engine at time 0 (tempo-synced envelopes use it). |
| `unit seconds\|beats` | Unit of every time and duration in the file. Must come before the first event. |
| `lyrics <romaji ...>` | VOICE lyrics (v0.80, SPEC 6.10): the rest of the line replaces the lyrics of the patch and of every `patch` change in the score (e.g. `lyrics ko n ni chi wa`). Must come before the first event. Unreadable romaji is an error. |
| `lyrics_end loop\|stop` | What happens after the last syllable (replaces the patch's `end`). Must come before the first event. |

## Events (`<time> <command> ...`)

| command | arguments | meaning |
|---|---|---|
| `on` | `<notes> [velocity]` | Note on. Velocity 1..127 (default 100). |
| `off` | `<notes>` | Note off. |
| `note` | `<notes> <velocity> <duration>` | Note on, and note off after `duration`. v0.98.4: the notes of a score go through the patch's scale lock and chord mode (`perf.key`); under MAP the white keys play the scale's degrees, the black keys nothing. |
| `cc` | `<number> <value>` | Control change, both 0..127. CC 1 = mod wheel, CC 64 = sustain, CC 120 = all sound off, CC 123 = all notes off. |
| `bend` | `<-1..1>` | Pitch bend. The range in semitones is a performance setting (`bendrange`, settings.json). |
| `at` | `<0..127>` | Channel aftertouch. |
| `sustain` | `on\|off` | Sustain pedal. |
| `tempo` | `<bpm>` | Tempo change. With `unit beats`, later beat times are converted with the new tempo. |
| `alloff` | | Release all voices. |
| `bendrange` | `<0..48>` | Pitch-bend range in semitones (performance setting, not in the patch). |
| `porta` | `off\|always\|legato [ms]` | Portamento mode and time (default 100 ms; performance setting). |
| `patch` | `<file.json> [morph ms]` | Patch change. The output fades out over 15 ms, then the new patch takes over; note events during the fade are applied after it. Relative paths are relative to the score file. v0.97.1.4: with a morph time (1..10000 ms) the patch morphs from the sound playing instead (SPEC 5.6): the notes go on, continuous values move, a channel of another mode fades out. |
| `end` | | End of the render (otherwise: the render stops when every voice has finished after the last event and the arpeggiator holds no chord, at most `--tail` seconds later). |
| `arp` | `<key> <value>` | Arpeggiator setting (v0.5): `on`, `pattern`, `latch`, `latch_mode`, `rate`, `swing`, `gate`, `octave`, `clock_sync`, `oct_trn`, `midi_out`, and the STEP pattern's `length` / `wrap`. Values as in [perform.md](perform.md) (names, numbers, `on`/`off`). |
| `step` | `<1..16> <note 0..8> <oct -2..2> <vel 1..127> <gate 10..200>` | One step of the STEP pattern. |
| `glitch` | `<key> <value>` | GLITCH setting: `on`, `rate`, `prob`, `hold_prob`, `buffer`, `chaos`, `length`, `amount`, `arp`. |
| `glitchkey` | `on\|off` | The GLITCH key held / released (Hold%). |
| `tapestop` | `on\|off` | v0.98.5: the Tape Stop pressed / let go (fn + T held). |
| `tape` | `mode stop\|brake\|spinback`, `stop_ms 50..4000`, `start_ms 0..4000`, `curve 0..100` | v0.98.5: a Tape Stop setting (PERF > TAPE). |
| `loop` | `trigger\|stop\|undo\|clear` or `source synth\|mic\|synth_mic`, `length 1\|2\|4\|8\|free`, `quantize off\|beat\|bar`, `count_in off\|1_bar`, `click off\|rec\|on`, `click_level 0..100`, `feedback 0..100`, `level 0..100`, `mute on\|off`, `panel on\|off` | v0.98.9 / v0.98.9.2: a phrase looper command (fn + Q / E / W) or setting (PERF > LOOP; `panel on` marks PERF > LOOP as open so `CLICK = ON` sounds while `EMPTY`). |
| `hold` | `on\|off` | Note hold (same path as the sustain pedal). |
| `transpose` | `<-48..48>` | Keyboard octave / transpose in semitones (see `oct_trn`). |
| `clock` | `<bpm> <beats>` | MIDI clock: 24 ticks per beat at `bpm` (seconds, independent of the score tempo) for `beats` beats from this time. |
| `start` / `continue` / `stop` | | MIDI Start / Continue / Stop. |
| `bypass` | `<unit> on|off` | FX shortcut (v0.6): `drive`, `crush`, `chorus`, `tape`, `multicomb`, `delay`, `reverb`. |
| `lyrics_reset` | | VOICE lyrics: the next note sings the first syllable again (v0.80, the engine event LyricsReset). |
| `freeze` | `on` or `off` | VOCODER: hold the band levels (FREEZE) on every VOCODER channel, or follow the modulator again (v0.96.4, the engine event VocoderFreeze). Patches do not store it. |

`<notes>` is one note or a comma-separated list (no spaces): `C4`, `F#3`,
`Bb2`, `C-1`, or MIDI numbers `0..127`. **C4 = 60** (A4 = 69 = 440 Hz).

`#` starts a comment only at the start of a line or after whitespace, so
sharps (`F#3`) are part of the note name (fixed in v0.3; before, `#` started a
comment anywhere).

Events at the same time keep the file order, except that note-offs are
applied before other events at the same time (so `0 note C4 100 1` followed
by `1 on C4` plays two notes).

## Standard MIDI files (v0.73)

`--score` also takes a standard MIDI file: a path ending in `.mid` or
`.midi` (any case) is read as SMF instead of text.

- Formats 0 and 1. All tracks and all 16 channels are merged into one
  performance (the patch plays everything).
- Used: note on / off (note on with velocity 0 = off), velocity (/ 127),
  pitch bend (14 bit, -1..1; the range is the `bendrange` performance setting,
  default 2 semitones), control change (`cc`: CC 1 mod wheel, CC 64 sustain,
  CC 120 / 123 all sound / notes off, any other CC as a matrix source),
  channel pressure (aftertouch) and tempo changes (meta 0x51; also sent to the
  engine as `tempo` events, so tempo-synced LFOs, envelopes, delay, ARP and
  GLITCH follow). Before the first tempo event: 120 BPM.
- Skipped: program change, poly pressure, SysEx and other meta events.
- Division in ticks per quarter note or SMPTE frames.
- Ties at the same tick: note-offs first, then file order (like text scores).
- The render ends when every voice has finished after the last event (at most
  `--tail` seconds later, `--max-length` 10 s by default).

```
og_render --patch patches/factory/03_FM_Electric_Piano.json --score song.mid --out song.wav
```

## og_render

```
og_render --patch P.json --score S.txt|S.mid --out O.wav
          [--sr 48000] [--block 128] [--bits 16] [--tail 3] [--max-length 10]
          [--settings settings.json] [--data dir] [--input in.wav] [--click]
          [--report report.md] [--note text] [--quiet]
```

- `--bits`: 16 (TPDF dither, default), 24, or 32 (float).
- `--settings`: a settings.json with the pitch-bend range, portamento, tempo,
  and (v0.5) the arpeggiator, STEP pattern and GLITCH settings.
- `--data`: folder for the samples / tables / images named in the patch
  (default: the folder of the patch file). Since v0.74 every resource named
  in the patch (and in patches loaded by `patch` events) must load: otherwise
  og_render prints a `resource error` per file and exits with code 1 without
  writing the WAV.
- Paths (options, `patch` events, resource names) may use `/` or `\`;
  paths starting with `/`, `\` or a drive letter (`C:`) are absolute (v0.74).
- `--input`: a WAV used as the live (microphone) input, e.g. for Granular
  with `source` = live. It starts at time 0.
- `--click`: include the looper's metronome / count-in click in the rendered
  output (v0.98.9.2, for auditioning; by default the click is excluded from
  `og_render` output, just as from loop and `SMP > REC` recordings).
- `--report`: appends a row (peak, RMS, DC, NaN/Inf, clicks, limiter gain
  reduction, peak voice count, steals) to a Markdown file and creates the
  header if the file does not exist.
- Exit codes: 1 = an input could not be read (no WAV written), 2 = wrong
  options, 3 = a failed check: a peak above 0 dBFS or a NaN / Inf sample.
- The result does not depend on `--block` (block-size invariance is tested),
  except that the automatic end is found on block boundaries.
