// Minimal WAV writer / reader (PCM 16 / 24 / 32 bit, float 32). App layer and tools.
// v0.99.9: the readers also read AIFF and AIFF-C (uncompressed NONE / twos,
// little-endian sowt, 32-bit float fl32; 8 / 16 / 24 / 32 bit), told apart
// by the file's first bytes, so every reader of material takes both.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace og {

enum class WavFormat { Pcm16, Pcm24, Float32 };

// Write stereo audio. 16-bit output uses TPDF dither (fixed seed, so the
// result is reproducible).
bool writeWavStereo(const std::string& path, const std::vector<float>& left,
                    const std::vector<float>& right, int sampleRate, WavFormat fmt,
                    std::string* error = nullptr);

// Write mono audio (the same formats and dither).
bool writeWavMono(const std::string& path, const std::vector<float>& samples, int sampleRate, WavFormat fmt,
                  std::string* error = nullptr);

// v0.99.9: an audio file's own loop (an AIFF's INST sustain loop between two
// MARK markers). mode 0: none, 1: forward, 2: forward and backward.
struct AudioLoop {
  int mode = 0;
  int64_t start = 0, end = 0;  // frames
};

// v0.99.9: the material file names an audio reader takes (lower case, with
// the dot): ".wav", ".aif", ".aiff".
bool isAudioExt(const std::string& extLower);
bool isAiffExt(const std::string& extLower);
// A material file's name (or path) ends in one of them (any case).
bool isAudioFileName(const std::string& name);

struct WavData {
  int sampleRate = 0;
  int channels = 0;
  std::vector<std::vector<float>> samples;  // [channel][frame]
};

// Reads PCM 8 (v0.99.9) / 16 / 24 / 32 bit and float 32 files, 8 .. 192 kHz; v0.98.8.5.1:
// the first two channels of a file with more.
bool readWav(const std::string& path, WavData& out, std::string* error = nullptr);
// v0.99.9: audio (one or two channels) as the bytes of a WAV file (the Web
// editor plays an AIFF as one: not every browser plays AIFF).
std::vector<uint8_t> wavBytes(const WavData& d, WavFormat fmt);
// v0.98.8.5.1 (review #3): at most `maxFrames` frames from frame `first`
// (FILES / the picker keep at most what EDIT opens, a long file's start).
bool readWavPart(const std::string& path, WavData& out, size_t first, size_t maxFrames, std::string* error = nullptr);
// v0.98.8.5.1: the peak of each of `columns` parts of the whole file, read a
// little at a time (the waveform of a file too long to hold).
bool readWavPeaks(const std::string& path, int columns, std::vector<float>& peaks, std::string* error = nullptr);

// v0.98.8: the header alone (the FILES list: length, channels, rate).
struct WavInfo {
  int sampleRate = 0;
  int channels = 0;
  int bits = 0;
  bool isFloat = false;
  int64_t frames = 0;
  bool aiff = false;       // v0.99.9: an AIFF / AIFF-C file
  AudioLoop loop;          // v0.99.9: its sustain loop, if any
};
bool readWavInfo(const std::string& path, WavInfo& out, std::string* error = nullptr);

// v0.98.8.5.1 (Gemini's review #9): a file written as `<path>.tmp` takes the
// name `path` when `ok`, else it is removed: a failed save (a full card)
// leaves no half-written file behind.
bool commitWavFile(const std::string& tmpPath, const std::string& path, bool ok, std::string* error = nullptr);

// v0.98.8: a 24-bit PCM file written as the audio comes (the recorder's
// writer thread): open(), write() any number of times, close() (which may
// keep only the first `keepFrames`). Not for the audio thread.
class WavStreamWriter {
 public:
  WavStreamWriter() = default;
  ~WavStreamWriter();
  WavStreamWriter(const WavStreamWriter&) = delete;
  WavStreamWriter& operator=(const WavStreamWriter&) = delete;
  bool open(const std::string& path, int channels, int sampleRate, std::string* error = nullptr);
  // `frames` interleaved frames (channels floats each).
  bool write(const float* interleaved, size_t frames);
  // Fixes the header; `keepFrames` >= 0 cuts the file to that many frames.
  bool close(int64_t keepFrames = -1);
  int64_t frames() const { return frames_; }
  bool isOpen() const { return f_ != nullptr; }

 private:
  std::FILE* f_ = nullptr;
  std::string path_;
  int channels_ = 1;
  int64_t frames_ = 0;
  std::vector<uint8_t> buf_;
};

}  // namespace og
