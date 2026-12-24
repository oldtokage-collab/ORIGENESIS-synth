#include "disk_writer.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif
#ifdef __linux__
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#endif

#include "file_util.h"

namespace og {
namespace {

std::mutex gHookMutex;
DiskSyncHook gHook;

// `why`: the errno the hook leaves when it makes the fsync fail.
bool callHook(const std::string& path, bool folder, int& why) {
  DiskSyncHook h;
  {
    std::lock_guard<std::mutex> lk(gHookMutex);
    h = gHook;
  }
  if (!h) return true;
  errno = 0;
  const bool ok = h(path, folder);
  why = errno;
  return ok;
}

// A file (or a folder) opened to be brought to the disk.
class SyncHandle {
 public:
  SyncHandle(const std::string& path, bool folder) : path_(path), folder_(folder) {
#ifdef _WIN32
    // A folder needs nothing: MoveFileExW writes through.
    int tries = 0;
    if (!folder) do {
        h_ = CreateFileW(std::filesystem::path(path).wstring().c_str(), GENERIC_WRITE,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
      } while (h_ == INVALID_HANDLE_VALUE && waitWhileHeld(tries));
#else
    fd_ = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | (folder ? O_DIRECTORY : 0));
#endif
  }
  ~SyncHandle() {
#ifdef _WIN32
    if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
#else
    if (fd_ >= 0) ::close(fd_);
#endif
  }
  SyncHandle(const SyncHandle&) = delete;
  SyncHandle& operator=(const SyncHandle&) = delete;

  bool sync(std::string* error) {
    int why = 0;
    if (!callHook(path_, folder_, why)) {
      if (!folder_) noteWriteFault(why);
      if (error) *error = "cannot write " + path_ + " to the disk";
      return false;
    }
#ifdef _WIN32
    if (folder_) return true;
    if (h_ != INVALID_HANDLE_VALUE && FlushFileBuffers(h_)) return true;
    const DWORD e = GetLastError();
    noteWriteFault(std::error_code(static_cast<int>(e), std::system_category()));
    if (error) *error = "cannot write " + path_ + " to the disk: Windows error " + std::to_string(e);
    return false;
#else
    int r = -1;
    if (fd_ >= 0) {
      do {
        r = ::fsync(fd_);
      } while (r != 0 && errno == EINTR);
      // A file system without fsync (some network and FUSE ones) says so.
      if (r != 0 && (errno == EINVAL || errno == ENOSYS || errno == ENOTSUP)) r = 0;
    }
    if (r == 0) return true;
    const int e = errno;
    if (!folder_) noteWriteFault(e);  // (the folder's failure is not the save's)
    if (error) *error = "cannot write " + path_ + " to the disk: " + std::strerror(e);
    return false;
#endif
  }

 private:
  std::string path_;
  bool folder_ = false;
#ifdef _WIN32
  HANDLE h_ = INVALID_HANDLE_VALUE;
#else
  int fd_ = -1;
#endif
};

std::string folderOf(const std::string& path) {
  const std::string p = parentPath(path);
  return p.empty() ? "." : p;
}

// As the loading worker: normal priority, a little nicer, off the audio core.
void configureDiskThread() {
#ifdef __linux__
  constexpr int kAudioCpu = 3;
  const long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
  if (ncpu > 1) {
    cpu_set_t set;
    CPU_ZERO(&set);
    for (long c = 0; c < ncpu && c < CPU_SETSIZE; ++c)
      if (c != kAudioCpu) CPU_SET(static_cast<int>(c), &set);
    pthread_setaffinity_np(pthread_self(), sizeof set, &set);
  }
  sched_param sp{};
  pthread_setschedparam(pthread_self(), SCHED_OTHER, &sp);
  (void)setpriority(PRIO_PROCESS, 0, 5);
#endif
}

class DiskThread {
 public:
  static DiskThread& get() {
    static DiskThread t;
    return t;
  }
  ~DiskThread() {
    {
      std::lock_guard<std::mutex> lk(mu_);
      stop_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();  // the queue is finished first
  }

  void run(std::function<void()> work) {
    Job j;
    j.work = std::move(work);
    push(std::move(j));
  }

  void write(const std::string& path, std::string data, bool ownerOnly) {
    {
      std::lock_guard<std::mutex> lk(mu_);
      auto& slot = writes_[path];
      const bool queued = slot.queued;
      slot.data = std::make_shared<const std::string>(std::move(data));
      slot.queued = true;
      slot.ownerOnly = ownerOnly;
      if (queued) return;  // its job takes the newer data
    }
    Job j;
    j.path = path;
    push(std::move(j));
  }

  bool pending(const std::string& path, std::string& data) {
    std::lock_guard<std::mutex> lk(mu_);
    const auto it = writes_.find(path);
    if (it == writes_.end()) return false;
    data = *it->second.data;
    return true;
  }

  void drain() {
    std::unique_lock<std::mutex> lk(mu_);
    idle_.wait(lk, [this] { return queue_.empty() && !busy_; });
  }

 private:
  struct Job {
    std::function<void()> work;
    std::string path;  // without work: write writes_[path]
  };
  struct Write {
    std::shared_ptr<const std::string> data;
    bool queued = false;  // a job for it waits in the queue
    bool ownerOnly = false;
  };

  void push(Job j) {
    {
      std::lock_guard<std::mutex> lk(mu_);
      queue_.push_back(std::move(j));
      if (!thread_.joinable()) thread_ = std::thread([this] { loop(); });
    }
    cv_.notify_one();
  }

  void loop() {
    configureDiskThread();
    std::unique_lock<std::mutex> lk(mu_);
    for (;;) {
      cv_.wait(lk, [this] { return stop_ || !queue_.empty(); });
      if (queue_.empty()) return;
      Job j = std::move(queue_.front());
      queue_.pop_front();
      busy_ = true;
      std::shared_ptr<const std::string> data;
      bool ownerOnly = false;
      if (!j.work) {
        Write& w = writes_[j.path];
        w.queued = false;
        data = w.data;
        ownerOnly = w.ownerOnly;
      }
      lk.unlock();
      clearWriteFault();
      if (j.work) {
        j.work();
        j.work = nullptr;  // what it holds is freed here, not under the lock
      } else {
        std::string err;
        if (!writeFileAtomic(j.path, *data, &err)) {
          std::fprintf(stderr, "disk: %s\n", err.c_str());
        } else if (ownerOnly) {
          std::error_code ec;
          std::filesystem::permissions(j.path, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write, ec);
        }
      }
      lk.lock();
      if (data) {
        const auto it = writes_.find(j.path);
        if (it != writes_.end() && it->second.data == data) writes_.erase(it);
      }
      busy_ = false;
      if (queue_.empty()) idle_.notify_all();
    }
  }

  std::mutex mu_;
  std::condition_variable cv_, idle_;
  std::deque<Job> queue_;
  std::map<std::string, Write> writes_;
  bool busy_ = false, stop_ = false;
  std::thread thread_;
};

}  // namespace

bool commitFile(const std::string& tmp, const std::string& path, std::string* error) {
  if (!SyncHandle(tmp, false).sync(error)) return false;
  if (!replaceFile(tmp, path, error)) return false;
  SyncHandle(folderOf(path), true).sync(nullptr);  // the file is in its place either way
  return true;
}

void writeFileInBackground(const std::string& path, std::string data, bool ownerOnly) {
  DiskThread::get().write(path, std::move(data), ownerOnly);
}
bool pendingWrite(const std::string& path, std::string& data) { return DiskThread::get().pending(path, data); }
void runOnDiskThread(std::function<void()> work) { DiskThread::get().run(std::move(work)); }
void waitForDiskWrites() { DiskThread::get().drain(); }

namespace {
// 0: no save; else when it began (steady clock, ms, never 0).
std::atomic<long long> gSaveSince{0};
long long steadyMs() {
  return 1 + std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
}  // namespace

bool beginSave() {
  clearWriteFault();
  long long none = 0;
  return gSaveSince.compare_exchange_strong(none, steadyMs(), std::memory_order_acq_rel);
}
void endSave() { gSaveSince.store(0, std::memory_order_release); }
bool saveRunning() { return gSaveSince.load(std::memory_order_acquire) != 0; }
double saveRunningMs() {
  const long long t = gSaveSince.load(std::memory_order_acquire);
  return t == 0 ? 0.0 : static_cast<double>(steadyMs() - t);
}

void setDiskSyncHook(DiskSyncHook hook) {
  std::lock_guard<std::mutex> lk(gHookMutex);
  gHook = std::move(hook);
}

}  // namespace og
