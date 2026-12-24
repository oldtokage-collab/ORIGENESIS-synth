// Heap housekeeping (v0.99.4). Large blocks come straight from the OS and go
// back when freed; free heap left after a painting session is returned once.
// Both are glibc-only and do nothing elsewhere. Never on the audio thread.
#pragma once

#include <cstddef>

namespace og::platform {

// Large-block threshold fixed at start-up (before the threads start): blocks of
// kHeapMmapThreshold bytes or more (image grids, decoded pictures) are mapped
// on their own and unmapped when freed, instead of glibc raising the threshold
// after the first free and leaving holes in the per-thread arenas.
constexpr size_t kHeapMmapThreshold = 512 * 1024;
bool configureHeap();

// Returns the free memory of every arena to the OS (malloc_trim(0)). Returns
// how long it took in microseconds (0 when not glibc).
double releaseFreeHeap();
// v0.99.5: how many times releaseFreeHeap() has run (og_zero pins the heap's
// pages again after one: a trim takes pages away under a pin). Any thread.
unsigned heapTrimCount();

}  // namespace og::platform
