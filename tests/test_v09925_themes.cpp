// v0.99.25: UI colour presets (Glow, Off-White, CUD, High Contrast) across
// settings persistence, device theme palette & knob tokens, SET > DISPLAY,
// i18n strings, and Web Server /theme.js + /api/hello + SSE state sync.
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "gfx/theme.h"
#include "i18n.h"
#include "input/input.h"
#include "settings.h"
#include "synth.h"
#include "test.h"
#include "web_server.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using namespace og;
using namespace og::ui;

namespace {

Fonts& testFonts() {
  static Fonts f;
  static bool loaded = false;
  if (!loaded) {
    loaded = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
  }
  return f;
}

std::string langDir() { return (fs::path(OG_SOURCE_DIR) / "lang").string(); }

std::string freshDir(const char* tag) {
  const fs::path p = fs::path(OG_TEST_TMP_BASE) / (std::string("v09925_") + tag);
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p, ec);
  return p.string();
}

struct ThemeResetGuard {
  ~ThemeResetGuard() { theme::apply(UiTheme::Glow); }
};

struct HttpResp {
  int status = 0;
  std::string body;
};

HttpResp httpGetLocal(int port, const std::string& path) {
  HttpResp out;
#ifdef _WIN32
  WSADATA wsa{};
  WSAStartup(MAKEWORD(2, 2), &wsa);
  SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s == INVALID_SOCKET) return out;
#else
  int s = ::socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0) return out;
#endif
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<uint16_t>(port));
  inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
  if (::connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
    const std::string req = "GET " + path + " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) +
                            "\r\nConnection: close\r\n\r\n";
    ::send(s, req.c_str(), static_cast<int>(req.size()), 0);
    std::string raw;
    char buf[4096];
    for (;;) {
      const int n = ::recv(s, buf, sizeof(buf), 0);
      if (n <= 0) break;
      raw.append(buf, static_cast<size_t>(n));
    }
    const size_t sp1 = raw.find(' ');
    if (sp1 != std::string::npos) out.status = std::atoi(raw.c_str() + sp1 + 1);
    const size_t sep = raw.find("\r\n\r\n");
    if (sep != std::string::npos) out.body = raw.substr(sep + 4);
  }
#ifdef _WIN32
  ::closesocket(s);
#else
  ::close(s);
#endif
  return out;
}

int luma(Color c) {
  const int r = static_cast<int>((c >> 16) & 255);
  const int g = static_cast<int>((c >> 8) & 255);
  const int b = static_cast<int>(c & 255);
  return (r * 299 + g * 587 + b * 114) / 1000;
}

}  // namespace

TEST(ui_themes, settings_enum_names_and_json_roundtrip) {
  CHECK_EQ(static_cast<int>(UiTheme::Glow), 0);
  CHECK_EQ(static_cast<int>(UiTheme::OffWhite), 1);
  CHECK_EQ(static_cast<int>(UiTheme::Cud), 2);
  CHECK_EQ(static_cast<int>(UiTheme::HighContrast), 3);

  CHECK(std::string(uiThemeLabel(UiTheme::Glow)) == "GLOW");
  CHECK(std::string(uiThemeLabel(UiTheme::OffWhite)) == "OFF-WHITE");
  CHECK(std::string(uiThemeLabel(UiTheme::Cud)) == "CUD");
  CHECK(std::string(uiThemeLabel(UiTheme::HighContrast)) == "HIGH CONTRAST");
  CHECK(std::string(uiThemeShortLabel(UiTheme::HighContrast)) == "HI-CONT");

  for (int i = 0; i < kUiThemeCount; ++i) {
    const UiTheme th = static_cast<UiTheme>(i);
    UiTheme parsed = UiTheme::Glow;
    CHECK(uiThemeFromName(uiThemeName(th), parsed));
    CHECK(parsed == th);

    Settings s;
    s.device.uiTheme = th;
    Settings back;
    CHECK(settingsFromJson(settingsToJson(s), back).ok);
    CHECK(back.device.uiTheme == th);
  }

  // Aliases & backward compatibility (missing / unknown defaults to Glow).
  UiTheme parsed = UiTheme::Glow;
  CHECK(uiThemeFromName("hc", parsed) && parsed == UiTheme::HighContrast);
  CHECK(uiThemeFromName("off-white", parsed) && parsed == UiTheme::OffWhite);
  CHECK(!uiThemeFromName("nonexistent", parsed));

  Settings oldBack;
  CHECK(settingsFromJson(R"({"format":4,"display":{"screen_off":30}})", oldBack).ok);
  CHECK_EQ(oldBack.device.screenOffSec, 30);
  CHECK(oldBack.device.uiTheme == UiTheme::Glow);
}

TEST(ui_themes, palettes_accents_knob_tokens_and_invariants) {
  ThemeResetGuard guard;

  // 1. Glow preserves exact UI_SPEC 2.1 tokens.
  theme::apply(UiTheme::Glow);
  CHECK(!theme::isLight());
  CHECK_EQ(theme::bg, 0x07090Du);
  CHECK_EQ(theme::accent, 0xFF4D5Eu);
  CHECK_EQ(theme::chB, 0x3DDC84u);
  CHECK_EQ(theme::chC, 0x5B8CFFu);
  CHECK(theme::glowScale > 0.9f);

  // 2. Off-White: light ground, dark highlight, scannable QR, uninverted piano, visible resting dots.
  theme::apply(UiTheme::OffWhite);
  CHECK(theme::isLight());
  CHECK(luma(theme::bg) > 220);
  CHECK(luma(theme::text) < 50);
  CHECK(luma(theme::highlight) < 50);
  CHECK_EQ(theme::qrLight, 0xFFFFFFu);
  CHECK_EQ(theme::qrDark, 0x000000u);
  CHECK(luma(theme::keyWhite) > luma(theme::keyBlack) + 150);
  CHECK(theme::dotDimMix >= 0.45f);
  const theme::Accent owB = theme::accentFor(theme::chB);
  CHECK(luma(owB.bg) > 200);
  CHECK(luma(owB.bg2) > 220);
  CHECK_EQ(owB.knob, theme::chB);

  // 3. CUD: distinct channel hues.
  theme::apply(UiTheme::Cud);
  CHECK(!theme::isLight());
  CHECK_EQ(theme::chA, 0xFF4B00u);
  CHECK_EQ(theme::chB, 0x38E5A2u);
  CHECK_EQ(theme::chC, 0x588CFFu);

  // 4. High Contrast: pure black, white text, near-white text3, zero glow, bright resting dots.
  theme::apply(UiTheme::HighContrast);
  CHECK(!theme::isLight());
  CHECK_EQ(theme::bg, 0x000000u);
  CHECK_EQ(theme::surface, 0x000000u);
  CHECK_EQ(theme::text, 0xFFFFFFu);
  CHECK(luma(theme::text3) >= 225);
  CHECK(theme::glowScale == 0.0f);
  CHECK(theme::dotDimMix >= 0.50f);
  const theme::Accent hcA = theme::accentFor(theme::chA);
  CHECK_EQ(hcA.knob, theme::chA);
  CHECK(hcA.knobGlow != 0u);
}

TEST(ui_themes, set_display_switches_theme_and_persists) {
  ThemeResetGuard guard;
  const std::string dir = freshDir("set_display");
  Engine engine;
  engine.prepare(48000.0, 256);
  Synth synth(engine);
  synth.setSettingsDir(dir);
  synth.useInitPatch();

  App app(testFonts(), &synth);
  Canvas canvas;
  // Switch to SET tab, move to DISPLAY page, enter body, press Right on row 0 (THEME).
  auto press = [&](Key k) {
    Input in;
    std::vector<KeyAction> acts;
    in.keyDown(k, 100.0, acts);
    in.keyUp(k, 110.0, acts);
    for (const auto& a : acts) app.handle(a, 110.0);
    app.draw(canvas, 120.0);
  };
  while (app.tab() != Tab::Set) press(Key::Tab);
  // Reset SET page to 0, then move down to Display (F=up, X=down, Z=left, C=right).
  for (int i = 0; i < SetScreen::kPages; ++i) press(Key::F);
  for (int i = 0; i < SetScreen::Display; ++i) press(Key::X);
  press(Key::C);  // enter DISPLAY body (row 0 = THEME)
  CHECK(synth.device().uiTheme == UiTheme::Glow);
  press(Key::C);  // Glow -> OffWhite
  CHECK(synth.device().uiTheme == UiTheme::OffWhite);
  CHECK(theme::currentTheme() == UiTheme::OffWhite);
  press(Key::Enter);  // OffWhite -> Cud
  CHECK(synth.device().uiTheme == UiTheme::Cud);
  CHECK(theme::currentTheme() == UiTheme::Cud);
  press(Key::C);  // Cud -> HighContrast
  CHECK(synth.device().uiTheme == UiTheme::HighContrast);
  CHECK(theme::currentTheme() == UiTheme::HighContrast);

  // Row 1 is still SCREEN OFF.
  press(Key::X);
  const int beforeOff = synth.device().screenOffSec;
  press(Key::C);
  CHECK(synth.device().screenOffSec != beforeOff);

  // Verify settings.json saved the theme and a fresh App restores it.
  theme::apply(UiTheme::Glow);
  Engine engine2;
  engine2.prepare(48000.0, 256);
  Synth synth2(engine2);
  synth2.setSettingsDir(dir);
  CHECK(synth2.device().uiTheme == UiTheme::HighContrast);
  App app2(testFonts(), &synth2);
  CHECK(theme::currentTheme() == UiTheme::HighContrast);
}

TEST(ui_themes, i18n_and_web_server_expose_theme) {
  ThemeResetGuard guard;
  for (const char* lang : {"en", "ja", "zh-Hans", "zh-Hant"}) {
    std::string err;
    REQUIRE(setLanguage(langDir(), lang, &err));
    CHECK(tr("set.theme_note") != "set.theme_note");
    CHECK(tr("web.theme_auto") != "web.theme_auto");
    CHECK(tr("web.theme_label") != "web.theme_label");
  }
  setLanguage(langDir(), "en");

  const std::string dir = freshDir("web_theme");
  fs::create_directories(fs::path(dir) / "Patches");
  Engine engine;
  engine.prepare(48000.0, 256);
  Synth synth(engine);
  synth.setBackgroundEdits(false);
  synth.setSettingsDir(dir);
  synth.scanData(dir);
  synth.useInitPatch();
  DeviceSettings d = synth.device();
  d.uiTheme = UiTheme::Cud;
  synth.setDevice(d);

  platform::WebServer server;
  platform::WebServerConfig cfg;
  cfg.paths.dataDir = dir;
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

  server.pumpUi(synth, 100.0, 5, 0.0f, 0.0f);

  const HttpResp hello = httpGetLocal(port, "/api/hello");
  CHECK_EQ(hello.status, 200);
  CHECK(hello.body.find("\"deviceTheme\":\"cud\"") != std::string::npos);

  const HttpResp js = httpGetLocal(port, "/theme.js");
  CHECK_EQ(js.status, 200);
  CHECK(js.body.find("OGTheme") != std::string::npos);

  server.stop();
}

TEST(ui_themes, text_face_space_has_minimum_advance) {
  Fonts& f = testFonts();
  // At kTiny (7 px), ASCII space in Face::Text must stay clearly visible (>= 3 px).
  const int spaced = f.width(Face::Text, theme::kTiny, "Web Editor");
  const int joined = f.width(Face::Text, theme::kTiny, "WebEditor");
  CHECK(spaced - joined >= 3);
  const int oneSpace = f.width(Face::Text, theme::kTiny, " ");
  CHECK(oneSpace >= 3);
}
