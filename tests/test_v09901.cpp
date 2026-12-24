// v0.99.0.1 (SPEC 13, 19): Web Editor FILES backend tests:
// - Streaming .part uploads (valid WAV, corrupt WAV rejection, partial disconnect cleanup)
// - Size caps (WAV 64 MiB, image/card 16 MiB, JSON 1 MiB) and 32 MiB free-space reserve
// - Download with sandbox CSP + nosniff + HTTP Range (206 Partial Content / 416)
// - Peaks API, material rename (rewriting user patch references & Synth live source),
//   delete, and device SMP dirty notification
// - Factory seed & factory-used material protection, Screenshots/ & Backup/ download-only
// - Trash/Patches/ restore and permanent delete
// - Patch card PNG upload -> device IMPORT (same as PATCH > CARD > IMPORT)
// - Tapes/ subfolders, tape sets, pagination, and shared Cache/material_index.tsv
#include <atomic>
#include <chrono>
#include <cmath>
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

#include <stb/stb_image_write.h>

#include "core/engine.h"
#include "core/patch.h"
#include "file_util.h"
#include "material.h"
#include "patch_card.h"
#include "patch_json.h"
#include "patch_manage.h"
#include "patch_meta.h"
#include "paths.h"
#include "synth.h"
#include "tapeset.h"
#include "test.h"
#include "wav.h"
#include "web_server.h"
#include "response_json.h"

using namespace og;
using json = nlohmann::json;

namespace {

namespace fs = std::filesystem;

std::string freshDir(const char* name) {
  const fs::path p = fs::path(OG_TEST_TMP_DIR) / ("v09901_" + std::string(name));
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p, ec);
  return p.string();
}

void writeFileBytes(const fs::path& p, const std::string& content) {
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  std::ofstream f(p, std::ios::binary);
  CHECK(static_cast<bool>(f));
  f.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::string readFileBytes(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return "";
  return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

std::string makeSineWavBytes(const std::string& tmpPath, int frames = 4800, int sr = 48000) {
  std::vector<float> s(static_cast<size_t>(frames));
  for (int i = 0; i < frames; ++i) {
    s[static_cast<size_t>(i)] = 0.5f * std::sin(2.0f * 3.14159265f * 440.0f * i / sr);
  }
  CHECK(og::writeWavMono(tmpPath, s, sr, og::WavFormat::Pcm16));
  return readFileBytes(tmpPath);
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
  // Handle optional "HTTP/1.1 100 Continue\r\n\r\n" prefix.
  size_t pos = 0;
  while (resp.compare(pos, 12, "HTTP/1.1 100") == 0) {
    const size_t sep = resp.find("\r\n\r\n", pos);
    if (sep == std::string::npos) return 0;
    pos = sep + 4;
  }
  const size_t sp = resp.find(' ', pos);
  if (sp == std::string::npos) return 0;
  return std::atoi(resp.c_str() + sp + 1);
}

std::string stripContinue(const std::string& resp) {
  size_t pos = 0;
  while (resp.compare(pos, 12, "HTTP/1.1 100") == 0) {
    const size_t sep = resp.find("\r\n\r\n", pos);
    if (sep == std::string::npos) break;
    pos = sep + 4;
  }
  return resp.substr(pos);
}

std::string parseHttpBody(const std::string& resp) {
  const std::string clean = stripContinue(resp);
  const size_t sep = clean.find("\r\n\r\n");
  return sep == std::string::npos ? "" : clean.substr(sep + 4);
}

std::string extractCookie(const std::string& resp) {
  const size_t p = resp.find("Set-Cookie: og_session=");
  if (p == std::string::npos) return "";
  const size_t valStart = p + 12;
  const size_t semi = resp.find(';', valStart);
  return semi == std::string::npos ? "" : resp.substr(valStart, semi - valStart);
}

bool hasAnyPartFile(const fs::path& dir) {
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) return false;
  for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string n = it->path().filename().string();
    if (n.size() > 5 && n.compare(n.size() - 5, 5, ".part") == 0) return true;
  }
  return false;
}

struct TestServerFixture {
  std::string root;
  std::string dataDir;
  std::string factoryDir;
  og::Engine engine;
  std::unique_ptr<og::ui::Synth> synth;
  og::platform::WebServer web;
  int port = 0;
  std::string cookie;
  std::atomic<bool> pumping{false};
  std::thread uiPump;
  std::atomic<int> wakes{0};  // v0.99.9.2: WebServerConfig::uiWake calls

  void start(const char* name, uint64_t reserveFreeBytes = 32ULL * 1024 * 1024) {
    og::forgetMaterialIndex();
    root = freshDir(name);
    dataDir = joinPath(root, "data");
    factoryDir = joinPath(root, "factory");
    std::error_code ec;
    for (const char* d : {"Patches", "Samples", "Tapes", "Tables", "Images", "Cards", "Screenshots", "Backup",
                          "Trash/Patches"}) {
      fs::create_directories(fs::path(dataDir) / d, ec);
    }
    fs::create_directories(fs::path(factoryDir) / "Samples", ec);
    fs::create_directories(fs::path(factoryDir) / "Patches", ec);

    // Seed a factory sample and a factory patch referencing it.
    const std::string facWav = makeSineWavBytes(joinPath(root, "seed_fac.wav"), 2400);
    writeFileBytes(fs::path(dataDir) / "Samples" / "fac_ep.wav", facWav);
    writeFileBytes(fs::path(factoryDir) / "Samples" / "fac_ep.wav", facWav);

    Patch fp = makeNewPatch();
    fp.setName("Factory Seed");
    std::strncpy(fp.samples[0].source.data(), "Samples/fac_ep.wav", kWaveSourceMax - 1);
    PatchMeta fm;
    fm.id = "fac-seed-001";
    fm.factory = true;
    fm.category = "KEYS";
    CHECK(savePatchFileWithMeta(joinPath(dataDir, "Patches/01_Factory_Seed.json"), fp, fm));
    CHECK(savePatchFileWithMeta(joinPath(factoryDir, "Patches/01_Factory_Seed.json"), fp, fm));

    // Seed a user sample + user patch referencing it.
    const std::string usrWav = makeSineWavBytes(joinPath(root, "seed_usr.wav"), 4800);
    writeFileBytes(fs::path(dataDir) / "Samples" / "my_loop.wav", usrWav);
    Patch up = makeNewPatch();
    up.setName("User Loop");
    std::strncpy(up.samples[0].source.data(), "Samples/my_loop.wav", kWaveSourceMax - 1);
    PatchMeta um;
    um.id = "usr-loop-001";
    um.factory = false;
    um.category = "PAD";
    CHECK(savePatchFileWithMeta(joinPath(dataDir, "Patches/user_loop.json"), up, um));

    // Seed Screenshots/ and Backup/ files (download-only).
    const std::string fakePng = std::string("\x89PNG\r\n\x1a\n", 8) + "SHOTDATA";
    writeFileBytes(fs::path(dataDir) / "Screenshots" / "shot_001.png", fakePng);
    writeFileBytes(fs::path(dataDir) / "Backup" / "settings_20261205_1200.json", "{\"ok\":true}");
    writeFileBytes(fs::path(dataDir) / "Backup" / "reset_20261205_1200" / "Patches" / "old.json", "{\"name\":\"Old\"}");

    engine.prepare(48000.0);
    synth = std::make_unique<og::ui::Synth>(engine);
    synth->scanPatches(joinPath(dataDir, "Patches"), dataDir);
    synth->selectPatch(1);  // load user_loop.json

    og::platform::WebServerConfig cfg;
    cfg.paths.dataDir = dataDir;
    cfg.paths.factoryDir = factoryDir;
    cfg.paths.webDir = std::string(OG_SOURCE_DIR) + "/assets/web";
    cfg.langDir = std::string(OG_SOURCE_DIR) + "/lang";
    cfg.bindAddr = "127.0.0.1";
    cfg.port = 0;
    cfg.fixedPinForTest = "246810";
    cfg.reserveFreeBytes = reserveFreeBytes;
    cfg.uiWake = [this] { wakes.fetch_add(1); };
    std::string err;
    CHECK(web.start(cfg, &err));
    port = web.boundPort();
    CHECK(port > 0);

    pumping.store(true);
    uiPump = std::thread([this]() {
      double t = 0.0;
      while (pumping.load()) {
        synth->pollLoad();
        web.pumpUi(*synth, t, 12, 0.1f, 0.1f);
        t += 16.0;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(30));

    const std::string loginResp = httpReq("POST", "/api/auth/login", "", "{\"pin\":\"246810\"}");
    CHECK_EQ(parseStatusCode(loginResp), 200);
    cookie = extractCookie(loginResp);
    CHECK(!cookie.empty());
  }

  void stop() {
    pumping.store(false);
    if (uiPump.joinable()) uiPump.join();
    web.stop();
  }

  ~TestServerFixture() { stop(); }

  std::string httpReq(const std::string& method, const std::string& target, const std::string& ck,
                      const std::string& body = "", const std::string& extraHeaders = "",
                      const std::string& contentType = "application/json") const {
    std::string r = method + " " + target + " HTTP/1.1\r\n";
    r += "Host: 127.0.0.1:" + std::to_string(port) + "\r\n";
    r += "Origin: http://127.0.0.1:" + std::to_string(port) + "\r\n";
    r += "X-OG-Web: 1\r\n";
    if (!ck.empty()) r += "Cookie: " + ck + "\r\n";
    if (!extraHeaders.empty()) r += extraHeaders;
    if (!body.empty() || method == "POST") {
      r += "Content-Type: " + contentType + "\r\n";
      r += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    }
    r += "Connection: close\r\n\r\n";
    r += body;
    return sendRawHttp(port, r);
  }
};

}  // namespace

TEST(web_files, streaming_upload_download_range_peaks_and_cleanup) {
  TestServerFixture fx;
  fx.start("stream");

  const std::string wavBytes = makeSineWavBytes(joinPath(fx.root, "upload_src.wav"), 9600);
  // Upload valid WAV with Expect: 100-continue.
  const std::string upResp =
      fx.httpReq("POST", "/api/files/upload?folder=Samples&name=REC_001.wav", fx.cookie, wavBytes,
                 "Expect: 100-continue\r\n", "application/octet-stream");
  CHECK_EQ(parseStatusCode(upResp), 200);
  const json uj = RESPONSE_JSON(parseHttpBody(upResp));
  CHECK(uj["ok"].get<bool>());
  CHECK(uj["path"].get<std::string>() == "Samples/REC_001.wav");
  CHECK_EQ(uj["sampleRate"].get<int>(), 48000);
  CHECK_EQ(uj["channels"].get<int>(), 1);
  CHECK(fx.web.takeFilesDirty());
  CHECK(!fx.web.takeFilesDirty());  // cleared after take
  CHECK(!hasAnyPartFile(fx.dataDir));
  CHECK(fs::is_regular_file(og::materialIndexPath(fx.dataDir, "Samples")));

  // Duplicate upload without overwrite -> 409 exists.
  const std::string dupResp = fx.httpReq("POST", "/api/files/upload?folder=Samples&name=rec_001.wav", fx.cookie,
                                         wavBytes, "", "application/octet-stream");
  CHECK_EQ(parseStatusCode(dupResp), 409);
  CHECK(RESPONSE_JSON(parseHttpBody(dupResp))["exists"].get<bool>());

  // Download full file: matches byte-for-byte with sandbox CSP & nosniff & Accept-Ranges.
  const std::string dlResp = fx.httpReq("GET", "/api/files/download?path=Samples/REC_001.wav", fx.cookie);
  CHECK_EQ(parseStatusCode(dlResp), 200);
  CHECK(dlResp.find("Content-Security-Policy: sandbox") != std::string::npos);
  CHECK(dlResp.find("X-Content-Type-Options: nosniff") != std::string::npos);
  CHECK(dlResp.find("Accept-Ranges: bytes") != std::string::npos);
  CHECK(parseHttpBody(dlResp) == wavBytes);

  // HTTP Range request (206 Partial Content for iOS Safari <audio>).
  const std::string rangeResp = fx.httpReq("GET", "/api/files/download?path=Samples/REC_001.wav&inline=1", fx.cookie,
                                           "", "Range: bytes=0-43\r\n");
  CHECK_EQ(parseStatusCode(rangeResp), 206);
  CHECK(rangeResp.find("Content-Range: bytes 0-43/" + std::to_string(wavBytes.size())) != std::string::npos);
  CHECK(parseHttpBody(rangeResp) == wavBytes.substr(0, 44));

  // Unsatisfiable range -> 416.
  const std::string badRange = fx.httpReq("GET", "/api/files/download?path=Samples/REC_001.wav&inline=1", fx.cookie,
                                          "", "Range: bytes=9999999-10000000\r\n");
  CHECK_EQ(parseStatusCode(badRange), 416);

  // Waveform peaks API.
  const std::string pkResp = fx.httpReq("GET", "/api/files/peaks?path=Samples/REC_001.wav&cols=64", fx.cookie);
  CHECK_EQ(parseStatusCode(pkResp), 200);
  const json pj = RESPONSE_JSON(parseHttpBody(pkResp));
  CHECK(pj["ok"].get<bool>());
  CHECK_EQ(pj["peaks"].size(), size_t(64));

  // Corrupt WAV rejected (400) and leaves no .part or destination file.
  const std::string badWavResp = fx.httpReq("POST", "/api/files/upload?folder=Samples&name=fake.wav", fx.cookie,
                                            "not a wav file at all", "", "application/octet-stream");
  CHECK_EQ(parseStatusCode(badWavResp), 400);
  CHECK(!fs::exists(fs::path(fx.dataDir) / "Samples" / "fake.wav"));
  CHECK(!hasAnyPartFile(fx.dataDir));

  // Partial upload disconnect cleans up .part file immediately.
  {
    TestSock s = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(s != kBadSock);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(fx.port));
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    CHECK_EQ(connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof addr), 0);
    std::string req =
        "POST /api/files/upload?folder=Samples&name=aborted.wav HTTP/1.1\r\n"
        "Host: 127.0.0.1:" + std::to_string(fx.port) + "\r\n"
        "Origin: http://127.0.0.1:" + std::to_string(fx.port) + "\r\n"
        "X-OG-Web: 1\r\n"
        "Cookie: " + fx.cookie + "\r\n"
        "Content-Type: application/octet-stream\r\n"
        "Content-Length: 500000\r\n\r\n"
        "RIFFpartialdata";
    send(s, req.data(), static_cast<int>(req.size()), 0);
    closeTestSock(s);
    const auto cleanEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
    while (hasAnyPartFile(fx.dataDir) && std::chrono::steady_clock::now() < cleanEnd) {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    CHECK(!fs::exists(fs::path(fx.dataDir) / "Samples" / "aborted.wav"));
    CHECK(!hasAnyPartFile(fx.dataDir));
  }
}

// v0.99.9.2: a reply sent before the request body was read (409 exists, 413)
// reached the client only sometimes: the server closed with the body unread,
// TCP reset the connection and the reply was lost (an empty response). Now
// the rest of the body is read and dropped first.
TEST(web_files, early_replies_arrive_whole_with_the_body_unread) {
  TestServerFixture fx;
  fx.start("early");
  const std::string wavBytes = makeSineWavBytes(joinPath(fx.root, "early_src.wav"), 4800);
  CHECK_EQ(parseStatusCode(fx.httpReq("POST", "/api/files/upload?folder=Samples&name=E_001.wav", fx.cookie, wavBytes,
                                      "", "application/octet-stream")),
           200);

  // The same name again, with 4 MiB the server never reads: 409 and its body, every time.
  const std::string big(4u * 1024u * 1024u, 'x');
  for (int i = 0; i < 5; ++i) {
    const std::string r = fx.httpReq("POST", "/api/files/upload?folder=Samples&name=e_001.wav", fx.cookie, big, "",
                                     "application/octet-stream");
    CHECK_EQ(parseStatusCode(r), 409);
    CHECK(RESPONSE_JSON(parseHttpBody(r))["exists"].get<bool>());
  }

  // Over a folder's limit (Tapes: 1 MiB), the body sent in full: 413 and its body.
  const std::string tooBig(1024u * 1024u + 1u, ' ');
  const std::string t = fx.httpReq("POST", "/api/files/upload?folder=Tapes&name=huge.json", fx.cookie, tooBig, "",
                                   "application/octet-stream");
  CHECK_EQ(parseStatusCode(t), 413);
  CHECK(!RESPONSE_JSON(parseHttpBody(t))["ok"].get<bool>());

  // A JSON request over the 1 MiB API limit (the buffered path): 413 and its body.
  const std::string j = fx.httpReq("POST", "/api/auth/login", "", std::string(2u * 1024u * 1024u, ' '));
  CHECK_EQ(parseStatusCode(j), 413);
  CHECK(!RESPONSE_JSON(parseHttpBody(j))["ok"].get<bool>());

  // The server still answers after all that.
  CHECK_EQ(parseStatusCode(fx.httpReq("GET", "/api/hello", fx.cookie)), 200);
  CHECK(!hasAnyPartFile(fx.dataDir));
}

// v0.99.9.2: a command for the UI thread wakes the program's frame wait.
TEST(web_files, a_ui_command_wakes_the_frame_wait) {
  TestServerFixture fx;
  fx.start("wake");
  const int before = fx.wakes.load();
  CHECK_EQ(parseStatusCode(fx.httpReq("GET", "/api/hello", fx.cookie)), 200);
  CHECK_EQ(fx.wakes.load(), before);  // answered on the HTTP thread: no wake
  CHECK_EQ(parseStatusCode(fx.httpReq("POST", "/api/patches/0/audition", fx.cookie, "{}")), 200);
  CHECK(fx.wakes.load() > before);
}

TEST(web_files, limits_factory_protection_readonly_and_traversal) {
  TestServerFixture fx;
  fx.start("security");

  // Size caps rejected before reading body (413): WAV > 64 MiB, image > 16 MiB, JSON > 1 MiB.
  auto declaredUpload = [&](const std::string& target, uint64_t declaredLen) {
    std::string r = "POST " + target + " HTTP/1.1\r\n"
                    "Host: 127.0.0.1:" + std::to_string(fx.port) + "\r\n"
                    "Origin: http://127.0.0.1:" + std::to_string(fx.port) + "\r\n"
                    "X-OG-Web: 1\r\n"
                    "Cookie: " + fx.cookie + "\r\n"
                    "Content-Type: application/octet-stream\r\n"
                    "Content-Length: " + std::to_string(declaredLen) + "\r\n"
                    "Connection: close\r\n\r\n";
    return parseStatusCode(sendRawHttp(fx.port, r, 1500));
  };
  CHECK_EQ(declaredUpload("/api/files/upload?folder=Samples&name=huge.wav", 64ULL * 1024 * 1024 + 1), 413);
  CHECK_EQ(declaredUpload("/api/files/upload?folder=Images&name=huge.png", 16ULL * 1024 * 1024 + 1), 413);
  CHECK_EQ(declaredUpload("/api/files/upload?folder=Cards&name=huge.png", 16ULL * 1024 * 1024 + 1), 413);
  CHECK_EQ(declaredUpload("/api/files/upload?folder=Tapes&name=huge.json", 1ULL * 1024 * 1024 + 1), 413);

  // Factory file cannot be overwritten, renamed, or deleted (403).
  const std::string wavBytes = makeSineWavBytes(joinPath(fx.root, "small.wav"), 1200);
  CHECK_EQ(parseStatusCode(fx.httpReq("POST", "/api/files/upload?folder=Samples&name=fac_ep.wav&overwrite=1",
                                      fx.cookie, wavBytes, "", "application/octet-stream")),
           403);
  CHECK_EQ(parseStatusCode(fx.httpReq("POST", "/api/files/rename", fx.cookie,
                                      "{\"path\":\"Samples/fac_ep.wav\",\"newName\":\"hacked\"}")),
           403);
  CHECK_EQ(parseStatusCode(fx.httpReq("DELETE", "/api/files?path=Samples/fac_ep.wav", fx.cookie)), 403);

  // Screenshots/ and Backup/ are download-only: list & download work, upload/rename/delete -> 403.
  const std::string shotsList = fx.httpReq("GET", "/api/files?folder=Screenshots", fx.cookie);
  CHECK_EQ(parseStatusCode(shotsList), 200);
  const json sj = RESPONSE_JSON(parseHttpBody(shotsList));
  CHECK(sj["readOnly"].get<bool>());
  CHECK(!sj["uploadAllowed"].get<bool>());
  CHECK_EQ(sj["files"].size(), size_t(1));
  CHECK_EQ(parseStatusCode(fx.httpReq("GET", "/api/files/download?path=Screenshots/shot_001.png", fx.cookie)), 200);
  CHECK_EQ(parseStatusCode(fx.httpReq("DELETE", "/api/files?path=Screenshots/shot_001.png", fx.cookie)), 403);
  CHECK_EQ(parseStatusCode(fx.httpReq("POST", "/api/files/upload?folder=Screenshots&name=x.png", fx.cookie, "abc", "",
                                      "application/octet-stream")),
           403);

  const std::string bakList = fx.httpReq("GET", "/api/files?folder=Backup", fx.cookie);
  CHECK_EQ(parseStatusCode(bakList), 200);
  const json bj = RESPONSE_JSON(parseHttpBody(bakList));
  CHECK(bj["readOnly"].get<bool>());
  CHECK_EQ(bj["files"].size(), size_t(2));
  CHECK_EQ(parseStatusCode(fx.httpReq("GET", "/api/files/download?path=Backup/settings_20261205_1200.json", fx.cookie)),
           200);
  CHECK_EQ(parseStatusCode(fx.httpReq("GET", "/api/files/download?path=Backup/reset_20261205_1200/Patches/old.json",
                                      fx.cookie)),
           200);
  CHECK_EQ(parseStatusCode(fx.httpReq("DELETE", "/api/files?path=Backup/settings_20261205_1200.json", fx.cookie)), 403);
  CHECK_EQ(parseStatusCode(fx.httpReq("POST", "/api/files/upload?folder=Backup&name=x.json", fx.cookie, "{}", "",
                                      "application/octet-stream")),
           403);

  // Path traversal & >127-byte material path rejected (v0.99.8: was 63).
  CHECK_EQ(parseStatusCode(fx.httpReq("GET", "/api/files/download?path=../settings.json", fx.cookie)), 403);
  CHECK_EQ(parseStatusCode(fx.httpReq("GET", "/api/files/download?path=Samples/%2e%2e/settings.json", fx.cookie)), 403);
  const std::string longName = std::string(120, 'a') + ".wav";
  CHECK_EQ(parseStatusCode(fx.httpReq("POST", "/api/files/upload?folder=Samples&name=" + longName, fx.cookie, wavBytes,
                                      "", "application/octet-stream")),
           400);

  // Free space reserve check (507 Insufficient Storage).
  TestServerFixture fxLow;
  fxLow.start("lowspace", UINT64_MAX / 2);
  CHECK_EQ(parseStatusCode(fxLow.httpReq("POST", "/api/files/upload?folder=Samples&name=no_room.wav", fxLow.cookie,
                                         wavBytes, "", "application/octet-stream")),
           507);
}

TEST(web_files, rename_rewrites_patches_delete_trash_restore_and_card_import) {
  TestServerFixture fx;
  fx.start("ops");

  // Rename user sample -> rewrites user_loop.json and live Synth patch source + marks SMP dirty.
  const std::string renResp = fx.httpReq("POST", "/api/files/rename", fx.cookie,
                                         "{\"path\":\"Samples/my_loop.wav\",\"newName\":\"my_loop2\"}");
  CHECK_EQ(parseStatusCode(renResp), 200);
  const json rj = RESPONSE_JSON(parseHttpBody(renResp));
  CHECK(rj.value("ok", false));
  CHECK(rj.value("path", std::string()) == "Samples/my_loop2.wav");
  CHECK_EQ(rj.value("rewritten", -1), 1);
  CHECK(fx.web.takeFilesDirty());
  CHECK(fs::is_regular_file(fs::path(fx.dataDir) / "Samples" / "my_loop2.wav"));
  CHECK(!fs::exists(fs::path(fx.dataDir) / "Samples" / "my_loop.wav"));

  Patch reloaded;
  PatchMeta reloadedMeta;
  CHECK(loadPatchFileWithMeta(joinPath(fx.dataDir, "Patches/user_loop.json"), reloaded, reloadedMeta).ok);
  CHECK(std::string(reloaded.samples[0].source.data()) == "Samples/my_loop2.wav");
  CHECK(std::string(fx.synth->patch().samples[0].source.data()) == "Samples/my_loop2.wav");

  // Delete user sample -> gone from disk & listing, marks SMP dirty.
  CHECK_EQ(parseStatusCode(fx.httpReq("DELETE", "/api/files?path=Samples/my_loop2.wav", fx.cookie)), 200);
  CHECK(!fs::exists(fs::path(fx.dataDir) / "Samples" / "my_loop2.wav"));
  CHECK(fx.web.takeFilesDirty());

  // Delete user patch -> appears in Trash -> Restore back to Patches/.
  const std::string delPatchResp = fx.httpReq("DELETE", "/api/patches/1?file=user_loop.json", fx.cookie);
  CHECK_EQ(parseStatusCode(delPatchResp), 200);
  const std::string trashList = fx.httpReq("GET", "/api/files?folder=Trash", fx.cookie);
  CHECK_EQ(parseStatusCode(trashList), 200);
  const json tj = RESPONSE_JSON(parseHttpBody(trashList));
  CHECK_EQ(tj["files"].size(), size_t(1));
  const std::string trashRel = tj["files"][0].value("rel", std::string());
  CHECK(tj["files"][0].value("title", std::string()) == "User Loop");

  const std::string resResp =
      fx.httpReq("POST", "/api/files/restore", fx.cookie, json{{"path", trashRel}}.dump());
  CHECK_EQ(parseStatusCode(resResp), 200);
  CHECK(RESPONSE_JSON(parseHttpBody(resResp))["ok"].get<bool>());
  CHECK_EQ(RESPONSE_JSON(parseHttpBody(fx.httpReq("GET", "/api/files?folder=Trash", fx.cookie)))["files"].size(),
           size_t(0));
  CHECK_EQ(RESPONSE_JSON(parseHttpBody(fx.httpReq("GET", "/api/patches", fx.cookie)))["patches"].size(), size_t(2));

  // Patch card PNG upload -> saved to Cards/ AND imported onto device (same as PATCH > CARD > IMPORT).
  Patch cardPatch = makeNewPatch();
  cardPatch.setName("Card Web Bell");
  PatchMeta cardMeta;
  cardMeta.category = "BELL";
  ImageData spec;
  spec.width = 32;
  spec.height = 16;
  spec.channels = 3;
  spec.pixels.assign(32 * 16 * 3, 0.25f);
  PatchCard card;
  CardOptions opt;
  opt.meta = &cardMeta;
  CHECK(makePatchCard(cardPatch, spec, opt, card));
  const std::vector<uint8_t> cardPngVec = encodePatchCardPng(card, true);
  const std::string cardPng(reinterpret_cast<const char*>(cardPngVec.data()), cardPngVec.size());

  // Ensure current patch is clean before import so import runs immediately.
  CHECK_EQ(parseStatusCode(fx.httpReq("POST", "/api/patches/load", fx.cookie, "{\"index\":0,\"force\":true}")), 200);
  std::this_thread::sleep_for(std::chrono::milliseconds(20));

  const std::string upCard = fx.httpReq("POST", "/api/files/upload?folder=Cards&name=bell_card.png", fx.cookie, cardPng,
                                        "", "application/octet-stream");
  CHECK_EQ(parseStatusCode(upCard), 200);
  const json cj = RESPONSE_JSON(parseHttpBody(upCard));
  CHECK(cj.value("ok", false));
  CHECK(cj.value("imported", false));
  CHECK(cj.value("patchName", std::string()) == "Card Web Bell");
  CHECK(fs::is_regular_file(fs::path(fx.dataDir) / "Cards" / "bell_card.png"));
  CHECK(fx.synth->patchName() == "Card Web Bell");
  CHECK(fx.synth->edited());

  // Re-importing existing card while edited (*) without force -> 409 unsaved; with force -> 200.
  CHECK_EQ(parseStatusCode(fx.httpReq("POST", "/api/cards/import", fx.cookie,
                                      "{\"path\":\"Cards/bell_card.png\",\"force\":false}")),
           409);
  CHECK_EQ(parseStatusCode(fx.httpReq("POST", "/api/cards/import", fx.cookie,
                                      "{\"path\":\"Cards/bell_card.png\",\"force\":true}")),
           200);

  // Japanese filename (URLSearchParams encoding + QR-only PNG without iTXt chunk).
  const std::string jpName =
      "\xE3\x82\xB9\xE3\x82\xAF\xE3\x83\xAA\xE3\x83\xBC\xE3\x83\xB3"
      "\xE3\x82\xB7\xE3\x83\xA7\xE3\x83\x83\xE3\x83\x88 (33).png";
  const std::string jpEncoded =
      "%E3%82%B9%E3%82%AF%E3%83%AA%E3%83%BC%E3%83%B3"
      "%E3%82%B7%E3%83%A7%E3%83%83%E3%83%88+%2833%29.png";
  const std::vector<uint8_t> qrOnlyVec = encodePatchCardPng(card, false);
  const std::string qrOnlyPng(reinterpret_cast<const char*>(qrOnlyVec.data()), qrOnlyVec.size());
  const std::string upJp = fx.httpReq(
      "POST", "/api/files/upload?folder=Cards&name=" + jpEncoded + "&import=1&force=1", fx.cookie, qrOnlyPng,
      "", "application/octet-stream");
  CHECK_EQ(parseStatusCode(upJp), 200);
  const json jpJson = RESPONSE_JSON(parseHttpBody(upJp));
  CHECK(jpJson.value("ok", false));
  CHECK(jpJson.value("imported", false));
  CHECK(jpJson.value("patchName", std::string()) == "Card Web Bell");
  CHECK(fs::is_regular_file(fs::path(fx.dataDir) / "Cards" / fs::path(jpName)));
  CHECK_EQ(parseStatusCode(fx.httpReq("POST", "/api/cards/import", fx.cookie,
                                      json{{"path", "Cards/" + jpName}, {"force", true}}.dump())),
           200);

  // v0.99.21: JPEG patch cards (.jpg / .jpeg) upload, list and import in Cards/.
  std::string cardJpg;
  stbi_write_jpg_to_func(
      [](void* ctx, void* data, int size) {
        static_cast<std::string*>(ctx)->append(static_cast<const char*>(data), static_cast<size_t>(size));
      },
      &cardJpg, card.width, card.height, 3, card.rgb.data(), 85);
  REQUIRE(!cardJpg.empty());
  const std::string upJpg = fx.httpReq(
      "POST", "/api/files/upload?folder=Cards&name=photo_card.jpg&import=1&force=1", fx.cookie, cardJpg,
      "", "application/octet-stream");
  CHECK_EQ(parseStatusCode(upJpg), 200);
  const json jpgJson = RESPONSE_JSON(parseHttpBody(upJpg));
  CHECK(jpgJson.value("ok", false));
  CHECK(jpgJson.value("imported", false));
  CHECK(jpgJson.value("patchName", std::string()) == "Card Web Bell");
  CHECK(fs::is_regular_file(fs::path(fx.dataDir) / "Cards" / "photo_card.jpg"));
  const std::string cardsList = fx.httpReq("GET", "/api/files?folder=Cards&limit=50", fx.cookie);
  CHECK_EQ(parseStatusCode(cardsList), 200);
  CHECK(cardsList.find("photo_card.jpg") != std::string::npos);
  CHECK_EQ(parseStatusCode(fx.httpReq("POST", "/api/cards/import", fx.cookie,
                                      "{\"path\":\"Cards/photo_card.jpg\",\"force\":true}")),
           200);

  // Non-card PNG uploaded to Cards/ -> 400 and not saved.
  const std::string fakePng = std::string("\x89PNG\r\n\x1a\n", 8) + "not_a_card";
  const std::string badCard = fx.httpReq("POST", "/api/files/upload?folder=Cards&name=notcard.png", fx.cookie, fakePng,
                                         "", "application/octet-stream");
  CHECK_EQ(parseStatusCode(badCard), 400);
  CHECK(!fs::exists(fs::path(fx.dataDir) / "Cards" / "notcard.png"));
  CHECK(!hasAnyPartFile(fx.dataDir));
}

TEST(web_files, tapes_subfolders_tapesets_pagination_and_material_index) {
  TestServerFixture fx;
  fx.start("tapes");

  const std::string wavBytes = makeSineWavBytes(joinPath(fx.root, "tape_unit.wav"), 1200);
  for (int i = 0; i < 60; ++i) {
    const std::string sub = (i < 30) ? "MK2 Flute" : "M400 Strings";
    char nm[32];
    std::snprintf(nm, sizeof nm, "note_%03d.wav", i);
    writeFileBytes(fs::path(fx.dataDir) / "Tapes" / sub / nm, wavBytes);
  }
  TapeSet ts;
  ts.name = "FluteSet";
  ts.tapes.push_back(TapeEntry{"Tapes/MK2 Flute/note_000.wav", 60, 0, 127, 0.0f, 0.0f});
  CHECK(saveTapeSet(fx.dataDir, ts));

  // Page 1: 25 items out of 61 (60 WAV + 1 tapeset JSON), with subfolder counts.
  const std::string p1 = fx.httpReq("GET", "/api/files?folder=Tapes&limit=25&offset=0", fx.cookie);
  CHECK_EQ(parseStatusCode(p1), 200);
  const json j1 = RESPONSE_JSON(parseHttpBody(p1));
  CHECK_EQ(j1["total"].get<int>(), 61);
  CHECK_EQ(j1["files"].size(), size_t(25));
  CHECK_EQ(j1["subfolders"].size(), size_t(2));
  // v0.99.8: an index per folder (Tapes/ itself holds no WAV, so it has none).
  CHECK(fs::is_regular_file(og::materialIndexPath(fx.dataDir, "Tapes/MK2 Flute")));
  CHECK(fs::is_regular_file(og::materialIndexPath(fx.dataDir, "Tapes/M400 Strings")));

  // Subsequent listMaterial() reads 0 WAV headers thanks to shared Cache/material_index.tsv!
  og::MaterialListStats stats;
  const auto mats = og::listMaterial(fx.dataDir, og::MaterialFolder::Tapes, &stats);
  CHECK_EQ(stats.files, 60);
  CHECK_EQ(stats.headersRead, 0);

  // Subfolder filter works.
  const std::string pSub = fx.httpReq("GET", "/api/files?folder=Tapes&sub=MK2%20Flute&limit=100", fx.cookie);
  CHECK_EQ(parseStatusCode(pSub), 200);
  const json jSub = RESPONSE_JSON(parseHttpBody(pSub));
  CHECK_EQ(jSub["filtered"].get<int>(), 30);

  // Upload WAV into a new Tapes subfolder.
  const std::string upSub = fx.httpReq("POST", "/api/files/upload?folder=Tapes&sub=NewPack&name=C4.wav", fx.cookie,
                                       wavBytes, "", "application/octet-stream");
  CHECK_EQ(parseStatusCode(upSub), 200);
  CHECK(fs::is_regular_file(fs::path(fx.dataDir) / "Tapes" / "NewPack" / "C4.wav"));
}
