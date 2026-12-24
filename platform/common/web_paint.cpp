// ORIGENESIS Web Editor PAINT tab backend (v0.99.4, SPEC 11.1, 13.1, 19):
// - GET  /api/paint/state?slot=1..4&user=K : the image slots, the selected one
//        (its develop rows, tone curve, histogram), its pitch / time guides
//        mapped onto the painted picture, the presets, the painting session
// - GET  /api/paint/developed?slot=N      : the sounding (developed) picture, full size PNG
// - POST /api/paint/begin   : a painting session on a slot (its picture, or a new blank one)
// - POST /api/paint/stroke  : a changed rectangle of the canvas (8-bit RGB, base64) ->
//        grid rebuilt for those columns (+ develop) on this HTTP worker ->
//        Synth::setImageSlotMemory() -> Engine::setImage() lock-free. No file.
// - POST /api/paint/commit  : the canvas written to Images/Paint/*.png (atomic), the
//        slot names it (Synth::commitImageSlot, the painted grid taken over)
// - POST /api/paint/develop : develop rows / tone curve / reset -> Synth::setImageDevelop()
// - POST /api/paint/preset  : apply / save a develop preset (DevelopPresets/)
#include "web_server.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <thread>
#include <vector>

#include "core/develop.h"
#include "disk_writer.h"
#include "heap.h"
#include "develop_presets.h"
#include "image_write.h"
#include "img.h"
#include "material_path.h"
#include "material.h"
#include "modes/mode.h"
#include "paint_image.h"
#include "resource_loader.h"
#include "viz_data.h"
#include "web_json.h"
#include "web_security.h"

namespace og::platform {
namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;
using Panel = og::ui::ImgScreen::Panel;

double r4(double v) { return std::isfinite(v) ? std::round(v * 10000.0) / 10000.0 : 0.0; }

const char* const kPanelKeys[] = {"BASIC", "CURVE", "DETAIL", "FX", "CROP"};

// --- base64 (RFC 4648) ---------------------------------------------------------

const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string b64Encode(const uint8_t* d, size_t n) {
  std::string out;
  out.reserve((n + 2) / 3 * 4);
  for (size_t i = 0; i < n; i += 3) {
    const uint32_t v = (static_cast<uint32_t>(d[i]) << 16) | (i + 1 < n ? static_cast<uint32_t>(d[i + 1]) << 8 : 0u) |
                       (i + 2 < n ? static_cast<uint32_t>(d[i + 2]) : 0u);
    out += kB64[(v >> 18) & 63];
    out += kB64[(v >> 12) & 63];
    out += i + 1 < n ? kB64[(v >> 6) & 63] : '=';
    out += i + 2 < n ? kB64[v & 63] : '=';
  }
  return out;
}

bool b64Decode(const std::string& s, std::vector<uint8_t>& out) {
  static const std::array<int8_t, 256> table = [] {
    std::array<int8_t, 256> t{};
    t.fill(static_cast<int8_t>(-1));
    for (int i = 0; i < 64; ++i) t[static_cast<uint8_t>(kB64[i])] = static_cast<int8_t>(i);
    return t;
  }();
  out.clear();
  out.reserve(s.size() / 4 * 3);
  uint32_t acc = 0;
  int bits = 0;
  for (char ch : s) {
    if (ch == '=') break;
    const int8_t v = table[static_cast<uint8_t>(ch)];
    if (v < 0) {
      if (ch == '\n' || ch == '\r' || ch == ' ') continue;
      return false;
    }
    acc = (acc << 6) | static_cast<uint32_t>(v);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFF));
    }
  }
  return true;
}

std::string fileNameOf(const std::string& s) {
  const size_t p = s.find_last_of('/');
  return p == std::string::npos ? s : s.substr(p + 1);
}

std::string kindOf(const std::string& src) {
  if (src.empty()) return "";
  if (src.rfind("Images/Paint/", 0) == 0) return "PAINT";
  if (src.rfind("Images/Camera/", 0) == 0) return "CAMERA";
  return "FILE";
}

int slotParam(const HttpRequest& req) {
  try {
    return std::stoi(req.queryParam("slot"));
  } catch (...) {
    return 0;
  }
}

// The sounding picture's fractions (0..1) mapped onto the painted (undeveloped) picture.
struct FrameMap {
  float x0 = 0.0f, x1 = 1.0f, y0 = 0.0f, y1 = 1.0f;  // fractions of the painted picture
  bool flipH = false, flipV = false;
  float col(float u) const { return x0 + (flipH ? 1.0f - u : u) * (x1 - x0); }
  float row(float v) const { return y0 + (flipV ? 1.0f - v : v) * (y1 - y0); }
};

FrameMap frameMapOf(const og::DevelopSettings& d, int srcCols) {
  const og::DevelopFrame f = og::developFrame(d, srcCols);
  FrameMap m;
  const float w = static_cast<float>(std::max(1, srcCols));
  m.x0 = f.x0 / w;
  m.x1 = f.x1 / w;
  m.y0 = f.y0 / og::ImageGrid::kRows;
  m.y1 = f.y1 / og::ImageGrid::kRows;
  m.flipH = f.flipH;
  m.flipV = f.flipV;
  return m;
}

std::string noteName(float midi) {
  static const char* const kN[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  const int n = static_cast<int>(std::lround(midi));
  if (n < 0 || n > 127) return "";
  return std::string(kN[n % 12]) + std::to_string(n / 12 - 1);
}

json developRowsJson(const og::DevelopSettings& d) {
  json panels = json::array();
  for (int pi = 0; pi < og::ui::ImgScreen::kPanels; ++pi) {
    const Panel p = static_cast<Panel>(pi);
    json rows = json::array();
    for (int r = 0; r < og::ui::ImgScreen::rowCount(p); ++r) {
      const og::ui::ImgScreen::RowInfo info = og::ui::ImgScreen::rowInfo(p, r);
      rows.push_back({
          {"label", og::ui::ImgScreen::rowLabel(p, r)},
          {"kind", info.kind},
          {"lo", r4(info.lo)},
          {"hi", r4(info.hi)},
          {"step", r4(info.step)},
          {"big", r4(info.big)},
          {"def", r4(info.def)},
          {"dec", info.decimals},
          {"v", r4(og::ui::ImgScreen::rowGet(p, r, d))},
          {"text", og::ui::ImgScreen::rowValue(p, r, d)},
      });
    }
    panels.push_back({{"name", kPanelKeys[pi]}, {"rows", std::move(rows)}});
  }
  return panels;
}

json curveJson(const og::DevelopSettings& d) {
  json pts = json::array();
  for (int i = 0; i < d.curvePoints; ++i)
    pts.push_back({r4(d.curve[static_cast<size_t>(i)].x), r4(d.curve[static_cast<size_t>(i)].y)});
  std::array<float, 1025> lut{};
  og::toneCurveTable(d, lut);
  json l = json::array();
  for (int i = 0; i <= 128; ++i) l.push_back(r4(lut[static_cast<size_t>(i * 8)]));
  return json{{"points", std::move(pts)}, {"lut", std::move(l)}};
}

}  // namespace

// --- UI-thread commands ----------------------------------------------------------------

void WebServer::refreshPaintDevelop(const og::ui::Synth& synth) {
  const og::Patch& p = synth.patch();
  std::lock_guard<std::mutex> lk(paintDevMu_);
  for (int i = 0; i < og::kNumImageSlots; ++i) {
    PaintDevelopNow& d = paintDevNow_[static_cast<size_t>(i)];
    d.develop = p.images[static_cast<size_t>(i)].develop;
    d.seed = og::developSeed(p.seed, i);
  }
}

WebServer::PaintDevelopNow WebServer::paintDevelopNow(int slot) {
  std::lock_guard<std::mutex> lk(paintDevMu_);
  return paintDevNow_[static_cast<size_t>(std::clamp(slot, 0, og::kNumImageSlots - 1))];
}

WebServer::CmdResult WebServer::executePaintCommand(PendingCmd& cmd, og::ui::Synth& synth) {
  CmdResult r;
  refreshPaintDevelop(synth);
  const int slot = std::clamp(cmd.slot, 0, og::kNumImageSlots - 1);
  const og::Patch& p = synth.patch();
  const og::ImageSlot& im = p.images[static_cast<size_t>(slot)];
  const std::string source = im.source.data();

  if (cmd.name == "state") {
    json slots = json::array();
    for (int i = 0; i < og::kNumImageSlots; ++i) {
      const std::string src = p.images[static_cast<size_t>(i)].source.data();
      std::shared_ptr<const og::ImageGrid> g = synth.slotImage(i, true);
      int count = 0;
      const char letter = og::ui::ImgScreen::versionOf(p, i, &count);
      slots.push_back({
          {"slot", i + 1},
          {"source", src},
          {"name", fileNameOf(src)},
          {"kind", kindOf(src)},
          {"cols", g ? g->cols() : 0},
          {"version", count > 1 ? std::string(1, letter) : std::string()},
          {"developed", !og::isIdentity(p.images[static_cast<size_t>(i)].develop)},
          {"usedBy", og::ui::ImgScreen::usedBy(p, i)},
      });
    }
    std::shared_ptr<const og::ImageGrid> src = synth.slotImage(slot, true);
    std::shared_ptr<const og::ImageGrid> dev = synth.slotImage(slot, false);
    const std::pair<int, int> fsz = synth.slotImageFileSize(slot);
    const int srcCols = src ? src->cols() : 0;
    const og::DevelopSettings& d = im.develop;
    const FrameMap fm = frameMapOf(d, std::max(1, srcCols));

    // Guides of the chosen user, mapped onto the painted picture.
    const std::vector<og::ui::ImageGuideUser> users = og::ui::imageGuideUsers(p, slot);
    json jUsers = json::array();
    for (const auto& u : users) jUsers.push_back({{"ch", u.ch}, {"procSlot", u.procSlot}, {"label", u.label}});
    const int ui = users.empty() ? -1 : std::clamp(cmd.index, 0, static_cast<int>(users.size()) - 1);
    // Without a user: Image Synth's defaults (a picture still has a pitch to draw against).
    std::unique_ptr<og::Patch> probe;
    og::ui::ImageGuideUser user;
    const og::Patch* gp = &p;
    if (ui >= 0) {
      user = users[static_cast<size_t>(ui)];
    } else {
      probe.reset(new og::Patch(og::makeInitPatch()));
      probe->channels[0].enabled = true;
      probe->channels[0].mode = og::SynthMode::ImageSynth;
      const og::ParamLayout& lay = *og::modeOps(og::SynthMode::ImageSynth).layout;
      for (int k = 0; k < lay.count; ++k) probe->channels[0].params[static_cast<size_t>(k)] = lay.params[k].def;
      user = og::ui::ImageGuideUser{0, -1, ""};
      gp = probe.get();
    }
    const og::ui::ImageGuides g = og::ui::imageGuides(*gp, user, synth.tempo(), dev.get());
    json bands = json::array();
    for (const auto& b : g.bands) {
      float a = fm.row(b.y0), c = fm.row(b.y1);
      if (a > c) std::swap(a, c);
      bands.push_back({{"y0", r4(a)}, {"y1", r4(c)}, {"note", r4(b.note)}, {"name", noteName(b.note)}, {"hz", r4(b.hz)}});
    }
    json octs = json::array();
    for (const auto& o : g.octaves) octs.push_back({{"y", r4(fm.row(o.first))}, {"oct", o.second}});
    json guides = {
        {"valid", g.valid},
        {"user", ui},
        {"imageSynth", g.imageSynth},
        {"notes", g.notes},
        {"scale", g.scale},
        {"bands", std::move(bands)},
        {"octaves", std::move(octs)},
        {"synced", g.synced},
        {"beats", r4(g.beats)},
        {"seconds", r4(g.seconds)},
        {"u0", r4(fm.col(g.u0))},
        {"u1", r4(fm.col(g.u1))},
        {"frame", {{"x0", r4(fm.x0)}, {"x1", r4(fm.x1)}, {"y0", r4(fm.y0)}, {"y1", r4(fm.y1)}, {"flipH", fm.flipH},
                   {"flipV", fm.flipV}}},
    };
    float hist[64] = {};
    if (dev && !dev->empty()) og::ui::imageHistogram64(*dev, hist);
    json jh = json::array();
    for (float v : hist) jh.push_back(r4(v));
    json sel = {
        {"slot", slot + 1},
        {"source", source},
        {"name", fileNameOf(source)},
        {"kind", kindOf(source)},
        {"cols", srcCols},
        {"fileW", fsz.first},
        {"fileH", fsz.second},
        {"devCols", dev ? dev->cols() : 0},
        {"devAspect", r4(dev ? dev->aspect() : 0.0f)},
        {"identity", og::isIdentity(d)},
        {"rows", developRowsJson(d)},
        {"curve", curveJson(d)},
        {"hist", std::move(jh)},
        {"usedBy", og::ui::ImgScreen::usedBy(p, slot)},
        {"users", std::move(jUsers)},
        {"guides", std::move(guides)},
    };
    r.jsonBody = json{{"ok", true}, {"slots", std::move(slots)}, {"sel", std::move(sel)}, {"pending", synth.developPending()},
                      {"tempo", r4(synth.tempo())}}
                     .dump();
    return r;
  }

  if (cmd.name == "snapshot") {
    // The slot's picture for a new session (undeveloped grid, its file size).
    cmd.imgSrc = synth.slotImage(slot, true);
    const std::pair<int, int> fsz = synth.slotImageFileSize(slot);
    r.jsonBody = json{{"ok", true}, {"source", source}, {"fileW", fsz.first}, {"fileH", fsz.second}}.dump();
    return r;
  }

  if (cmd.name == "live" || cmd.name == "commit") {
    // A session begun on another picture of the slot (the device chose a file,
    // another patch was loaded) is stale: the browser begins again.
    if (cmd.path != source) {
      r.httpStatus = 409;
      r.jsonBody = json{{"ok", false}, {"stale", true}, {"error", "the image slot changed on the device"}}.dump();
      return r;
    }
    if (cmd.imgSrc) {
      synth.setImageSlotMemory(slot, cmd.imgSrc, cmd.imgDev ? cmd.imgDev : cmd.imgSrc, cmd.devVal,
                               {cmd.val2, cmd.val3});
    }
    if (cmd.name == "commit") synth.commitImageSlot(slot, cmd.newName);
    r.mutatedState = true;
    r.jsonBody = json{{"ok", true}, {"slot", slot + 1}, {"pending", synth.developPending()}}.dump();
    return r;
  }

  if (cmd.name == "develop") {
    og::DevelopSettings d = cmd.flag1 ? cmd.devVal : im.develop;  // flag1: replace all (a preset)
    if (!cmd.flag1) {
      if (cmd.valInt >= 0 && cmd.valInt < og::ui::ImgScreen::kPanels) {  // reset a panel
        const Panel pp = static_cast<Panel>(cmd.valInt);
        if (pp == Panel::Curve) {
          const og::DevelopSettings def;
          d.curvePoints = def.curvePoints;
          d.curve = def.curve;
        }
        for (int rr = 0; rr < og::ui::ImgScreen::rowCount(pp); ++rr) og::ui::ImgScreen::resetRow(pp, rr, d);
      }
      for (const auto& e : cmd.devEdits) {
        const int pi = static_cast<int>(e[0]);
        if (pi < 0 || pi >= og::ui::ImgScreen::kPanels) continue;
        og::ui::ImgScreen::rowSet(static_cast<Panel>(pi), static_cast<int>(e[1]), e[2], d);
      }
      if (cmd.hasCurve) {
        d.curvePoints = std::clamp(static_cast<int>(cmd.curvePts.size()), 2, og::kToneCurveMaxPoints);
        for (int i = 0; i < d.curvePoints; ++i) {
          d.curve[static_cast<size_t>(i)].x = cmd.curvePts[static_cast<size_t>(i)][0];
          d.curve[static_cast<size_t>(i)].y = cmd.curvePts[static_cast<size_t>(i)][1];
        }
      }
    }
    og::sanitize(d);
    synth.setImageDevelop(slot, d);
    r.mutatedState = true;
    const og::DevelopSettings& now = synth.patch().images[static_cast<size_t>(slot)].develop;
    r.jsonBody = json{{"ok", true},
                      {"rows", developRowsJson(now)},
                      {"curve", curveJson(now)},
                      {"identity", og::isIdentity(now)},
                      {"pending", synth.developPending()}}
                     .dump();
    return r;
  }

  if (cmd.name == "devsnap") {
    // The sounding picture as RGB bytes (as ChannelScreen::drawPicture shows it).
    std::shared_ptr<const og::ImageGrid> dev = synth.slotImage(slot, false);
    if (!dev || dev->empty()) {
      r.httpStatus = 404;
      r.jsonBody = "{\"ok\":false,\"error\":\"no image in slot\"}";
      return r;
    }
    cmd.imgDev = dev;  // read on the HTTP worker (grids are never changed once handed over)
    r.jsonBody = "{\"ok\":true}";
    return r;
  }

  r.httpStatus = 400;
  r.jsonBody = "{\"ok\":false,\"error\":\"unknown paint command\"}";
  return r;
}

// Ends the painting session: its canvas, decoded picture and the develop work
// buffers are released (the grid sounding in the slot is the patch's and stays).
void WebServer::endPaintLocked(const char* why) {
  if (paint_.active) {
    paintEndedId_ = paint_.id;
    paintEndedWhy_ = why;
  }
  paint_ = PaintSession{};
  paintDeveloper_ = og::ImageDeveloper{};
  paintTrimWanted_ = true;
}

std::string WebServer::paintStaleBodyLocked(uint64_t sid) const {
  json j = {{"ok", false}, {"stale", true}, {"error", "painting session ended"}};
  if (sid != 0 && sid == paintEndedId_) j["ended"] = paintEndedWhy_;
  return j.dump();
}

// "paint" SSE: the develop being prepared, the sounding picture of a slot changed.
void WebServer::pumpPaint(og::ui::Synth& synth) {
  refreshPaintDevelop(synth);
  // The painting session ends when its slot names another picture (another
  // patch, a file chosen on the device) or when nobody painted for a while
  // (a browser gone without a word). Never waits for a stroke being made.
  {
    std::unique_lock<std::mutex> lk(paintMu_, std::try_to_lock);
    if (lk.owns_lock() && paint_.active && paintCommitting_.load() == 0) {
      const og::Patch& p = synth.patch();
      const std::string src = p.images[static_cast<size_t>(std::clamp(paint_.slot, 0, og::kNumImageSlots - 1))].source.data();
      const auto idle = std::chrono::steady_clock::now() - paint_.used;
      if (src != paint_.source)
        endPaintLocked("slot");
      else if (idle >= std::chrono::milliseconds(std::max(1, cfg_.paintIdleEndMs)))
        endPaintLocked("idle");
    }
  }
  // Free heap goes back to the OS here (the UI thread), once per ended session.
  if (paintTrimWanted_.exchange(false)) releaseFreeHeap();
  const bool pending = synth.developPending();
  bool changed = pending != paintLastPending_;
  const uint64_t resRev = synth.resourcesRevision();
  const bool resChanged = (resRev != paintLastResRev_);
  paintLastResRev_ = resRev;
  const og::PatchResources* res = synth.resources();
  for (int i = 0; i < og::kNumImageSlots; ++i) {
    const size_t si = static_cast<size_t>(i);
    const og::ImageGrid* g = res ? res->images[si] : nullptr;
    const uint64_t px = synth.imagePixelsRevision(i);
    const bool pxChanged = (px != paintLastPixels_[si]);
    if (pxChanged) {
      paintLastPixels_[si] = px;
      changed = true;
    }
    // Track revisions as well as pointer identity: a freshly allocated
    // ImageGrid can reuse the freed address of the previous one.
    if (g != paintLastGrid_[si] || pxChanged || (resChanged && (g != nullptr || paintLastGrid_[si] != nullptr))) {
      paintLastGrid_[si] = g;
      ++paintGridSerial_[si];
      changed = true;
    }
  }
  if (!changed) return;
  paintLastPending_ = pending;
  json serial = json::array(), pixels = json::array();
  for (int i = 0; i < og::kNumImageSlots; ++i) {
    serial.push_back(paintGridSerial_[static_cast<size_t>(i)]);
    pixels.push_back(paintLastPixels_[static_cast<size_t>(i)]);
  }
  http_.broadcastSse("paint", json{{"pending", pending}, {"grid", std::move(serial)}, {"pixels", std::move(pixels)}}.dump());
}

// --- HTTP handlers ------------------------------------------------------------------

void WebServer::handleGetPaintState(const HttpRequest& req, HttpResponse& resp) {
  const int slot = slotParam(req);
  if (slot < 1 || slot > og::kNumImageSlots) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"invalid slot\"}";
    return;
  }
  auto cmd = std::make_shared<PendingCmd>();
  cmd->kind = CmdKind::PaintCommand;
  cmd->name = "state";
  cmd->slot = slot - 1;
  try {
    cmd->index = std::stoi(req.queryParam("user"));
  } catch (...) {
    cmd->index = 0;
  }
  const CmdResult r = dispatchToUi(cmd);
  resp.status = r.httpStatus;
  if (r.httpStatus != 200) {
    resp.body = r.jsonBody;
    return;
  }
  json out = json::parse(r.jsonBody, nullptr, false, true);
  if (!out.is_object()) {
    resp.status = 500;
    resp.body = "{\"ok\":false,\"error\":\"state\"}";
    return;
  }
  // Presets (files read here, off the UI thread) and the painting session.
  json presets = json::array();
  for (const og::DevelopPresetEntry& e : og::listDevelopPresets(cfg_.paths.dataDir))
    presets.push_back({{"name", e.name}, {"user", e.user}});
  out["presets"] = std::move(presets);
  {
    std::lock_guard<std::mutex> lk(paintMu_);
    out["session"] = {
        {"active", paint_.active},
        {"id", paint_.id},
        {"slot", paint_.slot + 1},
        {"cols", paint_.layout.cols},
        {"rev", paint_.rev},
        {"saved", paint_.rev == paint_.savedRev},
        {"target", paint_.target},
    };
  }
  out["columns"] = json::array({64, 128, 256, 512, 1024});
  resp.setHeader("Cache-Control", "no-store");
  resp.body = out.dump();
}

void WebServer::handleGetPaintDeveloped(const HttpRequest& req, HttpResponse& resp) {
  const int slot = slotParam(req);
  if (slot < 1 || slot > og::kNumImageSlots) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"invalid slot\"}";
    return;
  }
  auto cmd = std::make_shared<PendingCmd>();
  cmd->kind = CmdKind::PaintCommand;
  cmd->name = "devsnap";
  cmd->slot = slot - 1;
  const CmdResult r = dispatchToUi(cmd);
  if (r.httpStatus != 200 || !cmd->imgDev) {
    resp.status = r.httpStatus != 200 ? r.httpStatus : 404;
    resp.body = r.jsonBody;
    return;
  }
  const og::ImageGrid& g = *cmd->imgDev;
  const int w = g.cols(), h = og::ImageGrid::kRows;
  std::vector<uint8_t> rgb(static_cast<size_t>(w) * h * 3);
  const bool color = g.color();
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x)
      for (int c = 0; c < 3; ++c) {
        const float v = color ? g.at(og::ImageGrid::Red + c, y, x) : g.at(og::ImageGrid::Luma, y, x);
        rgb[(static_cast<size_t>(y) * w + x) * 3 + c] =
            static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(v * 255.0f)), 0, 255));
      }
  std::vector<uint8_t> png;
  if (!og::encodePngRgb(w, h, rgb, png)) {
    resp.status = 500;
    resp.body = "{\"ok\":false,\"error\":\"png encode failed\"}";
    return;
  }
  resp.contentType = "image/png";
  resp.setHeader("Content-Security-Policy", "sandbox; default-src 'none'; img-src 'self'");
  resp.setHeader("Cache-Control", "no-store");
  resp.setHeader("X-OG-Aspect", std::to_string(g.aspect()));
  if (req.method != "HEAD") {
    resp.body.assign(reinterpret_cast<const char*>(png.data()), png.size());
  } else {
    resp.headContentLength = static_cast<int64_t>(png.size());
  }
}

void WebServer::handlePostPaintBegin(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  const int slot = jsonInt(j, "slot", 0);
  const std::string mode = jsonStr(j, "mode", "slot");  // "slot" | "blank"
  if (slot < 1 || slot > og::kNumImageSlots || (mode != "slot" && mode != "blank")) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"invalid slot or mode\"}";
    return;
  }
  auto snap = std::make_shared<PendingCmd>();
  snap->kind = CmdKind::PaintCommand;
  snap->name = "snapshot";
  snap->slot = slot - 1;
  const CmdResult sr = dispatchToUi(snap);
  if (sr.httpStatus != 200) {
    resp.status = sr.httpStatus;
    resp.body = sr.jsonBody;
    return;
  }
  const json sj = json::parse(sr.jsonBody, nullptr, false, true);
  const std::string source = jsonStr(sj, "source");
  const int fileW = jsonInt(sj, "fileW", 0);
  const int fileH = jsonInt(sj, "fileH", 0);

  PaintSession s;
  s.active = true;
  s.id = paintSessionSeq_.fetch_add(1);
  s.used = std::chrono::steady_clock::now();
  s.slot = slot - 1;
  s.source = source;
  bool pushNow = false;
  if (mode == "blank" || !snap->imgSrc || snap->imgSrc->empty()) {
    int cols = jsonInt(j, "cols", og::kPaintDefaultColumns);
    if (std::find(std::begin(og::kPaintColumnChoices), std::end(og::kPaintColumnChoices), cols) ==
        std::end(og::kPaintColumnChoices))
      cols = og::kPaintDefaultColumns;
    s.layout = og::paintLayoutFor(cols, og::kPaintNewAspect);
    s.rgb8.assign(static_cast<size_t>(cols) * og::kPaintRows * 3, 0);
    pushNow = true;  // a new picture sounds as it looks (silent) at once
  } else {
    bool exact = false;
    if (source.rfind("Images/", 0) == 0) {
      // A painted file read again: the canvas comes back exactly.
      const og::WebPathResult ck = og::validateWebPath(cfg_.paths, source, og::WebAccess::Read);
      og::ImageData img;
      std::string err;
      og::PaintLayout tagged;
      const bool hasTag = ck.ok && og::readPaintLayoutTag(ck.fullPath, tagged);
      if (ck.ok && og::loadImageFile(ck.fullPath, img, err))
        exact = og::paintCanvasFromImage(img, s.layout, s.rgb8, hasTag ? &tagged : nullptr);
      if (exact && source.rfind(std::string(og::kPaintFolder) + "/", 0) == 0 && !isFactorySeedFast(ck.normalizedRel))
        s.target = source;
    }
    if (!exact) {
      // A photo: painted over at the resolution it sounds, its own aspect.
      const og::ImageGrid& g = *snap->imgSrc;
      const float aspect = fileW > 0 && fileH > 0 ? static_cast<float>(fileW) / static_cast<float>(fileH) : g.aspect();
      s.layout = og::paintLayoutFor(g.cols(), aspect);
      og::paintCanvasFromGrid(g, s.rgb8);
    }
  }
  og::paintCanvasToImage(s.layout, s.rgb8.data(), s.img, 0, s.layout.cols);
  s.grid = std::make_shared<og::ImageGrid>();
  s.grid->build(s.img);
  json out = {
      {"ok", true},
      {"session", s.id},
      {"slot", slot},
      {"cols", s.layout.cols},
      {"colRepeat", s.layout.colRepeat},
      {"rowRepeat", s.layout.rowRepeat},
      {"fileW", s.layout.fileWidth()},
      {"fileH", s.layout.fileHeight()},
      {"target", s.target},
      {"rgb", b64Encode(s.rgb8.data(), s.rgb8.size())},
  };
  std::shared_ptr<const og::ImageGrid> grid = s.grid;
  const og::PaintLayout layout = s.layout;
  {
    std::lock_guard<std::mutex> lk(paintMu_);
    paint_ = std::move(s);
  }
  if (pushNow) {
    auto cmd = std::make_shared<PendingCmd>();
    cmd->kind = CmdKind::PaintCommand;
    cmd->name = "live";
    cmd->slot = slot - 1;
    cmd->path = source;
    cmd->imgSrc = grid;
    cmd->imgDev = grid;  // a blank picture develops to itself only when identity; the next stroke develops
    const PaintDevelopNow dn = paintDevelopNow(slot - 1);
    cmd->devVal = dn.develop;
    if (!og::isIdentity(cmd->devVal)) {
      auto dev = std::make_shared<og::ImageGrid>();
      std::lock_guard<std::mutex> lk(paintMu_);
      paintDeveloper_.run(*grid, cmd->devVal, dn.seed, *dev);
      cmd->imgDev = std::move(dev);
    }
    cmd->val2 = layout.fileWidth();
    cmd->val3 = layout.fileHeight();
    dispatchToUi(cmd);
  }
  resp.setHeader("Cache-Control", "no-store");
  resp.body = out.dump();
}

void WebServer::handlePostPaintStroke(const HttpRequest& req, HttpResponse& resp) {
  const auto t0 = std::chrono::steady_clock::now();
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  const uint64_t sid = jsonU64(j, "session", 0);
  const int x = jsonInt(j, "x", -1), y = jsonInt(j, "y", -1), w = jsonInt(j, "w", 0), h = jsonInt(j, "h", 0);
  std::vector<uint8_t> rect;
  if (!b64Decode(jsonStr(j, "rgb"), rect)) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"invalid rgb\"}";
    return;
  }
  auto cmd = std::make_shared<PendingCmd>();
  cmd->kind = CmdKind::PaintCommand;
  cmd->name = "live";
  double buildMs = 0.0, developMs = 0.0;
  uint64_t rev = 0;
  {
    std::lock_guard<std::mutex> lk(paintMu_);
    PaintSession& s = paint_;
    if (!s.active || s.id != sid) {
      resp.status = 409;
      resp.body = paintStaleBodyLocked(sid);
      return;
    }
    s.used = std::chrono::steady_clock::now();
    const int cols = s.layout.cols;
    // Subtraction form prevents signed int overflow in x + w / y + h.
    if (x < 0 || y < 0 || w <= 0 || h <= 0 ||
        x >= cols || y >= og::kPaintRows ||
        w > cols - x || h > og::kPaintRows - y ||
        rect.size() != static_cast<size_t>(w) * static_cast<size_t>(h) * 3) {
      resp.status = 400;
      resp.body = "{\"ok\":false,\"error\":\"invalid rectangle\"}";
      return;
    }
    for (int yy = 0; yy < h; ++yy)
      std::copy_n(rect.data() + static_cast<size_t>(yy) * w * 3, static_cast<size_t>(w) * 3,
                  s.rgb8.data() + (static_cast<size_t>(y + yy) * cols + x) * 3);
    og::paintCanvasToImage(s.layout, s.rgb8.data(), s.img, x, x + w);
    // A new grid (the one handed over is never changed): the old one copied,
    // the changed columns made again (bit for bit as a full build).
    // Safe from int overflow: the range check above guarantees 0 <= x < cols <= 1024 and x + w <= cols <= 1024.
    auto grid = s.grid ? std::make_shared<og::ImageGrid>(*s.grid) : std::make_shared<og::ImageGrid>();
    if (s.grid)
      grid->rebuildColumns(s.img, x * s.layout.colRepeat, (x + w) * s.layout.colRepeat);
    else
      grid->build(s.img);
    s.grid = grid;
    ++s.rev;
    rev = s.rev;
    buildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    cmd->slot = s.slot;
    cmd->path = s.source;
    cmd->imgSrc = grid;
    cmd->val2 = s.layout.fileWidth();
    cmd->val3 = s.layout.fileHeight();
    const PaintDevelopNow dn = paintDevelopNow(s.slot);
    cmd->devVal = dn.develop;
    const uint32_t seed = dn.seed;
    if (og::isIdentity(cmd->devVal)) {
      cmd->imgDev = grid;
    } else {
      // Developed here, one stroke at a time (the browser sends the newest when this returns).
      const auto t1 = std::chrono::steady_clock::now();
      auto dev = std::make_shared<og::ImageGrid>();
      paintDeveloper_.run(*grid, cmd->devVal, seed, *dev);
      cmd->imgDev = std::move(dev);
      developMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
    }
  }
  const CmdResult r = dispatchToUi(cmd);
  if (r.httpStatus != 200) {
    resp.status = r.httpStatus;
    resp.body = r.jsonBody;
    return;
  }
  const double totalMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  resp.setHeader("Cache-Control", "no-store");
  resp.body = json{{"ok", true}, {"rev", rev}, {"buildMs", r4(buildMs)}, {"developMs", r4(developMs)}, {"totalMs", r4(totalMs)}}
                  .dump();
}

void WebServer::handlePostPaintCommit(const HttpRequest& req, HttpResponse& resp) {
  const auto t0 = std::chrono::steady_clock::now();
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  const uint64_t sid = jsonU64(j, "session", 0);
  const std::string saveAs = jsonStr(j, "saveAs");
  // Until the UI thread has named the file in the slot, the slot check waits.
  struct CommitGuard {
    std::atomic<int>& n;
    explicit CommitGuard(std::atomic<int>& c) : n(c) { ++n; }
    ~CommitGuard() { --n; }
  } commitGuard(paintCommitting_);
  const bool force = jsonBool(j, "forceOverwrite", false);
  std::string curPatchName;
  {
    std::lock_guard<std::mutex> slk(snapMu_);
    curPatchName = snap_.patchName;
  }
  auto cmd = std::make_shared<PendingCmd>();
  cmd->kind = CmdKind::PaintCommand;
  cmd->name = "commit";
  std::string rel, full;
  // v0.99.29 (S1): the turn to save, until the slot names the file; the picture
  // as it is now, so that painting goes on while the disk takes it.
  auto turn = std::make_unique<og::SaveTurn>();
  // A page being closed (`wait`) cannot ask again.
  for (int k = 0; !*turn && jsonBool(j, "wait", false) && k < 600 && !stopping_.load() && !closing_.load(); ++k) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    turn = std::make_unique<og::SaveTurn>();
  }
  if (!*turn) {
    refuseSaving(resp);
    return;
  }
  og::PaintLayout layout;
  std::vector<uint8_t> pixels;
  std::shared_ptr<const og::ImageGrid> grid;
  uint64_t rev = 0;
  int slot = 0;
  {
    std::lock_guard<std::mutex> lk(paintMu_);
    PaintSession& s = paint_;
    if (!s.active || s.id != sid) {
      resp.status = 409;
      resp.body = paintStaleBodyLocked(sid);
      return;
    }
    s.used = std::chrono::steady_clock::now();
    if (!saveAs.empty()) {
      if (!og::validFileStem(saveAs)) {
        resp.status = 400;
        resp.body = "{\"ok\":false,\"error\":\"invalid picture name\"}";
        return;
      }
      rel = std::string(og::kPaintFolder) + "/" + saveAs + ".png";
      const std::string clash = og::materialNameClash(cfg_.paths.dataDir, rel);
      if (!clash.empty() && clash != s.target && !force) {
        resp.status = 409;
        resp.body = json{{"ok", false}, {"exists", true}, {"path", rel}}.dump();
        return;
      }
    } else {
      rel = s.target.empty() ? og::nextPaintName(cfg_.paths.dataDir) : s.target;
    }
    const og::WebPathResult ck = og::validateWebPath(cfg_.paths, rel, og::WebAccess::Write, true);
    if (!ck.ok && !ck.factoryProtected) {
      resp.status = 400;
      resp.body = json{{"ok", false}, {"error", ck.error.empty() ? "invalid picture path" : ck.error}}.dump();
      return;
    }
    rel = ck.normalizedRel.empty() ? rel : ck.normalizedRel;
    // A file other saved patches (or a factory patch) use: ask (overwrite / save as).
    std::error_code ec;
    if (fs::exists(ck.fullPath, ec)) {
      const og::MaterialUse use = getCachedMaterialUse();
      std::vector<std::string> others;
      const auto it = use.users.find(rel);
      if (it != use.users.end())
        for (const std::string& pn : it->second)
          if (curPatchName.empty() || pn != curPatchName) others.push_back(pn);
      const bool factory = ck.factoryProtected || use.factory.count(rel) > 0;
      if (factory || (!others.empty() && !force)) {
        const std::string stem = fs::path(rel).stem().string();
        std::string suggested = stem + "_2";
        for (int k = 2; k < 1000; ++k) {
          const std::string cand = stem + "_" + std::to_string(k);
          if (og::materialNameClash(cfg_.paths.dataDir, std::string(og::kPaintFolder) + "/" + cand + ".png").empty()) {
            suggested = cand;
            break;
          }
        }
        resp.status = 409;
        resp.body = json{{"ok", false}, {"shared", true}, {"factory", factory}, {"path", rel},
                         {"usedByPatches", others}, {"suggestedName", suggested}}
                        .dump();
        return;
      }
    }
    full = ck.fullPath;
    layout = s.layout;
    pixels = s.rgb8;
    grid = s.grid;
    rev = s.rev;
    slot = s.slot;
    cmd->path = s.source;
  }
  std::string err;
  if (!og::writePaintPng(full, layout, pixels.data(), &err)) {
    saveFailed(resp, "save", err);
    return;
  }
  {
    std::lock_guard<std::mutex> lk(paintMu_);
    PaintSession& s = paint_;
    if (s.active && s.id == sid) {
      grid = s.grid;  // with the strokes made meanwhile (the next commit writes them)
      s.target = rel;
      s.source = rel;
      s.savedRev = rev;
    }
    cmd->slot = slot;
    cmd->newName = rel;
    cmd->imgSrc = grid;
    cmd->val2 = layout.fileWidth();
    cmd->val3 = layout.fileHeight();
    const PaintDevelopNow dn = paintDevelopNow(slot);
    cmd->devVal = dn.develop;
    if (grid && !og::isIdentity(cmd->devVal)) {
      auto dev = std::make_shared<og::ImageGrid>();
      paintDeveloper_.run(*grid, cmd->devVal, dn.seed, *dev);
      cmd->imgDev = std::move(dev);
    }
  }
  markFilesMutated("Images", true);
  const CmdResult r = dispatchToUi(cmd);
  if (r.httpStatus != 200) {
    resp.status = r.httpStatus;
    resp.body = r.jsonBody;
    return;
  }
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  resp.setHeader("Cache-Control", "no-store");
  resp.body = json{{"ok", true}, {"committed", true}, {"path", rel}, {"name", fileNameOf(rel)}, {"ms", r4(ms)}}.dump();
}

void WebServer::handlePostPaintDevelop(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  const int slot = jsonInt(j, "slot", 0);
  if (slot < 1 || slot > og::kNumImageSlots) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"invalid slot\"}";
    return;
  }
  auto cmd = std::make_shared<PendingCmd>();
  cmd->kind = CmdKind::PaintCommand;
  cmd->name = "develop";
  cmd->slot = slot - 1;
  cmd->valInt = jsonInt(j, "resetPanel", -1);
  if (j.contains("edits") && j["edits"].is_array()) {
    for (const auto& e : j["edits"]) {
      if (!e.is_array() || e.size() != 3) continue;
      float p0 = 0.0f, p1 = 0.0f, p2 = 0.0f;
      if (!jsonToFloat(e[0], p0) || !jsonToFloat(e[1], p1) || !jsonToFloat(e[2], p2)) continue;
      cmd->devEdits.push_back({p0, p1, p2});
      if (cmd->devEdits.size() >= 64) break;
    }
  }
  if (j.contains("curve") && j["curve"].is_array()) {
    for (const auto& pt : j["curve"]) {
      if (!pt.is_array() || pt.size() != 2) continue;
      float cx = 0.0f, cy = 0.0f;
      if (!jsonToFloat(pt[0], cx) || !jsonToFloat(pt[1], cy)) continue;
      cmd->curvePts.push_back({cx, cy});
      if (static_cast<int>(cmd->curvePts.size()) >= og::kToneCurveMaxPoints) break;
    }
    cmd->hasCurve = cmd->curvePts.size() >= 2;
  }
  const CmdResult r = dispatchToUi(cmd);
  resp.status = r.httpStatus;
  resp.setHeader("Cache-Control", "no-store");
  resp.body = r.jsonBody;
}

void WebServer::handlePostPaintPreset(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  const int slot = jsonInt(j, "slot", 0);
  const std::string action = jsonStr(j, "action");
  const std::string name = jsonStr(j, "name");
  if (slot < 1 || slot > og::kNumImageSlots || name.empty() || name.size() > 32) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"invalid slot or name\"}";
    return;
  }
  if (action == "apply") {
    bool found = false;
    og::DevelopSettings d;
    for (const og::DevelopPresetEntry& e : og::listDevelopPresets(cfg_.paths.dataDir))
      if (e.name == name) {
        d = e.settings;
        found = true;
        break;
      }
    if (!found) {
      resp.status = 404;
      resp.body = "{\"ok\":false,\"error\":\"preset not found\"}";
      return;
    }
    auto cmd = std::make_shared<PendingCmd>();
    cmd->kind = CmdKind::PaintCommand;
    cmd->name = "develop";
    cmd->slot = slot - 1;
    cmd->valInt = -1;
    cmd->flag1 = true;  // replaces every develop setting (SPEC 11.1)
    cmd->devVal = d;
    const CmdResult r = dispatchToUi(cmd);
    resp.status = r.httpStatus;
    resp.body = r.jsonBody;
    return;
  }
  if (action == "save") {
    // The name as the device's text input allows it (letters, digits, space, - _), never whitespace-only.
    bool hasNonSpace = false;
    for (char c : name) {
      const unsigned char u = static_cast<unsigned char>(c);
      if (!(std::isalnum(u) || c == ' ' || c == '-' || c == '_')) {
        resp.status = 400;
        resp.body = "{\"ok\":false,\"error\":\"invalid preset name\"}";
        return;
      }
      if (c != ' ') hasNonSpace = true;
    }
    if (!hasNonSpace) {
      resp.status = 400;
      resp.body = "{\"ok\":false,\"error\":\"invalid preset name\"}";
      return;
    }
    for (const og::DevelopPresetEntry& e : og::listDevelopPresets(cfg_.paths.dataDir))
      if (!e.user && e.name == name) {
        resp.status = 409;
        resp.body = "{\"ok\":false,\"builtin\":true,\"error\":\"a built-in preset has this name\"}";
        return;
      }
    const std::string rel = og::developPresetPath(name);
    const fs::path presetRoot = fs::path(cfg_.paths.dataDir) / "DevelopPresets";
    const fs::path fullPath = fs::path(cfg_.paths.dataDir) / rel;
    std::error_code ec;
    if (og::isLink(presetRoot) || og::isLink(fullPath)) {
      resp.status = 403;
      resp.body = "{\"ok\":false,\"error\":\"symbolic links are not allowed\"}";
      return;
    }
    fs::create_directories(fullPath.parent_path(), ec);
    if (!og::insideReal(presetRoot, fullPath)) {
      resp.status = 403;
      resp.body = "{\"ok\":false,\"error\":\"invalid preset path\"}";
      return;
    }
    const std::string full = fullPath.string();
    if (fs::exists(fullPath, ec) && !jsonBool(j, "forceOverwrite", false)) {
      resp.status = 409;
      resp.body = json{{"ok", false}, {"exists", true}, {"name", name}}.dump();
      return;
    }
    const og::DevelopSettings d = paintDevelopNow(slot - 1).develop;
    const og::SaveTurn turn;  // v0.99.29 (S1)
    if (!turn) {
      refuseSaving(resp);
      return;
    }
    std::string err;
    if (!og::saveDevelopPreset(full, name, d, &err)) {
      saveFailed(resp, "save", err);
      return;
    }
    resp.body = json{{"ok", true}, {"name", name}}.dump();
    return;
  }
  resp.status = 400;
  resp.body = "{\"ok\":false,\"error\":\"unknown preset action\"}";
}

// POST /api/paint/end {session?}: the browser left PAINT (another tab, the
// page closed, another patch). The session's copies and work buffers are
// released; the free heap goes back to the OS on the UI thread. A session id
// other than the current one changes nothing (a newer session is kept).
void WebServer::handlePostPaintEnd(const HttpRequest& req, HttpResponse& resp) {
  json j = json::object();
  if (!req.body.empty()) {
    std::string jErr;
    if (!parseRequestJsonObject(req.body, j, jErr)) {
      resp.status = 400;
      resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
      return;
    }
  }
  const uint64_t sid = jsonU64(j, "session", 0);
  bool ended = false;
  {
    std::lock_guard<std::mutex> lk(paintMu_);
    if (paint_.active && (sid == 0 || sid == paint_.id)) {
      endPaintLocked("left");
      ended = true;
    }
  }
  resp.setHeader("Cache-Control", "no-store");
  resp.body = json{{"ok", true}, {"ended", ended}}.dump();
}

}  // namespace og::platform
