// What the device tells about itself through sysfs / procfs (v0.98.0):
// battery, backlight, temperature, memory and CPU time of the program, the
// SPI panel's transfer count.
#pragma once

#include <string>

namespace og::zero {

struct Battery {
  bool present = false;
  int percent = 0;
  bool charging = false;
};
// The first battery of /sys/class/power_supply (the bq27220 of the device).
Battery readBattery();

// CPU temperature in Celsius (< 0: unknown).
double cpuTemperature();
// v0.98.6.2: ORIGENESIS's USB MIDI device (the gadget of origenesis-usb-midi):
// -1 not there (not installed, or another gadget has the controller), 0
// waiting (the USB switch on Host, or no host on USB-C2), 1 a host uses it.
int usbGadgetState();
// v0.98.1: the clock of core 0 now (MHz; < 0 unknown). The firmware's
// throttle flags are not in sysfs (vcgencmd get_throttled reads them).
int cpuMHz();
// v0.98.10: core 0's cpufreq governor ("ondemand", "performance"; "" unknown).
std::string cpuGovernor();

struct Memory {
  double rssMb = 0.0;   // resident now
  double peakMb = 0.0;  // the highest it has been
};
Memory readMemory();

// Monotonic clock, CPU time of the calling thread and of the whole program (seconds).
double monotonicSeconds();
double threadCpuSeconds();
double processCpuSeconds();

// The panel's backlight (/sys/class/backlight/*): set while the program runs,
// put back when it ends. M5's launcher turns it down to 0 when idle.
class Backlight {
 public:
  ~Backlight() { restore(); }
  // Remembers the value now and sets `percent` of the maximum. False when
  // there is no backlight or it cannot be written.
  bool set(int percent);
  void restore();
  int before() const { return before_; }
  int max() const { return max_; }

 private:
  std::string dir_;
  int before_ = -1, max_ = 0;
};

// Sum of the DMA interrupt counts (/proc/interrupts): the SPI transfers to
// the panel show up here (a transfer of up to 64 KB is one interrupt). Used
// to count how often the panel is really refreshed through fbdev.
long dmaInterrupts();

}  // namespace og::zero
