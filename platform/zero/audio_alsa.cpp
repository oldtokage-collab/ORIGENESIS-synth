#include "audio_alsa.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <thread>
#include <vector>

#include <alsa/asoundlib.h>
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "core/engine.h"
#include "core/spsc_queue.h"
#include "clock_hold.h"
#include "memlock.h"
#include "mic_ring.h"

namespace og::zero {

namespace {

struct Stamp {
  uint64_t frame;  // capture frames the card had taken ...
  double seconds;  // ... at this time (CLOCK_MONOTONIC)
};

// S32_LE, 2 channels, `rate`, `period` x `periods`. Null with *error set.
snd_pcm_t* openPcm(const std::string& device, snd_pcm_stream_t stream, int rate, int period, int periods, snd_pcm_uframes_t* gotPeriod,
                   snd_pcm_uframes_t* gotBuffer, std::string* error, int busyWaitMs = 0) {
  snd_pcm_t* pcm = nullptr;
  auto fail = [&](const char* what, int rc) -> snd_pcm_t* {
    if (error) *error = std::string(what) + " (" + device + "): " + snd_strerror(rc);
    if (pcm) snd_pcm_close(pcm);
    return nullptr;
  };
  // v0.98.11.4: a card PipeWire still holds (it closes it when nothing has
  // played for a moment) is tried again every 100 ms for busyWaitMs.
  int rc = snd_pcm_open(&pcm, device.c_str(), stream, 0);
  int waited = 0;
  while (rc == -EBUSY && waited < busyWaitMs) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    waited += 100;
    rc = snd_pcm_open(&pcm, device.c_str(), stream, 0);
  }
  if (waited > 0)
    std::fprintf(stderr, "og_zero: the sound device was in use (%s), %s after %d ms\n",
                 stream == SND_PCM_STREAM_PLAYBACK ? "playback" : "capture", rc < 0 ? "still busy" : "opened", waited);
  if (rc < 0) {
    pcm = nullptr;
    return fail(rc == -EBUSY ? "the sound device is in use" : "the sound device did not open", rc);
  }
  snd_pcm_hw_params_t* hw;
  snd_pcm_hw_params_alloca(&hw);
  snd_pcm_hw_params_any(pcm, hw);
  if ((rc = snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED)) < 0) return fail("access", rc);
  if ((rc = snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_S32_LE)) < 0) return fail("format S32_LE", rc);
  if ((rc = snd_pcm_hw_params_set_channels(pcm, hw, 2)) < 0) return fail("2 channels", rc);
  if ((rc = snd_pcm_hw_params_set_rate(pcm, hw, static_cast<unsigned>(rate), 0)) < 0) return fail("sample rate", rc);
  snd_pcm_uframes_t p = static_cast<snd_pcm_uframes_t>(period);
  int dir = 0;
  if ((rc = snd_pcm_hw_params_set_period_size_near(pcm, hw, &p, &dir)) < 0) return fail("period", rc);
  unsigned n = static_cast<unsigned>(periods);
  dir = 0;
  if ((rc = snd_pcm_hw_params_set_periods_near(pcm, hw, &n, &dir)) < 0) return fail("periods", rc);
  if ((rc = snd_pcm_hw_params(pcm, hw)) < 0) return fail("hardware parameters", rc);
  snd_pcm_uframes_t buffer = 0;
  snd_pcm_hw_params_get_period_size(hw, &p, &dir);
  snd_pcm_hw_params_get_buffer_size(hw, &buffer);
  snd_pcm_sw_params_t* sw;
  snd_pcm_sw_params_alloca(&sw);
  snd_pcm_sw_params_current(pcm, sw);
  // Playback starts with the first period written; capture is started by hand.
  snd_pcm_sw_params_set_start_threshold(pcm, sw, stream == SND_PCM_STREAM_PLAYBACK ? p : buffer);
  snd_pcm_sw_params_set_avail_min(pcm, sw, p);
  snd_pcm_sw_params_set_tstamp_mode(pcm, sw, SND_PCM_TSTAMP_ENABLE);
  snd_pcm_sw_params_set_tstamp_type(pcm, sw, SND_PCM_TSTAMP_TYPE_MONOTONIC);
  if ((rc = snd_pcm_sw_params(pcm, sw)) < 0) return fail("software parameters", rc);
  if (gotPeriod) *gotPeriod = p;
  if (gotBuffer) *gotBuffer = buffer;
  return pcm;
}

// SCHED_FIFO `priority` for the calling thread, else a lower nice value, else
// as it is; then the core. Says what it got.
std::string makeRealtime(int priority, int cpu) {
  std::string got;
  char buf[48];
  sched_param sp{};
  sp.sched_priority = priority;
  if (priority > 0 && pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) == 0) {
    std::snprintf(buf, sizeof buf, "SCHED_FIFO %d", priority);
    got = buf;
  } else if (setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), -11) == 0) {
    got = "nice -11 (no real-time priority allowed)";
  } else {
    got = "normal priority (no real-time priority allowed)";
  }
  if (cpu >= 0) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    if (pthread_setaffinity_np(pthread_self(), sizeof set, &set) == 0) {
      std::snprintf(buf, sizeof buf, ", core %d", cpu);
      got += buf;
    }
  }
  return got;
}

}  // namespace

struct AlsaDriver::Impl {
  AlsaConfig cfg;
  bool lastBusy = false;  // v0.98.11.5: the last start() found the card busy
  AlsaDriver* self = nullptr;
  og::Engine* engine = nullptr;
  int rate = 48000, period = 256;
  snd_pcm_uframes_t gotPeriod = 0, gotBuffer = 0;
  snd_pcm_t* pcm = nullptr;
  std::thread thread;
  std::atomic<bool> running{false}, ready{false};
  // v0.99.10: the audio thread opens the PCM (askPeriod frames asked), says
  // so in `opened` (1 / -1, the error in openError), then waits for `go`
  // (start() has made the buffers for the period the card gave).
  int askPeriod = 256;
  std::atomic<int> opened{0};
  std::atomic<bool> go{false};
  std::string openError;
  std::atomic<int> tid{0};
  std::atomic<uintptr_t> stackLo{0};  // v0.99.5: the stack range locked (lockThreadStack)
  std::atomic<size_t> stackLen{0};  // v0.99.5: the audio thread's Linux thread id
  std::string sched;  // written by the audio thread before `ready`
  std::vector<float> l, r, in;
  std::vector<int32_t> out;
  std::atomic<float> load{0.0f};
  og::platform::BlockMeter meter;
  std::atomic<uint32_t> xruns{0};
  // Page faults of the audio thread: in the calls longer than their period,
  // and in the worst call (written by the audio thread, read after stop()).
  std::atomic<uint64_t> lateMajflt{0}, lateMinflt{0}, allMajflt{0};
  double worstUs = 0.0;
  long worstMajflt = 0, worstMinflt = 0;
  bool worstSwap = false;  // a patch was swapped in during the worst call
  // v0.98.2: the long calls, to the UI thread (--block-log).
  og::SpscQueue<og::platform::BlockRecord, 512> records;
  std::atomic<uint32_t> recordsLost{0};
  std::unique_ptr<og::platform::BlockSpread> spread;  // AlsaConfig::spread
  // The microphone: its own thread reads the capture side into the ring.
  snd_pcm_t* cap = nullptr;
  std::thread capThread;
  std::atomic<bool> capRunning{false}, micOn{false};
  bool capFailed = false;
  og::platform::MicRing ring;
  std::vector<int32_t> capBuf;
  std::vector<float> capMono;
  std::atomic<uint32_t> capXruns{0};
  // --mic-record
  std::vector<float> rec;
  std::atomic<size_t> recN{0};
  std::vector<Stamp> stamps;
  std::atomic<size_t> stampN{0};

  void run();
  void capture();
};

void AlsaDriver::Impl::run() {
  {  // v0.99.10: opened here (its data in this thread's own heap), before the real-time priority
    std::string err;
    pcm = openPcm(cfg.device, SND_PCM_STREAM_PLAYBACK, rate, askPeriod, cfg.periods, &gotPeriod, &gotBuffer, &err, cfg.busyWaitMs);
    openError = err;
    opened.store(pcm ? 1 : -1, std::memory_order_release);
    if (!pcm) return;
    while (!go.load(std::memory_order_acquire)) {
      if (!running.load(std::memory_order_acquire)) return;
      usleep(500);
    }
  }
  sched = makeRealtime(cfg.rtPriority, cfg.cpu);
  if (cfg.lockStack) {  // v0.98.1.1
    uintptr_t lo = 0;
    size_t len = 0;
    sched += lockThreadStack(256 * 1024, &lo, &len) ? ", stack locked" : ", stack not locked";
    stackLo.store(lo, std::memory_order_relaxed);
    stackLen.store(len, std::memory_order_relaxed);
  }
  tid.store(static_cast<int>(syscall(SYS_gettid)), std::memory_order_relaxed);
  ready.store(true, std::memory_order_release);
  using clock = std::chrono::steady_clock;
  const double periodUs = 1e6 * period / rate;
  rusage ru0{}, ru1{};
  timespec c0{}, c1{};
  while (running.load(std::memory_order_acquire)) {
    getrusage(RUSAGE_THREAD, &ru0);
    const og::EngineStats s0 = engine->stats();
    const uint32_t swaps0 = s0.patchSwaps;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &c0);
    const auto t0 = clock::now();
    const bool mic = micOn.load(std::memory_order_acquire);
    if (mic)
      ring.read(in.data(), period);
    else
      ring.unprime();
    engine->process(l.data(), r.data(), period, mic ? in.data() : nullptr);
    self->finishBlock(l.data(), r.data(), period);
    // 24 bits in the upper part of S32 (the codec's width); beyond full scale
    // is held at full scale (the limiter keeps the engine below it).
    float top = 0.0f;
    for (int i = 0; i < period; ++i) {
      const float a = std::clamp(l[static_cast<size_t>(i)], -1.0f, 1.0f), b = std::clamp(r[static_cast<size_t>(i)], -1.0f, 1.0f);
      out[static_cast<size_t>(2 * i)] = static_cast<int32_t>(a * 8388607.0f) * 256;
      out[static_cast<size_t>(2 * i + 1)] = static_cast<int32_t>(b * 8388607.0f) * 256;
      top = std::max(top, std::max(std::fabs(a), std::fabs(b)));
    }
    const double us = std::chrono::duration<double, std::micro>(clock::now() - t0).count();
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &c1);
    meter.add(us, periodUs);
    if (cfg.clockHold)  // sounding: a voice, or a tail above -80 dBFS
      cfg.clockHold->block(static_cast<float>(us / periodUs), top > 1e-4f || engine->stats().activeVoices > 0);
    getrusage(RUSAGE_THREAD, &ru1);
    const long maj = ru1.ru_majflt - ru0.ru_majflt, mnr = ru1.ru_minflt - ru0.ru_minflt;
    if (us > 0.75 * periodUs || maj > 0) {  // v0.98.2: a long call, kept for --block-log
      const og::EngineStats s1 = engine->stats();
      og::platform::BlockRecord b;
      b.t = std::chrono::duration<double>(t0.time_since_epoch()).count();
      b.us = static_cast<float>(us);
      b.cpuUs = static_cast<float>(1e6 * static_cast<double>(c1.tv_sec - c0.tv_sec) + 1e-3 * static_cast<double>(c1.tv_nsec - c0.tv_nsec));
      b.majflt = static_cast<int32_t>(maj);
      b.minflt = static_cast<int32_t>(mnr);
      b.nvcsw = static_cast<int32_t>(ru1.ru_nvcsw - ru0.ru_nvcsw);
      b.nivcsw = static_cast<int32_t>(ru1.ru_nivcsw - ru0.ru_nivcsw);
      b.voices = static_cast<int16_t>(s1.activeVoices);
      b.flags = static_cast<uint8_t>((s1.patchSwaps != s0.patchSwaps ? og::platform::kBlockSwap : 0) |
                                     (s1.noteOns != s0.noteOns ? og::platform::kBlockNoteOn : 0) |
                                     (s1.morphs != s0.morphs ? og::platform::kBlockMorph : 0) |
                                     (s1.arpNotes != s0.arpNotes ? og::platform::kBlockArp : 0) |
                                     (mic ? og::platform::kBlockMic : 0));
      if (!records.push(b)) recordsLost.fetch_add(1, std::memory_order_relaxed);
    }
    if (spread) {
      const og::EngineStats s1 = engine->stats();
      spread->add(s1.noteOns - s0.noteOns, s1.activeVoices, us);
    }
    allMajflt.fetch_add(static_cast<uint64_t>(maj), std::memory_order_relaxed);
    if (us > periodUs) {
      lateMajflt.fetch_add(static_cast<uint64_t>(maj), std::memory_order_relaxed);
      lateMinflt.fetch_add(static_cast<uint64_t>(mnr), std::memory_order_relaxed);
    }
    if (us > worstUs) {
      worstUs = us;
      worstMajflt = maj;
      worstMinflt = mnr;
      worstSwap = engine->stats().patchSwaps != swaps0;
    }
    const float ld = static_cast<float>(us / periodUs);
    const float old = load.load(std::memory_order_relaxed);
    load.store(old + (ld - old) * 0.05f, std::memory_order_relaxed);

    const int32_t* p = out.data();
    snd_pcm_uframes_t left = static_cast<snd_pcm_uframes_t>(period);
    while (left > 0 && running.load(std::memory_order_acquire)) {
      const snd_pcm_sframes_t n = snd_pcm_writei(pcm, p, left);
      if (n == -EAGAIN) continue;
      if (n < 0) {
        if (n == -EPIPE) xruns.fetch_add(1, std::memory_order_relaxed);  // the output ran dry
        if (snd_pcm_recover(pcm, static_cast<int>(n), 1) < 0) {
          running.store(false, std::memory_order_release);  // the device is gone
          break;
        }
        continue;  // the same block again, into the restarted stream
      }
      p += 2 * n;
      left -= static_cast<snd_pcm_uframes_t>(n);
    }
  }
}

void AlsaDriver::Impl::capture() {
  makeRealtime(std::max(1, cfg.rtPriority - 1), -1);
  if (cfg.lockStack) lockThreadStack(64 * 1024);
  snd_pcm_prepare(cap);
  snd_pcm_start(cap);
  uint64_t total = 0;
  const float scale = 1.0f / 2147483648.0f;
  while (capRunning.load(std::memory_order_acquire)) {
    if (snd_pcm_wait(cap, 200) == 0) continue;  // nothing in 200 ms: look at the flag again
    const snd_pcm_sframes_t n = snd_pcm_readi(cap, capBuf.data(), static_cast<snd_pcm_uframes_t>(period));
    if (n == -EAGAIN) continue;
    if (n < 0) {
      if (n == -EPIPE) capXruns.fetch_add(1, std::memory_order_relaxed);
      if (snd_pcm_recover(cap, static_cast<int>(n), 1) < 0) break;
      snd_pcm_start(cap);
      continue;
    }
    for (snd_pcm_sframes_t i = 0; i < n; ++i)
      capMono[static_cast<size_t>(i)] = static_cast<float>(capBuf[static_cast<size_t>(2 * i + cfg.micChannel)]) * scale;
    ring.write(capMono.data(), static_cast<uint32_t>(n));
    total += static_cast<uint64_t>(n);
    if (!rec.empty()) {  // --mic-record
      const size_t at = recN.load(std::memory_order_relaxed);
      const size_t take = std::min(static_cast<size_t>(n), rec.size() - at);
      std::copy_n(capMono.data(), take, rec.data() + at);
      recN.store(at + take, std::memory_order_release);
      const size_t s = stampN.load(std::memory_order_relaxed);
      snd_pcm_uframes_t avail = 0;
      snd_htimestamp_t ts{};
      if (take > 0 && s < stamps.size() && snd_pcm_htimestamp(cap, &avail, &ts) == 0) {
        stamps[s] = Stamp{total + avail, static_cast<double>(ts.tv_sec) + 1e-9 * static_cast<double>(ts.tv_nsec)};
        stampN.store(s + 1, std::memory_order_release);
      }
    }
  }
}

AlsaDriver::AlsaDriver(const AlsaConfig& config) : impl_(std::make_unique<Impl>()) {
  impl_->cfg = config;
  impl_->cfg.periods = std::clamp(config.periods, 2, 8);
  impl_->cfg.micChannel = config.micChannel == 1 ? 1 : 0;
  impl_->self = this;
}

AlsaDriver::~AlsaDriver() { stop(); }

float AlsaDriver::load() const { return impl_->load.load(std::memory_order_relaxed); }
og::platform::BlockTimes AlsaDriver::takeBlockTimes() { return impl_->meter.take(); }
uint32_t AlsaDriver::xruns() const { return impl_->xruns.load(std::memory_order_relaxed); }
uint32_t AlsaDriver::micXruns() const { return impl_->capXruns.load(std::memory_order_relaxed); }

bool AlsaDriver::popBlockRecord(og::platform::BlockRecord& out) { return impl_->records.pop(out); }
const og::platform::BlockSpread* AlsaDriver::blockSpread() const { return impl_->spread.get(); }
uint32_t AlsaDriver::blockRecordsLost() const { return impl_->recordsLost.load(std::memory_order_relaxed); }

int AlsaDriver::audioThreadId() const { return impl_->tid.load(std::memory_order_relaxed); }

const void* AlsaDriver::audioHeapProbe() const { return impl_->ready.load(std::memory_order_acquire) ? impl_->pcm : nullptr; }

void AlsaDriver::memoryRanges(std::vector<std::pair<const void*, size_t>>& out) const {
  const Impl& im = *impl_;
  out.emplace_back(&im, sizeof(Impl));
  auto add = [&out](const auto& v) {
    if (v.capacity()) out.emplace_back(v.data(), v.capacity() * sizeof(v[0]));
  };
  add(im.l);
  add(im.r);
  add(im.in);
  add(im.out);
  add(im.capBuf);
  add(im.capMono);
  if (im.spread) out.emplace_back(im.spread.get(), sizeof(og::platform::BlockSpread));
  const auto ring = im.ring.memory();
  if (ring.second) out.push_back(ring);
  const uintptr_t lo = im.stackLo.load(std::memory_order_relaxed);
  const size_t len = im.stackLen.load(std::memory_order_relaxed);
  if (lo && len) out.emplace_back(reinterpret_cast<const void*>(lo), len);
}

std::string AlsaDriver::faultReport() const {
  const Impl& im = *impl_;
  char buf[300];
  std::snprintf(buf, sizeof buf,
                "audio thread page faults: %llu major in all; in the calls longer than their period %llu major, %llu minor; "
                "the worst call %.0f us (%ld major, %ld minor%s)",
                static_cast<unsigned long long>(im.allMajflt.load()), static_cast<unsigned long long>(im.lateMajflt.load()),
                static_cast<unsigned long long>(im.lateMinflt.load()), im.worstUs, im.worstMajflt, im.worstMinflt,
                im.worstSwap ? ", a patch swapped in" : "");
  return buf;
}

void AlsaDriver::setBusyWait(int ms) { impl_->cfg.busyWaitMs = std::max(0, ms); }
bool AlsaDriver::lastStartBusy() const { return impl_->lastBusy; }

bool AlsaDriver::start(og::Engine& engine, int sampleRate, int periodFrames, std::string* error) {
  stop();
  Impl& im = *impl_;
  im.engine = &engine;
  im.rate = sampleRate;
  // v0.99.10: the audio thread opens the PCM (audioHeapProbe()). The
  // configuration tree is read here first, so that it stays in this
  // thread's heap (the audio thread never reads it again).
  snd_config_update();
  im.askPeriod = periodFrames;
  im.opened.store(0);
  im.go.store(false);
  im.ready.store(false);
  im.running.store(true, std::memory_order_release);
  im.thread = std::thread([this] { impl_->run(); });
  while (im.opened.load(std::memory_order_acquire) == 0) usleep(500);
  const std::string err = im.openError;
  im.lastBusy = im.opened.load() < 0 && err.find("in use") != std::string::npos;  // v0.98.11.5
  if (error) *error = err;
  if (im.opened.load() < 0) {
    im.running.store(false, std::memory_order_release);
    im.thread.join();
    im.pcm = nullptr;
    return false;
  }
  im.period = static_cast<int>(im.gotPeriod);  // what the card gave
  const size_t n = static_cast<size_t>(im.period);
  im.l.assign(n, 0.0f);
  im.r.assign(n, 0.0f);
  im.in.assign(n, 0.0f);
  im.out.assign(2 * n, 0);
  im.capBuf.assign(2 * n, 0);
  im.capMono.assign(n, 0.0f);
  im.ring.allocate();
  im.xruns.store(0);
  im.capXruns.store(0);
  if (im.cfg.spread) im.spread = std::make_unique<og::platform::BlockSpread>();
  im.go.store(true, std::memory_order_release);
  for (int i = 0; i < 200 && !im.ready.load(std::memory_order_acquire); ++i) usleep(1000);
  if (!im.rec.empty()) setMic(true);  // --mic-record: from the start
  return true;
}

void AlsaDriver::stop() {
  Impl& im = *impl_;
  if (im.capThread.joinable()) {
    im.micOn.store(false, std::memory_order_release);
    im.capRunning.store(false, std::memory_order_release);
    im.capThread.join();
  }
  if (im.cap) {
    snd_pcm_close(im.cap);
    im.cap = nullptr;
  }
  if (im.thread.joinable()) {
    im.running.store(false, std::memory_order_release);
    im.thread.join();
  }
  if (im.pcm) {
    snd_pcm_drop(im.pcm);
    snd_pcm_close(im.pcm);
    im.pcm = nullptr;
  }
}

void AlsaDriver::setMic(bool wanted) {
  Impl& im = *impl_;
  if (!im.rec.empty()) wanted = true;  // --mic-record keeps it open
  const bool open = im.capThread.joinable();
  if (!im.pcm || wanted == open) return;
  if (!wanted) {
    im.micOn.store(false, std::memory_order_release);
    im.capRunning.store(false, std::memory_order_release);
    im.capThread.join();
    snd_pcm_close(im.cap);
    im.cap = nullptr;
    mic_ = 0;
    return;
  }
  if (im.capFailed) return;  // asked once
  std::string e;
  snd_pcm_uframes_t p = 0, b = 0;
  im.cap = openPcm(im.cfg.device, SND_PCM_STREAM_CAPTURE, im.rate, im.period, 4, &p, &b, &e, 500);  // v0.98.11.4
  if (!im.cap || static_cast<int>(p) > im.period) {
    if (im.cap) {
      snd_pcm_close(im.cap);
      im.cap = nullptr;
      e = "the capture period does not match the output's";
    }
    im.capFailed = true;
    mic_ = -1;
    std::fprintf(stderr, "microphone: %s (MIC stays silent; use SOURCE SAMPLE or CH)\n", e.c_str());
    return;
  }
  im.ring.restart(im.period);
  im.capRunning.store(true, std::memory_order_release);
  im.capThread = std::thread([this] { impl_->capture(); });
  mic_ = 1;
  im.micOn.store(true, std::memory_order_release);
  const double perMs = 1000.0 * im.period / im.rate;
  std::printf("microphone: on (capture period %.1f ms, ring %.1f .. %.1f ms, output period %.1f ms)\n", 1000.0 * p / im.rate, perMs,
              4.0 * perMs, perMs);
}

std::string AlsaDriver::describe() const {
  const Impl& im = *impl_;
  if (!im.pcm) return name();
  char buf[240];
  std::snprintf(buf, sizeof buf, "alsa %s, S32_LE, %d Hz, %lu x %lu frames (buffer %.1f ms), %s", im.cfg.device.c_str(), im.rate,
                static_cast<unsigned long>(im.gotPeriod), static_cast<unsigned long>(im.gotBuffer / std::max<snd_pcm_uframes_t>(1, im.gotPeriod)),
                1000.0 * static_cast<double>(im.gotBuffer) / im.rate, im.ready.load() ? im.sched.c_str() : "?");
  return buf;
}

void AlsaDriver::recordMic(double seconds) {
  Impl& im = *impl_;
  const double s = std::clamp(seconds, 1.0, 120.0);
  im.rec.assign(static_cast<size_t>(s * 48000.0), 0.0f);
  im.stamps.assign(static_cast<size_t>(s * 48000.0 / 32.0) + 16, Stamp{0, 0.0});
  im.recN.store(0);
  im.stampN.store(0);
}

bool AlsaDriver::saveRecording(const std::string& wavPath, const std::string& infoPath, const std::string& extraInfo) const {
  const Impl& im = *impl_;
  const size_t n = im.recN.load(std::memory_order_acquire);
  if (n == 0) return false;
  std::ofstream w(wavPath, std::ios::binary);
  if (!w) return false;
  auto u32 = [&](uint32_t v) { w.write(reinterpret_cast<const char*>(&v), 4); };
  auto u16 = [&](uint16_t v) { w.write(reinterpret_cast<const char*>(&v), 2); };
  const uint32_t bytes = static_cast<uint32_t>(n * 4);
  w.write("RIFF", 4);
  u32(36 + bytes);
  w.write("WAVEfmt ", 8);
  u32(16);
  u16(3);  // IEEE float
  u16(1);
  u32(static_cast<uint32_t>(im.rate));
  u32(static_cast<uint32_t>(im.rate) * 4);
  u16(4);
  u16(32);
  w.write("data", 4);
  u32(bytes);
  w.write(reinterpret_cast<const char*>(im.rec.data()), bytes);
  std::ofstream info(infoPath);
  info << "rate " << im.rate << "\nframes " << n << "\nperiod " << im.period << "\n";
  info.precision(9);
  const size_t s = im.stampN.load(std::memory_order_acquire);
  for (size_t i = 0; i < s; ++i) info << "stamp " << im.stamps[i].frame << " " << std::fixed << im.stamps[i].seconds << "\n";
  info << extraInfo;
  return static_cast<bool>(w) && static_cast<bool>(info);
}

}  // namespace og::zero
