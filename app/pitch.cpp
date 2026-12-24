#include "pitch.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "wav.h"

namespace og {

namespace {

// Parabola through (x-1, a), (x, b), (x+1, c): the offset of its lowest point.
double parabola(double a, double b, double c) {
  const double den = a - 2.0 * b + c;
  return std::fabs(den) < 1e-12 ? 0.0 : std::clamp(0.5 * (a - c) / den, -1.0, 1.0);
}

}  // namespace

std::vector<PitchFrame> pitchTrack(const std::vector<float>& mono, double sampleRate, size_t start, size_t end, size_t hop,
                                   float loudRef) {
  std::vector<PitchFrame> out;
  const size_t n = mono.size();
  end = std::min(end, n);
  if (end <= start || end - start < 4096 || sampleRate <= 0.0) return out;
  if (loudRef <= 0.0f)
    for (size_t i = start; i < end; ++i) loudRef = std::max(loudRef, std::fabs(mono[i]));
  if (loudRef < 1e-4f) return out;
  // A quarter of the rate (a box of 4: enough below 1 kHz).
  constexpr int kDec = 4;
  const double rate = sampleRate / kDec;
  std::vector<float> y((end - start) / kDec);
  for (size_t i = 0; i < y.size(); ++i) {
    const float* p = mono.data() + start + i * kDec;
    y[i] = 0.25f * (p[0] + p[1] + p[2] + p[3]);
  }
  const int tauMin = std::max(2, static_cast<int>(rate / 1000.0));
  const int tauMax = static_cast<int>(rate / 50.0);
  const int w = tauMax + 16;  // the window holds the longest period
  const size_t step = hop == 0 ? static_cast<size_t>(w) : std::max<size_t>(1, hop / kDec);
  const float loud = loudRef * 0.05f;  // a frame quieter than -26 dB of the peak is left out
  std::vector<double> d(static_cast<size_t>(tauMax + 2)), cm(static_cast<size_t>(tauMax + 2));
  std::vector<double> near(13, 0.0);
  for (size_t i = 0; i + static_cast<size_t>(w + tauMax + 2) <= y.size(); i += step) {
    PitchFrame f;
    f.at = start + i * kDec;
    double e = 0.0;
    for (int j = 0; j < w; ++j) e += static_cast<double>(y[i + static_cast<size_t>(j)]) * y[i + static_cast<size_t>(j)];
    f.loud = std::sqrt(e / w) >= loud * 0.5;
    if (!f.loud) {
      out.push_back(f);
      continue;
    }
    double sum = 0.0;
    cm[0] = 1.0;
    for (int tau = 1; tau <= tauMax + 1; ++tau) {
      double sq = 0.0;
      for (int j = 0; j < w; ++j) {
        const double v = static_cast<double>(y[i + static_cast<size_t>(j)]) - y[i + static_cast<size_t>(j + tau)];
        sq += v * v;
      }
      d[static_cast<size_t>(tau)] = sq;
      sum += sq;
      cm[static_cast<size_t>(tau)] = sum > 0.0 ? sq * tau / sum : 1.0;
    }
    int t = -1;
    for (int tau = tauMin; tau <= tauMax; ++tau) {
      if (cm[static_cast<size_t>(tau)] < 0.15) {
        while (tau + 1 <= tauMax && cm[static_cast<size_t>(tau + 1)] < cm[static_cast<size_t>(tau)]) ++tau;
        t = tau;
        break;
      }
    }
    if (t < 0) {  // not pitched (a consonant, noise)
      out.push_back(f);
      continue;
    }
    const double tf = t + parabola(cm[static_cast<size_t>(t - 1)], cm[static_cast<size_t>(t)], cm[static_cast<size_t>(t + 1)]);
    // Refined at the full rate around kDec x the period.
    const size_t at = f.at;
    const int fw = w * kDec;
    const int centre = static_cast<int>(std::lround(tf * kDec));
    double best = 1e300;
    int bt = centre;
    for (int k = -6; k <= 6; ++k) {
      const int tau = centre + k;
      double sq = 0.0;
      if (tau < 2 || at + static_cast<size_t>(fw + tau) > n) {
        sq = 1e300;
      } else {
        for (int j = 0; j < fw; ++j) {
          const double v = static_cast<double>(mono[at + static_cast<size_t>(j)]) - mono[at + static_cast<size_t>(j + tau)];
          sq += v * v;
        }
      }
      near[static_cast<size_t>(k + 6)] = sq;
      if (sq < best) {
        best = sq;
        bt = tau;
      }
    }
    double period = bt;
    const int bk = bt - centre + 6;
    if (bk > 0 && bk < 12 && near[static_cast<size_t>(bk - 1)] < 1e299 && near[static_cast<size_t>(bk + 1)] < 1e299)
      period += parabola(near[static_cast<size_t>(bk - 1)], near[static_cast<size_t>(bk)], near[static_cast<size_t>(bk + 1)]);
    if (period > 1.0) f.period = period;
    out.push_back(f);
  }
  return out;
}

PitchResult detectPitch(const std::vector<float>& mono, double sampleRate, double maxSeconds) {
  PitchResult r;
  const size_t n = mono.size();
  if (n < 4096 || sampleRate <= 0.0) return r;
  float peak = 0.0f;
  for (float x : mono) peak = std::max(peak, std::fabs(x));
  if (peak < 1e-4f) return r;
  // From where the sound begins, at most maxSeconds.
  size_t start = 0;
  while (start < n && std::fabs(mono[start]) < peak * 0.05f) ++start;
  const size_t end = std::min(n, start + static_cast<size_t>(maxSeconds * sampleRate));
  return pitchOfTrack(pitchTrack(mono, sampleRate, start, end, 0, peak), sampleRate);
}

PitchResult pitchOfTrack(const std::vector<PitchFrame>& track, double sampleRate) {
  PitchResult r;
  std::vector<double> found;
  int loudFrames = 0;
  for (const PitchFrame& f : track) {
    loudFrames += f.loud ? 1 : 0;
    if (f.period > 0.0) found.push_back(sampleRate / f.period);
  }
  if (loudFrames == 0) return r;
  r.voiced = static_cast<float>(found.size()) / static_cast<float>(loudFrames);
  if (found.size() < 3 || r.voiced < 0.3f) return r;
  std::nth_element(found.begin(), found.begin() + static_cast<std::ptrdiff_t>(found.size() / 2), found.end());
  r.hz = found[found.size() / 2];
  const double semis = 12.0 * std::log2(r.hz / 440.0);
  r.note = std::clamp(static_cast<int>(std::lround(69.0 + semis)), 0, 127);
  r.cents = static_cast<float>((69.0 + semis - r.note) * 100.0);
  r.ok = true;
  return r;
}

PitchResult detectPitchMixed(const std::vector<std::vector<float>>& chans, double sampleRate, double maxSeconds) {
  // v0.98.8.5.1 (review #3): what detectPitch does on the channels' average,
  // with only the part it looks at mixed (at most maxSeconds), not a copy of
  // the whole sound; one channel is read as it is.
  if (chans.empty()) return {};
  if (chans.size() == 1) return detectPitch(chans[0], sampleRate, maxSeconds);
  size_t n = chans[0].size();
  for (const auto& c : chans) n = std::min(n, c.size());
  if (n < 4096 || sampleRate <= 0.0) return {};
  const float k = 1.0f / static_cast<float>(chans.size());
  auto mix = [&](size_t i) {
    float v = 0.0f;
    for (const auto& c : chans) v += c[i];
    return v * k;
  };
  float peak = 0.0f;
  for (size_t i = 0; i < n; ++i) peak = std::max(peak, std::fabs(mix(i)));
  if (peak < 1e-4f) return {};
  size_t start = 0;
  while (start < n && std::fabs(mix(start)) < peak * 0.05f) ++start;
  const size_t end = std::min(n, start + static_cast<size_t>(maxSeconds * sampleRate));
  std::vector<float> part(end - start);
  for (size_t i = 0; i < part.size(); ++i) part[i] = mix(start + i);
  return pitchOfTrack(pitchTrack(part, sampleRate, 0, part.size(), 0, peak), sampleRate);
}

PitchResult detectPitchOfFile(const std::string& path) {
  // v0.98.8.5.1: the first 60 s (mono; 30 s stereo) at most, the channels not copied.
  WavData d;
  if (!readWavPart(path, d, 0, 60 * 48000, nullptr) || d.samples.empty()) return {};
  return detectPitchMixed(d.samples, d.sampleRate);
}

}  // namespace og
