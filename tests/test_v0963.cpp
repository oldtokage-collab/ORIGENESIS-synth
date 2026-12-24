// v0.96.3 (SPEC 19 #87): the WEST voice estimate follows the measured cost,
// the factory patches 14 / 15.
#include <cstdio>
#include <string>

#include "core/cpu_cost.h"
#include "core/patch.h"
#include "patch_meta.h"
#include "modes/mode.h"
#include "modes/west.h"
#include "test.h"

using namespace og;

namespace {

Patch westPatch(float fm, float shape) {
  Patch p;
  ChannelPatch& ch = p.channels[0];
  ch.enabled = true;
  ch.setMode(SynthMode::West);
  const ParamLayout& l = *modeOps(SynthMode::West).layout;
  ch.params[static_cast<size_t>(l.find("fm"))] = fm;
  ch.params[static_cast<size_t>(l.find("shape"))] = shape;
  return p;
}

}  // namespace

TEST(west, voice_estimate_follows_measurement) {
  // v0.98.2 (SPEC 19 #109), og_bench --calibrate on the device (performance):
  // WEST 694.5 ns a voice, +80.2 with the MOD OSC, +76.0 with SHAPE, plus the
  // voice's base 27.4; the estimate adds the margin (x 1.15). The fit is the
  // smaller of sounding and starting all at once (6.2 us a voice).
  const VoiceEstimate plain = estimateVoices(westPatch(0.0f, 0.0f));
  const VoiceEstimate mod = estimateVoices(westPatch(0.5f, 0.0f));
  const VoiceEstimate both = estimateVoices(westPatch(0.5f, 1.0f));
  CHECK_NEAR(plain.voiceNs, 830.2f, 1.0f);
  CHECK_NEAR(mod.voiceNs, 922.4f, 1.0f);
  CHECK_NEAR(both.voiceNs, 1009.8f, 1.0f);
  std::printf("    WEST voices (model, 48 kHz): %d plain, %d with the MOD OSC, %d with SHAPE too\n", plain.fit,
              mod.fit, both.fit);
  CHECK_EQ(plain.fit, 17);
  CHECK_EQ(mod.fit, 15);
  CHECK_EQ(both.fit, 14);
}

TEST(factory, west_patches_keep_their_voices) {
  // 14 West Tilt Metal asks for 6 voices, 15 West Wood Pong for 8: both stay
  // below what the estimate allows (with their master FX counted).
  for (const char* name : {"14_West_Tilt_Metal", "15_West_Wood_Pong"}) {
    Patch p;
    PatchMeta m;
    REQUIRE(loadPatchFileWithMeta(std::string(OG_SOURCE_DIR) + "/tests/fixtures/factory_v0.98/" + name + ".json", p, m).ok);
    CHECK(m.factory && !m.id.empty());
    const VoiceEstimate e = estimateVoices(p);
    std::printf("    %s: asks %d, fits %d\n", name, p.voice.voices, e.fit);
    CHECK_EQ(e.voices, p.voice.voices);
  }
}
