#include "img.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "develop_presets.h"
#include "i18n.h"
#include "resource_loader.h"
#include "viz_data.h"

namespace og::ui {
namespace {

// Layout (1x pixels, the mockups at 3x).
constexpr Rect kPicBox{8, 22, 160, 106};   // the developed picture
constexpr int kTabsX = 173, kTabsY = 22, kTabsH = 9;
constexpr int kRowsX = 173, kRowsY = 33, kRowsW = 139, kRowH = 10, kRowsShown = 10;
constexpr int kBarX = 232, kBarW = 44;  // ends before the widest value ("+0.35")
constexpr Rect kCurveBox{173, 34, 102, 87};
constexpr Rect kDetail{214, 32, 98, 96};  // the catalog's details

const char* const kPanelNames[] = {"BASIC", "CURVE", "DETAIL", "FX", "CROP"};

using D = og::DevelopSettings;
enum class Kind : uint8_t { Bipolar, Unipolar, Direction, Flip };
struct RowDef {
  const char* label;
  Kind kind;
  float D::*f;
  float lo, hi, step, big;
  int decimals;
  bool D::*b;
  og::DevelopDirection D::*e;
};
constexpr RowDef num(const char* l, float D::*f, float lo, float hi, float step, float big, int dec = 0) {
  return {l, lo < 0.0f ? Kind::Bipolar : Kind::Unipolar, f, lo, hi, step, big, dec, nullptr, nullptr};
}
constexpr RowDef dir(const char* l, og::DevelopDirection D::*e) { return {l, Kind::Direction, nullptr, 0, 0, 0, 0, 0, nullptr, e}; }
constexpr RowDef flip(const char* l, bool D::*b) { return {l, Kind::Flip, nullptr, 0, 0, 0, 0, 0, b, nullptr}; }

// BASIC in Lightroom's order (SPEC 19 #96: TEXTURE / CLARITY / DEHAZE added
// to the mockup's rows).
const RowDef kBasic[] = {
    num("TEMP", &D::temp, -100, 100, 1, 10),
    num("TINT", &D::tint, -100, 100, 1, 10),
    num("EXPOSURE", &D::exposure, -5, 5, 0.05f, 0.5f, 2),
    num("CONTRAST", &D::contrast, -100, 100, 1, 10),
    num("HIGHLIGHT", &D::highlights, -100, 100, 1, 10),
    num("SHADOWS", &D::shadows, -100, 100, 1, 10),
    num("WHITES", &D::whites, -100, 100, 1, 10),
    num("BLACKS", &D::blacks, -100, 100, 1, 10),
    num("TEXTURE", &D::texture, -100, 100, 1, 10),
    num("CLARITY", &D::clarity, -100, 100, 1, 10),
    num("DEHAZE", &D::dehaze, -100, 100, 1, 10),
    num("VIBRANCE", &D::vibrance, -100, 100, 1, 10),
    num("SATURATION", &D::saturation, -100, 100, 1, 10),
};
const RowDef kDetailRows[] = {
    num("SHARPEN", &D::sharpenAmount, 0, 150, 1, 10),
    num("RADIUS", &D::sharpenRadius, 0.5f, 3, 0.1f, 0.5f, 1),
    num("DETAIL", &D::sharpenDetail, 0, 100, 1, 10),
    num("MASKING", &D::sharpenMasking, 0, 100, 1, 10),
    dir("DIRECTION", &D::sharpenDirection),
    num("NOISE LUMA", &D::noiseLuminance, 0, 100, 1, 10),
    num("NOISE COLOR", &D::noiseColor, 0, 100, 1, 10),
};
const RowDef kFxRows[] = {
    num("VIGNETTE", &D::vignetteAmount, -100, 100, 1, 10),
    num("MIDPOINT", &D::vignetteMidpoint, 0, 100, 1, 10),
    num("FEATHER", &D::vignetteFeather, 0, 100, 1, 10),
    num("GRAIN", &D::grainAmount, 0, 100, 1, 10),
    num("GRAIN SIZE", &D::grainSize, 0, 100, 1, 10),
    num("ROUGHNESS", &D::grainRoughness, 0, 100, 1, 10),
};
const RowDef kCropRows[] = {
    num("LEFT", &D::cropLeft, 0, 100, 1, 10),
    num("RIGHT", &D::cropRight, 0, 100, 1, 10),
    num("TOP", &D::cropTop, 0, 100, 1, 10),
    num("BOTTOM", &D::cropBottom, 0, 100, 1, 10),
    flip("FLIP H", &D::flipHorizontal),
    flip("FLIP V", &D::flipVertical),
    num("BLUR", &D::blur, 0, 100, 1, 10),
    dir("BLUR DIR", &D::blurDirection),
};

const RowDef* rowDefs(ImgScreen::Panel p, int& n) {
  switch (p) {
    case ImgScreen::Panel::Basic: n = static_cast<int>(std::size(kBasic)); return kBasic;
    case ImgScreen::Panel::Detail: n = static_cast<int>(std::size(kDetailRows)); return kDetailRows;
    case ImgScreen::Panel::Fx: n = static_cast<int>(std::size(kFxRows)); return kFxRows;
    case ImgScreen::Panel::Crop: n = static_cast<int>(std::size(kCropRows)); return kCropRows;
    default: n = 0; return nullptr;
  }
}

const RowDef* rowDef(ImgScreen::Panel p, int row) {
  int n = 0;
  const RowDef* d = rowDefs(p, n);
  return d && row >= 0 && row < n ? &d[row] : nullptr;
}

const char* directionName(og::DevelopDirection d) {
  switch (d) {
    case og::DevelopDirection::Horizontal: return "HORIZ";
    case og::DevelopDirection::Vertical: return "VERT";
    default: return "BOTH";
  }
}

std::string slotName(int slot) { return "image:" + std::to_string(slot + 1); }

std::string fileName(const std::string& source) {
  const size_t s = source.find_last_of("/\\");
  return s == std::string::npos ? source : source.substr(s + 1);
}

bool fromCamera(const std::string& source) { return source.rfind("Images/Camera/", 0) == 0; }

// A rectangle of aspect `aspect` (w / h) centred in `box`, as large as fits.
Rect fitRect(const Rect& box, float aspect) {
  if (!(aspect > 0.0f)) return box;
  int w = box.w, h = static_cast<int>(std::lround(static_cast<float>(box.w) / aspect));
  if (h > box.h) {
    h = box.h;
    w = static_cast<int>(std::lround(static_cast<float>(box.h) * aspect));
  }
  return {box.x + (box.w - w) / 2, box.y + (box.h - h) / 2, std::max(1, w), std::max(1, h)};
}

float cropW(const og::DevelopSettings& d) { return std::max(0.01f, 1.0f - (d.cropLeft + d.cropRight) / 100.0f); }
float cropH(const og::DevelopSettings& d) { return std::max(0.01f, 1.0f - (d.cropTop + d.cropBottom) / 100.0f); }

}  // namespace

ImgScreen::ImgScreen(Fonts& fonts, Synth* synth) : fonts_(fonts), synth_(synth) {}

const og::Patch& ImgScreen::patch() const { return synth_ ? synth_->patch() : local_; }

int ImgScreen::rowCount(Panel p) {
  int n = 0;
  rowDefs(p, n);
  return n;
}

std::string ImgScreen::rowLabel(Panel p, int row) {
  const RowDef* r = rowDef(p, row);
  return r ? r->label : "";
}

std::string ImgScreen::rowValue(Panel p, int row, const og::DevelopSettings& d) {
  const RowDef* r = rowDef(p, row);
  if (!r) return "";
  switch (r->kind) {
    case Kind::Direction: return directionName(d.*(r->e));
    case Kind::Flip: return d.*(r->b) ? "ON" : "OFF";
    default: break;
  }
  const float v = d.*(r->f);
  char buf[24];
  if (p == Panel::Crop && row < 4) {
    std::snprintf(buf, sizeof buf, "%.0f%%", static_cast<double>(v));
  } else if (r->kind == Kind::Bipolar) {
    const double x = r->decimals > 0 ? static_cast<double>(v) : std::round(static_cast<double>(v));
    if (std::fabs(x) < 1e-6)
      std::snprintf(buf, sizeof buf, "%.*f", r->decimals, 0.0);
    else
      std::snprintf(buf, sizeof buf, "%+.*f", r->decimals, x);
  } else {
    std::snprintf(buf, sizeof buf, "%.*f", r->decimals, static_cast<double>(v));
  }
  std::string s = buf;
  if (!s.empty() && s[0] == '-') s = "\u2212" + s.substr(1);  // the mockup's minus sign
  return s;
}

bool ImgScreen::stepRow(Panel p, int row, int dir, bool big, og::DevelopSettings& d) {
  const RowDef* r = rowDef(p, row);
  if (!r || dir == 0) return false;
  switch (r->kind) {
    case Kind::Direction: {
      const int v = std::clamp(static_cast<int>(d.*(r->e)) + (dir > 0 ? 1 : -1), 0, og::kDevelopDirectionCount - 1);
      if (v == static_cast<int>(d.*(r->e))) return false;
      d.*(r->e) = static_cast<og::DevelopDirection>(v);
      return true;
    }
    case Kind::Flip: {
      const bool v = dir > 0;
      if (d.*(r->b) == v) return false;
      d.*(r->b) = v;
      return true;
    }
    default: break;
  }
  const float step = big ? r->big : r->step;
  float v = d.*(r->f) + static_cast<float>(dir) * step;
  v = std::round(v / r->step) * r->step;  // on the step grid
  v = std::clamp(v, r->lo, r->hi);
  if (p == Panel::Crop && row < 4) {
    // Each pair of sides leaves at least 1 % (the develop keeps 1 column / row).
    const float other = row == 0 ? d.cropRight : row == 1 ? d.cropLeft : row == 2 ? d.cropBottom : d.cropTop;
    v = std::min(v, 99.0f - other);
  }
  if (std::fabs(v - d.*(r->f)) < 1e-6f) return false;
  d.*(r->f) = v;
  return true;
}

ImgScreen::RowInfo ImgScreen::rowInfo(Panel p, int row) {
  RowInfo info;
  const RowDef* r = rowDef(p, row);
  if (!r) return info;
  const og::DevelopSettings def;
  switch (r->kind) {
    case Kind::Direction:
      info.kind = 2;
      info.hi = static_cast<float>(og::kDevelopDirectionCount - 1);
      info.def = static_cast<float>(def.*(r->e));
      break;
    case Kind::Flip:
      info.kind = 3;
      info.hi = 1.0f;
      info.def = def.*(r->b) ? 1.0f : 0.0f;
      break;
    default:
      info.kind = r->kind == Kind::Bipolar ? 0 : 1;
      info.lo = r->lo;
      info.hi = r->hi;
      info.step = r->step;
      info.big = r->big;
      info.decimals = r->decimals;
      info.def = def.*(r->f);
      break;
  }
  return info;
}

float ImgScreen::rowGet(Panel p, int row, const og::DevelopSettings& d) {
  const RowDef* r = rowDef(p, row);
  if (!r) return 0.0f;
  switch (r->kind) {
    case Kind::Direction: return static_cast<float>(d.*(r->e));
    case Kind::Flip: return d.*(r->b) ? 1.0f : 0.0f;
    default: return d.*(r->f);
  }
}

bool ImgScreen::rowSet(Panel p, int row, float v, og::DevelopSettings& d) {
  const RowDef* r = rowDef(p, row);
  if (!r || !std::isfinite(v)) return false;
  switch (r->kind) {
    case Kind::Direction: {
      const int x = std::clamp(static_cast<int>(std::lround(v)), 0, og::kDevelopDirectionCount - 1);
      if (x == static_cast<int>(d.*(r->e))) return false;
      d.*(r->e) = static_cast<og::DevelopDirection>(x);
      return true;
    }
    case Kind::Flip: {
      const bool x = v >= 0.5f;
      if (d.*(r->b) == x) return false;
      d.*(r->b) = x;
      return true;
    }
    default: break;
  }
  float x = std::round(v / r->step) * r->step;  // on the step grid
  x = std::clamp(x, r->lo, r->hi);
  if (p == Panel::Crop && row < 4) {
    const float other = row == 0 ? d.cropRight : row == 1 ? d.cropLeft : row == 2 ? d.cropBottom : d.cropTop;
    x = std::min(x, 99.0f - other);
  }
  if (std::fabs(x - d.*(r->f)) < 1e-6f) return false;
  d.*(r->f) = x;
  return true;
}

void ImgScreen::resetRow(Panel p, int row, og::DevelopSettings& d) {
  const RowDef* r = rowDef(p, row);
  if (!r) return;
  const og::DevelopSettings def;
  switch (r->kind) {
    case Kind::Direction: d.*(r->e) = def.*(r->e); break;
    case Kind::Flip: d.*(r->b) = def.*(r->b); break;
    default: d.*(r->f) = def.*(r->f); break;
  }
}

char ImgScreen::versionOf(const og::Patch& p, int slot, int* count) {
  const og::ImageSlot& im = p.images[static_cast<size_t>(slot)];
  int before = 0, n = 0;
  for (int i = 0; i < og::kNumImageSlots; ++i) {
    const og::ImageSlot& o = p.images[static_cast<size_t>(i)];
    if (o.empty() || std::string(o.source.data()) != im.source.data()) continue;
    ++n;
    if (i < slot) ++before;
  }
  if (count) *count = n;
  return static_cast<char>('A' + before);
}

std::vector<std::string> ImgScreen::usedBy(const og::Patch& p, int slot) {
  std::vector<std::string> out;
  const int ref = slot + 1;
  for (int ch = 0; ch < 3; ++ch) {
    const og::ChannelPatch& cp = p.channels[static_cast<size_t>(ch)];
    if (!cp.enabled) continue;
    const std::string letter(1, static_cast<char>('A' + ch));
    if (cp.mode == og::SynthMode::ImageSynth) {
      const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
      const int k = lay.find("image");
      if (k >= 0 && std::lround(cp.params[static_cast<size_t>(k)]) == ref) out.push_back(letter + " IMAGE SYNTH");
    }
    for (int s = 0; s < og::config::kNumProcSlots; ++s) {
      const og::ProcSlotPatch& sp = cp.slots[static_cast<size_t>(s)];
      if (sp.type != og::ProcType::ImageFilter) continue;
      const og::ParamLayout& lay = *og::procOps(sp.type).layout;
      const int k = lay.find("image");
      if (k >= 0 && std::lround(sp.params[static_cast<size_t>(k)]) == ref)
        out.push_back(letter + " SLOT " + std::to_string(s + 1) + " IMG FLT");
    }
  }
  const std::string tag = "image:" + std::to_string(ref);
  for (int w = 0; w < og::config::kNumUserWaves; ++w) {
    const std::string src = p.waves[static_cast<size_t>(w)].source.data();
    if (src.rfind(tag, 0) != 0 || (src.size() > tag.size() && src[tag.size()] != '?')) continue;
    const size_t r = src.find("row=");
    const int row = r == std::string::npos ? og::ImageGrid::kRows / 2 : std::atoi(src.c_str() + r + 4);
    out.push_back(trf("img.wave_row", {std::to_string(w + 1), std::to_string(row)}));
  }
  for (int t = 0; t < og::kNumTableSlots; ++t) {
    const std::string src = p.tables[static_cast<size_t>(t)].source.data();
    if (src == tag) out.push_back("TABLE " + std::to_string(t + 1));
  }
  return out;
}

// --- Data ------------------------------------------------------------------------

void ImgScreen::setDevelop(const og::DevelopSettings& d) {
  if (synth_) {
    synth_->setImageDevelop(st_.slot, d);
  } else {
    og::DevelopSettings v = d;
    og::sanitize(v);
    local_.images[static_cast<size_t>(st_.slot)].develop = v;
  }
  dirty_ = true;
}

void ImgScreen::setSlot(int slot, const og::ImageSlot& s) {
  if (synth_) {
    synth_->setImageSlot(slot, s);
  } else {
    local_.images[static_cast<size_t>(slot)] = s;
    og::sanitize(local_.images[static_cast<size_t>(slot)].develop);
  }
  dirty_ = true;
}

void ImgScreen::refreshPic(int slot) {
  Pic& p = pics_[static_cast<size_t>(slot)];
  const og::ImageSlot& im = patch().images[static_cast<size_t>(slot)];
  const std::string src = im.empty() ? std::string() : std::string(im.source.data());
  const uint64_t pixelsRev = synth_ ? synth_->imagePixelsRevision(slot) : 0;
  if (src != p.source || pixelsRev != p.pixelsRev) {
    p = Pic{};
    p.source = src;
    p.pixelsRev = pixelsRev;
    // v0.99.4: Synth::preparedImage() gives a slot painted in memory (Web PAINT) first.
    if (!src.empty()) {
      // v0.98.3.1: the playing patch's own grid of the file when it has one
      // (no decoding), else the picture through the Synth's shared cache.
      std::shared_ptr<const og::ImageGrid> grid = synth_ ? synth_->preparedImage(src, true) : nullptr;
      const std::pair<int, int> size = synth_ ? synth_->preparedImageSize(src) : std::pair<int, int>{0, 0};
      if (grid && size.first > 0 && size.second > 0) {
        p.ok = true;
        p.width = size.first;
        p.height = size.second;
        p.src = *grid;
      } else {
        std::shared_ptr<const og::ImageData> img;
        std::string err;
        if (synth_) {
          img = synth_->loadImage(src, &err);
        } else {
          og::FileResourceLoader loader(".");
          img = loader.loadImageShared(src, err);
        }
        if (img && img->width > 0) {
          p.ok = true;
          p.width = img->fileWidth > 0 ? img->fileWidth : img->width;
          p.height = img->fileHeight > 0 ? img->fileHeight : img->height;
          p.src.build(*img);
        }
      }
    }
  }
  if (!p.ok) return;
  const og::DevelopSettings& d = im.develop;
  const uint32_t seed = og::developSeed(patch().seed, slot);
  if (!p.devValid || p.devFor != d || p.seedFor != seed) {
    if (og::isIdentity(d))
      p.dev = p.src;
    else
      developer_.run(p.src, d, seed, p.dev);
    p.devFor = d;
    p.seedFor = seed;
    p.devValid = true;
    // The histogram of the developed brightness (64 bins; shared with Web PAINT).
    imageHistogram64(p.dev, p.hist.data());
  }
}

ImgScreen::Pic& ImgScreen::pic(int slot) {
  refreshPic(slot);
  return pics_[static_cast<size_t>(slot)];
}

void ImgScreen::scanFiles() {
  namespace fs = std::filesystem;
  files_.clear();
  const std::string dir = synth_ && !synth_->resourceDir().empty() ? synth_->resourceDir() : std::string(".");
  std::error_code ec;
  const fs::path root = fs::path(dir) / "Images";
  if (!fs::is_directory(root, ec)) return;
  for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
    if (!it->is_regular_file(ec)) continue;
    std::string ext = it->path().extension().string();
    for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (ext != ".png" && ext != ".jpg" && ext != ".jpeg" && ext != ".bmp") continue;
    files_.push_back("Images/" + fs::relative(it->path(), root, ec).generic_string());
  }
  std::sort(files_.begin(), files_.end());
}

void ImgScreen::scanPresets() {
  namespace fs = std::filesystem;
  presets_.clear();
  // v0.99.4: the same list as the Web PAINT (app/develop_presets).
  const std::string dir = synth_ && !synth_->resourceDir().empty() ? synth_->resourceDir() : std::string(".");
  for (const og::DevelopPresetEntry& e : og::listDevelopPresets(dir)) presets_.push_back({e.name, e.settings});
}

std::string ImgScreen::presetName(const og::DevelopSettings& d) {
  if (presets_.empty()) scanPresets();
  if (og::isIdentity(d)) return "";
  for (const Preset& p : presets_) {
    og::DevelopSettings s = p.settings;
    og::sanitize(s);
    if (s == d) return p.name;
  }
  return "";
}

void ImgScreen::savePreset(const std::string& name) {
  if (name.empty() || (synth_ && synth_->refuseWhileSaving())) return;
  namespace fs = std::filesystem;
  const std::string dir = synth_ && !synth_->resourceDir().empty() ? synth_->resourceDir() : std::string(".");
  const std::string path = (fs::path(dir) / og::developPresetPath(name)).string();
  std::error_code ec;
  fs::create_directories(fs::path(path).parent_path(), ec);
  Synth::startSaveOn(  // v0.99.29 (S1)
      synth_, [path, name, d = develop()](std::string& e) { return og::saveDevelopPreset(path, name, d, &e); },
      [this, name](bool ok, const std::string&) {
        message_ = ok ? trf("img.preset_saved", {name}) : failedText("img.preset_save_failed");
        if (ok) scanPresets();
        dirty_ = true;
        if (synth_) synth_->noteSave(ok, message_);
      },
      &saveOwner_);
}

// --- Keys ------------------------------------------------------------------------

void ImgScreen::openDevelop(int slot) {
  st_.slot = std::clamp(slot, 0, og::kNumImageSlots - 1);
  st_.overlay = Overlay::None;
  st_.clearArmed = -1;
  st_.resetArmed = false;
  if (patch().images[static_cast<size_t>(st_.slot)].empty()) {
    st_.view = View::Catalog;
    message_ = trf("img.empty_slot", {slotName(st_.slot)});
  } else {
    st_.view = View::Develop;
    st_.tabs = false;
    message_.clear();
  }
  dirty_ = true;
}

void ImgScreen::handle(const KeyAction& a, double /*ms*/) {
  if (text_.active()) {
    const TextInput::State s = text_.handle(a);
    if (s == TextInput::State::Done) savePreset(text_.text());
    dirty_ = true;
    return;
  }
  if (a.type == KeyAction::Release) return;
  const Arrow ar = arrowOf(a.key);
  if (ar == Arrow::None && a.key != Key::Del) st_.clearArmed = -1;
  if (a.key != Key::Del) st_.resetArmed = false;
  message_.clear();
  dirty_ = true;
  if (st_.overlay != Overlay::None) {
    handleOverlay(a, ar);
    return;
  }
  if (st_.view == View::Camera || st_.view == View::Shot) {
    handleCamera(a);
    return;
  }
  if (st_.view == View::Catalog)
    handleCatalog(a, ar);
  else
    handleDevelop(a, ar);
}

void ImgScreen::handleCatalog(const KeyAction& a, Arrow ar) {
  const bool press = a.type == KeyAction::Press;
  st_.clearArmed = -1;
  // The frames: 1 2 / 3 4.
  if (ar == Arrow::Left || ar == Arrow::Right) {
    const int col = st_.slot % 2, row = st_.slot / 2;
    st_.slot = row * 2 + std::clamp(col + (ar == Arrow::Left ? -1 : 1), 0, 1);
  } else if (ar == Arrow::Up || ar == Arrow::Down) {
    const int col = st_.slot % 2, row = st_.slot / 2;
    st_.slot = std::clamp(row + (ar == Arrow::Up ? -1 : 1), 0, 1) * 2 + col;
  } else if (press && a.key == Key::Enter) {
    if (patch().images[static_cast<size_t>(st_.slot)].empty()) {
      softKey(1, a, 0.0);  // FILE
    } else {
      openDevelop(st_.slot);
    }
  }
}

void ImgScreen::stepPanel(int dir) {
  st_.panel = (st_.panel + dir + kPanels) % kPanels;
  st_.resetArmed = false;
}

void ImgScreen::keepRowVisible() {
  const int p = st_.panel;
  int& top = st_.top[static_cast<size_t>(p)];
  const int row = st_.row[static_cast<size_t>(p)];
  if (row < top) top = row;
  if (row >= top + kRowsShown) top = row - kRowsShown + 1;
  top = std::clamp(top, 0, std::max(0, rowCount(static_cast<Panel>(p)) - kRowsShown));
}

void ImgScreen::handleDevelop(const KeyAction& a, Arrow ar) {
  const bool press = a.type == KeyAction::Press;
  if (st_.tabs) {
    // The panel tabs (ESC from a panel): ←→ choose, Enter goes in, ESC: the catalog.
    if (ar == Arrow::Left || ar == Arrow::Right) {
      st_.panel = std::clamp(st_.panel + (ar == Arrow::Left ? -1 : 1), 0, kPanels - 1);
    } else if (press && a.key == Key::Enter) {
      st_.tabs = false;
    } else if (press && a.key == Key::Esc) {
      st_.view = View::Catalog;
      st_.tabs = false;
      st_.before = false;
    }
    return;
  }
  if (press && a.key == Key::Esc) {
    st_.tabs = true;
    return;
  }
  const Panel p = static_cast<Panel>(st_.panel);
  if (p == Panel::Curve) {
    handleCurve(a, ar);
    return;
  }
  const int n = rowCount(p);
  int& row = st_.row[static_cast<size_t>(st_.panel)];
  if (ar == Arrow::Up || ar == Arrow::Down) {
    row = std::clamp(row + (ar == Arrow::Up ? -1 : 1), 0, n - 1);
    keepRowVisible();
  } else if (ar == Arrow::Left || ar == Arrow::Right) {
    og::DevelopSettings d = develop();
    if (stepRow(p, row, ar == Arrow::Left ? -1 : 1, a.shift(), d)) setDevelop(d);
  } else if (press && a.key == Key::Del) {
    og::DevelopSettings d = develop();
    resetRow(p, row, d);
    setDevelop(d);
  }
}

void ImgScreen::handleCurve(const KeyAction& a, Arrow ar) {
  const bool press = a.type == KeyAction::Press;
  og::DevelopSettings d = develop();
  const int n = d.curvePoints;
  int& pt = st_.point;
  pt = std::clamp(pt, 0, n - 1);
  og::CurvePoint& q = d.curve[static_cast<size_t>(pt)];
  const float step = a.shift() ? 10.0f : 1.0f;
  if (ar == Arrow::Left || ar == Arrow::Right) {
    // The input stays between its neighbours (the points keep their order).
    const float lo = pt > 0 ? d.curve[static_cast<size_t>(pt - 1)].x + 1.0f : 0.0f;
    const float hi = pt + 1 < n ? d.curve[static_cast<size_t>(pt + 1)].x - 1.0f : 255.0f;
    const float v = std::clamp(std::round(q.x) + (ar == Arrow::Left ? -step : step), lo, hi);
    if (v != q.x) {
      q.x = v;
      setDevelop(d);
    }
  } else if (ar == Arrow::Up || ar == Arrow::Down) {
    const float v = std::clamp(std::round(q.y) + (ar == Arrow::Down ? -step : step), 0.0f, 255.0f);
    if (v != q.y) {
      q.y = v;
      setDevelop(d);
    }
  } else if (press && a.key == Key::Del) {
    q.y = q.x;  // back on the diagonal
    setDevelop(d);
  }
}

void ImgScreen::addPoint() {
  og::DevelopSettings d = develop();
  if (d.curvePoints >= og::kToneCurveMaxPoints) {
    message_ = tr("img.points_max");
    return;
  }
  int a = std::clamp(st_.point, 0, d.curvePoints - 1);
  if (a == d.curvePoints - 1) a = d.curvePoints - 2;  // after the last: before it
  const og::CurvePoint p0 = d.curve[static_cast<size_t>(a)], p1 = d.curve[static_cast<size_t>(a + 1)];
  if (p1.x - p0.x < 2.0f) {
    message_ = tr("img.points_max");
    return;
  }
  const float x = std::round(0.5f * (p0.x + p1.x));
  std::array<float, 1025> lut{};
  og::toneCurveTable(d, lut);
  const float y = std::round(lut[static_cast<size_t>(std::lround(x / 255.0f * 1024.0f))] * 255.0f);
  for (int i = d.curvePoints; i > a + 1; --i) d.curve[static_cast<size_t>(i)] = d.curve[static_cast<size_t>(i - 1)];
  d.curve[static_cast<size_t>(a + 1)] = {x, y};
  ++d.curvePoints;
  st_.point = a + 1;
  setDevelop(d);
}

void ImgScreen::deletePoint() {
  og::DevelopSettings d = develop();
  const int pt = std::clamp(st_.point, 0, d.curvePoints - 1);
  if (pt == 0 || pt == d.curvePoints - 1) {
    message_ = tr("img.end_point");
    return;
  }
  for (int i = pt; i + 1 < d.curvePoints; ++i) d.curve[static_cast<size_t>(i)] = d.curve[static_cast<size_t>(i + 1)];
  --d.curvePoints;
  d.curve[static_cast<size_t>(d.curvePoints)] = og::CurvePoint{};
  st_.point = pt - 1;
  setDevelop(d);
}

void ImgScreen::copySlot() {
  const og::ImageSlot im = patch().images[static_cast<size_t>(st_.slot)];
  if (im.empty()) {
    message_ = trf("img.empty_slot", {slotName(st_.slot)});
    return;
  }
  for (int i = 0; i < og::kNumImageSlots; ++i) {
    if (!patch().images[static_cast<size_t>(i)].empty()) continue;
    const int from = st_.slot;
    setSlot(i, im);
    st_.slot = i;
    message_ = trf("img.copied", {slotName(from), slotName(i), std::string(1, versionOf(patch(), i))});
    return;
  }
  message_ = tr("img.no_free_slot");
}

void ImgScreen::clearSlot() {
  const int s = st_.slot;
  if (patch().images[static_cast<size_t>(s)].empty()) return;
  if (st_.clearArmed != s) {
    st_.clearArmed = s;
    const std::vector<std::string> users = usedBy(patch(), s);
    if (users.empty())
      message_ = trf("img.clear_again", {slotName(s)});
    else
      message_ = trf(users.size() == 1 ? "img.clear_used_one" : "img.clear_used_more", {slotName(s), users.front()});
    return;
  }
  st_.clearArmed = -1;
  setSlot(s, og::ImageSlot{});
  message_ = trf("img.cleared", {slotName(s)});
}

void ImgScreen::handleOverlay(const KeyAction& a, Arrow ar) {
  const bool press = a.type == KeyAction::Press;
  const bool files = st_.overlay == Overlay::Files;
  const int n = files ? static_cast<int>(files_.size()) : static_cast<int>(presets_.size()) + 1;  // + "save"
  if (press && a.key == Key::Esc) {
    st_.overlay = Overlay::None;
    return;
  }
  if (ar == Arrow::Up || ar == Arrow::Down) {
    if (n > 0) st_.listRow = std::clamp(st_.listRow + (ar == Arrow::Up ? -1 : 1), 0, n - 1);
    constexpr int kShown = 8;
    if (st_.listRow < st_.listTop) st_.listTop = st_.listRow;
    if (st_.listRow >= st_.listTop + kShown) st_.listTop = st_.listRow - kShown + 1;
    return;
  }
  if (!press || a.key != Key::Enter || n == 0) return;
  if (files) {
    og::ImageSlot im;
    im.set(files_[static_cast<size_t>(st_.listRow)].c_str());  // a new picture: undeveloped
    setSlot(st_.slot, im);
    st_.overlay = Overlay::None;
    if (!pic(st_.slot).ok) message_ = trf("img.cannot_read", {files_[static_cast<size_t>(st_.listRow)]});
    return;
  }
  if (st_.listRow == 0) {
    st_.overlay = Overlay::None;
    text_.begin("", 24);
    return;
  }
  const Preset& p = presets_[static_cast<size_t>(st_.listRow - 1)];
  setDevelop(p.settings);  // a preset replaces every setting (SPEC 11.1)
  message_ = trf("img.preset_applied", {p.name});
}

void ImgScreen::softKey(int index, const KeyAction& a, double ms) {
  if (a.type == KeyAction::Release) {
    if (st_.before) {
      st_.before = false;  // BEFORE: only while held
      dirty_ = true;
    }
    return;
  }
  if (text_.active() || a.type != KeyAction::Press) return;
  dirty_ = true;
  message_.clear();
  if (index != 4) {
    st_.clearArmed = -1;
    st_.resetArmed = false;
  }
  if (st_.overlay != Overlay::None) return;
  nowMs_ = ms;
  if (st_.view == View::Camera) {  // v0.98.10.1: SHOOT, TIMER
    if (index == 0) {
      pressShoot();
    } else if (index == 1) {
      timerOn_ = !timerOn_;
      timerEnd_ = -1.0;
    }
    return;
  }
  if (st_.view == View::Shot) {  // USE, DEVELOP, RETAKE
    if (index == 0) useShot(false);
    else if (index == 1) useShot(true);
    else if (index == 2) retake();
    return;
  }
  if (st_.view == View::Catalog) {
    switch (index) {
      case 0:  // CAMERA: machines with a camera (UI_SPEC 13; v0.98.10.1)
        if (cameraAvailable()) openCamera();
        break;
      case 1:
        scanFiles();
        if (files_.empty()) {
          message_ = tr("img.no_files");
          break;
        }
        st_.overlay = Overlay::Files;
        st_.listRow = 0;
        st_.listTop = 0;
        {
          const std::string cur = patch().images[static_cast<size_t>(st_.slot)].source.data();
          for (size_t i = 0; i < files_.size(); ++i)
            if (files_[i] == cur) st_.listRow = static_cast<int>(i);
          st_.listTop = std::max(0, st_.listRow - 3);
        }
        break;
      case 2: copySlot(); break;
      case 3:
        if (patch().images[static_cast<size_t>(st_.slot)].empty())
          message_ = trf("img.empty_slot", {slotName(st_.slot)});
        else
          openDevelop(st_.slot);
        break;
      case 4: clearSlot(); break;
      default: break;
    }
    return;
  }
  if (static_cast<Panel>(st_.panel) == Panel::Curve) {
    const int n = develop().curvePoints;
    switch (index) {
      case 0: st_.point = std::max(0, st_.point - 1); break;
      case 1: st_.point = std::min(n - 1, st_.point + 1); break;
      case 2: addPoint(); break;
      case 3: deletePoint(); break;
      default: break;
    }
    if (index <= 3) st_.tabs = false;
    return;
  }
  switch (index) {
    case 0: stepPanel(-1); break;
    case 1: stepPanel(1); break;
    case 2: st_.before = true; break;
    case 3:
      scanPresets();
      st_.overlay = Overlay::Presets;
      st_.listRow = 0;
      st_.listTop = 0;
      break;
    case 4:
      if (!st_.resetArmed) {
        st_.resetArmed = true;
        message_ = trf("img.reset_again", {kPanelNames[st_.panel]});
      } else {
        st_.resetArmed = false;
        og::DevelopSettings d = develop();
        const Panel p = static_cast<Panel>(st_.panel);
        for (int r = 0; r < rowCount(p); ++r) resetRow(p, r, d);
        setDevelop(d);
      }
      break;
    default: break;
  }
}

SoftKeys ImgScreen::softKeys() const {
  SoftKeys k{};
  if (text_.active()) return k;
  if (st_.view == View::Camera) {
    k[0] = SoftKey{"SHOOT", Icon::None, timerEnd_ >= 0.0};
    k[1] = SoftKey{timerOn_ ? "TIMER 3s" : "TIMER", Icon::None, timerOn_};
    return k;
  }
  if (st_.view == View::Shot) {
    k[0] = SoftKey{"USE", Icon::None, shot_.saved};
    k[1] = SoftKey{"DEVELOP"};
    k[2] = SoftKey{"RETAKE"};
    return k;
  }
  if (st_.view == View::Catalog) {
    const bool filled = !patch().images[static_cast<size_t>(st_.slot)].empty();
    k[0] = cameraAvailable() ? SoftKey{"CAMERA"} : SoftKey{};
    k[1] = SoftKey{"FILE"};
    k[2] = SoftKey{"COPY"};
    k[3] = SoftKey{"DEVELOP", Icon::None, filled};
    k[4] = SoftKey{"CLEAR", Icon::None, st_.clearArmed == st_.slot};
    return k;
  }
  if (static_cast<Panel>(st_.panel) == Panel::Curve) {
    k = {SoftKey{"◀ PT"}, SoftKey{"PT ▶"}, SoftKey{"+ PT"}, SoftKey{"− PT"}, SoftKey{}};
    return k;
  }
  k = {SoftKey{"◀ PANEL"}, SoftKey{"PANEL ▶"}, SoftKey{"BEFORE", Icon::None, st_.before}, SoftKey{"PRESET", Icon::None, st_.overlay == Overlay::Presets},
       SoftKey{"RESET", Icon::None, st_.resetArmed}};
  return k;
}

void ImgScreen::feedCamera(const CameraFrame& frame, const CameraStats& stats, float hue, double ms) {
  // The finder at most 15 frames a second (the camera gives 25): every frame
  // redraws the screen (measured on the device: the UI thread 31 % at 25).
  if (st_.view != View::Camera || frame.empty()) return;
  if (!camFrame_.empty() && ms - camDrawnMs_ < 1000.0 / kFinderFps - 1.0) return;
  camDrawnMs_ = ms;
  camFrame_ = frame;
  camStats_ = stats;
  camHue_ = hue;
  dirty_ = true;
}

bool ImgScreen::update(double ms) {
  nowMs_ = ms;
  // v0.99.4: a slot changed by the Web PAINT (pixels or develop) is drawn again.
  if (synth_ && st_.view == View::Develop) {
    const Pic& p = pics_[static_cast<size_t>(st_.slot)];
    if (p.pixelsRev != synth_->imagePixelsRevision(st_.slot) || (p.devValid && p.devFor != develop())) dirty_ = true;
  } else if (synth_ && st_.view == View::Catalog) {
    for (int i = 0; i < og::kNumImageSlots; ++i)
      if (pics_[static_cast<size_t>(i)].pixelsRev != synth_->imagePixelsRevision(i)) dirty_ = true;
  }
  if (camera_ && (st_.view == View::Camera || st_.view == View::Shot || shot_.saving)) {
    if (st_.view == View::Camera && timerEnd_ >= 0.0) {
      dirty_ = true;  // the count
      if (ms >= timerEnd_) {
        timerEnd_ = -1.0;
        shootNow();
      }
    }
    Camera::Shot s;
    if (camera_->takeShot(s)) {
      dirty_ = true;
      shot_.saving = false;
      if (shot_.discard) {  // RETAKE came first: the photo is not wanted
        std::error_code ec;
        std::filesystem::remove(s.path, ec);
        shot_ = ShotState{};
      } else if (s.ok) {
        shot_.saved = true;
        shot_.width = s.width;
        shot_.height = s.height;
        shot_.bytes = s.bytes;
        nextName_ = nextCameraName(cameraDir());
      } else {
        std::fprintf(stderr, "save: photo: %s\n", s.error.c_str());
        og::setWriteFault(s.fault);
        message_ = failedText("img.cam_failed");
        shot_ = ShotState{};
        if (st_.view == View::Shot) st_.view = View::Camera;
      }
    }
    if (camera_->state() != camShown_) {
      camShown_ = camera_->state();
      dirty_ = true;
    }
  }
  const bool d = dirty_;
  dirty_ = false;
  return d;
}

// --- Drawing ---------------------------------------------------------------------

void ImgScreen::drawGrid(Canvas& c, const og::ImageGrid& g, const Rect& r, float u0, float u1, float v0, float v1) {
  const int cols = g.cols();
  if (cols <= 0 || r.w <= 0 || r.h <= 0) return;
  const bool color = g.color();
  constexpr int kRows = og::ImageGrid::kRows;
  for (int y = 0; y < r.h; ++y) {
    const float fy0 = v0 + (v1 - v0) * static_cast<float>(y) / static_cast<float>(r.h);
    const float fy1 = v0 + (v1 - v0) * static_cast<float>(y + 1) / static_cast<float>(r.h);
    const int r0 = std::clamp(static_cast<int>(fy0 * kRows), 0, kRows - 1);
    const int r1 = std::clamp(static_cast<int>(std::ceil(fy1 * kRows)), r0 + 1, kRows);
    for (int x = 0; x < r.w; ++x) {
      const float fx0 = u0 + (u1 - u0) * static_cast<float>(x) / static_cast<float>(r.w);
      const float fx1 = u0 + (u1 - u0) * static_cast<float>(x + 1) / static_cast<float>(r.w);
      const int c0 = std::clamp(static_cast<int>(fx0 * static_cast<float>(cols)), 0, cols - 1);
      const int c1 = std::clamp(static_cast<int>(std::ceil(fx1 * static_cast<float>(cols))), c0 + 1, cols);
      float sr = 0.0f, sg = 0.0f, sb = 0.0f;
      int n = 0;
      for (int rr = r0; rr < r1; ++rr)
        for (int cc = c0; cc < c1; ++cc) {
          if (color) {
            sr += g.at(og::ImageGrid::Red, rr, cc);
            sg += g.at(og::ImageGrid::Green, rr, cc);
            sb += g.at(og::ImageGrid::Blue, rr, cc);
          } else {
            sr += g.at(og::ImageGrid::Luma, rr, cc);
          }
          ++n;
        }
      const float k = 255.0f / static_cast<float>(n);
      auto to8 = [&](float v) { return std::clamp(static_cast<int>(std::lround(v * k)), 0, 255); };
      const Color col = color ? rgbColor(to8(sr), to8(sg), to8(sb)) : rgbColor(to8(sr), to8(sr), to8(sr));
      c.blend(r.x + x, r.y + y, col);
    }
  }
}

void ImgScreen::drawHistogram(Canvas& c, const Rect& r, const Pic& p, float alpha) {
  c.fillRound(r, 2, theme::bg, 0.75f * alpha);
  const int n = 64;
  for (int x = 0; x < r.w - 4; ++x) {
    const float h = p.hist[static_cast<size_t>(x * n / (r.w - 4))];
    const int bh = static_cast<int>(std::lround(h * static_cast<float>(r.h - 4)));
    if (bh > 0) c.vline(r.x + 2 + x, r.bottom() - 2 - bh, r.bottom() - 2, theme::text2, 0.7f * alpha);
  }
}

void ImgScreen::draw(Canvas& c, double ms) {
  if (st_.view == View::Catalog)
    drawCatalog(c);
  else if (st_.view == View::Camera || st_.view == View::Shot)
    drawCamera(c, ms);
  else
    drawDevelop(c);
  if (st_.overlay != Overlay::None) drawOverlay(c);
  if (text_.active()) {
    // Naming a preset: the name being typed in a box.
    const Rect b{40, 56, 240, 34};
    c.fillRound(b, 4, theme::surface);
    c.strokeRound(b, 4, theme::accent);
    fonts_.draw(c, Face::Text, theme::kSmall, b.x + 8, b.y + 12, tr("img.preset_name"), theme::text3);
    std::string t = text_.text();
    t.insert(text_.cursor(), "|");
    fonts_.draw(c, Face::Text, theme::kBody, b.x + 8, b.y + 27, fitText(fonts_, Face::Text, theme::kBody, t, b.w - 16), theme::text);
  }
  if (!message_.empty()) drawToast(c, fonts_, message_, theme::accent, kBody, kSoftTop - 5);
}

void ImgScreen::drawCatalog(Canvas& c) {
  const og::Patch& p = patch();
  int used = 0;
  for (const og::ImageSlot& im : p.images)
    if (!im.empty()) ++used;
  const std::string title = "IMAGES · " + trf("img.count", {std::to_string(used), std::to_string(og::kNumImageSlots)});
  fonts_.draw(c, Face::Text, theme::kSmall, 8, 28, title, theme::accentLight);
  for (int i = 0; i < og::kNumImageSlots; ++i) {
    const Rect f{8 + (i % 2) * 100, 32 + (i / 2) * 50, 96, 46};
    const bool sel = i == st_.slot;
    const og::ImageSlot& im = p.images[static_cast<size_t>(i)];
    if (im.empty()) {
      // Dashed frame: an empty slot.
      const Color dc = sel ? theme::accent : theme::line2;
      for (int x = f.x + 2; x < f.right() - 2; x += 4) {
        c.hline(x, std::min(x + 1, f.right() - 3), f.y, dc);
        c.hline(x, std::min(x + 1, f.right() - 3), f.bottom() - 1, dc);
      }
      for (int y = f.y + 2; y < f.bottom() - 2; y += 4) {
        c.vline(f.x, y, std::min(y + 1, f.bottom() - 3), dc);
        c.vline(f.right() - 1, y, std::min(y + 1, f.bottom() - 3), dc);
      }
      if (sel) c.glow(f, 4, theme::accent, 2, 0.3f);
      const std::string name = slotName(i);
      fonts_.draw(c, Face::Mono, theme::kBody, f.x + (f.w - fonts_.width(Face::Mono, theme::kBody, name)) / 2, f.y + 22, name, theme::text3);
      const std::string sub = tr("img.empty") + (cameraAvailable() ? " · CAMERA / FILE" : " · FILE");
      fonts_.draw(c, Face::Text, theme::kTiny, f.x + (f.w - fonts_.width(Face::Text, theme::kTiny, sub)) / 2, f.y + 32, sub, theme::text3);
      continue;
    }
    if (sel) c.glow(f, 4, theme::accent, 2, 0.35f);
    c.fillRound(f, 4, sel ? theme::accentBg : theme::accentBg2);
    c.strokeRound(f, 4, sel ? theme::accent : theme::accentLine);
    const Pic& pc = pic(i);
    const Rect th{f.x + 3, f.y + 3, 44, 40};
    if (pc.ok) {
      // Filled: the developed picture cut to the frame.
      const og::DevelopSettings& d = im.develop;
      const float aspect = static_cast<float>(pc.width) * cropW(d) / (static_cast<float>(pc.height) * cropH(d));
      const float box = static_cast<float>(th.w) / static_cast<float>(th.h);
      float u0 = 0.0f, u1 = 1.0f, v0 = 0.0f, v1 = 1.0f;
      if (aspect > box) {
        const float k = box / aspect;
        u0 = 0.5f - 0.5f * k;
        u1 = 0.5f + 0.5f * k;
      } else {
        const float k = aspect / box;
        v0 = 0.5f - 0.5f * k;
        v1 = 0.5f + 0.5f * k;
      }
      drawGrid(c, pc.dev, th, u0, u1, v0, v1);
    } else {
      c.fillRound(th, 2, theme::surface);
      fonts_.draw(c, Face::Mono, theme::kTiny, th.x + 4, th.y + 22, "?", theme::text3);
    }
    const int tx = f.x + 50;
    fonts_.draw(c, Face::MonoBold, theme::kSmall, tx, f.y + 9, slotName(i), theme::text);
    fonts_.draw(c, Face::Mono, theme::kTiny, tx, f.y + 17, fitText(fonts_, Face::Mono, theme::kTiny, fileName(im.source.data()), f.right() - tx - 3),
                theme::text2);
    fonts_.draw(c, Face::Mono, theme::kTiny, tx, f.y + 25, fromCamera(im.source.data()) ? "CAMERA" : "FILE", theme::text3);
    // The develop versions of this file (A, B ...), this slot's filled; "+" = COPY.
    int count = 0;
    const char me = versionOf(p, i, &count);
    int x = tx;
    for (int v = 0; v < count && v < 4; ++v) {
      const Rect chip{x, f.y + 30, 9, 9};
      const std::string s(1, static_cast<char>('A' + v));
      if (s[0] == me)
        c.fillRound(chip, 2, theme::accent);
      else
        c.strokeRound(chip, 2, theme::line2);
      fonts_.draw(c, Face::MonoBold, theme::kTiny, chip.x + 3, chip.y + 7, s, s[0] == me ? theme::bg : theme::text2);
      x += 11;
    }
    const Rect plus{x, f.y + 30, 9, 9};
    for (int k = 0; k < 9; k += 2) {
      c.blend(plus.x + k, plus.y, theme::line2);
      c.blend(plus.x + k, plus.bottom() - 1, theme::line2);
      c.blend(plus.x, plus.y + k, theme::line2);
      c.blend(plus.right() - 1, plus.y + k, theme::line2);
    }
    fonts_.draw(c, Face::Mono, theme::kTiny, plus.x + 3, plus.y + 7, "+", theme::text3);
  }
  // The selected slot's details.
  c.fillRound(kDetail, 4, theme::surface);
  c.strokeRound(kDetail, 4, theme::line2);
  const int s = st_.slot;
  const og::ImageSlot& im = p.images[static_cast<size_t>(s)];
  const int lx = kDetail.x + 5, rx = kDetail.right() - 5;
  auto row = [&](int y, const std::string& label, const std::string& value, Color vc, bool framed) {
    if (framed) {
      const Rect b{kDetail.x + 1, y - 7, kDetail.w - 2, 9};
      c.fillRound(b, 2, theme::accentBg);
      c.strokeRound(b, 2, theme::accent);
    }
    fonts_.draw(c, Face::Mono, theme::kSmall, lx, y, label, theme::text2);
    const std::string v = fitText(fonts_, Face::MonoBold, theme::kSmall, value, rx - lx - fonts_.width(Face::Mono, theme::kSmall, label) - 4);
    fonts_.draw(c, Face::MonoBold, theme::kSmall, rx - fonts_.width(Face::MonoBold, theme::kSmall, v), y, v, vc);
  };
  if (im.empty()) {
    fonts_.draw(c, Face::Text, theme::kSmall, lx, kDetail.y + 11, slotName(s) + " · " + tr("img.empty"), theme::accentLight);
    return;
  }
  int count = 0;
  const char ver = versionOf(p, s, &count);
  fonts_.draw(c, Face::Text, theme::kSmall, lx, kDetail.y + 11, slotName(s) + " · " + trf("img.version", {std::string(1, ver)}), theme::accentLight);
  const Pic& pc = pic(s);
  char buf[32];
  if (pc.ok)
    std::snprintf(buf, sizeof buf, "%d×%d", pc.width, pc.height);
  else
    std::snprintf(buf, sizeof buf, "--");
  const std::string preset = presetName(im.develop);
  std::snprintf(buf + 16, 16, "%c / %d", ver, count);
  row(kDetail.y + 20, "SOURCE", fromCamera(im.source.data()) ? "CAMERA" : "FILE", theme::text, false);
  row(kDetail.y + 30, "SIZE", buf, theme::text, false);
  row(kDetail.y + 40, "PRESET", preset.empty() ? "—" : preset, theme::text, false);
  row(kDetail.y + 50, "DEVELOP", buf + 16, theme::text, true);
  const std::vector<std::string> users = usedBy(p, s);
  row(kDetail.y + 60, "USED BY", std::to_string(users.size()), users.empty() ? theme::text3 : theme::arp, false);
  for (size_t i = 0; i < users.size() && i < 4; ++i) {
    std::string u = i == 3 && users.size() > 4 ? "…" : users[i];
    fonts_.draw(c, Face::Text, theme::kTiny, lx, kDetail.y + 70 + static_cast<int>(i) * 7, fitText(fonts_, Face::Text, theme::kTiny, u, kDetail.w - 10),
                theme::text3);
  }
}

// --- v0.98.10.1: the camera -----------------------------------------------

std::string ImgScreen::cameraDir() const {
  const std::string dir = synth_ && !synth_->resourceDir().empty() ? synth_->resourceDir() : std::string(".");
  return dir + "/Images/Camera";
}

void ImgScreen::openCamera() {
  camFrame_ = CameraFrame{};
  camStats_ = CameraStats{};
  timerEnd_ = -1.0;
  camDrawnMs_ = -1e9;
  nextName_ = nextCameraName(cameraDir());
  st_.view = View::Camera;
  dirty_ = true;
}

void ImgScreen::closeCamera() {
  timerEnd_ = -1.0;
  camFrame_ = CameraFrame{};
}

void ImgScreen::leave() {
  if (st_.view != View::Camera && st_.view != View::Shot) return;
  closeCamera();
  shot_ = ShotState{};  // a photo already saved stays in Images/Camera/
  st_.view = View::Catalog;
}

void ImgScreen::pressShoot() {
  if (timerOn_) {
    timerEnd_ = timerEnd_ >= 0.0 ? -1.0 : nowMs_ + kTimerMs;  // pressed again: stops the count
    return;
  }
  shootNow();
}

void ImgScreen::shootNow() {
  if (!camera_ || camera_->state() != Camera::State::Live || camFrame_.empty()) {
    message_ = tr("img.cam_not_ready");
    return;
  }
  if (shot_.saving) {
    message_ = tr("img.cam_wait");
    return;
  }
  const std::string dir = cameraDir();
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  const std::string name = nextCameraName(dir);
  shot_ = ShotState{};
  shot_.rel = "Images/Camera/" + name;
  shot_.abs = dir + "/" + name;
  shot_.saving = true;
  shotFrame_ = camFrame_;
  camera_->shoot(shot_.abs);
  st_.view = View::Shot;
}

void ImgScreen::retake() {
  if (shot_.saving) {
    shot_.discard = true;  // deleted as soon as it is there
  } else if (shot_.saved) {
    std::error_code ec;
    std::filesystem::remove(shot_.abs, ec);
    message_ = trf("img.cam_deleted", {fileName(shot_.rel)});
    shot_ = ShotState{};
    nextName_ = nextCameraName(cameraDir());
  }
  st_.view = View::Camera;
}

void ImgScreen::useShot(bool develop) {
  if (!shot_.saved) {
    message_ = tr("img.cam_wait");
    return;
  }
  og::ImageSlot im;
  im.set(shot_.rel.c_str());  // a new picture: undeveloped (as FILE)
  setSlot(st_.slot, im);
  closeCamera();
  shot_ = ShotState{};
  if (develop) {
    openDevelop(st_.slot);
  } else {
    st_.view = View::Catalog;
  }
}

void ImgScreen::handleCamera(const KeyAction& a) {
  if (a.type != KeyAction::Press) return;
  if (a.key == Key::Esc) {
    if (st_.view == View::Shot) {
      retake();
    } else {
      closeCamera();
      st_.view = View::Catalog;
    }
  } else if (a.key == Key::Enter) {
    if (st_.view == View::Shot)
      useShot(false);
    else
      pressShoot();
  }
}

// The frame (any size) into `r`, each pixel the mean of the ones it covers.
void ImgScreen::drawFrame(Canvas& c, const CameraFrame& f, const Rect& r) {
  if (f.empty() || r.w <= 0 || r.h <= 0) return;
  for (int y = 0; y < r.h; ++y) {
    const int y0 = y * f.height / r.h, y1 = std::max(y0 + 1, (y + 1) * f.height / r.h);
    for (int x = 0; x < r.w; ++x) {
      const int x0 = x * f.width / r.w, x1 = std::max(x0 + 1, (x + 1) * f.width / r.w);
      int sr = 0, sg = 0, sb = 0, n = 0;
      for (int yy = y0; yy < y1; ++yy)
        for (int xx = x0; xx < x1; ++xx) {
          const size_t i = (static_cast<size_t>(yy) * f.width + xx) * 3;
          sr += f.rgb[i];
          sg += f.rgb[i + 1];
          sb += f.rgb[i + 2];
          ++n;
        }
      c.blend(r.x + x, r.y + y, rgbColor(sr / n, sg / n, sb / n));
    }
  }
}

void ImgScreen::drawCamera(Canvas& c, double ms) {
  const bool shot = st_.view == View::Shot;
  const Rect pv{8, 22, 140, 105};  // 4:3, as the frames
  c.fillRound(pv, 3, theme::surface);
  const CameraFrame& f = shot ? shotFrame_ : camFrame_;
  const Camera::State cs = camera_ ? camera_->state() : Camera::State::Error;
  if (!f.empty()) {
    drawFrame(c, f, pv);
  } else {
    const std::string t = cs == Camera::State::Error ? trf("img.cam_error", {camera_ ? camera_->error() : std::string()})
                                                     : tr("img.cam_starting");
    const std::string ft = fitText(fonts_, Face::Text, theme::kSmall, t, pv.w - 10);
    fonts_.draw(c, Face::Text, theme::kSmall, pv.x + (pv.w - fonts_.width(Face::Text, theme::kSmall, ft)) / 2, pv.y + pv.h / 2 + 3, ft,
                cs == Camera::State::Error ? theme::accentLight : theme::text3);
  }
  if (!shot) {
    // Corner marks and the LIVE chip.
    auto corner = [&](int x, int y, int dx, int dy) {
      c.hline(std::min(x, x + dx * 8), std::max(x, x + dx * 8), y, theme::text);
      c.vline(x, std::min(y, y + dy * 8), std::max(y, y + dy * 8), theme::text);
    };
    corner(pv.x + 4, pv.y + 4, 1, 1);
    corner(pv.right() - 5, pv.y + 4, -1, 1);
    corner(pv.x + 4, pv.bottom() - 5, 1, -1);
    corner(pv.right() - 5, pv.bottom() - 5, -1, -1);
    if (cs == Camera::State::Live && !f.empty()) {
      const char* live = "LIVE";
      const Rect chip{pv.x + 16, pv.y + 6, fonts_.width(Face::MonoBold, theme::kTiny, live) + 13, 9};
      c.fillRound(chip, 2, theme::bg, 0.7f);
      c.fillRound(Rect{chip.x + 3, chip.y + 3, 3, 3}, 1, theme::accent);
      fonts_.draw(c, Face::MonoBold, theme::kTiny, chip.x + 9, chip.y + 7, live, theme::text);
    }
    if (timerEnd_ >= 0.0) {
      const int left = std::max(1, static_cast<int>(std::ceil((timerEnd_ - ms) / 1000.0)));
      const std::string t = std::to_string(left);
      const Rect tb{pv.x + pv.w / 2 - 14, pv.y + pv.h / 2 - 14, 28, 28};
      c.fillRound(tb, 14, theme::bg, 0.6f);
      fonts_.draw(c, Face::MonoBold, theme::kBody, tb.x + 14 - fonts_.width(Face::MonoBold, theme::kBody, t) / 2, tb.y + 18, t, theme::accent);
    }
  } else {
    const char* label = shot_.saved ? "SAVED" : "SAVING";
    const Rect chip{pv.x + 4, pv.y + 4, fonts_.width(Face::MonoBold, theme::kTiny, label) + 8, 9};
    c.fillRound(chip, 2, shot_.saved ? theme::arp : theme::accent);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, chip.x + 4, chip.y + 7, label, theme::bg);
  }
  const std::string into = "→ " + slotName(st_.slot);
  const Rect ib{pv.x + 4, pv.bottom() - 13, fonts_.width(Face::MonoBold, theme::kTiny, into) + 8, 9};
  c.fillRound(ib, 2, theme::bg, 0.7f);
  fonts_.draw(c, Face::MonoBold, theme::kTiny, ib.x + 4, ib.y + 7, into, theme::accentLight);

  // The panel on the right.
  const Rect pn{154, 22, 158, 105};
  c.fillRound(pn, 4, theme::surface);
  c.strokeRound(pn, 4, theme::line2);
  const int lx = pn.x + 5, rx = pn.right() - 5;
  auto row = [&](int y, const std::string& label, const std::string& value, Color vc) {
    fonts_.draw(c, Face::Mono, theme::kSmall, lx, y, label, theme::text2);
    const std::string v = fitText(fonts_, Face::MonoBold, theme::kSmall, value, rx - lx - fonts_.width(Face::Mono, theme::kSmall, label) - 4);
    fonts_.draw(c, Face::MonoBold, theme::kSmall, rx - fonts_.width(Face::MonoBold, theme::kSmall, v), y, v, vc);
  };
  auto hint = [&](int y, const std::string& t) {
    fonts_.draw(c, Face::Text, theme::kTiny, lx, y, fitText(fonts_, Face::Text, theme::kTiny, t, pn.w - 10), theme::text3);
  };
  if (!shot) {
    fonts_.draw(c, Face::Text, theme::kSmall, lx, pn.y + 11, "CAMERA · " + slotName(st_.slot), theme::accentLight);
    row(pn.y + 21, "SAVE AS", nextName_, theme::text);
    row(pn.y + 31, "SIZE", "1640×1232", theme::text);
    row(pn.y + 41, "TIMER", timerOn_ ? "3 s" : "OFF", timerOn_ ? theme::accentLight : theme::text3);
    c.hline(lx, rx, pn.y + 46, theme::line2);
    hint(pn.y + 55, tr("img.cam_values"));
    auto meter = [&](int y, const char* label, float v, bool hueBar, bool valid) {
      fonts_.draw(c, Face::Mono, theme::kSmall, lx, y, label, theme::text2);
      const Rect b{lx + 46, y - 6, 74, 6};
      if (hueBar) {
        for (int x = 0; x < b.w; ++x) {
          const float h = static_cast<float>(x) / static_cast<float>(b.w) * 6.0f;
          const float fr = h - std::floor(h);
          float R = 0, G = 0, B = 0;
          switch (static_cast<int>(h) % 6) {
            case 0: R = 1; G = fr; break;
            case 1: R = 1 - fr; G = 1; break;
            case 2: G = 1; B = fr; break;
            case 3: G = 1 - fr; B = 1; break;
            case 4: R = fr; B = 1; break;
            default: R = 1; B = 1 - fr; break;
          }
          c.vline(b.x + x, b.y, b.bottom() - 1, rgbColor(static_cast<int>(R * 200), static_cast<int>(G * 200), static_cast<int>(B * 200)),
                  valid ? 0.55f : 0.2f);
        }
        const int mx = b.x + static_cast<int>(v * static_cast<float>(b.w - 1));
        c.vline(mx, b.y - 1, b.bottom(), valid ? theme::text : theme::text3);
        c.vline(mx + 1, b.y - 1, b.bottom(), valid ? theme::text : theme::text3);
      } else {
        c.fillRound(b, 1, theme::bg);
        c.fillRound(Rect{b.x, b.y, std::max(2, static_cast<int>(v * static_cast<float>(b.w))), b.h}, 1, theme::accent);
      }
      char buf[8];
      std::snprintf(buf, sizeof buf, "%.2f", static_cast<double>(v));
      fonts_.draw(c, Face::MonoBold, theme::kSmall, rx - fonts_.width(Face::MonoBold, theme::kSmall, buf), y, buf, valid ? theme::text : theme::text3);
    };
    const bool live = !camFrame_.empty();
    meter(pn.y + 66, "CAM BRT", camStats_.brightness, false, live);
    meter(pn.y + 77, "CAM HUE", camHue_, true, live && camStats_.hueValid);
    meter(pn.y + 88, "CAM MOV", camStats_.motion, false, live);
    hint(pn.y + 100, tr("img.cam_hint_finder"));
  } else {
    fonts_.draw(c, Face::Text, theme::kSmall, lx, pn.y + 11, fileName(shot_.rel), theme::accentLight);
    char size[32] = "…", bytes[32] = "…";
    if (shot_.saved) {
      std::snprintf(size, sizeof size, "%d×%d", shot_.width, shot_.height);
      std::snprintf(bytes, sizeof bytes, "%ld KB", (shot_.bytes + 512) / 1024);
    }
    row(pn.y + 21, "SIZE", size, theme::text);
    row(pn.y + 31, "FILE", bytes, theme::text);
    row(pn.y + 41, "FOLDER", "Images/Camera", theme::text);
    row(pn.y + 51, "INTO", slotName(st_.slot), theme::accentLight);
    c.hline(lx, rx, pn.y + 57, theme::line2);
    hint(pn.y + 67, trf("img.cam_help_use", {slotName(st_.slot)}));
    hint(pn.y + 76, trf("img.cam_help_develop", {slotName(st_.slot)}));
    hint(pn.y + 85, tr("img.cam_help_retake"));
    hint(pn.y + 100, tr("img.cam_hint_shot"));
  }
}

void ImgScreen::drawTabs(Canvas& c) {
  int x = kTabsX;
  for (int i = 0; i < kPanels; ++i) {
    const int w = fonts_.width(Face::MonoBold, theme::kTiny, kPanelNames[i]) + 8;
    const Rect b{x, kTabsY, w, kTabsH};
    if (i == st_.panel) {
      if (st_.tabs) c.glow(b, 2, theme::accent, 2, 0.45f);
      c.fillRound(b, 2, theme::accent);
    } else {
      c.strokeRound(b, 2, theme::line2);
    }
    fonts_.draw(c, Face::MonoBold, theme::kTiny, b.x + 4, b.y + 7, kPanelNames[i], i == st_.panel ? theme::bg : theme::text2);
    x += w + 2;
  }
}

void ImgScreen::drawPicture(Canvas& c, const Rect& box) {
  const og::Patch& p = patch();
  const og::DevelopSettings& d = develop();
  Pic& pc = pic(st_.slot);
  c.fillRound(box, 4, theme::surface);
  if (!pc.ok) {
    c.strokeRound(box, 4, theme::accentLine);
    fonts_.draw(c, Face::Text, theme::kSmall, box.x + 6, box.y + box.h / 2,
                fitText(fonts_, Face::Text, theme::kSmall, trf("img.cannot_read", {pc.source}), box.w - 12), theme::text3);
    return;
  }
  const bool crop = static_cast<Panel>(st_.panel) == Panel::Crop;
  const float w0 = static_cast<float>(pc.width), h0 = static_cast<float>(pc.height);
  if (crop) {
    // CROP: the whole picture (developed without the crop) and the crop frame.
    og::DevelopSettings u = d;
    u.cropLeft = u.cropRight = u.cropTop = u.cropBottom = 0.0f;
    if (!pc.uncroppedValid || pc.uncroppedFor != u) {
      if (og::isIdentity(u))
        pc.uncropped = pc.src;
      else
        developer_.run(pc.src, u, og::developSeed(p.seed, st_.slot), pc.uncropped);
      pc.uncroppedFor = u;
      pc.uncroppedValid = true;
    }
    const Rect r = fitRect({box.x + 1, box.y + 1, box.w - 2, box.h - 2}, w0 / h0);
    drawGrid(c, pc.uncropped, r, 0.0f, 1.0f, 0.0f, 1.0f);
    const int x0 = r.x + static_cast<int>(std::lround(d.cropLeft / 100.0f * static_cast<float>(r.w)));
    const int x1 = r.right() - static_cast<int>(std::lround(d.cropRight / 100.0f * static_cast<float>(r.w)));
    const int y0 = r.y + static_cast<int>(std::lround(d.cropTop / 100.0f * static_cast<float>(r.h)));
    const int y1 = r.bottom() - static_cast<int>(std::lround(d.cropBottom / 100.0f * static_cast<float>(r.h)));
    c.fillRect({r.x, r.y, r.w, y0 - r.y}, theme::bg, 0.6f);
    c.fillRect({r.x, y1, r.w, r.bottom() - y1}, theme::bg, 0.6f);
    c.fillRect({r.x, y0, x0 - r.x, y1 - y0}, theme::bg, 0.6f);
    c.fillRect({x1, y0, r.right() - x1, y1 - y0}, theme::bg, 0.6f);
    const Rect f{x0, y0, std::max(2, x1 - x0), std::max(2, y1 - y0)};
    c.strokeRound(f, 0, theme::accent);
    // Thirds, as in Lightroom's crop overlay.
    for (int k = 1; k < 3; ++k) {
      c.vline(f.x + f.w * k / 3, f.y + 1, f.bottom() - 2, theme::text, 0.25f);
      c.hline(f.x + 1, f.right() - 2, f.y + f.h * k / 3, theme::text, 0.25f);
    }
  } else {
    const Rect r = fitRect({box.x + 1, box.y + 1, box.w - 2, box.h - 2}, w0 * cropW(d) / (h0 * cropH(d)));
    drawGrid(c, pc.dev, r, 0.0f, 1.0f, 0.0f, 1.0f);
    if (st_.before) {
      // BEFORE (held): the left half undeveloped (the same part of the file), a white line between.
      const int half = r.w / 2;
      const float u0 = d.cropLeft / 100.0f, u1 = 1.0f - d.cropRight / 100.0f;
      const float v0 = d.cropTop / 100.0f, v1 = 1.0f - d.cropBottom / 100.0f;
      drawGrid(c, pc.src, {r.x, r.y, half, r.h}, u0, u0 + (u1 - u0) * 0.5f, v0, v1);
      c.vline(r.x + half, r.y, r.bottom() - 1, theme::text);
      auto label = [&](int x, const char* s, Color bg, Color fg) {
        const int w = fonts_.width(Face::MonoBold, theme::kTiny, s) + 6;
        c.fillRound({x, r.y + 3, w, 8}, 2, bg, 0.85f);
        fonts_.draw(c, Face::MonoBold, theme::kTiny, x + 3, r.y + 9, s, fg);
      };
      label(r.x + 3, "BEFORE", theme::bg, theme::text);
      label(r.x + half + 4, "AFTER", theme::accent, theme::bg);
    }
    drawHistogram(c, {box.right() - 47, box.y + 3, 43, 20}, pc, 1.0f);
  }
  c.strokeRound(box, 4, theme::accentLine);
  // The slot and version, bottom left.
  const std::string cap = slotName(st_.slot) + " · " + trf("img.version", {std::string(1, versionOf(p, st_.slot))});
  const int cw = fonts_.width(Face::Text, theme::kTiny, cap) + 6;
  c.fillRound({box.x + 4, box.bottom() - 11, cw, 8}, 2, theme::bg, 0.75f);
  fonts_.draw(c, Face::Text, theme::kTiny, box.x + 7, box.bottom() - 5, cap, theme::text2);
}

void ImgScreen::drawRows(Canvas& c) {
  const Panel p = static_cast<Panel>(st_.panel);
  const og::DevelopSettings& d = develop();
  const int n = rowCount(p);
  const int sel = st_.row[static_cast<size_t>(st_.panel)];
  const int top = st_.top[static_cast<size_t>(st_.panel)];
  for (int k = 0; k < kRowsShown && top + k < n; ++k) {
    const int i = top + k;
    const RowDef& r = *rowDef(p, i);
    const int y = kRowsY + k * kRowH;
    const bool on = !st_.tabs && i == sel;
    if (on) {
      const Rect b{kRowsX, y, kRowsW, kRowH - 1};
      c.fillRound(b, 2, theme::accentBg);
      c.strokeRound(b, 2, theme::accent);
    }
    fonts_.draw(c, Face::Mono, theme::kSmall, kRowsX + 4, y + 7, r.label, on ? theme::text : theme::text2);
    const std::string v = rowValue(p, i, d);
    fonts_.draw(c, Face::MonoBold, theme::kSmall, kRowsX + kRowsW - 4 - fonts_.width(Face::MonoBold, theme::kSmall, v), y + 7, v, theme::text);
    if (r.kind != Kind::Bipolar && r.kind != Kind::Unipolar) continue;
    // The bar: from the centre (−/+) or from the left.
    const int by = y + 4;
    c.hline(kBarX, kBarX + kBarW, by, theme::line2);
    const float val = d.*(r.f);
    if (r.kind == Kind::Bipolar) {
      const int mid = kBarX + kBarW / 2;
      const float hi = std::max(std::fabs(r.lo), std::fabs(r.hi));
      const int len = static_cast<int>(std::lround(val / hi * static_cast<float>(kBarW / 2)));
      c.vline(mid, by - 2, by + 2, theme::text3);
      if (len != 0) c.fillRect({std::min(mid, mid + len), by - 1, std::abs(len), 3}, theme::accent);
      c.fillRect({mid + len - 1, by - 2, 2, 5}, theme::accentLight);
    } else {
      const int len = static_cast<int>(std::lround((val - r.lo) / (r.hi - r.lo) * static_cast<float>(kBarW)));
      if (len > 0) c.fillRect({kBarX, by - 1, len, 3}, theme::accent);
      c.fillRect({kBarX + len - 1, by - 2, 2, 5}, theme::accentLight);
    }
  }
  if (n > kRowsShown) {
    const int h = kRowsShown * kRowH;
    const int bh = std::max(4, h * kRowsShown / n), by = kRowsY + (h - bh) * top / std::max(1, n - kRowsShown);
    c.fillRect({kRowsX + kRowsW + 2, kRowsY, 1, h}, theme::line2);
    c.fillRect({kRowsX + kRowsW + 2, by, 1, bh}, theme::accent);
  }
}

void ImgScreen::drawCurve(Canvas& c) {
  const og::DevelopSettings& d = develop();
  const Rect g = kCurveBox;
  c.fillRound(g, 4, theme::accentBg2);
  const Pic& pc = pic(st_.slot);
  const Rect in{g.x + 2, g.y + 2, g.w - 4, g.h - 4};
  // The histogram behind the curve.
  if (pc.ok)
    for (int x = 0; x < in.w; ++x) {
      const float h = pc.hist[static_cast<size_t>(x * 64 / in.w)];
      const int bh = static_cast<int>(std::lround(h * static_cast<float>(in.h) * 0.85f));
      if (bh > 0) c.vline(in.x + x, in.bottom() - bh, in.bottom() - 1, theme::accentLine, 0.9f);
    }
  for (int k = 1; k < 4; ++k) {
    c.vline(in.x + in.w * k / 4, in.y, in.bottom() - 1, theme::line, 0.8f);
    c.hline(in.x, in.right() - 1, in.y + in.h * k / 4, theme::line, 0.8f);
  }
  for (int k = 0; k < in.w; k += 3)  // the diagonal, dashed
    c.blend(in.x + k, in.bottom() - 1 - k * (in.h - 1) / std::max(1, in.w - 1), theme::text3, 0.6f);
  std::array<float, 1025> lut{};
  og::toneCurveTable(d, lut);
  auto px = [&](float x) { return static_cast<float>(in.x) + x / 255.0f * static_cast<float>(in.w - 1); };
  auto py = [&](float y) { return static_cast<float>(in.bottom() - 1) - y / 255.0f * static_cast<float>(in.h - 1); };
  float lx = px(0.0f), ly = py(lut[0] * 255.0f);
  for (int x = 1; x < in.w; ++x) {
    const float t = static_cast<float>(x) / static_cast<float>(in.w - 1);
    const float y = py(lut[static_cast<size_t>(std::lround(t * 1024.0f))] * 255.0f);
    const float xx = static_cast<float>(in.x + x);
    c.line(lx, ly, xx, y, theme::accentLight, 1.0f, 1.5f);
    lx = xx;
    ly = y;
  }
  const int sel = std::clamp(st_.point, 0, d.curvePoints - 1);
  for (int i = 0; i < d.curvePoints; ++i) {
    const int cx = static_cast<int>(std::lround(px(d.curve[static_cast<size_t>(i)].x)));
    const int cy = static_cast<int>(std::lround(py(d.curve[static_cast<size_t>(i)].y)));
    if (i == sel && !st_.tabs) {
      c.glow({cx - 2, cy - 2, 5, 5}, 2, theme::text, 2, 0.4f);
      c.fillRound({cx - 2, cy - 2, 5, 5}, 2, theme::text);
    } else {
      c.fillRound({cx - 1, cy - 1, 3, 3}, 1, theme::bg);
      c.strokeRound({cx - 1, cy - 1, 3, 3}, 1, theme::accentLight);
    }
  }
  c.strokeRound(g, 4, theme::accentLine);
  // The selected point (R / G / B curves: a later candidate, UI_SPEC 17).
  const og::CurvePoint& q = d.curve[static_cast<size_t>(sel)];
  const int x = g.right() + 4;
  auto line = [&](int y, const char* label, const std::string& v) {
    fonts_.draw(c, Face::Mono, theme::kSmall, x, y, label, theme::text2);
    fonts_.draw(c, Face::MonoBold, theme::kSmall, x + fonts_.width(Face::Mono, theme::kSmall, label) + 3, y, v, theme::text);
  };
  line(g.y + 61, "POINT", std::to_string(sel + 1));
  line(g.y + 70, "IN", std::to_string(static_cast<int>(std::lround(q.x))));
  line(g.y + 79, "OUT", std::to_string(static_cast<int>(std::lround(q.y))));
}

void ImgScreen::drawDevelop(Canvas& c) {
  drawPicture(c, kPicBox);
  drawTabs(c);
  if (static_cast<Panel>(st_.panel) == Panel::Curve)
    drawCurve(c);
  else
    drawRows(c);
}

void ImgScreen::drawOverlay(Canvas& c) {
  const Rect b{30, 24, 260, 104};
  c.fillRound(b, 4, theme::surface);
  c.strokeRound(b, 4, theme::accent);
  const bool files = st_.overlay == Overlay::Files;
  const std::string title = files ? trf("img.files_title", {slotName(st_.slot)}) : "PRESET · " + slotName(st_.slot);
  fonts_.draw(c, Face::Text, theme::kSmall, b.x + 6, b.y + 10, title, theme::accentLight);
  const int n = files ? static_cast<int>(files_.size()) : static_cast<int>(presets_.size()) + 1;
  constexpr int kShown = 8;
  const std::string cur = files ? std::string(patch().images[static_cast<size_t>(st_.slot)].source.data()) : presetName(develop());
  for (int k = 0; k < kShown && st_.listTop + k < n; ++k) {
    const int i = st_.listTop + k;
    const Rect r{b.x + 3, b.y + 14 + k * 11, b.w - 6, 10};
    const bool on = i == st_.listRow;
    if (on) {
      c.fillRound(r, 2, theme::accentBg);
      c.strokeRound(r, 2, theme::accent);
    }
    std::string s;
    bool mark = false;
    if (files) {
      s = files_[static_cast<size_t>(i)];
      mark = s == cur;
    } else if (i == 0) {
      s = tr("img.preset_save");
    } else {
      s = presets_[static_cast<size_t>(i - 1)].name;
      mark = s == cur;
      if (i - 1 >= static_cast<int>(og::builtinDevelopPresets().size())) s += "  (USER)";
    }
    fonts_.draw(c, Face::Text, theme::kSmall, r.x + 4, r.y + 8, fitText(fonts_, Face::Text, theme::kSmall, s, r.w - 20), on ? theme::text : theme::text2);
    if (mark) c.fillRound({r.right() - 9, r.y + 3, 4, 4}, 2, theme::accentLight);  // the one in use
  }
}

}  // namespace og::ui
