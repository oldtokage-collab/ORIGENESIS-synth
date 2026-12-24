#include "system.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace og::zero {

int usbGadgetState() {
  std::ifstream g("/sys/kernel/config/usb_gadget/origenesis/UDC");
  std::string udc;
  if (!g || !std::getline(g, udc) || udc.empty()) return -1;
  std::ifstream s("/sys/class/udc/" + udc + "/state");
  std::string state;
  if (!s || !std::getline(s, state)) return 0;
  return state == "configured" ? 1 : 0;
}

namespace {

bool readLine(const std::string& path, std::string& out) {
  std::ifstream f(path);
  return static_cast<bool>(std::getline(f, out));
}

bool readInt(const std::string& path, long& out) {
  std::string s;
  if (!readLine(path, s)) return false;
  char* end = nullptr;
  out = std::strtol(s.c_str(), &end, 10);
  return end != s.c_str();
}

double clockSeconds(clockid_t id) {
  timespec ts{};
  clock_gettime(id, &ts);
  return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
}

}  // namespace

Battery readBattery() {
  Battery b;
  std::error_code ec;
  for (const auto& e : std::filesystem::directory_iterator("/sys/class/power_supply", ec)) {
    long cap = 0;
    if (!readInt(e.path().string() + "/capacity", cap)) continue;
    b.present = true;
    b.percent = static_cast<int>(std::clamp(cap, 0L, 100L));
    std::string status;
    readLine(e.path().string() + "/status", status);
    b.charging = status == "Charging" || status == "Full";
    break;
  }
  return b;
}

double cpuTemperature() {
  long milli = 0;
  if (!readInt("/sys/class/thermal/thermal_zone0/temp", milli)) return -1.0;
  return static_cast<double>(milli) / 1000.0;
}

int cpuMHz() {
  long khz = 0;
  if (!readInt("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", khz)) return -1;
  return static_cast<int>(khz / 1000);
}

std::string cpuGovernor() {
  std::ifstream f("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor");
  std::string g;
  std::getline(f, g);
  return g;
}

Memory readMemory() {
  Memory m;
  std::ifstream f("/proc/self/status");
  std::string line;
  while (std::getline(f, line)) {
    if (line.rfind("VmRSS:", 0) == 0) m.rssMb = std::atof(line.c_str() + 6) / 1024.0;
    if (line.rfind("VmHWM:", 0) == 0) m.peakMb = std::atof(line.c_str() + 6) / 1024.0;
  }
  return m;
}

double monotonicSeconds() { return clockSeconds(CLOCK_MONOTONIC); }
double threadCpuSeconds() { return clockSeconds(CLOCK_THREAD_CPUTIME_ID); }
double processCpuSeconds() { return clockSeconds(CLOCK_PROCESS_CPUTIME_ID); }

bool Backlight::set(int percent) {
  std::error_code ec;
  if (dir_.empty()) {
    for (const auto& e : std::filesystem::directory_iterator("/sys/class/backlight", ec)) {
      long mx = 0, now = 0;
      if (!readInt(e.path().string() + "/max_brightness", mx) || mx <= 0) continue;
      if (!readInt(e.path().string() + "/brightness", now)) continue;
      dir_ = e.path().string();
      max_ = static_cast<int>(mx);
      before_ = static_cast<int>(now);
      break;
    }
  }
  if (dir_.empty()) return false;
  std::ofstream f(dir_ + "/brightness");
  f << std::clamp(percent, 0, 100) * max_ / 100 << "\n";
  return static_cast<bool>(f);
}

void Backlight::restore() {
  if (dir_.empty() || before_ < 0) return;
  std::ofstream f(dir_ + "/brightness");
  f << before_ << "\n";
  before_ = -1;
}

long dmaInterrupts() {
  std::ifstream f("/proc/interrupts");
  std::string line;
  long sum = 0;
  while (std::getline(f, line)) {
    if (line.find("DMA IRQ") == std::string::npos) continue;
    std::istringstream in(line);
    std::string word;
    in >> word;  // "66:"
    long v = 0;
    while (in >> v) sum += v;  // the per-CPU counts; stops at the first word
  }
  return sum;
}

}  // namespace og::zero
