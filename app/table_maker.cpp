#include "table_maker.h"

#include <algorithm>
#include <cmath>

#include "core/fft.h"
#include "pitch.h"
#include "wav.h"

namespace og {

namespace {

// 4-point Hermite at a fractional position (the ends held).
double sampleAt(const std::vector<float>& x, double pos) {
  const int64_t n = static_cast<int64_t>(x.size());
  const int64_t i = static_cast<int64_t>(std::floor(pos));
  const double f = pos - static_cast<double>(i);
  auto at = [&](int64_t k) { return static_cast<double>(x[static_cast<size_t>(std::clamp<int64_t>(k, 0, n - 1))]); };
  const double xm1 = at(i - 1), x0 = at(i), x1 = at(i + 1), x2 = at(i + 2);
  const double c1 = 0.5 * (x1 - xm1);
  const double c2 = xm1 - 2.5 * x0 + 2.0 * x1 - 0.5 * x2;
  const double c3 = 0.5 * (x2 - xm1) + 1.5 * (x0 - x1);
  return ((c3 * f + c2) * f + c1) * f + x0;
}

// The first rising zero crossing of a lightly smoothed copy in [from, to); -1 none.
double risingZero(const std::vector<float>& x, double from, double to, double period) {
  const int64_t n = static_cast<int64_t>(x.size());
  const int len = std::max(1, static_cast<int>(period / 8.0));
  auto smooth = [&](int64_t i) {
    double s = 0.0;
    for (int k = -len / 2; k <= len / 2; ++k) s += x[static_cast<size_t>(std::clamp<int64_t>(i + k, 0, n - 1))];
    return s;
  };
  int64_t a = std::max<int64_t>(1, static_cast<int64_t>(from)), b = std::min<int64_t>(n - 1, static_cast<int64_t>(to));
  double prev = smooth(a - 1);
  for (int64_t i = a; i < b; ++i) {
    const double cur = smooth(i);
    if (prev < 0.0 && cur >= 0.0) return static_cast<double>(i - 1) + prev / (prev - cur);
    prev = cur;
  }
  return -1.0;
}

// One frame: `cycles` periods from `z`, read at 2048 points, averaged; the
// end mismatch taken out as a line; the DC removed.
std::vector<float> cutFrame(const std::vector<float>& x, double z, double period, int cycles) {
  std::vector<double> f(kTableFrameSize, 0.0);
  double startV = 0.0, endV = 0.0;
  for (int j = 0; j < cycles; ++j) {
    const double base = z + j * period;
    for (int t = 0; t < kTableFrameSize; ++t) f[static_cast<size_t>(t)] += sampleAt(x, base + period * t / kTableFrameSize);
    startV += sampleAt(x, base);
    endV += sampleAt(x, base + period);
  }
  const double delta = (endV - startV) / cycles;
  double mean = 0.0;
  for (int t = 0; t < kTableFrameSize; ++t) {
    double& v = f[static_cast<size_t>(t)];
    v = v / cycles - delta * t / kTableFrameSize;
    mean += v;
  }
  mean /= kTableFrameSize;
  std::vector<float> out(kTableFrameSize);
  for (int t = 0; t < kTableFrameSize; ++t) out[static_cast<size_t>(t)] = static_cast<float>(f[static_cast<size_t>(t)] - mean);
  return out;
}

// `cur` turned (circularly) to match `prev` best: cur'[i] = cur[(i + m) % N].
void align(const float* prev, std::vector<float>& cur) {
  const int n = kTableFrameSize;
  std::vector<double> pr(n), pi(n, 0.0), cr(n), ci(n, 0.0);
  for (int i = 0; i < n; ++i) {
    pr[static_cast<size_t>(i)] = prev[i];
    cr[static_cast<size_t>(i)] = cur[static_cast<size_t>(i)];
  }
  fft(pr.data(), pi.data(), n, false);
  fft(cr.data(), ci.data(), n, false);
  // c[m] = sum_i prev[i] cur[i + m] = IFFT(conj(P) C)[m]
  for (int k = 0; k < n; ++k) {
    const double re = pr[static_cast<size_t>(k)] * cr[static_cast<size_t>(k)] + pi[static_cast<size_t>(k)] * ci[static_cast<size_t>(k)];
    const double im = pr[static_cast<size_t>(k)] * ci[static_cast<size_t>(k)] - pi[static_cast<size_t>(k)] * cr[static_cast<size_t>(k)];
    pr[static_cast<size_t>(k)] = re;
    pi[static_cast<size_t>(k)] = im;
  }
  fft(pr.data(), pi.data(), n, true);
  int best = 0;
  for (int m = 1; m < n; ++m)
    if (pr[static_cast<size_t>(m)] > pr[static_cast<size_t>(best)]) best = m;
  if (best == 0) return;
  std::vector<float> turned(static_cast<size_t>(n));
  for (int i = 0; i < n; ++i) turned[static_cast<size_t>(i)] = cur[static_cast<size_t>((i + best) % n)];
  cur.swap(turned);
}

}  // namespace

TableMakeResult makeTable(const std::vector<float>& mono, double rate, size_t start, size_t end, const TableMakeParams& p,
                          const std::vector<PitchFrame>* track) {
  TableMakeResult r;
  end = std::min(end, mono.size());
  if (end <= start || end - start < 4096 || rate <= 0.0) {
    r.error = "too short";
    return r;
  }
  const int count = std::clamp(p.frames, 1, kTableMaxFrames);
  const int cycles = std::clamp(p.cycles, 1, 4);
  // Where the sound is pitched, and its period there.
  struct Place {
    double centre, period;
  };
  std::vector<Place> pitched;
  if (p.hz > 0.0) {
    const double period = rate / p.hz;
    for (size_t at = start; at + 1024 < end; at += 512) pitched.push_back({static_cast<double>(at + 512), period});
  } else {
    std::vector<PitchFrame> own;
    if (!track) own = pitchTrack(mono, rate, start, end, 512);
    for (const PitchFrame& f : track ? *track : own)
      if (f.period > 0.0) pitched.push_back({static_cast<double>(f.at) + 512.0, f.period});
  }
  if (pitched.empty()) {
    r.error = "unpitched";
    return r;
  }
  {  // the median pitch
    std::vector<double> ps;
    for (const Place& pl : pitched) ps.push_back(pl.period);
    std::nth_element(ps.begin(), ps.begin() + static_cast<std::ptrdiff_t>(ps.size() / 2), ps.end());
    r.hz = rate / ps[ps.size() / 2];
  }
  const int v = static_cast<int>(pitched.size());
  float peak = 0.0f;
  for (int k = 0; k < count; ++k) {
    const int idx = p.first ? 0 : std::clamp(static_cast<int>(std::lround((k + 0.5) * v / count - 0.5)), 0, v - 1);
    const Place& pl = pitched[static_cast<size_t>(idx)];
    const double period = pl.period;
    int cyc = cycles;
    double z = risingZero(mono, pl.centre - period / 2.0, pl.centre + 2.0 * period, period);
    if (z < 0.0) z = pl.centre;
    while (cyc > 1 && z + cyc * period + 3.0 > static_cast<double>(end)) --cyc;  // within S..E
    while (z + cyc * period + 3.0 > static_cast<double>(end) && z - period >= static_cast<double>(start)) z -= period;
    std::vector<float> f = cutFrame(mono, z, period, cyc);
    if (p.align && k > 0) align(r.frames.data() + static_cast<size_t>(k - 1) * kTableFrameSize, f);
    float fp = 0.0f;
    for (float x : f) fp = std::max(fp, std::fabs(x));
    peak = std::max(peak, fp);
    r.frames.insert(r.frames.end(), f.begin(), f.end());
    r.places.push_back(static_cast<size_t>(std::max(0.0, z)));
  }
  // Every frame to the same peak (0.9).
  for (int k = 0; k < count; ++k) {
    float* f = r.frames.data() + static_cast<size_t>(k) * kTableFrameSize;
    float fp = 0.0f;
    for (int t = 0; t < kTableFrameSize; ++t) fp = std::max(fp, std::fabs(f[t]));
    if (fp > 1e-6f)
      for (int t = 0; t < kTableFrameSize; ++t) f[t] *= 0.9f / fp;
  }
  r.count = count;
  r.ok = peak > 1e-6f;
  if (!r.ok) r.error = "silent";
  return r;
}

TableMakeResult makeSingleWave(const std::vector<float>& mono, double rate, size_t at, size_t end, const TableMakeParams& p) {
  // A quarter of a second from `at` (at least 4096 samples), one frame.
  const size_t span = std::max<size_t>(4096, static_cast<size_t>(rate * 0.25));
  const size_t a = at, b = std::min(std::min(end, mono.size()), at + span);  // never before S
  TableMakeParams q = p;
  q.frames = 1;
  q.align = false;
  q.first = true;
  return makeTable(mono, rate, a, b, q);
}

bool saveTable(const std::string& path, const TableMakeResult& t, std::string* error) {
  if (!t.ok || t.frames.empty()) {
    if (error) *error = "no table";
    return false;
  }
  // v0.98.8.5.1 (review #9): written as <path>.tmp, named when complete.
  const std::string tmp = path + ".tmp";
  WavStreamWriter w;
  if (!w.open(tmp, 1, 48000, error)) return false;
  bool ok = w.write(t.frames.data(), t.frames.size());
  ok = w.close() && ok;
  if (!ok && error) *error = "cannot write " + path;
  return commitWavFile(tmp, path, ok, ok ? error : nullptr);
}

}  // namespace og
