// v0.99.5: keeping the pages the audio thread reads where they are.
//
// The kernel's proactive compaction (kcompactd, every ~32 s on the device)
// moves pages of memory, the locked ones included; the audio thread touching
// a page on the move sleeps 0.5 - 4 ms (devdocs/device/v0.99.5/REPORT.md).
// Pinned pages are left where they are. The engine says which memory it hands
// to the audio thread and when it lets it go; a platform that can pin
// (og_zero: io_uring fixed buffers) does so, the others give no pinner.
//
// The pinner is called from the app thread only, never from the audio thread.
// Every set the engine pins is unpinned before its memory is freed.
#pragma once

#include <cstddef>
#include <utility>
#include <vector>

namespace og {

using MemRanges = std::vector<std::pair<const void*, size_t>>;

// What a set of memory is, in the order it is pinned when not all of it can
// be (a limit): the first ones first. Saved nowhere; may be reordered.
// v0.99.10: reordered (devdocs rt-code-pin: what the audio thread touches all
// the time first, the large and the seldom used last), Code and Rings added.
// v0.99.10.2: Material after the sets the audio thread touches every block
// (its heap, the FX lines and work area in use, the recordings): a patch with
// large samples or tapes (09 Tape Flute, 5.9 - 23 MB not pinned at 8 MiB) no
// longer keeps them out of the pins.
enum class PinClass : int {
  Code = 0,      // v0.99.10: the code the audio thread runs (og_zero's .text.og_rt, the math library)
  Program = 1,   // the program's own data, the audio thread's stack, the sound driver's buffers
  Core = 2,      // the engine object and its small buffers (buses, limiters, the screen's tap)
  Heap = 3,      // the audio thread's own heap (v0.99.10: the sound library's data, made there; the whole heap
                 // when it could not have one of its own)
  Delay = 4,     // the master FX's delay lines the patches use (v0.99.10: those at mix > 0 or modulated)
  Voices = 5,    // the voices' work area the patches' modes and slots use (v0.99.10)
  Rings = 6,     // v0.99.10: the recordings of GLITCH, Tape Stop and the live input (their windows)
  Material = 7,  // a patch's material (waves, samples, tables, pictures; v0.99.10.2: after the sets above)
  Looper = 8,    // the looper's planes
  Spare = 9,     // v0.99.10: the FX lines and work areas no patch uses now (v0.99.10.1: no longer pinned; kept unused)
  OtherHeap = 10,  // v0.99.10: the rest of the heap (the other threads'), as it was when the sound started
};
inline constexpr int kPinClassCount = 11;
const char* pinClassName(PinClass c);

class MemoryPinner {
 public:
  virtual ~MemoryPinner() = default;
  // Pins `ranges` as one set named by `owner` (an address the caller keeps
  // while the set is pinned). Pinning an owner already pinned replaces its
  // set. Pinning may fail or cover only part (the pinner says why in its log);
  // the caller goes on either way.
  virtual void pin(const void* owner, const MemRanges& ranges, PinClass cls) = 0;
  // Drops the set of `owner` (nothing if it has none). Before the memory goes.
  virtual void unpin(const void* owner) = 0;
};

}  // namespace og
