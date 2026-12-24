#include "play.h"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <iterator>

#include "core/fft.h"
#include "perform/key_chord.h"
#include "core/scales.h"
#include "modes/imagesynth.h"
#include "modes/mode.h"
#include "proc/proc.h"
#include "i18n.h"

namespace og::ui {

namespace {

constexpr float kVelocity = 0.8f;
// Layout (1x, UI_SPEC 6.1, SPEC 19 #71): the view on the left, the right
// column (channels, voices, ARP box, IMU / PAD); both end at y = 131.
constexpr Rect kView{8, 21, 176, 110};  // v0.94.2: 16 px narrower (SPEC 19 #80)
constexpr Rect kPlot{kView.x + 3, kView.y + 12, kView.w - 6, kView.h - 25};
constexpr Rect kRight{191, 21, 121, 110};  // v0.94.2: 16 px wider
constexpr float kFLo = 30.0f, kFHi = 20000.0f;
constexpr float kDbRange = 90.0f;  // Spectrum: 0 .. -90 dBFS (og_spectro's default range)
// v0.98.3.1: the spectrogram shows 0 .. -60 dBFS (90 dB lit the reverb's
// tail and the window's leakage as brightly as the picture).
constexpr float kSgramDbRange = 60.0f;
const char* const kViewNames[] = {"SCOPE", "STEREO", "SPECTRUM", "SPECTROGRAM"};
const char* const kViewShort[] = {"SCOPE", "STEREO", "SPECT", "SGRAM"};  // soft key 4

Color channelColor(int c) { return c == 0 ? theme::chA : c == 1 ? theme::chB : theme::chC; }

float toDb(float a) { return a > 1e-9f ? 20.0f * std::log10(a) : -200.0f; }

}  // namespace

PlayScreen::PlayScreen(Fonts& fonts, Synth* synth) : fonts_(fonts), synth_(synth) {
  keyNote_.fill(-1);
  if (synth_) router_.setEngine(&synth_->engine());
  capL_.assign(kCapture, 0.0f);
  capR_.assign(kCapture, 0.0f);
  for (auto& v : capCh_) v.assign(kCapture, 0.0f);
  persist_.assign(static_cast<size_t>(kPlot.w * kPlot.h), 0.0f);
  sgramW_ = kPlot.w;
  sgramH_ = kPlot.h;
  sgram_.assign(static_cast<size_t>(sgramW_ * sgramH_), 0.0f);
  sgramIn_.assign(kSgramFft, 0.0f);
  sgramRe_.assign(kSgramFft, 0.0);
  sgramIm_.assign(kSgramFft, 0.0);
  sgramWin_.assign(kSgramFft, 0.0);
  sgramWinSum_ = 0.0;
  for (int i = 0; i < kSgramFft; ++i) {
    const double w = 0.5 - 0.5 * std::cos(2.0 * 3.14159265358979 * i / (kSgramFft - 1));
    sgramWin_[static_cast<size_t>(i)] = w;
    sgramWinSum_ += w;
  }
}

void PlayScreen::setKeyboard(const KeyboardSettings& k) {
  kb_ = k;
}

void PlayScreen::tapeKey(bool down) {
  if (!synth_) return;
  if (kb_.tapeToggle) {
    if (down) synth_->setTapeHeld(!synth_->tapeHeld());
  } else {
    synth_->setTapeHeld(down);
  }
}

bool PlayScreen::arp() const { return synth_ ? synth_->arp() : arpLocal_; }
bool PlayScreen::latch() const { return synth_ ? synth_->latch() : latchLocal_; }
bool PlayScreen::hold() const { return synth_ ? synth_->hold() : holdLocal_; }
bool PlayScreen::glitch() const { return synth_ ? synth_->glitchHeld() : glitchLocal_; }
bool PlayScreen::porta() const { return synth_ ? synth_->portamento() : portaLocal_; }
bool PlayScreen::portaLegato() const { return synth_ ? synth_->portaMode() == og::PortaMode::LegatoOnly : false; }

std::string PlayScreen::portaNoticeText(bool on, bool legato, float timeMs) {
  if (!on) return "PORTA OFF";
  char buf[32];
  std::snprintf(buf, sizeof buf, "%s ON (%.0fms)", legato ? "PORTA·L" : "PORTA",
                static_cast<double>(std::max(0.0f, timeMs)));
  return buf;
}
bool PlayScreen::muted(int c) const { return synth_ ? synth_->muted(c) : muteLocal_[static_cast<size_t>(c)]; }
double PlayScreen::tempo() const { return synth_ ? synth_->tempo() : 120.0; }

int PlayScreen::noteFor(Key k) const { return router_.noteFor(k); }

// v0.98.4: over every note key (MAP's Q row may stand above or beside the A row).
int PlayScreen::lowestNote() const {
  int lo = 128;
  for (int k = 0; k < static_cast<int>(Key::kCount); ++k) {
    const int n = noteFor(static_cast<Key>(k));
    if (n >= 0) lo = std::min(lo, n);
  }
  return lo > 127 ? noteFor(Key::A) : lo;
}
int PlayScreen::highestNote() const {
  int hi = -1;
  for (int k = 0; k < static_cast<int>(Key::kCount); ++k) hi = std::max(hi, noteFor(static_cast<Key>(k)));
  return hi < 0 ? noteFor(Key::P) : hi;
}

void PlayScreen::message(const std::string& text, double ms) {
  message_ = text;
  messageUntil_ = ms + 2000.0;
}

void PlayScreen::loadDone(const std::string& warning, double ms) {
  if (!warning.empty())  // e.g. "sample 1: 'Samples/x.wav': ..." -> its first part
    message(trf("play.material_failed", {warning.substr(0, warning.find(':'))}), ms);
}

void PlayScreen::heldNotes(std::vector<int>& out) const {
  for (int n : keyNote_)
    if (n >= 0) out.push_back(n);
}

void PlayScreen::startNote(Key k, double keyMs, int routedNote) {
  // v0.98.2: a note the KeyRouter already sent is only written down here.
  const int n = routedNote >= 0 ? routedNote : noteFor(k);
  if (n < 0) return;
  const size_t i = static_cast<size_t>(k);
  if (keyNote_[i] >= 0 && synth_ && routedNote < 0) synth_->noteOff(keyNote_[i]);
  // The last chord (UI_SPEC 5.3: Space plays it on the edit screens): a key
  // pressed while no other key is down starts a new one.
  bool others = false;
  for (size_t j = 0; j < keyNote_.size(); ++j) others = others || (j != i && keyNote_[j] >= 0);
  if (!others) lastChord_.clear();
  lastTranspose_ = transpose();
  if (std::find(lastChord_.begin(), lastChord_.end(), n) == lastChord_.end()) lastChord_.push_back(n);
  keyNote_[i] = n;
  if (synth_ && routedNote < 0) synth_->noteOn(n, kVelocity, keyMs, og::kNoteFromKeys, transpose());
}

bool PlayScreen::pressNoteKey(Key k, double keyMs, int routedNote) {
  if (routedNote < 0 && noteFor(k) < 0) return false;
  startNote(k, keyMs, routedNote);
  return true;
}

bool PlayScreen::pitchKey(Key k) {
  // v0.96 (SPEC 19 #84): N / M the octave, V / B the transpose; the router
  // keeps them (v0.98.2: the key thread moves them too).
  return router_.pitchKey(k, true);
}

bool PlayScreen::tapTempo(double ms) {
  // Shift + Enter (or global Ctrl + Enter): the average of the last taps; a pause of 2 s starts over.
  if (tapCount_ > 0 && ms - taps_[static_cast<size_t>((tapCount_ - 1) % 4)] > 2000.0) tapCount_ = 0;
  taps_[static_cast<size_t>(tapCount_ % 4)] = ms;
  ++tapCount_;
  if (tapCount_ < 2) return false;
  const int n = std::min(tapCount_, 4);
  const double first = taps_[static_cast<size_t>((tapCount_ - n) % 4)];
  const double last = taps_[static_cast<size_t>((tapCount_ - 1) % 4)];
  const double beat = (last - first) / static_cast<double>(n - 1);
  if (beat > 0.0 && synth_) {
    synth_->setTempo(60000.0 / beat);
    return true;
  }
  return false;
}

bool PlayScreen::switchPatchStep(int dir, double ms) {
  if (!synth_ || synth_->patchCount() == 0) return false;
  // v0.95 (SPEC 19 #81): with unsaved edits, the first press only warns
  // in the header; a second press of the same key within 2 s switches.
  // v0.96.6: from the patch being loaded, if any; prepared in the background.
  // v0.98.11: from an unsaved / INIT patch (index -1), 9 goes to the
  // last patch and 0 goes to the first.
  const int cur = synth_->pendingIndex();
  const int next = cur < 0 ? (dir < 0 ? synth_->patchCount() - 1 : 0) : cur + dir;
  return switchPatch(next, dir, ms);
}

void PlayScreen::togglePorta(double ms) {
  const bool on = !porta();
  if (synth_) synth_->setPortamento(on);
  else portaLocal_ = on;
  portaNotice_ = portaNoticeText(on, portaLegato(), synth_ ? synth_->portaTime() : 100.0f);
  portaNoticeUntil_ = ms + 1500.0;
}

void PlayScreen::panic() {
  if (synth_) synth_->allSoundOff();
  keyNote_.fill(-1);
  holdLocal_ = false;
}

void PlayScreen::clearNotice() {
  portaNotice_.clear();
  portaNoticeUntil_ = 0.0;
  switchDir_ = 0;
  switchUntil_ = 0.0;
}

void PlayScreen::toggleMute(int c) {
  if (c < 0 || c > 2) return;
  if (synth_)
    synth_->setMute(c, !synth_->muted(c));
  else
    muteLocal_[static_cast<size_t>(c)] = !muteLocal_[static_cast<size_t>(c)];
}

void PlayScreen::handle(const KeyAction& a, double ms) {
  if (a.type != KeyAction::Press) return;  // no repeats on the instrument
  const Key k = a.key;
  if (a.fn()) {
    // fn + 1 .. 7 (F1 .. F7, FX bypass) are the App's, on every screen (v0.94.2).
    return;  // fn + F / Z / X / C: selection only (nothing to select yet)
  }
  if (k == Key::Enter && a.shift()) {
    tapTempo(ms);
    return;
  }
  switch (k) {
    case Key::K9:
    case Key::K0:
      switchPatchStep(k == Key::K9 ? -1 : 1, ms);
      return;
    case Key::Del:
      panic();
      return;
    case Key::Z:
      if (synth_ && !a.routed) synth_->setBend(-1.0f);  // v0.98.2: a routed key is already sent
      return;
    case Key::X:
      if (synth_ && !a.routed) synth_->setBend(1.0f);
      return;
    case Key::C:
      togglePorta(ms);
      return;
    case Key::N:
    case Key::M:
    case Key::V:
    case Key::B:
      if (!a.routed) pitchKey(k);
      return;
    case Key::Space:
      if (synth_ && !a.routed) synth_->setSustain(true);
      return;
    default: break;
  }
  if (a.routed && a.note < 0) return;
  startNote(k, a.ms >= 0.0 ? a.ms : ms, a.routed ? a.note : -1);
}

void PlayScreen::release(const KeyAction& a) {
  // v0.98.2: a routed release was already sent by the KeyRouter (the note
  // off, the bend back, the sustain off, the pitch pair let go).
  const size_t i = static_cast<size_t>(a.key);
  if (a.routed) {
    keyNote_[i] = -1;
    return;
  }
  router_.pitchKey(a.key, false);  // v0.96: the pairs N + M, V + B (other keys: nothing)
  if (keyNote_[i] >= 0) {
    if (synth_) synth_->noteOff(keyNote_[i]);
    keyNote_[i] = -1;
  }
  if (!synth_) return;
  if (a.key == Key::Z || a.key == Key::X) synth_->setBend(0.0f);
  if (a.key == Key::Space) synth_->setSustain(false);
}

void PlayScreen::softKey(int index, const KeyAction& a) {
  if (a.type == KeyAction::Repeat) return;
  const bool press = a.type == KeyAction::Press;
  switch (index) {
    case 0:  // VIEW (Shift + VIEW: channels in their colours)
      if (!press) return;
      if (a.shift()) {
        if (view_ == 0) overlay_ = !overlay_;  // v0.99.34: only SCOPE draws the channels
      } else {
        view_ = (view_ + 1) % 4;
        std::fill(persist_.begin(), persist_.end(), 0.0f);
        std::fill(sgram_.begin(), sgram_.end(), 0.0f);
        sgramLive_ = 0;
      }
      return;
    case 1:  // ARP
      if (!press) return;
      if (synth_) synth_->setArp(!synth_->arp());
      arpLocal_ = !arpLocal_;
      return;
    case 2:  // LATCH (toggle, SPEC 19 #69)
      if (!press) return;
      if (synth_) synth_->setLatch(!synth_->latch());
      latchLocal_ = !latchLocal_;
      return;
    case 3:  // HOLD (toggle, SPEC 19 #69)
      if (!press) return;
      if (synth_) synth_->setHold(!synth_->hold());
      holdLocal_ = !holdLocal_;
      return;
    case 4: {  // GLITCH: while pressed, or on / off (SET)
      bool on = glitch();
      if (kb_.glitchToggle) {
        if (!press) return;
        on = !on;
      } else {
        on = press;
      }
      if (synth_) synth_->setGlitchHeld(on);
      glitchLocal_ = on;
      return;
    }
    default: return;
  }
}

SoftKeys PlayScreen::softKeys() const {
  SoftKeys k{};
  k[0] = {kViewShort[view_], Icon::View, false, theme::accent};  // the view's name (SPEC 19 #71)
  k[1] = {"ARP", Icon::Arp, arp(), theme::arp};
  k[2] = {"LATCH", Icon::Latch, latch(), theme::arp};
  k[3] = {"HOLD", Icon::Hold, hold(), theme::accent};
  k[4] = {"GLITCH", Icon::Glitch, glitch(), theme::glitch};
  return k;
}

void PlayScreen::takeCapture() {
  og::DisplayTap& tap = synth_->engine().display();
  capN_ = std::min(tap.frames(), kCapture);
  float peak = 0.0f;
  for (int i = 0; i < capN_; ++i) {
    capL_[static_cast<size_t>(i)] = tap.left()[i];
    capR_[static_cast<size_t>(i)] = tap.right()[i];
    peak = std::max(peak, std::max(std::fabs(capL_[static_cast<size_t>(i)]), std::fabs(capR_[static_cast<size_t>(i)])));
    for (int c = 0; c < 3; ++c) capCh_[static_cast<size_t>(c)][static_cast<size_t>(i)] = tap.channel(c)[i];
  }
  tap.release();
  capSilent_ = peak < 1e-4f;
  capPeak_ = peak;
  fresh_ = true;
}

void PlayScreen::sgramRange() {
  // v0.98.3.1: with an Image Synth channel (the first enabled one) the height
  // covers its rows (half a row beyond the lowest and the highest), moved by
  // the lowest note sounding, so the picture fills the view as it is played;
  // otherwise 30 Hz .. 20 kHz.
  float lo = kFLo, hi = kFHi;
  bool image = false;
  const og::Patch& p = synth_->patch();
  for (int c = 0; c < og::config::kNumChannels && !image; ++c) {
    const og::ChannelPatch& ch = p.channels[static_cast<size_t>(c)];
    if (!ch.enabled || ch.mode != og::SynthMode::ImageSynth) continue;
    const og::ParamLayout& lay = *og::modeOps(ch.mode).layout;
    auto v = [&](const char* name) {
      const int i = lay.find(name);
      return i >= 0 ? ch.params[static_cast<size_t>(i)] : 0.0f;
    };
    og::ImageSynthPitch ip;
    ip.rows = og::kImageSynthRowCounts[std::clamp(static_cast<int>(v("rows")), 0, 3)];
    ip.mapping = static_cast<int>(v("mapping"));
    ip.scale = static_cast<int>(v("scale"));
    ip.lowHz = v("low_hz");
    ip.highHz = v("high_hz");
    ip.lowNote = v("low_note");
    ip.spread = v("spread");
    const double f0 = og::imageSynthRowFrequency(ip, 0), f1 = og::imageSynthRowFrequency(ip, 1);
    const double fa = og::imageSynthRowFrequency(ip, ip.rows - 2), fb = og::imageSynthRowFrequency(ip, ip.rows - 1);
    if (!(f0 > 0.0 && f1 > f0 && fb > fa)) continue;
    og::DisplayTap& tap = synth_->engine().display();
    for (int n = 0; n < 128; ++n)
      if (tap.noteSounding(n)) {
        sgramTranspose_ = static_cast<float>(std::exp2((n + ch.transpose - v("base_key")) / 12.0));
        break;
      }
    lo = static_cast<float>(f0 * std::sqrt(f0 / f1) * sgramTranspose_);
    hi = static_cast<float>(fb * std::sqrt(fb / fa) * sgramTranspose_);
    image = true;
  }
  const float nyq = static_cast<float>(synth_->engine().sampleRate() * 0.5);
  lo = std::clamp(lo, 10.0f, nyq * 0.5f);
  hi = std::clamp(hi, lo * 1.5f, nyq);
  if (image != sgramImage_ || std::fabs(std::log(lo / sgramLo_)) > 0.01f || std::fabs(std::log(hi / sgramHi_)) > 0.01f) {
    std::fill(sgram_.begin(), sgram_.end(), 0.0f);  // another height: the old columns would not match
    sgramLive_ = 0;
  }
  sgramImage_ = image;
  sgramLo_ = lo;
  sgramHi_ = hi;
}

bool PlayScreen::sgramStep() {
  // A new column on the right from the newest kSgramFft frames of the output
  // (DisplayTap's history), once per UI frame while sound comes.
  og::DisplayTap& tap = synth_->engine().display();
  const uint64_t end = tap.historyEnd();
  if (end == sgramEnd_) return false;
  const int have = static_cast<int>(std::min<uint64_t>(end, static_cast<uint64_t>(kSgramFft)));
  std::fill(sgramIn_.begin(), sgramIn_.end() - have, 0.0f);
  if (!tap.history(sgramIn_.data() + (kSgramFft - have), have, end)) return false;  // overrun: next frame
  sgramEnd_ = end;
  float peak = 0.0f;
  for (int i = kSgramFft - 2048; i < kSgramFft; ++i) peak = std::max(peak, std::fabs(sgramIn_[static_cast<size_t>(i)]));
  const bool silent = peak < 1e-4f;
  sgramRange();
  for (int y = 0; y < sgramH_; ++y) {
    float* row = &sgram_[static_cast<size_t>(y * sgramW_)];
    std::copy(row + 1, row + sgramW_, row);
    row[sgramW_ - 1] = 0.0f;
  }
  sgramLive_ = silent ? std::max(0, sgramLive_ - 1) : sgramW_;
  if (silent) return true;
  for (int i = 0; i < kSgramFft; ++i) {
    sgramRe_[static_cast<size_t>(i)] = sgramWin_[static_cast<size_t>(i)] * sgramIn_[static_cast<size_t>(i)];
    sgramIm_[static_cast<size_t>(i)] = 0.0;
  }
  og::fft(sgramRe_.data(), sgramIm_.data(), kSgramFft, false);
  const double binHz = synth_->engine().sampleRate() / kSgramFft;
  auto mag = [&](double b) {  // linear between the bins (a band narrower than a bin)
    b = std::clamp(b, 0.0, kSgramFft / 2.0 - 1.0);
    const int i = static_cast<int>(b);
    const double t = b - i;
    auto m = [&](int k) {
      return std::sqrt(sgramRe_[static_cast<size_t>(k)] * sgramRe_[static_cast<size_t>(k)] +
                       sgramIm_[static_cast<size_t>(k)] * sgramIm_[static_cast<size_t>(k)]);
    };
    return m(i) * (1.0 - t) + m(i + 1) * t;
  };
  const double ratio = std::log(static_cast<double>(sgramHi_) / sgramLo_);
  for (int k = 0; k < sgramH_; ++k) {  // k = 0: the bottom row
    const double f0 = sgramLo_ * std::exp(ratio * k / sgramH_), f1 = sgramLo_ * std::exp(ratio * (k + 1) / sgramH_);
    const int b0 = static_cast<int>(std::ceil(f0 / binHz)), b1 = static_cast<int>(std::floor(f1 / binHz));
    double m = 0.0;
    if (b1 - b0 >= 1) {
      for (int b = b0; b <= b1 && b < kSgramFft / 2; ++b) m = std::max(m, mag(b));
    } else {
      m = mag(0.5 * (f0 + f1) / binHz);
    }
    const float db = toDb(static_cast<float>(2.0 * m / sgramWinSum_));
    sgram_[static_cast<size_t>((sgramH_ - 1 - k) * sgramW_ + sgramW_ - 1)] = std::clamp(1.0f + db / kSgramDbRange, 0.0f, 1.0f);
  }
  return true;
}

bool PlayScreen::update(double ms) {
  bool dirty = false;
  if (!message_.empty() && ms >= messageUntil_) {
    message_.clear();
    dirty = true;
  }
  if (!portaNotice_.empty() && ms > portaNoticeUntil_) {
    portaNotice_.clear();
    dirty = true;
  }
  if (!synth_) return dirty;
  og::DisplayTap& tap = synth_->engine().display();
  const bool wasSilent = capSilent_;
  if (tap.ready()) takeCapture();
  if (view_ == 3) {
    // v0.98.3.1: the spectrogram reads the output's history, not a capture.
    if (sgramStep() && sgramLive_ > 0) dirty = true;
  } else {
    // Spectrum: 2048 frames (finer low end); the others 1024.
    tap.request(view_ == 2 ? kCapture : 1024, view_ == 0);
    if (fresh_ && (!capSilent_ || !wasSilent)) dirty = true;
  }
  if (view_ == 1) {
    // Persistence fades whether or not a capture came.
    bool any = false;
    for (float& v : persist_) {
      if (v > 0.0f) {
        v = v < 0.02f ? 0.0f : v * 0.75f;
        any = true;
      }
    }
    if (any) dirty = true;
  }
  const double dt = std::max(1.0, ms - lastUpdate_);
  lastUpdate_ = ms;
  const float decay = static_cast<float>(std::pow(0.5, dt / 150.0));  // meters: half every 150 ms
  for (int c = 0; c < 3; ++c) {
    const float p = tap.takeChannelPeak(c);
    float& m = meter_[static_cast<size_t>(c)];
    const float nm = std::max(p, m * decay);
    if (std::fabs(nm - m) > 1e-5f) dirty = true;
    m = nm < 1e-5f ? 0.0f : nm;
  }
  // The right column follows the voices, the STEP position and the held notes.
  const int voices = synth_->engine().activeVoices();
  uint64_t notes = 1469598103934665603ull;
  for (int n = 0; n < 128; ++n)
    if (tap.noteSounding(n)) notes = (notes ^ static_cast<uint64_t>(n + 1)) * 1099511628211ull;
  const int step = tap.stepPosition();
  uint64_t ov = 1469598103934665603ull;
  {
    const Synth::TapeView tv = synth_->tapeView();
    ov = (ov ^ static_cast<uint64_t>(synth_->portaMode())) * 1099511628211ull;
    ov = (ov ^ static_cast<uint64_t>(tv.phase)) * 1099511628211ull;
    ov = (ov ^ static_cast<uint64_t>(std::lround(tv.speed * 100.0f) + 1000)) * 1099511628211ull;
    const og::LooperView lv = synth_->looperView();
    ov = (ov ^ static_cast<uint64_t>(lv.state)) * 1099511628211ull;
    if (lv.state != og::LooperState::Empty) {
      ov = (ov ^ static_cast<uint64_t>(lv.muted ? 1 : 0)) * 1099511628211ull;
      ov = (ov ^ static_cast<uint64_t>(lv.currentBar)) * 1099511628211ull;
      ov = (ov ^ static_cast<uint64_t>(lv.countIn)) * 1099511628211ull;
      ov = (ov ^ static_cast<uint64_t>(lv.bars)) * 1099511628211ull;
      ov = (ov ^ static_cast<uint64_t>(std::lround(lv.progress * 200.0f))) * 1099511628211ull;
      ov = (ov ^ static_cast<uint64_t>(std::lround(lv.loopSeconds * 10.0))) * 1099511628211ull;
    }
  }
  if (voices != lastVoices_ || notes != lastNotes_ || step != lastStep_ || ov != lastOverlayHash_) dirty = true;
  lastVoices_ = voices;
  lastNotes_ = notes;
  lastStep_ = step;
  lastOverlayHash_ = ov;
  synth_->collect();
  return dirty;
}

void PlayScreen::spectrumColumns(int count, float fLo, float fHi, std::vector<float>& out) {
  // Hann window, FFT of the mix, magnitude normalised so a full-scale sine
  // reads 0 dB; each column takes the loudest bin of its band (or the bin at
  // its centre where the band is narrower than a bin).
  const int n = std::min(capN_, kCapture);
  out.assign(static_cast<size_t>(count), -200.0f);
  if (n < 64) return;
  int size = 1;
  while (size * 2 <= n) size *= 2;
  std::vector<double> re(static_cast<size_t>(size)), im(static_cast<size_t>(size), 0.0);
  double wsum = 0.0;
  for (int i = 0; i < size; ++i) {
    const double w = 0.5 - 0.5 * std::cos(2.0 * 3.14159265358979 * i / (size - 1));
    re[static_cast<size_t>(i)] = w * 0.5 * (capL_[static_cast<size_t>(i)] + capR_[static_cast<size_t>(i)]);
    wsum += w;
  }
  og::fft(re.data(), im.data(), size, false);
  const double sr = synth_->engine().sampleRate();
  const double binHz = sr / size;
  auto mag = [&](int b) {
    b = std::clamp(b, 0, size / 2);
    const double m = std::sqrt(re[static_cast<size_t>(b)] * re[static_cast<size_t>(b)] +
                               im[static_cast<size_t>(b)] * im[static_cast<size_t>(b)]);
    return static_cast<float>(2.0 * m / wsum);
  };
  const double ratio = std::log(static_cast<double>(fHi) / fLo);
  for (int x = 0; x < count; ++x) {
    const double f0 = fLo * std::exp(ratio * x / count), f1 = fLo * std::exp(ratio * (x + 1) / count);
    const int b0 = static_cast<int>(std::floor(f0 / binHz)), b1 = static_cast<int>(std::ceil(f1 / binHz));
    float m = 0.0f;
    if (b1 - b0 <= 1) {
      m = mag(static_cast<int>(std::lround(0.5 * (f0 + f1) / binHz)));
    } else {
      for (int b = b0; b < b1; ++b) m = std::max(m, mag(b));
    }
    out[static_cast<size_t>(x)] = toDb(m);
  }
}

void PlayScreen::drawScope(Canvas& c, const Rect& p) {
  const float cy = static_cast<float>(p.y) + static_cast<float>(p.h) * 0.5f;
  const float half = static_cast<float>(p.h) * 0.5f - 1.0f;
  c.hline(p.x, p.right() - 1, static_cast<int>(cy), theme::accentLine);
  if (capSilent_ || capN_ == 0) {
    const char* t = "- silent -";
    const int w = fonts_.width(Face::Mono, theme::kSmall, t);
    fonts_.draw(c, Face::Mono, theme::kSmall, p.x + (p.w - w) / 2, static_cast<int>(cy) - 3, t, theme::text3);
    return;
  }
  const int span = std::min(capN_, 640);  // about 13 ms at 48 kHz
  // Scaled to fit (x1 .. x8): the meters show the level.
  const float gain = std::clamp(0.85f / std::max(capPeak_, 1e-6f), 1.0f, 8.0f);
  auto trace = [&](const float* a, const float* b, Color col, bool glow) {
    float px = 0.0f, py = 0.0f;
    for (int x = 0; x < p.w; ++x) {
      const int i = x * span / p.w;
      const float s = b ? 0.5f * (a[i] + b[i]) : a[i];
      const float y = cy - std::clamp(s * gain, -1.0f, 1.0f) * half;
      const float fx = static_cast<float>(p.x + x);
      if (x > 0) {
        if (glow) c.line(px, py, fx, y, col, 0.25f, 3.0f);
        c.line(px, py, fx, y, col);
      }
      px = fx;
      py = y;
    }
  };
  if (overlay_) {
    for (int ch = 0; ch < 3; ++ch) {
      if (synth_ && !synth_->patch().channels[static_cast<size_t>(ch)].enabled) continue;  // unused channel
      trace(capCh_[static_cast<size_t>(ch)].data(), nullptr, channelColor(ch), false);
    }
  } else {
    trace(capL_.data(), capR_.data(), theme::accentLight, true);
  }
  shownGain_ = gain;
}

void PlayScreen::drawStereo(Canvas& c, const Rect& p) {
  // Lissajous: mid up, side across; points fade over a few frames.
  const float cx = static_cast<float>(p.x) + static_cast<float>(p.w) * 0.5f;
  const float cy = static_cast<float>(p.y) + static_cast<float>(p.h) * 0.5f;
  const float r = static_cast<float>(p.h) * 0.5f - 1.0f;
  c.hline(p.x + p.w / 2 - p.h / 2, p.x + p.w / 2 + p.h / 2, static_cast<int>(cy), theme::accentLine);
  c.vline(static_cast<int>(cx), p.y, p.bottom() - 1, theme::accentLine);
  const float gain = std::clamp(0.45f / std::max(capPeak_, 1e-6f), 1.0f, 8.0f);  // fit (x1 .. x8)
  if (!capSilent_) shownGain_ = gain;
  if (fresh_ && !capSilent_) {
    for (int i = 0; i < capN_; ++i) {
      const float l = capL_[static_cast<size_t>(i)], rr = capR_[static_cast<size_t>(i)];
      const float x = cx + std::clamp((l - rr) * gain, -1.0f, 1.0f) * r;
      const float y = cy - std::clamp((l + rr) * gain, -1.0f, 1.0f) * r;
      const int ix = static_cast<int>(x) - p.x, iy = static_cast<int>(y) - p.y;
      if (ix < 0 || iy < 0 || ix >= p.w || iy >= p.h) continue;
      float& v = persist_[static_cast<size_t>(iy * p.w + ix)];
      v = std::min(1.0f, v + 0.35f);
    }
  }
  for (int y = 0; y < p.h; ++y)
    for (int x = 0; x < p.w; ++x) {
      const float v = persist_[static_cast<size_t>(y * p.w + x)];
      if (v > 0.0f) c.blend(p.x + x, p.y + y, theme::accentLight, v);
    }
}

void PlayScreen::drawSpectrum(Canvas& c, const Rect& p) {
  // Log frequency across (30 Hz .. 20 kHz), dB up (-90 .. 0 dBFS).
  for (float f : {100.0f, 1000.0f, 10000.0f}) {
    const int x = p.x + static_cast<int>(static_cast<float>(p.w) * std::log(f / kFLo) / std::log(kFHi / kFLo));
    c.vline(x, p.y, p.bottom() - 1, theme::accentLine);
    const char* lab = f < 500.0f ? "100" : f < 5000.0f ? "1k" : "10k";
    fonts_.draw(c, Face::Mono, theme::kTiny, x + 2, p.y + 6, lab, theme::text3);
  }
  if (capSilent_ || capN_ == 0) return;
  std::vector<float> col;
  spectrumColumns(p.w, kFLo, kFHi, col);
  float px = 0.0f, py = 0.0f;
  for (int x = 0; x < p.w; ++x) {
    const float t = std::clamp(1.0f + col[static_cast<size_t>(x)] / kDbRange, 0.0f, 1.0f);
    const float y = static_cast<float>(p.bottom() - 1) - t * static_cast<float>(p.h - 1);
    c.vline(p.x + x, static_cast<int>(y), p.bottom() - 1, theme::accent, 0.18f);
    const float fx = static_cast<float>(p.x + x);
    if (x > 0) c.line(px, py, fx, y, theme::accentLight);
    px = fx;
    py = y;
  }
}

void PlayScreen::drawSpectrogram(Canvas& c, const Rect& p) {
  for (int y = 0; y < std::min(p.h, sgramH_); ++y)
    for (int x = 0; x < std::min(p.w, sgramW_); ++x) {
      const float v = sgram_[static_cast<size_t>(y * sgramW_ + x)];
      if (v <= 0.0f) continue;
      const Color col = v < 0.6f ? mix(theme::accentBg, theme::accent, v / 0.6f)
                                 : mix(theme::accent, theme::accentPale, (v - 0.6f) / 0.4f);
      c.blend(p.x + x, p.y + y, col, std::min(1.0f, v * 2.0f));
    }
}

void PlayScreen::drawView(Canvas& c, const Rect& v) {
  // The view (UI_SPEC 6.1): name top left, scale top right, keyboard bottom left.
  c.fillRound(v, 4, theme::accentBg2);
  c.strokeRound(v, 4, theme::accentLine);
  fonts_.draw(c, Face::MonoBold, theme::kTiny, v.x + 5, v.y + 9, kViewNames[view_], theme::text3);
  if (overlay_ && view_ == 0) {
    const int w = fonts_.width(Face::MonoBold, theme::kTiny, kViewNames[view_]);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, v.x + 9 + w, v.y + 9, "A B C", theme::text3);
  }
  shownGain_ = 1.0f;
  c.setClip(kPlot);
  switch (view_) {
    case 0: drawScope(c, kPlot); break;
    case 1: drawStereo(c, kPlot); break;
    case 2: drawSpectrum(c, kPlot); break;
    default: drawSpectrogram(c, kPlot); break;
  }
  c.setClip(kBody);
  if (view_ <= 1 && shownGain_ > 1.04f) {  // AUTO x3.2 (not for the spectra, not at x1)
    char buf[24];
    std::snprintf(buf, sizeof buf, "AUTO ×%.1f", static_cast<double>(shownGain_));
    const int w = fonts_.width(Face::Mono, theme::kTiny, buf);
    fonts_.draw(c, Face::Mono, theme::kTiny, v.right() - w - 5, v.y + 9, buf, theme::text3);
  }
  if (view_ == 3) {  // v0.98.3.1: the height's range (Image Synth: its rows)
    auto hz = [](float f, char* out, size_t n) {
      if (f < 1000.0f)
        std::snprintf(out, n, "%d", static_cast<int>(std::lround(f)));
      else
        std::snprintf(out, n, "%.1fk", static_cast<double>(f) / 1000.0);
    };
    char a[16], b[16], buf[48];
    hz(sgramLo_, a, sizeof a);
    hz(sgramHi_, b, sizeof b);
    std::snprintf(buf, sizeof buf, "%s%s–%s Hz", sgramImage_ ? "IMG " : "", a, b);
    const int w = fonts_.width(Face::Mono, theme::kTiny, buf);
    fonts_.draw(c, Face::Mono, theme::kTiny, v.right() - w - 5, v.y + 9, buf, theme::text3);
  }
  // v0.98.5: the Tape Stop's speed while it works (stopping, stopped,
  // starting), over the bottom of the picture.
  if (synth_) {
    const Synth::TapeView tv = synth_->tapeView();
    if (tv.phase != Synth::TapeView::Idle) {
      const Rect m{v.x + 4, v.bottom() - 25, v.w - 8, 12};
      c.fillRound(m, 2, theme::bg, 0.85f);
      c.strokeRound(m, 2, theme::arp);
      const char* label = tv.phase == Synth::TapeView::Tilt       ? "TILT ▼"  // v0.98.7
                          : tv.phase == Synth::TapeView::Stopped    ? "TAPE ■"
                          : tv.phase == Synth::TapeView::Starting ? "TAPE ▲"
                                                                  : "TAPE ▼";
      const int lw = fonts_.draw(c, Face::MonoBold, theme::kTiny, m.x + 3, m.y + 9, label, theme::arp);
      char sb[16];
      std::snprintf(sb, sizeof sb, "%.2f×", tv.speed);
      const int vw = fonts_.width(Face::MonoBold, theme::kTiny, sb);
      fonts_.draw(c, Face::MonoBold, theme::kTiny, m.right() - 3 - vw, m.y + 9, sb, theme::text);
      // Ten cells, lit up to the speed (backwards: GLITCH's colour).
      const int bx = m.x + 3 + lw + 5, bw = m.right() - 3 - vw - 5 - bx;
      constexpr int kCells = 10;
      const int cw = bw / kCells;
      const float a = std::min(1.0f, std::fabs(tv.speed));
      for (int i = 0; i < kCells; ++i) {
        const Rect cell{bx + i * cw, m.y + 3, cw - 1, 6};
        const float lit = std::clamp(a * kCells - static_cast<float>(i), 0.0f, 1.0f);
        c.fillRect(cell, theme::line2);
        if (lit > 0.0f) c.fillRect(cell, tv.speed < 0.0f ? theme::glitch : theme::arp, lit);
      }
    }
    // v0.98.9: the looper's bar (stacked above the Tape Stop bar while both show).
    const og::LooperView lv = synth_->looperView();
    if (lv.state != og::LooperState::Empty) {
      const int ly = v.bottom() - 25 - (tv.phase != Synth::TapeView::Idle ? 14 : 0);
      const Rect m{v.x + 4, ly, v.w - 8, 12};
      const Color col = lv.muted                              ? theme::text3
                        : lv.state == og::LooperState::Rec     ? theme::accent
                        : lv.state == og::LooperState::Play    ? theme::chB
                        : lv.state == og::LooperState::Waiting || lv.state == og::LooperState::CountIn ||
                                  lv.state == og::LooperState::Overdub
                            ? theme::arp
                            : theme::text3;
      c.fillRound(m, 2, theme::bg, 0.88f);
      c.strokeRound(m, 2, col);
      char lbuf[24];
      const char* label = "■ STOP";
      if (lv.state == og::LooperState::CountIn) {
        std::snprintf(lbuf, sizeof lbuf, "● COUNT %d", std::max(1, lv.countIn));
        label = lbuf;
      } else if (lv.muted) {
        label = "▶ MUTE";
      } else if (lv.state == og::LooperState::Waiting) {
        const auto wf = static_cast<og::Looper::WaitFor>(lv.waitFor);  // v0.98.9.3 (P3)
        label = wf == og::Looper::WaitFor::Beat   ? "● NEXT BEAT"
                : wf == og::Looper::WaitFor::Note ? "● WAIT"
                                                  : "● NEXT BAR";
      } else if (lv.state == og::LooperState::Rec) {
        label = "● REC";
      } else if (lv.state == og::LooperState::Play) {
        label = "▶ LOOP";
      } else if (lv.state == og::LooperState::Overdub) {
        label = "●+ DUB";
      }
      const int lw = fonts_.draw(c, Face::MonoBold, theme::kTiny, m.x + 3, m.y + 9, label, col);
      const double curBpm = tempo();
      const bool freeUnq = lv.bars == 0 && synth_->looperSettings().quantize == og::LooperQuantize::Off;
      const bool preRec = lv.state == og::LooperState::Waiting || lv.state == og::LooperState::CountIn;
      const bool diff = !preRec && !freeUnq && std::fabs(curBpm - lv.recTempo) >= 0.5;
      char rb[32];
      if (preRec) {
        if (lv.bars > 0) std::snprintf(rb, sizeof rb, "0/%d", lv.bars);
        else std::snprintf(rb, sizeof rb, "0.0s");
      } else if (lv.bars > 0) {
        if (diff) std::snprintf(rb, sizeof rb, "%d/%d ≠%.0f", lv.currentBar, lv.bars, lv.recTempo);
        else std::snprintf(rb, sizeof rb, "%d/%d", lv.currentBar, lv.bars);
      } else {
        if (diff) std::snprintf(rb, sizeof rb, "%.1fs ≠%.0f", lv.loopSeconds, lv.recTempo);
        else std::snprintf(rb, sizeof rb, "%.1fs", lv.loopSeconds);
      }
      const int vw = fonts_.width(Face::MonoBold, theme::kTiny, rb);
      fonts_.draw(c, Face::MonoBold, theme::kTiny, m.right() - 3 - vw, m.y + 9, rb, diff ? theme::arp : theme::text);

      const int bx = m.x + 3 + lw + 5;
      const int bw = std::max(8, m.right() - 3 - vw - 5 - bx);
      const int segs = lv.state == og::LooperState::CountIn ? 4 : std::clamp(lv.bars > 0 ? lv.bars : 1, 1, 8);
      const int gap = segs > 1 ? 1 : 0;
      for (int s = 0; s < segs; ++s) {
        const int sx0 = bx + s * bw / segs;
        const int sx1 = bx + (s + 1) * bw / segs - (s + 1 < segs ? gap : 0);
        const int sw = std::max(1, sx1 - sx0);
        const Rect cell{sx0, m.y + 3, sw, 6};
        c.fillRect(cell, theme::line2);
        const float segStart = static_cast<float>(s) / static_cast<float>(segs);
        const float segEnd = static_cast<float>(s + 1) / static_cast<float>(segs);
        if (lv.progress > segStart) {
          const float u = std::clamp((lv.progress - segStart) / (segEnd - segStart), 0.0f, 1.0f);
          const int fw = std::max(1, static_cast<int>(std::lround(u * sw)));
          c.fillRect({cell.x, cell.y, fw, cell.h}, col, lv.muted ? 0.45f : 0.90f);
          if (lv.progress < segEnd && !lv.muted && lv.state != og::LooperState::Stop)
            c.fillRect({cell.x + std::max(0, fw - 1), cell.y, 1, cell.h}, theme::highlight);
        }
      }
    }
  }
  // Keyboard: layout, octave / transpose, range.
  char buf[96];
  const std::string lo = noteName(lowestNote()), hi = noteName(highestNote());
  if (transpose())
    std::snprintf(buf, sizeof buf, "OCT %d · TRN %+d · %s–%s", octave(), transpose(), lo.c_str(), hi.c_str());
  else
    std::snprintf(buf, sizeof buf, "OCT %d · %s–%s", octave(), lo.c_str(), hi.c_str());
  // v0.98.4: scale lock and chord mode before it, in the PERF colour (fn+K / fn+L).
  int x = v.x + 5;
  if (synth_) {
    const og::KeySettings& k = synth_->keySettings();
    if (k.lock != og::ScaleLock::Off || k.chord != og::ChordMode::Off) {
      static const char* const kNotes[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
      std::string pre;
      if (k.lock != og::ScaleLock::Off)
        pre = std::string(kNotes[k.root]) + " " + og::scaleAt(k.scale).abbr + "·" + og::scaleLockName(k.lock);
      if (k.chord != og::ChordMode::Off) {
        char cb[24];
        if (k.chord == og::ChordMode::Diatonic)
          std::snprintf(cb, sizeof cb, "CHD DIA%d", k.notes);
        else if (k.chord == og::ChordMode::Fixed)
          std::snprintf(cb, sizeof cb, "CHD %s", og::chordTypeName(k.type));
        else
          std::snprintf(cb, sizeof cb, "CHD MEM");
        pre += (pre.empty() ? "" : " ") + std::string(cb);
        const int size = og::chordSize(k), voices = synth_->voiceCount();
        if (size > voices) pre += "→" + std::to_string(voices);  // the top notes are left out (SPEC 10.4)
      }
      pre += " · ";
      x += fonts_.draw(c, Face::MonoBold, theme::kTiny, x, v.bottom() - 4, pre, theme::arp);
    }
  }
  fonts_.draw(c, Face::Mono, theme::kTiny, x, v.bottom() - 4, buf, theme::text3);
  if (!message_.empty()) {
    drawToast(c, fonts_, message_, theme::accent, v, v.bottom() - 16);
  }
}

std::string PlayScreen::chordOf(const std::vector<int>& notes) {
  if (notes.empty()) return "";
  unsigned classes = 0;
  for (int n : notes) classes |= 1u << (n % 12);
  int count = 0;
  for (int k = 0; k < 12; ++k) count += (classes >> k) & 1u;
  if (count < 3) return "";
  // The bass as the root first, then each other pitch class (an inversion:
  // "C/E"); the first that og::chordName recognises.
  const int bass = *std::min_element(notes.begin(), notes.end());
  std::vector<int> roots{bass % 12};
  for (int k = 0; k < 12; ++k)
    if (((classes >> k) & 1u) && k != bass % 12) roots.push_back(k);
  static const char* const kNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  for (int r : roots) {
    char buf[24];
    og::chordName(r, notes.data(), static_cast<int>(notes.size()), buf, sizeof buf);
    const std::string name = buf;
    if (name.find("\xC2\xB7") != std::string::npos) continue;  // "C·3": not recognised
    return r == bass % 12 ? name : name + "/" + kNames[bass % 12];
  }
  return "";
}

std::vector<std::string> PlayScreen::noteRows(const std::vector<int>& notes, int width, int maxLines) {
  // Spaced names, the octave only where it changes (and at the start of a
  // line): `C4 E G B D5 F A`. When the last line allowed is full, the notes
  // left are counted at its end (`+2`).
  auto pitch = [](int n) {
    std::string s = noteName(n);
    while (!s.empty() && (std::isdigit(static_cast<unsigned char>(s.back())) || s.back() == '-')) s.pop_back();
    return s;
  };
  auto join = [](const std::vector<std::string>& t) {
    std::string s;
    for (const std::string& x : t) s += (s.empty() ? "" : " ") + x;
    return s;
  };
  auto fits = [&](const std::string& s) { return fonts_.width(Face::Mono, theme::kTiny, s) <= width; };
  std::vector<std::string> lines, cur;
  int lastOct = -100;
  for (size_t i = 0; i < notes.size(); ++i) {
    const int oct = notes[i] / 12 - 1;
    std::vector<std::string> next = cur;
    next.push_back(pitch(notes[i]) + (oct != lastOct ? std::to_string(oct) : ""));
    if (fits(join(next))) {
      cur = next;
      lastOct = oct;
      continue;
    }
    if (static_cast<int>(lines.size()) + 1 < maxLines && !cur.empty()) {  // a new line
      lines.push_back(join(cur));
      cur = {pitch(notes[i]) + std::to_string(oct)};
      lastOct = oct;
      continue;
    }
    int left = static_cast<int>(notes.size() - i);  // the last line: `+k`
    while (!cur.empty() && !fits(join(cur) + " +" + std::to_string(left))) {
      cur.pop_back();
      ++left;
    }
    cur.push_back("+" + std::to_string(left));
    break;
  }
  if (!cur.empty()) lines.push_back(join(cur));
  return lines;
}

std::string PlayScreen::channelValue(int ch) const {
  // One telling value per mode on the right column (UI_SPEC 6.1).
  const og::ChannelPatch& cp = synth_->patch().channels[static_cast<size_t>(ch)];
  const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
  if (cp.mode == og::SynthMode::Vector) {  // v0.96.1: where on the plane (X Y, as set)
    char xy[32];
    std::snprintf(xy, sizeof xy, "%+.1f %+.1f", static_cast<double>(cp.params[static_cast<size_t>(lay.find("x"))]),
                  static_cast<double>(cp.params[static_cast<size_t>(lay.find("y"))]));
    return xy;
  }
  if (cp.mode == og::SynthMode::Modal) {  // v0.96.3: where it is picked up
    char b[32];
    std::snprintf(b, sizeof b, "POS %.2f", static_cast<double>(cp.params[static_cast<size_t>(lay.find("position"))]));
    return b;
  }
  if (cp.mode == og::SynthMode::West) {  // v0.96.2: the fold
    char b[32];
    std::snprintf(b, sizeof b, "FOLD %.2f", static_cast<double>(cp.params[static_cast<size_t>(lay.find("fold"))]));
    return b;
  }
  struct Pick {
    const char* key;
    const char* label;
  };
  // By SynthMode; "": shown above. v0.99.29 (R8): one for every mode (the
  // VOCODER read past the table's end).
  static constexpr Pick kPick[] = {
      {"main_wave", ""}, {"algorithm", "ALG"}, {"position", "POS"}, {"morph", "MRPH"}, {"density", "DENS"},
      {"speed", "SPD"},  {"age", "AGE"},       {"position", "POS"}, {"vowel", "VWL"},  {"", ""},
      {"", ""},          {"", ""},             {"bands", "BANDS"}, {"bright", "BRT"}};
  static_assert(std::size(kPick) == static_cast<size_t>(og::kSynthModeCount), "PLAY's value for a new mode");
  const Pick& p = kPick[static_cast<size_t>(cp.mode)];
  const int i = p.key[0] ? lay.find(p.key) : -1;
  if (i < 0) return "";
  const og::ParamDesc& d = lay.params[i];
  const float v = cp.params[static_cast<size_t>(i)];
  char buf[32];
  if (cp.mode == og::SynthMode::FM) {
    std::snprintf(buf, sizeof buf, "ALG %02d", static_cast<int>(v) + 1);
  } else if (d.kind == og::ParamKind::Enum) {
    return (p.label[0] ? std::string(p.label) + " " : std::string()) + og::formatParam(d, v);
  } else {
    const float range = d.max - d.min;
    std::snprintf(buf, sizeof buf, range <= 1.0001f ? "%s %.0f" : range <= 20.0f ? "%s %.1f" : "%s %.0f", p.label,
                  static_cast<double>(range <= 1.0001f ? v * 100.0f : v));
  }
  return buf;
}

std::string PlayScreen::imuTarget(int axis) const {
  // The matrix destination of IMU X / Y, named for the screen ("CUTOFF A").
  if (!synth_) return "";
  const og::Patch& p = synth_->patch();
  const og::ModSource src = axis == 0 ? og::ModSource::ImuTiltX : og::ModSource::ImuTiltY;
  for (const og::ModSlot& s : p.matrix) {
    if (s.source != src || s.dest == og::ModDest::None) continue;
    const og::ModDestInfo& info = og::modDestInfo(s.dest);
    std::string name;
    if (info.channel >= 0 && info.target >= 0) {
      const og::ChannelPatch& cp = p.channels[static_cast<size_t>(info.channel)];
      const og::ParamLayout* lay = nullptr;
      if (info.param == og::ChannelParam::ModeTarget) lay = og::modeOps(cp.mode).layout;
      if (info.param == og::ChannelParam::Slot1Target) lay = og::procOps(cp.slots[0].type).layout;
      if (info.param == og::ChannelParam::Slot2Target) lay = og::procOps(cp.slots[1].type).layout;
      const int idx = lay ? (info.param == og::ChannelParam::ModeTarget ? lay->target(info.target, cp.params.data()) : lay->targets[static_cast<size_t>(info.target)]) : -1;
      if (idx >= 0) name = og::paramLabel(lay->params[idx]) + " " + static_cast<char>('A' + info.channel);
    }
    if (name.empty()) {
      name = info.name;
      for (char& ch : name) ch = ch == '_' ? ' ' : static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    return name;
  }
  return "";
}

void PlayScreen::drawRight(Canvas& c) {
  // The right column (UI_SPEC 6.1): channels, voices, ARP box, IMU / PAD.
  const Rect r = kRight;
  int y = r.y;
  // 1. Channels: a dot lit by the level, letter, mode, one value.
  for (int ch = 0; ch < 3; ++ch) {
    const Color col = channelColor(ch);
    const bool m = muted(ch);
    const og::ChannelPatch* cp = synth_ ? &synth_->patch().channels[static_cast<size_t>(ch)] : nullptr;
    const bool on = cp && cp->enabled;
    const Rect dot{r.x + 1, y + 2, 7, 7};
    const float t = std::clamp((toDb(meter_[static_cast<size_t>(ch)]) + 48.0f) / 48.0f, 0.0f, 1.0f);
    if (m) {
      c.strokeRound(dot, 3, theme::text3);
    } else {
      if (t > 0.2f) c.glow(dot, 3, col, 2, 0.45f * t);
      c.fillRound(dot, 3, mix(mix(theme::bg, col, theme::dotDimMix), col, t));
    }
    const char name[2] = {static_cast<char>('A' + ch), 0};
    fonts_.draw(c, Face::MonoBold, theme::kSmall, r.x + 12, y + 9, name, m ? theme::text3 : col);
    fonts_.draw(c, Face::Mono, theme::kTiny, r.x + 22, y + 9, on ? modeShortName(cp->mode) : "--",
                m || !on ? theme::text3 : theme::text2);
    if (on) {
      const std::string v = channelValue(ch);
      const int w = fonts_.width(Face::Mono, theme::kTiny, v);
      fonts_.draw(c, Face::Mono, theme::kTiny, r.right() - w - 1, y + 9, v, theme::text3);
    }
    y += 11;
  }
  y += 3;
  // 2. Voices: 16 cells, lit as many as sound; cells beyond the limit are left out.
  const int maxV = synth_ ? std::clamp(synth_->voiceCount(), 1, 16) : 16;
  const int act = synth_ ? std::min(synth_->engine().activeVoices(), maxV) : 0;
  for (int i = 0; i < maxV; ++i) c.fillRect({r.x + i * 6, y, 5, 7}, i < act ? theme::accent : theme::cellOff);
  y += 7 + 4;
  // 3. ARP box (v0.94.2, SPEC 19 #80). Line 1: the chip (`ARP·L` with
  // LATCH), the pattern (STEP with its slot), the rate and the swing; narrow:
  // without separators. Then the STEP cells, then the notes (at most 8):
  // spaced, the octave only where it changes (`C4 E G B D5 F A`); two lines
  // when one is not enough and the column has the room, the rest as `+2`.
  // Nothing is drawn outside the box.
  const bool arpOn = arp();
  const bool stepRow = arpOn && synth_ && synth_->arpSettings().pattern == og::ArpPattern::Step;
  const std::string chip = arpOn ? (latch() ? "ARP·L" : "ARP") : "ARP OFF";
  const int chipW = fonts_.width(Face::MonoBold, theme::kTiny, chip) + 6;
  const int room = r.w - 4 - (3 + chipW + 4);  // right of the chip, inside the box
  std::string info;
  if (arpOn && synth_) {
    const og::ArpSettings& as = synth_->arpSettings();
    std::string pat = arpPatternName(as.pattern);
    if (stepRow) pat += " " + std::to_string(synth_->patternSlot() + 1);
    const int sw = as.swing - 50;  // screen swing -50 .. +50 (SPEC 19 #71), 0 left out
    const std::string sign = sw > 0 ? "+" : "";
    info = pat + " · " + arpRateName(as.rate) + (sw != 0 ? " · SW " + sign + std::to_string(sw) : "");
    if (fonts_.width(Face::Mono, theme::kTiny, info) > room)
      info = pat + " " + arpRateName(as.rate) + (sw != 0 ? " SW" + sign + std::to_string(sw) : "");
    while (info.size() > 1 && fonts_.width(Face::Mono, theme::kTiny, info) > room) info.pop_back();  // never outside
  }
  // v0.98.8.5 (the author chose mockup B): the notes sounding are shown with
  // ARP off too (keys, MIDI, LATCH, HOLD), and with 3 or more pitch classes
  // the chord's name on the right of the first line.
  std::vector<int> held;
  if (synth_) {
    for (int n = 0; n < 128 && held.size() < 8; ++n)
      if (synth_->engine().display().noteSounding(n)) held.push_back(n);
  }
  const std::string chord = arpOn ? std::string() : chordOf(held);
  // Two note lines only where the IMU / PAD block still ends on the column's bottom.
  const int fixedH = 4 + 10 + (stepRow ? 10 : 0) + 2;
  const int maxLines = y + fixedH + 20 + 4 + 24 <= r.bottom() + 1 ? 2 : 1;
  const std::vector<std::string> noteLines = noteRows(held, r.w - 8, maxLines);
  const int boxH = fixedH + static_cast<int>(noteLines.size()) * 10;
  const Rect box{r.x, y, r.w, boxH};
  c.fillRound(box, 3, arpOn ? theme::arpBg : theme::surface);
  c.strokeRound(box, 3, arpOn ? theme::arp : theme::line2);
  int ly = y + 3;
  {
    const Rect cr{box.x + 3, ly, chipW, 9};
    if (arpOn) {
      c.fillRound(cr, 2, theme::arp);
      fonts_.draw(c, Face::MonoBold, theme::kTiny, cr.x + 3, cr.y + 7, chip, theme::arpTextOn);
    } else {
      c.strokeRound(cr, 2, theme::text3);
      fonts_.draw(c, Face::MonoBold, theme::kTiny, cr.x + 3, cr.y + 7, chip, theme::text3);
    }
    if (!info.empty()) fonts_.draw(c, Face::Mono, theme::kTiny, cr.right() + 4, cr.y + 7, info, theme::arp);
    if (!chord.empty())
      fonts_.draw(c, Face::MonoBold, theme::kTiny, box.right() - 4 - fonts_.width(Face::MonoBold, theme::kTiny, chord), cr.y + 7, chord,
                  theme::text);
    ly += 10;
  }
  if (stepRow) {
    const og::StepPattern& sp = synth_->stepPattern();
    const int pos = synth_->engine().display().stepPosition();
    for (int i = 0; i < sp.length && i < 16; ++i) {
      const Rect cell{box.x + 4 + i * 6, ly + 1, 5, 7};
      const bool onStep = sp.steps[static_cast<size_t>(i)].note != 0;
      if (i == pos) {
        c.glow(cell, 1, theme::highlight, 1, 0.5f);
        c.fillRect(cell, theme::highlight);
      } else {
        c.fillRect(cell, onStep ? theme::arp : theme::arpStepOff);
      }
    }
    ly += 10;
  }
  for (const std::string& line : noteLines) {
    fonts_.draw(c, Face::Mono, theme::kTiny, box.x + 4, ly + 7, line, arpOn ? theme::arp : theme::accentLight);
    ly += 10;
  }
  y = box.bottom() + 4;
  // 4. IMU / PAD: the square with its cross and point; the targets and GLITCH.
  // v0.98.7: OFF: a dim frame, no point, `OFF`; HOLD: the frame and the
  // point in the PERF colour with a small padlock; fn+G held: the square
  // fills from below as the calibration's press goes on (`CAL`).
  // v0.98.7.1 (per axis): both axes alike: as above. One axis only: its line
  // of the cross dim (OFF) or in the PERF colour (HOLD), and the marks on the
  // two lines on the right (`X OFF` / a padlock before the target).
  const Rect sq{r.x, y, 24, 24};
  const Color hold = theme::arp;
  const bool axHeld[2] = {tiltHold_[0] && !tiltOff_[0], tiltHold_[1] && !tiltOff_[1]};
  const bool allOff = tiltOff_[0] && tiltOff_[1];
  const bool allHeld = axHeld[0] && axHeld[1];
  auto lockIcon = [&](int lx, int ly, Color col) {  // 7 x 9: the shackle, the body, the keyhole
    c.hline(lx + 2, lx + 4, ly, col);
    c.vline(lx + 1, ly + 1, ly + 3, col);
    c.vline(lx + 5, ly + 1, ly + 3, col);
    c.fillRect({lx, ly + 4, 7, 5}, col);
    c.fillRect({lx + 3, ly + 5, 1, 2}, theme::bg);
  };
  if (tiltCal_ >= 0.0f) {
    const int h = static_cast<int>(std::lround(std::clamp(tiltCal_, 0.0f, 1.0f) * static_cast<float>(sq.h - 2)));
    if (h > 0) c.fillRect({sq.x + 1, sq.bottom() - 1 - h, sq.w - 2, h}, theme::accent, 0.35f);
  }
  if (allHeld) {
    c.strokeRound(sq, 2, hold);
  } else if (imu_) {
    c.strokeRound(sq, 2, allOff ? theme::line : theme::line2);
  } else {  // PAD: dotted frame
    for (int x = sq.x; x < sq.right(); x += 2) {
      c.blend(x, sq.y, theme::text3);
      c.blend(x, sq.bottom() - 1, theme::text3);
    }
    for (int yy = sq.y; yy < sq.bottom(); yy += 2) {
      c.blend(sq.x, yy, theme::text3);
      c.blend(sq.right() - 1, yy, theme::text3);
    }
  }
  // The cross: the horizontal line is X's, the vertical one Y's.
  auto axisColor = [&](int a) { return tiltOff_[static_cast<size_t>(a)] ? theme::cellOff : axHeld[a] && !allHeld ? hold : theme::line; };
  c.hline(sq.x + 2, sq.right() - 3, sq.y + sq.h / 2, axisColor(0));
  c.vline(sq.x + sq.w / 2, sq.y + 2, sq.bottom() - 3, axisColor(1));
  // v0.98.7.2: calibrated: a ring round the middle (a sight), by its shape
  // (amber is HOLD, dim is OFF).
  if (calibrated_) c.strokeRound({sq.x + sq.w / 2 - 3, sq.y + sq.h / 2 - 3, 7, 7}, 3, allOff ? theme::text3 : theme::text2);
  if (!allOff) {
    const Rect pt{sq.x + sq.w / 2 - 1 + static_cast<int>(imuX_ * 9.0f), sq.y + sq.h / 2 - 1 - static_cast<int>(imuY_ * 9.0f), 3, 3};
    const Color pc = allHeld ? hold : theme::highlight;
    c.glow(pt, 1, pc, 2, 0.5f);
    c.fillRect(pt, pc);
  }
  // HOLD is a small padlock (the word would read as the HOLD soft key's).
  const bool lock = tiltCal_ < 0.0f && allHeld;
  if (lock) lockIcon(sq.x + 3, sq.y + 2, hold);
  const char* tag = tiltCal_ >= 0.0f ? "CAL" : allOff ? "OFF" : lock ? nullptr : imu_ ? nullptr : "PAD";
  if (tag) fonts_.draw(c, Face::MonoBold, 6, sq.x + 3, sq.y + 7, tag, tiltCal_ >= 0.0f ? theme::accentLight : theme::text3);
  // v0.99.23: without an IMU, remind the player that alt + arrows move the virtual PAD.
  if (!imu_ && !allOff && !lock && tiltCal_ < 0.0f) {
    fonts_.draw(c, Face::Mono, 6, sq.x + 3, sq.bottom() - 2, "ALT", theme::text3);
  }
  // The two lines: `X → CUTOFF A`; v0.98.7.1: `X OFF CUTOFF A` (dim) or
  // `X [padlock] CUTOFF A` (the PERF colour) for an axis switched.
  const int tx = sq.right() + 4, tw = r.right() - tx;
  for (int axis = 0; axis < 2; ++axis) {
    const std::string t = imuTarget(axis);
    const bool off = tiltOff_[static_cast<size_t>(axis)], hd = axHeld[axis];
    const int base = y + 7 + axis * 8;
    c.setClip({tx, y - 2, tw, 26});  // v0.98.7.1: the padlock reaches above the first line
    int x = tx + fonts_.draw(c, Face::Mono, theme::kTiny, tx, base, axis == 0 ? "X" : "Y",
                             off ? theme::text3 : hd ? hold : t.empty() ? theme::text3 : theme::text2);
    const std::string target = t.empty() ? "—" : t;
    if (off) {
      x += 2;
      const int w = fonts_.width(Face::MonoBold, 6, "OFF") + 4;
      c.strokeRound({x, base - 6, w, 8}, 1, theme::text3);
      fonts_.draw(c, Face::MonoBold, 6, x + 2, base, "OFF", theme::text3);
      fonts_.draw(c, Face::Mono, theme::kTiny, x + w + 3, base, target, theme::text3);
    } else if (hd) {
      lockIcon(x + 2, base - 7, hold);
      fonts_.draw(c, Face::Mono, theme::kTiny, x + 12, base, target, hold);
    } else {
      const bool narrow = fonts_.width(Face::Mono, theme::kTiny, "X → " + target) > tw;
      fonts_.draw(c, Face::Mono, theme::kTiny, x, base, (narrow ? "→" : " → ") + target, t.empty() ? theme::text3 : theme::text2);
    }
    c.setClip(kBody);
  }
  const bool gl = glitch();
  const int glW = fonts_.draw(c, Face::MonoBold, theme::kTiny, tx, y + 23, gl ? "GLITCH ON" : "GLITCH OFF",
                              gl ? theme::glitch : theme::text3);
  const bool pr = porta();
  const bool prLeg = pr && portaLegato();
  const char* prLabel = !pr ? "PORTA OFF" : prLeg ? "PORTA·L" : "PORTA ON";
  int prW = fonts_.width(Face::MonoBold, theme::kTiny, prLabel);
  if (tx + glW + 4 + prW > r.right()) {
    prLabel = prLeg ? "PORTA·L" : "PORTA";
    prW = fonts_.width(Face::MonoBold, theme::kTiny, prLabel);
  }
  fonts_.draw(c, Face::MonoBold, theme::kTiny, r.right() - prW, y + 23, prLabel,
              pr ? theme::arp : theme::text3);
}

void PlayScreen::draw(Canvas& c, double) {
  drawView(c, kView);
  drawRight(c);
  fresh_ = false;
}

}  // namespace og::ui

namespace og::ui {

std::string PlayScreen::notice(double ms) const {
  if (switchDir_ != 0 && ms <= switchUntil_) return tr("play.unsaved_switch");
  if (!portaNotice_.empty() && ms <= portaNoticeUntil_) return portaNotice_;
  return std::string();
}

bool PlayScreen::switchPatch(int index, int source, double ms, float morphMs) {
  if (!synth_ || synth_->patchCount() == 0 || synth_->refuseWhileSaving()) return false;
  if (synth_->edited() && !(switchDir_ == source && ms <= switchUntil_)) {
    switchDir_ = source;  // v0.95 (SPEC 19 #81): the first press only warns
    switchUntil_ = ms + 2000.0;
    return false;
  }
  switchDir_ = 0;
  std::string err;
  if (!synth_->requestPatch(index, &err, morphMs)) {
    message(tr("play.load_failed"), ms);
    return false;
  }
  return true;
}

}  // namespace og::ui
