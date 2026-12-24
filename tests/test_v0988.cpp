// v0.98.8 (SPEC 8.1 / 8.3, SPEC 19 #124): material making, part 1: the
// recording ring and the recorder (the take written straight to a file),
// the threshold with its pre-roll, the BARS length, the length limit, the
// file preview, the WAV header / stream writer, and the material of the data
// folder (listing, the patches that use a file, renaming, deleting).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "alloc_guard.h"
#include "core/engine.h"
#include "core/patch.h"
#include "material.h"
#include "patch_json.h"
#include "patch_meta.h"
#include "recorder.h"
#include "test.h"
#include "wav.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;
namespace fs = std::filesystem;

Patch sineVoice() {
  Patch p = makeInitPatch();
  p.channels[0].setParam("main_wave", 3);
  p.channels[0].amp.velSens = 0.0f;
  p.channels[0].amp.env = envAdsr(5.0f, 10.0f, 1.0f, 50.0f);
  return p;
}

std::string tmp(const std::string& name) { return std::string(OG_TEST_TMP_DIR) + "/" + name; }

// Runs the engine for `frames` in blocks of 128 while the writer keeps up
// (the ring is 0.68 s of stereo; the test renders faster than real time).
// `input`: the microphone samples from `at` (nullptr: silence).
void run(Engine& e, int64_t frames, const std::vector<float>* input = nullptr, int64_t* at = nullptr) {
  std::vector<float> l(128), r(128), in(128, 0.0f);
  for (int64_t done = 0; done < frames; done += 128) {
    while (e.recordRing().available() > e.recordRing().capacity() / 2) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    if (input && at) {
      for (int i = 0; i < 128; ++i) {
        const int64_t k = *at + i;
        in[static_cast<size_t>(i)] = k < static_cast<int64_t>(input->size()) ? (*input)[static_cast<size_t>(k)] : 0.0f;
      }
      *at += 128;
    }
    e.process(l.data(), r.data(), 128, input ? in.data() : nullptr);
  }
}

bool finish(Recorder& rec, Engine& e) {
  for (int i = 0; i < 2000 && rec.busy(); ++i) {
    run(e, 128);
    rec.update();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  rec.update();
  return rec.state() == Recorder::State::Done;
}

}  // namespace

TEST(material, wav_stream_writer_and_info) {
  const std::string path = tmp("v0988_stream.wav");
  WavStreamWriter w;
  REQUIRE(w.open(path, 2, 48000));
  std::vector<float> f(2 * 1000);
  for (size_t i = 0; i < f.size(); ++i) f[i] = 0.5f * std::sin(0.01f * static_cast<float>(i));
  CHECK(w.write(f.data(), 1000));
  CHECK(w.write(f.data(), 500));
  CHECK(w.close(1200));  // the last 300 frames cut
  WavInfo info;
  REQUIRE(readWavInfo(path, info));
  CHECK_EQ(info.channels, 2);
  CHECK_EQ(info.sampleRate, 48000);
  CHECK_EQ(info.bits, 24);
  CHECK_EQ(info.frames, 1200);
  CHECK_EQ(static_cast<long long>(fs::file_size(path)), 44LL + 1200 * 6);
  WavData d;
  REQUIRE(readWav(path, d));
  CHECK_NEAR(d.samples[1][10], f[21], 1e-6);
}

TEST(material, recorder_resample_manual) {
  Engine e;
  e.prepare(kSr, 128);
  e.setPatch(sineVoice());
  Recorder rec(e);
  Recorder::Take t;
  t.source = RecSource::Output;
  t.start = RecStart::Now;
  t.gateDb = -60.0f;  // the silence before the note is not kept
  t.preRollMs = 0.0;
  t.path = tmp("v0988_resample.wav");
  REQUIRE(rec.start(t));
  run(e, 4800);  // 0.1 s of silence
  e.postEvent(Event::noteOn(69, 1.0f));
  run(e, 48000);
  e.postEvent(Event::noteOff(69));
  run(e, 24000);  // the release, then silence (cut)
  rec.stop();
  REQUIRE(finish(rec, e));
  CHECK_EQ(rec.channels(), 2);
  WavData d;
  REQUIRE(readWav(t.path, d));
  CHECK_EQ(d.channels, 2);
  const double sec = static_cast<double>(d.samples[0].size()) / kSr;
  CHECK(sec > 1.0 && sec < 1.2);  // the note and its 50 ms release, not the silences
  CHECK(std::fabs(d.samples[0][0]) > 0.0f);  // starts with the sound
  CHECK_EQ(rec.dropped(), 0u);
}

TEST(material, recorder_bars_exact_length) {
  Engine e;
  e.prepare(kSr, 128);
  e.setPatch(sineVoice());
  e.postEvent(Event::make(EventType::Tempo, 120.0f));
  Recorder rec(e);
  Recorder::Take t;
  t.source = RecSource::Output;
  t.start = RecStart::Bar;
  t.bars = 2;
  t.trimTail = false;
  t.path = tmp("v0988_bars.wav");
  REQUIRE(rec.start(t));
  run(e, 12800);  // no ARP: it waits for the first note
  CHECK(rec.state() == Recorder::State::Waiting);
  CHECK(!e.takeStarted());
  e.postEvent(Event::noteOn(60, 1.0f, 37));
  run(e, 48000 * 5);
  REQUIRE(finish(rec, e));
  WavInfo info;
  REQUIRE(readWavInfo(t.path, info));
  CHECK_EQ(info.frames, 2 * 96000);  // 2 bars at 120 BPM = 4 s, to the sample
}

TEST(material, recorder_threshold_preroll_and_tail) {
  Engine e;
  e.prepare(kSr, 128);
  Recorder rec(e);
  Recorder::Take t;
  t.source = RecSource::Input;
  t.gateDb = -30.0f;
  t.preRollMs = 50.0;
  t.path = tmp("v0988_threshold.wav");
  // 0.5 s of quiet (-46 dB), 1 s of a tone, 0.5 s of silence.
  std::vector<float> in(96000, 0.0f);
  for (int i = 0; i < 24000; ++i) in[static_cast<size_t>(i)] = 0.005f * std::sin(0.05f * static_cast<float>(i));
  for (int i = 24000; i < 72000; ++i) in[static_cast<size_t>(i)] = 0.5f * std::sin(0.05f * static_cast<float>(i));
  REQUIRE(rec.start(t));
  int64_t at = 0;
  run(e, 96000, &in, &at);
  rec.stop();
  REQUIRE(finish(rec, e));
  CHECK_EQ(rec.channels(), 1);
  WavData d;
  REQUIRE(readWav(t.path, d));
  const int64_t n = static_cast<int64_t>(d.samples[0].size());
  // 50 ms before the tone + the tone (up to its first sample over -30 dB) + 20 ms.
  CHECK(n > 48000 + 2300 && n < 48000 + 2400 + 960 + 200);
  // The pre-roll holds the quiet part (not the tone).
  CHECK(std::fabs(d.samples[0][100]) < 0.01f);
}

TEST(material, recorder_length_limit) {
  Engine e;
  e.prepare(kSr, 128);
  Recorder rec(e);
  Recorder::Take t;
  t.source = RecSource::Input;
  t.maxSeconds = 0.5;
  t.trimTail = false;
  t.path = tmp("v0988_limit.wav");
  std::vector<float> in(96000, 0.25f);
  REQUIRE(rec.start(t));
  int64_t at = 0;
  run(e, 96000, &in, &at);
  for (int i = 0; i < 100 && !rec.limitReached(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  CHECK(rec.limitReached());
  rec.update();  // sends the engine's stop
  REQUIRE(finish(rec, e));
  CHECK_EQ(rec.frames(), 24000);
  WavInfo info;
  REQUIRE(readWavInfo(t.path, info));
  CHECK_EQ(info.frames, 24000);
}

TEST(material, recorder_cancel_deletes) {
  Engine e;
  e.prepare(kSr, 128);
  Recorder rec(e);
  Recorder::Take t;
  t.source = RecSource::Input;
  t.path = tmp("v0988_cancel.wav");
  REQUIRE(rec.start(t));
  run(e, 4800);
  rec.cancel();
  CHECK(rec.state() == Recorder::State::Idle);
  CHECK(!fs::exists(t.path));
}

TEST(material, engine_take_and_preview_do_not_allocate) {
  Engine e;
  e.prepare(kSr, 128);
  e.setPatch(sineVoice());
  std::vector<float> clip(4800, 0.5f);  // v0.98.11.8: the preview is -9 dB (0.178)
  PreviewClip c;
  c.left = clip.data();
  c.frames = static_cast<int64_t>(clip.size());
  c.id = 7;
  std::vector<float> l(128), r(128);
  e.process(l.data(), r.data(), 128);
  e.recordArm(RecSource::Output, RecStart::Now);
  CHECK(e.setPreview(c));
  e.setMeters(true);
  {
    ogtest::AllocGuard guard;
    for (int i = 0; i < 20; ++i) e.process(l.data(), r.data(), 128);
    CHECK_EQ(guard.count(), 0u);
  }
  CHECK(std::fabs(l[0]) > 0.1f);  // the clip sounds (before the limiter)
  float pl = 0.0f, pr = 0.0f, pin = 0.0f;
  e.takePeaks(pl, pr, pin);
  CHECK(pl > 0.1f);
  CHECK_EQ(e.previewPlaying(), 7u);
  for (int i = 0; i < 30; ++i) e.process(l.data(), r.data(), 128);
  CHECK_EQ(e.previewDone(), 7u);  // played to its end
  CHECK_EQ(e.previewPlaying(), 0u);
  CHECK_EQ(e.takeFrames(), 50 * 128);
  e.recordStopTake();
  e.process(l.data(), r.data(), 128);
  CHECK_EQ(e.takesEnded(), e.takesArmed());
}

TEST(material, sources_and_names) {
  CHECK(sourceFile("Samples/a.wav") == "Samples/a.wav");
  CHECK(sourceFile("Samples/a.wav?row=3") == "Samples/a.wav");
  CHECK(sourceFile("imagesynth:Images/x.png") == "Images/x.png");
  CHECK(sourceFile("builtin:saw").empty());
  CHECK(sourceFile("image:2").empty());
  std::string s = "Samples/a.wav?row=3";
  CHECK(renameSource(s, "Samples/a.wav", "Samples/b.wav"));
  CHECK(s == "Samples/b.wav?row=3");
  CHECK(!renameSource(s, "Samples/a.wav", "Samples/c.wav"));
  CHECK(validMaterialName("REC_001"));
  CHECK(validMaterialName("my-voice"));
  CHECK(!validMaterialName(""));
  CHECK(!validMaterialName("a b"));
  CHECK(!validMaterialName("../x"));
  CHECK(!validMaterialName("abcdefghijklmnopqrstuvwxy"));  // 25
}

TEST(material, list_use_rename_delete) {
  const fs::path root = fs::path(tmp("v0988_data"));
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root / "Samples");
  fs::create_directories(root / "Patches");
  std::vector<float> mono(4800, 0.1f);
  REQUIRE(writeWavMono((root / "Samples/REC_001.wav").string(), mono, 48000, WavFormat::Pcm24));
  REQUIRE(writeWavMono((root / "Samples/REC_007.wav").string(), mono, 48000, WavFormat::Pcm16));
  REQUIRE(writeWavMono((root / "Samples/.rec_take.wav").string(), mono, 48000, WavFormat::Pcm24));  // hidden
  REQUIRE(writeWavMono((root / "Samples/factory.wav").string(), mono, 48000, WavFormat::Pcm24));
  // A user patch and a factory patch.
  Patch user = makeInitPatch();
  user.setName("My Voice");
  user.samples[0].set("Samples/REC_001.wav");
  user.waves[0].set("Samples/REC_001.wav");
  PatchMeta um;
  REQUIRE(savePatchFileWithMeta((root / "Patches/my_voice.json").string(), user, um));
  Patch fac = makeInitPatch();
  fac.setName("Factory");
  fac.samples[0].set("Samples/factory.wav");
  PatchMeta fm;
  fm.factory = true;
  REQUIRE(savePatchFileWithMeta((root / "Patches/01_factory.json").string(), fac, fm));

  const std::vector<MaterialFile> files = listMaterial(root.string(), MaterialFolder::Samples);
  REQUIRE(files.size() == 3u);  // not the hidden take
  CHECK(files[0].name == "factory.wav");
  CHECK(files[1].rel == "Samples/REC_001.wav");
  CHECK_EQ(files[1].frames, 4800);
  CHECK_EQ(files[1].channels, 1);
  CHECK_EQ(files[2].bits, 16);
  CHECK(nextMaterialName(root.string(), MaterialFolder::Samples, "REC") == "REC_008");
  CHECK(nextMaterialName(root.string(), MaterialFolder::Samples, "RES") == "RES_001");

  const MaterialUse use = scanMaterialUse((root / "Patches").string());
  CHECK_EQ(use.patches, 2);
  REQUIRE(use.users.count("Samples/REC_001.wav") == 1u);
  CHECK(use.users.at("Samples/REC_001.wav")[0] == "My Voice");
  CHECK(use.factory.count("Samples/factory.wav") == 1u);
  CHECK(use.factory.count("Samples/REC_001.wav") == 0u);

  // A factory patch's material is not renamed.
  std::string newRel, err;
  CHECK(!renameMaterial(root.string(), "Samples/factory.wav", "other", use, newRel, nullptr, &err));
  CHECK(fs::exists(root / "Samples/factory.wav"));
  // An existing name is refused.
  CHECK(!renameMaterial(root.string(), "Samples/REC_001.wav", "REC_007", use, newRel, nullptr, &err));
  CHECK(err == "exists");
  // Renamed: the user patch refers to the new name (sample and wave).
  std::vector<std::string> rewritten;
  REQUIRE(renameMaterial(root.string(), "Samples/REC_001.wav", "voice_a", use, newRel, &rewritten, &err));
  CHECK(newRel == "Samples/voice_a.wav");
  CHECK(fs::exists(root / "Samples/voice_a.wav"));
  CHECK(!fs::exists(root / "Samples/REC_001.wav"));
  CHECK_EQ(rewritten.size(), 1u);
  Patch back;
  PatchMeta bm;
  REQUIRE(loadPatchFileWithMeta((root / "Patches/my_voice.json").string(), back, bm).ok);
  CHECK(std::string(back.samples[0].source.data()) == "Samples/voice_a.wav");
  CHECK(std::string(back.waves[0].source.data()) == "Samples/voice_a.wav");
  // Deleted.
  CHECK(deleteMaterial(root.string(), "Samples/REC_007.wav", &err));
  CHECK(!fs::exists(root / "Samples/REC_007.wav"));
  CHECK(!deleteMaterial(root.string(), "Samples/REC_007.wav", &err));
  CHECK(freeSpace(root.string()) > 0u);
}

TEST(material, bars_follow_the_running_arp) {
  // The ARP plays from its first note; a BARS take armed 1.3 bars later
  // starts on its 3rd bar (120 BPM: a bar is 96000 frames).
  Engine e;
  e.prepare(kSr, 128);
  e.setPatch(sineVoice());
  ArpSettings a;
  a.on = true;
  e.setArpSettings(a);
  std::vector<float> l(128), r(128);
  e.process(l.data(), r.data(), 128);
  e.postEvent(Event::noteOn(60, 1.0f));
  int64_t t = 128;
  const int64_t first = t;  // the ARP's first note (on the key)
  while (t < first + 124800) {
    e.process(l.data(), r.data(), 128);
    t += 128;
  }
  e.recordArm(RecSource::Output, RecStart::Bar, 1);
  while (t < first + 2 * 96000) {
    e.process(l.data(), r.data(), 128);
    t += 128;
    e.recordRing().clear();  // (no writer here)
  }
  CHECK(!e.takeStarted() || e.takeFrames() <= 128);
  while (t < first + 2 * 96000 + 10000) {
    e.process(l.data(), r.data(), 128);
    t += 128;
    e.recordRing().clear();
  }
  CHECK(e.takeStarted());
  CHECK_EQ(e.takeFrames(), t - (first + 2 * 96000));
}

// --- v0.98.8.1 -------------------------------------------------------------------

#include "pitch.h"

namespace {
std::vector<float> saw(double hz, double seconds, double vibratoCents = 0.0) {
  std::vector<float> x(static_cast<size_t>(seconds * kSr));
  double ph = 0.0;
  for (size_t i = 0; i < x.size(); ++i) {
    const double f = hz * std::pow(2.0, vibratoCents / 1200.0 * std::sin(2.0 * 3.14159265 * 5.0 * i / kSr));
    ph += f / kSr;
    ph -= std::floor(ph);
    x[i] = static_cast<float>(0.5 * (2.0 * ph - 1.0));
  }
  return x;
}
}  // namespace

TEST(material, pitch_of_saws) {
  for (double hz : {110.0, 220.0, 440.0, 87.31}) {
    const PitchResult r = detectPitch(saw(hz, 1.5, 0.0), kSr);
    REQUIRE(r.ok);
    CHECK_NEAR(1200.0 * std::log2(r.hz / hz), 0.0, 5.0);
  }
  const PitchResult v = detectPitch(saw(220.0, 2.0, 30.0), kSr);  // with vibrato: the median
  REQUIRE(v.ok);
  CHECK_EQ(v.note, 57);
  CHECK(std::fabs(v.cents) < 15.0f);
  std::vector<float> noise(48000);
  uint32_t s = 1;
  for (float& x : noise) {
    s = s * 1664525u + 1013904223u;
    x = static_cast<float>((s >> 8) & 0xFFFF) / 65536.0f - 0.5f;
  }
  CHECK(!detectPitch(noise, kSr).ok);
  CHECK(!detectPitch(std::vector<float>(48000, 0.0f), kSr).ok);
}

TEST(material, pitch_of_factory_samples) {
  const std::string dir = std::string(OG_SOURCE_DIR) + "/assets/samples/";
  const PitchResult c4 = detectPitchOfFile(dir + "epiano_c4.wav");
  REQUIRE(c4.ok);
  CHECK_EQ(c4.note, 60);
  const PitchResult c3 = detectPitchOfFile(dir + "epiano_c3.wav");
  REQUIRE(c3.ok);
  CHECK_EQ(c3.note, 48);
}
