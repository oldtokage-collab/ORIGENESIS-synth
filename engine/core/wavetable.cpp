#include "core/wavetable.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

#include "core/fft.h"

namespace og {
namespace {

constexpr double kPiD = 3.14159265358979323846;

const char* const kBuiltinNames[kBuiltinWaveCount] = {
    "sine", "triangle", "saw", "square", "pulse25",
    "soft_clip", "fold", "organ", "bright", "vocal",
};

void additive(float* out, const double* amps, int count) {
  for (int i = 0; i < kWaveSize; ++i) {
    const double p = static_cast<double>(i) / kWaveSize;
    double s = 0.0;
    for (int h = 1; h <= count; ++h) s += amps[h - 1] * std::sin(2.0 * kPiD * h * p);
    out[i] = static_cast<float>(s);
  }
}

}  // namespace

const char* builtinWaveName(int i) {
  return (i >= 0 && i < kBuiltinWaveCount) ? kBuiltinNames[i] : "";
}

void MipWave::build(const float* cycle) {
  std::vector<double> re(kWaveSize), im(kWaveSize, 0.0);
  double mean = 0.0;
  for (int i = 0; i < kWaveSize; ++i) mean += cycle[i];
  mean /= kWaveSize;
  double peak = 0.0;
  for (int i = 0; i < kWaveSize; ++i) {
    re[i] = cycle[i] - mean;
    peak = std::max(peak, std::fabs(re[i]));
  }
  const double scale = peak > 1e-12 ? 1.0 / peak : 0.0;
  raw_.assign(kWaveSize + 1, 0.0f);
  for (int i = 0; i < kWaveSize; ++i) raw_[i] = static_cast<float>(re[i] * scale);
  raw_[kWaveSize] = raw_[0];

  fft(re.data(), im.data(), kWaveSize, false);
  re[0] = im[0] = 0.0;  // no DC
  data_.assign(static_cast<size_t>(kWaveLevels) * (kWaveSize + 1), 0.0f);
  std::vector<double> r2(kWaveSize), i2(kWaveSize);
  for (int l = 0; l < kWaveLevels; ++l) {
    const int maxH = (kWaveSize / 2) >> l;  // 1024 >> l
    for (int k = 0; k < kWaveSize; ++k) {
      const int h = k <= kWaveSize / 2 ? k : kWaveSize - k;
      // Keep harmonics below maxH; the Nyquist bin of level 0 is dropped.
      const bool keep = h > 0 && h < maxH + (l > 0 ? 1 : 0);
      r2[k] = keep ? re[k] : 0.0;
      i2[k] = keep ? im[k] : 0.0;
    }
    fft(r2.data(), i2.data(), kWaveSize, true);
    float* t = &data_[static_cast<size_t>(l) * (kWaveSize + 1)];
    for (int i = 0; i < kWaveSize; ++i) t[i] = static_cast<float>(r2[i] / kWaveSize * scale);
    t[kWaveSize] = t[0];
  }
  // v0.96: the mean of the first half (level 0), for VA SHAPE's DC removal.
  double h = 0.0;
  for (int i = 0; i < kWaveSize / 2; ++i) h += data_[static_cast<size_t>(i)];
  halfMean_ = static_cast<float>(h / (kWaveSize / 2));
}

int MipWave::levelFor(double inc) {
  if (!(inc > 0.0)) return 0;
  // Need (1024 >> L) * inc <= 0.5  ->  L >= log2(2048 * inc).
  const double r = 2048.0 * inc;
  if (r <= 1.0) return 0;
  int l = static_cast<int>(std::ceil(std::log2(r)));
  return std::clamp(l, 0, kWaveLevels - 1);
}

// The 8 FM waveforms, same formulas as MORPHASE v1.0 (src/fm.cpp waveSample(),
// devdocs/reference/MORPHASE_REF_FM.md 1.2), in order of brightness. MipWave
// removes the DC and normalizes the peak to 1, like MORPHASE normalizeTable().
void generateMorphWave(int index, float* out) {
  const double twoPi = 2.0 * kPiD;
  for (int i = 0; i < kWaveSize; ++i) {
    const double x = static_cast<double>(i) / kWaveSize;
    const double sx = std::sin(twoPi * x);
    double v = 0.0;
    switch (index) {
      case 0: v = sx; break;                                                  // Sine
      case 1: v = std::sin(twoPi * (x + 0.6 * sx)); break;                    // Squeeze
      case 2: v = x < 0.5 ? sx : 0.0; break;                                  // HalfSine
      case 3:                                                                 // Parabolic
        if (x < 0.5) {
          const double u = (x - 0.25) / 0.25;
          v = 1.0 - u * u;
        } else {
          const double u = (x - 0.75) / 0.25;
          v = -(1.0 - u * u);
        }
        break;
      case 4: v = std::tanh(2.5 * sx); break;                                 // ESquare
      case 5: v = std::sin(twoPi * (x + 0.8 * std::sin(2.0 * twoPi * x))); break;  // Saw2
      case 6: v = 2.0 * ((std::exp(3.0 * x) - 1.0) / (std::exp(3.0) - 1.0)) - 1.0; break;  // ESaw
      default: v = std::tanh(4.0 * std::sin(twoPi * (x + 0.3 * sx))); break;   // Square2
    }
    out[i] = static_cast<float>(v);
  }
}

bool generateBuiltinWave(int index, float* out) {
  switch (index) {
    case 0:
      for (int i = 0; i < kWaveSize; ++i) out[i] = static_cast<float>(std::sin(2.0 * kPiD * i / kWaveSize));
      return true;
    case 1:
      for (int i = 0; i < kWaveSize; ++i) {
        const double p = static_cast<double>(i) / kWaveSize;
        out[i] = static_cast<float>(p < 0.25 ? 4.0 * p : (p < 0.75 ? 2.0 - 4.0 * p : 4.0 * p - 4.0));
      }
      return true;
    case 2:  // ramp -1 .. 1 (identity curve for the Shaper)
      for (int i = 0; i < kWaveSize; ++i) out[i] = static_cast<float>(-1.0 + 2.0 * (i + 0.5) / kWaveSize);
      return true;
    case 3:
      for (int i = 0; i < kWaveSize; ++i) out[i] = i < kWaveSize / 2 ? 1.0f : -1.0f;
      return true;
    case 4:
      for (int i = 0; i < kWaveSize; ++i) out[i] = i < kWaveSize / 4 ? 1.0f : -1.0f;
      return true;
    case 5:  // soft clip curve (as a wave: a rounded saw)
      for (int i = 0; i < kWaveSize; ++i) {
        const double x = -1.0 + 2.0 * (i + 0.5) / kWaveSize;
        out[i] = static_cast<float>(std::tanh(2.5 * x) / std::tanh(2.5));
      }
      return true;
    case 6:  // wave folder curve
      for (int i = 0; i < kWaveSize; ++i) {
        const double x = -1.0 + 2.0 * (i + 0.5) / kWaveSize;
        out[i] = static_cast<float>(std::sin(1.5 * kPiD * x));
      }
      return true;
    case 7: {  // organ drawbars 16' 8' 5 1/3' 4' 2' (relative to the 8' fundamental)
      const double a[8] = {1.0, 0.8, 0.6, 0.5, 0.0, 0.35, 0.0, 0.3};
      additive(out, a, 8);
      return true;
    }
    case 8: {  // bright: 1 / n^0.7 up to 48 harmonics
      double a[48];
      for (int h = 1; h <= 48; ++h) a[h - 1] = 1.0 / std::pow(h, 0.7);
      additive(out, a, 48);
      return true;
    }
    case 9: {  // vocal "ah": harmonics shaped by formant peaks at 800 / 1150 / 2900 Hz (110 Hz root)
      double a[40];
      for (int h = 1; h <= 40; ++h) {
        const double f = 110.0 * h;
        auto peak = [f](double c, double bw, double g) {
          const double d = (f - c) / bw;
          return g / (1.0 + d * d);
        };
        a[h - 1] = 0.15 / h + peak(800, 90, 1.0) + peak(1150, 110, 0.5) + peak(2900, 160, 0.05);
      }
      additive(out, a, 40);
      return true;
    }
    default:
      return false;
  }
}

void generateGlottalWave(int index, float* out) {
  // Glottal flow: opening 0.5 (1 - cos(pi t / Tp)) for t < Tp, closing over
  // Tn, closed after. The closing blends the Rosenberg closure cos(pi/2 u)
  // (abrupt: it ends with a slope, a sharp step in the derivative) with a
  // raised cosine 0.5 (1 + cos(pi u)) (smooth: no step) by the tension. The
  // table holds the derivative (lip radiation): soft = long open phase,
  // smooth closure, few high harmonics; tense = short open phase, abrupt
  // closure, bright.
  const double tense = static_cast<double>(std::clamp(index, 0, kGlottalWaveCount - 1)) / (kGlottalWaveCount - 1);
  const double open = 0.85 - 0.5 * tense;        // open quotient
  const double closeRatio = 0.8 - 0.6 * tense;   // Tn / Tp
  const double tp = open / (1.0 + closeRatio), tn = open - tp;
  for (int i = 0; i < kWaveSize; ++i) {
    const double t = static_cast<double>(i) / kWaveSize;
    double d = 0.0;
    if (t < tp) {
      d = 0.5 * kPiD / tp * std::sin(kPiD * t / tp);
    } else if (t < tp + tn) {
      const double u = (t - tp) / tn;
      const double abrupt = -0.5 * kPiD * std::sin(0.5 * kPiD * u);  // d/du cos(pi/2 u)
      const double smooth = -0.5 * kPiD * std::sin(kPiD * u);        // d/du 0.5 (1 + cos(pi u))
      d = (tense * abrupt + (1.0 - tense) * smooth) / tn;
    }
    out[i] = static_cast<float>(d);
  }
}

const WaveLibrary& waveLibrary() {
  static WaveLibrary* lib = nullptr;
  static std::once_flag once;
  std::call_once(once, [] {
    auto* l = new WaveLibrary();
    std::vector<float> buf(kWaveSize);
    for (int i = 0; i < kMorphWaveCount; ++i) {
      generateMorphWave(i, buf.data());
      l->morph[i].build(buf.data());
    }
    for (int i = 0; i < kBuiltinWaveCount; ++i) {
      generateBuiltinWave(i, buf.data());
      l->builtin[i].build(buf.data());
    }
    generateBuiltinWave(0, buf.data());
    l->sine.build(buf.data());
    for (int i = 0; i < kGlottalWaveCount; ++i) {
      generateGlottalWave(i, buf.data());
      l->glottal[i].build(buf.data());
      for (int k = 1; k <= 64; ++k) {  // DFT of the cycle at harmonic k
        double re = 0.0, im = 0.0, c = 1.0, s = 0.0;  // the angle stepped by rotation
        const double dw = 2.0 * 3.14159265358979323846 * k / kWaveSize, cw = std::cos(dw), sw = std::sin(dw);
        for (int n = 0; n < kWaveSize; ++n) {
          re += l->glottal[i].raw()[n] * c;  // the normalized cycle as played
          im += l->glottal[i].raw()[n] * s;
          const double cn = c * cw - s * sw;
          s = s * cw + c * sw;
          c = cn;
        }
        l->glottalHarmonics[static_cast<size_t>(i)][static_cast<size_t>(k - 1)] =
            static_cast<float>(2.0 * std::sqrt(re * re + im * im) / kWaveSize);
      }
    }
    lib = l;  // intentionally never freed (process lifetime)
  });
  return *lib;
}

const MipWave* findBuiltinWave(const std::string& name) {
  for (int i = 0; i < kBuiltinWaveCount; ++i) {
    if (name == kBuiltinNames[i]) return &waveLibrary().builtin[i];
  }
  return nullptr;
}

}  // namespace og
