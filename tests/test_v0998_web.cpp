// v0.99.8 Web Editor: folders of Samples / Tapes / Tables and missing material.
// - GET /api/files?nav=1&dir=...: one folder (its files and the folders directly
//   in it, "used" when a patch uses a file inside); bad or missing folders refused
// - POST /api/files/mkdir, upload into a folder 3 deep, /api/files/move
//   (patches follow), /api/files/rmdir (empty folders only)
// - GET /api/missing, POST /api/missing/find and /api/missing/relink (one file,
//   then the rest of its folder offered); escapes refused
#include "test.h"
#include "disk_writer.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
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

#include "core/engine.h"
#include "material.h"
#include "patch_json.h"
#include "patch_meta.h"
#include "sample_edit.h"
#include "synth.h"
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
  std::string body;
  std::string cookie;
  json j() const { return json::parse(body, nullptr, false); }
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

void tone(const fs::path& path, int frames = 4800) {
  fs::create_directories(path.parent_path());
  AudioData a;
  a.channels = 1;
  a.sampleRate = 48000.0;
  a.samples.assign(1, std::vector<float>(static_cast<size_t>(frames), 0.1f));
  REQUIRE(saveSampleWav(path.string(), a));
}

std::string fileBytes(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

std::string enc(const std::string& s) {
  std::string o;
  for (char c : s) {
    if (c == '/') o += "%2F";
    else if (c == ' ') o += "%20";
    else o += c;
  }
  return o;
}

// Samples/a.wav, Samples/Maker/Pack/Drums/{kick,snare}.wav; the patch plays
// Samples/Old/kick.wav, Samples/Old/snare.wav (moved since) and Samples/a.wav.
struct FolderHarness {
  std::string root;
  Engine engine;
  ui::Synth synth;
  platform::WebServer server;
  std::atomic<bool> runUi{true};
  std::thread uiThread;
  int port = 0;
  std::string cookie;

  explicit FolderHarness(const char* name) : synth(engine) {
    const fs::path r = fs::path(OG_TEST_TMP_DIR) / ("og_v0998_" + std::string(name));
    std::error_code ec;
    fs::remove_all(r, ec);
    root = r.string();
    for (const char* d : {"Patches", "Samples", "Tapes", "Tables", "Images"}) fs::create_directories(r / d);
    forgetMaterialIndex();
    tone(r / "Samples/a.wav");
    tone(r / "Samples/Maker/Pack/Drums/kick.wav");
    tone(r / "Samples/Maker/Pack/Drums/snare.wav");
    Patch p = makeInitPatch();
    p.setName("Moved");
    p.channels[0].enabled = true;
    p.channels[0].mode = SynthMode::Sampler;
    for (int i = 0; i < modeOps(SynthMode::Sampler).layout->count; ++i)
      p.channels[0].params[static_cast<size_t>(i)] = modeOps(SynthMode::Sampler).layout->params[i].def;
    const char* srcs[] = {"Samples/Old/kick.wav", "Samples/Old/snare.wav", "Samples/a.wav"};
    for (int i = 0; i < 3; ++i) {
      REQUIRE(p.samples[static_cast<size_t>(i)].set(srcs[i]));
      p.samples[static_cast<size_t>(i)].root = 60;
    }
    REQUIRE(savePatchFileWithMeta((r / "Patches/01_moved.json").string(), p, PatchMeta{}));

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

  ~FolderHarness() {
    runUi.store(false);
    if (uiThread.joinable()) uiThread.join();
    server.stop();
    std::error_code ec;
    og::waitForDiskWrites();  // v0.99.30: the disk thread may still write web_sessions.json there
    fs::remove_all(root, ec);
  }

  Resp get(const std::string& path) { return httpCall(port, "GET", path, "", cookie); }
  Resp post(const std::string& path, const json& body) { return httpCall(port, "POST", path, body.dump(), cookie); }
  Resp list(const std::string& folder, const std::string& dir) {
    return get("/api/files?folder=" + folder + "&nav=1&dir=" + enc(dir));
  }
};

}  // namespace

TEST(web_folders, one_folder_listed_and_bad_folders_refused) {
  FolderHarness h("list");
  Resp r = h.list("Samples", "");
  REQUIRE(r.status == 200);
  json j = r.j();
  CHECK(j["nav"].get<bool>());
  CHECK(j["dir"] == "");
  REQUIRE(j["folders"].size() == 1u);
  CHECK(j["folders"][0]["name"] == "Maker");
  CHECK(!j["folders"][0]["used"].get<bool>());  // the patch names Samples/Old/, not Maker/
  REQUIRE(j["files"].size() == 1u);
  CHECK(j["files"][0]["rel"] == "Samples/a.wav");
  CHECK(j["canNest"].get<bool>());
  r = h.list("Samples", "Maker/Pack/Drums");
  REQUIRE(r.status == 200);
  j = r.j();
  CHECK(j["folders"].empty());
  CHECK_EQ(j["files"].size(), 2u);
  CHECK(j["files"][0]["rel"] == "Samples/Maker/Pack/Drums/kick.wav");
  CHECK(j["canNest"].get<bool>());  // 3 deep: one more level
  CHECK_EQ(h.list("Samples", "../..").status, 400);
  CHECK_EQ(h.list("Samples", "Maker/../..").status, 400);
  CHECK_EQ(h.list("Samples", ".hidden").status, 400);
  r = h.list("Samples", "Nope");
  CHECK_EQ(r.status, 404);
  CHECK(r.j()["missingFolder"].get<bool>());
  // Downloads 3 deep work; out of the folder do not.
  CHECK_EQ(h.get("/api/files/download?path=" + enc("Samples/Maker/Pack/Drums/kick.wav")).status, 200);
  CHECK_EQ(h.get("/api/files/download?path=" + enc("Samples/Maker/../../settings.json")).status, 403);
  // Not logged in: refused.
  CHECK_EQ(httpCall(h.port, "GET", "/api/files?folder=Samples&nav=1&dir=").status, 401);
}

TEST(web_folders, make_upload_move_and_remove) {
  FolderHarness h("edit");
  Resp r = h.post("/api/files/mkdir", {{"folder", "Samples"}, {"dir", "Maker/Pack"}, {"name", "Bass"}});
  REQUIRE(r.status == 200);
  CHECK(r.j()["dir"] == "Maker/Pack/Bass");
  CHECK(fs::is_directory(fs::path(h.root) / "Samples/Maker/Pack/Bass"));
  CHECK_EQ(h.post("/api/files/mkdir", {{"folder", "Samples"}, {"dir", "Maker/Pack"}, {"name", "Bass"}}).status, 409);
  CHECK_EQ(h.post("/api/files/mkdir", {{"folder", "Samples"}, {"dir", ""}, {"name", ".x"}}).status, 400);
  CHECK_EQ(h.post("/api/files/mkdir", {{"folder", "Samples"}, {"dir", "../Tapes"}, {"name", "x"}}).status, 400);
  CHECK_EQ(h.post("/api/files/mkdir", {{"folder", "Patches"}, {"dir", ""}, {"name", "x"}}).status, 400);
  r = h.post("/api/files/mkdir", {{"folder", "Samples"}, {"dir", "Maker/Pack/Bass"}, {"name", "Fourth"}});
  CHECK_EQ(r.status, 200);
  r = h.post("/api/files/mkdir", {{"folder", "Samples"}, {"dir", "Maker/Pack/Bass/Fourth"}, {"name", "Fifth"}});
  CHECK_EQ(r.status, 400);
  CHECK(r.j()["error"] == "too deep");
  CHECK(!h.list("Samples", "Maker/Pack/Bass/Fourth").j()["canNest"].get<bool>());

  // Upload into the folder shown (3 deep); 5 deep is refused.
  const std::string wav = fileBytes(fs::path(h.root) / "Samples/a.wav");
  r = httpCall(h.port, "POST", "/api/files/upload?folder=Samples&sub=" + enc("Maker/Pack/Bass") + "&name=new.wav", wav,
               h.cookie);
  REQUIRE(r.status == 200);
  CHECK(r.j()["path"] == "Samples/Maker/Pack/Bass/new.wav");
  CHECK_EQ(httpCall(h.port, "POST", "/api/files/upload?folder=Samples&sub=" + enc("A/B/C/D/E") + "&name=n.wav", wav,
                    h.cookie)
               .status,
           400);
  CHECK_EQ(httpCall(h.port, "POST", "/api/files/upload?folder=Samples&sub=" + enc("../Tapes") + "&name=n.wav", wav,
                    h.cookie)
               .status,
           400);

  // Move a file the patch uses: the playing patch follows (and the saved one).
  r = h.post("/api/files/move", {{"path", "Samples/a.wav"}, {"toDir", "Maker/Pack/Bass"}});
  REQUIRE(r.status == 200);
  CHECK(r.j()["path"] == "Samples/Maker/Pack/Bass/a.wav");
  CHECK_EQ(r.j()["rewritten"].get<int>(), 1);
  CHECK(fs::is_regular_file(fs::path(h.root) / "Samples/Maker/Pack/Bass/a.wav"));
  CHECK(std::string(h.synth.patch().samples[2].source.data()) == "Samples/Maker/Pack/Bass/a.wav");
  CHECK(h.list("Samples", "Maker").j()["folders"][0]["used"].get<bool>());  // Pack holds a used file now
  CHECK_EQ(h.post("/api/files/move", {{"path", "Samples/Maker/Pack/Bass/new.wav"}, {"toDir", "../Tapes"}}).status, 400);
  CHECK_EQ(h.post("/api/files/move", {{"path", "Samples/Maker/Pack/Bass/new.wav"}, {"toDir", "Gone"}}).status, 404);
  tone(fs::path(h.root) / "Samples/Maker/new.wav");
  r = h.post("/api/files/move", {{"path", "Samples/Maker/Pack/Bass/new.wav"}, {"toDir", "Maker"}});
  CHECK_EQ(r.status, 409);
  CHECK(r.j()["exists"].get<bool>());

  // Remove: only an empty folder.
  CHECK_EQ(h.post("/api/files/rmdir", {{"folder", "Samples"}, {"dir", "Maker/Pack/Bass"}}).status, 409);
  CHECK_EQ(h.post("/api/files/rmdir", {{"folder", "Samples"}, {"dir", "Maker/Pack/Bass/Fourth"}}).status, 200);
  CHECK(!fs::exists(fs::path(h.root) / "Samples/Maker/Pack/Bass/Fourth"));
  CHECK_EQ(h.post("/api/files/rmdir", {{"folder", "Samples"}, {"dir", ""}}).status, 400);
  CHECK_EQ(h.post("/api/files/rmdir", {{"folder", "Samples"}, {"dir", "../Tapes"}}).status, 400);
}

TEST(web_folders, missing_listed_found_and_fixed) {
  FolderHarness h("missing");
  Resp r = h.get("/api/missing");
  REQUIRE(r.status == 200);
  CHECK((r.j()["missing"] == json::array({"Samples/Old/kick.wav", "Samples/Old/snare.wav"})));
  // The state the page shows (counted when the patch or the files change).
  int missingInState = -1;
  {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
    while (std::chrono::steady_clock::now() < end) {
      const Resp st = h.get("/api/state");
      if (st.status == 200) {
        missingInState = st.j().value("missing", -1);
        if (missingInState == 2) break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
  }
  CHECK_EQ(missingInState, 2);

  r = h.post("/api/missing/find", {{"path", "Samples/Old/kick.wav"}});
  REQUIRE(r.status == 200);
  CHECK((r.j()["candidates"] == json::array({"Samples/Maker/Pack/Drums/kick.wav"})));
  CHECK(!r.j()["partial"].get<bool>());
  CHECK_EQ(h.post("/api/missing/find", {{"path", "../x.wav"}}).status, 400);

  r = h.post("/api/missing/relink", {{"pairs", json::array({json::array({"Samples/Old/kick.wav",
                                                                           "Samples/Maker/Pack/Drums/kick.wav"})})}});
  REQUIRE(r.status == 200);
  json j = r.j();
  CHECK_EQ(j["fixed"].get<int>(), 1);
  CHECK((j["missing"] == json::array({"Samples/Old/snare.wav"})));
  CHECK((j["more"] == json::array({json::array({"Samples/Old/snare.wav", "Samples/Maker/Pack/Drums/snare.wav"})})));
  CHECK(j["edited"].get<bool>());
  r = h.post("/api/missing/relink", {{"pairs", j["more"]}});
  REQUIRE(r.status == 200);
  CHECK(r.j()["missing"].empty());
  CHECK(std::string(h.synth.patch().samples[1].source.data()) == "Samples/Maker/Pack/Drums/snare.wav");

  // The new place must be a material file inside.
  CHECK_EQ(h.post("/api/missing/relink", {{"pairs", json::array({json::array({"Samples/a.wav", "../x.wav"})})}}).status, 400);
  CHECK_EQ(h.post("/api/missing/relink", {{"pairs", json::array({json::array({"Samples/a.wav", "Patches/01_moved.json"})})}})
               .status,
           400);
  CHECK_EQ(h.post("/api/missing/relink", {{"pairs", json::array({json::array({"Samples/a.wav", "Samples/none.wav"})})}}).status,
           400);
  CHECK_EQ(h.post("/api/missing/relink", {{"pairs", "x"}}).status, 400);
}
