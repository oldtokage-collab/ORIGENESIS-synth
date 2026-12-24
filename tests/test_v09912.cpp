// v0.99.1.2: Web Editor PANEL/KNOBS full editing & VOICE mouth cross-section tests:
// - VOICE f1_trim / f2_trim / f3_trim display renames (OPEN/TONGUE/TONE TRIM),
//   expanded -50..+50% range, JSON key preservation, DSP finiteness at ±50%,
//   and shared ui/viz_data::computeVoiceMouth geometry across a/i/u/e/o/n + TRIM.
// - PERF STEP per-step NOTE/OCT/VEL/GATE editing, SLOT 1..8 switching, RAND/CLEAR.
// - PERF ARP / Topbar TEMPO editing.
// - VOICE romaji lyrics text + LOOP/STOP + reset + invalid-token feedback.
// - MOD Matrix route add / edit / delete (SOURCE/DEST/VIA/MidiCC).
// - Patch Common (VOICES / MONO MODE / PATCH GAIN) live editing.
// - PERF KEY (Patch::key), TAPE (Tape Stop + hold), and LOOP (Phrase Looper + commands).
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <exception>
#include <filesystem>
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
#include "core/params.h"
#include "core/patch.h"
#include "core/scales.h"
#include "modes/mode.h"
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
  const fs::path p = fs::path(OG_TEST_TMP_DIR) / ("v09912_" + std::string(name));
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
  std::string out;
  char buf[4096];
  for (;;) {
    const int n = static_cast<int>(recv(s, buf, sizeof buf, 0));
    if (n <= 0) break;
    out.append(buf, static_cast<size_t>(n));
  }
  closeTestSock(s);
  return out;
}

struct Resp {
  int status = 0;
  std::string headers;
  std::string body;
};

Resp httpCall(int port, const std::string& method, const std::string& path,
              const std::string& body = "", const std::string& cookie = "") {
  std::string req = method + " " + path + " HTTP/1.1\r\n"
                    "Host: 127.0.0.1:" + std::to_string(port) + "\r\n"
                    "Connection: close\r\n";
  if (!cookie.empty()) req += "Cookie: " + cookie + "\r\n";
  if (method == "POST") {
    req += "X-OG-Web: 1\r\n";
    req += "Content-Type: application/json\r\n";
    req += "Content-Length: " + std::to_string(body.size()) + "\r\n";
  }
  req += "\r\n" + body;
  const std::string raw = sendRawHttp(port, req);
  Resp r;
  const size_t sep = raw.find("\r\n\r\n");
  if (sep == std::string::npos) return r;
  r.headers = raw.substr(0, sep);
  r.body = raw.substr(sep + 4);
  const size_t sp1 = r.headers.find(' ');
  if (sp1 != std::string::npos) r.status = std::atoi(r.headers.c_str() + sp1 + 1);
  return r;
}

std::string extractSessionCookie(const std::string& headers) {
  const std::string needle = "Set-Cookie: og_session=";
  const size_t p = headers.find(needle);
  if (p == std::string::npos) return "";
  const size_t start = p + 12;
  size_t end = headers.find(';', start);
  if (end == std::string::npos) end = headers.find("\r\n", start);
  return headers.substr(start, end - start);
}

struct PanelFixture {
  std::string dir;
  og::Engine engine;
  og::ui::Synth synth;
  og::platform::WebServer server;
  std::atomic<bool> stop{false};
  std::atomic<int> deviceVoices{0};  // v0.99.35: > 0: the device's own screen sets VOICES (and GAIN -3 dB)
  std::thread uiThread;
  std::string cookie;
  int port = 0;

  explicit PanelFixture(const char* name) : dir(freshDir(name)), synth(engine) {
    fs::create_directories(dir + "/Patches");
    engine.prepare(48000.0);
    synth.setBackgroundEdits(false);
    synth.setSettingsDir(dir);
    synth.useInitPatch();
    float l[64]{}, r[64]{};
    engine.process(l, r, 64);

    og::platform::WebServerConfig cfg;
    cfg.paths.dataDir = dir;
    cfg.paths.factoryDir = dir + "/factory";
    cfg.paths.webDir = std::string(OG_SOURCE_DIR) + "/assets/web";
    cfg.langDir = std::string(OG_SOURCE_DIR) + "/lang";
    cfg.port = 0;
    cfg.bindAddr = "127.0.0.1";
    cfg.fixedPinForTest = "123456";
    std::string err;
    CHECK(server.start(cfg, &err));
    port = server.boundPort();
    CHECK(port > 0);
    server.pumpUi(synth, 100.0, 5, 0.0f, 0.0f);
    uiThread = std::thread([this]() {
      double ms = 110.0;
      float bl[128]{}, br[128]{};
      while (!stop.load()) {
        engine.process(bl, br, 128);
        if (const int v = deviceVoices.exchange(0)) {
          synth.setPatchVoices(v);
          synth.setPatchGainDb(-3.0f);
        }
        server.pumpUi(synth, ms, 5, 0.0f, 0.0f);
        ms += 10.0;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    const Resp lr = httpCall(port, "POST", "/api/auth/login", "{\"pin\":\"123456\"}");
    cookie = extractSessionCookie(lr.headers);
  }

  ~PanelFixture() {
    stop.store(true);
    if (uiThread.joinable()) uiThread.join();
    server.stop();
  }

  // Polls GET `path` until `ready` accepts the answer: edits are applied by the
  // UI thread on its next pump, so a fixed sleep raced with a busy machine
  // (v0.99.4). Gives up after `timeoutMs` and returns the last answer, so the
  // checks that follow report what was actually there.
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
};

}  // namespace

TEST(web_panel2, voice_trim_and_mouth) {
  // 1) Verify ParamLayout keys preserved, labels renamed, range expanded to -50..+50%, default 0.
  const ParamLayout& lay = *modeOps(SynthMode::Voice).layout;
  const int i1 = lay.find("f1_trim");
  const int i2 = lay.find("f2_trim");
  const int i3 = lay.find("f3_trim");
  CHECK(i1 >= 0 && i2 >= 0 && i3 >= 0);
  CHECK(paramLabel(lay.params[i1]) == "OPEN TRIM");
  CHECK(paramLabel(lay.params[i2]) == "TONGUE TRIM");
  CHECK(paramLabel(lay.params[i3]) == "TONE TRIM");
  CHECK_NEAR(lay.params[i1].min, -50.0f, 1e-4f);
  CHECK_NEAR(lay.params[i1].max, 50.0f, 1e-4f);
  CHECK_NEAR(lay.params[i1].def, 0.0f, 1e-4f);
  CHECK_NEAR(lay.params[i2].min, -50.0f, 1e-4f);
  CHECK_NEAR(lay.params[i2].max, 50.0f, 1e-4f);
  CHECK_NEAR(lay.params[i3].min, -50.0f, 1e-4f);
  CHECK_NEAR(lay.params[i3].max, 50.0f, 1e-4f);

  // 2) Verify computeVoiceMouth geometry across a, i, u, e, o, nasal n, and TRIM shifts.
  ui::VoiceMouthViz ma, mi, mu, mo, mn, mTrim;
  ui::computeVoiceMouth(0.0f, 0.0f, 0.0f, false, ma);  // a
  ui::computeVoiceMouth(1.0f, 0.0f, 0.0f, false, mi);  // i
  ui::computeVoiceMouth(2.0f, 0.0f, 0.0f, false, mu);  // u
  ui::computeVoiceMouth(4.0f, 0.0f, 0.0f, false, mo);  // o
  ui::computeVoiceMouth(0.0f, 0.0f, 0.0f, true, mn);   // nasal n
  ui::computeVoiceMouth(3.0f, 40.0f, 40.0f, false, mTrim);
  ui::VoiceMouthViz me;
  ui::computeVoiceMouth(3.0f, 0.0f, 0.0f, false, me);

  CHECK(ma.jawOpen > 0.75f);
  CHECK(mi.jawOpen < 0.20f);
  CHECK(mi.tongueFront > 0.80f);
  CHECK(mo.tongueFront < 0.15f);
  CHECK(mo.lipRound > 0.80f);
  CHECK(mu.lipRound > 0.40f && mu.lipRound < mo.lipRound);
  CHECK(mn.nasal);
  CHECK(mn.lowerLipY - mn.upperLipY <= 0.04f);
  CHECK(mTrim.dotY > me.dotY);   // +40% OPEN TRIM moves dot down (more open)
  CHECK(mTrim.dotX < me.dotX);   // +40% TONGUE TRIM moves dot left (more front)
  CHECK(ma.roof.size() >= 10 && ma.jaw.size() >= 15 && ma.tongue.size() >= 15);
  CHECK(ma.floor.size() == ma.tongue.size());
  for (size_t k = 0; k < ma.tongue.size(); ++k) {
    CHECK(ma.tongue[k].second <= ma.floor[k].second + 1e-4f);  // tongue never bleeds below oral floor
  }
  // Verify 70 ms smooth articulatory transition a -> i (intermediate pose strictly between a and i).
  ui::VoiceMouthPose cur = ma.pose;
  CHECK(ui::stepVoiceMouthPose(cur, mi.pose, 70.0f, 70.0f));
  CHECK(cur.open < ma.pose.open && cur.open > mi.pose.open);
  CHECK(cur.tongueFront > ma.pose.tongueFront && cur.tongueFront < mi.pose.tongueFront);
  CHECK(cur.tongueHigh > ma.pose.tongueHigh && cur.tongueHigh < mi.pose.tongueHigh);

  // Verify envelope-driven rest/open dynamics and consonant articulation (s, k, m, p, h, r).
  ui::VoiceMouthPose pRest, pSA, pSMid, pSDone, pKA, pMA, pPA, pHA, pRA;
  ui::applyVoiceMouthDynamics(ma.pose, 0.0f, 0, 1000.0f, pRest);
  CHECK(pRest.open < 0.06f);  // lightly closed when silent
  ui::applyVoiceMouthDynamics(ma.pose, 1.0f, static_cast<int>(Consonant::S), 20.0f, pSA);
  ui::applyVoiceMouthDynamics(ma.pose, 1.0f, static_cast<int>(Consonant::S), 82.0f, pSMid);
  ui::applyVoiceMouthDynamics(ma.pose, 1.0f, static_cast<int>(Consonant::S), 160.0f, pSDone);
  CHECK(pSA.open < 0.20f && pSA.tongueFront > 0.85f && pSA.tongueHigh > 0.85f);
  CHECK(pSMid.open > pSA.open && pSMid.open < pSDone.open);
  CHECK(pSDone.open > 0.85f && pSDone.tongueHigh < 0.20f);
  ui::applyVoiceMouthDynamics(ma.pose, 1.0f, static_cast<int>(Consonant::K), 20.0f, pKA);
  CHECK(pKA.tongueFront < 0.20f && pKA.tongueHigh > 0.85f);  // velar back-tongue raise
  ui::applyVoiceMouthDynamics(ma.pose, 1.0f, static_cast<int>(Consonant::M), 20.0f, pMA);
  CHECK(pMA.open < 0.02f && pMA.nasal > 0.50f);              // bilabial closed + nasal
  ui::applyVoiceMouthDynamics(ma.pose, 1.0f, static_cast<int>(Consonant::P), 20.0f, pPA);
  CHECK(pPA.open < 0.02f && pPA.nasal < 0.10f);              // bilabial stop (oral)
  ui::applyVoiceMouthDynamics(ma.pose, 1.0f, static_cast<int>(Consonant::H), 20.0f, pHA);
  CHECK(pHA.open > 0.45f);                                   // aspirate stays open
  ui::applyVoiceMouthDynamics(ma.pose, 1.0f, static_cast<int>(Consonant::R), 15.0f, pRA);
  CHECK(pRA.tongueFront > 0.85f && pRA.tongueHigh > 0.80f);  // alveolar flap
  ui::VoiceMouthViz mvSA;
  ui::buildVoiceMouthFromPose(pSA, 0.5f, 0.5f, mvSA);
  for (size_t k = 0; k < mvSA.tongue.size(); ++k) {
    CHECK(mvSA.tongue[k].second <= mvSA.floor[k].second + 1e-4f);
  }

  // 3) Audio stability at extreme +-50% TRIM settings.
  Engine eng;
  eng.prepare(48000.0, 256);
  Patch p = makeInitPatch();
  p.channels[0].enabled = true;
  p.channels[0].mode = SynthMode::Voice;
  lay.defaults(p.channels[0].params.data(), kMaxModeParams);
  p.channels[0].params[static_cast<size_t>(i1)] = 50.0f;
  p.channels[0].params[static_cast<size_t>(i2)] = -50.0f;
  p.channels[0].params[static_cast<size_t>(i3)] = 50.0f;
  auto* pp = new PreparedPatch();
  preparePatch(p, *pp, nullptr, 48000.0);
  eng.setPrepared(pp);
  eng.postEvent(Event::noteOn(60, 0.9f));
  float outL[256], outR[256];
  double energy = 0.0;
  for (int b = 0; b < 30; ++b) {
    eng.process(outL, outR, 256);
    for (int i = 0; i < 256; ++i) {
      CHECK(std::isfinite(outL[i]) && std::isfinite(outR[i]));
      energy += static_cast<double>(outL[i]) * outL[i];
    }
  }
  CHECK(energy > 1e-4);
}

TEST(web_panel2, step_tempo_and_lyrics) {
  PanelFixture fx("step_lyrics");
  CHECK(!fx.cookie.empty());

  // Switch CH A to VOICE so /api/panel/viz returns mouth geometry too.
  const Resp sr = httpCall(fx.port, "POST", "/api/panel/structure",
                           R"({"action":"channel_mode","ch":0,"enabled":true,"mode":8})", fx.cookie);
  CHECK(sr.status == 200);
  fx.waitFor("/api/panel/viz", [](const json& j) { return j.at("channels").at(0).at("src").at("kind") == "voice"; });

  // Edit lyrics text + STOP mode + invalid token feedback.
  const Resp lr = httpCall(fx.port, "POST", "/api/panel/structure",
                           R"({"action":"lyrics","text":"sa ku ra xyz n","loop":false,"reset":false})", fx.cookie);
  CHECK(lr.status == 200);
  const json lj = RESPONSE_JSON(lr.body);
  CHECK(lj["ok"] == true);
  CHECK(lj["count"] == 4);  // sa, ku, ra, n (xyz skipped)
  CHECK(lj["end"] == 1);
  CHECK(lj["romaji"].size() == 4);
  CHECK(lj["errors"].size() >= 1);

  const json vj = fx.waitFor("/api/panel/viz", [](const json& j) {
    const json& src = j.at("channels").at(0).at("src");
    return src.at("kind") == "voice" && src.at("mouth").at("tng").is_array();
  });
  CHECK(vj["channels"][0]["src"]["kind"] == "voice");
  CHECK(vj["channels"][0]["src"]["mouth"].is_object());
  CHECK(vj["channels"][0]["src"]["mouth"]["tng"].is_array());

  // Edit TEMPO & STEP per-step fields (NOTE/OCT/VEL/GATE) + switch pattern slot.
  const Resp br = httpCall(fx.port, "POST", "/api/panel/batch",
                           R"({"clientId":"t1","seq":1,"commit":true,"edits":[
                             {"t":"bpm","v":138.5},
                             {"t":"st","u":0,"i":0,"v":3},
                             {"t":"st","u":0,"i":1,"v":2},
                             {"t":"st","u":0,"i":2,"v":115},
                             {"t":"st","u":0,"i":3,"v":150}
                           ]})", fx.cookie);
  CHECK(br.status == 200);

  const json sj1 = fx.waitFor("/api/panel/state", [](const json& j) {
    return std::fabs(j.at("tempo").get<double>() - 138.5) < 0.1 && j.at("perf").at("steps").at(0).at(3) == 150;
  });
  CHECK_NEAR(sj1["tempo"].get<double>(), 138.5, 0.1);
  CHECK(sj1["perf"]["steps"][0][0] == 3);
  CHECK(sj1["perf"]["steps"][0][1] == 2);
  CHECK(sj1["perf"]["steps"][0][2] == 115);
  CHECK(sj1["perf"]["steps"][0][3] == 150);

  // Switch to pattern slot 3, randomize, then clear.
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure", R"({"action":"step_slot","slot":3})", fx.cookie).status == 200);
  const json sj2 =
      fx.waitFor("/api/panel/state", [](const json& j) { return j.at("perf").at("stepSlot") == 3; });
  CHECK(sj2["perf"]["stepSlot"] == 3);
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure", R"({"action":"step_rand"})", fx.cookie).status == 200);
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure", R"({"action":"step_clear"})", fx.cookie).status == 200);
}

TEST(web_panel2, matrix_patch_common_and_key_tape_loop) {
  PanelFixture fx("mod_perf");
  CHECK(!fx.cookie.empty());

  // 1) Schema exposes modSources, scales, scaleCategories, keyMeta, tapeMeta, loopMeta.
  const json sc = RESPONSE_JSON(httpCall(fx.port, "GET", "/api/panel/schema", "", fx.cookie).body);
  CHECK(sc["modSources"].is_array() && sc["modSources"].size() == static_cast<size_t>(kModSourceCount));
  CHECK(sc["scales"].is_array() && sc["scales"].size() == static_cast<size_t>(kScaleCount));
  CHECK(sc["keyMeta"]["locks"].size() == static_cast<size_t>(kScaleLockCount));
  CHECK(sc["tapeMeta"]["modes"].size() == static_cast<size_t>(kTapeStopModeCount));
  CHECK(sc["loopMeta"]["lengths"].size() == static_cast<size_t>(kLooperLengthCount));

  // 2) Add matrix slot with MidiCC source (CC 74) and MidiCC via (CC 1), then delete it.
  const int ccId = static_cast<int>(ModSource::MidiCC);
  const int dstId = static_cast<int>(ModDest::ChALevel);
  const std::string addBody = json{
      {"action", "matrix_slot"}, {"slot", 2}, {"source", ccId}, {"dest", dstId},
      {"via", ccId}, {"sourceCc", 74}, {"viaCc", 1}, {"amount", 0.65}, {"clear", false},
  }.dump();
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure", addBody, fx.cookie).status == 200);

  const json s1 = fx.waitFor("/api/panel/state", [](const json& j) {
    const json& m = j.at("matrix").at(2);
    return m.at("assigned") == true && m.at("srcCc") == 74 && m.at("viaCc") == 1;
  });
  CHECK(s1["modDests"].is_array() && s1["modDests"].size() == static_cast<size_t>(kModDestCount - 3));
  CHECK(s1["matrix"][2]["assigned"] == true);
  CHECK(s1["matrix"][2]["srcId"] == ccId);
  CHECK(s1["matrix"][2]["dstId"] == dstId);
  CHECK(s1["matrix"][2]["srcCc"] == 74);
  CHECK(s1["matrix"][2]["viaCc"] == 1);
  CHECK_NEAR(s1["matrix"][2]["amt"].get<float>(), 0.65f, 1e-3f);

  CHECK(httpCall(fx.port, "POST", "/api/panel/structure",
                 R"({"action":"matrix_slot","slot":2,"clear":true})", fx.cookie).status == 200);
  const json s2 =
      fx.waitFor("/api/panel/state", [](const json& j) { return j.at("matrix").at(2).at("assigned") == false; });
  CHECK(s2["matrix"][2]["assigned"] == false);

  // 3) Patch Common (VOICES=4, MONO=Retrigger, GAIN=-6.0 dB) + PERF KEY + TAPE + LOOP.
  const Resp b = httpCall(fx.port, "POST", "/api/panel/batch",
                          R"({"clientId":"t2","seq":2,"commit":true,"edits":[
                            {"t":"pc","i":0,"v":4},
                            {"t":"pc","i":1,"v":1},
                            {"t":"pc","i":2,"v":-6.0},
                            {"t":"key","i":0,"v":2},
                            {"t":"key","i":2,"v":7},
                            {"t":"key","i":3,"v":5},
                            {"t":"key","i":4,"v":2},
                            {"t":"key","i":9,"v":35},
                            {"t":"tape","i":0,"v":2},
                            {"t":"tape","i":1,"v":750},
                            {"t":"tape","i":3,"v":65},
                            {"t":"loop","i":0,"v":2},
                            {"t":"loop","i":1,"v":2},
                            {"t":"loop","i":3,"v":80},
                            {"t":"loop","i":5,"v":1}
                          ]})", fx.cookie);
  CHECK(b.status == 200);

  // The batch is applied as a whole: wait for its first and last edits.
  const json s3 = fx.waitFor("/api/panel/state", [](const json& j) {
    return j.at("patchCommon").at("voices") == 4 && j.at("perf").at("loop").at("mute") == 1;
  });
  CHECK(s3["edited"] == true);
  CHECK(s3["patchCommon"]["voices"] == 4);
  CHECK(s3["patchCommon"]["monoMode"] == 1);
  CHECK_NEAR(s3["patchCommon"]["gainDb"].get<float>(), -6.0f, 1e-2f);
  CHECK(s3["perf"]["key"]["lock"] == 2);
  CHECK(s3["perf"]["key"]["root"] == 7);
  CHECK(s3["perf"]["key"]["scale"] == 5);
  CHECK(s3["perf"]["key"]["chord"] == 2);
  CHECK(s3["perf"]["key"]["strumMs"] == 35);
  CHECK(s3["perf"]["tape"]["mode"] == 2);
  CHECK(s3["perf"]["tape"]["stopMs"] == 750);
  CHECK(s3["perf"]["tape"]["curve"] == 65);
  CHECK(s3["perf"]["loop"]["source"] == 2);
  CHECK(s3["perf"]["loop"]["length"] == 2);
  CHECK(s3["perf"]["loop"]["feedback"] == 80);
  CHECK(s3["perf"]["loop"]["mute"] == 1);

  // Tape hold & loop command
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure", R"({"action":"tape_hold","held":true})", fx.cookie).status == 200);
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure", R"({"action":"tape_hold","held":false})", fx.cookie).status == 200);
  CHECK(httpCall(fx.port, "POST", "/api/panel/structure", R"({"action":"loop_cmd","cmd":"clear"})", fx.cookie).status == 200);
}

// v0.99.35: VOICES, MONO and GAIN changed on the device (A / B / C > AMP) reach the browser, and back.
TEST(web_panel2, patch_common_changed_on_the_device) {
  PanelFixture fx("common_device");
  fx.deviceVoices = 3;
  const json s = fx.waitFor("/api/panel/state", [](const json& j) { return j.at("patchCommon").at("voices") == 3; });
  CHECK(s["patchCommon"]["voices"] == 3);
  CHECK_NEAR(s["patchCommon"]["gainDb"].get<float>(), -3.0f, 1e-3f);
  CHECK(s["edited"] == true);
  CHECK(httpCall(fx.port, "POST", "/api/panel/batch",
                 R"({"clientId":"t9","seq":1,"commit":true,"edits":[{"t":"pc","i":0,"v":1},{"t":"pc","i":1,"v":1}]})", fx.cookie).status == 200);
  const json b = fx.waitFor("/api/panel/state", [](const json& j) { return j.at("patchCommon").at("monoMode") == 1; });
  CHECK(b["patchCommon"]["voices"] == 1);
}
