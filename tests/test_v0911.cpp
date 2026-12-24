// v0.91.1: the factory patches from the data folder laid out like the
// device's ORIGENESIS/ (build/data: Patches/, Samples/, Tapes/, Images/,
// Tables/), so the patches with samples and pictures (07 .. 11) sound in the
// simulator.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/engine.h"
#include "synth.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;

double rmsOf(Engine& e, double ms) {
  const int frames = static_cast<int>(ms * kSr / 1000.0);
  std::vector<float> l(128), r(128);
  double acc = 0.0;
  int n = 0;
  for (int done = 0; done < frames; done += 128) {
    e.process(l.data(), r.data(), 128);
    for (int i = 0; i < 128; ++i, ++n) acc += 0.5 * (l[static_cast<size_t>(i)] * l[static_cast<size_t>(i)] + r[static_cast<size_t>(i)] * r[static_cast<size_t>(i)]);
  }
  return n ? std::sqrt(acc / n) : 0.0;
}

}  // namespace

TEST(ui, factory_patches_from_the_data_folder) {
  Engine e;
  e.prepare(kSr);
  ui::Synth s(e);
  REQUIRE(s.scanData(OG_DATA_DIR) == 64);  // v0.99.19: the 64 of v1.0
  for (int i = 0; i < s.patchCount(); ++i) {
    std::string err = "?";
    REQUIRE(s.selectPatch(i, &err));
    if (!err.empty()) std::printf("  patch %d: %s\n", i + 1, err.c_str());
    CHECK(err.empty());  // every sample and picture loaded
    rmsOf(e, 100.0);     // the patch-change fade
    for (int note : {57, 60, 64}) s.noteOn(note, 0.8f);
    const double rms = rmsOf(e, 1500.0);
    for (int note : {57, 60, 64}) s.noteOff(note);
    s.allSoundOff();
    rmsOf(e, 200.0);
    // v0.96.5: a patch played by the microphone (19 Vocoder Mic Talk) is
    // silent without one; it only has to load.
    if (usesLiveInput(s.patch())) continue;
    if (rms < 0.005) std::printf("  patch %d (%s): rms %.5f\n", i + 1, s.patchName().c_str(), rms);
    CHECK(rms >= 0.005);
  }
  // From the patch folder alone (the way of v0.88 .. v0.91) the samples of
  // 07 are not found: the reason for the data folder.
  ui::Synth old(e);
  REQUIRE(old.scanPatches(std::string(OG_SOURCE_DIR) + "/tests/fixtures/factory_v0.98") == 19);
  std::string err;
  REQUIRE(old.selectPatch(6, &err));
  CHECK(!err.empty());
}
