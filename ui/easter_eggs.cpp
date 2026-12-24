#include "easter_eggs.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "gfx/theme.h"
#include "patch_json.h"
#include "widgets.h"

namespace og::ui {
namespace {

// Design B: Sitting Chibi Lizard (18 x 18 px, 1x coordinates).
// Fits inside bottom-right empty margin x = 299..319, y = 136..169.
// Palette characters map strictly to active theme tokens (no hardcoded colours):
//   G = theme::chB        L = light highlight / belly    D = dark shade / spine
//   W = eye white         K = pupil                      R = cheek (theme::accent)
//   N = music note (theme::arp)
constexpr int kLizardW = 18;
constexpr int kLizardH = 18;
constexpr int kLizardBaseX = 301;
constexpr int kLizardBaseY = 150;

constexpr const char* kLizardFrames[2][kLizardH] = {
    {
        "..................",
        "..................",
        "......DDDD........",
        "....DDGGGGDD......",
        "...DGGGGGGGGD.....",
        "..DGWKGGGLGGGD....",
        "..DGKKGGRGGGGD....",
        "..DGGGGGGGGGGD....",
        "...DDDGGGGGDDD....",
        ".....DGGLLGGDD....",
        "....DGLLLLGGGD.DD.",
        "....DGLLLLGGGGDGD.",
        ".....DGGLLGGGGGGD.",
        ".....DGGGGGGGGGD..",
        "....DGD..DGGDDD...",
        "....DD....DD......",
        "..................",
        "..................",
    },
    {
        "............NN....",
        "......DDDD..N.....",
        "....DDGGGGDNN.....",
        "...DGGGGGGGGD.....",
        "..DGWKGGGLGGGD....",
        "..DGKKGGRGGGGD....",
        "..DGGGGGGGGGGD....",
        "...DDDGGGGGDDD....",
        ".....DGGLLGGDD..D.",
        "....DGLLLLGGGD.DGD",
        "....DGLLLLGGGGDGD.",
        ".....DGGLLGGGGGD..",
        ".....DGGGGGGGGD...",
        "....DGD..DGGDD....",
        "...DGD...DGD......",
        "....D.....D.......",
        "..................",
        "..................",
    },
};

// Unlisted 8-bit chiptune patch JSON (verified: -18.0 LUFS, 0 dB GR, 0 clicks,
// 6 voices, QR card v22 731B photo 7/7).
constexpr const char* kSecretChipPatchJson = R"JSON({
  "format": 3,
  "name": "8-Bit Chiptune Arp",
  "meta": {
    "id": "a1f0b105-4c2e-4a15-9e05-7c3d1a990002",
    "category": "LEAD",
    "tags": ["chiptune", "8bit", "arp", "imu"],
    "author": "ORIGENESIS",
    "app_version": "0.99.27",
    "factory": false
  },
  "voice": {
    "voices": 6
  },
  "gain_db": -5.25,
  "channels": [
    {
      "enabled": true,
      "mode": "va",
      "params": {
        "main_wave": "pulse",
        "main_pw": 0.25
      },
      "level": 0.5,
      "amp": {
        "vel_sens": 0.25,
        "env": {
          "points": [[0, 0], [2, 1], [120, 0.75], [64, 0]],
          "sustain": 2
        }
      }
    },
    {
      "enabled": true,
      "mode": "va",
      "params": {
        "main_wave": "pulse",
        "main_pw": 0.125
      },
      "level": 0.375,
      "amp": {
        "vel_sens": 0.25,
        "env": {
          "points": [[0, 0], [2, 1], [120, 0.625], [64, 0]],
          "sustain": 2
        }
      }
    },
    {
      "enabled": true,
      "mode": "va",
      "params": {
        "main_wave": "triangle"
      },
      "level": 0.4375,
      "transpose": -12,
      "key_high": 76,
      "key_fade_hi": 12,
      "amp": {
        "vel_sens": 0.25,
        "env": {
          "points": [[0, 0], [2, 1], [120, 0.75], [64, 0]],
          "sustain": 2
        }
      }
    }
  ],
  "envelopes": [
    {
      "points": [
        {"t": 0, "v": 0.0, "curve": "step"},
        {"t": 45, "v": 0.583333, "curve": "step"},
        {"t": 45, "v": 1.0, "curve": "step"},
        {"t": 45, "v": 0.583333, "curve": "step"},
        {"t": 45, "v": 0.0, "curve": "step"}
      ],
      "sustain": -1,
      "loop_mode": "held",
      "loop_start": 0,
      "loop_end": 4
    }
  ],
  "lfos": [
    {
      "rate_hz": 6.5,
      "key_restart": false,
      "poly": false
    }
  ],
  "matrix": [
    {"src": "env1", "dest": "b_pitch", "amount": 0.5},
    {"src": "lfo1", "dest": "pitch", "via": "modwheel", "amount": 0.015625},
    {"src": "imu_tilt_x", "dest": "fx_crush_p1", "amount": 0.25},
    {"src": "imu_tilt_y", "dest": "a_mode1", "amount": 0.375}
  ],
  "fx": {
    "crush": {
      "bits": 7,
      "downsample": 3,
      "mix": 0.3125
    },
    "delay": {
      "time_ms": 100,
      "feedback": 0.25,
      "pingpong": true,
      "mix": 0.125
    }
  }
})JSON";

}  // namespace

void ScreenLizard::reset(double ms) {
  initialized_ = true;
  lastMs_ = ms;
  lastKeyMs_ = ms;
  lastSoundMs_ = -1e9;
  progress_ = 0.0f;
  hiding_ = false;
  forced_ = false;
  groovePhase_ = 0.0;
  grooveFrame_ = false;
  drawnX_ = -1;
  drawnFrame_ = -1;
}

void ScreenLizard::onKey(double ms) {
  if (!initialized_) {
    initialized_ = true;
    lastMs_ = ms;
  }
  lastKeyMs_ = ms;
  forced_ = false;
  if (progress_ > 0.0f) hiding_ = true;
}

void ScreenLizard::forceShow(bool grooveFrame) {
  forced_ = true;
  hiding_ = false;
  progress_ = 1.0f;
  grooveFrame_ = grooveFrame;
}

bool ScreenLizard::update(double ms, bool enabled, bool sounding, float peakLevel) {
  if (!initialized_) {
    initialized_ = true;
    lastMs_ = ms;
    lastKeyMs_ = ms;
  }
  const double dt = std::clamp(ms - lastMs_, 0.0, 250.0);
  lastMs_ = ms;

  if (!enabled) {
    forced_ = false;
    hiding_ = true;
  }
  if (forced_) {
    progress_ = 1.0f;
    const int curX = kLizardBaseX;
    const int curF = grooveFrame_ ? 1 : 0;
    const bool changed = (curX != drawnX_ || curF != drawnFrame_);
    drawnX_ = curX;
    drawnFrame_ = curF;
    return changed;
  }

  if (sounding) lastSoundMs_ = ms;
  const bool idleEnough = (ms - lastKeyMs_) >= kIdleTriggerMs;
  const bool recentlySounded = (ms - lastSoundMs_) <= kSilentLeaveMs;

  if (enabled && !hiding_) {
    if (progress_ <= 0.0f) {
      if (idleEnough && sounding) {
        progress_ = std::min(1.0f, static_cast<float>(dt / kSlideInMs));
      }
    } else if (idleEnough && recentlySounded) {
      progress_ = std::min(1.0f, progress_ + static_cast<float>(dt / kSlideInMs));
    } else {
      hiding_ = true;
    }
  }
  if (hiding_) {
    progress_ = std::max(0.0f, progress_ - static_cast<float>(dt / kSlideOutMs));
    if (progress_ <= 0.0f) {
      hiding_ = false;
      groovePhase_ = 0.0;
      grooveFrame_ = false;
    }
  }

  if (progress_ > 0.0f) {
    if (sounding) {
      // Tempo-neutral musical bounce (roughly 2.4..4.2 Hz scaled gently by audio level).
      const float lvl = std::clamp(peakLevel, 0.0f, 1.0f);
      const double rateHz = 2.2 + 2.0 * static_cast<double>(lvl);
      groovePhase_ += (dt / 1000.0) * rateHz;
      if (groovePhase_ >= 1000.0) groovePhase_ -= 1000.0;
      grooveFrame_ = std::fmod(groovePhase_, 1.0) >= 0.45;
    } else {
      grooveFrame_ = false;
    }
  }

  const int slidePx = static_cast<int>(std::lround((1.0f - progress_) * 20.0f));
  const int curX = progress_ > 0.01f ? (kLizardBaseX + slidePx) : -1;
  const int curF = progress_ > 0.01f ? (grooveFrame_ ? 1 : 0) : -1;
  const bool changed = (curX != drawnX_ || curF != drawnFrame_);
  drawnX_ = curX;
  drawnFrame_ = curF;
  return changed;
}

void ScreenLizard::draw(Canvas& c) const {
  if (progress_ <= 0.01f) return;
  const bool light = theme::isLight();
  const Color colG = theme::chB;
  const Color colL = light ? mix(theme::chB, theme::bg, 0.42f) : mix(theme::chB, theme::highlight, 0.48f);
  const Color colD = light ? mix(theme::chB, theme::text, 0.42f) : mix(theme::chB, theme::bg, 0.45f);
  const Color colW = light ? theme::surface : theme::highlight;
  const Color colK = light ? theme::text : theme::bg;
  const Color colR = theme::accent;
  const Color colN = theme::arp;

  const int slidePx = static_cast<int>(std::lround((1.0f - progress_) * 20.0f));
  const int ox = kLizardBaseX + slidePx;
  const int oy = kLizardBaseY;
  const int f = grooveFrame_ ? 1 : 0;

  c.setClip(Rect{299, kSoftTop + 1, kScreenW - 299, kScreenH - kSoftTop - 1});
  for (int y = 0; y < kLizardH; ++y) {
    const char* row = kLizardFrames[f][y];
    for (int x = 0; x < kLizardW; ++x) {
      Color col = 0;
      switch (row[x]) {
        case 'G': col = colG; break;
        case 'L': col = colL; break;
        case 'D': col = colD; break;
        case 'W': col = colW; break;
        case 'K': col = colK; break;
        case 'R': col = colR; break;
        case 'N': col = colN; break;
        default: continue;
      }
      c.fillRect(Rect{ox + x, oy + y, 1, 1}, col);
    }
  }
  c.resetClip();
}

bool SecretCodeTracker::feed(Key k) {
  // Up, Up, Down, Down, Left, Right, Left, Right, B, A.
  static constexpr Key kSeq[10] = {
      Key::F, Key::F, Key::X, Key::X, Key::Z, Key::C, Key::Z, Key::C, Key::B, Key::A,
  };
  if (k == kSeq[matched_]) {
    ++matched_;
    if (matched_ == 10) {
      matched_ = 0;
      return true;
    }
    return false;
  }
  // KMP-style prefix fallback so extra Up presses at the start don't frustrate entry.
  if (k == Key::F) {
    matched_ = (matched_ >= 2) ? 2 : 1;
  } else {
    matched_ = 0;
  }
  return false;
}

bool makeSecretChipPatch(og::Patch& outPatch, og::PatchMeta& outMeta) {
  const og::PatchIoResult res = og::patchFromJson(kSecretChipPatchJson, outPatch);
  og::metaFromJson(kSecretChipPatchJson, outMeta);
  outMeta.factory = false;
  outMeta.id.clear();
  return res.ok;
}

void drawSecretSparkles(Canvas& c, int bodyX, int bodyR, double elapsedMs, double durationMs) {
  if (elapsedMs < 0.0 || elapsedMs >= durationMs) return;
  const float t = static_cast<float>(elapsedMs / durationMs);
  const float alpha = t < 0.15f ? (t / 0.15f) : (t > 0.72f ? (1.0f - (t - 0.72f) / 0.28f) : 1.0f);
  if (alpha <= 0.02f) return;

  // Celebratory frame pulse around the INFO pane.
  const Rect frame{bodyX - 1, 21, bodyR - bodyX + 2, 112};
  c.strokeRound(frame, 3, theme::arp, alpha * 0.85f);

  // Small 8-bit 4-point pixel stars twinkling around the logo and right edge.
  struct Star { int x, y; float phase; Color col; };
  const Star stars[] = {
      {bodyX + 12, 27, 0.0f, theme::arp},
      {bodyX + 108, 28, 0.25f, theme::chB},
      {bodyR - 18, 34, 0.50f, theme::accent},
      {bodyR - 36, 48, 0.75f, theme::arp},
      {bodyX + 148, 42, 0.35f, theme::highlight},
  };
  for (const Star& s : stars) {
    const float w = 0.5f + 0.5f * std::sin((t * 14.0f + s.phase * 6.283185f));
    const float a = alpha * (0.35f + 0.65f * w);
    const int dy = static_cast<int>(std::lround(-4.0f * t));
    const int cx = s.x;
    const int cy = s.y + dy;
    const int arm = w > 0.55f ? 3 : 2;
    c.fillRect({cx, cy, 1, 1}, theme::highlight, a);
    c.fillRect({cx - arm, cy, arm, 1}, s.col, a * 0.85f);
    c.fillRect({cx + 1, cy, arm, 1}, s.col, a * 0.85f);
    c.fillRect({cx, cy - arm, 1, arm}, s.col, a * 0.85f);
    c.fillRect({cx, cy + 1, 1, arm}, s.col, a * 0.85f);
  }
}

}  // namespace og::ui
