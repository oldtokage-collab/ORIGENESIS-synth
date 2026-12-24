#include "key_router.h"

#include <algorithm>
#include <cmath>

#include "core/engine.h"
#include "core/scales.h"

namespace og::ui {

namespace {

// Piano layout (UI_SPEC 5.2): A row white keys C .. D, Q row black keys.
int pianoOffset(Key k) {
  switch (k) {
    case Key::A: return 0;
    case Key::W: return 1;
    case Key::S: return 2;
    case Key::E: return 3;
    case Key::D: return 4;
    case Key::F: return 5;
    case Key::T: return 6;
    case Key::G: return 7;
    case Key::Y: return 8;
    case Key::H: return 9;
    case Key::U: return 10;
    case Key::J: return 11;
    case Key::K: return 12;
    case Key::O: return 13;
    case Key::L: return 14;
    case Key::P: return 15;
    default: return -1;
  }
}

// MAP (v0.98.4, the former scale layout): the scale's notes in key order,
// A row A .. L = degrees 0 .. 8; the Q row Q .. P goes on (CONTINUE, degrees
// 9 .. 18) or plays the A row an octave up (OCTAVE).
int scaleDegree(Key k, int scale, int rows) {
  if (k >= Key::A && k <= Key::L)
    return og::scaleMapKeyDegree(scale, og::KeyRows::Continue, false, static_cast<int>(k) - static_cast<int>(Key::A));
  if (k >= Key::Q && k <= Key::P)
    return og::scaleMapKeyDegree(scale, static_cast<og::KeyRows>(rows), true, static_cast<int>(k) - static_cast<int>(Key::Q));
  return -1;
}

int pitchIndex(Key k) {
  switch (k) {
    case Key::N: return 0;
    case Key::M: return 1;
    case Key::V: return 2;
    case Key::B: return 3;
    default: return -1;
  }
}

uint32_t keyTime(double keyMs) {
  return keyMs >= 0.0 ? static_cast<uint32_t>(static_cast<uint64_t>(std::llround(keyMs)) % 0xFFFFFFFFull) + 1u : 0u;
}

}  // namespace

void KeyRouter::setKeyboard(int lock, int rows, int scale, int root) {
  lock_.store(lock, std::memory_order_relaxed);
  rows_.store(rows, std::memory_order_relaxed);
  scale_.store(scale, std::memory_order_relaxed);
  key_.store(root, std::memory_order_relaxed);
}

int KeyRouter::noteFor(Key k) const {
  // v0.98.4: the scale lock in the key's own octave, then the transpose.
  const int base = 12 * (octave() + 1);
  const int lock = lock_.load(std::memory_order_relaxed);
  const int scale = scale_.load(std::memory_order_relaxed), root = key_.load(std::memory_order_relaxed);
  int n = -1;
  if (lock != static_cast<int>(og::ScaleLock::Map)) {
    const int o = pianoOffset(k);
    if (o >= 0) n = base + o;
    if (n >= 0 && lock == static_cast<int>(og::ScaleLock::Snap)) n = og::scaleSnap(scale, root, n);
  } else {
    const int d = scaleDegree(k, scale, rows_.load(std::memory_order_relaxed));
    if (d >= 0) n = base + root + og::scaleDegreeOffset(scale, d);
  }
  if (n >= 0) n += transpose();
  return n >= 0 && n <= 127 ? n : -1;
}

bool KeyRouter::pitchKey(Key k, bool down) {
  // v0.96 (SPEC 19 #84): N / M the octave, V / B the transpose (-12..+12);
  // the pair pressed together (one held while the other goes down) goes
  // back to the octave 4 / no transpose.
  const int i = pitchIndex(k);
  if (i < 0) return false;
  if (!down) {
    pitchHeld_[static_cast<size_t>(i)].store(false, std::memory_order_relaxed);
    return true;
  }
  const bool other = pitchHeld_[static_cast<size_t>(i ^ 1)].load(std::memory_order_relaxed);
  if (i < 2) {
    octave_.store(other ? 4 : std::clamp(octave() + (i == 0 ? -1 : 1), 1, 7), std::memory_order_relaxed);
  } else {
    transpose_.store(other ? 0 : std::clamp(transpose() + (i == 2 ? -1 : 1), -12, 12), std::memory_order_relaxed);
  }
  pitchHeld_[static_cast<size_t>(i)].store(true, std::memory_order_relaxed);
  return true;
}

KeyRouter::Routed KeyRouter::route(Key k, bool down, double keyMs) {
  Routed r;
  r.seq = ++seq_;
  if (k == Key::None || k >= Key::kCount) return r;
  const size_t i = static_cast<size_t>(k);
  if (isModifier(k)) {  // tracked here; the app keeps its own state of them too
    modsHeld_ = std::max(0, modsHeld_ + (down ? 1 : -1));
    return r;
  }
  if (k == Key::Ctrl) {
    // v0.99.23: Ctrl is Mod-Tap (shortcuts while held, keyboard mode toggle on
    // tap release). Wait for the app on both edges so a key right after a tap
    // sees the updated view.
    ctrlHeld_ = down;
    barrier_ = r.seq;
    return r;
  }
  if (!down) {
    // A release ends what this router started with the press, wherever the
    // app is now (as the app ends notes, bend and sustain on any screen).
    if (keyNote_[i] >= 0) {
      og::Event ev;
      ev.type = og::EventType::NoteOff;
      ev.note = static_cast<uint8_t>(keyNote_[i]);
      if (engine_) engine_->postKeyEvent(ev);
      keyNote_[i] = -1;
      r.routed = true;
    } else if (took_[i]) {
      took_[i] = false;
      if (k == Key::Z || k == Key::X) {
        og::Event ev;
        ev.type = og::EventType::PitchBend;
        ev.value = 0.0f;
        if (engine_) engine_->postKeyEvent(ev);
      } else if (k == Key::Space) {
        og::Event ev;
        ev.type = og::EventType::Sustain;
        ev.value = 0.0f;
        if (engine_) engine_->postKeyEvent(ev);
      } else {
        pitchKey(k, false);
      }
      r.routed = true;
    }
    return r;
  }
  const View view = static_cast<View>(view_.load(std::memory_order_acquire));
  const bool ready = processed_.load(std::memory_order_acquire) >= barrier_;
  bool took = false;
  if (ready && view != View::Off && modsHeld_ == 0 && !ctrlHeld_) {
    const int n = noteFor(k);
    if (n >= 0) {
      if (keyNote_[i] >= 0) {  // never two notes for one key
        og::Event off;
        off.type = og::EventType::NoteOff;
        off.note = static_cast<uint8_t>(keyNote_[i]);
        if (engine_) engine_->postKeyEvent(off);
      }
      og::Event ev = og::Event::noteOn(n, kVelocity);
      ev.keyTime = keyTime(keyMs);
      ev.data = og::kNoteFromKeys;  // v0.98.4: locked here; the chord mode in the engine
      ev.transpose = static_cast<int8_t>(transpose());
      if (engine_) engine_->postKeyEvent(ev);
      keyNote_[i] = static_cast<int8_t>(n);
      r.note = n;
      took = true;
    } else if (pitchIndex(k) >= 0) {
      pitchKey(k, true);
      took_[i] = took = true;
    } else if (k == Key::Z || k == Key::X || k == Key::Space) {
      // v0.99.23: PLAY and edit screens' KEYS mode both route bend (Z / X) and
      // sustain (Space) directly on the key thread for zero-latency feel.
      og::Event ev;
      ev.type = k == Key::Space ? og::EventType::Sustain : og::EventType::PitchBend;
      ev.value = k == Key::Z ? -1.0f : 1.0f;
      if (engine_) engine_->postKeyEvent(ev);
      took_[i] = took = true;
    }
  }
  r.routed = took;
  if (!took) barrier_ = r.seq;  // what the next key means may change: wait for the app
  return r;
}

}  // namespace og::ui
