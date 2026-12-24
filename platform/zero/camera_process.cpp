#include "camera_process.h"

#include "system.h"

#include <algorithm>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <vector>

extern char** environ;

namespace og::zero {

namespace {

// Waits for `pid` up to `seconds`, then kills it; on a thread of its own.
void reapLater(pid_t pid, double seconds) {
  std::thread([pid, seconds] {
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    for (;;) {
      int st = 0;
      const pid_t r = waitpid(pid, &st, WNOHANG);
      if (r == pid || (r < 0 && errno != EINTR)) return;
      if (std::chrono::steady_clock::now() >= end) {
        kill(pid, SIGKILL);
        waitpid(pid, &st, 0);
        return;
      }
      struct timespec ts{0, 20 * 1000 * 1000};
      nanosleep(&ts, nullptr);
    }
  }).detach();
}

// Runs `argv` with its stdout read into `out`, at most `seconds`; the exit code (-1: none).
int runFor(const std::vector<std::string>& args, double seconds, std::string& out) {
  int pipefd[2];
  if (pipe2(pipefd, O_CLOEXEC) != 0) return -1;
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_adddup2(&fa, pipefd[1], 1);
  posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
  std::vector<char*> argv;
  for (const std::string& a : args) argv.push_back(const_cast<char*>(a.c_str()));
  argv.push_back(nullptr);
  pid_t pid = -1;
  const int rc = posix_spawn(&pid, argv[0], &fa, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&fa);
  close(pipefd[1]);
  if (rc != 0) {
    close(pipefd[0]);
    return -1;
  }
  fcntl(pipefd[0], F_SETFL, O_NONBLOCK);
  const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
  int status = 0;
  bool exited = false;
  while (!exited) {
    char buf[256];
    const ssize_t n = read(pipefd[0], buf, sizeof buf);
    if (n > 0) out.append(buf, static_cast<size_t>(n));
    const pid_t r = waitpid(pid, &status, WNOHANG);
    if (r == pid) exited = true;
    if (!exited && std::chrono::steady_clock::now() >= end) {
      kill(pid, SIGKILL);
      waitpid(pid, &status, 0);
      close(pipefd[0]);
      return -1;
    }
    if (!exited && n <= 0) {
      struct timespec ts{0, 20 * 1000 * 1000};
      nanosleep(&ts, nullptr);
    }
  }
  for (;;) {  // what is left in the pipe
    char buf[256];
    const ssize_t n = read(pipefd[0], buf, sizeof buf);
    if (n <= 0) break;
    out.append(buf, static_cast<size_t>(n));
  }
  close(pipefd[0]);
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

}  // namespace

CameraProcess::CameraProcess(std::string program, int avoidCpu) : program_(std::move(program)), avoidCpu_(avoidCpu) {}

CameraProcess::~CameraProcess() {
  stop();
  if (stoppingPid_ > 0) {
    // Wait briefly so the camera is released before og_zero exits (v0.99.29: and
    // until a photo being saved is there).
    const double end = std::max(monotonicSeconds() + 0.5, stoppingPhoto_ ? stoppingDeadline_ : 0.0);
    while (stoppingPid_ > 0 && monotonicSeconds() < end) {
      pollStopping();
      if (stoppingPid_ > 0) {
        struct timespec ts{0, 10 * 1000 * 1000};
        nanosleep(&ts, nullptr);
      }
    }
    if (stoppingPid_ > 0) {
      reapLater(stoppingPid_, 1.5);
      stoppingPid_ = -1;
    }
  }
  if (probeThread_.joinable()) probeThread_.join();
  if (shm_) munmap(shm_, sizeof(og::camera::Shm));
  if (memfd_ >= 0) close(memfd_);
}

void CameraProcess::probe(bool wait, bool warmup) {
  if (probeThread_.joinable() || probed_.load()) return;
  auto job = [this, warmup] {
    std::string out;
    if (access(program_.c_str(), X_OK) != 0) {
      std::lock_guard<std::mutex> l(modelMutex_);
      probeWhy_ = "no " + program_;
    } else {
      std::vector<std::string> args = {program_, "--probe", "--avoid-cpu", std::to_string(avoidCpu_)};
      if (warmup) args.push_back("--warmup");
      if (lean_) args.push_back("--lean");
      const double t0 = monotonicSeconds();
      const int rc = runFor(args, 8.0, out);
      if (warmup) std::printf("og_zero: camera: warm-up %.2f s\n", monotonicSeconds() - t0);
      std::lock_guard<std::mutex> l(modelMutex_);
      if (rc == 0 && out.rfind("camera ", 0) == 0) {
        model_ = out.substr(7);
        while (!model_.empty() && (model_.back() == '\n' || model_.back() == '\r')) model_.pop_back();
        present_.store(true, std::memory_order_release);
      } else {
        probeWhy_ = rc < 0 ? "og_camera --probe did not answer" : "none";
      }
    }
    probed_.store(true, std::memory_order_release);
  };
  if (wait)
    job();
  else
    probeThread_ = std::thread(job);
}

std::string CameraProcess::model() const {
  std::lock_guard<std::mutex> l(modelMutex_);
  return model_;
}

std::string CameraProcess::describe() const {
  if (!probed_.load(std::memory_order_acquire)) return "camera: looking";
  std::lock_guard<std::mutex> l(modelMutex_);
  return present_ ? "camera: " + model_ + " (og_camera)" : "camera: none (" + probeWhy_ + ")";
}

bool CameraProcess::spawn() {
  if (!shm_) {
    memfd_ = memfd_create("og_camera_preview", MFD_CLOEXEC);
    if (memfd_ < 0 || ftruncate(memfd_, sizeof(og::camera::Shm)) != 0) return false;
    void* p = mmap(nullptr, sizeof(og::camera::Shm), PROT_READ | PROT_WRITE, MAP_SHARED, memfd_, 0);
    if (p == MAP_FAILED) return false;
    shm_ = static_cast<og::camera::Shm*>(p);
    shm_->magic = og::camera::kShmMagic;
  }
  shm_->seq.store(0, std::memory_order_relaxed);
  lastSeq_ = 0;
  int in[2], out[2];
  if (pipe2(in, O_CLOEXEC) != 0) return false;
  if (pipe2(out, O_CLOEXEC) != 0) {
    close(in[0]);
    close(in[1]);
    return false;
  }
  // The child gets the memory as descriptor 3 (dup2 drops close-on-exec).
  constexpr int kChildFd = 3;
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_adddup2(&fa, in[0], 0);
  posix_spawn_file_actions_adddup2(&fa, out[1], 1);
  posix_spawn_file_actions_adddup2(&fa, memfd_, kChildFd);
  const std::string preview = std::to_string(og::camera::kPreviewWidth) + "x" + std::to_string(og::camera::kPreviewHeight);
  const std::string fdArg = std::to_string(kChildFd), cpuArg = std::to_string(avoidCpu_);
  std::vector<std::string> args = {program_, "--shm-fd", fdArg, "--preview", preview, "--avoid-cpu", cpuArg};
  if (lean_) args.push_back("--lean");
  std::vector<char*> argv;
  for (const std::string& a : args) argv.push_back(const_cast<char*>(a.c_str()));
  argv.push_back(nullptr);
  pid_t pid = -1;
  const int rc = posix_spawn(&pid, program_.c_str(), &fa, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&fa);
  close(in[0]);
  close(out[1]);
  if (rc != 0) {
    close(in[1]);
    close(out[0]);
    return false;
  }
  fcntl(out[0], F_SETFL, O_NONBLOCK);
  pid_ = pid;
  toChild_ = in[1];
  fromChild_ = out[0];
  return true;
}

void CameraProcess::pollStopping() {
  if (stoppingPid_ <= 0) return;
  int st = 0;
  const pid_t r = waitpid(stoppingPid_, &st, WNOHANG);
  if (r == stoppingPid_ || (r < 0 && errno != EINTR)) {
    stoppingPid_ = -1;
    return;
  }
  if (monotonicSeconds() >= stoppingDeadline_) {
    kill(stoppingPid_, SIGKILL);
    waitpid(stoppingPid_, &st, 0);
    stoppingPid_ = -1;
  }
}

void CameraProcess::start() {
  if (state_ == State::Starting || state_ == State::Live) return;
  error_.clear();
  shot_ = Shot{};
  shotReady_ = false;
  pending_.clear();
  if (!present()) {
    fail("no camera");
    return;
  }
  pollStopping();
  if (stoppingPid_ > 0) {
    // Wait for the previous og_camera to release libcamera before spawning a new one (v0.98.10.2).
    startPending_ = true;
    state_ = State::Starting;
    return;
  }
  if (!spawn()) {
    fail(std::string("cannot start og_camera: ") + std::strerror(errno));
    return;
  }
  state_ = State::Starting;
  // The time is the block log's clock (--block-log): the delays of the start can be found.
  std::printf("og_zero: camera: og_camera started (pid %d) at %.3f\n", static_cast<int>(pid_), monotonicSeconds());
  std::fflush(stdout);
}

void CameraProcess::stop() {
  startPending_ = false;
  if (pid_ > 0) {
    sendLine("quit");
    if (stoppingPid_ > 0) reapLater(stoppingPid_, std::max(2.0, stoppingDeadline_ - monotonicSeconds()));
    stoppingPid_ = pid_;
    // v0.99.29: og_camera saves the photo asked for before it ends.
    stoppingPhoto_ = !shot_.path.empty() && !shotReady_;
    stoppingDeadline_ = monotonicSeconds() + (stoppingPhoto_ ? 30.0 : 2.0);
    std::printf("og_zero: camera: og_camera stopped (pid %d)\n", static_cast<int>(pid_));
    std::fflush(stdout);
  }
  if (toChild_ >= 0) close(toChild_);
  if (fromChild_ >= 0) close(fromChild_);
  toChild_ = fromChild_ = -1;
  pid_ = -1;
  state_ = State::Off;
}

void CameraProcess::fail(const std::string& why) {
  error_ = why;
  state_ = State::Error;
  if (shot_.path.size() && !shotReady_) {  // a photo it was saving: say so
    shot_.done = true;
    shot_.ok = false;
    shot_.error = why;
    shotReady_ = true;
  }
  std::printf("og_zero: camera: %s\n", why.c_str());
  std::fflush(stdout);
}

void CameraProcess::sendLine(const std::string& line) {
  if (toChild_ < 0) return;
  const std::string s = line + "\n";
  // SIGPIPE is ignored by og_zero (main.cpp): a gone og_camera gives EPIPE here.
  if (write(toChild_, s.data(), s.size()) != static_cast<ssize_t>(s.size())) {
  }
}

void CameraProcess::handleLine(const std::string& line) {
  if (line.rfind("ready", 0) == 0) {
    state_ = State::Live;
  } else if (line.rfind("shot-error ", 0) == 0) {
    shot_.done = true;
    shot_.ok = false;
    // shot-error <reason or -> <text for the log>
    const std::string text = line.substr(11);
    const size_t sp = text.find(' ');
    shot_.fault = og::writeFaultFromName(text.substr(0, sp));
    shot_.error = sp == std::string::npos ? text : text.substr(sp + 1);
    shotReady_ = true;
  } else if (line.rfind("shot ", 0) == 0) {
    // shot <path> <w> <h> <bytes>: the path has no spaces (Images/Camera/CAM_001.jpg under the data folder)
    std::istringstream in(line.substr(5));
    Shot s;
    in >> s.path >> s.width >> s.height >> s.bytes;
    s.done = true;
    s.ok = static_cast<bool>(in);
    if (!s.ok) s.error = "og_camera: " + line;
    shot_ = s;
    shotReady_ = true;
  } else if (line.rfind("error ", 0) == 0) {
    fail(line.substr(6));
  }
}

void CameraProcess::update() {
  pollStopping();
  if (startPending_ && stoppingPid_ <= 0) {
    startPending_ = false;
    if (!spawn()) {
      fail(std::string("cannot start og_camera: ") + std::strerror(errno));
      return;
    }
    std::printf("og_zero: camera: og_camera started (pid %d) at %.3f\n", static_cast<int>(pid_), monotonicSeconds());
    std::fflush(stdout);
  }
  if (fromChild_ < 0) return;
  char buf[512];
  for (;;) {
    const ssize_t n = read(fromChild_, buf, sizeof buf);
    if (n > 0) {
      pending_.append(buf, static_cast<size_t>(n));
      size_t nl;
      while ((nl = pending_.find('\n')) != std::string::npos) {
        const std::string line = pending_.substr(0, nl);
        pending_.erase(0, nl + 1);
        handleLine(line);
      }
      continue;
    }
    if (n == 0) {  // og_camera has ended
      if (state_ != State::Error) fail("the camera program ended");
      const pid_t p = pid_;
      close(fromChild_);
      fromChild_ = -1;
      if (toChild_ >= 0) close(toChild_);
      toChild_ = -1;
      pid_ = -1;
      if (p > 0) reapLater(p, 2.0);
    }
    break;  // n < 0: nothing more now (EAGAIN)
  }
}

bool CameraProcess::frame(og::ui::CameraFrame& f) {
  if (!shm_ || state_ != State::Live) return false;
  f.rgb.resize(static_cast<size_t>(og::camera::kMaxWidth) * og::camera::kMaxHeight * 3);
  uint32_t w = 0, h = 0;
  if (!og::camera::readFrame(*shm_, lastSeq_, f.rgb.data(), w, h)) return false;
  f.width = static_cast<int>(w);
  f.height = static_cast<int>(h);
  f.rgb.resize(static_cast<size_t>(w) * h * 3);
  ++f.serial;
  return true;
}

void CameraProcess::shoot(const std::string& path) {
  shot_ = Shot{};
  shot_.path = path;
  shotReady_ = false;
  if (state_ != State::Live || path.find_first_of(" \n") != std::string::npos) {
    shot_.done = true;
    shot_.error = state_ != State::Live ? "the camera is not running" : "a space in the photo's path";
    shotReady_ = true;
    return;
  }
  sendLine("shoot " + path);
}

bool CameraProcess::takeShot(Shot& s) {
  if (!shotReady_) return false;
  shotReady_ = false;
  s = shot_;
  shot_ = Shot{};
  return true;
}

}  // namespace og::zero
