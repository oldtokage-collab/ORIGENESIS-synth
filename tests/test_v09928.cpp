// v0.99.28 (V1_CHECKLIST A8):
// - Musical random patch generator (8 material-free modes, 4 archetypes, Bass
//   upper-harmonic guarantee, 8-step undo history, single-channel randomizer)
// - STEP 16 curated presets ("Acid Slide", etc.), upgraded musical randomizer,
//   real-time-safe engine TIE (sustain/legato) and PROB (0..100%), Patterns/*.json
//   backward-compatible persistence
// - Device UI (PATCH > LIST > MENU RANDOM/PREV RAND, CH > AMP RANDOM, OFF CH
//   RANDOM soft key, PERF > STEP PRESET/TIE/PROB)
// - Web API (/api/patches/random, /api/patches/random_undo, rand_channel,
//   step_preset, step tie/prob batch) and 4-language i18n keys.
#include "test.h"
#include "alloc_guard.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "app.h"
#include "core/engine.h"
#include "core/random_patch.h"
#include "core/resources.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "i18n.h"
#include "input/input.h"
#include "perform/arp.h"
#include "perform/perform_types.h"
#include "perform/step_presets.h"
#include "resource_loader.h"
#include "settings.h"
#include "synth.h"
#include "web_server.h"

namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;
using namespace og;
using namespace og::ui;

#ifdef _WIN32
using TestSock = SOCKET;
void closeTestSock(TestSock s) { closesocket(s); }
#else
using TestSock = int;
void closeTestSock(TestSock s) { close(s); }
#endif

Fonts& testFonts() {
  static Fonts f;
  static bool loaded = false;
  if (!loaded) {
    loaded = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
  }
  return f;
}

std::string freshDir(const char* tag) {
  static int seq = 0;
  const fs::path p = fs::path(OG_TEST_TMP_BASE) / ("v09928_" + std::string(tag) + "_" + std::to_string(++seq));
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p, ec);
  return p.string();
}

void pressKey(App& app, Key k, double ms, uint8_t mods = 0) {
  KeyAction down{KeyAction::Press, k, mods, ms};
  KeyAction up{KeyAction::Release, k, mods, ms + 10.0};
  app.handle(down, ms);
  app.handle(up, ms + 10.0);
}

struct ArpEv {
  int64_t t = 0;
  int note = 0;
  bool on = false;
  float vel = 0.0f;
};

class LogArpSink : public ArpSink {
 public:
  int64_t now = 0;
  std::vector<ArpEv> ev;
  void arpNoteOn(int note, float v) override { ev.push_back({now, note, true, v}); }
  void arpNoteOff(int note) override { ev.push_back({now, note, false, 0.0f}); }
};

struct ArpTestRig {
  Arp arp;
  LogArpSink sink;
  int64_t t = 0;
  explicit ArpTestRig(ArpSettings s) {
    arp.prepare(48000.0);
    arp.setSink(&sink);
    arp.setTempo(120.0);
    s.on = true;
    arp.setSettings(s, 0);
  }
  void setPattern(const StepPattern& p) { arp.setPattern(p); }
  void key(int note, bool down) {
    sink.now = t;
    if (down) arp.keyOn(note, 100.0f / 127.0f, t);
    else arp.keyOff(note, t);
    run(t);
  }
  void run(int64_t until) {
    for (;;) {
      const int64_t n = arp.nextEventTime();
      if (n > until) break;
      t = std::max(t, n);
      sink.now = t;
      arp.advanceTo(t);
    }
    t = std::max(t, until);
  }
};

struct Resp {
  int status = 0;
  std::string body;
  std::string cookie;
};

Resp httpCall(int port, const std::string& method, const std::string& path, const std::string& body = "",
              const std::string& cookie = "") {
  Resp r;
  TestSock s = socket(AF_INET, SOCK_STREAM, 0);
  if (s == static_cast<TestSock>(-1)) return r;
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<uint16_t>(port));
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
    closeTestSock(s);
    return r;
  }
  std::string req = method + " " + path + " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) +
                    "\r\nConnection: close\r\n";
  if (!cookie.empty()) req += "Cookie: " + cookie + "\r\n";
  if (method == "POST") {
    req += "X-OG-Web: 1\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n";
  }
  req += "\r\n" + body;
  size_t off = 0;
  while (off < req.size()) {
    const int n = send(s, req.data() + off, static_cast<int>(req.size() - off), 0);
    if (n <= 0) break;
    off += static_cast<size_t>(n);
  }
  std::string raw;
  char buf[8192];
  for (;;) {
    const int n = recv(s, buf, sizeof buf, 0);
    if (n <= 0) break;
    raw.append(buf, static_cast<size_t>(n));
  }
  closeTestSock(s);
  const size_t sep = raw.find("\r\n\r\n");
  if (sep == std::string::npos) return r;
  const std::string hdr = raw.substr(0, sep);
  r.body = raw.substr(sep + 4);
  const size_t sp1 = hdr.find(' ');
  if (sp1 != std::string::npos) r.status = std::atoi(hdr.c_str() + sp1 + 1);
  const size_t ck = hdr.find("Set-Cookie: ");
  if (ck != std::string::npos) {
    const size_t end = hdr.find(';', ck + 12);
    const size_t eol = hdr.find("\r\n", ck + 12);
    const size_t cut = std::min(end, eol);
    if (cut != std::string::npos) r.cookie = hdr.substr(ck + 12, cut - (ck + 12));
  }
  return r;
}

TEST(v09928, random_patch_generation_and_modes) {
  std::set<RandomArchetype> seenArch;
  std::set<SynthMode> seenModes;
  int bassChecked = 0;

  for (int i = 0; i < 200; ++i) {
    const RandomPatchResult res = makeRandomPatch(static_cast<uint32_t>(5001 + i), (i % 99) + 1);
    const Patch& p = res.patch;
    const std::string name(p.name.data());
    seenArch.insert(res.archetype);

    // Naming format: "Rand <Archetype> #<NN>"
    CHECK(name.rfind("Rand ", 0) == 0);
    CHECK(name.find(" #") != std::string::npos);

    // Strictly material-free (no external samples/images; tables/waves builtin only).
    for (const auto& s : p.samples) CHECK(s.empty());
    for (const auto& im : p.images) CHECK(im.empty());
    for (const auto& t : p.tables) {
      if (!t.empty()) CHECK(std::string(t.source.data()).rfind("builtin:", 0) == 0);
    }
    for (const auto& w : p.waves) {
      if (!w.empty()) CHECK(std::string(w.source.data()).rfind("builtin:", 0) == 0);
    }

    int enabledCount = 0;
    for (const auto& ch : p.channels) {
      if (!ch.enabled) continue;
      ++enabledCount;
      CHECK(isRandomizableMode(ch.mode));
      seenModes.insert(ch.mode);
      // No HP filter on transposed-down channels (prevents near-silent lows).
      if (ch.transpose < 0) {
        for (const auto& sl : ch.slots) {
          if (sl.type == ProcType::Filter) {
            CHECK(static_cast<int>(std::lround(sl.params[0])) != 2);  // hp12 = enum index 2
          }
        }
      }
      // Bass upper-harmonic checks: Additive uses saw (0) or square (1) and tilt_a >= -0.35.
      if (res.archetype == RandomArchetype::Bass && ch.mode == SynthMode::Additive) {
        CHECK(ch.param("shape_a") <= 1.5f);   // saw (0) or square (1)
        CHECK(ch.param("tilt_a") >= -0.40f);  // tilt_a >= -0.35
        ++bassChecked;
      }
    }
    CHECK(enabledCount >= 1 && enabledCount <= 3);
    if (res.archetype == RandomArchetype::Bass && p.voice.voices == 1) {
      CHECK(p.fx.param(FxType::Chorus, "mix") <= 0.001f);
    }
  }

  CHECK_EQ(seenArch.size(), 4u);
  CHECK_EQ(seenModes.size(), 8u);
  CHECK(bassChecked > 0);

  // Audio smoke check: prepare and render 6 generated patches via Synth + Engine.
  Engine engine;
  engine.prepare(48000.0, 256);
  Synth synth(engine);
  synth.setBackgroundEdits(false);
  std::vector<float> l(256), r(256);
  for (int i = 0; i < 6; ++i) {
    synth.generateRandomPatch(static_cast<uint32_t>(9001 + i));
    synth.noteOn(60, 0.85f);
    double energy = 0.0;
    for (int b = 0; b < 40; ++b) {
      engine.process(l.data(), r.data(), 256);
      for (int s = 0; s < 256; ++s) {
        CHECK(std::isfinite(l[s]) && std::isfinite(r[s]));
        energy += static_cast<double>(l[s]) * l[s] + static_cast<double>(r[s]) * r[s];
      }
    }
    synth.noteOff(60);
    CHECK(energy > 1e-4);
  }
}

TEST(v09928, random_channel_and_history_undo) {
  Engine engine;
  engine.prepare(48000.0, 256);
  Synth synth(engine);
  synth.setBackgroundEdits(false);
  synth.useInitPatch();
  CHECK_EQ(synth.randomHistoryCount(), 0);

  // Generate 10 random patches -> ring buffer caps at kRandomHistoryMax (8).
  std::vector<std::string> names;
  names.push_back(synth.patchName());
  for (int i = 0; i < 10; ++i) {
    synth.generateRandomPatch(static_cast<uint32_t>(7000 + i));
    names.push_back(synth.patchName());
  }
  CHECK_EQ(synth.randomHistoryCount(), Synth::kRandomHistoryMax);
  CHECK(!synth.edited());  // fresh random patch lets user hit RAND repeatedly without nagging

  // Undo 8 times -> restores names[9] down to names[2] in LIFO order.
  for (int step = 0; step < Synth::kRandomHistoryMax; ++step) {
    CHECK(synth.undoRandomPatch());
    CHECK(synth.patchName() == names[static_cast<size_t>(9 - step)]);
  }
  CHECK_EQ(synth.randomHistoryCount(), 0);
  CHECK(!synth.undoRandomPatch());

  // Single-channel randomize (same mode vs any mode) also pushes undo history.
  synth.useInitPatch();
  const SynthMode origMode = synth.patch().channels[0].mode;
  const RandomChannelResult rSame = synth.randomizeChannel(0, true, 12345);
  CHECK(rSame.mode == origMode);
  CHECK(synth.patch().channels[0].enabled);
  CHECK_EQ(synth.randomHistoryCount(), 1);

  // Randomize OFF channel 2 with keepMode=false -> turns ON with randomizable mode.
  CHECK(!synth.patch().channels[2].enabled);
  const RandomChannelResult rOff = synth.randomizeChannel(2, false, 67890);
  CHECK(synth.patch().channels[2].enabled);
  CHECK(isRandomizableMode(rOff.mode));
  CHECK_EQ(synth.randomHistoryCount(), 2);

  // Undo turns channel 2 back OFF.
  CHECK(synth.undoRandomPatch());
  CHECK(!synth.patch().channels[2].enabled);
  CHECK_EQ(synth.randomHistoryCount(), 1);
}

TEST(v09928, step_presets_and_musical_randomizer) {
  CHECK_EQ(kStepPresetCount, 16);
  CHECK(std::string(stepPresetName(1)) == "Acid Slide");
  for (int i = 0; i < kStepPresetCount; ++i) {
    const char* name = stepPresetName(i);
    CHECK(name && name[0] != '\0');
    CHECK(std::string(name).find("303") == std::string::npos);
    const StepPattern p = stepPreset(i);
    CHECK(p.length >= 1 && p.length <= kStepCount);
    int activeNotes = 0;
    for (int s = 0; s < p.length; ++s) {
      const ArpStep& st = p.steps[static_cast<size_t>(s)];
      CHECK(st.note >= 0 && st.note <= 4);
      CHECK(st.oct >= -2 && st.oct <= 2);
      CHECK(st.vel >= 1 && st.vel <= 127);
      CHECK(st.gate >= 10 && st.gate <= 200);
      CHECK(st.prob >= 0 && st.prob <= 100);
      if (st.note > 0) ++activeNotes;
    }
    CHECK(activeNotes >= 2);
  }

  // Acid Slide has ties; Drift Ambient has probabilistic steps.
  const StepPattern acid = stepPreset(1);
  int acidTies = 0;
  for (int s = 0; s < acid.length; ++s) acidTies += acid.steps[static_cast<size_t>(s)].tie ? 1 : 0;
  CHECK(acidTies >= 2);

  const StepPattern drift = stepPreset(15);
  int driftProbs = 0;
  for (int s = 0; s < drift.length; ++s) driftProbs += (drift.steps[static_cast<size_t>(s)].prob < 100) ? 1 : 0;
  CHECK(driftProbs >= 4);
}

TEST(v09928, arp_step_tie_and_prob_realtime) {
  constexpr int64_t kStep16 = 6000;  // 120 BPM 1/16 at 48 kHz

  // 1) PROB = 0 never triggers; PROB = 100 always triggers (with zero allocations).
  {
    ArpSettings s;
    s.pattern = ArpPattern::Step;
    ArpTestRig rig(s);
    StepPattern p;
    p.length = 4;
    for (int i = 0; i < 4; ++i) {
      p.steps[static_cast<size_t>(i)] = {1, 0, 100, 50, false, (i % 2 == 0) ? 100 : 0};
    }
    rig.setPattern(p);
    rig.sink.ev.reserve(64);
    rig.key(60, true);
    {
      ogtest::AllocGuard guard;
      rig.run(kStep16 * 8 - 1);
      CHECK_EQ(guard.count(), 0u);
    }
    int ons = 0;
    for (const auto& ev : rig.sink.ev) {
      if (ev.on) {
        ++ons;
        CHECK_EQ(ev.t % (2 * kStep16), 0);
      }
    }
    CHECK_EQ(ons, 4);
  }

  // 2) PROB = 50 fires some steps and skips others.
  {
    ArpSettings s;
    s.pattern = ArpPattern::Step;
    ArpTestRig rig(s);
    StepPattern p;
    p.length = 16;
    for (int i = 0; i < 16; ++i) p.steps[static_cast<size_t>(i)] = {1, 0, 100, 50, false, 50};
    rig.setPattern(p);
    rig.key(60, true);
    rig.run(kStep16 * 64 - 1);
    int ons = 0;
    for (const auto& ev : rig.sink.ev) ons += ev.on ? 1 : 0;
    CHECK(ons > 10 && ons < 54);
  }

  // 3) TIE into rest sustains; TIE into different note triggers new note BEFORE releasing old note (legato).
  {
    ArpSettings s;
    s.pattern = ArpPattern::Step;
    ArpTestRig rig(s);
    StepPattern p;
    p.length = 4;
    // Step 0: note 1 (60) + TIE -> Step 1: rest (sustains 60 past step 1 boundary!)
    // Step 2: note 1 (60) + TIE -> Step 3: note 2 (64) (legato: 64 ON before 60 OFF!)
    p.steps[0] = {1, 0, 100, 50, true, 100};
    p.steps[1] = {0, 0, 100, 50, false, 100};
    p.steps[2] = {1, 0, 100, 50, true, 100};
    p.steps[3] = {2, 0, 100, 50, false, 100};
    rig.setPattern(p);
    rig.sink.ev.reserve(64);
    rig.key(60, true);
    rig.key(64, true);
    {
      ogtest::AllocGuard guard;
      rig.run(kStep16 * 4 - 1);
      CHECK_EQ(guard.count(), 0u);
    }
    bool saw60OffBeforeStep1 = false;
    int idx64On = -1;
    int idx60OffAtStep3 = -1;
    for (int i = 0; i < static_cast<int>(rig.sink.ev.size()); ++i) {
      const auto& ev = rig.sink.ev[static_cast<size_t>(i)];
      if (!ev.on && ev.note == 60 && ev.t < kStep16) saw60OffBeforeStep1 = true;
      if (ev.on && ev.note == 64 && ev.t == 3 * kStep16 && idx64On < 0) idx64On = i;
      if (!ev.on && ev.note == 60 && ev.t == 3 * kStep16 && idx60OffAtStep3 < 0) idx60OffAtStep3 = i;
    }
    CHECK(!saw60OffBeforeStep1);
    CHECK(idx64On >= 0);
    CHECK(idx60OffAtStep3 >= 0);
    CHECK(idx64On < idx60OffAtStep3);  // legato overlap: new note ON before old note OFF!

    // Stopping ARP releases any active/tied note cleanly (no stuck note).
    s.on = false;
    rig.arp.setSettings(s, rig.t);
    int activeNotes = 0;
    for (const auto& ev : rig.sink.ev) activeNotes += ev.on ? 1 : -1;
    CHECK_EQ(activeNotes, 0);
  }
}

TEST(v09928, pattern_json_tie_prob_roundtrip_and_compat) {
  const std::string dir = freshDir("patjson");
  fs::create_directories(fs::path(dir) / "Patterns");
  const std::string p1 = (fs::path(dir) / "Patterns" / "1.json").string();
  const std::string p2 = (fs::path(dir) / "Patterns" / "2.json").string();
  StepPattern orig = stepPreset(1);  // Acid Slide (has ties)
  orig.steps[3].prob = 65;
  orig.steps[5].tie = true;
  orig.steps[5].prob = 80;
  std::string err;
  REQUIRE(savePatternFile(p1, orig, &err));

  StepPattern loaded;
  REQUIRE(loadPatternFile(p1, loaded).ok);
  CHECK_EQ(loaded.length, orig.length);
  for (int i = 0; i < kStepCount; ++i) {
    CHECK_EQ(loaded.steps[i].note, orig.steps[i].note);
    CHECK_EQ(loaded.steps[i].oct, orig.steps[i].oct);
    CHECK_EQ(loaded.steps[i].vel, orig.steps[i].vel);
    CHECK_EQ(loaded.steps[i].tie, orig.steps[i].tie);
    CHECK_EQ(loaded.steps[i].prob, orig.steps[i].prob);
  }

  // Verify default tie=false / prob=100 are omitted from JSON for compactness.
  {
    std::ifstream f(p1);
    json j = json::parse(f);
    CHECK(!j["steps"][0].contains("prob"));  // step 0 prob=100 -> omitted
    CHECK_EQ(j["steps"][3].value("prob", 100), 65);
    CHECK(j["steps"][5].value("tie", false) == true);
  }

  // Legacy pattern JSON without "tie" or "prob" fields loads cleanly with defaults.
  {
    std::ofstream f(p2);
    f << R"({"length":8,"wrap":"wrap","steps":[{"note":1,"oct":0,"vel":110,"gate":0.75},{"note":2,"oct":1,"vel":90,"gate":0.5}]})";
  }
  StepPattern legacy;
  REQUIRE(loadPatternFile(p2, legacy).ok);
  CHECK_EQ(legacy.length, 8);
  CHECK_EQ(legacy.steps[0].note, 1);
  CHECK(!legacy.steps[0].tie);
  CHECK_EQ(legacy.steps[0].prob, 100);
  CHECK_EQ(legacy.steps[1].note, 2);
  CHECK(!legacy.steps[1].tie);
  CHECK_EQ(legacy.steps[1].prob, 100);
}

TEST(v09928, device_ui_random_and_step) {
  const std::string dir = freshDir("ui");
  fs::create_directories(fs::path(dir) / "Patches");
  Engine engine;
  engine.prepare(48000.0, 256);
  Synth synth(engine);
  synth.setBackgroundEdits(false);
  synth.setSettingsDir(dir);
  synth.scanData(dir);
  synth.useInitPatch();

  App app(testFonts(), &synth);
  Canvas canvas(kScreenW, kScreenH);
  double t = 100.0;
  auto toTab = [&](Tab target) {
    for (int guard = 0; guard < 16 && app.tab() != target; ++guard) {
      pressKey(app, Key::Tab, t += 30.0);
    }
    REQUIRE(app.tab() == target);
  };

  // 1) PATCH > LIST > MENU > RANDOM & PREV RAND
  toTab(Tab::Patch);
  pressKey(app, Key::K7, t += 50.0);  // Soft key 3 (K7) = MENU
  app.draw(canvas, t += 20.0);
  // Move down to row 3 (RANDOM): 0=NEW, 1=DUP, 2=DEL, 3=RANDOM, 4=PREV RAND
  pressKey(app, Key::X, t += 50.0);
  pressKey(app, Key::X, t += 50.0);
  pressKey(app, Key::X, t += 50.0);
  pressKey(app, Key::Enter, t += 50.0);
  CHECK(synth.patchName().rfind("Rand ", 0) == 0);
  CHECK_EQ(synth.randomHistoryCount(), 1);
  const std::string firstRand = synth.patchName();

  // Edit current random patch so edited()==true -> MENU > RANDOM shows unsaved confirm!
  synth.setPatchGainDb(synth.patch().gainDb > 0.0f ? -4.5f : 4.5f);
  CHECK(synth.edited());
  pressKey(app, Key::K7, t += 50.0);  // MENU
  pressKey(app, Key::X, t += 50.0);
  pressKey(app, Key::X, t += 50.0);
  pressKey(app, Key::X, t += 50.0);  // RANDOM
  pressKey(app, Key::Enter, t += 50.0);  // opens Confirm::Random (does NOT generate yet)
  CHECK(app.patchScreen().confirming());
  CHECK_EQ(synth.randomHistoryCount(), 1);
  app.draw(canvas, t += 20.0);
  pressKey(app, Key::Enter, t += 50.0);  // confirms
  CHECK(!app.patchScreen().confirming());
  CHECK_EQ(synth.randomHistoryCount(), 2);

  // MENU > PREV RAND (row 4) restores firstRand.
  pressKey(app, Key::K7, t += 50.0);
  for (int i = 0; i < 4; ++i) pressKey(app, Key::X, t += 50.0);
  app.draw(canvas, t += 20.0);
  pressKey(app, Key::Enter, t += 50.0);
  CHECK(synth.patchName() == firstRand);
  CHECK_EQ(synth.randomHistoryCount(), 1);

  // 2) OFF channel CH > SOURCE soft key RANDOM (Key::K6)
  synth.useInitPatch();
  CHECK(!synth.patch().channels[1].enabled);
  toTab(Tab::B);
  app.draw(canvas, t += 20.0);
  pressKey(app, Key::K6, t += 50.0);  // Soft key 2 (K6) = RANDOM on OFF channel
  CHECK(synth.patch().channels[1].enabled);
  CHECK(isRandomizableMode(synth.patch().channels[1].mode));

  // 3) PERF > STEP: load preset, draw step grid with TIE & PROB.
  toTab(Tab::Perf);
  pressKey(app, Key::K2, t += 50.0);  // sub-tab 2 = STEP
  synth.loadStepPreset(1);
  CHECK_EQ(synth.stepPattern().length, stepPreset(1).length);
  app.draw(canvas, t += 20.0);
}

TEST(v09928, web_api_random_and_step) {
  const std::string root = freshDir("web");
  fs::create_directories(fs::path(root) / "Patches");
  Engine engine;
  engine.prepare(48000.0, 256);
  Synth synth(engine);
  synth.setBackgroundEdits(false);
  synth.setSettingsDir(root);
  synth.scanData(root);
  synth.useInitPatch();

  platform::WebServer server;
  platform::WebServerConfig cfg;
  cfg.paths.dataDir = root;
  cfg.paths.factoryDir = (fs::path(OG_SOURCE_DIR) / "patches" / "factory").string();
  cfg.paths.webDir = (fs::path(OG_SOURCE_DIR) / "assets" / "web").string();
  cfg.langDir = (fs::path(OG_SOURCE_DIR) / "lang").string();
  cfg.port = 0;
  cfg.bindAddr = "127.0.0.1";
  cfg.fixedPinForTest = "135790";
  std::string err;
  REQUIRE(server.start(cfg, &err));
  const int port = server.boundPort();
  REQUIRE(port > 0);
  server.pumpUi(synth, 100.0, 5, 0.0f, 0.0f);

  std::atomic<bool> runUi{true};
  std::thread uiThread([&] {
    double ms = 110.0;
    std::vector<float> l(256), r(256);
    while (runUi.load(std::memory_order_relaxed)) {
      server.pumpUi(synth, ms, 5, 0.0f, 0.0f);
      engine.process(l.data(), r.data(), 256);
      ms += 10.0;
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
  });
  struct UiGuard {
    std::atomic<bool>& run;
    std::thread& th;
    platform::WebServer& srv;
    ~UiGuard() {
      run.store(false);
      if (th.joinable()) th.join();
      srv.stop();
    }
  } guard{runUi, uiThread, server};
  std::this_thread::sleep_for(std::chrono::milliseconds(40));

  const Resp login = httpCall(port, "POST", "/api/auth/login", R"({"pin":"135790"})");
  REQUIRE(login.status == 200);
  const std::string ck = login.cookie;

  // 1) POST /api/patches/random (clean patch -> 200)
  const Resp r1 = httpCall(port, "POST", "/api/patches/random", R"({})", ck);
  CHECK_EQ(r1.status, 200);
  json j1 = json::parse(r1.body, nullptr, false);
  CHECK(!j1.is_discarded() && j1.value("ok", false));
  const std::string randName1 = j1.value("name", "");
  CHECK(randName1.rfind("Rand ", 0) == 0);
  CHECK_EQ(j1.value("randomHistory", 0), 1);

  // 2) Edit patch via /api/panel/batch so edited()==true -> 409 without force, 200 with force:true
  const Resp mkDirty = httpCall(port, "POST", "/api/panel/batch", R"({"edits":[{"t":"pc","i":2,"v":-5.5}]})", ck);
  CHECK_EQ(mkDirty.status, 200);
  // Allow UI thread one pump to process the batch edit.
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  const Resp r2 = httpCall(port, "POST", "/api/patches/random", R"({})", ck);
  CHECK_EQ(r2.status, 409);
  const Resp r3 = httpCall(port, "POST", "/api/patches/random", R"({"force":true})", ck);
  CHECK_EQ(r3.status, 200);
  json j3 = json::parse(r3.body, nullptr, false);
  CHECK_EQ(j3.value("randomHistory", 0), 2);

  // 3) POST /api/patches/random_undo restores randName1
  const Resp ru = httpCall(port, "POST", "/api/patches/random_undo", R"({})", ck);
  CHECK_EQ(ru.status, 200);
  json ju = json::parse(ru.body, nullptr, false);
  CHECK(ju.value("name", "") == randName1);
  CHECK_EQ(ju.value("randomHistory", -1), 1);

  // 4) GET /api/panel/schema & /api/panel/state: stepMeta.presets (16, [1]=="Acid Slide") & 6-field steps
  const Resp rs = httpCall(port, "GET", "/api/panel/schema", "", ck);
  CHECK_EQ(rs.status, 200);
  json js = json::parse(rs.body, nullptr, false);
  REQUIRE(!js.is_discarded());
  CHECK_EQ(js["stepMeta"]["presets"].size(), 16u);
  CHECK(js["stepMeta"]["presets"][1].get<std::string>() == "Acid Slide");

  const Resp rp = httpCall(port, "GET", "/api/panel/state", "", ck);
  CHECK_EQ(rp.status, 200);
  json jp = json::parse(rp.body, nullptr, false);
  REQUIRE(!jp.is_discarded());
  CHECK_EQ(jp["perf"]["steps"][0].size(), 6u);

  // 5) Structure actions: step_preset & rand_channel
  const Resp sp = httpCall(port, "POST", "/api/panel/structure", R"({"action":"step_preset","index":1})", ck);
  CHECK_EQ(sp.status, 200);
  json jsp = json::parse(sp.body, nullptr, false);
  CHECK(jsp.value("name", "") == "Acid Slide");

  const Resp rc = httpCall(port, "POST", "/api/panel/structure", R"({"action":"rand_channel","ch":1,"keepMode":false})", ck);
  CHECK_EQ(rc.status, 200);
  json jrc = json::parse(rc.body, nullptr, false);
  CHECK(jrc.value("ok", false));
  CHECK(jrc.value("randomHistory", 0) >= 2);

  // 6) Batch edit STEP tie (i=4) & prob (i=5)
  const Resp rb = httpCall(port, "POST", "/api/panel/batch",
                           R"({"edits":[{"t":"st","u":0,"i":4,"v":1},{"t":"st","u":0,"i":5,"v":75}]})", ck);
  CHECK_EQ(rb.status, 200);
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  const Resp rp2 = httpCall(port, "GET", "/api/panel/state", "", ck);
  json jp2 = json::parse(rp2.body, nullptr, false);
  CHECK_EQ(jp2["perf"]["steps"][0][4].get<int>(), 1);
  CHECK_EQ(jp2["perf"]["steps"][0][5].get<int>(), 75);
}

TEST(v09928, i18n_four_languages_v09928) {
  const char* langs[] = {"en", "ja", "zh-Hans", "zh-Hant"};
  const char* keys[] = {
      "ch.randomized", "perf.preset_loaded",
      "patch.menu_rand", "patch.menu_prev_rand", "patch.unsaved_rand", "patch.confirm_rand_keys",
      "patch.rand_loaded", "patch.rand_undone", "patch.rand_undo_empty",
      "web.rand_ok", "web.rand_undo_ok", "web.rand_undo_empty",
      "web.unsaved_rand", "web.rand_btn", "web.rand_undo_tip",
      "web.panel_rand_short", "web.panel_rand_same", "web.panel_rand_any",
      "web.panel_step_preset", "web.panel_step_tie", "web.panel_step_prob",
  };
  for (const char* code : langs) {
    const fs::path p = fs::path(OG_SOURCE_DIR) / "lang" / (std::string(code) + ".json");
    std::ifstream f(p);
    REQUIRE(f.is_open());
    json j = json::parse(f, nullptr, false);
    REQUIRE(!j.is_discarded());
    const auto& strs = j["strings"];
    for (const char* k : keys) {
      CHECK(strs.contains(k));
      if (strs.contains(k)) {
        CHECK(!strs[k].get<std::string>().empty());
      }
    }
  }
}

}  // namespace
