// Shared visualization geometry calculation for both the device UI and Web
// Editor PANEL/KNOBS (v0.99.1.1). Every curve, waveform, spectrum, envelope,
// sample overview, and developed ImageGrid preview is computed here using the
// exact same engine formulas so device and Web never diverge.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "core/patch.h"
#include "core/resources.h"

namespace og::ui {

// VA / Vector oscillator preview waveform (exact match to ChannelScreen::drawVaPage
// and ChannelScreen::drawVector: SHAPE phase warp, MipWave USER, LCG white/pink noise).
// `sawRising`: false -> 1 - 2p (VA), true -> 2p - 1 (Vector corner).
void sampleVaWave(int wave, float shape, const og::MipWave* user, int periods, int count, float* out,
                  uint32_t rngSeed = 1u, bool sawRising = false);

// West Coast primary wave (sine -> triangle -> saw) and MOD OSC wave (sine/tri/saw/sqr).
float westPrimaryAt(float ph, float shape);
float westModAt(int wave, float ph);

// West Coast static curves: folder transfer (-1..1), 1-cycle raw & folded waves,
// 2-cycle MOD wave, and 1.5*DECAY LPG gate fall curve.
struct WestVizData {
  std::vector<float> curve;   // [-1, 1]
  std::vector<float> raw;     // [-1, 1]
  std::vector<float> folded;  // [-1, 1]
  std::vector<float> mod;     // [-1, 1]
  std::vector<float> gate;    // [0, 1]
};
void sampleWestCurves(const og::ChannelPatch& cp, int curvePts, int wavePts, int modPts, int gatePts, WestVizData& out);

// Sample waveform min/max overview directly from in-RAM SampleData (no disk I/O).
void computeSampleOverview(const og::SampleData* data, int bins, std::vector<std::pair<float, float>>& out);

// Peak-normalized symmetric amplitude overview in [0, 1] (matching drawGranGraph / drawSampGraph).
void sampleOverviewPeakNormalized(const og::SampleData* data, int bins, std::vector<float>& out);

// SLOT processor curves using ProcOps::responseDb / ProcOps::shape directly.
// Filter/Comb/Formant: log frequency 100 Hz .. 10 kHz, clamped [-36, +24] dB.
void sampleSlotResponseDb(const og::ProcSlotPatch& sp, double sampleRate, double pitchMidi, int count, float* outDb);
// Ring: 2 periods of modulator gain.
void sampleSlotRing(const og::ProcSlotPatch& sp, const og::PatchResources& res, int count, float* out);
// Shaper: transfer curve (-1..1) + 1 period sine input & shaped output.
struct ShaperVizData {
  std::vector<float> curve;  // [-1, 1]
  std::vector<float> inWave;
  std::vector<float> outWave;
};
void sampleSlotShaper(const og::ProcSlotPatch& sp, const og::PatchResources& res, int curvePts, int wavePts,
                      ShaperVizData& out);

// Envelope curve matching drawEnvelopeGraph (MasterAdsr scaling, tempo sync,
// Slope / Quadratic / Step curves, sustain & loop markers).
struct EnvVizData {
  bool bipolar = false;
  float totalMs = 0.0f;
  int numPoints = 0;
  float sustainX = -1.0f;    // normalized [0, 1], <0 if none
  float loopStartX = -1.0f;  // normalized [0, 1], <0 if off
  float loopEndX = -1.0f;
  std::vector<std::pair<float, float>> points;  // normalized x in [0,1], level in [lo,1]
  std::vector<float> curveX;                    // polyline x in [0, 1]
  std::vector<float> curveY;                    // polyline level in [lo, 1]
};
void sampleEnvelopeCurve(const og::EnvelopeDef& env, const og::MasterAdsr& adsr, double tempo, int maxSteps,
                         EnvVizData& out);

// LFO 1-cycle waveform via og::lfoValue (includes S&H, smooth random, USER wave).
void sampleLfoCurve(const og::LfoPatch& lfo, const og::PatchResources* res, int count, float* out);

// Developed ImageGrid downsampled to RGB (respecting grid.color() vs Luma,
// matching ChannelScreen::drawPicture pixel-for-pixel).
void sampleImageGridRgb(const og::ImageGrid& grid, int maxW, int maxH, int& outW, int& outH,
                        std::vector<uint8_t>& outRgb);

// GRAND: the piano from above, for the device's screen and the Web's. A box 1 wide (the 52 white
// keys, A0 at the left) and 1 high: y = 0 the tail, y = 1 the front, where the keyboard begins.
struct GrandPlan {
  static constexpr int kKeys = 88;
  std::array<float, kKeys> x{};     // the key's middle, and its string's
  std::array<float, kKeys> end{};   // y of the string's far end (the bridge)
  std::array<bool, kKeys> black{};
  std::vector<std::pair<float, float>> rim;  // from the front left round the tail to the front right
};
const GrandPlan& grandPlan();
float grandRimY(float x);  // the rim above x: the soundboard lies below it

// VOICE articulatory pose (4+1 DOF smoothed over ~70 ms on both device and Web, v0.99.1.2).
struct VoiceMouthPose {
  float open = 0.0f;         // 0 (closed) .. 1 (wide open 'a')
  float tongueFront = 0.5f;  // 0 (far back 'o') .. 1 (far front 'i')
  float tongueHigh = 0.5f;   // 0 (flat low 'a') .. 1 (high 'i'/'u')
  float lipRound = 0.0f;     // 0 (neutral/spread) .. 1 (pursed/protruded 'u'/'o')
  float nasal = 0.0f;        // 0 (oral) .. 1 (syllabic 'n', closed lips + nasal resonance)
};

// VOICE articulatory cross-section + TRIM-adjusted vowel plane position (v0.99.1.2).
// Facing left (x=0 lips/front, x=1 pharynx/back; y=0 forehead, y=1 neck)
// so front-back and open-closed align visually with the vowel plane axes.
struct VoiceMouthViz {
  float effF1 = 800.0f;
  float effF2 = 1200.0f;
  float dotX = 0.74f;         // vowel plane normalized x [0..1] (F2 high left -> low right)
  float dotY = 0.92f;         // vowel plane normalized y [0..1] (F1 low top -> high bottom)
  VoiceMouthPose pose;        // current pose used to build the curves
  // Backwards-compatible scalar accessors matching pose fields.
  float jawOpen = 0.8f;
  float tongueFront = 0.25f;
  float tongueHigh = 0.25f;
  float lipRound = 0.0f;
  bool nasal = false;
  float upperLipY = 0.44f;
  float lowerLipY = 0.72f;
  float lipX = 0.20f;
  float toothX = 0.27f;
  float toothY0 = 0.38f;
  float toothY1 = 0.45f;
  std::vector<std::pair<float, float>> nose;    // smooth exterior forehead -> nose -> upper lip
  std::vector<std::pair<float, float>> nasalP;  // smooth internal nasal cavity passage
  std::vector<std::pair<float, float>> roof;    // smooth upper gum -> palate -> velum -> pharynx
  std::vector<std::pair<float, float>> jaw;     // smooth lower lip -> chin -> jaw underside -> neck
  std::vector<std::pair<float, float>> tongue;  // smooth tongue dorsal curve (matched x with floor)
  std::vector<std::pair<float, float>> floor;   // smooth inner oral floor strictly inside lower jaw
};

// Computes target articulatory pose & TRIM-adjusted vowel dot from 6 keyframe templates (a/i/u/e/o/n).
void voiceMouthTargetPose(float vowel, float f1Trim, float f2Trim, bool nasalN,
                          VoiceMouthPose& outPose, float& outDotX, float& outDotY,
                          float* outEffF1 = nullptr, float* outEffF2 = nullptr);
// Modulates a base vowel pose with live voice envelope level (0..1; 0 = lightly closed resting mouth)
// and initial lyric consonant articulation (`consonant` = og::Consonant 0..19, `ageMs` since onset).
void applyVoiceMouthDynamics(const VoiceMouthPose& baseVowel, float level, int consonant, float ageMs,
                             VoiceMouthPose& outPose);
// Exponentially smooths `cur` toward `target` over `dtMs` with time constant `tauMs` (~60 ms).
// Returns true if `cur` moved noticeably (still animating).
bool stepVoiceMouthPose(VoiceMouthPose& cur, const VoiceMouthPose& target, float dtMs, float tauMs = 60.0f);
// Builds smooth Bezier face silhouette, palate, upper teeth, inner oral floor, and tongue from `pose`.
void buildVoiceMouthFromPose(const VoiceMouthPose& pose, float dotX, float dotY, VoiceMouthViz& out,
                             float effF1 = 500.0f, float effF2 = 1500.0f);
// Convenience wrapper: computes target pose directly and builds `VoiceMouthViz`.
void computeVoiceMouth(float vowel, float f1Trim, float f2Trim, bool nasalN, VoiceMouthViz& out);

// --- Shared 1-cycle user wave analysis, synthesis & transforms (v0.99.2, SPEC 7.4, 13) ---
inline constexpr int kWaveHarmonicsCount = 64;

enum class WaveTransformOp : uint8_t {
  Smooth = 0,
  FlipX,
  FlipY,
  Normalize,
  RemoveDc,
  Seamless,
};

// Returns the wrap discontinuity |cycle[2047] - cycle[0]| (0..2).
float waveEdgeGap(const float* cycle2048);

// Decomposes a 2048-sample 1-cycle waveform into harmonics 1..64 via engine FFT.
// Magnitudes are peak-normalized into [0, 1]; phases are in [-pi, pi].
void waveAnalyzeHarmonics(const float* cycle2048, float* outMag64, float* outPhase64);

// Synthesizes a 2048-sample 1-cycle waveform from harmonics 1..64 via inverse FFT.
// If `phase64` is null, uses -pi/2 (sine phase) for every harmonic. DC-free, peak-normalized.
void waveSynthesizeFromHarmonics(const float* mag64, const float* phase64, float* outCycle2048);

// Applies an in-place periodic 1-cycle transform to a 2048-sample waveform.
void waveTransformCycle(float* cycle2048, WaveTransformOp op);

// Samples `count` evenly spaced points from `wave->raw()` (zeros if null/empty).
void sampleWavePreview(const og::MipWave* wave, int count, float* out);

// --- Image slots: histogram, pitch and time guides (v0.99.4, SPEC 13.1) -------

// Histogram of a grid's brightness, 64 bins, the highest bin = 1 (the IMG
// develop screen and the Web PAINT).
void imageHistogram64(const og::ImageGrid& grid, float* out64);

// Who plays an image slot: Image Synth on channel `ch` (procSlot -1) or an
// Image Filter in SLOT `procSlot` (0 / 1) of channel `ch`.
struct ImageGuideUser {
  int ch = 0;
  int procSlot = -1;
  std::string label;  // "A IMAGE SYNTH", "B SLOT 1 IMG FLT"
};
// The users of image slot `slot` (0..3), enabled channels only, in channel order.
std::vector<ImageGuideUser> imageGuideUsers(const og::Patch& p, int slot);

// One row band as the user plays it (Image Synth ROWS, Image Filter BANDS):
// y0 / y1 are fractions of the sounding (developed) picture, 0 = top.
struct ImageGuideBand {
  float y0 = 0.0f, y1 = 0.0f;
  double hz = 0.0;    // at the base key (Image Synth) / the band's centre (Image Filter)
  float note = 0.0f;  // MIDI note number of `hz` (fractional)
};
struct ImageGuides {
  bool valid = false;
  bool imageSynth = true;  // false: Image Filter
  bool notes = false;      // every band is a note (MAPPING SEMITONE / SCALE)
  std::string scale;       // the scale's name (MAPPING SCALE), else ""
  std::vector<ImageGuideBand> bands;  // top (high) to bottom (low)
  // The C of each octave in range: y (fraction, 0 = top) and the octave (C4 = 4).
  std::vector<std::pair<float, int>> octaves;
  // Time: the play range (fractions of the sounding picture's width) lasts
  // `beats` beats (synced, after TIME BY WIDTH) or `seconds`.
  bool synced = false;
  double beats = 0.0, seconds = 0.0;
  float u0 = 0.0f, u1 = 1.0f;
};
// `sounding`: the grid the user plays (for TIME BY WIDTH), may be null.
ImageGuides imageGuides(const og::Patch& p, const ImageGuideUser& user, double tempo, const og::ImageGrid* sounding);

}  // namespace og::ui
