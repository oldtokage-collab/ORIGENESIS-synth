#include "key_thread.h"

#include <cstdio>
#include <cstring>

#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include "system.h"

namespace og::zero {

bool KeyThread::start(EvdevKeys& keys, ui::KeyRouter& router, double t0, bool log, ScreenSleep* sleep) {
  stop();
  if (keys.fd() < 0) return false;
  keys_ = &keys;
  router_ = &router;
  sleep_ = sleep;
  t0_ = t0;
  log_ = log;
  wake_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
  stopFd_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
  if (wake_ < 0 || stopFd_ < 0) {
    stop();
    return false;
  }
  thread_ = std::thread([this] { run(); });
  return true;
}

void KeyThread::stop() {
  if (thread_.joinable()) {
    const uint64_t one = 1;
    (void)!::write(stopFd_, &one, sizeof one);
    thread_.join();
  }
  if (wake_ >= 0) ::close(wake_);
  if (stopFd_ >= 0) ::close(stopFd_);
  wake_ = stopFd_ = -1;
}

bool KeyThread::pop(KeyMsg& out) {
  if (!queue_.pop(out)) {
    uint64_t n;
    (void)!::read(wake_, &n, sizeof n);  // empty: let poll() sleep again
    return queue_.pop(out);              // one pushed in between
  }
  return true;
}

void KeyThread::run() {
  sched_param sp{};
  sp.sched_priority = 10;
  sched_ = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) == 0 ? "SCHED_FIFO 10" : "normal priority";
  pollfd pfd[2] = {{keys_->fd(), POLLIN, 0}, {stopFd_, POLLIN, 0}};
  for (;;) {
    if (::poll(pfd, 2, -1) < 0) continue;  // a signal
    if (pfd[1].revents) break;
    if (!(pfd[0].revents & POLLIN)) {
      if (pfd[0].revents & (POLLERR | POLLHUP)) break;  // the keyboard went away
      continue;
    }
    bool any = false;
    keys_->read(
        [&](ui::Key k, bool down, double seconds) {
          if (sleep_ && sleep_->filter(k, down)) {  // v0.98.3: the key that wakes the screen
            any = true;
            return;
          }
          KeyMsg m;
          m.key = k;
          m.down = down;
          m.eventSec = seconds;
          m.routed = router_->route(k, down, (seconds - t0_) * 1000.0);
          m.readSec = monotonicSeconds();
          if (!queue_.push(m)) std::fprintf(stderr, "og_zero: key queue full, a key lost\n");
          any = true;
        },
        log_);
    if (any) {
      const uint64_t one = 1;
      (void)!::write(wake_, &one, sizeof one);
    }
  }
}

}  // namespace og::zero
