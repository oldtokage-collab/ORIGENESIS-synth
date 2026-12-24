// v0.99.24: channel layer copy (engine + device UI + Web API) and VOICE lyrics
// guidance (A) + live syllable preview with skipped character spans (B).
#include "test.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <nlohmann/json.hpp>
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
#include "core/lyrics.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "i18n.h"
#include "input/input.h"
#include "synth.h"
#include "web_server.h"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

using namespace og;
using og::ui::Key;

#ifdef _WIN32
using TestSock = SOCKET;
void closeTestSock(TestSock s) { closesocket(s); }
#else
using TestSock = int;
void closeTestSock(TestSock s) { close(s); }
#endif

ui::Fonts& fonts() {
  static ui::Fonts f;
  static bool once = false;
  if (!once) {
    once = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
  }
  return f;
}

std::string langDir() { return std::string(OG_SOURCE_DIR) + "/lang"; }

std::string freshDir(const char* name) {
  static int seq = 0;
  const fs::path p = fs::path(OG_TEST_TMP_DIR) / ("og_v09924_" + std::string(name) + "_" + std::to_string(++seq));
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p);
  return p.string();
}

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
  if (method == "POST")
    req += "X-OG-Web: 1\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n";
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
    const size_t end = hdr.find(';', ck + 12), eol = hdr.find("\r\n", ck + 12);
    const size_t cut = std::min(end, eol);
    if (cut != std::string::npos) r.cookie = hdr.substr(ck + 12, cut - (ck + 12));
  }
  return r;
}

struct UiRig {
  Engine engine;
  ui::Synth synth;
  ui::App app;
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;

  UiRig() : synth(engine), app(fonts(), &synth) {
    engine.prepare(48000.0);
    synth.setBackgroundEdits(false);
    synth.useInitPatch();
    app.draw(canvas, ms, true);
  }

  void tap(Key k) {
    std::vector<ui::KeyAction> a;
    in.keyDown(k, ms, a);
    for (const auto& ev : a) app.handle(ev, ms);
    ms += 20.0;
    a.clear();
    in.keyUp(k, ms, a);
    for (const auto& ev : a) app.handle(ev, ms);
    app.publishKeys();
    app.draw(canvas, ms, false);
    ms += 10.0;
  }
};

}  // namespace

TEST(layer_lyrics, copy_channel_engine_and_mod_retarget) {
  Patch p = makeInitPatch();
  // Configure CH A with FM mode, slot 1 Filter, slot 2 Shaper, split, and pan.
  p.channels[0].enabled = true;
  p.channels[0].setMode(SynthMode::FM);
  p.channels[0].level = 0.65f;
  p.channels[0].pan = -0.3f;
  p.channels[0].keyLow = 36;
  p.channels[0].keyHigh = 84;
  p.channels[0].slots[0].setType(ProcType::Filter);
  p.channels[0].slots[0].params[0] = 0.42f;
  p.channels[0].slots[1].setType(ProcType::Shaper);

  // Put a stale route targeting CH B, a global route, and routes targeting CH A
  // (including AMode9 at the end of ModDest enum and Slot1/Slot2/Level).
  p.matrix[0] = {ModSource::Lfo1, ModDest::ChALevel, 0.25f, ModSource::None, 1, 1};
  p.matrix[1] = {ModSource::Velocity, ModDest::AMode9, 0.5f, ModSource::None, 1, 1};
  p.matrix[2] = {ModSource::ModWheel, ModDest::ASlot1P1, 0.6f, ModSource::None, 1, 1};
  p.matrix[3] = {ModSource::ImuTiltX, ModDest::ASlot2P2, -0.4f, ModSource::None, 1, 1};
  p.matrix[4] = {ModSource::Lfo2, ModDest::ChBLevel, 0.9f, ModSource::None, 1, 1};   // stale CH B -> cleared
  p.matrix[5] = {ModSource::Lfo3, ModDest::FxReverbP1, 0.3f, ModSource::None, 1, 1};  // global FX -> untouched

  const ChannelCopyResult res = copyChannel(p, 0, 1);
  CHECK(res.copied);
  CHECK_EQ(res.modCopied, 4);
  CHECK_EQ(res.modSkipped, 0);

  // ChannelPatch fields copied cleanly.
  CHECK(p.channels[1].enabled);
  CHECK(p.channels[1].mode == SynthMode::FM);
  CHECK(p.channels[1].level == 0.65f);
  CHECK(p.channels[1].pan == -0.3f);
  CHECK_EQ(p.channels[1].keyLow, 36);
  CHECK_EQ(p.channels[1].keyHigh, 84);
  CHECK(p.channels[1].slots[0].type == ProcType::Filter);
  CHECK(p.channels[1].slots[0].params[0] == 0.42f);
  CHECK(p.channels[1].slots[1].type == ProcType::Shaper);

  // Verify retargeted routes exist for CH B, stale 0.9 route is gone, and FX route remains.
  bool foundLevel = false, foundMode9 = false, foundSlot1 = false, foundSlot2 = false, foundFx = false, foundStale = false;
  for (const ModSlot& m : p.matrix) {
    if (m.dest == ModDest::ChBLevel && m.source == ModSource::Lfo1 && m.amount == 0.25f) foundLevel = true;
    if (m.dest == ModDest::ChBLevel && m.source == ModSource::Lfo2) foundStale = true;
    if (m.dest == ModDest::BMode9 && m.source == ModSource::Velocity && m.amount == 0.5f) foundMode9 = true;
    if (m.dest == ModDest::BSlot1P1 && m.source == ModSource::ModWheel && m.amount == 0.6f) foundSlot1 = true;
    if (m.dest == ModDest::BSlot2P2 && m.source == ModSource::ImuTiltX && m.amount == -0.4f) foundSlot2 = true;
    if (m.dest == ModDest::FxReverbP1 && m.source == ModSource::Lfo3 && m.amount == 0.3f) foundFx = true;
  }
  CHECK(foundLevel);
  CHECK(foundMode9);
  CHECK(foundSlot1);
  CHECK(foundSlot2);
  CHECK(foundFx);
  CHECK(!foundStale);

  // Matrix-full overflow test: fill remaining slots with global routes and copy CH A -> CH C.
  for (ModSlot& m : p.matrix) {
    if (m.source == ModSource::None && m.dest == ModDest::None) {
      m = {ModSource::Lfo4, ModDest::Pitch, 0.1f, ModSource::None, 1, 1};
    }
  }
  const ChannelCopyResult fullRes = copyChannel(p, 0, 2);
  CHECK(fullRes.copied);
  CHECK(p.channels[2].enabled);
  CHECK_EQ(fullRes.modCopied, 0);
  CHECK_EQ(fullRes.modSkipped, 4);
}

TEST(layer_lyrics, copy_channel_device_ui_amp_and_off_softkeys) {
  ui::setLanguage(langDir(), "en");
  UiRig r;
  // CH A is enabled (VA), CH B & CH C are OFF. Set a distinctive mode & MOD on CH A.
  r.synth.setChannelMode(0, true, SynthMode::FM);
  r.synth.setMatrixSlot(0, {ModSource::Lfo1, ModDest::AMode1, 0.5f, ModSource::None, 1, 1});

  // 1. Go to CH B (OFF): SOURCE soft keys offer FROM A (enabled) and FROM C (disabled).
  r.tap(Key::Tab);  // A
  r.tap(Key::Tab);  // B
  REQUIRE(r.app.tab() == ui::Tab::B);
  const ui::SoftKeys sk = r.app.channelScreen().softKeys(1);
  CHECK(sk[0].label == "FROM A");
  CHECK(!sk[0].disabled);
  CHECK(sk[1].label == "FROM C");
  CHECK(sk[1].disabled);

  // Press soft key 4 (FROM A): copies immediately without confirmation because CH B is OFF.
  r.tap(Key::K4);
  CHECK(!r.app.channelScreen().questionOpen());
  CHECK(r.synth.patch().channels[1].enabled);
  CHECK(r.synth.patch().channels[1].mode == SynthMode::FM);
  bool hasBMod = false;
  for (const ModSlot& m : r.synth.patch().matrix)
    if (m.dest == ModDest::BMode1 && m.source == ModSource::Lfo1) hasBMod = true;
  CHECK(hasBMod);

  // 2. Now change CH A to West and copy CH A -> CH B via AMP's trailing COPY TO row:
  // since CH B is enabled, a confirmation dialog appears first.
  r.synth.setChannelMode(0, true, SynthMode::West);
  // Move back to Tab A (currently on B; Shift+Tab or wrap)
  while (r.app.tab() != ui::Tab::A) r.tap(Key::Tab);
  // Go to AMP page (index 3) and enter body, scroll to last row (COPY TO).
  r.tap(Key::F);  // wrap up from SOURCE (0) to AMP (3)
  CHECK_EQ(r.app.channelScreen().state(0).page, 3);
  r.tap(Key::Enter);  // into AMP body
  const auto ampRows = r.app.channelScreen().rows(0);
  REQUIRE(!ampRows.empty());
  // v0.99.35: the rows of the whole patch (a heading and three) follow COPY TO.
  const size_t copyRow = ampRows.size() - 5;
  CHECK(ampRows[copyRow].kind == ui::ChannelScreen::Row::CopyTo);
  for (size_t i = 0; i < copyRow; ++i) r.tap(Key::X);
  // Default target on CH A is B -> press Enter: opens overwrite confirmation.
  r.tap(Key::Enter);
  CHECK(r.app.channelScreen().questionOpen());
  // ESC cancels without overwriting.
  r.tap(Key::Esc);
  CHECK(!r.app.channelScreen().questionOpen());
  CHECK(r.synth.patch().channels[1].mode == SynthMode::FM);
  // Enter again -> confirm with Enter -> overwrites CH B with West.
  r.tap(Key::Enter);
  CHECK(r.app.channelScreen().questionOpen());
  r.tap(Key::Enter);
  CHECK(!r.app.channelScreen().questionOpen());
  CHECK(r.synth.patch().channels[1].mode == SynthMode::West);

  // Switch target from B -> C with Right arrow (C) and copy to OFF CH C (no confirm).
  r.tap(Key::C);
  r.tap(Key::Enter);
  CHECK(!r.app.channelScreen().questionOpen());
  CHECK(r.synth.patch().channels[2].enabled);
  CHECK(r.synth.patch().channels[2].mode == SynthMode::West);
}

TEST(layer_lyrics, lyrics_detailed_spans_30_examples_and_i18n) {
  // Exact byte spans of unreadable letters in English text.
  const LyricsPreview hw = parseLyricsDetailed("hello world");
  CHECK_EQ(hw.count, 3);
  REQUIRE(hw.skipped.size() == 3);
  CHECK_EQ(hw.skipped[0].start, 8);   // 'r'
  CHECK_EQ(hw.skipped[0].len, 1);
  CHECK_EQ(hw.skipped[1].start, 9);   // 'l'
  CHECK_EQ(hw.skipped[2].start, 10);  // 'd'

  const LyricsPreview sky = parseLyricsDetailed("sky");
  CHECK_EQ(sky.count, 0);
  REQUIRE(sky.skipped.size() == 3);
  CHECK_EQ(sky.skipped[0].start, 0);
  CHECK_EQ(sky.skipped[1].start, 1);
  CHECK_EQ(sky.skipped[2].start, 2);

  // Over 64 syllables sets truncated = true.
  std::string many;
  for (int i = 0; i < 70; ++i) many += "a ";
  const LyricsPreview big = parseLyricsDetailed(many.c_str());
  CHECK_EQ(big.count, kMaxSyllables);
  CHECK(big.truncated);

  // All 30 English examples in the Web guide and docs/voice.md must parse cleanly with 0 skipped spans.
  static const char* const kExamples30[] = {
      "ha ro wa ru do", "ro bo tto", "myu ji kku", "shi n se sa i za", "ko n pyu ta", "sa i ba",
      "de ji ta ru", "e re ku to ri kku", "do ri mu", "su ta", "na i to", "ra i to",
      "ra bu", "ha to", "bo i su", "sa u n do", "ri zu mu", "me ro dhi",
      "ha mo ni", "gu ru bu", "su pe su", "su ka i", "wa ru do", "ta i mu",
      "pa thi", "sa n kyu", "gu ddo na i to", "we ru ka mu", "o ri ji n", "je ne shi su",
  };
  for (const char* ex : kExamples30) {
    const LyricsPreview pv = parseLyricsDetailed(ex);
    CHECK(pv.count > 0);
    CHECK(pv.skipped.empty());
  }

  // All 4 languages define the new layer-copy and lyrics-guide keys.
  static const char* const kNewKeys[] = {
      "ch.lyrics_hint", "ch.copy_src_off", "ch.copy_confirm", "ch.copy_keys",
      "ch.copied", "ch.copied_mod", "ch.copied_mod_full",
      "web.panel_lyrics_guide_title", "web.panel_lyrics_guide_tip",
      "web.panel_lyrics_guide_sounds", "web.panel_lyrics_guide_examples",
      "web.panel_lyrics_unreadable", "web.panel_lyrics_max",
      "web.panel_copy_to", "web.panel_copy_short", "web.panel_copy_confirm",
      // English lyrics.
      "ch.lyrics_over", "ch.lyrics_over_bytes", "ch.lyrics_max", "ch.lyrics_unread", "ch.lyrics_no_words",
      "ch.lyrics_hint_en", "ch.lyrics_reading", "ch.lyrics_fix", "ch.lyrics_undone", "ch.lyrics_redone",
      "ch.lyrics_no_undo", "ch.lyrics_key_switch", "ch.lyrics_key_romaji", "ch.lyrics_key_ok",
      "ch.lyrics_key_cancel", "ch.lyrics_key_english", "ch.lyrics_key_undo", "ch.lyrics_key_fit",
      "ch.lyrics_key_edit", "web.panel_lyrics_ph_en", "web.panel_lyrics_to_romaji",
      "web.panel_lyrics_to_romaji_fit", "web.panel_lyrics_back_english", "web.panel_lyrics_undo",
      "web.panel_lyrics_redo", "web.panel_lyrics_applied", "web.panel_lyrics_over",
      "web.panel_lyrics_over_bytes", "web.panel_lyrics_en_skip", "web.panel_lyrics_guide_english",
  };
  for (const char* lang : {"en", "ja", "zh-Hans", "zh-Hant"}) {
    std::string err;
    REQUIRE(ui::setLanguage(langDir(), lang, &err));
    for (const char* key : kNewKeys) CHECK(ui::tr(key) != key);
  }
  ui::setLanguage(langDir(), "en");
}

TEST(layer_lyrics, web_copy_channel_and_lyrics_preview_api) {
  const std::string root = freshDir("web");
  fs::create_directories(fs::path(root) / "Patches");
  Engine engine;
  engine.prepare(48000.0, 256);
  ui::Synth synth(engine);
  synth.setBackgroundEdits(false);
  synth.setSettingsDir(root);
  synth.scanData(root);
  synth.useInitPatch();
  synth.setChannelMode(0, true, SynthMode::FM);
  synth.setMatrixSlot(0, {ModSource::Lfo1, ModDest::AMode1, 0.5f, ModSource::None, 1, 1});
  // Clear edited flag by inspecting current edited state only after lyrics_preview.

  platform::WebServer server;
  platform::WebServerConfig cfg;
  cfg.paths.dataDir = root;
  cfg.paths.factoryDir = (fs::path(OG_SOURCE_DIR) / "patches" / "factory").string();
  cfg.paths.webDir = (fs::path(OG_SOURCE_DIR) / "assets" / "web").string();
  cfg.langDir = langDir();
  cfg.port = 0;
  cfg.bindAddr = "127.0.0.1";
  cfg.fixedPinForTest = "123456";
  std::string err;
  REQUIRE(server.start(cfg, &err));
  const int port = server.boundPort();
  REQUIRE(port > 0);

  std::atomic<bool> runUi{true};
  std::thread uiThread([&]() {
    const auto t0 = std::chrono::steady_clock::now();
    float l[256]{}, r[256]{};
    while (runUi.load()) {
      engine.process(l, r, 256);
      synth.pollLoad();
      const double ms = 100.0 + std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      server.pumpUi(synth, ms, 5, 0.0f, 0.0f);
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
  });

  struct ThreadGuard {
    std::atomic<bool>& run;
    std::thread& th;
    platform::WebServer& srv;
    ~ThreadGuard() {
      run.store(false);
      if (th.joinable()) th.join();
      srv.stop();
    }
  } guard{runUi, uiThread, server};

  // Authenticate.
  std::this_thread::sleep_for(std::chrono::milliseconds(40));
  const Resp auth = httpCall(port, "POST", "/api/auth/login", "{\"pin\":\"123456\"}");
  REQUIRE(auth.status == 200);
  REQUIRE(!auth.cookie.empty());

  // 1. lyrics_preview: read-only, returns syllables + skipped spans without changing patch lyrics.
  const std::string beforeLyrics = synth.patch().lyrics.text.data();
  const Resp pvResp = httpCall(port, "POST", "/api/panel/structure",
                               "{\"action\":\"lyrics_preview\",\"text\":\"ha ro world\"}", auth.cookie);
  REQUIRE(pvResp.status == 200);
  const json pv = json::parse(pvResp.body);
  CHECK(pv["ok"] == true);
  CHECK(pv["count"] == 3);
  CHECK(pv["romaji"].size() == 3);
  CHECK(pv["romaji"][0] == "ha");
  CHECK(pv["romaji"][1] == "ro");
  CHECK(pv["kana"].size() == 3);
  CHECK(pv["kana"][0] == "は");
  CHECK(pv["skipped"].size() == 3);  // r, l, d in "world"
  CHECK(std::string(synth.patch().lyrics.text.data()) == beforeLyrics);

  // 2. copy_channel: CH A -> CH B via Web API copies channel and retargets MOD route.
  const Resp cpResp = httpCall(port, "POST", "/api/panel/structure",
                               "{\"action\":\"copy_channel\",\"ch\":0,\"dst\":1}", auth.cookie);
  REQUIRE(cpResp.status == 200);
  const json cp = json::parse(cpResp.body);
  CHECK(cp["ok"] == true);
  CHECK(cp["modCopied"] == 1);
  CHECK(cp["modSkipped"] == 0);
  CHECK(synth.patch().channels[1].enabled);
  CHECK(synth.patch().channels[1].mode == SynthMode::FM);
  bool foundB = false;
  for (const ModSlot& m : synth.patch().matrix)
    if (m.dest == ModDest::BMode1 && m.source == ModSource::Lfo1) foundB = true;
  CHECK(foundB);

  // Invalid same-channel copy is rejected with 400.
  const Resp badResp = httpCall(port, "POST", "/api/panel/structure",
                                "{\"action\":\"copy_channel\",\"ch\":0,\"dst\":0}", auth.cookie);
  CHECK(badResp.status == 400);
}
