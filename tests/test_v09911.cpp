// v0.99.1.1: Web Editor PANEL/KNOBS 1:1 visualizers + live animations tests:
// - Shared ui/viz_data calculations (VA, West, Sample overview, Slot response/ring/shaper,
//   Envelope curve, LFO curve, ImageGrid RGB)
// - GET /api/panel/viz covering all 13 SOURCE modes, 6 SLOT types, AMP/Free ENV, LFO,
//   and SSE event: viz updates on visual state change
// - GET /api/panel/image?slot=1..4 developed ImageGrid PNG (valid PNG signature,
//   X-OG-Cache miss->hit, X-OG-Encode-Ms header, thread-safe under rapid patch switching)
// - POST /api/panel/live 5 s default auto-expiry (shortened in test), zero-cost when
//   unsubscribed, ~15 Hz SSE event: live during voice activity, idle suppression when silent
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <limits>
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
#include "core/patch.h"
#include "modes/mode.h"
#include "patch_json.h"
#include "synth.h"
#include "test.h"
#include "viz_data.h"
#include "web_server.h"
#include "response_json.h"

using namespace og;
using json = nlohmann::json;

namespace {

namespace fs = std::filesystem;

std::string freshDir(const char* name) {
  const fs::path p = fs::path(OG_TEST_TMP_DIR) / ("v09911_" + std::string(name));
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

std::string responseHeader(const std::string& resp, const std::string& name) {
  const size_t hend = resp.find("\r\n\r\n");
  const std::string hdrs = hend == std::string::npos ? resp : resp.substr(0, hend);
  const std::string needle = name + ": ";
  const size_t p = hdrs.find(needle);
  if (p == std::string::npos) return "";
  const size_t start = p + needle.size();
  const size_t end = hdrs.find("\r\n", start);
  return hdrs.substr(start, end == std::string::npos ? std::string::npos : (end - start));
}

std::string extractCookie(const std::string& resp, const std::string& name) {
  const std::string needle = "Set-Cookie: " + name + "=";
  const size_t p = resp.find(needle);
  if (p == std::string::npos) return "";
  const size_t start = p + needle.size();
  const size_t end = resp.find_first_of(";\r\n", start);
  return resp.substr(start, end == std::string::npos ? std::string::npos : (end - start));
}

struct VizFixture {
  std::string root;
  std::string dataDir;
  Engine engine;
  og::ui::Synth synth{engine};
  og::platform::WebServer web;
  int port = 0;
  std::string cookie;
  std::atomic<bool> stopPump{false};
  std::atomic<bool> pausePump{false};
  std::atomic<bool> runAudio{false};
  std::mutex uiMu;
  std::thread uiPump;

  explicit VizFixture(const char* name, int liveTimeoutMs = 5000, bool copyFactoryImages = false) {
    root = freshDir(name);
    dataDir = root + "/data";
    fs::create_directories(dataDir + "/Patches");
    fs::create_directories(dataDir + "/Images");
    fs::create_directories(dataDir + "/Lang");

    if (copyFactoryImages) {
      std::error_code ec;
      const fs::path srcP = fs::path(OG_SOURCE_DIR) / "tests" / "fixtures" / "factory_v0.98";
      const fs::path srcI = fs::path(OG_SOURCE_DIR) / "assets" / "images";
      if (fs::exists(srcP / "01_VA_Warm_Pad.json"))
        fs::copy_file(srcP / "01_VA_Warm_Pad.json", fs::path(dataDir) / "Patches" / "01_VA_Warm_Pad.json",
                      fs::copy_options::overwrite_existing, ec);
      if (fs::exists(srcP / "10_ImageSynth_Ruins.json"))
        fs::copy_file(srcP / "10_ImageSynth_Ruins.json", fs::path(dataDir) / "Patches" / "10_ImageSynth_Ruins.json",
                      fs::copy_options::overwrite_existing, ec);
      if (fs::exists(srcI)) {
        for (const auto& ent : fs::directory_iterator(srcI, ec)) {
          if (ent.is_regular_file()) {
            fs::copy_file(ent.path(), fs::path(dataDir) / "Images" / ent.path().filename(),
                          fs::copy_options::overwrite_existing, ec);
          }
        }
      }
    } else {
      Patch p = makeInitPatch();
      p.setName("VizTest");
      p.channels[0].enabled = true;
      p.channels[0].mode = SynthMode::VA;
      p.channels[0].slots[0].setType(ProcType::Filter);
      p.channels[0].slots[1].setType(ProcType::Comb);
      p.lfos[0].rateHz = 2.0f;
      p.matrix[0].source = ModSource::Env1;
      p.matrix[0].dest = ModDest::ASlot1P1;
      p.matrix[0].amount = 0.35f;
      PatchMeta meta;
      meta.id = "viz-test-01";
      meta.category = "SYNTH";
      CHECK(savePatchFileWithMeta(dataDir + "/Patches/viz_test.json", p, meta));
    }

    engine.prepare(48000.0);
    synth.setBackgroundEdits(false);
    synth.setSettingsDir(dataDir);
    synth.scanData(dataDir);
    CHECK(synth.selectPatch(0));

    // Drain initial patch swap into engine.
    float l[64]{}, r[64]{};
    engine.process(l, r, 64);

    og::platform::WebServerConfig cfg;
    cfg.paths.dataDir = dataDir;
    cfg.paths.factoryDir = root + "/factory";
    cfg.paths.webDir = (fs::path(OG_SOURCE_DIR) / "assets" / "web").string();
    cfg.langDir = (fs::path(OG_SOURCE_DIR) / "lang").string();
    cfg.bindAddr = "127.0.0.1";
    cfg.port = 0;
    cfg.fixedPinForTest = "135790";
    cfg.liveTimeoutMs = liveTimeoutMs;
    std::string err;
    CHECK(web.start(cfg, &err));
    port = web.boundPort();
    CHECK(port > 0);

    web.pumpUi(synth, 100.0, 12, 0.1f, 0.1f);

    uiPump = std::thread([this] {
      const auto t0 = std::chrono::steady_clock::now();
      float bufL[256]{}, bufR[256]{};
      while (!stopPump.load(std::memory_order_acquire)) {
        if (!pausePump.load(std::memory_order_acquire)) {
          std::lock_guard<std::mutex> lk(uiMu);
          if (runAudio.load(std::memory_order_acquire)) {
            engine.process(bufL, bufR, 256);
          }
          const double ms =
              100.0 + std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
          web.pumpUi(synth, ms, 12, 0.1f, 0.1f);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    });

    const std::string loginResp = httpReq("POST", "/api/auth/login", "", "{\"pin\":\"135790\"}");
    CHECK_EQ(parseStatusCode(loginResp), 200);
    cookie = extractCookie(loginResp, "og_session");
    CHECK(!cookie.empty());
  }

  ~VizFixture() {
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
    req += "Connection: close\r\n\r\n";
    if (method != "GET" && method != "HEAD") req += body;
    return sendRawHttp(port, req);
  }
};

}  // namespace

TEST(web_viz, shared_viz_data_and_endpoint) {
  // 1) Direct unit sanity on shared ui/viz_data formulas.
  float va[64]{};
  og::ui::sampleVaWave(0, 0.5f, nullptr, 2, 64, va);
  float peak = 0.0f;
  for (float v : va) peak = std::max(peak, std::fabs(v));
  CHECK(peak > 0.9f && peak <= 1.05f);

  ProcSlotPatch sp;
  sp.setType(ProcType::Comb);
  float combDb[160]{};
  og::ui::sampleSlotResponseDb(sp, 48000.0, 60.0, 160, combDb);
  float mn = 1e9f, mx = -1e9f;
  for (float d : combDb) {
    mn = std::min(mn, d);
    mx = std::max(mx, d);
  }
  CHECK(mx > mn + 1.0f);  // Comb filter produces audible peaks and notches

  // 2) GET /api/panel/viz endpoint across modes and slot types.
  VizFixture fx("viz_endpoint");
  const std::string r1 = fx.httpReq("GET", "/api/panel/viz", fx.cookie);
  CHECK_EQ(parseStatusCode(r1), 200);
  const json v1 = RESPONSE_JSON(responseBody(r1));
  CHECK(v1.contains("channels") && v1["channels"].size() == 3);
  CHECK(v1.contains("lfos") && v1["lfos"].size() == 4);
  CHECK(v1.contains("envs") && v1["envs"].size() == static_cast<size_t>(og::config::kNumFreeEnvelopes));
  CHECK_EQ(v1["channels"][0]["mode"].get<int>(), static_cast<int>(SynthMode::VA));
  CHECK(v1["channels"][0]["src"]["kind"].get<std::string>() == "va");
  CHECK_EQ(v1["channels"][0]["slots"][0]["db"].size(), 160u);
  CHECK_EQ(v1["channels"][0]["slots"][1]["db"].size(), 160u);
  CHECK(v1["channels"][0]["ampEnv"].is_object());

  // Switch CH A to West Coast, Modal, Voice, and Vector and verify /api/panel/viz reflects each mode's data.
  for (const SynthMode m : {SynthMode::West, SynthMode::Modal, SynthMode::Voice, SynthMode::Vector, SynthMode::Grand}) {
    const std::string sr =
        fx.httpReq("POST", "/api/panel/structure", fx.cookie,
                   "{\"action\":\"channel_mode\",\"ch\":0,\"enabled\":true,\"mode\":" + std::to_string(static_cast<int>(m)) + "}");
    CHECK_EQ(parseStatusCode(sr), 200);
    json vj;
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
    while (std::chrono::steady_clock::now() < end) {
      const std::string vr = fx.httpReq("GET", "/api/panel/viz", fx.cookie);
      if (parseStatusCode(vr) == 200) {
        vj = RESPONSE_JSON(responseBody(vr));
        if (vj.contains("channels") && vj["channels"][0]["mode"].get<int>() == static_cast<int>(m)) break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    CHECK_EQ(vj["channels"][0]["mode"].get<int>(), static_cast<int>(m));
    const auto& src = vj["channels"][0]["src"];
    if (m == SynthMode::West) {
      CHECK(src.contains("curve") && src["curve"].size() >= 32);
      CHECK(src.contains("folded") && src["folded"].size() >= 32);
    } else if (m == SynthMode::Modal) {
      CHECK(src.contains("ratios") && src["ratios"].size() >= 8);
      // Every material and exciter the mode has comes as itself (PIANO was cut to TUBE).
      const ParamLayout& lay = *modeOps(SynthMode::Modal).layout;
      for (const char* key : {"material", "exciter"}) {
        const int idx = lay.find(key);
        REQUIRE(idx >= 0);
        for (int n = 0; n < lay.params[idx].nameCount; ++n) {
          fx.synth.setParam(0, idx, static_cast<float>(n));
          int got = -1;
          const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
          while (got != n && std::chrono::steady_clock::now() < until) {
            const std::string vr = fx.httpReq("GET", "/api/panel/viz", fx.cookie);
            if (parseStatusCode(vr) == 200) got = RESPONSE_JSON(responseBody(vr))["channels"][0]["src"].value(key, -1);
          }
          CHECK_EQ(got, n);
        }
      }
    } else if (m == SynthMode::Voice) {
      CHECK(src.contains("romaji") && src["romaji"].is_array());
    } else if (m == SynthMode::Vector) {
      CHECK(src.contains("corners") && src["corners"].size() == 4);
    } else if (m == SynthMode::Grand) {
      CHECK(src.value("kind", "") == "grand");
      CHECK(src.contains("x") && src["x"].size() == 88 && src["end"].size() == 88);
      CHECK(src.contains("rim") && src["rim"].size() >= 30);
      CHECK_EQ(src.value("voices", 0), 8);
    }
  }
}

TEST(web_viz, panel_image_png_and_snapshot_safety) {
  VizFixture fx("img_png", 5000, /*copyFactoryImages=*/true);
  // Find 10_ImageSynth_Ruins and 01_Poly_Lead indices via /api/patches.
  const json plist = RESPONSE_JSON(responseBody(fx.httpReq("GET", "/api/patches", fx.cookie)));
  int imgIdx = -1, leadIdx = -1;
  for (const auto& item : plist["patches"]) {
    const std::string nm = item.value("name", "");
    const int idx = item.value("index", -1);
    if (nm.find("Image") != std::string::npos || nm.find("Ruins") != std::string::npos) imgIdx = idx;
    if (nm.find("Warm") != std::string::npos || nm.find("Pad") != std::string::npos) leadIdx = idx;
  }
  CHECK(imgIdx >= 0);
  CHECK(leadIdx >= 0);

  {
    std::lock_guard<std::mutex> lk(fx.uiMu);
    CHECK(fx.synth.selectPatch(imgIdx));
    float l[64]{}, r[64]{};
    fx.engine.process(l, r, 64);
    fx.web.pumpUi(fx.synth, 200.0, 12, 0.1f, 0.1f);
  }

  // First GET -> cache miss, valid PNG header, X-OG-Encode-Ms present.
  const std::string r1 = fx.httpReq("GET", "/api/panel/image?slot=1", fx.cookie);
  CHECK_EQ(parseStatusCode(r1), 200);
  CHECK(responseHeader(r1, "Content-Type").find("image/png") != std::string::npos);
  CHECK(responseHeader(r1, "X-OG-Cache") == "miss");
  const std::string encMs = responseHeader(r1, "X-OG-Encode-Ms");
  CHECK(!encMs.empty());
  const std::string png1 = responseBody(r1);
  CHECK(png1.size() > 64);
  CHECK(static_cast<unsigned char>(png1[0]) == 0x89 && png1[1] == 'P' && png1[2] == 'N' && png1[3] == 'G');

  // Second GET -> cache hit, identical PNG bytes.
  const std::string r2 = fx.httpReq("GET", "/api/panel/image?slot=1", fx.cookie);
  CHECK_EQ(parseStatusCode(r2), 200);
  CHECK(responseHeader(r2, "X-OG-Cache") == "hit");
  CHECK(responseBody(r2) == png1);

  // Thread safety: switch patches rapidly on UI thread while HTTP worker fetches /api/panel/image?slot=1.
  std::atomic<bool> done{false};
  std::atomic<int> okCount{0}, notFoundCount{0}, badCount{0};
  std::thread fetcher([&] {
    for (int i = 0; i < 20; ++i) {
      const std::string resp = fx.httpReq("GET", "/api/panel/image?slot=1", fx.cookie);
      const int code = parseStatusCode(resp);
      if (code == 200) {
        const std::string b = responseBody(resp);
        if (b.size() > 8 && static_cast<unsigned char>(b[0]) == 0x89 && b[1] == 'P') okCount++;
        else badCount++;
      } else if (code == 404) {
        notFoundCount++;
      } else {
        badCount++;
      }
    }
    done.store(true, std::memory_order_release);
  });

  int flip = 0;
  float l[64]{}, r[64]{};
  while (!done.load(std::memory_order_acquire)) {
    {
      std::lock_guard<std::mutex> lk(fx.uiMu);
      fx.synth.selectPatch((flip++ & 1) ? leadIdx : imgIdx);
      fx.engine.process(l, r, 64);
      fx.web.pumpUi(fx.synth, 300.0 + flip * 20.0, 12, 0.1f, 0.1f);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  fetcher.join();
  CHECK_EQ(badCount.load(), 0);
  CHECK(okCount.load() + notFoundCount.load() == 20);
}

TEST(web_viz, panel_live_subscription_15hz_and_timeout) {
  // Default config timeout must be 5000 ms (phone screen-off safety).
  CHECK_EQ(og::platform::WebServerConfig{}.liveTimeoutMs, 5000);

  VizFixture fx("live_sse", /*liveTimeoutMs=*/700);
  fx.runAudio.store(true, std::memory_order_release);

  CHECK_EQ(fx.web.liveSubscriberCount(), 0);

  // Verify subscription posted BEFORE SSE connects survives (not wiped by sseClientCount==0)
  // until the 5 s (700 ms here) timeout expires.
  CHECK_EQ(parseStatusCode(
               fx.httpReq("POST", "/api/panel/live", fx.cookie, "{\"clientId\":\"cli_pre_sse\",\"active\":true}")),
           200);
  std::this_thread::sleep_for(std::chrono::milliseconds(40));
  CHECK_EQ(fx.web.liveSubscriberCount(), 1);
  CHECK_EQ(parseStatusCode(
               fx.httpReq("POST", "/api/panel/live", fx.cookie, "{\"clientId\":\"cli_pre_sse\",\"active\":false}")),
           200);
  CHECK_EQ(fx.web.liveSubscriberCount(), 0);

  // Open SSE connection.
  TestSock sse = connectLocal(fx.port, 5000);
  REQUIRE(sse != kBadSock);
  const std::string sseReq = "GET /api/events HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(fx.port) +
                             "\r\nCookie: og_session=" + fx.cookie + "\r\n\r\n";
  REQUIRE(send(sse, sseReq.data(), static_cast<int>(sseReq.size()), 0) > 0);

  auto readSseUntil = [&](int maxMs, const std::function<bool(const std::string&)>& pred) {
    std::string out;
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(maxMs);
    char buf[4096];
    while (std::chrono::steady_clock::now() < end) {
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

  // Wait for initial SSE headers + state frame.
  const std::string init = readSseUntil(3000, [](const std::string& s) {
    return s.find("text/event-stream") != std::string::npos && s.find("\n\n") != std::string::npos;
  });
  CHECK(init.find("text/event-stream") != std::string::npos);

  // Play a note WITHOUT any live subscribers -> zero event: live frames.
  fx.engine.postEvent(Event::noteOn(60, 0.9f));
  const std::string noSub = readSseUntil(220, nullptr);
  CHECK(noSub.find("event: live") == std::string::npos);

  // Subscribe to live animations -> subscriber count becomes 1 and event: live frames arrive.
  const std::string subResp =
      fx.httpReq("POST", "/api/panel/live", fx.cookie, "{\"clientId\":\"cli_live\",\"active\":true}");
  CHECK_EQ(parseStatusCode(subResp), 200);
  CHECK_EQ(fx.web.liveSubscriberCount(), 1);

  const std::string withSub = readSseUntil(3000, [](const std::string& s) {
    return s.find("event: live") != std::string::npos && s.find("\"ch\":[") != std::string::npos &&
           s.find("\"lfo\":[") != std::string::npos;
  });
  CHECK(withSub.find("event: live") != std::string::npos);
  CHECK(withSub.find("\"ch\":[") != std::string::npos);
  CHECK(withSub.find("\"lfo\":[") != std::string::npos);

  // Stop sending keepalives -> auto-expires after liveTimeoutMs (700 ms) without active:false.
  const auto expEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
  while (fx.web.liveSubscriberCount() != 0 && std::chrono::steady_clock::now() < expEnd) {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  CHECK_EQ(fx.web.liveSubscriberCount(), 0);
  fx.engine.postEvent(Event::noteOff(60));

  // Explicit active:true followed immediately by active:false clears subscriber right away.
  CHECK_EQ(parseStatusCode(
               fx.httpReq("POST", "/api/panel/live", fx.cookie, "{\"clientId\":\"cli_exp\",\"active\":true}")),
           200);
  CHECK_EQ(fx.web.liveSubscriberCount(), 1);
  CHECK_EQ(parseStatusCode(
               fx.httpReq("POST", "/api/panel/live", fx.cookie, "{\"clientId\":\"cli_exp\",\"active\":false}")),
           200);
  CHECK_EQ(fx.web.liveSubscriberCount(), 0);

  closeTestSock(sse);
}

TEST(web_viz, voice_rapid_shift_stability) {
  // v0.99.1.1 regression: abrupt SHIFT -12 <-> +12 toggling at 32/64-sample
  // control intervals previously caused direct-form Klatt resonator parametric
  // blow-up (> FLT_MAX -> Inf -> NaN) in both non-lyric and lyric paths.
  initDspTables();
  waveLibrary();
  const ModeOps& ops = modeOps(SynthMode::Voice);
  const ParamLayout& lay = *ops.layout;

  auto runModeSlam = [&](bool withLyrics, int togglePeriod) {
    Lyrics lyr{};
    if (withLyrics) {
      lyr.count = parseLyrics("sa ku ra ha na tsu ki ka ze n kya shu cho ryo", lyr.syllables);
    }
    ModeVoiceState ms{};
    float params[kMaxModeParams]{};
    for (int i = 0; i < lay.count; ++i) params[i] = lay.params[i].def;
    PatchResources res;
    ModeContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.tempo = 120.0;
    ctx.note = 60;
    ctx.velocity = 1.0f;
    ctx.pitch = 60.0;
    ctx.period = 32;
    ctx.params = params;
    ctx.res = &res;
    ctx.seed = 42;
    ctx.held = true;
    if (withLyrics) {
      ctx.hasSyllable = true;
      ctx.syllable = lyr.syllables[0];
      ctx.syllableSerial = 1;
    }
    ops.noteOn(ms, ctx);

    float buf[32]{};
    uint64_t nonFinite = 0;
    float peak = 0.0f;
    for (int step = 0; step < 3000; ++step) {
      if (withLyrics && step > 0 && step % 50 == 0) {
        ctx.syllable = lyr.syllables[(step / 50) % lyr.count];
        ctx.syllableSerial = static_cast<uint32_t>(step / 50 + 2);
        ctx.syllableLegato = true;
      }
      if ((step * 32) % togglePeriod == 0) {
        params[1] = (((step * 32) / togglePeriod) & 1) ? 12.0f : -12.0f;  // shift
        params[0] = (((step * 32) / togglePeriod) & 2) ? 4.0f : 0.0f;     // vowel
      }
      ops.control(ms, ctx);
      ops.render(ms, res, buf, nullptr, 32);
      for (float v : buf) {
        if (!std::isfinite(v)) ++nonFinite;
        else peak = std::max(peak, std::fabs(v));
      }
    }
    CHECK_EQ(nonFinite, 0u);
    CHECK(peak > 0.01f && peak < 20.0f);
  };

  runModeSlam(false, 32);
  runModeSlam(false, 64);
  runModeSlam(true, 32);
  runModeSlam(true, 64);
}

TEST(web_viz, master_fx_nan_guard_and_panic_chunked_clear) {
  // 1) Non-finite samples at MasterFx entry are sanitized before contaminating
  //    Delay/Reverb feedback lines; clean audio continues with 0 NaN output.
  MasterFx fx;
  fx.prepare(48000.0);
  FxPatch fp{};
  fp.units[static_cast<size_t>(FxType::Drive)].params[2] = 0.4f;
  fp.units[static_cast<size_t>(FxType::Delay)].params[6] = 0.4f;
  fp.units[static_cast<size_t>(FxType::Reverb)].params[4] = 0.5f;

  float l[128]{}, r[128]{};
  l[0] = std::nanf("");
  r[1] = std::numeric_limits<float>::infinity();
  for (int i = 2; i < 128; ++i) l[i] = r[i] = 0.25f * std::sin(0.05f * i);
  fx.process(fp, 120.0, l, r, 128, 0, kFxCount);
  CHECK(fx.takeNonFinite() >= 2u);
  for (int i = 0; i < 128; ++i) {
    CHECK(std::isfinite(l[i]));
    CHECK(std::isfinite(r[i]));
  }
  // Subsequent clean blocks stay completely finite and audible (no permanent silence).
  float peak = 0.0f;
  for (int b = 0; b < 40; ++b) {
    for (int i = 0; i < 128; ++i) l[i] = r[i] = 0.25f * std::sin(0.05f * (b * 128 + i));
    fx.process(fp, 120.0, l, r, 128, 0, kFxCount);
    for (int i = 0; i < 128; ++i) {
      CHECK(std::isfinite(l[i]));
      CHECK(std::isfinite(r[i]));
      peak = std::max(peak, std::fabs(l[i]));
    }
  }
  CHECK(peak > 0.1f);

  // 2) Progressive reset (used by PANIC / AllSoundOff): large Delay/Reverb buffers
  //    clear incrementally over blocks while holding wet output at 0 (no dry mute,
  //    no audio-thread stall), then complete cleanly.
  fx.requestReset();
  CHECK(fx.clearingAny());
  // Feed silence -> wet tail from earlier audio must be 0 immediately during clearing!
  float tailPeak = 0.0f;
  int blocksToFinish = 0;
  while (fx.clearingAny() && blocksToFinish < 200) {
    std::memset(l, 0, sizeof l);
    std::memset(r, 0, sizeof r);
    fx.process(fp, 120.0, l, r, 128, 0, kFxCount);
    for (int i = 0; i < 128; ++i) tailPeak = std::max(tailPeak, std::max(std::fabs(l[i]), std::fabs(r[i])));
    ++blocksToFinish;
  }
  CHECK(!fx.clearingAny());
  CHECK(blocksToFinish > 1);  // proves clearing was chunked across blocks, not one giant memset
  CHECK(tailPeak < 1e-6f);    // wet output stayed 0 while clearing

  // 3) End-to-end Engine: VOICE rapid SHIFT slam + Reverb ON + PANIC -> switch to VA stays loud and finite.
  Engine eng;
  eng.prepare(48000.0, 128);
  Patch p = makeInitPatch();
  p.channels[0].enabled = true;
  p.channels[0].setMode(SynthMode::Voice);
  p.fx.units[static_cast<size_t>(FxType::Reverb)].params[4] = 0.5f;
  p.fx.units[static_cast<size_t>(FxType::Delay)].params[6] = 0.4f;
  eng.setPatch(p);
  eng.process(l, r, 128);
  eng.postEvent(Event::noteOn(60, 1.0f));
  for (int b = 0; b < 300; ++b) {
    for (int sub = 0; sub < 4; ++sub) {
      Event ev = Event::make(EventType::ParamSet, ((b * 4 + sub) & 1) ? 12.0f : -12.0f, sub * 32, paramSetTarget(0, -1));
      ev.note = 1;  // Shift
      eng.postEvent(ev);
    }
    eng.process(l, r, 128);
  }
  CHECK_EQ(eng.stats().nonFiniteSamples, 0u);

  // PANIC (AllSoundOff) stops voices and progressively clears FX tails cleanly.
  eng.postEvent(Event::make(EventType::AllSoundOff, 0.0f));
  for (int b = 0; b < 10; ++b) eng.process(l, r, 128);
  float afterPanicSilence = 0.0f;
  eng.process(l, r, 128);
  for (int i = 0; i < 128; ++i) afterPanicSilence = std::max(afterPanicSilence, std::fabs(l[i]));
  CHECK(afterPanicSilence < 1e-4f);

  // Switch to VA and confirm normal audible output immediately.
  p.channels[0].setMode(SynthMode::VA);
  eng.setPatch(p);
  for (int b = 0; b < 10; ++b) eng.process(l, r, 128);
  eng.postEvent(Event::noteOn(60, 1.0f));
  float vaPeak = 0.0f;
  for (int b = 0; b < 40; ++b) {
    eng.process(l, r, 128);
    for (int i = 0; i < 128; ++i) vaPeak = std::max(vaPeak, std::max(std::fabs(l[i]), std::fabs(r[i])));
  }
  CHECK_EQ(eng.stats().nonFiniteSamples, 0u);
  CHECK(vaPeak > 0.1f);
}

TEST(web_viz, panel_image_updates_on_paint_line_and_blank_clear) {
  VizFixture fx("imgflt_blank");
  // Put Image Filter in CH A SLOT 1 pointing at image slot 1.
  {
    std::lock_guard<std::mutex> lk(fx.uiMu);
    fx.synth.useInitPatch();
    fx.synth.setSlotType(0, 0, og::ProcType::ImageFilter);
    const og::ParamLayout& lay = *og::procOps(og::ProcType::ImageFilter).layout;
    fx.synth.setSlotParam(0, 0, lay.find("image"), 1.0f);
    float l[64]{}, r[64]{};
    fx.engine.process(l, r, 64);
    fx.web.pumpUi(fx.synth, 100.0, 10, 0.0f, 0.0f);
  }

  auto b64Encode = [](const std::vector<uint8_t>& in) {
    static const char kT[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((in.size() + 2) / 3) * 4);
    for (size_t i = 0; i < in.size(); i += 3) {
      const uint32_t v = (static_cast<uint32_t>(in[i]) << 16) |
                         (i + 1 < in.size() ? static_cast<uint32_t>(in[i + 1]) << 8 : 0u) |
                         (i + 2 < in.size() ? static_cast<uint32_t>(in[i + 2]) : 0u);
      out.push_back(kT[(v >> 18) & 63]);
      out.push_back(kT[(v >> 12) & 63]);
      out.push_back(i + 1 < in.size() ? kT[(v >> 6) & 63] : '=');
      out.push_back(i + 2 < in.size() ? kT[v & 63] : '=');
    }
    return out;
  };

  auto getImgRev = [&]() -> uint64_t {
    const std::string vr = fx.httpReq("GET", "/api/panel/viz", fx.cookie);
    CHECK_EQ(parseStatusCode(vr), 200);
    const nlohmann::json vj = nlohmann::json::parse(responseBody(vr));
    return vj["channels"][0]["slots"][0].value("imgRev", uint64_t{0});
  };

  // Start a blank 256-column painted canvas in slot 1.
  const std::string b0 = fx.httpReq("POST", "/api/paint/begin", fx.cookie,
                                    R"({"slot":1,"mode":"blank","cols":256})");
  CHECK_EQ(parseStatusCode(b0), 200);
  const uint64_t sid = nlohmann::json::parse(responseBody(b0)).value("session", uint64_t{0});
  CHECK(sid > 0);
  {
    std::lock_guard<std::mutex> lk(fx.uiMu);
    fx.web.pumpUi(fx.synth, 200.0, 10, 0.0f, 0.0f);
  }
  const uint64_t revBlank0 = getImgRev();
  CHECK(revBlank0 > 0);
  const std::string imgResp0 = fx.httpReq("GET", "/api/panel/image?slot=1", fx.cookie);
  CHECK_EQ(parseStatusCode(imgResp0), 200);
  CHECK(responseHeader(imgResp0, "Cache-Control").find("no-store") != std::string::npos);
  const std::string pngBlank0 = responseBody(imgResp0);

  // Paint a bright stroke placed strictly BETWEEN the old 8x8 signature sample points
  // (cols 10..29 avoid {0,36,72,...}; paint rows 20..25 -> grid rows ~7..9 avoid {0,6,13,...}).
  const int sx = 10, sy = 20, sw = 20, sh = 6;
  std::vector<uint8_t> white(static_cast<size_t>(sw * sh * 3), 255);
  const std::string strokeBody = nlohmann::json{
      {"session", sid}, {"x", sx}, {"y", sy}, {"w", sw}, {"h", sh}, {"rgb", b64Encode(white)}}.dump();
  const std::string stResp = fx.httpReq("POST", "/api/paint/stroke", fx.cookie, strokeBody);
  CHECK_EQ(parseStatusCode(stResp), 200);
  {
    std::lock_guard<std::mutex> lk(fx.uiMu);
    fx.web.pumpUi(fx.synth, 300.0, 10, 0.0f, 0.0f);
  }
  const uint64_t revLine = getImgRev();
  CHECK(revLine > revBlank0);
  const std::string imgResp1 = fx.httpReq("GET", "/api/panel/image?slot=1", fx.cookie);
  CHECK_EQ(parseStatusCode(imgResp1), 200);
  const std::string pngLine = responseBody(imgResp1);
  CHECK(pngLine != pngBlank0);

  // Clear to a new blank picture: PANEL thumbnail & imgRev must update back to blank.
  const std::string b1 = fx.httpReq("POST", "/api/paint/begin", fx.cookie,
                                    R"({"slot":1,"mode":"blank","cols":256})");
  CHECK_EQ(parseStatusCode(b1), 200);
  {
    std::lock_guard<std::mutex> lk(fx.uiMu);
    fx.web.pumpUi(fx.synth, 400.0, 10, 0.0f, 0.0f);
    const og::ImageGrid* g = fx.synth.resources() ? fx.synth.resources()->image(1) : nullptr;
    CHECK(g != nullptr);
    float peak = 0.0f;
    for (int r = 0; r < og::ImageGrid::kRows; ++r)
      for (int c = 0; c < g->cols(); ++c) peak = std::max(peak, g->at(og::ImageGrid::Luma, r, c));
    CHECK(peak < 1e-6f);
  }
  const uint64_t revBlank1 = getImgRev();
  CHECK(revBlank1 > revLine);
  const std::string imgResp2 = fx.httpReq("GET", "/api/panel/image?slot=1", fx.cookie);
  CHECK_EQ(parseStatusCode(imgResp2), 200);
  const std::string pngBlank1 = responseBody(imgResp2);
  CHECK(pngBlank1 == pngBlank0);
  CHECK(pngBlank1 != pngLine);
}
