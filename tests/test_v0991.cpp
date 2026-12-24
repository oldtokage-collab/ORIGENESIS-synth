// v0.99.1 (SPEC 13): Web Editor PANEL / KNOBS backend tests:
// - /api/panel/schema generated directly from engine ParamLayout (all 13 modes,
//   all 7 slot types, AMP/Master ADSR, LFO, master FX, ARP, GLITCH) with 100%
//   parameter coverage
// - /api/panel/batch latest-wins coalescing, immediate non-blocking 200 OK,
//   UI-thread Synth application, unsaved (*) mark without modifying disk file
//   until /api/patches/save, and 0 dropped engine events under 30+ Hz burst
// - PERF settings debounced persistence (immediate audio update, disk save only
//   on commit:true or after 400 ms idle, patch edited() stays false)
// - /api/panel/structure (channel mode, slot type, slot swap) + bidirectional
//   SSE events ("panel" and throttled "param" with source/seq tagging)
// - /panel.js static serving and 4-language web.panel_* translations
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

#include "core/amp_params.h"
#include "core/mode_order.h"
#include "core/engine.h"
#include "core/mod_edit.h"
#include "core/patch.h"
#include "file_util.h"
#include "fx/fx_params.h"
#include "modes/mode.h"
#include "panel_meta.h"
#include "patch_json.h"
#include "paths.h"
#include "proc/proc.h"
#include "settings.h"
#include "synth.h"
#include "test.h"
#include "web_server.h"
#include "response_json.h"

using namespace og;
using json = nlohmann::json;

namespace {

namespace fs = std::filesystem;

std::string freshDir(const char* name) {
  const fs::path p = fs::path(OG_TEST_TMP_DIR) / ("v0991_" + std::string(name));
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p, ec);
  return p.string();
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

std::string sendRawHttp(int port, const std::string& rawRequest, int recvTimeoutMs = 8000) {
  TestSock s = connectLocal(port, recvTimeoutMs);
  if (s == kBadSock) return "";
  size_t off = 0;
  while (off < rawRequest.size()) {
    const int n = static_cast<int>(send(s, rawRequest.data() + off, static_cast<int>(rawRequest.size() - off), 0));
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
  closeTestSock(s);
  return resp;
}

int parseStatusCode(const std::string& resp) {
  const size_t sp = resp.find(' ');
  if (sp == std::string::npos) return 0;
  return std::atoi(resp.c_str() + sp + 1);
}

std::string responseBody(const std::string& resp) {
  const size_t p = resp.find("\r\n\r\n");
  return p == std::string::npos ? "" : resp.substr(p + 4);
}

std::string extractCookie(const std::string& resp, const std::string& name) {
  const std::string needle = "Set-Cookie: " + name + "=";
  const size_t p = resp.find(needle);
  if (p == std::string::npos) return "";
  const size_t start = p + needle.size();
  const size_t end = resp.find_first_of(";\r\n", start);
  return resp.substr(start, end == std::string::npos ? std::string::npos : (end - start));
}

struct PanelFixture {
  std::string root;
  std::string dataDir;
  Engine engine;
  og::ui::Synth synth{engine};
  og::platform::WebServer web;
  int port = 0;
  std::string cookie;
  std::atomic<bool> stopPump{false};
  std::atomic<bool> pausePump{false};
  std::atomic<double> pumpMs{0.0};
  std::mutex uiMu;
  std::thread uiPump;

  explicit PanelFixture(const char* name) {
    root = freshDir(name);
    dataDir = root + "/data";
    fs::create_directories(dataDir + "/Patches");
    fs::create_directories(dataDir + "/Lang");

    // Seed a user patch with an active matrix route so matrix editing can be verified.
    Patch p = makeInitPatch();
    p.setName("PanelTest");
    p.channels[0].enabled = true;
    p.channels[0].mode = SynthMode::VA;
    p.channels[0].slots[0].setType(ProcType::Filter);
    p.matrix[0].source = ModSource::Env1;
    p.matrix[0].dest = ModDest::ASlot1P1;
    p.matrix[0].amount = 0.25f;
    PatchMeta meta;
    meta.id = "panel-test-01";
    meta.category = "SYNTH";
    CHECK(savePatchFileWithMeta(dataDir + "/Patches/panel_test.json", p, meta));

    engine.prepare(48000.0);
    synth.setBackgroundEdits(false);
    synth.setSettingsDir(dataDir);
    synth.scanData(dataDir);
    CHECK(synth.selectPatch(0));

    og::platform::WebServerConfig cfg;
    cfg.paths.dataDir = dataDir;
    cfg.paths.factoryDir = root + "/factory";
    cfg.paths.webDir = (fs::path(OG_SOURCE_DIR) / "assets" / "web").string();
    cfg.langDir = (fs::path(OG_SOURCE_DIR) / "lang").string();
    cfg.bindAddr = "127.0.0.1";
    cfg.port = 0;
    cfg.fixedPinForTest = "246810";
    std::string err;
    CHECK(web.start(cfg, &err));
    port = web.boundPort();
    CHECK(port > 0);

    // Initial UI pump so PanelSnap is initialized before first HTTP request.
    web.pumpUi(synth, 100.0, 12, 0.1f, 0.1f);
    pumpMs.store(100.0, std::memory_order_relaxed);

    uiPump = std::thread([this] {
      const auto t0 = std::chrono::steady_clock::now();
      while (!stopPump.load(std::memory_order_acquire)) {
        if (!pausePump.load(std::memory_order_acquire)) {
          std::lock_guard<std::mutex> lk(uiMu);
          const double ms = 100.0 + std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
          pumpMs.store(ms, std::memory_order_relaxed);
          web.pumpUi(synth, ms, 12, 0.1f, 0.1f);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    });

    const std::string loginResp = httpReq("POST", "/api/auth/login", "", "{\"pin\":\"246810\"}");
    CHECK_EQ(parseStatusCode(loginResp), 200);
    cookie = extractCookie(loginResp, "og_session");
    CHECK(!cookie.empty());
  }

  ~PanelFixture() {
    stopPump.store(true, std::memory_order_release);
    if (uiPump.joinable()) uiPump.join();
    web.stop();
  }

  std::string httpReq(const std::string& method, const std::string& target, const std::string& tok,
                      const std::string& body = "") const {
    std::string req = method + " " + target + " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) + "\r\n";
    if (!tok.empty()) req += "Cookie: og_session=" + tok + "\r\n";
    if (method != "GET" && method != "HEAD") {
      req += "X-OG-Web: 1\r\nContent-Type: application/json\r\n";
      req += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    }
    req += "\r\n" + body;
    return sendRawHttp(port, req);
  }
};

}  // namespace

TEST(web_panel, modes_in_the_order_shown) {
  PanelFixture fx("mode_order");
  // The patch list's filter: the names its patches carry, every mode once, in the order of the device.
  const json pj = RESPONSE_JSON(responseBody(fx.httpReq("GET", "/api/patches", fx.cookie)));
  std::vector<std::string> names;
  for (const SynthMode m : kModeOrder) names.push_back(ui::modeShortName(m));
  CHECK(pj["modeOrder"].get<std::vector<std::string>>() == names);
  // The page keeps no order of its own.
  std::string panel, app;
  REQUIRE(readTextFile(std::string(OG_SOURCE_DIR) + "/assets/web/panel.js", panel));
  REQUIRE(readTextFile(std::string(OG_SOURCE_DIR) + "/assets/web/app.js", app));
  CHECK(panel.find("schema.modeOrder") != std::string::npos);
  CHECK(panel.find("schema.modes.forEach") == std::string::npos);
  CHECK(app.find("state.modeOrder.filter") != std::string::npos);
}

TEST(web_panel, schema_matches_engine_layouts) {
  PanelFixture fx("schema");

  // /api/hello advertises panel capability.
  const std::string helloResp = fx.httpReq("GET", "/api/hello", fx.cookie);
  CHECK_EQ(parseStatusCode(helloResp), 200);
  const json hj = RESPONSE_JSON(responseBody(helloResp));
  CHECK(hj["capabilities"]["panel"].get<bool>());

  // /api/panel/schema mirrors engine ParamLayouts 1:1.
  const std::string resp = fx.httpReq("GET", "/api/panel/schema", fx.cookie);
  CHECK_EQ(parseStatusCode(resp), 200);
  const json sj = RESPONSE_JSON(responseBody(resp));
  CHECK(sj["ok"].get<bool>());

  CHECK_EQ(static_cast<int>(sj["modes"].size()), kSynthModeCount);
  for (int m = 0; m < kSynthModeCount; ++m) {
    const ParamLayout& lay = *modeOps(static_cast<SynthMode>(m)).layout;
    const auto& mj = sj["modes"][static_cast<size_t>(m)];
    CHECK_EQ(static_cast<int>(mj["params"].size()), lay.count);
    for (int i = 0; i < lay.count; ++i) {
      const auto& pj = mj["params"][static_cast<size_t>(i)];
      CHECK(pj["k"].get<std::string>() == std::string(lay.params[i].key));
      CHECK(std::fabs(pj["min"].get<float>() - lay.params[i].min) < 1e-4f);
      CHECK(std::fabs(pj["max"].get<float>() - lay.params[i].max) < 1e-4f);
      CHECK(std::fabs(pj["def"].get<float>() - lay.params[i].def) < 1e-4f);
    }
    // Every parameter must appear in groups (0 dropped).
    std::set<int> covered;
    for (const auto& g : mj["groups"]) {
      for (const auto& idx : g["params"]) covered.insert(idx.get<int>());
    }
    CHECK_EQ(static_cast<int>(covered.size()), lay.count);
  }

  // The numbers in the order the lists show them (core/mode_order.h): MODE's select on PC and phone.
  std::vector<int> order;
  for (const SynthMode m : kModeOrder) order.push_back(static_cast<int>(m));
  CHECK(sj["modeOrder"].get<std::vector<int>>() == order);

  CHECK_EQ(static_cast<int>(sj["slots"].size()), kProcTypeCount);
  for (int t = 0; t < kProcTypeCount; ++t) {
    const ParamLayout& lay = *procOps(static_cast<ProcType>(t)).layout;
    const auto& slj = sj["slots"][static_cast<size_t>(t)];
    CHECK_EQ(static_cast<int>(slj["params"].size()), lay.count);
  }

  CHECK_EQ(static_cast<int>(sj["amp"].size()), kAmpParamCount);
  CHECK_EQ(static_cast<int>(sj["lfo"].size()), kLfoFieldCount);
  CHECK_EQ(static_cast<int>(sj["fx"].size()), kFxCount);
  CHECK_EQ(static_cast<int>(sj["arp"].size()), og::ui::arpParamLayout().count);
  CHECK_EQ(static_cast<int>(sj["glitch"].size()), og::ui::glitchParamLayout().count);
}

TEST(web_panel, batch_coalesce_unsaved_and_engine_events) {
  PanelFixture fx("batch");
  const std::string diskBefore = [&] {
    std::string s;
    CHECK(readTextFile(fx.dataDir + "/Patches/panel_test.json", s));
    return s;
  }();

  // Pause pump under uiMu to verify server-side latest-wins coalescing across multiple requests.
  const int cutoffIdx = procOps(ProcType::Filter).layout->find("cutoff");
  CHECK(cutoffIdx >= 0);
  {
    std::lock_guard<std::mutex> lk(fx.uiMu);
    for (int step = 1; step <= 25; ++step) {
      const float hz = 200.0f + static_cast<float>(step) * 100.0f;  // final = 2700 Hz
      json body = {
          {"clientId", "c_test"},
          {"seq", step},
          {"commit", step == 25},
          {"edits", json::array({
              {{"t", "s"}, {"ch", 0}, {"sl", 0}, {"i", cutoffIdx}, {"v", hz}},
              {{"t", "a"}, {"ch", 0}, {"i", 0}, {"v", 0.55f}},
              {{"t", "f"}, {"u", 0}, {"i", 2}, {"v", 0.42f}},
              {{"t", "l"}, {"u", 0}, {"i", 2}, {"v", 4.5f}},
              {{"t", "x"}, {"u", 0}, {"v", -0.60f}},
              {{"t", "x"}, {"u", 5}, {"v", 0.90f}},  // unassigned slot: must be ignored
              {{"t", "mu"}, {"ch", 1}, {"v", 1}},
              {{"t", "fb"}, {"u", 2}, {"v", 1}},
          })},
      };
      const std::string r = fx.httpReq("POST", "/api/panel/batch", fx.cookie, body.dump());
      CHECK_EQ(parseStatusCode(r), 200);
    }
  }

  // Wait for UI thread to drain and apply the coalesced values.
  json st;
  const auto drainEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
  while (std::chrono::steady_clock::now() < drainEnd) {
    const std::string stResp = fx.httpReq("GET", "/api/panel/state", fx.cookie);
    if (parseStatusCode(stResp) == 200) {
      st = RESPONSE_JSON(responseBody(stResp));
      if (st.contains("edited") && st["edited"].get<bool>() &&
          std::fabs(st["channels"][0]["slots"][0]["params"][static_cast<size_t>(cutoffIdx)].get<float>() - 2700.0f) < 1.0f) {
        break;
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
  }
  CHECK(st["edited"].get<bool>());
  CHECK(std::fabs(st["channels"][0]["slots"][0]["params"][static_cast<size_t>(cutoffIdx)].get<float>() - 2700.0f) < 1.0f);
  CHECK(std::fabs(st["channels"][0]["amp"][0].get<float>() - 0.55f) < 1e-3f);
  CHECK(std::fabs(st["fx"]["units"][0]["params"][2].get<float>() - 0.42f) < 1e-3f);
  CHECK(std::fabs(st["lfos"][0][2].get<float>() - 4.5f) < 1e-3f);
  CHECK(std::fabs(st["matrix"][0]["amt"].get<float>() - (-0.60f)) < 1e-3f);
  CHECK(std::fabs(st["matrix"][5]["amt"].get<float>()) < 1e-4f);  // unassigned stayed 0
  CHECK(st["channels"][1]["mute"].get<bool>());
  CHECK(st["fx"]["units"][2]["bypass"].get<bool>());

  // File on disk must remain untouched until SAVE.
  std::string diskAfter;
  CHECK(readTextFile(fx.dataDir + "/Patches/panel_test.json", diskAfter));
  CHECK(diskBefore == diskAfter);

  // Process audio block to confirm engine consumes events with 0 drops.
  std::vector<float> outL(128, 0.0f), outR(128, 0.0f);
  fx.engine.process(outL.data(), outR.data(), 128);
  CHECK_EQ(fx.engine.stats().droppedEvents, 0u);
}

TEST(web_panel, perf_debounced_disk_persistence) {
  PanelFixture fx("perf_debounce");
  const fs::path settingsPath = fs::path(fx.dataDir) / "settings.json";
  std::error_code ec;
  fs::remove(settingsPath, ec);
  CHECK(!fs::exists(settingsPath));

  // Send ARP SWING edit with commit:false -> live state updates immediately, disk NOT written yet, patch not marked edited.
  const int swingIdx = og::ui::arpParamLayout().find("swing");
  CHECK(swingIdx >= 0);
  json dragBody = {
      {"clientId", "c_perf"},
      {"seq", 1},
      {"commit", false},
      {"edits", json::array({{{"t", "arp"}, {"i", swingIdx}, {"v", 72}}})},
  };
  // Hold uiMu so we drive the pre-debounce pump deterministically (immune to OS scheduling jitter).
  {
    std::lock_guard<std::mutex> lk(fx.uiMu);
    CHECK_EQ(parseStatusCode(fx.httpReq("POST", "/api/panel/batch", fx.cookie, dragBody.dump())), 200);
    const double tNow = fx.pumpMs.load(std::memory_order_relaxed) + 10.0;
    fx.web.pumpUi(fx.synth, tNow, 12, 0.1f, 0.1f);

    const json st = RESPONSE_JSON(responseBody(fx.httpReq("GET", "/api/panel/state", fx.cookie)));
    CHECK(!st["edited"].get<bool>());  // PERF is a device setting, not patch (*)
    CHECK_EQ(static_cast<int>(std::lround(st["perf"]["arp"][static_cast<size_t>(swingIdx)].get<float>())), 72);
    CHECK(!fs::exists(settingsPath));  // Debounced: not flushed to disk yet!
  }

  // Wait for the automatic 400 ms idle flush to persist settings.json (generous timeout under parallel load).
  const auto flushEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
  while (!fs::exists(settingsPath) && std::chrono::steady_clock::now() < flushEnd) {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  CHECK(fs::exists(settingsPath));
  Settings loaded;
  CHECK(loadSettingsFile(settingsPath.string(), loaded).ok);
  CHECK_EQ(loaded.arp.swing, 72);
}

TEST(web_panel, structure_and_bidirectional_sse) {
  PanelFixture fx("sse_sync");

  // Open SSE connection and verify initial "state" frame arrives.
  TestSock sse = connectLocal(fx.port, 5000);
  REQUIRE(sse != kBadSock);
  const std::string sseReq = "GET /api/events HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(fx.port) +
                             "\r\nCookie: og_session=" + fx.cookie + "\r\n\r\n";
  REQUIRE(send(sse, sseReq.data(), static_cast<int>(sseReq.size()), 0) > 0);

  auto readSseUntil = [&](int maxMs, const std::function<bool(const std::string&)>& pred) {
    std::string out;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(maxMs);
    char buf[2048];
    while (std::chrono::steady_clock::now() < deadline) {
      if (pred && pred(out)) break;
      fd_set rfds;
      FD_ZERO(&rfds);
      FD_SET(sse, &rfds);
      timeval tv{0, 50000};
      const int sel = select(static_cast<int>(sse) + 1, &rfds, nullptr, nullptr, &tv);
      if (sel > 0) {
        const int n = static_cast<int>(recv(sse, buf, sizeof buf, 0));
        if (n > 0) out.append(buf, static_cast<size_t>(n));
        else break;
      }
    }
    return out;
  };

  // Read initial headers + state event.
  const std::string initBuf = readSseUntil(3000, [](const std::string& s) {
    return s.find("text/event-stream") != std::string::npos && s.find("\n\n") != std::string::npos;
  });
  CHECK(initBuf.find("text/event-stream") != std::string::npos);

  // 1) Structural change via /api/panel/structure -> triggers "event: panel".
  const std::string sResp = fx.httpReq("POST", "/api/panel/structure", fx.cookie,
                                       "{\"action\":\"channel_mode\",\"ch\":1,\"enabled\":true,\"mode\":1}");
  CHECK_EQ(parseStatusCode(sResp), 200);

  // 2) Device-side edit -> triggers "event: param" tagged src="device".
  std::string stream = readSseUntil(3000, [](const std::string& s) {
    return s.find("event: panel") != std::string::npos;
  });
  {
    std::lock_guard<std::mutex> lk(fx.uiMu);
    fx.synth.setAmpParam(0, 0, 0.33f);
  }
  stream += readSseUntil(3000, [](const std::string& s) {
    return s.find("event: param") != std::string::npos && s.find("\"src\":\"device\"") != std::string::npos;
  });
  closeTestSock(sse);

  CHECK(stream.find("event: panel") != std::string::npos);
  CHECK(stream.find("event: param") != std::string::npos);
  CHECK(stream.find("\"src\":\"device\"") != std::string::npos);

  const json st = RESPONSE_JSON(responseBody(fx.httpReq("GET", "/api/panel/state", fx.cookie)));
  CHECK(st["channels"][1]["enabled"].get<bool>());
  CHECK_EQ(st["channels"][1]["mode"].get<int>(), static_cast<int>(SynthMode::FM));
}

TEST(web_panel, static_panel_js_and_4_languages) {
  PanelFixture fx("i18n");

  const std::string jsResp = fx.httpReq("GET", "/panel.js", "");
  CHECK_EQ(parseStatusCode(jsResp), 200);
  CHECK(jsResp.find("application/javascript") != std::string::npos);
  CHECK(responseBody(jsResp).find("window.OGPanel") != std::string::npos);

  for (const char* code : {"en", "ja", "zh-Hans", "zh-Hant"}) {
    const std::string lResp = fx.httpReq("GET", std::string("/lang/") + code + ".json", "");
    CHECK_EQ(parseStatusCode(lResp), 200);
    const json lj = RESPONSE_JSON(responseBody(lResp));
    CHECK(lj.contains("strings"));
    const auto& st = lj["strings"];
    CHECK(st.contains("web.panel_live_hint"));
    CHECK(st.contains("web.panel_knob_help"));
    CHECK(st.contains("web.panel_device_setting"));
    CHECK(st.contains("web.panel_matrix_empty"));
    CHECK(!st["web.panel_live_hint"].get<std::string>().empty());
  }
}
