// v0.99.5 tests (suite mempin): the engine pins what it hands to the audio
// thread and unpins it before the memory goes (engine/core/memory_pinner.h).
//
// A recording pinner checks every call against the material's lifetime: the
// test keeps a weak_ptr to each wave / picture it hands over, so an unpin that
// comes after the material is gone, a set left pinned after its material is
// gone, an unpin of a set that is not pinned (twice, or never pinned) and a
// set pinned twice are all errors.
#include "test.h"

#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/engine.h"
#include "core/memory_pinner.h"
#include "core/patch.h"
#include "core/prepared_patch.h"
#include "core/resources.h"
#include "core/wavetable.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;

struct RecordingPinner : MemoryPinner {
  struct Set {
    MemRanges ranges;
    PinClass cls;
  };
  std::map<const void*, Set> pinned;
  std::map<uintptr_t, std::weak_ptr<const void>> material;  // range start -> its owner's life
  std::vector<std::string> errors;
  std::vector<std::pair<char, const void*>> calls;  // 'p' / 'u', owner
  int pins = 0, unpins = 0;

  void watch(const std::shared_ptr<const void>& owner, const MemRanges& ranges) {
    for (const auto& r : ranges) material[reinterpret_cast<uintptr_t>(r.first)] = owner;
  }
  bool gone(const MemRanges& ranges) const {
    for (const auto& r : ranges) {
      const auto it = material.find(reinterpret_cast<uintptr_t>(r.first));
      if (it != material.end() && it->second.expired()) return true;
    }
    return false;
  }
  void pin(const void* owner, const MemRanges& ranges, PinClass cls) override {
    ++pins;
    calls.emplace_back('p', owner);
    if (pinned.count(owner)) errors.push_back("pinned twice");
    // A watched address whose material is gone and that is pinned again is
    // new memory there (a patch object, say): forget the old material.
    for (const auto& r : ranges) {
      const auto it = material.find(reinterpret_cast<uintptr_t>(r.first));
      if (it != material.end() && it->second.expired()) material.erase(it);
    }
    pinned[owner] = Set{ranges, cls};
  }
  void unpin(const void* owner) override {
    ++unpins;
    calls.emplace_back('u', owner);
    const auto it = pinned.find(owner);
    if (it == pinned.end()) {
      errors.push_back("unpinned a set not pinned (twice, or never pinned)");
      return;
    }
    if (it->second.cls == PinClass::Material && gone(it->second.ranges)) errors.push_back("unpinned after its memory was freed");
    pinned.erase(it);
  }
  // A set still pinned whose memory is gone: an unpin forgotten. (Material
  // only: the engine's own buffers may come back at a freed material's address.)
  void check() {
    for (const auto& [owner, set] : pinned)
      if (set.cls == PinClass::Material && gone(set.ranges)) errors.push_back("freed while pinned (no unpin)");
  }
  int count(PinClass c) const {
    int n = 0;
    for (const auto& [owner, set] : pinned) n += set.cls == c;
    return n;
  }
};

std::shared_ptr<MipWave> makeWave(float harmonic) {
  std::vector<float> cycle(kWaveSize);
  for (int i = 0; i < kWaveSize; ++i) cycle[static_cast<size_t>(i)] = std::sin(6.2831853f * harmonic * static_cast<float>(i) / kWaveSize);
  auto w = std::make_shared<MipWave>();
  w->build(cycle.data());
  return w;
}

std::shared_ptr<const ImageGrid> makeImage() {
  ImageData img;
  img.width = 64;
  img.height = 32;
  img.channels = 1;
  img.pixels.assign(static_cast<size_t>(img.width * img.height), 0.5f);
  auto g = std::make_shared<ImageGrid>();
  g->build(img);
  return g;
}

// The material's buffers and the objects holding them (v0.99.5: both pinned).
MemRanges waveRanges(const MipWave* w) {
  PatchResources tmp{};
  tmp.waves[0] = w;
  MemRanges r;
  resourceHeaders(tmp, r);
  resourceRanges(tmp, r);
  return r;
}

MemRanges imageRanges(const ImageGrid* g) {
  PatchResources tmp{};
  tmp.images[0] = g;
  MemRanges r;
  resourceHeaders(tmp, r);
  resourceRanges(tmp, r);
  return r;
}

bool hasRange(const MemRanges& set, const void* p, size_t bytes) {
  for (const auto& r : set)
    if (r.first == p && r.second == bytes) return true;
  return false;
}

// A prepared init patch whose user wave 1 is `w` (the patch shares it).
PreparedPatch* patchWith(const std::shared_ptr<MipWave>& w) {
  auto* p = new PreparedPatch();
  preparePatch(makeInitPatch(), *p, nullptr, kSr);
  p->ownedWaves[0] = w;
  p->res.waves[0] = w.get();
  return p;
}

struct Rig {
  RecordingPinner pin;
  std::unique_ptr<Engine> e = std::make_unique<Engine>();
  std::vector<float> l = std::vector<float>(128), r = std::vector<float>(128);
  Rig() { e->prepare(kSr, 128); }
  void run(int blocks) {
    for (int i = 0; i < blocks; ++i) e->process(l.data(), r.data(), 128);
  }
  // Hands a patch with a wave of its own over; the test keeps only a weak_ptr.
  std::weak_ptr<MipWave> hand(float harmonic) {
    auto w = makeWave(harmonic);
    pin.watch(w, waveRanges(w.get()));
    e->setPrepared(patchWith(w));
    return w;
  }
};

}  // namespace

TEST(mempin, engine_sets_pinned_when_the_pinner_comes) {
  Rig g;
  g.e->setMemoryPinner(&g.pin);
  CHECK_EQ(g.pin.count(PinClass::Core), 1);
  // v0.99.10: the init patch (VA) uses no work area; v0.99.10.1: the FX lines
  // and the work area no patch uses are not pinned.
  CHECK_EQ(g.pin.count(PinClass::Voices), 0);
  CHECK_EQ(g.pin.count(PinClass::Spare), 0);
  CHECK_EQ(g.pin.count(PinClass::Rings), 1);  // v0.99.10
  CHECK_EQ(g.pin.count(PinClass::Looper), 0);
  CHECK_EQ(g.pin.count(PinClass::Material), 1);  // prepare()'s init patch
  // The classes together are memoryRanges(), nothing more, nothing less.
  MemRanges all, parts;
  g.e->memoryRanges(all);
  for (PinClass c : {PinClass::Core, PinClass::Voices, PinClass::Delay, PinClass::Rings, PinClass::Looper}) g.e->memoryRanges(parts, c);
  CHECK_EQ(all.size(), parts.size());
  g.e->ensureLooper();
  CHECK_EQ(g.pin.count(PinClass::Looper), 1);
  g.e->setMemoryPinner(nullptr);
  CHECK(g.pin.pinned.empty());
  CHECK_EQ(g.pin.pins, g.pin.unpins);
  CHECK(g.pin.errors.empty());
}

TEST(mempin, patch_material_unpinned_before_it_is_freed) {
  Rig g;
  g.e->setMemoryPinner(&g.pin);
  std::vector<std::weak_ptr<MipWave>> waves;
  for (int i = 0; i < 6; ++i) {
    waves.push_back(g.hand(1.0f + static_cast<float>(i)));
    g.pin.check();
    g.run(8);  // swapped in; the old one goes to the garbage
    g.e->collectGarbage();
    g.pin.check();
  }
  // The patches given back were freed, and unpinned first; the playing one is pinned.
  int alive = 0;
  for (const auto& w : waves) alive += !w.expired();
  CHECK_EQ(alive, 1);
  CHECK(!waves.back().expired());
  CHECK_EQ(g.pin.count(PinClass::Material), 1);
  for (const auto& e : g.pin.errors) std::printf("    %s\n", e.c_str());
  CHECK(g.pin.errors.empty());
}

TEST(mempin, superseded_and_waiting_patches) {
  Rig g;
  g.e->setMemoryPinner(&g.pin);
  // Handed over faster than the audio thread takes them: all but the last
  // are never played. v0.99.30: with the queue full none is refused, the newest
  // one waits and the one that waited before it is freed at once.
  std::vector<std::weak_ptr<MipWave>> waves;
  int refused = 0;
  for (int i = 0; i < 12; ++i) {
    auto w = makeWave(2.0f + static_cast<float>(i));
    g.pin.watch(w, waveRanges(w.get()));
    waves.push_back(w);
    refused += !g.e->setPrepared(patchWith(w));
    w.reset();
    g.pin.check();
  }
  CHECK_EQ(refused, 0);
  CHECK(g.e->patchWaiting());
  int early = 0;
  for (const auto& w : waves) early += w.expired();
  CHECK(early > 0);
  g.run(8);
  g.e->collectGarbage();
  g.run(8);
  g.e->collectGarbage();
  g.pin.check();
  int alive = 0;
  for (const auto& w : waves) alive += !w.expired();
  CHECK_EQ(alive, 1);
  CHECK(!waves.back().expired());  // the newest one plays
  CHECK(!g.e->patchWaiting());
  for (const auto& e : g.pin.errors) std::printf("    %s\n", e.c_str());
  CHECK(g.pin.errors.empty());
}

TEST(mempin, live_waves_and_pictures) {
  Rig g;
  g.e->setMemoryPinner(&g.pin);
  std::vector<std::weak_ptr<const void>> gone;
  for (int i = 0; i < 5; ++i) {
    auto w = makeWave(3.0f + static_cast<float>(i));
    g.pin.watch(w, waveRanges(w.get()));
    gone.push_back(w);
    CHECK(g.e->setWave(0, std::move(w)));
    auto im = makeImage();
    g.pin.watch(im, imageRanges(im.get()));
    gone.push_back(im);
    CHECK(g.e->setImage(0, std::move(im)));
    g.run(4);
    g.e->collectGarbage();
    g.pin.check();
  }
  // A new patch drops the live ones: given back, unpinned, freed.
  g.hand(1.0f);
  g.run(8);
  g.e->collectGarbage();
  g.run(4);
  g.e->collectGarbage();
  g.pin.check();
  int alive = 0;
  for (const auto& w : gone) alive += !w.expired();
  CHECK_EQ(alive, 0);
  for (const auto& e : g.pin.errors) std::printf("    %s\n", e.c_str());
  CHECK(g.pin.errors.empty());
}

TEST(mempin, prepare_again_unpins_the_engine_first) {
  Rig g;
  g.e->setMemoryPinner(&g.pin);
  g.e->ensureLooper();
  g.hand(2.0f);
  g.run(8);
  const size_t before = g.pin.calls.size();
  g.e->prepare(44100.0, 256);  // every buffer made again, the patches dropped
  g.pin.check();
  // Each engine set: unpinned, then pinned again (its new buffers), in that order.
  int unpinnedFirst = 0, pinnedAfter = 0;
  for (size_t i = before; i < g.pin.calls.size(); ++i) {
    const auto& c = g.pin.calls[i];
    const auto still = g.pin.pinned.find(c.second);
    if (c.first == 'u' && still != g.pin.pinned.end() && still->second.cls != PinClass::Material) {
      for (size_t j = i + 1; j < g.pin.calls.size(); ++j)
        if (g.pin.calls[j].first == 'p' && g.pin.calls[j].second == c.second) {
          ++unpinnedFirst;
          break;
        }
    }
  }
  for (PinClass c : {PinClass::Core, PinClass::Voices, PinClass::Delay, PinClass::Rings, PinClass::Looper, PinClass::Spare})
    pinnedAfter += g.pin.count(c);
  // core, recordings (v0.99.10), looper (the init patch uses no work area and
  // no FX line; v0.99.10.1: the unused ones are not pinned)
  CHECK_EQ(unpinnedFirst, 3);
  CHECK_EQ(pinnedAfter, 3);
  // What is pinned is the new memory.
  for (const auto& [owner, set] : g.pin.pinned) {
    if (set.cls == PinClass::Material || set.cls == PinClass::Spare) continue;
    MemRanges now;
    g.e->memoryRanges(now, set.cls);
    CHECK(now == set.ranges);
  }
  CHECK_EQ(g.pin.count(PinClass::Delay) + g.pin.count(PinClass::Voices) + g.pin.count(PinClass::Spare), 0);
  CHECK_EQ(g.pin.count(PinClass::Material), 1);  // the new init patch
  for (const auto& e : g.pin.errors) std::printf("    %s\n", e.c_str());
  CHECK(g.pin.errors.empty());
}

TEST(mempin, engine_gone_unpins_everything) {
  Rig g;
  g.e->setMemoryPinner(&g.pin);
  g.hand(2.0f);
  g.run(8);
  g.hand(3.0f);  // still in the queue when the engine goes
  g.e->setWave(1, makeWave(4.0f));
  g.e.reset();
  g.pin.check();
  CHECK(g.pin.pinned.empty());
  CHECK_EQ(g.pin.pins, g.pin.unpins);
  for (const auto& e : g.pin.errors) std::printf("    %s\n", e.c_str());
  CHECK(g.pin.errors.empty());
}

TEST(mempin, pinner_late_or_away) {
  Rig g;
  // Handed over before the pinner comes: pinned when it comes.
  g.hand(2.0f);
  g.run(8);
  g.hand(3.0f);
  g.e->setMemoryPinner(&g.pin);
  CHECK(g.pin.count(PinClass::Material) >= 2);
  // Away and back: everything unpinned, then pinned again.
  g.e->setMemoryPinner(nullptr);
  CHECK(g.pin.pinned.empty());
  g.e->setMemoryPinner(&g.pin);
  g.run(8);
  g.e->collectGarbage();
  g.pin.check();
  // Without a pinner nothing is called.
  RecordingPinner other;
  g.e->setMemoryPinner(nullptr);
  g.hand(4.0f);
  g.run(8);
  g.e->collectGarbage();
  CHECK_EQ(other.pins + other.unpins, 0);
  CHECK(g.pin.pinned.empty());
  for (const auto& e : g.pin.errors) std::printf("    %s\n", e.c_str());
  CHECK(g.pin.errors.empty());
}

TEST(mempin, patch_object_and_material_headers_pinned) {
  Rig g;
  g.e->setMemoryPinner(&g.pin);
  // A patch with a wave and a sample of its own, made here (as on the loader thread).
  auto w = makeWave(2.0f);
  auto sd = std::make_shared<SampleData>();
  {
    AudioData a;
    a.channels = 2;
    a.sampleRate = kSr;
    a.samples.assign(2, std::vector<float>(4800, 0.25f));
    sd->build(a, kSr);
  }
  REQUIRE(sd->levels() > 1);
  auto* p = patchWith(w);
  p->ownedSamples[0] = sd;
  p->res.samples[0].data = sd.get();
  MemRanges sampleHeads;
  sd->eachHeader([&sampleHeads](const void* q, size_t n) { sampleHeads.emplace_back(q, n); });
  CHECK_EQ(sampleHeads.size(), static_cast<size_t>(1 + sd->levels()));
  {
    PatchResources tmp{};
    tmp.samples[0].data = sd.get();
    MemRanges all;
    resourceHeaders(tmp, all);
    resourceRanges(tmp, all);
    g.pin.watch(sd, all);
  }
  g.pin.watch(w, waveRanges(w.get()));
  std::weak_ptr<SampleData> sw = sd;
  std::weak_ptr<MipWave> ww = w;
  sd.reset();
  w.reset();
  g.e->setPrepared(p);
  // Pinned before the audio thread has it: the patch object itself, the
  // wave's and the sample's objects (and each level's), and their buffers.
  REQUIRE(g.pin.pinned.count(p) == 1);
  const MemRanges& set = g.pin.pinned[p].ranges;
  CHECK(g.pin.pinned[p].cls == PinClass::Material);
  CHECK(hasRange(set, p, sizeof(PreparedPatch)));
  CHECK(hasRange(set, ww.lock().get(), sizeof(MipWave)));
  for (const auto& h : sampleHeads) CHECK(hasRange(set, h.first, h.second));
  // Swapped out by the next patch: unpinned, then freed (patch, wave, sample).
  g.run(8);
  g.hand(3.0f);
  g.run(8);
  g.e->collectGarbage();
  g.pin.check();
  CHECK(g.pin.pinned.count(p) == 0);
  CHECK(ww.expired());
  CHECK(sw.expired());
  for (const auto& e : g.pin.errors) std::printf("    %s\n", e.c_str());
  CHECK(g.pin.errors.empty());
}

TEST(mempin, live_swap_objects_pinned) {
  Rig g;
  g.e->setMemoryPinner(&g.pin);
  auto w = makeWave(5.0f);
  const MipWave* wp = w.get();
  g.pin.watch(w, waveRanges(wp));
  CHECK(g.e->setWave(2, std::move(w)));
  auto im = makeImage();
  const ImageGrid* ip = im.get();
  g.pin.watch(im, imageRanges(ip));
  CHECK(g.e->setImage(1, std::move(im)));
  // Each swap's set: the swap object, the wave's / picture's object, its buffers.
  int waveSets = 0, imageSets = 0;
  for (const auto& [owner, set] : g.pin.pinned) {
    if (set.cls != PinClass::Material || set.ranges.empty()) continue;
    if (hasRange(set.ranges, wp, sizeof(MipWave))) {
      ++waveSets;
      CHECK(set.ranges.front().first == owner);
    }
    if (hasRange(set.ranges, ip, sizeof(ImageGrid))) {
      ++imageSets;
      CHECK(set.ranges.front().first == owner);
    }
  }
  CHECK_EQ(waveSets, 1);
  CHECK_EQ(imageSets, 1);
  g.e.reset();
  g.pin.check();
  CHECK(g.pin.pinned.empty());
  for (const auto& e : g.pin.errors) std::printf("    %s\n", e.c_str());
  CHECK(g.pin.errors.empty());
}
