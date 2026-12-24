// Counts heap allocations made on the current thread while a guard is
// active. Used to verify that process() never allocates (SPEC 4.3).
#pragma once

#include <cstddef>

namespace ogtest {

struct AllocGuard {
  AllocGuard();
  ~AllocGuard();
  size_t count() const;
};

}  // namespace ogtest
