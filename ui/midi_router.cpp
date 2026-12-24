#include "midi_router.h"

#include <cmath>

#include "core/engine.h"
#include "core/event.h"
#include "perform/key_chord.h"

namespace og::ui {

namespace {

inline bool bit(const std::array<uint64_t, 2>& b, int n) { return (b[static_cast<size_t>(n >> 6)] >> (n & 63)) & 1u; }
inline void setBit(std::array<uint64_t, 2>& b, int n, bool on) {
  const uint64_t m = uint64_t{1} << (n & 63);
  if (on)
    b[static_cast<size_t>(n >> 6)] |= m;
  else
    b[static_cast<size_t>(n >> 6)] &= ~m;
}

}  // namespace

void MidiRouter::post(const og::Event& e) {
  if (!engine_) return;
  og::Event ev = e;
  // v0.98.9.3 (G3): stamped as it arrives; the engine places it one period later at its own sample.
  if (ev.arriveUs == 0) ev.arriveUs = og::Engine::midiStampNow();
  engine_->postMidiEvent(ev);
}

bool MidiRouter::route(int source, uint8_t status, uint8_t d1, uint8_t d2, double keyMs, bool& routed) {
  routed = false;
  if (status < 0x80) return false;
  Held* h = source >= 0 && source < kMaxSources ? &held_[static_cast<size_t>(source)] : nullptr;
  og::Event ev;
  if (status >= 0xF8) {  // real time: the clock (the ARP follows it with CLOCK IN), start, stop
    switch (status) {
      case 0xF8: ev.type = og::EventType::MidiClock; break;
      case 0xFA: ev.type = og::EventType::MidiStart; break;
      case 0xFB: ev.type = og::EventType::MidiContinue; break;
      case 0xFC: ev.type = og::EventType::MidiStop; break;
      case 0xFE: return false;  // active sensing (every 300 ms from some keyboards): dropped
      default: return true;     // reset: to the app (which ignores it)
    }
    post(ev);
    routed = true;
    return true;
  }
  if (status >= 0xF0) return true;  // system common: the app's (ignored)
  const int channel = channel_.load(std::memory_order_relaxed);
  if (channel != 0 && (status & 0x0F) + 1 != channel) return true;  // on to the app (--log-midi), which ignores it
  d1 &= 0x7F;
  d2 &= 0x7F;
  switch (status & 0xF0) {
    case 0x90:
      if (d2 > 0) {  // as Synth::noteOn (the source: MIDI, for APPLY TO MIDI IN)
        ev = og::Event::noteOn(d1, static_cast<float>(d2) / 127.0f);
        ev.data = og::kNoteFromMidi;
        if (keyMs >= 0.0) ev.keyTime = static_cast<uint32_t>(static_cast<uint64_t>(std::llround(keyMs)) % 0xFFFFFFFFull) + 1u;
        post(ev);
        if (h) setBit(h->notes, d1, true);
        routed = true;
        return true;
      }
      [[fallthrough]];
    case 0x80:
      ev.type = og::EventType::NoteOff;
      ev.note = d1;
      post(ev);
      if (h) setBit(h->notes, d1, false);
      routed = true;
      return true;
    case 0xE0: {
      const float v = static_cast<float>((d2 << 7 | d1) - 8192) / 8192.0f;
      post(og::Event::make(og::EventType::PitchBend, v < -1.0f ? -1.0f : v));
      if (h) h->bend = v != 0.0f;
      routed = true;
      return true;
    }
    case 0xD0:
      post(og::Event::make(og::EventType::Aftertouch, static_cast<float>(d1) / 127.0f));
      if (h) h->pressure = d1 != 0;
      routed = true;
      return true;
    case 0xB0:
      if (learning_.load(std::memory_order_acquire)) return true;  // learnt only (the app)
      ev.type = og::EventType::ControlChange;  // as Synth::midiControl
      ev.data = d1;
      ev.value = static_cast<float>(d2) / 127.0f;
      post(ev);
      if (h && d1 == 64) h->pedal = d2 >= 64;
      routed = true;
      return true;
    default:  // program change, polyphonic pressure: the app's
      return true;
  }
}

void MidiRouter::release(int source) {
  if (source < 0 || source >= kMaxSources) return;
  Held& h = held_[static_cast<size_t>(source)];
  for (int n = 0; n < 128; ++n) {
    if (!bit(h.notes, n)) continue;
    og::Event ev;
    ev.type = og::EventType::NoteOff;
    ev.note = static_cast<uint8_t>(n);
    post(ev);
  }
  if (h.pedal) {
    og::Event ev;
    ev.type = og::EventType::ControlChange;
    ev.data = 64;
    ev.value = 0.0f;
    post(ev);
  }
  if (h.bend) post(og::Event::make(og::EventType::PitchBend, 0.0f));
  if (h.pressure) post(og::Event::make(og::EventType::Aftertouch, 0.0f));
  h = Held{};
}

void MidiRouter::reset(int source) {
  if (source >= 0 && source < kMaxSources) held_[static_cast<size_t>(source)] = Held{};
}

}  // namespace og::ui
