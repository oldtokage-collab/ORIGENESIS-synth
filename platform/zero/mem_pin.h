// v0.99.5: pinning the memory the audio thread reads (og::MemoryPinner) with
// io_uring fixed buffers, so that the kernel's compaction leaves it in place.
//
// kcompactd's proactive compaction (vm.compaction_proactiveness=20 as the
// device comes) moves 1,500 - 4,000 pages every ~32 s, locked ones included;
// the audio thread touching a page on the move slept 0.5 - 4 ms, and a block
// with several such waits ran past the buffer (devdocs/device/v0.99.5/REPORT.md).
// Compaction skips anonymous pages pinned by IORING_REGISTER_BUFFERS. No root
// is needed; the pinned bytes count against RLIMIT_MEMLOCK apart from mlock()'s.
//
// Every range is one slot of a sparse buffer table. Pinning goes in the order
// of og::PinClass (then the newest set first) while it fits under the limit;
// what does not fit, or fails, stays unpinned and the sound goes on as before
// (one log line says why). Without io_uring (an old kernel, io_uring_disabled,
// a seccomp filter) nothing is pinned: og_zero runs on mlock() alone.
//
// App thread only (never the audio thread).
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/memory_pinner.h"

namespace og::zero {

class MemPin : public og::MemoryPinner {
 public:
  MemPin() = default;
  MemPin(const MemPin&) = delete;
  MemPin& operator=(const MemPin&) = delete;
  ~MemPin() override { close(); }

  // Opens the ring and its table; `limit`: bytes that may be pinned (the
  // soft RLIMIT_MEMLOCK). False (why in `why`) when io_uring cannot be used.
  bool open(size_t limit, std::string* why);
  void close();
  bool isOpen() const { return fd_ >= 0; }

  void pin(const void* owner, const og::MemRanges& ranges, og::PinClass cls) override;
  void unpin(const void* owner) override;

  // The program's own data: og_zero's and the sound libraries' RELRO (made
  // writable for the moment of pinning, read-only again) and writable segments.
  void pinProgram();
  // The heap's pages that are in memory now ([heap] in /proc/self/maps): the
  // sound library's own data and the driver's, made before the sound started.
  // refreshHeap() pins the same extent's pages again (after malloc_trim(),
  // which takes pages away under a pin, or a patch change).
  // v0.99.10: as `cls` (PinClass::OtherHeap when the audio thread has a heap
  // of its own, pinned with pinAudioHeap(); PinClass::Heap otherwise).
  void pinHeapNow(og::PinClass cls = og::PinClass::Heap);
  // v0.99.10: the heap the audio thread allocated in, found from an address
  // in it (AudioDriver::audioHeapProbe()): glibc's arena of that thread (an
  // anonymous mapping of at most 64 MiB, apart from [heap]). Its pages in
  // memory now, as PinClass::Heap. False (nothing pinned) when the address
  // is in [heap] (the thread shares the main arena) or not found.
  bool pinAudioHeap(const void* probe);
  size_t audioHeapBytes() const { return audioHeapBytes_; }
  // v0.99.10 (code_pin.h): the code the audio thread runs (PinClass::Code),
  // writable for the moment of pinning (the kernel copies each page into an
  // anonymous one), r-x again after.
  void pinCode(const og::MemRanges& ranges);
  void refreshHeap();

  // One line: what is pinned and what is not, by class.
  std::string summary() const;
  // The lines to log since the last call (a failure, what stays unpinned).
  std::vector<std::string> takeLog();
  // Whether `addr` is in a pinned range.
  bool isPinned(uint64_t addr) const;
  size_t pinnedBytes() const { return pinned_; }
  // v0.99.10 (memlock.h, LockPlan): changes whenever what is pinned may have.
  uint64_t revision() const { return revision_; }
  // v0.99.10: the ranges pinned now, and the ones asked for that are not
  // (with their og::PinClass), for mlock to take.
  std::vector<std::pair<uintptr_t, uintptr_t>> pinnedRanges() const;
  struct Unpinned {
    uintptr_t lo, hi;
    og::PinClass cls;
  };
  std::vector<Unpinned> unpinnedRanges() const;
  size_t wantedBytes() const;
  size_t limit() const { return limit_; }

 private:
  struct Key {
    int refs = 0;
    int cls = 0;
    uint64_t seq = 0;
    uint32_t ord = 0;  // v0.99.10.3: its place in the set as given (pin_order.h)
    int prot = 0;      // v0.99.10: put back after a write pin (read-only RELRO, r-x code); 0: writable
    int slot = -1;     // pinned in this slot
    int failed = 0;    // errno of a failed pin (not tried again)
  };
  struct Owner {
    std::vector<std::pair<uintptr_t, uintptr_t>> keys;
  };
  void addOwner(const void* owner, const std::vector<std::pair<uintptr_t, uintptr_t>>& ranges, int cls, int prot);
  void dropOwner(const void* owner);
  void rebalance();
  int registerSlot(int slot, uintptr_t b, uintptr_t e, int prot);  // 0 or -errno
  void note(const std::string& line);

  int fd_ = -1;
  size_t limit_ = 0;
  size_t pinned_ = 0;
  uint64_t revision_ = 0;
  uint64_t seq_ = 0;
  std::vector<int> freeSlots_;
  std::map<std::pair<uintptr_t, uintptr_t>, Key> keys_;
  std::unordered_map<const void*, Owner> owners_;
  std::vector<std::pair<uintptr_t, uintptr_t>> heapExtent_;
  int heapClass_ = static_cast<int>(og::PinClass::Heap);
  uintptr_t audioHeapAt_ = 0;  // v0.99.10: an address in the audio thread's arena (0: none)
  size_t audioHeapBytes_ = 0;
  void refreshAudioHeap();
  std::vector<std::string> log_;
  std::string lastShort_;  // what stayed unpinned, as last logged
  char programOwner_ = 0, heapOwner_ = 0, codeOwner_ = 0, audioHeapOwner_ = 0;  // their addresses name the sets
};

}  // namespace og::zero
