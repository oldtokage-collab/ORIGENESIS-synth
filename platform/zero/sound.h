// The device's sound card apart from the samples (v0.98.1): the codec's mixer
// controls og_zero sets while it runs (and puts back), and the headphone
// socket.
//
// What the kernel does by itself (M5's machine driver, from the device tree):
// with headphones in, the speaker is switched off and the microphone input
// goes to the socket's line; without, the speaker is on and the input is the
// built-in microphone. The speaker hangs on the left output alone.
//
// What og_zero does: the DAC volume (speaker / headphones, mute), the speaker
// switch following the socket (the sound server may have left it off), and
// the microphone (v0.98.1.2): the built-in one read differentially (its two
// wires: 3 dB above one of them, the same noise), or the headset's (the
// socket's line, as the kernel chooses) while headphones are in, unless SET
// says BUILT-IN; and the microphone gain. The socket tells headphones only,
// not whether they carry a microphone. The microphone is on the left capture
// channel either way (the right one hears next to nothing).
#pragma once

#include <string>
#include <vector>

#include "jack_debounce.h"

struct _snd_ctl;

namespace og::zero {

inline constexpr const char* kAlsaCard = "hw:CARD=ES8389Audio";

// ALSA controls by name. Every control it writes is read first, and close()
// writes those first values back.
class Mixer {
 public:
  Mixer() = default;
  ~Mixer() { close(); }
  Mixer(const Mixer&) = delete;
  Mixer& operator=(const Mixer&) = delete;

  bool open(const std::string& card, std::string* error);
  void close();
  bool isOpen() const { return ctl_ != nullptr; }
  // Every channel of the control to `value` (an integer, a switch, or an
  // enumerated control's item number). False: no such control.
  bool set(const char* name, long value);
  // An enumerated control to the item of that name.
  bool setItem(const char* name, const char* item);
  bool get(const char* name, long& value);
  // close() leaves this control as it is now (the kernel changed it since).
  void forget(const char* name);

 private:
  struct Saved {
    std::string name;
    std::vector<long> values;
  };
  bool write(const char* name, const long* values, int count, bool remember);
  _snd_ctl* ctl_ = nullptr;
  std::vector<Saved> saved_;
};

// The headphone socket: an input device with one switch.
class HeadphoneJack {
 public:
  HeadphoneJack() = default;
  ~HeadphoneJack();
  HeadphoneJack(const HeadphoneJack&) = delete;
  HeadphoneJack& operator=(const HeadphoneJack&) = delete;
  // Finds the input device named `name`. False: none (no headphones, ever).
  bool open(const char* name = "ES8389-Audio Headphones");
  int fd() const { return fd_; }
  // v0.99.9.2: the state once it has stayed JackDebounce::kSettleMs.
  bool inserted() const { return debounce_.state(); }
  // Reads what came in (at `ms`). True once the switch has stayed put for
  // kSettleMs after a change (v0.99.9.2): the mixer should then be set again
  // for inserted(), which may be what it was before (a bounce).
  bool poll(double ms);
  // The raw switch changes since the last call (for the block log).
  std::vector<og::platform::JackDebounce::RawChange> takeChanges() { return debounce_.takeLog(); }

 private:
  int fd_ = -1;
  og::platform::JackDebounce debounce_;
};

// The mixer as og_zero wants it for this output.
void applyOutput(Mixer& mixer, bool headphones, int volumeDb, bool muted);
// The microphone as the capture input: the headset's (`headset`) or the
// built-in one, and its gain in dB (0 .. 42, 3 dB steps).
void applyMicInput(Mixer& mixer, bool headset, int gainDb);

}  // namespace og::zero
