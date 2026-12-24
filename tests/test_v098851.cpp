// v0.98.8.5.1 (SPEC 19 #131): the fixes of Gemini's review of v0.98.8 ..
// v0.98.8.5 (devdocs/ORIGENESIS_REVIEW_CHECK_V098851.md) and TABLE's result
// of a file of the same length.
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "material.h"
#include "recorder.h"
#include "sample_edit.h"
#include "synth.h"
#include "table_maker.h"
#include "tapeset.h"
#include "test.h"
#include "wav.h"

using namespace og;
namespace fs = std::filesystem;

namespace {

constexpr double kSr = 48000.0;
constexpr double kPi3 = 3.14159265358979323846;

fs::path freshDir(const char* name) {
  const fs::path root = fs::path(OG_TEST_TMP_DIR) / name;
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root, ec);
  return root;
}

AudioData tone(double hz, double seconds, int channels, double bright = 0.0) {
  AudioData a;
  a.channels = channels;
  a.sampleRate = kSr;
  const size_t n = static_cast<size_t>(seconds * kSr);
  for (int c = 0; c < channels; ++c) {
    std::vector<float> x(n);
    for (size_t i = 0; i < n; ++i) {
      const double ph = 2.0 * kPi3 * hz * i / kSr;
      x[i] = static_cast<float>(0.4 * (std::sin(ph) + bright * 0.5 * std::sin(3.0 * ph)) * (c == 0 ? 1.0 : 0.7));
    }
    a.samples.push_back(std::move(x));
  }
  return a;
}

void process(Engine& e, int blocks) {
  std::vector<float> l(128), r(128);
  for (int i = 0; i < blocks; ++i) e.process(l.data(), r.data(), 128);
}

ui::Fonts& fonts3() {
  static ui::Fonts f;
  static bool once = false;
  if (!once) {
    once = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
  }
  return f;
}

}  // namespace

TEST(material, recorder_stops_the_engine_when_the_file_fails) {
  // Review #1: the take's file cannot be opened; the engine's take is stopped
  // all the same (it went on filling the ring until the next take).
  Engine e;
  e.prepare(kSr);
  Recorder r(e);
  Recorder::Take t;
  t.path = (fs::path(OG_TEST_TMP_DIR) / "no_such_folder" / "x" / "take.wav").string();
  REQUIRE(r.start(t));
  for (int i = 0; i < 200 && r.state() != Recorder::State::Failed; ++i) {
    process(e, 1);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  REQUIRE(r.state() == Recorder::State::Failed);
  r.update();
  r.cancel();
  process(e, 2);
  CHECK_EQ(e.takesArmed(), 1u);
  CHECK_EQ(e.takesEnded(), 1u);
}

TEST(material, wav_part_peaks_and_header) {
  // Review #3: a long file's start and its whole waveform without holding it;
  // a broken sample rate refused; a 4-channel file read as its first two.
  const fs::path root = freshDir("v098851_wav");
  const AudioData a = tone(220.0, 3.0, 2, 1.0);
  REQUIRE(saveSampleWav((root / "st.wav").string(), a));
  WavData whole, part;
  REQUIRE(readWav((root / "st.wav").string(), whole));
  REQUIRE(readWavPart((root / "st.wav").string(), part, 1000, 5000));
  REQUIRE(part.samples.size() == 2u);
  REQUIRE(part.samples[0].size() == 5000u);
  CHECK(std::memcmp(part.samples[1].data(), whole.samples[1].data() + 1000, 5000 * sizeof(float)) == 0);
  std::vector<float> peaks;
  REQUIRE(readWavPeaks((root / "st.wav").string(), 200, peaks));
  REQUIRE(peaks.size() == 200u);
  const size_t n = whole.samples[0].size();
  for (int x : {0, 57, 199}) {
    float m = 0.0f;
    for (size_t i = n * static_cast<size_t>(x) / 200; i < n * static_cast<size_t>(x + 1) / 200; ++i)
      for (const auto& c : whole.samples) m = std::max(m, std::fabs(c[i]));
    CHECK(std::fabs(peaks[static_cast<size_t>(x)] - m) < 1e-7f);
  }
  // A 4 kHz header: not read.
  {
    std::vector<uint8_t> b;
    auto put32 = [&](uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back(static_cast<uint8_t>(v >> (8 * k))); };
    auto put16 = [&](uint16_t v) { b.push_back(static_cast<uint8_t>(v)); b.push_back(static_cast<uint8_t>(v >> 8)); };
    const uint16_t ch = 4;
    const uint32_t frames = 4800, dataBytes = frames * ch * 2;
    b.insert(b.end(), {'R', 'I', 'F', 'F'});
    put32(36 + dataBytes);
    b.insert(b.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
    put32(16);
    put16(1);
    put16(ch);
    const auto file = [&](uint32_t sr, const char* name) {
      std::vector<uint8_t> c = b;
      for (int k = 0; k < 4; ++k) c.push_back(static_cast<uint8_t>(sr >> (8 * k)));
      const uint32_t rate = sr * ch * 2;
      for (int k = 0; k < 4; ++k) c.push_back(static_cast<uint8_t>(rate >> (8 * k)));
      c.push_back(static_cast<uint8_t>(ch * 2));
      c.push_back(0);
      c.push_back(16);
      c.push_back(0);
      c.insert(c.end(), {'d', 'a', 't', 'a'});
      for (int k = 0; k < 4; ++k) c.push_back(static_cast<uint8_t>(dataBytes >> (8 * k)));
      for (uint32_t i = 0; i < frames * ch; ++i) {
        const int16_t v = static_cast<int16_t>((i % ch) * 1000);
        c.push_back(static_cast<uint8_t>(v));
        c.push_back(static_cast<uint8_t>(v >> 8));
      }
      std::ofstream(root / name, std::ios::binary).write(reinterpret_cast<const char*>(c.data()), static_cast<std::streamsize>(c.size()));
    };
    file(4, "tiny_rate.wav");
    file(48000, "four.wav");
  }
  WavData bad, four;
  CHECK(!readWav((root / "tiny_rate.wav").string(), bad));
  REQUIRE(readWav((root / "four.wav").string(), four));
  CHECK_EQ(four.channels, 2);
  REQUIRE(four.samples.size() == 2u);
  CHECK(std::fabs(four.samples[1][10] - 1000.0f / 32768.0f) < 1e-7f);
}

TEST(material, edit_in_place_gives_the_same_sound) {
  // Review #4: the processes on S..E without the extra copies give what the
  // copying ones gave on the cut, bit for bit.
  const AudioData a = tone(330.0, 2.0, 2, 0.6);
  const size_t s = 12000, e = 80000;
  AudioData cut = a;
  for (auto& c : cut.samples) c = std::vector<float>(c.begin() + s, c.begin() + e);
  EditParams p;
  p.peakDb = -2.0;
  p.fadeInMs = 100.0;
  p.fadeOutMs = 250.0;
  p.gainDb = -7.0;
  p.semitones = 5.0;
  p.factor = 1.7;
  p.bits = 6;
  p.down = 3;
  const std::vector<std::pair<EditKind, AudioData>> want = {
      {EditKind::Trim, cut},
      {EditKind::Normalize, normalizeSample(cut, p.peakDb)},
      {EditKind::Fade, fadeSample(cut, p.fadeInMs, p.fadeOutMs)},
      {EditKind::Reverse, reverseSample(cut)},
      {EditKind::Gain, gainSample(cut, p.gainDb)},
      {EditKind::Pitch, pitchSample(cut, p.semitones)},
      {EditKind::Stretch, stretchSample(cut, p.factor, 60.0)},
      {EditKind::Crush, crushSample(cut, p.bits, p.down)},
  };
  for (const auto& w : want) {
    const AudioData got = editSample(a, w.first, p, s, e);
    REQUIRE(got.samples.size() == w.second.samples.size());
    for (size_t c = 0; c < got.samples.size(); ++c) {
      REQUIRE(got.samples[c].size() == w.second.samples[c].size());
      CHECK(std::memcmp(got.samples[c].data(), w.second.samples[c].data(), got.samples[c].size() * sizeof(float)) == 0);
    }
  }
}

TEST(material, one_wave_is_the_cycle_at_s) {
  // Review #7: a sine up to 0.15 s, then a bright tone; 1 WAVE at S = 0 is the
  // sine (it was the middle of the quarter of a second: the bright one).
  const size_t n = static_cast<size_t>(1.0 * kSr), edge = static_cast<size_t>(0.15 * kSr);
  std::vector<float> x(n);
  for (size_t i = 0; i < n; ++i) {
    const double ph = 2.0 * kPi3 * 200.0 * i / kSr;
    x[i] = static_cast<float>(0.4 * (std::sin(ph) + (i >= edge ? 0.8 * std::sin(2.0 * ph) : 0.0)));
  }
  const TableMakeResult w = makeSingleWave(x, kSr, 0, n, TableMakeParams{});
  REQUIRE(w.ok);
  REQUIRE(w.places.size() == 1u);
  CHECK(w.places[0] < edge);
  double c = 0.0, s2 = 0.0, all = 0.0;
  for (int t = 0; t < kTableFrameSize; ++t) {
    const double v = w.frames[static_cast<size_t>(t)];
    all += v * v;
    c += v * std::cos(4.0 * kPi3 * t / kTableFrameSize);
    s2 += v * std::sin(4.0 * kPi3 * t / kTableFrameSize);
  }
  CHECK(2.0 * (c * c + s2 * s2) / kTableFrameSize / all < 0.01);  // no 2nd harmonic
  CHECK(!makeSingleWave(x, kSr, n - 2000, n, TableMakeParams{}).ok);  // under 4096 left after S
}

TEST(material, rename_follows_tape_sets_and_case) {
  // Review #8: a saved tape set's reference follows a rename and is a user;
  // review #12: a name in other letters' case is taken (but the file's own
  // name in another case may be given); review #15: Tapes/<folder>/ is listed
  // together and renamed inside its folder.
  const fs::path root = freshDir("v098851_names");
  fs::create_directories(root / "Tapes" / "MK2 Flute");
  fs::create_directories(root / "Samples");
  fs::create_directories(root / "Patches");
  const AudioData a = tone(262.0, 0.2, 1);
  REQUIRE(saveSampleWav((root / "Tapes" / "flute_C4.wav").string(), a));
  REQUIRE(saveSampleWav((root / "Tapes" / "MK2 Flute" / "MK2Flute-C4.wav").string(), a));
  REQUIRE(saveSampleWav((root / "Tapes" / "MK2 Flute" / "MK2Flute-D4.wav").string(), a));
  REQUIRE(saveSampleWav((root / "Samples" / "rec_001.wav").string(), a));
  TapeSet set;
  set.name = "Flute";
  set.tapes.push_back({"Tapes/flute_C4.wav", 60, 0, 127, 0.0f, 0.0f});
  REQUIRE(saveTapeSet(root.string(), set));
  const std::vector<MaterialFile> tapes = listMaterial(root.string(), MaterialFolder::Tapes);
  REQUIRE(tapes.size() == 3u);
  CHECK(tapes[0].name == "flute_C4.wav");
  CHECK(tapes[1].name == "MK2 Flute/MK2Flute-C4.wav");
  CHECK(tapes[2].folder == "MK2 Flute");
  const MaterialUse use = scanMaterialUse((root / "Patches").string(), root.string());
  REQUIRE(use.users.count("Tapes/flute_C4.wav") == 1u);
  CHECK(use.users.at("Tapes/flute_C4.wav")[0] == "TAPESET Flute");
  std::string newRel;
  std::vector<std::string> rewritten;
  REQUIRE(renameMaterial(root.string(), "Tapes/flute_C4.wav", "flute_c4b", use, newRel, &rewritten, nullptr));
  CHECK(newRel == "Tapes/flute_c4b.wav");
  REQUIRE(rewritten.size() == 1u);
  TapeSet back;
  REQUIRE(loadTapeSet(root.string(), tapeSetRel("Flute"), back));
  CHECK(back.tapes[0].source == "Tapes/flute_c4b.wav");
  // Inside its folder.
  REQUIRE(renameMaterial(root.string(), "Tapes/MK2 Flute/MK2Flute-D4.wav", "Flute_D4", use, newRel, nullptr, nullptr));
  CHECK(newRel == "Tapes/MK2 Flute/Flute_D4.wav");
  CHECK(fs::exists(root / "Tapes" / "MK2 Flute" / "Flute_D4.wav"));
  // Letters' case.
  CHECK(materialNameClash(root.string(), "Samples/REC_001.wav") == "Samples/rec_001.wav");
  CHECK(materialNameClash(root.string(), "Samples/REC_001.wav", "Samples/rec_001.wav").empty());
  REQUIRE(saveSampleWav((root / "Samples" / "other.wav").string(), a));
  std::string err;
  CHECK(!renameMaterial(root.string(), "Samples/other.wav", "REC_001", use, newRel, nullptr, &err));
  CHECK(err == "exists");
  REQUIRE(renameMaterial(root.string(), "Samples/rec_001.wav", "REC_001", use, newRel, nullptr, nullptr));
  CHECK(newRel == "Samples/REC_001.wav");
  bool found = false;
  for (const auto& f : fs::directory_iterator(root / "Samples")) found = found || f.path().filename() == "REC_001.wav";
  CHECK(found);
}

TEST(material, failed_save_leaves_no_file) {
  // Review #9: written as <name>.tmp and named when complete.
  const fs::path root = freshDir("v098851_save");
  REQUIRE(saveSampleWav((root / "ok.wav").string(), tone(440.0, 0.3, 1)));
  CHECK(fs::exists(root / "ok.wav"));
  CHECK(!fs::exists(root / "ok.wav.tmp"));
  CHECK(!saveSampleWav((root / "missing" / "x.wav").string(), tone(440.0, 0.3, 1)));
  CHECK(!fs::exists(root / "missing" / "x.wav.tmp"));
}

TEST(material, table_tells_files_of_the_same_length_apart) {
  // v0.98.8.5's finding: two files of the same length opened one after the
  // other in EDIT; TABLE made the second one's table (it kept the first's).
  const fs::path root = freshDir("v098851_table");
  fs::create_directories(root / "Samples");
  fs::create_directories(root / "Patches");
  REQUIRE(saveSampleWav((root / "Samples" / "a_low.wav").string(), tone(150.0, 1.5, 1, 0.3)));
  REQUIRE(saveSampleWav((root / "Samples" / "b_high.wav").string(), tone(300.0, 1.5, 1, 0.3)));
  Engine engine;
  engine.prepare(kSr);
  ui::Synth synth(engine);
  synth.scanData(root.string());
  synth.useInitPatch();
  ui::App app(fonts3(), &synth);
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  auto step = [&] {
    std::vector<float> l(128), r(128);
    engine.process(l.data(), r.data(), 128);
    ms += 30.0;
    app.draw(canvas, ms);
  };
  auto tap = [&](ui::Key k) {
    std::vector<ui::KeyAction> acts;
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    step();
  };
  auto waitTable = [&] {
    for (int i = 0; i < 4000; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
      step();
      if (app.smpScreen().tableResult().ok && !app.smpScreen().tableBusy() && i > 20) break;
    }
  };
  for (int i = 0; i < 8; ++i) tap(ui::Key::Tab);  // SMP
  tap(ui::Key::Enter);                            // FILES: a_low
  tap(ui::Key::K8);                               // EDIT
  tap(ui::Key::Esc);
  tap(ui::Key::X);                                // TABLE
  tap(ui::Key::Enter);
  waitTable();
  REQUIRE(app.smpScreen().tableResult().ok);
  CHECK(std::fabs(app.smpScreen().tableResult().hz - 150.0) < 3.0);
  tap(ui::Key::Esc);
  tap(ui::Key::F);  // EDIT
  tap(ui::Key::F);  // REC
  tap(ui::Key::F);  // FILES
  tap(ui::Key::Enter);
  tap(ui::Key::X);   // b_high
  tap(ui::Key::K8);  // EDIT
  tap(ui::Key::Esc);
  tap(ui::Key::X);  // TABLE
  tap(ui::Key::Enter);
  waitTable();
  REQUIRE(app.smpScreen().tableResult().ok);
  CHECK(std::fabs(app.smpScreen().tableResult().hz - 300.0) < 6.0);
}
