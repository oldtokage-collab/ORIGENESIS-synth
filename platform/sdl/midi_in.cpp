#include "midi_in.h"

#include <algorithm>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

namespace og::sim {

struct WinmmMidi::Port {
  WinmmMidi* owner = nullptr;
  void* handle = nullptr;
  std::string name;
  int source = -1;
};

#ifdef _WIN32
namespace {

void CALLBACK onMidi(HMIDIIN, UINT msg, DWORD_PTR instance, DWORD_PTR param1, DWORD_PTR) {
  if (msg != MIM_DATA) return;  // short messages only (no SysEx)
  auto* p = reinterpret_cast<WinmmMidi::Port*>(instance);
  p->owner->push(p->source, static_cast<uint8_t>(param1 & 0xFF), static_cast<uint8_t>((param1 >> 8) & 0xFF),
                 static_cast<uint8_t>((param1 >> 16) & 0xFF));
}

std::string outPortName(UINT i) {
  MIDIOUTCAPSW caps{};
  if (midiOutGetDevCapsW(i, &caps, sizeof caps) != MMSYSERR_NOERROR) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, caps.szPname, -1, nullptr, 0, nullptr, nullptr);
  std::string s(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
  if (n > 1) WideCharToMultiByte(CP_UTF8, 0, caps.szPname, -1, s.data(), n, nullptr, nullptr);
  return s;
}

std::string portName(UINT i) {
  MIDIINCAPSW caps{};
  if (midiInGetDevCapsW(i, &caps, sizeof caps) != MMSYSERR_NOERROR) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, caps.szPname, -1, nullptr, 0, nullptr, nullptr);
  std::string s(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
  if (n > 1) WideCharToMultiByte(CP_UTF8, 0, caps.szPname, -1, s.data(), n, nullptr, nullptr);
  return s;
}

}  // namespace
#endif

WinmmMidi::~WinmmMidi() {
  for (Port* p : open_) {
#ifdef _WIN32
    HMIDIIN h = static_cast<HMIDIIN>(p->handle);
    midiInStop(h);
    midiInReset(h);
    midiInClose(h);
#endif
    delete p;
  }
}

std::vector<std::string> WinmmMidi::ports() {
  std::vector<std::string> out;
#ifdef _WIN32
  const UINT n = midiInGetNumDevs();
  for (UINT i = 0; i < n; ++i) out.push_back(portName(i));
#endif
  return out;
}

bool WinmmMidi::open(og::platform::MidiInput& in, std::string& why) {
#ifdef _WIN32
  (void)why;
  scan(in);
  scannedMs_ = -1e9;
  return true;
#else
  (void)in;
  why = "no MIDI input on this system";
  return false;
#endif
}

void WinmmMidi::scan(og::platform::MidiInput& in) {
#ifdef _WIN32
  const UINT n = midiInGetNumDevs();
  std::vector<std::string> now;
  for (UINT i = 0; i < n; ++i) now.push_back(portName(i));
  // Gone: closed (their notes let go).
  for (size_t k = 0; k < open_.size();) {
    if (std::find(now.begin(), now.end(), open_[k]->name) == now.end()) {
      closePort(open_[k], in);
      open_.erase(open_.begin() + static_cast<std::ptrdiff_t>(k));
    } else {
      ++k;
    }
  }
  // New: opened (two ports of the same name: the first only).
  for (UINT i = 0; i < n; ++i) {
    const std::string& name = now[i];
    if (name.empty() || std::any_of(open_.begin(), open_.end(), [&](const Port* p) { return p->name == name; })) continue;
    auto* p = new Port;
    p->owner = this;
    p->name = name;
    p->source = in.addSource(name, name);
    HMIDIIN h = nullptr;
    if (p->source < 0 ||
        midiInOpen(&h, i, reinterpret_cast<DWORD_PTR>(&onMidi), reinterpret_cast<DWORD_PTR>(p), CALLBACK_FUNCTION) != MMSYSERR_NOERROR) {
      if (p->source >= 0) in.removeSource(p->source);
      delete p;
      continue;
    }
    if (midiInStart(h) != MMSYSERR_NOERROR) {
      midiInClose(h);
      in.removeSource(p->source);
      delete p;
      continue;
    }
    p->handle = h;
    open_.push_back(p);
  }
  // v0.98.6.1: the output ports, the same way.
  const UINT no = midiOutGetNumDevs();
  std::vector<std::string> outsNow;
  for (UINT i = 0; i < no; ++i) outsNow.push_back(outPortName(i));
  for (size_t k = 0; k < outs_.size();) {
    if (std::find(outsNow.begin(), outsNow.end(), outs_[k].name) == outsNow.end()) {
      in.removeDestination(outs_[k].dest);
      midiOutClose(static_cast<HMIDIOUT>(outs_[k].handle));
      outs_.erase(outs_.begin() + static_cast<std::ptrdiff_t>(k));
    } else {
      ++k;
    }
  }
  for (UINT i = 0; i < no; ++i) {
    const std::string& name = outsNow[i];
    if (name.empty() || std::any_of(outs_.begin(), outs_.end(), [&](const OutPort& o) { return o.name == name; })) continue;
    HMIDIOUT h = nullptr;
    if (midiOutOpen(&h, i, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) continue;
    const int id = nextOutId_++;
    outs_.push_back(OutPort{name, h, -1, id});
    outs_.back().dest = in.addDestination(name, name, this, id);
  }
#else
  (void)in;
#endif
}

void WinmmMidi::closePort(Port* p, og::platform::MidiInput& in) {
#ifdef _WIN32
  HMIDIIN h = static_cast<HMIDIIN>(p->handle);
  midiInStop(h);
  midiInReset(h);
  midiInClose(h);  // no callback after this
#endif
  {  // what it sent before closing still counts (its note offs)
    std::lock_guard<std::mutex> lock(mutex_);
    for (const Msg& m : queue_)
      if (m.source == p->source) in.message(m.source, m.status, m.data1, m.data2, -1.0);
    queue_.erase(std::remove_if(queue_.begin(), queue_.end(), [&](const Msg& m) { return m.source == p->source; }), queue_.end());
  }
  in.removeSource(p->source);
  delete p;
}

void WinmmMidi::close(og::platform::MidiInput& in) {
  for (Port* p : open_) closePort(p, in);
  open_.clear();
#ifdef _WIN32
  for (OutPort& o : outs_) {
    in.removeDestination(o.dest);
    midiOutClose(static_cast<HMIDIOUT>(o.handle));
  }
#endif
  outs_.clear();
}

void WinmmMidi::send(int handle, const uint8_t* b, int n) {
#ifdef _WIN32
  if (n < 1) return;
  DWORD msg = b[0];
  if (n > 1) msg |= static_cast<DWORD>(b[1]) << 8;
  if (n > 2) msg |= static_cast<DWORD>(b[2]) << 16;
  for (const OutPort& o : outs_)
    if (o.id == handle) midiOutShortMsg(static_cast<HMIDIOUT>(o.handle), msg);
#else
  (void)handle;
  (void)b;
  (void)n;
#endif
}

void WinmmMidi::push(int source, uint8_t status, uint8_t data1, uint8_t data2) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (queue_.size() < 4096) queue_.push_back(Msg{source, status, data1, data2});
  }
  if (wake_) wake_();
}

void WinmmMidi::read(og::platform::MidiInput& in, double nowMs) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    taken_.swap(queue_);
  }
  for (const Msg& m : taken_) in.message(m.source, m.status, m.data1, m.data2, nowMs);
  taken_.clear();
  in.service();
  in.pumpOut();  // v0.98.6.1
  if (nowMs - scannedMs_ >= 1000.0) {  // instruments plugged in or pulled out
    scannedMs_ = nowMs;
    scan(in);
  }
}

}  // namespace og::sim
