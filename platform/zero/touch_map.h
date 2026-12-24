// Measurement only (--touch-map, the rt-code-pin inventory): which pages of
// the program, its libraries, the heap and the anonymous memory a window of
// time touches, page by page. Every mapping of interest is cut into one
// mapping per resident page (MADV_DONTDUMP on every other piece: the contents
// stay as they are), the referenced bits are cleared (/proc/self/clear_refs),
// and after the window /proc/self/smaps tells, piece by piece, what was
// referenced. The kernel here has no soft-dirty tracking and no idle-page
// bitmap for a user, so this is the page-level view there is. With the other
// threads asleep (the caller sleeps through the window) it is what the audio
// thread touched.
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace og::zero {

class TouchMap {
 public:
  struct Range {
    std::string what;  // e.g. "engine.delay", "driver"
    uintptr_t lo = 0, hi = 0;
  };

  // Cuts the mappings and clears the referenced bits. Returns false (and
  // leaves the mappings as they were) if that cannot be done.
  bool begin(std::string* why);
  // Reads what was referenced, writes it to `path` (with `ranges`, so the
  // pages can be put down to what owns them) and puts the mappings back.
  // `summary` gets one line for the log.
  bool end(const std::string& path, const std::vector<Range>& ranges, double windowSeconds, std::string* summary);
  bool active() const { return !flagged_.empty() || begun_; }

 private:
  struct Mapping {
    uintptr_t lo = 0, hi = 0;
    std::string perms, path;
    uint64_t offset = 0;
  };
  std::vector<Mapping> maps_;
  std::vector<std::pair<uintptr_t, uintptr_t>> flagged_;  // pieces given MADV_DONTDUMP
  bool begun_ = false;
  void undo();
};

}  // namespace og::zero
