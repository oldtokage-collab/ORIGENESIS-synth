// --block-log FILE (v0.98.2, SPEC 19 #109): the long process() calls the audio
// thread recorded (platform::BlockRecord: over 75 % of the period, or with a
// major page fault), one line each, and once a second the state of the
// device around them: the CPU clock, the memory left, swapping, and the
// interrupts that landed on the audio thread's core. Written by the UI
// thread; the audio thread only pushes into its lock-free queue.
//
//   block  t=12.345678 us=3120 cpu=3105 maj=0 min=0 vcs=0 ics=1 voices=3 flags=note_on patch="10 Image Synth Ruins"
//   sec    t=13.000 mhz=1000 avail_mb=58 swap_used_mb=270 swapin=0 swapout=0 irq_core3=2010 [dwc2=1998 mmc1=8 ...]
//   mem    t=13.000 og_swap_kb=5120 engine_out_kb=320/1650 patch_out_kb=0/2048
//
// v0.98.2.1: which memory was out. og_swap_kb is og_zero's memory in swap
// (/proc/self/smaps_rollup); engine_out_kb and patch_out_kb count, with
// mincore(), the pages not in memory of the engine's own memory (the object
// with the voices' state, the buffers of prepare()) and of the material of
// the patch playing, out of their size. A call with major faults right after
// a second that shows engine_out_kb > 0 waited for the engine's memory.
//
// v0.99.5: what the kernel did with memory in that second, from /proc/vmstat
// (pages migrated, compaction, reclaim) and the CPU time of kcompactd0 and
// kswapd0; og_zero's RSS and how long the block log's own reading took
// (smaps_rollup and mincore() hold og_zero's mmap_lock for reading):
//
//   vm     t=13.000 mig=0 cmp_scan=0 cmp_iso=0 cmp_stall=0 cmp_wake=0 kswapd_scan=0 direct_scan=0 alloc_stall=0 refault=0 kcompactd_ms=0.0 kswapd_ms=0.0
//   mem    t=13.000 ... rss_kb=45000 hwm_kb=58000 read_ms=3.2
//
// Events the UI thread sees (a patch handed to the engine) and, with
// --fault-trace, every page fault of the audio thread (fault_trace.h):
//
//   event  t=55615.270123 patch_in "10 Image Synth Ruins"
//   fault  t=55615.298412 kind=min took_us=4810 slept_us=4790 out=1 preempt=0 addr=0x7f8a1c2000 ip=og_zero+0x1a2b3c in=patch map="..."
//
// The end of the file sums the calls up by what held them: "computed" (the
// thread's CPU time is at least 80 % of the wall time), "held up" (less: the
// thread was preempted or waited), and those with major page faults.
#pragma once

#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "audio_driver.h"
#include "fault_trace.h"
#include "mem_pin.h"

namespace og {
class Engine;
struct PatchResources;
}

namespace og::zero {

class BlockLog {
 public:
  ~BlockLog() { close(); }
  bool open(const std::string& path, int audioCpu, double periodUs);
  bool isOpen() const { return f_ != nullptr; }
  // Every frame: the records waiting. `patch` names the patch playing now.
  void drain(og::platform::AudioDriver& audio, const std::string& patch);
  // Once a second: the device's state.
  void second(double t, const std::string& patch);
  // v0.98.2.1: the same with which memory is out (`res`: the patch playing; may be null).
  // v0.99.5: `pin` (may be null): the pinned / asked bytes on the mem line.
  void second(double t, const std::string& patch, const og::Engine& engine, const og::PatchResources* res,
              const MemPin* pin = nullptr);
  // v0.99.5: a line of its own ("event t=... text").
  void event(double t, const std::string& text);
  // v0.99.5 (--fault-trace): the audio thread's faults, with where the
  // address and the code are (/proc/self/maps, read only when there are any).
  // v0.99.5: `pin` (may be null): pin=yes|no on each line (the address in a pinned range).
  void faults(const std::vector<FaultTrace::Fault>& list, const og::Engine& engine, const og::PatchResources* res,
              const MemPin* pin = nullptr);
  // Every call's time, summed up: median, 99 % and worst (to 32 us), by the voices sounding / the notes started.
  void spread(const og::platform::BlockSpread& s);
  // The summary, then the file is closed.
  void close(uint32_t lost = 0, uint64_t faultsLost = 0);

 private:
  void vmLine(double t);

  std::FILE* f_ = nullptr;
  int cpu_ = 3;
  double periodUs_ = 2667.0;
  std::map<std::string, long> irqLast_;  // per interrupt line, its count on the core
  long swapIn_ = -1, swapOut_ = -1;
  std::map<std::string, long> vmLast_;   // v0.99.5: /proc/vmstat at the last second
  std::map<std::string, double> kthreadLast_;  // v0.99.5: kcompactd0 / kswapd0 CPU seconds
  std::map<std::string, int> kthreadPid_;
  std::map<std::string, long> faultsIn_;  // v0.99.5: traced faults by where
  long faultsSlept_ = 0;
  double faultsSleptMaxUs_ = 0.0;
  struct Sum {
    long n = 0;
    double maxUs = 0.0;
    long late = 0;
  } computed_, heldUp_, faulted_;
};

}  // namespace og::zero
