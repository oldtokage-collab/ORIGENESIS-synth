#include "modes/voice_phonemes.h"

namespace og {
namespace {

using K = PhonemeKind;

// Starting values from the acoustic-phonetics literature, simplified for a
// robotic voice; adjust by ear (docs/voice.md). Order = Consonant enum.
// Times in ms, frequencies in Hz, levels in dB against the vowel's level.
// v0.81 (listening notes): shorter bursts, quieter and shorter frication,
// VOT for k t p ts ch, longer and louder nasal murmur.
// v0.82 (second notes): louder voice bars (g d b), r back to a shallow dip
// from its own place, nasal zeros, longer and quieter ch, quieter s / sh /
// ts / h, f as rounded-lip breath, shorter t VOT, quick nasal release.
// v0.83 (third notes): burst band share per consonant (alveolars more), a
// longer and louder g burst, n at F2 1800 with its zero at 1800, nasal
// transitions back to 30 ms, louder z / j noise, a little less s / sh / ts /
// ch / h, t VOT 10 ms, r with a soft-release noise level for fresh notes.
// v0.84 (fourth notes): z / j noise back to -15 dB (5-7 dB above s, heard
// as "su" after the za row).
// v0.85 (fifth notes): a low-pass on the noise band (lpHz; 5600 Hz for
// s sh t ts ch, 3900 Hz for z j d: the top of the noise was the piercing
// "su" / "chi" at the onset). noiseDb is the level after the low-pass,
// lowered by what the low-pass takes, so the band sounds as it was heard.
//  name   kind        voiced closure burst  fric  trans   vot  noiseHz  noiseBw  noiseDb voiceDb  zeroHz  band  locus F1 F2 F3           lpHz
const PhonemeDef kTable[kConsonantCount] = {
    {"-",  K::None,      false,  0.0f,  0.0f,   0.0f,  0.0f,  0.0f,    0.0f,    0.0f,   0.0f,   0.0f,    0.0f, 0.0f,  {0.0f, 0.0f, 0.0f},    0.0f},
    {"k",  K::Plosive,   false, 55.0f, 10.0f,   0.0f, 35.0f, 35.0f, 2200.0f, 1600.0f, -12.0f,   0.0f,    0.0f, 0.3f,  {250.0f, 2000.0f, 2600.0f},    0.0f},
    {"g",  K::Plosive,   true,  45.0f, 10.0f,   0.0f, 35.0f,  0.0f, 2000.0f, 1400.0f, -14.0f, -12.0f,    0.0f, 0.3f,  {250.0f, 2000.0f, 2600.0f},    0.0f},
    {"s",  K::Fricative, false,  0.0f,  0.0f,  70.0f, 35.0f,  0.0f, 6000.0f, 3500.0f, -22.5f,   0.0f,    0.0f, 0.0f,  {300.0f, 1700.0f, 2700.0f}, 5600.0f},
    {"sh", K::Fricative, false,  0.0f,  0.0f,  80.0f, 40.0f,  0.0f, 3500.0f, 2500.0f, -15.5f,   0.0f,    0.0f, 0.0f,  {300.0f, 2100.0f, 2900.0f}, 5600.0f},
    {"z",  K::Affricate, true,  25.0f,  5.0f,  55.0f, 35.0f,  0.0f, 6000.0f, 3500.0f, -27.5f,  -8.0f,    0.0f, 0.5f,  {300.0f, 1700.0f, 2700.0f}, 3900.0f},
    {"j",  K::Affricate, true,  30.0f,  5.0f,  50.0f, 40.0f,  0.0f, 3500.0f, 2500.0f, -17.5f,  -8.0f,    0.0f, 0.4f,  {300.0f, 2100.0f, 2900.0f}, 3900.0f},
    {"t",  K::Plosive,   false, 55.0f,  7.0f,   0.0f, 35.0f, 10.0f, 4500.0f, 3000.0f, -17.5f,   0.0f,    0.0f, 0.6f,  {250.0f, 1700.0f, 2700.0f}, 5600.0f},
    {"ts", K::Affricate, false, 45.0f,  4.0f,  40.0f, 30.0f, 10.0f, 6000.0f, 3500.0f, -20.5f,   0.0f,    0.0f, 0.5f,  {300.0f, 1700.0f, 2700.0f}, 5600.0f},
    {"ch", K::Affricate, false, 45.0f,  4.0f,  60.0f, 40.0f, 10.0f, 3500.0f, 2500.0f, -16.5f,   0.0f,    0.0f, 0.4f,  {300.0f, 2100.0f, 2900.0f}, 5600.0f},
    {"d",  K::Plosive,   true,  40.0f,  5.0f,   0.0f, 30.0f,  0.0f, 4000.0f, 3000.0f, -20.0f, -12.0f,    0.0f, 0.6f,  {250.0f, 1700.0f, 2700.0f}, 3900.0f},
    {"n",  K::Nasal,     true,   0.0f,  0.0f,  70.0f, 30.0f,  0.0f,    0.0f,    0.0f,   0.0f,  -5.0f, 1800.0f, 0.0f,  {250.0f, 1800.0f, 2600.0f},    0.0f},
    {"h",  K::Aspirate,  false,  0.0f,  0.0f,  40.0f, 30.0f,  0.0f,    0.0f,    0.0f, -20.0f,   0.0f,    0.0f, 0.0f,  {0.0f, 0.0f, 0.0f},    0.0f},
    {"f",  K::Aspirate,  false,  0.0f,  0.0f,  50.0f, 35.0f,  0.0f,    0.0f,    0.0f, -20.0f,   0.0f,    0.0f, 0.0f,  {300.0f, 900.0f, 2400.0f},    0.0f},
    {"b",  K::Plosive,   true,  45.0f,  4.0f,   0.0f, 35.0f,  0.0f,  800.0f, 1000.0f, -18.0f, -12.0f,    0.0f, 0.15f, {250.0f, 900.0f, 2300.0f},    0.0f},
    {"p",  K::Plosive,   false, 60.0f,  6.0f,   0.0f, 30.0f, 20.0f, 1000.0f, 1400.0f, -14.0f,   0.0f,    0.0f, 0.15f, {250.0f, 900.0f, 2300.0f},    0.0f},
    {"m",  K::Nasal,     true,   0.0f,  0.0f,  70.0f, 30.0f,  0.0f,    0.0f,    0.0f,   0.0f,  -5.0f, 1000.0f, 0.0f,  {250.0f, 1000.0f, 2400.0f},    0.0f},
    {"y",  K::Semivowel, true,   0.0f,  0.0f,  25.0f, 70.0f,  0.0f,    0.0f,    0.0f,   0.0f,  -2.0f,    0.0f, 0.0f,  {300.0f, 2300.0f, 3000.0f},    0.0f},
    {"r",  K::Flap,      true,  20.0f,  0.0f,   0.0f, 30.0f,  0.0f,    0.0f,    0.0f, -20.0f, -14.0f,    0.0f, 0.0f,  {300.0f, 1700.0f, 2500.0f},    0.0f},
    {"w",  K::Semivowel, true,   0.0f,  0.0f,  25.0f, 70.0f,  0.0f,    0.0f,    0.0f,   0.0f,  -2.0f,    0.0f, 0.0f,  {330.0f, 750.0f, 2400.0f},    0.0f},
};

}  // namespace

const float kNasalNFormants[3] = {250.0f, 1800.0f, 2700.0f};
const float kNasalNZero = 1400.0f;

const PhonemeDef& phonemeDef(Consonant c) {
  const int i = static_cast<int>(c);
  return kTable[i >= 0 && i < kConsonantCount ? i : 0];
}

}  // namespace og
