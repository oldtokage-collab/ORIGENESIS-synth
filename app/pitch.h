// v0.98.8.1 (SPEC 6.6, SPEC 19 #125): the pitch of a recording (the Sampler's
// ROOT from the sound; v0.98.8.4's tables reuse it). YIN (de Cheveigné and
// Kawahara 2002): the difference function, its cumulative mean normalised
// form, the first dip under the threshold, a parabola through it. Found on a
// copy at a quarter of the rate, then refined at the full rate. App layer,
// off the audio thread.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace og {

struct PitchResult {
  bool ok = false;      // a pitch was found (enough of the sound is pitched)
  double hz = 0.0;      // the median of the pitched frames
  int note = 60;        // the nearest MIDI note
  float cents = 0.0f;   // hz against that note, -50 .. +50
  float voiced = 0.0f;  // the share of the loud frames that were pitched, 0 .. 1
};

// `mono` at `sampleRate`; at most `maxSeconds` of it are looked at (from
// its loudest part on). 50 .. 1000 Hz.
PitchResult detectPitch(const std::vector<float>& mono, double sampleRate, double maxSeconds = 8.0);
// v0.98.8.4: the period (samples at `sampleRate`, 0: not pitched) every
// `hop` samples of [start, end) (hop 0: one window, about 21 ms); `loud`:
// the frame is not quieter than -26 dB of `loudRef` (0: the part's peak).
struct PitchFrame {
  size_t at = 0;        // where the window starts
  double period = 0.0;  // 0: not pitched
  bool loud = false;
};
std::vector<PitchFrame> pitchTrack(const std::vector<float>& mono, double sampleRate, size_t start, size_t end,
                                   size_t hop = 0, float loudRef = 0.0f);
// v0.98.8.5.1: the result of a pitch track (the median of the pitched frames).
PitchResult pitchOfTrack(const std::vector<PitchFrame>& track, double sampleRate);
// v0.98.8.5.1: detectPitch of the channels' average, mixing only the part it
// looks at (one channel: read as it is, no copy).
PitchResult detectPitchMixed(const std::vector<std::vector<float>>& chans, double sampleRate, double maxSeconds = 8.0);
// The pitch of a WAV file's channels mixed (false ok when it cannot be read);
// v0.98.8.5.1: from its first 60 s at most.
PitchResult detectPitchOfFile(const std::string& path);

}  // namespace og
