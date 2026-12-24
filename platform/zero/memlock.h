// Keeping the audio thread's memory in RAM (v0.98.1.1, SPEC 19 #107).
//
// With 352 MB and the desktop running, loading a big patch (09 Tape Flute,
// 36 MB of tape) pushes pages out of memory. Code that has not run for a
// while (the mode a new patch uses, the patch hand-over) is file-backed and
// simply dropped; when the audio thread reaches it, it waits for the microSD
// (5 - 7 ms a page fault: blocks of 15 - 20 ms, underruns, v0.98.1).
//
// mlockall() is not possible: the device allows 8 MB of locked memory per
// process (RLIMIT_MEMLOCK) and og_zero uses 25 - 70 MB. So the parts the
// audio thread runs through are locked, in this order, while they fit:
//   1. og_zero itself: its code, its read-only data (tables) and its data
//   2. the code of the shared libraries it calls: libc, libm, libasound, the loader
// and the audio thread's stack (lockThreadStack, from that thread). v0.98.10:
// then the engine's own memory (EngineLock), when the limit allows it: with
// little memory free, the kernel pushed unlocked engine pages out to swap and
// the audio thread waited 2 - 5 ms for them (SPEC 19 #130, #132).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "memlock_plan.h"

namespace og::zero {

struct LockReport {
  size_t locked = 0;    // bytes locked
  size_t limit = 0;     // RLIMIT_MEMLOCK (bytes; 0 = none allowed)
  std::string parts;    // "og_zero 4.6 MB, libc.so.6 1.2 MB, ..."
  std::string skipped;  // what did not fit or failed
};

// Locks og_zero's segments and the libraries' code. Call once, early.
LockReport lockProgramMemory();

// v0.98.10 (SPEC 19 #132, #139): the engine's own memory (Engine::memoryRanges():
// the engine object with the voices' state, the buses, the FX / GLITCH / Tape
// Stop / limiter buffers, the looper once allocated), never the patch's
// material (tapes, samples, pictures). Ranges are locked in order while they
// fit under RLIMIT_MEMLOCK (with `rep.locked` already used); the ones already
// locked by an earlier call are skipped. On a device left as delivered the
// limit is 8 MB and the program alone nearly fills it: nothing more is
// locked, as before. install.sh raises it to 64 MiB.
class EngineLock {
 public:
  // Locks what is not locked yet; adds to `rep` (locked, parts, skipped).
  void lock(const std::vector<std::pair<const void*, size_t>>& ranges, LockReport& rep);
  size_t locked() const { return locked_; }

 private:
  std::vector<std::pair<uintptr_t, uintptr_t>> done_;  // [begin, end) pages
  size_t locked_ = 0;
};

// v0.99.10 (devdocs rt-code-pin, the mlock plan): with the pins on
// (mem_pin.h), mlock holds what they could not, in LockRank order
// (memlock_plan.h):
//   0. the audio thread's code the pins could not take
//   1. its data the pins could not take (the recordings' rest, the voices'
//      work area, the FX lines, material ...)
//   2. libasound's code (called every period / on recover)
//   3. libc's code range covering functions the audio thread calls
//   4. the heap the pins could not take (other heap)
//   5. og_zero's code (the UI's, what the pins did not take)
//   6. the remaining libraries' code (libm, rest of libc, the loader)
// never a pinned page (it is held already; locking it too only spends the
// limit). The device swaps (zram, then the microSD): an unpinned, unlocked
// page of the audio thread's can be pushed out and come back with a major
// fault. update() is called again when the pins change: what is pinned now
// is unlocked, what is no longer pinned is locked, while the limit allows.

// Adds og_zero's code segment (without the unwind tables), libasound's code,
// the audio-path libc range, and the remaining libraries' code as LockItems.
// When `libcAudioDesc` is non-null, writes a one-line summary of the resolved
// libc audio range (offsets relative to libc's executable segment).
void programLockItems(std::vector<LockItem>& out, std::string* libcAudioDesc = nullptr);

class LockPlan {
 public:
  // `items` in any order; `pinned`: ranges held by pins (left out).
  void update(std::vector<LockItem> items, const std::vector<std::pair<uintptr_t, uintptr_t>>& pinned, LockReport& rep);
  size_t locked() const { return locked_; }

 private:
  std::vector<std::pair<uintptr_t, uintptr_t>> have_;  // locked now, sorted page ranges
  size_t locked_ = 0;
};

// From the audio thread: locks `bytes` of its stack below the current frame.
// v0.99.5: `outLo` / `outLen` (when given) get the range below the frame.
bool lockThreadStack(size_t bytes, uintptr_t* outLo = nullptr, size_t* outLen = nullptr);

}  // namespace og::zero
