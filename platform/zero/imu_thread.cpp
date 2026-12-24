#include "imu_thread.h"

#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <time.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

#include "tilt.h"

namespace og::zero {

namespace {

std::string readLine(const std::string& path) {
  std::ifstream f(path);
  std::string s;
  std::getline(f, s);
  return s;
}

int64_t nowNs(clockid_t c) {
  timespec t{};
  clock_gettime(c, &t);
  return static_cast<int64_t>(t.tv_sec) * 1000000000LL + t.tv_nsec;
}

}  // namespace

bool ImuThread::start(int avoidCpu) {
  stop();
  avoidCpu_ = avoidCpu;
  const std::string base = "/sys/bus/iio/devices";
  DIR* d = opendir(base.c_str());
  if (!d) {
    why_ = "no IIO devices";
    return false;
  }
  dir_.clear();
  while (dirent* e = readdir(d)) {
    if (std::strncmp(e->d_name, "iio:device", 10) != 0) continue;
    const std::string p = base + "/" + e->d_name;
    if (readLine(p + "/name") == "bmi270") {
      dir_ = p;
      break;
    }
  }
  closedir(d);
  if (dir_.empty()) {
    why_ = "no BMI270";
    return false;
  }
  accelScale_ = static_cast<float>(std::atof(readLine(dir_ + "/in_accel_scale").c_str()));
  gyroScale_ = static_cast<float>(std::atof(readLine(dir_ + "/in_anglvel_scale").c_str()));
  static const char* const kNames[6] = {"in_accel_x_raw",   "in_accel_y_raw",   "in_accel_z_raw",
                                        "in_anglvel_x_raw", "in_anglvel_y_raw", "in_anglvel_z_raw"};
  for (int i = 0; i < 6; ++i) {
    fd_[i] = ::open((dir_ + "/" + kNames[i]).c_str(), O_RDONLY | O_CLOEXEC);
    if (fd_[i] < 0) {
      why_ = std::string(kNames[i]) + ": " + std::strerror(errno);
      stop();
      return false;
    }
  }
  float v[6];
  if (accelScale_ <= 0.0f || gyroScale_ <= 0.0f || !readAll(v)) {
    why_ = "the BMI270 does not answer";
    stop();
    return false;
  }
  stop_ = false;
  present_ = true;
  thread_ = std::thread([this] { run(); });
  return true;
}

void ImuThread::stop() {
  stop_ = true;
  if (thread_.joinable()) thread_.join();
  for (int& f : fd_) {
    if (f >= 0) ::close(f);
    f = -1;
  }
  present_ = false;
}

bool ImuThread::readAll(float* v) {
  for (int i = 0; i < 6; ++i) {
    char buf[24];
    const ssize_t n = ::pread(fd_[i], buf, sizeof buf - 1, 0);
    if (n <= 0) return false;
    buf[n] = 0;
    char* end = nullptr;
    const long raw = std::strtol(buf, &end, 10);
    if (end == buf) return false;
    v[i] = static_cast<float>(raw);
  }
  return true;
}

void ImuThread::run() {
  // Off the audio thread's core (the other three), normal priority.
  {
    cpu_set_t set;
    CPU_ZERO(&set);
    const long n = sysconf(_SC_NPROCESSORS_ONLN);
    for (int c = 0; c < n && c < CPU_SETSIZE; ++c)
      if (c != avoidCpu_ || n <= 1) CPU_SET(c, &set);
    pthread_setaffinity_np(pthread_self(), sizeof set, &set);
    pthread_setname_np(pthread_self(), "og_imu");
  }
  ui::TiltFilter filter;
  int smooth = -1;
  int failures = 0;
  const int64_t periodNs = static_cast<int64_t>(1e9 / kRateHz);
  timespec next{};
  clock_gettime(CLOCK_MONOTONIC, &next);
  int64_t last = nowNs(CLOCK_MONOTONIC);
  while (!stop_.load(std::memory_order_relaxed)) {
    next.tv_nsec += periodNs;
    while (next.tv_nsec >= 1000000000L) {
      next.tv_nsec -= 1000000000L;
      ++next.tv_sec;
    }
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, nullptr);
    const int s = smooth_.load(std::memory_order_relaxed);
    if (s != smooth) {
      smooth = s;
      filter.setSmooth(s);
    }
    const int64_t t0 = nowNs(CLOCK_MONOTONIC);
    float v[6];
    const bool ok = readAll(v);
    const int64_t t1 = nowNs(CLOCK_MONOTONIC);
    const int64_t us = (t1 - t0) / 1000;
    if (us > readMaxUs_.load(std::memory_order_relaxed)) readMaxUs_.store(us, std::memory_order_relaxed);
    if (!ok) {
      errors_.fetch_add(1, std::memory_order_relaxed);
      if (++failures >= 50) present_.store(false, std::memory_order_relaxed);  // half a second: the PAD
      continue;
    }
    if (failures >= 50) filter.reset();
    failures = 0;
    ui::ImuSample m;
    m.ax = v[0] * accelScale_;
    m.ay = v[1] * accelScale_;
    m.az = v[2] * accelScale_;
    m.gx = v[3] * gyroScale_;
    m.gy = v[4] * gyroScale_;
    m.gz = v[5] * gyroScale_;
    filter.step(m, static_cast<float>((t1 - last) * 1e-9));
    last = t1;
    x_.store(filter.x(), std::memory_order_relaxed);
    y_.store(filter.y(), std::memory_order_relaxed);
    shake_.store(filter.shake(), std::memory_order_relaxed);
    gyroSign_.store(filter.gyroSign(), std::memory_order_relaxed);
    samples_.fetch_add(1, std::memory_order_relaxed);
    present_.store(true, std::memory_order_relaxed);
    cpuNs_.store(nowNs(CLOCK_THREAD_CPUTIME_ID), std::memory_order_relaxed);
  }
}

std::string ImuThread::describe() const {
  if (!running()) return "IMU off (" + why_ + ")";
  char buf[160];
  std::snprintf(buf, sizeof buf, "IMU BMI270 (%s), %.0f Hz, accel %.6f m/s2, gyro %.6f rad/s per LSB", dir_.c_str(), kRateHz,
                static_cast<double>(accelScale_), static_cast<double>(gyroScale_));
  return buf;
}

}  // namespace og::zero
