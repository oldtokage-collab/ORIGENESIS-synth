#include <cmath>

#include "mod/envelope.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;

EnvelopeRunner::Context ctx(float vel = 1.0f, const MasterAdsr* adsr = nullptr, double tempo = 120.0) {
  EnvelopeRunner::Context c;
  c.sampleRate = kSr;
  c.velocity = vel;
  c.adsr = adsr;
  c.tempo = tempo;
  return c;
}

int ms(double v) { return static_cast<int>(v * kSr / 1000.0); }

}  // namespace

TEST(envelope, adsr_timing) {
  const EnvelopeDef e = envAdsr(10.0f, 100.0f, 0.5f, 200.0f);
  EnvelopeRunner r;
  const auto c = ctx();
  r.start(e, c, false);
  CHECK_NEAR(r.value(), 0.0, 1e-9);
  r.advance(e, c, ms(5));
  CHECK(r.value() > 0.3f && r.value() < 1.0f);
  r.advance(e, c, ms(5));
  CHECK_NEAR(r.value(), 1.0, 1e-4);
  r.advance(e, c, ms(100));
  CHECK_NEAR(r.value(), 0.5, 1e-4);
  CHECK(r.sustaining());
  r.advance(e, c, ms(5000));
  CHECK_NEAR(r.value(), 0.5, 1e-6);
  CHECK(!r.done());
  r.release(e, c);
  r.advance(e, c, ms(100));
  CHECK(r.value() < 0.5f && r.value() > 0.0f);
  r.advance(e, c, ms(100) + 1);
  CHECK(r.done());
  CHECK_NEAR(r.value(), 0.0, 1e-6);
}

TEST(envelope, release_during_attack_is_continuous) {
  const EnvelopeDef e = envAdsr(100.0f, 100.0f, 0.5f, 100.0f);
  EnvelopeRunner r;
  const auto c = ctx();
  r.start(e, c, false);
  r.advance(e, c, ms(30));
  const float before = r.value();
  r.release(e, c);
  // The release starts from the current value: no jump.
  const float after = r.advance(e, c, 1);
  CHECK(std::fabs(after - before) < 0.01f);
  CHECK(r.segment() == 3);
}

TEST(envelope, step_and_slope_curves) {
  CHECK_NEAR(envCurve(0.0f, 0.7f), 0.0, 1e-6);
  CHECK_NEAR(envCurve(1.0f, 0.7f), 1.0, 1e-6);
  CHECK(envCurve(0.5f, 0.5f) > 0.5f);
  CHECK(envCurve(0.5f, -0.5f) < 0.5f);
  CHECK_NEAR(envCurve(0.25f, 0.0f), 0.25, 1e-6);

  EnvelopeDef e;
  e.numPoints = 3;
  e.points[0] = EnvPoint{0.0f, 0.0f};
  e.points[1] = EnvPoint{10.0f, 0.8f, CurveType::Step};
  e.points[2] = EnvPoint{10.0f, 0.2f, CurveType::Step};
  EnvelopeRunner r;
  const auto c = ctx();
  r.start(e, c, false);
  CHECK_NEAR(r.value(), 0.8, 1e-6);  // jumps at the segment start
  r.advance(e, c, ms(5));
  CHECK_NEAR(r.value(), 0.8, 1e-6);
  r.advance(e, c, ms(6));
  CHECK_NEAR(r.value(), 0.2, 1e-6);
}

TEST(envelope, loop_while_held) {
  // Gate pattern: x.x. (4 steps of 1/4 beat at 120 BPM = 125 ms each).
  const EnvelopeDef e = envGatePattern(0x5u, 4, 0.25f);
  EnvelopeRunner r;
  const auto c = ctx();
  r.start(e, c, false);
  int onCount = 0, offCount = 0;
  for (int step = 0; step < 4 * 6; ++step) {  // six cycles
    r.advance(e, c, ms(62.5));                // middle of the step
    if (r.value() > 0.99f) ++onCount;
    if (r.value() < 0.01f) ++offCount;
    r.advance(e, c, ms(62.5));
    CHECK(!r.done());
  }
  CHECK_EQ(onCount, 12);
  CHECK_EQ(offCount, 12);
  r.release(e, c);
  r.advance(e, c, ms(100));
  CHECK(r.done());
}

TEST(envelope, loop_always_survives_release) {
  const EnvelopeDef e = envRandomSteps(4, 0.25f, 7, false);
  EnvelopeRunner r;
  const auto c = ctx();
  r.start(e, c, false);
  r.release(e, c);
  r.advance(e, c, ms(10000));
  CHECK(!r.done());
}

TEST(envelope, velocity_scaling) {
  EnvelopeDef e = envAdsr(100.0f, 100.0f, 1.0f, 100.0f);
  e.points[1].velLevel = 1.0f;  // soft notes are lower
  e.points[1].velTime = 1.0f;   // hard notes are shorter
  MasterAdsr a;
  CHECK_NEAR(envPointLevel(e, 1, 0.5f, a), 0.5, 1e-6);
  CHECK_NEAR(envPointLevel(e, 1, 1.0f, a), 1.0, 1e-6);
  CHECK_NEAR(envPointTimeMs(e, 1, 1.0f, 120.0, a), 25.0, 1e-3);
  CHECK_NEAR(envPointTimeMs(e, 1, 0.0f, 120.0, a), 400.0, 1e-2);
  CHECK_NEAR(envPointTimeMs(e, 1, 0.5f, 120.0, a), 100.0, 1e-3);
}

TEST(envelope, master_adsr_groups) {
  const EnvelopeDef e = envAdsr(10.0f, 100.0f, 0.6f, 200.0f);
  MasterAdsr a;
  a.attack = 2.0f;
  a.decay = 0.5f;
  a.sustain = 0.5f;
  a.release = 3.0f;
  CHECK_NEAR(envPointTimeMs(e, 1, 1.0f, 120.0, a), 20.0, 1e-4);
  CHECK_NEAR(envPointTimeMs(e, 2, 1.0f, 120.0, a), 50.0, 1e-4);
  CHECK_NEAR(envPointLevel(e, 2, 1.0f, a), 0.3, 1e-6);
  CHECK_NEAR(envPointTimeMs(e, 3, 1.0f, 120.0, a), 600.0, 1e-3);

  EnvelopeRunner r;
  const auto c = ctx(1.0f, &a);
  r.start(e, c, false);
  r.advance(e, c, ms(20) + ms(50) + 2);
  CHECK(r.sustaining());
  CHECK_NEAR(r.value(), 0.3, 1e-5);
}

TEST(envelope, tempo_sync) {
  EnvelopeDef e;
  e.unit = TimeUnit::Beats;
  e.numPoints = 2;
  e.points[1] = EnvPoint{1.0f, 1.0f};
  MasterAdsr a;
  CHECK_NEAR(envPointTimeMs(e, 1, 1.0f, 120.0, a), 500.0, 1e-3);
  CHECK_NEAR(envPointTimeMs(e, 1, 1.0f, 60.0, a), 1000.0, 1e-3);
  EnvelopeRunner r;
  const auto c = ctx(1.0f, nullptr, 120.0);
  r.start(e, c, false);
  r.advance(e, c, ms(499));
  CHECK(!r.done());
  r.advance(e, c, ms(2));
  CHECK(r.done());
}

TEST(envelope, sixty_four_points) {
  EnvelopeDef e;
  e.numPoints = 64;
  for (int i = 1; i < 64; ++i) e.points[i] = EnvPoint{1.0f, (i % 2) ? 1.0f : 0.0f};
  CHECK(!sanitize(e));
  EnvelopeRunner r;
  const auto c = ctx();
  r.start(e, c, false);
  r.advance(e, c, ms(62));
  CHECK(!r.done());
  r.advance(e, c, ms(2));
  CHECK(r.done());

  EnvelopeDef bad = e;
  bad.numPoints = 100;
  bad.sustainPoint = 90;
  bad.loopMode = LoopMode::Always;
  bad.loopStart = 5;
  bad.loopEnd = 3;
  CHECK(sanitize(bad));
  CHECK_EQ(bad.numPoints, 64);
  CHECK_EQ(bad.sustainPoint, -1);
  CHECK(bad.loopMode == LoopMode::Off);
}

TEST(envelope, zero_length_loop_does_not_hang) {
  EnvelopeDef e;
  e.numPoints = 3;
  e.points[1] = EnvPoint{0.0f, 1.0f};
  e.points[2] = EnvPoint{0.0f, 0.0f};
  e.loopMode = LoopMode::Always;
  e.loopStart = 0;
  e.loopEnd = 2;
  EnvelopeRunner r;
  const auto c = ctx();
  r.start(e, c, false);
  r.advance(e, c, 1000);
  CHECK(std::isfinite(r.value()));
}

TEST(envelope, sanitize_clamps_values) {
  EnvelopeDef e;
  e.numPoints = 2;
  e.points[1] = EnvPoint{-5.0f, 3.0f, CurveType::Slope, 9.0f};
  e.points[1].velLevel = NAN;
  CHECK(sanitize(e));
  CHECK_NEAR(e.points[1].time, 0.0, 0);
  CHECK_NEAR(e.points[1].level, 1.0, 0);
  CHECK_NEAR(e.points[1].slope, 1.0, 0);
  CHECK_NEAR(e.points[1].velLevel, 0.0, 0);
  e.bipolar = true;
  e.points[1].level = -2.0f;
  sanitize(e);
  CHECK_NEAR(e.points[1].level, -1.0, 0);
}

TEST(envelope, retrigger_from_current_value) {
  const EnvelopeDef e = envAdsr(50.0f, 100.0f, 0.5f, 100.0f);
  EnvelopeRunner r;
  const auto c = ctx();
  r.start(e, c, false);
  r.advance(e, c, ms(200));
  CHECK_NEAR(r.value(), 0.5, 1e-4);
  r.start(e, c, true);  // retrigger keeps the value, then attacks
  CHECK_NEAR(r.value(), 0.5, 1e-4);
  const float v = r.advance(e, c, ms(25));
  CHECK(v > 0.5f && v < 1.0f);
}
