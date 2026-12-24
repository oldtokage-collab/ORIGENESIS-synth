#include "memlock.h"
#include "memlock_elf.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include <dlfcn.h>
#include <link.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>

namespace og::zero {

namespace {

struct Range {
  std::string object;  // "og_zero", "libc.so.6", ...
  uintptr_t begin = 0, end = 0;
  int rank = 0;        // lower first
};

std::string baseName(const char* path) {
  const char* s = std::strrchr(path, '/');
  return s ? s + 1 : path;
}

int collect(dl_phdr_info* info, size_t, void* data) {
  auto* out = static_cast<std::vector<Range>*>(data);
  const bool program = !info->dlpi_name || !info->dlpi_name[0];
  const std::string name = program ? "og_zero" : baseName(info->dlpi_name);
  const int rank = program ? 0 : memlockLibraryRank(name);
  if (rank < 0) return 0;
  const uintptr_t page = static_cast<uintptr_t>(sysconf(_SC_PAGESIZE));
  for (int i = 0; i < info->dlpi_phnum; ++i) {
    const ElfW(Phdr)& ph = info->dlpi_phdr[i];
    if (ph.p_type != PT_LOAD || ph.p_memsz == 0) continue;
    const bool code = (ph.p_flags & PF_X) != 0;
    if (!program && !code) continue;  // of a library only its code
    // v0.98.12.1: skip trailing C++ unwind tables (.eh_frame*, .gcc_except_table)
    // in og_zero's executable segment; the audio thread never throws.
    size_t memsz = ph.p_memsz;
    if (program && code)
      memsz = static_cast<size_t>(trimElfUnwindTailFile("/proc/self/exe", ph.p_vaddr, ph.p_memsz));
    Range r;
    r.object = name;
    r.begin = (info->dlpi_addr + ph.p_vaddr) & ~(page - 1);
    r.end = (info->dlpi_addr + ph.p_vaddr + memsz + page - 1) & ~(page - 1);
    r.rank = rank * 2 + (code ? 0 : 1);  // og_zero: code, then its data
    out->push_back(r);
  }
  return 0;
}

std::string mb(size_t bytes) {
  char b[32];
  std::snprintf(b, sizeof b, "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
  return b;
}

}  // namespace

LockReport lockProgramMemory() {
  LockReport rep;
  rlimit rl{};
  if (getrlimit(RLIMIT_MEMLOCK, &rl) == 0) rep.limit = rl.rlim_cur == RLIM_INFINITY ? SIZE_MAX : static_cast<size_t>(rl.rlim_cur);
  std::vector<Range> ranges;
  dl_iterate_phdr(collect, &ranges);
  std::stable_sort(ranges.begin(), ranges.end(), [](const Range& a, const Range& b) { return a.rank < b.rank; });
  // Room left for the audio thread's stack and what ALSA may lock itself.
  const size_t reserve = 512 * 1024;
  std::vector<std::pair<std::string, size_t>> done;
  for (const Range& r : ranges) {
    const size_t len = r.end - r.begin;
    if (rep.locked + len + reserve > rep.limit) {
      rep.skipped += (rep.skipped.empty() ? "" : ", ") + r.object + " " + mb(len) + " (over the limit)";
      continue;
    }
    if (mlock(reinterpret_cast<void*>(r.begin), len) != 0) {
      rep.skipped += (rep.skipped.empty() ? "" : ", ") + r.object + " " + mb(len) + " (" + std::strerror(errno) + ")";
      continue;
    }
    rep.locked += len;
    auto it = std::find_if(done.begin(), done.end(), [&](const auto& d) { return d.first == r.object; });
    if (it == done.end())
      done.emplace_back(r.object, len);
    else
      it->second += len;
  }
  for (const auto& d : done) rep.parts += (rep.parts.empty() ? "" : ", ") + d.first + " " + mb(d.second);
  return rep;
}

void EngineLock::lock(const std::vector<std::pair<const void*, size_t>>& ranges, LockReport& rep) {
  const uintptr_t page = static_cast<uintptr_t>(sysconf(_SC_PAGESIZE));
  const size_t reserve = 512 * 1024;  // as lockProgramMemory()
  size_t added = 0, over = 0, failed = 0;
  int err = 0;
  for (const auto& r : ranges) {
    if (!r.first || r.second == 0) continue;
    const uintptr_t b = reinterpret_cast<uintptr_t>(r.first) & ~(page - 1);
    const uintptr_t e = (reinterpret_cast<uintptr_t>(r.first) + r.second + page - 1) & ~(page - 1);
    bool inside = false;
    for (const auto& d : done_)
      if (b >= d.first && e <= d.second) inside = true;
    if (inside) continue;
    const size_t len = e - b;
    if (rep.locked + len + reserve > rep.limit) {
      over += len;
      continue;
    }
    if (mlock(reinterpret_cast<void*>(b), len) != 0) {
      failed += len;
      err = errno;
      continue;
    }
    done_.emplace_back(b, e);
    rep.locked += len;
    locked_ += len;
    added += len;
  }
  if (added) rep.parts += (rep.parts.empty() ? "" : ", ") + std::string("engine ") + mb(added);
  if (over) rep.skipped += (rep.skipped.empty() ? "" : ", ") + std::string("engine ") + mb(over) + " (over the limit)";
  if (failed) rep.skipped += (rep.skipped.empty() ? "" : ", ") + std::string("engine ") + mb(failed) + " (" + std::strerror(err) + ")";
}

namespace {

// libc functions called on the audio thread directly (getrusage in
// audio_alsa.cpp) or through libasound (snd_pcm_writei / readi / wait /
// recover). memcpy/memmove/memset/memcmp/clock_gettime/__errno_location are
// pinned by code_pin.cpp (and fall back to LockRank::kAudioCode if unpinned).
// __pthread_register_cancel shares a page with glibc 2.41's internal
// cancellable syscall wrapper called by poll and clock_nanosleep.
const char* const kLibcAudioFunctions[] = {
    "poll",
    "__poll_chk",
    "ioctl",
    "getrusage",
    "pthread_mutex_lock",
    "pthread_mutex_unlock",
    "pthread_mutex_trylock",
    "clock_nanosleep",
    "nanosleep",
    "usleep",
    "__pthread_register_cancel",
};

// Contiguous page range [lo, hi) inside libc's executable segment [segBegin,
// segEnd) spanning all resolved kLibcAudioFunctions.
LockSpan libcAudioLockRange(uintptr_t segBegin, uintptr_t segEnd, uintptr_t page, size_t* outFound, size_t* outTotal) {
  const auto down = [page](uintptr_t a) { return a & ~(page - 1); };
  const auto up = [page](uintptr_t a) { return (a + page - 1) & ~(page - 1); };
  uintptr_t lo = 0, hi = 0;
  size_t found = 0;
  constexpr size_t kTotal = sizeof(kLibcAudioFunctions) / sizeof(kLibcAudioFunctions[0]);
  for (const char* fn : kLibcAudioFunctions) {
    void* a = dlsym(RTLD_DEFAULT, fn);
    if (!a) continue;
    const uintptr_t at = reinterpret_cast<uintptr_t>(a);
    if (at < segBegin || at >= segEnd) continue;
    size_t len = 2048;
    Dl_info info;
    void* extra = nullptr;
    if (dladdr1(a, &info, &extra, RTLD_DL_SYMENT) && extra && info.dli_saddr == a) {
      const auto* sym = static_cast<const ElfW(Sym)*>(extra);
      if (sym->st_size) len = std::max<size_t>(sym->st_size, 256);
    }
    const uintptr_t b = std::max(down(at), segBegin);
    const uintptr_t e = std::min(up(at + len), segEnd);
    if (e <= b) continue;
    ++found;
    if (hi == 0) {
      lo = b;
      hi = e;
    } else {
      lo = std::min(lo, b);
      hi = std::max(hi, e);
    }
  }
  if (outFound) *outFound = found;
  if (outTotal) *outTotal = kTotal;
  return {lo, hi};
}

}  // namespace

void programLockItems(std::vector<LockItem>& out, std::string* libcAudioDesc) {
  std::vector<Range> ranges;
  dl_iterate_phdr(collect, &ranges);
  std::stable_sort(ranges.begin(), ranges.end(), [](const Range& a, const Range& b) { return a.rank < b.rank; });
  const uintptr_t page = static_cast<uintptr_t>(sysconf(_SC_PAGESIZE));
  for (const Range& r : ranges) {
    // og_zero's data (RELRO, .data, .bss) is pinned with the program (mem_pin.h).
    if (r.rank == 1) continue;
    if (r.rank == 0) {
      out.push_back(LockItem{r.begin, r.end, LockRank::kProgramCode, "og_zero"});
    } else if (r.object.rfind("libasound.so", 0) == 0) {
      out.push_back(LockItem{r.begin, r.end, LockRank::kLibasound, "libasound"});
    } else {
      if (r.object.rfind("libc.so", 0) == 0) {
        size_t found = 0, total = 0;
        const LockSpan hot = libcAudioLockRange(r.begin, r.end, page, &found, &total);
        if (hot.second > hot.first) out.push_back(LockItem{hot.first, hot.second, LockRank::kLibcAudio, "libc audio"});
        if (libcAudioDesc) {
          char b[128];
          if (hot.second > hot.first)
            std::snprintf(b, sizeof b, "libc audio range: +0x%lx..+0x%lx (%zu KiB, %zu/%zu functions resolved)",
                          static_cast<unsigned long>(hot.first - r.begin), static_cast<unsigned long>(hot.second - r.begin),
                          static_cast<size_t>((hot.second - hot.first) / 1024), found, total);
          else
            std::snprintf(b, sizeof b, "libc audio range: none (0/%zu functions resolved)", total);
          *libcAudioDesc = b;
        }
      }
      out.push_back(LockItem{r.begin, r.end, LockRank::kOtherLibraries, "libraries"});
    }
  }
}

void LockPlan::update(std::vector<LockItem> items, const std::vector<std::pair<uintptr_t, uintptr_t>>& pinned,
                      LockReport& rep) {
  rlimit rl{};
  if (getrlimit(RLIMIT_MEMLOCK, &rl) == 0) rep.limit = rl.rlim_cur == RLIM_INFINITY ? SIZE_MAX : static_cast<size_t>(rl.rlim_cur);
  const uintptr_t page = static_cast<uintptr_t>(sysconf(_SC_PAGESIZE));
  const size_t reserve = 512 * 1024;  // the audio thread's stack and what ALSA may lock (as lockProgramMemory())
  const size_t budget = rep.limit > reserve ? rep.limit - reserve : 0;
  const PlannedLocks plan = planMemoryLocks(std::move(items), pinned, budget, page);
  // Unlock first (room for the rest), then lock.
  for (const LockSpan& x : subtractLockSpans(have_, plan.want)) munlock(reinterpret_cast<void*>(x.first), x.second - x.first);
  std::vector<LockSpan> now = subtractLockSpans(have_, subtractLockSpans(have_, plan.want));
  size_t failed = 0;
  int err = 0;
  for (const LockSpan& x : subtractLockSpans(plan.want, have_)) {
    if (mlock(reinterpret_cast<void*>(x.first), x.second - x.first) == 0) {
      now.push_back(x);
    } else {
      failed += x.second - x.first;
      err = errno;
    }
  }
  have_ = mergeLockSpans(std::move(now));
  locked_ = lockSpanBytes(have_);
  rep.locked = locked_;
  rep.parts.clear();
  rep.skipped.clear();
  for (const auto& p : plan.parts) rep.parts += (rep.parts.empty() ? "" : ", ") + p.first + " " + mb(p.second);
  for (const auto& p : plan.over) rep.skipped += (rep.skipped.empty() ? "" : ", ") + p.first + " " + mb(p.second) + " (over the limit)";
  if (failed) rep.skipped += (rep.skipped.empty() ? "" : ", ") + mb(failed) + " (" + std::strerror(err) + ")";
}

bool lockThreadStack(size_t bytes, uintptr_t* outLo, size_t* outLen) {
  const uintptr_t page = static_cast<uintptr_t>(sysconf(_SC_PAGESIZE));
  volatile char here = 0;
  const uintptr_t top = (reinterpret_cast<uintptr_t>(&here) + page - 1) & ~(page - 1);
  const uintptr_t len = (bytes + page - 1) & ~(page - 1);
  if (outLo) *outLo = top - len;
  if (outLen) *outLen = static_cast<size_t>(len);
  // The pages below the current frame belong to this thread's stack mapping
  // (8 MB by default); mlock brings them in and keeps them.
  return mlock(reinterpret_cast<void*>(top - len), len) == 0;
}

}  // namespace og::zero
