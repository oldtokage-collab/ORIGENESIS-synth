#include "block_log.h"

#include <algorithm>
#include <cinttypes>
#include <dirent.h>
#include <fstream>
#include <sstream>
#include <vector>

#include <sys/mman.h>
#include <unistd.h>

#include "core/engine.h"
#include "core/prepared_patch.h"
#include "system.h"

namespace og::zero {

namespace {

// /proc/meminfo in MB: MemAvailable, SwapTotal - SwapFree.
void memoryLeft(double& availMb, double& swapUsedMb) {
  std::ifstream f("/proc/meminfo");
  std::string key;
  long kb = 0, swapTotal = 0, swapFree = 0;
  availMb = swapUsedMb = -1.0;
  std::string unit;
  while (f >> key >> kb) {
    std::getline(f, unit);
    if (key == "MemAvailable:") availMb = static_cast<double>(kb) / 1024.0;
    if (key == "SwapTotal:") swapTotal = kb;
    if (key == "SwapFree:") swapFree = kb;
  }
  swapUsedMb = static_cast<double>(swapTotal - swapFree) / 1024.0;
}

// og_zero's memory in swap (kB), from /proc/self/smaps_rollup.
long processSwapKb() {
  std::ifstream f("/proc/self/smaps_rollup");
  std::string key;
  long kb = 0;
  std::string rest;
  while (f >> key >> kb) {
    std::getline(f, rest);
    if (key == "Swap:") return kb;
  }
  return -1;
}

// Of `ranges`, the kB not in memory (pages mincore() reports absent) and the kB in all.
void outOfMemory(const std::vector<std::pair<const void*, size_t>>& ranges, long& outKb, long& allKb) {
  const uintptr_t page = static_cast<uintptr_t>(sysconf(_SC_PAGESIZE));
  outKb = allKb = 0;
  std::vector<unsigned char> v;
  for (const auto& r : ranges) {
    const uintptr_t a = reinterpret_cast<uintptr_t>(r.first) & ~(page - 1);
    const uintptr_t b = (reinterpret_cast<uintptr_t>(r.first) + r.second + page - 1) & ~(page - 1);
    const size_t pages = (b - a) / page;
    v.assign(pages, 0);
    if (mincore(reinterpret_cast<void*>(a), b - a, v.data()) != 0) continue;
    for (unsigned char c : v)
      if (!(c & 1)) outKb += static_cast<long>(page / 1024);
    allKb += static_cast<long>(pages * page / 1024);
  }
}

long vmstat(const char* name) {
  std::ifstream f("/proc/vmstat");
  std::string key;
  long v = 0;
  while (f >> key >> v)
    if (key == name) return v;
  return -1;
}

// v0.99.5: all of /proc/vmstat.
std::map<std::string, long> vmstatAll() {
  std::map<std::string, long> m;
  std::ifstream f("/proc/vmstat");
  std::string key;
  long v = 0;
  while (f >> key >> v) m[key] = v;
  return m;
}

// v0.99.5: the pid of the kernel thread named `comm` (0: none).
int findKernelThread(const std::string& comm) {
  DIR* d = opendir("/proc");
  if (!d) return 0;
  int found = 0;
  while (dirent* e = readdir(d)) {
    const int pid = std::atoi(e->d_name);
    if (pid <= 0 || pid > 4096) continue;  // kernel threads start early
    std::ifstream f("/proc/" + std::string(e->d_name) + "/comm");
    std::string name;
    if (std::getline(f, name) && name == comm) {
      found = pid;
      break;
    }
  }
  closedir(d);
  return found;
}

// v0.99.5: the CPU time of a task in seconds (/proc/PID/schedstat, ns on the CPU).
double taskCpuSeconds(int pid) {
  if (pid <= 0) return 0.0;
  std::ifstream f("/proc/" + std::to_string(pid) + "/schedstat");
  unsigned long long ns = 0;
  f >> ns;
  return static_cast<double>(ns) * 1e-9;
}

// v0.99.5: og_zero's resident memory and its peak (kB, /proc/self/status).
void processRss(long& rssKb, long& hwmKb) {
  rssKb = hwmKb = -1;
  std::ifstream f("/proc/self/status");
  std::string line;
  while (std::getline(f, line)) {
    if (line.rfind("VmRSS:", 0) == 0) rssKb = std::atol(line.c_str() + 6);
    if (line.rfind("VmHWM:", 0) == 0) hwmKb = std::atol(line.c_str() + 6);
  }
}

struct MapLine {
  uint64_t start = 0, end = 0, offset = 0;
  std::string text, path;
};

std::vector<MapLine> readMaps() {
  std::vector<MapLine> v;
  std::ifstream f("/proc/self/maps");
  std::string line;
  while (std::getline(f, line)) {
    MapLine m;
    m.text = line;
    char perms[8] = {};
    unsigned long long a = 0, b = 0, off = 0;
    int pathAt = 0;
    if (std::sscanf(line.c_str(), "%llx-%llx %7s %llx %*s %*s %n", &a, &b, perms, &off, &pathAt) < 4) continue;
    m.start = a;
    m.end = b;
    m.offset = off;
    if (pathAt > 0 && static_cast<size_t>(pathAt) < line.size()) m.path = line.substr(static_cast<size_t>(pathAt));
    v.push_back(std::move(m));
  }
  return v;
}

const MapLine* findMap(const std::vector<MapLine>& maps, uint64_t a) {
  for (const MapLine& m : maps)
    if (a >= m.start && a < m.end) return &m;
  return nullptr;
}

bool inRanges(const std::vector<std::pair<const void*, size_t>>& ranges, uint64_t a) {
  for (const auto& r : ranges) {
    const uint64_t s = reinterpret_cast<uintptr_t>(r.first);
    if (a >= s && a < s + r.second) return true;
  }
  return false;
}

}  // namespace

bool BlockLog::open(const std::string& path, int audioCpu, double periodUs) {
  close();
  f_ = std::fopen(path.c_str(), "w");
  cpu_ = audioCpu < 0 ? 3 : audioCpu;
  periodUs_ = periodUs;
  if (!f_) return false;
  for (const char* k : {"kcompactd0", "kswapd0"}) {  // v0.99.5
    kthreadPid_[k] = findKernelThread(k);
    kthreadLast_[k] = taskCpuSeconds(kthreadPid_[k]);
  }
  vmLast_ = vmstatAll();
  std::fprintf(f_, "# og_zero --block-log: process() calls over 75 %% of the %.0f us period or with a major page fault,\n"
                   "# and the device once a second (interrupts counted on core %d, the audio thread's)\n",
               periodUs, cpu_);
  return true;
}

void BlockLog::drain(og::platform::AudioDriver& audio, const std::string& patch) {
  og::platform::BlockRecord b;
  while (audio.popBlockRecord(b)) {
    if (!f_) continue;
    std::string flags;
    auto flag = [&](uint8_t bit, const char* name) {
      if (!(b.flags & bit)) return;
      if (!flags.empty()) flags += ',';
      flags += name;
    };
    flag(og::platform::kBlockSwap, "swap");
    flag(og::platform::kBlockNoteOn, "note_on");
    flag(og::platform::kBlockMorph, "morph");
    flag(og::platform::kBlockArp, "arp");
    flag(og::platform::kBlockMic, "mic");
    std::fprintf(f_, "block  t=%.6f us=%.0f cpu=%.0f maj=%d min=%d vcs=%d ics=%d voices=%d flags=%s patch=\"%s\"\n", b.t,
                 static_cast<double>(b.us), static_cast<double>(b.cpuUs), b.majflt, b.minflt, b.nvcsw, b.nivcsw, b.voices,
                 flags.empty() ? "-" : flags.c_str(), patch.c_str());
    Sum& s = b.majflt > 0 ? faulted_ : b.cpuUs >= 0.8f * b.us ? computed_ : heldUp_;
    ++s.n;
    s.maxUs = std::max(s.maxUs, static_cast<double>(b.us));
    if (b.us > periodUs_) ++s.late;
  }
}

void BlockLog::second(double t, const std::string& patch) {
  if (!f_) return;
  double avail = 0.0, swapUsed = 0.0;
  memoryLeft(avail, swapUsed);
  const long in = vmstat("pswpin"), out = vmstat("pswpout");
  const long dIn = swapIn_ < 0 ? 0 : in - swapIn_, dOut = swapOut_ < 0 ? 0 : out - swapOut_;
  swapIn_ = in;
  swapOut_ = out;
  // Interrupts on the audio core, per line, since the last second.
  std::ifstream f("/proc/interrupts");
  std::string line;
  std::getline(f, line);  // the CPU heading
  long total = 0;
  std::vector<std::pair<long, std::string>> busy;
  while (std::getline(f, line)) {
    std::istringstream is(line);
    std::string irq;
    is >> irq;
    long counts[8] = {};
    int n = 0;
    for (; n < 8; ++n)
      if (!(is >> counts[n])) break;
    if (n <= cpu_) continue;
    std::string rest;
    std::getline(is, rest);
    // The name: the last word of the line ("dwc2_hsotg:usb1", "mmc1", "arch_timer").
    const size_t sp = rest.find_last_of(' ');
    std::string name = irq + (sp == std::string::npos ? rest : rest.substr(sp + 1));
    const long now = counts[cpu_];
    auto it = irqLast_.find(name);
    const long d = it == irqLast_.end() ? 0 : now - it->second;
    irqLast_[name] = now;
    total += d;
    if (d > 0) busy.emplace_back(d, name);
  }
  std::sort(busy.rbegin(), busy.rend());
  std::fprintf(f_, "sec    t=%.3f mhz=%d temp=%.1f avail_mb=%.0f swap_used_mb=%.0f swapin=%ld swapout=%ld irq_core%d=%ld [", t,
               cpuMHz(), cpuTemperature(), avail, swapUsed, dIn, dOut, cpu_, total);
  for (size_t i = 0; i < busy.size() && i < 5; ++i)
    std::fprintf(f_, "%s%s=%ld", i ? " " : "", busy[i].second.c_str(), busy[i].first);
  std::fprintf(f_, "] patch=\"%s\"\n", patch.c_str());
  vmLine(t);
  std::fflush(f_);
}

void BlockLog::vmLine(double t) {
  const std::map<std::string, long> now = vmstatAll();
  auto d = [&](const char* key) {
    const auto a = now.find(key);
    const auto b = vmLast_.find(key);
    return a == now.end() || b == vmLast_.end() ? 0L : a->second - b->second;
  };
  long allocStall = 0;
  for (const auto& kv : now)
    if (kv.first.rfind("allocstall_", 0) == 0) {
      const auto b = vmLast_.find(kv.first);
      if (b != vmLast_.end()) allocStall += kv.second - b->second;
    }
  double kms[2] = {};
  int i = 0;
  for (const char* k : {"kcompactd0", "kswapd0"}) {
    const double c = taskCpuSeconds(kthreadPid_[k]);
    kms[i++] = 1000.0 * (c - kthreadLast_[k]);
    kthreadLast_[k] = c;
  }
  std::fprintf(f_,
               "vm     t=%.3f mig=%ld mig_fail=%ld cmp_scan=%ld cmp_iso=%ld cmp_stall=%ld cmp_wake=%ld kswapd_scan=%ld direct_scan=%ld "
               "alloc_stall=%ld refault=%ld pgfault=%ld kcompactd_ms=%.1f kswapd_ms=%.1f\n",
               t, d("pgmigrate_success"), d("pgmigrate_fail"), d("compact_migrate_scanned"), d("compact_isolated"), d("compact_stall"),
               d("compact_daemon_wake"), d("pgscan_kswapd"), d("pgscan_direct"), allocStall,
               d("workingset_refault_anon") + d("workingset_refault_file"), d("pgfault"), kms[0], kms[1]);
  vmLast_ = now;
}

void BlockLog::event(double t, const std::string& text) {
  if (!f_) return;
  std::fprintf(f_, "event  t=%.6f %s\n", t, text.c_str());
  std::fflush(f_);
}

void BlockLog::faults(const std::vector<FaultTrace::Fault>& list, const og::Engine& engine, const og::PatchResources* res,
                      const MemPin* pin) {
  if (!f_ || list.empty()) return;
  const std::vector<MapLine> maps = readMaps();
  std::vector<std::pair<const void*, size_t>> eng, pat, obj;
  engine.memoryRanges(eng);
  if (res) og::resourceRanges(*res, pat);
  engine.patchObjectRanges(obj);  // v0.99.10.3: the patch objects and the objects holding their material
  for (const FaultTrace::Fault& f : list) {
    const char* in = inRanges(eng, f.addr)   ? "engine"
                     : inRanges(obj, f.addr) ? "patch-object"
                     : inRanges(pat, f.addr) ? "patch"
                                             : "other";
    const MapLine* m = findMap(maps, f.addr);
    const MapLine* c = findMap(maps, f.ip);
    char ip[160];
    if (c && !c->path.empty()) {
      const size_t slash = c->path.find_last_of('/');
      std::snprintf(ip, sizeof ip, "%s+0x%" PRIx64, c->path.substr(slash == std::string::npos ? 0 : slash + 1).c_str(),
                    f.ip - c->start + c->offset);
    } else {
      std::snprintf(ip, sizeof ip, "0x%" PRIx64, f.ip);
    }
    const char* kind = f.endT <= 0.0 ? "none" : f.major ? "maj" : "min";
    const char* pinned = !pin || !pin->isOpen() ? "-" : pin->isPinned(f.addr) ? "yes" : "no";  // v0.99.5
    std::fprintf(f_, "fault  t=%.6f kind=%s took_us=%.0f slept_us=%.0f out=%d preempt=%d addr=0x%" PRIx64 " ip=%s in=%s pin=%s map=\"%s\"\n",
                 f.t, kind, f.endT > 0.0 ? (f.endT - f.t) * 1e6 : -1.0, f.sleptUs, f.switchesOut, f.preempted, f.addr, ip, in, pinned,
                 m ? m->text.c_str() : "?");
    ++faultsIn_[in];
    if (f.sleptUs > 0.0) {
      ++faultsSlept_;
      faultsSleptMaxUs_ = std::max(faultsSleptMaxUs_, f.sleptUs);
    }
  }
  std::fflush(f_);
}

void BlockLog::second(double t, const std::string& patch, const og::Engine& engine, const og::PatchResources* res,
                      const MemPin* pin) {
  if (!f_) return;
  second(t, patch);
  const double r0 = monotonicSeconds();  // v0.99.5: how long this reading holds og_zero's mmap_lock
  std::vector<std::pair<const void*, size_t>> ranges;
  engine.memoryRanges(ranges);
  long engOut = 0, engAll = 0, patOut = 0, patAll = 0;
  outOfMemory(ranges, engOut, engAll);
  ranges.clear();
  if (res) og::resourceRanges(*res, ranges);
  outOfMemory(ranges, patOut, patAll);
  const long swapKb = processSwapKb();
  const double readMs = 1000.0 * (monotonicSeconds() - r0);
  long rssKb = 0, hwmKb = 0;
  processRss(rssKb, hwmKb);
  // v0.99.5: what is pinned / asked to be (-1: no pinning).
  const long pinKb = pin && pin->isOpen() ? static_cast<long>(pin->pinnedBytes() / 1024) : -1;
  const long pinAskKb = pin && pin->isOpen() ? static_cast<long>(pin->wantedBytes() / 1024) : -1;
  std::fprintf(f_, "mem    t=%.3f og_swap_kb=%ld engine_out_kb=%ld/%ld patch_out_kb=%ld/%ld rss_kb=%ld hwm_kb=%ld read_ms=%.1f pin_kb=%ld/%ld\n",
               t, swapKb, engOut, engAll, patOut, patAll, rssKb, hwmKb, readMs, pinKb, pinAskKb);
  std::fflush(f_);
}

void BlockLog::spread(const og::platform::BlockSpread& s) {
  if (!f_) return;
  using S = og::platform::BlockSpread;
  auto line = [&](const char* what, const std::vector<uint64_t>& n) {
    uint64_t all = 0, late = 0, long75 = 0;
    for (int i = 0; i < S::kSteps; ++i) {
      all += n[static_cast<size_t>(i)];
      if (i * S::kStepUs >= periodUs_) late += n[static_cast<size_t>(i)];
      if (i * S::kStepUs >= 0.75 * periodUs_) long75 += n[static_cast<size_t>(i)];
    }
    if (!all) return;
    auto at = [&](double q) {  // the upper end of the step
      const uint64_t want = std::max<uint64_t>(1, static_cast<uint64_t>(q * static_cast<double>(all) + 0.999999));
      uint64_t sum = 0;
      for (int i = 0; i < S::kSteps; ++i)
        if ((sum += n[static_cast<size_t>(i)]) >= want) return (i + 1) * S::kStepUs;
      return S::kSteps * S::kStepUs;
    };
    std::fprintf(f_, "spread %s calls=%" PRIu64 " p50=%.0f p99=%.0f p999=%.0f max=%.0f over75=%" PRIu64 " late=%" PRIu64 "\n", what, all,
                 at(0.5), at(0.99), at(0.999), at(1.0), long75, late);
  };
  std::vector<uint64_t> total(S::kSteps, 0);
  for (int kind = 0; kind < 2; ++kind)
    for (int k = 0; k < S::kKeys; ++k) {
      std::vector<uint64_t> n(S::kSteps, 0);
      for (int i = 0; i < S::kSteps; ++i) {
        n[static_cast<size_t>(i)] = s.n[kind][k][i].load(std::memory_order_relaxed);
        total[static_cast<size_t>(i)] += n[static_cast<size_t>(i)];
      }
      char what[32];
      std::snprintf(what, sizeof what, kind ? "started=%d" : "voices=%d", k);
      line(what, n);
    }
  line("all", total);
}

void BlockLog::close(uint32_t lost, uint64_t faultsLost) {
  if (!f_) return;
  if (!faultsIn_.empty() || faultsLost) {  // v0.99.5 (--fault-trace)
    std::fprintf(f_, "# faults traced:");
    for (const auto& kv : faultsIn_) std::fprintf(f_, " %s %ld", kv.first.c_str(), kv.second);
    std::fprintf(f_, "; %ld slept (worst %.0f us); %llu trace records lost\n", faultsSlept_, faultsSleptMaxUs_,
                 static_cast<unsigned long long>(faultsLost));
  }
  auto row = [&](const char* name, const Sum& s) {
    std::fprintf(f_, "# %-9s %5ld calls, %4ld over the period, worst %.0f us\n", name, s.n, s.late, s.maxUs);
  };
  std::fprintf(f_, "# summary (calls over 75 %% of the period or with a major page fault):\n");
  row("computed", computed_);
  row("held up", heldUp_);
  row("faulted", faulted_);
  if (lost) std::fprintf(f_, "# %u records lost (the queue was full)\n", lost);
  std::fclose(f_);
  f_ = nullptr;
}

}  // namespace og::zero
