// The help screen in the app (fn + H, v0.99.34, UI_SPEC 15): which scene is
// shown, the keys while it is open, and its drawing. The picture of the screen
// under it is taken once, when it opens; the sound and the notes go on.
#include <algorithm>

#include "app.h"
#include "gfx/theme.h"
#include "help_table.h"

namespace og::ui {

namespace {

const char* const kModeScene[og::kSynthModeCount] = {"src.va",   "src.fm",   "src.wt",  "src.add",   "src.gran",
                                                     "src.samp", "src.tape", "src.img", "src.voice", "src.vector",
                                                     "src.west", "src.modal", "src.vocoder", "src.grand"};
const char* const kSlotScene[og::kProcTypeCount] = {"slot.off",  "slot.filter", "slot.comb",  "slot.formant",
                                                    "slot.ring", "slot.shaper", "slot.imgflt"};
const char* const kFxScene[8] = {"fx.drive", "fx.crush", "fx.chorus", "fx.tape", "fx.comb", "fx.delay", "fx.reverb", "fx.limiter"};

}  // namespace

const char* App::helpSceneId(bool& pages) const {
  pages = false;
  if (tab_ == Tab::Play) return "play";
  if (const int ch = channelOf(tab_); ch >= 0) {
    if (channel_.pickerOpen()) return "pick";
    const ChannelScreen::State& s = channel_.state(ch);
    const og::ChannelPatch& cp = channel_.patch().channels[static_cast<size_t>(ch)];
    const bool tape = cp.enabled && cp.mode == og::SynthMode::Tape;
    pages = s.focus == ChannelScreen::Focus::Pages;
    if (s.page == 3) return "amp";
    if (s.page == 1 || s.page == 2) {
      const og::ProcSlotPatch& slot = cp.slots[static_cast<size_t>(s.page - 1)];
      if (og::isCurveSource(slot)) return s.curveEdit ? "slot.curveedit" : "slot.curve";
      return kSlotScene[static_cast<size_t>(slot.type)];
    }
    if (!cp.enabled) return "src.off";
    if (tape && s.tapeChooser) return "src.tapeset";
    if (tape && s.autoList) return "src.tapeauto";
    if (s.zoneList && tape) return "src.tapelist";
    if (s.zoneList && cp.mode == og::SynthMode::Sampler) return "src.zones";
    if (cp.mode == og::SynthMode::FM && s.op > 0) return "src.fmop";
    if (cp.mode == og::SynthMode::Vector && s.pathEdit) return "src.vpath";
    return kModeScene[static_cast<size_t>(cp.mode)];
  }
  switch (tab_) {
    case Tab::Mod: {
      pages = mod_.state().focus == ModScreen::Focus::Pages;
      static const char* const k[3] = {"mod.env", "mod.lfo", "mod.matrix"};
      return k[std::clamp(mod_.state().page, 0, 2)];
    }
    case Tab::Perf: {
      pages = perf_.state().focus == PerfScreen::Focus::Pages;
      static const char* const k[6] = {"perf.arp", "perf.step", "perf.glitch", "perf.key", "perf.tape", "perf.loop"};
      return k[std::clamp(perf_.state().page, 0, 5)];
    }
    case Tab::Fx: return fx_.state().open ? kFxScene[std::clamp(fx_.state().pad, 0, 7)] : "fx.list";
    case Tab::Img: {
      const ImgScreen::State& s = img_.state();
      if (s.overlay == ImgScreen::Overlay::Files) return "img.files";
      if (s.overlay == ImgScreen::Overlay::Presets) return "img.presets";
      if (s.view == ImgScreen::View::Camera) return "img.camera";
      if (s.view == ImgScreen::View::Shot) return "img.shot";
      if (s.view == ImgScreen::View::Catalog) return "img.list";
      pages = s.tabs;
      return static_cast<ImgScreen::Panel>(s.panel) == ImgScreen::Panel::Curve ? "img.curve" : "img.develop";
    }
    case Tab::Smp:
      pages = !smp_.inPage();
      switch (smp_.page()) {
        case SmpScreen::Files: return "smp.files";
        case SmpScreen::Rec: return smp_.takeShown() ? "smp.take" : "smp.rec";
        case SmpScreen::Edit: return smp_.editWork() ? "smp.edit" : "smp.empty";
        case SmpScreen::Table: return smp_.editWork() ? "smp.table" : "smp.empty";
        default: return "smp.missing";
      }
    case Tab::Patch: {
      const PatchScreen::State& s = patch_.state();
      if (patch_.picking()) return "patch.files";
      if (patch_.menuOpen()) return "patch.menu";
      pages = s.focus == PatchScreen::Focus::Pages;
      switch (s.page) {
        case PatchScreen::Page::Save: return "patch.save";
        case PatchScreen::Page::Card: return "patch.card";
        case PatchScreen::Page::Waves: return s.waveRows ? "patch.waverow" : "patch.waves";
        default:
          return s.focus == PatchScreen::Focus::Categories ? "patch.cats"
                 : s.focus == PatchScreen::Focus::Chips    ? "patch.filter"
                                                           : "patch.list";
      }
    }
    default: {  // SET
      const SetScreen::State& s = set_.state();
      if (s.picker) return "set.patch";
      if (s.license) return "set.license";
      if (s.resetView) return "set.reset";
      if (s.webView) return "set.web";
      pages = !s.body;
      switch (s.page) {
        case SetScreen::Midi: return s.out ? "set.midiout" : s.ble ? "set.ble" : "set.midi";
        case SetScreen::Keyboard: return "set.keyboard";
        case SetScreen::Pad: return "set.pad";
        case SetScreen::Audio: return "set.audio";
        case SetScreen::Language: return "set.language";
        case SetScreen::Display: return "set.display";
        case SetScreen::Camera: return "set.camera";
        default: return "set.info";
      }
    }
  }
}

HelpState App::helpStateNow() const {
  HelpState h;
  h.scene = helpScene(helpSceneId(h.pages));
  const int ch = channelOf(tab_);
  if (ch >= 0) {
    h.channel = static_cast<char>('A' + ch);
    h.slot = channel_.state(ch).page == 2 ? 2 : 1;
  }
  h.keys = keysMode_ && tab_ != Tab::Play;
  h.color = tabColor(tab_);
  const SoftKeys k = softKeys();
  for (size_t i = 0; i < k.size(); ++i) h.softs[i] = k[i].label;
  if (tab_ == Tab::Perf || tab_ == Tab::Mod) h.color = k[0].color;  // the tab's own colour (theme.h)
  h.glitchToggle = play_.keyboard().glitchToggle;
  h.tapeToggle = play_.keyboard().tapeToggle;
  return h;
}

// Not over a question or while a text is typed: the keys answer those.
bool App::helpBlocked() const {
  const SetScreen::State& s = set_.state();
  return quitAsk_ || recoverAsk_ || isTextActive() || learnKeys_ ||
         (tab_ == Tab::Set && (set_.modalActive() || s.calibrateAsk || s.resetAsk)) ||
         (channelOf(tab_) >= 0 && channel_.questionOpen()) || (tab_ == Tab::Patch && patch_.confirming()) ||
         (tab_ == Tab::Smp && smp_.asking());
}

void App::openHelp() {
  helpOpen_ = true;
  helpPage_ = 0;
  helpTab_ = tab_;
  helpNew_ = true;
  dirty_ = true;
}

void App::closeHelp() {
  helpOpen_ = false;
  helpBase_.reset();
  helpView_.reset();
  dirty_ = true;
}

// A press while the help is open (releases never come here). The instrument
// goes on: the notes, the sustain, the bend, the octave, the transpose and
// "stop every sound", as on the screen under it; nothing else is changed.
void App::handleHelp(const KeyAction& a, double ms) {
  if (a.type == KeyAction::Press && a.key == Key::Esc && !a.fn() && !a.ctrl()) {
    escDownMs_ = ms;  // held on: the end, as everywhere (UI_SPEC 5.5)
    closeHelp();
    return;
  }
  if (a.type == KeyAction::Press && a.fn() && a.key == Key::H) {
    closeHelp();
    return;
  }
  if (a.type == KeyAction::Press && a.fn() && a.key == Key::J) {
    shotRequest_ = true;
    return;
  }
  if (a.type == KeyAction::Press && a.key == Key::Tab && !a.fn() && !a.ctrl()) {
    const int n = helpPages(help_);
    helpPage_ = (helpPage_ + (a.shift() ? n - 1 : 1)) % n;
    helpDirty_ = true;
    return;
  }
  if (a.fn() || a.ctrl() || a.alt() || a.shift()) return;
  const Key k = a.key;
  const bool plays = (k >= Key::Q && k <= Key::P) || (k >= Key::A && k <= Key::L) || k == Key::Space || k == Key::N ||
                     k == Key::M || k == Key::V || k == Key::B || k == Key::Z || k == Key::X || k == Key::Del;
  if (!plays) return;
  if (tab_ == Tab::Play) play_.handle(a, ms);
  else if (keysMode_) handleEdit(a);
}

// The help over the screen of the moment it was opened. The page is drawn
// once; only the header, a message and the end's bar are drawn again.
void App::drawHelpOver(Canvas& c, double ms) {
  if (!helpBase_ || !helpView_) {
    helpBase_ = std::make_unique<Canvas>();
    helpView_ = std::make_unique<Canvas>();
    helpNew_ = true;
  }
  if (helpNew_) {
    drawBody(*helpBase_, ms);
    drawSoftKeys(*helpBase_, fonts_, softKeys(), -1);
    helpNew_ = false;
    helpDirty_ = true;
  }
  if (helpDirty_) {
    *helpView_ = *helpBase_;
    helpView_->resetClip();
    drawHelp(*helpView_, fonts_, help_, helpPage_);
    helpDirty_ = false;
  }
  c = *helpView_;
  c.resetClip();
  c.fillRect({0, 0, kScreenW, kHeaderH + 1}, theme::bg);
  drawHeader(c, fonts_, tab_, status_);
}

}  // namespace og::ui
