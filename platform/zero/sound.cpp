#include "sound.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include <alsa/asoundlib.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "sound_levels.h"

namespace og::zero {

bool Mixer::open(const std::string& card, std::string* error) {
  close();
  const int rc = snd_ctl_open(&ctl_, card.c_str(), 0);
  if (rc < 0) {
    ctl_ = nullptr;
    if (error) *error = "the mixer of " + card + " did not open: " + snd_strerror(rc);
    return false;
  }
  return true;
}

void Mixer::close() {
  if (!ctl_) return;
  // Last changed first, so a control changed twice ends at its first value.
  for (auto it = saved_.rbegin(); it != saved_.rend(); ++it) write(it->name.c_str(), it->values.data(), static_cast<int>(it->values.size()), false);
  saved_.clear();
  snd_ctl_close(ctl_);
  ctl_ = nullptr;
}

namespace {

// The control's info and current value. False: no such control.
bool readControl(snd_ctl_t* ctl, const char* name, snd_ctl_elem_info_t* info, snd_ctl_elem_value_t* value) {
  snd_ctl_elem_id_t* id;
  snd_ctl_elem_id_alloca(&id);
  snd_ctl_elem_id_set_interface(id, SND_CTL_ELEM_IFACE_MIXER);
  snd_ctl_elem_id_set_name(id, name);
  snd_ctl_elem_info_set_id(info, id);
  if (snd_ctl_elem_info(ctl, info) < 0) return false;
  snd_ctl_elem_value_set_id(value, id);
  return snd_ctl_elem_read(ctl, value) >= 0;
}

long valueAt(snd_ctl_elem_info_t* info, snd_ctl_elem_value_t* value, unsigned i) {
  switch (snd_ctl_elem_info_get_type(info)) {
    case SND_CTL_ELEM_TYPE_BOOLEAN: return snd_ctl_elem_value_get_boolean(value, i);
    case SND_CTL_ELEM_TYPE_INTEGER: return snd_ctl_elem_value_get_integer(value, i);
    case SND_CTL_ELEM_TYPE_ENUMERATED: return static_cast<long>(snd_ctl_elem_value_get_enumerated(value, i));
    default: return 0;
  }
}

void setValueAt(snd_ctl_elem_info_t* info, snd_ctl_elem_value_t* value, unsigned i, long v) {
  switch (snd_ctl_elem_info_get_type(info)) {
    case SND_CTL_ELEM_TYPE_BOOLEAN: snd_ctl_elem_value_set_boolean(value, i, v != 0); break;
    case SND_CTL_ELEM_TYPE_INTEGER: snd_ctl_elem_value_set_integer(value, i, v); break;
    case SND_CTL_ELEM_TYPE_ENUMERATED: snd_ctl_elem_value_set_enumerated(value, i, static_cast<unsigned>(v)); break;
    default: break;
  }
}

}  // namespace

bool Mixer::write(const char* name, const long* values, int count, bool remember) {
  if (!ctl_) return false;
  snd_ctl_elem_info_t* info;
  snd_ctl_elem_info_alloca(&info);
  snd_ctl_elem_value_t* value;
  snd_ctl_elem_value_alloca(&value);
  if (!readControl(ctl_, name, info, value)) return false;
  const unsigned n = snd_ctl_elem_info_get_count(info);
  if (remember) {
    bool known = false;
    for (const Saved& s : saved_) known = known || s.name == name;
    if (!known) {
      Saved s;
      s.name = name;
      for (unsigned i = 0; i < n; ++i) s.values.push_back(valueAt(info, value, i));
      saved_.push_back(s);
    }
  }
  bool changed = false;
  for (unsigned i = 0; i < n; ++i) {
    const long v = values[count > 0 ? std::min<int>(static_cast<int>(i), count - 1) : 0];
    if (valueAt(info, value, i) != v) changed = true;
    setValueAt(info, value, i, v);
  }
  return !changed || snd_ctl_elem_write(ctl_, value) >= 0;
}

bool Mixer::set(const char* name, long value) { return write(name, &value, 1, true); }

void Mixer::forget(const char* name) {
  for (size_t i = 0; i < saved_.size(); ++i)
    if (saved_[i].name == name) {
      saved_.erase(saved_.begin() + static_cast<long>(i));
      return;
    }
}

bool Mixer::get(const char* name, long& out) {
  if (!ctl_) return false;
  snd_ctl_elem_info_t* info;
  snd_ctl_elem_info_alloca(&info);
  snd_ctl_elem_value_t* value;
  snd_ctl_elem_value_alloca(&value);
  if (!readControl(ctl_, name, info, value)) return false;
  out = valueAt(info, value, 0);
  return true;
}

bool Mixer::setItem(const char* name, const char* item) {
  if (!ctl_) return false;
  snd_ctl_elem_info_t* info;
  snd_ctl_elem_info_alloca(&info);
  snd_ctl_elem_value_t* value;
  snd_ctl_elem_value_alloca(&value);
  if (!readControl(ctl_, name, info, value) || snd_ctl_elem_info_get_type(info) != SND_CTL_ELEM_TYPE_ENUMERATED) return false;
  const unsigned items = snd_ctl_elem_info_get_items(info);
  for (unsigned i = 0; i < items; ++i) {
    snd_ctl_elem_info_set_item(info, i);
    if (snd_ctl_elem_info(ctl_, info) < 0) continue;
    if (std::strcmp(snd_ctl_elem_info_get_item_name(info), item) == 0) return set(name, static_cast<long>(i));
  }
  return false;
}

HeadphoneJack::~HeadphoneJack() {
  if (fd_ >= 0) ::close(fd_);
}

bool HeadphoneJack::open(const char* name) {
  for (int i = 0; i < 32 && fd_ < 0; ++i) {
    char path[40], got[128] = "";
    std::snprintf(path, sizeof path, "/dev/input/event%d", i);
    const int fd = ::open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) continue;
    if (ioctl(fd, EVIOCGNAME(sizeof got - 1), got) >= 0 && std::strcmp(got, name) == 0)
      fd_ = fd;
    else
      ::close(fd);
  }
  if (fd_ < 0) return false;
  unsigned long sw[(SW_MAX / (8 * sizeof(unsigned long))) + 1] = {0};
  debounce_.start(ioctl(fd_, EVIOCGSW(sizeof sw), sw) >= 0 && ((sw[0] >> SW_HEADPHONE_INSERT) & 1ul));
  return true;
}

bool HeadphoneJack::poll(double ms) {
  if (fd_ < 0) return false;
  input_event ev[16];
  for (;;) {
    const ssize_t n = ::read(fd_, ev, sizeof ev);
    if (n < static_cast<ssize_t>(sizeof(input_event))) break;
    for (size_t i = 0; i < static_cast<size_t>(n) / sizeof(input_event); ++i)
      if (ev[i].type == EV_SW && ev[i].code == SW_HEADPHONE_INSERT) debounce_.raw(ev[i].value != 0, ms);
  }
  return debounce_.settle(ms);
}

void applyOutput(Mixer& mixer, bool headphones, int volumeDb, bool muted) {
  const long raw = dacRawFromDb(volumeDb, muted);
  mixer.set("DACL Playback Volume", raw);
  mixer.set("DACR Playback Volume", raw);
  mixer.set("Speaker Switch", headphones ? 0 : 1);
}

void applyMicInput(Mixer& mixer, bool headset, int gainDb) {
  if (headset) {
    // The device tree's choice with headphones in: the socket's line.
    mixer.setItem("PGAL Select", "Line 2P");
    mixer.setItem("PGAR Select", "Line 2N");
  } else {
    // The built-in microphone across its two wires (the device tree takes
    // one wire a channel, Line 1P / 1N: 3 dB less on the left, same noise).
    mixer.setItem("PGAL Select", "DifferentialL");
    mixer.setItem("PGAR Select", "DifferentialR");
  }
  const long raw = micPgaRaw(gainDb);
  mixer.set("ADCL PGA Volume", raw);
  mixer.set("ADCR PGA Volume", raw);
}

}  // namespace og::zero
