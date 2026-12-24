// v0.99.9.3 Web server security fixes (steps 1-7 in devdocs/review/security_fix_plan.md):
// 1. JSON type mismatches & invalid UTF-8 never cause uncaught exceptions / std::terminate
// 2. Deeply nested JSON rejected before json::parse (no stack overflow)
// 3. PAINT stroke rectangle check avoids signed int overflow (x + w, y + h)
// 4. Thread-safe base64 decode table init under concurrent PAINT strokes
// 5. double -> float Inf/NaN rejected in WAVES harmonics/phases & PANEL batch edits
// 6. AttemptLimiter uses steady_clock in WebServer and clamps retryAfterSec on clock rollback
// 7. Pre-decode image dimension checks block PNG bombs in loadImageFile, readPatchCard, and Web upload
#include "test.h"
#include "response_json.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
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
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#include "core/engine.h"
#include "disk_writer.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "image_write.h"
#include "material.h"
#include "material_path.h"
#include "patch_card.h"
#include "patch_json.h"
#include "patch_meta.h"
#include "picker.h"
#include "resource_loader.h"
#include "sample_edit.h"
#include "smp.h"
#include "synth.h"
#include "wav.h"
#include "web_json.h"
#include "web_security.h"
#include "web_server.h"
#include "widgets.h"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

using namespace og;

#ifdef _WIN32
using TestSock = SOCKET;
static constexpr TestSock kBadSock = INVALID_SOCKET;
void closeTestSock(TestSock s) {
  if (s != kBadSock) closesocket(s);
}
#else
using TestSock = int;
static constexpr TestSock kBadSock = -1;
void closeTestSock(TestSock s) {
  if (s >= 0) ::close(s);
}
#endif

struct Resp {
  int status = 0;
  std::string body;
  std::string cookie;
};

Resp httpCall(int port, const std::string& method, const std::string& path, const std::string& body = "",
              const std::string& cookie = "", const std::string& contentType = "application/json",
              int timeoutMs = 5000) {
  Resp r;
  TestSock s = socket(AF_INET, SOCK_STREAM, 0);
  if (s == kBadSock) return r;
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
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
    closeTestSock(s);
    return r;
  }
  std::string req = method + " " + path + " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) +
                    "\r\nConnection: close\r\n";
  if (!cookie.empty()) req += "Cookie: " + cookie + "\r\n";
  if (method == "POST" || method == "DELETE") {
    req += "X-OG-Web: 1\r\n";
    if (method == "POST") {
      req += "Content-Type: " + contentType + "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n";
    }
  }
  req += "\r\n" + body;
  size_t off = 0;
  while (off < req.size()) {
    const int n = static_cast<int>(send(s, req.data() + off, static_cast<int>(req.size() - off), 0));
    if (n <= 0) break;
    off += static_cast<size_t>(n);
  }
  std::string raw;
  char buf[8192];
  for (;;) {
    const int n = static_cast<int>(recv(s, buf, sizeof buf, 0));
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

uint32_t pngCrc32(const uint8_t* data, size_t n, uint32_t crc = 0) {
  crc = ~crc;
  for (size_t i = 0; i < n; ++i) {
    crc ^= data[i];
    for (int k = 0; k < 8; ++k) crc = (crc & 1u) ? (0xEDB88320u ^ (crc >> 1)) : (crc >> 1);
  }
  return ~crc;
}

void appendBe32(std::vector<uint8_t>& out, uint32_t v) {
  out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
  out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
  out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
  out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

void appendChunk(std::vector<uint8_t>& out, const char type[4], const std::vector<uint8_t>& data) {
  appendBe32(out, static_cast<uint32_t>(data.size()));
  const uint8_t* t = reinterpret_cast<const uint8_t*>(type);
  out.insert(out.end(), t, t + 4);
  out.insert(out.end(), data.begin(), data.end());
  const uint32_t crc = pngCrc32(data.data(), data.size(), pngCrc32(t, 4));
  appendBe32(out, crc);
}

// Builds a tiny (~70-byte) PNG whose IHDR declares huge dimensions (w x h).
std::vector<uint8_t> makePngBombBytes(uint32_t w, uint32_t h) {
  static constexpr uint8_t kSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  std::vector<uint8_t> out(kSig, kSig + 8);
  std::vector<uint8_t> ihdr;
  appendBe32(ihdr, w);
  appendBe32(ihdr, h);
  ihdr.push_back(8);  // bit depth
  ihdr.push_back(2);  // RGB
  ihdr.push_back(0);  // compression
  ihdr.push_back(0);  // filter
  ihdr.push_back(0);  // interlace
  appendChunk(out, "IHDR", ihdr);
  appendChunk(out, "IDAT", {0x78, 0x01, 0x01, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x01});
  appendChunk(out, "IEND", {});
  return out;
}

std::string b64OfZeros(size_t nBytes) {
  static constexpr char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve((nBytes + 2) / 3 * 4);
  for (size_t i = 0; i < nBytes; i += 3) {
    out += kB64[0];
    out += kB64[0];
    out += (i + 1 < nBytes) ? kB64[0] : '=';
    out += (i + 2 < nBytes) ? kB64[0] : '=';
  }
  return out;
}

struct SecHarness {
  std::string root;
  Engine engine;
  ui::Synth synth;
  platform::WebServer server;
  std::atomic<bool> runUi{true};
  std::thread uiThread;
  int port = 0;
  std::string cookie;

  explicit SecHarness(const char* name, bool doLogin = true, uint64_t reserveFreeOverride = 0) : synth(engine) {
    const fs::path r = fs::path(OG_TEST_TMP_DIR) / ("v09993_" + std::string(name));
    std::error_code ec;
    fs::remove_all(r, ec);
    root = r.string();
    for (const char* d : {"Patches", "Samples", "Tapes", "Tables", "Images", "Cards"}) fs::create_directories(r / d);
    forgetMaterialIndex();

    Patch p = makeInitPatch();
    p.setName("SecInit");
    p.channels[0].enabled = true;
    REQUIRE(savePatchFileWithMeta((r / "Patches/01_init.json").string(), p, PatchMeta{}));

    engine.prepare(48000.0, 256);
    synth.setBackgroundEdits(false);
    synth.setSettingsDir(root);
    synth.scanData(root);
    synth.selectPatch(0);
    for (int i = 0; i < 400 && synth.loading(); ++i) {
      float l[256]{}, rr[256]{};
      engine.process(l, rr, 256);
      synth.pollLoad();
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    platform::WebServerConfig cfg;
    cfg.paths.dataDir = root;
    cfg.paths.factoryDir = (r / "factory").string();
    cfg.paths.webDir = (fs::path(OG_SOURCE_DIR) / "assets" / "web").string();
    cfg.langDir = (fs::path(OG_SOURCE_DIR) / "lang").string();
    cfg.port = 0;
    cfg.bindAddr = "127.0.0.1";
    cfg.fixedPinForTest = "123456";
    if (reserveFreeOverride > 0) cfg.reserveFreeBytes = reserveFreeOverride;
    std::string err;
    REQUIRE(server.start(cfg, &err));
    port = server.boundPort();
    REQUIRE(port > 0);
    server.pumpUi(synth, 100.0, 5, 0.0f, 0.0f);
    uiThread = std::thread([this]() {
      const auto t0 = std::chrono::steady_clock::now();
      float l[256]{}, rr[256]{};
      while (runUi.load()) {
        engine.process(l, rr, 256);
        synth.pollLoad();
        const double ms =
            110.0 + std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        server.pumpUi(synth, ms, 5, 0.0f, 0.0f);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    if (doLogin) {
      const Resp login = httpCall(port, "POST", "/api/auth/login", "{\"pin\":\"123456\"}");
      REQUIRE(login.status == 200);
      cookie = login.cookie;
    }
  }

  ~SecHarness() {
    runUi.store(false);
    if (uiThread.joinable()) uiThread.join();
    server.stop();
    std::error_code ec;
    og::waitForDiskWrites();  // v0.99.30: the disk thread may still write web_sessions.json there
    fs::remove_all(root, ec);
  }

  Resp get(const std::string& path) const { return httpCall(port, "GET", path, "", cookie); }
  Resp postRaw(const std::string& path, const std::string& rawBody) const {
    return httpCall(port, "POST", path, rawBody, cookie);
  }
  Resp upload(const std::string& path, const std::vector<uint8_t>& bytes) const {
    std::string body(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return httpCall(port, "POST", path, body, cookie, "application/octet-stream");
  }
};

}  // namespace

// Step 2 (High #2): Unit test for parseRequestJson depth limit and string-literal brackets.
TEST(web_sec, parse_request_json_depth_unit) {
  json out;
  std::string err;

  const std::string deepArr = std::string(10000, '[') + std::string(10000, ']');
  CHECK(!platform::parseRequestJson(deepArr, out, 32, &err));
  CHECK(err.find("nesting") != std::string::npos);

  std::string deepObj;
  deepObj.reserve(10000 * 6);
  for (int i = 0; i < 10000; ++i) deepObj += "{\"a\":";
  deepObj += "1";
  deepObj.append(10000, '}');
  err.clear();
  CHECK(!platform::parseRequestJson(deepObj, out, 32, &err));
  CHECK(err.find("nesting") != std::string::npos);

  // 100 '[' inside a string literal must NOT trip the nesting limit.
  const std::string strWithBrackets = "{\"s\":\"" + std::string(100, '[') + "\\\"[{{[\"}";
  err.clear();
  CHECK(platform::parseRequestJson(strWithBrackets, out, 32, &err));
  CHECK(out.is_object());
  CHECK_EQ(platform::jsonStr(out, "s").size(), size_t{105});
}

// Step 6 (Med #5): AttemptLimiter clamps retryAfterSec when clock jumps backward.
TEST(web_sec, attempt_limiter_clock_rollback_clamped) {
  AttemptLimiter lim(5, 300, 16);
  for (int i = 0; i < 5; ++i) {
    const auto r = lim.reserve("192.168.1.10", 1000);
    CHECK(r.allowed);
  }
  // Clock jumps backward by 900 seconds: retryAfterSec must stay within [1, 300].
  const auto rolled = lim.reserve("192.168.1.10", 100);
  CHECK(!rolled.allowed);
  CHECK(rolled.retryAfterSec >= 1);
  CHECK(rolled.retryAfterSec <= 300);

  // Normal expiration after window still unlocks.
  const auto unlocked = lim.reserve("192.168.1.10", 1301);
  CHECK(unlocked.allowed);
}

// Step 5 (Med #10): double -> float overflow (1e40 -> +Inf) must not enter synth or JSON.
TEST(web_sec, float_overflow_inf_nan_rejected) {
  SecHarness h("float_inf");

  const Resp w = h.postRaw(
      "/api/waves/slot",
      "{\"action\":\"set_samples\",\"slot\":0,\"harmonics\":[1.0],\"phases\":[1e40],\"commit\":true}");
  REQUIRE(w.status == 200);
  const json wj = RESPONSE_JSON(w.body);
  REQUIRE(wj.contains("samples") && wj["samples"].is_array() && !wj["samples"].empty());
  for (const auto& s : wj["samples"]) {
    CHECK(s.is_number());
    if (s.is_number()) CHECK(std::isfinite(s.get<double>()));
  }

  const Resp pb = h.postRaw("/api/panel/batch", "{\"edits\":[{\"t\":\"m\",\"ch\":0,\"i\":0,\"v\":1e40}]}");
  REQUIRE(pb.status == 200);
  const json pbj = RESPONSE_JSON(pb.body);
  CHECK_EQ(pbj.value("accepted", -1), 0);
}

// Step 7 (Med #7): PNG bomb (huge IHDR) refused before decoding in loader, card reader, and Web upload.
TEST(web_sec, png_bomb_rejected_before_decode) {
  SecHarness h("png_bomb");
  const std::vector<uint8_t> bomb = makePngBombBytes(20000, 20000);
  const fs::path bombFile = fs::path(h.root) / "bomb_direct.png";
  {
    std::ofstream f(bombFile, std::ios::binary);
    REQUIRE(static_cast<bool>(f));
    f.write(reinterpret_cast<const char*>(bomb.data()), static_cast<std::streamsize>(bomb.size()));
  }

  // Direct APIs
  const CardReadResult cr = readPatchCardBytes(bomb);
  CHECK(!cr.ok);
  const CardReadResult crFile = readPatchCard(bombFile.string());
  CHECK(!crFile.ok);

  ImageData img;
  std::string err;
  CHECK(!loadImageFile(bombFile.string(), img, err));

  // Web upload to Cards/ and Images/ must reject with 400 and leave no file behind.
  const Resp upCard = h.upload("/api/files/upload?folder=Cards&name=bomb.png", bomb);
  CHECK_EQ(upCard.status, 400);
  CHECK(!fs::exists(fs::path(h.root) / "Cards/bomb.png"));

  const Resp upImg = h.upload("/api/files/upload?folder=Images&name=bomb.png", bomb);
  CHECK_EQ(upImg.status, 400);
  CHECK(!fs::exists(fs::path(h.root) / "Images/bomb.png"));

  // Normal small PNG still loads and uploads cleanly.
  std::vector<uint8_t> rgb(4 * 4 * 3, 128);
  std::vector<uint8_t> smallPng;
  REQUIRE(encodePngRgb(4, 4, rgb, smallPng));
  const Resp upOk = h.upload("/api/files/upload?folder=Images&name=ok.png", smallPng);
  CHECK_EQ(upOk.status, 200);
  ImageData okImg;
  std::string okErr;
  CHECK(loadImageFile((fs::path(h.root) / "Images/ok.png").string(), okImg, okErr));
  CHECK_EQ(okImg.width, 4);
  CHECK_EQ(okImg.height, 4);
}

// Step 1 (High #1a): Pre-auth login with wrong JSON field types survives and allows valid login.
TEST(web_sec, login_wrong_types_survive_and_valid_login_works) {
  SecHarness h("login_types", /*doLogin=*/false);
  const char* payloads[] = {"{\"pin\": 123456}", "{\"pin\": null}", "{\"pin\": []}", "{\"pin\": {}}"};
  for (const char* p : payloads) {
    const Resp r = httpCall(h.port, "POST", "/api/auth/login", p);
    CHECK(r.status == 400 || r.status == 401);
  }
  const Resp ok = httpCall(h.port, "POST", "/api/auth/login", "{\"pin\":\"123456\"}");
  CHECK_EQ(ok.status, 200);
  CHECK(!ok.cookie.empty());
}

// Step 1 (High #1b): Authed APIs with wrong JSON field types survive and keep serving /api/state.
TEST(web_sec, authed_endpoints_wrong_types_survive) {
  SecHarness h("authed_types");

  const Resp rLoad = h.postRaw("/api/patches/load", "{\"index\":\"abc\",\"force\":\"yes\"}");
  CHECK(rLoad.status == 400 || rLoad.status == 404);

  const Resp rBatch = h.postRaw(
      "/api/panel/batch", "{\"clientId\":123,\"seq\":\"x\",\"edits\":[{\"t\":99,\"ch\":\"a\",\"v\":0.5}]}");
  CHECK(rBatch.status == 200 || rBatch.status == 400);

  const Resp rDev = h.postRaw("/api/paint/develop", "{\"slot\":1,\"edits\":[[\"x\",null,{}]]}");
  CHECK(rDev.status == 200 || rDev.status == 400);

  const Resp rWaves = h.postRaw("/api/waves/slot", "{\"action\":42,\"slot\":\"zero\"}");
  CHECK_EQ(rWaves.status, 400);

  const Resp rEnv = h.postRaw("/api/env/edit", "{\"action\":[],\"id\":\"zero\"}");
  CHECK_EQ(rEnv.status, 400);

  const Resp rCurve = h.postRaw("/api/curve/edit", "{\"action\":\"set\",\"ch\":\"a\",\"slot\":{},\"curve\":123}");
  CHECK_EQ(rCurve.status, 400);

  const Resp rKeys = h.postRaw("/api/keys", "{\"allOff\":\"yes\",\"events\":[{\"k\":\"a\",\"d\":\"down\"}]}");
  CHECK(rKeys.status == 200 || rKeys.status == 400);

  const Resp rRename = h.postRaw("/api/files/rename", "{\"path\":123,\"newName\":[]}");
  CHECK_EQ(rRename.status, 400);

  const Resp st = h.get("/api/state");
  CHECK_EQ(st.status, 200);
}

// Step 1 (High #1c): Invalid UTF-8 in URL query does not crash json::dump(), valid UTF-8 still works.
TEST(web_sec, invalid_utf8_query_survives) {
  SecHarness h("utf8");
  const Resp r1 = h.get("/api/files?folder=Samples&nav=1&dir=%FF");
  CHECK(r1.status == 400 || r1.status == 403 || r1.status == 404);

  const Resp r2 = h.get("/api/files/download?path=Samples/%FF.wav");
  CHECK(r2.status == 400 || r2.status == 403 || r2.status == 404);

  // Valid Japanese UTF-8 folder name must still be accepted (404 when absent, not 400 for encoding).
  const Resp rJp = h.get("/api/files?folder=Samples&nav=1&dir=%E6%97%A5%E6%9C%AC%E8%AA%9E");
  CHECK_EQ(rJp.status, 404);

  const Resp st = h.get("/api/state");
  CHECK_EQ(st.status, 200);
}

// Step 2 (High #2): Deeply nested JSON rejected with 400 before json::parse (pre-auth & authed).
TEST(web_sec, deeply_nested_json_rejected_http) {
  SecHarness h("deep_json");
  const std::string deepArr = std::string(50000, '[') + std::string(50000, ']');

  const Resp rLogin = httpCall(h.port, "POST", "/api/auth/login", deepArr);
  CHECK_EQ(rLogin.status, 400);

  const Resp rBatch = h.postRaw("/api/panel/batch", deepArr);
  CHECK_EQ(rBatch.status, 400);

  std::string deepObj;
  deepObj.reserve(5000 * 6);
  for (int i = 0; i < 5000; ++i) deepObj += "{\"a\":";
  deepObj += "0";
  deepObj.append(5000, '}');
  const Resp rObj = h.postRaw("/api/panel/batch", deepObj);
  CHECK_EQ(rObj.status, 400);

  const Resp st = h.get("/api/state");
  CHECK_EQ(st.status, 200);
}

// Step 3 (High #3): PAINT stroke signed int overflow in x+w / y+h rejected with 400 without corrupting canvas.
TEST(web_sec, paint_stroke_int_overflow_rejected) {
  SecHarness h("paint_ovf");
  const Resp beg = h.postRaw("/api/paint/begin", "{\"slot\":1,\"mode\":\"blank\",\"cols\":64}");
  REQUIRE(beg.status == 200);
  const json bj = RESPONSE_JSON(beg.body);
  const uint64_t sid = bj.at("session").get<uint64_t>();
  const std::string rgb30 = b64OfZeros(30);

  const std::string s1 = "{\"session\":" + std::to_string(sid) +
                         ",\"x\":2147483640,\"y\":0,\"w\":10,\"h\":1,\"rgb\":\"" + rgb30 + "\"}";
  const std::string s2 = "{\"session\":" + std::to_string(sid) +
                         ",\"x\":0,\"y\":2147483640,\"w\":1,\"h\":10,\"rgb\":\"" + rgb30 + "\"}";
  const std::string s3 = "{\"session\":" + std::to_string(sid) +
                         ",\"x\":1,\"y\":0,\"w\":2147483647,\"h\":1,\"rgb\":\"\"}";

  CHECK_EQ(h.postRaw("/api/paint/stroke", s1).status, 400);
  CHECK_EQ(h.postRaw("/api/paint/stroke", s2).status, 400);
  CHECK_EQ(h.postRaw("/api/paint/stroke", s3).status, 400);

  const Resp st = h.get("/api/paint/state?slot=1");
  REQUIRE(st.status == 200);
  const json sj = RESPONSE_JSON(st.body);
  CHECK_EQ(sj["session"]["rev"].get<uint64_t>(), uint64_t{0});
}

// Step 4 (Med #9): Concurrent PAINT strokes exercise b64Decode safely from 4 threads.
TEST(web_sec, paint_stroke_concurrent_b64_decode) {
  SecHarness h("paint_b64");
  const Resp beg = h.postRaw("/api/paint/begin", "{\"slot\":1,\"mode\":\"blank\",\"cols\":64}");
  REQUIRE(beg.status == 200);
  const json bj = RESPONSE_JSON(beg.body);
  const uint64_t sid = bj.at("session").get<uint64_t>();
  const std::string rgb3 = b64OfZeros(3);
  const std::string body =
      "{\"session\":" + std::to_string(sid) + ",\"x\":0,\"y\":0,\"w\":1,\"h\":1,\"rgb\":\"" + rgb3 + "\"}";

  std::atomic<int> okCount{0};
  std::vector<std::thread> threads;
  for (int t = 0; t < 4; ++t) {
    threads.emplace_back([&]() {
      for (int k = 0; k < 4; ++k) {
        const Resp r = h.postRaw("/api/paint/stroke", body);
        if (r.status == 200) okCount.fetch_add(1, std::memory_order_relaxed);
      }
    });
  }
  for (auto& th : threads) th.join();
  CHECK_EQ(okCount.load(), 16);
}

// Unified UTF-8 file & folder name rules (matching folder creation, upload, rename, move).
TEST(web_sec, valid_path_segment_and_file_names) {
  // Valid UTF-8 (ASCII, Japanese, spaces, inner dots)
  CHECK(validFileStem("ピアノ"));
  CHECK(validFileStem("日本語 サンプル 01"));
  CHECK(validFileStem("piano.v2"));
  CHECK(validFileName("ピアノ音色.wav"));
  CHECK(validFolderName("ドラム"));
  CHECK(validFolderName("MK2 Flute"));

  // Device keyboard rule stays ASCII 1..24
  CHECK(validMaterialName("REC_001"));
  CHECK(!validMaterialName("ピアノ"));

  // Forbidden characters, leading '.', trailing '.'/' ', Windows reserved names, invalid UTF-8
  const char* bad[] = {
      "",         ".",          "..",         ".hidden",   "foo.",      "foo ",     "   ",
      "a/b",      "a\\b",       "a:b",        "a?b",       "a*b",       "a\"b",     "a<b",
      "a>b",      "a|b",        "a\x01" "b",  "a\tb",      "a\x7f" "b", "CON",      "con",
      "CON.wav",  "prn.png",    "AUX.aif",    "nul.wav",   "COM1",      "com9.wav", "LPT1.png",
      "lpt9",     "PRN .wav",   "\xFF",       "a\xFFz",    "\xC0\xAF",  "\xED\xA0\x80",
  };
  for (const char* s : bad) {
    CHECK(!validPathSegment(s));
    CHECK(!validFileName(s));
    CHECK(!validFileStem(s));
    CHECK(!validFolderName(s));
  }

  // Byte length limit: 127 bytes accepted, 128 bytes rejected.
  CHECK(validPathSegment(std::string(127, 'a')));
  CHECK(!validPathSegment(std::string(128, 'a')));
  // 42 Japanese chars = 126 UTF-8 bytes (accepted); 43 = 129 bytes (rejected).
  std::string jp42;
  for (int i = 0; i < 42; ++i) jp42 += "\xE3\x81\x82";  // U+3042 'あ' (3 bytes)
  CHECK_EQ(jp42.size(), size_t{126});
  CHECK(validPathSegment(jp42));
  CHECK(!validPathSegment(jp42 + "\xE3\x81\x82"));
}

namespace {

std::string urlEncUtf8(const std::string& s) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : s) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(kHex[(c >> 4) & 0xFu]);
      out.push_back(kHex[c & 0xFu]);
    }
  }
  return out;
}

std::vector<uint8_t> makeTinyWavBytes() {
  WavData d;
  d.sampleRate = 48000;
  d.samples.assign(1, std::vector<float>(256, 0.1f));
  return wavBytes(d, WavFormat::Pcm16);
}

}  // namespace

// Web upload, rename, move, and mkdir share the same UTF-8 byte-based rules (<= 127-byte path).
TEST(web_sec, web_utf8_filename_upload_rename_move) {
  SecHarness h("utf8_names");
  const std::vector<uint8_t> wav = makeTinyWavBytes();

  // 1. Create a Japanese folder "ドラム"
  const Resp mk = h.postRaw("/api/files/mkdir", "{\"folder\":\"Samples\",\"dir\":\"\",\"name\":\"ドラム\"}");
  CHECK_EQ(mk.status, 200);

  // 2. Upload a Japanese WAV "スネア.wav" into Samples/
  const Resp up = h.upload("/api/files/upload?folder=Samples&name=" + urlEncUtf8("スネア.wav"), wav);
  REQUIRE(up.status == 200);
  const json upj = RESPONSE_JSON(up.body);
  CHECK(upj["path"] == "Samples/スネア.wav");

  // Reference it in a user patch to verify rename & move rewrite Japanese paths cleanly.
  {
    Patch p = makeInitPatch();
    p.setName("JpRef");
    p.channels[0].enabled = true;
    p.channels[0].mode = SynthMode::Sampler;
    REQUIRE(p.samples[0].set("Samples/スネア.wav"));
    REQUIRE(savePatchFileWithMeta((fs::path(h.root) / "Patches/02_jp.json").string(), p, PatchMeta{}));
  }

  // 3. Rename "Samples/スネア.wav" -> "スネア強め" (Japanese, > 24 bytes in UTF-8 if longer)
  const Resp ren = h.postRaw(
      "/api/files/rename",
      json{{"path", "Samples/スネア.wav"}, {"newName", "スネア強め_テスト"}}.dump());
  REQUIRE(ren.status == 200);
  const json renj = RESPONSE_JSON(ren.body);
  CHECK(renj["path"] == "Samples/スネア強め_テスト.wav");
  CHECK_EQ(renj["rewritten"].get<int>(), 1);

  // 4. Move into Japanese folder "ドラム"
  const Resp mv = h.postRaw(
      "/api/files/move",
      json{{"path", "Samples/スネア強め_テスト.wav"}, {"toDir", "ドラム"}}.dump());
  REQUIRE(mv.status == 200);
  const json mvj = RESPONSE_JSON(mv.body);
  CHECK(mvj["path"] == "Samples/ドラム/スネア強め_テスト.wav");
  CHECK_EQ(mvj["rewritten"].get<int>(), 1);

  // 5. Image rename to Japanese also works
  std::vector<uint8_t> rgb(4 * 4 * 3, 200), png;
  REQUIRE(encodePngRgb(4, 4, rgb, png));
  REQUIRE(h.upload("/api/files/upload?folder=Images&name=pic.png", png).status == 200);
  const Resp renImg = h.postRaw("/api/files/rename", json{{"path", "Images/pic.png"}, {"newName", "風景写真"}}.dump());
  REQUIRE(renImg.status == 200);
  CHECK(RESPONSE_JSON(renImg.body)["path"] == "Images/風景写真.png");

  // 6. Byte-length 127 limit enforced across upload, rename, and move:
  // "Samples/" (8) + 116 'a' + ".wav" (4) = 128 bytes -> refused (400)
  CHECK_EQ(h.upload("/api/files/upload?folder=Samples&name=" + std::string(116, 'a') + ".wav", wav).status, 400);
  // 115 'a' -> 8 + 115 + 4 = 127 bytes -> allowed (200)
  const std::string maxAscii = std::string(115, 'a') + ".wav";
  CHECK_EQ(h.upload("/api/files/upload?folder=Samples&name=" + maxAscii, wav).status, 200);
  // Moving that 127-byte path into "ドラム" would exceed 127 bytes -> refused (400, "too long")
  const Resp mvLong = h.postRaw("/api/files/move", json{{"path", "Samples/" + maxAscii}, {"toDir", "ドラム"}}.dump());
  CHECK_EQ(mvLong.status, 400);
  CHECK(RESPONSE_JSON(mvLong.body)["error"] == "too long");

  // Renaming in "Samples/ドラム/" to 38 Japanese chars (114 bytes) -> 18 + 114 + 4 = 136 bytes -> refused (400)
  std::string jp38;
  for (int i = 0; i < 38; ++i) jp38 += "あ";
  const Resp renLong = h.postRaw(
      "/api/files/rename",
      json{{"path", "Samples/ドラム/スネア強め_テスト.wav"}, {"newName", jp38}}.dump());
  CHECK_EQ(renLong.status, 400);
  CHECK(RESPONSE_JSON(renLong.body)["error"] == "too long");

  // 7. Forbidden names (Windows reserved / forbidden chars / leading dot / trailing dot or space)
  // refused consistently in upload, rename, and mkdir.
  const char* badUpload[] = {"CON.wav", "CON .wav", "nul.wav", "COM1.wav", "foo?.wav", "foo*.wav", ".hid.wav", "foo.wav ", "foo.wav."};
  for (const char* b : badUpload) {
    CHECK_EQ(h.upload("/api/files/upload?folder=Samples&name=" + urlEncUtf8(b), wav).status, 400);
  }
  const char* badStem[] = {"CON", "PRN", "lpt1", "foo?bar", "foo*bar", ".hidden", "trail.", "trail ", "   "};
  for (const char* b : badStem) {
    const Resp r1 = h.postRaw("/api/files/rename", json{{"path", "Samples/ドラム/スネア強め_テスト.wav"}, {"newName", b}}.dump());
    CHECK_EQ(r1.status, 400);
    const Resp r2 = h.postRaw("/api/files/mkdir", json{{"folder", "Samples"}, {"dir", ""}, {"name", b}}.dump());
    CHECK_EQ(r2.status, 400);
  }
}

// Device UI (SMP > FILES and MaterialPicker) lists and renders Japanese folder & file names cleanly.
TEST(web_sec, device_ui_renders_japanese_filenames) {
  const fs::path r = fs::path(OG_TEST_TMP_DIR) / "v09993_ui_jp";
  std::error_code ec;
  fs::remove_all(r, ec);
  for (const char* d : {"Patches", "Samples", "Tapes", "Tables", "Images"}) fs::create_directories(r / d);
  forgetMaterialIndex();

  AudioData a;
  a.channels = 1;
  a.sampleRate = 48000.0;
  a.samples.assign(1, std::vector<float>(1024, 0.1f));
  REQUIRE(saveSampleWav((r / "Samples" / "ピアノ音色.wav").string(), a));
  fs::create_directories(r / "Samples" / "ドラム");
  REQUIRE(saveSampleWav((r / "Samples" / "ドラム" / "スネア_とても長い日本語ファイル名テスト.wav").string(), a));

  ui::Fonts fonts;
  std::string ferr;
  REQUIRE(fonts.load((fs::path(OG_SOURCE_DIR) / "assets" / "fonts").string(), &ferr));
  fonts.setCjkFirst("jp");

  // Verify UTF-8 width & truncation helpers never split multi-byte characters.
  CHECK(fonts.width(ui::Face::Mono, ui::theme::kSmall, "ピアノ音色.wav") > 0);
  const std::string fitted = ui::fitPath(
      fonts, ui::Face::Mono, ui::theme::kSmall, "ドラム/スネア_とても長い日本語ファイル名テスト.wav", 78);
  CHECK(isValidUtf8(fitted));
  CHECK(fonts.width(ui::Face::Mono, ui::theme::kSmall, fitted) <= 78);

  Engine engine;
  engine.prepare(48000.0, 256);
  ui::Synth synth(engine);
  synth.setBackgroundEdits(false);
  synth.setSettingsDir(r.string());
  synth.scanData(r.string());

  // 1. SMP > FILES lists and draws Japanese folder & file without error.
  ui::SmpScreen smp(fonts, &synth);
  for (int i = 0; i < 60; ++i) {
    smp.update(100.0 + i * 20.0, true);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  ui::Canvas cSmp(ui::kScreenW, ui::kScreenH);
  cSmp.clear(ui::theme::bg);
  smp.draw(cSmp, 1500.0);
  // Check that pixels were drawn in the file list area (y = 33..56, x = 60..200).
  int nonBgSmp = 0;
  for (int y = 33; y < 56; ++y)
    for (int x = 60; x < 200; ++x)
      if (cSmp.at(x, y) != ui::theme::bg) ++nonBgSmp;
  CHECK(nonBgSmp > 50);

  // 2. MaterialPicker lists and draws Japanese folder & file cleanly.
  ui::MaterialPicker picker(fonts, &synth);
  picker.open(ui::MaterialPicker::Kind::Sample, "A SAMP", "", false, ui::theme::chA);
  for (int i = 0; i < 60 && picker.count() == 0; ++i) {
    picker.update(100.0 + i * 20.0);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  picker.waitJobs();
  picker.update(1500.0);
  REQUIRE(picker.count() >= 2);
  bool foundFolder = false, foundFile = false;
  for (int i = 0; i < picker.count(); ++i) {
    if (picker.isFolderRow(i) && picker.name(i) == "ドラム") foundFolder = true;
    if (!picker.isFolderRow(i) && picker.name(i) == "ピアノ音色.wav") foundFile = true;
  }
  CHECK(foundFolder);
  CHECK(foundFile);

  ui::Canvas cPick(ui::kScreenW, ui::kScreenH);
  cPick.clear(ui::theme::bg);
  picker.draw(cPick, 1500.0);
  int nonBgPick = 0;
  for (int y = 40; y < 70; ++y)
    for (int x = 20; x < 170; ++x)
      if (cPick.at(x, y) != ui::theme::bg) ++nonBgPick;
  CHECK(nonBgPick > 50);

  fs::remove_all(r, ec);
}

// --- v0.99.10.4 (steps 8-13) ------------------------------------------------

namespace {

TestSock connectLoopback(int port, int timeoutMs = 5000) {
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
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
    closeTestSock(s);
    return kBadSock;
  }
  return s;
}

template <typename Pred>
bool waitUntil(Pred pred, int maxMs = 4000) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(maxMs);
  while (std::chrono::steady_clock::now() < end) {
    if (pred()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return pred();
}

}  // namespace

// Step 8: Slowloris header & body overall deadlines cut off trickle clients with 408.
TEST(web_sec, slowloris_header_and_body_deadlines) {
  platform::HttpServer srv;
  platform::HttpLimits lim;
  lim.headerDeadlineMs = 600;
  lim.bodyDeadlineMs = 600;
  lim.readTimeoutMs = 5000;
  std::string err;
  REQUIRE(srv.start(
      "127.0.0.1", 0,
      [](const platform::HttpRequest&, platform::HttpResponse& resp) {
        resp.status = 200;
        resp.body = "{\"ok\":true}";
      },
      lim, &err));
  const int port = srv.boundPort();
  REQUIRE(port > 0);

  // 1. Trickle headers (bytes at 0/80/160/240 ms, then wait; 600 ms overall deadline
  // fires long before 5000 ms per-read timeout, and stopping sends before 600 ms avoids
  // racing send() against server close / TCP RST on Windows loopback).
  {
    TestSock s = connectLoopback(port, 4000);
    REQUIRE(s != kBadSock);
    const std::string p1 = "GET / HTTP/1.1\r\n";
    const std::string p2 = "Host: 127.0.0.1\r\n";
    const std::string p3 = "X-Slow: a";
    const auto t0 = std::chrono::steady_clock::now();
    REQUIRE(send(s, p1.data(), static_cast<int>(p1.size()), 0) == static_cast<int>(p1.size()));
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    REQUIRE(send(s, p2.data(), static_cast<int>(p2.size()), 0) == static_cast<int>(p2.size()));
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    REQUIRE(send(s, p3.data(), static_cast<int>(p3.size()), 0) == static_cast<int>(p3.size()));
    std::string raw;
    char buf[1024];
    for (;;) {
      const int n = static_cast<int>(recv(s, buf, sizeof buf, 0));
      if (n <= 0) break;
      raw.append(buf, static_cast<size_t>(n));
    }
    const auto elapsedMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    closeTestSock(s);
    CHECK(raw.find("408") != std::string::npos);
    CHECK(elapsedMs < 3500);
    CHECK(waitUntil([&] { return srv.activeWorkers() == 0; }, 3000));
  }

  // 2. Trickle body (headers sent immediately, 3 trickle bytes, then wait for 600 ms body deadline << 5000 ms).
  {
    TestSock s = connectLoopback(port, 4000);
    REQUIRE(s != kBadSock);
    const std::string head = "POST / HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 50\r\n\r\n";
    const auto t0 = std::chrono::steady_clock::now();
    REQUIRE(send(s, head.data(), static_cast<int>(head.size()), 0) == static_cast<int>(head.size()));
    for (int i = 0; i < 3; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(80));
      const char ch = 'a';
      REQUIRE(send(s, &ch, 1, 0) == 1);
    }
    std::string raw;
    char buf[1024];
    for (;;) {
      const int n = static_cast<int>(recv(s, buf, sizeof buf, 0));
      if (n <= 0) break;
      raw.append(buf, static_cast<size_t>(n));
    }
    const auto elapsedMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    closeTestSock(s);
    CHECK(raw.find("408") != std::string::npos);
    CHECK(elapsedMs < 3500);
    CHECK(waitUntil([&] { return srv.activeWorkers() == 0; }, 3000));
  }

  srv.stop();
}

// Step 9: Concurrent uploads reserve free-space budget and cap concurrency; released cleanly after finish/abort.
TEST(web_sec, concurrent_upload_budget_reservation) {
  // Use 32 MiB declared Content-Length with Expect: 100-continue and a 48 MiB headroom
  // (16 MiB margin on both sides) so parallel tests writing temporary files on the same
  // disk never perturb the 1-fits / 2-exceed budget check, with zero 32 MiB disk I/O.
  const uint64_t declSize = 32ULL * 1024 * 1024;
  const uint64_t margin = 16ULL * 1024 * 1024;
  const uint64_t freeNow = freeSpace(OG_TEST_TMP_DIR);
  REQUIRE(freeNow > declSize * 3);
  const uint64_t tightReserve = freeNow - (declSize + margin);

  SecHarness h("upload_budget", true, tightReserve);

  auto sendExpect100 = [&](const std::string& name, std::string& outHead) -> TestSock {
    outHead.clear();
    TestSock s = connectLoopback(h.port, 5000);
    if (s == kBadSock) return kBadSock;
    const std::string hdr =
        "POST /api/files/upload?folder=Samples&name=" + name + " HTTP/1.1\r\n"
        "Host: 127.0.0.1:" + std::to_string(h.port) + "\r\n"
        "Cookie: " + h.cookie + "\r\n"
        "X-OG-Web: 1\r\n"
        "Expect: 100-continue\r\n"
        "Content-Type: application/octet-stream\r\n"
        "Content-Length: " + std::to_string(declSize) + "\r\n\r\n";
    if (send(s, hdr.data(), static_cast<int>(hdr.size()), 0) != static_cast<int>(hdr.size())) {
      closeTestSock(s);
      return kBadSock;
    }
    char tmp[256];
    while (outHead.find("\r\n\r\n") == std::string::npos) {
      const int n = static_cast<int>(recv(s, tmp, sizeof tmp, 0));
      if (n <= 0) break;
      outHead.append(tmp, static_cast<size_t>(n));
    }
    return s;
  };

  // Upload #1 passes budget check (32 MiB <= 48 MiB available) -> 100 Continue, holding 32 MiB reservation.
  std::string head1;
  TestSock s1 = sendExpect100("u1.wav", head1);
  REQUIRE(s1 != kBadSock);
  REQUIRE(head1.find("100") != std::string::npos);

  // While upload #1 holds its 32 MiB reservation, upload #2 (32 MiB > 16 MiB remaining) -> 507!
  std::string head2;
  TestSock s2 = sendExpect100("u2.wav", head2);
  if (s2 != kBadSock) closeTestSock(s2);
  CHECK(head2.find("507") != std::string::npos);

  // Abort upload #1 by closing its socket; once the worker cleans up, its 32 MiB reservation drops to 0.
  closeTestSock(s1);

  // Now a new 32 MiB upload passes the budget check again (receives 100 Continue instead of 507).
  bool got100After = false;
  CHECK(waitUntil(
      [&] {
        std::string head3;
        TestSock s3 = sendExpect100("u3.wav", head3);
        if (s3 != kBadSock) closeTestSock(s3);
        got100After = (head3.find("100") != std::string::npos);
        return got100After;
      },
      3000));
  CHECK(got100After);
}

// Step 9b: More than 2 concurrent uploads rejected with 503.
TEST(web_sec, concurrent_upload_cap_returns_503) {
  SecHarness h("upload_cap");
  const std::vector<uint8_t> wav = makeTinyWavBytes();
  const uint64_t wavSize = wav.size();

  auto startPausedUpload = [&](const std::string& name) -> TestSock {
    TestSock s = connectLoopback(h.port, 5000);
    if (s == kBadSock) return kBadSock;
    const std::string hdr =
        "POST /api/files/upload?folder=Samples&name=" + name + " HTTP/1.1\r\n"
        "Host: 127.0.0.1:" + std::to_string(h.port) + "\r\n"
        "Cookie: " + h.cookie + "\r\n"
        "X-OG-Web: 1\r\n"
        "Expect: 100-continue\r\n"
        "Content-Type: application/octet-stream\r\n"
        "Content-Length: " + std::to_string(wavSize) + "\r\n\r\n";
    if (send(s, hdr.data(), static_cast<int>(hdr.size()), 0) != static_cast<int>(hdr.size())) {
      closeTestSock(s);
      return kBadSock;
    }
    std::string cont;
    char tmp[128];
    while (cont.find("\r\n\r\n") == std::string::npos) {
      const int n = static_cast<int>(recv(s, tmp, sizeof tmp, 0));
      if (n <= 0) {
        closeTestSock(s);
        return kBadSock;
      }
      cont.append(tmp, static_cast<size_t>(n));
    }
    if (cont.find("100") == std::string::npos) {
      closeTestSock(s);
      return kBadSock;
    }
    return s;
  };

  TestSock s1 = startPausedUpload("c1.wav");
  REQUIRE(s1 != kBadSock);
  TestSock s2 = startPausedUpload("c2.wav");
  REQUIRE(s2 != kBadSock);

  // 3rd concurrent upload must be refused with 503.
  const Resp r3 = h.upload("/api/files/upload?folder=Samples&name=c3.wav", wav);
  CHECK_EQ(r3.status, 503);

  closeTestSock(s1);
  closeTestSock(s2);

  // After both abort and release, a new upload succeeds cleanly.
  CHECK(waitUntil([&] { return h.upload("/api/files/upload?folder=Samples&name=c3.wav&overwrite=1", wav).status == 200; },
                  3000));
}

// Step 10: HttpServer::stop() reliably waits until in-flight workers exit before Impl is destroyed.
TEST(web_sec, http_server_stop_waits_for_active_worker) {
  std::atomic<bool> inHandler{false};
  std::atomic<bool> handlerDone{false};
  int port = 0;

  std::thread clientThread;
  {
    platform::HttpServer srv;
    platform::HttpLimits lim;
    std::string err;
    REQUIRE(srv.start(
        "127.0.0.1", 0,
        [&](const platform::HttpRequest&, platform::HttpResponse& resp) {
          inHandler.store(true, std::memory_order_release);
          std::this_thread::sleep_for(std::chrono::milliseconds(500));
          handlerDone.store(true, std::memory_order_release);
          resp.status = 200;
          resp.body = "{\"ok\":true}";
        },
        lim, &err));
    port = srv.boundPort();
    REQUIRE(port > 0);

    clientThread = std::thread([port]() { (void)httpCall(port, "GET", "/slow", "", "", "application/json", 5000); });
    REQUIRE(waitUntil([&] { return inHandler.load(std::memory_order_acquire); }, 3000));

    // Stop while the handler is still sleeping; stop() must wait until the worker exits.
    srv.stop();
    CHECK(handlerDone.load(std::memory_order_acquire));
    CHECK_EQ(srv.activeWorkers(), 0);
  }
  if (clientThread.joinable()) clientThread.join();
}

// Step 11: cleanupStalePartFiles() cleans stale .part files down to depth 4 (kMaterialMaxDepth).
TEST(web_sec, cleanup_stale_part_files_depth_four) {
  const fs::path r = fs::path(OG_TEST_TMP_DIR) / "v099104_part_depth4";
  std::error_code ec;
  fs::remove_all(r, ec);
  const fs::path deepSmp = r / "Samples" / "A" / "B" / "C" / "D";
  const fs::path deepTape = r / "Tapes" / "A" / "B" / "C" / "D";
  const fs::path deepTbl = r / "Tables" / "A" / "B" / "C" / "D";
  fs::create_directories(deepSmp);
  fs::create_directories(deepTape);
  fs::create_directories(deepTbl);
  fs::create_directories(r / "Patches");

  const fs::path part1 = deepSmp / ".og_upload_99.part";
  const fs::path part2 = deepTape / ".og_upload_77.part";
  const fs::path part3 = deepTbl / ".og_upload_55.part";
  const fs::path keep = deepSmp / "keep.wav";
  for (const fs::path& p : {part1, part2, part3, keep}) {
    std::ofstream f(p, std::ios::binary);
    f << "dummy";
  }
  REQUIRE(fs::exists(part1));
  REQUIRE(fs::exists(part2));
  REQUIRE(fs::exists(part3));
  REQUIRE(fs::exists(keep));

  platform::WebServer srv;
  platform::WebServerConfig cfg;
  cfg.paths.dataDir = r.string();
  cfg.paths.webDir = (fs::path(OG_SOURCE_DIR) / "assets" / "web").string();
  cfg.langDir = (fs::path(OG_SOURCE_DIR) / "lang").string();
  cfg.bindAddr = "127.0.0.1";
  cfg.port = 0;
  cfg.fixedPinForTest = "123456";
  std::string err;
  REQUIRE(srv.start(cfg, &err));
  srv.stop();

  CHECK(!fs::exists(part1));
  CHECK(!fs::exists(part2));
  CHECK(!fs::exists(part3));
  CHECK(fs::exists(keep));

  fs::remove_all(r, ec);
}

// Step 12: broadcastSse() never blocks UI thread on a stalled SSE client.
TEST(web_sec, broadcast_sse_does_not_block_on_stalled_client) {
  platform::HttpServer srv;
  platform::HttpLimits lim;
  std::string err;
  REQUIRE(srv.start(
      "127.0.0.1", 0,
      [](const platform::HttpRequest&, platform::HttpResponse& resp) {
        resp.upgradeToSse = true;
        resp.sseInitialEvent = "hello";
        resp.sseInitialData = "{}";
      },
      lim, &err));
  const int port = srv.boundPort();
  REQUIRE(port > 0);

  // Create client socket with small SO_RCVBUF set BEFORE connect so the kernel
  // advertises a small TCP receive window and fills quickly without reading.
  TestSock s = socket(AF_INET, SOCK_STREAM, 0);
  REQUIRE(s != kBadSock);
  int smallBuf = 4096;
  setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&smallBuf), sizeof smallBuf);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<uint16_t>(port));
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  REQUIRE(connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0);
  const std::string req = "GET /events HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
  REQUIRE(send(s, req.data(), static_cast<int>(req.size()), 0) == static_cast<int>(req.size()));
  REQUIRE(waitUntil([&] { return srv.sseClientCount() == 1; }, 3000));

  // Do not read from `s`: flood broadcasts until the send buffer fills and drops the client.
  const std::string payload(32768, 'x');
  const auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < 600 && srv.sseClientCount() > 0; ++i) {
    srv.broadcastSse("tick", payload);
  }
  const auto elapsedMs =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
  CHECK(elapsedMs < 2000);
  CHECK(waitUntil([&] { return srv.sseClientCount() == 0; }, 3000));

  closeTestSock(s);
  srv.stop();
}

// Step 13: JSON array element count limits rejected cleanly with HTTP 400.
TEST(web_sec, json_array_size_limits_rejected) {
  SecHarness h("array_limits");

  // 1. /api/missing/relink with > 64 pairs -> 400
  {
    json pairs = json::array();
    for (int i = 0; i < 200; ++i) pairs.push_back(json::array({"Samples/a.wav", "Samples/b.wav"}));
    const Resp r = h.postRaw("/api/missing/relink", json{{"pairs", pairs}}.dump());
    CHECK_EQ(r.status, 400);
  }

  // 2. /api/panel/structure zone_add with > 48 paths -> 400
  {
    json paths = json::array();
    for (int i = 0; i < 200; ++i) paths.push_back("Samples/a.wav");
    const Resp r = h.postRaw("/api/panel/structure", json{{"action", "zone_add"}, {"ch", 0}, {"paths", paths}}.dump());
    CHECK_EQ(r.status, 400);
  }

  // 3. /api/patches/save and /api/patches/0/meta with > 8 tags -> 400
  {
    json tags = json::array();
    for (int i = 0; i < 20; ++i) tags.push_back("tag" + std::to_string(i));
    const Resp rs = h.postRaw("/api/patches/save", json{{"name", "TooManyTags"}, {"tags", tags}}.dump());
    CHECK_EQ(rs.status, 400);
    const Resp rm = h.postRaw("/api/patches/0/meta", json{{"name", "TooManyTags"}, {"tags", tags}}.dump());
    CHECK_EQ(rm.status, 400);
  }
}

// --- v0.99.10.5 (steps 14-16) -----------------------------------------------

namespace {

std::string rawHttpExchange(int port, const std::string& rawReq, int timeoutMs = 5000) {
  TestSock s = connectLoopback(port, timeoutMs);
  if (s == kBadSock) return "";
  size_t off = 0;
  while (off < rawReq.size()) {
    const int n = static_cast<int>(send(s, rawReq.data() + off, static_cast<int>(rawReq.size() - off), 0));
    if (n <= 0) break;
    off += static_cast<size_t>(n);
  }
  std::string out;
  char buf[8192];
  for (;;) {
    const int n = static_cast<int>(recv(s, buf, sizeof buf, 0));
    if (n <= 0) break;
    out.append(buf, static_cast<size_t>(n));
  }
  closeTestSock(s);
  return out;
}

int countHeaderOccurrences(const std::string& headers, const std::string& lowerNeedle) {
  int count = 0;
  std::string low = headers;
  for (char& c : low) {
    if (static_cast<unsigned char>(c) < 0x80u) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  size_t pos = 0;
  while ((pos = low.find(lowerNeedle, pos)) != std::string::npos) {
    ++count;
    pos += lowerNeedle.size();
  }
  return count;
}

}  // namespace

// Step 14: Path segment length > 128, reserved names, whitespace-only preset name, symlink Lang escape, slashless missing/find.
TEST(web_sec, path_detail_hardening) {
  SecHarness h("path_detail");

  // 1. Segment > 128 bytes rejected for both Read and Write.
  AppPaths paths;
  paths.dataDir = h.root;
  const std::string longSeg = "Samples/" + std::string(200, 'a') + ".wav";
  CHECK(!validateWebPath(paths, longSeg, WebAccess::Read).ok);
  CHECK(!validateWebPath(paths, longSeg, WebAccess::Write).ok);
  CHECK(!validateWebPath(paths, "Samples/CON.wav", WebAccess::Write).ok);
  CHECK(!validateWebPath(paths, "Samples/foo?.wav", WebAccess::Write).ok);
  const Resp dlLong = httpCall(h.port, "GET", "/api/files/download?path=" + longSeg, "", h.cookie);
  CHECK(dlLong.status == 400 || dlLong.status == 403);

  // 2. Whitespace-only preset name rejected with 400.
  const Resp prSpace = h.postRaw("/api/paint/preset",
                                 json{{"slot", 1}, {"action", "save"}, {"name", "   "}}.dump());
  CHECK_EQ(prSpace.status, 400);

  // 3. /api/missing/find with no '/' does not crash.
  const Resp mf = h.postRaw("/api/missing/find", json{{"path", "no_slash.wav"}}.dump());
  CHECK(mf.status == 200 || mf.status == 400);

  // 4. Symlink inside Lang/ pointing outside langDir is refused with 404 (best-effort on Windows if symlinks need elevation).
  {
    const fs::path langTmp = fs::path(OG_TEST_TMP_DIR) / "v099105_lang_sym";
    std::error_code ec;
    fs::remove_all(langTmp, ec);
    fs::create_directories(langTmp / "Lang");
    const fs::path secret = langTmp / "secret.json";
    {
      std::ofstream f(secret, std::ios::binary);
      f << "{\"secret\":true}\n";
    }
    const fs::path linkPath = langTmp / "Lang" / "evil.json";
    fs::create_symlink(secret, linkPath, ec);
    if (!ec) {
      platform::WebServer srv;
      platform::WebServerConfig cfg;
      cfg.paths.dataDir = langTmp.string();
      cfg.paths.webDir = (fs::path(OG_SOURCE_DIR) / "assets" / "web").string();
      cfg.langDir = (langTmp / "Lang").string();
      cfg.bindAddr = "127.0.0.1";
      cfg.port = 0;
      cfg.fixedPinForTest = "123456";
      std::string err;
      REQUIRE(srv.start(cfg, &err));
      const Resp lr = httpCall(srv.boundPort(), "GET", "/lang/evil.json");
      CHECK_EQ(lr.status, 404);
      srv.stop();
    }
    fs::remove_all(langTmp, ec);
  }
}

// Step 15: Security headers (CSP frame-ancestors/form-action, Referrer-Policy, Cache-Control: no-store,
// sandbox CSP on rendered PNGs, single Content-Length on HEAD, CRLF injection guard in setHeader).
TEST(web_sec, http_security_headers_and_head_content_length) {
  // 1. HttpResponse::setHeader rejects CR/LF/NUL/colon injection.
  {
    platform::HttpResponse r;
    r.setHeader("X-Ok", "good");
    r.setHeader("X-Bad\r\nInjected", "1");
    r.setHeader("X-BadVal", "ok\r\nSet-Cookie: evil=1");
    r.setHeader("X:Colon", "1");
    CHECK_EQ(r.headers.size(), size_t{1});
    CHECK(r.headers[0].first == "X-Ok");
  }

  SecHarness h("sec_headers");

  // 2. GET / headers contain frame-ancestors 'none', form-action 'self', Referrer-Policy: no-referrer.
  {
    const std::string raw = rawHttpExchange(
        h.port, "GET / HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(h.port) + "\r\nConnection: close\r\n\r\n");
    const size_t sep = raw.find("\r\n\r\n");
    REQUIRE(sep != std::string::npos);
    const std::string hdr = raw.substr(0, sep);
    CHECK(hdr.find("200 OK") != std::string::npos);
    CHECK(hdr.find("frame-ancestors 'none'") != std::string::npos);
    CHECK(hdr.find("form-action 'self'") != std::string::npos);
    CHECK(hdr.find("Referrer-Policy: no-referrer") != std::string::npos);
  }

  // 3. Authenticated GET endpoints carry Cache-Control: no-store.
  for (const char* ep : {"/api/files?folder=Samples", "/api/env/state?id=16", "/api/curve/state?ch=0&slot=0",
                         "/api/missing"}) {
    const std::string raw = rawHttpExchange(
        h.port, "GET " + std::string(ep) + " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(h.port) +
                    "\r\nCookie: " + h.cookie + "\r\nConnection: close\r\n\r\n");
    const size_t sep = raw.find("\r\n\r\n");
    REQUIRE(sep != std::string::npos);
    const std::string hdr = raw.substr(0, sep);
    CHECK(hdr.find("200 OK") != std::string::npos);
    CHECK(hdr.find("Cache-Control: no-store") != std::string::npos);
  }

  // 4. Create a painted image in slot 1 so /api/panel/image?slot=1 and /api/paint/developed?slot=1 serve PNGs.
  const Resp beg = h.postRaw("/api/paint/begin", R"({"slot":1,"mode":"blank","cols":64})");
  REQUIRE(beg.status == 200);
  const uint64_t sid = RESPONSE_JSON(beg.body)["session"].get<uint64_t>();
  REQUIRE(h.postRaw("/api/paint/commit", json{{"session", sid}}.dump()).status == 200);

  // Wait for PanelSnap imgGridSnaps_[0] to become populated.
  std::string getImgRaw;
  REQUIRE(waitUntil(
      [&] {
        getImgRaw = rawHttpExchange(
            h.port, "GET /api/panel/image?slot=1 HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(h.port) +
                        "\r\nCookie: " + h.cookie + "\r\nConnection: close\r\n\r\n");
        return getImgRaw.find("200 OK") != std::string::npos;
      },
      4000));
  const size_t getSep = getImgRaw.find("\r\n\r\n");
  REQUIRE(getSep != std::string::npos);
  const std::string getHdr = getImgRaw.substr(0, getSep);
  const size_t pngLen = getImgRaw.size() - (getSep + 4);
  CHECK(pngLen > 32);
  CHECK(getHdr.find("Content-Security-Policy: sandbox;") != std::string::npos);

  // HEAD /api/panel/image?slot=1 must have Content-Length EXACTLY ONCE and match GET body size.
  const std::string headImgRaw = rawHttpExchange(
      h.port, "HEAD /api/panel/image?slot=1 HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(h.port) +
                  "\r\nCookie: " + h.cookie + "\r\nConnection: close\r\n\r\n");
  const size_t headSep = headImgRaw.find("\r\n\r\n");
  REQUIRE(headSep != std::string::npos);
  const std::string headHdr = headImgRaw.substr(0, headSep);
  CHECK(headImgRaw.size() == headSep + 4);  // HEAD has empty body
  CHECK_EQ(countHeaderOccurrences(headHdr, "content-length:"), 1);
  CHECK(headHdr.find("Content-Length: " + std::to_string(pngLen)) != std::string::npos);
  CHECK(headHdr.find("Content-Security-Policy: sandbox;") != std::string::npos);

  // GET & HEAD /api/paint/developed?slot=1 carry sandbox CSP and matching single Content-Length.
  const std::string getDevRaw = rawHttpExchange(
      h.port, "GET /api/paint/developed?slot=1 HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(h.port) +
                  "\r\nCookie: " + h.cookie + "\r\nConnection: close\r\n\r\n");
  const size_t devSep = getDevRaw.find("\r\n\r\n");
  REQUIRE(devSep != std::string::npos);
  const size_t devPngLen = getDevRaw.size() - (devSep + 4);
  CHECK(devPngLen > 32);
  CHECK(getDevRaw.substr(0, devSep).find("Content-Security-Policy: sandbox;") != std::string::npos);

  const std::string headDevRaw = rawHttpExchange(
      h.port, "HEAD /api/paint/developed?slot=1 HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(h.port) +
                  "\r\nCookie: " + h.cookie + "\r\nConnection: close\r\n\r\n");
  const size_t hdevSep = headDevRaw.find("\r\n\r\n");
  REQUIRE(hdevSep != std::string::npos);
  CHECK_EQ(countHeaderOccurrences(headDevRaw.substr(0, hdevSep), "content-length:"), 1);
  CHECK(headDevRaw.substr(0, hdevSep).find("Content-Length: " + std::to_string(devPngLen)) != std::string::npos);
}

// Step 16: AttemptLimiter global cross-IP cap (20/5m), CSRF Origin http:// scheme check, POSIX 0600 session perms.
TEST(web_sec, attempt_limiter_global_cap_csrf_scheme_and_session_perms) {
  // 1. Global cap: 20 distinct IPs fail once each -> 21st distinct IP blocked.
  AttemptLimiter lim(5, 300, 256, 20);
  uint64_t lastTok = 0;
  for (int i = 0; i < 20; ++i) {
    const auto r = lim.reserve("10.0.0." + std::to_string(i + 1), 1000 + i);
    CHECK(r.allowed);
    lastTok = r.token;
  }
  const auto blocked21 = lim.reserve("10.0.0.21", 1025);
  CHECK(!blocked21.allowed);
  CHECK(blocked21.retryAfterSec >= 1);
  CHECK(blocked21.retryAfterSec <= 300);

  // Refunding a token frees a slot in the global budget.
  lim.refund("10.0.0.20", lastTok);
  const auto allowedAfterRefund = lim.reserve("10.0.0.21", 1026);
  CHECK(allowedAfterRefund.allowed);
  // Now full again (20/20).
  CHECK(!lim.reserve("10.0.0.22", 1027).allowed);
  // After window expires, unlocked again.
  CHECK(lim.reserve("10.0.0.22", 1400).allowed);

  // 2. CSRF Origin scheme check: non-http:// schemes rejected with 403, http:// accepted.
  SecHarness h("csrf_scheme");
  auto postWithOrigin = [&](const std::string& origin) {
    const std::string raw = rawHttpExchange(
        h.port, "POST /api/patches/new HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(h.port) +
                    "\r\nCookie: " + h.cookie + "\r\nX-OG-Web: 1\r\nOrigin: " + origin +
                    "\r\nContent-Type: application/json\r\nContent-Length: 14\r\nConnection: close\r\n\r\n"
                    "{\"force\":true}");
    const size_t sp = raw.find(' ');
    return (sp == std::string::npos) ? 0 : std::atoi(raw.c_str() + sp + 1);
  };
  CHECK_EQ(postWithOrigin("https://127.0.0.1:" + std::to_string(h.port)), 403);
  CHECK_EQ(postWithOrigin("javascript://127.0.0.1"), 403);
  CHECK_EQ(postWithOrigin("null"), 403);
  CHECK_EQ(postWithOrigin("http://127.0.0.1:" + std::to_string(h.port)), 200);

  // 3. On POSIX, WebSessionStore persists web_sessions.json with mode 0600.
#ifndef _WIN32
  {
    const fs::path sessFile = fs::path(h.root) / "Cache" / "web_sessions.json";
    struct stat st{};
    waitForDiskWrites();  // v0.99.29: written by the disk thread
    REQUIRE(::stat(sessFile.c_str(), &st) == 0);
    CHECK_EQ(st.st_mode & 0777, mode_t{0600});
  }
#endif
}
