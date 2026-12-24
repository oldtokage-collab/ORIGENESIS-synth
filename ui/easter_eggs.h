// Device UI easter eggs (v0.99.27, UI-thread only; never touches the audio thread):
// 1. Screen-edge sitting chibi lizard (Design B, 18x18 px): after 30 s without
//    key input while audio is sounding, slides in at the bottom-right corner
//    beside the soft keys and grooves to the sound; hides as soon as a key is
//    pressed. Toggleable in SET > DISPLAY > LIZARD (default ON).
// 2. Hidden 8-bit chiptune patch ("8-Bit Chiptune Arp"): triggered on SET > INFO
//    by entering Up Up Down Down Left Right Left Right B A.
#pragma once

#include <cstdint>

#include "core/patch.h"
#include "gfx/canvas.h"
#include "input/keys.h"
#include "patch_meta.h"

namespace og::ui {

class ScreenLizard {
 public:
  // Idle duration without a key press before the lizard appears while sound plays.
  static constexpr double kIdleTriggerMs = 30000.0;
  static constexpr double kSlideInMs = 450.0;
  static constexpr double kSlideOutMs = 240.0;
  static constexpr double kSilentLeaveMs = 3000.0;

  void reset(double ms);
  void onKey(double ms);
  // Call once per UI frame. Returns true when visual state changed (needs redraw).
  bool update(double ms, bool enabled, bool sounding, float peakLevel);
  void draw(Canvas& c) const;

  // Test & screenshot helpers.
  void forceShow(bool grooveFrame = true);
  bool visible() const { return progress_ > 0.01f; }
  float progress() const { return progress_; }
  int frame() const { return grooveFrame_ ? 1 : 0; }

 private:
  bool initialized_ = false;
  double lastMs_ = 0.0;
  double lastKeyMs_ = 0.0;
  double lastSoundMs_ = -1e9;
  float progress_ = 0.0f;  // 0 = hidden off-screen right, 1 = seated in corner
  bool hiding_ = false;
  bool forced_ = false;
  double groovePhase_ = 0.0;
  bool grooveFrame_ = false;
  int drawnX_ = -1;
  int drawnFrame_ = -1;
};

// Recognizes Up Up Down Down Left Right Left Right B A on SET > INFO.
class SecretCodeTracker {
 public:
  void reset() { matched_ = 0; }
  // Feed a key press; returns true on the completing "A" press.
  bool feed(Key k);
  int matched() const { return matched_; }

 private:
  int matched_ = 0;
};

// Builds the unlisted 8-bit hidden patch ("8-Bit Chiptune Arp", -18.0 LUFS,
// 6 voices, QR card v22 photo 7/7 compatible).
bool makeSecretChipPatch(og::Patch& outPatch, og::PatchMeta& outMeta);

// Draws the celebratory pixel-sparkle overlay in SET > INFO right after unlock.
void drawSecretSparkles(Canvas& c, int bodyX, int bodyR, double elapsedMs, double durationMs);

}  // namespace og::ui
