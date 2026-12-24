#include "fault_trace.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <ctime>

#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace og::zero {

namespace {

constexpr size_t kDataPages = 32;  // 128 KB: about 2 s of the thread's switches (375 periods a second)

int perfOpen(perf_event_attr& a, int tid, int group) {
  return static_cast<int>(syscall(SYS_perf_event_open, &a, tid, -1, group, PERF_FLAG_FD_CLOEXEC));
}

perf_event_attr faultAttr(uint64_t config) {
  perf_event_attr a;
  std::memset(&a, 0, sizeof a);
  a.size = sizeof a;
  a.type = PERF_TYPE_SOFTWARE;
  a.config = config;
  a.sample_period = 1;
  a.sample_type = PERF_SAMPLE_IDENTIFIER | PERF_SAMPLE_IP | PERF_SAMPLE_TID | PERF_SAMPLE_TIME | PERF_SAMPLE_ADDR;
  a.exclude_kernel = 1;  // perf_event_paranoid 2: user space only (the faults the thread's own code takes)
  a.exclude_hv = 1;
  a.sample_id_all = 1;
  a.use_clockid = 1;
  a.clockid = CLOCK_MONOTONIC;  // the block log's clock
  return a;
}

}  // namespace

FaultTrace::~FaultTrace() { close(); }

bool FaultTrace::open(int tid, std::string* error) {
  close();
  auto fail = [&](const char* what) {
    if (error) *error = std::string(what) + ": " + std::strerror(errno);
    close();
    return false;
  };
  pageBytes_ = static_cast<size_t>(sysconf(_SC_PAGESIZE));
  perf_event_attr all = faultAttr(PERF_COUNT_SW_PAGE_FAULTS);
  all.context_switch = 1;  // PERF_RECORD_SWITCH for the thread, into the same buffer
  fdAll_ = perfOpen(all, tid, -1);
  if (fdAll_ < 0) return fail("perf_event_open (page faults)");
  ringBytes_ = (1 + kDataPages) * pageBytes_;
  ring_ = mmap(nullptr, ringBytes_, PROT_READ | PROT_WRITE, MAP_SHARED, fdAll_, 0);
  if (ring_ == MAP_FAILED) {
    ring_ = nullptr;
    return fail("mmap (perf ring)");
  }
  perf_event_attr mn = faultAttr(PERF_COUNT_SW_PAGE_FAULTS_MIN);
  perf_event_attr mj = faultAttr(PERF_COUNT_SW_PAGE_FAULTS_MAJ);
  fdMin_ = perfOpen(mn, tid, -1);
  if (fdMin_ < 0) return fail("perf_event_open (minor faults)");
  fdMaj_ = perfOpen(mj, tid, -1);
  if (fdMaj_ < 0) return fail("perf_event_open (major faults)");
  if (ioctl(fdMin_, PERF_EVENT_IOC_SET_OUTPUT, fdAll_) != 0 || ioctl(fdMaj_, PERF_EVENT_IOC_SET_OUTPUT, fdAll_) != 0)
    return fail("PERF_EVENT_IOC_SET_OUTPUT");
  if (ioctl(fdAll_, PERF_EVENT_IOC_ID, &idAll_) != 0 || ioctl(fdMin_, PERF_EVENT_IOC_ID, &idMin_) != 0 ||
      ioctl(fdMaj_, PERF_EVENT_IOC_ID, &idMaj_) != 0)
    return fail("PERF_EVENT_IOC_ID");
  return true;
}

void FaultTrace::close() {
  if (ring_) munmap(ring_, ringBytes_);
  ring_ = nullptr;
  for (int* fd : {&fdMaj_, &fdMin_, &fdAll_}) {
    if (*fd >= 0) ::close(*fd);
    *fd = -1;
  }
  open_.clear();
  done_.clear();
  switches_.clear();
}

void FaultTrace::onSample(uint64_t id, uint64_t ip, double t, uint64_t addr) {
  if (id == idAll_) {
    Fault f;
    f.t = t;
    f.addr = addr;
    f.ip = ip;
    open_.push_back(f);
    return;
  }
  if (id != idMin_ && id != idMaj_) return;
  // The oldest fault still open at this address: the one just accounted.
  Fault f;
  bool found = false;
  for (auto it = open_.begin(); it != open_.end(); ++it) {
    if (it->addr == addr) {
      f = *it;
      open_.erase(it);
      found = true;
      break;
    }
  }
  if (!found) {
    f.t = t;
    f.addr = addr;
    f.ip = ip;
  }
  f.endT = t;
  f.major = id == idMaj_;
  // The thread's time switched out between the start and the end.
  double outAt = -1.0;
  for (const Switch& s : switches_) {
    if (s.t < f.t) continue;
    if (s.t > f.endT) break;
    if (s.out) {
      ++f.switchesOut;
      if (s.preempt) ++f.preempted;
      outAt = s.t;
    } else if (outAt >= 0.0) {
      f.sleptUs += (s.t - outAt) * 1e6;
      outAt = -1.0;
    }
  }
  if (outAt >= 0.0) f.sleptUs += (f.endT - outAt) * 1e6;
  done_.push_back(f);
}

void FaultTrace::readRing() {
  if (!ring_) return;
  auto* meta = static_cast<perf_event_mmap_page*>(ring_);
  const uint64_t head = __atomic_load_n(&meta->data_head, __ATOMIC_ACQUIRE);
  uint64_t tail = meta->data_tail;
  const unsigned char* data = static_cast<const unsigned char*>(ring_) + pageBytes_;
  const size_t size = ringBytes_ - pageBytes_;
  auto copy = [&](uint64_t from, size_t n, unsigned char* to) {
    for (size_t done = 0; done < n;) {
      const size_t at = static_cast<size_t>((from + done) % size);
      const size_t chunk = std::min(n - done, size - at);
      std::memcpy(to + done, data + at, chunk);
      done += chunk;
    }
  };
  while (tail + sizeof(perf_event_header) <= head) {
    perf_event_header h;
    copy(tail, sizeof h, reinterpret_cast<unsigned char*>(&h));
    if (h.size < sizeof h || tail + h.size > head) break;
    rec_.resize(h.size);
    copy(tail, h.size, rec_.data());
    const unsigned char* p = rec_.data() + sizeof h;
    auto u64 = [&](size_t off) {
      uint64_t v;
      std::memcpy(&v, p + off, sizeof v);
      return v;
    };
    if (h.type == PERF_RECORD_SAMPLE && h.size >= sizeof h + 40) {
      // identifier, ip, pid/tid, time, addr
      onSample(u64(0), u64(8), static_cast<double>(u64(24)) * 1e-9, u64(32));
    } else if (h.type == PERF_RECORD_SWITCH && h.size >= sizeof h + 16) {
      // sample_id: pid/tid, time, identifier
      Switch s;
      s.t = static_cast<double>(u64(8)) * 1e-9;
      s.out = (h.misc & PERF_RECORD_MISC_SWITCH_OUT) != 0;
      s.preempt = (h.misc & PERF_RECORD_MISC_SWITCH_OUT_PREEMPT) != 0;
      switches_.push_back(s);
      ++switchesSeen_;
    } else if (h.type == PERF_RECORD_LOST && h.size >= sizeof h + 16) {
      lost_ += u64(8);
    }
    tail += h.size;
  }
  __atomic_store_n(&meta->data_tail, tail, __ATOMIC_RELEASE);
}

void FaultTrace::drain(std::vector<Fault>& out, double now) {
  readRing();
  for (Fault& f : done_) out.push_back(f);
  done_.clear();
  // Faults never accounted (resolved without counting, or the end lost).
  while (!open_.empty() && open_.front().t < now - 0.05) {
    out.push_back(open_.front());
    open_.pop_front();
  }
  // The switches still needed: those after the oldest open fault, and the last 0.2 s.
  const double keep = open_.empty() ? now - 0.2 : std::min(now - 0.2, open_.front().t - 0.001);
  while (!switches_.empty() && switches_.front().t < keep) switches_.pop_front();
}

}  // namespace og::zero
