#include "icons.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

namespace og::ui {

namespace {

constexpr float kPi = 3.14159265f;

struct Pen {
  Canvas& c;
  Color col;
  float scale, ox, oy;  // view box -> pixels
  float x = 0.0f, y = 0.0f, sx = 0.0f, sy = 0.0f;  // current point, subpath start
  float cx2 = 0.0f, cy2 = 0.0f;                    // last control point (S)
  void segment(float x0, float y0, float x1, float y1) {
    const float ax = ox + x0 * scale, ay = oy + y0 * scale, bx = ox + x1 * scale, by = oy + y1 * scale;
    if (std::fabs(bx - ax) + std::fabs(by - ay) < 0.35f)
      c.blend(static_cast<int>(std::lround(ax)), static_cast<int>(std::lround(ay)), col);  // a dot ("h.01")
    else
      c.line(ax, ay, bx, by, col);
  }
  void lineTo(float nx, float ny) {
    segment(x, y, nx, ny);
    x = nx;
    y = ny;
  }
  void cubic(float x1, float y1, float x2, float y2, float x3, float y3) {
    const float x0 = x, y0 = y;
    for (int i = 1; i <= 12; ++i) {
      const float t = static_cast<float>(i) / 12.0f, u = 1.0f - t;
      lineTo(u * u * u * x0 + 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t * x3,
             u * u * u * y0 + 3 * u * u * t * y1 + 3 * u * t * t * y2 + t * t * t * y3);
    }
    cx2 = x2;
    cy2 = y2;
  }
  void quad(float x1, float y1, float x2, float y2) {
    const float x0 = x, y0 = y;
    for (int i = 1; i <= 10; ++i) {
      const float t = static_cast<float>(i) / 10.0f, u = 1.0f - t;
      lineTo(u * u * x0 + 2 * u * t * x1 + t * t * x2, u * u * y0 + 2 * u * t * y1 + t * t * y2);
    }
  }
  // SVG elliptical arc (endpoint parameterisation, F.6 of the SVG spec).
  void arc(float rx, float ry, float rotDeg, bool large, bool sweep, float x2, float y2) {
    const float x1 = x, y1 = y;
    if (rx == 0.0f || ry == 0.0f || (x1 == x2 && y1 == y2)) {
      lineTo(x2, y2);
      return;
    }
    rx = std::fabs(rx);
    ry = std::fabs(ry);
    const float phi = rotDeg * kPi / 180.0f, cp = std::cos(phi), sp = std::sin(phi);
    const float dx = (x1 - x2) / 2, dy = (y1 - y2) / 2;
    const float x1p = cp * dx + sp * dy, y1p = -sp * dx + cp * dy;
    const float lam = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
    if (lam > 1.0f) {
      rx *= std::sqrt(lam);
      ry *= std::sqrt(lam);
    }
    float num = rx * rx * ry * ry - rx * rx * y1p * y1p - ry * ry * x1p * x1p;
    const float den = rx * rx * y1p * y1p + ry * ry * x1p * x1p;
    float co = den > 0.0f ? std::sqrt(std::fmax(0.0f, num / den)) : 0.0f;
    if (large == sweep) co = -co;
    const float cxp = co * rx * y1p / ry, cyp = -co * ry * x1p / rx;
    const float ccx = cp * cxp - sp * cyp + (x1 + x2) / 2, ccy = sp * cxp + cp * cyp + (y1 + y2) / 2;
    auto angle = [](float ux, float uy, float vx, float vy) {
      const float a = std::atan2(ux * vy - uy * vx, ux * vx + uy * vy);
      return a;
    };
    const float t1 = angle(1, 0, (x1p - cxp) / rx, (y1p - cyp) / ry);
    float dt = angle((x1p - cxp) / rx, (y1p - cyp) / ry, (-x1p - cxp) / rx, (-y1p - cyp) / ry);
    if (!sweep && dt > 0) dt -= 2 * kPi;
    if (sweep && dt < 0) dt += 2 * kPi;
    const int n = std::max(4, static_cast<int>(std::fabs(dt) / (kPi / 10.0f)));
    for (int i = 1; i <= n; ++i) {
      const float t = t1 + dt * static_cast<float>(i) / static_cast<float>(n);
      const float ex = rx * std::cos(t), ey = ry * std::sin(t);
      lineTo(cp * ex - sp * ey + ccx, sp * ex + cp * ey + ccy);
    }
    x = x2;
    y = y2;
  }
};

struct Reader {
  const char* p;
  void skip() {
    while (*p == ' ' || *p == ',' || *p == '\t') ++p;
  }
  bool number() {
    skip();
    return *p == '-' || *p == '+' || *p == '.' || std::isdigit(static_cast<unsigned char>(*p));
  }
  float num() {
    skip();
    char* end = nullptr;
    const float v = std::strtof(p, &end);
    p = end ? end : p + 1;
    return v;
  }
  bool flag() {  // arc flags may be written without separators ("a9 9 0 1 0 0 18")
    skip();
    const bool f = *p == '1';
    ++p;
    return f;
  }
};

}  // namespace

void drawPathIcon(Canvas& c, const char* path, int cx, int cy, int size, Color col) {
  if (!path) return;
  const float scale = static_cast<float>(size) / 24.0f;
  Pen pen{c, col, scale, static_cast<float>(cx) - 12.0f * scale + 0.5f, static_cast<float>(cy) - 12.0f * scale + 0.5f};
  Reader r{path};
  char cmd = 0;
  while (true) {
    r.skip();
    if (!*r.p) break;
    if (std::isalpha(static_cast<unsigned char>(*r.p))) cmd = *r.p++;
    else if (!cmd) break;
    const bool rel = std::islower(static_cast<unsigned char>(cmd)) != 0;
    const float bx = rel ? pen.x : 0.0f, by = rel ? pen.y : 0.0f;
    switch (std::toupper(static_cast<unsigned char>(cmd))) {
      case 'M': {
        const float nx = bx + r.num(), ny = by + r.num();
        pen.x = pen.sx = nx;
        pen.y = pen.sy = ny;
        cmd = rel ? 'l' : 'L';  // further pairs are lines
        break;
      }
      case 'L': {
        const float nx = bx + r.num(), ny = by + r.num();
        pen.lineTo(nx, ny);
        break;
      }
      case 'H': pen.lineTo(bx + r.num(), pen.y); break;
      case 'V': pen.lineTo(pen.x, by + r.num()); break;
      case 'C': {
        const float x1 = bx + r.num(), y1 = by + r.num(), x2 = bx + r.num(), y2 = by + r.num();
        const float x3 = bx + r.num(), y3 = by + r.num();
        pen.cubic(x1, y1, x2, y2, x3, y3);
        break;
      }
      case 'S': {
        const float x1 = 2 * pen.x - pen.cx2, y1 = 2 * pen.y - pen.cy2;
        const float x2 = bx + r.num(), y2 = by + r.num(), x3 = bx + r.num(), y3 = by + r.num();
        pen.cubic(x1, y1, x2, y2, x3, y3);
        break;
      }
      case 'Q': {
        const float x1 = bx + r.num(), y1 = by + r.num(), x2 = bx + r.num(), y2 = by + r.num();
        pen.quad(x1, y1, x2, y2);
        break;
      }
      case 'A': {
        const float rx = r.num(), ry = r.num(), rot = r.num();
        const bool large = r.flag(), sweep = r.flag();
        const float x2 = bx + r.num(), y2 = by + r.num();
        pen.arc(rx, ry, rot, large, sweep, x2, y2);
        break;
      }
      case 'Z':
        pen.lineTo(pen.sx, pen.sy);
        cmd = 0;
        continue;
      default: return;  // unknown command: stop
    }
    if (std::toupper(static_cast<unsigned char>(cmd)) != 'C' && std::toupper(static_cast<unsigned char>(cmd)) != 'S') {
      pen.cx2 = pen.x;
      pen.cy2 = pen.y;
    }
    if (!r.number() && !std::isalpha(static_cast<unsigned char>(*r.p)) && *r.p) ++r.p;
  }
}

const char* iconPathFor(const std::string& label) {
  // The mockups' icons (devdocs/ui_mockups/src), and the same style for the
  // keys of the screens they do not show.
  static const std::unordered_map<std::string, const char*> kPaths = {
      {"+ PT", "M12 5v14M5 12h14"},
      // v0.97.1: Set_MIDI, Set_Keyboard, Set_Info.
      {"LEARN", "M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18zM12 8v4l3 3"},
      {"PORT", "M6 3v6M18 3v6M4 9h16v4a8 8 0 0 1-16 0z"},
      {"LAYOUT", "M3 6h18v12H3zM7 6v7M11 6v7M15 6v7"},
      {"LICENSE", "M12 8h.01M11 12h1v5h1M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18z"},
      // v0.97: Img_Catalog, Img_Basic.
      {"CAMERA", "M4 8h4l2-3h4l2 3h4v11H4zM12 11a3 3 0 1 0 0 6 3 3 0 0 0 0-6z"},
      {"FILE", "M6 3h8l4 4v14H6zM14 3v4h4"},
      {"COPY", "M8 8h12v12H8zM4 4h12v2M4 4v12h2"},
      {"DEVELOP", "M4 6h4M12 6h8M4 12h10M18 12h2M4 18h2M10 18h10M8 4v4M14 10v4M6 16v4"},
      {"◀ PANEL", "M15 6l-6 6 6 6"},
      {"PANEL ▶", "M9 6l6 6-6 6"},
      {"BEFORE", "M12 4v16M4 6h6v12H4zM14 6h6v12h-6z"},
      {"PRESET", "M4 6h16M4 12h10M4 18h6M18 14l3 3-3 3"},
      {"- PT", "M5 12h14"},
      {"− PT", "M5 12h14"},
      {"◀ PT", "M15 6l-6 6 6 6"},
      {"PT ▶", "M9 6l6 6-6 6"},
      {"◀ OP", "M15 6l-6 6 6 6"},
      {"OP ▶", "M9 6l6 6-6 6"},
      {"AGE", "M12 7v5l3 3M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18z"},
      {"ALGO", "M6 4v6M6 14v6M12 4v16M18 4v6M6 10h12"},
      {"ARP", "M4 18h4v-4h4v-4h4V6h4"},
      {"BREATH", "M3 8h11a3 3 0 1 0-3-3M3 16h15a3 3 0 1 1-3 3M3 12h8"},
      {"CONFIG", "M4 6h16M4 12h16M4 18h16"},
      {"CORNER", "M5 5h5v5H5zM14 14h5v5h-5z"},
      {"CURVE", "M4 20C8 20 10 4 20 4"},
      {"CUTOFF", "M3 8h10c3 0 4 10 8 10"},
      {"END", "M18 4v16M14 12L6 6v12z"},
      {"ENV", "M3 20l4-14 4 8 3-4 7 10"},
      {"FREEZE", "M12 2v20M4 6l16 12M20 6L4 18"},
      {"GLITCH", "M3 12h4l2-6 3 12 3-9 2 3h4"},
      {"GRAIN", "M6 8h.01M12 6h.01M18 9h.01M8 14h.01M15 13h.01M10 18h.01M17 18h.01"},
      {"HOLD", "M6 6h4v12H6zM14 6h4v12h-4z"},
      {"IMAGE", "M4 5h16v14H4zM4 15l5-5 4 4 3-3 4 4"},
      {"LATCH", "M7 11V8a5 5 0 0 1 10 0v3M5 11h14v9H5z"},
      {"LIST", "M8 6h12M8 12h12M8 18h12M4 6h.01M4 12h.01M4 18h.01"},
      {"LOOP", "M4 12a8 8 0 0 1 14-5M20 12a8 8 0 0 1-14 5M18 3v4h-4M6 21v-4h4"},
      {"LYRICS", "M4 6h16M4 12h10M4 18h13"},
      {"MAIN", "M2 18L12 6v12L22 6"},
      {"MAP", "M9 18V6l10-2v12M9 18a3 3 0 1 1-6 0 3 3 0 0 1 6 0z"},
      {"MOD", "M4 16h5V8h6v8h5"},
      {"MORPH", "M4 12h16M14 6l6 6-6 6M10 6L4 12l6 6"},
      {"PATH", "M4 18l5-9 4 5 7-9"},
      {"PITCH", "M12 4v16M8 8l4-4 4 4"},
      {"POS", "M4 12h16M14 6l6 6-6 6"},
      {"RELEASE", "M5 5l14 14M5 19h14"},
      {"RESET", "M4 12a8 8 0 1 0 3-6.2M4 4v5h5"},
      {"RESO", "M3 16h7l2-10 2 10h7"},
      {"ROOT", "M9 18V6l10-2v12M9 18a3 3 0 1 1-6 0 3 3 0 0 1 6 0zM19 16a3 3 0 1 1-6 0 3 3 0 0 1 6 0z"},
      {"ROWS", "M4 6h16M4 10h16M4 14h16M4 18h16"},
      {"SCOPE", "M2 12c2-6 4-6 6 0s4 6 6 0 4-6 6 0"},
      {"SHIFT", "M7 4v16M3 16l4 4 4-4M17 20V4M13 8l4-4 4 4"},
      {"SOURCE", "M4 12h2l2-6 3 12 3-9 2 3h4"},
      {"SPEC A", "M4 20V6M8 20V10M12 20V13M16 20v-4M20 20v-2"},
      {"SPEC B", "M4 20V6M8 20v-2M12 20V12M16 20v-2M20 20v-5"},
      {"SPECT", "M4 20V10M8 20V4M12 20v-8M16 20V8M20 20v-5"},
      {"SGRAM", "M4 4h16v16H4zM4 9h16M4 14h16M9 4v16M14 4v16"},
      {"START", "M6 4v16M10 12l8-6v12z"},
      {"STEREO", "M2 12c2-5 4-5 6 0s4 5 6 0 4-5 6 0M2 14c2 4 4 4 6 0"},
      {"STRETCH", "M3 12h18M7 8l-4 4 4 4M17 8l4 4-4 4"},
      {"SWAP", "M7 4v16M3 16l4 4 4-4M17 20V4M13 8l4-4 4 4"},
      {"SYNC", "M4 12a8 8 0 0 1 14-5M20 12a8 8 0 0 1-14 5M18 3v4h-4M6 21v-4h4"},
      {"TABLE", "M4 4h16v16H4zM4 10h16M4 16h16"},
      {"TAPESET", "M7 12a3 3 0 1 0 0-.01M17 12a3 3 0 1 0 0-.01M3 6h18v12H3z"},
      {"TEMPL", "M4 4h7v7H4zM13 4h7v7h-7zM4 13h7v7H4zM13 13h7v7h-7z"},
      {"TILT", "M4 18L20 6"},
      {"TIME", "M12 7v5l3 3M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18z"},
      {"TONE", "M4 18h4V8h4v6h4V4h4"},
      {"TYPE", "M4 6h16M4 12h16M4 18h16"},
      {"UNISON", "M4 8h16M4 12h16M4 16h16"},
      {"VOWEL", "M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18zM12 8v8M8 12h8"},
      {"TUNE", "M12 4v16M8 8l4-4 4 4"},
      // v0.96.2 WEST (Mode_WEST): a folded wave, the symmetry axis, a fast wave, the gate, the strike.
      // v0.96.3 MODAL (Mode_MODAL): layers, a mallet, the position, the brightness, a decay curve.
      {"MATERIAL", "M12 3l9 5-9 5-9-5zM3 12l9 5 9-5M3 16l9 5 9-5"},
      {"EXCITER", "M14 4l6 6-9 9H5v-6z"},
      {"DECAY", "M4 5c2 10 8 14 16 14"},
      {"POSITION", "M5 12h14M12 5v14"},
      {"BRIGHT", "M12 8a4 4 0 1 0 0 8 4 4 0 0 0 0-8zM12 2v3M12 19v3M2 12h3M19 12h3"},
      // GRAND: a hammer's head on its shank, the case, a slow beat.
      {"HAMMER", "M4 5h9v6H4zM13 8h3v3M8 11v9"},
      {"BODY", "M4 20V7c0-4 7-4 8 1s8 3 8 8v4z"},
      {"MOTION", "M2 12c2-3 3-3 5 0M7 12c2-8 5 8 7 0M14 12c2-5 4 5 8 0"},
      {"FOLD", "M3 15l3-9 3 12 3-12 3 12 3-12 3 9"},
      {"SYM", "M12 4v16M6 9l6-5 6 5"},
      {"FM", "M3 12c1-5 2-5 3 0s2 5 3 0 2-5 3 0 2 5 3 0 2-5 3 0 2 3 3 1"},
      {"LPG", "M4 18c4 0 5-12 8-12s4 12 8 12"},
      {"STRIKE", "M13 3l-7 11h5l-1 7 7-11h-5z"},
      {"WAVE", "M2 12c2-6 4-6 6 0s4 6 6 0 4-6 6 0"},
      {"WOW/FLT", "M2 12c3-4 5-4 8 0s5 4 8 0 3-3 4-2"},
      {"ZONES", "M3 6h6v12H3zM9 6h6v12H9zM15 6h6v12h-6z"},
      // The same style for the screens without a mockup (v0.93).
      {"RATE", "M12 7v5l3 3M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18z"},  // Perf_ARP
      {"PHASE", "M2 12c2-6 4-6 6 0s4 6 6 0 4-6 6 0M12 3v18"},
      {"FADE", "M3 19L21 5v14z"},
      {"SRC", "M4 12h2l2-6 3 12 3-9 2 3h4"},
      {"DEST", "M3 12h13M12 7l5 5-5 5M20 5v14"},
      {"AMT", "M4 18L20 6v12z"},
      {"VIA", "M3 12h6M15 12h6M9 8l4 4-4 4"},
      {"CLEAR", "M5 6h14M9 6V4h6v2M7 6l1 14h8l1-14"},  // Perf_STEP
      {"LEVEL", "M6 20V12M12 20V4M18 20V9"},
      {"PAN", "M3 12h18M12 8v8M3 9v6M21 9v6"},
      {"VEL", "M5 20h14M12 4v12M8 12l4 4 4-4"},
      {"ADSR", "M3 20l4-14 4 6h6l4 8"},
      {"FREQ", "M2 12c1-5 2-5 3 0s2 5 3 0 2-5 3 0 2 5 3 0 2-5 3 0 2 5 3 0"},
      {"FB", "M4 10h12M12 6l4 4-4 4M16 10v8H6v-8"},
      {"DAMP", "M3 6c4 0 6 12 18 12"},
      {"MIX", "M4 6l8 12 8-12"},
      {"DRIVE", "M3 18c6 0 6-12 18-12"},
      {"BIAS", "M3 14h18M12 4v6M9 7l3 3 3-3"},
      {"BANDS", "M5 20V8M9 20V4M13 20V12M17 20V6M21 20V14"},
      {"FORMANT", "M8 20V5M4 9l4-4 4 4M16 4v15M12 15l4 4 4-4"},  // v0.96.4: up and down
      {"RATIO", "M5 19L19 5M5 6h5M14 18h5"},
      {"ADD", "M12 5v14M5 12h14"},
      {"DEL", "M5 12h14"},
      // v0.94: Perf_ARP, Perf_STEP, Perf_GLITCH, FX_Pads, FX_Delay, FX_Limiter.
      {"PATTERN", "M4 18h4v-4h4v-4h4V6h4"},
      {"OCT", "M7 4v16M3 8l4-4 4 4M17 20V4M13 16l4 4 4-4"},
      {"GATE", "M3 18V6h8v12M13 18h8"},
      {"◀ ST", "M15 6l-6 6 6 6"},
      {"ST ▶", "M9 6l6 6-6 6"},
      {"ON/OFF", "M12 3v9M6.3 7.3a8 8 0 1 0 11.4 0"},
      {"RAND", "M4 4h16v16H4zM9 9h.01M15 15h.01M15 9h.01M9 15h.01"},
      {"AMOUNT", "M4 20h16M7 20V12M12 20V6M17 20v-9"},
      {"CHAOS", "M3 12h4l2-6 3 12 3-9 2 3h4"},
      {"BYPASS", "M4 12h5M15 12h5M9 12l6-6"},
      {"EDIT", "M4 20l4-1 11-11-3-3L5 16zM14 6l3 3"},
      {"DRY", "M12 3s7 7 7 12a7 7 0 0 1-14 0c0-5 7-12 7-12z"},
      // v0.95 PATCH (Patch_List, Patch_Save)
      {"FILTER", "M4 5h16l-6 8v6l-4-2v-4z"},
      {"SORT", "M7 4v16M3 16l4 4 4-4M17 4v16M13 8l4-4 4 4"},
      {"★ FAV", "M12 3l2.8 5.8 6.2.9-4.5 4.4 1 6.3L12 17.8 6.5 20.4l1-6.3L3 9.7l6.2-.9z"},
      {"TAG", "M3 12V4h8l10 10-8 8z M7.5 8.5h.01"},
      {"MENU", "M4 7h16M4 12h16M4 18h16"},
      {"LOAD", "M12 4v12M6 10l6 6 6-6M4 20h16"},
      {"SAVE", "M5 4h11l3 3v13H5zM8 4v5h7V4M8 20v-6h8v6"},
      {"SAVE AS", "M5 4h11l3 3v13H5zM12 11v6M9 14h6"},
      {"CATEGORY", "M4 4h7v7H4zM13 4h7v7h-7zM4 13h7v7H4zM13 13h7v7h-7z"},
      {"NAME", "M4 7V5h16v2M12 5v14M9 19h6"},
      // v0.95.1 PATCH (Patch_Card, Patch_Waves)
      {"EXPORT", "M12 16V4M6 10l6-6 6 6M4 20h16"},
      {"IMPORT", "M12 4v12M6 10l6 6 6-6M4 20h16"},
      {"QR", "M4 4h6v6H4zM14 4h6v6h-6zM4 14h6v6H4zM14 14h2v2h-2zM18 18h2v2h-2zM14 18h2"},
      {"WAV", "M3 12h2l2-6 3 12 3-9 2 6 2-3h4"},
      {"BUILT-IN", "M4 12c2-6 4-6 6 0s4 6 6 0 3-4 4-2"},
      {"FDBK", "M4 12a8 8 0 1 0 3-6.2M4 4v5h5"},
      {"CEIL", "M4 6h16M8 10l4-4 4 4M12 6v14"},
      {"REL", "M4 4l16 16"},
      {"BITS", "M4 18h4v-4h4v-4h4V6h4"},
      {"DOWN", "M4 6h4v4h4v4h4v4h4"},
      {"DEPTH", "M2 12c3-5 5-5 8 0s5 5 8 0 3-4 4-3"},
      {"WOW", "M2 12c3-4 5-4 8 0s5 4 8 0 3-3 4-2"},
      {"FLUTTER", "M2 12c1-3 2-3 3 0s2 3 3 0 2-3 3 0 2 3 3 0 2-3 3 0 2 3 3 0"},
      {"SIZE", "M4 4h16v16H4zM8 8h8v8H8z"},
      {"WIDTH", "M3 12h18M7 8l-4 4 4 4M17 8l4 4-4 4"},
      // v0.98.8: SMP (FILES, REC).
      {"REC", "M6 12a6 6 0 1 0 12 0a6 6 0 1 0-12 0z"},
      {"STOP", "M6 6h12v12H6z"},
      {"FOLDER", "M3 7h6l2 2h10v10H3z"},
      {"LISTEN", "M8 5l11 7-11 7z"},
      {"BARS", "M3 6h18M3 18h18M9 6v12M15 6v12"},
      {"SPLIT", "M3 6h18M3 18h18M9 6v12M15 6v12"},  // v0.98.8.1: ZONES
      // v0.98.8.2: SMP > EDIT (the mockup 06_edit).
      {"S / E", "M6 4v16M10 12l8-6v12z"},
      {"S", "M6 4v16M10 12l8-6v12z"},
      {"E", "M18 4v16M14 12L6 6v12z"},
      {"ZOOM", "M10 4a6 6 0 1 0 .01 0M15 15l6 6M7 10h6M10 7v6"},
      {"APPLY", "M4 12l5 5L20 6"},
      {"CANCEL", "M6 6l12 12M18 6L6 18"},
      // v0.98.8.3: the tape sets (the mockups 11 / 12).
      {"NEW", "M12 5v14M5 12h14"},
      {"MOVE", "M12 3v18M7 8l5-5 5 5M7 16l5 5 5-5"},
      {"AUTO", "M4 18L9 6l5 12M6 14h6M16 6h4v12"},
      {"FRAMES", "M4 6h16M4 12h16M4 18h16"},       // v0.98.8.4 (SMP > TABLE)
      {"1 WAVE", "M3 12c2-6 4-6 6 0s4 6 6 0 4-6 6 0"},
      {"THRESH", "M3 18h4V14h4V10h4V6h6M3 10h18"},
      {"DISCARD", "M5 7h14M10 7V4h4v3M7 7l1 13h8l1-13"},
  };
  const auto it = kPaths.find(label);
  return it != kPaths.end() ? it->second : nullptr;
}

}  // namespace og::ui
