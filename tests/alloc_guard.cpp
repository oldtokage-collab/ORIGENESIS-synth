#include "alloc_guard.h"

#include <cstdlib>
#include <new>

namespace {
thread_local bool tActive = false;
thread_local size_t tCount = 0;
}  // namespace

namespace ogtest {
AllocGuard::AllocGuard() {
  tCount = 0;
  tActive = true;
}
AllocGuard::~AllocGuard() { tActive = false; }
size_t AllocGuard::count() const { return tCount; }
}  // namespace ogtest

void* operator new(std::size_t n) {
  if (tActive) ++tCount;
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  if (tActive) ++tCount;
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
  if (p && tActive) ++tCount;
  std::free(p);
}
void operator delete[](void* p) noexcept {
  if (p && tActive) ++tCount;
  std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
  if (p && tActive) ++tCount;
  std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
  if (p && tActive) ++tCount;
  std::free(p);
}
