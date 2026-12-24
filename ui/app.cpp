#include "app.h"
#include "config.h"
#include "core/scales.h"
#include "i18n.h"

#include <algorithm>
#include <chrono>
#include <thread>
#include <cstdio>
#include <cstring>


namespace og::ui {

namespace {

constexpr double kFlashMs = 120.0;

}  // namespace


App::App(Fonts& fonts, Synth* synth)
    : fonts_(fonts), synth_(synth), play_(fonts, synth), channel_(fonts, synth), mod_(fonts, synth), perf_(fonts, synth, &play_), fx_(fonts, synth), patch_(fonts, synth), img_(fonts, synth),
      set_(fonts, synth, &play_, &platform_), smp_(fonts, synth) {
  // v0.97.1: the keyboard as SET left it (settings.json).
  if (synth_) {
    const og::DeviceSettings& d = synth_->device();
    theme::apply(d.uiTheme);  // v0.99.25: apply saved UI colour preset
    KeyboardSettings k;
    k.glitchToggle = d.glitchToggle;
    k.tapeToggle = d.tapeToggle;  // v0.98.5
    play_.setKeyboard(k);
  }
  if (synth_) {  // v0.98.6
    midiRouter_.setEngine(&synth_->engine());
    midiRouter_.setChannel(synth_->device().midiChannel);
  }
}

App::PlayState App::play() const {
  PlayState s;
  s.view = play_.view();
  s.arp = play_.arp();
  s.latch = play_.latch();
  s.hold = play_.hold();
  s.glitch = play_.glitch();
  return s;
}

void App::setStatus(const HeaderStatus& s) {
  // The platform's part of the header (CPU, battery); the rest comes from
  // the app itself in draw().
  if (s.cpuPercent != status_.cpuPercent || s.battery != status_.battery || s.charging != status_.charging)
    dirty_ = statusDirty_ = true;
  status_.cpuPercent = s.cpuPercent;
  status_.battery = s.battery;
  status_.charging = s.charging;
  platform_.battery = s.battery;
  platform_.charging = s.charging;
  platform_.cpuPercent = s.cpuPercent;
  if (s.mic != status_.mic) dirty_ = statusDirty_ = true;
  status_.mic = s.mic;
  if (s.midi != status_.midi) dirty_ = statusDirty_ = true;  // v0.98.6
  status_.midi = s.midi;
  if (s.volume != status_.volume) dirty_ = statusDirty_ = true;  // v0.98.2
  status_.volume = s.volume;
  channel_.setMicState(s.mic);
}

bool App::takeScreenshotRequest() {
  const bool r = shotRequest_;
  shotRequest_ = false;
  return r;
}

bool App::takeVolumeRequest(int& steps, bool& muteToggle) {
  steps = volumeSteps_;
  muteToggle = muteToggle_;
  volumeSteps_ = 0;
  muteToggle_ = false;
  return steps != 0 || muteToggle;
}

void App::showNotice(const std::string& text, double ms, double holdMs, bool warn) {
  platformNotice_ = text;
  platformNoticeWarn_ = warn;
  platformNoticeUntil_ = ms + holdMs;
  dirty_ = true;
}

void App::setPad(float x, float y) {
  padX_ = std::clamp(x, -1.0f, 1.0f);
  padY_ = std::clamp(y, -1.0f, 1.0f);
  applyTilt(lastMs_);
  dirty_ = true;
}

namespace {
const og::DeviceSettings& defaultDevice() {
  static const og::DeviceSettings d;
  return d;
}

bool patchUsesTilt(const og::Patch& p) {
  for (const og::ModSlot& m : p.matrix) {
    if (m.dest == og::ModDest::None || m.amount == 0.0f) continue;
    if (m.source == og::ModSource::ImuTiltX || m.source == og::ModSource::ImuTiltY ||
        m.via == og::ModSource::ImuTiltX || m.via == og::ModSource::ImuTiltY)
      return true;
  }
  return false;
}
}  // namespace

bool App::imuActive() const {
  return platform_.imu && !(synth_ ? synth_->device() : defaultDevice()).padSource;
}

void App::applyTilt(double ms) {
  // v0.97.1 (SET > IMU/PAD): the sensitivity and the directions reach the
  // tilt sources; the screens show the tilt as moved (without INVERT).
  // v0.98.7: with the IMU, its shaped angle plus the PAD as an offset (SPEC
  // 13); ON / OFF and HOLD (Tilt) after that.
  const og::DeviceSettings& d = synth_ ? synth_->device() : defaultDevice();
  const bool imu = imuActive();
  float lx = padX_, ly = padY_;
  if (imu) {
    lx = std::clamp(shapeTilt(platform_.imuX - d.tiltCenterX, d.tiltSens, d.tiltDead, d.tiltCurveExp) + padX_ * d.tiltSens, -1.0f, 1.0f);
    ly = std::clamp(shapeTilt(platform_.imuY - d.tiltCenterY, d.tiltSens, d.tiltDead, d.tiltCurveExp) + padY_ * d.tiltSens, -1.0f, 1.0f);
  }
  const float ox = tilt_.x(), oy = tilt_.y();
  tilt_.update(lx, ly, ms);
  const float k = imu ? 1.0f : d.tiltSens;
  const float sx = std::clamp(tilt_.x() * k * (d.invertX ? -1.0f : 1.0f), -1.0f, 1.0f);
  const float sy = std::clamp(tilt_.y() * k * (d.invertY ? -1.0f : 1.0f), -1.0f, 1.0f);
  if (synth_ && (!srcSent_ || sx != srcX_ || sy != srcY_)) {
    synth_->engine().setExternal(og::ExternalSource::ImuTiltX, sx);
    synth_->engine().setExternal(og::ExternalSource::ImuTiltY, sy);
  }
  srcX_ = sx;
  srcY_ = sy;
  srcSent_ = true;
  if (synth_) {  // PERF > TAPE TILT: tilting that way slows the tape
    const float tt = d.tapeTilt == 1 ? sx : d.tapeTilt == 2 ? sy : d.tapeTilt == 3 ? -sx : d.tapeTilt == 4 ? -sy : 0.0f;
    synth_->setTapeTilt(std::max(0.0f, tt));
  }
  const float cal = calDownMs_ >= 0.0 && !calDone_ ? static_cast<float>(std::clamp((ms - calDownMs_) / kCalibrateHoldMs, 0.0, 1.0)) : -1.0f;
  set_.setPad(tilt_.x(), tilt_.y());
  for (int ax = 0; ax < 2; ++ax) {
    set_.setTiltState(ax, !tilt_.on(ax), tilt_.hold(ax));
    play_.setTiltState(ax, !tilt_.on(ax), tilt_.hold(ax));
  }
  play_.setImu(imu, tilt_.x(), tilt_.y());
  play_.setCalibrate(cal);
  play_.setCalibrated(imu && (d.tiltCenterX != 0.0f || d.tiltCenterY != 0.0f));  // v0.98.7.2
  channel_.setTilt(tilt_.x(), tilt_.y(), imu);
  if (tilt_.x() != ox || tilt_.y() != oy || cal >= 0.0f) dirty_ = true;
}

void App::updateShake(double ms) {
  // v0.98.7 (SET > IMU/PAD SHAKE): the shake (0 .. 1) is the SHAKE source;
  // over SHAKE LEVEL's threshold it works GLITCH or the Tape Stop while the
  // device is shaken (and kShakeTailMs after), never over the keys' own.
  if (!synth_) return;
  const og::DeviceSettings& d = synth_->device();
  const float s = platform_.imu ? std::clamp(platform_.imuShake, 0.0f, 1.0f) : 0.0f;
  if (s != shakeSent_) {
    synth_->engine().setExternal(og::ExternalSource::ImuShake, s);
    shakeSent_ = s;
  }
  const float th = kShakeLevels[static_cast<size_t>(std::clamp(d.shakeLevel, 1, 5) - 1)];
  if (shakeAction_ == 0) {
    if (d.shakeAction == 0 || !platform_.imu || s < th || ms < shakeQuietUntil_) return;
    if (d.shakeAction == 1 && !synth_->glitchHeld()) {
      synth_->setGlitchHeld(true);
      shakeAction_ = 1;
    } else if (d.shakeAction == 2 && !synth_->tapeHeld()) {
      synth_->setTapeHeld(true);
      shakeAction_ = 2;
    }
    shakeLastMs_ = ms;
    dirty_ = true;
    return;
  }
  if (s >= th * 0.6f) shakeLastMs_ = ms;
  if (ms - shakeLastMs_ < kShakeTailMs && d.shakeAction == shakeAction_) return;
  if (shakeAction_ == 1) synth_->setGlitchHeld(false);
  if (shakeAction_ == 2) synth_->setTapeHeld(false);
  shakeAction_ = 0;
  shakeQuietUntil_ = ms + kShakeTailMs;
  dirty_ = true;
}

void App::updateCamera(double ms) {
  // v0.98.10.2 (SPEC 7.3, 11): one camera lifecycle shared by IMG > CAMERA
  // (finder / still shot) and the modulation sources CAM BRT / CAM HUE / CAM MOV.
  const bool present = camera_ && camera_->present();
  const bool modOff = synth_ && synth_->device().cameraModOff;
  const bool finder = present && img_.cameraWanted();
  const bool patchUses = synth_ && og::patchUsesCamera(synth_->patch());
  const bool modEnabled = present && !modOff;
  const bool modWanted = modEnabled && patchUses;
  mod_.setCameraAvailable(modEnabled);

  if (finder != camLastFinder_ || modOff != camLastModOff_ || (patchUses && !camLastPatchUses_))
    camErrorLatched_ = false;
  camLastFinder_ = finder;
  camLastModOff_ = modOff;
  camLastPatchUses_ = patchUses;

  const bool want = (finder || modWanted) && !camErrorLatched_;
  if (want && !camRunning_) {
    camFrame_ = CameraFrame{};
    camPrev_ = CameraFrame{};
    camSmooth_.reset();
    camera_->start();
    camRunning_ = true;
  } else if (!want && camRunning_) {
    camera_->stop();
    camRunning_ = false;
    camFrame_ = CameraFrame{};
    camPrev_ = CameraFrame{};
    camSmooth_.reset();
  }

  if (camera_) camera_->update();

  if (camRunning_ && camera_->state() == Camera::State::Error) {
    const std::string err = camera_->error();
    camRunning_ = false;
    camErrorLatched_ = true;
    camFrame_ = CameraFrame{};
    camPrev_ = CameraFrame{};
    camSmooth_.reset();
    if (!finder) showToast(trf("img.cam_error", {err}), ms);
  }

  if (camRunning_ && camera_->state() == Camera::State::Live && camera_->frame(camFrame_)) {
    const CameraStats raw = analyseFrame(camFrame_, camPrev_.empty() ? nullptr : &camPrev_);
    camSmooth_.update(raw, ms);
    camPrev_ = camFrame_;
  }

  if (finder && !camFrame_.empty()) img_.feedCamera(camFrame_, camSmooth_.value(), camSmooth_.hue(), ms);

  const bool live = camRunning_ && camera_ && camera_->state() == Camera::State::Live && camSmooth_.active();
  const bool driveExt = live && modWanted;
  if (synth_) {
    if (driveExt) {
      const CameraStats& sv = camSmooth_.value();
      synth_->engine().setExternal(og::ExternalSource::CameraBrightness, sv.brightness);
      synth_->engine().setExternal(og::ExternalSource::CameraHue, sv.hue);
      synth_->engine().setExternal(og::ExternalSource::CameraMotion, sv.motion);
      camExtNonZero_ = true;
    } else if (camExtNonZero_) {
      synth_->engine().setExternal(og::ExternalSource::CameraBrightness, 0.0f);
      synth_->engine().setExternal(og::ExternalSource::CameraHue, 0.0f);
      synth_->engine().setExternal(og::ExternalSource::CameraMotion, 0.0f);
      camExtNonZero_ = false;
    }
  }

  uint8_t ch = 0;
  if (camRunning_ && camera_) ch = camera_->state() == Camera::State::Live ? 2 : 1;
  if (ch != camHeader_) {
    camHeader_ = ch;
    dirty_ = true;
  }

  SetScreen::CameraView cv;
  if (!present) {
    cv.status = SetScreen::CameraView::Status::NoCamera;
  } else if (camErrorLatched_) {
    cv.status = SetScreen::CameraView::Status::Error;
    cv.error = camera_->error();
  } else if (camRunning_ && camera_->state() == Camera::State::Starting) {
    cv.status = SetScreen::CameraView::Status::Starting;
  } else if (camRunning_ && camera_->state() == Camera::State::Live) {
    cv.status = modWanted ? SetScreen::CameraView::Status::ActiveMod : SetScreen::CameraView::Status::ActiveFinder;
  } else if (modOff) {
    cv.status = SetScreen::CameraView::Status::Off;
  } else {
    cv.status = SetScreen::CameraView::Status::Idle;
  }
  if (live) {
    const CameraStats& sv = camSmooth_.value();
    cv.live = true;
    cv.brightness = sv.brightness;
    cv.hue = sv.hue;
    cv.motion = sv.motion;
    cv.hueValid = sv.hueValid;
  }
  set_.setCameraView(cv, ms);
}

void App::calibrateTilt(double ms) {
  // The tilt now is the centre (SET > IMU/PAD CALIBRATE, fn+G held 1 s).
  if (!synth_ || !platform_.imu) {
    showNotice(tr("tilt.no_imu"), ms);
    return;
  }
  og::DeviceSettings d = synth_->device();
  d.tiltCenterX = std::round(platform_.imuX * 10.0f) / 10.0f;
  d.tiltCenterY = std::round(platform_.imuY * 10.0f) / 10.0f;
  synth_->setDevice(d);
  showNotice(tr("tilt.calibrated"), ms);
}

// v0.99.29 (S1). A save of the Web is shown only when it takes long enough to
// be in the way; one from this device at once.
void App::updateSaving(double ms) {
  if (!synth_) return;
  Synth::SaveNote note;
  while (synth_->takeSaveNote(note)) {
    if (note.ok) {
      showToast(note.text, ms);
      continue;
    }
    showToast(note.text, ms, 6000.0);
    showNotice(tr("save.failed_short"), ms, 6000.0, true);
    if (quitting_) {  // the end does not go on over a file that could not be written
      quitting_ = quitRequest_ = quitAsk_ = false;
      escDownMs_ = -1.0;
    }
  }
  if (synth_->savesRefused() != savesRefusedSeen_) {
    savesRefusedSeen_ = synth_->savesRefused();
    saveBusyUntil_ = ms + 1800.0;
  }
  std::string text;
  if (synth_->saving()) {
    if (ms < saveBusyUntil_) text = tr("save.busy");
    else if (synth_->savingHere() || synth_->savingMs() > 300.0) text = tr("save.saving");
  }
  if (text != savingText_) {
    savingText_ = std::move(text);
    dirty_ = true;
  }
}

void App::showToast(const std::string& text, double ms, double holdMs) {
  toast_ = text;
  toastUntil_ = ms + holdMs;
  dirty_ = true;
}

og::ModDest App::currentDest() const {
  // The value row selected on the edit screen shown now (fn+R / fn+Y).
  const int ch = channelOf(tab_);
  if (ch >= 0) return channel_.selectedDest(ch);
  if (tab_ == Tab::Mod) return mod_.selectedDest();    // LFO RATE
  if (tab_ == Tab::Perf) return perf_.selectedDest();  // GLITCH PROB
  if (tab_ == Tab::Fx) return fx_.selectedDest();      // a unit's targets
  return og::ModDest::None;
}

void App::assignTilt(int axis, double ms) {
  // v0.98.7 (fn+R / fn+Y): the selected value becomes a destination of tilt
  // X / Y (a new route in a free matrix slot, amount kTiltAmount); again: the
  // route goes.
  if (!synth_) return;
  const char* ax = axis == 0 ? "IMU X" : "IMU Y";
  const og::ModDest dest = currentDest();
  if (dest == og::ModDest::None) {
    showToast(tr(tab_ == Tab::Play ? "tilt.no_value_play" : "tilt.no_value"), ms);
    return;
  }
  const og::ModSource src = axis == 0 ? og::ModSource::ImuTiltX : og::ModSource::ImuTiltY;
  const og::Patch& p = synth_->patch();
  const std::string name = modDestLabel(p, dest);
  int free = -1;
  for (int s = 0; s < og::config::kNumModSlots; ++s) {
    const og::ModSlot& m = p.matrix[static_cast<size_t>(s)];
    if (m.source == src && m.dest == dest) {
      synth_->setMatrixSlot(s, og::ModSlot{});
      showToast(std::string(ax) + " → " + name + "  " + tr("tilt.removed"), ms);
      return;
    }
    if (free < 0 && m.source == og::ModSource::None && m.dest == og::ModDest::None) free = s;
  }
  if (free < 0) {
    showToast(tr("ch.matrix_full"), ms);
    return;
  }
  og::ModSlot m;
  m.source = src;
  m.dest = dest;
  m.amount = kTiltAmount;
  synth_->setMatrixSlot(free, m);
  char amt[16];
  std::snprintf(amt, sizeof amt, " · %+.2f", static_cast<double>(kTiltAmount));
  showToast(std::string(ax) + " → " + name + amt + "\n" + tr("tilt.amount_in_mod"), ms);
}

bool App::isTextActive() const {
  return channel_.textActive() || patch_.textActive() || img_.textActive() || set_.textActive() ||
         smp_.textActive() || perf_.textActive();
}

void App::publishKeys() {
  // The router plays the keyboard on PLAY and in the edit screens' keyboard
  // mode, never while a text is typed (UI_SPEC 5.4).
  using V = KeyRouter::View;
  if (synth_) {  // v0.98.4: the patch's scale lock (PERF > KEY) for the keys
    const og::KeySettings& k = synth_->keySettings();
    play_.router().setKeyboard(static_cast<int>(k.lock), static_cast<int>(k.rows), k.scale, k.root);
  }
  if (synth_) {  // v0.98.6: the MIDI thread's channel, and CCs learnt only while SET waits
    midiRouter_.setChannel(synth_->device().midiChannel);
    midiRouter_.setLearning(set_.learning());
  }
  const bool typing = isTextActive();
  // v0.98.8.6.1 (review #4): nor while a question is over the CH page (its keys answer it).
  const bool asking = (channelOf(tab_) >= 0 && channel_.questionOpen()) || (tab_ == Tab::Set && set_.modalActive());
  play_.router().publish(typing || quitAsk_ || asking ? V::Off : tab_ == Tab::Play ? V::Play : keysMode_ ? V::Keys : V::Off);
}

void App::nextTab(int dir) {
  tab_ = static_cast<Tab>((static_cast<int>(tab_) + dir + kTabCount) % kTabCount);
  if (tab_ == Tab::Play && !audition_.empty()) stopAudition();  // back on PLAY: the audition stops (UI_SPEC 5.3)
  // v0.99.23: restore the tab strip right away when moving tabs (keep warnings).
  if (!platformNoticeWarn_) platformNoticeUntil_ = -1.0;
  play_.clearNotice();
  syncLoopPanel();
  dirty_ = true;
}

void App::syncLoopPanel() {
  if (!synth_) return;
  const og::LooperClick ck = synth_->looperSettings().click;
  if (ck != og::LooperClick::Off) lastClickMode_ = ck;
  const bool open = tab_ == Tab::Perf && perf_.state().page == 5;
  if (open != loopPanelSent_) {
    loopPanelSent_ = open;
    synth_->engine().setLoopPanelOpen(open);
  }
}

void App::handle(const KeyAction& a, double ms) {
  const int d = digitOf(a.key);
  lastMs_ = ms;
  if (a.type == KeyAction::Press) lizard_.onKey(ms);
  if (a.key == Key::Esc && a.type == KeyAction::Release) {
    escDownMs_ = -1.0;
    if (quitAsk_ && !quitting_) {  // v0.98.11.5 (DRAFT): let go: nothing happens
      quitAsk_ = false;
      dirty_ = true;
    }
  }
  if (a.type == KeyAction::Release) {
    // v0.99.23: Ctrl Mod-Tap: a tap (pressed and released without another key)
    // toggles the edit screens' keyboard mode (UI_SPEC 5.3).
    if (a.key == Key::Ctrl) {
      const bool wasTap = ctrlHeld_ && !ctrlUsed_;
      ctrlHeld_ = false;
      ctrlUsed_ = false;
      const bool blocked = quitAsk_ || recoverAsk_ || (tab_ == Tab::Set && set_.modalActive()) || isTextActive() ||
                           (channelOf(tab_) >= 0 && channel_.questionOpen()) || helpOpen_;
      if (wasTap && tab_ != Tab::Play && !blocked) {
        keysMode_ = !keysMode_;
        dirty_ = true;
      }
      return;
    }
    // Releases end notes, bend, sustain and a held GLITCH on any screen.
    if (a.key == Key::Z || a.key == Key::X) ctrlBend_ = 0;
    if (a.key == Key::Space) ctrlSustain_ = false;
    play_.release(a);
    if (a.key == Key::Space && !auditionHeld_) stopAudition();  // momentary audition ends
    if (!a.fn() && d == 8) play_.softKey(4, a);
    // v0.98.5: fn + T ends with T's release (fn may be gone already, UI_SPEC 5.1);
    // PERF > TAPE's TAPE key the same.
    if (a.key == Key::T && tapeKeyDown_) {
      tapeKeyDown_ = false;
      play_.tapeKey(false);
    }
    // v0.98.9: fn + W let go before 1 s: UNDO (held >= 1 s: it cleared already).
    if (a.key == Key::W && loopWDownMs_ >= 0.0) {
      if (!loopClearDone_ && synth_) synth_->looperCommand(og::LooperCommand::Undo);
      loopWDownMs_ = -1.0;
    }
    // v0.98.7: fn + G let go before 1 s: the tilt ON / OFF (held longer: it
    // calibrated already). G's release, whatever fn does (as fn + T).
    // v0.98.7.1: X only.
    if (a.key == Key::G && calDownMs_ >= 0.0) {
      if (!calDone_) {
        tilt_.setOn(0, !tilt_.on(0), ms);
        showNotice(trf(tilt_.on(0) ? "tilt.on" : "tilt.off", {"X"}), ms);
      }
      calDownMs_ = -1.0;
      applyTilt(ms);
    }
    if (!a.fn() && d == 8 && tab_ == Tab::Perf) perf_.softKey(4, a, ms);
    // v0.94: DRY (FX) is on while its key is held, wherever the key is let go.
    if (!a.fn() && d == 6 && synth_ && synth_->dry()) synth_->setDry(false);
    if (a.key == Key::Space) patch_.spaceUp();  // v0.95: a PATCH audition ends
    if (padByKeys_ && arrowOf(a.key) != Arrow::None) {  // v0.97.1: PAD RETURN = CENTER
      padByKeys_ = false;
      padReleased();
    }
    if (!a.fn() && d >= 4 && d <= 8) img_.softKey(d - 4, a, ms);  // v0.97: BEFORE is on while held
    dirty_ = true;
    return;
  }
  // v0.98.1 (UI_SPEC 5.2): the volume keys of the sticker, fn + A (mute),
  // fn + S (down), fn + D (up), everywhere; the platform acts on them.
  if (a.fn() && (a.key == Key::A || a.key == Key::S || a.key == Key::D)) {
    if (a.key == Key::A) {
      if (a.type == KeyAction::Press) muteToggle_ = !muteToggle_;
    } else {
      volumeSteps_ += a.key == Key::D ? 1 : -1;
    }
    return;
  }
  // v0.98.3 (UI_SPEC 5.5): the end-the-program question takes every key
  // (releases above still end notes): Enter ends, ESC goes back.
  if (quitAsk_) {  // v0.98.11.5 (DRAFT): while ESC is held only letting go counts
    dirty_ = true;
    return;
  }
  if (recoverAsk_) {  // v0.98.11.6: the last end's unsaved things: Enter restores, ESC discards
    if (a.type == KeyAction::Press && (a.key == Key::Enter || a.key == Key::Esc)) answerRecover(a.key == Key::Enter, ms);
    dirty_ = true;
    return;
  }
  if (tab_ == Tab::Set && set_.modalActive()) {  // v0.98.13: reset confirmation / progress modal owns every key
    set_.handle(a, ms);
    dirty_ = true;
    return;
  }
  // Lyrics entry (UI_SPEC 5.4 / 7.3): every key types until Enter or ESC.
  if (channelOf(tab_) >= 0 && channel_.textActive()) {
    channel_.handleText(channelOf(tab_), a);
    dirty_ = true;
    return;
  }
  if (tab_ == Tab::Patch && patch_.textActive()) {  // v0.95: names, tags, the search
    patch_.handle(a, ms);
    dirty_ = true;
    return;
  }
  if (tab_ == Tab::Set && set_.textActive()) {  // v0.97.1: AUTHOR
    set_.handle(a, ms);
    dirty_ = true;
    return;
  }
  if (tab_ == Tab::Img && img_.textActive()) {  // v0.97: a develop preset's name
    img_.handle(a, ms);
    dirty_ = true;
    return;
  }
  if (tab_ == Tab::Smp && smp_.textActive()) {  // v0.98.8: a file's / a take's name
    smp_.handle(a, ms);
    dirty_ = true;
    return;
  }
  if (tab_ == Tab::Perf && perf_.textActive()) {  // v0.98.9: PERF > LOOP > SAVE's name
    perf_.handle(a, ms);
    dirty_ = true;
    return;
  }
  if (helpOpen_ && a.key != Key::Ctrl) {  // v0.99.34: the help takes the keys
    if (ctrlHeld_ && a.type == KeyAction::Press) ctrlUsed_ = true;
    handleHelp(a, ms);
    return;
  }
  // v0.98.3: ESC held (not typing's ESC, which returned above) asks to end;
  // the press itself does what it always did.
  if (a.type == KeyAction::Press && a.key == Key::Esc && !a.fn() && !a.ctrl()) escDownMs_ = ms;
  // v0.99.23: Ctrl Mod-Tap: start tracking Ctrl on press; any other key while
  // Ctrl is held marks it used so releasing Ctrl does not toggle keysMode_.
  if (a.key == Key::Ctrl) {
    if (a.type == KeyAction::Press) {
      ctrlHeld_ = true;
      ctrlUsed_ = false;
    }
    return;
  }
  if (ctrlHeld_ && a.type == KeyAction::Press) ctrlUsed_ = true;
  if (a.type == KeyAction::Press && a.key == Key::Tab) {  // UI_SPEC 4: TAB / Shift+TAB, wrapping
    nextTab(a.shift() ? -1 : 1);
    return;
  }
  if (a.alt() && arrowOf(a.key) != Arrow::None) {  // v0.96.1: the PAD (alt + F / Z / X / C)
    const Arrow ar = arrowOf(a.key);
    const float step = a.shift() ? 0.25f : 0.05f;
    padByKeys_ = true;
    noImuPadHintShown_ = true;  // user already knows the virtual PAD
    setPad(padX_ + (ar == Arrow::Left ? -step : ar == Arrow::Right ? step : 0.0f),
           padY_ + (ar == Arrow::Down ? -step : ar == Arrow::Up ? step : 0.0f));
    return;
  }
  if (a.fn() && d >= 1 && d <= 7) {  // F1 .. F7: FX bypass on every screen (UI_SPEC 5.2, SPEC 19 #80)
    if (a.type == KeyAction::Press && synth_ && !synth_->dry()) {  // DRY holds them all off
      synth_->setFxBypass(d - 1, !synth_->fxBypassed(d - 1));
      // v0.99.34: said on every screen, by the unit's name on the FX tab.
      const bool silent = synth_->patch().fx.param(static_cast<og::FxType>(d - 1), "mix") <= 0.0f;
      showNotice(std::string(fxUnitName(d - 1)) + (synth_->fxBypassed(d - 1) ? " OFF" : silent ? " ON (MIX 0)" : " ON"), ms, 1200.0);
      dirty_ = true;
    }
    return;
  }
  if (a.fn() && a.key == Key::H) {  // v0.99.34 (UI_SPEC 15): the help of this screen
    if (a.type == KeyAction::Press && !helpBlocked()) openHelp();
    return;
  }
  if (a.type == KeyAction::Press && a.fn() && a.key == Key::J) {
    shotRequest_ = true;
    return;
  }
  // v0.98.7 (UI_SPEC 5.2): the tilt on every screen. fn + G: ON / OFF on its
  // release, calibrate when held kCalibrateHoldMs; fn + V: HOLD; fn + R /
  // fn + Y: the selected value to tilt X / Y (again: off).
  // v0.98.7.1: per axis, as C.P.S.: fn + G / fn + V ON / OFF of X / Y,
  // fn + Shift + G / V their HOLD (on the press; fn + G alone still
  // calibrates when held).
  if (a.fn() && (a.key == Key::G || a.key == Key::V || a.key == Key::R || a.key == Key::Y)) {
    if (a.type != KeyAction::Press) return;
    const int axis = a.key == Key::V ? 1 : 0;
    const char* name = axis == 0 ? "X" : "Y";
    if ((a.key == Key::G || a.key == Key::V) && a.shift()) {
      tilt_.setHold(axis, !tilt_.hold(axis), ms);
      showNotice(trf(tilt_.hold(axis) ? "tilt.hold" : "tilt.hold_off", {name}), ms);
    } else if (a.key == Key::G) {
      calDownMs_ = ms;
      calDone_ = false;
    } else if (a.key == Key::V) {
      tilt_.setOn(1, !tilt_.on(1), ms);
      showNotice(trf(tilt_.on(1) ? "tilt.on" : "tilt.off", {name}), ms);
    } else {
      assignTilt(a.key == Key::R ? 0 : 1, ms);
    }
    applyTilt(ms);
    return;
  }
  // v0.98.4 (UI_SPEC 5.2): fn + K the scale lock, fn + L the chord mode, on
  // and off on every screen (back to the mode used last).
  if (a.fn() && (a.key == Key::K || a.key == Key::L)) {
    if (a.type == KeyAction::Press) toggleKeyMode(a.key == Key::K, ms);
    return;
  }
  // v0.98.5 (UI_SPEC 5.2): fn + T, the Tape Stop, on every screen. HOLD:
  // stopped while T is held — the end is T's release, whatever fn does
  // (the device's driver lets a tapped fn go only when the next key is
  // released, UI_SPEC 5.1). TOGGLE: each press stops / starts.
  // (The release is handled with the other releases above.)
  if (a.key == Key::T && a.fn()) {
    if (a.type == KeyAction::Press) {
      tapeKeyDown_ = true;
      play_.tapeKey(true);
      dirty_ = true;
    }
    return;
  }
  // v0.98.9 (UI_SPEC 5.2): fn + Q / W / E, the phrase looper, on every screen;
  // fn + Shift + Q starts / stops an SMP take and auto-saves it to Samples/.
  if (a.fn() && (a.key == Key::Q || a.key == Key::W || a.key == Key::E)) {
    if (a.type == KeyAction::Press) {
      if (a.key == Key::Q && a.shift()) {
        smp_.shortcutRec(ms);
        std::string t;
        if (smp_.takeAutoToast(t)) showToast(t, ms);
      } else if (a.key == Key::Q && synth_) {
        loopTrigger(ms);
      } else if (a.key == Key::W) {
        loopWDownMs_ = ms;
        loopClearDone_ = false;
      } else if (a.key == Key::E && synth_) {
        synth_->looperCommand(og::LooperCommand::PlayStop);
      }
      dirty_ = true;
    }
    return;
  }
  // v0.99.23: global Ctrl + PLAY shortcuts on every screen (all PLAY keys except
  // soft keys 4..8; 1..3 channel mutes also work here for consistency).
  if (a.ctrl() && !a.fn() && !a.alt()) {
    handleCtrlShortcut(a, ms);
    return;
  }
  if (!a.fn() && d >= 4 && d <= 8) {  // soft keys (fn + digit = F-keys, UI_SPEC 5.2)
    pressSoftKey(d - 4, a, ms);
    return;
  }
  if (!a.fn() && d >= 1 && d <= 3) {  // channel mutes, on every screen (UI_SPEC 5.2 / 5.3)
    if (a.type == KeyAction::Press) {
      play_.toggleMute(d - 1);
      dirty_ = true;
    }
    return;
  }
  if (tab_ == Tab::Play) {
    play_.handle(a, ms);
    dirty_ = true;
  } else {
    handleEdit(a);
  }
}

bool App::handleCtrlShortcut(const KeyAction& a, double ms) {
  if (a.type != KeyAction::Press) return true;  // ignore auto-repeats while Ctrl is held
  const Key k = a.key;
  const int d = digitOf(k);
  if (d >= 1 && d <= 3) {
    play_.toggleMute(d - 1);
    if (tab_ != Tab::Play) {
      const char chName = static_cast<char>('A' + (d - 1));
      showNotice(std::string("CH ") + chName + (play_.muted(d - 1) ? " MUTE" : " ON"), ms, 1200.0);
    }
    dirty_ = true;
    return true;
  }
  switch (k) {
    case Key::K9:
    case Key::K0:
      if (!platformNoticeWarn_) platformNoticeUntil_ = -1.0;
      if (play_.switchPatchStep(k == Key::K9 ? -1 : 1, ms)) {
        if (tab_ != Tab::Play && synth_) {
          if (synth_->loading())
            patchNoticeOnLoad_ = true;
          else
            showNotice(synth_->patchName(), ms, 2000.0);
        }
      }
      dirty_ = true;
      return true;
    case Key::C:
      if (!platformNoticeWarn_) platformNoticeUntil_ = -1.0;
      play_.togglePorta(ms);
      dirty_ = true;
      return true;
    case Key::Z:
    case Key::X:
      if (!platformNoticeWarn_) platformNoticeUntil_ = -1.0;
      if (synth_) synth_->setBend(k == Key::Z ? -1.0f : 1.0f);
      ctrlBend_ = k == Key::Z ? -1 : 1;
      dirty_ = true;
      return true;
    case Key::Space:
      if (!platformNoticeWarn_) platformNoticeUntil_ = -1.0;
      if (synth_) synth_->setSustain(true);
      ctrlSustain_ = true;
      dirty_ = true;
      return true;
    case Key::N:
    case Key::M:
      play_.pitchKey(k);
      if (tab_ != Tab::Play) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "OCT %d", play_.octave());
        showNotice(buf, ms, 1500.0);
      }
      dirty_ = true;
      return true;
    case Key::V:
    case Key::B:
      play_.pitchKey(k);
      if (tab_ != Tab::Play) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "TRN %+d", play_.transpose());
        showNotice(play_.transpose() == 0 ? std::string("TRN 0") : std::string(buf), ms, 1500.0);
      }
      dirty_ = true;
      return true;
    case Key::Del:
      play_.panic();
      if (tab_ != Tab::Play) showNotice("ALL SOUND OFF", ms, 1500.0);
      dirty_ = true;
      return true;
    case Key::Enter: {
      const bool updated = play_.tapTempo(ms);
      if (tab_ != Tab::Play) {
        if (updated) {
          char buf[32];
          std::snprintf(buf, sizeof buf, "BPM %.1f", play_.tempo());
          showNotice(buf, ms, 1500.0);
        } else {
          showNotice("TAP…", ms, 1200.0);
        }
      }
      dirty_ = true;
      return true;
    }
    default:
      // Swallow unassigned Ctrl+key combinations so edit screens do not act on them.
      return true;
  }
}

void App::pressSoftKey(int index, const KeyAction& a, double ms) {
  const SoftKeys keys = softKeys();
  if (keys[static_cast<size_t>(index)].label.empty()) return;
  if (a.type == KeyAction::Press) {
    flash_ = index;
    flashUntil_ = ms + kFlashMs;
    dirty_ = true;
  }
  if (tab_ == Tab::Play) play_.softKey(index, a);  // UI_SPEC 6.3: VIEW ARP LATCH HOLD GLITCH
  const int ch = channelOf(tab_);
  if (ch >= 0) {
    channel_.softKey(ch, index, a);
    recordJump();  // v0.98.8.1: the picker's REC
    const int env = channel_.takeEnvJump();  // v0.93: OP / AMP ENV open the envelope on MOD
    if (env >= 0) {
      tab_ = Tab::Mod;
      mod_.openEnvelope(env);
      dirty_ = true;
    }
    const int im = channel_.takeImageJump();  // v0.97: WT's IMAGE: the table's image slot on IMG
    if (im >= 0) {
      tab_ = Tab::Img;
      img_.openDevelop(im);
      dirty_ = true;
    }
  }
  if (tab_ == Tab::Mod) mod_.softKey(index, a);
  if (tab_ == Tab::Perf) perf_.softKey(index, a, ms);
  if (tab_ == Tab::Fx) fx_.softKey(index, a, ms);
  if (tab_ == Tab::Patch) patch_.softKey(index, a, ms);
  if (tab_ == Tab::Img) img_.softKey(index, a, ms);
  if (tab_ == Tab::Set) set_.softKey(index, a, ms);
  if (tab_ == Tab::Smp) smp_.softKey(index, a, ms);  // v0.98.8
}

void App::recordJump() {
  if (!channel_.takeRecordJump()) return;
  recReturn_ = tab_;
  tab_ = Tab::Smp;
  smp_.openRecForPicker();
  dirty_ = true;
}

int App::channelOf(Tab t) {
  return t == Tab::A ? 0 : t == Tab::B ? 1 : t == Tab::C ? 2 : -1;
}

void App::handleEdit(const KeyAction& a) {
  if (a.type == KeyAction::Release) return;
  if (channelOf(tab_) >= 0 && channel_.questionOpen() && !channel_.pickerOpen()) {
    // v0.98.8.6.1 (Gemini's review #4): a question over the CH page takes
    // every key (SPACE, the keyboard mode's notes): it is answered.
    channel_.handle(channelOf(tab_), a);
    dirty_ = true;
    return;
  }
  // v0.99.23: Keyboard mode (KEYS, toggled by a Ctrl tap) behaves just like
  // PLAY for all non-soft-key controls (notes, 9/0 patch switch, C porta,
  // Z/X bend, Space sustain, N/M octave, V/B transpose, Del panic, Shift+Enter
  // tap tempo), while Tab, 1..3 mutes, 4..8 edit soft keys, Enter/Esc, and
  // fn+arrows still work for editing.
  if (keysMode_ && !a.fn()) {
    const Key k = a.key;
    const bool isNoteRow = (k >= Key::Q && k <= Key::P) || (k >= Key::A && k <= Key::L);
    if (isNoteRow) {
      if (a.type == KeyAction::Press) {
        const int ln = a.routed ? a.note : play_.noteFor(k);
        if (channelOf(tab_) >= 0 && channel_.splitLearning() && ln >= 0) {
          channel_.learnSplitNote(ln);
          dirty_ = true;
        }
        play_.pressNoteKey(k, a.ms, a.routed ? a.note : -1);
      }
      return;  // swallow repeats and unassigned piano-row letters (Q / R / I) so PATCH search etc. never trigger
    }
    if (k == Key::K9 || k == Key::K0 || k == Key::C || k == Key::Del) {
      if (a.type == KeyAction::Press) handleCtrlShortcut(a, lastMs_);
      return;
    }
    if (k == Key::Z || k == Key::X) {
      if (a.type == KeyAction::Press) {
        if (!platformNoticeWarn_) platformNoticeUntil_ = -1.0;
        if (synth_ && !a.routed) synth_->setBend(k == Key::Z ? -1.0f : 1.0f);
        ctrlBend_ = k == Key::Z ? -1 : 1;
        dirty_ = true;
      }
      return;
    }
    if (k == Key::Space && !a.shift()) {
      if (a.type == KeyAction::Press) {
        if (!platformNoticeWarn_) platformNoticeUntil_ = -1.0;
        if (synth_ && !a.routed) synth_->setSustain(true);
        ctrlSustain_ = true;
        dirty_ = true;
      }
      return;
    }
    if (k == Key::N || k == Key::M) {
      if (a.type == KeyAction::Press) {
        if (!a.routed) play_.pitchKey(k);
        char buf[32];
        std::snprintf(buf, sizeof buf, "OCT %d", play_.octave());
        showNotice(buf, lastMs_, 1500.0);
        dirty_ = true;
      }
      return;
    }
    if (k == Key::V || k == Key::B) {
      if (a.type == KeyAction::Press) {
        if (!a.routed) play_.pitchKey(k);
        char buf[32];
        std::snprintf(buf, sizeof buf, "TRN %+d", play_.transpose());
        showNotice(play_.transpose() == 0 ? std::string("TRN 0") : std::string(buf), lastMs_, 1500.0);
        dirty_ = true;
      }
      return;
    }
    if (k == Key::Enter && a.shift()) {
      if (a.type == KeyAction::Press) handleCtrlShortcut(a, lastMs_);
      return;
    }
  }
  // Space: the last chord played on PLAY while pressed (C4 before any);
  // Shift + Space: kept sounding until Shift + Space or Space (UI_SPEC 5.3).
  if (a.key == Key::Space && channelOf(tab_) >= 0 && channel_.takesSpace(channelOf(tab_))) {  // v0.98.8.1: the picker's file (v0.98.8.3: the TAPESET chooser's set)
    if (a.type == KeyAction::Press) channel_.space(channelOf(tab_), lastMs_);
    dirty_ = true;
    return;
  }
  if (a.key == Key::Space && tab_ == Tab::Smp && !a.shift()) {  // v0.98.8: the file / the take (again: stop)
    if (a.type == KeyAction::Press) smp_.space(lastMs_);
    dirty_ = true;
    return;
  }
  if (a.key == Key::Space && tab_ == Tab::Patch) {  // v0.95: the selected patch while held
    if (a.type == KeyAction::Press) patch_.spaceDown();
    dirty_ = true;
    return;
  }
  if (a.key == Key::Space) {
    if (a.type != KeyAction::Press) return;
    if (a.shift()) {
      if (auditionHeld_) {
        stopAudition();
      } else {
        startAudition();
        auditionHeld_ = true;
      }
    } else if (auditionHeld_) {
      stopAudition();
    } else {
      startAudition();
    }
    dirty_ = true;
    return;
  }
  const int ch = channelOf(tab_);
  if (ch >= 0) {
    channel_.handle(ch, a);
    recordJump();  // v0.98.8.1: the picker's REC
    const int w = channel_.takeWaveJump();  // v0.95.1: a USER WAVE row: PATCH > WAVES
    if (w >= 0) {
      tab_ = Tab::Patch;
      patch_.openWaves(w);
    }
    const int im = channel_.takeImageJump();  // v0.97: an image row: IMG, its develop
    if (im >= 0) {
      tab_ = Tab::Img;
      img_.openDevelop(im);
    }
    dirty_ = true;
    return;
  }
  if (tab_ == Tab::Mod) {  // v0.92 (UI_SPEC 8)
    mod_.handle(a);
    dirty_ = true;
    return;
  }
  if (tab_ == Tab::Set) {  // v0.97.1 (UI_SPEC 14)
    set_.handle(a, lastMs_);
    dirty_ = true;
    return;
  }
  if (tab_ == Tab::Smp) {  // v0.98.8 (UI_SPEC 11.5)
    smp_.handle(a, lastMs_);
    dirty_ = true;
    return;
  }
  if (tab_ == Tab::Img) {  // v0.97 (UI_SPEC 11)
    img_.handle(a, lastMs_);
    dirty_ = true;
    return;
  }
  if (tab_ == Tab::Perf || tab_ == Tab::Fx || tab_ == Tab::Patch) {  // v0.94, v0.95 (UI_SPEC 9, 10, 12)
    if (tab_ == Tab::Perf) {
      perf_.handle(a, lastMs_);
      syncLoopPanel();
    } else if (tab_ == Tab::Fx)
      fx_.handle(a, lastMs_);
    else
      patch_.handle(a, lastMs_);
    dirty_ = true;
    return;
  }
}

SoftKeys App::softKeys() const {
  if (tab_ == Tab::Play) return play_.softKeys();
  const int ch = channelOf(tab_);
  if (tab_ == Tab::Mod) return mod_.softKeys();
  if (tab_ == Tab::Perf) return perf_.softKeys();
  if (tab_ == Tab::Fx) return fx_.softKeys();
  if (tab_ == Tab::Patch) return patch_.softKeys();
  if (tab_ == Tab::Img) return img_.softKeys();
  if (tab_ == Tab::Set) return set_.softKeys();
  if (tab_ == Tab::Smp) return smp_.softKeys();  // v0.98.8
  return ch >= 0 ? channel_.softKeys(ch) : SoftKeys{};
}

bool App::draw(Canvas& c, double ms, bool force) {
  lastDrawMs_ = ms;
  syncLoopPanel();
  if (tab_ != shownTab_) {  // v0.98.8.5.1 (review #5, #10): a CH tab was left (TAB, a jump)
    if (channelOf(shownTab_) >= 0) channel_.leave(recReturn_ != Tab::Play);
    if (shownTab_ == Tab::Mod) mod_.leave();
    if (shownTab_ == Tab::Perf) perf_.leave();
    if (shownTab_ == Tab::Fx) fx_.leave();
    if (shownTab_ == Tab::Img) img_.leave();  // v0.98.10.1: the camera closes
    if (shownTab_ == Tab::Patch) patch_.leave();  // v0.99.0.2: end list audition on tab leave
    if (shownTab_ == Tab::Set) set_.closeResetOnTabLeave();  // v0.98.13
    shownTab_ = tab_;
  }
  if (escDownMs_ >= 0.0 && !set_.resetRunning()) {  // v0.98.11.5 (DRAFT): ESC held: the hint, then the end
    const double held = ms - escDownMs_;
    if (held >= kQuitHintMs) {
      quitAsk_ = true;
      quitHeldMs_ = held;
      dirty_ = true;
    }
    if (held >= kQuitHoldMs && !quitting_) {
      quitting_ = true;
      quitRequest_ = true;
    }
  }
  if (!recoverChecked_ && synth_) {  // v0.98.11.6: what the last end kept
    recoverChecked_ = true;
    if (og::readRecovery(synth_->resourceDir(), recover_)) {
      recoverAsk_ = true;
      dirty_ = true;
    }
  }
  if (flash_ >= 0 && ms >= flashUntil_) {
    flash_ = -1;
    dirty_ = true;
  }
  // v0.96.6: a patch prepared in the background is handed over here.
  std::string loadWarning;
  if (synth_ && synth_->pollLoad(&loadWarning)) {
    // v0.99.8: missing material: how many, and where to look for them.
    const size_t missing = synth_->missingFiles().size();
    smp_.markMissingDirty();
    if (missing > 0) loadWarning.clear();  // said below instead of "cannot read the file (...)"
    if (tab_ == Tab::Patch)
      patch_.loadDone(loadWarning, ms);
    else
      play_.loadDone(loadWarning, ms);
    if (missing > 0) showToast(trf("missing.loaded", {std::to_string(missing)}), ms);
    camErrorLatched_ = false;  // v0.98.10.2: allow camera retry on a new patch
    bool camToast = false;
    if (og::patchUsesCamera(synth_->patch())) {  // UI_SPEC 13: short notice when camera is absent or off
      if (!(camera_ && camera_->present())) {
        showToast(tr("cam.no_camera_patch"), ms);
        camToast = true;
      } else if (synth_->device().cameraModOff) {
        showToast(tr("cam.mod_off_patch"), ms);
        camToast = true;
      }
    }
    // v0.99.23: on hardware without an IMU, show a one-time hint on how to use
    // the virtual PAD when a tilt patch is loaded.
    if (!camToast && missing == 0 && toast_.empty() && !platform_.imu && !noImuPadHintShown_ &&
        patchUsesTilt(synth_->patch())) {
      noImuPadHintShown_ = true;
      showToast(tr("pad.no_imu_hint"), ms, 3500.0);
    }
    dirty_ = true;
  }
  updateSaving(ms);  // v0.99.29 (S1)
  if (patchNoticeOnLoad_ && synth_ && !synth_->loading()) {
    patchNoticeOnLoad_ = false;
    if (tab_ != Tab::Play) showNotice(synth_->patchName(), ms, 2000.0);
  }
  updateCamera(ms);  // v0.98.10.2: finder and modulation sources share one camera lifecycle
  if (tab_ == Tab::Play && play_.update(ms)) dirty_ = true;
  if (channelOf(tab_) >= 0 && channel_.update(channelOf(tab_), ms)) dirty_ = true;
  if (channelOf(tab_) < 0) channel_.idle();  // v0.98.8.5.1
  if (tab_ == Tab::Mod && mod_.update(ms)) dirty_ = true;
  if (loopTriggerPending_ && synth_ && (status_.mic != 0 || ms - loopTriggerSince_ >= 100.0)) {
    // v0.98.9.1 (review G9): the microphone is open now (it opens before this frame is drawn).
    loopTriggerPending_ = false;
    std::string notice;
    synth_->looperCommand(og::LooperCommand::Trigger, &notice);
    if (!notice.empty()) showToast(notice, ms);
  }
  if (synth_) {  // v0.98.9.1 (review G5): BARS cut to fit 30 s when the take started (tempo changed while waiting)
    std::string notice;
    if (synth_->takeLooperReduced(notice)) showToast(notice, ms);
  }
  if (tab_ == Tab::Perf && perf_.update(ms)) dirty_ = true;
  // v0.98.5 (UI_SPEC 9.4) / v0.99.13 (CH > AMP Key Learn): play the device's
  // keys as the keyboard mode while waiting for a note, then restore it.
  if (tab_ != Tab::Perf && perf_.learning()) perf_.stopLearning();
  if (channelOf(tab_) < 0 && channel_.splitLearning()) channel_.stopSplitLearning();
  const bool wantLearn = perf_.learning() || channel_.splitLearning();
  if (wantLearn != learnKeys_) {
    learnKeys_ = wantLearn;
    if (learnKeys_) {
      keysBeforeLearn_ = keysMode_;
      keysMode_ = true;
    } else {
      keysMode_ = keysBeforeLearn_;
    }
    dirty_ = true;
  }
  if (tab_ == Tab::Fx && fx_.update(ms)) dirty_ = true;
  if ((tab_ == Tab::Patch || patch_.importing() || patch_.exporting()) && patch_.update(ms)) dirty_ = true;
  if (synth_ && synth_->auditionErrorSeq() != auditionErrorSeq_) {
    auditionErrorSeq_ = synth_->auditionErrorSeq();
    if (tab_ != Tab::Patch && !synth_->auditionError().empty()) {
      showToast(trf("patch.audition_failed", {synth_->auditionError()}), ms);
    }
    dirty_ = true;
  }
  if (tab_ == Tab::Img && img_.update(ms)) dirty_ = true;
  if (set_.update(ms) && tab_ == Tab::Set) dirty_ = true;  // also the LEARN time-out off the tab
  {  // v0.99.27: SET > INFO secret command loaded the unlisted 8-bit patch.
    std::string secretName;
    if (set_.takeSecretPatchLoaded(secretName)) {
      showToast(trf("set.secret_patch_loaded", {secretName}), ms, 2800.0);
      dirty_ = true;
    }
  }
  {  // v0.98.8.1: a take saved for the picker: back to it
    std::string rel;
    if (smp_.takeReturn(rel) && recReturn_ != Tab::Play) {
      tab_ = recReturn_;
      recReturn_ = Tab::Play;
      channel_.pickerTake(rel);
      dirty_ = true;
    }
  }
  if (synth_) synth_->setMicHeadset(platform_.micHeadset);  // v0.98.11.9: MIC GAIN of the microphone in use
  smp_.setOutput(status_.volume.shown, status_.volume.headphones, status_.mic);  // v0.98.8
  perf_.setOutput(status_.volume.headphones);                                    // v0.98.9
  if (smp_.update(ms, tab_ == Tab::Smp) && (tab_ == Tab::Smp || !smp_.headerRec().empty())) dirty_ = true;  // a take goes on off the tab
  {
    std::string savedLoop;
    if (perf_.takeSavedLoop(savedLoop)) smp_.markFilesDirty();
    std::string autoToast;
    if (smp_.takeAutoToast(autoToast)) showToast(autoToast, ms);
  }
  if (loopWDownMs_ >= 0.0 && !loopClearDone_ && ms - loopWDownMs_ >= 1000.0) {  // v0.98.9: fn+W held 1 s clears
    loopClearDone_ = true;
    if (synth_) synth_->looperCommand(og::LooperCommand::Clear);
    showNotice(tr("loop.cleared"), ms);
  }
  if (loopPedalDownMs_ >= 0.0 && ms - loopPedalDownMs_ >= 1000.0) {
    loopPedalDownMs_ = -1.0;
    loopClearAskUntil_ = -1.0;
    if (synth_) synth_->looperCommand(og::LooperCommand::Clear);
    showNotice(tr("loop.cleared"), ms);
  }
  // v0.98.7: the tilt every frame (the IMU, the OFF / HOLD ramps); fn + G
  // held long enough calibrates.
  if (calDownMs_ >= 0.0 && !calDone_ && ms - calDownMs_ >= kCalibrateHoldMs) {
    calDone_ = true;
    calibrateTilt(ms);
  }
  if (set_.takeCalibrateRequest()) calibrateTilt(ms);  // SET > IMU/PAD CALIBRATE
  if (set_.takeResetRequest() && synth_) {             // v0.98.7.2: RESET, the centre back to the device level
    og::DeviceSettings d = synth_->device();
    d.tiltCenterX = d.tiltCenterY = 0.0f;
    synth_->setDevice(d);
    showNotice(tr("tilt.reset_done"), ms);
  }
  {  // v0.98.13: SET > INFO > RESET (settings reset and factory reset)
    og::SettingsResetResult sres;
    if (set_.takeSettingsResetApplied(sres) && synth_) {
      synth_->applySettingsSnapshot(sres.applied, true);
      theme::apply(sres.applied.device.uiTheme);  // v0.99.25
      KeyboardSettings kb;
      kb.glitchToggle = sres.applied.device.glitchToggle;
      kb.tapeToggle = sres.applied.device.tapeToggle;
      play_.setKeyboard(kb);
      smp_.reloadAfterReset();
      learnHigh_.fill(false);
      padX_ = padY_ = 0.0f;
      srcSent_ = false;
      dirty_ = true;
    }
    og::AppPaths fpaths;
    og::FactoryResetOptions fopt;
    if (set_.takeFactoryResetStart(fpaths, fopt)) {
      stopAudition();
      if (camRunning_ && camera_) camera_->stop();
      camRunning_ = false;
      camHeader_ = 0;
      if (synth_) synth_->stopForFactoryReset();
      patch_.resetForFactoryReset();
      smp_.stopForFactoryReset();
      set_.startFactoryResetWorker(fpaths, fopt);
      dirty_ = true;
    }
    og::FactoryResetResult fres;
    if (set_.takeFactoryResetFinished(fres)) {
      if (fres.ok && synth_) {
        synth_->reloadAfterFactoryReset(fres.applied);
        theme::apply(fres.applied.device.uiTheme);  // v0.99.25
        std::string lerr;
        og::ui::setLanguage(og::ui::findLangDir(synth_->resourceDir()), synth_->language(), &lerr);
        fonts_.setCjkFirst(og::ui::languageFont());
        set_.reloadLanguages();
        patch_.resetForFactoryReset();
        smp_.reloadAfterReset();
        KeyboardSettings kb;
        kb.glitchToggle = fres.applied.device.glitchToggle;
        kb.tapeToggle = fres.applied.device.tapeToggle;
        play_.setKeyboard(kb);
        learnHigh_.fill(false);
        padX_ = padY_ = 0.0f;
        srcSent_ = false;
        recoverAsk_ = recoverLoopKept_ = false;
      } else if (synth_) {
        synth_->resumeSaves();  // v0.99.29
      }
      set_.finishFactoryResetUi(fres, ms);
      dirty_ = true;
    }
  }
  applyTilt(ms);
  updateShake(ms);
  if (!toast_.empty() && ms >= toastUntil_) {
    toast_.clear();
    dirty_ = true;
  }
  const bool mark = synth_ && (synth_->glitchSettings().on || synth_->glitchHeld());
  if (mark != glitchMark_) {
    glitchMark_ = mark;
    dirty_ = true;
  }
  // Header (UI_SPEC 6.1 / 5.3): tempo, PLAY's patch and voices, the edit
  // screens' AUDITION / KEYS.
  HeaderStatus st = status_;
  st.bpm = play_.tempo();
  st.patchName = synth_ ? synth_->patchName() : std::string("INIT");
  st.voices = synth_ ? synth_->shownVoices() : 0;
  st.maxVoices = synth_ ? synth_->voiceCount() : 0;
  st.audition = auditionHeld_;
  st.keysMode = keysMode_;
  st.transpose = play_.transpose();
  st.edited = synth_ && synth_->edited();
  st.textEntry = channel_.textActive() || patch_.textActive() || img_.textActive() || set_.textActive() || smp_.textActive() || perf_.textActive();  // "TYPING" (UI_SPEC 5.4)
  st.rec = smp_.headerRec();  // v0.98.8
  st.cam = camHeader_;        // v0.98.10.2: CAM in header while camera is running
  if (synth_ && tab_ != Tab::Play) {  // v0.98.9 .. v0.98.9.2: the looper in the edit tabs' header
    const og::LooperView lv = synth_->looperView();
    st.loopState = static_cast<uint8_t>(lv.state);
    st.loopMuted = lv.muted;
    st.loopBar.clear();
    if (lv.state == og::LooperState::CountIn) {
      st.loopBar = "CNT " + std::to_string(std::max(1, lv.countIn));
    } else if (lv.state == og::LooperState::Waiting) {
      const auto wf = static_cast<og::Looper::WaitFor>(lv.waitFor);  // v0.98.9.3 (P3)
      st.loopBar = wf == og::Looper::WaitFor::Beat ? "→BEAT"
                   : wf == og::Looper::WaitFor::Note ? "WAIT"
                                                     : "→BAR";
    } else if (lv.state != og::LooperState::Empty && lv.state != og::LooperState::Stop) {
      char lb[16];
      if (lv.bars > 0) std::snprintf(lb, sizeof lb, "%d/%d", lv.currentBar, lv.bars);
      else std::snprintf(lb, sizeof lb, "%.1fs", lv.loopSeconds);
      st.loopBar = lb;
    }
  } else {
    st.loopState = 0;
    st.loopMuted = false;
    st.loopBar.clear();
  }
  // v0.99.23: header notice on every tab (PLAY replaces the patch name; edit
  // tabs temporarily replace the tab strip so shortcuts/switches stay visible).
  st.notice = play_.notice(ms);
  st.noticeWarn = false;
  if (tab_ != Tab::Play && (ctrlBend_ != 0 || ctrlSustain_) && st.notice != tr("play.unsaved_switch")) {
    st.notice = ctrlBend_ != 0 ? (ctrlBend_ < 0 ? "BEND −" : "BEND +") : "SUSTAIN";
  }
  if (synth_ && tab_ != Tab::Play) {  // v0.98.5: PLAY has its meter
    const Synth::TapeView tv = synth_->tapeView();
    st.tape = tv.phase != Synth::TapeView::Idle;
    st.tapeSpeed = std::round(tv.speed * 100.0f) / 100.0f;
  }
  padNotice_.clear();
  if (ms < platformNoticeUntil_) {  // v0.98.1 / v0.99.23: notices (volume, tilt, Ctrl shortcuts) on every tab
    st.notice = platformNotice_;
    st.noticeWarn = platformNoticeWarn_;
  }
  const bool anyLoading = synth_ && (synth_->loading() || synth_->auditionLoading());
  st.loading = anyLoading;
  if (anyLoading) {
    st.notice = tr("header.loading");  // PLAY header + edit tabs' notice bar
    st.noticeWarn = false;
  }
  if (st.bpm != status_.bpm || st.patchName != status_.patchName || (tab_ == Tab::Play && (st.voices != status_.voices || st.maxVoices != status_.maxVoices)) ||
      st.audition != status_.audition || st.loading != status_.loading || st.keysMode != status_.keysMode || st.textEntry != status_.textEntry || st.transpose != status_.transpose ||
      st.edited != status_.edited || st.notice != status_.notice || st.noticeWarn != status_.noticeWarn || st.tape != status_.tape || st.tapeSpeed != status_.tapeSpeed || st.rec != status_.rec ||
      st.loopState != status_.loopState || st.loopMuted != status_.loopMuted || st.loopBar != status_.loopBar)
    dirty_ = statusDirty_ = true;
  // v0.99.27: idle screen-edge lizard (UI thread only; reads existing atomics without touching audio thread).
  const bool lizardOn = (!synth_ || synth_->device().lizard) && !helpOpen_;
  const float outPeak = synth_ ? synth_->engine().display().peekOutputPeak() : 0.0f;
  const bool lizardSounding = synth_ && (synth_->engine().activeVoices() > 0 || outPeak > 1e-4f);
  if (lizard_.update(ms, lizardOn, lizardSounding, std::clamp(outPeak * 2.5f, 0.0f, 1.0f))) dirty_ = true;
  status_ = st;
  if (helpOpen_) {  // v0.99.34: the meters under the help do not make it draw again
    const HelpState now = helpStateNow();
    if (tab_ != helpTab_ || now.scene < 0 || helpBlocked()) {
      closeHelp();
    } else {
      if (now != help_) {  // opened, or another scene came (a patch by MIDI, a take that ended)
        help_ = now;
        helpPage_ = std::min(helpPage_, helpPages(help_) - 1);
        helpNew_ = true;
      }
      dirty_ = statusDirty_ || helpNew_ || helpDirty_ || quitAsk_ || helpToast_ != toastText() || helpMark_ != glitchMark_;
      helpToast_ = toastText();
      helpMark_ = glitchMark_;
    }
  }
  if (!dirty_ && !force) return false;
  statusDirty_ = false;
  const bool suppressKnob = !toastText().empty() || !padNotice_.empty() || helpOpen_;
  channel_.setKnobOverlaySuppressed(suppressKnob);
  mod_.setKnobOverlaySuppressed(suppressKnob);
  perf_.setKnobOverlaySuppressed(suppressKnob);
  fx_.setKnobOverlaySuppressed(suppressKnob);
  if (helpOpen_) drawHelpOver(c, ms);
  else drawBody(c, ms);
  if (glitchMark_) {  // UI_SPEC 9.3: GLITCH engaged, on every tab
    const Rect e{kScreenW - 2, kBody.y, 2, kBody.h};
    c.glow(e, 1, theme::glitch, 2, 0.4f);
    c.fillRect(e, theme::glitch);
  }
  if (!padNotice_.empty()) drawToast(c, fonts_, padNotice_, theme::accent, kBody, kSoftTop - 5);
  if (!toastText().empty()) drawToast(c, fonts_, toastText(), theme::accent, kBody, kSoftTop - 5);  // v0.98.7: fn+R / fn+Y
  if (helpOpen_) {
    // the soft keys are in the help's picture
  } else if (channelOf(tab_) >= 0 && channel_.lyricsEntry().active()) {
    channel_.drawEntryKeys(c);
  } else {
    drawSoftKeys(c, fonts_, softKeys(), flash_);
  }
  if (!helpOpen_) lizard_.draw(c);
  if (quitAsk_) drawQuit(c);
  if (recoverAsk_) drawRecover(c);
  dirty_ = false;
  return true;
}

void App::drawBody(Canvas& c, double ms) {
  c.resetClip();
  c.clear(theme::bg);
  drawHeader(c, fonts_, tab_, status_);
  c.setClip(kBody);
  if (tab_ == Tab::Play)
    play_.draw(c, ms);
  else if (channelOf(tab_) >= 0)
    channel_.draw(c, channelOf(tab_), ms);
  else if (tab_ == Tab::Mod)
    mod_.draw(c, ms);
  else if (tab_ == Tab::Perf)
    perf_.draw(c, ms);
  else if (tab_ == Tab::Fx)
    fx_.draw(c, ms);
  else if (tab_ == Tab::Patch)
    patch_.draw(c, ms);
  else if (tab_ == Tab::Img)
    img_.draw(c, ms);
  else if (tab_ == Tab::Set)
    set_.draw(c, ms);
  else if (tab_ == Tab::Smp)
    smp_.draw(c, ms);
  c.resetClip();
}

// v0.98.3 (UI_SPEC 5.5): "End ORIGENESIS?" over every screen, with the
// unsaved edits of the playing patch said when there are any.
void App::drawQuit(Canvas& c) {  // v0.98.11.5 (DRAFT)
  const bool edited = synth_ && synth_->edited();
  const bool loopUnsaved = synth_ && synth_->loopUnsaved();
  const int w = 260, h = 50 + (edited ? 13 : 0) + (loopUnsaved ? 13 : 0);
  const Rect r{(kScreenW - w) / 2, (kScreenH - h) / 2 - 8, w, h};
  c.fillRect(Rect{0, 0, kScreenW, kScreenH}, theme::bg, 0.6f);
  c.glow(r, 4, theme::accent, 3, 0.35f);
  c.fillRound(r, 4, theme::surface2);
  c.strokeRound(r, 4, theme::accent);
  int y = r.y + 16;
  fonts_.draw(c, Face::Text, theme::kBody, r.x + 10, y,
              fitText(fonts_, Face::Text, theme::kBody, quitting_ ? tr("quit.ending") : trf("quit.hold", {og::config::kProductName}), w - 20),
              theme::text);
  {  // the bar: from the hint to the end
    const Rect bar{r.x + 10, y + 5, w - 20, 4};
    c.fillRound(bar, 2, theme::bg);
    const float f = quitting_ ? 1.0f : std::clamp(static_cast<float>((quitHeldMs_ - kQuitHintMs) / (kQuitHoldMs - kQuitHintMs)), 0.0f, 1.0f);
    if (f > 0.0f) c.fillRound(Rect{bar.x, bar.y, std::max(4, static_cast<int>(static_cast<float>(bar.w) * f)), bar.h}, 2, theme::accent);
    y += 8;
  }
  if (edited) {
    y += 13;
    fonts_.draw(c, Face::Text, theme::kTiny + 1, r.x + 10, y, fitText(fonts_, Face::Text, theme::kTiny + 1, tr("quit.keep_patch"), w - 20),
                theme::accent);
  }
  if (loopUnsaved) {
    y += 13;
    fonts_.draw(c, Face::Text, theme::kTiny + 1, r.x + 10, y, fitText(fonts_, Face::Text, theme::kTiny + 1, tr("quit.keep_loop"), w - 20),
                theme::arp);
  }
  y += 15;
  fonts_.draw(c, Face::Text, theme::kTiny + 1, r.x + 10, y, fitText(fonts_, Face::Text, theme::kTiny + 1, tr(!quitting_ ? "quit.release" : !savingText_.empty() ? "quit.wait_save" : "quit.saving"), w - 20),
              theme::accentLight);
}

std::string App::writeRecovery() {
  if (!synth_) return "";
  const bool edited = synth_->edited();
  // A take still being recorded is closed (Trigger) and an overdub stopped
  // (PlayStop), so what was played so far is kept; the audio thread still
  // runs here (Session::finish comes before the sound stops).
  auto settle = [this](og::LooperState from, og::LooperCommand cmd) {
    if (synth_->looperView().state != from) return;
    std::string notice;
    synth_->looperCommand(cmd, &notice);
    for (int i = 0; i < 100 && synth_->looperView().state == from; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  };
  settle(og::LooperState::Rec, og::LooperCommand::Trigger);
  settle(og::LooperState::Overdub, og::LooperCommand::PlayStop);
  std::vector<float> l, r;
  double sr = 48000.0;
  uint32_t serial = 0;
  if (synth_->loopUnsaved() && !synth_->engine().copyLoopForExport(l, r, sr, &serial)) l.clear(), r.clear();
  // v0.99.29 (R11): what the last end kept and was not taken back yet (not
  // answered, or a loop that could not be moved) is offered again.
  const bool keepOld = recoverAsk_ || !recoverChecked_ || recoverLoopKept_;
  if (!edited && l.empty()) {
    if (!keepOld) og::discardRecovery(synth_->resourceDir());
    return "";
  }
  const og::Patch p = synth_->patch();
  const og::PatchMeta m = synth_->meta();
  std::string err;
  og::RecoveryInfo info;
  if (!og::saveRecovery(synth_->resourceDir(), edited ? &p : nullptr, edited ? &m : nullptr, synth_->patchFile(), m.factory, l, r, sr,
                        &info, &err, keepOld))
    return "recovery: not written: " + err;
  char buf[160];
  std::snprintf(buf, sizeof buf, "recovery: kept%s%s%s", info.hasPatch ? " the patch \"" : "", info.hasPatch ? info.patchName.c_str() : "",
                info.hasPatch ? "\"" : "");
  std::string line = buf;
  if (info.hasLoop) {
    std::snprintf(buf, sizeof buf, "%s a %.1f s loop", info.hasPatch ? " and" : "", info.loopSeconds);
    line += buf;
  }
  return line;
}

void App::answerRecover(bool restore, double ms) {
  if (synth_ && synth_->refuseWhileSaving()) return;  // v0.99.29 (S1): asked again when it is done
  recoverAsk_ = false;
  if (!synth_) return;
  const std::string dir = synth_->resourceDir();
  og::RecoveryInfo info;
  og::Patch p;
  og::PatchMeta m;
  std::string notice;
  if (restore && og::readRecovery(dir, info, &p, &m)) {
    if (info.hasPatch) {
      const bool tied = synth_->setPatchRecovered(p, m, info.sourceFile, info.factory);
      notice = tr(tied ? "recover.done_patch" : "recover.done_patch_new");
    }
    if (info.hasLoop) {
      // v0.99.29 (S1): the loop goes to Samples/ on the disk thread.
      auto rel = std::make_shared<std::string>();
      synth_->startSave([dir, rel](std::string& err) { return og::restoreRecoveryLoop(dir, rel.get(), &err); },
                        [this, dir, rel, notice, ms](bool ok, const std::string& err) {
                          const double at = std::max(ms, lastDrawMs_);
                          if (ok) {
                            showNotice(notice + (notice.empty() ? "" : "  ") + trf("recover.done_loop", {rel->substr(rel->rfind('/') + 1)}), at, 4000.0);
                            og::discardRecovery(dir);
                            smp_.markFilesDirty();
                            return;
                          }
                          // v0.99.29 (R11): it stays kept and is offered again at the next start
                          recoverLoopKept_ = true;
                          std::fprintf(stderr, "recovery: %s\n", err.c_str());
                          showNotice(tr("recover.loop_kept"), at, 8000.0, true);
                          og::keepRecoveryLoops(dir);
                        },
                        &saveOwner_);
      return;
    }
    if (!notice.empty()) showNotice(notice, ms, 4000.0);
  }
  og::discardRecovery(dir);
}

// v0.98.11.6: the next start, when the last end kept unsaved things.
void App::drawRecover(Canvas& c) {
  const int w = 280, h = 44 + (recover_.hasPatch ? 13 : 0) + (recover_.hasLoop ? 13 : 0);
  const Rect r{(kScreenW - w) / 2, (kScreenH - h) / 2 - 8, w, h};
  c.fillRect(Rect{0, 0, kScreenW, kScreenH}, theme::bg, 0.6f);
  c.glow(r, 4, theme::accent, 3, 0.35f);
  c.fillRound(r, 4, theme::surface2);
  c.strokeRound(r, 4, theme::accent);
  int y = r.y + 16;
  fonts_.draw(c, Face::Text, theme::kBody, r.x + 10, y, fitText(fonts_, Face::Text, theme::kBody, tr("recover.title"), w - 20), theme::text);
  if (recover_.hasPatch) {
    y += 14;
    const std::string where = recover_.factory || recover_.sourceFile.empty() ? tr("recover.save_new") : tr("recover.save_same");
    fonts_.draw(c, Face::Text, theme::kTiny + 1, r.x + 10, y,
                fitText(fonts_, Face::Text, theme::kTiny + 1, trf("recover.patch", {recover_.patchName, where}), w - 20), theme::accent);
  }
  if (recover_.hasLoop) {
    y += recover_.hasPatch ? 13 : 14;
    char secs[16];
    std::snprintf(secs, sizeof secs, "%.1f", recover_.loopSeconds);
    fonts_.draw(c, Face::Text, theme::kTiny + 1, r.x + 10, y,
                fitText(fonts_, Face::Text, theme::kTiny + 1, trf("recover.loop", {secs}), w - 20), theme::arp);
  }
  y += 15;
  fonts_.draw(c, Face::Text, theme::kTiny + 1, r.x + 10, y, fitText(fonts_, Face::Text, theme::kTiny + 1, tr("recover.keys"), w - 20),
              theme::accentLight);
}

// v0.98.9.1 (review G9): fn+Q / LOOP REC. A first take from the microphone
// waits until it is open (it opens with the next frame), so the take does not
// start with the time the capture takes to open.
void App::loopTrigger(double ms) {
  if (!synth_) return;
  const og::LooperView lv = synth_->looperView();
  if (lv.state == og::LooperState::Empty && synth_->looperSettings().source != og::LooperSource::Synth && status_.mic == 0) {
    loopTriggerPending_ = !loopTriggerPending_;  // pressed again before it opened: no take
    loopTriggerSince_ = ms;
    return;
  }
  loopTriggerPending_ = false;
  std::string notice;
  synth_->looperCommand(og::LooperCommand::Trigger, &notice);
  if (!notice.empty()) showToast(notice, ms);
}

void App::toggleKeyMode(bool lock, double ms) {
  if (!synth_) return;
  og::KeySettings k = synth_->keySettings();
  static const char* const kNotes[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  std::string text;
  if (lock) {
    if (k.lock != og::ScaleLock::Off) {
      lastLock_ = k.lock;
      k.lock = og::ScaleLock::Off;
      text = "SCALE LOCK OFF";
    } else {
      k.lock = lastLock_;
      text = std::string("SCALE LOCK ") + og::scaleLockName(k.lock) + " · " + kNotes[k.root % 12] + " " + og::scaleAt(k.scale).abbr;
    }
  } else {
    if (k.chord != og::ChordMode::Off) {
      lastChordMode_ = k.chord;
      k.chord = og::ChordMode::Off;
      text = "CHORD OFF";
    } else {
      k.chord = lastChordMode_;
      text = std::string("CHORD ") + og::chordModeName(k.chord);
      if (k.chord == og::ChordMode::Diatonic) text += " " + std::to_string(k.notes);
      if (k.chord == og::ChordMode::Fixed) text += std::string(" ") + og::chordTypeName(k.type);
    }
  }
  synth_->setKeySettings(k);
  showNotice(text, ms, 1500.0);
}

void App::startAudition() {
  if (!audition_.empty()) return;
  audition_ = play_.lastChord();
  if (audition_.empty()) audition_.push_back(60);  // nothing played yet: C4
  if (synth_)
    for (int n : audition_) synth_->noteOn(n, 0.8f, -1.0, og::kNoteFromKeys, play_.lastTranspose());  // v0.98.4: the chord mode too
}

void App::stopAudition() {
  if (synth_)
    for (int n : audition_) synth_->noteOff(n);
  audition_.clear();
  auditionHeld_ = false;
  dirty_ = true;
}

// --- MIDI and the platform (v0.97.1, UI_SPEC 14) ----------------------------------

void App::setPlatform(const PlatformInfo& p) {
  const double last = platform_.lastMidiMs;
  const int battery = platform_.battery, cpu = platform_.cpuPercent;
  const bool charging = platform_.charging;
  if (p.usbGadget != platform_.usbGadget) dirty_ = true;  // v0.98.6.2: SET > MIDI shows it
  platform_ = p;
  platform_.lastMidiMs = last;
  platform_.battery = battery;
  platform_.cpuPercent = cpu;
  platform_.charging = charging;
}

void App::padReleased() {
  if (synth_ && synth_->device().padCenter) setPad(0.0f, 0.0f);
}

void App::midi(uint8_t status, uint8_t d1, uint8_t d2, double ms, bool routed) {
  if (!synth_ || status < 0x80) return;
  if (status < 0xF8) platform_.lastMidiMs = ms;  // v0.98.6: not the clock (some keyboards send it all the time)
  if (status >= 0xF8) {  // real time: clock (the ARP follows it with CLOCK IN), start, stop
    if (!routed) synth_->midiRealtime(status);
    return;
  }
  const int ch = (status & 0x0F) + 1;
  const int channel = synth_->device().midiChannel;
  if (channel != 0 && ch != channel) return;
  d1 &= 0x7F;
  d2 &= 0x7F;
  switch (status & 0xF0) {
    case 0x90:
      if (d2 > 0) {
        if (channelOf(tab_) >= 0 && channel_.splitLearning()) channel_.learnSplitNote(d1);  // v0.99.13
        if (!routed) synth_->noteOn(d1, static_cast<float>(d2) / 127.0f, ms, og::kNoteFromMidi);
        perf_.midiNote(d1, true);  // v0.98.4: KEY > LEARN
        break;
      }
      [[fallthrough]];
    case 0x80:
      if (!routed) synth_->noteOff(d1);
      perf_.midiNote(d1, false);
      break;
    case 0xE0:
      if (!routed) synth_->midiPitchBend(static_cast<float>((d2 << 7 | d1) - 8192) / 8192.0f);
      break;
    case 0xD0:
      if (!routed) synth_->midiAftertouch(static_cast<float>(d1) / 127.0f);
      break;
    case 0xC0:  // program change (v0.97.1.4: FOLDER or TABLE, and unsaved edits as 9 / 0)
      programChange(d1, ms);
      break;
    case 0xB0: learnCc(d1, d2, ms, routed); break;
    default: break;
  }
  dirty_ = true;
}

void App::programChange(int program, double ms) {
  if (set_.learnPc(program, ms)) {  // waiting to learn: a switch row takes the PC
    dirty_ = true;
    return;
  }
  const og::DeviceSettings& d = synth_->device();
  if (!d.pcTable) {
    // FOLDER: that patch of the folder (the folder's order, from 0, round);
    // with unsaved edits the same PC twice within 2 s, as 9 / 0.
    if (synth_->patchCount() > 0 && play_.switchPatch(program, 200 + program, ms, d.pcMorphMs) && tab_ != Tab::Play) {
      if (synth_->loading()) patchNoticeOnLoad_ = true;
      else showNotice(synth_->patchName(), ms, 2000.0);
    }
    return;
  }
  // TABLE: the PC rows of MIDI Learn.
  const std::vector<og::LearnEntry> rows = d.learn;
  for (size_t i = 0; i < rows.size(); ++i) {
    const og::LearnEntry& e = rows[i];
    if (!e.pc || e.cc != program || e.kind != og::LearnKind::Switch) continue;
    if (e.sw == og::LearnSwitch::LoadPatch) {
      const int idx = synth_->findPatch(e.patch);
      if (idx >= 0 && play_.switchPatch(idx, 100 + static_cast<int>(i), ms, e.morphMs) && tab_ != Tab::Play) {
        if (synth_->loading()) patchNoticeOnLoad_ = true;
        else showNotice(synth_->patchName(), ms, 2000.0);
      }
    } else {
      learnSwitch(e.sw, 0, ms);  // a program change is one press
    }
  }
}

void App::learnCc(int cc, int value, double ms, bool routed) {
  // Waiting to learn: the CC is learnt only (MORPHASE B.2: it does nothing else).
  if (set_.learnCc(cc, value, ms)) {
    dirty_ = true;
    return;
  }
  if (!routed) synth_->midiControl(cc, value);  // the matrix's MIDI CC sources, the sustain pedal
  const std::vector<og::LearnEntry> rows = synth_->device().learn;  // a switch may change the settings
  const float v = static_cast<float>(value) / 127.0f;
  for (size_t i = 0; i < rows.size(); ++i) {
    const og::LearnEntry& e = rows[i];
    if (e.pc || e.cc != cc) continue;
    const bool high = value >= 64;
    const bool rising = high && !learnHigh_[i];
    learnHigh_[i] = high;
    switch (e.kind) {
      case og::LearnKind::Dest: synth_->setByDest(e.dest, v); break;
      case og::LearnKind::PadX: setPad(v * 2.0f - 1.0f, padY_); break;
      case og::LearnKind::PadY: setPad(padX_, v * 2.0f - 1.0f); break;
      case og::LearnKind::Key: {  // v0.98.4: PERF > KEY, the CC's range split evenly over the choices
        og::KeySettings k = synth_->keySettings();
        auto pick = [&](int n) { return std::min(n - 1, static_cast<int>(v * static_cast<float>(n))); };
        switch (e.key) {
          case og::LearnKey::Lock: k.lock = static_cast<og::ScaleLock>(pick(og::kScaleLockCount)); break;
          case og::LearnKey::Root: k.root = pick(12); break;
          case og::LearnKey::Scale: k.scale = pick(og::kScaleCount); break;
          case og::LearnKey::Chord: k.chord = static_cast<og::ChordMode>(pick(og::kChordModeCount)); break;
          case og::LearnKey::Type: k.type = static_cast<og::ChordType>(pick(og::kChordTypeCount)); break;
        }
        synth_->setKeySettings(k);
        break;
      }
      case og::LearnKind::Tape: {  // v0.98.5: PERF > TAPE's times over their whole range (10 ms steps)
        og::TapeStopSettings t = synth_->tapeStopSettings();
        if (e.tape == og::LearnTape::StopTime)
          t.stopMs = og::kTapeStopMinMs + static_cast<int>(std::lround(v * (og::kTapeStopMaxMs - og::kTapeStopMinMs) / 10.0f)) * 10;
        else
          t.startMs = static_cast<int>(std::lround(v * og::kTapeStopMaxMs / 10.0f)) * 10;
        if (t != synth_->tapeStopSettings()) synth_->setTapeStopSettings(t);
        break;
      }
      case og::LearnKind::Switch:
        if (e.sw == og::LearnSwitch::LoadPatch) {  // v0.97.1.3: one shot, on each press
          if (rising) {
            const int idx = synth_->findPatch(e.patch);
            if (idx >= 0 && play_.switchPatch(idx, 100 + static_cast<int>(i), ms, e.morphMs) && tab_ != Tab::Play) {
              if (synth_->loading()) patchNoticeOnLoad_ = true;
              else showNotice(synth_->patchName(), ms, 2000.0);
            }
          }
        } else if (e.momentary) {
          learnSwitch(e.sw, high ? 1 : 2, ms);
        } else if (rising) {
          learnSwitch(e.sw, 0, ms);
        }
        break;
    }
  }
}

void App::learnSwitch(og::LearnSwitch s, int mode, double ms) {
  // The same functions as the keys (MORPHASE B.8).
  using S = og::LearnSwitch;
  auto want = [&](bool cur) { return mode == 0 ? !cur : mode == 1; };
  auto key = [&](Key k, KeyAction::Type t) {
    KeyAction a;
    a.type = t;
    a.key = k;
    a.ms = ms;
    return a;
  };
  const bool oneShot = mode != 2;  // momentary rows fire one-shots when pressed
  switch (s) {
    case S::TapeStop: {  // v0.98.5: the row's own TOGGLE / MOMENTARY (not fn+T's HOLD / TOGGLE)
      const bool cur = synth_->tapeHeld(), to = want(cur);
      if (to != cur) synth_->setTapeHeld(to);
      break;
    }
    case S::LyricsReset:
      if (oneShot) synth_->lyricsReset();
      break;
    case S::FreezeA:
    case S::FreezeB:
    case S::FreezeC: {
      const int ch = static_cast<int>(s) - static_cast<int>(S::FreezeA);
      const og::ChannelPatch& cp = synth_->patch().channels[static_cast<size_t>(ch)];
      const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
      const int k = lay.find("freeze");  // v0.99.35: GRANULAR's too, not only the VOCODER's
      if (k >= 0) synth_->setFreeze(ch, want(cp.params[static_cast<size_t>(k)] >= 0.5f));
      break;
    }
    case S::Arp:
      if (want(play_.arp()) != play_.arp()) play_.softKey(1, key(Key::K5, KeyAction::Press));
      break;
    case S::Latch:
      if (want(play_.latch()) != play_.latch()) play_.softKey(2, key(Key::K6, KeyAction::Press));
      break;
    case S::Hold:
      if (want(play_.hold()) != play_.hold()) play_.softKey(3, key(Key::K7, KeyAction::Press));
      break;
    case S::Glitch: {
      const bool cur = play_.glitch(), to = want(cur);
      if (to != cur)
        play_.softKey(4, key(Key::K8, play_.keyboard().glitchToggle || to ? KeyAction::Press : KeyAction::Release));
      break;
    }
    case S::Porta: {
      const bool cur = synth_->portamento(), to = want(cur);
      if (to != cur) {
        synth_->setPortamento(to);
        showNotice(PlayScreen::portaNoticeText(to, synth_->portaMode() == og::PortaMode::LegatoOnly, synth_->portaTime()), ms, 1500.0);
      }
      break;
    }
    case S::MuteA:
    case S::MuteB:
    case S::MuteC: {
      const int ch = static_cast<int>(s) - static_cast<int>(S::MuteA);
      if (want(play_.muted(ch)) != play_.muted(ch)) play_.toggleMute(ch);
      break;
    }
    case S::PatchNext:
    case S::PatchPrev:
      if (oneShot && play_.switchPatchStep(s == S::PatchNext ? 1 : -1, ms) && tab_ != Tab::Play && synth_) {
        if (synth_->loading()) patchNoticeOnLoad_ = true;
        else showNotice(synth_->patchName(), ms, 2000.0);
      }
      break;
    case S::Panic:
      if (oneShot) play_.handle(key(Key::Del, KeyAction::Press), ms);
      break;
    case S::LoopRec:
      if (oneShot && synth_) loopTrigger(ms);
      break;
    case S::LoopStop:
      if (oneShot && synth_) synth_->looperCommand(og::LooperCommand::PlayStop);
      break;
    case S::LoopUndo:
      if (oneShot && synth_) synth_->looperCommand(og::LooperCommand::Undo);
      break;
    case S::LoopClear:
      if (!synth_) break;
      if (mode == 2) {  // momentary pedal released before 1 s
        loopPedalDownMs_ = -1.0;
        break;
      }
      if (ms <= loopClearAskUntil_) {
        loopClearAskUntil_ = -1.0;
        loopPedalDownMs_ = -1.0;
        synth_->looperCommand(og::LooperCommand::Clear);
        showNotice(tr("loop.cleared"), ms);
      } else {
        loopClearAskUntil_ = ms + 2000.0;
        if (mode == 1) loopPedalDownMs_ = ms;
        showToast(tr("loop.clear_confirm"), ms, 2000.0);
      }
      break;
    case S::LoopMute:
      if (synth_) {
        og::LooperSettings ls = synth_->looperSettings();
        const bool to = want(ls.mute);
        if (to != ls.mute) {
          ls.mute = to;
          synth_->setLooperSettings(ls);
        }
      }
      break;
    case S::LoopClick:
      if (synth_) {
        og::LooperSettings ls = synth_->looperSettings();
        if (ls.click != og::LooperClick::Off) lastClickMode_ = ls.click;
        const bool curOn = ls.click != og::LooperClick::Off;
        const bool to = want(curOn);
        if (to != curOn) {
          ls.click = to ? lastClickMode_ : og::LooperClick::Off;
          synth_->setLooperSettings(ls);
          showNotice(std::string("CLICK ") + og::looperClickName(ls.click), ms, 1500.0);
        }
      }
      break;
    default: break;
  }
  dirty_ = true;
}

}  // namespace og::ui
