// v0.98.8.4 (SPEC 6.3, SPEC 19 #129): a Wavetable table from a recording,
// cut at its pitch (SMP > TABLE). Cutting every 2048 samples would not
// follow the pitch (a noisy table), so each frame is one period:
//
//   1. the pitch track (pitch.h) over S..E, or a pitch given;
//   2. `frames` places spread over the pitched part of S..E;
//   3. at each, the first rising zero crossing (of a lightly smoothed copy)
//      and the period there; `cycles` periods from it, each read at 2048
//      points (Hermite), averaged (steadier, less noise);
//   4. the mismatch between the cycle's end and its start taken out as a
//      straight line (no click at the wrap), the DC removed;
//   5. each frame turned (circularly) to match the one before best (FFT
//      cross-correlation): POSITION morphs without the frames cancelling;
//   6. every frame to the same peak.
//
// App layer, off the audio thread.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "pitch.h"

namespace og {

inline constexpr int kTableFrameSize = 2048;
inline constexpr int kTableMaxFrames = 64;

struct TableMakeParams {
  int frames = 16;      // 1 .. 64
  int cycles = 2;       // periods averaged into a frame, 1 .. 4
  bool align = true;    // frames turned to match the one before
  double hz = 0.0;      // > 0: the pitch given (no tracking)
  bool first = false;   // v0.98.8.5.1: one frame from the first pitched place (1 WAVE: at S)
};

struct TableMakeResult {
  bool ok = false;
  std::string error;           // "unpitched", "too short"
  std::vector<float> frames;   // count x 2048
  int count = 0;
  double hz = 0.0;             // the median pitch used
  std::vector<size_t> places;  // where each frame was cut (its zero crossing)
};

// `mono` at `rate`, the part [start, end). v0.98.8.5: `track`, when given, is
// pitchTrack(mono, rate, start, end, 512) already made (SMP > TABLE's view):
// the same table, without tracking the pitch again.
TableMakeResult makeTable(const std::vector<float>& mono, double rate, size_t start, size_t end, const TableMakeParams& p,
                          const std::vector<PitchFrame>* track = nullptr);

// One cycle (a user wave, SPEC 7.4) at `at`: the same cut, one frame, from
// the first pitched place at or after `at` (v0.98.8.5.1: it was the middle of
// the quarter of a second after `at`, and could start before `at`). `end`:
// the end of the sound (not E); "too short" when less than 4096 samples are
// left after `at`.
TableMakeResult makeSingleWave(const std::vector<float>& mono, double rate, size_t at, size_t end, const TableMakeParams& p);

// `rel` under `dataDir` ("Tables/x.wav"): the frames as a mono 24-bit WAV.
bool saveTable(const std::string& path, const TableMakeResult& t, std::string* error = nullptr);

}  // namespace og
