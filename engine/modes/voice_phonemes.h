// VOICE phoneme table (SPEC 6.10, v0.80): how each Japanese consonant is
// made. One row per Consonant (core/lyrics.h); tune the sounds here (see
// docs/voice.md for what each column does and how to adjust it by ear).
#pragma once

#include "core/lyrics.h"

namespace og {

enum class PhonemeKind : uint8_t {
  None,       // vowel only
  Plosive,    // closure (silence) -> noise burst -> transition (k g t d p b)
  Fricative,  // band-limited noise -> transition (s sh f)
  Affricate,  // closure -> burst -> frication -> transition (ts ch z j)
  Nasal,      // nasal murmur (low resonance, damped highs) -> transition (m n)
  Flap,       // a very short dip of the voice -> transition (r)
  Semivowel,  // the "i" / "u" mouth held briefly -> fast transition (y w)
  Aspirate,   // breath through the following vowel's formants -> transition (h)
};

struct PhonemeDef {
  const char* name;
  PhonemeKind kind;
  bool voiced;      // the vocal folds sound during the closure / frication
  float closureMs;  // closure (silence; a weak "voice bar" if voiced), or the flap dip
  float burstMs;    // noise burst after the closure
  float fricMs;     // frication, nasal murmur, semivowel hold or aspiration
  float transMs;    // formant transition into the vowel
  float votMs;      // unvoiced stops / affricates: breath only before the voice (v0.81)
  float noiseHz;    // centre of the burst / frication noise band
  float noiseBw;    // width of that band (Hz)
  float noiseDb;    // level of the noise against the vowel's level (dB)
  float voiceDb;    // level of the voiced part (voice bar, murmur, hold, flap dip) (dB)
  float zeroHz;     // nasals: the anti-resonance ("valley") of the murmur, 0 = none (v0.82)
  float burstBand;  // share of band noise in the burst (place colour; the rest goes through the formants, v0.83)
  float locus[3];   // F1..F3 where the transition starts (Hz); nasals: the murmur
  float noiseLpHz;  // low-pass on the noise band (Hz, scaled by SHIFT like the band), 0 = none (v0.85)
};

const PhonemeDef& phonemeDef(Consonant c);

// Formants of the syllabic / final ん (Hz), and its anti-resonance (v0.82).
extern const float kNasalNFormants[3];
extern const float kNasalNZero;

}  // namespace og
