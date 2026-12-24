// Patch JSON, score parser, WAV I/O and the audio analysis helpers.
#include <cmath>
#include <cstdio>
#include <string>

#include "analysis.h"
#include "file_util.h"
#include "patch_json.h"
#include "score.h"
#include "test.h"
#include "wav.h"

using namespace og;

namespace {

std::string tmpPath(const char* name) {
  return std::string(OG_TEST_TMP_DIR) + "/" + name;
}

Patch richPatch() {
  Patch p = makeInitPatch();
  p.setName("Rich");
  p.voice.voices = 6;
  p.voice.monoMode = MonoMode::Retrigger;
  p.masterAdsr.attack = 1.5f;
  p.masterAdsr.sustain = 0.75f;
  p.gainDb = -3.0f;
  p.seed = 1234;
  p.channels[1].enabled = true;
  p.channels[1].mode = SynthMode::FM;
  p.channels[1].transpose = -12;
  p.channels[1].fine = 7.5f;
  p.channels[1].pan = -0.25f;
  p.channels[1].slots[0].setType(ProcType::Filter);
  p.channels[1].setSlotParam(0, "reso", 0.5f);
  p.channels[2].amp.env = envGatePattern(0xB6u, 8, 0.125f);
  p.envelopes[3] = envRandomSteps(5, 0.5f, 99, true);
  p.envelopes[3].points[2].velLevel = 0.5f;
  p.envelopes[3].points[2].group = AdsrGroup::Decay;
  p.matrix[2] = {ModSource::Env4, ModDest::ChBFine, -0.3f, ModSource::MidiCC, 1, 11};
  p.matrix[7] = {ModSource::ImuTiltX, ModDest::Pan, 0.4f, ModSource::None};
  return p;
}

}  // namespace

TEST(patch_json, round_trip) {
  const Patch p = richPatch();
  const std::string a = patchToJson(p);
  Patch q;
  const PatchIoResult r = patchFromJson(a, q);
  REQUIRE(r.ok);
  CHECK(r.warnings.empty());
  const std::string b = patchToJson(q);
  CHECK(a == b);
  CHECK(q.channels[1].mode == SynthMode::FM);
  CHECK(q.matrix[2].viaCc == 11);
  CHECK_EQ(q.channels[2].amp.env.numPoints, p.channels[2].amp.env.numPoints);
  CHECK(q.channels[2].amp.env.loopMode == LoopMode::WhileHeld);
}

TEST(patch_json, names_templates_and_defaults) {
  const char* text = R"({
    "format": 1,
    "name": "Hand written",
    "unknown_key": {"ignored": true},
    "voice": {"voices": 1, "mono_mode": "retrigger", "porta_mode": "legato"},
    "channels": [
      {"mode": "wavetable", "amp": {"env": {"template": "perc", "a": 1, "d": 400}}},
      {"enabled": false},
      {"mode": "va", "transpose": 7,
       "amp": {"env": {"unit": "beats", "sustain": 1,
                        "points": [[0, 0], {"t": 0.5, "v": 1, "curve": "step", "group": "a"},
                                   [0.25, 0, 0.6]]}}}
    ],
    "matrix": [{"src": "modwheel", "dest": "c_pitch", "amount": 0.25}]
  })";
  Patch p;
  const PatchIoResult r = patchFromJson(text, p);
  REQUIRE(r.ok);
  CHECK(std::string(p.name.data()) == "Hand written");
  CHECK_EQ(p.voice.voices, 1);
  CHECK(p.voice.monoMode == MonoMode::Retrigger);
  // "porta_mode" (format 1) is a performance setting now: silently ignored.
  CHECK(r.warnings.empty());
  CHECK(p.channels[0].enabled && p.channels[0].mode == SynthMode::Wavetable);
  CHECK_EQ(p.channels[0].amp.env.numPoints, 3);
  CHECK(!p.channels[1].enabled);
  CHECK(p.channels[2].amp.env.unit == TimeUnit::Beats);
  CHECK(p.channels[2].amp.env.points[1].curve == CurveType::Step);
  CHECK(p.channels[2].amp.env.points[1].group == AdsrGroup::Attack);
  CHECK_NEAR(p.channels[2].amp.env.points[2].slope, 0.6, 1e-6);
  CHECK(p.matrix[0].source == ModSource::ModWheel);
  CHECK(p.matrix[0].dest == ModDest::ChCPitch);
}

TEST(patch_json, invalid_values_fall_back) {
  const char* text = R"({"format": 1,
    "channels": [{"mode": 200, "level": 5.0, "slots": [{"type": "nope"}]}],
    "matrix": [{"src": 99, "dest": "a_level", "amount": 3}]})";
  Patch p;
  const PatchIoResult r = patchFromJson(text, p);
  REQUIRE(r.ok);
  CHECK(r.warnings.size() >= 3);
  CHECK(p.channels[0].mode == SynthMode::VA);
  CHECK_NEAR(p.channels[0].level, 1.0, 0);
  CHECK(p.channels[0].slots[0].type == ProcType::Off);
  CHECK(p.matrix[0].source == ModSource::None);
  CHECK_NEAR(p.matrix[0].amount, 1.0, 0);
}

TEST(patch_json, errors) {
  Patch p;
  CHECK(!patchFromJson("{not json", p).ok);
  CHECK(!patchFromJson("[1,2]", p).ok);
  CHECK(!patchFromJson("{\"name\": \"no format\"}", p).ok);
  const PatchIoResult newer = patchFromJson("{\"format\": 99}", p);
  CHECK(newer.ok && !newer.warnings.empty());
}

TEST(patch_json, atomic_save_and_load) {
  const std::string path = tmpPath("roundtrip_patch.json");
  const Patch p = richPatch();
  std::string err;
  REQUIRE(savePatchFile(path, p, &err));
  std::string dummy;
  CHECK(!readTextFile(path + ".tmp", dummy));  // temp file is gone
  Patch q;
  const PatchIoResult r = loadPatchFile(path, q);
  REQUIRE(r.ok);
  CHECK(patchToJson(p) == patchToJson(q));
  std::remove(path.c_str());
}

TEST(score, note_names) {
  int n = -1;
  CHECK(parseNoteName("C4", n) && n == 60);
  CHECK(parseNoteName("A4", n) && n == 69);
  CHECK(parseNoteName("C#4", n) && n == 61);
  CHECK(parseNoteName("Db4", n) && n == 61);
  CHECK(parseNoteName("C-1", n) && n == 0);
  CHECK(parseNoteName("G9", n) && n == 127);
  CHECK(parseNoteName("64", n) && n == 64);
  CHECK(!parseNoteName("H2", n));
  CHECK(!parseNoteName("G#9", n));
  CHECK(!parseNoteName("128", n));
}

TEST(score, parse_and_order) {
  Score s;
  std::string err;
  const bool ok = parseScore(
      "# test\n"
      "tempo 90\n"
      "0.0 note C4,E4 100 1.0   # chord\n"
      "1.0 on C4 64\n"
      "0.5 cc 1 127\n"
      "0.5 bend -0.5\n"
      "0.7 at 10\n"
      "0.8 sustain on\n"
      "2.0 end\n",
      s, err);
  REQUIRE(ok);
  CHECK_NEAR(s.tempo, 90.0, 0);
  CHECK_NEAR(s.endTime, 2.0, 1e-12);
  REQUIRE(s.events.size() == 9u);
  CHECK(s.events[0].event.type == EventType::NoteOn);
  // At t = 1.0 the note-offs of the chord come before the new note-on.
  CHECK(s.events[6].event.type == EventType::NoteOff);
  CHECK(s.events[7].event.type == EventType::NoteOff);
  CHECK(s.events[8].event.type == EventType::NoteOn);
  CHECK_NEAR(s.events[8].event.value, 64.0 / 127.0, 1e-6);
  CHECK(s.events[2].event.type == EventType::ControlChange);
  CHECK_EQ(static_cast<int>(s.events[2].event.data), 1);
}

TEST(score, sharps_and_comments) {
  Score s;
  std::string err;
  REQUIRE(parseScore("# comment line\n0 note C#4,F#4 100 1   # trailing comment\n"
                     "1 on Bb3#not-a-comment-here-is-an-error\n", s, err) == false);
  REQUIRE(parseScore("# comment line\n0 note C#4,F#4 100 1   # trailing comment\n"
                     "\t# indented comment\n1 on G#2\n", s, err));
  REQUIRE(s.events.size() == 5u);
  CHECK_EQ(static_cast<int>(s.events[0].event.note), 61);
  CHECK_EQ(static_cast<int>(s.events[1].event.note), 66);
  CHECK_EQ(static_cast<int>(s.events.back().event.note), 44);
}

TEST(score, beats_with_tempo_changes) {
  Score s;
  std::string err;
  REQUIRE(parseScore("unit beats\ntempo 120\n0 on C4\n4 tempo 60\n4 off C4\n6 on D4\n", s, err));
  REQUIRE(s.events.size() == 4u);
  CHECK_NEAR(s.events.back().time, 2.0 + 2.0, 1e-9);  // 4 beats @120 + 2 beats @60
}

TEST(score, errors_have_line_numbers) {
  Score s;
  std::string err;
  CHECK(!parseScore("0 on C4\n1 wobble 3\n", s, err));
  CHECK(err.find("line 2") != std::string::npos);
  CHECK(!parseScore("0 note C4 100\n", s, err));
  CHECK(!parseScore("0 on C4 200\n", s, err));
  CHECK(!parseScore("0 on C4\ntempo 100\n", s, err));
}

TEST(wav, round_trip_formats) {
  std::vector<float> l(1000), r(1000);
  for (int i = 0; i < 1000; ++i) {
    l[i] = 0.9f * std::sin(0.01f * i);
    r[i] = -0.5f * std::sin(0.03f * i);
  }
  const struct {
    WavFormat f;
    float tol;
    const char* name;
  } cases[] = {{WavFormat::Pcm16, 2.5f / 32768.0f, "t16.wav"},
               {WavFormat::Pcm24, 1.0f / 8388608.0f, "t24.wav"},
               {WavFormat::Float32, 0.0f, "t32.wav"}};
  for (const auto& c : cases) {
    const std::string path = tmpPath(c.name);
    REQUIRE(writeWavStereo(path, l, r, 48000, c.f));
    WavData d;
    REQUIRE(readWav(path, d));
    CHECK_EQ(d.sampleRate, 48000);
    CHECK_EQ(d.channels, 2);
    REQUIRE(d.samples[0].size() == 1000u);
    float err = 0.0f;
    for (int i = 0; i < 1000; ++i) {
      err = std::max(err, std::fabs(d.samples[0][i] - l[i]));
      err = std::max(err, std::fabs(d.samples[1][i] - r[i]));
    }
    CHECK(err <= c.tol + 1e-9f);
    std::remove(path.c_str());
  }
}

TEST(analysis, peak_dc_and_clicks) {
  const double sr = 48000.0;
  std::vector<float> l(48000), r(48000);
  for (int i = 0; i < 48000; ++i) {
    l[i] = 0.5f * std::sin(2.0f * 3.14159265f * 440.0f * i / 48000.0f);
    r[i] = l[i] + 0.01f;
  }
  AudioReport a = analyzeAudio(l, r, sr);
  CHECK_EQ(a.clicks, 0);
  CHECK_NEAR(a.peak, 0.51, 1e-3);
  CHECK_NEAR(a.dcRight, 0.01, 1e-3);
  CHECK_NEAR(a.dcLeft, 0.0, 1e-3);
  // A sudden jump in the middle is a click.
  for (int i = 24000; i < 48000; ++i) l[i] += 0.3f;
  a = analyzeAudio(l, r, sr);
  CHECK_EQ(a.clicks, 1);
  REQUIRE(!a.clickTimes.empty());
  CHECK_NEAR(a.clickTimes[0], 0.5, 0.001);
  l[100] = NAN;
  a = analyzeAudio(l, r, sr);
  CHECK_EQ(a.nonFinite, 1u);
}
