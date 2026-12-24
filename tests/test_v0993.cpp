// v0.99.3 ENV tab tests:
// - GET /api/hello capabilities.env + GET /env.js
// - GET /api/env/state (19 envelopes, MOD Matrix uses, exact ui::envelopeLayout match)
// - POST /api/panel/batch (t:"ef" point time/level/slope/curve/group/velTime/velLevel + Master ADSR)
// - POST /api/env/edit (add_point, delete_point, template, unit ms<->beats, bipolar, sustain, loop, set undo, note)
#include "test.h"
#include "disk_writer.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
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

#include "core/engine.h"
#include "core/mod_edit.h"
#include "env_graph.h"
#include "synth.h"
#include "web_server.h"
#include "response_json.h"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

using namespace og;

#ifdef _WIN32
using TestSock = SOCKET;
void closeTestSock(TestSock s) { closesocket(s); }
#else
using TestSock = int;
void closeTestSock(TestSock s) { close(s); }
#endif

std::string freshDir(const char* name) {
  static int seq = 0;
  const fs::path p = fs::path(OG_TEST_TMP_DIR) / ("og_v0993_" + std::string(name) + "_" + std::to_string(++seq));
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

Resp httpCall(int port, const std::string& method, const std::string& path,
              const std::string& body = "", const std::string& cookie = "") {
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
  std::string req = method + " " + path + " HTTP/1.1\r\n"
                    "Host: 127.0.0.1:" + std::to_string(port) + "\r\n"
                    "Connection: close\r\n";
  if (!cookie.empty()) req += "Cookie: " + cookie + "\r\n";
  if (method == "POST" || method == "DELETE") {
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

struct EnvHarness {
  std::string root;
  Engine engine;
  ui::Synth synth;
  platform::WebServer server;
  std::atomic<bool> runUi{true};
  std::thread uiThread;
  int port = 0;
  std::string cookie;

  explicit EnvHarness(const char* name) : root(freshDir(name)), synth(engine) {
    fs::create_directories(fs::path(root) / "Patches");
    engine.prepare(48000.0, 256);
    synth.setBackgroundEdits(false);
    synth.setSettingsDir(root);
    synth.scanData(root);
    synth.useInitPatch();

    // Route Free ENV 1 -> ChA Slot 1 P1 so MOD uses reporting is exercised.
    synth.setMatrixSlot(0, ModSlot{ModSource::Env1, ModDest::ASlot1P1, 0.5f, ModSource::None, 0});

    platform::WebServerConfig cfg;
    cfg.paths.dataDir = root;
    cfg.paths.factoryDir = (fs::path(OG_SOURCE_DIR) / "patches" / "factory").string();
    cfg.paths.webDir = (fs::path(OG_SOURCE_DIR) / "assets" / "web").string();
    cfg.langDir = (fs::path(OG_SOURCE_DIR) / "lang").string();
    cfg.port = 0;
    cfg.bindAddr = "127.0.0.1";
    cfg.fixedPinForTest = "123456";
    std::string err;
    REQUIRE(server.start(cfg, &err));
    port = server.boundPort();
    REQUIRE(port > 0);
    server.pumpUi(synth, 100.0, 5, 0.0f, 0.0f);

    uiThread = std::thread([this]() {
      const auto t0 = std::chrono::steady_clock::now();
      float bufL[256]{}, bufR[256]{};
      while (runUi.load()) {
        engine.process(bufL, bufR, 256);
        synth.pollLoad();
        const double ms =
            110.0 + std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        server.pumpUi(synth, ms, 5, 0.0f, 0.0f);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(40));

    const Resp login = httpCall(port, "POST", "/api/auth/login", "{\"pin\":\"123456\"}");
    REQUIRE(login.status == 200);
    cookie = login.cookie;
    REQUIRE(!cookie.empty());
  }

  ~EnvHarness() {
    runUi.store(false);
    if (uiThread.joinable()) uiThread.join();
    server.stop();
    std::error_code ec;
    og::waitForDiskWrites();  // v0.99.30: the disk thread may still write web_sessions.json there
    fs::remove_all(root, ec);
  }
};

}  // namespace

TEST(web_env, hello_and_state) {
  EnvHarness h("state");

  const Resp hello = httpCall(h.port, "GET", "/api/hello", "", h.cookie);
  REQUIRE(hello.status == 200);
  const json hj = RESPONSE_JSON(hello.body);
  REQUIRE(hj["capabilities"]["env"].get<bool>() == true);

  const Resp js = httpCall(h.port, "GET", "/env.js");
  REQUIRE(js.status == 200);
  REQUIRE(js.body.find("window.OGEnv") != std::string::npos);

  const Resp stAmp = httpCall(h.port, "GET", "/api/env/state?id=16", "", h.cookie);
  REQUIRE(stAmp.status == 200);
  const json aj = RESPONSE_JSON(stAmp.body);
  REQUIRE(aj["ok"].get<bool>());
  REQUIRE(aj["selectedId"].get<int>() == 16);
  REQUIRE(aj["envelopes"].size() == 19u);
  REQUIRE(aj["envelopes"][0]["id"].get<int>() == 16);  // AMP A first
  REQUIRE(aj["envelopes"][3]["id"].get<int>() == 0);   // ENV 1 after AMP C
  REQUIRE(aj["templates"].size() == 6u);

  // Verify layout matches C++ ui::envelopeLayout 1:1.
  const Patch p = h.synth.patch();
  const EnvelopeDef* ampA = envelopeById(p, kAmpEnvId);
  REQUIRE(ampA != nullptr);
  std::array<float, config::kMaxEnvPoints> tMs{}, lv{};
  ui::envelopeLayout(*ampA, p.masterAdsr, h.synth.tempo(), tMs.data(), lv.data());
  const auto& lay = aj["selected"]["layout"];
  REQUIRE(lay["timeMs"].size() == static_cast<size_t>(ampA->numPoints));
  for (int i = 0; i < ampA->numPoints; ++i) {
    REQUIRE(std::fabs(lay["timeMs"][static_cast<size_t>(i)].get<double>() - tMs[static_cast<size_t>(i)]) < 0.05);
    REQUIRE(std::fabs(lay["level"][static_cast<size_t>(i)].get<double>() - lv[static_cast<size_t>(i)]) < 0.002);
  }

  // Free ENV 1 should report MOD Matrix use!
  const Resp stFe = httpCall(h.port, "GET", "/api/env/state?id=0", "", h.cookie);
  REQUIRE(stFe.status == 200);
  const json fj = RESPONSE_JSON(stFe.body);
  REQUIRE(fj["selected"]["used"].get<bool>() == true);
  REQUIRE(!fj["selected"]["uses"].empty());
}

TEST(web_env, batch_point_drag_and_master_adsr) {
  EnvHarness h("batch");

  // Drag AMP A point 1 time & level, point 2 curve & slope, plus Master ADSR attack x2.0.
  const json body = {
      {"clientId", "t1"},
      {"seq", 1},
      {"commit", true},
      {"edits",
       {
           {{"t", "ef"}, {"id", 16}, {"pt", 1}, {"f", 0}, {"v", 120.0}},
           {{"t", "ef"}, {"id", 16}, {"pt", 1}, {"f", 1}, {"v", 0.85}},
           {{"t", "ef"}, {"id", 16}, {"pt", 2}, {"f", 2}, {"v", -0.55}},
           {{"t", "ef"}, {"id", 16}, {"pt", 2}, {"f", 3}, {"v", 2}},
           {{"t", "a"}, {"ch", 0}, {"i", 6}, {"v", 2.0}},
       }},
  };
  const Resp r = httpCall(h.port, "POST", "/api/panel/batch", body.dump(), h.cookie);
  REQUIRE(r.status == 200);

  json j;
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
  while (std::chrono::steady_clock::now() < end) {
    const Resp st = httpCall(h.port, "GET", "/api/env/state?id=16", "", h.cookie);
    if (st.status == 200) {
      j = RESPONSE_JSON(st.body);
      if (j.contains("selected") &&
          std::fabs(j["selected"]["points"][1]["time"].get<double>() - 120.0) < 0.1 &&
          std::fabs(j["masterAdsr"]["attack"].get<double>() - 2.0) < 0.01) {
        break;
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
  }
  REQUIRE(std::fabs(j["selected"]["points"][1]["time"].get<double>() - 120.0) < 0.1);
  REQUIRE(std::fabs(j["selected"]["points"][1]["level"].get<double>() - 0.85) < 0.005);
  REQUIRE(std::fabs(j["selected"]["points"][2]["slope"].get<double>() - (-0.55)) < 0.005);
  REQUIRE(j["selected"]["points"][2]["curve"].get<int>() == 2);
  REQUIRE(std::fabs(j["masterAdsr"]["attack"].get<double>() - 2.0) < 0.01);
  // Point 1 has Attack group -> 120ms * 2.0 = 240ms in layout!
  REQUIRE(std::fabs(j["selected"]["layout"]["timeMs"][1].get<double>() - 240.0) < 0.5);
  const Resp gs = httpCall(h.port, "GET", "/api/state", "", h.cookie);
  REQUIRE(gs.status == 200);
  REQUIRE(RESPONSE_JSON(gs.body)["edited"].get<bool>());
}

TEST(web_env, structural_edits_and_undo) {
  EnvHarness h("struct");

  // Start with Free ENV 1 (id=0), apply ADSR template first.
  Resp r = httpCall(h.port, "POST", "/api/env/edit",
                    json{{"action", "template"}, {"id", 0}, {"template", "adsr"}}.dump(), h.cookie);
  REQUIRE(r.status == 200);
  json j = RESPONSE_JSON(r.body);
  REQUIRE(j["selected"]["numPoints"].get<int>() == 4);
  const json snapshotBefore = j["selected"];

  // Add point after index 1 (midpoint).
  r = httpCall(h.port, "POST", "/api/env/edit",
               json{{"action", "add_point"}, {"id", 0}, {"after", 1}}.dump(), h.cookie);
  REQUIRE(r.status == 200);
  j = RESPONSE_JSON(r.body);
  REQUIRE(j["selected"]["numPoints"].get<int>() == 5);
  REQUIRE(j["selectedPoint"].get<int>() == 2);

  // Add point at explicit canvas (timeMs, level).
  r = httpCall(h.port, "POST", "/api/env/edit",
               json{{"action", "add_point"}, {"id", 0}, {"timeMs", 250.0}, {"level", 0.42}}.dump(), h.cookie);
  REQUIRE(r.status == 200);
  j = RESPONSE_JSON(r.body);
  REQUIRE(j["selected"]["numPoints"].get<int>() == 6);

  // Delete point 0 must fail (400).
  r = httpCall(h.port, "POST", "/api/env/edit",
               json{{"action", "delete_point"}, {"id", 0}, {"point", 0}}.dump(), h.cookie);
  REQUIRE(r.status == 400);

  // Delete point 2 succeeds -> back to 5 points.
  r = httpCall(h.port, "POST", "/api/env/edit",
               json{{"action", "delete_point"}, {"id", 0}, {"point", 2}}.dump(), h.cookie);
  REQUIRE(r.status == 200);
  j = RESPONSE_JSON(r.body);
  REQUIRE(j["selected"]["numPoints"].get<int>() == 5);

  // Unit switch ms -> beats preserves totalMs closely at current tempo.
  const double totalBefore = j["selected"]["layout"]["totalMs"].get<double>();
  r = httpCall(h.port, "POST", "/api/env/edit",
               json{{"action", "unit"}, {"id", 0}, {"unit", "beats"}}.dump(), h.cookie);
  REQUIRE(r.status == 200);
  j = RESPONSE_JSON(r.body);
  REQUIRE(j["selected"]["unit"].get<std::string>() == "beats");
  REQUIRE(std::fabs(j["selected"]["layout"]["totalMs"].get<double>() - totalBefore) < 2.0);

  // Bipolar toggle works on Free ENV 1, blocked on AMP A (stays false).
  r = httpCall(h.port, "POST", "/api/env/edit",
               json{{"action", "bipolar"}, {"id", 0}, {"bipolar", true}}.dump(), h.cookie);
  REQUIRE(r.status == 200);
  REQUIRE(RESPONSE_JSON(r.body)["selected"]["bipolar"].get<bool>() == true);

  r = httpCall(h.port, "POST", "/api/env/edit",
               json{{"action", "bipolar"}, {"id", 16}, {"bipolar", true}}.dump(), h.cookie);
  REQUIRE(r.status == 200);
  REQUIRE(RESPONSE_JSON(r.body)["selected"]["bipolar"].get<bool>() == false);

  // Sustain & Loop enable.
  r = httpCall(h.port, "POST", "/api/env/edit",
               json{{"action", "sustain"}, {"id", 0}, {"sustainPoint", 3}}.dump(), h.cookie);
  REQUIRE(r.status == 200);
  REQUIRE(RESPONSE_JSON(r.body)["selected"]["sustainPoint"].get<int>() == 3);

  r = httpCall(h.port, "POST", "/api/env/edit",
               json{{"action", "loop"}, {"id", 0}, {"loopMode", 1}, {"loopStart", 1}, {"loopEnd", 3}}.dump(), h.cookie);
  REQUIRE(r.status == 200);
  j = RESPONSE_JSON(r.body);
  REQUIRE(j["selected"]["loopMode"].get<int>() == 1);
  REQUIRE(j["selected"]["loopStart"].get<int>() == 1);
  REQUIRE(j["selected"]["loopEnd"].get<int>() == 3);

  // Undo restore via action:"set".
  r = httpCall(h.port, "POST", "/api/env/edit",
               json{{"action", "set"}, {"id", 0}, {"envelope", snapshotBefore}}.dump(), h.cookie);
  REQUIRE(r.status == 200);
  j = RESPONSE_JSON(r.body);
  REQUIRE(j["selected"]["numPoints"].get<int>() == 4);
  REQUIRE(j["selected"]["unit"].get<std::string>() == "ms");
  REQUIRE(j["selected"]["bipolar"].get<bool>() == false);
  REQUIRE(j["selected"]["loopMode"].get<int>() == 0);
}

TEST(web_env, test_note_and_live_playhead) {
  EnvHarness h("live");

  // Arm DisplayTap (just like a live UI / SSE client does via tap.touch()).
  h.engine.display().touch();

  // Trigger C4 note via /api/env/edit action:"note" and verify live telemetry reports active AMP A envelope!
  const Resp onR = httpCall(h.port, "POST", "/api/env/edit",
                            json{{"action", "note"}, {"id", 16}, {"on", true}, {"note", 60}, {"vel", 0.9}}.dump(),
                            h.cookie);
  REQUIRE(onR.status == 200);

  ChannelView cv{};
  bool gotView = false;
  const auto liveEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
  while (std::chrono::steady_clock::now() < liveEnd) {
    h.engine.display().touch();
    if (h.engine.display().channelView(0, cv) && cv.envSegment >= 0 && cv.envLevel > 0.01f) {
      gotView = true;
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
  }
  REQUIRE(gotView);
  REQUIRE(cv.envSegment >= 0);
  REQUIRE(cv.envLevel > 0.01f);

  const Resp offR = httpCall(h.port, "POST", "/api/env/edit",
                             json{{"action", "note"}, {"id", 16}, {"on", false}, {"note", 60}}.dump(),
                             h.cookie);
  REQUIRE(offR.status == 200);
}
