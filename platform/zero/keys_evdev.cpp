#include "keys_evdev.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>

#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace og::zero {

EvdevKeys::~EvdevKeys() { close(); }

bool EvdevKeys::open(const std::string& path, std::string* error) {
  close();
  fd_ = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  if (fd_ < 0) {
    if (error) *error = path + ": " + std::strerror(errno);
    return false;
  }
  // Event times on the clock the frames use.
  int clk = CLOCK_MONOTONIC;
  ::ioctl(fd_, EVIOCSCLOCKID, &clk);
  // Alone on the keyboard: nothing else (desktop, launcher, console) gets the keys.
  if (::ioctl(fd_, EVIOCGRAB, 1) != 0)
    std::fprintf(stderr, "og_zero: keyboard not grabbed (%s): other programs see the keys too\n", std::strerror(errno));
  return true;
}

void EvdevKeys::close() {
  if (fd_ < 0) return;
  ::ioctl(fd_, EVIOCGRAB, 0);
  ::close(fd_);
  fd_ = -1;
}

void EvdevKeys::read(const std::function<void(ui::Key, bool, double)>& on, bool log) {
  if (fd_ < 0) return;
  input_event ev[64];
  for (;;) {
    const ssize_t n = ::read(fd_, ev, sizeof ev);
    if (n < static_cast<ssize_t>(sizeof(input_event))) break;  // nothing waiting (EAGAIN) or gone
    const int count = static_cast<int>(n / static_cast<ssize_t>(sizeof(input_event)));
    for (int i = 0; i < count; ++i) {
      const input_event& e = ev[i];
      const double t = static_cast<double>(e.input_event_sec) + static_cast<double>(e.input_event_usec) * 1e-6;
      if (e.type == EV_MSC && e.code == MSC_SCAN) lastScan_ = e.value;
      if (log && e.type == EV_KEY)
        std::printf("key  %12.3f s  scan %3d (row %d col %d)  code %3d  %s  -> %s\n", t, lastScan_, lastScan_ >> 4,
                    lastScan_ & 15, e.code, e.value == 1 ? "down" : e.value == 0 ? "up  " : "rep ",
                    ui::keyName(keyForScan(lastScan_)));
      ScanDecoder::Result r;
      if (decoder_.feed(e.type, e.code, e.value, r)) on(r.key, r.down, t);
    }
  }
  if (log) std::fflush(stdout);
}

}  // namespace og::zero
