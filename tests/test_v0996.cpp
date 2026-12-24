// v0.99.6 Web Editor: playing from the PC's keyboard (POST /api/keys).
// - /keys.js is served; the device's layout (A = C4 at octave 4, the Q row
//   the black keys) and its octave / transpose, through the device's KeyRouter
// - a key's release ends the note its press started (even after an octave move)
// - repeats never retrigger; allOff ends every Web note; a page silent for
//   3 s while holding keys has its notes ended; releaseWebKeys leaves none
#include "test.h"
#include "disk_writer.h"

#include <atomic>
#include <chrono>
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
#include "core/patch.h"
#include "key_router.h"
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
  const fs::path p = fs::path(OG_TEST_TMP_DIR) / ("og_v0996_" + std::string(name) + "_" + std::to_string(++seq));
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
  if (method == "POST") {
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
    const size_t end = hdr.find(';', ck + 12);
    const size_t eol = hdr.find("\r\n", ck + 12);
    const size_t cut = std::min(end, eol);
    if (cut != std::string::npos) r.cookie = hdr.substr(ck + 12, cut - (ck + 12));
  }
  return r;
}

struct KeysHarness {
  std::string root;
  Engine engine;
  ui::Synth synth;
  ui::KeyRouter router;
  platform::WebServer server;
  std::atomic<bool> runUi{true};
  std::thread uiThread;
  int port = 0;
  std::string cookie;

  // imagePatch: channel A plays image slot 1 with Image Synth (for PAINT).
  explicit KeysHarness(const char* name, bool imagePatch = false) : root(freshDir(name)), synth(engine) {
    fs::create_directories(fs::path(root) / "Patches");
    fs::create_directories(fs::path(root) / "Images");
    engine.prepare(48000.0, 256);
    synth.setBackgroundEdits(false);
    synth.setSettingsDir(root);
    synth.scanData(root);
    if (imagePatch) {
      Patch p = makeInitPatch();
      p.channels[0].setMode(SynthMode::ImageSynth);
      p.channels[0].setParam("image", 1);
      synth.setPatchFromCard(p, PatchMeta{});
    } else {
      synth.useInitPatch();
    }
    router.setEngine(&engine);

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
    server.setKeyRouter(&router);
    port = server.boundPort();
    REQUIRE(port > 0);
    server.pumpUi(synth, 100.0, 5, 0.0f, 0.0f);

    uiThread = std::thread([this]() {
      const auto t0 = std::chrono::steady_clock::now();
      float bufL[256]{}, bufR[256]{};
      while (runUi.load()) {
        engine.process(bufL, bufR, 256);
        synth.pollLoad();
        const double ms =
            110.0 + std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        server.pumpUi(synth, ms, 5, 0.0f, 0.0f);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(40));

    const Resp login = httpCall(port, "POST", "/api/auth/login", "{\"pin\":\"123456\"}");
    REQUIRE(login.status == 200);
    cookie = login.cookie;
    REQUIRE(!cookie.empty());
  }

  ~KeysHarness() {
    runUi.store(false);
    if (uiThread.joinable()) uiThread.join();
    server.stop();
    std::error_code ec;
    og::waitForDiskWrites();  // v0.99.30: the disk thread may still write web_sessions.json there
    fs::remove_all(root, ec);
  }

  json keys(const json& events, bool allOff = false) {
    // A failed call gives {"ok":false}: the checks that read it then fail.
    const Resp r = httpCall(port, "POST", "/api/keys", json{{"events", events}, {"allOff", allOff}}.dump(), cookie);
    const json j = json::parse(r.body, nullptr, false);
    if (r.status != 200 || j.is_discarded() || !j.value("ok", false)) return json{{"ok", false}};
    return j;
  }
};

json ev(const char* k, bool d) { return json{{"k", k}, {"d", d}}; }

std::string b64(const std::vector<uint8_t>& in) {
  static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  size_t i = 0;
  for (; i + 2 < in.size(); i += 3) {
    const uint32_t v = (in[i] << 16) | (in[i + 1] << 8) | in[i + 2];
    out += t[(v >> 18) & 63];
    out += t[(v >> 12) & 63];
    out += t[(v >> 6) & 63];
    out += t[v & 63];
  }
  if (i < in.size()) {
    uint32_t v = in[i] << 16;
    if (i + 1 < in.size()) v |= in[i + 1] << 8;
    out += t[(v >> 18) & 63];
    out += t[(v >> 12) & 63];
    out += i + 1 < in.size() ? t[(v >> 6) & 63] : '=';
    out += '=';
  }
  return out;
}

}  // namespace

TEST(web_keys, layout_and_note_on_off) {
  KeysHarness h("layout");

  const Resp js = httpCall(h.port, "GET", "/keys.js");
  REQUIRE(js.status == 200);
  REQUIRE(js.body.find("window.OGKeys") != std::string::npos);

  // Signed out: refused.
  REQUIRE(httpCall(h.port, "POST", "/api/keys", "{\"events\":[]}").status == 401);
  REQUIRE(httpCall(h.port, "POST", "/api/keys", "not json", h.cookie).status == 400);

  // The device's layout at octave 4: A = C4, W = C#4, L = D5, P = D#5.
  json j = h.keys(json::array());
  REQUIRE(j["octave"].get<int>() == 4);
  REQUIRE(j["transpose"].get<int>() == 0);
  REQUIRE(j["map"]["a"].get<int>() == 60);
  REQUIRE(j["map"]["w"].get<int>() == 61);
  REQUIRE(j["map"]["k"].get<int>() == 72);
  REQUIRE(j["map"]["l"].get<int>() == 74);
  REQUIRE(j["map"]["p"].get<int>() == 75);
  REQUIRE(j["map"]["q"].get<int>() == -1);  // piano layout: Q plays nothing
  REQUIRE(j["held"].empty());

  j = h.keys(json::array({ev("a", true), ev("e", true)}));
  REQUIRE(j["held"].size() == 2u);
  {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
    while (h.engine.activeVoices() < 2 && std::chrono::steady_clock::now() < end) {
      std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
  }
  REQUIRE(h.engine.activeVoices() >= 2);

  // Unknown keys are left out ("z", digits, words).
  j = h.keys(json::array({ev("z", true), ev("1", true), ev("space", true)}));
  REQUIRE(j["held"].size() == 2u);

  j = h.keys(json::array({ev("a", false), ev("e", false)}));
  REQUIRE(j["held"].empty());
}

TEST(web_keys, octave_transpose_and_release_after_move) {
  KeysHarness h("octave");

  // N: octave down (the device's own octave).
  json j = h.keys(json::array({ev("n", true), ev("n", false)}));
  REQUIRE(j["octave"].get<int>() == 3);
  REQUIRE(h.router.octave() == 3);
  REQUIRE(j["map"]["a"].get<int>() == 48);

  // N + M together: back to octave 4.
  j = h.keys(json::array({ev("n", true), ev("m", true), ev("m", false), ev("n", false)}));
  REQUIRE(j["octave"].get<int>() == 4);

  // B: transpose +1 (the notes move with it).
  j = h.keys(json::array({ev("b", true), ev("b", false)}));
  REQUIRE(j["transpose"].get<int>() == 1);
  REQUIRE(j["map"]["a"].get<int>() == 61);
  j = h.keys(json::array({ev("v", true), ev("v", false)}));
  REQUIRE(j["transpose"].get<int>() == 0);

  // Hold A (C4), move the octave up, let A go: the C4 it started ends.
  j = h.keys(json::array({ev("a", true)}));
  REQUIRE(j["held"].size() == 1u);
  REQUIRE(j["held"][0].get<int>() == 60);
  j = h.keys(json::array({ev("m", true), ev("m", false)}));
  REQUIRE(j["octave"].get<int>() == 5);
  REQUIRE(j["held"][0].get<int>() == 60);
  j = h.keys(json::array({ev("a", false)}));
  REQUIRE(j["held"].empty());
}

TEST(web_keys, repeats_all_off_and_timeout) {
  KeysHarness h("safety");

  // A repeated press never retriggers or stacks a second note.
  json j = h.keys(json::array({ev("s", true), ev("s", true), ev("s", true)}));
  REQUIRE(j["held"].size() == 1u);
  j = h.keys(json::array({ev("s", true)}));
  REQUIRE(j["held"].size() == 1u);

  // allOff (the page lost focus) ends every Web note, before the events with it.
  j = h.keys(json::array({ev("d", true), ev("f", true)}));
  REQUIRE(j["held"].size() == 3u);
  j = h.keys(json::array(), true);
  REQUIRE(j["held"].empty());
  j = h.keys(json::array({ev("g", true)}), true);
  REQUIRE(j["held"].size() == 1u);

  // A page that went silent for 3 s while holding a key: its note is ended.
  // Poll activeVoices() without sending /api/keys (which would reset the 3 s timer).
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(3100));
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
    while (h.engine.activeVoices() > 0 && std::chrono::steady_clock::now() < end) {
      std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
  }
  j = h.keys(json::array());
  REQUIRE(j["held"].empty());

  // A held pitch key is let go too (the N + M pair is not left half pressed).
  j = h.keys(json::array({ev("h", true), ev("n", true)}));
  REQUIRE(h.router.octave() == 3);
  j = h.keys(json::array(), true);  // releaseWebKeys, on the UI thread (as Session::stopWeb calls it)
  REQUIRE(j["held"].empty());
  j = h.keys(json::array({ev("m", true), ev("m", false)}));
  REQUIRE(j["octave"].get<int>() == 4);  // M alone: up one, not the pair's reset
  REQUIRE(j["held"].empty());
}

// v0.99.6 review: painting while playing from the PC's keyboard. The end of a
// stroke writes the picture and names it in the slot (/api/paint/commit);
// that must not stop the notes sounding (it used to prepare the patch again,
// and the engine's patch swap ends every voice).
TEST(web_keys, paint_commit_keeps_notes) {
  KeysHarness h("paint", true);
  json j = h.keys(json::array({ev("a", true), ev("g", true)}));
  REQUIRE(j["held"].size() == 2u);
  {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
    while (h.engine.activeVoices() < 2 && std::chrono::steady_clock::now() < end) {
      std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
  }
  REQUIRE(h.engine.activeVoices() >= 2);
  const uint32_t swaps0 = h.engine.stats().patchSwaps;

  auto post = [&](const char* path, const json& body) {
    return httpCall(h.port, "POST", path, body.dump(), h.cookie);
  };
  const Resp b = post("/api/paint/begin", {{"slot", 1}, {"mode", "blank"}, {"cols", 128}});
  REQUIRE(b.status == 200);
  const uint64_t sid = RESPONSE_JSON(b.body)["session"].get<uint64_t>();
  std::vector<uint8_t> rect(16 * 8 * 3, 255);
  for (int s = 0; s < 3; ++s) {
    // Keepalive /api/keys so the 3 s key-inactivity timeout never fires under heavy parallel disk I/O.
    (void)h.keys(json::array());
    REQUIRE(post("/api/paint/stroke", {{"session", sid}, {"x", 10 + 20 * s}, {"y", 20}, {"w", 16}, {"h", 8}, {"rgb", b64(rect)}}).status == 200);
    REQUIRE(post("/api/paint/commit", {{"session", sid}}).status == 200);  // the end of each stroke
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    REQUIRE(h.engine.activeVoices() >= 2);
  }
  REQUIRE(h.engine.stats().patchSwaps == swaps0);  // no patch swap: the painted picture plays as it is
  // The slot names the written file; check via /api/panel/state (avoids racing uiThread on synth.patch()).
  bool slotNamedPaint = false;
  {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
    while (std::chrono::steady_clock::now() < end) {
      const Resp ps = httpCall(h.port, "GET", "/api/panel/state", "", h.cookie);
      if (ps.status == 200) {
        const json pj = RESPONSE_JSON(ps.body);
        if (pj.contains("resources") && pj["resources"].contains("images") &&
            !pj["resources"]["images"].empty() &&
            pj["resources"]["images"][0].get<std::string>().rfind("Images/Paint/", 0) == 0) {
          slotNamedPaint = true;
          break;
        }
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
  }
  REQUIRE(slotNamedPaint);

  j = h.keys(json::array({ev("a", false), ev("g", false)}));
  REQUIRE(j["held"].empty());
}

// v0.99.6 review: the device's keys of PLAY besides the notes. Z / X bend and
// Space sustain while held, the soft keys 5 ARP / 6 LATCH / 7 HOLD toggle and
// 8 GLITCH while pressed (SET > KEYBOARD's default); allOff ends what is held.
TEST(web_keys, bend_sustain_and_soft_keys) {
  KeysHarness h("soft");
  json j = h.keys(json::array({ev("5", true), ev("5", false)}));
  REQUIRE(j.value("ok", false));
  CHECK(j["arp"].get<bool>());
  CHECK(!j["glitchToggle"].get<bool>());
  j = h.keys(json::array({ev("5", true), ev("5", true), ev("5", false)}));  // a repeat toggles once
  CHECK(!j["arp"].get<bool>());
  j = h.keys(json::array({ev("6", true), ev("6", false), ev("7", true), ev("7", false)}));
  CHECK(j["latch"].get<bool>());
  CHECK(j["hold"].get<bool>());
  j = h.keys(json::array({ev("6", true), ev("6", false), ev("7", true), ev("7", false)}));
  CHECK(!j["latch"].get<bool>());
  CHECK(!j["hold"].get<bool>());

  // GLITCH while pressed.
  j = h.keys(json::array({ev("8", true)}));
  CHECK(j["glitch"].get<bool>());
  j = h.keys(json::array({ev("8", true)}));  // a repeat
  CHECK(j["glitch"].get<bool>());
  j = h.keys(json::array({ev("8", false)}));
  CHECK(!j["glitch"].get<bool>());

  // Bend, sustain and GLITCH held, then the page loses focus: all of it ends.
  j = h.keys(json::array({ev("z", true), ev("x", true), ev("space", true), ev("8", true), ev("a", true)}));
  CHECK(j["glitch"].get<bool>());
  CHECK_EQ(j["held"].size(), 1u);
  j = h.keys(json::array(), true);
  CHECK(!j["glitch"].get<bool>());
  CHECK(j["held"].empty());
  // Releases after allOff change nothing (the keys are not held any more).
  j = h.keys(json::array({ev("z", false), ev("space", false), ev("8", false)}));
  CHECK(!j["glitch"].get<bool>());
}

// v0.99.6 review: the device changing the octave (N / M on its own keys)
// reaches the page at once, on the SSE "keys" event.
TEST(web_keys, sse_keys_event_on_device_octave) {
  KeysHarness h("sse");
  TestSock s = socket(AF_INET, SOCK_STREAM, 0);
  REQUIRE(s != static_cast<TestSock>(-1));
#ifdef _WIN32
  DWORD tmo = 200;
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tmo), sizeof tmo);
#else
  timeval tmo{0, 200000};
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tmo, sizeof tmo);
#endif
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<uint16_t>(h.port));
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  REQUIRE(connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0);
  const std::string req = "GET /api/events HTTP/1.1\r\nHost: 127.0.0.1\r\nCookie: " + h.cookie + "\r\n\r\n";
  REQUIRE(send(s, req.data(), static_cast<int>(req.size()), 0) > 0);
  auto readFor = [&](int ms, const std::string& want) {
    std::string out;
    char buf[4096];
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end) {
      const int n = static_cast<int>(recv(s, buf, sizeof buf, 0));
      if (n > 0) out.append(buf, static_cast<size_t>(n));
      if (out.find(want) != std::string::npos) break;
    }
    return out;
  };
  // The first one comes as the page connects.
  std::string got = readFor(1500, "event: keys");
  CHECK(got.find("event: keys") != std::string::npos);
  CHECK(got.find("\"octave\":4") != std::string::npos);

  // M on the device's own keys (the router, as the key thread does).
  h.router.pitchKey(ui::Key::M, true);
  h.router.pitchKey(ui::Key::M, false);
  got = readFor(1500, "\"octave\":5");
  CHECK(got.find("event: keys") != std::string::npos);
  CHECK(got.find("\"octave\":5") != std::string::npos);
  CHECK(got.find("\"a\":72") != std::string::npos);  // A plays C5 now
  closeTestSock(s);
}

// v0.99.6 (2): the notes ringing on after their keys were let go (Space
// sustain, LATCH) are in the keys state ("sounding"), for the page's picture.
TEST(web_keys, sounding_notes_after_release) {
  KeysHarness h("sounding");
  auto has = [](const json& j, int n) {
    if (!j.contains("sounding")) return false;
    for (const auto& v : j["sounding"])
      if (v.get<int>() == n) return true;
    return false;
  };
  auto waitSounding = [&](int note, bool expectPresent, int maxMs = 4000) {
    json last;
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(maxMs);
    while (std::chrono::steady_clock::now() < end) {
      last = h.keys(json::array());
      if (has(last, note) == expectPresent) return last;
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return last;
  };
  // Space held: A let go rings on.
  h.keys(json::array({ev("space", true), ev("a", true)}));
  CHECK(has(waitSounding(60, true), 60));
  h.keys(json::array({ev("a", false)}));
  std::this_thread::sleep_for(std::chrono::milliseconds(80));
  json j = waitSounding(60, true);
  CHECK(j["held"].empty());
  CHECK(has(j, 60));
  h.keys(json::array({ev("space", false)}));
  CHECK(!has(waitSounding(60, false), 60));

  // LATCH on: D let go rings on until LATCH goes off.
  h.keys(json::array({ev("6", true), ev("6", false), ev("d", true), ev("d", false)}));
  j = waitSounding(64, true);
  CHECK(j["latch"].get<bool>());
  CHECK(has(j, 64));
  h.keys(json::array({ev("6", true), ev("6", false)}));
  CHECK(!has(waitSounding(64, false), 64));
}
