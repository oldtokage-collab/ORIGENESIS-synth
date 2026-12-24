#include "core/resources.h"

#include <algorithm>
#include <cmath>

#include "core/fft.h"

namespace og {
namespace {

constexpr double kPiD = 3.14159265358979323846;

void normalizeFrames(std::vector<float>& frames, TableNormalize norm) {
  const size_t count = frames.size() / kWaveSize;
  if (norm == TableNormalize::Off || count == 0) return;
  float global = 0.0f;
  std::vector<float> peaks(count, 0.0f);
  for (size_t f = 0; f < count; ++f) {
    for (int i = 0; i < kWaveSize; ++i) peaks[f] = std::max(peaks[f], std::fabs(frames[f * kWaveSize + i]));
    global = std::max(global, peaks[f]);
  }
  for (size_t f = 0; f < count; ++f) {
    const float p = norm == TableNormalize::Row ? peaks[f] : global;
    const float g = p > 1e-9f ? 1.0f / p : 0.0f;
    for (int i = 0; i < kWaveSize; ++i) frames[f * kWaveSize + i] *= g;
  }
}

void removeDc(float* x, int n) {
  double m = 0.0;
  for (int i = 0; i < n; ++i) m += x[i];
  m /= n;
  for (int i = 0; i < n; ++i) x[i] = static_cast<float>(x[i] - m);
}

}  // namespace

float ImageData::luma(int x, int y) const {
  const size_t i = (static_cast<size_t>(y) * width + x) * channels;
  if (channels >= 3) return 0.299f * pixels[i] + 0.587f * pixels[i + 1] + 0.114f * pixels[i + 2];
  return pixels[i];
}

float ImageData::channel(int x, int y, int c) const {
  const size_t i = (static_cast<size_t>(y) * width + x) * channels;
  return pixels[i + static_cast<size_t>(c < channels ? c : 0)];
}

void ImageGrid::build(const ImageData& img) {
  cols_ = 0;
  data_.clear();
  if (img.width <= 0 || img.height <= 0 || img.channels <= 0) return;
  color_ = img.channels >= 3;
  cols_ = std::min(img.width, kMaxCols);
  // v0.98.8.6.1: the file's ratio (a large photo is shrunk as it is read).
  const int fw = img.fileWidth > 0 ? img.fileWidth : img.width, fh = img.fileHeight > 0 ? img.fileHeight : img.height;
  aspect_ = static_cast<float>(fw) / static_cast<float>(fh);
  widthShare_ = 1.0f;
  data_.assign(static_cast<size_t>(kPlanes) * kRows * cols_, 0.0f);
  fillColumns(img, 0, cols_);
}

void ImageGrid::rebuildColumns(const ImageData& img, int c0, int c1) {
  if (img.width <= 0 || img.height <= 0 || img.channels <= 0 || std::min(img.width, kMaxCols) != cols_) {
    build(img);
    return;
  }
  fillColumns(img, std::clamp(c0, 0, cols_), std::clamp(c1, 0, cols_));
}

void ImageGrid::fillColumns(const ImageData& img, int c0, int c1) {
  auto pixel = [&img](int plane, int x, int y) {
    if (plane == Luma) return img.luma(x, y);
    return img.channel(x, y, plane - Red);
  };
  for (int plane = 0; plane < kPlanes; ++plane) {
    for (int row = 0; row < kRows; ++row) {
      // Source rows covered by this grid row (area average when shrinking,
      // linear interpolation when stretching).
      const double y0 = static_cast<double>(row) * img.height / kRows;
      const double y1 = static_cast<double>(row + 1) * img.height / kRows;
      for (int col = c0; col < c1; ++col) {
        const int x0 = static_cast<int>(static_cast<double>(col) * img.width / cols_);
        const int x1 = std::max(x0 + 1, static_cast<int>(static_cast<double>(col + 1) * img.width / cols_));
        double sum = 0.0;
        int count = 0;
        if (y1 - y0 >= 1.0) {
          for (int y = static_cast<int>(y0); y < static_cast<int>(std::ceil(y1)) && y < img.height; ++y) {
            for (int x = x0; x < x1 && x < img.width; ++x) {
              sum += pixel(plane, x, y);
              ++count;
            }
          }
        } else {
          const double yc = (y0 + y1) * 0.5 - 0.5;
          const int ya = std::clamp(static_cast<int>(std::floor(yc)), 0, img.height - 1);
          const int yb = std::min(ya + 1, img.height - 1);
          const double t = std::clamp(yc - ya, 0.0, 1.0);
          for (int x = x0; x < x1 && x < img.width; ++x) {
            sum += pixel(plane, x, ya) * (1.0 - t) + pixel(plane, x, yb) * t;
            ++count;
          }
        }
        data_[(static_cast<size_t>(plane) * kRows + row) * cols_ + col] =
            count ? static_cast<float>(sum / count) : 0.0f;
      }
    }
  }
}

void ImageGrid::buildFromRgb(int cols, bool color, const float* red, const float* green, const float* blue) {
  cols_ = std::clamp(cols, 0, kMaxCols);
  color_ = color;
  const size_t n = static_cast<size_t>(kRows) * cols_;
  data_.resize(kPlanes * n);
  float* luma = data_.data();
  for (size_t i = 0; i < n; ++i) {
    data_[Red * n + i] = red[i];
    data_[Green * n + i] = green[i];
    data_[Blue * n + i] = blue[i];
    luma[i] = 0.299f * red[i] + 0.587f * green[i] + 0.114f * blue[i];
  }
}

ImageData ImageGrid::toImage() const {
  ImageData img;
  img.width = cols_;
  img.height = cols_ > 0 ? kRows : 0;
  img.channels = 1;
  img.pixels.assign(data_.begin(), data_.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(kRows) * cols_));
  return img;
}

float ImageGrid::rowValue(int plane, int rows, int r, int col) const {
  const int r0 = r * kRows / rows;
  const int r1 = std::max(r0 + 1, (r + 1) * kRows / rows);
  float s = 0.0f;
  for (int i = r0; i < r1; ++i) s += at(plane, i, col);
  return s / static_cast<float>(r1 - r0);
}

std::vector<float> resample(const std::vector<float>& in, double inRate, double outRate,
                            const std::atomic<bool>* cancel) {
  return resample(in.data(), in.size(), inRate, outRate, cancel);
}

std::vector<float> resample(const float* in, size_t inSize, double inRate, double outRate,
                            const std::atomic<bool>* cancel) {
  auto cancelled = [cancel] { return cancel && cancel->load(std::memory_order_relaxed); };
  if (inSize == 0 || !(inRate > 0.0) || !(outRate > 0.0) || cancelled()) return {};
  if (std::fabs(inRate - outRate) < 1e-9) return std::vector<float>(in, in + inSize);
  const double ratio = outRate / inRate;
  const double fc = 0.5 * std::min(1.0, ratio) * 0.92;  // cutoff, cycles per input sample
  const int zeros = 16;                                   // kernel half width (zero crossings)
  const double half = zeros / (2.0 * fc);                 // in input samples
  const size_t outLen = static_cast<size_t>(std::llround(static_cast<double>(inSize) * ratio));
  std::vector<float> out(outLen, 0.0f);
  const int64_t n = static_cast<int64_t>(inSize);
  // v0.96.6: where an output falls on an input sample (every output of the
  // 2:1 halving that builds the sample levels), the offsets t - k are whole
  // numbers, the same for every output: their sinc and window come from a
  // table made once (the same expressions, so the result is bit for bit the
  // one computed tap by tap).
  const int64_t reach = static_cast<int64_t>(std::floor(half));
  // v0.98.8.5: whole-number rates (44100 -> 48000 = 147 : 160) put the
  // outputs on L phases only (t = o * M / L): the sinc and the window of each
  // phase come from a table made once, instead of sin / cos for every tap of
  // every output (12 tapes of 7.5 s took 88 s on the device). A whole-number
  // t (phase 0, and every output of the 2:1 halving) stays on the path below,
  // bit for bit as before.
  const auto whole = [](double r) { return r >= 1.0 && r < 2147483647.0 && std::fabs(r - std::round(r)) < 1e-9; };
  if (whole(inRate) && whole(outRate)) {
    int64_t a = std::llround(outRate), b = std::llround(inRate);
    while (b != 0) {
      const int64_t r = a % b;
      a = b;
      b = r;
    }
    const int64_t L = std::llround(outRate) / a, M = std::llround(inRate) / a;  // ratio = L / M
    if (L > 1 && L <= 8192 && static_cast<size_t>(L) * 2 <= outLen) {
      // Phase p (t = base + p / L): taps d = dLo(p) .. dLo(p) + count - 1,
      // x = p / L - d, the same expressions as the taps computed one by one.
      const int64_t span = 2 * reach + 3;
      std::vector<double> phS(static_cast<size_t>(L * span)), phW(phS.size());
      std::vector<int64_t> dLo(static_cast<size_t>(L)), dN(static_cast<size_t>(L));
      for (int64_t p = 0; p < L; ++p) {
        const double fr = static_cast<double>(p) / static_cast<double>(L);
        const int64_t lo = static_cast<int64_t>(std::ceil(fr - half)), hi = static_cast<int64_t>(std::floor(fr + half));
        dLo[static_cast<size_t>(p)] = lo;
        dN[static_cast<size_t>(p)] = std::min(span, hi - lo + 1);
        for (int64_t i = 0; i < dN[static_cast<size_t>(p)]; ++i) {
          const double x = fr - static_cast<double>(lo + i);
          const size_t at = static_cast<size_t>(p * span + i);
          phS[at] = std::fabs(x) < 1e-12 ? 2.0 * fc : std::sin(2.0 * kPiD * fc * x) / (kPiD * x);
          phW[at] = 0.42 + 0.5 * std::cos(kPiD * x / half) + 0.08 * std::cos(2.0 * kPiD * x / half);
        }
      }
      for (size_t o = 0; o < outLen; ++o) {
        if ((o & 4095u) == 0 && cancelled()) return {};
        const int64_t num = static_cast<int64_t>(o) * M;
        const int64_t base = num / L, p = num % L;
        double acc = 0.0;
        const size_t row = static_cast<size_t>(p * span);
        const int64_t lo = dLo[static_cast<size_t>(p)], cnt = dN[static_cast<size_t>(p)];
        for (int64_t i = 0; i < cnt; ++i) {
          const int64_t k = base + lo + i;
          if (k < 0 || k >= n) continue;
          acc += in[static_cast<size_t>(k)] * phS[row + static_cast<size_t>(i)] * phW[row + static_cast<size_t>(i)];
        }
        out[o] = static_cast<float>(acc);
      }
      return out;
    }
  }
  std::vector<double> tabS(static_cast<size_t>(2 * reach + 1)), tabW(tabS.size());
  for (int64_t j = -reach; j <= reach; ++j) {
    const double x = static_cast<double>(j);
    tabS[static_cast<size_t>(j + reach)] = std::fabs(x) < 1e-12 ? 2.0 * fc : std::sin(2.0 * kPiD * fc * x) / (kPiD * x);
    tabW[static_cast<size_t>(j + reach)] =
        0.42 + 0.5 * std::cos(kPiD * x / half) + 0.08 * std::cos(2.0 * kPiD * x / half);
  }
  for (size_t o = 0; o < outLen; ++o) {
    if ((o & 4095u) == 0 && cancelled()) return {};
    const double t = static_cast<double>(o) / ratio;
    const int64_t k0 = static_cast<int64_t>(std::ceil(t - half));
    const int64_t k1 = static_cast<int64_t>(std::floor(t + half));
    double acc = 0.0;
    const int64_t ti = static_cast<int64_t>(t);
    if (static_cast<double>(ti) == t) {
      for (int64_t k = std::max<int64_t>(k0, 0); k <= std::min<int64_t>(k1, n - 1); ++k) {
        const size_t j = static_cast<size_t>(ti - k + reach);
        acc += in[static_cast<size_t>(k)] * tabS[j] * tabW[j];
      }
      out[o] = static_cast<float>(acc);
      continue;
    }
    for (int64_t k = std::max<int64_t>(k0, 0); k <= std::min<int64_t>(k1, n - 1); ++k) {
      const double x = t - static_cast<double>(k);
      const double s = std::fabs(x) < 1e-12 ? 2.0 * fc : std::sin(2.0 * kPiD * fc * x) / (kPiD * x);
      const double w = 0.42 + 0.5 * std::cos(kPiD * x / half) + 0.08 * std::cos(2.0 * kPiD * x / half);
      acc += in[static_cast<size_t>(k)] * s * w;
    }
    out[o] = static_cast<float>(acc);
  }
  return out;
}

void SampleData::store(int level, const std::vector<std::vector<float>>& chans) const {
  auto lv = std::make_unique<Level>();
  lv->frames = chans.empty() ? 0 : static_cast<int64_t>(chans[0].size());
  float hi = 0.0f, lo = 0.0f;
  for (const std::vector<float>& v : chans)
    for (float x : v) {
      hi = std::max(hi, x);
      lo = std::min(lo, x);
    }
  // Within 16 bits at 1 / 32768 (-1 .. 32767 / 32768: a 16-bit file is kept
  // exactly, -32768 too; v0.98.8.6.1, Gemini's review #5): 1 / 32768;
  // louder: the larger of the positive peak at 32767, the negative at -32768.
  constexpr float kFull = 32767.0f / 32768.0f;
  const bool finite = std::isfinite(hi) && std::isfinite(lo);
  lv->scale = !finite || (hi <= kFull && lo >= -1.0f) ? 1.0f / 32768.0f : std::max(hi / 32767.0f, -lo / 32768.0f);
  const float inv = 1.0f / lv->scale;
  for (size_t c = 0; c < chans.size(); ++c) {
    std::vector<int16_t>& dst = lv->ch[c];
    dst.assign(chans[c].size() + 2 * kGuard, 0);
    for (size_t i = 0; i < chans[c].size(); ++i) {
      const float x = chans[c][i];
      const long q = std::isfinite(x) ? std::lround(x * inv) : 0;
      dst[i + kGuard] = static_cast<int16_t>(std::clamp<long>(q, -32768, 32767));
    }
  }
  lv_[static_cast<size_t>(level)] = std::move(lv);
}

void SampleData::build(const AudioData& in, double engineRate, int levels,
                       const std::atomic<bool>* cancel) {
  channels_ = std::min(in.channels, 2);
  if (channels_ <= 0 || in.frames() == 0 || (cancel && cancel->load(std::memory_order_relaxed))) {
    channels_ = 0;
    return;
  }
  std::vector<std::vector<float>> chans(static_cast<size_t>(channels_));
  for (int c = 0; c < channels_; ++c) {
    chans[static_cast<size_t>(c)] = resample(in.samples[static_cast<size_t>(c)], in.sampleRate, engineRate, cancel);
    if (cancel && cancel->load(std::memory_order_relaxed)) {
      channels_ = 0;
      return;
    }
  }
  frames0_ = static_cast<int64_t>(chans[0].size());
  store(0, chans);
  chans = {};
  made_.store(1, std::memory_order_release);
  ensureLevels(levels, cancel);
}

bool SampleData::ensureLevels(int count, const std::atomic<bool>* cancel) const {
  count = std::min(count, kLevels);
  if (channels_ == 0 || levels() >= count) return false;
  std::lock_guard<std::mutex> lock(build_);
  bool any = false;
  for (int l = levels(); l < count; ++l) {
    if (cancel && cancel->load(std::memory_order_relaxed)) break;
    // Level l from level l - 1 (the same whether made now or when asked for).
    const Level& src = *lv_[static_cast<size_t>(l - 1)];
    std::vector<std::vector<float>> chans(static_cast<size_t>(channels_));
    std::vector<float> cur(static_cast<size_t>(src.frames));
    for (int c = 0; c < channels_; ++c) {
      const int16_t* s = src.ch[static_cast<size_t>(c)].data() + kGuard;
      for (size_t i = 0; i < cur.size(); ++i) cur[i] = static_cast<float>(s[i]) * src.scale;
      chans[static_cast<size_t>(c)] = resample(cur, 2.0, 1.0, cancel);
      if (cancel && cancel->load(std::memory_order_relaxed)) return any;
    }
    store(l, chans);
    made_.store(l + 1, std::memory_order_release);
    any = true;
  }
  return any;
}

size_t SampleData::bytes() const {
  size_t b = 0;
  eachBuffer([&b](const void*, size_t n) { b += n; });
  return b;
}

void SampleData::touch() const {
  eachBuffer([](const void* p, size_t n) {
    if (!p || n == 0) return;
    const volatile unsigned char* c = static_cast<const unsigned char*>(p);
    unsigned char sink = 0;
    for (size_t i = 0; i < n; i += 4096) sink = static_cast<unsigned char>(sink + c[i]);
    sink = static_cast<unsigned char>(sink + c[n - 1]);
    (void)sink;
  });
}

void WavetableData::build(const float* frames, int count) {
  count_ = std::clamp(count, 0, kMaxFrames);
  size_t total = 0;
  for (int l = 0; l < kWaveLevels; ++l) {
    offset_[static_cast<size_t>(l)] = total;
    total += static_cast<size_t>(count_) * static_cast<size_t>(levelSize(l) + 1);
  }
  data_.assign(total, 0.0f);
  std::vector<double> re(kWaveSize), im(kWaveSize), r2(kWaveSize), i2(kWaveSize);
  for (int f = 0; f < count_; ++f) {
    for (int i = 0; i < kWaveSize; ++i) {
      re[i] = frames[static_cast<size_t>(f) * kWaveSize + i];
      im[i] = 0.0;
    }
    fft(re.data(), im.data(), kWaveSize, false);
    for (int l = 0; l < kWaveLevels; ++l) {
      const int n = levelSize(l);
      const int maxH = std::min((kWaveSize / 2) >> l, n / 2 - 1);
      std::fill(r2.begin(), r2.begin() + n, 0.0);
      std::fill(i2.begin(), i2.begin() + n, 0.0);
      for (int h = 1; h <= maxH; ++h) {
        r2[h] = re[h];
        i2[h] = im[h];
        r2[n - h] = re[kWaveSize - h];
        i2[n - h] = im[kWaveSize - h];
      }
      fft(r2.data(), i2.data(), n, true);
      float* dst = data_.data() + offset_[static_cast<size_t>(l)] +
                   static_cast<size_t>(f) * static_cast<size_t>(n + 1);
      for (int i = 0; i < n; ++i) dst[i] = static_cast<float>(r2[i] / kWaveSize);
      dst[n] = dst[0];
    }
  }
}

std::vector<float> tableFromImage(const ImageData& img, int rows, bool dcRemove, TableNormalize norm) {
  if (img.width <= 0 || img.height <= 0) return {};
  rows = std::clamp(rows, 1, std::min(WavetableData::kMaxFrames, img.height));
  std::vector<float> frames(static_cast<size_t>(rows) * kWaveSize);
  for (int r = 0; r < rows; ++r) {
    const int y = rows == 1 ? img.height / 2
                            : static_cast<int>(std::lround(static_cast<double>(r) * (img.height - 1) / (rows - 1)));
    float* dst = &frames[static_cast<size_t>(r) * kWaveSize];
    for (int i = 0; i < kWaveSize; ++i) {
      // The row is one cycle: interpolate across the columns (periodic).
      const double x = static_cast<double>(i) * img.width / kWaveSize;
      const int x0 = static_cast<int>(x) % img.width;
      const int x1 = (x0 + 1) % img.width;
      const float t = static_cast<float>(x - std::floor(x));
      const float b = img.luma(x0, y) + (img.luma(x1, y) - img.luma(x0, y)) * t;
      dst[i] = b * 2.0f - 1.0f;
    }
    if (dcRemove) removeDc(dst, kWaveSize);
  }
  normalizeFrames(frames, norm);
  return frames;
}

std::vector<float> tableFromAudio(const AudioData& a, TableNormalize norm) {
  const size_t len = a.frames();
  if (len == 0 || a.channels <= 0) return {};
  std::vector<float> mono(len, 0.0f);
  for (int c = 0; c < a.channels; ++c) {
    for (size_t i = 0; i < len; ++i) mono[i] += a.samples[static_cast<size_t>(c)][i] / a.channels;
  }
  std::vector<float> frames;
  if (len < static_cast<size_t>(kWaveSize)) {
    // Shorter than one frame: the whole file is one cycle.
    frames = resample(mono, static_cast<double>(len), static_cast<double>(kWaveSize));
    frames.resize(kWaveSize, 0.0f);
  } else {
    const size_t count = std::min<size_t>(WavetableData::kMaxFrames, len / kWaveSize);
    frames.assign(mono.begin(), mono.begin() + static_cast<std::ptrdiff_t>(count * kWaveSize));
  }
  for (size_t f = 0; f < frames.size() / kWaveSize; ++f) removeDc(&frames[f * kWaveSize], kWaveSize);
  normalizeFrames(frames, norm);
  return frames;
}

bool builtinTable(const std::string& name, std::vector<float>& frames) {
  const int count = 64;
  frames.assign(static_cast<size_t>(count) * kWaveSize, 0.0f);
  auto at = [&frames](int f, int i) -> float& { return frames[static_cast<size_t>(f) * kWaveSize + i]; };
  if (name == "basic") {
    // Sine -> triangle -> saw -> square.
    for (int f = 0; f < count; ++f) {
      const double m = 3.0 * f / (count - 1);
      const int seg = std::min(static_cast<int>(m), 2);
      const double t = m - seg;
      for (int i = 0; i < kWaveSize; ++i) {
        const double p = static_cast<double>(i) / kWaveSize;
        const double sine = std::sin(2.0 * kPiD * p);
        const double tri = p < 0.25 ? 4.0 * p : (p < 0.75 ? 2.0 - 4.0 * p : 4.0 * p - 4.0);
        const double saw = p < 0.5 ? 2.0 * p : 2.0 * p - 2.0;
        const double sq = p < 0.5 ? 1.0 : -1.0;
        const double w[4] = {sine, tri, saw, sq};
        at(f, i) = static_cast<float>(w[seg] + (w[seg + 1] - w[seg]) * t);
      }
    }
  } else if (name == "pwm") {
    for (int f = 0; f < count; ++f) {
      const double width = 0.5 - 0.47 * f / (count - 1);
      for (int i = 0; i < kWaveSize; ++i) at(f, i) = (static_cast<double>(i) / kWaveSize) < width ? 1.0f : -1.0f;
    }
  } else if (name == "harmonics") {
    for (int f = 0; f < count; ++f) {
      const int hmax = 1 + f;  // 1 .. 64 harmonics
      for (int i = 0; i < kWaveSize; ++i) {
        const double p = static_cast<double>(i) / kWaveSize;
        double s = 0.0;
        for (int h = 1; h <= hmax; ++h) s += std::sin(2.0 * kPiD * h * p) / h;
        at(f, i) = static_cast<float>(s);
      }
    }
  } else if (name == "formant") {
    // A resonance sweeping 300 Hz -> 3 kHz over a 110 Hz harmonic series.
    for (int f = 0; f < count; ++f) {
      const double center = 300.0 * std::pow(10.0, static_cast<double>(f) / (count - 1));
      double amps[40];
      for (int h = 1; h <= 40; ++h) {
        const double d = (110.0 * h - center) / (0.12 * center + 60.0);
        amps[h - 1] = 0.1 / h + 1.0 / (1.0 + d * d);
      }
      for (int i = 0; i < kWaveSize; ++i) {
        const double p = static_cast<double>(i) / kWaveSize;
        double s = 0.0;
        for (int h = 1; h <= 40; ++h) s += amps[h - 1] * std::sin(2.0 * kPiD * h * p);
        at(f, i) = static_cast<float>(s);
      }
    }
  } else {
    frames.clear();
    return false;
  }
  normalizeFrames(frames, TableNormalize::Row);
  return true;
}

bool builtinSample(const std::string& name, AudioData& out) {
  const double sr = 48000.0;
  const double f0 = 261.6255653;  // C4
  out = AudioData{};
  out.channels = 1;
  out.sampleRate = sr;
  out.samples.resize(1);
  std::vector<float>& x = out.samples[0];
  if (name == "sine") {
    x.resize(48000);
    for (size_t i = 0; i < x.size(); ++i) x[i] = static_cast<float>(0.8 * std::sin(2.0 * kPiD * f0 * i / sr));
  } else if (name == "pluck") {
    // Karplus-Strong string at C4.
    x.resize(96000);
    const int period = static_cast<int>(std::lround(sr / f0));
    std::vector<float> line(static_cast<size_t>(period));
    uint32_t s = 12345u;
    for (float& v : line) {
      s ^= s << 13;
      s ^= s >> 17;
      s ^= s << 5;
      v = static_cast<float>(s >> 8) / 8388608.0f - 1.0f;
    }
    for (size_t i = 0; i < x.size(); ++i) {
      const size_t k = i % static_cast<size_t>(period);
      const size_t k1 = (k + 1) % static_cast<size_t>(period);
      const float y = 0.4985f * (line[k] + line[k1]);
      x[i] = line[k] * 0.7f;
      line[k] = y;
    }
  } else if (name == "noise") {
    x.resize(48000);
    uint32_t s = 999u;
    float b0 = 0.0f, b1 = 0.0f, b2 = 0.0f;
    for (float& v : x) {
      s ^= s << 13;
      s ^= s >> 17;
      s ^= s << 5;
      const float w = static_cast<float>(s >> 8) / 8388608.0f - 1.0f;
      b0 = 0.99765f * b0 + w * 0.0990460f;
      b1 = 0.96300f * b1 + w * 0.2965164f;
      b2 = 0.57000f * b2 + w * 1.0526913f;
      v = (b0 + b1 + b2 + w * 0.1848f) * 0.15f;
    }
  } else {
    out = AudioData{};
    return false;
  }
  removeDc(x.data(), static_cast<int>(x.size()));
  // Short fades so the ends are silent.
  const size_t fade = 240;
  for (size_t i = 0; i < fade && i < x.size(); ++i) {
    const float g = static_cast<float>(i) / fade;
    x[i] *= g;
    x[x.size() - 1 - i] *= g;
  }
  return true;
}

}  // namespace og
