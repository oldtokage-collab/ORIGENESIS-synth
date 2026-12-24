#include "analysis.h"

#include <algorithm>
#include <cmath>
#include <deque>

namespace og {

float AudioReport::peakDb() const {
  return peak > 1e-12f ? 20.0f * std::log10(peak) : -240.0f;
}

float AudioReport::rmsDb() const {
  return rms > 1e-12 ? static_cast<float>(20.0 * std::log10(rms)) : -240.0f;
}

namespace {

// Returns detection sample indices for one channel.
std::vector<size_t> detectClicks(const std::vector<float>& x, const ClickDetectorSettings& s) {
  std::vector<size_t> hits;
  const size_t n = x.size();
  if (n < 3) return hits;
  std::vector<float> d2(n, 0.0f);
  for (size_t i = 2; i < n; ++i) {
    const float a = std::isfinite(x[i]) ? x[i] : 0.0f;
    const float b = std::isfinite(x[i - 1]) ? x[i - 1] : 0.0f;
    const float c = std::isfinite(x[i - 2]) ? x[i - 2] : 0.0f;
    d2[i] = std::fabs(a - 2.0f * b + c);
  }
  // Sliding maxima over [i - window, i - guard] (before) and
  // [i + guard, i + window] (after), with monotonic deques.
  const size_t win = static_cast<size_t>(s.windowSamples);
  const size_t guard = static_cast<size_t>(s.guardSamples);
  std::vector<float> before(n, 0.0f), after(n, 0.0f);
  std::deque<size_t> dq;
  for (size_t i = 0; i < n; ++i) {
    if (i >= guard) {
      const size_t add = i - guard;
      while (!dq.empty() && d2[dq.back()] <= d2[add]) dq.pop_back();
      dq.push_back(add);
    }
    while (!dq.empty() && dq.front() + win < i) dq.pop_front();
    before[i] = dq.empty() ? 0.0f : d2[dq.front()];
  }
  dq.clear();
  for (size_t ii = n; ii-- > 0;) {
    if (ii + guard < n) {
      const size_t add = ii + guard;
      while (!dq.empty() && d2[dq.back()] <= d2[add]) dq.pop_back();
      dq.push_back(add);
    }
    while (!dq.empty() && dq.front() > ii + win) dq.pop_front();
    after[ii] = dq.empty() ? 0.0f : d2[dq.front()];
  }
  for (size_t i = 0; i < n; ++i) {
    // Isolated on both sides: an onset of bright sound (which keeps going)
    // is not a click.
    if (d2[i] > s.absThreshold && d2[i] > s.ratio * before[i] && d2[i] > s.ratio * after[i]) {
      hits.push_back(i);
    }
  }
  return hits;
}

}  // namespace

AudioReport analyzeAudio(const std::vector<float>& left, const std::vector<float>& right,
                         double sampleRate, const ClickDetectorSettings& s) {
  AudioReport r;
  const size_t n = std::min(left.size(), right.size());
  r.seconds = static_cast<double>(n) / sampleRate;
  double sumSq = 0.0, sumL = 0.0, sumR = 0.0;
  for (size_t i = 0; i < n; ++i) {
    const float l = left[i], rr = right[i];
    if (!std::isfinite(l) || !std::isfinite(rr)) {
      r.nonFinite += (!std::isfinite(l)) + (!std::isfinite(rr));
      continue;
    }
    r.peak = std::max(r.peak, std::max(std::fabs(l), std::fabs(rr)));
    sumSq += static_cast<double>(l) * l + static_cast<double>(rr) * rr;
    sumL += l;
    sumR += rr;
  }
  if (n > 0) {
    r.rms = std::sqrt(sumSq / (2.0 * static_cast<double>(n)));
    r.dcLeft = sumL / static_cast<double>(n);
    r.dcRight = sumR / static_cast<double>(n);
  }
  std::vector<size_t> hits = detectClicks(left, s);
  std::vector<size_t> hr = detectClicks(right, s);
  hits.insert(hits.end(), hr.begin(), hr.end());
  std::sort(hits.begin(), hits.end());
  const size_t merge = static_cast<size_t>(s.mergeSeconds * sampleRate);
  size_t last = 0;
  bool any = false;
  for (size_t h : hits) {
    if (any && h - last <= merge) continue;
    any = true;
    last = h;
    ++r.clicks;
    if (r.clickTimes.size() < 8) r.clickTimes.push_back(static_cast<double>(h) / sampleRate);
  }
  return r;
}

}  // namespace og
