// --fault-trace (v0.99.5, with --block-log): the audio thread's page faults,
// one by one, with the address, the code that touched it and how long the
// fault took, and the times the thread was switched out while it lasted.
//
// Linux perf events on the audio thread (perf_event_open, user space only,
// allowed by the device's perf_event_paranoid = 2 for a thread of the same
// process): PAGE_FAULTS samples at the start of each fault, PAGE_FAULTS_MIN /
// PAGE_FAULTS_MAJ samples when it was accounted (after the kernel handled it,
// including any wait), and the thread's context switches (PERF_RECORD_SWITCH).
// The kernel writes them into a ring buffer; the UI thread reads it every
// frame and the block log writes the faults:
//
//   fault  t=55615.298412 kind=min took_us=4810 slept_us=4790 out=1 preempt=0 addr=0x7f8a1c2000 ip=og_zero+0x1a2b3c
//          map="7f8a000000-7f8a200000 rw-p 00000000 00:00 0" in=patch
//
// The audio thread itself only takes the faults; it never reads the buffer.
#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace og::zero {

class FaultTrace {
 public:
  struct Fault {
    double t = 0.0;      // when the fault started (monotonic seconds)
    double endT = 0.0;   // when it was accounted (0: not seen)
    uint64_t addr = 0;   // the address touched
    uint64_t ip = 0;     // the instruction that touched it
    bool major = false;
    int switchesOut = 0;   // times the thread was switched out between start and end
    int preempted = 0;     // of them, preempted (not waiting)
    double sleptUs = 0.0;  // the time it was switched out in all
  };

  ~FaultTrace();
  // Starts watching thread `tid` (of this process). False with `error`.
  bool open(int tid, std::string* error);
  bool isOpen() const { return fdAll_ >= 0; }
  // Reads what the kernel wrote; the faults whose end was seen (or that are
  // over 50 ms old) go to `out`. Also counts the records the kernel lost.
  void drain(std::vector<Fault>& out, double now);
  uint64_t lost() const { return lost_; }
  uint64_t switchesSeen() const { return switchesSeen_; }  // PERF_RECORD_SWITCH records read
  void close();

 private:
  struct Switch {
    double t = 0.0;
    bool out = false;
    bool preempt = false;
  };
  void readRing();
  void onSample(uint64_t id, uint64_t ip, double t, uint64_t addr);

  int fdAll_ = -1, fdMin_ = -1, fdMaj_ = -1;
  uint64_t idAll_ = 0, idMin_ = 0, idMaj_ = 0;
  void* ring_ = nullptr;
  size_t ringBytes_ = 0, pageBytes_ = 4096;
  uint64_t lost_ = 0;
  uint64_t switchesSeen_ = 0;
  std::deque<Fault> open_;      // started, not accounted yet
  std::vector<Fault> done_;     // accounted, waiting for drain()
  std::deque<Switch> switches_; // the last ones (for the faults still open)
  std::vector<unsigned char> rec_;
};

}  // namespace og::zero
