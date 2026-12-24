// Pure memory-lock planning helpers shared between memlock.cpp and PC tests.
// Header-only (no Linux headers), so the unit tests can check lock priority,
// pin exclusion, overlap deduplication, and 8 MiB budget allocation directly.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace og::zero {

// Lock priority order when io_uring pins are active (lower rank first):
//   0. audio code that pins could not take
//   1. audio data that pins could not take
//   2. libasound's code (called every period / on recover)
//   3. libc range covering functions the audio thread calls
//   4. other heap that pins could not take
//   5. og_zero's remaining code (UI, etc.)
//   6. remaining libraries (libm, rest of libc, ld-linux)
namespace LockRank {
inline constexpr int kAudioCode = 0;
inline constexpr int kAudioData = 1;
inline constexpr int kLibasound = 2;
inline constexpr int kLibcAudio = 3;
inline constexpr int kOtherHeap = 4;
inline constexpr int kProgramCode = 5;
inline constexpr int kOtherLibraries = 6;
}  // namespace LockRank

struct LockItem {
  uintptr_t lo = 0, hi = 0;
  int rank = 0;           // LockRank::*
  const char* what = "";  // label in LockReport
};

using LockSpan = std::pair<uintptr_t, uintptr_t>;

// Sorted, non-empty, merged half-open ranges [lo, hi).
inline std::vector<LockSpan> mergeLockSpans(std::vector<LockSpan> v) {
  std::sort(v.begin(), v.end());
  std::vector<LockSpan> out;
  for (const LockSpan& x : v) {
    if (x.second <= x.first) continue;
    if (!out.empty() && x.first <= out.back().second)
      out.back().second = std::max(out.back().second, x.second);
    else
      out.push_back(x);
  }
  return out;
}

// `a` minus `cut` (both sorted and merged).
inline std::vector<LockSpan> subtractLockSpans(const std::vector<LockSpan>& a, const std::vector<LockSpan>& cut) {
  std::vector<LockSpan> out;
  size_t j = 0;
  for (LockSpan x : a) {
    while (j < cut.size() && cut[j].second <= x.first) ++j;
    size_t k = j;
    while (x.first < x.second && k < cut.size() && cut[k].first < x.second) {
      if (cut[k].first > x.first) out.emplace_back(x.first, cut[k].first);
      x.first = std::max(x.first, cut[k].second);
      ++k;
    }
    if (x.first < x.second) out.push_back(x);
  }
  return out;
}

inline size_t lockSpanBytes(const std::vector<LockSpan>& v) {
  size_t n = 0;
  for (const LockSpan& x : v) n += x.second - x.first;
  return n;
}

struct PlannedLocks {
  std::vector<LockSpan> want;                        // sorted, merged page ranges to lock
  std::vector<std::pair<std::string, size_t>> parts; // bytes locked per label
  std::vector<std::pair<std::string, size_t>> over;  // bytes skipped (over budget) per label
};

// Plans which unpinned page ranges to lock within `budget`, taking items in
// ascending `rank` order (preserving input order within a rank), each page at
// most once, in chunks of at most `chunkBytes`.
inline PlannedLocks planMemoryLocks(std::vector<LockItem> items, const std::vector<LockSpan>& pinned,
                                    size_t budget, uintptr_t page, size_t chunkBytes = 256 * 1024) {
  PlannedLocks out;
  if (page == 0 || chunkBytes == 0) return out;
  std::stable_sort(items.begin(), items.end(), [](const LockItem& a, const LockItem& b) { return a.rank < b.rank; });

  const auto down = [page](uintptr_t a) { return a & ~(page - 1); };
  const auto up = [page](uintptr_t a) { return (a + page - 1) & ~(page - 1); };

  std::vector<LockSpan> taken;
  taken.reserve(pinned.size());
  for (const auto& p : pinned)
    if (p.second > p.first) taken.emplace_back(down(p.first), up(p.second));
  taken = mergeLockSpans(std::move(taken));

  struct Want {
    LockSpan span;
    const char* what;
  };
  std::vector<Want> order;
  for (const LockItem& it : items) {
    if (it.hi <= it.lo) continue;
    const std::vector<LockSpan> own = subtractLockSpans(mergeLockSpans({{down(it.lo), up(it.hi)}}), taken);
    for (const LockSpan& x : own)
      for (uintptr_t b = x.first; b < x.second; b += chunkBytes)
        order.push_back({{b, std::min<uintptr_t>(x.second, b + chunkBytes)}, it.what});
    taken.insert(taken.end(), own.begin(), own.end());
    taken = mergeLockSpans(std::move(taken));
  }

  size_t used = 0;
  auto add = [](std::vector<std::pair<std::string, size_t>>& v, const char* what, size_t n) {
    for (auto& p : v)
      if (p.first == what) {
        p.second += n;
        return;
      }
    v.emplace_back(what, n);
  };
  for (const Want& w : order) {
    const size_t len = w.span.second - w.span.first;
    const size_t room = budget > used ? ((budget - used) & ~static_cast<size_t>(page - 1)) : 0;
    if (room == 0) {
      add(out.over, w.what, len);
      continue;
    }
    if (len > room) {
      used += room;
      out.want.emplace_back(w.span.first, w.span.first + room);
      add(out.parts, w.what, room);
      add(out.over, w.what, len - room);
      continue;
    }
    used += len;
    out.want.push_back(w.span);
    add(out.parts, w.what, len);
  }
  out.want = mergeLockSpans(std::move(out.want));
  return out;
}

}  // namespace og::zero
