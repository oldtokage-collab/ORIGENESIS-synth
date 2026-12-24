// v0.99.1.3: Material Picker assignment, SAMP/TAPE Zone Editor, Save metadata
// (including ★ Favorite & patchAuthor), VECTOR XY path point edits, and
// 4-language / topbar Patch Browser UI wiring tests.
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <exception>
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
using TestSock = SOCKET;
static constexpr TestSock kBadSock = INVALID_SOCKET;
static inline void closeTestSock(TestSock s) {
  if (s != kBadSock) closesocket(s);
}
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using TestSock = int;
static constexpr TestSock kBadSock = -1;
static inline void closeTestSock(TestSock s) {
  if (s >= 0) ::close(s);
}
#endif

#include "core/engine.h"
#include "core/lyrics.h"
#include "core/params.h"
#include "core/patch.h"
#include "modes/mode.h"
#include "patch_json.h"
#include "synth.h"
#include "tapeset.h"
#include "test.h"
#include "wav.h"
#include "web_security.h"
#include "web_server.h"
#include "response_json.h"

using namespace og;
using json = nlohmann::json;

namespace {

namespace fs = std::filesystem;

std::string freshDir(const char* name) {
  const fs::path p = fs::path(OG_TEST_TMP_DIR) / ("v09913_" + std::string(name));
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p, ec);
  return p.string();
}

void writeSineWav(const fs::path& path, double freqHz, int samples = 4800) {
  std::vector<float> pcm(static_cast<size_t>(samples));
  for (int i = 0; i < samples; ++i) {
    pcm[static_cast<size_t>(i)] = 0.5f * std::sin(2.0f * 3.14159265f * static_cast<float>(freqHz * i / 48000.0));
  }
  og::writeWavMono(path.string(), pcm, 48000, og::WavFormat::Pcm16);
}

TestSock connectLocal(int port, int timeoutMs = 8000) {
  TestSock s = socket(AF_INET, SOCK_STREAM, 0);
  if (s == kBadSock) return kBadSock;
#ifdef _WIN32
  DWORD tv = static_cast<DWORD>(timeoutMs);
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof tv);
  setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof tv);
#else
  timeval tv{};
  tv.tv_sec = timeoutMs / 1000;
  tv.tv_usec = (timeoutMs % 1000) * 1000;
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
#endif
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<uint16_t>(port));
  inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
  if (connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) != 0) {
    closeTestSock(s);
    return kBadSock;
  }
  return s;
}

struct Resp {
  int status = 0;
  std::string cookie;
  std::string body;
};

Resp httpCall(int port, const std::string& method, const std::string& path, const std::string& body = "",
              const std::string& cookie = "") {
  Resp r;
  TestSock s = connectLocal(port);
  if (s == kBadSock) return r;
  std::string req = method + " " + path + " HTTP/1.1\r\n";
  req += "Host: 127.0.0.1:" + std::to_string(port) + "\r\n";
  req += "Origin: http://127.0.0.1:" + std::to_string(port) + "\r\n";
  req += "X-OG-Web: 1\r\n";
  req += "Connection: close\r\n";
  if (!cookie.empty()) req += "Cookie: " + cookie + "\r\n";
  if (!body.empty()) {
    req += "Content-Type: application/json\r\n";
    req += "Content-Length: " + std::to_string(body.size()) + "\r\n";
  }
  req += "\r\n" + body;
  send(s, req.data(), static_cast<int>(req.size()), 0);
  std::string raw;
  char buf[4096];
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
    const size_t ce = hdr.find(';', ck + 12);
    const size_t nl = hdr.find("\r\n", ck + 12);
    r.cookie = hdr.substr(ck + 12, std::min(ce, nl) - (ck + 12));
  }
  return r;
}

struct PanelFixture {
  std::string dataDir;
  Engine engine;
  ui::Synth synth;
  platform::WebServer server;
  int port = 0;
  std::string cookie;
  std::atomic<bool> stop{false};
  std::thread uiThread;

  explicit PanelFixture(const char* name) : dataDir(freshDir(name)), synth(engine) {
    const fs::path srcFactory = fs::path(OG_SOURCE_DIR) / "tests" / "fixtures" / "factory_v0.98";
    fs::create_directories(fs::path(dataDir) / "Patches");
    fs::create_directories(fs::path(dataDir) / "Samples");
    fs::create_directories(fs::path(dataDir) / "Tapes");
    fs::create_directories(fs::path(dataDir) / "Tables");
    fs::create_directories(fs::path(dataDir) / "Images");
    fs::copy_file(srcFactory / "01_VA_Warm_Pad.json", fs::path(dataDir) / "Patches" / "01_VA_Warm_Pad.json",
                  fs::copy_options::overwrite_existing);
    fs::copy_file(srcFactory / "13_Vector_Path_Bells.json", fs::path(dataDir) / "Patches" / "13_Vector_Path_Bells.json",
                  fs::copy_options::overwrite_existing);

    // Seed small test WAVs, a tape set, and a minimal BMP image.
    writeSineWav(fs::path(dataDir) / "Samples" / "note_c4.wav", 261.63);
    writeSineWav(fs::path(dataDir) / "Samples" / "note_c5.wav", 523.25);
    writeSineWav(fs::path(dataDir) / "Tapes" / "flute_C4.wav", 261.63);
    writeSineWav(fs::path(dataDir) / "Tapes" / "flute_C5.wav", 523.25);
    og::TapeSet ts;
    ts.name = "TestFlute";
    ts.tapes.push_back({"Tapes/flute_C4.wav", 60, 0, 65, 0.0f, 0.0f});
    ts.tapes.push_back({"Tapes/flute_C5.wav", 72, 66, 127, 0.0f, 0.0f});
    og::saveTapeSet(dataDir, ts);

    // Copy a real PNG asset into Images/
    const fs::path srcImg = fs::path(OG_SOURCE_DIR) / "assets" / "images" / "landscape.png";
    REQUIRE(fs::exists(srcImg));
    fs::copy_file(srcImg, fs::path(dataDir) / "Images" / "landscape.png", fs::copy_options::overwrite_existing);

    engine.prepare(48000.0, 256);
    synth.setBackgroundEdits(false);
    synth.setSettingsDir(dataDir);
    synth.scanData(dataDir);
    synth.selectPatch(0);

    platform::WebServerConfig cfg;
    cfg.paths.dataDir = dataDir;
    cfg.paths.factoryDir = dataDir + "/factory";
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

    uiThread = std::thread([this] {
      const auto t0 = std::chrono::steady_clock::now();
      float bl[128]{}, br[128]{};
      while (!stop.load()) {
        engine.process(bl, br, 128);
        synth.pollLoad();
        const double ms = 110.0 + std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        server.pumpUi(synth, ms, 5, 0.0f, 0.0f);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    });

    const Resp lr = httpCall(port, "POST", "/api/auth/login", "{\"pin\":\"123456\"}");
    REQUIRE(lr.status == 200);
    cookie = lr.cookie;
  }

  // Polls GET `path` until `ready` accepts the answer: edits are applied by the
  // UI thread on its next pump, so a fixed sleep raced with a busy machine
  // (v0.99.4, as web_panel2). Gives up after `timeoutMs` and returns the last
  // answer, so the checks that follow report what was actually there.
  template <class Ready>
  json waitFor(const char* path, Ready ready, int timeoutMs = 6000) const {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    json last;
    for (;;) {
      const Resp r = httpCall(port, "GET", path, "", cookie);
      if (r.status == 200) {
        json j = json::parse(r.body, nullptr, false);
        if (!j.is_discarded()) {
          bool ok = false;
          try {
            ok = ready(static_cast<const json&>(j));
          } catch (const std::exception&) {
            ok = false;  // a key not there yet
          }
          last = std::move(j);
          if (ok) return last;
        }
      }
      if (std::chrono::steady_clock::now() >= deadline) return last;
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
  }

  ~PanelFixture() {
    stop.store(true);
    if (uiThread.joinable()) uiThread.join();
    server.stop();
  }
};

}  // namespace

TEST(web_panel3, material_assign_and_path_safety) {
  PanelFixture fx("mat_assign");

  // 1) Assign Sample to GRAN (ch 0 -> mode 4 Granular)
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure",
                 R"({"action":"channel_mode","ch":0,"enabled":true,"mode":4})", fx.cookie).status == 200);
  fx.waitFor("/api/panel/state", [](const json& j) { return j.at("channels").at(0).at("mode") == 4; });
  const Resp rSamp = httpCall(fx.port, "POST", "/api/panel/structure",
                              R"({"action":"assign_material","kind":"sample","ch":0,"path":"Samples/note_c4.wav"})",
                              fx.cookie);
  CHECK(rSamp.status == 200);
  const json js = RESPONSE_JSON(rSamp.body);
  CHECK(js["ok"] == true);
  CHECK(js["path"] == "Samples/note_c4.wav");

  // 2) Assign Image to IMG (ch 1 -> mode 7 ImageSynth)
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure",
                 R"({"action":"channel_mode","ch":1,"enabled":true,"mode":7})", fx.cookie).status == 200);
  fx.waitFor("/api/panel/state", [](const json& j) { return j.at("channels").at(1).at("mode") == 7; });
  const Resp rImg = httpCall(fx.port, "POST", "/api/panel/structure",
                             R"({"action":"assign_material","kind":"image","ch":1,"slot":0,"path":"Images/landscape.png"})",
                             fx.cookie);
  CHECK(rImg.status == 200);

  // 3) Assign built-in Table to WT (ch 2 -> mode 2 Wavetable) & User Wave slot 0
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure",
                 R"({"action":"channel_mode","ch":2,"enabled":true,"mode":2})", fx.cookie).status == 200);
  fx.waitFor("/api/panel/state", [](const json& j) { return j.at("channels").at(2).at("mode") == 2; });
  const Resp rTbl = httpCall(fx.port, "POST", "/api/panel/structure",
                             R"({"action":"assign_material","kind":"table","ch":2,"slot":0,"path":"builtin:bell"})",
                             fx.cookie);
  CHECK(rTbl.status == 200);
  const Resp rWave = httpCall(fx.port, "POST", "/api/panel/structure",
                              R"({"action":"assign_material","kind":"wave","slot":0,"path":"Samples/note_c5.wav"})",
                              fx.cookie);
  CHECK(rWave.status == 200);

  const json st = fx.waitFor("/api/panel/state", [](const json& j) {
    const json& r = j.at("resources");
    return r.at("images").at(0) == "Images/landscape.png" && r.at("tables").at(0) == "builtin:bell" &&
           r.at("waves").at(0) == "Samples/note_c5.wav";
  });
  CHECK(st["resources"]["images"][0] == "Images/landscape.png");
  CHECK(st["resources"]["tables"][0] == "builtin:bell");
  CHECK(st["resources"]["waves"][0] == "Samples/note_c5.wav");

  // 4) Path traversal must be rejected (400)
  const Resp rBad = httpCall(fx.port, "POST", "/api/panel/structure",
                             R"({"action":"assign_material","kind":"sample","ch":0,"path":"../secret.wav"})",
                             fx.cookie);
  CHECK(rBad.status == 400);
}

TEST(web_panel3, zones_edit_split_delete_and_tapeset) {
  PanelFixture fx("zones");

  // Switch CH A to SAMP (mode 5)
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure",
                 R"({"action":"channel_mode","ch":0,"enabled":true,"mode":5})", fx.cookie).status == 200);
  fx.waitFor("/api/panel/state", [](const json& j) { return j.at("channels").at(0).at("mode") == 5; });

  // Add 2 zones
  const Resp rAdd = httpCall(fx.port, "POST", "/api/panel/structure",
                             R"({"action":"zone_add","ch":0,"paths":["Samples/note_c4.wav","Samples/note_c5.wav"]})",
                             fx.cookie);
  CHECK(rAdd.status == 200);
  const json ja = RESPONSE_JSON(rAdd.body);
  CHECK(ja["added"] == 2);

  json st = fx.waitFor("/api/panel/state", [](const json& j) { return j.at("resources").at("samples").size() >= 2; });
  REQUIRE(st["resources"]["samples"].size() >= 2);
  const int s0 = st["resources"]["samples"][0]["i"].get<int>();
  const int s1 = st["resources"]["samples"][1]["i"].get<int>();

  // Edit zone s0: ROOT=48, FINE=-12.5, KEYS 24..59, VEL 20..110, GAIN=+3.5 dB
  const Resp rEd = httpCall(
      fx.port, "POST", "/api/panel/structure",
      json{{"action", "zone_edit"}, {"slot", s0}, {"root", 48}, {"fine", -12.5}, {"lowKey", 24},
           {"highKey", 59}, {"lowVel", 20}, {"highVel", 110}, {"gainDb", 3.5}}.dump(),
      fx.cookie);
  CHECK(rEd.status == 200);
  // Edit zone s1 root=72, then auto-split across keyboard
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure",
                 json{{"action", "zone_edit"}, {"slot", s1}, {"root", 72}, {"fine", 0.0}, {"lowKey", 0},
                      {"highKey", 127}, {"lowVel", 1}, {"highVel", 127}, {"gainDb", 0.0}}.dump(),
                 fx.cookie).status == 200);
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure",
                 R"({"action":"zone_split","ch":0})", fx.cookie).status == 200);

  st = fx.waitFor("/api/panel/state", [s0, s1](const json& j) {
    bool a = false, b = false;
    for (const auto& z : j.at("resources").at("samples")) {
      if (z.at("i") == s0) a = z.at("r") == 48 && z.at("hi") == 60;
      if (z.at("i") == s1) b = z.at("r") == 72 && z.at("lo") == 61;
    }
    return a && b;
  });
  bool found0 = false, found1 = false;
  for (const auto& z : st["resources"]["samples"]) {
    if (z["i"] == s0) {
      found0 = true;
      CHECK(z["r"] == 48);
      CHECK(z["lo"] == 0);
      CHECK(z["hi"] == 60);  // midpoint of 48 and 72
      CHECK(z["vLo"] == 20);
      CHECK(z["vHi"] == 110);
      CHECK_NEAR(z["fine"].get<float>(), -12.5f, 0.2f);
      CHECK_NEAR(z["gainDb"].get<float>(), 3.5f, 0.2f);
    } else if (z["i"] == s1) {
      found1 = true;
      CHECK(z["r"] == 72);
      CHECK(z["lo"] == 61);
      CHECK(z["hi"] == 127);
    }
  }
  CHECK(found0 && found1);

  // Delete zone s0
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure",
                 json{{"action", "zone_delete"}, {"slot", s0}}.dump(), fx.cookie).status == 200);
  st = fx.waitFor("/api/panel/state", [](const json& j) { return j.at("resources").at("samples").size() == 1; });
  CHECK(st["resources"]["samples"].size() == 1);

  // Switch CH A to TAPE (mode 6) and load saved TestFlute.json tape set!
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure",
                 R"({"action":"channel_mode","ch":0,"enabled":true,"mode":6})", fx.cookie).status == 200);
  fx.waitFor("/api/panel/state", [](const json& j) { return j.at("channels").at(0).at("mode") == 6; });
  const Resp rTs = httpCall(fx.port, "POST", "/api/panel/structure",
                            R"({"action":"assign_material","kind":"tapeset","ch":0,"path":"Tapes/TestFlute.json"})",
                            fx.cookie);
  CHECK(rTs.status == 200);
  const json jts = RESPONSE_JSON(rTs.body);
  CHECK(jts["ok"] == true);
  CHECK(jts["count"] == 2);
  st = fx.waitFor("/api/panel/state",
                  [](const json& j) { return j.at("resources").at("groupNames").at(0) == "TestFlute"; });
  CHECK(st["resources"]["groupNames"][0] == "TestFlute");
}

TEST(web_panel3, save_metadata_favorite_and_vector_path_drag) {
  PanelFixture fx("save_vec");

  // Find and load 13_Vector_Path_Bells, drag P1 via /api/panel/batch, verify /api/panel/viz updates!
  const json plist = RESPONSE_JSON(httpCall(fx.port, "GET", "/api/patches", "", fx.cookie).body);
  int vecIdx = -1;
  for (const auto& p : plist["patches"]) {
    if (p["name"].get<std::string>().find("Vector") != std::string::npos) {
      vecIdx = p["index"].get<int>();
      break;
    }
  }
  REQUIRE(vecIdx >= 0);
  CHECK(httpCall(fx.port, "POST", "/api/patches/load",
                 json{{"index", vecIdx}, {"force", true}}.dump(), fx.cookie).status == 200);
  fx.waitFor("/api/panel/state", [](const json& j) {
    return j.at("patchName").get<std::string>().find("Vector") != std::string::npos && j.at("edited") == false;
  });
  const json schema = RESPONSE_JSON(httpCall(fx.port, "GET", "/api/panel/schema", "", fx.cookie).body);
  const json st0 = RESPONSE_JSON(httpCall(fx.port, "GET", "/api/panel/state", "", fx.cookie).body);
  const int vMode = st0["channels"][0]["mode"].get<int>();
  int p1x = -1, p1y = -1, pathIdx = -1;
  for (const auto& pd : schema["modes"][static_cast<size_t>(vMode)]["params"]) {
    if (pd["k"] == "p1_x") p1x = pd["i"].get<int>();
    if (pd["k"] == "p1_y") p1y = pd["i"].get<int>();
    if (pd["k"] == "path") pathIdx = pd["i"].get<int>();
  }
  REQUIRE(p1x >= 0 && p1y >= 0 && pathIdx >= 0);

  CHECK(httpCall(fx.port, "POST", "/api/panel/batch",
                 json{{"clientId", "vec"}, {"seq", 1}, {"commit", true},
                      {"edits", json::array({
                                    {{"t", "m"}, {"ch", 0}, {"i", pathIdx}, {"v", 1}},
                                    {{"t", "m"}, {"ch", 0}, {"i", p1x}, {"v", 0.65}},
                                    {{"t", "m"}, {"ch", 0}, {"i", p1y}, {"v", -0.45}},
                                })}}.dump(),
                 fx.cookie).status == 200);
  const json vz = fx.waitFor("/api/panel/viz", [](const json& j) {
    return std::fabs(j.at("channels").at(0).at("src").at("path").at(0).at(0).get<float>() - 0.65f) < 0.02f;
  });
  CHECK(vz["channels"][0]["src"]["kind"] == "vector");
  CHECK(vz["channels"][0]["src"]["pathOn"] == true);
  CHECK_NEAR(vz["channels"][0]["src"]["path"][0][0].get<float>(), 0.65f, 0.02f);
  CHECK_NEAR(vz["channels"][0]["src"]["path"][0][1].get<float>(), -0.45f, 0.02f);

  // Save As with full metadata: Name, Category, Tags, Author, and Favorite ★ ON
  const Resp rSave = httpCall(
      fx.port, "POST", "/api/patches/save",
      R"({"name":"My Vector Fav","category":"PAD","author":"TestUser","tags":["glass","vector"],"overwrite":false,"replace":true,"favorite":1})",
      fx.cookie);
  CHECK(rSave.status == 200);

  const json liveSt = fx.waitFor("/api/state", [](const json& j) {
    return j.at("patchName") == "My Vector Fav" && j.at("edited") == false;
  });
  CHECK(liveSt["patchName"] == "My Vector Fav");
  CHECK(liveSt["category"] == "PAD");
  CHECK(liveSt["patchAuthor"] == "TestUser");
  CHECK(liveSt["favorite"] == true);
  CHECK(liveSt["edited"] == false);
}

TEST(web_panel3, slot_change_assigns_selected_slot_without_overwriting_slot1) {
  PanelFixture fx("slot_target");
  const json schema = RESPONSE_JSON(httpCall(fx.port, "GET", "/api/panel/schema", "", fx.cookie).body);
  auto findParam = [&](int modeId, const char* key) {
    for (const auto& pd : schema["modes"][static_cast<size_t>(modeId)]["params"]) {
      if (pd["k"] == key) return pd["i"].get<int>();
    }
    return -1;
  };

  // 1) Granular (mode 4): assign slot 1, switch SAMPLE to 3, assign slot 3 -> slot 1 kept, slot 2 empty, slot 3 filled.
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure",
                 R"({"action":"channel_mode","ch":0,"enabled":true,"mode":4})", fx.cookie).status == 200);
  fx.waitFor("/api/panel/state", [](const json& j) { return j.at("channels").at(0).at("mode") == 4; });
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure",
                 R"({"action":"assign_material","kind":"sample","ch":0,"slot":0,"path":"Samples/note_c4.wav"})",
                 fx.cookie).status == 200);
  const int granSampleIdx = findParam(4, "sample");
  REQUIRE(granSampleIdx >= 0);
  CHECK(httpCall(fx.port, "POST", "/api/panel/batch",
                 json{{"clientId", "t"}, {"seq", 1}, {"commit", true},
                      {"edits", json::array({{{"t", "m"}, {"ch", 0}, {"i", granSampleIdx}, {"v", 3}}})}}.dump(),
                 fx.cookie).status == 200);
  const Resp rG3 = httpCall(
      fx.port, "POST", "/api/panel/structure",
      R"({"action":"assign_material","kind":"sample","ch":0,"slot":2,"path":"Samples/note_c5.wav"})", fx.cookie);
  CHECK(rG3.status == 200);
  CHECK(RESPONSE_JSON(rG3.body)["slot"] == 2);

  // 2) Vocoder (mode 12): assign slot 4 -> must set Vocoder source to kSample (1), NOT kMic (0).
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure",
                 R"({"action":"channel_mode","ch":1,"enabled":true,"mode":12})", fx.cookie).status == 200);
  fx.waitFor("/api/panel/state", [](const json& j) { return j.at("channels").at(1).at("mode") == 12; });
  const Resp rVoc = httpCall(
      fx.port, "POST", "/api/panel/structure",
      R"({"action":"assign_material","kind":"sample","ch":1,"slot":3,"path":"Samples/note_c5.wav"})", fx.cookie);
  CHECK(rVoc.status == 200);
  CHECK(RESPONSE_JSON(rVoc.body)["slot"] == 3);
  const int vocSrcIdx = findParam(12, "source");
  const int vocSampleIdx = findParam(12, "sample");
  REQUIRE(vocSrcIdx >= 0 && vocSampleIdx >= 0);

  // 3) Wavetable (mode 2): assign table slot 1, then table slot 2 -> slot 1 preserved.
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure",
                 R"({"action":"channel_mode","ch":2,"enabled":true,"mode":2})", fx.cookie).status == 200);
  fx.waitFor("/api/panel/state", [](const json& j) { return j.at("channels").at(2).at("mode") == 2; });
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure",
                 R"({"action":"assign_material","kind":"table","ch":2,"slot":0,"path":"builtin:bell"})",
                 fx.cookie).status == 200);
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure",
                 R"({"action":"assign_material","kind":"table","ch":2,"slot":1,"path":"builtin:organ"})",
                 fx.cookie).status == 200);

  // 4) User Wave: assign slot 1 and slot 3 -> slot 1 preserved, slot 2 stays empty.
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure",
                 R"({"action":"assign_material","kind":"wave","slot":0,"path":"Samples/note_c4.wav"})",
                 fx.cookie).status == 200);
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure",
                 R"({"action":"assign_material","kind":"wave","slot":2,"path":"Samples/note_c5.wav"})",
                 fx.cookie).status == 200);

  const json st = fx.waitFor("/api/panel/state", [&](const json& j) {
    const json& r = j.at("resources");
    return r.at("tables").at(1) == "builtin:organ" && r.at("waves").at(2) == "Samples/note_c5.wav" &&
           r.at("samples").size() >= 3;
  });
  auto findSampleSlot = [&](int idx) -> std::string {
    for (const auto& s : st["resources"]["samples"]) {
      if (s["i"] == idx) return s["p"].get<std::string>();
    }
    return {};
  };
  CHECK(findSampleSlot(0) == "Samples/note_c4.wav");
  CHECK(findSampleSlot(1).empty());  // slot 2 remains empty
  CHECK(findSampleSlot(2) == "Samples/note_c5.wav");
  CHECK(findSampleSlot(3) == "Samples/note_c5.wav");
  CHECK_EQ(static_cast<int>(std::lround(st["channels"][1]["params"][static_cast<size_t>(vocSrcIdx)].get<float>())), 1);
  CHECK_EQ(static_cast<int>(std::lround(st["channels"][1]["params"][static_cast<size_t>(vocSampleIdx)].get<float>())), 4);
  CHECK(st["resources"]["tables"][0] == "builtin:bell");
  CHECK(st["resources"]["tables"][1] == "builtin:organ");
  CHECK(st["resources"]["waves"][0] == "Samples/note_c4.wav");
  CHECK(st["resources"]["waves"][1] == "");  // empty user wave slot
  CHECK(st["resources"]["waves"][2] == "Samples/note_c5.wav");

  // 5) Empty slot i18n label exists in ja and en.
  const Resp rJa = httpCall(fx.port, "GET", "/lang/ja.json", "", fx.cookie);
  const Resp rEn = httpCall(fx.port, "GET", "/lang/en.json", "", fx.cookie);
  CHECK_EQ(rJa.status, 200);
  CHECK_EQ(rEn.status, 200);
  const json jaLang = RESPONSE_JSON(rJa.body);
  const json enLang = RESPONSE_JSON(rEn.body);
  CHECK(jaLang["strings"]["web.mat_empty"] == "\xE7\xA9\xBA");
  CHECK(enLang["strings"]["web.mat_empty"] == "Empty");
}

// ENGLISH: read-only, for any text.
TEST(web_panel3, lyrics_english_api) {
  PanelFixture fx("lyrics_english");
  auto ask = [&](const std::string& text) {
    const Resp r = httpCall(fx.port, "POST", "/api/panel/structure", json{{"action", "lyrics_english"}, {"text", text}}.dump(), fx.cookie);
    CHECK_EQ(r.status, 200);
    return RESPONSE_JSON(r.body);
  };
  const std::string before = fx.synth.patch().lyrics.text.data();
  const json j = ask("Dance with me, \xE5\x90\x9B tonight!");
  CHECK(j["ok"] == true);
  REQUIRE(j["words"].size() == 5);
  CHECK(j["words"][0]["text"] == "Dance");
  CHECK(j["words"][0]["romaji"] == "da n su");
  CHECK(j["words"][3]["romaji"] == "");
  CHECK(j["fitting"] == "da n su wi zu mi twu na i to");
  CHECK(j["count"] == 10);
  CHECK(j["overSyllables"] == false);
  CHECK(std::string(fx.synth.patch().lyrics.text.data()) == before);
  // Empty, symbols, half a character at the cut, far too long.
  CHECK(ask("")["words"].empty());
  CHECK(ask("!?")["fitting"] == "");
  std::string many;
  for (int i = 0; i < 3000; ++i) many += "\xE3\x81\x82";
  CHECK(ask(many)["count"] == 0);
  std::string robots;
  for (int i = 0; i < 1000; ++i) robots += "robot ";
  const json o = ask(robots);
  CHECK(o["overSyllables"] == true);
  CHECK(o["fittingWords"] == 21);
}

TEST(web_panel3, lyrics_hiragana_rejected_400_and_patch_roundtrip_safe) {
  PanelFixture fx("lyrics_utf8");

  // 1) Web POST /api/panel/structure with hiragana LYRIC must return 400 and never crash.
  const std::string hiraBody =
      json{{"action", "lyrics"}, {"text", "\xE3\x81\x82\xE3\x81\x84\xE3\x81\x86\xE3\x81\x88\xE3\x81\x8A"}, {"loop", true}, {"reset", false}}.dump();
  const Resp rHira = httpCall(fx.port, "POST", "/api/panel/structure", hiraBody, fx.cookie);
  CHECK_EQ(rHira.status, 400);
  const json jHira = RESPONSE_JSON(rHira.body);
  CHECK(jHira["ok"] == false);

  // Control characters must also be rejected with 400.
  const std::string ctrlBody =
      json{{"action", "lyrics"}, {"text", std::string("sa") + std::string(1, '\x07') + "ku"}, {"loop", true}, {"reset", false}}.dump();
  const Resp rCtrl = httpCall(fx.port, "POST", "/api/panel/structure", ctrlBody, fx.cookie);
  CHECK_EQ(rCtrl.status, 400);

  // Server must still be alive and accept valid ASCII romaji lyrics afterward.
  const Resp rAlive = httpCall(fx.port, "GET", "/api/panel/state", "", fx.cookie);
  CHECK_EQ(rAlive.status, 200);
  const std::string okBody =
      json{{"action", "lyrics"}, {"text", "sa ku ra"}, {"loop", true}, {"reset", false}}.dump();
  const Resp rOk = httpCall(fx.port, "POST", "/api/panel/structure", okBody, fx.cookie);
  CHECK_EQ(rOk.status, 200);
  const json jOk = RESPONSE_JSON(rOk.body);
  CHECK(jOk["ok"] == true);
  CHECK_EQ(jOk["count"].get<int>(), 3);

  // All 4 languages must provide web.panel_lyrics_ascii_only.
  for (const char* path : {"/lang/en.json", "/lang/ja.json", "/lang/zh-Hans.json", "/lang/zh-Hant.json"}) {
    const Resp rLang = httpCall(fx.port, "GET", path, "", fx.cookie);
    CHECK_EQ(rLang.status, 200);
    const json lj = RESPONSE_JSON(rLang.body);
    CHECK(lj["strings"].contains("web.panel_lyrics_ascii_only"));
    CHECK(!lj["strings"]["web.panel_lyrics_ascii_only"].get<std::string>().empty());
  }

  // 2) Long hiragana lyrics in a third-party patch (> 383 bytes) must load & save without
  //    throwing or cutting mid-UTF-8 character.
  std::string longHira;
  for (int i = 0; i < 150; ++i) longHira += "\xE3\x81\x82";  // 150 * 3 = 450 bytes
  Patch src = makeInitPatch();
  src.lyrics.setText(longHira.c_str());
  const std::string truncated = src.lyrics.text.data();
  CHECK(truncated.size() <= static_cast<size_t>(kLyricsTextMax - 1));
  CHECK_EQ(truncated.size() % 3, static_cast<size_t>(0));  // 381 bytes (127 full 3-byte chars)
  CHECK_EQ(truncated.size(), static_cast<size_t>(381));
  // Strict nlohmann::json dump (throws on invalid UTF-8) must succeed.
  CHECK(!json(truncated).dump().empty());

  // Construct raw patch JSON with the full 450-byte hiragana lyrics and load + save it.
  json rawPatch = json::parse(patchToJson(makeInitPatch()));
  rawPatch["lyrics"] = json{{"text", longHira}, {"end", 0}};
  Patch loaded;
  const PatchIoResult loadRes = patchFromJson(rawPatch.dump(), loaded);
  CHECK(loadRes.ok);
  const std::string loadedText = loaded.lyrics.text.data();
  CHECK_EQ(loadedText.size(), static_cast<size_t>(381));
  CHECK(!json(loadedText).dump().empty());
  const std::string savedJson = patchToJson(loaded);
  CHECK(!savedJson.empty());
  const json reparsed = json::parse(savedJson);
  CHECK(reparsed["lyrics"]["text"] == loadedText);

  // 3) parseLyrics must never emit invalid UTF-8 fragments into errors even for hiragana or broken bytes.
  std::array<Syllable, kMaxSyllables> syls{};
  std::vector<std::string> errs;
  const int n1 = parseLyrics("\xE3\x81\x82\xE3\x81\x84 sa \xE3\x81\x86", syls, &errs);
  CHECK_EQ(n1, 1);
  CHECK(!errs.empty());
  CHECK(!json(errs).dump().empty());

  errs.clear();
  const int n2 = parseLyrics("ka\xE3\x81sa", syls, &errs);  // truncated 2-byte sequence
  CHECK_EQ(n2, 2);
  CHECK(!errs.empty());
  CHECK(!json(errs).dump().empty());

  // 4) WebSessionStore::create must truncate multi-byte labels on UTF-8 boundaries (<= 48 bytes).
  const fs::path sessDir = fs::path(freshDir("sess_utf8"));
  WebSessionStore store;
  store.load((sessDir / "web_sessions.json").string(), 1000);
  std::string longLabel;
  for (int i = 0; i < 20; ++i) longLabel += "\xE3\x81\x82";  // 60 bytes
  const std::string token = store.create(longLabel, 1000);
  CHECK(!token.empty());
  const auto list = store.list();
  REQUIRE(list.size() == 1);
  CHECK(list[0].label.size() <= 48u);
  CHECK_EQ(list[0].label.size() % 3, static_cast<size_t>(0));
  CHECK(!json(list[0].label).dump().empty());
}

TEST(web_panel3, granular_speed_primary_and_mod_dest_mode9_visibility) {
  PanelFixture fx("gran_speed");

  // 1) Schema: Granular primary 8 knobs must follow Proposal P1.
  const json schema = RESPONSE_JSON(httpCall(fx.port, "GET", "/api/panel/schema", "", fx.cookie).body);
  const json& gran = schema["modes"][static_cast<size_t>(SynthMode::Granular)];
  std::vector<std::string> primaryKeys;
  for (const auto& pi : gran["primary"]) {
    primaryKeys.push_back(gran["params"][pi.get<size_t>()]["k"].get<std::string>());
  }
  const std::vector<std::string> expectedPrimary = {
      "source", "sample", "position", "speed", "size_ms", "density", "pitch", "freeze"};
  CHECK(primaryKeys == expectedPrimary);

  // 2) Non-Granular default patch (VA): AMode9 / BMode9 / CMode9 must NOT appear in modDests.
  auto hasDest = [](const json& st, int id) {
    for (const auto& d : st["modDests"]) {
      if (d["id"].get<int>() == id) return true;
    }
    return false;
  };
  const int a9 = static_cast<int>(ModDest::AMode9);
  const int b9 = static_cast<int>(ModDest::BMode9);
  const int c9 = static_cast<int>(ModDest::CMode9);
  const json stVa = RESPONSE_JSON(httpCall(fx.port, "GET", "/api/panel/state", "", fx.cookie).body);
  CHECK(!hasDest(stVa, a9));
  CHECK(!hasDest(stVa, b9));
  CHECK(!hasDest(stVa, c9));

  // 3) Switch CH A to Granular: AMode9 ("A SPEED") appears right after AMode8; BMode9/CMode9 stay hidden.
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure",
                 R"({"action":"channel_mode","ch":0,"enabled":true,"mode":4})", fx.cookie).status == 200);
  const json stGran = fx.waitFor("/api/panel/state", [](const json& j) {
    return j.at("channels").at(0).at("mode") == 4;
  });
  CHECK(hasDest(stGran, a9));
  CHECK(!hasDest(stGran, b9));
  CHECK(!hasDest(stGran, c9));
  int idxA8 = -1, idxA9 = -1;
  std::string labelA9;
  for (size_t i = 0; i < stGran["modDests"].size(); ++i) {
    const int id = stGran["modDests"][i]["id"].get<int>();
    if (id == static_cast<int>(ModDest::AMode8)) idxA8 = static_cast<int>(i);
    if (id == a9) {
      idxA9 = static_cast<int>(i);
      labelA9 = stGran["modDests"][i]["label"].get<std::string>();
    }
  }
  CHECK(idxA8 >= 0 && idxA9 == idxA8 + 1);
  CHECK(labelA9 == "A SPEED");

  // 4) Assign LFO 1 -> AMode9 via Web structure endpoint and verify state.
  const std::string routeBody = json{
      {"action", "matrix_slot"}, {"slot", 0}, {"source", static_cast<int>(ModSource::Lfo1)},
      {"dest", a9}, {"via", 0}, {"sourceCc", 1}, {"viaCc", 1}, {"amount", 0.5}, {"clear", false},
  }.dump();
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure", routeBody, fx.cookie).status == 200);
  const json stRouted = fx.waitFor("/api/panel/state", [a9](const json& j) {
    return j.at("matrix").at(0).at("dstId") == a9;
  });
  CHECK(stRouted["matrix"][0]["dst"] == "A SPEED");

  // 5) Patch JSON round-trip preserves Granular speed = -1.5x and ModDest::AMode9.
  Patch p = makeInitPatch();
  p.channels[0].setMode(SynthMode::Granular);
  p.channels[0].setParam("speed", -1.5f);
  p.matrix[0].source = ModSource::Lfo1;
  p.matrix[0].dest = ModDest::AMode9;
  p.matrix[0].amount = 0.75f;
  Patch back;
  CHECK(patchFromJson(patchToJson(p), back).ok);
  CHECK_NEAR(back.channels[0].param("speed"), -1.5f, 1e-5f);
  CHECK(back.matrix[0].dest == ModDest::AMode9);
  CHECK_NEAR(back.matrix[0].amount, 0.75f, 1e-5f);
}
