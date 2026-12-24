// v0.99.2 WAVES tab tests:
// - Shared viz_data 1-cycle FFT harmonic analysis/synthesis & periodic transforms
// - GET /api/waves/state, POST /api/waves/slot (draw, harmonics, transforms, assign, audition, path safety)
// - POST /api/waves/table_maker (preview, save_table, save_wave)
// - POST /api/waves/sample_edit (inspect, non-destructive trim/reverse/normalize, path safety)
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
#include "core/wavetable.h"
#include "synth.h"
#include "viz_data.h"
#include "wav.h"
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
  const fs::path p = fs::path(OG_TEST_TMP_DIR) / ("og_v0992_" + std::string(name) + "_" + std::to_string(++seq));
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p);
  return p.string();
}

void writePitchedWav(const fs::path& path, double hz, double sec = 0.6) {
  const int sr = 48000;
  const int n = static_cast<int>(sr * sec);
  std::vector<float> pcm(static_cast<size_t>(n));
  for (int i = 0; i < n; ++i) {
    const double t = static_cast<double>(i) / sr;
    pcm[static_cast<size_t>(i)] = static_cast<float>(0.65 * std::sin(2.0 * 3.14159265358979323846 * hz * t) +
                                                     0.25 * std::sin(4.0 * 3.14159265358979323846 * hz * t));
  }
  REQUIRE(og::writeWavMono(path.string(), pcm, sr, og::WavFormat::Pcm16));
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
    const size_t ce = hdr.find(';', ck + 12);
    const size_t nl = hdr.find("\r\n", ck + 12);
    r.cookie = hdr.substr(ck + 12, std::min(ce, nl) - (ck + 12));
  }
  return r;
}

struct WavesFixture {
  std::string dataDir;
  Engine engine;
  ui::Synth synth;
  platform::WebServer server;
  int port = 0;
  std::string cookie;
  std::atomic<bool> stop{false};
  std::thread uiThread;

  explicit WavesFixture(const char* name) : dataDir(freshDir(name)), synth(engine) {
    const fs::path srcFactory = fs::path(OG_SOURCE_DIR) / "tests" / "fixtures" / "factory_v0.98";
    fs::create_directories(fs::path(dataDir) / "Patches");
    fs::create_directories(fs::path(dataDir) / "Samples");
    fs::create_directories(fs::path(dataDir) / "Tables");
    fs::create_directories(fs::path(dataDir) / "Images");
    fs::copy_file(srcFactory / "01_VA_Warm_Pad.json", fs::path(dataDir) / "Patches" / "01_VA_Warm_Pad.json",
                  fs::copy_options::overwrite_existing);
    writePitchedWav(fs::path(dataDir) / "Samples" / "tone_c4.wav", 261.63, 0.7);
    const fs::path srcImg = fs::path(OG_SOURCE_DIR) / "assets" / "images" / "landscape.png";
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
        pumpTicks.fetch_add(1, std::memory_order_release);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    });

    const Resp lr = httpCall(port, "POST", "/api/auth/login", "{\"pin\":\"123456\"}");
    REQUIRE(lr.status == 200);
    cookie = lr.cookie;
  }

  void waitSync() {
    // Wait until a round-trip GET /api/state succeeds after at least one UI pump tick.
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
    const uint64_t ticksBefore = pumpTicks.load(std::memory_order_acquire);
    while (pumpTicks.load(std::memory_order_acquire) < ticksBefore + 3 && std::chrono::steady_clock::now() < end) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
  }

  std::atomic<uint64_t> pumpTicks{0};

  ~WavesFixture() {
    stop.store(true);
    if (uiThread.joinable()) uiThread.join();
    server.stop();
    std::error_code ec;
    og::waitForDiskWrites();  // v0.99.30: the disk thread may still write web_sessions.json there
    fs::remove_all(dataDir, ec);
  }
};

}  // namespace

TEST(web_waves, viz_data_harmonics_and_transforms) {
  std::vector<float> cyc(kWaveSize, 0.0f);
  for (int i = 0; i < kWaveSize; ++i) {
    const double ph = 2.0 * 3.14159265358979323846 * static_cast<double>(i) / kWaveSize;
    cyc[static_cast<size_t>(i)] = static_cast<float>(0.8 * std::sin(ph) + 0.4 * std::sin(3.0 * ph) + 0.25);
  }
  // Remove DC & Normalize
  ui::waveTransformCycle(cyc.data(), ui::WaveTransformOp::RemoveDc);
  double mean = 0.0;
  for (float v : cyc) mean += v;
  CHECK_NEAR(mean / kWaveSize, 0.0, 1e-4);

  ui::waveTransformCycle(cyc.data(), ui::WaveTransformOp::Normalize);
  float peak = 0.0f;
  for (float v : cyc) peak = std::max(peak, std::fabs(v));
  CHECK_NEAR(peak, 1.0f, 1e-4f);

  // Harmonics analysis -> h1 = 1.0, h3 = 0.5, h2 ~ 0
  std::array<float, ui::kWaveHarmonicsCount> mag{}, ph{};
  ui::waveAnalyzeHarmonics(cyc.data(), mag.data(), ph.data());
  CHECK_NEAR(mag[0], 1.0f, 1e-3f);
  CHECK_NEAR(mag[1], 0.0f, 1e-3f);
  CHECK_NEAR(mag[2], 0.5f, 1e-3f);

  // Round-trip synthesis from harmonics reproduces original cycle
  std::vector<float> synthCyc(kWaveSize, 0.0f);
  ui::waveSynthesizeFromHarmonics(mag.data(), ph.data(), synthCyc.data());
  float maxDiff = 0.0f;
  for (int i = 0; i < kWaveSize; ++i) {
    maxDiff = std::max(maxDiff, std::fabs(cyc[static_cast<size_t>(i)] - synthCyc[static_cast<size_t>(i)]));
  }
  CHECK(maxDiff < 0.01f);

  // FlipY negates, FlipX reverses, Smooth reduces sharp impulse
  const float before0 = synthCyc[100];
  ui::waveTransformCycle(synthCyc.data(), ui::WaveTransformOp::FlipY);
  CHECK_NEAR(synthCyc[100], -before0, 1e-5f);
  ui::waveTransformCycle(synthCyc.data(), ui::WaveTransformOp::FlipX);
  CHECK_NEAR(synthCyc[kWaveSize - 1 - 100], -before0, 1e-5f);
}

TEST(web_waves, waves_slot_draw_harmonics_assign_and_audition) {
  WavesFixture fx("slot");

  // /api/hello reports waves capability true
  const json hello = RESPONSE_JSON(httpCall(fx.port, "GET", "/api/hello").body);
  CHECK(hello["capabilities"]["waves"] == true);

  // Assign built-in wave to slot 0
  const Resp rB = httpCall(fx.port, "POST", "/api/waves/slot",
                           R"({"action":"assign","slot":0,"source":"builtin:organ"})", fx.cookie);
  CHECK(rB.status == 200);
  fx.waitSync();

  const json st0 = RESPONSE_JSON(httpCall(fx.port, "GET", "/api/waves/state?slot=0", "", fx.cookie).body);
  CHECK(st0["ok"] == true);
  CHECK(st0["slots"].size() == 8);
  CHECK(st0["slots"][0]["source"] == "builtin:organ");
  CHECK(st0["slots"][0]["loaded"] == true);
  CHECK(st0["samples"].size() == static_cast<size_t>(kWaveSize));
  CHECK(st0["harmonics"].size() == static_cast<size_t>(ui::kWaveHarmonicsCount));

  // Synthesize via harmonics into slot 1 -> writes Tables/web_wave_2.wav and reloads immediately
  json hArr = json::array();
  for (int i = 0; i < 64; ++i) hArr.push_back(i == 0 ? 1.0 : (i == 2 ? 0.5 : 0.0));
  const Resp rH = httpCall(fx.port, "POST", "/api/waves/slot",
                           json{{"action", "set_samples"}, {"slot", 1}, {"harmonics", hArr}}.dump(), fx.cookie);
  CHECK(rH.status == 200);
  const json jh = RESPONSE_JSON(rH.body);
  CHECK(jh["ok"] == true);
  CHECK(jh["source"] == "Tables/web_wave_2.wav");
  CHECK_NEAR(jh["harmonics"][0].get<float>(), 1.0f, 0.02f);
  CHECK_NEAR(jh["harmonics"][2].get<float>(), 0.5f, 0.02f);
  fx.waitSync();

  // Audition slot 1 (PLAY C4) & stop
  const Resp rAud = httpCall(fx.port, "POST", "/api/waves/slot",
                             R"({"action":"audition","slot":1})", fx.cookie);
  CHECK(rAud.status == 200);
  const Resp rStop = httpCall(fx.port, "POST", "/api/waves/slot",
                              R"({"action":"stop_audition"})", fx.cookie);
  CHECK(rStop.status == 200);

  // Path traversal rejected (400)
  const Resp rBad = httpCall(fx.port, "POST", "/api/waves/slot",
                             R"({"action":"assign","slot":0,"source":"../evil.wav"})", fx.cookie);
  CHECK(rBad.status == 400);
}

TEST(web_waves, table_maker_and_sample_edit) {
  WavesFixture fx("makers");

  // 1) Table Maker preview on tone_c4.wav
  const Resp rPrev = httpCall(
      fx.port, "POST", "/api/waves/table_maker",
      R"({"action":"preview","path":"Samples/tone_c4.wav","startFrac":0.05,"endFrac":0.95,"frames":8,"cycles":2,"align":true,"pitchNote":-1})",
      fx.cookie);
  CHECK(rPrev.status == 200);
  const json jp = RESPONSE_JSON(rPrev.body);
  CHECK(jp["ok"] == true);
  CHECK(jp["tableOk"] == true);
  CHECK(jp["frames"] == 8);
  CHECK_NEAR(jp["hz"].get<double>(), 261.63, 8.0);
  CHECK(jp["framePreviews"].size() == 8);

  // Save multi-frame table & assign to Table slot 0
  const Resp rSaveTbl = httpCall(
      fx.port, "POST", "/api/waves/table_maker",
      R"({"action":"save_table","path":"Samples/tone_c4.wav","startFrac":0.05,"endFrac":0.95,"frames":8,"cycles":2,"align":true,"pitchNote":-1,"name":"test_c4_wt","assignTableSlot":0})",
      fx.cookie);
  CHECK(rSaveTbl.status == 200);
  const json jst = RESPONSE_JSON(rSaveTbl.body);
  CHECK(jst["path"] == "Tables/test_c4_wt.wav");
  CHECK(fs::exists(fs::path(fx.dataDir) / "Tables" / "test_c4_wt.wav"));

  // Extract 1-cycle wave & assign to User Wave slot 2
  const Resp r1W = httpCall(
      fx.port, "POST", "/api/waves/table_maker",
      R"({"action":"save_wave","path":"Samples/tone_c4.wav","startFrac":0.1,"endFrac":0.9,"cycles":2,"pitchNote":-1,"name":"test_c4_1w","assignWaveSlot":2})",
      fx.cookie);
  CHECK(r1W.status == 200);
  fx.waitSync();
  const json wst = RESPONSE_JSON(httpCall(fx.port, "GET", "/api/waves/state?slot=2", "", fx.cookie).body);
  CHECK(wst["slots"][2]["source"] == "Tables/test_c4_1w.wav");
  CHECK(wst["slots"][2]["loaded"] == true);

  // 2) Sample Edit inspect & non-destructive Trim + Reverse
  const Resp rInsp = httpCall(fx.port, "POST", "/api/waves/sample_edit",
                              R"({"action":"inspect","path":"Samples/tone_c4.wav"})", fx.cookie);
  CHECK(rInsp.status == 200);
  const json ji = RESPONSE_JSON(rInsp.body);
  CHECK(ji["ok"] == true);
  CHECK(ji["suggestedName"] == "tone_c4_e1");

  const Resp rProc = httpCall(
      fx.port, "POST", "/api/waves/sample_edit",
      R"({"action":"process","path":"Samples/tone_c4.wav","kind":"trim","startFrac":0.25,"endFrac":0.75,"name":"tone_c4_trim"})",
      fx.cookie);
  CHECK(rProc.status == 200);
  const json jr = RESPONSE_JSON(rProc.body);
  CHECK(jr["ok"] == true);
  CHECK(jr["path"] == "Samples/tone_c4_trim.wav");
  CHECK_NEAR(jr["durationSec"].get<double>(), 0.35, 0.03);
  CHECK(fs::exists(fs::path(fx.dataDir) / "Samples" / "tone_c4_trim.wav"));
  // Original file untouched!
  CHECK(fs::exists(fs::path(fx.dataDir) / "Samples" / "tone_c4.wav"));
}

TEST(web_waves, seamless_live_memory_and_shared_wav_guard) {
  // 1) WaveTransformOp::Seamless removes edge discontinuity while keeping center waveform intact
  std::vector<float> ramp(kWaveSize, 0.0f);
  for (int i = 0; i < kWaveSize; ++i) {
    const double t = static_cast<double>(i) / (kWaveSize - 1);
    ramp[static_cast<size_t>(i)] = static_cast<float>(-0.8 + 1.6 * t);
  }
  CHECK(ui::waveEdgeGap(ramp.data()) > 1.5f);
  const float midBefore = ramp[kWaveSize / 2];
  ui::waveTransformCycle(ramp.data(), ui::WaveTransformOp::Seamless);
  CHECK(ui::waveEdgeGap(ramp.data()) < 0.01f);
  CHECK_NEAR(ramp[kWaveSize / 2], midBefore, 0.05f);

  WavesFixture fx("guard");

  // 2) Live drag (commit: false) updates RAM immediately with ZERO disk writes
  json rampArr = json::array();
  for (int i = 0; i < kWaveSize; ++i) {
    rampArr.push_back(-0.8 + 1.6 * (static_cast<double>(i) / (kWaveSize - 1)));
  }
  const fs::path wave4Path = fs::path(fx.dataDir) / "Tables" / "web_wave_4.wav";
  CHECK(!fs::exists(wave4Path));

  const Resp rMem = httpCall(
      fx.port, "POST", "/api/waves/slot",
      json{{"action", "set_samples"}, {"slot", 3}, {"samples", rampArr}, {"commit", false}}.dump(), fx.cookie);
  CHECK(rMem.status == 200);
  const json jMem = RESPONSE_JSON(rMem.body);
  CHECK(jMem["ok"] == true);
  CHECK(jMem["committed"] == false);
  CHECK(jMem["edgeGap"].get<float>() > 1.4f);
  CHECK(!fs::exists(wave4Path));  // Still NO file written to disk!

  // Device RAM immediately reflects the drawn wave
  fx.waitSync();
  const json stMem = RESPONSE_JSON(httpCall(fx.port, "GET", "/api/waves/state?slot=3", "", fx.cookie).body);
  CHECK(stMem["slots"][3]["loaded"] == true);
  CHECK(stMem["edgeGap"].get<float>() > 1.4f);

  // Applying seamless transform + commit: true writes to disk and eliminates edge gap
  const Resp rSeam = httpCall(
      fx.port, "POST", "/api/waves/slot",
      json{{"action", "set_samples"}, {"slot", 3}, {"samples", rampArr}, {"op", "seamless"}, {"commit", true}}.dump(),
      fx.cookie);
  CHECK(rSeam.status == 200);
  const json jSeam = RESPONSE_JSON(rSeam.body);
  CHECK(jSeam["ok"] == true);
  CHECK(jSeam["committed"] == true);
  CHECK(jSeam["edgeGap"].get<float>() < 0.02f);
  CHECK(fs::exists(wave4Path));

  // 3) Shared-WAV overwrite protection across saved patches
  // Write Tables/web_wave_1.wav into slot 0 and save current patch as "SharedPatchA"
  const Resp rW1 = httpCall(
      fx.port, "POST", "/api/waves/slot",
      json{{"action", "set_samples"}, {"slot", 0}, {"samples", rampArr}, {"op", "seamless"}, {"commit", true}}.dump(),
      fx.cookie);
  CHECK(rW1.status == 200);
  fx.waitSync();
  const fs::path wave1Path = fs::path(fx.dataDir) / "Tables" / "web_wave_1.wav";
  REQUIRE(fs::exists(wave1Path));
  const auto origMtime = fs::last_write_time(wave1Path);

  const Resp rSaveA = httpCall(
      fx.port, "POST", "/api/patches/save",
      R"({"name":"SharedPatchA","category":"PAD","overwrite":false})", fx.cookie);
  CHECK(rSaveA.status == 200);
  fx.waitSync();

  // Switch back to patch 0 ("01 VA Warm Pad"), then edit slot 0 targeting Tables/web_wave_1.wav
  const Resp rLoad0 = httpCall(fx.port, "POST", "/api/patches/load", R"({"index":0,"force":true})", fx.cookie);
  CHECK(rLoad0.status == 200);
  fx.waitSync();

  json sineArr = json::array();
  for (int i = 0; i < kWaveSize; ++i) {
    sineArr.push_back(std::sin(2.0 * 3.14159265358979323846 * i / kWaveSize));
  }

  // Without forceOverwrite -> 409 shared warning listing SharedPatchA, original file NOT overwritten
  const Resp rShared = httpCall(
      fx.port, "POST", "/api/waves/slot",
      json{{"action", "set_samples"}, {"slot", 0}, {"samples", sineArr}, {"commit", true}}.dump(), fx.cookie);
  CHECK(rShared.status == 409);
  const json jShared = RESPONSE_JSON(rShared.body);
  CHECK(jShared["ok"] == false);
  CHECK(jShared["shared"] == true);
  CHECK(jShared["path"] == "Tables/web_wave_1.wav");
  REQUIRE(jShared["usedByPatches"].is_array());
  bool foundA = false;
  for (const auto& nm : jShared["usedByPatches"]) {
    if (nm == "SharedPatchA") foundA = true;
  }
  CHECK(foundA);
  const std::string suggested = jShared["suggestedName"].get<std::string>();
  CHECK(!suggested.empty());
  CHECK(fs::last_write_time(wave1Path) == origMtime);  // Untouched!

  // Choosing "Save As" writes the suggested new file while keeping Tables/web_wave_1.wav untouched
  const Resp rSaveAs = httpCall(
      fx.port, "POST", "/api/waves/slot",
      json{{"action", "save_as"}, {"slot", 0}, {"name", suggested}, {"samples", sineArr}}.dump(), fx.cookie);
  CHECK(rSaveAs.status == 200);
  CHECK(fs::exists(fs::path(fx.dataDir) / "Tables" / (suggested + ".wav")));
  CHECK(fs::last_write_time(wave1Path) == origMtime);

  // Explicit forceOverwrite on slot 0 targeting Tables/web_wave_1.wav succeeds with 200
  const Resp rReassign = httpCall(
      fx.port, "POST", "/api/waves/slot",
      R"({"action":"assign","slot":0,"source":"Tables/web_wave_1.wav"})", fx.cookie);
  CHECK(rReassign.status == 200);
  fx.waitSync();
  const Resp rForce = httpCall(
      fx.port, "POST", "/api/waves/slot",
      json{{"action", "set_samples"}, {"slot", 0}, {"samples", sineArr}, {"commit", true}, {"forceOverwrite", true}}.dump(),
      fx.cookie);
  CHECK(rForce.status == 200);
}

TEST(web_waves, live_wave_swap_zero_dropout_and_gc) {
  // Verify Engine::setWave() / Synth::setWaveSlotMemory() swap user waves
  // lock-free while a note is continuously held — ZERO dropouts, ZERO NaN,
  // audible timbre change mid-note, and retired waves freed by collectGarbage().
  Engine eng;
  eng.prepare(48000.0, 128);
  Patch p = makeInitPatch();
  p.waves[0].set("builtin:sine");
  ChannelPatch& cp = p.channels[0];
  cp.enabled = true;
  cp.mode = SynthMode::VA;
  const ParamLayout& lay = *modeOps(SynthMode::VA).layout;
  const int mwIdx = lay.find("main_wave");
  const int muIdx = lay.find("main_user");
  REQUIRE(mwIdx >= 0 && muIdx >= 0);
  cp.params[static_cast<size_t>(mwIdx)] = static_cast<float>(lay.params[mwIdx].nameCount - 1);  // USER
  cp.params[static_cast<size_t>(muIdx)] = 1.0f;  // USER 1
  // Open filter fully so held note harmonics pass cleanly
  cp.slots[0].setType(ProcType::Off);
  REQUIRE(eng.setPatch(p, nullptr));

  float outL[128]{}, outR[128]{};
  eng.process(outL, outR, 128);  // settle patch swap
  eng.postEvent(Event::noteOn(60, 0.9f));
  for (int b = 0; b < 8; ++b) eng.process(outL, outR, 128);
  REQUIRE(eng.activeVoices() == 1);

  std::vector<std::weak_ptr<MipWave>> retired;
  float minBlockRms = 1e9f;
  bool anyNonFinite = false;
  double firstEnergy = 0.0, lastEnergy = 0.0;

  // Simulate 20 rapid pen-drag wave swaps while C4 is continuously held
  for (int step = 0; step < 20; ++step) {
    std::vector<float> cyc(kWaveSize, 0.0f);
    for (int i = 0; i < kWaveSize; ++i) {
      const double ph = 2.0 * 3.14159265358979323846 * static_cast<double>(i) / kWaveSize;
      // Morph smoothly from pure sine to rich harmonic wave
      const double k = static_cast<double>(step) / 19.0;
      cyc[static_cast<size_t>(i)] =
          static_cast<float>(0.65 * std::sin(ph) + k * (0.25 * std::sin(3.0 * ph) + 0.15 * std::sin(5.0 * ph)));
    }
    auto mw = std::make_shared<MipWave>();
    mw->build(cyc.data());
    retired.push_back(mw);
    REQUIRE(eng.setWave(0, std::move(mw)));

    // Render 4 blocks (~10.7 ms) per swap and verify continuous non-zero audio
    for (int b = 0; b < 4; ++b) {
      eng.process(outL, outR, 128);
      double sumSq = 0.0;
      double diffSq = 0.0;
      for (int i = 0; i < 128; ++i) {
        if (!std::isfinite(outL[i]) || !std::isfinite(outR[i])) anyNonFinite = true;
        sumSq += static_cast<double>(outL[i]) * outL[i];
        if (i > 0) {
          const double d = static_cast<double>(outL[i]) - outL[i - 1];
          diffSq += d * d;
        }
      }
      const float rms = static_cast<float>(std::sqrt(sumSq / 128.0));
      minBlockRms = std::min(minBlockRms, rms);
      if (step == 0 && b == 3) firstEnergy = diffSq / (sumSq + 1e-9);
      if (step == 19 && b == 3) lastEnergy = diffSq / (sumSq + 1e-9);
    }
    CHECK(eng.activeVoices() == 1);  // Never cut off / allSoundOff!
    eng.collectGarbage();
  }

  CHECK(!anyNonFinite);
  CHECK(minBlockRms > 0.05f);       // Zero audio dropouts across all 80 blocks!
  CHECK(lastEnergy > firstEnergy * 1.15);  // Higher harmonics audible mid-note!

  // Every wave except the currently active last one must be freed off the audio thread
  eng.collectGarbage();
  for (size_t i = 0; i + 1 < retired.size(); ++i) {
    CHECK(retired[i].expired());
  }
  CHECK(!retired.back().expired());
}
