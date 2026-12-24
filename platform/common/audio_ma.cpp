#include "audio_ma.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

#include "core/engine.h"
#include "mic_ring.h"
#include "miniaudio/miniaudio.h"

namespace og::platform {

struct MiniaudioDriver::Impl {
  MiniaudioDriver* self = nullptr;
  ma_context context{};
  bool contextOpen = false;  // only with an ALSA device name (v0.98.1)
  ma_device device{};
  bool open = false;
  og::Engine* engine = nullptr;
  std::atomic<float>* load = nullptr;
  BlockMeter* meter = nullptr;
  std::vector<float> l, r, in;  // allocated before the device starts
  double sampleRate = 48000.0;
  int period = 256;
  // v0.96.4: the microphone. Its own capture device writes a ring; the
  // playback callback reads it and hands it to Engine::process() (the live
  // input of the VOCODER and of Granular).
  ma_device capture{};
  bool captureOpen = false;
  bool captureFailed = false;
  MicRing ring;
  std::atomic<bool> micOn{false};
};

namespace {

void captureCallback(ma_device* dev, void*, const void* input, ma_uint32 frames) {
  auto* im = static_cast<MiniaudioDriver::Impl*>(dev->pUserData);
  im->ring.write(static_cast<const float*>(input), frames);
}

void callback(ma_device* dev, void* out, const void*, ma_uint32 frames) {
  auto* im = static_cast<MiniaudioDriver::Impl*>(dev->pUserData);
  const auto t0 = std::chrono::steady_clock::now();
  float* o = static_cast<float*>(out);
  const bool mic = im->micOn.load(std::memory_order_acquire);
  if (!mic) im->ring.unprime();
  ma_uint32 done = 0;
  while (done < frames) {
    const int n = static_cast<int>(std::min<ma_uint32>(frames - done, static_cast<ma_uint32>(im->l.size())));
    if (mic) im->ring.read(im->in.data(), n);
    im->engine->process(im->l.data(), im->r.data(), n, mic ? im->in.data() : nullptr);
    im->self->finishBlock(im->l.data(), im->r.data(), n);  // v0.98.1: peak, mono fold
    for (int i = 0; i < n; ++i) {
      o[2 * (done + static_cast<ma_uint32>(i))] = im->l[static_cast<size_t>(i)];
      o[2 * (done + static_cast<ma_uint32>(i)) + 1] = im->r[static_cast<size_t>(i)];
    }
    done += static_cast<ma_uint32>(n);
  }
  const double spent = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  const float l = static_cast<float>(spent * im->sampleRate / std::max<ma_uint32>(1, frames));
  const float old = im->load->load(std::memory_order_relaxed);
  im->load->store(old + (l - old) * 0.05f, std::memory_order_relaxed);
  im->meter->add(spent * 1e6, 1e6 * frames / im->sampleRate);  // v0.98.0: the worst call
}

// v0.98.1: an ALSA device by its name ("hw:CARD=...,DEV=0").
void alsaId(const std::string& name, ma_device_id& id) {
  std::memset(&id, 0, sizeof id);
  std::snprintf(id.alsa, sizeof id.alsa, "%s", name.c_str());
}

}  // namespace

MiniaudioDriver::MiniaudioDriver() : impl_(std::make_unique<Impl>()) { impl_->self = this; }

MiniaudioDriver::~MiniaudioDriver() { stop(); }

bool MiniaudioDriver::start(og::Engine& engine, int sampleRate, int periodFrames, std::string* error) {
  stop();
  impl_->engine = &engine;
  impl_->load = &load_;
  impl_->meter = &meter_;
  impl_->sampleRate = sampleRate;
  impl_->period = periodFrames;
  impl_->l.assign(8192, 0.0f);
  impl_->r.assign(8192, 0.0f);
  impl_->in.assign(8192, 0.0f);
  impl_->ring.allocate();
  ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
  cfg.playback.format = ma_format_f32;
  cfg.playback.channels = 2;
  cfg.sampleRate = static_cast<ma_uint32>(sampleRate);
  cfg.periodSizeInFrames = static_cast<ma_uint32>(periodFrames);
  cfg.dataCallback = callback;
  cfg.pUserData = impl_.get();
  ma_device_id id;
  ma_context* context = nullptr;
  if (!alsaDevice_.empty()) {
    // The ALSA backend alone (never PulseAudio, which would be PipeWire on
    // the device), the device by name.
    const ma_backend backends[] = {ma_backend_alsa};
    if (ma_context_init(backends, 1, nullptr, &impl_->context) != MA_SUCCESS) {
      if (error) *error = "miniaudio: no ALSA (libasound.so.2)";
      return false;
    }
    impl_->contextOpen = true;
    context = &impl_->context;
    alsaId(alsaDevice_, id);
    cfg.playback.pDeviceID = &id;
    cfg.periods = static_cast<ma_uint32>(periods_);
    cfg.noPreSilencedOutputBuffer = MA_TRUE;
    cfg.noClip = MA_TRUE;
  }
  if (ma_device_init(context, &cfg, &impl_->device) != MA_SUCCESS) {
    if (error) *error = alsaDevice_.empty() ? "no audio output device" : "the ALSA device " + alsaDevice_ + " did not open (in use?)";
    stop();
    return false;
  }
  impl_->open = true;
  if (ma_device_start(&impl_->device) != MA_SUCCESS) {
    if (error) *error = "the audio output did not start";
    stop();
    return false;
  }
  return true;
}

std::string MiniaudioDriver::describe() const {
  if (!impl_->open) return name();
  const ma_device& d = impl_->device;
  char buf[200];
  std::snprintf(buf, sizeof buf, "miniaudio (%s) %s, %s, %u Hz, %u x %u frames", ma_get_backend_name(d.pContext->backend),
                alsaDevice_.empty() ? "default device" : alsaDevice_.c_str(), ma_get_format_name(d.playback.internalFormat),
                d.playback.internalSampleRate, d.playback.internalPeriodSizeInFrames, d.playback.internalPeriods);
  return buf;
}

void MiniaudioDriver::setMic(bool wanted) {
  Impl& im = *impl_;
  if (!im.open || wanted == im.captureOpen) return;
  if (!wanted) {
    im.micOn.store(false, std::memory_order_release);
    ma_device_uninit(&im.capture);
    im.captureOpen = false;
    mic_ = 0;
    return;
  }
  if (im.captureFailed) return;  // asked once: no microphone, or not allowed
  ma_device_config cfg = ma_device_config_init(ma_device_type_capture);
  cfg.capture.format = ma_format_f32;
  cfg.capture.channels = 1;
  cfg.sampleRate = static_cast<ma_uint32>(im.sampleRate);
  cfg.periodSizeInFrames = static_cast<ma_uint32>(im.period);
  cfg.dataCallback = captureCallback;
  cfg.pUserData = &im;
  ma_device_id id;
  if (!alsaDevice_.empty()) {
    alsaId(alsaDevice_, id);
    cfg.capture.pDeviceID = &id;
  }
  im.ring.restart(im.period);
  if (ma_device_init(im.contextOpen ? &im.context : nullptr, &cfg, &im.capture) != MA_SUCCESS) {
    im.captureFailed = true;
    mic_ = -1;
    std::fprintf(stderr, "microphone: no input device (MIC stays silent; use SOURCE SAMPLE or CH)\n");
    return;
  }
  if (ma_device_start(&im.capture) != MA_SUCCESS) {
    ma_device_uninit(&im.capture);
    im.captureFailed = true;
    mic_ = -1;
    std::fprintf(stderr, "microphone: the input did not start\n");
    return;
  }
  im.captureOpen = true;
  mic_ = 1;
  im.micOn.store(true, std::memory_order_release);
  // What the buffers add between the microphone and the engine: the capture
  // period, then one to four periods waiting in the ring (the output and the
  // sound card add their own).
  const double capMs = 1000.0 * im.capture.capture.internalPeriodSizeInFrames /
                       std::max<ma_uint32>(1, im.capture.capture.internalSampleRate);
  const double perMs = 1000.0 * im.period / im.sampleRate;
  std::printf("microphone: on (capture period %.1f ms, ring %.1f .. %.1f ms, output period %.1f ms)\n", capMs, perMs,
              4.0 * perMs, perMs);
}

void MiniaudioDriver::stop() {
  if (impl_ && impl_->captureOpen) {
    impl_->micOn.store(false, std::memory_order_release);
    ma_device_uninit(&impl_->capture);
    impl_->captureOpen = false;
  }
  if (impl_ && impl_->open) {
    ma_device_uninit(&impl_->device);
    impl_->open = false;
  }
  if (impl_ && impl_->contextOpen) {
    ma_context_uninit(&impl_->context);
    impl_->contextOpen = false;
  }
}

}  // namespace og::platform
