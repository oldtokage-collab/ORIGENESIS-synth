// v0.99.27 (V1_CHECKLIST A8):
// - Web keyboard direct MIDI note events (3-octave PC / 2-octave touch + glissando)
// - Easter Egg #1: Screen-edge sitting chibi lizard (30 s idle + sound, key hides,
//   SET > DISPLAY > LIZARD ON/OFF persisted in settings.json, 4-theme clip safety)
// - Easter Egg #2: SET > INFO Up Up Down Down Left Right Left Right B A secret
//   8-bit patch ("8-Bit Chiptune Arp", unlisted, reversible, sparkle + toast)
#include "test.h"

#include <atomic>
#include <chrono>
#include <cstring>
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
#include "easter_eggs.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "gfx/theme.h"
#include "i18n.h"
#include "input/input.h"
#include "key_router.h"
#include "settings.h"
#include "synth.h"
#include "web_server.h"
#include "response_json.h"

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
  const fs::path p = fs::path(OG_TEST_TMP_BASE) / ("v09927_" + std::string(tag) + "_" + std::to_string(++seq));
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p, ec);
  return p.string();
}

struct ThemeGuard {
  ~ThemeGuard() { theme::apply(UiTheme::Glow); }
};

void pressKey(App& app, Key k, double ms, uint8_t mods = 0) {
  KeyAction down{KeyAction::Press, k, mods, ms};
  KeyAction up{KeyAction::Release, k, mods, ms + 10.0};
  app.handle(down, ms);
  app.handle(up, ms + 10.0);
}

bool rectPixelsEqual(const Canvas& a, const Canvas& b, const Rect& r) {
  const int x0 = std::max(0, r.x);
  const int y0 = std::max(0, r.y);
  const int x1 = std::min(kScreenW, r.right());
  const int y1 = std::min(kScreenH, r.bottom());
  for (int y = y0; y < y1; ++y) {
    const uint32_t* pa = a.pixels().data() + y * kScreenW + x0;
    const uint32_t* pb = b.pixels().data() + y * kScreenW + x0;
    if (std::memcmp(pa, pb, static_cast<size_t>(x1 - x0) * sizeof(uint32_t)) != 0) return false;
  }
  return true;
}

TEST(v09927, lizard_timing_hide_and_theme_bounds) {
  ThemeGuard tg;
  ScreenLizard liz;
  liz.reset(0.0);

  // Silent or below 30 s idle: stays hidden.
  for (double t = 0.0; t <= 29500.0; t += 100.0) {
    liz.update(t, true, true, 0.5f);
    CHECK(!liz.visible());
  }
  // At 30.0 s with audio sounding: begins sliding in and reaches full visibility.
  for (double t = 30000.0; t <= 31000.0; t += 50.0) {
    liz.update(t, true, true, 0.6f);
  }
  CHECK(liz.visible());
  CHECK(liz.progress() >= 0.99f);

  // Groove animation toggles frames while audio plays.
  int seen0 = 0, seen1 = 0;
  for (double t = 31050.0; t <= 32500.0; t += 40.0) {
    liz.update(t, true, true, 0.7f);
    if (liz.frame() == 0) ++seen0;
    else ++seen1;
  }
  CHECK(seen0 > 0 && seen1 > 0);

  // Any key press immediately starts hiding it and fully hides within 300 ms.
  liz.onKey(32600.0);
  for (double t = 32650.0; t <= 33100.0; t += 40.0) {
    liz.update(t, true, true, 0.6f);
  }
  CHECK(!liz.visible());

  // Disabled setting keeps it hidden even past 30 s.
  for (double t = 33200.0; t <= 65000.0; t += 200.0) {
    liz.update(t, false, true, 0.8f);
    CHECK(!liz.visible());
  }

  // Drawing stays strictly inside the bottom-right empty margin (x >= 299, y >= 136)
  // and leaves soft keys (x = 0..298) untouched across all 4 colour themes.
  for (int ti = 0; ti < kUiThemeCount; ++ti) {
    theme::apply(static_cast<UiTheme>(ti));
    Canvas before, after;
    before.clear(theme::bg);
    after.clear(theme::bg);
    liz.forceShow(true);
    liz.draw(after);
    CHECK(rectPixelsEqual(before, after, Rect{0, 0, kScreenW, kSoftTop + 1}));
    CHECK(rectPixelsEqual(before, after, Rect{0, kSoftTop + 1, 299, kScreenH - kSoftTop - 1}));
    CHECK(!rectPixelsEqual(before, after, Rect{299, kSoftTop + 1, kScreenW - 299, kScreenH - kSoftTop - 1}));
  }
}

TEST(v09927, lizard_setting_persistence_and_i18n) {
  // Default is ON.
  Settings def;
  CHECK(def.device.lizard == true);

  // Save with lizard = false and reload.
  Settings s;
  s.device.lizard = false;
  const std::string j = settingsToJson(s);
  Settings loaded;
  const SettingsIoResult r = settingsFromJson(j, loaded);
  CHECK(r.ok);
  CHECK(loaded.device.lizard == false);

  // Backwards compatibility: old settings JSON without display.lizard defaults to true.
  Settings legacy;
  const SettingsIoResult r2 = settingsFromJson(R"({"format":4,"device":{"display":{"screen_off":60,"theme":"glow"}}})", legacy);
  CHECK(r2.ok);
  CHECK(legacy.device.lizard == true);

  // 4-language strings exist for LIZARD help and secret patch toast.
  const std::string ldir = (fs::path(OG_SOURCE_DIR) / "lang").string();
  for (const char* code : {"en", "ja", "zh-Hans", "zh-Hant"}) {
    std::string err;
    CHECK(setLanguage(ldir, code, &err));
    CHECK(tr("set.lizard_note") != "set.lizard_note");
    CHECK(tr("set.secret_patch_loaded") != "set.secret_patch_loaded");
  }
  std::string err;
  setLanguage(ldir, "en", &err);
}

TEST(v09927, secret_code_and_hidden_patch) {
  // Tracker unit check (including extra Up prefix fallback and mismatch reset).
  SecretCodeTracker trk;
  const Key seq[10] = {Key::F, Key::F, Key::X, Key::X, Key::Z, Key::C, Key::Z, Key::C, Key::B, Key::A};
  // Extra leading Up should still complete cleanly.
  CHECK(!trk.feed(Key::F));
  for (int i = 0; i < 9; ++i) CHECK(!trk.feed(seq[i]));
  CHECK(trk.feed(seq[9]));
  CHECK(trk.matched() == 0);
  // Wrong key resets.
  CHECK(!trk.feed(Key::F));
  CHECK(!trk.feed(Key::Q));
  CHECK(trk.matched() == 0);

  // Full App + Synth integration on SET > INFO.
  Engine engine;
  engine.prepare(48000.0);
  Synth synth(engine);
  const int initialCount = synth.scanData(OG_TEST_DATA_DIR);
  CHECK(initialCount > 0);
  CHECK(synth.selectPatch(0));
  const std::string firstPatchName = synth.patchName();

  App app(testFonts(), &synth);
  Canvas canvas;
  double t = 100.0;
  app.draw(canvas, t, true);

  // Navigate to SET tab (Shift+Tab from Play wraps to Set).
  pressKey(app, Key::Tab, t += 50.0, ModShift);
  CHECK(app.tab() == Tab::Set);
  // Step up once from MIDI wraps to INFO (page 7).
  pressKey(app, Key::F, t += 50.0);
  CHECK(app.setScreen().state().page == SetScreen::Info);

  // Enter INFO body and input Up Up Down Down Left Right Left Right B A.
  pressKey(app, Key::Enter, t += 50.0);
  CHECK(app.setScreen().state().body);
  for (Key k : seq) pressKey(app, k, t += 50.0);
  app.draw(canvas, t += 50.0, true);

  CHECK(synth.patchName() == "8-Bit Chiptune Arp");
  CHECK(synth.patchIndex() == -1);           // unlisted
  CHECK(synth.patchCount() == initialCount); // library unchanged
  CHECK(!synth.edited());
  CHECK(app.setScreen().secretFxActive(t));
  CHECK(!app.toastText().empty());

  // Switching with '0' on PLAY returns cleanly to normal factory patches.
  pressKey(app, Key::Tab, t += 50.0);  // wrap back to Play
  CHECK(app.tab() == Tab::Play);
  pressKey(app, Key::K0, t += 50.0);
  synth.waitLoad();
  app.draw(canvas, t += 50.0, true);
  CHECK(synth.patchIndex() == 0);
  CHECK(synth.patchName() == firstPatchName);

  // Also test SET > DISPLAY > LIZARD toggle via UI.
  pressKey(app, Key::Tab, t += 50.0, ModShift);  // Set
  pressKey(app, Key::Esc, t += 50.0);            // back to column if in body
  // Move from INFO (7) -> CAMERA (6) -> DISPLAY (5).
  pressKey(app, Key::F, t += 50.0);
  pressKey(app, Key::F, t += 50.0);
  CHECK(app.setScreen().state().page == SetScreen::Display);
  pressKey(app, Key::Enter, t += 50.0);
  pressKey(app, Key::X, t += 50.0);
  pressKey(app, Key::X, t += 50.0);
  pressKey(app, Key::X, t += 50.0);  // row 3 = LIZARD
  CHECK(synth.device().lizard == true);
  pressKey(app, Key::Z, t += 50.0);  // Left = OFF
  CHECK(synth.device().lizard == false);
  pressKey(app, Key::C, t += 50.0);  // Right = ON
  CHECK(synth.device().lizard == true);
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

TEST(v09927, web_keys_direct_notes_and_glissando) {
  const std::string root = freshDir("webkeys");
  fs::create_directories(fs::path(root) / "Patches");
  Engine engine;
  engine.prepare(48000.0, 256);
  Synth synth(engine);
  synth.setBackgroundEdits(false);
  synth.setSettingsDir(root);
  synth.scanData(root);
  synth.useInitPatch();
  KeyRouter router;
  router.setEngine(&engine);

  platform::WebServer server;
  platform::WebServerConfig cfg;
  cfg.paths.dataDir = root;
  cfg.paths.factoryDir = (fs::path(OG_SOURCE_DIR) / "patches" / "factory").string();
  cfg.paths.webDir = (fs::path(OG_SOURCE_DIR) / "assets" / "web").string();
  cfg.langDir = (fs::path(OG_SOURCE_DIR) / "lang").string();
  cfg.port = 0;
  cfg.bindAddr = "127.0.0.1";
  cfg.fixedPinForTest = "246810";
  std::string err;
  REQUIRE(server.start(cfg, &err));
  server.setKeyRouter(&router);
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
  std::this_thread::sleep_for(std::chrono::milliseconds(40));

  const Resp login = httpCall(port, "POST", "/api/auth/login", R"({"pin":"246810"})");
  REQUIRE(login.status == 200);
  const std::string ck = login.cookie;

  // Press notes spanning 3 octaves (C3=48, E4=64, B5=83) via direct MIDI note events.
  const Resp r1 = httpCall(port, "POST", "/api/keys",
                           R"({"events":[{"n":48,"d":true},{"n":64,"d":true},{"n":83,"d":true}]})", ck);
  CHECK(r1.status == 200);
  json j1 = json::parse(r1.body, nullptr, false);
  CHECK(!j1.is_discarded() && j1.value("ok", false));
  std::vector<int> held1 = j1["held"].get<std::vector<int>>();
  std::sort(held1.begin(), held1.end());
  CHECK(held1 == (std::vector<int>{48, 64, 83}));

  // Glissando step: release 48, press 50, plus mix with PC key 'a' (60).
  const Resp r2 = httpCall(port, "POST", "/api/keys",
                           R"({"events":[{"n":48,"d":false},{"n":50,"d":true},{"k":"a","d":true}]})", ck);
  CHECK(r2.status == 200);
  json j2 = json::parse(r2.body, nullptr, false);
  CHECK(!j2.is_discarded() && j2.value("ok", false));
  std::vector<int> held2 = j2["held"].get<std::vector<int>>();
  std::sort(held2.begin(), held2.end());
  CHECK(held2 == (std::vector<int>{50, 60, 64, 83}));

  // allOff clears both PC keys and direct MIDI notes.
  const Resp r3 = httpCall(port, "POST", "/api/keys", R"({"events":[],"allOff":true})", ck);
  CHECK(r3.status == 200);
  json j3 = json::parse(r3.body, nullptr, false);
  CHECK(!j3.is_discarded() && j3["held"].empty());

  runUi.store(false);
  uiThread.join();
  server.stop();
}

}  // namespace
