// GRAND: a grand piano computed from a model, no recorded material.
//
// A voice (grand.cpp, kGrandModeOps) reads tables: the force of the hammer, the resonances of
// the key's strings (A0 .. A4), and from C#4 up a treble of struck resonances. What goes from the
// bridge into the soundboard leaves the voices on a third path (ModeOps::renderSend); the board
// itself, `Stage`, runs once per channel on the sum of the voices (Engine::processGrand), so the
// strings of all the keys share it, as in the instrument.
#pragma once

#include <cstdint>

#include "mod/envelope.h"

namespace og {
namespace grand {

inline constexpr int kFirstKey = 21, kLastKey = 108;  // A0 .. C8; a key outside plays the last one, moved in pitch
inline constexpr int kBoardModes = 72;
// The board on the CardputerZero at 1000 MHz, ns per sample (og_bench "GRAND, 1 voice" less the engine
// and the voice).
inline constexpr float kStageNs = 467.0f;
// No more voices than this, whatever the cost model says: eight strikes in one call are what
// the device was measured to take.
inline constexpr int kMaxVoices = 8;
// Voices besides, on which notes given up fade out (Engine::startGrandNote()).
inline constexpr int kSpareVoices = 2;

// The amp a grand piano is played with: it stays out of the way. The dampers are in the model, so
// the envelope is open while the key is held and for 30 s after it (the longest tail), and there
// is no velocity sensitivity, since the hammer has its own. Set where GRAND is chosen on the
// screen (ui/synth.cpp); a patch file holds it like any other amp.
inline constexpr float kPianoAmpVelSens = 0.0f;
EnvelopeDef pianoAmpEnv();
bool isPianoAmpEnv(const EnvelopeDef& e);

struct Stage {
  alignas(16) float zr[kBoardModes], zi[kBoardModes], pr[kBoardModes], pi[kBoardModes];
  alignas(16) float wl[kBoardModes], wr[kBoardModes];    // the weights now (left, right)
  alignas(16) float dl[kBoardModes], dr[kBoardModes];    // their steps per sample while BODY moves
  float body = -1.0f;                                    // what the weights are for (-1: none yet)
  float side = 1.0f, sideTo = 1.0f, dSide = 0.0f;        // WIDTH on the side signal
  float inScale = 1.0f, fastest = 0.0f;
  bool moving = false;   // the weights move in this period
  bool ringing = false;  // some sound is left in the board
  bool fresh = true;     // the first control() sets the values at once
};

void reset(Stage& s, double sampleRate);
void silence(Stage& s);  // stops the board at once
// Once per control period with the live parameters of the mode in layout order; `period` is the
// number of samples until the next call.
void control(Stage& s, const float* params, int period);
// Adds the board's sound to l / r; `send` is the sum of the voices' third outputs. Any n.
void board(Stage& s, const float* send, float* l, float* r, int n);
// WIDTH on the whole sound of the channel, after board().
void width(Stage& s, float* l, float* r, int n);

// Layout order of the mode's parameters.
enum Param { kBright, kHammer, kDecay, kBody, kMotion, kNoise, kWidth, kParamCount };

}  // namespace grand
}  // namespace og
