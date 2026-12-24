// The VECTOR screen (v0.96.1; devdocs/ui_mockups/Mode_VECTOR, UI_SPEC 7.2):
// the plane with a wave in each corner (A top left, B top right, C bottom
// left, D bottom right), the point where the sound is now, the path as a
// dashed line, and the table of the plane's and the chosen corner's values.
// Soft key PATH edits the path on the picture. Switching a channel to VECTOR
// routes the tilt (the IMU; the PAD in the simulator) to X and Y.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "channel.h"
#include "core/params.h"
#include "core/resources.h"
#include "core/wavetable.h"
#include "i18n.h"
#include "modes/mode.h"
#include "viz_data.h"

namespace og::ui {

namespace {

constexpr Rect kVecPanel{66, kHeaderH + 5, 130, 110};  // the plane
constexpr Rect kVecTable{200, kHeaderH + 5, 113, 110};  // the values (11 rows)
constexpr Rect kField{90, kHeaderH + 20, 82, 64};       // X -1..1, Y +1 (top) .. -1
constexpr int kCornerParams = 6;                        // WAVE, USER WAVE, SHAPE, TUNE, FINE, LEVEL
constexpr int kPointParams = 4;                         // X, Y, TIME, BEATS
constexpr int kMaxPoints = 8;

Color channelColor(int ch) { return ch == 0 ? theme::chA : ch == 1 ? theme::chB : theme::chC; }
const og::ParamLayout& layoutOf(const og::ChannelPatch& cp) { return *og::modeOps(cp.mode).layout; }
float param(const og::ChannelPatch& cp, const char* key) {
  const int i = layoutOf(cp).find(key);
  return i >= 0 ? cp.params[static_cast<size_t>(i)] : 0.0f;
}
og::ModDest xyDest(int ch, int axis) { return static_cast<og::ModDest>(16 + ch * 16 + axis); }  // mode 1 / 2 (any mode target)
og::ModSource tiltSource(int axis) { return axis == 0 ? og::ModSource::ImuTiltX : og::ModSource::ImuTiltY; }

float fx(float x) { return static_cast<float>(kField.x) + (x + 1.0f) * 0.5f * static_cast<float>(kField.w - 1); }
float fy(float y) { return static_cast<float>(kField.y) + (1.0f - y) * 0.5f * static_cast<float>(kField.h - 1); }

void dashed(Canvas& c, float x0, float y0, float x1, float y1, Color col, float a) {
  const float len = std::hypot(x1 - x0, y1 - y0);
  if (len < 0.5f) return;
  for (float t = 0.0f; t < len; t += 5.0f) {
    const float u = t / len, v = std::min(len, t + 3.0f) / len;
    c.line(x0 + (x1 - x0) * u, y0 + (y1 - y0) * u, x0 + (x1 - x0) * v, y0 + (y1 - y0) * v, col, a);
  }
}

}  // namespace

bool ChannelScreen::pathEditing(int ch) const {
  const State& s = st_[static_cast<size_t>(ch)];
  const og::ChannelPatch& cp = channel(ch);
  return s.pathEdit && s.page == 0 && s.op == 0 && cp.enabled && cp.mode == og::SynthMode::Vector;
}

// --- The tilt routes ---------------------------------------------------------------

int ChannelScreen::tiltRouteSlot(int ch, int axis) const {
  const og::Patch& p = patch();
  for (int s = 0; s < og::config::kNumModSlots; ++s) {
    const og::ModSlot& m = p.matrix[static_cast<size_t>(s)];
    if (m.source == tiltSource(axis) && m.dest == xyDest(ch, axis)) return s;
  }
  return -1;
}

namespace {
// The routes a mode gets when it is chosen on this screen: the tilt axis, the
// mode target and the amount (SPEC 19 #85 VECTOR, #86 WEST).
struct TiltRoute {
  int axis, target;
  float amount;
};
int tiltRoutesOf(int mode, const TiltRoute** out) {
  static const TiltRoute kVec[] = {{0, 0, 1.0f}, {1, 1, 1.0f}};  // tilt X -> X, tilt Y -> Y
  static const TiltRoute kWest[] = {{1, 0, 0.6f}};               // tilt Y -> FOLD
  static const TiltRoute kModal[] = {{0, 3, 0.5f}};              // tilt X -> POSITION (v0.96.3)
  static const TiltRoute kVocoder[] = {{1, 0, 0.5f}};            // tilt Y -> FORMANT (v0.96.4)
  if (mode == static_cast<int>(og::SynthMode::Vector)) {
    *out = kVec;
    return 2;
  }
  if (mode == static_cast<int>(og::SynthMode::Vocoder)) {
    *out = kVocoder;
    return 1;
  }
  if (mode == static_cast<int>(og::SynthMode::Modal)) {
    *out = kModal;
    return 1;
  }
  if (mode == static_cast<int>(og::SynthMode::West)) {
    *out = kWest;
    return 1;
  }
  *out = nullptr;
  return 0;
}
}  // namespace

void ChannelScreen::tiltRoutes(int ch, int from, int to) {
  // The author's rules (v0.96.1, SPEC 19 #85; WEST v0.96.2, #86): switching
  // MODE here to VECTOR makes "tilt X -> X" and "tilt Y -> Y" (amount 1.0),
  // to WEST "tilt Y -> FOLD" (0.6), in free slots, unless something is routed
  // there already; switching away removes the ones this screen made if they
  // are still as made. A full matrix says so. A patch that is loaded gets
  // nothing added. `from` / `to`: the mode, -1 = none (channel off).
  const int patchKey = synth_ ? synth_->patchIndex() : -1;
  if (patchKey != tiltFor_) {
    tiltSlot_.fill(-1);
    tiltFor_ = patchKey;
  }
  const TiltRoute* rt = nullptr;
  int n = tiltRoutesOf(from, &rt);
  for (int i = 0; i < 2; ++i) {
    int8_t& made = tiltSlot_[static_cast<size_t>(ch * 2 + i)];
    if (made >= 0 && i < n) {
      const og::ModSlot& m = patch().matrix[static_cast<size_t>(made)];
      if (m.source == tiltSource(rt[i].axis) && m.dest == xyDest(ch, rt[i].target) && m.amount == rt[i].amount)
        setMatrixSlot(made, og::ModSlot{});
    }
    made = -1;
  }
  n = tiltRoutesOf(to, &rt);
  for (int i = 0; i < n; ++i) {
    const og::ModDest dest = xyDest(ch, rt[i].target);
    bool taken = false;
    int free = -1;
    for (int s = 0; s < og::config::kNumModSlots; ++s) {
      const og::ModSlot& m = patch().matrix[static_cast<size_t>(s)];
      if (m.source != og::ModSource::None && m.dest == dest) taken = true;
      if (free < 0 && m.source == og::ModSource::None && m.dest == og::ModDest::None) free = s;
    }
    if (taken) continue;
    if (free < 0) {
      message_ = tr("ch.matrix_full");
      continue;
    }
    og::ModSlot m;
    m.source = tiltSource(rt[i].axis);
    m.dest = dest;
    m.amount = rt[i].amount;
    setMatrixSlot(free, m);
    tiltSlot_[static_cast<size_t>(ch * 2 + i)] = static_cast<int8_t>(free);
  }
}

// --- Keys ----------------------------------------------------------------------------

void ChannelScreen::vectorKey(int ch, int index, const KeyAction& a) {
  (void)a;
  State& s = st_[static_cast<size_t>(ch)];
  const og::ChannelPatch& cp = channel(ch);
  const og::ParamLayout& lay = layoutOf(cp);
  const int loop = lay.find("path_loop"), points = lay.find("path_points");
  const int n = std::clamp(static_cast<int>(std::lround(cp.params[static_cast<size_t>(points)])), 2, kMaxPoints);
  if (pathEditing(ch)) {
    switch (index) {
      case 0: s.point = (std::clamp(s.point, 0, n - 1) + n - 1) % n; break;  // ◀ PT
      case 1: s.point = (std::clamp(s.point, 0, n - 1) + 1) % n; break;      // PT ▶
      case 2:                                                                 // + PT
        if (n < kMaxPoints) {
          setParam(ch, points, static_cast<float>(n + 1));
          s.point = n;
        }
        break;
      case 3:                                                                 // − PT
        if (n > 2) {
          setParam(ch, points, static_cast<float>(n - 1));
          s.point = std::min(s.point, n - 2);
        }
        break;
      default: setParam(ch, loop, cp.params[static_cast<size_t>(loop)] >= 0.5f ? 0.0f : 1.0f); break;
    }
    return;
  }
  const int base = std::clamp(s.corner, 0, 3) * kCornerParams;
  switch (index) {
    case 0: {  // CORNER: on its row, the next corner (A -> B -> C -> D -> A)
      const std::vector<Row> rs = rows(ch);
      const bool there = s.focus == Focus::Body && s.row >= 0 && s.row < static_cast<int>(rs.size()) &&
                         rs[static_cast<size_t>(s.row)].kind == Row::Corner;
      if (there) s.corner = (std::clamp(s.corner, 0, 3) + 1) % 4;
      jumpTo(ch, 0, Row::Corner);
      break;
    }
    case 1: jumpTo(ch, base + 0); break;  // WAVE
    case 2: jumpTo(ch, base + 3); break;  // TUNE
    case 3:                               // PATH: edit it on the picture
      s.pathEdit = true;
      s.focus = Focus::Body;
      s.point = std::clamp(s.point, 0, n - 1);
      break;
    default: setParam(ch, loop, cp.params[static_cast<size_t>(loop)] >= 0.5f ? 0.0f : 1.0f); break;
  }
}

void ChannelScreen::handlePath(int ch, const KeyAction& a) {
  // The arrows move the point (0.05 a step), Shift + left / right changes the
  // time to the next point, DEL puts the point back, ESC leaves.
  State& s = st_[static_cast<size_t>(ch)];
  const og::ChannelPatch& cp = channel(ch);
  const og::ParamLayout& lay = layoutOf(cp);
  if (a.key == Key::Esc) {
    if (a.type == KeyAction::Press) s.pathEdit = false;
    return;
  }
  const int n = std::clamp(static_cast<int>(std::lround(param(cp, "path_points"))), 2, kMaxPoints);
  s.point = std::clamp(s.point, 0, n - 1);
  const int base = lay.find("p1_x") + s.point * kPointParams;
  const int time = base + (param(cp, "path_sync") >= 0.5f ? 3 : 2);
  const Arrow ar = arrowOf(a.key);
  auto step = [&](int index, int dir, bool big) {
    setParam(ch, index, og::stepParam(lay.params[index], cp.params[static_cast<size_t>(index)], dir, big));
  };
  if (ar == Arrow::Left || ar == Arrow::Right) {
    step(a.shift() ? time : base, ar == Arrow::Left ? -1 : 1, false);
  } else if (ar == Arrow::Up || ar == Arrow::Down) {
    step(base + 1, ar == Arrow::Up ? 1 : -1, false);
  } else if (a.key == Key::Del && a.type == KeyAction::Press) {
    for (int k = 0; k < kPointParams; ++k) setParam(ch, base + k, lay.params[base + k].def);
  }
}

// --- The picture -------------------------------------------------------------------

void ChannelScreen::drawVector(Canvas& c, int ch) {
  const State& s = st_[static_cast<size_t>(ch)];
  const og::ChannelPatch& cp = channel(ch);
  const og::ParamLayout& lay = layoutOf(cp);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  const bool edit = pathEditing(ch);
  const bool pathOn = param(cp, "path") >= 0.5f, loop = param(cp, "path_loop") >= 0.5f;
  const bool sync = param(cp, "path_sync") >= 0.5f;
  const int n = std::clamp(static_cast<int>(std::lround(param(cp, "path_points"))), 2, kMaxPoints);
  const int p0 = lay.find("p1_x");
  auto pt = [&](int i, int k) { return cp.params[static_cast<size_t>(p0 + i * kPointParams + k)]; };

  c.fillRound(kVecPanel, 4, ac.bg2);
  c.strokeRound(kVecPanel, 4, edit ? theme::arp : ac.line);
  // The plane: a frame and quarter lines.
  for (int k = 0; k <= 4; ++k) {
    const float a = k == 0 || k == 4 ? 0.9f : 0.45f;
    c.vline(kField.x + (kField.w - 1) * k / 4, kField.y, kField.bottom() - 1, ac.line, a);
    c.hline(kField.x, kField.right() - 1, kField.y + (kField.h - 1) * k / 4, ac.line, a);
  }

  // Where the sound is: the sounding voice's X / Y (path, modulation and tilt
  // included); with no voice, the values as set plus the tilt and the path's start.
  const int rx = tiltRouteSlot(ch, 0), ry = tiltRouteSlot(ch, 1);
  float x = param(cp, "x"), y = param(cp, "y");
  og::ModeDisplay d;
  if (shown(ch, d)) {
    x = d.value;
    y = d.value2;
  } else {
    if (rx >= 0) x += tiltX_ * patch().matrix[static_cast<size_t>(rx)].amount;
    if (ry >= 0) y += tiltY_ * patch().matrix[static_cast<size_t>(ry)].amount;
    if (pathOn) {
      x += pt(0, 0);
      y += pt(0, 1);
    }
  }
  x = std::clamp(x, -1.0f, 1.0f);
  y = std::clamp(y, -1.0f, 1.0f);

  // The corners: letter, share, wave picture, wave name; brighter with its share.
  const float u = (x + 1.0f) * 0.5f, v = (y + 1.0f) * 0.5f;
  const float share[4] = {(1.0f - u) * v, u * v, (1.0f - u) * (1.0f - v), u * (1.0f - v)};
  static const char* const kWave[] = {"SAW", "PULSE", "TRI", "SINE", "WHITE", "PINK", "USER"};
  const og::PatchResources* res = synth_ ? synth_->resources() : nullptr;
  for (int k = 0; k < 4; ++k) {
    const Rect b{k % 2 == 0 ? kVecPanel.x + 2 : kVecPanel.right() - 33, k < 2 ? kVecPanel.y + 2 : kVecPanel.bottom() - 40, 31, 28};
    const int base = k * kCornerParams;
    const int wave = std::clamp(static_cast<int>(std::lround(cp.params[static_cast<size_t>(base)])), 0, 6);
    const int userRef = static_cast<int>(std::lround(cp.params[static_cast<size_t>(base + 1)]));
    const float shape = cp.params[static_cast<size_t>(base + 2)];
    const float w = share[k];
    const bool cur = k == std::clamp(s.corner, 0, 3);
    c.fillRound(b, 3, theme::bg);
    c.fillRound(b, 3, ac.main, 0.06f + 0.30f * w);
    if (cur && !edit) c.glow(b, 3, ac.main, 2, 0.3f);
    c.strokeRound(b, 3, cur ? ac.main : ac.line);
    char buf[16];
    std::snprintf(buf, sizeof buf, "%c", 'A' + k);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, b.x + 3, b.y + 8, buf, theme::text);
    std::snprintf(buf, sizeof buf, "%d%%", static_cast<int>(std::lround(w * 100.0f)));
    fonts_.draw(c, Face::Mono, theme::kTiny, b.right() - 3 - fonts_.width(Face::Mono, theme::kTiny, buf), b.y + 8, buf,
                mix(theme::text3, theme::text, std::min(1.0f, w * 2.0f)));
    // One period of the wave, warped by SHAPE as the engine does (shared via viz_data).
    const og::MipWave* user = wave == 6 && res && userRef >= 1 && userRef <= 8 ? res->waves[static_cast<size_t>(userRef - 1)] : nullptr;
    const float cy = static_cast<float>(b.y) + 14.0f, half = 3.5f, a = 0.35f + 0.65f * std::min(1.0f, w * 2.0f);
    const int wd = b.w - 7;
    std::vector<float> cornerWave(static_cast<size_t>(wd + 1));
    sampleVaWave(wave, shape, user, 1, wd + 1, cornerWave.data(), 7u + static_cast<uint32_t>(k), true);
    float px = 0.0f, py = 0.0f;
    for (int i = 0; i <= wd; ++i) {
      const float xx = static_cast<float>(b.x + 3 + i), yy = cy - cornerWave[static_cast<size_t>(i)] * half;
      if (i > 0) c.line(px, py, xx, yy, ac.light, a);
      px = xx;
      py = yy;
    }
    std::string name = kWave[wave];
    if (wave == 6 && userRef >= 1) name += " " + std::to_string(userRef);
    fonts_.draw(c, Face::Mono, theme::kTiny, b.x + 3, b.bottom() - 3, fitText(fonts_, Face::Mono, theme::kTiny, name, b.w - 5),
                cur ? theme::text : theme::text2);
  }

  // The path: dashed, closed while LOOP is on, the points numbered. Dim while
  // PATH is off and it is edited; not drawn at all otherwise.
  if (pathOn || edit) {
    const float a = pathOn ? 1.0f : 0.5f;
    c.setClip({kVecPanel.x + 1, kVecPanel.y + 1, kVecPanel.w - 2, kVecPanel.h - 2});
    for (int i = 0; i < (loop ? n : n - 1); ++i) {
      const int j = (i + 1) % n;
      dashed(c, fx(pt(i, 0)), fy(pt(i, 1)), fx(pt(j, 0)), fy(pt(j, 1)), theme::arp, a);
    }
    for (int i = 0; i < n; ++i) {
      const int cx = static_cast<int>(std::lround(fx(pt(i, 0)))), cy = static_cast<int>(std::lround(fy(pt(i, 1))));
      const Rect r{cx - 4, cy - 4, 9, 9};
      const bool cur = edit && i == std::clamp(s.point, 0, n - 1);
      if (cur) c.glow(r, 4, theme::arp, 2, 0.4f);
      c.fillRound(r, 4, cur ? theme::arp : theme::bg);
      c.strokeRound(r, 4, theme::arp, a);
      char buf[4];
      std::snprintf(buf, sizeof buf, "%d", i + 1);
      fonts_.draw(c, Face::MonoBold, theme::kTiny, cx - fonts_.width(Face::MonoBold, theme::kTiny, buf) / 2 + 1, cy + 3, buf,
                  cur ? theme::bg : theme::arp);
    }
    c.setClip(kBody);
  }

  // The point of the sound: white, glowing.
  {
    const int cx = static_cast<int>(std::lround(fx(x))), cy = static_cast<int>(std::lround(fy(y)));
    const Rect r{cx - 2, cy - 2, 5, 5};
    c.glow(r, 2, theme::text, 3, 0.4f);
    c.fillRound(r, 2, theme::text);
  }

  // The line under the plane: X, Y and what moves them; the point while the path is edited.
  char full[64], mid[64] = "", tight[64];
  if (edit) {
    const int i = std::clamp(s.point, 0, n - 1);
    const std::string t = og::formatParam(lay.params[p0 + i * kPointParams + (sync ? 3 : 2)], pt(i, sync ? 3 : 2));
    std::snprintf(full, sizeof full, "PT %d · X %+.2f · Y %+.2f · %s%s", i + 1, static_cast<double>(pt(i, 0)),
                  static_cast<double>(pt(i, 1)), t.c_str(), sync ? " beats" : "");
    std::snprintf(mid, sizeof mid, "PT%d X%+.2f Y%+.2f %s%s", i + 1, static_cast<double>(pt(i, 0)), static_cast<double>(pt(i, 1)),
                  t.c_str(), sync ? " b" : "");
    std::snprintf(tight, sizeof tight, "PT%d %+.2f %+.2f %s%s", i + 1, static_cast<double>(pt(i, 0)), static_cast<double>(pt(i, 1)),
                  t.c_str(), sync ? " b" : "");
  } else {
    bool other = false;
    for (const og::ModSlot& m : patch().matrix)
      other = other || (m.source != og::ModSource::None && (m.dest == xyDest(ch, 0) || m.dest == xyDest(ch, 1)));
    const char* by = pathOn ? "PATH" : rx >= 0 || ry >= 0 ? (tiltImu_ ? "IMU" : "PAD") : other ? "MOD" : "";
    std::snprintf(full, sizeof full, "X %+.2f · Y %+.2f%s%s", static_cast<double>(x), static_cast<double>(y), by[0] ? " · " : "", by);
    std::snprintf(tight, sizeof tight, "X%+.2f Y%+.2f %s", static_cast<double>(x), static_cast<double>(y), by);
  }
  const int lx = kVecPanel.x + 3, lw = kVecPanel.w - 6;
  const std::string line = fonts_.width(Face::Mono, theme::kTiny, full) <= lw              ? std::string(full)
                           : mid[0] && fonts_.width(Face::Mono, theme::kTiny, mid) <= lw ? std::string(mid)
                                                                                         : fitText(fonts_, Face::Mono, theme::kTiny, tight, lw);
  fonts_.draw(c, Face::Mono, theme::kTiny, lx + (lw - fonts_.width(Face::Mono, theme::kTiny, line)) / 2, kVecPanel.bottom() - 4, line,
              edit ? theme::arp : theme::text2);

  drawRows(c, ch, kVecTable);
}

}  // namespace og::ui
