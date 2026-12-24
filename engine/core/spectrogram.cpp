#include "core/spectrogram.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "config.h"
#include "core/dsp_util.h"
#include "core/fft.h"

namespace og {
namespace {

constexpr double kPiD = 3.14159265358979323846;

bool validRows(int rows) {
  for (int r : kImageSynthRowCounts)
    if (r == rows) return true;
  return false;
}

}  // namespace

bool analyzeSpectrogram(const float* left, const float* right, size_t frames, double sampleRate,
                        const SpectrogramSettings& s, Spectrogram& out, std::string* error) {
  auto fail = [error](const char* msg) {
    if (error) *error = msg;
    return false;
  };
  if (!left || frames == 0 || !(sampleRate > 0.0)) return fail("no sound");
  if (!validRows(s.pitch.rows)) return fail("rows must be 32, 64, 96 or 128");
  if (!right) right = left;
  const int rows = s.pitch.rows;
  const double seconds = static_cast<double>(frames) / sampleRate;
  int cols = s.cols > 0 ? s.cols : static_cast<int>(std::lround(seconds * s.colsPerSecond));
  cols = std::clamp(cols, 2, ImageGrid::kMaxCols);
  int n = s.fftSize;
  if (n <= 0) {
    n = 1;
    while (n < 0.085 * sampleRate) n <<= 1;
  }
  if (n < 64 || (n & (n - 1)) != 0) return fail("FFT size must be a power of two (>= 64)");
  const float dbRange = std::clamp(s.dbRange, 30.0f, 120.0f);

  // Hann window and its energy (amplitude calibration).
  std::vector<double> win(static_cast<size_t>(n));
  double sumW2 = 0.0;
  for (int i = 0; i < n; ++i) {
    win[static_cast<size_t>(i)] = 0.5 - 0.5 * std::cos(2.0 * kPiD * i / n);
    sumW2 += win[static_cast<size_t>(i)] * win[static_cast<size_t>(i)];
  }
  // Rows: band (half way to the neighbours on a log scale) in bins. Bin k
  // covers [k - 0.5, k + 0.5); its power goes to the rows by overlap, so the
  // total power is kept even where rows are narrower than a bin.
  struct Row {
    double b0, b1;  // band in fractional bins
    int k0, k1;     // bins that overlap it, inclusive
    bool audible;   // below the Image Synth limit (0.48 x sample rate)
  };
  std::vector<double> f(static_cast<size_t>(rows));
  for (int b = 0; b < rows; ++b) f[static_cast<size_t>(b)] = imageSynthRowFrequency(s.pitch, b);
  std::vector<Row> rowInfo(static_cast<size_t>(rows));
  const double binHz = sampleRate / n;
  for (int b = 0; b < rows; ++b) {
    const double fb = f[static_cast<size_t>(b)];
    const double below = b > 0 ? f[static_cast<size_t>(b - 1)] : fb * fb / f[1];
    const double above = b + 1 < rows ? f[static_cast<size_t>(b + 1)] : fb * fb / f[static_cast<size_t>(b - 1)];
    const double lo = std::sqrt(std::max(1e-9, below * fb)), hi = std::sqrt(std::max(1e-9, above * fb));
    Row& r = rowInfo[static_cast<size_t>(b)];
    r.b0 = std::min(lo, hi) / binHz;
    r.b1 = std::max(lo, hi) / binHz;
    r.k0 = std::max(1, static_cast<int>(std::floor(r.b0 + 0.5)));
    r.k1 = std::min(n / 2 - 1, static_cast<int>(std::floor(r.b1 + 0.5)));
    r.audible = fb < sampleRate * 0.48 && fb > 0.0;
  }

  // Amplitudes [channel][row from the bottom][column].
  const int channels = right == left ? 1 : 2;
  std::vector<float> amp(static_cast<size_t>(channels) * rows * cols, 0.0f);
  std::vector<double> re(static_cast<size_t>(n)), im(static_cast<size_t>(n)), power(static_cast<size_t>(n / 2 + 1));
  for (int ch = 0; ch < channels; ++ch) {
    const float* x = ch == 0 ? left : right;
    for (int c = 0; c < cols; ++c) {
      const double centre = static_cast<double>(c) * static_cast<double>(frames - 1) / (cols - 1);
      const int64_t start = static_cast<int64_t>(std::llround(centre)) - n / 2;
      for (int i = 0; i < n; ++i) {
        const int64_t t = start + i;
        re[static_cast<size_t>(i)] =
            t >= 0 && t < static_cast<int64_t>(frames) ? x[t] * win[static_cast<size_t>(i)] : 0.0;
        im[static_cast<size_t>(i)] = 0.0;
      }
      fft(re.data(), im.data(), n, false);
      for (int k = 0; k <= n / 2; ++k) {
        power[static_cast<size_t>(k)] =
            re[static_cast<size_t>(k)] * re[static_cast<size_t>(k)] + im[static_cast<size_t>(k)] * im[static_cast<size_t>(k)];
      }
      for (int b = 0; b < rows; ++b) {
        const Row& r = rowInfo[static_cast<size_t>(b)];
        if (!r.audible) continue;
        double e = 0.0;
        for (int k = r.k0; k <= r.k1; ++k) {
          const double overlap = std::min(r.b1, k + 0.5) - std::max(r.b0, k - 0.5);
          if (overlap > 0.0) e += power[static_cast<size_t>(k)] * overlap;
        }
        // A sine of amplitude A puts N A^2 / 4 x sum(w^2) into its bins.
        amp[(static_cast<size_t>(ch) * rows + b) * cols + c] = static_cast<float>(2.0 * std::sqrt(e / (n * sumW2)));
      }
    }
  }
  float peak = 0.0f;
  for (float a : amp) peak = std::max(peak, a);

  // Picture: 128 pixel rows; Image Synth row r (from the top) covers the same
  // pixel rows that ImageGrid::rowValue() averages, so it reads back exactly.
  out = Spectrogram{};
  out.seconds = seconds;
  out.peak = peak;
  out.cols = cols;
  ImageData& img = out.image;
  img.width = cols;
  img.height = ImageGrid::kRows;
  img.channels = 3;
  img.pixels.assign(static_cast<size_t>(cols) * ImageGrid::kRows * 3, 0.0f);
  auto bright = [&](float a) {
    if (!(a > 0.0f) || !(peak > 0.0f)) return 0.0f;
    return std::clamp(1.0f + 20.0f * std::log10(a / peak) / dbRange, 0.0f, 1.0f);
  };
  for (int r = 0; r < rows; ++r) {
    const int b = rows - 1 - r;
    const int g0 = r * ImageGrid::kRows / rows;
    const int g1 = std::max(g0 + 1, (r + 1) * ImageGrid::kRows / rows);
    for (int c = 0; c < cols; ++c) {
      const float vl = bright(amp[static_cast<size_t>(b) * cols + c]);
      const float vr = channels == 2 ? bright(amp[(static_cast<size_t>(rows) + b) * cols + c]) : vl;
      for (int g = g0; g < g1; ++g) {
        float* p = &img.pixels[(static_cast<size_t>(g) * cols + c) * 3];
        p[0] = vl;
        p[1] = vr;
      }
    }
  }
  return true;
}

float spectrogramReplayGainDb(const Spectrogram& sp, int rows) {
  if (!(sp.peak > 0.0f)) return 0.0f;
  // Replay level of a row = (a / peak) x norm x pan law (centre) x patch gain
  // x headroom, with the channel at level 1.
  float panL = 1.0f, panR = 1.0f;
  panGains(0.0f, panL, panR);
  return static_cast<float>(20.0 * std::log10(sp.peak / imageSynthRowNorm(rows)) - 20.0 * std::log10(panL) -
                            config::kMasterHeadroomDb);
}

bool combineImages(const std::vector<ImageData>& in, ImageCombine mode, ImageData& out, std::string* error) {
  if (in.empty()) {
    if (error) *error = "no images";
    return false;
  }
  int w = 0;
  for (const ImageData& im : in) {
    if (im.height != in[0].height || im.width <= 0) {
      if (error) *error = "images must have the same height";
      return false;
    }
    w = std::max(w, im.width);
  }
  const int h = in[0].height;
  out = ImageData{};
  out.width = w;
  out.height = h;
  out.channels = 3;
  out.pixels.assign(static_cast<size_t>(w) * h * 3, 0.0f);
  for (const ImageData& im : in) {
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < im.width; ++x) {
        for (int c = 0; c < 3; ++c) {
          float& o = out.pixels[(static_cast<size_t>(y) * w + x) * 3 + c];
          const float v = im.channel(x, y, c);
          switch (mode) {
            case ImageCombine::Add: o = std::min(1.0f, o + v); break;
            case ImageCombine::Max: o = std::max(o, v); break;
            case ImageCombine::Screen: o = 1.0f - (1.0f - o) * (1.0f - v); break;
          }
        }
      }
    }
  }
  return true;
}

}  // namespace og
