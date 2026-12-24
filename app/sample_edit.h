// Sample processing (SPEC 8.2) and resampling helpers (SPEC 8.3). App layer,
// off the audio thread. Every function returns a new AudioData: the source
// is never changed (non-destructive); save the result as a new file with
// saveSampleWav() / uniqueSamplePath().
#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "core/resources.h"

namespace og {

// v0.98.8.2: how far a long process is (0 .. 1); returning false stops it
// (the process then returns empty audio). Called on the thread doing it.
using EditProgress = std::function<bool(double)>;

AudioData trimSample(const AudioData& in, double startSec, double endSec);
// Peak to `peakDb` dBFS (no change for silence).
AudioData normalizeSample(const AudioData& in, double peakDb = -1.0);
// Linear fades (milliseconds; 0 = none).
AudioData fadeSample(const AudioData& in, double inMs, double outMs);
AudioData reverseSample(const AudioData& in);
AudioData gainSample(const AudioData& in, double db);
// Pitch change by resampling (length changes, like tape speed).
AudioData pitchSample(const AudioData& in, double semitones, const EditProgress& progress = {});
// Time stretch, granular overlap-add (pitch kept). factor 2 = twice as long.
AudioData stretchSample(const AudioData& in, double factor, double grainMs = 60.0, const EditProgress& progress = {});
// Bit crush: quantize to `bits` and hold every `downsample` samples.
AudioData crushSample(const AudioData& in, int bits, int downsample = 1);

// Resampling: a recording of the engine output (Engine::setRecordTarget)
// as audio, optionally with leading / trailing silence (below -60 dBFS)
// removed.
AudioData recordingToAudio(const float* left, const float* right, long long frames, double sampleRate,
                           bool trimSilence = true);

// v0.98.8.2 (SMP > EDIT, SPEC 8.2): the eight processes by number (the
// screen's order; never stored), their values, and one of them on the
// frames [start, end) of `in` (the part is cut first: TRIM is the cut alone).
enum class EditKind : uint8_t { Trim, Normalize, Fade, Reverse, Gain, Pitch, Stretch, Crush, kCount };
struct EditParams {
  double peakDb = -1.0;                     // NORMALIZE
  double fadeInMs = 10.0, fadeOutMs = 50.0; // FADE
  double gainDb = 0.0;                      // GAIN
  double semitones = 0.0;                   // PITCH
  double factor = 1.0;                      // STRETCH (0.25 .. 4)
  int bits = 8, down = 1;                   // CRUSH
};
AudioData editSample(const AudioData& in, EditKind kind, const EditParams& p, size_t start, size_t end,
                     const EditProgress& progress = {});
// The length (frames) the process gives to `frames` (PITCH and STRETCH change it).
size_t editLength(size_t frames, EditKind kind, const EditParams& p);

// 24-bit WAV (v0.98.8.2: mono stays mono). Returns false with `error` on failure.
bool saveSampleWav(const std::string& path, const AudioData& a, std::string* error = nullptr);
// "<dir>/<base>.wav", or "<dir>/<base>_2.wav", ... if it exists (results
// are saved as new files).
std::string uniqueSamplePath(const std::string& dir, const std::string& base);

}  // namespace og
