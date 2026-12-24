// v0.99.4 Web PAINT tests:
// - ImageGrid::rebuildColumns == build (bit for bit)
// - painted PNG round trip: the file reads back to the very same grid and canvas
// - Synth::setImageSlotMemory / commitImageSlot (live swap, then the file)
// - image guides follow the Image Synth row frequencies
// - Web: capabilities.paint, /paint.js, state, begin / stroke / commit (stale,
//   shared), develop edits, develop presets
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
#include <random>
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

#include "core/develop.h"
#include "core/engine.h"
#include "core/resources.h"
#include "modes/imagesynth.h"
#include "paint_image.h"
#include "patch_meta.h"
#include "resource_loader.h"
#include "synth.h"
#include "viz_data.h"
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
  const fs::path p = fs::path(OG_TEST_TMP_DIR) / ("og_v0994_" + std::string(name) + "_" + std::to_string(++seq));
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p);
  return p.string();
}

bool sameGrid(const ImageGrid& a, const ImageGrid& b) {
  if (a.cols() != b.cols() || a.color() != b.color()) return false;
  for (int pl = 0; pl < ImageGrid::kPlanes; ++pl)
    for (int r = 0; r < ImageGrid::kRows; ++r)
      for (int c = 0; c < a.cols(); ++c)
        if (a.at(pl, r, c) != b.at(pl, r, c)) return false;
  return true;
}

std::vector<uint8_t> randomCanvas(int cols, uint32_t seed) {
  std::mt19937 rng(seed);
  std::vector<uint8_t> v(static_cast<size_t>(cols) * kPaintRows * 3);
  for (auto& x : v) x = static_cast<uint8_t>(rng() & 0xFF);
  return v;
}

ImageData randomImage(int w, int h, uint32_t seed) {
  std::mt19937 rng(seed);
  ImageData img;
  img.width = w;
  img.height = h;
  img.channels = 3;
  img.pixels.resize(static_cast<size_t>(w) * h * 3);
  for (auto& x : img.pixels) x = static_cast<float>(rng() & 0xFF) / 255.0f;
  return img;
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
  std::string req = method + " " + path +
                    " HTTP/1.1\r\n"
                    "Host: 127.0.0.1:" +
                    std::to_string(port) +
                    "\r\n"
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
    const size_t end = hdr.find(';', ck + 12);
    const size_t eol = hdr.find("\r\n", ck + 12);
    const size_t cut = std::min(end, eol);
    if (cut != std::string::npos) r.cookie = hdr.substr(ck + 12, cut - (ck + 12));
  }
  return r;
}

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

Patch imageSynthPatch() {
  Patch p = makeInitPatch();
  p.channels[0].setMode(SynthMode::ImageSynth);
  p.channels[0].setParam("image", 1);
  return p;
}

struct PaintHarness {
  std::string root;
  Engine engine;
  ui::Synth synth;
  platform::WebServer server;
  std::atomic<bool> runUi{true};
  std::thread uiThread;
  int port = 0;
  std::string cookie;

  explicit PaintHarness(const char* name, int paintIdleEndMs = 180000) : root(freshDir(name)), synth(engine) {
    fs::create_directories(fs::path(root) / "Patches");
    fs::create_directories(fs::path(root) / "Images");
    engine.prepare(48000.0, 256);
    synth.setBackgroundEdits(false);
    synth.setSettingsDir(root);
    synth.scanData(root);
    synth.setPatchFromCard(imageSynthPatch(), PatchMeta{});

    platform::WebServerConfig cfg;
    cfg.paths.dataDir = root;
    cfg.paths.factoryDir = (fs::path(OG_SOURCE_DIR) / "patches" / "factory").string();
    cfg.paths.webDir = (fs::path(OG_SOURCE_DIR) / "assets" / "web").string();
    cfg.langDir = (fs::path(OG_SOURCE_DIR) / "lang").string();
    cfg.port = 0;
    cfg.bindAddr = "127.0.0.1";
    cfg.fixedPinForTest = "123456";
    cfg.paintIdleEndMs = paintIdleEndMs;
    std::string err;
    REQUIRE(server.start(cfg, &err));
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

  ~PaintHarness() {
    runUi.store(false);
    if (uiThread.joinable()) uiThread.join();
    server.stop();
    std::error_code ec;
    og::waitForDiskWrites();  // v0.99.30: the disk thread may still write web_sessions.json there
    fs::remove_all(root, ec);
  }

  Resp post(const std::string& path, const json& body) { return httpCall(port, "POST", path, body.dump(), cookie); }
  Resp get(const std::string& path) { return httpCall(port, "GET", path, "", cookie); }
};

}  // namespace

// --- core -----------------------------------------------------------------------

TEST(paint, rebuild_columns_matches_build) {
  for (int w : {200, 1024}) {
    ImageData img = randomImage(w, ImageGrid::kRows, 7u + static_cast<uint32_t>(w));
    ImageGrid g;
    g.build(img);
    // Change a band of columns, rebuild just those, compare with a full build.
    std::mt19937 rng(3);
    const int c0 = w / 5, c1 = w / 5 + 37;
    for (int y = 0; y < img.height; ++y)
      for (int x = c0; x < c1; ++x)
        for (int c = 0; c < 3; ++c)
          img.pixels[(static_cast<size_t>(y) * img.width + x) * 3 + c] = static_cast<float>(rng() & 0xFF) / 255.0f;
    g.rebuildColumns(img, c0, c1);
    ImageGrid full;
    full.build(img);
    CHECK(sameGrid(g, full));
  }
}

TEST(paint, layout_for_new_and_small_pictures) {
  const PaintLayout a = paintLayoutFor(1024, kPaintNewAspect);
  CHECK_EQ(a.fileWidth(), 1024);
  CHECK_EQ(a.fileHeight(), 512);
  const PaintLayout b = paintLayoutFor(64, kPaintNewAspect);
  CHECK_EQ(b.fileWidth(), 256);  // widened 4x (2:1 at 128 rows)
  CHECK_EQ(b.fileHeight(), 128);
  CHECK_EQ(b.colRepeat, 4);
  for (int cols : kPaintColumnChoices) {
    const PaintLayout l = paintLayoutFor(cols, kPaintNewAspect);
    CHECK(l.valid());
    CHECK(l.fileWidth() <= kPaintMaxSide);
    CHECK(l.fileHeight() <= kPaintMaxSide);
    CHECK_EQ(l.fileHeight() % kPaintRows, 0);
    CHECK_NEAR(static_cast<double>(l.fileWidth()) / l.fileHeight(), 2.0, 1e-9);
  }
  // A photo's aspect (4:3) at 1024 columns: 1024 x 768.
  const PaintLayout c = paintLayoutFor(1024, 4.0f / 3.0f);
  CHECK_EQ(c.fileWidth(), 1024);
  CHECK_EQ(c.fileHeight(), 768);
}

TEST(paint, png_round_trip_is_exact) {
  const std::string dir = freshDir("png");
  uint32_t seed = 11;
  for (int cols : kPaintColumnChoices) {
    for (float aspect : {kPaintNewAspect, 4.0f / 3.0f, 0.75f}) {
      const PaintLayout layout = paintLayoutFor(cols, aspect);
      const std::vector<uint8_t> rgb = randomCanvas(cols, ++seed);
      // What sounds while painting.
      ImageData live;
      paintCanvasToImage(layout, rgb.data(), live, 0, cols);
      ImageGrid liveGrid;
      liveGrid.build(live);
      // What sounds after the file is read.
      const std::string path = (fs::path(dir) / ("p" + std::to_string(cols) + "_" + std::to_string(seed) + ".png")).string();
      std::string err;
      REQUIRE(writePaintPng(path, layout, rgb.data(), &err));
      ImageData file;
      REQUIRE(loadImageFile(path, file, err));
      CHECK_EQ(file.width, layout.fileWidth());
      CHECK_EQ(file.height, layout.fileHeight());
      ImageGrid fileGrid;
      fileGrid.build(file);
      CHECK(sameGrid(liveGrid, fileGrid));
      CHECK_NEAR(liveGrid.aspect(), fileGrid.aspect(), 1e-6);
      // Painting over it again gives back the very same canvas (the layout tag).
      PaintLayout tag;
      REQUIRE(readPaintLayoutTag(path, tag));
      CHECK_EQ(tag.cols, cols);
      PaintLayout back;
      std::vector<uint8_t> rgbBack;
      REQUIRE(paintCanvasFromImage(file, back, rgbBack, &tag));
      CHECK_EQ(back.cols, cols);
      CHECK_EQ(back.colRepeat, layout.colRepeat);
      CHECK_EQ(back.rowRepeat, layout.rowRepeat);
      CHECK(rgbBack == rgb);
    }
  }
  // A plain picture with no tag: one painted column per file column.
  {
    const PaintLayout l4 = paintLayoutFor(64, kPaintNewAspect);
    std::vector<uint8_t> black(64 * kPaintRows * 3, 0);
    ImageData img;
    paintCanvasToImage(l4, black.data(), img, 0, 64);
    PaintLayout back;
    std::vector<uint8_t> v;
    REQUIRE(paintCanvasFromImage(img, back, v));
    CHECK_EQ(back.cols, 256);
    CHECK_EQ(back.colRepeat, 1);
  }
  // A photo (not 128 x k rows) is not taken for a painted picture.
  const ImageData photo = randomImage(300, 200, 5);
  PaintLayout l;
  std::vector<uint8_t> v;
  CHECK(!paintCanvasFromImage(photo, l, v));
  std::error_code ec;
  fs::remove_all(dir, ec);
}

TEST(paint, partial_canvas_update_matches_full) {
  const PaintLayout layout = paintLayoutFor(256, kPaintNewAspect);
  std::vector<uint8_t> rgb = randomCanvas(256, 21);
  ImageData img;
  paintCanvasToImage(layout, rgb.data(), img, 0, layout.cols);
  ImageGrid g;
  g.build(img);
  for (int y = 10; y < 90; ++y)
    for (int x = 40; x < 60; ++x) rgb[(static_cast<size_t>(y) * 256 + x) * 3 + 1] = 200;
  paintCanvasToImage(layout, rgb.data(), img, 40, 60);
  g.rebuildColumns(img, 40 * layout.colRepeat, 60 * layout.colRepeat);
  ImageData full;
  paintCanvasToImage(layout, rgb.data(), full, 0, layout.cols);
  ImageGrid fg;
  fg.build(full);
  CHECK(sameGrid(g, fg));
}

TEST(paint, synth_memory_then_commit) {
  const std::string root = freshDir("synth");
  Engine engine;
  engine.prepare(48000.0, 256);
  ui::Synth synth(engine);
  synth.setBackgroundEdits(false);
  synth.setSettingsDir(root);
  synth.scanData(root);
  synth.setPatchFromCard(imageSynthPatch(), PatchMeta{});

  const PaintLayout layout = paintLayoutFor(128, kPaintNewAspect);
  const std::vector<uint8_t> rgb = randomCanvas(128, 31);
  ImageData img;
  paintCanvasToImage(layout, rgb.data(), img, 0, layout.cols);
  auto grid = std::make_shared<ImageGrid>();
  grid->build(img);

  const uint64_t rev0 = synth.imagePixelsRevision(0);
  synth.setImageSlotMemory(0, grid, grid, DevelopSettings{}, {layout.fileWidth(), layout.fileHeight()});
  CHECK(synth.imagePixelsRevision(0) > rev0);
  auto live = synth.slotImage(0, false);
  REQUIRE(live != nullptr);
  CHECK(live.get() == grid.get());
  float buf[256]{}, bufR[256]{};
  engine.process(buf, bufR, 256);  // the swap reaches the audio side

  const std::string rel = std::string(kPaintFolder) + "/PAINT_001.png";
  std::string err;
  REQUIRE(writePaintPng((fs::path(root) / rel).string(), layout, rgb.data(), &err));
  synth.commitImageSlot(0, rel);
  const auto devEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
  while (synth.developPending() && std::chrono::steady_clock::now() < devEnd) {
    engine.process(buf, bufR, 256);
    synth.pollLoad();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  synth.pollLoad();
  CHECK(std::string(synth.patch().images[0].source.data()) == rel);
  auto after = synth.slotImage(0, false);
  REQUIRE(after != nullptr);
  CHECK(sameGrid(*after, *grid));
  const auto fsz = synth.slotImageFileSize(0);
  CHECK_EQ(fsz.first, layout.fileWidth());
  CHECK_EQ(fsz.second, layout.fileHeight());
  std::error_code ec;
  fs::remove_all(root, ec);
}

TEST(paint, guides_follow_image_synth_rows) {
  Patch p = imageSynthPatch();
  p.channels[0].setParam("mapping", 1);  // semitone
  p.images[0].set("Images/x.png");
  const auto users = ui::imageGuideUsers(p, 0);
  REQUIRE(users.size() == 1u);
  CHECK(users[0].label == "A IMAGE SYNTH");
  const ui::ImageGuides g = ui::imageGuides(p, users[0], 120.0, nullptr);
  REQUIRE(g.valid);
  CHECK(g.imageSynth);
  CHECK(g.notes);
  REQUIRE(!g.bands.empty());
  ImageSynthPitch pitch;
  pitch.rows = static_cast<int>(g.bands.size());
  pitch.mapping = 1;
  pitch.lowNote = p.channels[0].param("low_note");
  pitch.spread = p.channels[0].param("spread");
  // Bands are listed top (high) to bottom (low).
  const int n = static_cast<int>(g.bands.size());
  for (int b = 0; b < n; ++b) CHECK_NEAR(g.bands[static_cast<size_t>(n - 1 - b)].hz, imageSynthRowFrequency(pitch, b), 1e-6);
  for (int b = 0; b + 1 < n; ++b) CHECK(g.bands[static_cast<size_t>(b)].y1 <= g.bands[static_cast<size_t>(b + 1)].y0 + 1e-6f);
  // No user: nothing to draw.
  const auto none = ui::imageGuideUsers(p, 2);
  CHECK(none.empty());
}

TEST(paint, develop_frame_crop_and_flip) {
  DevelopSettings d;
  DevelopFrame f = developFrame(d, 256);
  CHECK(!f.cropped);
  CHECK_NEAR(f.x0, 0.0, 1e-9);
  CHECK_NEAR(f.x1, 256.0, 1e-9);  // grid columns
  CHECK_NEAR(f.y1, 128.0, 1e-9);
  CHECK(!f.flipH);
}

// --- Web ------------------------------------------------------------------------

TEST(web_paint, hello_script_and_state) {
  PaintHarness h("state");
  const Resp hello = h.get("/api/hello");
  REQUIRE(hello.status == 200);
  CHECK(RESPONSE_JSON(hello.body)["capabilities"]["paint"].get<bool>());
  const Resp js = httpCall(h.port, "GET", "/paint.js");
  REQUIRE(js.status == 200);
  CHECK(js.body.find("window.OGPaint") != std::string::npos);

  const Resp st = h.get("/api/paint/state?slot=1");
  REQUIRE(st.status == 200);
  const json j = RESPONSE_JSON(st.body);
  CHECK(j["ok"].get<bool>());
  CHECK_EQ(j["slots"].size(), 4u);
  CHECK(j["presets"].size() >= 1u);
  CHECK_EQ(j["columns"].size(), 5u);
  CHECK(j["sel"]["guides"]["valid"].get<bool>());
  CHECK_EQ(j["sel"]["rows"].size(), 5u);  // BASIC CURVE DETAIL FX CROP
  CHECK(h.get("/api/paint/state?slot=9").status == 400);
}

TEST(web_paint, blank_stroke_commit_and_stale) {
  PaintHarness h("stroke");
  const Resp b = h.post("/api/paint/begin", {{"slot", 1}, {"mode", "blank"}, {"cols", 256}});
  REQUIRE(b.status == 200);
  const json bj = RESPONSE_JSON(b.body);
  const uint64_t sid = bj["session"].get<uint64_t>();
  CHECK_EQ(bj["cols"].get<int>(), 256);
  CHECK_EQ(bj["fileW"].get<int>(), 256);
  CHECK_EQ(bj["fileH"].get<int>(), 128);

  // A 16 x 8 white rectangle at column 100, row 60.
  std::vector<uint8_t> rect(16 * 8 * 3, 255);
  const Resp s = h.post("/api/paint/stroke", {{"session", sid}, {"x", 100}, {"y", 60}, {"w", 16}, {"h", 8}, {"rgb", b64(rect)}});
  REQUIRE(s.status == 200);
  // The UI thread took the live grid.
  std::shared_ptr<const ImageGrid> live;
  for (int i = 0; i < 100; ++i) {
    live = h.synth.slotImage(0, true);
    if (live && live->cols() == 256 && live->at(ImageGrid::Luma, 63, 105) > 0.99f) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  REQUIRE(live != nullptr);
  CHECK_EQ(live->cols(), 256);
  CHECK(live->at(ImageGrid::Luma, 63, 105) > 0.99f);
  CHECK(live->at(ImageGrid::Luma, 10, 10) < 0.01f);
  // Out of range.
  CHECK(h.post("/api/paint/stroke", {{"session", sid}, {"x", 250}, {"y", 0}, {"w", 16}, {"h", 1}, {"rgb", b64(std::vector<uint8_t>(48, 1))}}).status == 400);

  const Resp c = h.post("/api/paint/commit", {{"session", sid}});
  REQUIRE(c.status == 200);
  const json cj = RESPONSE_JSON(c.body);
  const std::string rel = cj["path"].get<std::string>();
  CHECK(rel == "Images/Paint/PAINT_001.png");
  CHECK(fs::exists(fs::path(h.root) / rel));
  bool named = false;
  for (int i = 0; i < 200 && !named; ++i) {
    named = std::string(h.synth.patch().images[0].source.data()) == rel;
    if (!named) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  CHECK(named);
  // The file reads back to the painted grid.
  ImageData file;
  std::string err;
  REQUIRE(loadImageFile((fs::path(h.root) / rel).string(), file, err));
  ImageGrid fg;
  fg.build(file);
  CHECK(sameGrid(fg, *live));

  // A second session (another browser): the first one's strokes are stale.
  const Resp b2 = h.post("/api/paint/begin", {{"slot", 1}, {"mode", "slot"}});
  REQUIRE(b2.status == 200);
  const json b2j = RESPONSE_JSON(b2.body);
  CHECK(b2j["target"].get<std::string>() == rel);  // painting the same file again
  CHECK_EQ(b2j["cols"].get<int>(), 256);
  const Resp old = h.post("/api/paint/stroke", {{"session", sid}, {"x", 0}, {"y", 0}, {"w", 1}, {"h", 1}, {"rgb", b64({1, 2, 3})}});
  CHECK(old.status == 409);
  CHECK(RESPONSE_JSON(old.body)["stale"].get<bool>());
}

// v0.99.4 review: leaving PAINT ends the session (its copies released); the
// sounding picture stays. Ending twice, or a session that is not the current one, changes nothing.
TEST(web_paint, end_releases_session) {
  PaintHarness h("end");
  const Resp b = h.post("/api/paint/begin", {{"slot", 1}, {"mode", "blank"}, {"cols", 128}});
  REQUIRE(b.status == 200);
  const uint64_t sid = RESPONSE_JSON(b.body)["session"].get<uint64_t>();
  std::vector<uint8_t> rect(8 * 8 * 3, 255);
  REQUIRE(h.post("/api/paint/stroke", {{"session", sid}, {"x", 10}, {"y", 10}, {"w", 8}, {"h", 8}, {"rgb", b64(rect)}}).status == 200);

  // A commit (the slot is pointed at the written file) does not end the session.
  REQUIRE(h.post("/api/paint/commit", {{"session", sid}}).status == 200);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));
  REQUIRE(h.post("/api/paint/stroke", {{"session", sid}, {"x", 20}, {"y", 20}, {"w", 8}, {"h", 8}, {"rgb", b64(rect)}}).status == 200);
  for (int i = 0; i < 5; ++i) REQUIRE(h.post("/api/paint/commit", {{"session", sid}}).status == 200);
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  REQUIRE(h.post("/api/paint/stroke", {{"session", sid}, {"x", 30}, {"y", 20}, {"w", 8}, {"h", 8}, {"rgb", b64(rect)}}).status == 200);


  // Another id: the current session stays.
  const Resp other = h.post("/api/paint/end", {{"session", sid + 100}});
  REQUIRE(other.status == 200);
  CHECK(!RESPONSE_JSON(other.body)["ended"].get<bool>());

  const Resp e = h.post("/api/paint/end", {{"session", sid}});
  REQUIRE(e.status == 200);
  CHECK(RESPONSE_JSON(e.body)["ended"].get<bool>());
  const Resp e2 = h.post("/api/paint/end", {{"session", sid}});
  REQUIRE(e2.status == 200);
  CHECK(!RESPONSE_JSON(e2.body)["ended"].get<bool>());

  // A stroke of the ended session: 409, ended because the page left (the browser begins again quietly).
  const Resp s = h.post("/api/paint/stroke", {{"session", sid}, {"x", 0}, {"y", 0}, {"w", 1}, {"h", 1}, {"rgb", b64({1, 2, 3})}});
  CHECK(s.status == 409);
  const json sj = RESPONSE_JSON(s.body);
  CHECK(sj["stale"].get<bool>());
  CHECK(sj.value("ended", std::string()) == "left");
  const Resp c = h.post("/api/paint/commit", {{"session", sid}});
  CHECK(c.status == 409);

  // The state says no session; the picture still sounds.
  const Resp st = h.get("/api/paint/state?slot=1");
  REQUIRE(st.status == 200);
  CHECK(!RESPONSE_JSON(st.body)["session"]["active"].get<bool>());
  std::shared_ptr<const ImageGrid> live = h.synth.slotImage(0, true);
  REQUIRE(live != nullptr);
  CHECK(live->cols() >= 128);

  // Painting again begins a new session.
  const Resp b2 = h.post("/api/paint/begin", {{"slot", 1}, {"mode", "slot"}});
  REQUIRE(b2.status == 200);
  const uint64_t sid2 = RESPONSE_JSON(b2.body)["session"].get<uint64_t>();
  CHECK(sid2 != sid);
  CHECK(h.post("/api/paint/stroke", {{"session", sid2}, {"x", 0}, {"y", 0}, {"w", 1}, {"h", 1}, {"rgb", b64({1, 2, 3})}}).status == 200);
}

// Nobody painted for a while (a browser gone without a word): the device ends
// the session. The slot naming another picture (another patch, a file chosen) ends it too.
TEST(web_paint, idle_and_slot_change_end_session) {
  PaintHarness h("idle", 800);
  const Resp b = h.post("/api/paint/begin", {{"slot", 1}, {"mode", "blank"}, {"cols", 128}});
  REQUIRE(b.status == 200);
  const uint64_t sid = RESPONSE_JSON(b.body)["session"].get<uint64_t>();
  // Strokes keep it alive (each well below 800 ms even under parallel load).
  for (int i = 0; i < 4; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    REQUIRE(h.post("/api/paint/stroke", {{"session", sid}, {"x", i}, {"y", 0}, {"w", 1}, {"h", 1}, {"rgb", b64({9, 9, 9})}}).status == 200);
  }
  // Wait for the 800 ms idle timeout to end the session.
  const auto idleEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
  while (std::chrono::steady_clock::now() < idleEnd) {
    const Resp st = httpCall(h.port, "GET", "/api/paint/state", "", h.cookie);
    if (st.status == 200 && !RESPONSE_JSON(st.body)["session"]["active"].get<bool>()) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
  }
  const Resp s = h.post("/api/paint/stroke", {{"session", sid}, {"x", 0}, {"y", 0}, {"w", 1}, {"h", 1}, {"rgb", b64({1, 2, 3})}});
  CHECK(s.status == 409);
  CHECK(RESPONSE_JSON(s.body).value("ended", std::string()) == "idle");

  // The slot names another picture: ended ("slot": the browser says the slot changed).
  PaintHarness h2("slotchg");
  const Resp c = h2.post("/api/paint/begin", {{"slot", 1}, {"mode", "blank"}, {"cols", 128}});
  REQUIRE(c.status == 200);
  const uint64_t sid2 = RESPONSE_JSON(c.body)["session"].get<uint64_t>();
  REQUIRE(h2.post("/api/paint/commit", {{"session", sid2}}).status == 200);
  const PaintLayout lay = paintLayoutFor(128, kPaintNewAspect);
  std::vector<uint8_t> px(static_cast<size_t>(128) * kPaintRows * 3, 40);
  std::string err;
  REQUIRE(writePaintPng((fs::path(h2.root) / "Images" / "other.png").string(), lay, px.data(), &err));
  const Resp a = h2.post("/api/panel/structure", {{"action", "assign_material"}, {"kind", "image"}, {"ch", -1}, {"slot", 0},
                                                  {"procSlot", -1}, {"path", "Images/other.png"}});
  REQUIRE(a.status == 200);
  const auto slotEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
  while (std::chrono::steady_clock::now() < slotEnd) {
    const Resp st = httpCall(h2.port, "GET", "/api/paint/state", "", h2.cookie);
    if (st.status == 200 && !RESPONSE_JSON(st.body)["session"]["active"].get<bool>()) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  const Resp s2 = h2.post("/api/paint/stroke", {{"session", sid2}, {"x", 0}, {"y", 0}, {"w", 1}, {"h", 1}, {"rgb", b64({1, 2, 3})}});
  CHECK(s2.status == 409);
  CHECK(RESPONSE_JSON(s2.body).value("ended", std::string()) == "slot");
}

TEST(web_paint, save_as_and_shared_file) {
  PaintHarness h("shared");
  // A painted picture (64 columns, widened 4x in the file).
  const PaintLayout layout = paintLayoutFor(64, kPaintNewAspect);
  const std::vector<uint8_t> rgb = randomCanvas(64, 41);
  std::string err;
  REQUIRE(writePaintPng((fs::path(h.root) / "Images/Paint/LOOK.png").string(), layout, rgb.data(), &err));
  // Assign it via HTTP so the UI thread owns Synth exclusively (no data race).
  REQUIRE(h.post("/api/panel/structure", {{"action", "assign_material"}, {"kind", "image"}, {"ch", -1}, {"slot", 0},
                                          {"procSlot", -1}, {"path", "Images/Paint/LOOK.png"}})
              .status == 200);
  const auto loadEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
  while (std::chrono::steady_clock::now() < loadEnd) {
    const Resp ps = httpCall(h.port, "GET", "/api/panel/state", "", h.cookie);
    if (ps.status == 200) {
      const json pj = RESPONSE_JSON(ps.body);
      if (pj.contains("resources") && pj["resources"].contains("images") &&
          !pj["resources"]["images"].empty() &&
          pj["resources"]["images"][0].get<std::string>() == "Images/Paint/LOOK.png") {
        break;
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
  }
  const Resp b = h.post("/api/paint/begin", {{"slot", 1}, {"mode", "slot"}});
  REQUIRE(b.status == 200);
  const json bj = RESPONSE_JSON(b.body);
  CHECK_EQ(bj["cols"].get<int>(), 64);  // read back exactly (widened 4x in the file)
  CHECK(bj["target"].get<std::string>() == "Images/Paint/LOOK.png");
  const uint64_t sid = bj["session"].get<uint64_t>();
  // Save under a new name.
  const Resp sa = h.post("/api/paint/commit", {{"session", sid}, {"saveAs", "LOOK_B"}});
  REQUIRE(sa.status == 200);
  CHECK(RESPONSE_JSON(sa.body)["path"].get<std::string>() == "Images/Paint/LOOK_B.png");
  CHECK(fs::exists(fs::path(h.root) / "Images/Paint/LOOK_B.png"));
  // Saving as an existing name asks first.
  const Resp ex = h.post("/api/paint/commit", {{"session", sid}, {"saveAs", "LOOK"}});
  CHECK(ex.status == 409);
  CHECK(RESPONSE_JSON(ex.body)["exists"].get<bool>());
  CHECK(h.post("/api/paint/commit", {{"session", sid}, {"saveAs", "../x"}}).status == 400);
}

TEST(web_paint, develop_edits_and_presets) {
  PaintHarness h("develop");
  REQUIRE(h.post("/api/paint/begin", {{"slot", 1}, {"mode", "blank"}, {"cols", 128}}).status == 200);
  const Resp st = h.get("/api/paint/state?slot=1");
  REQUIRE(st.status == 200);
  const json rows = RESPONSE_JSON(st.body)["sel"]["rows"];
  const json r0 = rows[0]["rows"][0];
  const double hi = r0["hi"].get<double>();
  const Resp d = h.post("/api/paint/develop", {{"slot", 1}, {"edits", json::array({json::array({0, 0, hi})})}});
  REQUIRE(d.status == 200);
  const json dj = RESPONSE_JSON(d.body);
  CHECK(!dj["identity"].get<bool>());
  CHECK_NEAR(dj["rows"][0]["rows"][0]["v"].get<double>(), hi, 1e-6);
  CHECK(!isIdentity(h.synth.patch().images[0].develop));

  // A tone curve.
  const Resp cv = h.post("/api/paint/develop", {{"slot", 1}, {"curve", json::array({json::array({0, 0}), json::array({128, 200}), json::array({255, 255})})}});
  REQUIRE(cv.status == 200);
  const json cj = RESPONSE_JSON(cv.body)["curve"];
  CHECK_EQ(cj["points"].size(), 3u);
  CHECK_EQ(cj["lut"].size(), 129u);
  CHECK(cj["lut"][64].get<double>() > 0.6);

  // Save a preset, then the same name again asks.
  const Resp ps = h.post("/api/paint/preset", {{"action", "save"}, {"slot", 1}, {"name", "My Look"}});
  REQUIRE(ps.status == 200);
  CHECK(fs::exists(fs::path(h.root) / "DevelopPresets" / "My Look.json"));
  CHECK(h.post("/api/paint/preset", {{"action", "save"}, {"slot", 1}, {"name", "My Look"}}).status == 409);
  // Reset the panel, then apply the preset back.
  REQUIRE(h.post("/api/paint/develop", {{"slot", 1}, {"resetPanel", 0}}).status == 200);
  const Resp ap = h.post("/api/paint/preset", {{"action", "apply"}, {"slot", 1}, {"name", "My Look"}});
  REQUIRE(ap.status == 200);
  CHECK_NEAR(RESPONSE_JSON(ap.body)["rows"][0]["rows"][0]["v"].get<double>(), hi, 1e-6);
  CHECK(h.post("/api/paint/preset", {{"action", "apply"}, {"slot", 1}, {"name", "nope"}}).status == 404);
}
