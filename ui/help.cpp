// The help screen's pictures (v0.99.34, UI_SPEC 15): see help.h.
#include "help.h"

#include <algorithm>

#include "gfx/theme.h"
#include "help_table.h"
#include "i18n.h"
#include "widgets.h"

namespace og::ui {

namespace {

constexpr int kBarH = 13;         // the title bar, y 17 .. 30
constexpr int kColW = 154;        // two columns of keys
constexpr int kLead = 12;
constexpr int kKeyRows = 5;       // a column of page 1 (the soft keys' boxes are below)
constexpr int kFullRows = 8;      // ... of the pages without them
constexpr int kNotePx = 9, kNoteLines = 8;

struct Pen {
  Canvas& c;
  Fonts& f;
  const HelpState& s;
  std::vector<std::string>* bad;

  std::string text(const std::string& id) const {
    const std::string key = "help." + id;
    const std::string& t = tr(key.c_str());
    if (bad && (t.empty() || t == key)) bad->push_back("no text: " + key);
    return t;
  }
  // At most `lines` lines from baseline `y`; `centre`: in the middle of `w`.
  void block(int px, int x, int y, int w, int lines, int lead, const std::string& id, Color col, bool centre) const {
    const std::string t = text(id);
    const std::vector<std::string> l = centre ? wrapEven(f, Face::Text, px, t, w, lines) : wrapText(f, Face::Text, px, t, w, lines);
    if (bad) {
      const size_t need = wrapText(f, Face::Text, px, t, w, 99).size();
      bool wide = false;
      for (const std::string& one : l) wide = wide || f.width(Face::Text, px, one) > w;
      if (need > static_cast<size_t>(lines) || wide)
        bad->push_back("does not fit (" + std::to_string(w) + " px, " + std::to_string(lines) + " lines): " + id + ": " + t);
    }
    int n = 0;
    for (const std::string& one : l) {
      f.draw(c, Face::Text, px, centre ? x + (w - f.width(Face::Text, px, one)) / 2 : x, y + n * lead, one, col);
      ++n;
    }
  }
  int capWidth(const std::string& k) const { return std::max(11, f.width(Face::MonoBold, theme::kTiny, k) + 6); }
  int cap(int x, int y, const std::string& k, Color edge) const {
    const int w = capWidth(k);
    c.fillRound({x, y, w, 11}, 2, theme::surface2);
    c.strokeRound({x, y, w, 11}, 2, edge);
    f.draw(c, Face::MonoBold, theme::kTiny, x + (w - f.width(Face::MonoBold, theme::kTiny, k)) / 2, y + 8, k, theme::text);
    return w;
  }
};

std::vector<std::string> split(const std::string& s, char at) {
  std::vector<std::string> out;
  size_t p = 0;
  while (p <= s.size()) {
    const size_t e = std::min(s.find(at, p), s.size());
    out.push_back(s.substr(p, e - p));
    p = e + 1;
  }
  return out;
}

// The keys in two columns of `rows`: the caps, then what they do.
void drawKeys(const Pen& p, const HelpList& list, int y0, int rows) {
  std::vector<const HelpKey*> keys;
  for (int i = 0; i < list.count; ++i)
    if (helpHolds(list.keys[i].when, p.s.glitchToggle, p.s.tapeToggle)) keys.push_back(&list.keys[i]);
  if (p.bad && static_cast<int>(keys.size()) > rows * 2) p.bad->push_back(std::string("too many keys: ") + list.id);
  auto capsWidth = [&](const HelpKey& k) {
    int w = 0;
    for (const std::string& s : split(k.keys, '|')) w += p.capWidth(s) + 2;
    return w;
  };
  for (int side = 0; side < 2; ++side) {
    const int first = side * rows, last = std::min(first + rows, static_cast<int>(keys.size()));
    int common = 0;  // the texts of a column begin together, unless its caps are wide
    for (int i = first; i < last; ++i) common = std::max(common, capsWidth(*keys[static_cast<size_t>(i)]));
    common = std::min(common, 40);
    for (int i = first; i < last; ++i) {
      const HelpKey& k = *keys[static_cast<size_t>(i)];
      const int x0 = 6 + side * (kColW + 2), y = y0 + (i - first) * kLead;
      int x = x0;
      for (const std::string& s : split(k.keys, '|')) x += p.cap(x, y, s, p.s.color) + 2;
      const int tx = std::max(x, x0 + common) + 2;
      p.block(theme::kSmall, tx, y + 8, x0 + kColW - tx, 1, kLead, k.text, theme::text, false);
    }
  }
}

void drawBar(const Pen& p, std::string title, const char* sub, int page, int pages) {
  Canvas& c = p.c;
  Fonts& f = p.f;
  c.fillRect({0, kBody.y, kScreenW, kBarH}, theme::surface2, 0.96f);
  c.hline(0, kScreenW, kBody.y + kBarH, p.s.color);
  const int base = kBody.y + 9;
  int x = 6;
  x += f.draw(c, Face::Text, theme::kSmall, x, base, p.text("ui.title"), p.s.color) + 5;
  if (!title.empty()) x += f.draw(c, Face::MonoBold, theme::kSmall, x, base, title, theme::text) + 6;
  // From the right: ESC close, TAB next, the page.
  int rx = kScreenW - 5;
  auto word = [&](const char* id) {
    const std::string t = p.text(id);
    rx -= f.width(Face::Text, theme::kSmall, t);
    f.draw(c, Face::Text, theme::kSmall, rx, base, t, theme::text2);
    rx -= 2;
  };
  auto key = [&](const char* k) {
    rx -= p.capWidth(k);
    p.cap(rx, kBody.y + 1, k, theme::line2);
    rx -= 6;
  };
  word("ui.close");
  key("ESC");
  word("ui.next");
  key("TAB");
  const std::string n = std::to_string(page + 1) + "/" + std::to_string(pages);
  rx -= f.width(Face::Mono, theme::kTiny, n);
  f.draw(c, Face::Mono, theme::kTiny, rx, base, n, theme::text3);
  rx -= 5;
  p.block(theme::kSmall, x, base, rx - x, 1, kLead, sub, theme::text2, false);
}

}  // namespace

int helpPages(const HelpState& s) {
  int n = 0;
  const HelpScene* all = helpScenes(&n);
  return s.scene >= 0 && s.scene < n && all[s.scene].note[0] != '\0' ? 4 : 3;
}

void drawHelp(Canvas& c, Fonts& f, const HelpState& s, int page, std::vector<std::string>* misfits) {
  int n = 0;
  const HelpScene* all = helpScenes(&n);
  if (s.scene < 0 || s.scene >= n) return;
  const HelpScene& sc = all[s.scene];
  const Pen p{c, f, s, misfits};
  const int pages = helpPages(s);
  std::string title = sc.title;
  for (size_t at; (at = title.find("{0}")) != std::string::npos;) title.replace(at, 3, 1, s.channel);
  for (size_t at; (at = title.find("{1}")) != std::string::npos;) title.replace(at, 3, std::to_string(s.slot));
  c.fillRect(kBody, theme::bg, 0.92f);
  if (page == 0) {
    drawBar(p, title, "ui.this", page, pages);
    const HelpList* l = helpList(s.keys ? "keys" : s.pages ? sc.pagesKeys : sc.keys);
    if (l) drawKeys(p, *l, 33, kKeyRows);
    else if (misfits) misfits->push_back(std::string("no key list: ") + sc.id);
    if (sc.softs[0] == '\0') return;  // the soft keys do nothing now
    for (size_t i = 0; i < 5; ++i) {
      if (s.softs[i].empty()) continue;
      const char* id = helpSoftText(sc, s.softs[i], s.glitchToggle, s.tapeToggle);
      if (!id) {
        if (misfits) misfits->push_back(std::string("no text for the soft key ") + s.softs[i] + " of " + sc.id);
        continue;
      }
      const Rect r{kSoftX[i] - 27, 95, 54, 36};
      c.fillRound(r, 3, theme::surface2, 0.96f);
      c.strokeRound(r, 3, s.color, 0.8f);
      c.vline(kSoftX[i], r.bottom(), kSoftTop + 2, s.color);  // down to its key
      p.block(theme::kSmall, r.x + 2, r.y + 10, r.w - 4, 3, 10, id, theme::text, true);
    }
  } else if (page < pages - 2) {
    drawBar(p, title, std::string(sc.note) == "step" ? "ui.read" : "ui.more", page, pages);
    p.block(kNotePx, 8, 43, kScreenW - 16, kNoteLines, kLead, sc.note, theme::text, false);
  } else if (page == pages - 2) {
    drawBar(p, "", "ui.any", page, pages);
    drawKeys(p, helpAny(), 34, kFullRows);
  } else {
    drawBar(p, "", "ui.fn", page, pages);
    drawKeys(p, helpFn(), 34, kFullRows);
  }
}

}  // namespace og::ui
