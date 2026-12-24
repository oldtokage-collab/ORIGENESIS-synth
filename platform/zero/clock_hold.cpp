#include "clock_hold.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <time.h>
#include <unistd.h>

namespace og::zero {

namespace {

int64_t nowNs(clockid_t id = CLOCK_MONOTONIC) {
  timespec t{};
  clock_gettime(id, &t);
  return static_cast<int64_t>(t.tv_sec) * 1000000000 + t.tv_nsec;
}

// A short file of /sys, without the heap (this thread may be kept waiting at
// any point: it must never hold a lock another thread wants).
void readSys(const char* path, char* out, size_t size) {
  out[0] = 0;
  const int fd = ::open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return;
  const ssize_t n = ::read(fd, out, size - 1);
  ::close(fd);
  out[n > 0 ? n : 0] = 0;
  out[std::strcspn(out, "\r\n")] = 0;
}

void sleepNs(int64_t ns) {
  timespec t{static_cast<time_t>(ns / 1000000000), static_cast<long>(ns % 1000000000)};
  nanosleep(&t, nullptr);
}

// Rests the core until its next event: the kernel's event stream, every
// 50 us or so (without one, the next interrupt).
inline void rest() {
#if defined(__aarch64__)
  __asm__ volatile("wfe");
#endif
}

}  // namespace

bool ClockHold::start(ClockHoldMode mode, int audioCpu) {
  stop();
  if (mode == ClockHoldMode::Off) return false;
  mode_ = mode;
  const int cores = static_cast<int>(sysconf(_SC_NPROCESSORS_ONLN));
  cpu_ = -1;
  for (int c = cores - 1; c >= 0 && cpu_ < 0; --c)
    if (c != audioCpu) cpu_ = c;
  if (cores < 2 || cpu_ < 0) return false;
  heldSec_ = cpuSec_ = totalSec_ = 0.0;
  starts_ = hotStops_ = 0;
  sem_init(&wake_, 0, 0);
  running_.store(true, std::memory_order_release);
  thread_ = std::thread([this] { run(); });
  return true;
}

void ClockHold::stop() {
  if (!thread_.joinable()) return;
  running_.store(false, std::memory_order_release);
  sem_post(&wake_);
  thread_.join();
  sem_destroy(&wake_);
}

void ClockHold::block(float load, bool sounding) {
  if (!running_.load(std::memory_order_relaxed) || !enabled_.load(std::memory_order_relaxed)) return;
  if (!ClockHoldRule::counts(mode_, holding_.load(std::memory_order_relaxed), sounding, load)) return;
  lastNs_.store(nowNs(), std::memory_order_seq_cst);
  if (asleep_.load(std::memory_order_seq_cst) && asleep_.exchange(false)) sem_post(&wake_);
}

void ClockHold::run() {
  pthread_setname_np(pthread_self(), "clock_hold");
  cpu_set_t set;
  CPU_ZERO(&set);
  CPU_SET(cpu_, &set);
  const bool pinned = pthread_setaffinity_np(pthread_self(), sizeof set, &set) == 0;
  sched_param sp{};
  idlePriority_ = pthread_setschedparam(pthread_self(), SCHED_IDLE, &sp) == 0;
  if (!pinned || !idlePriority_) return;  // never at a normal priority, never on the audio core

  ClockHoldRule rule;
  rule.mode = mode_;
  constexpr int64_t kSliceNs = int64_t{kSliceUs} * 1000, kBusyNs = kSliceNs * kDutyPercent / 100;
  const int64_t begin = nowNs();
  int64_t lookAt = 0, heldNs = 0;
  while (running_.load(std::memory_order_acquire)) {
    int64_t t = nowNs();
    if (t >= lookAt) {  // the governor and the temperature, every 2 s
      lookAt = t + 2000000000;
      char gov[32], milli[16];
      readSys("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor", gov, sizeof gov);
      readSys("/sys/class/thermal/thermal_zone0/temp", milli, sizeof milli);
      const bool was = rule.hot;
      rule.device(gov, std::atoi(milli) / 1000.0);
      if (rule.hot && !was) ++hotStops_;
      hot_.store(rule.hot, std::memory_order_relaxed);
      follows_.store(rule.follows, std::memory_order_relaxed);
    }
    const double since = 1e-9 * static_cast<double>(t - lastNs_.load(std::memory_order_seq_cst));
    const bool enabled = enabled_.load(std::memory_order_seq_cst);
    if (enabled && rule.hold(since)) {
      if (!holding_.exchange(true, std::memory_order_relaxed)) ++starts_;
      const int64_t end = t + kBusyNs;
      while (nowNs() < end) rest();
      sleepNs(kSliceNs - kBusyNs);
      heldNs += nowNs() - t;
      continue;
    }
    holding_.store(false, std::memory_order_relaxed);
    if (enabled && !rule.allowed()) {  // hot, or another governor: look again later
      timespec until{};
      clock_gettime(CLOCK_REALTIME, &until);
      until.tv_sec += 2;
      sem_timedwait(&wake_, &until);
      continue;
    }
    // Silence: asleep until the audio thread wakes it. A block between the
    // look above and here is seen by the second look.
    asleep_.store(true, std::memory_order_seq_cst);
    if (enabled && rule.hold(1e-9 * static_cast<double>(nowNs() - lastNs_.load(std::memory_order_seq_cst)))) {
      asleep_.store(false, std::memory_order_seq_cst);
      continue;
    }
    sem_wait(&wake_);
    asleep_.store(false, std::memory_order_seq_cst);
  }
  holding_.store(false, std::memory_order_relaxed);
  heldSec_ = 1e-9 * static_cast<double>(heldNs);
  totalSec_ = 1e-9 * static_cast<double>(nowNs() - begin);
  cpuSec_ = 1e-9 * static_cast<double>(nowNs(CLOCK_THREAD_CPUTIME_ID));
}

const char* ClockHold::state() const {
  if (!running() || !enabled_.load(std::memory_order_relaxed)) return "off";
  if (holding()) return "holding";
  if (hot_.load(std::memory_order_relaxed)) return "too hot";
  return follows_.load(std::memory_order_relaxed) ? "resting" : "not needed (governor)";
}

std::string ClockHold::describe() const {
  char b[200];
  if (running() && !enabled_.load(std::memory_order_relaxed))
    std::snprintf(b, sizeof b, "clock hold: off (SET > AUDIO CLOCK HOLD)");
  else if (running())
    std::snprintf(b, sizeof b, "clock hold: %s, core %d, %d %% of %.0f ms at the lowest priority",
                  mode_ == ClockHoldMode::Heavy ? "while the sound is heavy" : "while there is sound", cpu_, kDutyPercent, kSliceUs / 1000.0);
  else if (mode_ == ClockHoldMode::Off)
    std::snprintf(b, sizeof b, "clock hold: off");
  else if (!idlePriority_)
    std::snprintf(b, sizeof b, "clock hold: not run (no SCHED_IDLE)");
  else
    std::snprintf(b, sizeof b, "clock hold: held %.1f of %.1f s, %d times, stopped by the heat %d times, %.1f s of CPU time counted", heldSec_, totalSec_,
                  starts_, hotStops_, cpuSec_);
  return b;
}

}  // namespace og::zero
