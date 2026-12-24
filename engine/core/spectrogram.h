// Spectrogram export (SPEC 11.2, v0.77): a sound -> a picture that Image
// Synth reads back (MetaSynth's Spectrum Synth idea). The rows are analysed
// at exactly the frequencies Image Synth plays for the same pitch settings;
// brightness is the level in dB (1 = the loudest cell, 0 = -dbRange dB), the
// inverse of Image Synth's "db" level curve. R = left, G = right, B = 0.
// Off the audio thread only (allocates).
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "core/resources.h"
#include "modes/imagesynth.h"

namespace og {

struct SpectrogramSettings {
  ImageSynthPitch pitch;       // rows, mapping, scale, frequency range (Image Synth meaning)
  float dbRange = 90.0f;       // 30..120: brightness 0 = -dbRange dB below the loudest cell
  float colsPerSecond = 50.0f; // used when cols == 0
  int cols = 0;                // > 0: fixed column count; at most ImageGrid::kMaxCols
  int fftSize = 0;             // 0: about 85 ms (4096 at 48 kHz); otherwise a power of two
};

struct Spectrogram {
  ImageData image;       // cols x ImageGrid::kRows, RGB 0..1
  double seconds = 0.0;  // length of the sound = Image Synth duration for a replay
  float peak = 0.0f;     // amplitude of the loudest cell (0 dB)
  int cols = 0;
};

// `right` may be the same pointer as `left` (mono). Column c is analysed at
// c / (cols - 1) of the sound, where Image Synth plays it.
bool analyzeSpectrogram(const float* left, const float* right, size_t frames, double sampleRate,
                        const SpectrogramSettings& s, Spectrogram& out, std::string* error = nullptr);

// Patch gain (dB) of an Image Synth replay (db curve, same settings, held at
// full level, channel level 1, centred) that restores the analysed level,
// including the pan law and the fixed master headroom. May be outside the
// patch range (-60..12 dB).
float spectrogramReplayGainDb(const Spectrogram& sp, int rows);

// Combines pictures of the same height (v0.77 examples): the result is as
// wide as the widest; missing columns are black.
enum class ImageCombine { Add, Max, Screen };
bool combineImages(const std::vector<ImageData>& in, ImageCombine mode, ImageData& out,
                   std::string* error = nullptr);

}  // namespace og
