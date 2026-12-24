#include "mem_pin.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>

#include <link.h>
#include <linux/io_uring.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>

#include "memlock_elf.h"
#include "pin_order.h"

namespace og::zero {

namespace {

constexpr int kSlots = 4096;
// Kept free under the limit: the perf ring of --fault-trace is counted
// against the same limit once pins are there (with the pinned bytes).
constexpr size_t kReserve = 512 * 1024;

uintptr_t pageSize() {
  static const uintptr_t p = static_cast<uintptr_t>(sysconf(_SC_PAGESIZE));
  return p;
}
uintptr_t pageDown(uintptr_t a) { return a & ~(pageSize() - 1); }
uintptr_t pageUp(uintptr_t a) { return (a + pageSize() - 1) & ~(pageSize() - 1); }

std::string mb(size_t bytes) {
  char b[32];
  std::snprintf(b, sizeof b, "%.1f", static_cast<double>(bytes) / (1024.0 * 1024.0));
  return b;
}

// Page-aligned, sorted, the ones sharing a page merged (a page is pinned once).
std::vector<std::pair<uintptr_t, uintptr_t>> normalize(std::vector<std::pair<uintptr_t, uintptr_t>> r) {
  for (auto& x : r) x = {pageDown(x.first), pageUp(x.second)};
  r.erase(std::remove_if(r.begin(), r.end(), [](const auto& x) { return x.second <= x.first; }), r.end());
  std::sort(r.begin(), r.end());
  std::vector<std::pair<uintptr_t, uintptr_t>> out;
  for (const auto& x : r) {
    if (!out.empty() && x.first < out.back().second)
      out.back().second = std::max(out.back().second, x.second);
    else
      out.push_back(x);
  }
  return out;
}

// `a` minus every range of `cut` (both sorted).
std::vector<std::pair<uintptr_t, uintptr_t>> subtract(const std::vector<std::pair<uintptr_t, uintptr_t>>& a,
                                                       const std::vector<std::pair<uintptr_t, uintptr_t>>& cut) {
  std::vector<std::pair<uintptr_t, uintptr_t>> out;
  for (auto x : a) {
    for (const auto& c : cut) {
      if (c.second <= x.first || c.first >= x.second) continue;
      if (c.first > x.first) out.emplace_back(x.first, c.first);
      x.first = std::max(x.first, c.second);
      if (x.first >= x.second) break;
    }
    if (x.first < x.second) out.push_back(x);
  }
  return out;
}

std::vector<std::pair<uintptr_t, uintptr_t>> heapMappings() {
  std::vector<std::pair<uintptr_t, uintptr_t>> out;
  std::ifstream f("/proc/self/maps");
  std::string line;
  while (std::getline(f, line)) {
    if (line.size() < 6 || line.compare(line.size() - 6, 6, "[heap]") != 0) continue;
    unsigned long lo = 0, hi = 0;
    if (std::sscanf(line.c_str(), "%lx-%lx", &lo, &hi) == 2) out.emplace_back(lo, hi);
  }
  return normalize(out);
}

struct ProgramRanges {
  std::vector<std::pair<uintptr_t, uintptr_t>> relro, data;
};

int collectProgram(dl_phdr_info* info, size_t, void* arg) {
  auto* out = static_cast<ProgramRanges*>(arg);
  const bool program = !info->dlpi_name || !info->dlpi_name[0];
  if (!program) {
    const char* s = std::strrchr(info->dlpi_name, '/');
    if (memlockLibraryRank(s ? s + 1 : info->dlpi_name) < 0) return 0;
  }
  uintptr_t rb = 0, re = 0;
  for (int i = 0; i < info->dlpi_phnum; ++i) {
    const ElfW(Phdr)& ph = info->dlpi_phdr[i];
    if (ph.p_type != PT_GNU_RELRO || ph.p_memsz == 0) continue;
    // As the loader protects it: from the page holding its start to the page
    // boundary below its end.
    rb = pageDown(info->dlpi_addr + ph.p_vaddr);
    re = pageDown(info->dlpi_addr + ph.p_vaddr + ph.p_memsz);
    if (re > rb) out->relro.emplace_back(rb, re);
  }
  for (int i = 0; i < info->dlpi_phnum; ++i) {
    const ElfW(Phdr)& ph = info->dlpi_phdr[i];
    if (ph.p_type != PT_LOAD || ph.p_memsz == 0 || !(ph.p_flags & PF_W)) continue;
    uintptr_t b = pageDown(info->dlpi_addr + ph.p_vaddr);
    const uintptr_t e = pageUp(info->dlpi_addr + ph.p_vaddr + ph.p_memsz);
    if (re > rb && rb <= b && re > b) b = re;  // the RELRO part comes first in the segment
    if (e > b) out->data.emplace_back(b, e);
  }
  return 0;
}

}  // namespace

bool MemPin::open(size_t limit, std::string* why) {
  close();
  io_uring_params p;
  std::memset(&p, 0, sizeof p);
  const long fd = syscall(__NR_io_uring_setup, 1, &p);
  if (fd < 0) {
    if (why) *why = std::string("io_uring_setup: ") + std::strerror(errno);
    return false;
  }
  io_uring_rsrc_register rr;
  std::memset(&rr, 0, sizeof rr);
  rr.nr = kSlots;
  rr.flags = IORING_RSRC_REGISTER_SPARSE;
  if (syscall(__NR_io_uring_register, static_cast<int>(fd), IORING_REGISTER_BUFFERS2, &rr, sizeof rr) < 0) {
    if (why) *why = std::string("buffer table: ") + std::strerror(errno);
    ::close(static_cast<int>(fd));
    return false;
  }
  fd_ = static_cast<int>(fd);
  limit_ = limit > kReserve ? limit - kReserve : 0;
  freeSlots_.clear();
  for (int s = kSlots - 1; s >= 0; --s) freeSlots_.push_back(s);
  return true;
}

void MemPin::close() {
  if (fd_ >= 0) ::close(fd_);  // every pin goes with the ring
  fd_ = -1;
  pinned_ = 0;
  keys_.clear();
  owners_.clear();
  freeSlots_.clear();
}

int MemPin::registerSlot(int slot, uintptr_t b, uintptr_t e, int prot) {
  iovec v{reinterpret_cast<void*>(b), e - b};
  io_uring_rsrc_update2 up;
  std::memset(&up, 0, sizeof up);
  up.offset = static_cast<uint32_t>(slot);
  up.data = reinterpret_cast<uint64_t>(&v);
  up.nr = 1;
  // A pin is a write pin: read-only pages (RELRO) and code (v0.99.10) are
  // writable for the moment; code stays executable (other threads run it).
  if (prot && b != e && mprotect(reinterpret_cast<void*>(b), e - b, prot | PROT_WRITE) != 0) return -errno;
  const long r = syscall(__NR_io_uring_register, fd_, IORING_REGISTER_BUFFERS_UPDATE, &up, sizeof up);
  const int err = r < 0 ? errno : 0;
  if (prot && b != e) mprotect(reinterpret_cast<void*>(b), e - b, prot);
  return r < 0 ? -err : 0;
}

void MemPin::note(const std::string& line) { log_.push_back(line); }

std::vector<std::string> MemPin::takeLog() {
  std::vector<std::string> out;
  out.swap(log_);
  return out;
}

void MemPin::addOwner(const void* owner, const std::vector<std::pair<uintptr_t, uintptr_t>>& ranges, int cls, int prot) {
  Owner& o = owners_[owner];
  const uint64_t seq = ++seq_;
  // v0.99.10.3 (pin_order.h): each range with its place in `ranges`.
  for (const auto& [r, ord] : rangesInOrder(ranges, pageSize())) {
    auto it = keys_.find(r);
    if (it == keys_.end()) {
      Key k;
      k.cls = cls;
      k.seq = seq;
      k.ord = ord;
      k.prot = prot;
      it = keys_.emplace(r, k).first;
    }
    Key& k = it->second;
    ++k.refs;
    k.cls = std::min(k.cls, cls);
    if (seq >= k.seq) k.ord = ord;  // the newest set's place
    k.seq = std::max(k.seq, seq);
    o.keys.push_back(r);
  }
}

void MemPin::dropOwner(const void* owner) {
  auto o = owners_.find(owner);
  if (o == owners_.end()) return;
  for (const auto& r : o->second.keys) {
    auto it = keys_.find(r);
    if (it == keys_.end()) continue;
    Key& k = it->second;
    if (--k.refs > 0) continue;
    if (k.slot >= 0) {
      registerSlot(k.slot, 0, 0, 0);  // the slot empty: the pages are let go
      freeSlots_.push_back(k.slot);
      pinned_ -= r.second - r.first;
    }
    keys_.erase(it);
  }
  owners_.erase(o);
}

void MemPin::pin(const void* owner, const og::MemRanges& ranges, og::PinClass cls) {
  if (fd_ < 0) return;
  dropOwner(owner);
  std::vector<std::pair<uintptr_t, uintptr_t>> r;
  r.reserve(ranges.size());
  for (const auto& x : ranges)
    if (x.first && x.second) r.emplace_back(reinterpret_cast<uintptr_t>(x.first), reinterpret_cast<uintptr_t>(x.first) + x.second);
  addOwner(owner, r, static_cast<int>(cls), 0);
  rebalance();
}

void MemPin::unpin(const void* owner) {
  if (fd_ < 0) return;
  dropOwner(owner);
  rebalance();
}

void MemPin::pinProgram() {
  if (fd_ < 0) return;
  ProgramRanges pr;
  dl_iterate_phdr(collectProgram, &pr);
  dropOwner(&programOwner_);
  addOwner(&programOwner_, pr.relro, static_cast<int>(og::PinClass::Program), PROT_READ);
  addOwner(&programOwner_, pr.data, static_cast<int>(og::PinClass::Program), 0);
  rebalance();
}

void MemPin::pinCode(const og::MemRanges& ranges) {
  if (fd_ < 0) return;
  dropOwner(&codeOwner_);
  std::vector<std::pair<uintptr_t, uintptr_t>> r;
  for (const auto& x : ranges)
    if (x.first && x.second) r.emplace_back(reinterpret_cast<uintptr_t>(x.first), reinterpret_cast<uintptr_t>(x.first) + x.second);
  addOwner(&codeOwner_, r, static_cast<int>(og::PinClass::Code), PROT_READ | PROT_EXEC);
  rebalance();
}

namespace {

// The pages of `ranges` in memory now, as runs. Pinning a page that
// malloc_trim() gave back would bring it back.
std::vector<std::pair<uintptr_t, uintptr_t>> residentRuns(const std::vector<std::pair<uintptr_t, uintptr_t>>& ranges) {
  std::vector<std::pair<uintptr_t, uintptr_t>> runs;
  std::vector<unsigned char> vec;
  for (const auto& r : ranges) {
    const size_t pages = (r.second - r.first) / pageSize();
    vec.assign(pages, 0);
    if (mincore(reinterpret_cast<void*>(r.first), r.second - r.first, vec.data()) != 0) continue;
    size_t i = 0;
    while (i < pages) {
      while (i < pages && !(vec[i] & 1)) ++i;
      const size_t s = i;
      while (i < pages && (vec[i] & 1)) ++i;
      if (i > s) runs.emplace_back(r.first + s * pageSize(), r.first + i * pageSize());
    }
  }
  return runs;
}

// v0.99.10: the writable part of the arena holding `at`: the mapping that
// holds it, cut to the 64 MiB the arena may span (glibc aligns a thread
// arena's heap to HEAP_MAX_SIZE, 64 MiB on 64-bit: a neighbouring mapping
// with the same rights may be merged with it in /proc/self/maps). Empty when
// `at` is in [heap] or not mapped writable.
std::pair<uintptr_t, uintptr_t> arenaOf(uintptr_t at) {
  constexpr uintptr_t kArenaMax = uintptr_t{64} << 20;
  std::ifstream f("/proc/self/maps");
  std::string line;
  while (std::getline(f, line)) {
    unsigned long lo = 0, hi = 0;
    char perms[8] = {0};
    if (std::sscanf(line.c_str(), "%lx-%lx %7s", &lo, &hi, perms) != 3) continue;
    if (at < lo || at >= hi) continue;
    if (perms[0] != 'r' || perms[1] != 'w') return {0, 0};
    if (line.size() >= 6 && line.compare(line.size() - 6, 6, "[heap]") == 0) return {0, 0};
    const uintptr_t base = at & ~(kArenaMax - 1);
    return {std::max<uintptr_t>(lo, base), std::min<uintptr_t>(hi, base + kArenaMax)};
  }
  return {0, 0};
}

}  // namespace

void MemPin::pinHeapNow(og::PinClass cls) {
  if (fd_ < 0) return;
  heapClass_ = static_cast<int>(cls);
  heapExtent_ = heapMappings();
  refreshHeap();
}

bool MemPin::pinAudioHeap(const void* probe) {
  if (fd_ < 0) return false;
  dropOwner(&audioHeapOwner_);
  audioHeapAt_ = 0;
  audioHeapBytes_ = 0;
  const auto at = reinterpret_cast<uintptr_t>(probe);
  if (!at || arenaOf(at).first == 0) {
    rebalance();
    return false;
  }
  audioHeapAt_ = at;
  refreshAudioHeap();
  return true;
}

void MemPin::refreshAudioHeap() {
  if (fd_ < 0 || !audioHeapAt_) return;
  dropOwner(&audioHeapOwner_);
  // As the arena is now (it may have grown), less what other sets pin.
  const auto a = arenaOf(audioHeapAt_);
  std::vector<std::pair<uintptr_t, uintptr_t>> now;
  if (a.second > a.first) now.push_back(a);
  std::vector<std::pair<uintptr_t, uintptr_t>> others;
  for (const auto& k : keys_) others.push_back(k.first);
  const auto runs = residentRuns(subtract(normalize(now), normalize(others)));
  audioHeapBytes_ = 0;
  for (const auto& r : runs) audioHeapBytes_ += r.second - r.first;
  addOwner(&audioHeapOwner_, runs, static_cast<int>(og::PinClass::Heap), 0);
  rebalance();
}

void MemPin::refreshHeap() {
  refreshAudioHeap();  // v0.99.10 (malloc_trim() trims every arena)
  if (fd_ < 0 || heapExtent_.empty()) return;
  dropOwner(&heapOwner_);
  // The extent as it still is, less what other sets pin (each page once).
  std::vector<std::pair<uintptr_t, uintptr_t>> now;
  const auto maps = heapMappings();
  for (const auto& a : heapExtent_)
    for (const auto& m : maps) {
      const uintptr_t b = std::max(a.first, m.first), e = std::min(a.second, m.second);
      if (b < e) now.emplace_back(b, e);
    }
  std::vector<std::pair<uintptr_t, uintptr_t>> others;
  for (const auto& k : keys_) others.push_back(k.first);
  now = subtract(normalize(now), normalize(others));
  addOwner(&heapOwner_, residentRuns(now), heapClass_, 0);
  rebalance();
}

void MemPin::rebalance() {
  if (fd_ < 0) return;
  ++revision_;
  // In class order, the newest set first, a set's ranges in the order they
  // were given (v0.99.10.3; before, in address order); each range while it fits.
  std::vector<std::map<std::pair<uintptr_t, uintptr_t>, Key>::iterator> order;
  order.reserve(keys_.size());
  for (auto it = keys_.begin(); it != keys_.end(); ++it) order.push_back(it);
  std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) {
    if (a->second.cls != b->second.cls) return a->second.cls < b->second.cls;
    if (a->second.seq != b->second.seq) return a->second.seq > b->second.seq;
    if (a->second.ord != b->second.ord) return a->second.ord < b->second.ord;
    return a->first < b->first;
  });
  std::set<std::pair<uintptr_t, uintptr_t>> want;
  size_t used = 0;
  for (const auto& it : order) {
    const size_t len = it->first.second - it->first.first;
    if (it->second.failed || used + len > limit_) continue;
    used += len;
    want.insert(it->first);
  }
  // Let go first (room for the rest), then pin.
  for (auto& [r, k] : keys_) {
    if (k.slot < 0 || want.count(r)) continue;
    registerSlot(k.slot, 0, 0, false);
    freeSlots_.push_back(k.slot);
    k.slot = -1;
    pinned_ -= r.second - r.first;
  }
  std::set<std::pair<int, int>> told;  // (class, errno) said once per call
  for (const auto& it : order) {
    Key& k = it->second;
    if (k.slot >= 0 || !want.count(it->first)) continue;
    const size_t len = it->first.second - it->first.first;
    int err = ENOSPC;
    if (!freeSlots_.empty()) {
      const int slot = freeSlots_.back();
      const int r = registerSlot(slot, it->first.first, it->first.second, k.prot);
      if (r == 0) {
        freeSlots_.pop_back();
        k.slot = slot;
        pinned_ += len;
        continue;
      }
      err = -r;
    }
    k.failed = err;
    if (told.insert({k.cls, err}).second)
      note(std::string("could not pin ") + og::pinClassName(static_cast<og::PinClass>(k.cls)) + " " + mb(len) + " MB at 0x" +
           [&] {
             char h[32];
             std::snprintf(h, sizeof h, "%lx", static_cast<unsigned long>(it->first.first));
             return std::string(h);
           }() +
           " (" + (err == ENOSPC ? std::string("buffer table full") : std::strerror(err)) + "); it stays unpinned");
  }
  // What stays unpinned, said when it changes.
  size_t over[og::kPinClassCount] = {}, bad[og::kPinClassCount] = {};
  for (const auto& [r, k] : keys_) {
    if (k.slot >= 0) continue;
    (k.failed ? bad : over)[k.cls] += r.second - r.first;
  }
  std::string s;
  for (int c = 0; c < og::kPinClassCount; ++c) {
    if (over[c] >= 64 * 1024)
      s += (s.empty() ? "" : ", ") + std::string(og::pinClassName(static_cast<og::PinClass>(c))) + " " + mb(over[c]) + " MB (over the limit)";
    if (bad[c])
      s += (s.empty() ? "" : ", ") + std::string(og::pinClassName(static_cast<og::PinClass>(c))) + " " + mb(bad[c]) + " MB (failed)";
  }
  if (s != lastShort_) {
    lastShort_ = s;
    note(s.empty() ? "everything asked is pinned (" + mb(pinned_) + " MB)" : "not pinned: " + s);
  }
}

size_t MemPin::wantedBytes() const {
  size_t n = 0;
  for (const auto& k : keys_) n += k.first.second - k.first.first;
  return n;
}

std::string MemPin::summary() const {
  if (fd_ < 0) return "not pinned (io_uring not open)";
  size_t got[og::kPinClassCount] = {}, all[og::kPinClassCount] = {};
  for (const auto& [r, k] : keys_) {
    all[k.cls] += r.second - r.first;
    if (k.slot >= 0) got[k.cls] += r.second - r.first;
  }
  std::string s = "pinned " + mb(pinned_) + " of " + mb(limit_) + " MB:";
  std::string missing;
  bool first = true;
  for (int c = 0; c < og::kPinClassCount; ++c) {
    if (!all[c]) continue;
    s += std::string(first ? " " : ", ") + og::pinClassName(static_cast<og::PinClass>(c)) + " " + mb(got[c]);
    if (got[c] != all[c]) s += "/" + mb(all[c]);
    first = false;
    if (got[c] != all[c])
      missing += (missing.empty() ? "" : ", ") + std::string(og::pinClassName(static_cast<og::PinClass>(c))) + " " + mb(all[c] - got[c]) + " MB";
  }
  s += missing.empty() ? "; everything asked" : "; not pinned: " + missing;
  return s;
}

std::vector<std::pair<uintptr_t, uintptr_t>> MemPin::pinnedRanges() const {
  std::vector<std::pair<uintptr_t, uintptr_t>> out;
  for (const auto& [r, k] : keys_)
    if (k.slot >= 0) out.push_back(r);
  return out;
}

std::vector<MemPin::Unpinned> MemPin::unpinnedRanges() const {
  std::vector<Unpinned> out;
  for (const auto& [r, k] : keys_)
    if (k.slot < 0) out.push_back(Unpinned{r.first, r.second, static_cast<og::PinClass>(k.cls)});
  return out;
}

bool MemPin::isPinned(uint64_t addr) const {
  for (const auto& [r, k] : keys_)
    if (k.slot >= 0 && addr >= r.first && addr < r.second) return true;
  return false;
}

}  // namespace og::zero
