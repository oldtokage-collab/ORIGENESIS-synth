#include "midi_thread.h"

#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <cstdio>
#include <ctime>

namespace og::zero {

namespace {
double monoMs() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<double>(ts.tv_sec) * 1000.0 + static_cast<double>(ts.tv_nsec) * 1e-6;
}
}  // namespace

bool MidiThread::start(og::platform::MidiInput& in, std::vector<std::unique_ptr<og::platform::MidiTransport>> transports, double t0) {
  stop();
  in_ = &in;
  t0Ms_ = t0 * 1000.0;
  transports_ = std::move(transports);
  wake_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
  stopFd_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
  openedFd_ = eventfd(0, EFD_CLOEXEC);
  if (wake_ < 0 || stopFd_ < 0 || openedFd_ < 0) {
    stop();
    return false;
  }
  const int wake = wake_;
  in.setWake([wake] {
    const uint64_t one = 1;
    (void)!::write(wake, &one, sizeof one);
  });
  thread_ = std::thread([this] { run(); });
  uint64_t n;
  (void)!::read(openedFd_, &n, sizeof n);  // the transports are open (report_ is written)
  return true;
}

void MidiThread::stop() {
  if (thread_.joinable()) {
    const uint64_t one = 1;
    (void)!::write(stopFd_, &one, sizeof one);
    thread_.join();
  }
  if (in_) in_->setWake(nullptr);
  for (int* fd : {&wake_, &stopFd_, &openedFd_})
    if (*fd >= 0) {
      ::close(*fd);
      *fd = -1;
    }
  transports_.clear();
}

void MidiThread::clearWake() {
  uint64_t n;
  (void)!::read(wake_, &n, sizeof n);
}

std::string MidiThread::report() const { return report_; }

void MidiThread::run() {
  sched_param sp{};
  sp.sched_priority = 10;
  const bool fifo = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) == 0;
  // v0.98.6.1: a transport SET switches (the Grove DIN) is opened and closed
  // as it is wanted; the report says how each one started.
  std::vector<bool> open(transports_.size(), false);
  auto reconcile = [&](bool first) {
    for (size_t i = 0; i < transports_.size(); ++i) {
      og::platform::MidiTransport& t = *transports_[i];
      const bool want = t.wanted(*in_);
      if (want && !open[i]) {
        std::string why;
        open[i] = t.open(*in_, why);
        if (first) report_ += std::string(report_.empty() ? "" : ", ") + t.kind() + (open[i] ? std::string() : " off (" + why + ")");
        else std::printf("og_zero: MIDI %s %s\n", t.kind(), open[i] ? "opened" : ("not opened: " + why).c_str());
      } else if (!want && open[i]) {
        t.close(*in_);
        open[i] = false;
        if (!first) std::printf("og_zero: MIDI %s closed\n", t.kind());
      } else if (first && !want) {
        report_ += std::string(report_.empty() ? "" : ", ") + t.kind() + " off (SET)";
      }
    }
    if (!first) std::fflush(stdout);
  };
  reconcile(true);
  report_ += fifo ? "; SCHED_FIFO 10" : "; normal priority";
  {
    const uint64_t one = 1;
    (void)!::write(openedFd_, &one, sizeof one);
  }
  std::vector<pollfd> pfd;
  std::vector<og::platform::MidiTransport*> polledBy;  // the transport of each pfd entry
  double reconciledMs = 0.0;
  for (;;) {
    pfd.clear();
    polledBy.clear();
    bool polled = false;  // a transport without a descriptor: read every 20 ms
    for (size_t i = 0; i < transports_.size(); ++i) {
      if (!open[i]) continue;
      if (transports_[i]->fd() >= 0) {
        pfd.push_back(pollfd{transports_[i]->fd(), POLLIN, 0});
        polledBy.push_back(transports_[i].get());
      } else {
        polled = true;
      }
    }
    pfd.push_back(pollfd{stopFd_, POLLIN, 0});
    // While MIDI goes out, 1 ms (what the engine queued is sent within about
    // a millisecond); else 100 ms at most (service(), SET's switches).
    const int wait = in_->outActive() ? 1 : polled ? 20 : 100;
    if (::poll(pfd.data(), static_cast<nfds_t>(pfd.size()), wait) < 0) continue;  // a signal
    if (pfd.back().revents) break;
    const double now = monoMs() - t0Ms_;
    for (size_t k = 0; k + 1 < pfd.size(); ++k)
      if (pfd[k].revents) polledBy[k]->read(*in_, now);
    for (size_t i = 0; i < transports_.size(); ++i)
      if (open[i] && transports_[i]->fd() < 0) transports_[i]->read(*in_, now);
    in_->service();
    in_->pumpOut();
    for (size_t i = 0; i < transports_.size(); ++i)  // v0.98.6.3: BLE-MIDI sends what it packed
      if (open[i]) transports_[i]->service(*in_, now);
    if (now - reconciledMs >= 100.0) {
      reconciledMs = now;
      reconcile(false);
    }
  }
  in_->pumpOut();
  in_->endOut();  // v0.98.6.1: nothing keeps sounding on what we sent to
  const double end = monoMs() - t0Ms_;
  for (size_t i = 0; i < transports_.size(); ++i)
    if (open[i]) {
      transports_[i]->service(*in_, end);  // v0.98.6.3: the offs packed by BLE-MIDI go out
      transports_[i]->close(*in_);
    }
}

}  // namespace og::zero
