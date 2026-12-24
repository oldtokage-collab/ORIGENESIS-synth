#include "midi_input.h"

#include <algorithm>

namespace og::platform {

void MidiInput::push(const MidiInputEvent& e) {
  if (!queue_.push(e)) dropped_.fetch_add(1, std::memory_order_relaxed);  // the sound went on already
  // The UI is woken for what only it does (a program change, a CC while
  // SET learns, a port come or gone); what the router played waits for
  // the next frame (a knob turned fast, or a clock, would otherwise draw
  // the screen for every message: v0.98.6, about 90 frames a second).
  if (wake_ && !(e.type == MidiInputEvent::Type::Message && e.routed)) wake_();
}

int MidiInput::addSource(const std::string& device, const std::string& port) {
  int id = -1;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (int i = 0; i < kMaxSources; ++i)
      if (!sources_[static_cast<size_t>(i)].used) {
        id = i;
        break;
      }
    if (id < 0) return -1;
    Source& s = sources_[static_cast<size_t>(id)];
    s.used = true;
    s.gone = false;
    s.order = ++order_;
    s.device = device;
    s.port = port;
    on_[static_cast<size_t>(id)].store(listens(port), std::memory_order_relaxed);
    clock_[static_cast<size_t>(id)].store(clockFrom(port), std::memory_order_relaxed);
  }
  router_.reset(id);
  MidiInputEvent e;
  e.type = MidiInputEvent::Type::Added;
  e.source = id;
  push(e);
  return id;
}

void MidiInput::removeSource(int source) {
  if (source < 0 || source >= kMaxSources) return;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    Source& s = sources_[static_cast<size_t>(source)];
    if (!s.used || s.gone) return;
    s.gone = true;
  }
  releaseDue_[static_cast<size_t>(source)].store(false, std::memory_order_relaxed);
  clock_[static_cast<size_t>(source)].store(false, std::memory_order_relaxed);
  router_.release(source);  // nothing keeps sounding
  on_[static_cast<size_t>(source)].store(false, std::memory_order_relaxed);
  MidiInputEvent e;
  e.type = MidiInputEvent::Type::Removed;
  e.source = source;
  push(e);  // the UI reads the names before the slot goes
}

void MidiInput::message(int source, uint8_t status, uint8_t data1, uint8_t data2, double ms) {
  if (source < 0 || source >= kMaxSources) return;
  // v0.98.6.1: the clock, START / CONTINUE / STOP only from SET's CLOCK IN
  // (some keyboards send a clock all the time); the rest from IN PORT.
  const bool clock = status == 0xF8 || status == 0xFA || status == 0xFB || status == 0xFC;
  if (clock ? !clock_[static_cast<size_t>(source)].load(std::memory_order_relaxed)
            : !on_[static_cast<size_t>(source)].load(std::memory_order_relaxed))
    return;
  MidiInputEvent e;
  e.status = status;
  e.data1 = data1;
  e.data2 = data2;
  e.source = source;
  e.ms = ms;
  if (!router_.route(source, status, data1, data2, ms, e.routed)) return;
  push(e);
}

void MidiInput::service() {
  for (int i = 0; i < kMaxSources; ++i)
    if (releaseDue_[static_cast<size_t>(i)].exchange(false, std::memory_order_acq_rel)) router_.release(i);
}

void MidiInput::forget(int source) {
  if (source < 0 || source >= kMaxSources) return;
  std::lock_guard<std::mutex> lock(mutex_);
  Source& s = sources_[static_cast<size_t>(source)];
  if (s.gone) s = Source{};
}

void MidiInput::setWanted(const std::string& port) {
  std::lock_guard<std::mutex> lock(mutex_);
  wanted_ = port;
  for (int i = 0; i < kMaxSources; ++i) {
    const Source& s = sources_[static_cast<size_t>(i)];
    const bool on = s.used && !s.gone && listens(s.port);
    if (!on && on_[static_cast<size_t>(i)].load(std::memory_order_relaxed)) releaseDue_[static_cast<size_t>(i)].store(true, std::memory_order_release);
    on_[static_cast<size_t>(i)].store(on, std::memory_order_relaxed);
  }
}

void MidiInput::setClockSource(bool on, const std::string& port) {
  std::lock_guard<std::mutex> lock(mutex_);
  clockOn_ = on;
  clockPort_ = port;
  for (int i = 0; i < kMaxSources; ++i) {
    const Source& s = sources_[static_cast<size_t>(i)];
    clock_[static_cast<size_t>(i)].store(s.used && !s.gone && clockFrom(s.port), std::memory_order_relaxed);
  }
}

void MidiInput::setOut(bool on, const std::string& port, int channel, int program) {
  std::lock_guard<std::mutex> lock(mutex_);
  outCfg_.on = on;
  outCfg_.port = port;
  outCfg_.channel = channel < 1 ? 1 : channel > 16 ? 16 : channel;
  outCfg_.program = program < 0 ? 0 : program > 128 ? 128 : program;
  outOn_.store(on, std::memory_order_relaxed);
  outDirty_.store(true, std::memory_order_release);
}

std::vector<std::string> MidiInput::outPorts() const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<const Dest*> list;
  for (const Dest& d : dests_)
    if (d.used) list.push_back(&d);
  std::sort(list.begin(), list.end(), [](const Dest* a, const Dest* b) { return a->order < b->order; });
  std::vector<std::string> out;
  for (const Dest* d : list) out.push_back(d->port);
  return out;
}

int MidiInput::addDestination(const std::string& device, const std::string& port, MidiTransport* t, int handle) {
  int id = -1;
  bool sending = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (int i = 0; i < kMaxSources && id < 0; ++i)
      if (!dests_[static_cast<size_t>(i)].used) id = i;
    if (id < 0) return -1;
    Dest& d = dests_[static_cast<size_t>(id)];
    d = Dest{};
    d.used = true;
    d.order = ++order_;
    d.device = device;
    d.port = port;
    d.transport = t;
    d.handle = handle;
    sending = outNow_.on && (outNow_.port.empty() || outNow_.port == port);
    d.sending = sending;
  }
  if (sending && outNow_.program > 0) {  // a port that comes gets the GM program
    const uint8_t pc[2] = {static_cast<uint8_t>(0xC0 | (outNow_.channel - 1)), static_cast<uint8_t>(outNow_.program - 1)};
    sendTo(id, pc, 2);
  }
  MidiInputEvent e;
  e.type = MidiInputEvent::Type::Outputs;
  push(e);
  return id;
}

void MidiInput::removeDestination(int dest) {
  if (dest < 0 || dest >= kMaxSources) return;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    dests_[static_cast<size_t>(dest)] = Dest{};
  }
  MidiInputEvent e;
  e.type = MidiInputEvent::Type::Outputs;
  push(e);
}

void MidiInput::sendTo(int dest, const uint8_t* bytes, int n) {
  const Dest& d = dests_[static_cast<size_t>(dest)];  // the input thread changes the transports' entries
  if (d.used && d.transport) d.transport->send(d.handle, bytes, n);
}

void MidiInput::sendOut(const uint8_t* bytes, int n) {
  for (int i = 0; i < kMaxSources; ++i)
    if (dests_[static_cast<size_t>(i)].used && dests_[static_cast<size_t>(i)].sending) sendTo(i, bytes, n);
}

void MidiInput::notesOff() {
  const uint8_t ch = static_cast<uint8_t>(outNow_.channel - 1);
  for (int n = 0; n < 128; ++n) {
    if (!((outHeld_[static_cast<size_t>(n >> 6)] >> (n & 63)) & 1u)) continue;
    const uint8_t off[3] = {static_cast<uint8_t>(0x80 | ch), static_cast<uint8_t>(n), 0};
    sendOut(off, 3);
  }
  outHeld_.fill(0);
}

void MidiInput::endOut() {
  if (!outNow_.on) return;
  notesOff();
  const uint8_t off[3] = {static_cast<uint8_t>(0xB0 | (outNow_.channel - 1)), 123, 0};
  sendOut(off, 3);
}

void MidiInput::pumpOut() {
  if (outDirty_.exchange(false, std::memory_order_acq_rel)) {
    notesOff();  // with the old port and channel
    std::lock_guard<std::mutex> lock(mutex_);
    const int oldProgram = outNow_.program;
    const bool changed = outNow_.on != outCfg_.on || outNow_.port != outCfg_.port || outNow_.channel != outCfg_.channel;
    outNow_ = outCfg_;
    for (Dest& d : dests_) d.sending = d.used && sendsTo(d.port);
    if (outNow_.on && outNow_.program > 0 && (changed || outNow_.program != oldProgram)) {
      const uint8_t pc[2] = {static_cast<uint8_t>(0xC0 | (outNow_.channel - 1)), static_cast<uint8_t>(outNow_.program - 1)};
      for (int i = 0; i < kMaxSources; ++i)
        if (dests_[static_cast<size_t>(i)].sending) sendTo(i, pc, 2);
    }
  }
  if (!pull_) return;
  og::Event e;
  while (pull_(e)) {
    if (!outNow_.on) continue;  // switched off: what was queued goes
    const uint8_t ch = static_cast<uint8_t>(outNow_.channel - 1);
    uint8_t b[3];
    int n = 1;
    switch (e.type) {
      case og::EventType::NoteOn: {
        const int v = static_cast<int>(e.value * 127.0f + 0.5f);
        b[0] = static_cast<uint8_t>(0x90 | ch);
        b[1] = e.note & 0x7F;
        b[2] = static_cast<uint8_t>(v < 1 ? 1 : v > 127 ? 127 : v);
        n = 3;
        outHeld_[static_cast<size_t>(b[1] >> 6)] |= uint64_t{1} << (b[1] & 63);
        break;
      }
      case og::EventType::NoteOff:
        b[0] = static_cast<uint8_t>(0x80 | ch);
        b[1] = e.note & 0x7F;
        b[2] = 0;
        n = 3;
        outHeld_[static_cast<size_t>(b[1] >> 6)] &= ~(uint64_t{1} << (b[1] & 63));
        break;
      case og::EventType::MidiClock: b[0] = 0xF8; break;
      case og::EventType::MidiStart: b[0] = 0xFA; break;
      case og::EventType::MidiStop: b[0] = 0xFC; break;
      default: continue;
    }
    sendOut(b, n);
  }
}

std::vector<std::string> MidiInput::ports() const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<const Source*> list;
  for (const Source& s : sources_)
    if (s.used && !s.gone) list.push_back(&s);
  std::sort(list.begin(), list.end(), [](const Source* a, const Source* b) { return a->order < b->order; });
  std::vector<std::string> out;
  for (const Source* s : list) out.push_back(s->port);
  return out;
}

std::string MidiInput::portName(int source) const {
  std::lock_guard<std::mutex> lock(mutex_);
  return source >= 0 && source < kMaxSources ? sources_[static_cast<size_t>(source)].port : std::string();
}

std::string MidiInput::deviceName(int source) const {
  std::lock_guard<std::mutex> lock(mutex_);
  return source >= 0 && source < kMaxSources ? sources_[static_cast<size_t>(source)].device : std::string();
}

int MidiInput::devicePorts(const std::string& device) const {
  std::lock_guard<std::mutex> lock(mutex_);
  int n = 0;
  for (const Source& s : sources_)
    if (s.used && !s.gone && s.device == device) ++n;
  return n;
}

}  // namespace og::platform

// --- BLE-MIDI's state (v0.98.6.3) ---

namespace og::platform {

BleStatus MidiInput::bleStatus() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return bleStatus_;
}

void MidiInput::setBleStatus(const BleStatus& s) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    bleStatus_ = s;
  }
  bleVersion_.fetch_add(1, std::memory_order_release);
  if (wake_) wake_();
}

}  // namespace og::platform
