#include "lyrics_entry.h"

#include <algorithm>
#include <cstdio>

#include "core/lyrics.h"
#include "i18n.h"
#include "widgets.h"

namespace og::ui {

namespace {

constexpr Rect kPanel{68, 21, 246, 111};  // over the lyrics band, the graphs and the table
constexpr int kKeysTop = 143, kKeysH = 20;
constexpr int kChipH = 12, kChipStep = 14, kChipRows = 4;

struct Chip {
  std::string text;
  bool wordEnd = false;  // a wider gap after it (ENGLISH)
  bool out = false;      // does not fit
};

std::vector<std::string> splitSpaces(const std::string& s) {
  std::vector<std::string> out;
  size_t p = 0;
  while (p < s.size()) {
    const size_t e = std::min(s.find(' ', p), s.size());
    if (e > p) out.push_back(s.substr(p, e - p));
    p = e + 1;
  }
  return out;
}

// Struck through words are cut out of the English text by its words.
int firstOut(const EnglishLyrics& r) {
  return r.overSyllables || r.overBytes ? r.fittingWords : static_cast<int>(r.words.size());
}

}  // namespace

void LyricsEntry::begin(const std::string& current) {
  current_ = current;
  romaji_.begin(current, kLyricsTextMax - 1);
  // The English these lyrics came from, if it is still them; else empty.
  en_.begin(!enConfirmed_.empty() && current == enConfirmedRomaji_ ? enConfirmed_ : std::string(), kLyricsTextMax - 1);
  reading_ = englishToRomaji(en_.text());
  romajiBefore_.clear();
  active_ = true;
  english_ = fromEnglish_ = overAsk_ = false;
  told_ = Told::Nothing;
}

bool LyricsEntry::canUndo() const {
  return undoValid_ && !fromEnglish_ && (current_ == undoAfter_ || current_ == undoBefore_);
}

void LyricsEntry::undo() {
  if (!canUndo()) {
    told_ = Told::NoUndo;
    return;
  }
  const bool back = romaji_.text() != undoBefore_;
  romaji_.begin(back ? undoBefore_ : undoAfter_, kLyricsTextMax - 1);
  told_ = back ? Told::Undone : Told::Redone;
}

void LyricsEntry::convert() {
  if (reading_.syllables == 0) {
    told_ = Told::NoWords;
    return;
  }
  if ((reading_.overSyllables || reading_.overBytes) && (!overAsk_ || reading_.fitting.empty())) {
    overAsk_ = !reading_.fitting.empty();
    return;
  }
  overAsk_ = false;
  romajiBefore_ = romaji_.text();
  romaji_.begin(reading_.fitting, kLyricsTextMax - 1);
  fromEnglish_ = true;
  english_ = false;
}

void LyricsEntry::backToEnglish() {
  romaji_.begin(romajiBefore_, kLyricsTextMax - 1);
  fromEnglish_ = false;
  english_ = true;
}

LyricsEntry::Result LyricsEntry::handle(const KeyAction& a) {
  if (!active_ || a.type == KeyAction::Release) return Result::Editing;
  const bool press = a.type == KeyAction::Press;
  if (a.key == Key::Tab || a.key == Key::Enter || a.key == Key::Esc) {
    if (!press) return Result::Editing;
    told_ = Told::Nothing;
  }
  if (a.key == Key::Tab) {
    overAsk_ = false;
    if (fromEnglish_)
      backToEnglish();
    else
      english_ = !english_;
    return Result::Editing;
  }
  if (a.key == Key::Enter) {
    if (english_) {
      convert();
      return Result::Editing;
    }
    if (romaji_.text() != current_) {
      undoBefore_ = current_;
      undoAfter_ = romaji_.text();
      undoValid_ = true;
    }
    if (fromEnglish_) {
      enConfirmed_ = en_.text();
      enConfirmedRomaji_ = romaji_.text();
    }
    active_ = false;
    return Result::Done;
  }
  if (a.key == Key::Esc) {
    if (overAsk_) {
      overAsk_ = false;
      return Result::Editing;
    }
    if (fromEnglish_) {
      backToEnglish();
      return Result::Editing;
    }
    active_ = false;
    return Result::Cancelled;
  }
  if (a.key == Key::Del && a.fn() && !english_) {
    if (press) undo();
    return Result::Editing;
  }
  TextInput& in = english_ ? en_ : romaji_;
  const std::string before = in.text();
  in.handle(a);
  if (in.text() != before) {
    told_ = Told::Nothing;
    overAsk_ = false;
    if (english_) reading_ = englishToRomaji(en_.text());
  }
  return Result::Editing;
}

std::vector<LyricsEntry::KeyHint> LyricsEntry::hints() const {
  if (overAsk_) return {{"ENTER", tr("ch.lyrics_key_fit")}, {"ESC", tr("ch.lyrics_key_edit")}};
  if (fromEnglish_) return {{"ENTER", tr("ch.lyrics_key_ok")}, {"ESC", tr("ch.lyrics_key_english")}};
  std::vector<KeyHint> k{{"TAB", tr("ch.lyrics_key_switch")}};
  if (english_) {
    k.push_back({"ENTER", tr("ch.lyrics_key_romaji")});
  } else {
    if (canUndo()) k.push_back({"fn+DEL", tr("ch.lyrics_key_undo")});
    k.push_back({"ENTER", tr("ch.lyrics_key_ok")});
  }
  k.push_back({"ESC", tr("ch.lyrics_key_cancel")});
  return k;
}

std::string LyricsEntry::note(bool* warn) const {
  bool dummy = false;
  bool& w = warn ? *warn : dummy;
  w = false;
  if (english_) {
    const int out = firstOut(reading_);
    if (out < static_cast<int>(reading_.words.size())) {
      w = true;
      const EnglishWord& e = reading_.words[static_cast<size_t>(out)];
      std::string word = en_.text().substr(static_cast<size_t>(e.start), static_cast<size_t>(e.len));
      if (word.size() > 14) word = word.substr(0, 13) + "…";
      return trf(reading_.overSyllables ? "ch.lyrics_over" : "ch.lyrics_over_bytes", {word});
    }
    if (told_ == Told::NoWords) {
      w = true;
      return tr("ch.lyrics_no_words");
    }
    for (const EnglishWord& e : reading_.words)
      if (e.source == EnglishSource::Unreadable) {
        w = true;
        return tr("ch.lyrics_unread");
      }
    return tr(reading_.words.empty() ? "ch.lyrics_hint_en" : "ch.lyrics_reading");
  }
  switch (told_) {
    case Told::Undone: return tr("ch.lyrics_undone");
    case Told::Redone: return tr("ch.lyrics_redone");
    case Told::NoUndo: return tr("ch.lyrics_no_undo");
    default: break;
  }
  const LyricsPreview p = parseLyricsDetailed(romaji_.text().c_str());
  if (!p.skipped.empty() || p.truncated) {
    w = true;
    return tr(p.truncated ? "ch.lyrics_max" : "ch.lyrics_unread");
  }
  return tr(fromEnglish_ ? "ch.lyrics_fix" : "ch.lyrics_hint");
}

void LyricsEntry::draw(Canvas& c, Fonts& f, const theme::Accent& ac) const {
  const Color warnInk = theme::arp;  // the amber of the warnings
  c.fillRound(kPanel, 4, ac.bg2);
  c.strokeRound(kPanel, 4, ac.main);

  // ROMAJI | ENGLISH.
  const char* const names[2] = {"ROMAJI", "ENGLISH"};
  int x = kPanel.x + 6;
  for (int i = 0; i < 2; ++i) {
    const bool on = (i == 1) == english_;
    const int w = f.width(Face::MonoBold, theme::kTiny, names[i]) + 9;
    const Rect r{x, kPanel.y + 5, w, 10};
    if (on) c.fillRound(r, 2, ac.main);
    else c.strokeRound(r, 2, ac.line);
    f.draw(c, Face::MonoBold, theme::kTiny, r.x + 5, r.y + 8, names[i], on ? theme::bg : theme::text3);
    x += w + 3;
  }

  // The chips, and the one at the cursor.
  std::vector<Chip> chips;
  const TextInput& in = english_ ? en_ : romaji_;
  const int outWord = firstOut(reading_);
  int focus = -1, count = 0;
  bool over = false;
  std::vector<LyricsErrorSpan> skipped;
  if (english_) {
    for (int i = 0; i < static_cast<int>(reading_.words.size()); ++i) {
      const EnglishWord& e = reading_.words[static_cast<size_t>(i)];
      for (const std::string& s : splitSpaces(e.romaji)) chips.push_back({s, false, i >= outWord});
      if (!chips.empty()) chips.back().wordEnd = true;
      if (static_cast<size_t>(e.start) <= in.cursor()) focus = static_cast<int>(chips.size()) - 1;
    }
    count = reading_.syllables;
    over = reading_.overSyllables || reading_.overBytes;
  } else {
    // v0.95 (SPEC 19 #81): kana in Japanese, romaji in the other languages.
    const LyricsPreview p = parseLyricsDetailed(in.text().c_str());
    for (int i = 0; i < p.count; ++i) {
      const Syllable& s = p.syllables[static_cast<size_t>(i)];
      chips.push_back({japanese() ? syllableKana(s) : syllableRomaji(s)});
    }
    focus = parseLyricsDetailed(in.text().substr(0, in.cursor()).c_str()).count - 1;
    count = p.count;
    over = p.truncated;
    skipped = p.skipped;
  }
  char buf[24];
  std::snprintf(buf, sizeof buf, "%d%s / %d", count, over && !english_ ? "+" : "", kMaxSyllables);
  f.draw(c, Face::Mono, theme::kTiny, kPanel.right() - 6 - f.width(Face::Mono, theme::kTiny, buf), kPanel.y + 13, buf,
         over ? warnInk : theme::text3);

  // The text, scrolled so the cursor shows.
  const Rect tr0{kPanel.x + 6, kPanel.y + 18, kPanel.w - 12, 14};
  const int base = tr0.y + 10;
  auto widthTo = [&](size_t n) { return f.width(Face::Mono, theme::kBody, in.text().substr(0, n)); };
  const int full = widthTo(in.text().size()), cur = widthTo(in.cursor());
  int scroll = 0;
  if (full > tr0.w - 2) scroll = std::clamp(cur - tr0.w * 3 / 4, 0, full - tr0.w + 2);
  c.setClip(tr0);
  f.draw(c, Face::Mono, theme::kBody, tr0.x - scroll, base, in.text(), theme::text);
  auto mark = [&](int start, int len, bool strike) {
    const int a = tr0.x - scroll + widthTo(static_cast<size_t>(start));
    const int b = tr0.x - scroll + widthTo(static_cast<size_t>(start + len));
    if (strike) {
      c.fillRect({a, tr0.y, b - a, tr0.h}, ac.bg2);
      f.draw(c, Face::Mono, theme::kBody, a, base, in.text().substr(static_cast<size_t>(start), static_cast<size_t>(len)), theme::text3);
      c.hline(a, b - 1, base - 3, theme::text3);
    } else {
      c.hline(a, b - 1, base + 2, theme::accent);
    }
  };
  if (english_) {
    for (int i = 0; i < static_cast<int>(reading_.words.size()); ++i) {
      const EnglishWord& e = reading_.words[static_cast<size_t>(i)];
      if (i >= outWord) mark(e.start, e.len, true);
      else if (e.source == EnglishSource::Unreadable) mark(e.start, e.len, false);
    }
  } else {
    for (const LyricsErrorSpan& e : skipped) mark(static_cast<int>(e.start), static_cast<int>(e.len), false);
  }
  c.vline(tr0.x - scroll + cur, base - 9, base + 2, ac.main);
  c.setClip(kBody);

  // The chips in rows, scrolled to the one at the cursor.
  std::vector<Rect> pos;
  int cx = 0, row = 0;
  for (const Chip& k : chips) {
    const int w = f.width(Face::Text, theme::kBody, k.text) + 6;
    if (cx > 0 && cx + w > tr0.w - 6) {  // 6: the marks of more rows
      cx = 0;
      ++row;
    }
    pos.push_back({cx, row, w, kChipH});
    cx += w + (k.wordEnd ? 5 : 2);
  }
  const int rows = chips.empty() ? 0 : row + 1;
  const int focusRow = focus >= 0 && focus < static_cast<int>(pos.size()) ? pos[static_cast<size_t>(focus)].y : 0;
  const int top = std::clamp(focusRow - kChipRows + 1, 0, std::max(0, rows - kChipRows));
  for (size_t i = 0; i < chips.size(); ++i) {
    const int y = pos[i].y - top;
    if (y < 0 || y >= kChipRows) continue;
    const Rect k{tr0.x + pos[i].x, kPanel.y + 36 + y * kChipStep, pos[i].w, kChipH};
    const Color ink = chips[i].out ? theme::text3 : theme::text;
    c.strokeRound(k, 2, chips[i].out ? theme::line2 : ac.line);
    f.draw(c, Face::Text, theme::kBody, k.x + 3, k.y + 9, chips[i].text, ink);
    if (chips[i].out) c.hline(k.x + 2, k.right() - 3, k.y + 6, theme::text3);
  }
  // More rows above / below.
  if (top > 0) f.draw(c, Face::Mono, theme::kTiny, kPanel.right() - 7, kPanel.y + 44, "▲", theme::text3);
  if (top + kChipRows < rows) f.draw(c, Face::Mono, theme::kTiny, kPanel.right() - 7, kPanel.y + 36 + (kChipRows - 1) * kChipStep + 9, "▼", theme::text3);

  bool warn = false;
  const std::string n = note(&warn);
  f.draw(c, Face::Text, theme::kSmall, tr0.x, kPanel.bottom() - 7, fitText(f, Face::Text, theme::kSmall, n, tr0.w),
         warn ? warnInk : theme::text3);
}

void LyricsEntry::drawKeys(Canvas& c, Fonts& f) const {
  // In the place of the soft keys: digits type here, so their labels go.
  c.fillRect({0, kSoftTop + 1, kScreenW, kScreenH - kSoftTop - 1}, theme::bg);
  c.hline(0, kScreenW - 1, kSoftTop, theme::line);
  const std::vector<KeyHint> k = hints();
  const int n = static_cast<int>(k.size()), gap = 5, total = kScreenW - 14;
  // Widths by the labels, the rest shared out.
  std::vector<int> w;
  int used = gap * (n - 1);
  for (const KeyHint& h : k) {
    w.push_back(f.width(Face::MonoBold, theme::kTiny, h.key) + 4 + f.width(Face::Text, theme::kSmall, h.what) + 8);
    used += w.back();
  }
  const int extra = std::max(0, total - used) / std::max(1, n);
  int x = 7;
  for (int i = 0; i < n; ++i) {
    const KeyHint& h = k[static_cast<size_t>(i)];
    const Rect r{x, kKeysTop, w[static_cast<size_t>(i)] + extra, kKeysH};
    c.fillRound(r, 3, theme::surface);
    c.strokeRound(r, 3, theme::line2);
    int tx = r.x + (extra + 8) / 2;
    tx += f.draw(c, Face::MonoBold, theme::kTiny, tx, r.y + 13, h.key, theme::text3) + 4;
    f.draw(c, Face::Text, theme::kSmall, tx, r.y + 13, h.what, theme::text);
    x = r.right() + gap;
  }
}

}  // namespace og::ui
