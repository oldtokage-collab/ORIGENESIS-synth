// v0.99.7 Web Editor: the Image Filter CURVE (POST /api/curve/edit, GET /api/curve/state).
// - /curve.js is served; the state names SOURCE CURVE, its bands and its points
// - a "set" changes the playing patch in place: the sounding note goes on, no
//   patch hand-over (the v0.99.6 PAINT fault must not come back)
// - out-of-range values, too many points, x not increasing and a slot that is
//   not an Image Filter are refused
#include "test.h"
#include "disk_writer.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <thread>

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
  const fs::path p = fs::path(OG_TEST_TMP_DIR) / ("og_v0997_" + std::string(name) + "_" + std::to_string(++seq));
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

// Channel A: VA with an Image Filter (SOURCE CURVE) in slot 1.
struct CurveHarness {
  std::string root;
  Engine engine;
  ui::Synth synth;
  platform::WebServer server;
  std::atomic<bool> runUi{true};
  std::thread uiThread;
  int port = 0;
  std::string cookie;

  explicit CurveHarness(const char* name) : root(freshDir(name)), synth(engine) {
    fs::create_directories(fs::path(root) / "Patches");
    engine.prepare(48000.0, 256);
    synth.setBackgroundEdits(false);
    synth.setSettingsDir(root);
    synth.scanData(root);
    synth.useInitPatch();
    synth.setSlotType(0, 0, ProcType::ImageFilter);
    synth.setSlotParam(0, 0, kImgFltSourceParam, 1.0f);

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
      float l[256]{}, r[256]{};
      while (runUi.load()) {
        engine.process(l, r, 256);
        synth.pollLoad();
        const double ms = 110.0 + std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        server.pumpUi(synth, ms, 5, 0.0f, 0.0f);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    const Resp login = httpCall(port, "POST", "/api/auth/login", "{\"pin\":\"123456\"}");
    REQUIRE(login.status == 200);
    cookie = login.cookie;
  }

  ~CurveHarness() {
    runUi.store(false);
    if (uiThread.joinable()) uiThread.join();
    server.stop();
    std::error_code ec;
    og::waitForDiskWrites();  // v0.99.30: the disk thread may still write web_sessions.json there
    fs::remove_all(root, ec);
  }

  Resp edit(const json& body) { return httpCall(port, "POST", "/api/curve/edit", body.dump(), cookie); }
};

}  // namespace

TEST(web_curve, state_and_script) {
  CurveHarness h("state");
  const Resp js = httpCall(h.port, "GET", "/curve.js");
  REQUIRE(js.status == 200);
  CHECK(js.body.find("window.OGCurve") != std::string::npos);
  std::this_thread::sleep_for(std::chrono::milliseconds(60));
  const Resp st = httpCall(h.port, "GET", "/api/curve/state?ch=0&slot=0", "", h.cookie);
  REQUIRE(st.status == 200);
  const json j = RESPONSE_JSON(st.body);
  CHECK(j["ok"].get<bool>());
  CHECK(j["source"] == "curve");
  CHECK(j["curve"].size() == 2u);
  CHECK(j["bands"].get<int>() == 48);
  CHECK(std::fabs(j["depth"].get<double>() - 1.0) < 1e-6);
  // Not logged in: refused.
  CHECK(httpCall(h.port, "GET", "/api/curve/state?ch=0&slot=0").status == 401);
}

TEST(web_curve, set_keeps_the_note_sounding) {
  CurveHarness h("set");
  REQUIRE(h.edit({{"action", "note"}, {"note", 60}, {"on", true}, {"vel", 0.8}}).status == 200);
  const auto voiceEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
  while (h.engine.stats().activeVoices < 1 && std::chrono::steady_clock::now() < voiceEnd) {
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
  }
  const uint32_t swaps0 = h.engine.stats().patchSwaps;
  CHECK(h.engine.stats().activeVoices >= 1);
  // Several edits as a drag sends them.
  for (int k = 0; k < 8; ++k) {
    const double db = -12.0 + 3.0 * k;
    const Resp r = h.edit({{"action", "set"}, {"ch", 0}, {"slot", 0},
                           {"curve", json::array({json::array({0.0, 0.0}), json::array({0.4, db}), json::array({1.0, -6.0})})}});
    REQUIRE(r.status == 200);
    const json j = RESPONSE_JSON(r.body);
    CHECK(j["curve"].size() == 3u);
    CHECK(std::fabs(j["curve"][1][1].get<double>() - db) < 1e-4);
  }
  // Wait for /api/curve/state and /api/state snapshots to reflect the last edit.
  json sj;
  const auto syncEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
  while (std::chrono::steady_clock::now() < syncEnd) {
    const Resp st = httpCall(h.port, "GET", "/api/curve/state?ch=0&slot=0", "", h.cookie);
    if (st.status == 200) {
      sj = RESPONSE_JSON(st.body);
      if (sj.contains("curve") && sj["curve"].size() == 3u && std::fabs(sj["curve"][1][1].get<double>() - 9.0) < 1e-4) {
        break;
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
  }
  CHECK_EQ(h.engine.stats().patchSwaps, swaps0);  // changed in place, not handed over
  CHECK(h.engine.stats().activeVoices >= 1);     // the note still sounds
  CHECK(sj["curve"].size() == 3u);
  CHECK(sj["curve"].size() == 3u && std::fabs(sj["curve"][1][1].get<double>() - 9.0) < 1e-4);
  const Resp gs = httpCall(h.port, "GET", "/api/state", "", h.cookie);
  REQUIRE(gs.status == 200);
  CHECK(RESPONSE_JSON(gs.body)["edited"].get<bool>());
  REQUIRE(h.edit({{"action", "note"}, {"note", 60}, {"on", false}}).status == 200);
}

TEST(web_curve, bad_requests_refused) {
  CurveHarness h("bad");
  auto set = [&](const json& curve, int ch = 0, int slot = 0) {
    return h.edit({{"action", "set"}, {"ch", ch}, {"slot", slot}, {"curve", curve}}).status;
  };
  json many = json::array();
  for (int i = 0; i < 17; ++i) many.push_back({i / 16.0, 0.0});
  CHECK_EQ(set(many), 400);
  CHECK_EQ(set(json::array({json::array({0.0, 0.0})})), 400);                                // one point
  CHECK_EQ(set(json::array({json::array({0.0, 0.0}), json::array({1.0, 13.0})})), 400);     // > +12 dB
  CHECK_EQ(set(json::array({json::array({0.0, -25.0}), json::array({1.0, 0.0})})), 400);    // < -24 dB
  CHECK_EQ(set(json::array({json::array({0.0, 0.0}), json::array({1.5, 0.0})})), 400);      // x > 1
  CHECK_EQ(set(json::array({json::array({0.0, 0.0}), json::array({0.6, 1.0}), json::array({0.5, 1.0}),
                            json::array({1.0, 0.0})})),
           400);                                                                               // x not increasing
  CHECK_EQ(set("x"), 400);
  CHECK_EQ(set(json::array({json::array({0.0, 0.0}), json::array({1.0, 0.0})}), 3, 0), 400);  // channel
  CHECK_EQ(set(json::array({json::array({0.0, 0.0}), json::array({1.0, 0.0})}), 1, 0), 409);  // not an Image Filter
  CHECK_EQ(h.edit({{"action", "nope"}}).status, 400);
  CHECK(curveIsDefault(h.synth.patch().channels[0].slots[0].curve));  // nothing changed
}
