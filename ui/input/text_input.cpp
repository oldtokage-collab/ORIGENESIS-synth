#include "input/text_input.h"

namespace og::ui {

namespace {
// Start of the UTF-8 character before byte offset `i`.
size_t prevBoundary(const std::string& s, size_t i) {
  if (i == 0) return 0;
  --i;
  while (i > 0 && (static_cast<uint8_t>(s[i]) & 0xC0) == 0x80) --i;
  return i;
}
size_t nextBoundary(const std::string& s, size_t i) {
  if (i >= s.size()) return s.size();
  ++i;
  while (i < s.size() && (static_cast<uint8_t>(s[i]) & 0xC0) == 0x80) ++i;
  return i;
}
}  // namespace

char TextInput::charFor(Key k, uint8_t mods) {
  const bool shift = (mods & ModShift) != 0, sym = (mods & ModSym) != 0;
  if (k == Key::Space) return ' ';
  const int d = digitOf(k);
  if (d >= 0) {
    static const char kShifted[] = ")!@#$%^&*(";  // 0, 1 .. 9
    return shift ? kShifted[d] : static_cast<char>('0' + d);
  }
  if (k >= Key::Q && k <= Key::P) {
    static const char kRow[] = "qwertyuiop";
    static const char kSym[] = "~`_-+=[]{}";  // sticker: Q~ W` E_ R- T+ Y= U[ I] (O, P: braces, assumed)
    const int i = static_cast<int>(k) - static_cast<int>(Key::Q);
    if (sym) return kSym[i];
    return shift ? static_cast<char>(kRow[i] - 'a' + 'A') : kRow[i];
  }
  if (k >= Key::A && k <= Key::L) {
    static const char kRow[] = "asdfghjkl";
    static const char kSym[] = ";:'\0\"<>\\|";  // sticker: A; S: D' (F: none) G" H< J> K\ L|
    const int i = static_cast<int>(k) - static_cast<int>(Key::A);
    if (sym) return kSym[i];
    return shift ? static_cast<char>(kRow[i] - 'a' + 'A') : kRow[i];
  }
  if (k >= Key::Z && k <= Key::M) {
    static const char kRow[] = "zxcvbnm";
    static const char kSym[] = "\0\0\0,./?";  // sticker: V, B. N/ M?
    const int i = static_cast<int>(k) - static_cast<int>(Key::Z);
    if (sym) return kSym[i];
    return shift ? static_cast<char>(kRow[i] - 'a' + 'A') : kRow[i];
  }
  return 0;
}

void TextInput::begin(const std::string& text, size_t maxBytes) {
  text_ = original_ = text;
  cursor_ = text_.size();
  max_ = maxBytes;
  active_ = true;
}

TextInput::State TextInput::handle(const KeyAction& a) {
  if (!active_ || a.type == KeyAction::Release) return State::Editing;
  if (a.key == Key::Enter) {
    if (a.type == KeyAction::Repeat) return State::Editing;
    active_ = false;
    return State::Done;
  }
  if (a.key == Key::Esc) {
    if (a.type == KeyAction::Repeat) return State::Editing;
    text_ = original_;
    active_ = false;
    return State::Cancelled;
  }
  if (a.key == Key::Del) {
    if (cursor_ > 0) {
      const size_t p = prevBoundary(text_, cursor_);
      text_.erase(p, cursor_ - p);
      cursor_ = p;
    }
    return State::Editing;
  }
  if (a.fn()) {  // arrows
    const Arrow ar = arrowOf(a.key);
    if (ar == Arrow::Left) cursor_ = prevBoundary(text_, cursor_);
    if (ar == Arrow::Right) cursor_ = nextBoundary(text_, cursor_);
    return State::Editing;
  }
  const char ch = charFor(a.key, a.mods);
  if (ch != 0 && text_.size() < max_) {
    text_.insert(text_.begin() + static_cast<std::ptrdiff_t>(cursor_), ch);
    ++cursor_;
  }
  return State::Editing;
}

}  // namespace og::ui
