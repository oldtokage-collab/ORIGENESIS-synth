#include "sample_edit.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>

#include "wav.h"

namespace og {
namespace {

AudioData emptyLike(const AudioData& in, size_t frames) {
  AudioData o;
  o.channels = in.channels;
  o.sampleRate = in.sampleRate;
  // v0.98.8.2: each channel made in place (no temporary channel copied, as
  // readWav() in v0.98.8.1).
  o.samples.resize(in.samples.size());
  for (std::vector<float>& c : o.samples) c.assign(frames, 0.0f);
  return o;
}

// v0.98.8.5.1 (Gemini's review #4): the processes in place on EDIT's cut
// (S..E), not on another copy of it: the sound, its cut and nothing more.
void gainIn(AudioData& o, double db) {
  const float g = static_cast<float>(std::pow(10.0, db / 20.0));
  for (auto& ch : o.samples) {
    for (float& x : ch) x *= g;
  }
}

void normalizeIn(AudioData& o, double peakDb) {
  float peak = 0.0f;
  for (const auto& ch : o.samples) {
    for (float x : ch) peak = std::max(peak, std::fabs(x));
  }
  if (peak <= 0.0f) return;
  gainIn(o, peakDb - 20.0 * std::log10(peak));
}

void fadeIn(AudioData& o, double inMs, double outMs) {
  const size_t n = o.frames();
  const size_t fi = std::min(n, static_cast<size_t>(std::max(0.0, inMs) * o.sampleRate / 1000.0));
  const size_t fo = std::min(n, static_cast<size_t>(std::max(0.0, outMs) * o.sampleRate / 1000.0));
  for (auto& ch : o.samples) {
    for (size_t i = 0; i < fi; ++i) ch[i] *= static_cast<float>(i) / static_cast<float>(fi);
    for (size_t i = 0; i < fo; ++i) ch[n - 1 - i] *= static_cast<float>(i) / static_cast<float>(fo);
  }
}

void reverseIn(AudioData& o) {
  for (auto& ch : o.samples) std::reverse(ch.begin(), ch.end());
}

void crushIn(AudioData& o, int bits, int downsample) {
  const float step = 2.0f / std::exp2(static_cast<float>(std::clamp(bits, 1, 24)));
  downsample = std::max(1, downsample);
  for (auto& ch : o.samples) {
    float held = 0.0f;
    for (size_t i = 0; i < ch.size(); ++i) {
      if (i % static_cast<size_t>(downsample) == 0) held = std::round(ch[i] / step) * step;
      ch[i] = held;
    }
  }
}

// PITCH on [start, end) of `in`: each channel converted straight from it.
AudioData pitchRange(const AudioData& in, size_t start, size_t end, double semitones, const EditProgress& progress) {
  // Played back faster by r: same as converting from rate sr to sr / r.
  const double r = std::exp2(semitones / 12.0);
  AudioData o;
  o.channels = in.channels;
  o.sampleRate = in.sampleRate;
  const size_t nch = in.samples.size();
  for (size_t c = 0; c < nch; ++c) {  // v0.98.8.2: progress (and a stop) per channel
    if (progress && !progress(static_cast<double>(c) / static_cast<double>(nch))) return AudioData{};
    o.samples.push_back(resample(in.samples[c].data() + start, end - start, in.sampleRate, in.sampleRate / r));
  }
  if (progress) progress(1.0);
  return o;
}

// STRETCH on [start, end) of `in`; the channels' sum for the alignment search
// is added up where it is read (no mono copy; the same floats as before).
AudioData stretchRange(const AudioData& in, size_t start, size_t end, double factor, double grainMs, const EditProgress& progress) {
  factor = std::clamp(factor, 0.25, 4.0);
  const size_t n = end - start;
  const int grain = std::max(64, static_cast<int>(grainMs * in.sampleRate / 1000.0)) & ~1;
  const int hopOut = grain / 2;  // Hann windows at 50 % overlap sum to 1
  const double hopIn = hopOut / factor;
  const size_t outN = static_cast<size_t>(static_cast<double>(n) * factor);
  AudioData o = emptyLike(in, outN + static_cast<size_t>(grain));
  std::vector<float> win(static_cast<size_t>(grain));
  for (int i = 0; i < grain; ++i) win[static_cast<size_t>(i)] = 0.5f - 0.5f * std::cos(6.283185307f * i / grain);
  auto mono = [&](size_t i) {
    float v = 0.0f;
    for (const auto& ch : in.samples) v += ch[start + i];
    return v;
  };
  // WSOLA-style: each grain starts near its nominal input position, at the
  // offset that best continues the previous grain (no phase cancellation).
  const long tol = grain / 4;
  long prevIn = -1;
  for (size_t k = 0;; ++k) {
    const size_t outPos = k * static_cast<size_t>(hopOut);
    if (outPos >= outN) break;
    if (progress && (k & 63) == 0 && !progress(static_cast<double>(outPos) / static_cast<double>(std::max<size_t>(1, outN))))
      return AudioData{};  // v0.98.8.2: stopped
    long nominal = static_cast<long>(static_cast<double>(k) * hopIn);
    long inPosL = nominal;
    if (prevIn >= 0) {
      const long want = prevIn + hopOut;  // natural continuation of the last grain
      double best = -1e30;
      for (long d = -tol; d <= tol; d += 2) {
        const long cand = nominal + d;
        if (cand < 0 || cand + hopOut >= static_cast<long>(n) || want + hopOut >= static_cast<long>(n)) continue;
        double acc = 0.0;
        for (long i = 0; i < hopOut; i += 2)
          acc += static_cast<double>(mono(static_cast<size_t>(cand + i))) * mono(static_cast<size_t>(want + i));
        if (acc > best) {
          best = acc;
          inPosL = cand;
        }
      }
    }
    prevIn = inPosL;
    const size_t inPos = static_cast<size_t>(std::max(0L, inPosL));
    for (size_t c = 0; c < in.samples.size(); ++c) {
      for (int i = 0; i < grain; ++i) {
        const size_t s = inPos + static_cast<size_t>(i);
        if (s >= n) break;
        o.samples[c][outPos + static_cast<size_t>(i)] += in.samples[c][start + s] * win[static_cast<size_t>(i)];
      }
    }
  }
  for (auto& ch : o.samples) ch.resize(outN);
  if (progress) progress(1.0);
  return o;
}

}  // namespace

AudioData trimSample(const AudioData& in, double startSec, double endSec) {
  const size_t n = in.frames();
  const size_t a = std::min(n, static_cast<size_t>(std::max(0.0, startSec) * in.sampleRate));
  size_t b = endSec <= 0.0 ? n : std::min(n, static_cast<size_t>(endSec * in.sampleRate));
  if (b < a) b = a;
  AudioData o = emptyLike(in, b - a);
  for (size_t c = 0; c < in.samples.size(); ++c) std::copy(in.samples[c].begin() + a, in.samples[c].begin() + b, o.samples[c].begin());
  return o;
}

AudioData normalizeSample(const AudioData& in, double peakDb) {
  AudioData o = in;
  normalizeIn(o, peakDb);
  return o;
}

AudioData fadeSample(const AudioData& in, double inMs, double outMs) {
  AudioData o = in;
  fadeIn(o, inMs, outMs);
  return o;
}

AudioData reverseSample(const AudioData& in) {
  AudioData o = in;
  reverseIn(o);
  return o;
}

AudioData gainSample(const AudioData& in, double db) {
  AudioData o = in;
  gainIn(o, db);
  return o;
}

AudioData pitchSample(const AudioData& in, double semitones, const EditProgress& progress) {
  return pitchRange(in, 0, in.frames(), semitones, progress);
}

AudioData stretchSample(const AudioData& in, double factor, double grainMs, const EditProgress& progress) {
  return stretchRange(in, 0, in.frames(), factor, grainMs, progress);
}

AudioData crushSample(const AudioData& in, int bits, int downsample) {
  AudioData o = in;
  crushIn(o, bits, downsample);
  return o;
}

AudioData recordingToAudio(const float* left, const float* right, long long frames, double sampleRate,
                           bool trimSilence) {
  AudioData a;
  a.channels = 2;
  a.sampleRate = sampleRate;
  long long s = 0, e = std::max(0LL, frames);
  if (trimSilence) {
    const float th = 0.001f;  // -60 dBFS
    while (s < e && std::fabs(left[s]) < th && std::fabs(right[s]) < th) ++s;
    while (e > s && std::fabs(left[e - 1]) < th && std::fabs(right[e - 1]) < th) --e;
  }
  a.samples.assign(2, {});
  a.samples[0].assign(left + s, left + e);
  a.samples[1].assign(right + s, right + e);
  return a;
}

bool saveSampleWav(const std::string& path, const AudioData& a, std::string* error) {
  if (a.samples.empty()) {
    if (error) *error = "no audio";
    return false;
  }
  // v0.98.8.2: mono stays mono, and the file is written 4096 frames at a
  // time (before: always stereo, the whole file built in memory first).
  const int ch = a.samples.size() > 1 ? 2 : 1;
  // v0.98.8.5.1 (review #9): written as <path>.tmp, named when complete.
  const std::string tmp = path + ".tmp";
  WavStreamWriter w;
  if (!w.open(tmp, ch, static_cast<int>(std::lround(a.sampleRate)), error)) return false;
  const size_t n = a.frames();
  std::vector<float> buf(4096 * static_cast<size_t>(ch));
  bool ok = true;
  for (size_t i0 = 0; i0 < n && ok; i0 += 4096) {
    const size_t m = std::min<size_t>(4096, n - i0);
    for (size_t i = 0; i < m; ++i)
      for (int c = 0; c < ch; ++c) buf[i * static_cast<size_t>(ch) + static_cast<size_t>(c)] = a.samples[static_cast<size_t>(c)][i0 + i];
    ok = w.write(buf.data(), m);
  }
  ok = w.close() && ok;
  if (!ok && error) *error = "cannot write " + path;
  return commitWavFile(tmp, path, ok, ok ? error : nullptr);
}

size_t editLength(size_t frames, EditKind kind, const EditParams& p) {
  switch (kind) {
    // v0.98.8.6: the result's own length (it had 64 frames to spare, and a
    // sound of exactly the limit's half could not be stretched x2). PITCH:
    // resample()'s rounding may give one frame more.
    case EditKind::Pitch: return static_cast<size_t>(std::llround(static_cast<double>(frames) / std::exp2(p.semitones / 12.0))) + 1;
    case EditKind::Stretch: return static_cast<size_t>(static_cast<double>(frames) * std::clamp(p.factor, 0.25, 4.0));
    default: return frames;
  }
}

AudioData editSample(const AudioData& in, EditKind kind, const EditParams& p, size_t start, size_t end,
                     const EditProgress& progress) {
  const size_t n = in.frames();
  end = std::min(end, n);
  start = std::min(start, end);
  // v0.98.8.5.1 (Gemini's review #4): PITCH and STRETCH read S..E of the
  // sound directly; the others change the cut in place. At most the sound and
  // the result are in memory (they were three or four).
  if (kind == EditKind::Pitch) return pitchRange(in, start, end, p.semitones, progress);
  if (kind == EditKind::Stretch) return stretchRange(in, start, end, p.factor, 60.0, progress);
  AudioData part = emptyLike(in, end - start);
  for (size_t c = 0; c < in.samples.size(); ++c)
    std::copy(in.samples[c].begin() + static_cast<std::ptrdiff_t>(start), in.samples[c].begin() + static_cast<std::ptrdiff_t>(end),
              part.samples[c].begin());
  switch (kind) {
    case EditKind::Normalize: normalizeIn(part, p.peakDb); break;
    case EditKind::Fade: fadeIn(part, p.fadeInMs, p.fadeOutMs); break;
    case EditKind::Reverse: reverseIn(part); break;
    case EditKind::Gain: gainIn(part, p.gainDb); break;
    case EditKind::Crush: crushIn(part, p.bits, p.down); break;
    default: break;  // TRIM: the cut itself
  }
  return part;
}

std::string uniqueSamplePath(const std::string& dir, const std::string& base) {
  const std::string pre = dir.empty() ? base : dir + "/" + base;
  for (int k = 1; k < 10000; ++k) {
    const std::string p = k == 1 ? pre + ".wav" : pre + "_" + std::to_string(k) + ".wav";
    std::ifstream f(p);
    if (!f.good()) return p;
  }
  return pre + "_new.wav";
}

}  // namespace og
