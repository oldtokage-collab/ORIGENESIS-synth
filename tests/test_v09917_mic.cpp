// v0.99.17: the MIC LEVEL modulation source (SPEC 7.3). The engine measures the
// microphone input it is given (smoothed RMS, -55 .. -30 dBFS as 0 .. 1), and a
// patch that reads it asks the platform for the microphone.
#include <cmath>
#include <string>
#include <vector>

#include "config.h"
#include "core/dsp_util.h"
#include "core/engine.h"
#include "core/patch.h"
#include "test.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "widgets.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;
constexpr int kBlock = 128;

// Channel A at level 0; MIC LEVEL opens it (amount 1): the output follows the source.
Patch micLevelPatch() {
  Patch p;
  p.voice.voices = 1;
  ChannelPatch& ch = p.channels[0];
  ch.enabled = true;
  ch.setMode(SynthMode::VA);
  ch.level = 0.0f;
  ch.amp.velSens = 0.0f;
  p.matrix[0].source = ModSource::MicLevel;
  p.matrix[0].dest = ModDest::ChALevel;
  p.matrix[0].amount = 1.0f;
  return p;
}

// RMS of the output (left) per section; `inDb` is the input sine's RMS in dBFS
// for each section (nullopt-like: below -150 = no input at all, nullptr).
struct Run {
  Engine e;
  std::vector<float> l = std::vector<float>(kBlock), r = std::vector<float>(kBlock), in = std::vector<float>(kBlock);
  int64_t t = 0;
  Run() {
    e.prepare(kSr, kBlock);
    CHECK(e.setPatch(micLevelPatch()));
    e.postEvent(Event::noteOn(57, 1.0f));
  }
  // Renders `sec` seconds; returns the output RMS of its last `tailSec`.
  double render(double sec, double inDb, double tailSec) {
    const int n = static_cast<int>(sec * kSr), tail = static_cast<int>(tailSec * kSr);
    const float amp = inDb < -150.0 ? 0.0f : static_cast<float>(std::sqrt(2.0) * std::pow(10.0, inDb / 20.0));
    double s = 0.0;
    int counted = 0;
    for (int at = 0; at < n; at += kBlock) {
      for (int i = 0; i < kBlock; ++i)
        in[static_cast<size_t>(i)] = amp * static_cast<float>(std::sin(kTwoPi * 220.0 * static_cast<double>(t + i) / kSr));
      e.process(l.data(), r.data(), kBlock, inDb < -150.0 ? nullptr : in.data());
      t += kBlock;
      if (at + kBlock > n - tail) {
        for (float x : l) s += static_cast<double>(x) * x;
        counted += kBlock;
      }
    }
    return counted ? std::sqrt(s / counted) : 0.0;
  }
};

}  // namespace

TEST(mic_level, uses_mic_level) {
  Patch p;
  CHECK(!usesMicLevel(p));
  p.matrix[3].source = ModSource::MicLevel;
  p.matrix[3].dest = ModDest::ChALevel;
  CHECK(!usesMicLevel(p));  // amount 0
  p.matrix[3].amount = 0.25f;
  CHECK(usesMicLevel(p));
  p.matrix[3].dest = ModDest::None;
  CHECK(!usesMicLevel(p));  // no destination
  p.matrix[3] = ModSlot{};
  p.matrix[5].source = ModSource::Lfo1;
  p.matrix[5].via = ModSource::MicLevel;
  p.matrix[5].dest = ModDest::Pitch;
  p.matrix[5].amount = 0.1f;
  CHECK(usesMicLevel(p));  // as via
  CHECK(!usesLiveInput(p));  // the sound of the microphone is not used
}

TEST(mic_level, follows_the_input_level) {
  Run a;
  CHECK(a.render(0.5, -200.0, 0.2) < 1e-6);  // no input: 0
  const double top = a.render(1.0, -30.0, 0.3);
  CHECK(top > 1e-3);
  const double mid = a.render(1.5, -42.5, 0.3);  // halfway in dB: half the level
  CHECK_NEAR(mid / top, 0.5, 0.05);
  const double above = a.render(1.0, -6.0, 0.3);  // held to 1 above the top
  CHECK_NEAR(above / top, 1.0, 0.05);
  const double floor = a.render(3.0, -60.0, 0.3);  // below the floor: 0 (after the fall from -6 dBFS)
  CHECK(floor < top * 0.01);
}

TEST(mic_level, rises_fast_and_falls_slowly) {
  Run a;
  a.render(0.3, -200.0, 0.1);
  const double rise = a.render(0.03, -30.0, 0.01);  // 20 .. 30 ms after the input came
  const double top = a.render(1.0, -30.0, 0.3);
  CHECK(rise > top * 0.3);
  CHECK(rise < top * 0.9);
  // The input stops (the microphone closed): no jump to 0, down over ~1 s.
  const double after = a.render(0.1, -200.0, 0.02);  // 80 .. 100 ms after
  CHECK(after > top * 0.4);
  const double later = a.render(2.0, -200.0, 0.1);
  CHECK(later < top * 0.01);
}

TEST(mic_level, set_external_does_not_override_the_measure) {
  Run a;
  a.e.setExternal(ExternalSource::MicLevel, 1.0f);
  CHECK(a.render(0.5, -200.0, 0.2) < 1e-6);
}

TEST(mic_level, header_shows_mic_while_open) {
  static ui::Fonts f;
  REQUIRE(f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts"));
  for (int tab = 0; tab < 2; ++tab) {
    ui::Canvas off, on;
    ui::HeaderStatus st;
    const ui::Tab t = tab == 0 ? ui::Tab::Play : ui::Tab::A;
    ui::drawHeader(off, f, t, st);
    st.mic = 1;
    ui::drawHeader(on, f, t, st);
    int green = 0, diff = 0;
    for (int y = 0; y < 16; ++y)
      for (int x = 0; x < ui::kScreenW; ++x) {
        const ui::Color px = on.at(x, y);
        if (px == off.at(x, y)) continue;
        ++diff;
        const int r = static_cast<int>(px >> 16 & 0xFF), g = static_cast<int>(px >> 8 & 0xFF), b = static_cast<int>(px & 0xFF);
        if (g > r + 40 && g > b + 40) ++green;  // drawn in chB (anti-aliased)
      }
    CHECK(diff > 0);
    CHECK(green > 0);
  }
}
