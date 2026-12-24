#include "midi_uart.h"

// termios2 (any baud rate, BOTHER): the kernel's header, without <termios.h>.
#include <asm/termbits.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstring>

namespace og::zero {

GroveDinMidi::~GroveDinMidi() {
  if (fd_ >= 0) ::close(fd_);
  if (powerWas_ >= 0) setPower(powerWas_);
}

void GroveDinMidi::setPower(int v) {
  FILE* f = std::fopen(power_.c_str(), "w");
  if (!f) return;
  std::fprintf(f, "%d\n", v);
  std::fclose(f);
}

bool GroveDinMidi::open(og::platform::MidiInput& in, std::string& why) {
  // The Grove port's 5 V (the unit's power).
  if (FILE* f = std::fopen(power_.c_str(), "r")) {
    int v = 0;
    if (std::fscanf(f, "%d", &v) == 1) powerWas_ = v;
    std::fclose(f);
  }
  if (powerWas_ < 0) {
    why = "the Grove port's 5 V can not be switched (" + power_ + ")";
    return false;
  }
  if (powerWas_ == 0) setPower(1);
  fd_ = ::open(device_.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
  if (fd_ < 0) {
    why = device_ + ": " + std::strerror(errno);
    if (powerWas_ == 0) setPower(0);
    powerWas_ = -1;
    return false;
  }
  termios2 t{};
  if (::ioctl(fd_, TCGETS2, &t) < 0) {
    why = device_ + ": not a serial port";
    ::close(fd_);
    fd_ = -1;
    if (powerWas_ == 0) setPower(0);
    powerWas_ = -1;
    return false;
  }
  // Raw, 8N1, 31250 bps (MIDI).
  t.c_iflag = 0;
  t.c_oflag = 0;
  t.c_lflag = 0;
  t.c_cflag = static_cast<tcflag_t>(BOTHER | CS8 | CREAD | CLOCAL);
  t.c_ispeed = 31250;
  t.c_ospeed = 31250;
  t.c_cc[VMIN] = 0;
  t.c_cc[VTIME] = 0;
  if (::ioctl(fd_, TCSETS2, &t) < 0) {
    why = device_ + ": 31250 bps refused";
    ::close(fd_);
    fd_ = -1;
    if (powerWas_ == 0) setPower(0);
    powerWas_ = -1;
    return false;
  }
  ::ioctl(fd_, TCFLSH, TCIOFLUSH);
  reader_.reset();
  source_ = in.addSource("DIN", "DIN (Grove)");
  dest_ = in.addDestination("DIN", "DIN (Grove)", this, 0);
  return true;
}

void GroveDinMidi::read(og::platform::MidiInput& in, double nowMs) {
  if (fd_ < 0) return;
  uint8_t buf[256];
  for (;;) {
    const ssize_t n = ::read(fd_, buf, sizeof buf);
    if (n <= 0) break;  // EAGAIN: nothing more
    for (ssize_t i = 0; i < n; ++i)
      if (reader_.feed(buf[i])) in.message(source_, reader_.status, reader_.data1, reader_.data2, nowMs);
  }
}

void GroveDinMidi::send(int, const uint8_t* bytes, int n) {
  if (fd_ < 0 || n <= 0) return;
  (void)!::write(fd_, bytes, static_cast<size_t>(n));  // 4 KB in the kernel's buffer: about a second of MIDI
}

void GroveDinMidi::close(og::platform::MidiInput& in) {
  if (fd_ >= 0) {
    ::ioctl(fd_, TCSBRK, 1);  // what is still going out (a note off) first
    ::close(fd_);
  }
  fd_ = -1;
  if (source_ >= 0) in.removeSource(source_);
  if (dest_ >= 0) in.removeDestination(dest_);
  source_ = dest_ = -1;
  if (powerWas_ >= 0) setPower(powerWas_);
  powerWas_ = -1;
}

}  // namespace og::zero
