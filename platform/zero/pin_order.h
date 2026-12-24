#pragma once
// v0.99.10.3: the order the pages of one pinned set are taken in when the
// limit cannot take them all (mem_pin.cpp, MemPin::rebalance()). The set's
// ranges as the caller listed them: Engine::pinPatch() lists the patch
// object, then the objects holding its material, then the material. Until
// v0.99.10.2 a set was taken in address order, so a patch with more material
// than the limit (cello at 8 MiB, 24 MB of samples) could leave its own
// object out, and the audio thread reads it every block. Header only, so the
// PC tests can check it.

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

namespace og::zero {

using PageRange = std::pair<uintptr_t, uintptr_t>;

// `given` rounded out to whole pages, sorted, the ones sharing a page merged
// (as a page is pinned once); each with the place in `given` of the first
// range it holds (the lower, the sooner it is pinned).
inline std::vector<std::pair<PageRange, uint32_t>> rangesInOrder(const std::vector<PageRange>& given, uintptr_t page) {
  std::vector<std::pair<PageRange, uint32_t>> r;
  r.reserve(given.size());
  for (size_t i = 0; i < given.size(); ++i) {
    const uintptr_t b = given[i].first & ~(page - 1);
    const uintptr_t e = (given[i].second + page - 1) & ~(page - 1);
    if (e > b) r.push_back({{b, e}, static_cast<uint32_t>(i)});
  }
  std::sort(r.begin(), r.end());
  std::vector<std::pair<PageRange, uint32_t>> out;
  for (const auto& x : r) {
    if (!out.empty() && x.first.first < out.back().first.second) {
      out.back().first.second = std::max(out.back().first.second, x.first.second);
      out.back().second = std::min(out.back().second, x.second);
    } else {
      out.push_back(x);
    }
  }
  return out;
}

}  // namespace og::zero
