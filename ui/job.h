// v0.98.8.1: one piece of work on a thread of its own (a file read, a scan),
// taken by the UI thread when it is done (SMP, the "choose material" picker).
#pragma once

#include <atomic>
#include <string>
#include <thread>

namespace og::ui {

template <class T>
struct BackgroundJob {
  std::thread t;
  std::atomic<bool> done{false};
  T result{};
  std::string key;
  bool running() const { return t.joinable(); }
  // v0.98.9.3: the work has ended (its result, if any, still waits for take()).
  bool finished() const { return !t.joinable() || done.load(std::memory_order_acquire); }
  template <class F>
  void start(const std::string& k, F f) {
    if (t.joinable()) t.join();
    key = k;
    done.store(false, std::memory_order_release);
    t = std::thread([this, f] {
      result = f();
      done.store(true, std::memory_order_release);
    });
  }
  bool take(T& out) {
    if (!t.joinable() || !done.load(std::memory_order_acquire)) return false;
    t.join();
    out = std::move(result);
    result = T{};
    return true;
  }
  void wait() {
    if (t.joinable()) t.join();
  }
  ~BackgroundJob() { wait(); }
};

}  // namespace og::ui
