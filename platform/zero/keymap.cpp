#include "keymap.h"

namespace og::zero {

using ui::Key;

namespace {

constexpr int kRows = 5, kCols = 10;
constexpr Key kNone = Key::None;

// [row][column], as wired (device tree `linux,keymap` of the tca8418 node).
constexpr Key kMatrix[kRows][kCols] = {
    {Key::K2, Key::K3, Key::K4, Key::K5, Key::K6, Key::K7, Key::K8, Key::K9, Key::K0, Key::Del},
    {Key::Q, Key::W, Key::E, Key::R, Key::T, Key::Y, Key::U, Key::I, Key::O, Key::P},
    {Key::A, Key::S, Key::D, Key::F, Key::G, Key::H, Key::J, Key::K, Key::L, Key::Enter},
    {Key::Ctrl, Key::Alt, Key::Z, Key::X, Key::C, Key::V, Key::B, Key::N, Key::M, Key::Space},
    {Key::Esc, Key::Shift, Key::Fn, Key::Sym, Key::K1, kNone, kNone, kNone, kNone, Key::Tab},
};

}  // namespace

Key keyForScan(int scan) {
  if (scan < 0) return Key::None;
  const int row = scan >> 4, col = scan & 15;
  if (row >= kRows || col >= kCols) return Key::None;
  return kMatrix[row][col];
}

int scanForKey(Key k) {
  if (k == Key::None) return -1;
  for (int r = 0; r < kRows; ++r)
    for (int c = 0; c < kCols; ++c)
      if (kMatrix[r][c] == k) return r * 16 + c;
  return -1;
}

bool ScanDecoder::feed(int type, int code, int value, Result& out) {
  if (type == kEvMsc && code == kMscScan) {
    scan_ = value;
    return false;
  }
  if (type == kEvSyn) {
    scan_ = -1;
    return false;
  }
  if (type != kEvKey) return false;
  const int scan = scan_;
  scan_ = -1;
  if (value != 0 && value != 1) return false;  // a repeat: the app repeats itself
  const Key k = keyForScan(scan);
  if (k == Key::None) return false;
  out.key = k;
  out.down = value == 1;
  return true;
}

}  // namespace og::zero
