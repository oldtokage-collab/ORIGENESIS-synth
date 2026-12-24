#include <thread>

#include "core/patch.h"
#include "core/spsc_queue.h"
#include "mod/mod_matrix.h"
#include "test.h"

using namespace og;

TEST(queue, order_and_capacity) {
  SpscQueue<int, 4> q;
  CHECK(q.empty());
  for (int i = 0; i < 4; ++i) CHECK(q.push(i));
  CHECK(!q.push(99));
  int v = -1;
  for (int i = 0; i < 4; ++i) {
    CHECK(q.pop(v));
    CHECK_EQ(v, i);
  }
  CHECK(!q.pop(v));
  CHECK(q.peek() == nullptr);
}

TEST(queue, threaded_stress) {
  static SpscQueue<uint32_t, 256> q;
  constexpr uint32_t kN = 500000;
  std::thread producer([] {
    for (uint32_t i = 0; i < kN;) {
      if (q.push(i)) ++i;
    }
  });
  uint32_t expect = 0;
  bool ordered = true;
  while (expect < kN) {
    uint32_t v;
    if (q.pop(v)) {
      if (v != expect) ordered = false;
      ++expect;
    }
  }
  producer.join();
  CHECK(ordered);
  CHECK(q.empty());
}

TEST(matrix, enum_tables_and_names) {
  for (int i = 0; i < kModSourceCount; ++i) {
    const auto s = static_cast<ModSource>(i);
    ModSource back;
    CHECK(modSourceFromName(modSourceInfo(s).name, back));
    CHECK(back == s);
  }
  for (int i = 0; i < kModDestCount; ++i) {
    const auto d = static_cast<ModDest>(i);
    ModDest back;
    CHECK(modDestFromName(modDestInfo(d).name, back));
    CHECK(back == d);
    CHECK(modDestInfo(d).channel >= -1 && modDestInfo(d).channel < config::kNumChannels);
  }
  CHECK(!isValidModSource(kModSourceCount));
  CHECK(!isValidModSource(-1));
  CHECK(!isValidModDest(kModDestCount));
  CHECK_EQ(modSourceEnvIndex(ModSource::Env1), 0);
  CHECK_EQ(modSourceEnvIndex(ModSource::Env16), 15);
  CHECK_EQ(modSourceEnvIndex(ModSource::Lfo1), -1);
  CHECK_EQ(modSourceLfoIndex(ModSource::Lfo4), 3);
  CHECK_EQ(modSourceExternalIndex(ModSource::MicLevel), static_cast<int>(ExternalSource::MicLevel));
  CHECK_EQ(modSourceExternalIndex(ModSource::Velocity), -1);
  // Stored numbers must never change (append-only enums).
  CHECK_EQ(static_cast<int>(ModSource::Velocity), 21);
  CHECK_EQ(static_cast<int>(ModSource::RandomPerNote), 34);
  CHECK_EQ(static_cast<int>(ModDest::Pan), 15);
  CHECK_EQ(static_cast<int>(SynthMode::ImageSynth), 7);
  CHECK_EQ(static_cast<int>(ProcType::ImageFilter), 6);
}

TEST(matrix, plan_and_evaluate) {
  std::array<ModSlot, config::kNumModSlots> slots{};
  slots[0] = {ModSource::Env3, ModDest::ChAPitch, 0.5f, ModSource::None};
  slots[1] = {ModSource::ModWheel, ModDest::Level, 0.0f, ModSource::None};  // amount 0: skipped
  slots[2] = {ModSource::Velocity, ModDest::ChAPitch, 0.25f, ModSource::Env5};
  slots[3] = {ModSource::MidiCC, ModDest::Pan, -1.0f, ModSource::None, 74};
  slots[5] = {ModSource::Lfo2, ModDest::None, 1.0f, ModSource::None};       // no dest: skipped
  ModMatrixPlan plan;
  plan.build(slots);
  CHECK_EQ(plan.numActive, 3);
  CHECK_EQ(plan.usedEnvMask, (1u << 2) | (1u << 4));
  CHECK_EQ(plan.usedLfoMask, 0u);

  std::array<float, 128> cc{};
  cc[74] = 0.25f;
  ModSourceValues src;
  src.cc = cc.data();
  src.v[static_cast<size_t>(ModSource::Env3)] = 1.0f;
  src.v[static_cast<size_t>(ModSource::Env5)] = 0.5f;
  src.v[static_cast<size_t>(ModSource::Velocity)] = 0.8f;
  ModDestValues out;
  evaluateModMatrix(slots, plan, src, out);
  CHECK_NEAR(out[ModDest::ChAPitch], 0.5 + 0.8 * 0.25 * 0.5, 1e-6);
  CHECK_NEAR(out[ModDest::Pan], -0.25, 1e-6);
  CHECK_NEAR(out[ModDest::Level], 0.0, 0);
}
