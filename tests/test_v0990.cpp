// v0.99.0 (SPEC 13, 19; UI_SPEC 14): Web editor foundation, lightweight
// HTTP/1.1 + SSE server, PIN auth + sliding-window rate limit + HttpOnly
// SameSite=Strict Cookie sessions, path/factory/read-only guard, UTF-8 safe
// Patch::setName, PATCHES REST API (sharing app/patch_manage & app/paths),
// malformed/oversized request hardening, and SET > INFO > WEB UI.
#include <atomic>
#include <chrono>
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
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
using TestSock = SOCKET;
static constexpr TestSock kBadSock = INVALID_SOCKET;
static inline void closeTestSock(TestSock s) {
  if (s != kBadSock) closesocket(s);
}
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#ifdef __linux__
#include <pthread.h>
#endif
#include <sys/socket.h>
#include <unistd.h>
using TestSock = int;
static constexpr TestSock kBadSock = -1;
static inline void closeTestSock(TestSock s) {
  if (s >= 0) ::close(s);
}
#endif

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "disk_writer.h"
#include "file_util.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "http_server.h"
#include "i18n.h"
#include "patch_manage.h"
#include "patch_meta.h"
#include "paths.h"
#include "set.h"
#include "settings.h"
#include "shot.h"
#include "synth.h"
#include "test.h"
#include "thumbnail.h"
#include "web_security.h"
#include "web_server.h"
#include "response_json.h"

using namespace og;
using json = nlohmann::json;

namespace {

namespace fs = std::filesystem;

std::string freshDir(const char* name) {
  const fs::path p = fs::path(OG_TEST_TMP_DIR) / ("v0990_" + std::string(name));
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p, ec);
  return p.string();
}

void writeFile(const fs::path& p, const std::string& content) {
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  std::ofstream f(p, std::ios::binary);
  CHECK(static_cast<bool>(f));
  f.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::string sendRawHttp(int port, const std::string& rawRequest, int recvTimeoutMs = 8000) {
  TestSock s = socket(AF_INET, SOCK_STREAM, 0);
  if (s == kBadSock) return "";
#ifdef _WIN32
  DWORD tv = static_cast<DWORD>(recvTimeoutMs);
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof tv);
  setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof tv);
#else
  timeval tv{};
  tv.tv_sec = recvTimeoutMs / 1000;
  tv.tv_usec = (recvTimeoutMs % 1000) * 1000;
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
#endif
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<uint16_t>(port));
  inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
  if (connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) != 0) {
    closeTestSock(s);
    return "";
  }
  if (!rawRequest.empty()) {
    size_t off = 0;
    while (off < rawRequest.size()) {
      const int n = static_cast<int>(send(s, rawRequest.data() + off, static_cast<int>(rawRequest.size() - off), 0));
      if (n <= 0) break;
      off += static_cast<size_t>(n);
    }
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

int parseStatusCode(const std::string& rawResp) {
  const size_t sp1 = rawResp.find(' ');
  if (sp1 == std::string::npos) return 0;
  return std::atoi(rawResp.c_str() + sp1 + 1);
}

std::string responseBody(const std::string& rawResp) {
  const size_t sep = rawResp.find("\r\n\r\n");
  return sep == std::string::npos ? std::string() : rawResp.substr(sep + 4);
}

std::string extractCookie(const std::string& rawResp, const std::string& name) {
  const std::string needle = "Set-Cookie: " + name + "=";
  const size_t pos = rawResp.find(needle);
  if (pos == std::string::npos) return "";
  const size_t start = pos + needle.size();
  const size_t end = rawResp.find_first_of(";\r\n", start);
  return rawResp.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

bool isValidUtf8(const std::string& s) {
  size_t i = 0;
  while (i < s.size()) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80u) {
      ++i;
    } else if ((c & 0xE0u) == 0xC0u) {
      if (i + 1 >= s.size() || (static_cast<unsigned char>(s[i + 1]) & 0xC0u) != 0x80u) return false;
      i += 2;
    } else if ((c & 0xF0u) == 0xE0u) {
      if (i + 2 >= s.size() || (static_cast<unsigned char>(s[i + 1]) & 0xC0u) != 0x80u ||
          (static_cast<unsigned char>(s[i + 2]) & 0xC0u) != 0x80u) return false;
      i += 3;
    } else if ((c & 0xF8u) == 0xF0u) {
      if (i + 3 >= s.size() || (static_cast<unsigned char>(s[i + 1]) & 0xC0u) != 0x80u ||
          (static_cast<unsigned char>(s[i + 2]) & 0xC0u) != 0x80u ||
          (static_cast<unsigned char>(s[i + 3]) & 0xC0u) != 0x80u) return false;
      i += 4;
    } else {
      return false;
    }
  }
  return true;
}

}  // namespace

TEST(web, utf8_patch_name_and_meta) {
  // 15 Japanese chars = 45 UTF-8 bytes; must truncate cleanly at <= 31 bytes (10 chars = 30 bytes)
  // without splitting a 3-byte UTF-8 sequence or breaking JSON serialization.
  Patch p = makeNewPatch();
  const std::string longJa = "あいうえおかきくけこさしすせそ";
  p.setName(longJa.c_str());
  const std::string got(p.name.data());
  CHECK(got.size() <= static_cast<size_t>(kPatchNameMax - 1));
  CHECK(isValidUtf8(got));
  CHECK(got == std::string("あいうえおかきくけこ"));

  // Round-trip through JSON + meta must succeed cleanly.
  PatchMeta m;
  m.id = newPatchId();
  m.category = "PAD";
  m.tags = {"warm", "glass"};
  m.author = "トカゲ作者";
  const std::string dumped = patchToJsonWithMeta(p, m);
  Patch p2;
  CHECK(patchFromJson(dumped, p2).ok);
  CHECK(std::string(p2.name.data()) == got);

  // Group name UTF-8 boundary check too.
  p.setGroupName(0, longJa.c_str());
  CHECK(isValidUtf8(p.groupName(0)));
  CHECK(p.groupName(0).size() <= static_cast<size_t>(kGroupNameMax - 1));

  // Japanese-only names share ASCII stem "patch", so nextUniquePatchPath must disambiguate.
  const std::string dir = freshDir("utf8_meta");
  const std::string f1 = nextUniquePatchPath(dir, "夕焼け");
  CHECK(fs::path(f1).filename().string() == std::string("patch.json"));
  CHECK(savePatchFileWithMeta(f1, p, m));
  const std::string f2 = nextUniquePatchPath(dir, "風鈴");
  CHECK(fs::path(f2).filename().string() == std::string("patch_2.json"));

  // updatePatchMetadataFile updates Japanese/Chinese name & author and enforces ASCII tags.
  const auto okUp = updatePatchMetadataFile(f1, "夕焼けの硝子", "BELL", {"glass", "fm-1"}, "中文作者");
  CHECK(okUp.ok);
  CHECK(std::string(okUp.patch.name.data()) == std::string("夕焼けの硝子"));
  CHECK(okUp.meta.author == std::string("中文作者"));

  // Non-ASCII tag rejected per Q5 = Option A.
  const auto badTag = updatePatchMetadataFile(f1, "夕焼け", "BELL", {"日本語タグ"}, "mika");
  CHECK(!badTag.ok);

  // Factory patch refused.
  m.factory = true;
  const std::string facFile = joinPath(dir, "01_factory.json");
  CHECK(savePatchFileWithMeta(facFile, p, m));
  const auto facUp = updatePatchMetadataFile(facFile, "Hacked", "PAD", {}, "x");
  CHECK(!facUp.ok);
  CHECK(facUp.isFactory);
}

TEST(web, security_primitives) {
  // RFC 6234 SHA-256 test vectors.
  CHECK(sha256Hex("") == std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
  CHECK(sha256Hex("abc") == std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
  CHECK(constantTimeEqual("482915", "482915"));
  CHECK(!constantTimeEqual("482915", "482916"));
  CHECK(!constantTimeEqual("482915", "48291"));

  const std::string pin = generatePin6();
  CHECK_EQ(pin.size(), size_t{6});
  CHECK(formatPinSpaced("482915") == std::string("482 915"));
  CHECK(summarizeUserAgent("Mozilla/5.0 (iPhone; CPU iPhone OS 18_0) AppleWebKit/605.1.15 Version/18.0 Mobile Safari/604.1") ==
        std::string("Safari (iPhone)"));
  CHECK(summarizeUserAgent("Mozilla/5.0 (Windows NT 10.0; Win64; x64) Edg/131.0") == std::string("Edge (Windows)"));

  // Sliding-window rate limiter (5 fails / 300s, reserve/refund, maxKeys cap).
  AttemptLimiter lim(5, 300, 4);
  for (int i = 0; i < 5; ++i) {
    const auto r = lim.reserve("192.168.1.10", 1000 + i);
    CHECK(r.allowed);
    CHECK(r.token != 0);
  }
  const auto blocked = lim.reserve("192.168.1.10", 1010);
  CHECK(!blocked.allowed);
  CHECK(blocked.retryAfterSec > 0);
  // Window expiry unlocks.
  const auto after = lim.reserve("192.168.1.10", 1301);
  CHECK(after.allowed);
  lim.refund("192.168.1.10", after.token);
  // Bounding tracked IP count.
  for (int i = 0; i < 12; ++i) (void)lim.reserve("10.0.0." + std::to_string(i), 2000 + i);
  CHECK(lim.trackedIpCount() <= size_t{4});

  // Session store: persists only SHA-256 hashes (never plaintext token).
  const std::string dir = freshDir("sessions");
  const std::string sfile = joinPath(dir, "Cache/web_sessions.json");
  WebSessionStore store;
  store.load(sfile, 10000);
  std::string id1;
  const std::string rawTok = store.create("Safari (iPhone)", 10000, &id1);
  CHECK_EQ(rawTok.size(), size_t{64});
  std::string diskJson;
  waitForDiskWrites();  // v0.99.29: written by the disk thread
  CHECK(readTextFile(sfile, diskJson));
  CHECK(diskJson.find(rawTok) == std::string::npos);          // plaintext never stored
  CHECK(diskJson.find(sha256Hex(rawTok)) != std::string::npos);  // hash is stored

  WebSessionStore reloaded;
  reloaded.load(sfile, 10050);
  WebSessionInfo info;
  CHECK(reloaded.authenticate(rawTok, 10050, &info));
  CHECK(info.label == std::string("Safari (iPhone)"));
  CHECK(!reloaded.authenticate(std::string(64, '0'), 10050));
  CHECK(reloaded.revoke(id1));
  CHECK(!reloaded.authenticate(rawTok, 10050));
}

TEST(web, path_guard_and_factory_protection) {
  const std::string root = freshDir("path_guard");
  AppPaths paths;
  paths.dataDir = joinPath(root, "data");
  paths.factoryDir = joinPath(root, "factory");
  writeFile(fs::path(paths.dataDir) / "settings.json", "{}");
  writeFile(fs::path(paths.dataDir) / "Patches/01_VA_Warm_Pad.json", "{}");
  writeFile(fs::path(paths.dataDir) / "Patches/user_pad.json", "{}");
  writeFile(fs::path(paths.dataDir) / "Samples/epiano_c4.wav", "wav");
  writeFile(fs::path(paths.dataDir) / "Screenshots/shot.png", "png");
  writeFile(fs::path(paths.dataDir) / "Backup/settings_20261205_1200.json", "{}");
  writeFile(fs::path(paths.factoryDir) / "Patches/01_VA_Warm_Pad.json", "{}");
  writeFile(fs::path(paths.factoryDir) / "Samples/epiano_c4.wav", "wav");

  // Traversal, hidden files, settings.json, and system paths must all fail.
  CHECK(!validateWebPath(paths, "../settings.json", WebAccess::Read).ok);
  CHECK(!validateWebPath(paths, "Patches/../settings.json", WebAccess::Read).ok);
  CHECK(!validateWebPath(paths, "settings.json", WebAccess::Read).ok);
  CHECK(!validateWebPath(paths, "/etc/passwd", WebAccess::Read).ok);
  CHECK(!validateWebPath(paths, "Samples/.rec_take.wav", WebAccess::Read).ok);
  CHECK(!validateWebPath(paths, "Cache/web_sessions.json", WebAccess::Read).ok);
  CHECK(!validateWebPath(paths, "Samples\\foo.wav", WebAccess::Read).ok);

  // User patch read/write/delete OK; factory seed read OK, write/delete rejected.
  CHECK(validateWebPath(paths, "Patches/user_pad.json", WebAccess::Write).ok);
  CHECK(validateWebPath(paths, "Patches/01_VA_Warm_Pad.json", WebAccess::Read).ok);
  const auto facW = validateWebPath(paths, "Patches/01_VA_Warm_Pad.json", WebAccess::Write);
  CHECK(!facW.ok && facW.factoryProtected);
  const auto facS = validateWebPath(paths, "Samples/epiano_c4.wav", WebAccess::Delete);
  CHECK(!facS.ok && facS.factoryProtected);

  // Q6: Screenshots/ and Backup/ are strictly download-only (Read OK, Write/Delete forbidden).
  CHECK(validateWebPath(paths, "Screenshots/shot.png", WebAccess::Read).ok);
  const auto ssW = validateWebPath(paths, "Screenshots/shot.png", WebAccess::Write);
  CHECK(!ssW.ok && ssW.readOnlyFolder);
  const auto ssD = validateWebPath(paths, "Screenshots/shot.png", WebAccess::Delete);
  CHECK(!ssD.ok && ssD.readOnlyFolder);
  CHECK(validateWebPath(paths, "Backup/settings_20261205_1200.json", WebAccess::Read).ok);
  const auto bkD = validateWebPath(paths, "Backup/settings_20261205_1200.json", WebAccess::Delete);
  CHECK(!bkD.ok && bkD.readOnlyFolder);

  // Material path length limit (v0.99.8: kWaveSourceMax = 128 -> max 127 bytes).
  const std::string longRel = "Samples/" + std::string(116, 'a') + ".wav";  // 128
  CHECK(!validateWebPath(paths, longRel, WebAccess::Write, true).ok);
  CHECK(validateWebPath(paths, "Samples/" + std::string(115, 'a') + ".wav", WebAccess::Write, true).ok);  // 127

  // Host header DNS-rebinding defense.
  const std::vector<std::string> hosts = {"192.168.1.46", "cardputerzero.local"};
  CHECK(isAllowedHostHeader("localhost:8910", hosts));
  CHECK(isAllowedHostHeader("127.0.0.1:8910", hosts));
  CHECK(isAllowedHostHeader("192.168.1.46:8910", hosts));
  CHECK(isAllowedHostHeader("CardputerZERO.local:8910", hosts));
  CHECK(!isAllowedHostHeader("evil.example:8910", hosts));
  CHECK(!isAllowedHostHeader("", hosts));
}

TEST(web, http_malformed_and_limits) {
  // Pure header parser hardening tests (Q7) + default worker cap checks.
  platform::HttpLimits lim;
  CHECK_EQ(lim.maxWorkers, 8);
  CHECK_EQ(lim.workerWaitMs, 100);
  lim.maxRequestLineBytes = 128;
  lim.maxHeaderCount = 8;
  lim.maxHeaderTotalBytes = 1024;
  lim.maxBodyBytes = 4096;
  platform::HttpRequest req;

  CHECK_EQ(platform::parseHttpHeaderBlock("GARBAGE\r\n\r\n", lim, req).errorStatus, 400);
  CHECK_EQ(platform::parseHttpHeaderBlock("GET /" + std::string(200, 'a') + " HTTP/1.1\r\n\r\n", lim, req).errorStatus, 414);
  {
    std::string many = "GET / HTTP/1.1\r\n";
    for (int i = 0; i < 12; ++i) many += "X-H" + std::to_string(i) + ": 1\r\n";
    many += "\r\n";
    CHECK_EQ(platform::parseHttpHeaderBlock(many, lim, req).errorStatus, 431);
  }
  CHECK_EQ(platform::parseHttpHeaderBlock("POST / HTTP/1.1\r\nContent-Length: 99999999\r\n\r\n", lim, req).errorStatus, 413);
  CHECK_EQ(platform::parseHttpHeaderBlock("POST / HTTP/1.1\r\nContent-Length: -5\r\n\r\n", lim, req).errorStatus, 400);
  CHECK_EQ(platform::parseHttpHeaderBlock("POST / HTTP/1.1\r\nContent-Length: 10\r\nContent-Length: 20\r\n\r\n", lim, req).errorStatus, 400);
  CHECK_EQ(platform::parseHttpHeaderBlock("POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n", lim, req).errorStatus, 501);

  // Live socket stress test: malformed, oversized, slow/truncated, and concurrent burst > maxWorkers.
  platform::HttpServer srv;
  platform::HttpLimits liveLim;
  liveLim.maxRequestLineBytes = 512;
  liveLim.maxHeaderCount = 12;
  liveLim.maxHeaderTotalBytes = 2048;
  liveLim.maxBodyBytes = 2048;
  liveLim.maxWorkers = 8;
  liveLim.workerWaitMs = 40;
  liveLim.readTimeoutMs = 400;
  liveLim.writeTimeoutMs = 1000;

  std::string err;
  std::atomic<size_t> workerStackBytes{0};
  CHECK(srv.start(
      "127.0.0.1", 0,
      [&](const platform::HttpRequest& r, platform::HttpResponse& resp) {
        if (r.path == "/stack") {
#ifdef _WIN32
          using Fn = void(WINAPI*)(PULONG_PTR, PULONG_PTR);
          if (HMODULE k32 = GetModuleHandleA("kernel32.dll")) {
            auto fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(k32, "GetCurrentThreadStackLimits")));
            ULONG_PTR lo = 0, hi = 0;
            if (fn) {
              fn(&lo, &hi);
              if (hi > lo) workerStackBytes.store(static_cast<size_t>(hi - lo), std::memory_order_release);
            }
          }
#elif defined(__linux__)
          pthread_attr_t attr;
          if (pthread_getattr_np(pthread_self(), &attr) == 0) {
            size_t sz = 0;
            if (pthread_attr_getstacksize(&attr, &sz) == 0) workerStackBytes.store(sz, std::memory_order_release);
            pthread_attr_destroy(&attr);
          }
#endif
        }
        if (r.path == "/slow") std::this_thread::sleep_for(std::chrono::milliseconds(450));
        resp.status = 200;
        resp.body = "{\"ok\":true}";
      },
      liveLim, &err));
  const int port = srv.boundPort();
  CHECK(port > 0);

  // Worker stack parity (v0.99.21): both Windows and Linux cap HTTP workers at 512 KiB.
  CHECK_EQ(parseStatusCode(sendRawHttp(port, "GET /stack HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n")), 200);
#if defined(_WIN32) || defined(__linux__)
  CHECK_EQ(workerStackBytes.load(std::memory_order_acquire), static_cast<size_t>(512 * 1024));
#endif

  // Garbage bytes -> 400
  CHECK_EQ(parseStatusCode(sendRawHttp(port, "NOT_AN_HTTP_REQUEST\r\n\r\n")), 400);
  // Oversized headers -> 431
  CHECK_EQ(parseStatusCode(sendRawHttp(port, "GET / HTTP/1.1\r\nX-Big: " + std::string(3000, 'z') + "\r\n\r\n")), 431);
  // Oversized Content-Length -> 413 immediately (no huge allocation)
  CHECK_EQ(parseStatusCode(sendRawHttp(port, "POST / HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 50000000\r\n\r\n")), 413);
  // Truncated / slow client times out cleanly without hanging the server.
  CHECK_EQ(parseStatusCode(sendRawHttp(port, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n", 4000)), 408);

  // Concurrent burst (14 > maxWorkers=8, slow 300ms > workerWaitMs=40ms):
  // workers up to cap succeed, overflow waits briefly then gets 503 cleanly.
  std::atomic<int> got200{0}, got503{0};
  std::vector<std::thread> clients;
  for (int i = 0; i < 14; ++i) {
    clients.emplace_back([&, port]() {
      const int code = parseStatusCode(sendRawHttp(port, "GET /slow HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n"));
      if (code == 200) ++got200;
      else if (code == 503) ++got503;
    });
  }
  for (auto& th : clients) th.join();
  CHECK(got200.load() >= 4);
  CHECK(got503.load() >= 1);

  // Server still healthy after abuse.
  CHECK_EQ(parseStatusCode(sendRawHttp(port, "GET /ok HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n")), 200);
  srv.stop();
  CHECK(!srv.running());
}

TEST(web, server_e2e_patches_and_port_conflict) {
  const std::string root = freshDir("e2e");
  const std::string dataDir = joinPath(root, "data");
  const std::string factoryDir = joinPath(root, "factory");
  const std::string patchDir = joinPath(dataDir, "Patches");
  fs::create_directories(patchDir);
  fs::create_directories(joinPath(factoryDir, "Patches"));

  // Seed one factory patch.
  Patch fac = makeNewPatch();
  fac.setName("01 Factory Pad");
  PatchMeta fm;
  fm.id = newPatchId();
  fm.category = "PAD";
  fm.tags = {"warm"};
  fm.factory = true;
  CHECK(savePatchFileWithMeta(joinPath(patchDir, "01_factory_pad.json"), fac, fm));
  CHECK(savePatchFileWithMeta(joinPath(factoryDir, "Patches/01_factory_pad.json"), fac, fm));

  Engine eng;
  eng.prepare(48000.0);
  ui::Synth synth(eng);
  synth.setFactoryDir(factoryDir);
  synth.scanData(dataDir);
  synth.setSettingsDir(dataDir);
  CHECK(synth.selectPatch(0));

  platform::WebServerConfig cfg;
  cfg.paths.dataDir = dataDir;
  cfg.paths.factoryDir = factoryDir;
  cfg.paths.webDir = std::string(OG_SOURCE_DIR) + "/assets/web";
  cfg.fontDir = std::string(OG_SOURCE_DIR) + "/assets/fonts";
  cfg.langDir = std::string(OG_SOURCE_DIR) + "/lang";
  cfg.bindAddr = "127.0.0.1";
  cfg.port = 0;  // ephemeral port
  cfg.fixedPinForTest = "482915";

  platform::WebServer web;
  std::string err;
  CHECK(web.start(cfg, &err));
  const int port = web.boundPort();
  CHECK(port > 1024);

  // Port conflict test (Q2): starting a second server on the exact same port must fail clearly.
  {
    platform::WebServer clash;
    platform::WebServerConfig c2 = cfg;
    c2.port = port;
    std::string clashErr;
    CHECK(!clash.start(c2, &clashErr));
    CHECK(clashErr.find(std::to_string(port)) != std::string::npos);
  }

  // Pump UI thread in background during HTTP requests.
  std::atomic<bool> pumping{true};
  std::thread uiPump([&]() {
    const auto t0 = std::chrono::steady_clock::now();
    while (pumping.load()) {
      synth.pollLoad();
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      web.pumpUi(synth, ms, 12, 0.25f, 0.25f);
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(30));

  const std::string host = "127.0.0.1:" + std::to_string(port);
  auto req = [&](const std::string& method, const std::string& path, const std::string& cookie = "",
                 const std::string& body = "", const std::string& customHost = "") {
    std::string r = method + " " + path + " HTTP/1.1\r\n";
    r += "Host: " + (customHost.empty() ? host : customHost) + "\r\n";
    r += "User-Agent: Mozilla/5.0 (iPhone) Safari/604.1\r\n";
    if (!cookie.empty()) r += "Cookie: og_session=" + cookie + "\r\n";
    if (method == "POST" || method == "DELETE") {
      r += "X-OG-Web: 1\r\n";
      r += "Content-Type: application/json\r\n";
      r += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    }
    r += "\r\n" + body;
    return sendRawHttp(port, r);
  };

  // Static HTML + security headers; DNS rebinding blocked; favicon=204; CJK OTF not served.
  const std::string idx = req("GET", "/");
  CHECK_EQ(parseStatusCode(idx), 200);
  CHECK(idx.find("Content-Security-Policy:") != std::string::npos);
  CHECK(idx.find("X-Frame-Options: DENY") != std::string::npos);
  CHECK_EQ(parseStatusCode(req("GET", "/favicon.ico")), 204);
  CHECK_EQ(parseStatusCode(req("GET", "/fonts/NotoSansJP-Regular.otf")), 404);
  CHECK_EQ(parseStatusCode(req("GET", "/fonts/JetBrainsMono-Regular.ttf")), 200);
  CHECK_EQ(parseStatusCode(req("GET", "/", "", "", "evil.example:8910")), 403);

  // Unauthenticated API blocked.
  CHECK_EQ(parseStatusCode(req("GET", "/api/patches")), 401);

  // Brute force PIN: 5 failures -> 401, 6th -> 429 Retry-After.
  for (int i = 0; i < 5; ++i) {
    CHECK_EQ(parseStatusCode(req("POST", "/api/auth/login", "", "{\"pin\":\"000000\"}")), 401);
  }
  const std::string locked = req("POST", "/api/auth/login", "", "{\"pin\":\"482915\"}");
  CHECK_EQ(parseStatusCode(locked), 429);
  CHECK(locked.find("Retry-After:") != std::string::npos);

  // Regenerate PIN resets limiter; login succeeds and issues HttpOnly + SameSite=Strict cookie.
  const std::string newPin = web.regeneratePin();
  const std::string loginResp = req("POST", "/api/auth/login", "", "{\"pin\":\"" + newPin + "\"}");
  CHECK_EQ(parseStatusCode(loginResp), 200);
  CHECK(loginResp.find("HttpOnly") != std::string::npos);
  CHECK(loginResp.find("SameSite=Strict") != std::string::npos);
  const std::string cookie = extractCookie(loginResp, "og_session");
  CHECK_EQ(cookie.size(), size_t{64});

  // Dynamic thumbnail discovery: starts hasThumb=false, then detects newly rendered PNG within ~1s.
  {
    const json p0 = RESPONSE_JSON(responseBody(req("GET", "/api/patches", cookie)));
    CHECK(!p0["patches"][0].value("hasThumb", true));
    // v0.99.15: categories array includes ORGAN, STRINGS, WIND, DRUM (14 total; SPLIT is a tag).
    REQUIRE(p0.contains("categories") && p0["categories"].is_array());
    CHECK_EQ(p0["categories"].size(), size_t{14});
    auto hasCat = [&](const char* name) {
      for (const auto& c : p0["categories"])
        if (c.is_string() && c.get<std::string>() == name) return true;
      return false;
    };
    CHECK(hasCat("ORGAN") && hasCat("STRINGS") && hasCat("WIND") && hasCat("DRUM"));
    CHECK(!hasCat("SPLIT"));
    const std::string thumbPath = thumbnailPath(dataDir, joinPath(patchDir, "01_factory_pad.json"));
    writeFile(thumbPath, "\x89PNG\r\n\x1a\nfake");
    bool detected = false;
    const auto thumbEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
    while (std::chrono::steady_clock::now() < thumbEnd) {
      std::this_thread::sleep_for(std::chrono::milliseconds(40));
      const json pj = RESPONSE_JSON(responseBody(req("GET", "/api/patches", cookie)));
      if (pj["patches"][0].value("hasThumb", false)) {
        detected = true;
        break;
      }
    }
    CHECK(detected);
    const std::string tResp = req("GET", "/api/patches/0/thumb.png", cookie);
    CHECK_EQ(parseStatusCode(tResp), 200);
    CHECK(tResp.find("Cache-Control: private, max-age=3600") != std::string::npos);
  }

  // Duplicate factory patch via app/patch_manage.
  const std::string dupResp = req("POST", "/api/patches/0/duplicate", cookie, "{}");
  CHECK_EQ(parseStatusCode(dupResp), 200);
  const json dupJ = RESPONSE_JSON(responseBody(dupResp));
  CHECK(dupJ.value("ok", false));
  const int dupIdx = dupJ.value("index", -1);
  CHECK(dupIdx >= 0);
  const std::string dupFile = dupJ.value("file", std::string());  // v0.99.29 (R4)
  CHECK(!dupFile.empty());
  const std::string facFile =
      RESPONSE_JSON(responseBody(req("GET", "/api/patches", cookie)))["patches"][0].value("file", std::string());

  // Update duplicated user patch metadata with Japanese name & author.
  const std::string metaResp = req("POST", "/api/patches/" + std::to_string(dupIdx) + "/meta", cookie,
                                   "{\"name\":\"夕焼けの硝子パッド\",\"category\":\"BELL\",\"tags\":[\"glass\"],\"author\":\"作者\",\"file\":\"" + dupFile + "\"}");
  CHECK_EQ(parseStatusCode(metaResp), 200);

  // Factory patch delete & meta update must be rejected with 403.
  CHECK_EQ(parseStatusCode(req("DELETE", "/api/patches/0?file=" + facFile, cookie, "")), 403);
  CHECK_EQ(parseStatusCode(req("POST", "/api/patches/0/meta", cookie, "{\"name\":\"Bad\",\"category\":\"PAD\",\"tags\":[],\"file\":\"" + facFile + "\"}")), 403);

  // Download JSON has sandbox CSP + nosniff.
  const std::string dlResp = req("GET", "/api/patches/" + std::to_string(dupIdx) + "/download", cookie);
  CHECK_EQ(parseStatusCode(dlResp), 200);
  CHECK(dlResp.find("Content-Security-Policy: sandbox") != std::string::npos);
  CHECK(dlResp.find("X-Content-Type-Options: nosniff") != std::string::npos);

  // Delete user patch moves it to Trash/Patches/ (via app/patch_manage::deletePatchFile).
  CHECK_EQ(parseStatusCode(req("DELETE", "/api/patches/" + std::to_string(dupIdx) + "?file=" + dupFile, cookie, "")), 200);
  int trashedCount = 0;
  for (const auto& e : fs::directory_iterator(joinPath(dataDir, "Trash/Patches"))) {
    if (e.is_regular_file()) ++trashedCount;
  }
  CHECK_EQ(trashedCount, 1);

  // Save As with two different Japanese-only names creates patch.json and patch_2.json without collision.
  CHECK_EQ(parseStatusCode(req("POST", "/api/patches/save", cookie,
                               "{\"name\":\"夕焼け\",\"category\":\"PAD\",\"tags\":[],\"author\":\"作者\",\"overwrite\":false}")),
           200);
  CHECK_EQ(parseStatusCode(req("POST", "/api/patches/save", cookie,
                               "{\"name\":\"風鈴\",\"category\":\"BELL\",\"tags\":[],\"author\":\"作者\",\"overwrite\":false}")),
           200);
  CHECK(fs::is_regular_file(joinPath(patchDir, "patch.json")));
  CHECK(fs::is_regular_file(joinPath(patchDir, "patch_2.json")));

  // Revoke all invalidates the cookie immediately.
  CHECK_EQ(web.revokeAllSessions(), 1);
  CHECK_EQ(parseStatusCode(req("GET", "/api/patches", cookie)), 401);

  pumping.store(false);
  uiPump.join();
  web.stop();
}

TEST(web, settings_and_set_info_web_ui) {
  // Settings defaults & clamping (port must be > 1024).
  Settings s;
  CHECK(!s.device.webEnabled);
  CHECK_EQ(s.device.webPort, 8910);
  s.device.webEnabled = true;
  s.device.webPort = 80;  // privileged port -> clamped back to 8910
  sanitize(s.device);
  CHECK_EQ(s.device.webPort, 8910);
  s.device.webPort = 8920;
  const std::string dumped = settingsToJson(s);
  Settings s2;
  CHECK(settingsFromJson(dumped, s2).ok);
  CHECK(s2.device.webEnabled);
  CHECK_EQ(s2.device.webPort, 8920);

  // SET screen keeps 8 pages (Q4 = Option B); INFO softkey 2 opens WEB view with QR & PIN.
  CHECK_EQ(static_cast<int>(ui::SetScreen::kPages), 8);
  ui::Fonts fonts;
  CHECK(fonts.load(ui::findFontDir("", "")));
  ui::setLanguage(std::string(OG_SOURCE_DIR) + "/lang", "ja");
  Engine eng;
  eng.prepare(48000.0);
  ui::Synth synth(eng);
  ui::PlayScreen play(fonts, &synth);
  ui::PlatformInfo plat;
  plat.webRunning = true;
  plat.webPort = 8910;
  plat.webUrl = "http://192.168.1.46:8910";
  plat.webMdnsUrl = "http://cardputerzero.local:8910";
  plat.webPin = "482915";
  plat.webRemembered = 2;
  plat.webActive = 1;
  plat.webLatestClient = "Safari (iPhone)";
  plat.webVersion = 1;

  ui::SetScreen set(fonts, &synth, &play, &plat);
  ui::Canvas canvas;
  // Navigate to INFO page (index 7) via 7 down presses, open WEB via softkey 1.
  for (int i = 0; i < 7; ++i) set.handle(ui::KeyAction{ui::KeyAction::Press, ui::Key::X, 0}, i * 10.0);
  CHECK_EQ(set.state().page, static_cast<int>(ui::SetScreen::Info));
  CHECK(set.softKeys()[1].label == std::string("WEB"));
  set.softKey(1, ui::KeyAction{ui::KeyAction::Press, ui::Key::K5, 0}, 100.0);
  CHECK(set.state().webView);
  set.draw(canvas, 110.0);
  // Softkey 1 = NEW PIN, softkey 2 = REVOKE.
  set.softKey(1, ui::KeyAction{ui::KeyAction::Press, ui::Key::K5, 0}, 120.0);
  CHECK(set.takeWebNewPinRequest());
  set.softKey(2, ui::KeyAction{ui::KeyAction::Press, ui::Key::K6, 0}, 130.0);
  CHECK(set.takeWebRevokeRequest());
  // Error state renders cleanly too.
  plat.webRunning = false;
  plat.webError = "Port 8910 is already in use";
  ++plat.webVersion;
  set.draw(canvas, 140.0);
}
