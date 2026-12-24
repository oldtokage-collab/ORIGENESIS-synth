// v0.99.18: MODAL's PIANO material (a stiff string whose stretch follows the
// key) and the SUSTAIN modulation source (the sustain pedal or HOLD).
#include <cmath>
#include <string>
#include <vector>

#include "core/engine.h"
#include "core/patch.h"
#include "modes/modal.h"
#include "modes/mode.h"
#include "patch_card.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;
constexpr int kBlock = 128;

ChannelPatch modalChannel(int material, float structure) {
  ChannelPatch ch;
  ch.enabled = true;
  ch.setMode(SynthMode::Modal);
  const ParamLayout& lay = *modeOps(SynthMode::Modal).layout;
  ch.params[static_cast<size_t>(lay.find("material"))] = static_cast<float>(material);
  ch.params[static_cast<size_t>(lay.find("structure"))] = structure;
  ch.params[static_cast<size_t>(lay.find("modes"))] = 3.0f;  // 32
  return ch;
}

double cents(double r, int k) { return 1200.0 * std::log2(r / k); }

// The ratios modalPicture() gives for these parameters at `note`.
std::vector<float> ratios(int material, float structure, int note) {
  const ChannelPatch ch = modalChannel(material, structure);
  std::vector<float> r(kModalMaxModes), g(kModalMaxModes);
  const int n = modalPicture(ch.params.data(), static_cast<double>(note), kSr, r.data(), g.data());
  r.resize(static_cast<size_t>(n));
  return r;
}

double expectedCents(double b, int k) { return 1200.0 * std::log2(std::sqrt(1.0 + b * k * k) / std::sqrt(1.0 + b)); }

}  // namespace

TEST(modal_piano, a_stiff_string_by_the_key) {
  // C1 (24): B = 1e-4 x 2^(21/24); C4 (60): 1e-4 x 2^(15/7.5) = 4e-4.
  const double bC1 = 1e-4 * std::exp2(21.0 / 24.0), bC4 = 4e-4;
  const std::vector<float> c1 = ratios(7, 0.5f, 24), c4 = ratios(7, 0.5f, 60);
  REQUIRE(c1.size() == 32);
  CHECK(std::fabs(c1[0] - 1.0f) < 1e-6f);  // the first is the key's pitch
  for (int k : {2, 8, 16, 32}) CHECK(std::fabs(cents(c1[static_cast<size_t>(k - 1)], k) - expectedCents(bC1, k)) < 0.05);
  CHECK(cents(c1[1], 2) < 1.0);   // the low partials stay almost harmonic
  CHECK(cents(c1[15], 16) > 30.0);  // the high ones are stretched
  for (int k : {2, 8}) CHECK(std::fabs(cents(c4[static_cast<size_t>(k - 1)], k) - expectedCents(bC4, k)) < 0.05);
  // STRUCTURE 0: harmonic; 1: four times the curve.
  const std::vector<float> h = ratios(7, 0.0f, 24), x4 = ratios(7, 1.0f, 24);
  for (size_t k = 0; k < h.size(); ++k) CHECK(std::fabs(h[k] - static_cast<float>(k + 1)) < 1e-4f);
  CHECK(std::fabs(cents(x4[7], 8) - expectedCents(4.0 * bC1, 8)) < 0.05);
}

TEST(modal_piano, the_other_materials_are_unchanged) {
  const std::vector<float> s = ratios(0, 0.5f, 24);
  for (size_t k = 0; k < s.size(); ++k) CHECK(std::fabs(s[k] - static_cast<float>(k + 1)) < 1e-5f);
  // STRING's stretch is still the power law: k^(2^(2 x 0.5078125 - 1)).
  const std::vector<float> st = ratios(0, 0.5078125f, 24);
  const double pw = std::exp2(2.0 * 0.5078125 - 1.0);
  CHECK(std::fabs(st[7] - std::pow(8.0, pw)) < 1e-4);
  const std::vector<float> bell = ratios(3, 0.5f, 60);
  CHECK(std::fabs(bell[0] - 0.5f) < 1e-6f && std::fabs(bell[2] - 1.2f) < 1e-6f);
}

TEST(modal_piano, sounds) {
  Patch p;
  p.voice.voices = 2;
  p.channels[0] = modalChannel(7, 0.5f);
  Engine e;
  e.prepare(kSr, kBlock);
  REQUIRE(e.setPatch(p));
  e.postEvent(Event::noteOn(24, 0.9f));
  e.postEvent(Event::noteOn(96, 0.9f));
  std::vector<float> l(kBlock), r(kBlock);
  double s = 0.0;
  bool finite = true;
  for (int b = 0; b < 375; ++b) {  // 1 s
    e.process(l.data(), r.data(), kBlock);
    for (int i = 0; i < kBlock; ++i) {
      finite = finite && std::isfinite(l[static_cast<size_t>(i)]) && std::isfinite(r[static_cast<size_t>(i)]);
      s += static_cast<double>(l[static_cast<size_t>(i)]) * l[static_cast<size_t>(i)];
    }
  }
  CHECK(finite);
  CHECK(std::sqrt(s / (375.0 * kBlock)) > 1e-3);
}

TEST(modal_piano, card_round_trip_and_an_older_version_refuses) {
  Patch p;
  p.channels[0] = modalChannel(7, 0.5f);
  const std::string compact = patchToCompactJson(p);
  CHECK(compact.find("\"material\":7") != std::string::npos);  // enums travel as numbers
  Patch back;
  const PatchIoResult ok = patchFromCompactJson(compact, kCardFormat, back);
  CHECK(ok.ok);
  const ParamLayout& lay = *modeOps(SynthMode::Modal).layout;
  CHECK(back.channels[0].mode == SynthMode::Modal &&
        static_cast<int>(back.channels[0].params[static_cast<size_t>(lay.find("material"))]) == 7);
  // A material this version does not know (as 7 = PIANO is to v0.99.17, whose
  // og_card refuses this card): refused with the "newer version" message, not
  // read as another material.
  std::string newer = compact;
  newer.replace(newer.find("\"material\":7"), 12, "\"material\":8");
  Patch none;
  const PatchIoResult res = patchFromCompactJson(newer, kCardFormat, none);
  CHECK(!res.ok);
  CHECK(res.error.rfind("This card needs a newer version", 0) == 0);
}

TEST(sustain_source, pedal_and_hold) {
  Patch p;
  p.voice.voices = 1;
  ChannelPatch& ch = p.channels[0];
  ch.enabled = true;
  ch.setMode(SynthMode::VA);
  ch.level = 0.0f;
  ch.amp.velSens = 0.0f;
  p.matrix[0].source = ModSource::Sustain;
  p.matrix[0].dest = ModDest::ChALevel;
  p.matrix[0].amount = 1.0f;
  Engine e;
  e.prepare(kSr, kBlock);
  REQUIRE(e.setPatch(p));
  e.postEvent(Event::noteOn(57, 1.0f));
  std::vector<float> l(kBlock), r(kBlock);
  auto rms = [&](int blocks) {
    double s = 0.0;
    for (int b = 0; b < blocks; ++b) {
      e.process(l.data(), r.data(), kBlock);
      if (b >= blocks / 2)
        for (float x : l) s += static_cast<double>(x) * x;
    }
    return std::sqrt(s / ((blocks - blocks / 2) * kBlock));
  };
  CHECK(rms(40) < 1e-5);
  e.postEvent(Event::make(EventType::NoteHold, 1.0f));  // HOLD
  const double held = rms(40);
  CHECK(held > 1e-2);
  e.postEvent(Event::make(EventType::NoteHold, 0.0f));
  CHECK(rms(40) < 1e-5);
  e.postEvent(Event::make(EventType::ControlChange, 1.0f, 0, 64));  // the pedal
  CHECK(rms(40) > held * 0.9);
  e.postEvent(Event::make(EventType::ControlChange, 0.0f, 0, 64));
  CHECK(rms(40) < 1e-5);
  CHECK(std::string(modSourceInfo(ModSource::Sustain).name) == "sustain");
}
