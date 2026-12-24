// Common performance events (keys, MIDI, app controls) sent to the engine.
#pragma once

#include <cstdint>

namespace og {

enum class EventType : uint8_t {
  NoteOn,       // note, value = velocity 0..1
  NoteOff,      // note
  ControlChange,// data = CC number, value = 0..1
  PitchBend,    // value = -1..1
  Aftertouch,   // channel pressure, value = 0..1
  Sustain,      // value >= 0.5 = pedal down
  AllNotesOff,  // release every voice
  AllSoundOff,  // stop every voice immediately
  Tempo,        // value = BPM
  // Performance settings (not stored in patches, SPEC 19 decision 4).
  BendRange,    // value = semitones 0..48
  Portamento,   // data = PortaMode, value = time in ms
  // v0.5: performance tools (device settings, SPEC 10.2 / 10.3).
  ArpParam,     // data = ArpParamId, value
  ArpStep,      // note = step 0..15, data = ArpStepField, value
  GlitchParam,  // data = GlitchParamId, value
  NoteHold,     // value >= 0.5 = note hold on (same path as the sustain pedal)
  GlitchHold,   // value >= 0.5 = GLITCH key held
  MidiClock,    // 0xF8 (24 per quarter note)
  MidiStart,    // 0xFA
  MidiContinue, // 0xFB
  MidiStop,     // 0xFC
  KeyTranspose, // value = keyboard octave / transpose in semitones (-48..48)
  // v0.6
  FxBypass,     // data = FxType, value >= 0.5 = bypassed (FX shortcut, not stored)
  RecordStart,  // resampling (SPEC 8.3): start recording the output into the record target
  RecordStop,
  // v0.80
  LyricsReset,  // VOICE lyrics: the next note sings the first syllable (SPEC 6.10)
  // v0.88
  ChannelMute,  // data = channel 0..2, value >= 0.5 = muted (PLAY keys 1 / 2 / 3, not stored)
  // v0.89: editing while sounding (no patch-change fade).
  ParamSet,     // data = channel | (slot + 1) << 2 (slot -1 = the mode), note = parameter index, value
  VoiceLimit,   // value = voice count of the current patch (the UI's estimate after an edit)
  // v0.91
  AmpSet,       // data = channel, note = AmpParam (core/amp_params.h), value (master ADSR: the patch)
  // v0.92 (core/mod_edit.h)
  EnvSet,       // data = envelope id | field << 5, note = point, value
  LfoSet,       // data = LFO 0..3, note = LfoField, value
  MatrixSet,    // data = slot 0..15, value = amount (the slot stays active)
  // v0.94
  FxSet,        // data = FxType, note = parameter index, value (the playing patch, no fade)
  // v0.96.4
  VocoderFreeze,  // data = channel 0..2 (or 127: every VOCODER channel), value >= 0.5 = hold the band levels (not stored)
  // v0.96.8
  ChordWindow,    // value = ms (PerformSettings::chordWindowMs)
  // v0.98.4 (SPEC 10.4)
  KeySet,         // data = KeyField, note = MEMORY index, value (the playing patch's perf.key, no fade)
  KeyMidiIn,      // value >= 0.5 = scale lock / chord mode act on MIDI in (SET > KEYBOARD APPLY TO MIDI IN)
  // v0.98.5 (SPEC 10.3): Tape Stop
  TapeStop,       // value >= 0.5 = stop (fn+T held / toggled on), else start
  TapeSet,        // data = TapeField, value (a device setting)
  // v0.98.6.1 (SPEC 15): MIDI out
  MidiOutSet,     // data bit 0 = the keys' notes out (ARP off), bit 1 = the clock out (a device setting)
  // v0.98.7: PERF > TAPE TILT
  TapeTilt,       // value 0 .. 1: how much the tilt slows the tape (0 = not at all, 1 = to a stop)
  // v0.98.8 (SPEC 8.1 / 8.3): a take into the recording ring
  RingRecord,     // data = RecSource | RecStart << 2, value = bars (RecStart::Bar)
  RingRecordStop, // ends the take now
  // v0.98.9 (SPEC 10.4): the phrase looper
  LooperCmd,      // data = LooperCommand (Trigger, PlayStop, Undo, Clear)
  LooperSet,      // data = LooperField, value (a device setting)
  // v0.98.9.2: whether PERF > LOOP is open on the UI (CLICK = ON audible preview)
  LoopPanel,      // value >= 0.5 = open
  // v0.99.1.2: live patch common edits (no patch-change fade)
  PatchGain,      // value = gainDb (-60..12)
  MonoModeSet,    // value >= 0.5 = Legato, else Retrigger
  // v0.99.7: the Image Filter CURVE, edited while sounding (no fade)
  CurveSet,       // data = paramSetTarget(channel, slot), note = point | field << 4 (CurveField), value
  // v0.99.13: per-channel key / velocity split and fixed pitch (no fade)
  ChanSplitSet,   // data = channel 0..2, note = SplitParam (core/amp_params.h), value
};

// v0.99.7: EventType::CurveSet fields.
enum class CurveField : uint8_t { X = 0, Db = 1, Count = 2 };
constexpr uint8_t curveSetNote(int point, CurveField f) {
  return static_cast<uint8_t>((point & 15) | (static_cast<int>(f) << 4));
}

// EventType::ParamSet `data` for a mode (slot = -1) or slot (0..) parameter.
constexpr uint8_t paramSetTarget(int channel, int slot) {
  return static_cast<uint8_t>((channel & 3) | ((slot + 1) << 2));
}

struct Event {
  EventType type = EventType::NoteOn;
  uint8_t note = 0;
  uint8_t data = 0;    // NoteOn / NoteOff: where the note comes from (kNoteFromKeys ...)
  int8_t transpose = 0;  // v0.98.4: NoteOn from the keys: the transpose (V / B) already in `note`
  uint32_t frame = 0;  // offset inside the next process() block
  float value = 0.0f;
  // v0.96.8: when the key went down on the UI's clock (ms + 1; 0 = unknown:
  // MIDI, scores). VOICE lyrics judge chords by it.
  uint32_t keyTime = 0;
  // v0.98.9.3 (G3): when the MIDI thread received it (steady clock, microseconds
  // mod 2^32; 0 = unknown). Used only with Engine::setMidiTimestamps(true).
  uint32_t arriveUs = 0;

  static Event noteOn(int note, float velocity, uint32_t frame = 0) {
    Event e;
    e.type = EventType::NoteOn;
    e.note = static_cast<uint8_t>(note & 127);
    e.value = velocity;
    e.frame = frame;
    return e;
  }
  static Event noteOff(int note, uint32_t frame = 0) {
    Event e;
    e.type = EventType::NoteOff;
    e.note = static_cast<uint8_t>(note & 127);
    e.frame = frame;
    return e;
  }
  static Event make(EventType type, float value, uint32_t frame = 0, int data = 0) {
    Event e;
    e.type = type;
    e.value = value;
    e.frame = frame;
    e.data = static_cast<uint8_t>(data & 127);
    return e;
  }
};

}  // namespace og
