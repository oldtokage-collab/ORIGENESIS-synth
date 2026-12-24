// v0.99.8.1 Web Editor fixes.
// - index.html names every screen file with the device's asset stamp
//   ("/app.js?v=<stamp>"), is never kept by the browser (no-store), and
//   /api/hello gives the same stamp; a changed screen file changes the stamp
// - material files' times are Unix seconds (were the file clock's own count,
//   shown as 1822 on the device)
#include "test.h"
#include "disk_writer.h"

#include <chrono>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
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

#include "file_util.h"
#include "material.h"
#include "sample_edit.h"
#include "web_server.h"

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

struct Resp {
  int status = 0;
  std::string head;
  std::string body;
};

Resp httpGet(int port, const std::string& path) {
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
  const std::string req = "GET " + path + " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) + "\r\nConnection: close\r\n\r\n";
  send(s, req.data(), static_cast<int>(req.size()), 0);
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
  r.head = raw.substr(0, sep);
  r.body = raw.substr(sep + 4);
  const size_t sp1 = r.head.find(' ');
  if (sp1 != std::string::npos) r.status = std::atoi(r.head.c_str() + sp1 + 1);
  return r;
}

fs::path freshDir(const char* name) {
  const fs::path r = fs::path(OG_TEST_TMP_DIR) / name;
  std::error_code ec;
  fs::remove_all(r, ec);
  fs::create_directories(r);
  return r;
}

}  // namespace

TEST(web_update, pages_name_their_files_with_the_device_stamp) {
  const fs::path root = freshDir("og_v09981_stamp");
  for (const char* d : {"Patches", "Samples", "Tapes", "Tables", "Images"}) fs::create_directories(root / d);
  // A copy of the screen files, so one of them can be changed here.
  const fs::path web = root / "web";
  fs::copy(fs::path(OG_SOURCE_DIR) / "assets" / "web", web, fs::copy_options::recursive);

  platform::WebServer server;
  platform::WebServerConfig cfg;
  cfg.paths.dataDir = root.string();
  cfg.paths.webDir = web.string();
  cfg.langDir = (fs::path(OG_SOURCE_DIR) / "lang").string();
  cfg.port = 0;
  cfg.bindAddr = "127.0.0.1";
  cfg.fixedPinForTest = "123456";
  std::string err;
  REQUIRE(server.start(cfg, &err));
  const int port = server.boundPort();
  REQUIRE(port > 0);

  const Resp hello = httpGet(port, "/api/hello");
  REQUIRE(hello.status == 200);
  const json h = json::parse(hello.body, nullptr, false);
  const std::string stamp = h.value("assets", std::string());
  CHECK(stamp.rfind(h.value("version", std::string("?")) + "-", 0) == 0);  // "0.99.8.1-<hash>"

  const Resp page = httpGet(port, "/");
  REQUIRE(page.status == 200);
  CHECK(page.body.find("__OG_ASSETS__") == std::string::npos);
  CHECK(page.body.find("<meta name=\"og-assets\" content=\"" + stamp + "\">") != std::string::npos);
  for (const char* f : {"/style.css", "/app.js", "/panel.js", "/waves.js", "/env.js", "/paint.js", "/keys.js", "/curve.js"})
    CHECK(page.body.find(std::string(f) + "?v=" + stamp + "\"") != std::string::npos);
  CHECK(page.head.find("Cache-Control: no-store") != std::string::npos);

  // The files themselves come with or without the stamp, checked each time.
  const Resp js = httpGet(port, "/app.js?v=" + stamp);
  CHECK_EQ(js.status, 200);
  CHECK(js.head.find("Cache-Control: no-cache") != std::string::npos);
  CHECK(js.body.find("checkDeviceUpdated") != std::string::npos);
  CHECK_EQ(httpGet(port, "/lang/ja.json?v=" + stamp).status, 200);

  // A screen file changed (a new version copied over): a new stamp, which an
  // open page sees on its next connection.
  {
    std::ofstream f(web / "keys.js", std::ios::app);
    f << "\n// changed\n";
  }
  const json h2 = json::parse(httpGet(port, "/api/hello").body, nullptr, false);
  CHECK(h2.value("assets", std::string()) != stamp);
  CHECK(httpGet(port, "/").body.find(h2.value("assets", std::string("?"))) != std::string::npos);

  server.stop();
  std::error_code ec;
  og::waitForDiskWrites();  // v0.99.30: the disk thread may still write web_sessions.json there
  fs::remove_all(root, ec);
}

TEST(web_update, file_times_are_unix_seconds) {
  const fs::path root = freshDir("og_v09981_time");
  fs::create_directories(root / "Samples");
  AudioData a;
  a.channels = 1;
  a.sampleRate = 48000.0;
  a.samples.assign(1, std::vector<float>(480, 0.1f));
  REQUIRE(saveSampleWav((root / "Samples/epiano_c4.wav").string(), a));
  const long long now = static_cast<long long>(std::time(nullptr));

  std::error_code ec;
  const long long t = fileTimeToUnix(fs::last_write_time(root / "Samples/epiano_c4.wav", ec));
  CHECK(!ec);
  CHECK(std::llabs(t - now) < 120);

  forgetMaterialIndex();
  const MaterialDir d = listMaterialDir(root.string(), MaterialFolder::Samples, "");
  REQUIRE(d.files.size() == 1u);
  CHECK(std::llabs(d.files[0].mtime - now) < 120);  // was some 148 years early on Linux
  // From the index file too (a second listing).
  forgetMaterialIndex();
  const MaterialDir d2 = listMaterialDir(root.string(), MaterialFolder::Samples, "");
  REQUIRE(d2.files.size() == 1u);
  CHECK(std::llabs(d2.files[0].mtime - now) < 120);

  // A date set long ago stays that date (2001-09-09 01:46:40 UTC).
  const auto want = std::chrono::system_clock::from_time_t(1000000000);
  fs::last_write_time(root / "Samples/epiano_c4.wav",
                      fs::file_time_type::clock::now() + std::chrono::duration_cast<fs::file_time_type::duration>(want - std::chrono::system_clock::now()),
                      ec);
  CHECK(!ec);
  forgetMaterialIndex();
  const MaterialDir d3 = listMaterialDir(root.string(), MaterialFolder::Samples, "");
  REQUIRE(d3.files.size() == 1u);
  CHECK(std::llabs(d3.files[0].mtime - 1000000000LL) < 5);

  fs::remove_all(root, ec);
}
