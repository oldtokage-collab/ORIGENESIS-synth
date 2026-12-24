// v0.99.0.2: Async patch audition on a single resident background worker,
// cooperative cancellation mid-load, rapid switch (last-wins), post-audition
// async restore, per-frame garbage collection in pollLoad(), PATCH > LIST
// SPACE+arrow 150 ms debounce, and Web API + SSE async audition state sync.
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using AudSock = SOCKET;
static constexpr AudSock kAudBadSock = INVALID_SOCKET;
static inline void closeAudSock(AudSock s) {
  if (s != kAudBadSock) closesocket(s);
}
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using AudSock = int;
static constexpr AudSock kAudBadSock = -1;
static inline void closeAudSock(AudSock s) {
  if (s >= 0) ::close(s);
}
#endif

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "paths.h"
#include "synth.h"
#include "test.h"
#include "wav.h"
#include "web_server.h"
#include "response_json.h"

using namespace og;
using json = nlohmann::json;

namespace {

namespace fs = std::filesystem;

std::string audFreshDir(const char* name) {
  const fs::path p = fs::path(OG_TEST_TMP_DIR) / ("v09902_" + std::string(name));
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p / "Patches", ec);
  fs::create_directories(p / "Tapes", ec);
  fs::create_directories(p / "Samples", ec);
  return p.string();
}

void writeTextFile(const fs::path& p, const std::string& s) {
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  std::ofstream f(p, std::ios::binary);
  CHECK(static_cast<bool>(f));
  f.write(s.data(), static_cast<std::streamsize>(s.size()));
}

void writeHeavyTapeWav(const fs::path& p, double seconds, double sampleRate = 44100.0) {
  const size_t n = static_cast<size_t>(seconds * sampleRate);
  std::vector<float> buf(n);
  for (size_t i = 0; i < n; ++i) {
    buf[i] = 0.4f * std::sin(static_cast<float>(2.0 * 3.14159265 * 440.0 * static_cast<double>(i) / sampleRate));
  }
  std::string err;
  REQUIRE(writeWavMono(p.string(), buf, static_cast<int>(sampleRate), WavFormat::Pcm16, &err));
}

void makeTestPatches(const std::string& root, bool includeHeavy = true, bool includeBroken = false) {
  writeTextFile(fs::path(root) / "Patches" / "01_va.json",
                R"({"format":2,"name":"VA One","channels":[{"mode":"va"}]})");
  writeTextFile(fs::path(root) / "Patches" / "02_fm.json",
                R"({"format":2,"name":"FM Two","channels":[{"mode":"fm"}]})");
  if (includeHeavy) {
    writeHeavyTapeWav(fs::path(root) / "Tapes" / "heavy1.wav", 8.0, 44100.0);
    writeHeavyTapeWav(fs::path(root) / "Tapes" / "heavy2.wav", 8.0, 44100.0);
    writeTextFile(
        fs::path(root) / "Patches" / "03_heavy.json",
        R"({"format":2,"name":"Heavy Tape","channels":[{"mode":"tape"}],)"
        R"("samples":[{"source":"Tapes/heavy1.wav","root":60,"low":0,"high":63},)"
        R"({"source":"Tapes/heavy2.wav","root":64,"low":64,"high":127}]})");
  }
  if (includeBroken) {
    writeTextFile(fs::path(root) / "Patches" / "04_broken.json", "{ not valid json !!!");
  }
}

void pumpAudio(Engine& e, int blocks = 8) {
  std::vector<float> l(128), r(128);
  for (int i = 0; i < blocks; ++i) e.process(l.data(), r.data(), 128);
}

std::string audHttp(int port, const std::string& method, const std::string& path,
                    const std::string& cookie = "", const std::string& body = "", bool csrf = false) {
  AudSock s = socket(AF_INET, SOCK_STREAM, 0);
  if (s == kAudBadSock) return "";
#ifdef _WIN32
  DWORD tv = 8000;
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof tv);
  setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof tv);
#else
  timeval tv{8, 0};
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
#endif
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<uint16_t>(port));
  inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
  if (connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) != 0) {
    closeAudSock(s);
    return "";
  }
  std::string req = method + " " + path + " HTTP/1.1\r\n";
  req += "Host: 127.0.0.1:" + std::to_string(port) + "\r\n";
  req += "Connection: close\r\n";
  if (!cookie.empty()) req += "Cookie: " + cookie + "\r\n";
  if (csrf) req += "X-OG-Web: 1\r\n";
  if (!body.empty()) {
    req += "Content-Type: application/json\r\n";
    req += "Content-Length: " + std::to_string(body.size()) + "\r\n";
  }
  req += "\r\n" + body;
  size_t off = 0;
  while (off < req.size()) {
    const int n = static_cast<int>(send(s, req.data() + off, static_cast<int>(req.size() - off), 0));
    if (n <= 0) break;
    off += static_cast<size_t>(n);
  }
  std::string resp;
  char buf[4096];
  for (;;) {
    const int n = static_cast<int>(recv(s, buf, sizeof buf, 0));
    if (n <= 0) break;
    resp.append(buf, static_cast<size_t>(n));
  }
  closeAudSock(s);
  return resp;
}

std::string httpBody(const std::string& raw) {
  const size_t p = raw.find("\r\n\r\n");
  return p == std::string::npos ? std::string() : raw.substr(p + 4);
}

int httpStatus(const std::string& raw) {
  const size_t sp = raw.find(' ');
  return sp == std::string::npos ? 0 : std::atoi(raw.c_str() + sp + 1);
}

std::string httpCookie(const std::string& raw) {
  const size_t p = raw.find("Set-Cookie: ");
  if (p == std::string::npos) return "";
  const size_t e = raw.find(';', p + 12);
  return raw.substr(p + 12, e == std::string::npos ? std::string::npos : e - (p + 12));
}

}  // namespace

TEST(audition, async_load_play_and_restore) {
  const std::string root = audFreshDir("basic");
  makeTestPatches(root, true, false);
  Engine e;
  e.prepare(48000.0);
  ui::Synth s(e);
  REQUIRE(s.scanData(root) == 3);
  REQUIRE(s.selectPatch(0));
  pumpAudio(e);
  const uint32_t swaps0 = e.stats().patchSwaps;

  // Start async audition of heavy patch (index 2): must return immediately (non-blocking).
  const auto t0 = std::chrono::steady_clock::now();
  s.auditionPatch(2);
  const double callMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  CHECK(callMs < 500.0);
  CHECK(s.auditioning());
  CHECK(s.auditionLoading());
  CHECK(!s.auditionPlaying());
  CHECK_EQ(s.auditionTargetIndex(), 2);

  // Wait for worker + pollLoad handover.
  s.waitLoad();
  CHECK(s.auditioning());
  CHECK(!s.auditionLoading());
  CHECK(s.auditionPlaying());
  pumpAudio(e);
  CHECK(e.stats().patchSwaps > swaps0);
  CHECK(e.activeVoices() > 0);
  CHECK(std::string(e.currentPatch()->patch.name.data()) == "Heavy Tape");

  // End audition: returns immediately, restores main patch asynchronously.
  const auto tEnd = std::chrono::steady_clock::now();
  s.endAudition();
  const double endMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tEnd).count();
  CHECK(endMs < 500.0);
  CHECK(!s.auditioning());
  CHECK(s.auditionState() == ui::Synth::AuditionState::Idle);
  s.waitLoad();
  pumpAudio(e);
  s.pollLoad();  // collects retired patch on any tab
  CHECK(std::string(e.currentPatch()->patch.name.data()) == "VA One");
}

TEST(audition, cancel_mid_load_never_sounds) {
  const std::string root = audFreshDir("cancel");
  makeTestPatches(root, true, false);
  Engine e;
  e.prepare(48000.0);
  ui::Synth s(e);
  REQUIRE(s.scanData(root) == 3);
  REQUIRE(s.selectPatch(0));
  pumpAudio(e);
  const uint32_t swaps0 = e.stats().patchSwaps;

  s.auditionPatch(2);  // heavy tape patch
  CHECK(s.auditionLoading());
  s.endAudition();     // cancel immediately while still loading
  CHECK(!s.auditioning());
  s.waitLoad();
  pumpAudio(e);

  // Main patch must never have been swapped out or sounded.
  CHECK_EQ(e.stats().patchSwaps, swaps0);
  CHECK_EQ(e.activeVoices(), 0);
  CHECK(std::string(e.currentPatch()->patch.name.data()) == "VA One");
}

TEST(audition, rapid_switch_plays_only_last) {
  const std::string root = audFreshDir("switch");
  makeTestPatches(root, true, false);
  Engine e;
  e.prepare(48000.0);
  ui::Synth s(e);
  REQUIRE(s.scanData(root) == 3);
  REQUIRE(s.selectPatch(0));
  pumpAudio(e);

  // Request heavy patch, then immediately switch to FM Two (index 1).
  s.auditionPatch(2);
  s.auditionPatch(1);
  CHECK_EQ(s.auditionTargetIndex(), 1);
  s.waitLoad();
  pumpAudio(e);

  CHECK(s.auditionPlaying());
  CHECK_EQ(s.auditionTargetIndex(), 1);
  CHECK(std::string(e.currentPatch()->patch.name.data()) == "FM Two");
  CHECK(e.activeVoices() > 0);
  s.endAudition();
  s.waitLoad();
}

TEST(audition, broken_patch_reports_error_and_recovers) {
  const std::string root = audFreshDir("broken");
  makeTestPatches(root, false, true);
  Engine e;
  e.prepare(48000.0);
  ui::Synth s(e);
  REQUIRE(s.scanData(root) == 3);
  REQUIRE(s.selectPatch(0));
  pumpAudio(e);
  const uint32_t seq0 = s.auditionErrorSeq();

  s.auditionPatch(2);  // 04_broken.json
  s.waitLoad();
  CHECK(!s.auditioning());
  CHECK(s.auditionState() == ui::Synth::AuditionState::Idle);
  CHECK(s.auditionErrorSeq() > seq0);
  CHECK(!s.auditionError().empty());
  CHECK(std::string(e.currentPatch()->patch.name.data()) == "VA One");
}

TEST(audition, patch_list_space_arrow_debounce_150ms) {
  const std::string root = audFreshDir("debounce");
  makeTestPatches(root, true, false);
  Engine e;
  e.prepare(48000.0);
  ui::Synth s(e);
  REQUIRE(s.scanData(root) == 3);
  REQUIRE(s.selectPatch(0));
  ui::Fonts fonts;
  REQUIRE(fonts.load(std::string(OG_SOURCE_DIR) + "/assets/fonts"));
  ui::App app(fonts, &s);
  ui::Input in;
  ui::Canvas canvas;

  double ms = 100.0;
  auto sendKey = [&](ui::Key k, bool down) {
    std::vector<ui::KeyAction> acts;
    if (down) in.keyDown(k, ms, acts);
    else in.keyUp(k, ms, acts);
    for (const auto& a : acts) app.handle(a, ms);
    app.draw(canvas, ms);
  };
  // Navigate to PATCH tab (9 tabs from Play).
  for (int i = 0; i < static_cast<int>(ui::Tab::Patch); ++i) {
    sendKey(ui::Key::Tab, true);
    ms += 20.0;
    sendKey(ui::Key::Tab, false);
    ms += 20.0;
  }

  // Hold SPACE on row 0 -> starts auditioning row 0 immediately.
  sendKey(ui::Key::Space, true);
  CHECK(s.auditioning());
  const int firstIdx = app.patchScreen().selectedPatch();
  CHECK_EQ(s.auditionTargetIndex(), firstIdx);

  // Move down twice quickly (50 ms apart) while still holding SPACE.
  ms += 40.0;
  sendKey(ui::Key::X, true);
  sendKey(ui::Key::X, false);
  const int midIdx = app.patchScreen().selectedPatch();
  REQUIRE(midIdx != firstIdx);
  // Not switched yet (debounce = 150 ms).
  CHECK(s.auditionTargetIndex() != midIdx);

  ms += 50.0;
  sendKey(ui::Key::X, true);
  sendKey(ui::Key::X, false);
  const int finalIdx = app.patchScreen().selectedPatch();
  REQUIRE(finalIdx != midIdx);
  CHECK(s.auditionTargetIndex() != finalIdx);

  // 100 ms after last move: still waiting.
  ms += 100.0;
  app.draw(canvas, ms);
  CHECK(s.auditionTargetIndex() != finalIdx);

  // Past 150 ms: now starts auditioning only the final patch.
  ms += 70.0;
  app.draw(canvas, ms);
  CHECK_EQ(s.auditionTargetIndex(), finalIdx);

  // Release SPACE: stops audition.
  ms += 20.0;
  sendKey(ui::Key::Space, false);
  CHECK(!s.auditioning());
  s.waitLoad();
}

TEST(audition, web_api_returns_immediately_and_updates_state) {
  const std::string root = audFreshDir("web");
  makeTestPatches(root, true, false);
  Engine e;
  e.prepare(48000.0);
  ui::Synth s(e);
  REQUIRE(s.scanData(root) == 3);
  REQUIRE(s.selectPatch(0));
  pumpAudio(e);

  og::platform::WebServerConfig cfg;
  cfg.paths.dataDir = root;
  cfg.paths.factoryDir = root;
  cfg.paths.webDir = std::string(OG_SOURCE_DIR) + "/assets/web";
  cfg.fontDir = std::string(OG_SOURCE_DIR) + "/assets/fonts";
  cfg.langDir = std::string(OG_SOURCE_DIR) + "/lang";
  cfg.bindAddr = "127.0.0.1";
  cfg.port = 0;
  cfg.fixedPinForTest = "123456";

  og::platform::WebServer web;
  std::string err;
  REQUIRE(web.start(cfg, &err));
  const int port = web.boundPort();

  std::atomic<bool> stopPump{false};
  std::thread pump([&] {
    const auto tStart = std::chrono::steady_clock::now();
    while (!stopPump.load(std::memory_order_relaxed)) {
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStart).count();
      web.pumpUi(s, ms, 10, 0.0f, 0.0f);
      s.pollLoad();
      web.refreshState(s, ms, 10, 0.0f, 0.0f);
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
  });
  struct PumpGuard {
    std::atomic<bool>& stop;
    std::thread& t;
    og::platform::WebServer& w;
    ui::Synth& syn;
    ~PumpGuard() {
      stop.store(true, std::memory_order_relaxed);
      if (t.joinable()) t.join();
      w.stop();
      syn.waitLoad();
    }
  } pumpGuard{stopPump, pump, web, s};

  // Login.
  const std::string loginResp = audHttp(port, "POST", "/api/auth/login", "", R"({"pin":"123456"})", true);
  REQUIRE(httpStatus(loginResp) == 200);
  const std::string cookie = httpCookie(loginResp);
  REQUIRE(!cookie.empty());

  // POST audition on heavy patch (index 2): responds without blocking on heavy WAV load.
  const auto t0 = std::chrono::steady_clock::now();
  const std::string audResp = audHttp(port, "POST", "/api/patches/2/audition", cookie, "{}", true);
  const double respMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  REQUIRE(httpStatus(audResp) == 200);
  CHECK(respMs < 2500.0);
  const json aj = RESPONSE_JSON(httpBody(audResp));
  CHECK(aj.value("ok", false));
  CHECK(aj.value("index", -1) == 2);
  const std::string st0 = aj.value("status", "");
  CHECK(st0 == "loading" || st0 == "playing");

  // Wait until /api/state reports auditionState == "playing".
  bool becamePlaying = false;
  const auto playEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(6000);
  while (std::chrono::steady_clock::now() < playEnd) {
    const std::string sr = audHttp(port, "GET", "/api/state", cookie);
    if (httpStatus(sr) == 200) {
      const json sj = RESPONSE_JSON(httpBody(sr));
      if (sj.value("auditionState", "") == "playing" && sj.value("auditionIndex", -1) == 2) {
        becamePlaying = true;
        break;
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  CHECK(becamePlaying);

  // Stop audition via Web API -> immediately becomes idle.
  const std::string stopResp = audHttp(port, "POST", "/api/patches/audition/stop", cookie, "{}", true);
  REQUIRE(httpStatus(stopResp) == 200);
  bool becameIdle = false;
  const auto idleEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
  while (std::chrono::steady_clock::now() < idleEnd) {
    const std::string sr = audHttp(port, "GET", "/api/state", cookie);
    if (httpStatus(sr) == 200 && RESPONSE_JSON(httpBody(sr)).value("auditionState", "") == "idle") {
      becameIdle = true;
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
  }
  CHECK(becameIdle);
}
