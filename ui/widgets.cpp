#include "widgets.h"

#include "icons.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>

#include "config.h"
#include "i18n.h"

namespace og::ui {

const char* tabLabel(Tab t) {
  static const char* const kLabels[] = {"PLAY", "A", "B", "C", "MOD", "PERF", "FX", "IMG", "SMP", "PATCH", "SET"};
  const int i = static_cast<int>(t);
  return i >= 0 && i < kTabCount ? kLabels[i] : "?";
}

Color tabColor(Tab t) {
  switch (t) {
    case Tab::A: return theme::chA;
    case Tab::B: return theme::chB;
    case Tab::C: return theme::chC;
    default: return theme::accent;
  }
}

namespace {

void drawBattery(Canvas& c, int x, int y, int percent, bool charging, Color col) {
  // 13 x 7 body with a 1-pixel tip.
  c.strokeRound({x, y, 13, 7}, 1, col);
  c.fillRect({x + 13, y + 2, 1, 3}, col);
  const int w = std::max(0, std::min(9, (percent * 9 + 50) / 100));
  c.fillRect({x + 2, y + 2, w, 3}, col);
  if (charging) {  // a small bolt over the body
    c.line(static_cast<float>(x + 7), static_cast<float>(y - 1), static_cast<float>(x + 5),
           static_cast<float>(y + 4), theme::arp);
    c.line(static_cast<float>(x + 5), static_cast<float>(y + 4), static_cast<float>(x + 8),
           static_cast<float>(y + 3), theme::arp);
    c.line(static_cast<float>(x + 8), static_cast<float>(y + 3), static_cast<float>(x + 6),
           static_cast<float>(y + 8), theme::arp);
  }
}

// v0.98.2: the speaker (6 x 9) and the headphones (9 x 9), drawn like the
// battery (lines and blocks of the pixel grid).
void drawSpeakerIcon(Canvas& c, int x, int y, Color col) {
  c.fillRect({x, y + 3, 2, 3}, col);  // the magnet
  for (int i = 0; i < 4; ++i) c.fillRect({x + 2 + i, y + 3 - i, 1, 3 + 2 * i}, col);  // the cone
}

void drawHeadphonesIcon(Canvas& c, int x, int y, Color col) {
  c.hline(x + 2, x + 6, y, col);  // the band
  c.fillRect({x + 1, y + 1, 1, 1}, col);
  c.fillRect({x + 7, y + 1, 1, 1}, col);
  c.fillRect({x, y + 2, 1, 3}, col);
  c.fillRect({x + 8, y + 2, 1, 3}, col);
  c.fillRect({x, y + 5, 2, 4}, col);  // the ear pads
  c.fillRect({x + 7, y + 5, 2, 4}, col);
}

}  // namespace

int volumeLevel(int db) {
  const int span = -kVolumeDisplayMinDb;
  const int d = std::clamp(db, kVolumeDisplayMinDb, 0) - kVolumeDisplayMinDb;
  return (d * 100 + span / 2) / span;
}

std::string volumeText(int db, bool inDb, bool unit) {
  char buf[16];
  if (inDb)
    std::snprintf(buf, sizeof buf, unit ? "%d dB" : "%d", db);
  else
    std::snprintf(buf, sizeof buf, "%d", volumeLevel(db));
  return buf;
}

int drawVolume(Canvas& c, Fonts& f, int rx, int base, const VolumeStatus& v) {
  // Right to left from rx; returns the new left edge. The icon is the output
  // (speaker / headphones); red while muted, amber while the speaker is held
  // down for a microphone patch.
  if (!v.shown) return rx;
  const Color col = v.muted ? theme::accent : v.limited ? theme::arp : theme::text2;
  const int top = 3;  // icons are 9 px tall: y 3..11, the battery's 5..11
  auto icon = [&](int x) {
    if (v.headphones)
      drawHeadphonesIcon(c, x, top, col);
    else
      drawSpeakerIcon(c, x, top, col);
  };
  const int iconW = v.headphones ? 9 : 6;
  char buf[16];
  // The icon, then the value ("MUTE" while muted); a ceiling line over a value
  // held down for a microphone patch (UI_SPEC 3.1, the author's A).
  // Pad numeric values to 3 monospace characters ("  3" / " 78" / "100" / "-60")
  // so every digit column and every item to the left stays pixel-fixed.
  int limW = 0;
  if (v.muted) {
    std::snprintf(buf, sizeof buf, "MUTE");
  } else {
    const std::string raw = volumeText(v.db, v.inDb, false);
    limW = f.width(Face::Mono, theme::kTiny, raw);
    std::snprintf(buf, sizeof buf, "%3s", raw.c_str());
  }
  const int slotW = std::max(f.width(Face::Mono, theme::kTiny, buf), f.width(Face::Mono, theme::kTiny, "100"));
  const int tx = rx - slotW;
  f.draw(c, Face::Mono, theme::kTiny, tx, base, buf, col);
  if (v.limited && !v.muted) c.hline(rx - limW, rx - 1, top, theme::arp);
  rx = tx - 2 - iconW;
  icon(rx);
  return rx;
}

// "0RIGENESIS" with the slashed zero (CLAUDE.md), letters spaced out.
int drawLogo(Canvas& c, Fonts& f, int x, int base, int px, Color col) {
  const std::string name = config::kProductName;
  int pen = x;
  for (size_t i = 0; i < name.size(); ++i) {
    const std::string ch = i == 0 ? std::string("0") : name.substr(i, 1);
    const int w = f.draw(c, Face::Display, px, pen, base, ch, col);
    if (i == 0) {
      const float top = static_cast<float>(base - f.ascent(Face::Display, px) * 7 / 10);
      c.line(static_cast<float>(pen) + 0.5f, static_cast<float>(base) - 0.5f, static_cast<float>(pen + w) - 0.5f, top,
             theme::accentPale, 0.8f);
    }
    pen += w + 1;
  }
  return pen - x;
}

// Text cut with "…" to fit `maxW` pixels.
std::string fitText(Fonts& f, Face face, int px, const std::string& s, int maxW) {
  if (f.width(face, px, s) <= maxW) return s;
  std::string t = s;
  while (!t.empty() && f.width(face, px, t + "…") > maxW) {
    size_t cut = t.size() - 1;
    while (cut > 0 && (static_cast<uint8_t>(t[cut]) & 0xC0) == 0x80) --cut;
    t.erase(cut);
  }
  return t + "…";
}

std::string fitPath(Fonts& f, Face face, int px, const std::string& s, int maxW) {
  if (f.width(face, px, s) <= maxW) return s;
  const size_t slash = s.rfind('/');
  if (slash == std::string::npos) return fitText(f, face, px, s, maxW);
  std::string folder = s.substr(0, slash);
  const std::string file = s.substr(slash);  // "/MK2Flute-C4.wav"
  while (!folder.empty() && f.width(face, px, folder + "…" + file) > maxW) {
    size_t cut = folder.size() - 1;
    while (cut > 0 && (static_cast<uint8_t>(folder[cut]) & 0xC0) == 0x80) --cut;
    folder.erase(cut);
  }
  if (!folder.empty()) return folder + "…" + file;
  return fitText(f, face, px, "…" + file, maxW);
}

namespace {

// v0.99.34: where a line may break (wrapText). CJK text breaks between any two
// characters, but a line never starts with a closing mark, a full stop or a
// long-vowel sign, and never ends with an opening bracket. Latin words and
// numbers stay whole.
bool isCjk(uint32_t cp) { return cp >= 0x2E80; }
bool noLineStart(uint32_t cp) {
  switch (cp) {
    case ')': case ']': case '}': case ',': case '.': case ':': case ';': case '!': case '?': case '%':
    case 0x00B0: case 0x00B7: case 0x2019: case 0x201D: case 0x2026: case 0x30FB: case 0x30FC:  // ° · ’ ” … ・ ー
    case 0x3001: case 0x3002: case 0x3005: case 0x3009: case 0x300B: case 0x300D: case 0x300F: case 0x3011: case 0x3015:  // 、。々〉》」』】〕
    case 0x3041: case 0x3043: case 0x3045: case 0x3047: case 0x3049: case 0x3063: case 0x3083: case 0x3085: case 0x3087:  // small kana
    case 0x30A1: case 0x30A3: case 0x30A5: case 0x30A7: case 0x30A9: case 0x30C3: case 0x30E3: case 0x30E5: case 0x30E7:
    case 0xFF01: case 0xFF05: case 0xFF09: case 0xFF0C: case 0xFF0E: case 0xFF0F: case 0xFF1A: case 0xFF1B: case 0xFF1F:  // ！％），．／：；？
    case 0xFF3D: case 0xFF5D: return true;
    default: return false;
  }
}
bool noLineEnd(uint32_t cp) {
  switch (cp) {
    case '(': case '[': case '{': case 0x2018: case 0x201C: case 0x3008: case 0x300A: case 0x300C: case 0x300E: case 0x3010:
    case 0x3014: case 0xFF08: case 0xFF3B: case 0xFF5B: return true;
    default: return false;
  }
}
bool mayBreak(uint32_t before, uint32_t after) {
  if (after == ' ') return false;
  if (before == ' ') return !noLineStart(after);
  if (noLineStart(after) || noLineEnd(before)) return false;
  return isCjk(before) || isCjk(after);
}

}  // namespace

std::vector<std::string> wrapText(Fonts& f, Face face, int px, const std::string& s, int maxW, int maxLines) {
  std::vector<std::string> lines;
  std::vector<size_t> starts;  // where each line starts in `s`
  size_t start = 0, brk = 0;   // the line; the last place it may end (= start: none yet)
  uint32_t prev = 0;
  const auto push = [&](size_t end) {
    size_t e = end;
    while (e > start && s[e - 1] == ' ') --e;
    lines.push_back(s.substr(start, e - start));
    starts.push_back(start);
  };
  size_t i = 0;
  while (i < s.size()) {
    size_t j = i;
    const uint32_t cp = nextCodepoint(s, j);
    if (cp == '\n') {  // v0.98.7: a line break of its own
      push(i);
      start = brk = i = j;
      prev = 0;
      continue;
    }
    if (i > start && mayBreak(prev, cp)) brk = i;
    // A space at the edge hangs over it.
    if (cp != ' ' && i > start && f.width(face, px, s.substr(start, j - start)) > maxW) {
      size_t end = brk > start ? brk : i;  // a word longer than the line is cut
      if (end == i && noLineStart(cp)) {     // ... not right before a mark: a letter goes down with it
        size_t back = i;
        do --back;
        while (back > start && (static_cast<unsigned char>(s[back]) & 0xC0) == 0x80);
        if (back > start) end = back;
      }
      push(end);
      start = brk = end;
      // What went down may be too wide already: measured again from its start.
      i = end;
      prev = 0;
      continue;
    }
    prev = cp;
    i = j;
  }
  if (start < s.size()) push(s.size());
  if (maxLines > 0 && static_cast<int>(lines.size()) > maxLines) {
    std::string last = s.substr(starts[static_cast<size_t>(maxLines - 1)]);
    std::replace(last.begin(), last.end(), '\n', ' ');
    lines.resize(static_cast<size_t>(maxLines));
    lines.back() = fitText(f, face, px, last, maxW);
  }
  return lines;
}

std::vector<std::string> wrapEven(Fonts& f, Face face, int px, const std::string& s, int maxW, int maxLines) {
  const std::vector<std::string> plain = wrapText(f, face, px, s, maxW, maxLines);
  if (plain.size() < 2 || wrapText(f, face, px, s, maxW, 0).size() > plain.size()) return plain;
  // The places a line may begin, and what breaking there costs: least where a
  // word begins (after a space or a mark, before a bracket; after
  // kana before a kanji, katakana or Latin).
  auto kana = [](uint32_t cp) { return cp >= 0x3041 && cp <= 0x309F; };
  std::vector<size_t> at{0};
  std::vector<double> cost{0.0};
  uint32_t prev = 0;
  for (size_t i = 0; i < s.size();) {
    size_t j = i;
    const uint32_t cp = nextCodepoint(s, j);
    if (i > 0 && mayBreak(prev, cp)) {
      at.push_back(i);
      cost.push_back(prev == ' ' || noLineStart(prev) || noLineEnd(cp) ? 0.0 : kana(prev) && !kana(cp) ? 40.0 : 500.0);
    }
    prev = cp;
    i = j;
  }
  at.push_back(s.size());
  cost.push_back(0.0);
  const size_t n = at.size();
  auto line = [&](size_t a, size_t b) {
    size_t e = at[b];
    while (e > at[a] && s[e - 1] == ' ') --e;
    return s.substr(at[a], e - at[a]);
  };
  std::vector<std::string> best = plain;
  double bestCost = 1e18;
  for (size_t count = plain.size(); count <= static_cast<size_t>(maxLines); ++count) {
    const double aim = static_cast<double>(f.width(face, px, s)) / static_cast<double>(count);
    std::vector<std::vector<double>> sum(count + 1, std::vector<double>(n, 1e18));
    std::vector<std::vector<size_t>> from(count + 1, std::vector<size_t>(n, 0));
    sum[0][0] = 0.0;
    for (size_t k = 1; k <= count; ++k)
      for (size_t b = 1; b < n; ++b)
        for (size_t a = 0; a < b; ++a) {
          if (sum[k - 1][a] >= 1e18) continue;
          const int w = f.width(face, px, line(a, b));
          if (w > maxW) continue;
          const double c = sum[k - 1][a] + cost[b] + (w - aim) * (w - aim);
          if (c < sum[k][b]) {
            sum[k][b] = c;
            from[k][b] = a;
          }
        }
    const double total = sum[count][n - 1] + 300.0 * static_cast<double>(count);  // a line more only for a better place
    if (total >= bestCost || sum[count][n - 1] >= 1e18) continue;
    bestCost = total;
    best.assign(count, "");
    for (size_t k = count, b = n - 1; k > 0; --k) {
      best[k - 1] = line(from[k][b], b);
      b = from[k][b];
    }
  }
  return best;
}

void drawToast(Canvas& c, Fonts& f, const std::string& text, Color border, const Rect& area, int bottom) {
  const int maxW = area.w - 8;
  const std::vector<std::string> lines = wrapText(f, Face::Text, theme::kBody, text, maxW - 12, 2);
  int w = 0;
  for (const std::string& l : lines) w = std::max(w, f.width(Face::Text, theme::kBody, l));
  w += 12;
  const int h = 4 + 11 * static_cast<int>(lines.size());
  const Rect m{area.x + (area.w - w) / 2, bottom - h, w, h};
  c.fillRound(m, 3, theme::surface2);
  c.strokeRound(m, 3, border);
  for (size_t k = 0; k < lines.size(); ++k)
    f.draw(c, Face::Text, theme::kBody, m.x + 6, m.y + 11 + static_cast<int>(k) * 11, lines[k], theme::text);
}

namespace {

void drawPlayHeader(Canvas& c, Fonts& f, const HeaderStatus& st) {
  // PLAY (UI_SPEC 6.1, v0.93): the patch name (with "*" when edited since it
  // was loaded) across the left; tempo, voices, CPU, battery.
  const int base = 11;
  char buf[32];
  int rx = kScreenW - 3 - 14;
  const Color batCol = st.battery <= 15 ? theme::accent : theme::text2;
  drawBattery(c, rx, 5, st.battery, st.charging, batCol);
  std::snprintf(buf, sizeof buf, "%3d%%", st.battery);
  {
    const int slotW = std::max(f.width(Face::Mono, theme::kTiny, buf), f.width(Face::Mono, theme::kTiny, "100%"));
    rx = rx - 2 - slotW;
    f.draw(c, Face::Mono, theme::kTiny, rx, base, buf, batCol);
  }
  if (st.volume.shown) rx = drawVolume(c, f, rx - 6, base, st.volume);  // v0.98.2
  if (!st.rec.empty()) {  // v0.98.8: a take running, always shown
    rx -= 6 + f.width(Face::MonoBold, theme::kTiny, st.rec);
    f.draw(c, Face::MonoBold, theme::kTiny, rx, base, st.rec, theme::accent);
  }
  if (st.cam > 0) {  // v0.98.10.2: camera running (finder or modulation source)
    rx -= 6 + f.width(Face::MonoBold, theme::kTiny, "CAM");
    f.draw(c, Face::MonoBold, theme::kTiny, rx, base, "CAM", st.cam >= 2 ? theme::chB : theme::text3);
  }
  if (st.mic > 0) {  // v0.99.17: the microphone open (any use: patch, SMP > REC, looper)
    rx -= 6 + f.width(Face::MonoBold, theme::kTiny, "MIC");
    f.draw(c, Face::MonoBold, theme::kTiny, rx, base, "MIC", theme::chB);
  }
  if (!st.notice.empty()) {  // v0.95: the notice takes the rest of the header
    const int room = rx - 8;
    const int px = f.width(Face::Text, theme::kBody, st.notice) <= room ? theme::kBody : theme::kSmall;
    f.draw(c, Face::Text, px, 4, base + 1, fitText(f, Face::Text, px, st.notice, room),
           st.noticeWarn ? theme::arp : theme::accent);
    return;
  }
  if (st.cpuPercent >= 0) {
    std::snprintf(buf, sizeof buf, "CPU %3d%%", st.cpuPercent);
    const int slotW = std::max(f.width(Face::Mono, theme::kTiny, buf), f.width(Face::Mono, theme::kTiny, "CPU 100%"));
    rx = rx - 6 - slotW;
    f.draw(c, Face::Mono, theme::kTiny, rx, base, buf, theme::text3);
  }
  if (st.maxVoices > 0) {
    char vbuf[16];
    std::snprintf(vbuf, sizeof vbuf, "%d/%d", st.voices, st.maxVoices);
    std::snprintf(buf, sizeof buf, "VOICE %5s", vbuf);
    const int slotW = std::max(f.width(Face::Mono, theme::kTiny, buf), f.width(Face::Mono, theme::kTiny, "VOICE 00/00"));
    rx = rx - 6 - slotW;
    f.draw(c, Face::Mono, theme::kTiny, rx, base, buf, theme::text2);
  }
  {
    std::snprintf(buf, sizeof buf, "%5.1f", st.bpm);
    const int slotW = std::max(f.width(Face::Mono, theme::kTiny, buf), f.width(Face::Mono, theme::kTiny, "000.0"));
    rx = rx - 6 - slotW;
    f.draw(c, Face::Mono, theme::kTiny, rx, base, buf, theme::text2);
    rx -= 2 + f.width(Face::Text, theme::kTiny, "♩");
    f.draw(c, Face::Text, theme::kTiny, rx, base, "♩", theme::text2);
  }
  // The name as large as it fits; a long one in the smaller face before it
  // is cut with "…".
  const int nx = 4;
  const int star = st.edited ? f.width(Face::DisplayBold, theme::kBody, "*") + 2 : 0;
  const int room = rx - 6 - nx - star;
  Face face = Face::DisplayBold;
  int px = theme::kBody;
  if (f.width(face, px, st.patchName) > room) {
    face = Face::Display;
    px = theme::kSmall;
  }
  const std::string name = fitText(f, face, px, st.patchName, room);
  const int w = f.draw(c, face, px, nx, base + 1, name, theme::text);
  if (st.edited) f.draw(c, Face::DisplayBold, theme::kBody, nx + w + 2, base + 1, "*", theme::accent);
}

}  // namespace

void drawHeader(Canvas& c, Fonts& f, Tab current, const HeaderStatus& st) {
  c.fillRect({0, 0, kScreenW, kHeaderH}, theme::bg);
  c.hline(0, kScreenW - 1, kHeaderH, theme::line);
  if (current == Tab::Play) {
    drawPlayHeader(c, f, st);
    return;
  }
  const int px = theme::kSmall, base = 11;
  // v0.99.23: when a header notice is active on an edit tab (global Ctrl
  // shortcuts, patch switch, unsaved warning, volume, tilt), temporarily draw
  // it across the tab strip while keeping battery / volume / REC / CAM / MIC.
  if (!st.notice.empty()) {
    char buf[32];
    int rx = kScreenW - 2 - 14;
    const Color batCol = st.battery <= 15 ? theme::accent : theme::text2;
    drawBattery(c, rx, 5, st.battery, st.charging, batCol);
    std::snprintf(buf, sizeof buf, "%3d%%", st.battery);
    {
      const int slotW = std::max(f.width(Face::Mono, theme::kTiny, buf), f.width(Face::Mono, theme::kTiny, "100%"));
      rx = rx - 2 - slotW;
      f.draw(c, Face::Mono, theme::kTiny, rx, base, buf, batCol);
    }
    if (st.volume.shown) rx = drawVolume(c, f, rx - 3, base, st.volume);
    if (!st.rec.empty()) {
      rx -= 4 + f.width(Face::MonoBold, theme::kTiny, st.rec);
      f.draw(c, Face::MonoBold, theme::kTiny, rx, base, st.rec, theme::accent);
    }
    if (st.cam > 0) {
      rx -= 4 + f.width(Face::MonoBold, theme::kTiny, "CAM");
      f.draw(c, Face::MonoBold, theme::kTiny, rx, base, "CAM", st.cam >= 2 ? theme::chB : theme::text3);
    }
    if (st.mic > 0) {
      rx -= 4 + f.width(Face::MonoBold, theme::kTiny, "MIC");
      f.draw(c, Face::MonoBold, theme::kTiny, rx, base, "MIC", theme::chB);
    }
    const int room = rx - 8;
    const int npx = f.width(Face::Text, theme::kBody, st.notice) <= room ? theme::kBody : theme::kSmall;
    f.draw(c, Face::Text, npx, 4, base + 1, fitText(f, Face::Text, npx, st.notice, room),
           st.noticeWarn ? theme::arp : theme::accent);
    return;
  }
  // Tabs first: their width decides what fits on the right.
  int x = 2;
  for (int i = 0; i < kTabCount; ++i) {
    const Tab t = static_cast<Tab>(i);
    const char* label = tabLabel(t);
    const int w = f.width(Face::MonoBold, px, label) + 6;
    const bool cur = t == current;
    const bool ch = t == Tab::A || t == Tab::B || t == Tab::C;
    if (cur) {
      const Rect r{x, 3, w, 11};
      c.glow(r, 3, tabColor(t), 2, 0.30f);
      c.fillRound(r, 3, tabColor(t));
      f.draw(c, Face::MonoBold, px, x + 3, base, label, theme::bg);
    } else {
      f.draw(c, Face::MonoBold, px, x + 3, base, label, ch ? tabColor(t) : theme::text3);
    }
    x += w + 1;
  }
  const int tabsEnd = x - 1;
  // Right side, from the right: battery, the states (they always show), then
  // the tempo and the CPU while they fit (UI_SPEC 3.1: the CPU may go).
  // Numeric fields use fixed-width monospace slots so digit changes never push
  // items to their left.
  int rx = kScreenW - 2 - 14;
  char buf[32];
  const Color batCol = st.battery <= 15 ? theme::accent : theme::text2;
  drawBattery(c, rx, 5, st.battery, st.charging, batCol);
  std::snprintf(buf, sizeof buf, "%3d%%", st.battery);
  {
    const int slotW = std::max(f.width(Face::Mono, theme::kTiny, buf), f.width(Face::Mono, theme::kTiny, "100%"));
    rx = rx - 2 - slotW;
    f.draw(c, Face::Mono, theme::kTiny, rx, base, buf, batCol);
  }
  if (st.volume.shown) rx = drawVolume(c, f, rx - 3, base, st.volume);  // v0.98.2: always shown
  auto itemFixed = [&](Face face, const std::string& t, int minSlotW, Color col, bool must) {
    const int w = f.width(face, theme::kTiny, t);
    const int slotW = std::max(w, minSlotW);
    if (!must && rx - 3 - slotW < tabsEnd) return;
    rx = rx - 3 - slotW;
    f.draw(c, face, theme::kTiny, rx, base, t, col);
  };
  auto item = [&](Face face, const std::string& t, Color col, bool must) { itemFixed(face, t, 0, col, must); };
  if (!st.rec.empty()) {  // v0.98.8: "● 4.1s": the dot always, the time while it fits
    const size_t sp = st.rec.find(' ');
    const bool crowded = st.audition || st.loading || st.keysMode || st.textEntry || st.tape;  // they always show
    if (sp != std::string::npos && !crowded) {
      const int keep = rx;
      item(Face::MonoBold, st.rec.substr(sp + 1), theme::accent, false);
      if (rx != keep) rx += 3;  // the time close to the dot
    }
    item(Face::MonoBold, st.rec.substr(0, sp), theme::accent, true);
  }
  if (st.loopState != 0) {  // v0.98.9 .. v0.98.9.2: the looper on the edit tabs ("▶ 2/4", "● CNT 3", "■")
    const Color lcol = st.loopMuted       ? theme::text3
                       : st.loopState == 2 ? theme::accent
                       : st.loopState == 3 ? theme::chB
                       : st.loopState == 1 || st.loopState == 4 || st.loopState == 6 ? theme::arp
                                                                                     : theme::text3;
    const char* mark = st.loopState == 1 || st.loopState == 2 || st.loopState == 6 ? "●"
                       : st.loopState == 3                                         ? "▶"
                       : st.loopState == 4                                         ? "●+"
                                                                                   : "■";
    const bool crowded = st.audition || st.loading || st.keysMode || st.textEntry || st.tape || !st.rec.empty();
    if (!st.loopBar.empty() && !crowded) {
      const int keep = rx;
      item(Face::MonoBold, st.loopBar, lcol, false);
      if (rx != keep) rx += 3;
    }
    item(Face::MonoBold, mark, lcol, true);
  }
  if (st.loading) item(Face::MonoBold, "… LOAD", theme::arp, true);
  if (st.audition) item(Face::MonoBold, "▶ AUDITION", theme::accent, true);
  if (st.keysMode && st.transpose != 0) {  // v0.96: left of KEYS, while it fits
    std::snprintf(buf, sizeof buf, "TRN %+d", st.transpose);
    const std::string trn = buf;
    item(Face::MonoBold, "KEYS", theme::arp, true);
    item(Face::Mono, trn, theme::arp, false);
  } else if (st.keysMode) {
    item(Face::MonoBold, "KEYS", theme::arp, true);
  }
  if (st.textEntry) item(Face::Text, tr("header.typing"), theme::accent, true);
  if (st.tape) {  // v0.98.5
    std::snprintf(buf, sizeof buf, "TAPE %.2f×", st.tapeSpeed);
    item(Face::MonoBold, buf, theme::arp, true);
  }
  if (st.cam > 0) item(Face::MonoBold, "CAM", st.cam >= 2 ? theme::chB : theme::text3, false);  // v0.98.10.2: after LOOP, before MIDI/BPM
  if (st.mic > 0) item(Face::MonoBold, "MIC", theme::chB, false);  // v0.99.17: after CAM
  if (st.midi > 0) item(Face::Mono, "MIDI", st.midi > 1 ? theme::accent : theme::text3, false);  // v0.98.6
  std::snprintf(buf, sizeof buf, "%3.0f", st.bpm);
  itemFixed(Face::Mono, buf, f.width(Face::Mono, theme::kTiny, "000"), theme::text2, false);
  if (st.cpuPercent >= 0) {
    std::snprintf(buf, sizeof buf, "%3d%%", st.cpuPercent);
    itemFixed(Face::Mono, buf, f.width(Face::Mono, theme::kTiny, "100%"), theme::text3, false);
  }
}

void drawIcon(Canvas& c, Icon icon, int cx, int cy, Color col) {
  const float x = static_cast<float>(cx), y = static_cast<float>(cy);
  switch (icon) {
    case Icon::None: break;
    case Icon::View: {  // one sine period
      float px = x - 5.0f, py = y;
      for (int i = 1; i <= 20; ++i) {
        const float t = static_cast<float>(i) / 20.0f;
        const float nx = x - 5.0f + 10.0f * t, ny = y - 3.5f * std::sin(t * 6.2831853f);
        c.line(px, py, nx, ny, col);
        px = nx;
        py = ny;
      }
      break;
    }
    case Icon::Arp:  // rising steps
      c.line(x - 5, y + 4, x - 2, y + 4, col);
      c.line(x - 2, y + 4, x - 2, y + 1, col);
      c.line(x - 2, y + 1, x + 1, y + 1, col);
      c.line(x + 1, y + 1, x + 1, y - 2, col);
      c.line(x + 1, y - 2, x + 4, y - 2, col);
      c.line(x + 4, y - 2, x + 4, y - 5, col);
      break;
    case Icon::Latch:  // padlock
      c.strokeRound({cx - 4, cy - 1, 9, 6}, 1, col);
      c.line(x - 2, y - 1, x - 2, y - 3, col);
      c.line(x + 2, y - 1, x + 2, y - 3, col);
      c.line(x - 2, y - 3, x - 1, y - 5, col);
      c.line(x + 2, y - 3, x + 1, y - 5, col);
      c.line(x - 1, y - 5, x + 1, y - 5, col);
      break;
    case Icon::Hold:  // two bars
      c.fillRect({cx - 3, cy - 4, 2, 9}, col);
      c.fillRect({cx + 2, cy - 4, 2, 9}, col);
      break;
    case Icon::Glitch:  // zig-zag
      c.line(x - 5, y + 1, x - 3, y - 3, col);
      c.line(x - 3, y - 3, x - 1, y + 3, col);
      c.line(x - 1, y + 3, x + 1, y - 4, col);
      c.line(x + 1, y - 4, x + 3, y + 2, col);
      c.line(x + 3, y + 2, x + 5, y - 1, col);
      break;
    case Icon::Back:
      c.line(x + 4, y, x - 4, y, col);
      c.line(x - 4, y, x - 1, y - 3, col);
      c.line(x - 4, y, x - 1, y + 3, col);
      break;
    case Icon::Enter:
      c.line(x + 4, y - 4, x + 4, y + 1, col);
      c.line(x + 4, y + 1, x - 4, y + 1, col);
      c.line(x - 4, y + 1, x - 1, y - 2, col);
      c.line(x - 4, y + 1, x - 1, y + 4, col);
      break;
    case Icon::Up:
      c.line(x, y - 4, x - 4, y + 2, col);
      c.line(x, y - 4, x + 4, y + 2, col);
      break;
    case Icon::Down:
      c.line(x, y + 4, x - 4, y - 2, col);
      c.line(x, y + 4, x + 4, y - 2, col);
      break;
  }
}

void drawSoftKeys(Canvas& c, Fonts& f, const SoftKeys& keys, int flash) {
  c.fillRect({0, kSoftTop + 1, kScreenW, kScreenH - kSoftTop - 1}, theme::bg);
  c.hline(0, kScreenW - 1, kSoftTop, theme::line);
  // Frame 50 x 24 with the icon on top and the label under it (UI_SPEC 3.2:
  // a 22 x 22 icon centred on y = 153 plus a label does not fit above the
  // markers at y = 162 at 1x; see CHANGELOG v0.87).
  constexpr int kW = 50, kH = 24, kTop = 137;
  for (int i = 0; i < 5; ++i) {
    const SoftKey& k = keys[static_cast<size_t>(i)];
    if (k.label.empty()) continue;
    const int cx = kSoftX[static_cast<size_t>(i)];
    const Rect r{cx - kW / 2, kTop, kW, kH};
    const bool flashing = flash == i;
    if (k.on) {
      c.glow(r, 4, k.color, 2, 0.35f);
      c.fillRound(r, 4, theme::surface2);
      c.strokeRound(r, 4, flashing ? mix(k.color, theme::highlight, 0.5f) : k.color);
    } else {
      c.fillRound(r, 4, theme::surface);
      c.strokeRound(r, 4, flashing ? theme::text : theme::line2);
    }
    const Color ink = k.disabled ? theme::text3 : k.on ? k.color : theme::text2;
    // v0.93: the mockups' icons by label (icons.h), else the built-in ones.
    const char* path = k.path ? k.path : iconPathFor(k.label);
    if (path)
      drawPathIcon(c, path, cx, kTop + 7, 11, ink);
    else
      drawIcon(c, k.icon, cx, kTop + 7, ink);
    const bool hasIcon = path || k.icon != Icon::None;
    const int w = f.width(Face::MonoBold, theme::kTiny, k.label);
    // Without an icon the label sits in the middle of the frame.
    f.draw(c, Face::MonoBold, theme::kTiny, cx - w / 2, hasIcon ? kTop + 20 : kTop + 15, k.label,
           k.disabled ? theme::text3 : k.on ? theme::text : theme::text2);
    // Marker towards the key below.
    c.vline(cx, kTop + kH + 1, kScreenH - 1, k.on ? k.color : theme::line2);
  }
}

}  // namespace og::ui
