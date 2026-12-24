// The IMU read by its own thread (v0.98.7, SPEC 13, devdocs/device/v0.98.7).
//
// The BMI270 is the kernel's IIO device (dtoverlay bmi270_bmm150_overlay):
// its sysfs values are read without sudo (the buffer device /dev/iio:* is
// root's, so not that). Every 10 ms this thread reads the accelerometer and
// the gyroscope (six values, one I2C transfer each: about 3.3 ms on the
// 100 kHz bus the keys share), runs ui::TiltFilter and leaves the device's
// tilt (degrees) and the shake for the UI thread. Normal priority, off the
// audio thread's core. No IMU, or it stops answering: present() is false and
// the app uses the PAD (UI_SPEC 13).
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>

namespace og::zero {

class ImuThread {
 public:
  static constexpr double kRateHz = 100.0;
  ~ImuThread() { stop(); }
  // Finds the BMI270 under /sys/bus/iio/devices and starts; false (with
  // why()) when there is none or it cannot be read.
  bool start(int avoidCpu = 3);
  void stop();
  bool running() const { return thread_.joinable(); }
  bool present() const { return present_.load(std::memory_order_relaxed); }
  const std::string& why() const { return why_; }
  // The UI thread.
  float x() const { return x_.load(std::memory_order_relaxed); }
  float y() const { return y_.load(std::memory_order_relaxed); }
  float shake() const { return shake_.load(std::memory_order_relaxed); }
  void setSmooth(int level) { smooth_.store(level, std::memory_order_relaxed); }
  // For the reports: samples read, failed reads, the thread's CPU time (s),
  // the gyroscope's sign (TiltFilter::gyroSign), the longest read (ms).
  uint64_t samples() const { return samples_.load(std::memory_order_relaxed); }
  uint64_t errors() const { return errors_.load(std::memory_order_relaxed); }
  double cpuSeconds() const { return cpuNs_.load(std::memory_order_relaxed) * 1e-9; }
  int gyroSign() const { return gyroSign_.load(std::memory_order_relaxed); }
  double readMaxMs() const { return readMaxUs_.load(std::memory_order_relaxed) / 1000.0; }
  std::string describe() const;

 private:
  void run();
  bool readAll(float* v);  // ax ay az gx gy gz, raw

  std::string dir_, why_;
  int fd_[6] = {-1, -1, -1, -1, -1, -1};
  float accelScale_ = 0.0f, gyroScale_ = 0.0f;
  int avoidCpu_ = 3;
  std::thread thread_;
  std::atomic<bool> stop_{false}, present_{false};
  std::atomic<float> x_{0.0f}, y_{0.0f}, shake_{0.0f};
  std::atomic<int> smooth_{1}, gyroSign_{0};
  std::atomic<uint64_t> samples_{0}, errors_{0};
  std::atomic<int64_t> cpuNs_{0}, readMaxUs_{0};
};

}  // namespace og::zero
