#include "core/params.h"

#include <cmath>
#include <algorithm>
#include <cstdio>
#include <cctype>
#include <cstring>

namespace og {

int ParamLayout::find(const char* key) const {
  for (int i = 0; i < count; ++i) {
    if (std::strcmp(params[i].key, key) == 0) return i;
  }
  return -1;
}

float ParamLayout::clampValue(int i, float v) const {
  if (i < 0 || i >= count) return 0.0f;
  const ParamDesc& d = params[i];
  if (!std::isfinite(v)) return d.def;
  float lo = d.min, hi = d.max;
  switch (d.kind) {
    case ParamKind::Bool: lo = 0.0f; hi = 1.0f; break;
    case ParamKind::Enum: lo = 0.0f; hi = static_cast<float>(d.nameCount > 0 ? d.nameCount - 1 : 0); break;
    case ParamKind::EnvRef: lo = 0.0f; hi = 16.0f; break;
    case ParamKind::WaveRef: lo = 0.0f; hi = 8.0f; break;
    default: break;
  }
  v = v < lo ? lo : (v > hi ? hi : v);
  if (d.kind != ParamKind::Float) v = std::round(v);
  return v;
}

void ParamLayout::defaults(float* out, int n) const {
  for (int i = 0; i < n; ++i) out[i] = i < count ? params[i].def : 0.0f;
}

float ParamLayout::modulate(int i, float base, float amount) const {
  if (i < 0 || i >= count || amount == 0.0f) return base;
  const ParamDesc& d = params[i];
  float v = d.scale == ParamScale::Log ? base * std::exp2(amount * d.modRange)
                                       : base + amount * d.modRange;
  v = v < d.min ? d.min : (v > d.max ? d.max : v);
  if (d.kind != ParamKind::Float) v = std::round(v);
  return v;
}

bool ParamLayout::enumFromName(int i, const char* name, float& out) const {
  if (i < 0 || i >= count) return false;
  const ParamDesc& d = params[i];
  for (int k = 0; k < d.nameCount; ++k) {
    if (std::strcmp(d.names[k], name) == 0) {
      out = static_cast<float>(k);
      return true;
    }
  }
  if (d.alias) {
    const int k = d.alias(name);
    if (k >= 0 && k < d.nameCount) {
      out = static_cast<float>(k);
      return true;
    }
  }
  return false;
}

// --- Screen helpers (v0.89) -------------------------------------------------

namespace {
bool endsWith(const char* s, const char* tail) {
  const size_t a = std::strlen(s), b = std::strlen(tail);
  return a >= b && std::strcmp(s + a - b, tail) == 0;
}
}  // namespace

ParamUnit paramUnit(const ParamDesc& d) {
  // v0.90: parameters without a screen label get their unit from the key
  // ("_ms", "_hz", pitches in semitones) or their range (0..1 = %).
  if (d.label || d.unit != ParamUnit::None || d.kind != ParamKind::Float) return d.unit;
  const char* k = d.key;
  if (endsWith(k, "_ms") || std::strcmp(k, "vib_delay") == 0) return ParamUnit::Ms;
  if (endsWith(k, "_hz") || std::strcmp(k, "vib_rate") == 0 || std::strcmp(k, "cutoff") == 0 ||
      std::strcmp(k, "freq") == 0)  // v0.91: the slots' frequencies
    return ParamUnit::Hz;
  if (std::strcmp(k, "vib_depth") == 0) return ParamUnit::Cent;
  if (std::strcmp(k, "pitch") == 0 || std::strcmp(k, "pitch_jitter") == 0 || std::strcmp(k, "shift") == 0)
    return ParamUnit::Semi;
  if (std::strcmp(k, "speed") == 0 || std::strcmp(k, "ratio") == 0) return ParamUnit::Ratio;
  if (d.min == 0.0f && d.max == 1.0f) return ParamUnit::Percent;
  return ParamUnit::None;
}

std::string paramLabel(const ParamDesc& d) {
  if (d.label) return d.label;
  std::string s = d.key;
  if (endsWith(d.key, "_ms") || endsWith(d.key, "_hz")) s.resize(s.size() - 3);  // the unit says it
  for (char& ch : s) ch = ch == '_' ? ' ' : static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
  return s;
}

std::string formatParam(const ParamDesc& d, float v) {
  char buf[48];
  switch (d.kind) {
    case ParamKind::Enum: {
      const int i = static_cast<int>(std::lround(v));
      std::string s = (d.names && i >= 0 && i < d.nameCount) ? d.names[i] : "?";
      for (char& ch : s) ch = ch == '_' ? ' ' : static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      return s;
    }
    case ParamKind::Bool: return v >= 0.5f ? "ON" : "OFF";
    case ParamKind::EnvRef:
      if (v < 0.5f) return "--";
      std::snprintf(buf, sizeof buf, "ENV %d", static_cast<int>(std::lround(v)));
      return buf;
    case ParamKind::WaveRef:
      if (v < 0.5f) return "--";
      std::snprintf(buf, sizeof buf, "WAVE %d", static_cast<int>(std::lround(v)));
      return buf;
    case ParamKind::Int:
      if (d.unit == ParamUnit::Note) {  // v0.99.13: MIDI note 0..127 -> "C-1".."G9"
        static const char* const kNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
        const int n = std::clamp(static_cast<int>(std::lround(v)), 0, 127);
        std::snprintf(buf, sizeof buf, "%s%d", kNames[n % 12], n / 12 - 1);
      } else if (d.unit == ParamUnit::Semi) {  // v0.91: TRANSPOSE, v0.99.13: fade width (min >= 0)
        const int iv = static_cast<int>(std::lround(v));
        std::snprintf(buf, sizeof buf, d.min < 0.0f ? "%+d st" : "%d st", iv);
      } else if (d.unit == ParamUnit::Number1) {  // v0.98.8.5: GROUP, as the tape set screens count it
        std::snprintf(buf, sizeof buf, "%d", static_cast<int>(std::lround(v)) + 1);
      } else {
        std::snprintf(buf, sizeof buf, "%d", static_cast<int>(std::lround(v)));
      }
      return buf;
    case ParamKind::Float: break;
  }
  if (d.zeroName) {
    if (v < d.zeroGap * 0.5f) return d.zeroName;
    v = std::max(v, d.zeroGap);
  }
  const float range = d.max - d.min;
  switch (paramUnit(d)) {
    case ParamUnit::Hz:
      if (v >= 1000.0f)
        std::snprintf(buf, sizeof buf, "%.2f kHz", static_cast<double>(v) / 1000.0);
      else
        std::snprintf(buf, sizeof buf, v < 100.0f ? "%.1f Hz" : "%.0f Hz", static_cast<double>(v));
      break;
    case ParamUnit::Ms:
      if (v >= 1000.0f)
        std::snprintf(buf, sizeof buf, "%.2f s", static_cast<double>(v) / 1000.0);
      else
        std::snprintf(buf, sizeof buf, v < 10.0f ? "%.1f ms" : "%.0f ms", static_cast<double>(v));
      break;
    case ParamUnit::Semi: std::snprintf(buf, sizeof buf, "%+.0f st", static_cast<double>(v)); break;
    case ParamUnit::Cent: std::snprintf(buf, sizeof buf, "%+.0f ct", static_cast<double>(v)); break;
    case ParamUnit::Db: std::snprintf(buf, sizeof buf, "%+.1f dB", static_cast<double>(v)); break;
    case ParamUnit::Percent: std::snprintf(buf, sizeof buf, "%.0f %%", static_cast<double>(v) * 100.0); break;
    case ParamUnit::Ratio:
      if (d.min < 0.0f) {
        const float rv = std::fabs(v) < 0.005f ? 0.0f : v;
        std::snprintf(buf, sizeof buf, "%.2fx", static_cast<double>(rv));
      } else {
        std::snprintf(buf, sizeof buf, "x%.2f", static_cast<double>(v));
      }
      break;
    case ParamUnit::Number1: std::snprintf(buf, sizeof buf, "%.0f", static_cast<double>(v) + 1.0); break;
    case ParamUnit::Note: {
      static const char* const kNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
      const int n = std::clamp(static_cast<int>(std::lround(v)), 0, 127);
      std::snprintf(buf, sizeof buf, "%s%d", kNames[n % 12], n / 12 - 1);
      break;
    }
    case ParamUnit::None:
      std::snprintf(buf, sizeof buf, range <= 4.0f ? "%.2f" : range <= 40.0f ? "%.1f" : "%.0f", static_cast<double>(v));
      break;
  }
  return buf;
}

float stepParam(const ParamDesc& d, float v, int dir, bool big) {
  dir = dir < 0 ? -1 : 1;
  float out = v;
  if (d.zeroName) {  // v0.96.7: 0 (its name) <-> zeroGap, then the steps
    if (v < d.zeroGap * 0.5f) return dir > 0 ? std::min(d.zeroGap, d.max) : d.min;
    if (dir < 0 && v <= d.zeroGap + 1e-4f) return d.min;
  }
  if (d.kind != ParamKind::Float) {
    const float range = d.max - d.min;
    float s = 1.0f;
    if (big && d.kind == ParamKind::Int) {
      if (d.bigStep > 0.0f) s = d.bigStep;
      else if (d.unit == ParamUnit::Note) s = 12.0f;
      else if (range >= 16.0f) s = std::round(range / 8.0f);
    }
    out = std::round(v) + static_cast<float>(dir) * s;
  } else if (d.step > 0.0f) {
    const float s = big ? (d.bigStep > 0.0f ? d.bigStep : d.step * 10.0f) : d.step;
    // Snap to the step grid so the shown values stay round.
    out = std::round((v + static_cast<float>(dir) * s) / d.step) * d.step;
    if (std::fabs(out) < 1e-6f) out = 0.0f;
  } else if (paramUnit(d) == ParamUnit::Semi || paramUnit(d) == ParamUnit::Cent) {
    // Whole semitones / cents (large: an octave / 10 cents).
    const float s = big ? (paramUnit(d) == ParamUnit::Semi ? 12.0f : 10.0f) : 1.0f;
    out = std::round(v) + static_cast<float>(dir) * s;
  } else if ((paramUnit(d) == ParamUnit::Hz || paramUnit(d) == ParamUnit::Ms || paramUnit(d) == ParamUnit::Ratio) &&
             d.min > 0.0f) {
    out = v * std::exp2(static_cast<float>(dir) * (big ? 0.5f : 1.0f / 12.0f));
  } else {
    out = v + static_cast<float>(dir) * (d.max - d.min) * (big ? 0.1f : 0.01f);
  }
  return std::clamp(out, d.min, d.max);
}

}  // namespace og
