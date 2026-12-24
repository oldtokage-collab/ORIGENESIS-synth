// v0.99.7 Image Filter CURVE (devdocs/v0.99.7/CURVE_PLAN.md):
// - the curve function (monotone cubic, straight with two points, ends
//   continue outside), sanitizing, SHIFT / DEPTH
// - sound: a flat curve equals a white picture; a +12 dB peak raises its
//   band by about 12 dB and leaves the others
// - saving: patch JSON round trip, old patches, card round trip, a card this
//   version cannot reproduce is refused as a newer version's
// - modulation: a Mono LFO moves SHIFT, a Poly one does not; a free envelope
//   reaches DEPTH through the channel envelope (legato start, release at the
//   last key); block-size invariant, no allocation
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "alloc_guard.h"
#include "core/engine.h"
#include "core/resources.h"
#include "offline_render.h"
#include "patch_card.h"
#include "patch_json.h"
#include "proc/curve_shape.h"
#include "score.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;
constexpr float kSine = 3.0f;  // VA main_wave

class WhiteLoader : public ResourceLoader {
 public:
  bool loadImage(const std::string&, ImageData& out, std::string&) override {
    out.width = 8;
    out.height = 64;
    out.channels = 1;
    out.pixels.assign(8 * 64, 1.0f);
    return true;
  }
};

RenderResult renderWith(const Patch& p, const char* score, ResourceLoader* loader = nullptr, int block = 128) {
  Score s;
  std::string err;
  if (!parseScore(score, s, err)) std::printf("score error: %s\n", err.c_str());
  RenderOptions o;
  o.blockSize = block;
  o.loader = loader;
  RenderResult r;
  if (!renderOffline(p, s, o, r, err)) std::printf("render error: %s\n", err.c_str());
  return r;
}

float rms(const std::vector<float>& x, double a, double b) {
  double s = 0.0;
  size_t n = 0;
  for (size_t i = static_cast<size_t>(a * kSr); i < std::min(x.size(), static_cast<size_t>(b * kSr)); ++i) {
    s += static_cast<double>(x[i]) * x[i];
    ++n;
  }
  return n ? static_cast<float>(std::sqrt(s / n)) : 0.0f;
}

// A sine on channel A, a quick amp envelope, the Image Filter in slot 1.
Patch sinePatch() {
  Patch p = makeInitPatch();
  p.channels[0].setParam("main_wave", kSine);
  p.channels[0].amp.velSens = 0.0f;
  p.channels[0].amp.env = envAdsr(2.0f, 10.0f, 1.0f, 20.0f);
  p.channels[0].level = 0.05f;  // quiet: +12 dB stays under the output limiter
  p.channels[0].slots[0].setType(ProcType::ImageFilter);
  p.channels[0].setSlotParam(0, "source", 1.0f);  // CURVE
  return p;
}

SlotCurve makeCurve(std::initializer_list<std::pair<float, float>> pts) {
  SlotCurve c;
  c.numPoints = 0;
  for (const auto& q : pts) {
    c.points[static_cast<size_t>(c.numPoints)].x = q.first;
    c.points[static_cast<size_t>(c.numPoints)].db = q.second;
    ++c.numPoints;
  }
  return c;
}

// A peak of +12 dB at hz, `w` wide on each side (x units), 0 dB elsewhere.
SlotCurve peakAt(double hz, float w, float floorDb = 0.0f) {
  const float x = static_cast<float>(curveHzToX(hz));
  return makeCurve({{0.0f, floorDb}, {x - w, floorDb}, {x, 12.0f}, {x + w, floorDb}, {1.0f, floorDb}});
}

double hzOf(int note) { return 440.0 * std::pow(2.0, (note - 69) / 12.0); }

}  // namespace

// --- the curve function ------------------------------------------------------------

TEST(curve, function_shape) {
  const SlotCurve c = makeCurve({{0.0f, -6.0f}, {0.2f, 0.0f}, {0.4f, 12.0f}, {0.5f, -24.0f}, {0.8f, -3.0f}, {1.0f, 3.0f}});
  // On the points: their values.
  for (int i = 0; i < c.numPoints; ++i)
    CHECK_NEAR(curveDb(c, c.points[static_cast<size_t>(i)].x), c.points[static_cast<size_t>(i)].db, 1e-4);
  // Between two points: within their two values (monotone, no overshoot).
  bool within = true;
  for (int k = 0; k + 1 < c.numPoints; ++k) {
    const EqPoint& a = c.points[static_cast<size_t>(k)];
    const EqPoint& b = c.points[static_cast<size_t>(k + 1)];
    const float lo = std::min(a.db, b.db), hi = std::max(a.db, b.db);
    float prev = a.db;
    for (int s = 1; s < 100; ++s) {
      const float x = a.x + (b.x - a.x) * static_cast<float>(s) / 100.0f;
      const float v = curveDb(c, x);
      within = within && v >= lo - 1e-4f && v <= hi + 1e-4f;
      within = within && (b.db >= a.db ? v >= prev - 1e-4f : v <= prev + 1e-4f);  // monotone in the segment
      prev = v;
    }
  }
  CHECK(within);
  // Smooth: no corner at an inner point that is neither a peak nor a dip.
  const SlotCurve rise = makeCurve({{0.0f, -12.0f}, {0.5f, 0.0f}, {1.0f, 6.0f}});
  const float dl = (curveDb(rise, 0.5) - curveDb(rise, 0.499)) / 0.001f;
  const float dr = (curveDb(rise, 0.501) - curveDb(rise, 0.5)) / 0.001f;
  CHECK(std::fabs(dl - dr) < 0.05f * std::max(std::fabs(dl), 1.0f));
  // Two points: a straight line.
  const SlotCurve line = makeCurve({{0.0f, -24.0f}, {1.0f, 12.0f}});
  for (double x : {0.1, 0.25, 0.5, 0.9}) CHECK_NEAR(curveDb(line, x), -24.0 + 36.0 * x, 1e-3);
  // Outside: the end values continue.
  CHECK_NEAR(curveDb(c, -0.5), -6.0, 1e-6);
  CHECK_NEAR(curveDb(c, 1.7), 3.0, 1e-6);
  // The default is flat.
  const SlotCurve flat;
  CHECK(curveIsDefault(flat));
  CHECK_NEAR(curveDb(flat, 0.3), 0.0, 1e-9);
}

TEST(curve, sanitize) {
  SlotCurve c = makeCurve({{0.3f, 40.0f}, {0.6f, 1.04f}, {0.59f, -99.0f}, {0.2f, 0.0f}});
  CHECK(sanitizeCurve(c));
  CHECK_EQ(c.numPoints, 4);
  CHECK_NEAR(c.points[0].x, 0.0, 0);
  CHECK_NEAR(c.points[3].x, 1.0, 0);
  CHECK_NEAR(c.points[0].db, 12.0, 0);
  CHECK_NEAR(c.points[1].db, 1.0, 1e-6);  // 0.1 dB steps
  CHECK_NEAR(c.points[2].db, -24.0, 0);
  bool ordered = true;
  for (int i = 1; i < c.numPoints; ++i)
    ordered = ordered && c.points[static_cast<size_t>(i)].x - c.points[static_cast<size_t>(i - 1)].x >= kCurveMinGap - 1e-7f;
  CHECK(ordered);
  CHECK(!sanitizeCurve(c));  // already valid: unchanged
  SlotCurve bad;
  bad.numPoints = 17;
  CHECK(sanitizeCurve(bad));
  CHECK(curveIsDefault(bad));
}

TEST(curve, shift_and_depth) {
  const SlotCurve c = peakAt(1000.0, 0.1f, -6.0f);
  // DEPTH 0: flat; DEPTH 2: twice, clamped to the range.
  for (double hz : {50.0, 1000.0, 8000.0}) CHECK_NEAR(curveBandDb(c, hz, 0.0f, 0.0f), 0.0, 1e-6);
  CHECK_NEAR(curveBandDb(c, 1000.0, 0.0f, 2.0f), 12.0, 1e-4);  // 24 -> clamped to +12
  CHECK_NEAR(curveBandDb(c, 50.0, 0.0f, 2.0f), -12.0, 1e-4);
  CHECK_NEAR(curveBandDb(c, 50.0, 0.0f, 0.5f), -3.0, 1e-4);
  // SHIFT +0.25 = one octave up: the peak is now at 2 kHz.
  CHECK_NEAR(curveBandDb(c, 2000.0, 0.25f, 1.0f), 12.0, 1e-3);
  CHECK_NEAR(curveBandDb(c, 500.0, -0.25f, 1.0f), 12.0, 1e-3);
  CHECK(curveBandDb(c, 1000.0, 0.25f, 1.0f) < 0.0f);
  // SHIFT +-1 = +-4 octaves.
  CHECK_NEAR(curveShiftX(1.0) * std::log2(kCurveHighHz / kCurveLowHz), 4.0, 1e-9);
}

// --- sound -------------------------------------------------------------------------------

TEST(curve, flat_curve_equals_white_picture) {
  WhiteLoader loader;
  Patch img = makeInitPatch();
  img.channels[0].slots[0].setType(ProcType::ImageFilter);
  img.images[0].set("white.png");
  Patch cur = img;
  cur.channels[0].setSlotParam(0, "source", 1.0f);
  const char* sc = "0 note C3,E4 100 0.6\n";
  const RenderResult a = renderWith(img, sc, &loader);
  const RenderResult b = renderWith(cur, sc, &loader);
  REQUIRE(a.left.size() == b.left.size());
  float diff = 0.0f, peak = 0.0f;
  for (size_t i = 0; i < a.left.size(); ++i) {
    diff = std::max(diff, std::fabs(a.left[i] - b.left[i]) + std::fabs(a.right[i] - b.right[i]));
    peak = std::max(peak, std::fabs(a.left[i]));
  }
  CHECK(peak > 0.05f);
  CHECK(diff < 1e-5f);
}

TEST(curve, peak_raises_its_band) {
  const int hi = 84, lo = 43;  // C6 (1047 Hz), G2 (98 Hz)
  Patch flat = sinePatch();
  Patch peak = flat;
  peak.channels[0].slots[0].curve = peakAt(hzOf(hi), 0.1f);
  char sc[64];
  std::snprintf(sc, sizeof sc, "0 note %d 100 0.8\n", hi);
  float ratio = rms(renderWith(peak, sc).left, 0.3, 0.7) / rms(renderWith(flat, sc).left, 0.3, 0.7);
  const float db = 20.0f * std::log10(ratio);
  CHECK(db > 9.0f && db < 13.0f);
  std::snprintf(sc, sizeof sc, "0 note %d 100 0.8\n", lo);
  ratio = rms(renderWith(peak, sc).left, 0.3, 0.7) / rms(renderWith(flat, sc).left, 0.3, 0.7);
  CHECK(std::fabs(20.0f * std::log10(ratio)) < 1.0f);
  // DEPTH 0: the peak is gone.
  peak.channels[0].setSlotParam(0, "depth", 0.0f);
  std::snprintf(sc, sizeof sc, "0 note %d 100 0.8\n", hi);
  ratio = rms(renderWith(peak, sc).left, 0.3, 0.7) / rms(renderWith(flat, sc).left, 0.3, 0.7);
  CHECK(std::fabs(20.0f * std::log10(ratio)) < 0.3f);
  // A +12 dB curve stays below 0 dBFS after the limiter.
  Patch loud = sinePatch();
  loud.channels[0].level = 0.8f;
  loud.channels[0].slots[0].curve = makeCurve({{0.0f, 12.0f}, {1.0f, 12.0f}});
  const RenderResult r = renderWith(loud, "0 note C3,G3,C4,E4 127 0.8\n");
  float pk = 0.0f;
  for (size_t i = 0; i < r.left.size(); ++i) pk = std::max({pk, std::fabs(r.left[i]), std::fabs(r.right[i])});
  CHECK(pk <= 1.0f);
}

// --- saving -------------------------------------------------------------------------------

TEST(curve, patch_json_round_trip) {
  Patch p = sinePatch();
  p.channels[0].setSlotParam(0, "depth", 1.5f);
  p.channels[0].setSlotParam(0, "position", -0.3f);
  p.channels[0].slots[0].curve = makeCurve({{0.0f, -3.0f}, {0.42f, 6.5f}, {0.7f, -24.0f}, {1.0f, 0.0f}});
  const std::string a = patchToJson(p);
  CHECK(a.find("\"curve\"") != std::string::npos);
  Patch q;
  PatchIoResult r = patchFromJson(a, q);
  REQUIRE(r.ok);
  CHECK(r.warnings.empty());
  CHECK(q.channels[0].slots[0].curve == p.channels[0].slots[0].curve);
  CHECK(patchToJson(q) == a);
  // The flat line is not written; a patch without "curve" reads flat.
  Patch f = sinePatch();
  const std::string fj = patchToJson(f);
  CHECK(fj.find("\"curve\"") == std::string::npos);
  REQUIRE(patchFromJson(fj, q).ok);
  CHECK(curveIsDefault(q.channels[0].slots[0].curve));
  // Old Image Filter patches: SOURCE image, DEPTH 1.
  nlohmann::json old = nlohmann::json::parse(fj);
  old["channels"][0]["slots"][0]["params"].erase("source");
  old["channels"][0]["slots"][0]["params"].erase("depth");
  REQUIRE(patchFromJson(old.dump(), q).ok);
  CHECK_NEAR(q.channels[0].slots[0].params[static_cast<size_t>(kImgFltSourceParam)], 0.0, 0);
  CHECK_NEAR(q.channels[0].slots[0].params[static_cast<size_t>(kImgFltDepthParam)], 1.0, 0);
  // A bad curve: warned, made valid.
  nlohmann::json bad = nlohmann::json::parse(a);
  bad["channels"][0]["slots"][0]["curve"] = {{0.5, 30.0}, {0.2, 1.0}, {0.9, -5.0}};
  r = patchFromJson(bad.dump(), q);
  REQUIRE(r.ok);
  CHECK(!r.warnings.empty());
  CHECK_NEAR(q.channels[0].slots[0].curve.points[0].x, 0.0, 0);
  CHECK_NEAR(q.channels[0].slots[0].curve.points[0].db, 12.0, 0);
  bad["channels"][0]["slots"][0]["curve"] = "x";
  r = patchFromJson(bad.dump(), q);
  CHECK(r.ok && !r.warnings.empty() && curveIsDefault(q.channels[0].slots[0].curve));
  // setType gives a fresh flat line.
  q.channels[0].slots[0].curve = p.channels[0].slots[0].curve;
  q.channels[0].slots[0].setType(ProcType::ImageFilter);
  CHECK(curveIsDefault(q.channels[0].slots[0].curve));
}

TEST(curve, card_round_trip) {
  Patch p = sinePatch();
  p.channels[0].setSlotParam(0, "depth", 0.5f);
  p.channels[0].slots[0].curve = makeCurve({{0.0f, 0.0f}, {0.3f, -12.5f}, {0.55f, 9.0f}, {1.0f, -1.0f}});
  p.setName("Curve");
  const std::string compact = patchToCompactJson(p);
  CHECK(compact.find("curve") != std::string::npos);
  Patch q;
  const PatchIoResult r = patchFromCompactJson(compact, kCardFormat, q);
  REQUIRE(r.ok);
  CHECK(patchToJson(q) == patchToJson(p));
  // Through the PNG chunk and the QR code.
  ImageData spec;
  spec.width = 8;
  spec.height = 64;
  spec.channels = 3;
  spec.pixels.assign(8 * 64 * 3, 0.3f);
  PatchCard card;
  REQUIRE(makePatchCard(p, spec, CardOptions{}, card));
  CardReadResult cr = readPatchCardBytes(encodePatchCardPng(card, true));
  REQUIRE(cr.ok);
  CHECK(patchToJson(cr.patch) == patchToJson(p));
  cr = readPatchCardBytes(encodePatchCardPng(card, false));
  REQUIRE(cr.ok);
  CHECK(cr.source == CardSource::Qr);
  CHECK(patchToJson(cr.patch) == patchToJson(p));
  // A card with a curve this version cannot reproduce (a later version's
  // longer line, or a key of the slot it does not know) is refused as a
  // newer version's card.
  nlohmann::json cj = nlohmann::json::parse(card.chunkText);
  nlohmann::json pts = nlohmann::json::array();
  for (int i = 0; i < 20; ++i) pts.push_back({i / 19.0, 1.0});
  cj["patch"]["channels"][0]["slots"][0]["curve"] = pts;
  PatchCard newer = card;
  newer.chunkText = cj.dump();
  cr = readPatchCardBytes(encodePatchCardPng(newer, true));
  CHECK(!cr.ok && cr.newer && cr.error.find("slots[0].curve") != std::string::npos);
  cj = nlohmann::json::parse(card.chunkText);
  cj["patch"]["channels"][0]["slots"][0]["curve2"] = 1;
  newer.chunkText = cj.dump();
  cr = readPatchCardBytes(encodePatchCardPng(newer, true));
  CHECK(!cr.ok && cr.newer && cr.error.find("curve2") != std::string::npos);
}

// --- modulation ---------------------------------------------------------------------------

TEST(curve, mono_lfo_moves_shift) {
  const int note = 84;
  Patch p = sinePatch();
  p.channels[0].slots[0].curve = peakAt(hzOf(note), 0.08f, -24.0f);
  LfoPatch& l = p.lfos[0];
  l.wave = LfoWave::Sine;
  l.rateHz = 0.5f;
  l.poly = false;
  l.keyRestart = true;
  l.phase = 0.0f;
  p.matrix[0].source = ModSource::Lfo1;
  p.matrix[0].dest = ModDest::ASlot1P3;  // SHIFT
  p.matrix[0].amount = 0.25f;            // +-1 octave
  char sc[64];
  std::snprintf(sc, sizeof sc, "0 note %d 100 2.2\n", note);
  const RenderResult r = renderWith(p, sc);
  // Shift 0 at 0 s and 1 s (the peak on the note), +-1 octave at 0.5 s and 1.5 s.
  const float on0 = rms(r.left, 0.02, 0.1), off1 = rms(r.left, 0.45, 0.55);
  const float on2 = rms(r.left, 0.95, 1.05), off3 = rms(r.left, 1.45, 1.55);
  CHECK(on0 > 4.0f * off1);
  CHECK(on2 > 4.0f * off1);
  CHECK(on2 > 4.0f * off3);
  // A Poly LFO does not reach the channel-level slot.
  p.lfos[0].poly = true;
  const RenderResult q = renderWith(p, sc);
  const float a = rms(q.left, 0.95, 1.05), b = rms(q.left, 0.45, 0.55);
  CHECK(a < 1.2f * b && b < 1.2f * a);
}

TEST(curve, env_reaches_depth_once_per_channel) {
  // DEPTH 0 plus ENV 1 x 1: the whole curve (+12 dB) follows the envelope.
  Patch p = sinePatch();
  p.channels[0].slots[0].curve = makeCurve({{0.0f, 12.0f}, {1.0f, 12.0f}});
  p.channels[0].setSlotParam(0, "depth", 0.0f);
  p.envelopes[0] = envAdsr(300.0f, 10.0f, 1.0f, 100.0f);
  p.matrix[0].source = ModSource::Env1;
  p.matrix[0].dest = ModDest::ASlot1P4;  // DEPTH
  p.matrix[0].amount = 1.0f;
  Patch dry = p;
  dry.matrix[0].amount = 0.0f;  // the same bank at 0 dB: only the envelope differs
  // C4 held 0..1.0 s; E4 joins at 0.6 s (legato: no restart); both released
  // by 1.2 s; G4 at 1.6 s starts the envelope again.
  const char* sc = "0 note C4 100 1.0\n0.6 note E4 100 0.6\n1.6 note G4 100 0.6\n";
  const RenderResult w = renderWith(p, sc);
  const RenderResult d = renderWith(dry, sc);
  auto gainDb = [&](double a, double b) { return 20.0f * std::log10(rms(w.left, a, b) / rms(d.left, a, b)); };
  CHECK(gainDb(0.01, 0.03) < 3.0f);   // the attack has just begun
  CHECK(gainDb(0.45, 0.55) > 10.5f);  // sustain 1: +12 dB
  CHECK(gainDb(0.62, 0.7) > 10.5f);   // the legato note did not restart it
  CHECK(gainDb(1.61, 1.63) < 3.0f);   // after the release: a new start
  CHECK(gainDb(2.0, 2.1) > 10.5f);
  // The release begins at the last key: 1.2 s (E4), not 1.0 s (C4).
  CHECK(gainDb(1.1, 1.15) > 10.5f);
  // Block-size invariant.
  const RenderResult w37 = renderWith(p, sc, nullptr, 37);
  const size_t n = std::min(w.left.size(), w37.left.size());
  bool same = n > 48000;
  for (size_t i = 0; i < n && same; ++i) same = w.left[i] == w37.left[i];
  CHECK(same);
}

TEST(curve, no_allocation_while_playing) {
  Patch p = sinePatch();
  p.channels[0].slots[0].curve = peakAt(1000.0, 0.1f, -6.0f);
  p.envelopes[0] = envAdsr(50.0f, 100.0f, 0.5f, 100.0f);
  p.matrix[0].source = ModSource::Env1;
  p.matrix[0].dest = ModDest::ASlot1P4;
  p.matrix[0].amount = 1.0f;
  p.lfos[0].poly = false;
  p.matrix[1].source = ModSource::Lfo1;
  p.matrix[1].dest = ModDest::ASlot1P3;
  p.matrix[1].amount = 0.5f;
  auto e = std::make_unique<Engine>();
  e->prepare(kSr, 128);
  e->setPatch(p);
  std::vector<float> l(128), r(128);
  size_t allocs;
  {
    ogtest::AllocGuard guard;
    for (int k = 0; k < 300; ++k) {
      if (k % 7 == 0) e->postEvent(Event::noteOn(48 + (k / 7) % 24, 0.8f));
      if (k % 7 == 3) e->postEvent(Event::noteOff(48 + (k / 7) % 24));
      e->process(l.data(), r.data(), 128);
    }
    allocs = guard.count();
  }
  CHECK_EQ(allocs, 0u);
}
