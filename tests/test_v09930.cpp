// v0.99.30 (pre-v1.0 audit, part 2): STEP and the sound.
// Every test here fails on v0.99.29 and uses only what v0.99.29 already had,
// so the same file shows the fault before the fix and its absence after.
//   R5  TIE and PROB of a STEP never reached the audio thread
//   R9  STEP edits flooded the queue to the audio thread: events were lost
//   R14 a preset or RAND wrote over a pattern of one's own without asking
//   S6  a patch that did not fit into the hand-over queue was lost
//   S8  CH > RANDOM took an LFO / envelope another channel uses as its VIA
//   S10 every save read all the patches of the folder again
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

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
#include "core/patch.h"
#include "core/random_patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "i18n.h"
#include "input/input.h"
#include "patch_meta.h"
#include "perform/step_presets.h"
#include "settings.h"
#include "synth.h"
#include "test.h"
#include "web_server.h"

namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;
using namespace og;
using og::ui::App;
using og::ui::Canvas;
using og::ui::Key;
using og::ui::KeyAction;
using og::ui::Synth;
using og::ui::Tab;

constexpr double kSr = 48000.0;
constexpr int kStep16 = 6000;  // 1/16 at 120 BPM

ui::Fonts& testFonts() {
  static ui::Fonts f;
  static bool loaded = false;
  if (!loaded) {
    loaded = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
  }
  return f;
}

fs::path freshDir(const char* tag) {
  static int seq = 0;
  const fs::path p = fs::path(OG_TEST_TMP_DIR) / ("v09930_" + std::string(tag) + "_" + std::to_string(++seq));
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p, ec);
  return p;
}

std::string readRaw(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

bool sameSteps(const StepPattern& a, const StepPattern& b) {
  if (a.length != b.length || a.wrap != b.wrap) return false;
  for (size_t i = 0; i < a.steps.size(); ++i) {
    const ArpStep &x = a.steps[i], &y = b.steps[i];
    if (x.note != y.note || x.oct != y.oct || x.vel != y.vel || x.gate != y.gate || x.tie != y.tie || x.prob != y.prob) return false;
  }
  return true;
}

// The sound of `frames` samples; `onBlock` runs before each block.
std::vector<float> play(Engine& e, int frames) {
  std::vector<float> out;
  std::vector<float> l(120), r(120);
  for (int done = 0; done < frames; done += 120) {
    e.process(l.data(), r.data(), 120);
    out.insert(out.end(), l.begin(), l.end());
  }
  return out;
}

double energy(const std::vector<float>& v, int from, int to) {
  double s = 0.0;
  for (int i = from; i < to && i < static_cast<int>(v.size()); ++i) s += static_cast<double>(v[static_cast<size_t>(i)]) * v[static_cast<size_t>(i)];
  return s;
}

bool silent(const std::vector<float>& v) { return energy(v, 0, static_cast<int>(v.size())) < 1e-9; }

// An engine playing STEP at 1/16, 120 BPM.
struct StepRig {
  Engine engine;
  StepRig() {
    engine.prepare(kSr, 120);
    ArpSettings a;
    a.on = true;
    a.pattern = ArpPattern::Step;
    a.rate = ArpRate::Q16;
    engine.setArpSettings(a);
    engine.postEvent(Event::make(EventType::Tempo, 120.0f));
  }
  std::vector<float> render(const StepPattern& p, int steps) {
    engine.setStepPattern(p);
    engine.postEvent(Event::noteOn(60, 0.8f));
    return play(engine, steps * kStep16);
  }
};

// What sounds in the rest after the first step, before a tied note ends (at half
// of it, gate 50 %). Without TIE the note ended a whole step earlier, and only
// the release of the patch still rings (measured: 15 times less).
double tieEnergy(const std::vector<float>& v) { return energy(v, kStep16 * 12 / 10, kStep16 * 15 / 10); }

StepPattern fourOnly(const ArpStep& first) {  // one step, then three rests
  StepPattern p;
  p.length = 4;
  for (ArpStep& s : p.steps) s = ArpStep{0, 0, 100, 50, false, 100};
  p.steps[0] = first;
  return p;
}

}  // namespace

// --- R5 ---------------------------------------------------------------------------

TEST(v09930, r5_prob_0_is_silent_and_100_sounds) {
  StepRig never, always;
  const std::vector<float> a = never.render(fourOnly({1, 0, 110, 50, false, 0}), 16);
  const std::vector<float> b = always.render(fourOnly({1, 0, 110, 50, false, 100}), 16);
  CHECK(silent(a));
  CHECK(!silent(b));
  CHECK_EQ(never.engine.stats().arpNotes, 0u);
  CHECK_EQ(always.engine.stats().arpNotes, 4u);
}

TEST(v09930, r5_prob_50_plays_some_of_the_steps) {
  StepRig r;
  StepPattern p;
  for (ArpStep& s : p.steps) s = ArpStep{1, 0, 110, 40, false, 50};
  r.render(p, 200);
  const uint32_t n = r.engine.stats().arpNotes;
  CHECK(n > 60u);
  CHECK(n < 140u);
}

TEST(v09930, r5_tie_holds_the_note_into_the_next_step) {
  StepRig off, on;
  const std::vector<float> a = off.render(fourOnly({1, 0, 110, 50, false, 100}), 4);
  const std::vector<float> b = on.render(fourOnly({1, 0, 110, 50, true, 100}), 4);
  const double ea = tieEnergy(a), eb = tieEnergy(b);
  CHECK(eb > 1e-3);
  CHECK(eb > 6.0 * ea);
  CHECK_EQ(on.engine.stats().arpNotes, 1u);
}

TEST(v09930, r5_tie_and_prob_edited_while_it_plays) {
  // From the screens' side: Synth, one field at a time, the sound running.
  Engine engine;
  engine.prepare(kSr, 120);
  Synth synth(engine);
  synth.setBackgroundEdits(false);
  synth.setArpField(ArpParamId::Pattern, static_cast<float>(ArpPattern::Step));
  synth.setArpField(ArpParamId::Rate, static_cast<float>(ArpRate::Q16));
  synth.setArp(true);
  synth.setStepPattern(fourOnly({1, 0, 110, 50, false, 100}));
  synth.noteOn(60, 0.8f);
  auto bar = [&] { return play(engine, 4 * kStep16); };
  const std::vector<float> plain = bar();
  synth.setStepField(0, ArpStepField::Tie, 1.0f);
  const std::vector<float> tied = bar();
  CHECK(tieEnergy(tied) > 6.0 * tieEnergy(plain));
  synth.setStepField(0, ArpStepField::Tie, 0.0f);
  bar();
  CHECK(tieEnergy(bar()) * 6.0 < tieEnergy(tied));
  synth.setStepField(0, ArpStepField::Prob, 0.0f);
  bar();  // what still rings
  CHECK(silent(bar()));
  synth.setStepField(0, ArpStepField::Prob, 100.0f);
  CHECK(!silent(bar()));
}

// --- R9 ---------------------------------------------------------------------------

TEST(v09930, r9_many_step_edits_between_two_blocks_lose_nothing) {
  Engine engine;
  engine.prepare(kSr, 120);
  Synth synth(engine);
  synth.setBackgroundEdits(false);
  synth.noteOn(60, 0.8f);
  play(engine, 4800);
  CHECK(engine.activeVoices() > 0);
  for (int i = 0; i < 64; ++i) synth.setStepField(i % 16, ArpStepField::Vel, static_cast<float>(20 + i));
  synth.noteOff(60);  // lost with the queue full: the note would sound for ever
  CHECK_EQ(engine.stats().droppedEvents, 0u);
  play(engine, 48000 * 3);
  CHECK_EQ(engine.activeVoices(), 0);
}

TEST(v09930, r9_every_preset_in_turn_while_the_sound_stands_still) {
  Engine engine;
  engine.prepare(kSr, 120);
  Synth synth(engine);
  synth.setBackgroundEdits(false);
  synth.setArpField(ArpParamId::Pattern, static_cast<float>(ArpPattern::Step));
  synth.setArpField(ArpParamId::Rate, static_cast<float>(ArpRate::Q16));
  synth.setArp(true);
  play(engine, 480);
  for (int round = 0; round < 4; ++round)
    for (int i = 0; i < kStepPresetCount; ++i) synth.loadStepPreset(i);
  synth.setStepPattern(fourOnly({1, 0, 110, 50, false, 100}));  // the last one counts
  synth.noteOn(60, 0.8f);
  CHECK_EQ(engine.stats().droppedEvents, 0u);
  for (int i = 0; i < 8; ++i) {  // the screen's frames go on
    synth.pollLoad();
    play(engine, 120);
  }
  const uint32_t before = engine.stats().arpNotes;
  play(engine, 16 * kStep16);
  CHECK_EQ(engine.stats().arpNotes - before, 4u);  // one of four steps
}

// --- S6 ---------------------------------------------------------------------------

namespace {

// A data folder with one user patch per name, all in Patches/.
struct Data {
  fs::path root;
  Engine engine;
  Synth synth{engine};
  explicit Data(const char* tag, const std::vector<std::string>& names) : root(freshDir(tag)) {
    for (const char* d : {"Patches", "Samples", "Tapes", "Tables", "Images", "Cards"}) fs::create_directories(root / d);
    engine.prepare(kSr, 120);
    synth.setBackgroundEdits(false);
    synth.setSettingsDir(root.string());
    synth.scanData(root.string());
    for (const std::string& n : names) saveAs(n);
    if (!names.empty()) synth.selectPatch(0);
  }
  bool save(const std::string& name, bool overwrite) {
    Synth::SaveRequest r;
    r.name = name;
    r.overwrite = overwrite;
    std::string err;
    bool exists = false;
    return synth.savePatch(r, false, &err, &exists);
  }
  bool saveAs(const std::string& name) {
    synth.useInitPatch();
    play(engine, 240);
    synth.pollLoad();
    return save(name, false);
  }
  int indexOf(const std::string& file) const {
    const auto& lib = synth.library();
    for (size_t i = 0; i < lib.size(); ++i)
      if (fs::path(lib[i].file).filename().string() == file) return static_cast<int>(i);
    return -1;
  }
  void frames(int n) {
    for (int i = 0; i < n; ++i) {
      synth.pollLoad();
      play(engine, 240);
    }
  }
};

std::vector<std::string> twelve() {
  std::vector<std::string> v;
  for (char c = 'a'; c < 'a' + 12; ++c) v.push_back(std::string("Patch ") + c);
  return v;
}

}  // namespace

TEST(v09930, s6_the_newest_patch_sounds_after_the_audio_stood_still) {
  Data d("s6", twelve());
  d.frames(4);
  // The audio thread stands still: more patches than the queue holds.
  for (int i = 0; i < 12; ++i) d.synth.selectPatch(i);
  const std::string shown = d.synth.patchName();
  CHECK(shown == "Patch l");
  d.frames(8);
  CHECK(std::string(d.engine.currentPatch()->patch.name.data()) == shown);
}

TEST(v09930, s6_an_edit_made_meanwhile_is_not_lost) {
  Data d("s6_edit", twelve());
  d.frames(4);
  for (int i = 0; i < 12; ++i) d.synth.selectPatch(i);
  d.synth.setPatchGainDb(-7.5f);
  d.frames(8);
  CHECK(std::string(d.engine.currentPatch()->patch.name.data()) == "Patch l");
  CHECK_NEAR(d.engine.currentPatch()->patch.gainDb, -7.5f, 1e-4);
}

// --- S8 ---------------------------------------------------------------------------

TEST(v09930, s8_channel_random_leaves_what_another_channel_uses_as_via) {
  int lfoTaken = 0, envTaken = 0;
  for (uint32_t seed = 1; seed <= 300; ++seed) {
    Patch p = makeInitPatch();
    p.channels[1].enabled = true;
    // B's level: velocity, scaled by an LFO; its pan by an envelope.
    const int l = static_cast<int>(seed % config::kNumLfos), e = static_cast<int>(seed % 4u);
    p.lfos[static_cast<size_t>(l)].rateHz = 0.123f;
    p.envelopes[static_cast<size_t>(e)].numPoints = 3;
    p.envelopes[static_cast<size_t>(e)].points[1].time = 777.0f;
    p.matrix[0].source = ModSource::Velocity;
    p.matrix[0].dest = ModDest::ChBLevel;
    p.matrix[0].amount = 0.5f;
    p.matrix[0].via = static_cast<ModSource>(static_cast<int>(ModSource::Lfo1) + l);
    p.matrix[1] = p.matrix[0];
    p.matrix[1].dest = ModDest::ChBPan;
    p.matrix[1].via = static_cast<ModSource>(static_cast<int>(ModSource::Env1) + e);
    const RandomChannelResult r = randomizeChannel(p, 0, false, seed);
    REQUIRE(r.ok);
    if (std::fabs(p.lfos[static_cast<size_t>(l)].rateHz - 0.123f) > 1e-6f) ++lfoTaken;
    const EnvelopeDef& env = p.envelopes[static_cast<size_t>(e)];
    if (env.numPoints != 3 || std::fabs(env.points[1].time - 777.0f) > 1e-3f) ++envTaken;
  }
  CHECK_EQ(lfoTaken, 0);
  CHECK_EQ(envTaken, 0);
}

// --- S10 --------------------------------------------------------------------------

TEST(v09930, s10_a_save_reads_only_the_file_it_wrote) {
  Data d("s10", {"Alpha", "Bravo", "Charlie"});
  // Bravo's file gets another name inside (as long), with its time put back:
  // whoever reads it again sees the new one.
  const fs::path bravo = d.root / "Patches/bravo.json";
  std::string text = readRaw(bravo);
  const size_t at = text.find("Bravo");
  REQUIRE(at != std::string::npos);
  text.replace(at, 5, "Dirty");
  const auto when = fs::last_write_time(bravo);
  {
    std::ofstream f(bravo, std::ios::binary);
    f << text;
  }
  fs::last_write_time(bravo, when);
  d.synth.selectPatch(d.indexOf("alpha.json"));
  d.synth.setPatchGainDb(-3.0f);
  REQUIRE(d.save("Alpha", true));
  CHECK_EQ(d.synth.patchCount(), 3);
  CHECK(d.synth.library()[static_cast<size_t>(d.indexOf("bravo.json"))].name == "Bravo");  // not read
  // Changed as files are changed (a new time): read.
  fs::last_write_time(bravo, when + std::chrono::seconds(5));
  d.synth.rescanLibrary();
  CHECK(d.synth.library()[static_cast<size_t>(d.indexOf("bravo.json"))].name == "Dirty");
}

// --- R14 --------------------------------------------------------------------------

namespace {

struct PerfRig {
  Data& d;
  App app;
  Canvas canvas;
  double t = 100.0;
  explicit PerfRig(Data& data) : d(data), app(testFonts(), &data.synth) {
    ui::setLanguage(std::string(OG_SOURCE_DIR) + "/lang", "en");
    draw();
    for (int i = 0; i < 16 && app.tab() != Tab::Perf; ++i) tap(Key::Tab);
    tap(Key::C);      // the STEP page
    tap(Key::Enter);  // its rows
  }
  void draw() { app.draw(canvas, t += 20.0, true); }
  void tap(Key k, int times = 1) {
    for (int i = 0; i < times; ++i) {
      t += 50.0;
      app.handle(KeyAction{KeyAction::Press, k, 0, t}, t);
      app.handle(KeyAction{KeyAction::Release, k, 0, t + 10.0}, t + 10.0);
      draw();
    }
  }
  int row() { return app.perfScreen().state().stepRow; }
  bool toPreset() {
    const int want = static_cast<int>(ui::PerfScreen::StepRow::Preset);
    for (int i = 0; i < 20 && row() != want; ++i) tap(Key::X);
    return row() == want;
  }
  int chosen() { return app.perfScreen().state().stepPreset; }
  const StepPattern& pattern() { return d.synth.stepPattern(); }
};

}  // namespace

TEST(v09930, r14_a_pattern_of_ones_own_is_asked_for_before_a_preset) {
  Data d("r14_preset", {});
  PerfRig r(d);
  REQUIRE(r.app.perfScreen().state().page == 1);
  REQUIRE(r.toPreset());
  // Nothing there yet, then preset over preset: at once.
  r.tap(Key::Enter);
  CHECK(sameSteps(r.pattern(), stepPreset(r.chosen())));
  for (int i = 0; i < 3; ++i) {
    r.tap(Key::C);
    r.tap(Key::Enter);
    CHECK(sameSteps(r.pattern(), stepPreset(r.chosen())));
  }
  // One value changed: it is one's own.
  d.synth.setStepField(2, ArpStepField::Prob, 35.0f);
  const StepPattern own = r.pattern();
  r.tap(Key::Enter);
  CHECK(sameSteps(r.pattern(), own));
  CHECK(!r.app.perfScreen().message().empty());
  r.tap(Key::C);  // another preset: asked again
  r.tap(Key::Enter);
  CHECK(sameSteps(r.pattern(), own));
  r.t += 2500.0;  // too late: asked again
  r.tap(Key::Enter);
  CHECK(sameSteps(r.pattern(), own));
  r.tap(Key::Enter);
  CHECK(sameSteps(r.pattern(), stepPreset(r.chosen())));
}

TEST(v09930, r14_rand_asks_only_over_a_pattern_of_ones_own) {
  Data d("r14_rand", {});
  PerfRig r(d);
  const StepPattern empty = r.pattern();
  r.tap(Key::K7);  // RAND: nothing there
  const StepPattern first = r.pattern();
  CHECK(!sameSteps(first, empty));
  r.tap(Key::K7);  // and again: trying one after another
  const StepPattern second = r.pattern();
  CHECK(!sameSteps(second, first));
  d.synth.loadStepPreset(4);
  r.tap(Key::K7);  // over a preset
  CHECK(!sameSteps(r.pattern(), stepPreset(4)));
  d.synth.setStepField(0, ArpStepField::Vel, 33.0f);
  const StepPattern own = r.pattern();
  r.tap(Key::K7);
  CHECK(sameSteps(r.pattern(), own));
  r.tap(Key::K7);
  CHECK(!sameSteps(r.pattern(), own));
}

TEST(v09930, r14_a_pattern_read_from_its_slot_is_known_again) {
  Data d("r14_slot", {});
  PerfRig r(d);
  REQUIRE(r.toPreset());
  // Every preset comes back from its file as the preset it was.
  for (int i = 0; i < kStepPresetCount; ++i) {
    d.synth.loadStepPreset(i);
    d.synth.loadPatternSlot(3);
    d.synth.loadPatternSlot(0);
    REQUIRE(sameSteps(r.pattern(), stepPreset(i)));
  }
  r.tap(Key::Enter);
  CHECK(sameSteps(r.pattern(), stepPreset(r.chosen())));
  d.synth.setStepField(1, ArpStepField::Gate, 150.0f);
  const std::string file = readRaw(d.root / "Patterns/1.json");
  d.synth.loadPatternSlot(3);
  d.synth.loadPatternSlot(0);
  r.tap(Key::Enter);  // one's own, from the file: asked, and the file stays
  CHECK(readRaw(d.root / "Patterns/1.json") == file);
}

// --- Web --------------------------------------------------------------------------

namespace {

#ifdef _WIN32
using TestSock = SOCKET;
void closeTestSock(TestSock s) { closesocket(s); }
#else
using TestSock = int;
void closeTestSock(TestSock s) { close(s); }
#endif

struct Resp {
  int status = 0;
  std::string body, cookie;
};

Resp httpCall(int port, const std::string& method, const std::string& path, const std::string& body = "", const std::string& cookie = "") {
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
  std::string req = method + " " + path + " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) + "\r\nConnection: close\r\n";
  if (!cookie.empty()) req += "Cookie: " + cookie + "\r\n";
  if (method == "POST")
    req += "X-OG-Web: 1\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n";
  req += "\r\n" + body;
  for (size_t off = 0; off < req.size();) {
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
  const size_t sp = hdr.find(' ');
  if (sp != std::string::npos) r.status = std::atoi(hdr.c_str() + sp + 1);
  const size_t ck = hdr.find("Set-Cookie: ");
  if (ck != std::string::npos) r.cookie = hdr.substr(ck + 12, std::min(hdr.find(';', ck), hdr.find("\r\n", ck)) - (ck + 12));
  return r;
}

// The Web server on a data folder; the test's own thread is the UI thread
// (`call` runs the request beside it), the audio runs only when asked to.
struct WebRig {
  Data& d;
  platform::WebServer server;
  std::string cookie;
  double ms = 100.0;
  explicit WebRig(Data& data) : d(data) {
    platform::WebServerConfig cfg;
    cfg.paths.dataDir = d.root.string();
    cfg.paths.factoryDir = std::string(OG_SOURCE_DIR) + "/patches/factory";
    cfg.paths.webDir = std::string(OG_SOURCE_DIR) + "/assets/web";
    cfg.langDir = std::string(OG_SOURCE_DIR) + "/lang";
    cfg.port = 0;
    cfg.bindAddr = "127.0.0.1";
    cfg.fixedPinForTest = "135790";
    std::string err;
    if (!server.start(cfg, &err)) return;
    pump();
    cookie = call("POST", "/api/auth/login", R"({"pin":"135790"})").cookie;
  }
  ~WebRig() { server.stop(); }
  void pump() { server.pumpUi(d.synth, ms += 10.0, 5, 0.0f, 0.0f); }
  Resp call(const std::string& method, const std::string& path, const std::string& body = "") {
    Resp r;
    std::atomic<bool> done{false};
    std::thread th([&] {
      r = httpCall(server.boundPort(), method, path, body, cookie);
      done = true;
    });
    while (!done) {
      pump();
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    th.join();
    pump();
    return r;
  }
  Resp structure(const json& j) { return call("POST", "/api/panel/structure", j.dump()); }
};

}  // namespace

TEST(v09930_web, r9_a_batch_of_every_step_field_loses_nothing) {
  Data d("web_r9", {});
  WebRig w(d);
  REQUIRE(!w.cookie.empty());
  play(d.engine, 240);
  // All 96 values within one frame (a request takes 64), the audio not
  // running meanwhile.
  const StepPattern want = stepPreset(15);  // Drift Ambient: TIE and PROB
  json edits[2] = {json::array(), json::array()};
  for (int s = 0; s < kStepCount; ++s) {
    const ArpStep& st = want.steps[static_cast<size_t>(s)];
    const float v[6] = {static_cast<float>(st.note), static_cast<float>(st.oct), static_cast<float>(st.vel),
                        static_cast<float>(st.gate), st.tie ? 1.0f : 0.0f, static_cast<float>(st.prob)};
    for (int f = 0; f < 6; ++f) edits[s / 8].push_back({{"t", "st"}, {"u", s}, {"i", f}, {"v", v[f]}});
  }
  for (const json& e : edits)
    CHECK_EQ(httpCall(w.server.boundPort(), "POST", "/api/panel/batch", json{{"edits", e}, {"commit", true}}.dump(), w.cookie).status, 200);
  w.pump();
  CHECK(sameSteps(d.synth.stepPattern(), want));
  CHECK_EQ(d.engine.stats().droppedEvents, 0u);
}

TEST(v09930_web, r14_the_page_is_asked_before_its_own_pattern_goes) {
  Data d("web_r14", {});
  WebRig w(d);
  REQUIRE(!w.cookie.empty());
  // Nothing there, preset over preset, RAND over a preset: at once.
  CHECK_EQ(w.structure({{"action", "step_preset"}, {"index", 1}}).status, 200);
  CHECK_EQ(w.structure({{"action", "step_preset"}, {"index", 2}}).status, 200);
  CHECK(sameSteps(d.synth.stepPattern(), stepPreset(2)));
  CHECK_EQ(w.structure({{"action", "step_rand"}}).status, 200);
  CHECK_EQ(w.structure({{"action", "step_rand"}}).status, 200);
  // One's own.
  d.synth.setStepField(3, ArpStepField::Vel, 21.0f);
  const StepPattern own = d.synth.stepPattern();
  const std::string file = readRaw(d.root / "Patterns/1.json");
  for (const char* action : {"step_preset", "step_rand"}) {
    const Resp r = w.structure({{"action", action}, {"index", 5}});
    CHECK_EQ(r.status, 409);
    const json j = json::parse(r.body, nullptr, false);
    CHECK(j.is_object() && j.value("own", false));
  }
  CHECK(sameSteps(d.synth.stepPattern(), own));
  CHECK(readRaw(d.root / "Patterns/1.json") == file);
  // Answered yes.
  CHECK_EQ(w.structure({{"action", "step_preset"}, {"index", 5}, {"force", true}}).status, 200);
  CHECK(sameSteps(d.synth.stepPattern(), stepPreset(5)));
}

TEST(v09930_web, r14_a_step_edit_sent_just_before_counts) {
  Data d("web_r14_edit", {});
  WebRig w(d);
  REQUIRE(!w.cookie.empty());
  CHECK_EQ(w.structure({{"action", "step_preset"}, {"index", 1}}).status, 200);
  // The edit and the preset both wait for the same frame.
  const int port = w.server.boundPort();
  CHECK_EQ(httpCall(port, "POST", "/api/panel/batch", R"({"edits":[{"t":"st","u":0,"i":2,"v":44}]})", w.cookie).status, 200);
  std::atomic<bool> done{false};
  Resp r;
  std::thread th([&] {
    r = httpCall(port, "POST", "/api/panel/structure", R"({"action":"step_preset","index":7})", w.cookie);
    done = true;
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  while (!done) {
    w.pump();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  th.join();
  CHECK_EQ(r.status, 409);
  CHECK_EQ(d.synth.stepPattern().steps[0].vel, 44);
}

TEST(v09930_web, r14_four_languages) {
  for (const char* code : {"en", "ja", "zh-Hans", "zh-Hant"}) {
    std::ifstream f(fs::path(OG_SOURCE_DIR) / "lang" / (std::string(code) + ".json"));
    REQUIRE(f.is_open());
    const json j = json::parse(f, nullptr, false);
    REQUIRE(!j.is_discarded());
    for (const char* k : {"perf.own_confirm", "web.step_own_title", "web.step_own_body", "web.step_own_ok"})
      CHECK(j["strings"].contains(k) && !j["strings"][k].get<std::string>().empty());
  }
}
