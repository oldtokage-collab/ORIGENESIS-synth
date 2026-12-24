// v0.86: the voice estimate of a patch with lyrics includes the cost of the
// consonants (cost::kVoiceLyricsNs per VOICE channel).
#include <cmath>

#include "core/cpu_cost.h"
#include "core/patch.h"
#include "test.h"

using namespace og;

namespace {

Patch voicePatch(int channels, const char* lyrics) {
  Patch p = makeInitPatch();
  for (int c = 0; c < config::kNumChannels; ++c) {
    p.channels[c].enabled = c < channels;
    p.channels[c].setMode(SynthMode::Voice);
  }
  p.voice.voices = config::kMaxVoices;
  p.lyrics.setText(lyrics);
  sanitize(p);
  return p;
}

}  // namespace

TEST(voice, estimate_lyrics_add_the_consonant_cost) {
  const VoiceEstimate plain = estimateVoices(voicePatch(1, ""), 48000.0, nullptr);
  const VoiceEstimate sung = estimateVoices(voicePatch(1, "ko n ni chi wa"), 48000.0, nullptr);
  CHECK(std::fabs((sung.voiceNs - plain.voiceNs) - cost::kVoiceLyricsNs * cost::kModelMargin) < 0.01f);
  // Measured (v0.85, PC): consonants cost about 40 % more than the same voice;
  // v0.98.2 on the device: 29 % more (og_bench --calibrate).
  CHECK(sung.voiceNs > plain.voiceNs * 1.25f);
}

TEST(voice, estimate_lyrics_cost_per_voice_channel) {
  // Three VOICE channels sing the same lyrics: each pays the consonants, so
  // fewer voices fit than without lyrics.
  const VoiceEstimate plain = estimateVoices(voicePatch(3, ""), 48000.0, nullptr);
  const VoiceEstimate sung = estimateVoices(voicePatch(3, "sa shi su"), 48000.0, nullptr);
  CHECK(std::fabs((sung.voiceNs - plain.voiceNs) - 3.0f * cost::kVoiceLyricsNs * cost::kModelMargin) < 0.01f);
  CHECK(sung.fitSteady < plain.fitSteady);
}

TEST(voice, estimate_lyrics_do_not_charge_other_modes) {
  // Lyrics in a patch without a VOICE channel cost nothing.
  Patch p = makeInitPatch();
  const float before = estimateVoices(p, 48000.0, nullptr).voiceNs;
  p.lyrics.setText("ka ki ku");
  sanitize(p);
  CHECK(!p.lyrics.empty());
  CHECK(estimateVoices(p, 48000.0, nullptr).voiceNs == before);
}
