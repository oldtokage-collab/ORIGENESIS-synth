// Audio checks for the listening reports (SPEC 17): peak, RMS, DC,
// NaN / Inf and click (sudden discontinuity) detection.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace og {

struct ClickDetectorSettings {
  // A click is a second difference |x[n] - 2x[n-1] + x[n-2]| that is larger
  // than `absThreshold` AND `ratio` times the largest second difference in
  // the windows before [n - windowSamples, n - guardSamples] and after
  // [n + guardSamples, n + windowSamples] it. Periodic waveform corners (saw
  // resets etc.) and onsets of bright sounds are therefore not reported,
  // isolated steps are. (v0.1 checked only the window before.)
  float absThreshold = 0.05f;
  float ratio = 6.0f;
  int windowSamples = 1024;
  int guardSamples = 64;
  double mergeSeconds = 0.010;  // detections closer than this count once
};

struct AudioReport {
  double seconds = 0.0;
  float peak = 0.0f;       // max |x|, both channels
  double rms = 0.0;        // both channels
  double dcLeft = 0.0;
  double dcRight = 0.0;
  uint64_t nonFinite = 0;  // NaN / Inf samples
  int clicks = 0;
  std::vector<double> clickTimes;  // first few, seconds

  float peakDb() const;
  float rmsDb() const;
};

AudioReport analyzeAudio(const std::vector<float>& left, const std::vector<float>& right,
                         double sampleRate, const ClickDetectorSettings& s = {});

}  // namespace og
