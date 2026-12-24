// og_bench: per-mode / per-setting load measurement (SPEC 12).
//
//   og_bench [--seconds 10] [--repeats 5] [--block 128] [--sr 48000] [--out file.md]
//            [--data build/data] [--only TEXT] [--table-only]
//   og_bench --looper-burst [--repeats 3]   (v0.98.9.1: the looper's re-OVERDUB worst calls only)
//   og_bench --midi-jitter [--seconds 20] [--block 128]   (v0.98.9.3: external clock beats, before / after)
//
// Each case renders `seconds` of audio with held notes and keeps the best of
// `repeats` runs. The CM0 columns multiply this machine's time by
// kCm0SlowdownFactor (engine/config.h), 1 since v0.98.2: the cost model is
// measured on the CardputerZero, so the table is the device's when og_bench
// runs there (docs/benchmarks.md) and only the PC's when it runs on a PC.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>
#include <thread>
#include <atomic>

#include "fx/master_fx.h"
#include <string>
#include <vector>

#include "config.h"
#include "material.h"
#include "core/develop.h"
#include "core/prepared_patch.h"
#include "paint_image.h"
#include "patch_json.h"
#include "resource_loader.h"
#include "core/spectrogram.h"
#include "core/cpu_cost.h"
#include "core/engine.h"
#include "core/patch.h"
#include "modes/mode.h"

namespace {

using og::Patch;

struct Case {
  std::string name;
  int voices;  // notes held
  std::function<Patch()> make;
  int refMode = -1;  // reference load for this SynthMode (recommended voices)
  std::function<void(og::Engine&)> setup = nullptr;  // performance settings (v0.5)
  // v0.98.5: called before every timed block with the frame position (the
  // Tape Stop pressed and let go so it reads all the time).
  std::function<void(og::Engine&, int64_t)> tick = nullptr;
};

Patch basePatch(int channels) {
  Patch p = og::makeInitPatch();
  p.voice.voices = og::config::kMaxVoices;
  for (int c = 0; c < og::config::kNumChannels; ++c) {
    p.channels[c].enabled = c < channels;
    // Long sustain so the voices stay active for the whole run.
    p.channels[c].amp.env = og::envAdsr(5.0f, 100.0f, 0.7f, 200.0f);
    p.channels[c].transpose = 7 * c;
  }
  return p;
}

Patch modeHeavy(Patch p) {
  for (int i = 0; i < og::config::kNumFreeEnvelopes; ++i) {
    p.envelopes[i] = og::envRandomSteps(16, 0.125f, static_cast<uint32_t>(i + 1), true);
    og::ModSlot& m = p.matrix[i];
    m.source = static_cast<og::ModSource>(static_cast<int>(og::ModSource::Env1) + i);
    m.dest = static_cast<og::ModDest>(1 + (i % 15));
    m.amount = 0.01f;
    m.via = og::ModSource::ModWheel;
  }
  return p;
}

Patch withLfos(Patch p) {
  for (int i = 0; i < og::config::kNumLfos; ++i) {
    p.lfos[i].wave = static_cast<og::LfoWave>(i % og::kLfoWaveCount);
    p.lfos[i].rateHz = 1.0f + i;
    og::ModSlot& m = p.matrix[i];
    m.source = static_cast<og::ModSource>(static_cast<int>(og::ModSource::Lfo1) + i);
    m.dest = i == 0 ? og::ModDest::ASlot1P1 : static_cast<og::ModDest>(1 + i);
    m.amount = 0.05f;
  }
  return p;
}

Patch va(void (*tweak)(og::ChannelPatch&) = nullptr) {
  Patch p = basePatch(1);
  p.channels[0].setMode(og::SynthMode::VA);
  if (tweak) tweak(p.channels[0]);
  return p;
}

Patch withSlot(og::ProcType t) {
  Patch p = va();
  p.channels[0].slots[0].setType(t);
  return p;
}

// One channel of a v0.3 mode with typical settings and built-in material.
void typical(og::ChannelPatch& ch, og::SynthMode m) {
  ch.setMode(m);
  switch (m) {
    case og::SynthMode::VA: ch.setParam("unison", 3); break;
    case og::SynthMode::FM:
      ch.setParam("algorithm", 14);
      for (int k = 1; k <= 6; ++k) {
        const std::string pre = "op" + std::to_string(k) + "_";
        ch.setParam((pre + "level").c_str(), 0.5f);
        ch.setParam((pre + "ratio").c_str(), static_cast<float>(k));
        ch.setParam((pre + "morph").c_str(), 0.4f);
      }
      break;
    case og::SynthMode::Wavetable: ch.setParam("position", 0.5f); break;
    case og::SynthMode::Additive: ch.setParam("partials", 32); break;
    case og::SynthMode::ImageSynth: ch.setParam("rows", 1); break;  // 64 rows
    case og::SynthMode::Voice: ch.setParam("vib_depth", 30.0f); break;
    case og::SynthMode::Granular:
      ch.setParam("density", 60.0f);
      ch.setParam("size_ms", 200.0f);  // ~12 grains per channel
      break;
    case og::SynthMode::Sampler:
      ch.setParam("play_mode", 1);
      ch.setParam("loop_xfade_ms", 50.0f);
      break;
    default: break;
  }
}

Patch withResources(Patch p) {
  p.samples[0].set("builtin:pluck");
  p.tables[0].set("builtin:basic");
  p.images[0].set("synthetic");  // SyntheticImageLoader
  return p;
}

Patch modeOne(og::SynthMode m) {
  Patch p = withResources(basePatch(1));
  typical(p.channels[0], m);
  return p;
}

// Reference load: all 3 channels in the mode, LP24 in each channel, 16 free
// envelopes and 16 matrix slots.
Patch modeReference(og::SynthMode m) {
  Patch p = withResources(basePatch(3));
  for (auto& c : p.channels) {
    typical(c, m);
    c.slots[0].setType(og::ProcType::Filter);
  }
  return modeHeavy(p);
}

Patch fm(int algo, float morph) {
  Patch p = basePatch(1);
  og::ChannelPatch& ch = p.channels[0];
  ch.setMode(og::SynthMode::FM);
  ch.setParam("algorithm", static_cast<float>(algo));
  ch.setParam("feedback", 0.3f);
  for (int k = 1; k <= 6; ++k) {
    const std::string pre = "op" + std::to_string(k) + "_";
    ch.setParam((pre + "level").c_str(), 0.5f);
    ch.setParam((pre + "ratio").c_str(), static_cast<float>(k));
    ch.setParam((pre + "morph").c_str(), morph);
  }
  return p;
}

// A synthetic image (bright, all rows on) for Image Synth / Image Filter.
struct SyntheticImageLoader : og::ResourceLoader {
  // v0.98.2: "builtin-wide" is 1024 columns, as wide as a photo (the grid
  // is read across its rows: the width decides how the cache copes).
  // "Images/...": a real file from `photos` (--data), when given.
  og::ResourceLoader* photos = nullptr;
  bool loadImage(const std::string& name, og::ImageData& out, std::string& err) override {
    if (photos && name.rfind("Images/", 0) == 0) return photos->loadImage(name, out, err);
    const int w = name == "builtin-wide" ? 1024 : 256;
    out.width = w;
    out.height = 128;
    out.channels = 3;
    out.pixels.assign(static_cast<size_t>(w) * 128 * 3, 0.8f);
    return true;
  }
  // "stereo.wav": a 2 s stereo tone (Sampler / Tape stereo cost).
  bool loadAudio(const std::string&, og::AudioData& out, std::string&) override {
    out.channels = 2;
    out.sampleRate = 48000.0;
    out.samples.assign(2, std::vector<float>(96000));
    for (size_t i = 0; i < 96000; ++i) {
      const float v = 0.3f * static_cast<float>(std::sin(i * 0.0342));
      out.samples[0][i] = v;
      out.samples[1][i] = -v;
    }
    return true;
  }
};

struct Result {
  double nsPerSample = 0.0;  // CPU time per output sample frame
  double realtime = 0.0;     // audio time / CPU time
  int peakVoices = 0;
};

// One timed run of a case (fresh engine, notes held).
Result runOnce(const Case& c, double sr, int block, double seconds) {
  Result res;
  const int64_t frames = static_cast<int64_t>(seconds * sr);
  std::vector<float> l(static_cast<size_t>(block)), r(static_cast<size_t>(block));
  auto eng = std::make_unique<og::Engine>();
  eng->prepare(sr, block);
  SyntheticImageLoader loader;
  eng->setPatch(c.make(), &loader);
  if (c.setup) c.setup(*eng);
  eng->postEvent(og::Event::make(og::EventType::ControlChange, 0.5f, 0, 1));
  for (int v = 0; v < c.voices; ++v) eng->postEvent(og::Event::noteOn(48 + 3 * v, 0.8f));
  eng->process(l.data(), r.data(), block);  // apply the patch and notes
  eng->collectGarbage();
  const auto t0 = std::chrono::steady_clock::now();
  for (int64_t pos = 0; pos < frames; pos += block) {
    if (c.tick) c.tick(*eng, pos);
    eng->process(l.data(), r.data(), block);
  }
  const auto t1 = std::chrono::steady_clock::now();
  const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count();
  res.nsPerSample = ns / static_cast<double>(frames);
  res.realtime = (seconds * 1e9) / ns;
  res.peakVoices = eng->stats().peakVoices;
  return res;
}

std::string cpuModel() {
  std::ifstream f("/proc/cpuinfo");
  std::string line;
  while (std::getline(f, line)) {
    if (line.rfind("model name", 0) == 0) {
      const size_t c = line.find(':');
      if (c != std::string::npos) return line.substr(c + 2);
    }
  }
  return "unknown";
}

}  // namespace

// --- Calibration of the CPU cost model (decision 10, v0.4) -------------------
// Measures the building blocks of the voice cost and prints the coefficients
// used by the cpuCost() functions of the modes and slots (PC ns per sample).
// Every case holds 4 voices; per-voice cost = (time - idle) / 4.
int runCalibration(double sr, int block, double seconds, int repeats, const std::string& only, const std::string& dataDir) {
  using og::ProcType;
  using og::SynthMode;
  auto one = [](void (*tweak)(og::ChannelPatch&)) {
    Patch p = withResources(basePatch(1));
    p.channels[0].transpose = 0;
    if (tweak) tweak(p.channels[0]);
    return p;
  };
  struct Cal {
    const char* key;
    std::function<Patch()> make;
    int voices;
    std::function<void(og::Engine&)> setup = nullptr;  // v0.98.2: performance settings
  };
  std::vector<Cal> cals = {
      {"idle", [] { return basePatch(1); }, 0},
      {"va1", [&] { return one(nullptr); }, 4},
      {"va1_2ch", [] {
         Patch p = withResources(basePatch(2));
         p.channels[1].transpose = 0;
         return p;
       }, 4},
      {"va7", [&] { return one([](og::ChannelPatch& c) { c.setParam("unison", 7); }); }, 4},
      {"va_double", [&] { return one([](og::ChannelPatch& c) { c.setParam("config", 1); }); }, 4},
      {"env16", [&] {
         Patch p = one(nullptr);
         return modeHeavy(p);
       }, 4},
      {"lfo4", [&] { return withLfos(one(nullptr)); }, 4},
      {"fm4", [&] {
         Patch p = one(nullptr);
         p.channels[0].setMode(SynthMode::FM);
         p.channels[0].setParam("algorithm", 0);
         return p;
       }, 4},
      {"fm6", [&] {
         Patch p = one(nullptr);
         p.channels[0].setMode(SynthMode::FM);
         p.channels[0].setParam("algorithm", 14);
         return p;
       }, 4},
      {"fm6_morph", [&] {
         Patch p = one(nullptr);
         p.channels[0].setMode(SynthMode::FM);
         p.channels[0].setParam("algorithm", 14);
         p.channels[0].setParam("morph", 0.4f);
         return p;
       }, 4},
      {"wt", [&] { return one([](og::ChannelPatch& c) { typical(c, SynthMode::Wavetable); }); }, 4},
      {"add16", [&] { return one([](og::ChannelPatch& c) { c.setMode(SynthMode::Additive); c.setParam("partials", 16); }); }, 4},
      {"add64", [&] { return one([](og::ChannelPatch& c) { c.setMode(SynthMode::Additive); c.setParam("partials", 64); }); }, 4},
      {"gr2", [&] { return one([](og::ChannelPatch& c) {
                      c.setMode(SynthMode::Granular);
                      c.setParam("density", 20.0f);
                      c.setParam("size_ms", 100.0f);
                    }); }, 4},
      {"gr32", [&] { return one([](og::ChannelPatch& c) {
                       c.setMode(SynthMode::Granular);
                       c.setParam("density", 200.0f);
                       c.setParam("size_ms", 500.0f);
                     }); }, 4},
      {"smp", [&] { return one([](og::ChannelPatch& c) { typical(c, SynthMode::Sampler); }); }, 4},
      {"tape", [&] { return one([](og::ChannelPatch& c) { typical(c, SynthMode::Tape); }); }, 4},
      // v0.5: stereo samples (mono and stereo are counted apart, decision 16)
      {"smp_st", [&] {
         Patch p = one([](og::ChannelPatch& c) { typical(c, SynthMode::Sampler); });
         p.samples[0].set("stereo.wav");
         return p;
       }, 4},
      {"tape_st", [&] {
         Patch p = one([](og::ChannelPatch& c) { typical(c, SynthMode::Tape); });
         p.samples[0].set("stereo.wav");
         return p;
       }, 4},
      {"img32", [&] {
         Patch p = one([](og::ChannelPatch& c) { c.setMode(SynthMode::ImageSynth); c.setParam("rows", 0); });
         p.images[0].set("builtin-test");  // replaced below by a synthetic grid
         return p;
       }, 4},
      {"img128", [&] {
         Patch p = one([](og::ChannelPatch& c) { c.setMode(SynthMode::ImageSynth); c.setParam("rows", 3); });
         p.images[0].set("builtin-test");
         return p;
       }, 4},
      {"voice", [&] { return one([](og::ChannelPatch& c) { c.setMode(SynthMode::Voice); }); }, 4},
  };
  // v0.98.2: the modes and costs added after v0.4 (measured on the device,
  // SPEC 19 #109): VA SHAPE, VECTOR, WEST, MODAL, VOCODER, the lyrics, the
  // master FX.
  // Image Synth: GAMMA other than 1 / 2 takes a pow() per row and control
  // period (10 Image Synth Ruins has 3), the dB curve an exp2(); ROWS 96.
  auto img = [&](float rows, float gamma, float curve) {
    Patch p = one([](og::ChannelPatch& c) { c.setMode(SynthMode::ImageSynth); });
    p.channels[0].setParam("rows", rows);
    p.channels[0].setParam("gamma", gamma);
    p.channels[0].setParam("level_curve", curve);
    p.images[0].set("builtin-test");
    return p;
  };
  cals.push_back({"img96", [img] { return img(2.0f, 2.0f, 0.0f); }, 4});
  cals.push_back({"img96_wide", [img] {
                    Patch p = img(2.0f, 2.0f, 0.0f);
                    p.images[0].set("builtin-wide");
                    return p;
                  }, 4});
  cals.push_back({"img32_wide", [img] {
                    Patch p = img(0.0f, 2.0f, 0.0f);
                    p.images[0].set("builtin-wide");
                    return p;
                  }, 4});
  // The factory photo (10 Image Synth Ruins): colour (stereo rows), 1024 x 683.
  cals.push_back({"img32_photo", [img] {
                    Patch p = img(0.0f, 2.0f, 0.0f);
                    p.images[0].set("Images/landscape.png");
                    return p;
                  }, 4});
  cals.push_back({"img128_photo", [img] {
                    Patch p = img(3.0f, 2.0f, 0.0f);
                    p.images[0].set("Images/landscape.png");
                    return p;
                  }, 4});
  cals.push_back({"img128_wide", [img] {
                    Patch p = img(3.0f, 2.0f, 0.0f);
                    p.images[0].set("builtin-wide");
                    return p;
                  }, 4});
  cals.push_back({"img128_g3", [img] { return img(3.0f, 3.0f, 0.0f); }, 4});
  cals.push_back({"img128_db", [img] { return img(3.0f, 2.0f, 1.0f); }, 4});
  cals.push_back({"va_shape", [&] { return one([](og::ChannelPatch& c) { c.setParam("main_pw", 0.3f); }); }, 4});
  auto vec = [&](bool corner, bool shape) {
    Patch p = one(nullptr);
    p.channels[0].setMode(SynthMode::Vector);
    if (corner) {
      p.channels[0].setParam("x", -1.0f);
      p.channels[0].setParam("y", 1.0f);
    }
    if (shape)
      for (const char* k : {"a_shape", "b_shape", "c_shape", "d_shape"}) p.channels[0].setParam(k, 0.3f);
    return p;
  };
  cals.push_back({"vec1", [vec] { return vec(true, false); }, 4});
  cals.push_back({"vec4", [vec] { return vec(false, false); }, 4});
  cals.push_back({"vec4_shape", [vec] { return vec(false, true); }, 4});
  auto west = [&](float fm, float shape) {
    Patch p = one(nullptr);
    p.channels[0].setMode(SynthMode::West);
    p.channels[0].setParam("fm", fm);
    p.channels[0].setParam("shape", shape);
    return p;
  };
  cals.push_back({"west", [west] { return west(0.0f, 0.0f); }, 4});
  cals.push_back({"west_mod", [west] { return west(0.5f, 0.0f); }, 4});
  cals.push_back({"west_shape", [west] { return west(0.0f, 1.0f); }, 4});
  auto modal = [&](float modes, float space, float exciter) {
    Patch p = one(nullptr);
    p.channels[0].setMode(SynthMode::Modal);
    p.channels[0].setParam("modes", modes);
    p.channels[0].setParam("space", space);
    p.channels[0].setParam("exciter", exciter);
    p.channels[0].setParam("material", 0.0f);
    p.channels[0].setParam("decay_ms", 20000.0f);
    return p;
  };
  cals.push_back({"modal8", [modal] { return modal(0.0f, 0.0f, 0.0f); }, 4});
  cals.push_back({"modal32", [modal] { return modal(3.0f, 0.0f, 0.0f); }, 4});
  cals.push_back({"modal8_st", [modal] { return modal(0.0f, 0.3f, 0.0f); }, 4});
  cals.push_back({"modal32_st", [modal] { return modal(3.0f, 0.3f, 0.0f); }, 4});
  cals.push_back({"modal8_bow", [modal] { return modal(0.0f, 0.0f, 2.0f); }, 4});
  cals.push_back({"modal32_bow", [modal] { return modal(3.0f, 0.0f, 2.0f); }, 4});
  auto vocoder = [&](float bands, float unison) {
    Patch p = one(nullptr);
    p.channels[0].setMode(SynthMode::Vocoder);
    p.channels[0].setParam("bands", bands);
    p.channels[0].setParam("unison", unison);
    p.channels[0].setParam("gate", 0.0f);
    return p;
  };
  cals.push_back({"voc8_1", [vocoder] { return vocoder(0.0f, 1.0f); }, 1});
  cals.push_back({"voc20_1", [vocoder] { return vocoder(3.0f, 1.0f); }, 1});
  cals.push_back({"voc16_1", [vocoder] { return vocoder(2.0f, 1.0f); }, 1});
  cals.push_back({"voc16_8", [vocoder] { return vocoder(2.0f, 1.0f); }, 8});
  cals.push_back({"voc16_8u4", [vocoder] { return vocoder(2.0f, 4.0f); }, 8});
  auto fastArp = [](og::Engine& e) {
    og::ArpSettings a;
    a.on = true;
    a.rate = og::ArpRate::Q32;
    e.setArpSettings(a);
    e.postEvent(og::Event::make(og::EventType::Tempo, 240.0f));
  };
  cals.push_back({"voice_arp", [&] { return one([](og::ChannelPatch& c) { c.setMode(SynthMode::Voice); }); }, 1, fastArp});
  cals.push_back({"voice_lyr_arp", [&] {
                    Patch p = one([](og::ChannelPatch& c) { c.setMode(SynthMode::Voice); });
                    p.lyrics.setText("sa shi tsu chi ka");
                    og::sanitize(p);
                    return p;
                  }, 1, fastArp});
  static const char* const kFxKeys[og::kFxCount] = {"fx_drive", "fx_crush", "fx_chorus", "fx_tape",
                                                    "fx_comb",  "fx_delay", "fx_reverb"};
  for (int t = 0; t < og::kFxCount; ++t) {
    const auto ft = static_cast<og::FxType>(t);
    cals.push_back({kFxKeys[t], [&one, ft] {
                      Patch p = one(nullptr);
                      p.fx.setParam(ft, "mix", 0.5f);
                      if (ft == og::FxType::MultiComb) p.fx.setParam(ft, "count", 2.0f);
                      return p;
                    }, 4});
  }
  cals.push_back({"fx_comb6", [&one] {
                    Patch p = one(nullptr);
                    p.fx.setParam(og::FxType::MultiComb, "mix", 0.5f);
                    p.fx.setParam(og::FxType::MultiComb, "count", 6.0f);
                    return p;
                  }, 4});
  const ProcType slotTypes[] = {ProcType::Filter, ProcType::Filter, ProcType::Filter, ProcType::Comb,
                                ProcType::Formant, ProcType::Ring, ProcType::Shaper};
  const char* slotKeys[] = {"lp12", "lp24", "ladder", "comb", "formant", "ring", "shaper"};
  const float filterTypes[] = {0, 4, 8};
  for (int i = 0; i < 7; ++i) {
    const ProcType t = slotTypes[i];
    const float ft = i < 3 ? filterTypes[i] : -1.0f;
    cals.push_back({slotKeys[i], [&one, t, ft] {
                      Patch p = one(nullptr);
                      p.channels[0].slots[0].setType(t);
                      if (ft >= 0.0f) p.channels[0].setSlotParam(0, "filter_type", ft);
                      return p;
                    }, 4});
  }
  cals.push_back({"if16", [&] {
                    Patch p = one(nullptr);
                    p.channels[0].slots[0].setType(ProcType::ImageFilter);
                    p.channels[0].setSlotParam(0, "bands", 16);
                    p.images[0].set("builtin-test");
                    return p;
                  }, 4});
  cals.push_back({"if64", [&] {
                    Patch p = one(nullptr);
                    p.channels[0].slots[0].setType(ProcType::ImageFilter);
                    p.channels[0].setSlotParam(0, "bands", 64);
                    p.images[0].set("builtin-test");
                    return p;
                  }, 4});

  SyntheticImageLoader loader;
  og::FileResourceLoader files(dataDir);
  loader.photos = &files;
  // --only TEXT (v0.98.2): only the cases whose key contains TEXT (and
  // "idle" / "va1" / "va1_2ch", the baseline): a quick look, the derived
  // lines of the others are then meaningless.
  if (!only.empty())
    cals.erase(std::remove_if(cals.begin(), cals.end(),
                              [&](const Cal& c) {
                                const std::string k = c.key;
                                return k != "idle" && k != "va1" && k != "va1_2ch" && k.find(only) == std::string::npos;
                              }),
               cals.end());

  std::vector<double> ns(cals.size(), 1e30);
  const int64_t frames = static_cast<int64_t>(seconds * sr);
  std::vector<float> l(static_cast<size_t>(block)), r(static_cast<size_t>(block));
  for (int rep = 0; rep < repeats; ++rep) {
    for (size_t i = 0; i < cals.size(); ++i) {
      auto eng = std::make_unique<og::Engine>();
      eng->prepare(sr, block);
      eng->setPatch(cals[i].make(), &loader);
      if (cals[i].setup) cals[i].setup(*eng);
      for (int v = 0; v < cals[i].voices; ++v) eng->postEvent(og::Event::noteOn(48 + 3 * v, 0.8f));
      eng->process(l.data(), r.data(), block);
      eng->collectGarbage();
      const auto t0 = std::chrono::steady_clock::now();
      for (int64_t pos = 0; pos < frames; pos += block) eng->process(l.data(), r.data(), block);
      const auto t1 = std::chrono::steady_clock::now();
      ns[i] = std::min(ns[i], std::chrono::duration<double, std::nano>(t1 - t0).count() / frames);
    }
    std::fprintf(stderr, "  calibration round %d / %d\n", rep + 1, repeats);
  }
  auto get = [&](const char* k) {
    for (size_t i = 0; i < cals.size(); ++i)
      if (std::string(cals[i].key) == k) return ns[i];
    return 0.0;
  };
  const double idle = get("idle");
  auto pv = [&](const char* k) { return (get(k) - idle) / 4.0; };  // per voice
  const double va1 = pv("va1"), chVa = pv("va1_2ch") - va1;
  const double base = va1 - chVa;
  const double vaUni = (pv("va7") - va1) / 6.0;
  std::printf("// og_bench --calibrate (%s v%s, %s)\n", og::config::kProductName, og::config::kVersion,
              cpuModel().c_str());
  std::printf("engine idle            %.2f ns/sample\n", idle);
  std::printf("voice baseline         %.2f\n", base);
  std::printf("per env + matrix slot  %.2f\n", (pv("env16") - va1) / 16.0);
  std::printf("per LFO (+ slot)       %.2f\n", (pv("lfo4") - va1) / 4.0);
  std::printf("VA: c0 %.2f, per unison voice %.2f, mod osc per unison %.2f\n", chVa - vaUni, vaUni,
              pv("va_double") - va1);
  const double fmOp = (pv("fm6") - pv("fm4")) / 2.0;
  std::printf("FM: c0 %.2f, per op %.2f, morph per op %.2f\n", pv("fm4") - base - 4.0 * fmOp, fmOp,
              (pv("fm6_morph") - pv("fm6")) / 6.0);
  std::printf("Wavetable: %.2f\n", pv("wt") - base);
  const double addP = (pv("add64") - pv("add16")) / 48.0;
  std::printf("Additive: c0 %.2f, per partial %.2f\n", pv("add16") - base - 16.0 * addP, addP);
  const double grG = (pv("gr32") - pv("gr2")) / 30.0;
  std::printf("Granular: c0 %.2f, per grain %.2f\n", pv("gr2") - base - 2.0 * grG, grG);
  std::printf("Sampler: mono %.2f, stereo %.2f\n", pv("smp") - base, pv("smp_st") - base);
  std::printf("Tape: mono %.2f, stereo %.2f\n", pv("tape") - base, pv("tape_st") - base);
  const double imgR = (pv("img128") - pv("img32")) / 96.0;
  std::printf("ImageSynth: c0 %.2f, per row %.2f\n", pv("img32") - base - 32.0 * imgR, imgR);
  std::printf("Voice: %.2f\n", pv("voice") - base);
  for (const char* k : slotKeys) std::printf("slot %-8s %.2f\n", k, pv(k) - va1);
  // Image Filter runs once per channel (not per voice): whole difference.
  const double ifB = ((get("if64") - get("if16"))) / 48.0;
  std::printf("ImageFilter (per channel): c0 %.2f, per band %.2f\n", get("if16") - get("va1") - 16.0 * ifB, ifB);
  // v0.98.2: the start of a voice, per mode (defaults, one channel): 8 notes
  // started in one call of 128 frames against a call of the same 8 notes
  // sounding; the median of 15 tries, per voice (ns, a call's whole extra).
  std::printf("Note on per voice (ns, in the call of 128 frames where it starts):");
  for (int m = 0; m < og::kSynthModeCount; ++m) {
    const auto mode = static_cast<og::SynthMode>(m);
    Patch p = withResources(basePatch(1));
    p.channels[0].setMode(mode);
    p.voice.voices = 8;
    og::sanitize(p);
    std::vector<double> extra;
    std::vector<float> bl(128), br(128);
    for (int t = 0; t < 15; ++t) {
      og::Engine e;
      e.prepare(sr, 128);
      e.setPatch(p, &loader);
      for (int i = 0; i < 20; ++i) e.process(bl.data(), br.data(), 128);
      e.collectGarbage();
      for (int v = 0; v < 8; ++v) e.postEvent(og::Event::noteOn(48 + 5 * v, 0.8f));
      auto t0 = std::chrono::steady_clock::now();
      e.process(bl.data(), br.data(), 128);
      const double on = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
      std::vector<double> steady;
      for (int i = 0; i < 12; ++i) {
        t0 = std::chrono::steady_clock::now();
        e.process(bl.data(), br.data(), 128);
        steady.push_back(std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count());
      }
      std::sort(steady.begin(), steady.end());
      extra.push_back((on - steady[steady.size() / 2]) / 8.0);
    }
    std::sort(extra.begin(), extra.end());
    std::printf(" %s %.0f", og::synthModeName(mode), std::max(0.0, extra[extra.size() / 2]));
  }
  std::printf("\n");
  const double wideRow = (pv("img128_wide") - pv("img32_wide")) / 96.0;
  std::printf("ImageSynth, a 1024-column image: c0 %.2f, per row %.2f; ROWS 96 %.2f\n", pv("img32_wide") - base - 32.0 * wideRow,
              wideRow, pv("img96_wide") - base);
  const double photoRow = (pv("img128_photo") - pv("img32_photo")) / 96.0;
  std::printf("ImageSynth, the factory photo (colour): c0 %.2f, per row %.2f\n", pv("img32_photo") - base - 32.0 * photoRow, photoRow);
  std::printf("ImageSynth ROWS 96: %.2f (the line above gives %.2f); per row with GAMMA not 1 / 2 +%.2f, dB curve +%.2f\n",
              pv("img96") - base, pv("img32") - base + 64.0 * imgR, (pv("img128_g3") - pv("img128")) / 128.0,
              (pv("img128_db") - pv("img128")) / 128.0);
  std::printf("VA SHAPE per oscillator  %.2f\n", pv("va_shape") - va1);
  const double vecC = (pv("vec4") - pv("vec1")) / 3.0;
  std::printf("Vector: c0 %.2f, per corner %.2f, SHAPE per corner %.2f\n", pv("vec1") - base - vecC, vecC,
              (pv("vec4_shape") - pv("vec4")) / 4.0);
  std::printf("West: base %.2f, MOD OSC %.2f, SHAPE %.2f\n", pv("west") - base, pv("west_mod") - pv("west"),
              pv("west_shape") - pv("west"));
  const double mm = (pv("modal32") - pv("modal8")) / 24.0;
  const double mst = (pv("modal32_st") - pv("modal8_st")) / 24.0 - mm;
  const double mbw = (pv("modal32_bow") - pv("modal8_bow")) / 24.0 - mm;
  std::printf("Modal: base %.2f, per mode %.3f, stereo %.2f, stereo per mode %.3f, bow %.2f, bow per mode %.3f\n",
              pv("modal8") - base - 8.0 * mm, mm, pv("modal8_st") - pv("modal8") - 8.0 * mst, mst,
              pv("modal8_bow") - pv("modal8") - 8.0 * mbw, mbw);
  // VOCODER: a carrier per voice (whole differences: 1 -> 8 voices), the stage once.
  const double vocVoice = (get("voc16_8") - get("voc16_1")) / 7.0;
  const double vocOsc = (get("voc16_8u4") - get("voc16_8")) / 8.0 / 3.0;
  const double vocBand = (get("voc20_1") - get("voc8_1")) / 12.0;
  std::printf("Vocoder carrier: base %.2f, per unison osc %.2f\n", vocVoice - base - vocOsc, vocOsc);
  std::printf("Vocoder stage (per channel): base %.2f, per band %.2f\n", get("voc8_1") - idle - vocVoice - 8.0 * vocBand,
              vocBand);
  // The lyrics: the share the consonants add to a VOICE voice (ARP 1/32 at 240 BPM).
  const double lyr = (get("voice_lyr_arp") - idle) / (get("voice_arp") - idle) - 1.0;
  std::printf("Voice lyrics: +%.0f %% of a VOICE voice = %.2f\n", 100.0 * lyr, lyr * pv("voice"));
  std::printf("Master FX (whole, mix 0.5):");
  for (const char* k : {"fx_drive", "fx_crush", "fx_chorus", "fx_tape", "fx_delay", "fx_reverb"})
    std::printf(" %s %.2f", k + 3, get(k) - get("va1"));
  const double comb = (get("fx_comb6") - get("fx_comb")) / 4.0;
  std::printf("\nMaster FX MultiComb: c0 %.2f, per comb %.2f\n", get("fx_comb") - get("va1") - 2.0 * comb, comb);
  return 0;
}

// Patch morph (v0.97.1.4, SPEC 19 #101): the whole engine's time per sample
// with 8 voices held, steady and while a morph runs (a long morph, so it runs
// the whole measurement), and the block in which a morph starts; then the
// memory a morph keeps (the old patch's resources stay while its voices sound).
size_t preparedBytes(const og::PreparedPatch& pp) {
  size_t b = 0;
  for (const auto& s : pp.ownedSamples) {
    if (s) b += s->bytes();  // v0.98.8.6: 16 bit, the levels made
  }
  for (const auto& g : pp.ownedImages)
    if (g) b += static_cast<size_t>(g->cols()) * og::ImageGrid::kRows * og::ImageGrid::kPlanes * sizeof(float);
  for (const auto& g : pp.sourceImages)
    if (g) b += static_cast<size_t>(g->cols()) * og::ImageGrid::kRows * og::ImageGrid::kPlanes * sizeof(float);
  return b;
}

std::string morphSection(double sr, int block, int repeats, const std::string& dataDir) {
  std::ostringstream md;
  md << "\n## Patch morph (v0.97.1.4)\n\n"
     << "The whole engine (`Engine::process`, master FX included) with 8 voices held, ns per output\n"
     << "sample; best of " << repeats << " x 1 s. \"morphing\" runs a 60 s morph during the measurement\n"
     << "(every continuous value of the patch moves; the voices' copies are updated every block of "
     << block << "). \"start block\" is the one process() call in which the morph starts (its values\n"
     << "collected, every sounding voice updated), against an ordinary block.\n\n"
     << "| case | steady ns / sample | morphing ns / sample | extra | ordinary block us | start block us |\n|---|---|---|---|---|---|\n";
  auto patchFor = [](og::SynthMode m, float x) {
    og::Patch p = og::makeInitPatch();
    p.channels[0].setMode(m);
    const og::ParamLayout& lay = *og::modeOps(m).layout;
    for (int i = 0; i < lay.count; ++i)  // every continuous value somewhere else
      if (lay.params[i].kind == og::ParamKind::Float)
        p.channels[0].params[static_cast<size_t>(i)] = lay.params[i].min + (lay.params[i].max - lay.params[i].min) * x;
    p.channels[0].slots[0].setType(og::ProcType::Filter);
    p.fx.setParam(og::FxType::Reverb, "mix", 0.1f + 0.3f * x);
    p.fx.setParam(og::FxType::Delay, "mix", 0.1f + 0.3f * x);
    og::sanitize(p);
    return p;
  };
  struct Case {
    const char* name;
    og::SynthMode a, b;
  };
  const Case cases[] = {{"VA -> VA", og::SynthMode::VA, og::SynthMode::VA},
                        {"FM -> FM", og::SynthMode::FM, og::SynthMode::FM},
                        {"VA -> FM (A fades; notes again, steady = the FM patch)", og::SynthMode::VA, og::SynthMode::FM}};
  std::vector<float> l(static_cast<size_t>(block)), r(static_cast<size_t>(block));
  for (const Case& cs : cases) {
    auto measure = [&](bool morph, double* startUs, double* blockUs) {
      double best = 1e30;
      for (int rep = 0; rep < repeats; ++rep) {
        og::Engine e;
        e.prepare(sr, block);
        // Another mode: its notes end with the fade, so the steady case is the
        // target patch and the notes are played again after the morph starts.
        const bool other = cs.a != cs.b;
        e.setPatch(patchFor(other && !morph ? cs.b : cs.a, other && !morph ? 0.75f : 0.25f));
        for (int n = 0; n < 8; ++n) e.postEvent(og::Event::noteOn(48 + n * 3, 0.8f));
        for (int i = 0; i < 50; ++i) e.process(l.data(), r.data(), block);
        if (morph) {
          auto* pp = new og::PreparedPatch();
          og::preparePatch(patchFor(cs.b, 0.75f), *pp, nullptr, sr);
          pp->morphMs = 60000.0f;
          e.setPrepared(pp);
          const auto t0 = std::chrono::steady_clock::now();
          e.process(l.data(), r.data(), block);  // the start
          const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
          if (startUs) *startUs = rep == 0 ? us : std::min(*startUs, us);
          if (other) {
            for (int i = 0; i < 20; ++i) e.process(l.data(), r.data(), block);  // past the fade
            for (int n = 0; n < 8; ++n) e.postEvent(og::Event::noteOn(48 + n * 3, 0.8f));
            for (int i = 0; i < 50; ++i) e.process(l.data(), r.data(), block);
          }
          if (e.morphProgress() < 0.0f) std::fprintf(stderr, "og_bench: the morph is not running (%s)\n", cs.name);
        }
        const int blocks = static_cast<int>(sr / block);
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < blocks; ++i) e.process(l.data(), r.data(), block);
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        best = std::min(best, s * 1e9 / (static_cast<double>(blocks) * block));
        if (blockUs) *blockUs = best * block / 1000.0;
      }
      return best;
    };
    double startUs = 0.0, blockUs = 0.0;
    const double steady = measure(false, nullptr, &blockUs);
    const double morphing = measure(true, &startUs, nullptr);
    char buf[256];
    std::snprintf(buf, sizeof buf, "| %s | %.1f | %.1f | %+.1f %% | %.1f | %.1f |\n", cs.name, steady, morphing,
                  100.0 * (morphing - steady) / std::max(1e-9, steady), blockUs, startUs);
    md << buf;
  }
  // Memory: what a patch's prepared resources take (samples, tapes, images);
  // during a morph the old one is kept on top of the new one while voices
  // started with it sound.
  md << "\nMemory kept by a morph: the prepared resources (samples / tapes at every level, images)\n"
     << "of factory patches. While a morph runs and while notes started before it sound, the old\n"
     << "patch's resources stay next to the new one's (up to 4 old patches; a fifth stops the\n"
     << "oldest one's voices). The morph's own state is reserved once (8192 values, "
     << (8192 * 24 / 1024) << " KB).\n\n| patch | resources |\n|---|---|\n";
  for (const char* f : {"01_VA_Warm_Pad.json", "05_Wavetable_Motion_Pad.json", "08_Sampler_Soft_Keys.json", "09_Tape_Flute.json",
                        "10_ImageSynth_Ruins.json", "18_Vocoder_Robot_Choir.json"}) {
    og::Patch p;
    if (!og::loadPatchFile(dataDir + "/Patches/" + f, p).ok) continue;
    og::FileResourceLoader loader(dataDir);
    og::PreparedPatch pp;
    og::preparePatch(p, pp, &loader, sr);
    char buf[160];
    std::snprintf(buf, sizeof buf, "| %s | %.1f MB |\n", f, static_cast<double>(preparedBytes(pp)) / (1024.0 * 1024.0));
    md << buf;
  }
  return md.str();
}

// Image develop (SPEC 11.1, v0.76): time per develop run of a picture-like
// image at 320 and 1024 columns, per group of items and with every item.
std::string developSection(int repeats) {
  struct DevCase {
    const char* name;
    std::function<void(og::DevelopSettings&)> set;
  };
  const std::vector<DevCase> cases = {
      {"crop / flip only", [](og::DevelopSettings& d) { d.flipHorizontal = true; }},
      {"white balance + exposure", [](og::DevelopSettings& d) { d.temp = 30.0f; d.exposure = 0.7f; }},
      {"tone (contrast, highlights, shadows, whites, blacks)",
       [](og::DevelopSettings& d) {
         d.contrast = 40.0f;
         d.highlights = -30.0f;
         d.shadows = 30.0f;
         d.whites = 10.0f;
         d.blacks = -10.0f;
       }},
      {"tone curve", [](og::DevelopSettings& d) {
         d.curvePoints = 4;
         d.curve[1] = {64.0f, 50.0f};
         d.curve[2] = {192.0f, 210.0f};
         d.curve[3] = {255.0f, 255.0f};
       }},
      {"texture + clarity + dehaze", [](og::DevelopSettings& d) { d.texture = 30.0f; d.clarity = 30.0f; d.dehaze = 30.0f; }},
      {"vibrance + saturation", [](og::DevelopSettings& d) { d.vibrance = 30.0f; d.saturation = 20.0f; }},
      {"noise reduction (luminance + colour)", [](og::DevelopSettings& d) { d.noiseLuminance = 50.0f; d.noiseColor = 50.0f; }},
      {"sharpen (with masking)", [](og::DevelopSettings& d) { d.sharpenAmount = 80.0f; d.sharpenMasking = 30.0f; }},
      {"blur 50", [](og::DevelopSettings& d) { d.blur = 50.0f; }},
      {"vignette + grain", [](og::DevelopSettings& d) { d.vignetteAmount = -40.0f; d.grainAmount = 40.0f; }},
  };
  auto all = [&cases](og::DevelopSettings& d) {
    for (const DevCase& c : cases) c.set(d);
  };
  const double k = og::config::kCm0SlowdownFactor;
  std::ostringstream md;
  md << "\n## Image develop (v0.76)\n\n"
     << "Time of one develop run (`ImageDeveloper::run`, off the audio thread) on a picture-like\n"
     << "image of 128 rows; best of " << repeats << " x 20 runs. CM0 = this machine's time x " << k
     << " (1 since v0.98.2: run on the device). The last column is the share of one CM0 core needed to develop\n"
     << "30 times per second (future modulation, SPEC 11.1); over 100 % means 30 / s is not possible.\n"
     << "Settings whose develop changes nothing are skipped (0 ms).\n\n"
     << "| items | columns | PC ms / run | CM0 ms / run (est.) | CM0 core at 30 / s |\n|---|---|---|---|---|\n";
  for (int cols : {320, 1024}) {
    og::ImageData img;
    img.width = cols;
    img.height = 256;
    img.channels = 3;
    img.pixels.resize(static_cast<size_t>(cols) * 256 * 3);
    for (int y = 0; y < 256; ++y)
      for (int x = 0; x < cols; ++x) {
        float* p = &img.pixels[(static_cast<size_t>(y) * cols + x) * 3];
        p[0] = 0.5f + 0.4f * std::sin(0.031f * x + 0.02f * y);
        p[1] = static_cast<float>(y) / 255.0f;
        p[2] = 0.5f + 0.3f * std::cos(0.017f * x * (1.0f + y / 256.0f));
      }
    og::ImageGrid src;
    src.build(img);
    auto row = [&](const char* name, const std::function<void(og::DevelopSettings&)>& set) {
      og::DevelopSettings d;
      set(d);
      og::ImageDeveloper dev;
      og::ImageGrid out;
      dev.run(src, d, 1, out);
      double best = 1e30;
      for (int r = 0; r < repeats; ++r) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 20; ++i) dev.run(src, d, 1, out);
        best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 20.0);
      }
      char buf[256];
      std::snprintf(buf, sizeof buf, "| %s | %d | %.2f | %.1f | %.0f %% |\n", name, cols, best, best * k,
                    best * k * 30.0 / 10.0);
      md << buf;
    };
    for (const DevCase& c : cases) row(c.name, c.set);
    row("**every item**", all);
  }
  return md.str();
}

// Web PAINT (v0.99.4, SPEC 13.1): what one stroke costs on the device (the
// changed columns into the grid, then the develop when it is not identity)
// and what saving the picture costs (PNG encode, decode, grid build).
// v0.99.8: listing one folder of Samples/ (no index file: every WAV header
// read; the index file read; the index held in memory) and the search by name
// over the whole of Samples/ (folder entries only), on the data folder `dataDir`.
std::string materialSection(const std::string& dataDir, int repeats) {
  namespace fs = std::filesystem;
  std::ostringstream o;
  char buf[320];
  o << "## Material folders (v0.99.8)\n\n";
  o << "Data: `" << dataDir << "`. Times in ms (median of " << repeats << ").\n\n";
  o << "| Folder | Files | Folders | No index (headers read) | Index file | In memory |\n|---|---:|---:|---:|---:|---:|\n";
  auto msSince = [](std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  };
  auto median = [](std::vector<double> v) {
    std::sort(v.begin(), v.end());
    return v.empty() ? 0.0 : v[v.size() / 2];
  };
  std::vector<std::string> subs = {""};
  // Every folder of Samples/ (kMaterialMaxDepth deep), nearest first.
  for (size_t i = 0; i < subs.size() && subs.size() < 64; ++i) {
    const og::MaterialDir d = og::listMaterialDir(dataDir, og::MaterialFolder::Samples, subs[i]);
    for (const std::string& f : d.folders) subs.push_back(subs[i].empty() ? f : subs[i] + "/" + f);
  }
  std::string biggestName;
  size_t biggest = 0;
  for (const std::string& sub : subs) {
    const std::string dirRel = sub.empty() ? std::string("Samples") : "Samples/" + sub;
    std::vector<double> cold, disk, mem;
    og::MaterialListStats st{};
    og::MaterialDir d;
    int headers = 0;
    for (int r = 0; r < repeats; ++r) {
      std::error_code ec;
      fs::remove(og::materialIndexPath(dataDir, dirRel), ec);
      og::forgetMaterialIndex();
      auto t0 = std::chrono::steady_clock::now();
      d = og::listMaterialDir(dataDir, og::MaterialFolder::Samples, sub, &st);
      cold.push_back(msSince(t0));
      headers = st.headersRead;
      og::forgetMaterialIndex();
      t0 = std::chrono::steady_clock::now();
      og::listMaterialDir(dataDir, og::MaterialFolder::Samples, sub, &st);
      disk.push_back(msSince(t0));
      t0 = std::chrono::steady_clock::now();
      og::listMaterialDir(dataDir, og::MaterialFolder::Samples, sub, &st);
      mem.push_back(msSince(t0));
    }
    std::snprintf(buf, sizeof buf, "| %s | %zu | %zu | %.1f (%d) | %.1f | %.2f |\n", dirRel.c_str(), d.files.size(),
                  d.folders.size(), median(cold), headers, median(disk), median(mem));
    o << buf;
    if (d.files.size() > biggest) {
      biggest = d.files.size();
      biggestName = d.files.empty() ? std::string() : d.files.back().name;
    }
  }
  if (!biggestName.empty()) {
    std::vector<double> t;
    og::MaterialFound f;
    for (int r = 0; r < repeats; ++r) {
      const auto t0 = std::chrono::steady_clock::now();
      f = og::findMaterialByName(dataDir, "Samples", biggestName);
      t.push_back(msSince(t0));
    }
    std::snprintf(buf, sizeof buf, "\nSearch by name over Samples/ (`%s`): %.1f ms, %d entries, %zu found%s.\n",
                  biggestName.c_str(), median(t), f.entries, f.rels.size(), f.partial ? " (partial)" : "");
    o << buf;
  }
  return o.str();
}

std::string paintSection(int repeats) {
  using clock = std::chrono::steady_clock;
  auto msSince = [](clock::time_point t0) { return std::chrono::duration<double, std::milli>(clock::now() - t0).count(); };
  std::ostringstream md;
  md << "\n## Web PAINT (v0.99.4)\n\n"
     << "One stroke sent from the browser: the changed rectangle (32 painted columns x 128 rows) goes into\n"
     << "the picture and its grid columns are rebuilt (`ImageGrid::rebuildColumns`, a copy of the last\n"
     << "grid first: the playing one is never changed), against building the whole grid again; then the\n"
     << "develop when the slot's settings are not identity (white balance + exposure, tone curve). Saving:\n"
     << "the PNG written (`encodePaintPng`), and read back and built (`loadImageFile` + `build`). On the\n"
     << "HTTP worker, off the audio thread; best of " << repeats << " x 20 runs, ms.\n\n"
     << "| columns | file | stroke: rect rebuild | stroke: full rebuild | + develop (WB + exposure + curve) | save: PNG encode | read + build | PNG KB |\n"
     << "|---|---|---|---|---|---|---|---|\n";
  for (int cols : {256, 1024}) {
    const og::PaintLayout layout = og::paintLayoutFor(cols, og::kPaintNewAspect);
    std::vector<uint8_t> rgb(static_cast<size_t>(cols) * og::kPaintRows * 3);
    for (int y = 0; y < og::kPaintRows; ++y)
      for (int x = 0; x < cols; ++x) {
        uint8_t* q = &rgb[(static_cast<size_t>(y) * cols + x) * 3];
        q[0] = static_cast<uint8_t>(127 + 120 * std::sin(0.05 * x + 0.03 * y));
        q[1] = static_cast<uint8_t>((x * 7 + y * 3) & 0xFF);
        q[2] = static_cast<uint8_t>(y * 2);
      }
    og::ImageData img;
    og::paintCanvasToImage(layout, rgb.data(), img, 0, cols);
    og::ImageGrid grid;
    grid.build(img);
    const int c0 = cols / 3, c1 = c0 + 32;
    auto best = [&](const std::function<void()>& f) {
      double b = 1e30;
      f();
      for (int r = 0; r < repeats; ++r) {
        const auto t0 = clock::now();
        for (int i = 0; i < 20; ++i) f();
        b = std::min(b, msSince(t0) / 20.0);
      }
      return b;
    };
    const double rectMs = best([&] {
      og::paintCanvasToImage(layout, rgb.data(), img, c0, c1);
      og::ImageGrid g = grid;  // the playing grid is copied, never changed
      g.rebuildColumns(img, c0 * layout.colRepeat, c1 * layout.colRepeat);
    });
    const double fullMs = best([&] {
      og::paintCanvasToImage(layout, rgb.data(), img, 0, cols);
      og::ImageGrid g;
      g.build(img);
    });
    og::DevelopSettings d;
    d.temp = 30.0f;
    d.exposure = 0.7f;
    d.curvePoints = 3;
    d.curve[1] = {128.0f, 170.0f};
    d.curve[2] = {255.0f, 255.0f};
    og::ImageDeveloper dev;
    og::ImageGrid out;
    const double devMs = best([&] { dev.run(grid, d, 1, out); });
    std::vector<uint8_t> png;
    const double encMs = best([&] { og::encodePaintPng(layout, rgb.data(), png); });
    const std::string tmp = (std::filesystem::temp_directory_path() / "og_bench_paint.png").string();
    {
      std::ofstream f(tmp, std::ios::binary);
      f.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    }
    const double readMs = best([&] {
      og::ImageData back;
      std::string err;
      og::loadImageFile(tmp, back, err);
      og::ImageGrid g;
      g.build(back);
    });
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    char buf[256];
    std::snprintf(buf, sizeof buf, "| %d | %d x %d | %.3f | %.3f | %.2f | %.2f | %.2f | %.0f |\n", cols, layout.fileWidth(),
                  layout.fileHeight(), rectMs, fullMs, devMs, encMs, readMs, static_cast<double>(png.size()) / 1024.0);
    md << buf;
  }
  return md.str();
}

// Spectrogram export (SPEC 11.2, v0.77): analysis time per second of sound.
std::string spectrogramSection(int repeats) {
  const double sr = 48000.0, seconds = 4.0;
  std::vector<float> l(static_cast<size_t>(sr * seconds)), r(l.size());
  for (size_t i = 0; i < l.size(); ++i) {
    const double t = static_cast<double>(i) / sr;
    l[i] = static_cast<float>(0.3 * std::sin(2.0 * 3.14159265 * 220.0 * t) + 0.1 * std::sin(2.0 * 3.14159265 * 1375.0 * t * (1.0 + 0.1 * t)));
    r[i] = static_cast<float>(0.2 * std::sin(2.0 * 3.14159265 * 330.0 * t));
  }
  const double k = og::config::kCm0SlowdownFactor;
  std::ostringstream md;
  md << "\n## Spectrogram export (v0.77)\n\n"
     << "Time to analyse 1 s of stereo sound (`analyzeSpectrogram`, off the audio thread, FFT 4096,\n"
     << "Hann window) into a picture of 128 pixel rows; best of " << repeats << ". CM0 = this machine's time x " << k
     << " (1 since v0.98.2: run on the device).\n\n"
     << "| rows | columns per second | PC ms per second of sound | CM0 ms (est.) |\n|---|---|---|---|\n";
  for (int rows : {64, 128}) {
    for (float cps : {50.0f, 100.0f}) {
      og::SpectrogramSettings s;
      s.pitch.rows = rows;
      s.colsPerSecond = cps;
      double best = 1e30;
      for (int rep = 0; rep < repeats; ++rep) {
        og::Spectrogram sp;
        const auto t0 = std::chrono::steady_clock::now();
        og::analyzeSpectrogram(l.data(), r.data(), l.size(), sr, s, sp);
        best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
      }
      char buf[160];
      std::snprintf(buf, sizeof buf, "| %d | %.0f | %.1f | %.0f |\n", rows, cps, best / seconds, best / seconds * k);
      md << buf;
    }
  }
  return md.str();
}

// Recommended voices per mode (v0.98.2, SPEC 19 #109): every synthesis mode
// with its default values on one channel (SPEC 5.5 "推奨最大声数"): the
// voices the estimate allows (estimateVoices(), at most kMaxVoices), then that
// many notes really played: the call in which they all start, and 2 s of
// them sounding (mean, worst), against the period of 128 frames.
std::string recommendedSection(double sr, int repeats) {
  constexpr int kBlock = 128;
  const double periodUs = 1e6 * kBlock / sr;
  std::ostringstream md;
  md << "\n## Recommended voices per mode (v0.98.2)\n\n"
     << "Each synthesis mode with its default values on one channel (no slot, no master FX). \"model\": the voices\n"
     << "`estimateVoices()` allows (budget " << static_cast<int>(og::config::kCpuBudget * 100.0)
     << " % of the period, at most " << og::config::kMaxVoices << "); then that many notes are played at once\n"
     << "and every `process()` call of " << kBlock << " frames (" << static_cast<int>(periodUs)
     << " us) is timed: the call in which they start (\"note on\"), and 2 s of them\n"
     << "sounding (mean, worst; the worst of " << std::min(repeats, 3) << " runs). Pass: every call under 100 % of the period.\n\n"
     << "\"model voices\": what fits while they sound / when they all start in one call (the smaller is used); \"model\n"
     << "us\": the estimate of that many voices sounding and of the call in which they start (margin included).\n\n"
     << "| mode | model voices | model us (steady / note on) | note on us | steady mean us | steady worst us | worst / period |\n"
     << "|---|---|---|---|---|---|---|\n";
  SyntheticImageLoader loader;
  std::vector<float> l(kBlock), r(kBlock);
  for (int m = 0; m < og::kSynthModeCount; ++m) {
    const auto mode = static_cast<og::SynthMode>(m);
    Patch p = withResources(basePatch(1));
    p.channels[0].setMode(mode);
    p.voice.voices = og::config::kMaxVoices;
    og::sanitize(p);
    const og::VoiceEstimate est = og::estimateVoices(p, sr, nullptr);
    const int v = est.voices;
    double noteOn = 0.0, mean = 0.0, worst = 0.0;
    const int reps = std::min(repeats, 3);
    for (int rep = 0; rep < reps; ++rep) {
      og::Engine e;
      e.prepare(sr, kBlock);
      e.setPatch(p, &loader);
      for (int i = 0; i < 20; ++i) e.process(l.data(), r.data(), kBlock);
      e.collectGarbage();
      for (int n = 0; n < v; ++n) e.postEvent(og::Event::noteOn(48 + (n * 7) % 36, 0.8f));
      auto t0 = std::chrono::steady_clock::now();
      e.process(l.data(), r.data(), kBlock);
      noteOn = std::max(noteOn, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count());
      const int blocks = static_cast<int>(2.0 * sr / kBlock);
      double sum = 0.0;
      for (int b = 0; b < blocks; ++b) {
        t0 = std::chrono::steady_clock::now();
        e.process(l.data(), r.data(), kBlock);
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        sum += us;
        worst = std::max(worst, us);
      }
      mean += sum / blocks / reps;
    }
    const double modelUs = (est.idleNs + est.channelNs + v * est.voiceNs) * kBlock / 1000.0;
    const double modelOnUs = modelUs + v * est.noteOnNs / 1000.0;
    char buf[256];
    std::snprintf(buf, sizeof buf, "| %s | %d (%d / %d) | %.0f / %.0f | %.0f | %.0f | %.0f | %.0f %% |\n", og::synthModeName(mode), v,
                  std::min(est.fitSteady, og::config::kMaxVoices), std::min(est.fitOnset, og::config::kMaxVoices), modelUs, modelOnUs,
                  noteOn, mean, worst, 100.0 * std::max(noteOn, worst) / periodUs);
    md << buf;
  }
  return md.str();
}

// Worst process() call (v0.98.0, asked for the device): the factory patches
// with a chord of 4 notes, one process() call timed at a time. The mean says
// how loaded the audio thread is; the worst call decides whether a buffer is
// late. Measured without sound (no audio thread, no other load), so the
// device's real worst case is this plus what the system adds.
std::string blockSection(double sr, int repeats, const std::string& dataDir) {
  namespace fs = std::filesystem;
  std::vector<std::string> files;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(dataDir + "/Patches", ec))
    if (e.path().extension() == ".json") files.push_back(e.path().filename().string());
  std::sort(files.begin(), files.end());
  if (files.empty()) return "";
  const int reps = std::min(repeats, 2);
  std::ostringstream md;
  md << "\n## Worst process() call (v0.98.0)\n\n"
     << "The factory patches (`" << dataDir << "/Patches`) with a chord of 4 notes; every `Engine::process()` call is\n"
     << "timed on its own, for blocks of 128 and 256 frames (2667 / 5333 us at 48 kHz). \"steady\": 2 s after the\n"
     << "chord started (mean, 99th percentile, worst call; the worst of " << reps << " runs). \"note on\": the call in which the\n"
     << "4 notes start. \"switch\": the call in which the same patch, prepared again, is handed over while the chord\n"
     << "sounds. \"morph start\": the call in which a 2 s morph to it starts. No audio thread, nothing else running.\n"
     << "v0.98.2: \"voices\": the patch's VOICES / what the estimate allows; \"model us\": the estimate of the chord's\n"
     << "call (margin x " << og::cost::kModelMargin << " included), to compare with the steady mean.\n\n"
     << "| patch | block | voices | model us | steady mean us | p99 us | worst us | worst / period | note on us | switch us | morph start us |\n"
     << "|---|---|---|---|---|---|---|---|---|---|---|\n";
  og::FileResourceLoader loader(dataDir);
  static const int kChord[4] = {48, 55, 60, 64};
  for (const std::string& f : files) {
    og::Patch p;
    if (!og::loadPatchFile(dataDir + "/Patches/" + f, p).ok) continue;
    for (int block : {128, 256}) {
      double mean = 0.0, p99 = 0.0, worst = 0.0, noteOn = 0.0, sw = 0.0, morph = 0.0;
      for (int rep = 0; rep < reps; ++rep) {
        og::Engine e;
        e.prepare(sr, block);
        std::vector<float> l(static_cast<size_t>(block)), r(static_cast<size_t>(block));
        auto hand = [&](float morphMs) {
          auto* pp = new og::PreparedPatch();
          og::preparePatch(p, *pp, &loader, sr);
          pp->morphMs = morphMs;
          e.setPrepared(pp);
        };
        auto timed = [&] {
          const auto t0 = std::chrono::steady_clock::now();
          e.process(l.data(), r.data(), block);
          return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        };
        hand(0.0f);
        for (int i = 0; i < 20; ++i) e.process(l.data(), r.data(), block);
        for (int n : kChord) e.postEvent(og::Event::noteOn(n, 0.8f));
        noteOn = std::max(noteOn, timed());
        const int blocks = static_cast<int>(2.0 * sr / block);
        std::vector<double> t(static_cast<size_t>(blocks));
        double sum = 0.0;
        for (double& v : t) {
          v = timed();
          sum += v;
        }
        std::sort(t.begin(), t.end());
        mean += sum / blocks / reps;
        p99 = std::max(p99, t[static_cast<size_t>(blocks * 99 / 100)]);
        worst = std::max(worst, t.back());
        hand(0.0f);
        sw = std::max(sw, timed());
        for (int i = 0; i < 10; ++i) e.process(l.data(), r.data(), block);
        e.collectGarbage();
        hand(2000.0f);
        morph = std::max(morph, timed());
        e.collectGarbage();
      }
      const double periodUs = 1e6 * block / sr;
      const og::VoiceEstimate est = og::estimateVoices(p, sr, nullptr);
      const double modelUs = (est.idleNs + est.channelNs + std::min(4, est.voices) * est.voiceNs) * block / 1000.0;
      char buf[320];
      std::snprintf(buf, sizeof buf, "| %s | %d | %d / %d | %.0f | %.0f | %.0f | %.0f | %.0f %% | %.0f | %.0f | %.0f |\n", f.c_str(),
                    block, p.voice.voices, est.fit, modelUs, mean, p99, worst, 100.0 * worst / periodUs, noteOn, sw, morph);
      md << buf;
    }
  }
  return md.str();
}

// v0.98.9.1 (review N3): the worst process() call when a 30 s loop is
// overdubbed again before the background consolidation of the previous
// overdub has finished (and, for reference, after it has). 4 keys VA + lp24
// sound all the time; every call is timed on its own.
// v0.98.9.3 (G3): how far the external clock's beats (here: its clicks) move against the
// time the MIDI clock arrived. A real-time paced audio loop (one block per period, as the
// ALSA thread) and a MIDI thread posting a 240 BPM clock as og::ui::MidiRouter does;
// once with the events at the chunk's start (v0.98.9.2) and once with timestamps.
std::string midiJitterSection(double sr, int block, double seconds) {
  using clk = std::chrono::steady_clock;
  std::ostringstream md;
  md << "\n## External MIDI clock: beat timing against arrival (v0.98.9.3)\n\n"
     << "A " << block << "-frame period at " << static_cast<int>(sr) << " Hz, a 240 BPM clock for " << seconds
     << " s per row; the click of every beat (24 clocks) against the moment its clock arrived.\n\n"
     << "| events | beats | peak-to-peak | std. dev. | mean latency |\n|---|---|---|---|---|\n";
  for (int stamped = 0; stamped < 2; ++stamped) {
    og::Engine e;
    e.prepare(sr, block);
    og::Patch p = og::makeInitPatch();
    for (auto& ch : p.channels) ch.enabled = false;
    e.setPatch(p);
    e.setClickOutput(true);
    og::LooperSettings ls;
    ls.click = og::LooperClick::On;
    ls.clickLevel = 80;
    e.setLooperSettings(ls);
    og::ArpSettings a;
    a.clockSync = true;
    e.setArpSettings(a);
    e.setLoopPanelOpen(true);
    e.setMidiTimestamps(stamped != 0);
    const int64_t total = static_cast<int64_t>(seconds * sr);
    std::vector<float> out(static_cast<size_t>(total + block), 0.0f), r(static_cast<size_t>(block));
    std::vector<double> beatUs;  // arrival of each beat's clock, us after t0
    const clk::time_point t0 = clk::now() + std::chrono::milliseconds(50);
    std::atomic<bool> stop{false};
    std::thread midi([&] {
      const double periodUs = 60e6 / (240.0 * 24.0);
      std::this_thread::sleep_until(t0 + std::chrono::milliseconds(200));
      og::Event st = og::Event::make(og::EventType::MidiStart, 0.0f);
      st.arriveUs = og::Engine::midiStampNow();
      e.postMidiEvent(st);
      for (int j = 0; !stop.load(); ++j) {
        const auto due = t0 + std::chrono::milliseconds(200) +
                         std::chrono::microseconds(static_cast<int64_t>(std::llround(j * periodUs)));
        std::this_thread::sleep_until(due);
        if (stop.load()) break;
        og::Event ck = og::Event::make(og::EventType::MidiClock, 0.0f);
        ck.arriveUs = og::Engine::midiStampNow();
        const auto at = clk::now();
        e.postMidiEvent(ck);
        if (j % 24 == 0) beatUs.push_back(std::chrono::duration<double, std::micro>(at - t0).count());
      }
    });
    for (int64_t pos = 0; pos < total; pos += block) {
      std::this_thread::sleep_until(t0 + std::chrono::microseconds(static_cast<int64_t>(1e6 * pos / sr)));
      e.process(out.data() + pos, r.data(), block);
    }
    stop.store(true);
    midi.join();
    // Click onsets (silence otherwise), against the arrival of their beat's clock.
    std::vector<int64_t> on;
    int quiet = 3000;
    for (int64_t i = 0; i < total; ++i) {
      if (std::fabs(out[static_cast<size_t>(i)]) > 1e-6f) {
        if (quiet >= 3000) on.push_back(i);
        quiet = 0;
      } else {
        ++quiet;
      }
    }
    std::vector<double> d;  // onset - arrival, in samples
    for (int64_t o : on) {
      double best = 1e18;
      for (double u : beatUs) {
        const double diff = static_cast<double>(o) - u * sr / 1e6;
        if (std::fabs(diff) < std::fabs(best)) best = diff;
      }
      if (std::fabs(best) < 0.1 * sr) d.push_back(best);
    }
    if (d.size() > 2) d.erase(d.begin());  // the first beat (the clock tempo settles)
    double mn = 1e18, mx = -1e18, sum = 0.0, sq = 0.0;
    for (double v : d) {
      mn = std::min(mn, v);
      mx = std::max(mx, v);
      sum += v;
    }
    const double mean = d.empty() ? 0.0 : sum / static_cast<double>(d.size());
    for (double v : d) sq += (v - mean) * (v - mean);
    const double sd = d.size() > 1 ? std::sqrt(sq / static_cast<double>(d.size() - 1)) : 0.0;
    const double toMs = 1000.0 / sr;
    char row[256];
    std::snprintf(row, sizeof row, "| %s | %zu | %.0f samples (%.2f ms) | %.1f samples (%.3f ms) | %.2f ms |\n",
                  stamped ? "timestamps (v0.98.9.3)" : "at the chunk's start (v0.98.9.2)", d.size(), mx - mn,
                  (mx - mn) * toMs, sd, sd * toMs, (mean - e.latency()) * toMs);
    md << row;
  }
  md << "\nMean latency: from the clock's arrival to the click's first sample, without the limiter's look-ahead.\n";
  return md.str();
}

std::string looperBurstSection(double sr, int block, int repeats) {
  struct Scenario {
    const char* name;
    double firstMs;  // first OVERDUB length
    double gapMs;    // PLAY between the punch-out and the next punch-in
    int punches;     // OVERDUB passes in all
  };
  static const Scenario kScenarios[] = {
      {"re-OVERDUB 0.5 s after the first punch-in", 300.0, 200.0, 2},
      {"three punch-ins 0.5 s apart", 300.0, 200.0, 3},
      {"UNDO, then re-OVERDUB at once", 300.0, 0.0, -2},
      {"re-OVERDUB 3 s after the first punch-in (reference)", 300.0, 2700.0, 2},
  };
  const double periodUs = 1e6 * block / sr;
  std::ostringstream md;
  md << "\n## Looper: overdubbing a 30 s loop again (v0.98.9.1)\n\n"
     << "A 30 s FREE loop recorded from the microphone input, then OVERDUB punched in and out (FEEDBACK 80 %).\n"
     << "4 keys VA + lp24 sound all the time. Every `Engine::process()` call of " << block << " frames (" << periodUs
     << " us) is timed on its own; \"worst\" is the worst call from the first punch-in to 2 s after the last one\n"
     << "(the worst of " << repeats << " runs).\n\n"
     << "| case | punch-in call us | worst us | worst / period | mean us |\n|---|---|---|---|---|\n";
  for (const Scenario& sc : kScenarios) {
    double punchWorst = 0.0, worst = 0.0, mean = 0.0;
    for (int rep = 0; rep < repeats; ++rep) {
      auto eng = std::make_unique<og::Engine>();
      og::Engine& e = *eng;
      e.prepare(sr, block);
      SyntheticImageLoader loader;
      e.setPatch(withSlot(og::ProcType::Filter), &loader);
      for (int v = 0; v < 4; ++v) e.postEvent(og::Event::noteOn(48 + 3 * v, 0.8f));
      e.ensureLooper();
      og::LooperSettings ls;
      ls.source = og::LooperSource::Mic;
      ls.length = og::LooperLength::Free;
      ls.quantize = og::LooperQuantize::Off;
      ls.feedback = 80;
      e.setLooperSettings(ls);
      std::vector<float> l(static_cast<size_t>(block)), r(static_cast<size_t>(block)), mic(static_cast<size_t>(block));
      int64_t pos = 0;
      double sum = 0.0;
      int calls = 0;
      bool timing = false;
      auto run = [&](double ms) {
        const int64_t end = pos + static_cast<int64_t>(ms * sr / 1000.0);
        double first = 0.0;
        bool firstDone = false;
        while (pos < end) {
          for (int i = 0; i < block; ++i) mic[static_cast<size_t>(i)] = 0.25f * std::sin(0.031f * static_cast<float>(pos + i));
          const auto t0 = std::chrono::steady_clock::now();
          e.process(l.data(), r.data(), block, mic.data());
          const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
          if (!firstDone) {
            first = us;
            firstDone = true;
          }
          if (timing) {
            worst = std::max(worst, us);
            sum += us;
            ++calls;
          }
          pos += block;
        }
        return first;
      };
      e.looperCommand(og::LooperCommand::Trigger);  // Empty -> Rec (FREE: 30 s at most)
      run(30500.0);                                 // the 30 s limit ends the take: PLAY
      run(1000.0);                                  // waveform overview done
      timing = true;
      e.looperCommand(og::LooperCommand::Trigger);  // PLAY -> OVERDUB
      punchWorst = std::max(punchWorst, run(sc.firstMs));
      if (sc.punches < 0) {
        e.looperCommand(og::LooperCommand::Undo);  // OVERDUB -> PLAY (undone)
        run(20.0);
        e.looperCommand(og::LooperCommand::Trigger);
        punchWorst = std::max(punchWorst, run(sc.firstMs));
      } else {
        for (int p = 1; p < sc.punches; ++p) {
          e.looperCommand(og::LooperCommand::Trigger);  // OVERDUB -> PLAY
          run(sc.gapMs);
          e.looperCommand(og::LooperCommand::Trigger);  // PLAY -> OVERDUB again
          punchWorst = std::max(punchWorst, run(sc.firstMs));
        }
      }
      e.looperCommand(og::LooperCommand::Trigger);
      run(2000.0);
      mean += sum / std::max(1, calls) / repeats;
    }
    char buf[256];
    std::snprintf(buf, sizeof buf, "| %s | %.0f | %.0f | %.0f %% | %.1f |\n", sc.name, punchWorst, worst, 100.0 * worst / periodUs,
                  mean);
    md << buf;
  }
  return md.str();
}

// Everything after this line in the --out file is hand-written and kept.
const char* const kManualMarker = "<!-- manual: kept by og_bench --out -->";

int main(int argc, char** argv) {
  double seconds = 10.0, sr = 48000.0;
  int repeats = 5, block = 128;
  bool calibrate = false;
  std::string outPath, only, dataDir = "build/data";  // v0.98.0: --data (the device keeps it in ~/ORIGENESIS)
  bool tableOnly = false;  // v0.98.8.6: the cases' table only (a before / after of a few cases on the device)
  bool looperBurst = false;  // v0.98.9.1: only the looper's re-OVERDUB worst-call table
  bool midiJitter = false;   // v0.98.9.3: only the external clock's beat timing table
  bool paintOnly = false;    // v0.99.4: only the Web PAINT table
  bool materialOnly = false; // v0.99.8: only the material folders' table (on --data)
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto val = [&]() -> std::string {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "missing value for %s\n", a.c_str());
        std::exit(2);
      }
      return argv[++i];
    };
    if (a == "--seconds") seconds = std::atof(val().c_str());
    else if (a == "--repeats") repeats = std::max(1, std::atoi(val().c_str()));
    else if (a == "--block") block = std::max(1, std::atoi(val().c_str()));
    else if (a == "--sr") sr = std::atof(val().c_str());
    else if (a == "--out") outPath = val();
    else if (a == "--calibrate") calibrate = true;
    else if (a == "--data") dataDir = val();
    else if (a == "--only") only = val();  // v0.96.2: the cases whose name contains this (a quick look, not for the table)
    else if (a == "--table-only") tableOnly = true;
    else if (a == "--looper-burst") looperBurst = true;
    else if (a == "--midi-jitter") midiJitter = true;
    else if (a == "--paint") paintOnly = true;
    else if (a == "--material") materialOnly = true;
    else {
      std::fprintf(stderr, "usage: og_bench [--seconds s] [--repeats n] [--block n] [--sr hz] [--out f.md] [--only TEXT] [--table-only] [--looper-burst] [--midi-jitter] [--paint] [--material --data DIR]\n");
      return 2;
    }
  }

  if (calibrate) return runCalibration(sr, block, seconds, repeats, only, dataDir);
  if (looperBurst) {
    std::fputs(looperBurstSection(sr, block, repeats).c_str(), stdout);
    return 0;
  }
  if (midiJitter) {
    std::fputs(midiJitterSection(sr, block, seconds).c_str(), stdout);
    return 0;
  }
  if (paintOnly) {
    std::fputs(paintSection(repeats).c_str(), stdout);
    return 0;
  }
  if (materialOnly) {
    std::fputs(materialSection(dataDir, repeats).c_str(), stdout);
    return 0;
  }

  std::vector<Case> cases;
  using og::ProcType;
  cases.push_back({"engine idle (no voice)", 0, [] { return basePatch(1); }});
  cases.push_back({"VA saw", 1, [] { return va(); }});
  cases.push_back({"VA pulse + tri, double", 1, [] {
                     return va([](og::ChannelPatch& c) {
                       c.setParam("main_wave", 1);
                       c.setParam("mod_wave", 2);
                       c.setParam("config", 1);
                     });
                   }});
  // v0.96: SHAPE away from 50 % (the phase warp with its BLAMP corners).
  cases.push_back({"VA saw, SHAPE 30 %", 1, [] { return va([](og::ChannelPatch& c) { c.setParam("main_pw", 0.3f); }); }});
  cases.push_back({"VA sine, SHAPE 15 %", 1, [] {
                     return va([](og::ChannelPatch& c) {
                       c.setParam("main_wave", 3);
                       c.setParam("main_pw", 0.15f);
                     });
                   }});
  cases.push_back({"VA saw, hard sync", 1, [] {
                     return va([](og::ChannelPatch& c) {
                       c.setParam("sync", 1);
                       c.setParam("mod_ratio", 0.5f);
                     });
                   }});
  cases.push_back({"VA saw, FM config", 1,
                   [] { return va([](og::ChannelPatch& c) { c.setParam("config", 2); }); }});
  cases.push_back({"VA saw, unison 7", 1,
                   [] { return va([](og::ChannelPatch& c) { c.setParam("unison", 7); }); }});
  cases.push_back({"FM 4 ops (algo 1), sine", 1, [] { return fm(0, 0.0f); }});
  cases.push_back({"FM 6 ops (algo 15), sine", 1, [] { return fm(14, 0.0f); }});
  cases.push_back({"FM 6 ops (algo 15), morph 0.4", 1, [] { return fm(14, 0.4f); }});
  cases.push_back({"Wavetable (frame blend)", 1, [] { return modeOne(og::SynthMode::Wavetable); }});
  cases.push_back({"Sampler (loop, crossfade)", 1, [] { return modeOne(og::SynthMode::Sampler); }});
  cases.push_back({"Sampler (loop, stereo sample)", 1, [] {
                     Patch p = modeOne(og::SynthMode::Sampler);
                     p.samples[0].set("stereo.wav");
                     return p;
                   }});
  cases.push_back({"Tape (wow/flutter/tone/hiss)", 1, [] { return modeOne(og::SynthMode::Tape); }});
  cases.push_back({"Tape, stereo sample", 1, [] {
                     Patch p = modeOne(og::SynthMode::Tape);
                     p.samples[0].set("stereo.wav");
                     return p;
                   }});
  cases.push_back({"Granular (60/s x 200 ms)", 1, [] { return modeOne(og::SynthMode::Granular); }});
  cases.push_back({"Granular (200/s x 500 ms, 32 grains)", 1, [] {
                     Patch p = modeOne(og::SynthMode::Granular);
                     p.channels[0].setParam("density", 200.0f);
                     p.channels[0].setParam("size_ms", 500.0f);
                     return p;
                   }});
  cases.push_back({"VOICE (vowel a, vibrato)", 1, [] { return modeOne(og::SynthMode::Voice); }});
  // v0.96.1 VECTOR: all four corners (the centre), one corner, SHAPE on all, with the path.
  cases.push_back({"VECTOR centre (4 corners)", 1, [] { return modeOne(og::SynthMode::Vector); }});
  cases.push_back({"VECTOR at corner A (1 corner)", 1, [] {
                     Patch p = modeOne(og::SynthMode::Vector);
                     p.channels[0].setParam("x", -1.0f);
                     p.channels[0].setParam("y", 1.0f);
                     return p;
                   }});
  cases.push_back({"VECTOR centre, SHAPE 30 % on 4 corners", 1, [] {
                     Patch p = modeOne(og::SynthMode::Vector);
                     for (const char* k : {"a_shape", "b_shape", "c_shape", "d_shape"}) p.channels[0].setParam(k, 0.3f);
                     return p;
                   }});
  cases.push_back({"VECTOR path (4 points, loop)", 1, [] {
                     Patch p = modeOne(og::SynthMode::Vector);
                     p.channels[0].setParam("path", 1.0f);
                     return p;
                   }});
  // v0.96.2 WEST (2x oversampling + ADAA): the fold off and full with all six stages, the MOD OSC in use.
  auto west = [](float fold, float stages, float fm, float am) {
    Patch p = modeOne(og::SynthMode::West);
    p.channels[0].setParam("fold", fold);
    p.channels[0].setParam("stages", stages);
    p.channels[0].setParam("fm", fm);
    p.channels[0].setParam("am", am);
    return p;
  };
  cases.push_back({"WEST default (FOLD 0.35, 4 stages)", 1, [west] { return west(0.35f, 4.0f, 0.0f, 0.0f); }});
  cases.push_back({"WEST FOLD 0", 1, [west] { return west(0.0f, 4.0f, 0.0f, 0.0f); }});
  cases.push_back({"WEST FOLD 1, 6 stages", 1, [west] { return west(1.0f, 6.0f, 0.0f, 0.0f); }});
  cases.push_back({"WEST FOLD 1, 6 stages, FM 0.5 + AM 0.5", 1, [west] { return west(1.0f, 6.0f, 0.5f, 0.5f); }});
  cases.push_back({"WEST saw (SHAPE 1), FOLD 1, 6 stages, FM + AM", 1, [west] {
                     Patch p = west(1.0f, 6.0f, 0.5f, 0.5f);
                     p.channels[0].setParam("shape", 1.0f);
                     return p;
                   }});
  // v0.96.3 MODAL: the number of resonances (stereo, SPACE 0.3 as default; mono), the exciters.
  auto modal = [](float modes, float space, float exciter) {
    Patch p = modeOne(og::SynthMode::Modal);
    p.channels[0].setParam("modes", modes);
    p.channels[0].setParam("space", space);
    p.channels[0].setParam("exciter", exciter);
    p.channels[0].setParam("material", 0.0f);  // STRING: every resonance of a low note is in the band
    p.channels[0].setParam("decay_ms", 20000.0f);
    return p;
  };
  cases.push_back({"MODAL 8 modes, mallet", 1, [modal] { return modal(0.0f, 0.3f, 0.0f); }});
  cases.push_back({"MODAL 16 modes, mallet (default)", 1, [modal] { return modal(1.0f, 0.3f, 0.0f); }});
  cases.push_back({"MODAL 24 modes, mallet", 1, [modal] { return modal(2.0f, 0.3f, 0.0f); }});
  cases.push_back({"MODAL 32 modes, mallet", 1, [modal] { return modal(3.0f, 0.3f, 0.0f); }});
  cases.push_back({"MODAL 16 modes, mono (SPACE 0)", 1, [modal] { return modal(1.0f, 0.0f, 0.0f); }});
  cases.push_back({"MODAL 32 modes, mono (SPACE 0)", 1, [modal] { return modal(3.0f, 0.0f, 0.0f); }});
  cases.push_back({"MODAL 16 modes, noise", 1, [modal] { return modal(1.0f, 0.3f, 1.0f); }});
  cases.push_back({"MODAL 16 modes, bow", 1, [modal] { return modal(1.0f, 0.3f, 2.0f); }});
  cases.push_back({"MODAL 32 modes, bow", 1, [modal] { return modal(3.0f, 0.3f, 2.0f); }});
  // v0.99.18: PIANO (a stiff string; its ratios are worked out only when the key or STRUCTURE changes).
  cases.push_back({"MODAL 32 modes, mallet, PIANO", 1, [modal] {
                     Patch p = modal(3.0f, 0.3f, 0.0f);
                     p.channels[0].setParam("material", 7.0f);
                     return p;
                   }});
  // v0.96.4 VOCODER: the stage runs once per channel (BANDS), the carriers per voice.
  // The microphone is silent here: the filters do the same work.
  auto vocoder = [](float bands, float unison) {
    Patch p = modeOne(og::SynthMode::Vocoder);
    p.channels[0].setParam("bands", bands);
    p.channels[0].setParam("unison", unison);
    p.channels[0].setParam("gate", 0.0f);
    return p;
  };
  cases.push_back({"VOCODER 8 bands, 1 voice", 1, [vocoder] { return vocoder(0.0f, 1.0f); }});
  cases.push_back({"VOCODER 12 bands, 1 voice", 1, [vocoder] { return vocoder(1.0f, 1.0f); }});
  cases.push_back({"VOCODER 16 bands, 1 voice (default)", 1, [vocoder] { return vocoder(2.0f, 1.0f); }});
  cases.push_back({"VOCODER 20 bands, 1 voice", 1, [vocoder] { return vocoder(3.0f, 1.0f); }});
  cases.push_back({"VOCODER 16 bands, 4 voices", 4, [vocoder] { return vocoder(2.0f, 1.0f); }});
  cases.push_back({"VOCODER 16 bands, 8 voices", 8, [vocoder] { return vocoder(2.0f, 1.0f); }});
  cases.push_back({"VOCODER 20 bands, 8 voices", 8, [vocoder] { return vocoder(3.0f, 1.0f); }});
  cases.push_back({"VOCODER 16 bands, 8 voices, UNISON 4", 8, [vocoder] { return vocoder(2.0f, 4.0f); }});
  cases.push_back({"VOCODER 16 bands, 8 voices, Filter in SLOT 1 (once)", 8, [vocoder] {
                     Patch p = vocoder(2.0f, 1.0f);
                     p.channels[0].slots[0].setType(og::ProcType::Filter);
                     return p;
                   }});
  cases.push_back({"VOCODER 16 bands listening to CH B (VA saw), 4 voices", 4, [vocoder] {
                     Patch p = vocoder(2.0f, 1.0f);
                     p.channels[0].setParam("source", 3.0f);
                     p.channels[1].enabled = true;
                     p.channels[1].setMode(og::SynthMode::VA);
                     return p;
                   }});
  // GRAND: the strings per voice, the soundboard once per channel. The keys (C3 upward) are held
  // from the start of the run, so the time is the mean over the notes as they ring down.
  auto grand = [] { return modeOne(og::SynthMode::Grand); };
  cases.push_back({"GRAND, 1 voice", 1, grand});
  cases.push_back({"GRAND, 4 voices", 4, grand});
  cases.push_back({"GRAND, 8 voices", 8, grand});
  cases.push_back({"GRAND, 8 voices, Filter in SLOT 1 (once, stereo)", 8, [grand] {
                     Patch p = grand();
                     p.channels[0].slots[0].setType(og::ProcType::Filter);
                     return p;
                   }});
  cases.push_back({"VOICE (breath 0.5, jitter 1, vowel LFO)", 1, [] {
                     Patch p = withLfos(modeOne(og::SynthMode::Voice));
                     p.channels[0].setParam("breath", 0.5f);
                     p.channels[0].setParam("jitter", 1.0f);
                     return p;
                   }});
  // v0.80: lyrics. A held note ends on its vowel; the ARP at 1/32, 240 BPM
  // starts a syllable every 31 ms, so the voice is mostly in consonants
  // (closure, burst, frication noise).
  cases.push_back({"VOICE lyrics (held note, vowel)", 1, [] {
                     Patch p = modeOne(og::SynthMode::Voice);
                     p.lyrics.setText("ka");
                     og::sanitize(p);
                     return p;
                   }});
  auto fastArp = [](og::Engine& e) {
    og::ArpSettings s;
    s.on = true;
    s.rate = og::ArpRate::Q32;
    e.setArpSettings(s);
    e.postEvent(og::Event::make(og::EventType::Tempo, 240.0f));
  };
  {
    Case c{"VOICE no lyrics, ARP 1/32 240 BPM (reference)", 1, [] { return modeOne(og::SynthMode::Voice); }};
    c.setup = fastArp;
    cases.push_back(c);
  }
  {
    Case c{"VOICE lyrics, ARP 1/32 240 BPM (consonants)", 1, [] {
             Patch p = modeOne(og::SynthMode::Voice);
             p.lyrics.setText("sa shi tsu chi ka");
             og::sanitize(p);
             return p;
           }};
    c.setup = fastArp;
    cases.push_back(c);
  }
  for (int m = 0; m < og::kSynthModeCount; ++m) {
    const auto mode = static_cast<og::SynthMode>(m);
    if (og::modeOps(mode).implemented) continue;
    cases.push_back({std::string("mode ") + og::synthModeName(mode) + " (placeholder)", 1, [mode] {
                       Patch p = basePatch(1);
                       p.channels[0].setMode(mode);
                       return p;
                     }});
  }
  cases.push_back({"VA saw + filter lp12", 1, [] {
                     Patch p = withSlot(ProcType::Filter);
                     p.channels[0].setSlotParam(0, "filter_type", 0);
                     return p;
                   }});
  cases.push_back({"VA saw + filter lp24", 1, [] { return withSlot(ProcType::Filter); }});
  cases.push_back({"VA saw + filter ladder24", 1, [] {
                     Patch p = withSlot(ProcType::Filter);
                     p.channels[0].setSlotParam(0, "filter_type", 8);
                     return p;
                   }});
  cases.push_back({"VA saw + comb", 1, [] { return withSlot(ProcType::Comb); }});
  cases.push_back({"VA saw + formant", 1, [] { return withSlot(ProcType::Formant); }});
  cases.push_back({"VA saw + ring", 1, [] { return withSlot(ProcType::Ring); }});
  cases.push_back({"VA saw + shaper", 1, [] { return withSlot(ProcType::Shaper); }});
  cases.push_back({"VA saw + lp24 + 4 LFOs", 1, [] { return withLfos(withSlot(ProcType::Filter)); }});
  cases.push_back({"3 ch VA + lp24 + 16 env + 16 slots", 1, [] {
                     Patch p = basePatch(3);
                     for (auto& c : p.channels) c.slots[0].setType(ProcType::Filter);
                     return modeHeavy(p);
                   }});
  cases.push_back({"16 voices x 3 ch VA + lp24 + 16 env + 16 slots", og::config::kMaxVoices, [] {
                     Patch p = basePatch(3);
                     for (auto& c : p.channels) c.slots[0].setType(ProcType::Filter);
                     return modeHeavy(p);
                   }});
  for (int m = 0; m < og::kSynthModeCount; ++m) {
    const auto mode = static_cast<og::SynthMode>(m);
    if (!og::modeOps(mode).implemented) continue;
    cases.push_back({std::string("3 ch ") + og::synthModeName(mode) + " + lp24 + 16 env + 16 slots", 3,
                     [mode] { return modeReference(mode); }, m});
  }
  cases.push_back({"mix: VA + FM + Granular", 3, [] {
                     Patch p = withResources(basePatch(3));
                     typical(p.channels[0], og::SynthMode::VA);
                     typical(p.channels[1], og::SynthMode::FM);
                     typical(p.channels[2], og::SynthMode::Granular);
                     return p;
                   }});
  cases.push_back({"mix: Additive 64 + Sampler + Tape", 3, [] {
                     Patch p = withResources(basePatch(3));
                     p.channels[0].setMode(og::SynthMode::Additive);
                     p.channels[0].setParam("partials", 64);
                     typical(p.channels[1], og::SynthMode::Sampler);
                     typical(p.channels[2], og::SynthMode::Tape);
                     return p;
                   }});
  cases.push_back({"VA + Image Filter 48 bands (per channel)", 1, [] {
                     Patch p = withResources(basePatch(1));
                     p.channels[0].slots[0].setType(og::ProcType::ImageFilter);
                     return p;
                   }});
  // v0.99.7: SOURCE CURVE, a still line (gains worked out once) and a line
  // moved all the time (a mono LFO on SHIFT: gains worked out every period).
  auto curvePatch = [](bool lfo) {
    Patch p = withResources(basePatch(1));
    og::ProcSlotPatch& s = p.channels[0].slots[0];
    s.setType(og::ProcType::ImageFilter);
    p.channels[0].setSlotParam(0, "source", 1.0f);
    s.curve.numPoints = 4;
    s.curve.points[0] = {0.0f, -6.0f};
    s.curve.points[1] = {0.4f, 6.0f};
    s.curve.points[2] = {0.7f, -12.0f};
    s.curve.points[3] = {1.0f, 0.0f};
    if (lfo) {
      p.lfos[0].poly = false;
      p.lfos[0].rateHz = 2.0f;
      p.matrix[0].source = og::ModSource::Lfo1;
      p.matrix[0].dest = og::ModDest::ASlot1P3;
      p.matrix[0].amount = 0.5f;
    }
    return p;
  };
  cases.push_back({"VA + Image Filter CURVE 48 bands (per channel)", 1, [curvePatch] { return curvePatch(false); }});
  cases.push_back({"VA + Image Filter CURVE, LFO on SHIFT (per channel)", 1, [curvePatch] { return curvePatch(true); }});
  // v0.6 master FX: one unit at mix 0.5 on top of "VA saw" (paid once).
  for (int t = 0; t < og::kFxCount; ++t) {
    const og::FxType ft = static_cast<og::FxType>(t);
    cases.push_back({std::string("FX ") + og::fxName(ft) + " (mix 0.5) + VA saw", 1, [ft] {
                       Patch p = va();
                       p.fx.units[static_cast<size_t>(ft)].params[static_cast<size_t>(og::fxMixIndex(ft))] = 0.5f;
                       return p;
                     }});
  }
  // v0.98.3.1: the device's speaker path ((L + R) / 2, +3 dB, its limiter;
  // with the SPEAKER EQ) on top of "VA saw" (paid once).
  {
    Case c{"Speaker path + VA saw", 1, [] { return va(); }};
    c.setup = [](og::Engine& e) { e.setSpeakerOutput(true); };
    cases.push_back(c);
    Case d{"Speaker path with SPEAKER EQ + VA saw", 1, [] { return va(); }};
    d.setup = [](og::Engine& e) {
      e.setSpeakerOutput(true);
      e.setSpeakerEq(true);
    };
    cases.push_back(d);
  }
  // v0.5 performance tools: 4 held keys, VA saw + LP24.
  auto perf = [](const char* name, std::function<void(og::Engine&)> setup) {
    Case c{name, 4, [] { return withSlot(og::ProcType::Filter); }};
    c.setup = std::move(setup);
    return c;
  };
  cases.push_back(perf("4 keys VA + lp24 (no ARP / GLITCH)", nullptr));
  cases.push_back(perf("4 keys VA + lp24, ARP up 1/32, gate 80", [](og::Engine& e) {
    og::ArpSettings a;
    a.on = true;
    a.rate = og::ArpRate::Q32;
    e.setArpSettings(a);
  }));
  cases.push_back(perf("4 keys VA + lp24, ARP 1/32 + ARP glitch random 100 %", [](og::Engine& e) {
    og::ArpSettings a;
    a.on = true;
    a.rate = og::ArpRate::Q32;
    e.setArpSettings(a);
    og::GlitchSettings g;
    g.on = true;
    g.prob = 100;
    g.buffer = og::GlitchBuffer::Off;
    g.chaos = og::GlitchChaos::Off;
    g.arp = og::ArpGlitch::Random;
    e.setGlitchSettings(g);
  }));
  cases.push_back(perf("4 keys VA + lp24, GLITCH buffer 100 % (1/32T)", [](og::Engine& e) {
    og::GlitchSettings g;
    g.on = true;
    g.prob = 100;
    g.rate = og::GlitchRate::Q32T;
    g.chaos = og::GlitchChaos::Off;
    e.setGlitchSettings(g);
  }));
  cases.push_back(perf("4 keys VA + lp24, GLITCH Chaos wild 100 % (1/32T)", [](og::Engine& e) {
    og::GlitchSettings g;
    g.on = true;
    g.prob = 100;
    g.rate = og::GlitchRate::Q32T;
    g.buffer = og::GlitchBuffer::Off;
    g.chaos = og::GlitchChaos::Wild;
    g.amount = 100;
    e.setGlitchSettings(g);
  }));
  // v0.98.5: the Tape Stop reading all the time (pressed for 1 s, let go for
  // 1 s, STOP / START 4 s: it never reaches the silent stop); idle it only
  // writes its ring buffer (the "no ARP / GLITCH" case above includes that).
  auto tape = [&](const char* name, og::TapeStopMode mode) {
    Case c = perf(name, [mode](og::Engine& e) {
      og::TapeStopSettings s;
      s.mode = mode;
      s.stopMs = 4000;
      s.startMs = 4000;
      e.setTapeStopSettings(s);
    });
    c.tick = [](og::Engine& e, int64_t pos) {
      const int64_t sec = 48000;
      static int64_t last = -1;
      const int64_t k = pos / sec;
      if (pos == 0) last = -1;  // a new run
      if (k != last) {
        e.postEvent(og::Event::make(og::EventType::TapeStop, k % 2 == 0 ? 1.0f : 0.0f));
        last = k;
      }
    };
    return c;
  };
  cases.push_back(tape("4 keys VA + lp24, Tape Stop STOP reading (v0.98.5)", og::TapeStopMode::Stop));
  cases.push_back(tape("4 keys VA + lp24, Tape Stop SPINBACK reading + low-pass (v0.98.5)", og::TapeStopMode::Spinback));
  // v0.98.9: the Looper playing a recorded 1 s stereo loop, and overdubbing on
  // top of it (FEEDBACK 80 %); buffer allocated in setup, never in process().
  auto looper = [&](const char* name, bool overdub) {
    return perf(name, [overdub, sr, block](og::Engine& e) {
      e.ensureLooper();
      og::LooperSettings ls;
      ls.source = og::LooperSource::Mic;
      ls.length = og::LooperLength::Free;
      ls.quantize = og::LooperQuantize::Off;
      ls.feedback = 80;
      ls.level = 100;
      e.setLooperSettings(ls);
      e.looperCommand(og::LooperCommand::Trigger);  // Empty -> Rec
      std::vector<float> wl(static_cast<size_t>(block)), wr(static_cast<size_t>(block)), mic(static_cast<size_t>(block), 0.25f);
      const int total = static_cast<int>(sr);
      for (int f = 0; f < total; f += block) {
        for (int i = 0; i < block; ++i) mic[static_cast<size_t>(i)] = 0.25f * std::sin(0.05f * static_cast<float>(f + i));
        e.process(wl.data(), wr.data(), block, mic.data());
      }
      ls.source = og::LooperSource::Synth;
      e.setLooperSettings(ls);
      e.looperCommand(og::LooperCommand::Trigger);  // Rec -> Play
      for (int w = 0; w < 20; ++w) e.process(wl.data(), wr.data(), block);  // finish one-time waveform scan
      if (overdub) {
        e.looperCommand(og::LooperCommand::Trigger);  // Play -> Overdub
        e.process(wl.data(), wr.data(), block);
      }
    });
  };
  cases.push_back(looper("4 keys VA + lp24, Looper PLAY (v0.98.9)", false));
  cases.push_back(looper("4 keys VA + lp24, Looper OVERDUB (v0.98.9)", true));
  // v0.98.9.2: preroll active while EMPTY (QUANTIZE = BEAT), and CLICK = ON with clickLimiter_ running.
  cases.push_back(perf("4 keys VA + lp24, Looper preroll (EMPTY, QUANTIZE BEAT, v0.98.9.2)", [](og::Engine& e) {
    e.ensureLooper();
    og::LooperSettings ls;
    ls.quantize = og::LooperQuantize::Beat;
    e.setLooperSettings(ls);
  }));
  cases.push_back(perf("4 keys VA + lp24, Looper PLAY + CLICK ON (v0.98.9.2)", [sr, block](og::Engine& e) {
    e.ensureLooper();
    e.setClickOutput(true);
    og::LooperSettings ls;
    ls.source = og::LooperSource::Mic;
    ls.length = og::LooperLength::Free;
    ls.quantize = og::LooperQuantize::Beat;
    ls.click = og::LooperClick::On;
    ls.clickLevel = 50;
    ls.feedback = 80;
    ls.level = 100;
    e.setLooperSettings(ls);
    e.looperCommand(og::LooperCommand::Trigger);
    std::vector<float> wl(static_cast<size_t>(block)), wr(static_cast<size_t>(block)), mic(static_cast<size_t>(block), 0.25f);
    const int total = static_cast<int>(sr);
    for (int f = 0; f < total; f += block) {
      for (int i = 0; i < block; ++i) mic[static_cast<size_t>(i)] = 0.25f * std::sin(0.05f * static_cast<float>(f + i));
      e.process(wl.data(), wr.data(), block, mic.data());
    }
    ls.source = og::LooperSource::Synth;
    e.setLooperSettings(ls);
    e.looperCommand(og::LooperCommand::Trigger);
    for (int w = 0; w < 20; ++w) e.process(wl.data(), wr.data(), block);
  }));
  cases.push_back({"16 voices x 3 ch FM 6 ops", og::config::kMaxVoices, [] {
                     Patch p = fm(14, 0.4f);
                     p.channels[1] = p.channels[0];
                     p.channels[2] = p.channels[0];
                     p.channels[1].transpose = 7;
                     p.channels[2].transpose = 12;
                     return p;
                   }});

  if (!only.empty())
    cases.erase(std::remove_if(cases.begin(), cases.end(), [&](const auto& c) { return std::string(c.name).find(only) == std::string::npos; }),
                cases.end());

  // Repeats are interleaved over the cases (round robin) and the best run of
  // each case is kept, so a slow period of the machine does not bias one
  // case.
  std::vector<Result> results(cases.size());
  for (Result& r : results) r.nsPerSample = 1e30;
  for (int rep = 0; rep < repeats; ++rep) {
    for (size_t i = 0; i < cases.size(); ++i) {
      const Result r = runOnce(cases[i], sr, block, seconds);
      if (r.nsPerSample < results[i].nsPerSample) results[i] = r;
    }
    std::fprintf(stderr, "  round %d / %d\n", rep + 1, repeats);
  }
  const double idleNs = results[0].nsPerSample;
  const double samplePeriodNs = 1e9 / sr;
  const double k = og::config::kCm0SlowdownFactor;

  std::ostringstream md;
  md << "# og_bench results\n\n";
  md << "- " << og::config::kProductName << " v" << og::config::kVersion << "\n";
  md << "- CPU: " << cpuModel() << "\n";
#if defined(__clang__)
  md << "- Compiler: clang " << __clang_major__ << "." << __clang_minor__ << "\n";
#elif defined(__GNUC__)
  md << "- Compiler: gcc " << __GNUC__ << "." << __GNUC_MINOR__ << "\n";
#endif
  md << "- Sample rate " << sr << " Hz, block " << block << " frames, " << seconds
     << " s per run, best of " << repeats << " (interleaved)\n";
  md << "- CM0 columns: this machine's time x " << k
     << " (`kCm0SlowdownFactor` in engine/config.h; 1 since v0.98.2, the device's own costs), budget "
     << static_cast<int>(og::config::kCpuBudget * 100) << " %\n\n";
  md << "| case | voices | ns / sample | x realtime | ns / sample / voice | CM0 load / voice | "
        "CM0 max voices |\n";
  md << "|---|---|---|---|---|---|---|\n";
  char buf[512];
  for (size_t i = 0; i < cases.size(); ++i) {
    const Result& r = results[i];
    const int v = cases[i].voices;
    if (v == 0) {
      std::snprintf(buf, sizeof buf, "| %s | 0 | %.1f | %.0f | - | idle %.2f %% | - |\n",
                    cases[i].name.c_str(), r.nsPerSample, r.realtime,
                    100.0 * idleNs * k / samplePeriodNs);
    } else {
      const double perVoice = std::max(0.0, (r.nsPerSample - idleNs) / v);
      const double load = perVoice * k / samplePeriodNs;     // fraction per voice
      const double idleLoad = idleNs * k / samplePeriodNs;
      int maxV = load > 0.0 ? static_cast<int>((og::config::kCpuBudget - idleLoad) / load) : 999;
      maxV = std::max(0, maxV);
      std::snprintf(buf, sizeof buf, "| %s | %d | %.1f | %.0f | %.1f | %.2f %% | %d%s |\n",
                    cases[i].name.c_str(), v, r.nsPerSample, r.realtime, perVoice, 100.0 * load,
                    std::min(maxV, og::config::kMaxVoices),
                    maxV >= og::config::kMaxVoices ? " (cap)" : "");
    }
    md << buf;
  }
  if (tableOnly) {  // v0.98.8.6
    std::fputs(md.str().c_str(), stdout);
    return 0;
  }
  // Voice limit model (SPEC 19 decision 10): estimated vs measured cost.
  md << "\n## Voice limit model\n\n"
     << "Since v0.4 the voice count of a patch comes from the summed CPU cost of its channels\n"
     << "(`estimateVoices()`, coefficients from `og_bench --calibrate`, see `engine/core/cpu_cost.h`).\n"
     << "The table compares the model with the measurement (per voice, ns per sample on this machine)\n"
     << "and shows the voice count the model gives at 48 kHz (since v0.98.2 the coefficients are the\n"
     << "CardputerZero's, governor performance: the comparison holds when og_bench runs on the device).\n"
     << "The estimate includes the safety margin `kModelMargin` (x1.15), so \"error\" around\n"
     << "+15 % means the model itself matched the measurement.\n\n"
     << "| case | estimated ns / voice | measured ns / voice | error | voices (model) |\n"
     << "|---|---|---|---|---|\n";
  std::ostringstream chanRows;
  size_t vaIdx = cases.size();
  for (size_t i = 0; i < cases.size(); ++i)
    if (cases[i].name == "VA saw") vaIdx = i;
  for (size_t i = 0; i < cases.size(); ++i) {
    if (cases[i].voices == 0) continue;
    // With the resources the engine loads (mono / stereo samples count apart).
    og::PreparedPatch pp;
    SyntheticImageLoader loader;
    og::preparePatch(cases[i].make(), pp, &loader, sr);
    const og::VoiceEstimate est = og::estimateVoices(pp.patch, sr, &pp.res);
    const float fxNs = og::MasterFx::cpuCost(pp.patch.fx);
    if (fxNs > 0.0f) {
      // Master FX: paid once, compared against the same voices without FX.
      if (vaIdx < cases.size()) {
        const double measured = results[i].nsPerSample - results[vaIdx].nsPerSample;
        std::snprintf(buf, sizeof buf, "| %s | %.1f | %.1f | %+.0f %% |\n", cases[i].name.c_str(), fxNs, measured,
                      100.0 * (fxNs - measured) / std::max(1e-9, measured));
        chanRows << buf;
      }
      continue;
    }
    if (est.channelNs > 0.0f) {
      // Channel-level slots: compared against the same voices without them.
      if (vaIdx < cases.size()) {
        const double measured = results[i].nsPerSample - results[vaIdx].nsPerSample;
        std::snprintf(buf, sizeof buf, "| %s | %.1f | %.1f | %+.0f %% |\n", cases[i].name.c_str(), est.channelNs,
                      measured, 100.0 * (est.channelNs - measured) / std::max(1e-9, measured));
        chanRows << buf;
      }
      continue;
    }
    const int v = std::min(cases[i].voices, est.voices);  // voices actually sounding
    const double measured = (results[i].nsPerSample - idleNs - est.channelNs) / std::max(1, v);
    std::snprintf(buf, sizeof buf, "| %s | %.1f | %.1f | %+.0f %% | %d%s |\n", cases[i].name.c_str(),
                  est.voiceNs, measured, 100.0 * (est.voiceNs - measured) / std::max(1e-9, measured),
                  est.fit >= og::config::kMaxVoices ? og::config::kMaxVoices : est.fit,
                  est.fit >= og::config::kMaxVoices ? " (cap)" : "");
    md << buf;
  }
  if (!chanRows.str().empty()) {
    md << "\nPaid once (channel-level slots per channel, master FX per patch), measured as the difference to \"VA saw\":\n\n"
       << "| case | estimated ns | measured ns | error |\n|---|---|---|---|\n"
       << chanRows.str();
  }
  md << morphSection(sr, block, repeats, dataDir);
  md << recommendedSection(sr, repeats);
  md << blockSection(sr, repeats, dataDir);
  md << developSection(repeats);
  md << paintSection(repeats);
  md << spectrogramSection(repeats);
  std::fputs(md.str().c_str(), stdout);
  if (!outPath.empty()) {
    // Keep the hand-written part of an existing file (from the marker on).
    std::string manual;
    {
      std::ifstream in(outPath);
      std::stringstream old;
      old << in.rdbuf();
      const std::string text = old.str();
      const size_t at = text.find(kManualMarker);
      if (at != std::string::npos) manual = text.substr(at);
    }
    std::ofstream f(outPath);
    f << md.str();
    if (!manual.empty()) f << "\n" << manual;
  }
  return 0;
}
