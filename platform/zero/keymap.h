// The Cardputer Zero keyboard: matrix position -> ui::Key (v0.98.0).
//
// The keys hang on a TCA8418 (5 rows x 10 columns). M5's kernel driver has
// three key tables and switches them itself while fn or sym is active, so the
// key CODE of an event depends on the layer. The matrix position does not:
// every key event comes with MSC_SCAN = row * 16 + column (measured on the
// device, devdocs/device). The device is read by that position only
// (UI_SPEC 5.1: keys are buttons, read by their physical position).
//
//   row 0:  2 3 4 5 6 7 8 9 0 DEL
//   row 1:  Q W E R T Y U I O P
//   row 2:  A S D F G H J K L ENTER
//   row 3:  ctrl alt Z X C V B N M SPACE
//   row 4:  ESC shift fn sym 1 . . . . TAB
//
// There is no TALK key on the device (46 keys).
//
// Pure C++ (no Linux headers): built into og_platform and tested on the PC.
#pragma once

#include <cstdint>

#include "input/keys.h"

namespace og::zero {

// MSC_SCAN value -> key (Key::None for a position without a key).
ui::Key keyForScan(int scan);
// The scan value of a key (-1: not on the device, e.g. TALK).
int scanForKey(ui::Key k);

// Linux event types / codes used here (linux/input-event-codes.h).
inline constexpr int kEvSyn = 0, kEvKey = 1, kEvMsc = 4, kMscScan = 4;

// Turns the keyboard's raw events into key transitions. The driver sends
// MSC_SCAN, then EV_KEY (value 1 down, 0 up, 2 repeat), then a sync.
class ScanDecoder {
 public:
  struct Result {
    ui::Key key = ui::Key::None;
    bool down = false;
  };
  // One event; true when it completed a key transition (in `out`).
  bool feed(int type, int code, int value, Result& out);

 private:
  int scan_ = -1;
};

}  // namespace og::zero
