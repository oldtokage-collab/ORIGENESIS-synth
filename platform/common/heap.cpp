#include "heap.h"

#include <atomic>
#include <chrono>

#if defined(__GLIBC__)
#include <malloc.h>
#endif

namespace og::platform {

namespace {
std::atomic<unsigned> g_trims{0};
}

unsigned heapTrimCount() { return g_trims.load(std::memory_order_acquire); }

bool configureHeap() {
#if defined(__GLIBC__)
  return mallopt(M_MMAP_THRESHOLD, static_cast<int>(kHeapMmapThreshold)) == 1;
#else
  return false;
#endif
}

double releaseFreeHeap() {
#if defined(__GLIBC__)
  const auto t0 = std::chrono::steady_clock::now();
  malloc_trim(0);
  g_trims.fetch_add(1, std::memory_order_release);
  return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
#else
  return 0.0;
#endif
}

}  // namespace og::platform
