#include "patch.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>

#include "wav.h"
#include "i18n.h"
#include "icons.h"
#include "core/mode_order.h"
#include "core/wavetable.h"
#include "patch_meta.h"
#include "resource_loader.h"
#include "thumbnail.h"

namespace og::ui {

namespace {

const char* const kPageNames[4] = {"LIST", "SAVE", "CARD", "WAVES"};
constexpr int kTop = kHeaderH + 5;
constexpr Rect kCats{8, kTop, 50, 110};
constexpr Rect kMid{62, kTop, 137, 110};
constexpr Rect kSearch{62, kTop, 137, 12};
constexpr int kChipY = kTop + 15, kRowsY = kTop + 27, kRowH = 12, kRowStep = 14, kRowsShown = 5;
constexpr Rect kRightP{204, kTop, kScreenW - 204 - 8, 110};
constexpr Rect kPagesR{62, kTop + 100, 137, 10};
constexpr int kCatRowH = 10;

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

Color channelDot(int ch) { return ch == 0 ? theme::chA : ch == 1 ? theme::chB : theme::chC; }

Color heat(float v) {
  // Dark -> accent -> pale (the mockup's red spectrogram).
  v = std::clamp(v, 0.0f, 1.0f);
  if (v < 0.5f) return mix(theme::bg, theme::accent, v * 2.0f);
  return mix(theme::accent, theme::accentPale, (v - 0.5f) * 2.0f);
}

}  // namespace

PatchScreen::PatchScreen(Fonts& fonts, Synth* synth) : fonts_(fonts), synth_(synth), cardText_(fonts) {}

PatchScreen::~PatchScreen() {
  stop_ = true;
  cardStop_ = true;
  if (worker_.joinable()) worker_.join();
  if (cardWorker_.joinable()) cardWorker_.join();
  if (importWorker_.joinable()) importWorker_.join();
}

void PatchScreen::resetForFactoryReset() {
  stop_ = true;
  cardStop_ = true;
  if (worker_.joinable()) worker_.join();
  if (cardWorker_.joinable()) cardWorker_.join();
  if (importWorker_.joinable()) importWorker_.join();
  stop_ = false;
  cardStop_ = false;
  thumbs_.clear();
  thumbFailed_.clear();
  previewDirty_ = true;
  st_.row = 0;
  menuOpen_ = false;
  confirm_ = Confirm::None;
}

// --- The list's content ---------------------------------------------------------

bool PatchScreen::inCategory(const Synth::PatchEntry& e, int cat, int index) const {
  if (cat == 0) return true;
  if (cat == 1) return synth_->favorite(index);
  return e.meta.category == og::kPatchCategories[cat - 2];
}

int PatchScreen::categoryCount(int cat) const {
  if (!synth_) return 0;
  int n = 0;
  const auto& lib = synth_->library();
  for (int i = 0; i < static_cast<int>(lib.size()); ++i) n += inCategory(lib[static_cast<size_t>(i)], cat, i) ? 1 : 0;
  return n;
}

std::vector<int> PatchScreen::visible() const {
  std::vector<int> out;
  if (!synth_) return out;
  const auto& lib = synth_->library();
  const Filters& f = st_.filters;
  const std::string q = lower(st_.query);
  for (int i = 0; i < static_cast<int>(lib.size()); ++i) {
    const Synth::PatchEntry& e = lib[static_cast<size_t>(i)];
    if (!inCategory(e, st_.category, i)) continue;
    if (f.favOnly && !synth_->favorite(i)) continue;
    if (f.mode >= 0) {
      bool has = false;
      for (int c = 0; c < 3; ++c) has = has || (e.facts.enabled[c] && static_cast<int>(e.facts.modes[c]) == f.mode);
      if (!has) continue;
    }
    if (f.poly == 1 && e.facts.voices <= 1) continue;
    if (f.poly == 2 && e.facts.voices > 1) continue;
    if (f.material == 1 && e.facts.material) continue;
    if (f.material == 2 && !e.facts.material) continue;
    if (f.sensor == 1 && !e.facts.imu) continue;
    if (f.sensor == 2 && !e.facts.camera) continue;
    if (!f.tag.empty() && std::find(e.meta.tags.begin(), e.meta.tags.end(), f.tag) == e.meta.tags.end()) continue;
    if (!q.empty()) {
      bool hit = lower(e.name).find(q) != std::string::npos;
      for (const std::string& t : e.meta.tags) hit = hit || t.find(q) != std::string::npos;
      if (!hit) continue;
    }
    out.push_back(i);
  }
  auto byName = [&](int a, int b) { return lower(lib[static_cast<size_t>(a)].name) < lower(lib[static_cast<size_t>(b)].name); };
  if (st_.sort == Sort::Name) {
    std::stable_sort(out.begin(), out.end(), byName);
  } else if (st_.sort == Sort::Newest) {
    std::stable_sort(out.begin(), out.end(),
                     [&](int a, int b) { return lib[static_cast<size_t>(a)].mtime > lib[static_cast<size_t>(b)].mtime; });
  } else {
    std::stable_sort(out.begin(), out.end(), [&](int a, int b) {
      int ca = og::patchCategoryIndex(lib[static_cast<size_t>(a)].meta.category);
      int cb = og::patchCategoryIndex(lib[static_cast<size_t>(b)].meta.category);
      if (ca < 0) ca = 99;
      if (cb < 0) cb = 99;
      return ca != cb ? ca < cb : byName(a, b);
    });
  }
  return out;
}

int PatchScreen::selectedPatch() const {
  const std::vector<int> v = visible();
  return v.empty() ? -1 : v[static_cast<size_t>(std::clamp(st_.row, 0, static_cast<int>(v.size()) - 1))];
}

std::string PatchScreen::modesText(const og::PatchFacts& f) const {
  std::string s;
  std::vector<og::SynthMode> seen;
  for (int c = 0; c < 3; ++c) {
    if (!f.enabled[c] || std::find(seen.begin(), seen.end(), f.modes[c]) != seen.end()) continue;
    seen.push_back(f.modes[c]);
    if (!s.empty()) s += "+";
    s += modeShortName(f.modes[c]);
  }
  return s.empty() ? "--" : s;
}

std::string PatchScreen::chipText(int chip, bool& on) const {
  const Filters& f = st_.filters;
  switch (static_cast<Chip>(chip)) {
    case Chip::Mode:
      on = f.mode >= 0;
      return on ? modeShortName(static_cast<og::SynthMode>(f.mode)) : "MODE";
    case Chip::Poly:
      on = f.poly != 0;
      return f.poly == 2 ? "MONO" : "POLY";
    case Chip::Material:
      on = f.material != 0;
      return f.material == 2 ? tr("patch.chip_material_need") : tr("patch.chip_material_none");
    case Chip::Sensor:
      on = f.sensor != 0;
      return f.sensor == 2 ? "CAMERA" : "IMU";
    case Chip::Tag:
      on = !f.tag.empty();
      return on ? "#" + f.tag : "#TAG";
    case Chip::Fav:
      on = f.favOnly;
      return tr("patch.chip_fav_only");
    case Chip::kCount: break;
  }
  on = false;
  return "";
}

void PatchScreen::cycleChip(int dir) {
  Filters& f = st_.filters;
  switch (static_cast<Chip>(st_.chip)) {
    case Chip::Mode: {
      // "Any", then the modes the library uses in the order they are shown.
      std::vector<int> modes;
      if (synth_)
        for (const auto& e : synth_->library())
          for (int c = 0; c < 3; ++c)
            if (e.facts.enabled[c] && std::find(modes.begin(), modes.end(), static_cast<int>(e.facts.modes[c])) == modes.end())
              modes.push_back(static_cast<int>(e.facts.modes[c]));
      std::sort(modes.begin(), modes.end(), [](int a, int b) {
        return og::modePlace(static_cast<og::SynthMode>(a)) < og::modePlace(static_cast<og::SynthMode>(b));
      });
      modes.insert(modes.begin(), -1);
      auto it = std::find(modes.begin(), modes.end(), f.mode);
      const int k = it == modes.end() ? 0 : static_cast<int>(it - modes.begin());
      f.mode = modes[static_cast<size_t>((k + dir + static_cast<int>(modes.size())) % static_cast<int>(modes.size()))];
      break;
    }
    case Chip::Poly: f.poly = (f.poly + dir + 3) % 3; break;
    case Chip::Material: f.material = (f.material + dir + 3) % 3; break;
    case Chip::Sensor: f.sensor = (f.sensor + dir + 3) % 3; break;
    case Chip::Tag: {
      std::vector<std::string> tags{""};
      if (synth_)
        for (const auto& e : synth_->library())
          for (const std::string& t : e.meta.tags)
            if (std::find(tags.begin(), tags.end(), t) == tags.end()) tags.push_back(t);
      std::sort(tags.begin() + 1, tags.end());
      auto it = std::find(tags.begin(), tags.end(), f.tag);
      const int k = it == tags.end() ? 0 : static_cast<int>(it - tags.begin());
      f.tag = tags[static_cast<size_t>((k + dir + static_cast<int>(tags.size())) % static_cast<int>(tags.size()))];
      break;
    }
    case Chip::Fav: f.favOnly = !f.favOnly; break;
    case Chip::kCount: break;
  }
  st_.row = 0;
}

// --- Keys -----------------------------------------------------------------------

void PatchScreen::say(const std::string& text, double ms) {
  message_ = text;
  messageUntil_ = ms + 2500.0;
}

void PatchScreen::handle(const KeyAction& a, double ms) {
  if (a.type == KeyAction::Release) return;
  if (confirm_ != Confirm::None) {  // ENTER does it, ESC does not
    if (a.type != KeyAction::Press) return;
    if (a.key == Key::Enter) {
      const Confirm c = confirm_;
      confirm_ = Confirm::None;
      if (c == Confirm::Load) load(true, ms);
      else if (c == Confirm::Overwrite) save(!st_.overwrite, true, ms);
      else if (c == Confirm::New) doNew(ms);
      else if (c == Confirm::Delete) doDelete(ms);
      else if (c == Confirm::Random) doRandom(ms);
      else if (c == Confirm::UndoRandom) doUndoRandom(ms);
    } else if (a.key == Key::Esc) {
      confirm_ = Confirm::None;
    }
    return;
  }
  if (menuOpen_) {
    handleMenu(a, ms);
    return;
  }
  if (picker_ != Picker::None) {
    handlePicker(a, ms);
    return;
  }
  if (text_.active()) {
    handleText(a);
    return;
  }
  if (st_.focus == Focus::Pages) {
    const Arrow ar = arrowOf(a.key);
    int p = static_cast<int>(st_.page);
    if (ar == Arrow::Left) p = (p + 3) % 4;  // v0.98.9.4: the pages wrap around
    else if (ar == Arrow::Right) p = (p + 1) % 4;
    else if (a.type == KeyAction::Press && (a.key == Key::Enter || ar == Arrow::Up)) {
      openPage(st_.page);
      return;
    }
    st_.page = static_cast<Page>(p);
    return;
  }
  if (st_.page == Page::List) handleList(a, ms);
  else if (st_.page == Page::Save) handleSave(a, ms);
  else if (st_.page == Page::Card) handleCard(a, ms);
  else handleWaves(a, ms);
}

void PatchScreen::openPage(Page p) {
  if (p != st_.page && (spaceHeld_ || auditionDebouncePatch_ >= 0)) leave();
  menuOpen_ = false;
  st_.page = p;
  st_.focus = p == Page::List ? Focus::List : Focus::Categories;
  if (p == Page::Save) startSave();
  if (p == Page::Card) previewDirty_ = true;
  if (p == Page::Waves) st_.waveRows = false;
}

void PatchScreen::handleText(const KeyAction& a) {
  // While searching, fn + F / X still move through the list.
  if (typing_ == Typing::Search && a.fn() && (a.key == Key::F || a.key == Key::X)) {
    const int n = static_cast<int>(visible().size());
    st_.row = std::clamp(st_.row + (a.key == Key::F ? -1 : 1), 0, std::max(0, n - 1));
    return;
  }
  const TextInput::State s = text_.handle(a);
  if (typing_ == Typing::Search) {
    st_.query = text_.text();
    st_.row = 0;
    if (s == TextInput::State::Cancelled) st_.query.clear();
  }
  if (s == TextInput::State::Editing) return;
  if (s == TextInput::State::Done) {
    const std::string t = text_.text();
    switch (typing_) {
      case Typing::Name:
        if (!t.empty()) st_.name = t;
        break;
      case Typing::Author: st_.author = t; break;
      case Typing::Tag: {
        const std::string tag = lower(t[0] == '#' ? t.substr(1) : t);
        if (!og::validTag(tag)) {
          say(tr("save.tag_chars"), 0.0);
          messageUntil_ = 1e300;  // until the next key
        } else if (std::find(st_.tags.begin(), st_.tags.end(), tag) == st_.tags.end()) {
          st_.tags.push_back(tag);
          st_.tagSel = static_cast<int>(st_.tags.size());
        }
        break;
      }
      default: break;
    }
  }
  typing_ = Typing::None;
}

void PatchScreen::handleList(const KeyAction& a, double ms) {
  const bool press = a.type == KeyAction::Press;
  const Arrow ar = arrowOf(a.key);
  // "/" (sym + N) or a letter (not the plain arrows F / Z / X / C) starts the search.
  if (press && !a.fn() && ar == Arrow::None) {
    const char ch = TextInput::charFor(a.key, a.mods);
    if (ch == '/' || std::isalpha(static_cast<unsigned char>(ch))) {
      typing_ = Typing::Search;
      text_.begin(st_.query, 24);
      if (ch != '/') {
        KeyAction k = a;
        text_.handle(k);
        st_.query = text_.text();
      }
      st_.focus = Focus::List;
      st_.row = 0;
      return;
    }
  }
  const int n = static_cast<int>(visible().size());
  if (st_.focus == Focus::Chips) {
    if (ar == Arrow::Left || ar == Arrow::Right) st_.chip = std::clamp(st_.chip + (ar == Arrow::Left ? -1 : 1), 0, 5);
    else if (press && a.key == Key::Enter) cycleChip(a.shift() ? -1 : 1);
    else if (ar == Arrow::Down || (press && a.key == Key::Esc)) st_.focus = Focus::List;
    return;
  }
  if (st_.focus == Focus::Categories) {
    if (ar == Arrow::Up || ar == Arrow::Down) {
      st_.category = std::clamp(st_.category + (ar == Arrow::Up ? -1 : 1), 0, og::kPatchCategoryCount + 1);
      st_.row = 0;
    } else if (ar == Arrow::Right || (press && a.key == Key::Enter)) {
      st_.focus = Focus::List;
    } else if (press && a.key == Key::Esc) {
      st_.focus = Focus::Pages;
    }
    return;
  }
  // The list.
  if (ar == Arrow::Up && st_.row == 0) {
    st_.focus = Focus::Chips;
  } else if (ar == Arrow::Up || ar == Arrow::Down) {
    const int prevPatch = selectedPatch();
    st_.row = std::clamp(st_.row + (ar == Arrow::Up ? -1 : 1), 0, std::max(0, n - 1));
    const int nextPatch = selectedPatch();
    if (spaceHeld_ && synth_ && nextPatch >= 0 && nextPatch != prevPatch) {
      synth_->pauseAuditionForSwitch();
      auditionDebouncePatch_ = nextPatch;
      auditionDebounceAt_ = ms + kAuditionSwitchDebounceMs;
    }
  } else if (ar == Arrow::Left) {
    st_.focus = Focus::Categories;
  } else if (press && a.key == Key::Enter) {
    load(false, ms);
  } else if (press && a.key == Key::Del) {
    startDelete(ms);
  } else if (press && a.key == Key::Esc) {
    if (!st_.query.empty()) {
      st_.query.clear();
      st_.row = 0;
    } else {
      st_.focus = Focus::Pages;
    }
  }
}

void PatchScreen::load(bool force, double ms) {
  const int i = selectedPatch();
  if (!synth_ || i < 0 || synth_->refuseWhileSaving()) return;
  if (!force && synth_->edited()) {
    confirm_ = Confirm::Load;
    return;
  }
  std::string err;
  // v0.96.6: prepared in the background; loadDone() says how it went.
  if (!synth_->requestPatch(i, &err)) say(tr("play.load_failed"), ms);
}

void PatchScreen::loadDone(const std::string& warning, double ms) {
  if (!warning.empty()) say(trf("play.material_failed", {warning.substr(0, warning.find(':'))}), ms);
  else say(trf("patch.loaded", {synth_->patchName()}), ms);
}

void PatchScreen::handleMenu(const KeyAction& a, double ms) {
  const bool press = a.type == KeyAction::Press;
  const Arrow ar = arrowOf(a.key);
  if (ar == Arrow::Up || ar == Arrow::Down) {
    menuRow_ = std::clamp(menuRow_ + (ar == Arrow::Up ? -1 : 1), 0, 4);
    return;
  }
  if (!press) return;
  if (a.key == Key::Esc) {
    menuOpen_ = false;
    return;
  }
  if (a.key == Key::Enter) {
    menuOpen_ = false;
    if (menuRow_ == 0) startNew(ms);
    else if (menuRow_ == 1) doDuplicate(ms);
    else if (menuRow_ == 2) startDelete(ms);
    else if (menuRow_ == 3) startRandom(ms);
    else startUndoRandom(ms);
  }
}

// v0.99.29 (S1): while a file is being saved none of these begins (the App
// says why).
void PatchScreen::startNew(double ms) {
  if (!synth_ || synth_->refuseWhileSaving()) return;
  if (synth_->edited()) {
    confirm_ = Confirm::New;
    return;
  }
  doNew(ms);
}

void PatchScreen::doNew(double ms) {
  if (!synth_ || !synth_->newPatch()) return;
  say(tr("patch.new_loaded"), ms);
}

void PatchScreen::startRandom(double ms) {
  if (!synth_ || synth_->refuseWhileSaving()) return;
  if (synth_->edited()) {
    confirm_ = Confirm::Random;
    return;
  }
  doRandom(ms);
}

void PatchScreen::doRandom(double ms) {
  if (!synth_ || synth_->generateRandomPatch().activeChannels == 0) return;
  say(trf("patch.rand_loaded", {synth_->patchName()}), ms);
}

void PatchScreen::startUndoRandom(double ms) {
  if (!synth_ || synth_->refuseWhileSaving()) return;
  if (synth_->undoRandomLosesEdits()) {  // nothing edited since RANDOM: no question
    confirm_ = Confirm::UndoRandom;
    return;
  }
  doUndoRandom(ms);
}

void PatchScreen::doUndoRandom(double ms) {
  if (!synth_ || synth_->refuseWhileSaving()) return;
  if (!synth_->undoRandomPatch()) {
    say(tr("patch.rand_undo_empty"), ms);
    return;
  }
  say(trf("patch.rand_undone", {synth_->patchName()}), ms);
}

void PatchScreen::doDuplicate(double ms) {
  const int i = selectedPatch();
  if (!synth_ || i < 0) return;
  synth_->startDuplicatePatch(
      i,
      [this, ms](bool ok, int newIdx, const std::string& newName, const std::string&) {
        const std::string text = ok ? trf("patch.duplicated", {newName}) : failedText("patch.dup_failed");
        if (ok) duplicated(newIdx, newName, std::max(ms, now_));
        else say(text, std::max(ms, now_));
        synth_->noteSave(ok, text);
      },
      &saveOwner_);
}

void PatchScreen::duplicated(int newIdx, const std::string& newName, double ms) {
  // Keep current filters when the copy is still visible; otherwise reset ★ /
  // filters so the newly duplicated patch is shown and selected.
  std::vector<int> v = visible();
  auto it = std::find(v.begin(), v.end(), newIdx);
  if (it == v.end()) {
    st_.category = 0;
    st_.filters.favOnly = false;
    v = visible();
    it = std::find(v.begin(), v.end(), newIdx);
    if (it == v.end()) {
      st_.query.clear();
      st_.filters = Filters{};
      v = visible();
      it = std::find(v.begin(), v.end(), newIdx);
    }
  }
  st_.focus = Focus::List;
  st_.row = it == v.end() ? 0 : static_cast<int>(it - v.begin());
  say(trf("patch.duplicated", {newName}), ms);
}

void PatchScreen::startDelete(double ms) {
  const int i = selectedPatch();
  if (!synth_ || i < 0 || synth_->refuseWhileSaving()) return;
  const Synth::PatchEntry& e = synth_->library()[static_cast<size_t>(i)];
  if (e.meta.factory) {
    say(tr("patch.delete_factory"), ms);
    return;
  }
  confirmTarget_ = i;
  confirmName_ = e.name;
  confirmLoaded_ = (i == synth_->patchIndex());
  confirm_ = Confirm::Delete;
}

void PatchScreen::doDelete(double ms) {
  if (!synth_ || confirmTarget_ < 0 || confirmTarget_ >= synth_->patchCount() || synth_->refuseWhileSaving()) return;
  const std::string file = synth_->library()[static_cast<size_t>(confirmTarget_)].file;
  if (worker_.joinable() && jobFile_ == file) {
    stop_ = true;
    worker_.join();
  }
  thumbs_.erase(file);
  thumbFailed_.erase(file);

  bool isFactory = false;
  std::string err;
  const std::string deletedName = confirmName_;
  og::clearWriteFault();
  if (!synth_->deletePatch(confirmTarget_, &isFactory, &err)) {
    std::fprintf(stderr, "delete: %s\n", err.c_str());
    say(isFactory ? tr("patch.delete_factory") : failedText("patch.delete_failed"), ms);
    return;
  }
  const int n = static_cast<int>(visible().size());
  st_.row = std::clamp(st_.row, 0, std::max(0, n - 1));
  say(trf("patch.deleted", {deletedName}), ms);
}

void PatchScreen::startSave() {
  st_.saveRow = SaveRow::Name;
  if (!synth_) return;
  const og::PatchMeta& m = synth_->meta();
  // v0.99.34: a patch that has a name but no file yet (RANDOM, a card) keeps
  // the name; an empty one ("INIT") asks for one.
  st_.name = synth_->patchIndex() >= 0 || synth_->patchName() != "INIT" ? synth_->patchName() : std::string();
  st_.saveCategory = og::patchCategoryIndex(m.category);
  st_.tags = m.tags;
  st_.tagSel = static_cast<int>(st_.tags.size());
  st_.author = !m.author.empty() && !m.factory ? m.author : synth_->author();
  st_.overwrite = synth_->patchIndex() >= 0 && !m.factory;
  st_.fav = 0;
}

void PatchScreen::handleSave(const KeyAction& a, double ms) {
  const bool press = a.type == KeyAction::Press;
  const Arrow ar = arrowOf(a.key);
  int row = static_cast<int>(st_.saveRow);
  if (ar == Arrow::Up || ar == Arrow::Down) {
    st_.saveRow = static_cast<SaveRow>(std::clamp(row + (ar == Arrow::Up ? -1 : 1), 0, static_cast<int>(SaveRow::kCount) - 1));
    return;
  }
  const int dir = ar == Arrow::Left ? -1 : ar == Arrow::Right ? 1 : 0;
  const bool canOverwrite = synth_ && synth_->patchIndex() >= 0 && !synth_->meta().factory;
  if (dir != 0) {
    switch (st_.saveRow) {
      case SaveRow::Category:
        st_.saveCategory = std::clamp(st_.saveCategory + dir, -1, og::kPatchCategoryCount - 1);
        break;
      case SaveRow::Tags: st_.tagSel = std::clamp(st_.tagSel + dir, 0, static_cast<int>(st_.tags.size())); break;
      case SaveRow::Mode:
        if (canOverwrite) st_.overwrite = !st_.overwrite;
        else say(tr(synth_ && synth_->patchIndex() < 0 ? "save.unsaved" : "save.factory"), ms);
        break;
      case SaveRow::Fav: st_.fav = (st_.fav + dir + 3) % 3; break;
      default: break;
    }
    return;
  }
  if (!press) return;
  if (a.key == Key::Esc) {  // cancel: back to the list
    st_.page = Page::List;
    st_.focus = Focus::List;
    return;
  }
  if (a.key == Key::Del && st_.saveRow == SaveRow::Tags && st_.tagSel < static_cast<int>(st_.tags.size())) {
    st_.tags.erase(st_.tags.begin() + st_.tagSel);
    return;
  }
  if (a.key != Key::Enter) return;
  switch (st_.saveRow) {
    case SaveRow::Name:
      typing_ = Typing::Name;
      text_.begin(st_.name, og::kNameInputMax);
      break;
    case SaveRow::Author:
      typing_ = Typing::Author;
      text_.begin(st_.author, 24);
      break;
    case SaveRow::Tags:
      if (st_.tagSel >= static_cast<int>(st_.tags.size())) {
        if (st_.tags.size() >= static_cast<size_t>(og::kMaxTags)) {
          say(tr("save.tag_full"), ms);
        } else {
          typing_ = Typing::Tag;
          text_.begin("", og::kTagMax);
        }
        break;
      }
      save(!st_.overwrite, false, ms);
      break;
    default: save(!st_.overwrite, false, ms); break;
  }
}

void PatchScreen::save(bool asNew, bool replace, double ms) {
  if (!synth_ || synth_->refuseWhileSaving()) return;
  if (st_.name.empty()) {
    say(tr("save.name_empty"), ms);
    st_.saveRow = SaveRow::Name;
    return;
  }
  Synth::SaveRequest r;
  r.name = st_.name;
  r.category = st_.saveCategory >= 0 ? og::kPatchCategories[st_.saveCategory] : "";
  r.tags = st_.tags;
  r.author = st_.author;
  r.overwrite = !asNew;
  r.favorite = st_.fav;
  st_.overwrite = !asNew;
  bool exists = false;
  const std::string target = synth_->saveTarget(r);
  // v0.99.29 (S1): "saved" (and the end of the *) when it is on the disk.
  const auto done = [this, target, ms](bool ok, const std::string&) {
    const std::string text =
        ok ? trf("save.saved", {std::filesystem::path(target).filename().string()}) : failedText("save.failed");
    say(text, std::max(ms, now_));
    synth_->noteSave(ok, text);
    if (!ok) return;
    thumbs_.erase(target);  // made again while silent
    if (st_.page == Page::Save && !text_.active()) showSaved();
  };
  if (!synth_->startSavePatch(r, replace, false, done, &saveOwner_, &exists) && exists) confirm_ = Confirm::Overwrite;
}

void PatchScreen::showSaved() {
  // Back on the list, on the saved patch.
  st_.page = Page::List;
  st_.focus = Focus::List;
  st_.category = 0;
  st_.query.clear();
  st_.filters = Filters{};
  const std::vector<int> v = visible();
  const auto it = std::find(v.begin(), v.end(), synth_->patchIndex());
  st_.row = it == v.end() ? 0 : static_cast<int>(it - v.begin());
}

SoftKeys PatchScreen::softKeys() const {
  SoftKeys k{};
  auto key = [](const char* label, bool on = false) { return SoftKey{label, Icon::None, on, theme::accent}; };
  if (st_.page == Page::List) {
    const int i = selectedPatch();
    k = {key("FILTER", st_.focus == Focus::Chips), key("SORT"), key("★ FAV", i >= 0 && synth_ && synth_->favorite(i)),
         key("MENU", menuOpen_), key("LOAD")};
    k[2].color = theme::arp;
  } else if (st_.page == Page::Save) {
    k = {key("SAVE", true), key("SAVE AS"), key("CATEGORY", st_.saveRow == SaveRow::Category),
         key("TAG", st_.saveRow == SaveRow::Tags), key("NAME", st_.saveRow == SaveRow::Name)};
  } else if (st_.page == Page::Card) {
    k[0] = key("EXPORT", true);
    k[1] = key("IMPORT");  // v0.96: no QR key (SPEC 19 #84)
  } else {
    k[0] = key("WAV");
    k[1] = key("IMAGE");
    k[2] = key("BUILT-IN");
    k[4] = key("CLEAR", clearWave_ == st_.wave);
  }
  return k;
}

void PatchScreen::softKey(int index, const KeyAction& a, double ms) {
  if (a.type != KeyAction::Press || confirm_ != Confirm::None || text_.active() || picker_ != Picker::None) return;
  if (st_.page == Page::Card) {
    if (index == 0) cardExport(ms);
    else if (index == 1 && !importWorker_.joinable()) openPicker(Picker::Card, ms);
    return;
  }
  if (st_.page == Page::Waves) {
    if (!synth_) return;
    const og::WaveSlot& w = synth_->patch().waves[static_cast<size_t>(st_.wave)];
    const std::string src = w.source.data();
    if (index != 4) clearWave_ = -1;
    if (index == 0) {
      openPicker(Picker::Wav, ms);
    } else if (index == 1) {  // the next picture slot that has a picture
      const auto& imgs = synth_->patch().images;
      int cur = 0;
      if (src.rfind("image:", 0) == 0) cur = std::atoi(src.c_str() + 6);
      int next = -1;
      for (int k = 1; k <= og::kNumImageSlots; ++k) {
        const int n = (cur + k - 1) % og::kNumImageSlots + 1;
        if (!imgs[static_cast<size_t>(n - 1)].empty()) {
          next = n;
          break;
        }
      }
      if (next < 0) {
        say(tr("waves.no_image"), ms);
      } else {
        const size_t q = src.find("row=");
        const int row = src.rfind("image:", 0) == 0 && q != std::string::npos ? std::atoi(src.c_str() + q + 4) : 63;
        synth_->setWaveSlot(st_.wave, "image:" + std::to_string(next) + "?row=" + std::to_string(row));
      }
    } else if (index == 2) {  // the next built-in wave
      int cur = -1;
      for (int k = 0; k < og::kBuiltinWaveCount; ++k)
        if (src == std::string("builtin:") + og::builtinWaveName(k)) cur = k;
      synth_->setWaveSlot(st_.wave, std::string("builtin:") + og::builtinWaveName((cur + 1) % og::kBuiltinWaveCount));
    } else if (index == 4) {
      if (w.empty()) return;
      if (clearWave_ == st_.wave && ms <= clearUntil_) {
        synth_->setWaveSlot(st_.wave, "");
        clearWave_ = -1;
        say(trf("waves.cleared", {std::to_string(st_.wave + 1)}), ms);
      } else {
        clearWave_ = st_.wave;
        clearUntil_ = ms + 2000.0;
        const std::vector<std::string> uses = synth_->waveUses(st_.wave);
        say(uses.empty() ? tr("waves.clear_confirm") : trf("waves.clear_used", {uses.front()}), ms);
        messageUntil_ = clearUntil_;
      }
    }
    return;
  }
  if (st_.page == Page::List) {
    if (menuOpen_) {
      if (index == 3) menuOpen_ = false;
      return;
    }
    st_.focus = st_.focus == Focus::Pages ? Focus::List : st_.focus;
    switch (index) {
      case 0: st_.focus = Focus::Chips; break;
      case 1: {
        st_.sort = static_cast<Sort>((static_cast<int>(st_.sort) + 1) % 3);
        static const char* const ids[3] = {"patch.sort_name", "patch.sort_newest", "patch.sort_category"};
        say(tr(ids[static_cast<int>(st_.sort)]), ms);
        break;
      }
      case 2: {
        const int i = selectedPatch();
        if (i >= 0 && synth_) synth_->setFavorite(i, !synth_->favorite(i));
        break;
      }
      case 3:
        menuOpen_ = true;
        menuRow_ = 0;
        break;
      default: load(false, ms); break;
    }
    return;
  }
  if (st_.page == Page::Save) {
    switch (index) {
      case 0: save(!st_.overwrite, false, ms); break;
      case 1: save(true, false, ms); break;
      case 2: st_.saveRow = SaveRow::Category; break;
      case 3:
        st_.saveRow = SaveRow::Tags;
        st_.tagSel = static_cast<int>(st_.tags.size());
        if (st_.tags.size() < static_cast<size_t>(og::kMaxTags)) {
          typing_ = Typing::Tag;
          text_.begin("", og::kTagMax);
        }
        break;
      default:
        st_.saveRow = SaveRow::Name;
        typing_ = Typing::Name;
        text_.begin(st_.name, og::kNameInputMax);
        break;
    }
  }
}

void PatchScreen::spaceDown() {
  if (!synth_ || menuOpen_ || confirm_ != Confirm::None) return;
  if (st_.page == Page::Waves) {  // v0.95.1: the selected wave alone
    if (!synth_->auditioning()) synth_->auditionWave(st_.wave);
    return;
  }
  if (st_.page != Page::List) return;
  spaceHeld_ = true;
  auditionDebouncePatch_ = -1;
  const int i = selectedPatch();
  if (i >= 0 && (!synth_->auditioning() || synth_->auditionTargetIndex() != i)) synth_->auditionPatch(i);
}

void PatchScreen::spaceUp() {
  spaceHeld_ = false;
  auditionDebouncePatch_ = -1;
  if (synth_) synth_->endAudition();
}

void PatchScreen::leave() {
  const bool wasActive = spaceHeld_ || auditionDebouncePatch_ >= 0;
  spaceHeld_ = false;
  auditionDebouncePatch_ = -1;
  if (wasActive && synth_) synth_->endAudition();
}

// --- Thumbnails -------------------------------------------------------------------

const og::ImageData* PatchScreen::thumb(int index) {
  if (!synth_ || index < 0 || index >= static_cast<int>(synth_->library().size())) return nullptr;
  const std::string& file = synth_->library()[static_cast<size_t>(index)].file;
  auto it = thumbs_.find(file);
  if (it != thumbs_.end()) return it->second.width > 0 ? &it->second : nullptr;
  og::ImageData img;
  std::string err;
  const std::string path = og::thumbnailPath(synth_->resourceDir(), file);
  if (!og::thumbnailStale(synth_->resourceDir(), file) && og::loadImageFile(path, img, err)) {
    return &thumbs_.emplace(file, std::move(img)).first->second;
  }
  return nullptr;  // not made yet (thumbWork makes it while silent)
}

void PatchScreen::thumbWork() {
  // Only with a data folder (og_sim), and only while nothing sounds: the
  // render stops when a note starts and is tried again later (SPEC 19 #81).
  if (!synth_) return;
  if (worker_.joinable() && done_) {
    worker_.join();
    thumbs_.erase(jobFile_);
    if (og::thumbnailStale(synth_->resourceDir(), jobFile_) && !stop_) thumbFailed_[jobFile_] = true;
  }
  const bool silent = synth_->engine().activeVoices() == 0 && !synth_->auditioning();
  if (worker_.joinable()) {
    if (!silent) stop_ = true;
    return;
  }
  if (!silent || synth_->settingsDir().empty()) return;
  // The selected patch first, then the others.
  const auto& lib = synth_->library();
  std::vector<int> order;
  const int sel = selectedPatch();
  if (sel >= 0) order.push_back(sel);
  for (int i = 0; i < static_cast<int>(lib.size()); ++i) order.push_back(i);
  for (int i : order) {
    const std::string& f = lib[static_cast<size_t>(i)].file;
    if (thumbFailed_.count(f) || !og::thumbnailStale(synth_->resourceDir(), f)) continue;
    jobFile_ = f;
    stop_ = false;
    done_ = false;
    const std::string dir = synth_->resourceDir();
    worker_ = std::thread([this, dir, f] {
      og::makeThumbnailFile(dir, f, &stop_, nullptr);
      done_ = true;
    });
    return;
  }
}

bool PatchScreen::update(double ms) {
  now_ = ms;
  thumbWork();
  bool changed = false;
  if (spaceHeld_ && auditionDebouncePatch_ >= 0 && ms >= auditionDebounceAt_) {
    const int idx = auditionDebouncePatch_;
    auditionDebouncePatch_ = -1;
    if (synth_) synth_->auditionPatch(idx);
    changed = true;
  }
  if (synth_ && synth_->auditionErrorSeq() != auditionErrorSeq_) {
    auditionErrorSeq_ = synth_->auditionErrorSeq();
    if (!synth_->auditionError().empty()) {
      say(trf("patch.audition_failed", {synth_->auditionError()}), ms);
      changed = true;
    }
  }
  const bool saving = synth_ && synth_->saving();  // v0.99.29 (S1): these two come after it
  if (cardWorker_.joinable() && cardDone_ && !saving) {
    cardWork(ms);
    changed = true;
  }
  if (importWorker_.joinable() && importDone_ && !saving) {
    importWork(ms);
    changed = true;
  }
  if (clearWave_ >= 0 && ms > clearUntil_) {
    clearWave_ = -1;
    changed = true;
  }
  if (!message_.empty() && ms > messageUntil_) {
    message_.clear();
    changed = true;
  }
  // Redraw when the library, the loaded patch or the thumbnails change.
  uint64_t h = 1469598103934665603ull;
  auto mixIn = [&h](uint64_t x) { h = (h ^ x) * 1099511628211ull; };
  if (synth_) {
    mixIn(synth_->library().size());
    mixIn(static_cast<uint64_t>(synth_->patchIndex() + 1));
    mixIn(synth_->edited() ? 1 : 0);
    mixIn(static_cast<uint64_t>(synth_->auditionState()));
    mixIn(static_cast<uint64_t>(synth_->auditionTargetIndex() + 2));
    mixIn(static_cast<uint64_t>(auditionDebouncePatch_ + 2));
    mixIn(thumbs_.size());
    mixIn(done_ ? 1 : 0);
  }
  mixIn(menuOpen_ ? 1 : 0);
  mixIn(static_cast<uint64_t>(menuRow_ + 1));
  mixIn(static_cast<uint64_t>(confirm_));
  mixIn(importWorker_.joinable() ? 1 : 0);
  changed = changed || h != lastShown_;
  lastShown_ = h;
  return changed;
}

// --- Drawing --------------------------------------------------------------------

void PatchScreen::drawPages(Canvas& c) {
  // LIST / SAVE / CARD / WAVES at the bottom left (Patch_List).
  // Under the main column (Patch_List: the middle one; the others: the left).
  int x = st_.page == Page::List ? kPagesR.x : st_.page == Page::Card ? 134 : 8;
  for (int i = 0; i < 4; ++i) {
    const int w = fonts_.width(Face::MonoBold, theme::kTiny, kPageNames[i]) + 8;
    const Rect b{x, kPagesR.y, w, kPagesR.h};
    const bool cur = i == static_cast<int>(st_.page);
    if (cur) {
      if (st_.focus == Focus::Pages) c.glow(b, 2, theme::accent, 2, 0.45f);
      c.fillRound(b, 2, theme::accent);
    } else {
      c.strokeRound(b, 2, theme::line2);
    }
    fonts_.draw(c, Face::MonoBold, theme::kTiny, b.x + 4, b.y + 8, kPageNames[i], cur ? theme::bg : theme::text2);
    x += w + 3;
  }
}

void PatchScreen::drawThumb(Canvas& c, const Rect& r, int index) {
  const og::ImageData* img = thumb(index);
  if (!img || img->width <= 0) {
    c.fillRect(r, theme::accentBg2);
    fonts_.draw(c, Face::Mono, theme::kSmall, r.x + r.w / 2 - 4, r.y + r.h / 2 + 3, "…", theme::text3);
    return;
  }
  // The spectrogram's upper half (the bright part of most sounds), as heat.
  for (int y = 0; y < r.h; ++y) {
    const int sy = std::clamp(y * (img->height * 3 / 4) / std::max(1, r.h) + img->height / 8, 0, img->height - 1);
    for (int x = 0; x < r.w; ++x) {
      const int sx = std::clamp(x * img->width / std::max(1, r.w), 0, img->width - 1);
      c.blend(r.x + x, r.y + y, heat(std::pow(img->luma(sx, sy), 0.8f)));
    }
  }
}

void PatchScreen::drawPanel(Canvas& c, const Rect& r, int index) {
  c.fillRound(r, 4, theme::surface);
  c.strokeRound(r, 4, theme::line2);
  if (!synth_ || index < 0) {
    fonts_.draw(c, Face::Text, theme::kBody, r.x + 8, r.y + 50, tr("patch.none"), theme::text3);
    return;
  }
  const Synth::PatchEntry& e = synth_->library()[static_cast<size_t>(index)];
  const Rect t{r.x + 1, r.y + 1, r.w - 2, 30};
  c.setClip(t);
  drawThumb(c, t, index);
  c.setClip(kBody);
  int y = r.y + 41;
  const int w = r.w - 10;
  Face face = Face::DisplayBold;
  int px = theme::kBody;
  if (fonts_.width(face, px, e.name) > w) px = theme::kSmall;
  fonts_.draw(c, face, px, r.x + 5, y, fitText(fonts_, face, px, e.name, w), theme::text);
  y += 10;
  char buf[48];
  std::string info = e.meta.category.empty() ? "--" : e.meta.category;
  std::snprintf(buf, sizeof buf, e.facts.voices > 1 ? " · POLY %d" : " · MONO", e.facts.voices);
  info += buf;
  if (!e.meta.appVersion.empty()) info += " · v" + e.meta.appVersion;
  fonts_.draw(c, Face::Mono, theme::kTiny, r.x + 5, y, fitText(fonts_, Face::Mono, theme::kTiny, info, w), theme::text2);
  y += 9;
  int x = r.x + 5;
  for (int ch = 0; ch < 3; ++ch) {
    const std::string s = std::string(1, static_cast<char>('A' + ch)) + " " +
                          (e.facts.enabled[ch] ? modeShortName(e.facts.modes[ch]) : "–");
    x += fonts_.draw(c, Face::Mono, theme::kTiny, x, y, s, e.facts.enabled[ch] ? theme::text3 : theme::line2) + 6;
  }
  y += 4;
  x = r.x + 5;
  for (const std::string& tag : e.meta.tags) {
    const std::string s = "#" + tag;
    const int tw = fonts_.width(Face::MonoBold, theme::kTiny, s) + 6;
    if (x + tw > r.right() - 4) break;
    c.strokeRound({x, y, tw, 10}, 2, theme::line2);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, x + 3, y + 8, s, theme::text);
    x += tw + 3;
  }
  y += 21;
  std::string facts = e.facts.material ? trf("patch.material_need", {std::to_string(e.facts.files.size())})
                                       : tr("patch.material_none");
  if (e.facts.imu) facts += "  " + tr("patch.imu_used");
  if (e.facts.camera) facts += "  " + tr("patch.camera_used");
  // The keys at the bottom (one or two lines), the facts above them.
  // While this patch is loading or playing an audition, show that status clearly.
  const bool panelAudLoading = synth_ && ((synth_->auditionLoading() && synth_->auditionTargetIndex() == index) ||
                                          (spaceHeld_ && auditionDebouncePatch_ == index));
  const bool panelAudPlaying = synth_ && synth_->auditionPlaying() && synth_->auditionTargetIndex() == index;
  std::vector<std::string> keys;
  Color keysCol = theme::text3;
  if (panelAudLoading) {
    keys = {fitText(fonts_, Face::Text, theme::kTiny + 1, "… " + tr("header.loading"), w)};
    keysCol = theme::arp;
  } else if (panelAudPlaying) {
    keys = {fitText(fonts_, Face::Text, theme::kTiny + 1, "▶ " + tr("patch.audition_playing"), w)};
    keysCol = theme::accent;
  } else {
    keys = {tr("patch.key_listen") + "  " + tr("patch.key_load")};
    if (fonts_.width(Face::Text, theme::kTiny + 1, keys[0]) > w)
      keys = {fitText(fonts_, Face::Text, theme::kTiny + 1, tr("patch.key_listen"), w),
              fitText(fonts_, Face::Text, theme::kTiny + 1, tr("patch.key_load"), w)};
  }
  const int ky = r.bottom() - 4 - 9 * (static_cast<int>(keys.size()) - 1);
  for (size_t k = 0; k < keys.size(); ++k)
    fonts_.draw(c, Face::Text, theme::kTiny + 1, r.x + 5, ky + 9 * static_cast<int>(k), keys[k], keysCol);
  fonts_.draw(c, Face::Text, theme::kTiny + 1, r.x + 5, std::min(y, ky - 11), fitText(fonts_, Face::Text, theme::kTiny + 1, facts, w),
              theme::text3);
}

void PatchScreen::drawList(Canvas& c) {
  // Categories.
  const int nCat = og::kPatchCategoryCount + 2;
  const int shownCat = kCats.h / kCatRowH;
  catTop_ = std::clamp(catTop_, std::max(0, st_.category - shownCat + 1), std::min(st_.category, nCat - shownCat));
  for (int k = 0; k < shownCat && catTop_ + k < nCat; ++k) {
    const int i = catTop_ + k;
    const Rect r{kCats.x, kCats.y + k * kCatRowH, kCats.w, kCatRowH - 1};
    const bool sel = i == st_.category;
    if (sel) {
      if (st_.focus == Focus::Categories) c.glow(r, 2, theme::accent, 2, 0.35f);
      c.fillRound(r, 2, theme::accent);
    }
    const std::string name = i == 0 ? "ALL" : i == 1 ? "★" : og::kPatchCategories[i - 2];
    const Color col = sel ? theme::bg : i == 1 ? theme::arp : theme::text2;
    fonts_.draw(c, sel ? Face::MonoBold : Face::Mono, theme::kTiny, r.x + 3, r.y + 7, name, col);
    const std::string n = std::to_string(categoryCount(i));
    fonts_.draw(c, Face::Mono, theme::kTiny, r.right() - 3 - fonts_.width(Face::Mono, theme::kTiny, n), r.y + 7, n,
                sel ? theme::bg : i == 1 ? theme::arp : theme::text3);
  }
  // Search.
  const std::vector<int> v = visible();
  const bool searching = typing_ == Typing::Search && text_.active();
  c.fillRound(kSearch, 2, theme::surface);
  c.strokeRound(kSearch, 2, searching ? theme::accent : theme::line2);
  int sx = kSearch.x + 4;
  sx += fonts_.draw(c, Face::Mono, theme::kSmall, sx, kSearch.y + 9, "/ ", theme::text3);
  const std::string q = searching ? text_.text() : st_.query;
  if (q.empty() && !searching) {
    fonts_.draw(c, Face::Text, theme::kTiny + 1, sx, kSearch.y + 9, tr("patch.search_hint"), theme::text3);
  } else {
    const int qw = fonts_.draw(c, Face::Mono, theme::kSmall, sx, kSearch.y + 9, q, theme::text);
    if (searching) {
      // v0.98.0.1: the caret at the cursor (it was always drawn at the end).
      const bool atEnd = text_.cursor() >= q.size();
      const int cx = atEnd ? qw + 1 : fonts_.width(Face::Mono, theme::kSmall, q.substr(0, text_.cursor()));
      c.vline(sx + cx, kSearch.y + 2, kSearch.bottom() - 3, theme::accent);
    }
  }
  char cnt[24];
  std::snprintf(cnt, sizeof cnt, "%d / %d", static_cast<int>(v.size()), categoryCount(st_.category));
  fonts_.draw(c, Face::Mono, theme::kTiny, kSearch.right() - 4 - fonts_.width(Face::Mono, theme::kTiny, cnt), kSearch.y + 8,
              cnt, theme::text3);
  // Chips: scrolled so the focused one shows (long names in some languages).
  int x = kMid.x;
  int first = 0;
  if (st_.focus == Focus::Chips) {
    for (first = st_.chip; first > 0; --first) {
      int w = 0;
      for (int i = first - 1; i <= st_.chip; ++i) {
        bool on = false;
        w += fonts_.width(Face::MonoBold, theme::kTiny, chipText(i, on)) + 9;
      }
      if (w > kMid.w) break;
    }
  }
  for (int i = first; i < static_cast<int>(Chip::kCount); ++i) {
    bool on = false;
    const std::string t = chipText(i, on);
    const int w = fonts_.width(Face::MonoBold, theme::kTiny, t) + 6;
    if (x + w > kMid.right()) break;
    const Rect b{x, kChipY, w, 10};
    const bool focus = st_.focus == Focus::Chips && i == st_.chip;
    if (on) c.fillRound(b, 2, i == static_cast<int>(Chip::Fav) ? theme::arp : theme::accent);
    else c.strokeRound(b, 2, focus ? theme::accent : theme::line2);
    if (focus && on) c.strokeRound({b.x - 1, b.y - 1, b.w + 2, b.h + 2}, 2, theme::text);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, b.x + 3, b.y + 8, t, on ? theme::bg : focus ? theme::text : theme::text3);
    x += w + 3;
  }
  // Rows.
  const int sel = std::clamp(st_.row, 0, std::max(0, static_cast<int>(v.size()) - 1));
  top_ = std::clamp(top_, std::max(0, sel - kRowsShown + 1), sel);
  for (int k = 0; k < kRowsShown && top_ + k < static_cast<int>(v.size()); ++k) {
    const int vi = top_ + k, li = v[static_cast<size_t>(vi)];
    const Synth::PatchEntry& e = synth_->library()[static_cast<size_t>(li)];
    const Rect r{kMid.x, kRowsY + k * kRowStep, kMid.w, kRowH};
    const bool s = vi == sel;
    c.fillRound(r, 2, s ? theme::accentBg : theme::surface);
    c.strokeRound(r, 2, s ? theme::accent : theme::line);
    if (s && st_.focus == Focus::List) c.glow(r, 2, theme::accent, 1, 0.25f);
    // Right side: ★, the dots, the modes.
    int rx = r.right() - 4;
    const bool fav = synth_->favorite(li);
    rx -= fonts_.width(Face::Text, theme::kSmall, "★");
    fonts_.draw(c, Face::Text, theme::kSmall, rx, r.y + 9, "★", fav ? theme::arp : theme::line2);
    rx -= 4;
    for (int ch = 2; ch >= 0; --ch) {
      rx -= 5;
      const Rect d{rx, r.y + 4, 4, 4};
      if (e.facts.enabled[ch]) c.fillRound(d, 2, channelDot(ch));
      else c.strokeRound(d, 2, theme::text3);
      rx -= 1;
    }
    const std::string m = modesText(e.facts);
    rx -= 3 + fonts_.width(Face::Mono, theme::kTiny, m);
    fonts_.draw(c, Face::Mono, theme::kTiny, rx, r.y + 8, m, theme::text3);
    const bool loaded = li == synth_->patchIndex();
    const bool rowAudLoading = (synth_->auditionLoading() && synth_->auditionTargetIndex() == li) ||
                               (spaceHeld_ && auditionDebouncePatch_ == li);
    const bool rowAudPlaying = synth_->auditionPlaying() && synth_->auditionTargetIndex() == li;
    int nx = r.x + 4;
    if (rowAudLoading) {
      nx += fonts_.draw(c, Face::MonoBold, theme::kSmall, nx, r.y + 9, "…", theme::arp) + 2;
    } else if (rowAudPlaying) {
      nx += fonts_.draw(c, Face::MonoBold, theme::kSmall, nx, r.y + 9, "▶", theme::accent) + 2;
    }
    const std::string name = fitText(fonts_, Face::Mono, theme::kSmall, e.name, rx - nx - 4);
    fonts_.draw(c, Face::Mono, theme::kSmall, nx, r.y + 9, name, loaded ? theme::accentLight : theme::text);
  }
  if (v.empty()) fonts_.draw(c, Face::Text, theme::kBody, kMid.x + 6, kRowsY + 20, tr("patch.search_none"), theme::text3);
  drawPanel(c, kRightP, v.empty() ? -1 : v[static_cast<size_t>(sel)]);
}

void PatchScreen::drawSave(Canvas& c) {
  // Patch_Save: the title, NAME large, CATEGORY chips, TAGS, the facts; the
  // destination on the right.
  const bool typing = text_.active();
  std::string title = "SAVE";
  if (synth_ && synth_->patchIndex() >= 0)
    title = trf("save.title", {synth_->patchName() + (synth_->edited() ? " *" : "")});
  fonts_.draw(c, Face::Text, theme::kTiny + 1, 8, kTop + 7, fitText(fonts_, Face::Text, theme::kTiny + 1, title, 300), theme::accentLight);
  const int lx = 8, lw = 196;
  // NAME.
  const Rect nameR{lx, kTop + 11, lw, 20};
  const bool nameSel = st_.saveRow == SaveRow::Name;
  c.fillRound(nameR, 3, nameSel ? theme::accentBg2 : theme::surface);
  c.strokeRound(nameR, 3, nameSel ? theme::accent : theme::line2);
  fonts_.draw(c, Face::Mono, theme::kTiny, nameR.x + 5, nameR.y + 12, "NAME", theme::accentLight);
  const bool nameTyping = typing && typing_ == Typing::Name;
  const std::string name = nameTyping ? text_.text() : st_.name;
  const std::string nameShown = fitText(fonts_, Face::DisplayBold, theme::kTitle, name, nameR.w - 60);
  const int nw = fonts_.draw(c, Face::DisplayBold, theme::kTitle, nameR.x + 32, nameR.y + 14, nameShown, theme::text);
  if (nameTyping) {
    // v0.98.0.1: the caret at the cursor (it was always drawn at the end). A
    // name cut with an ellipsis shows the caret at the cut while the cursor
    // is in the hidden part.
    const size_t shownBytes = nameShown == name ? name.size() : nameShown.size() - std::string("…").size();
    const bool atEnd = text_.cursor() >= shownBytes;
    const int cx = atEnd ? nw + 1 : fonts_.width(Face::DisplayBold, theme::kTitle, name.substr(0, text_.cursor()));
    c.vline(nameR.x + 32 + cx, nameR.y + 4, nameR.bottom() - 5, theme::text);
  }
  char cnt[16];
  std::snprintf(cnt, sizeof cnt, "%d/%d", static_cast<int>(name.size()), og::kNameInputMax);
  fonts_.draw(c, Face::Mono, theme::kTiny, nameR.right() - 4 - fonts_.width(Face::Mono, theme::kTiny, cnt), nameR.y + 12, cnt,
              theme::text3);
  // CATEGORY.
  int y = kTop + 37;
  fonts_.draw(c, Face::Mono, theme::kTiny, lx, y, "CATEGORY", st_.saveRow == SaveRow::Category ? theme::accentLight : theme::text3);
  int x = lx;
  y += 3;
  for (int i = 0; i < og::kPatchCategoryCount; ++i) {
    const std::string t = og::kPatchCategories[i];
    const int w = fonts_.width(Face::MonoBold, theme::kTiny, t) + 6;
    if (x + w > lx + lw) {
      x = lx;
      y += 11;
    }
    const Rect b{x, y, w, 10};
    const bool on = i == st_.saveCategory;
    if (on) c.fillRound(b, 2, theme::accent);
    else c.strokeRound(b, 2, theme::line2);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, b.x + 3, b.y + 8, t, on ? theme::bg : theme::text2);
    x += w + 3;
  }
  if (st_.saveRow == SaveRow::Category) c.strokeRound({lx - 2, kTop + 39, lw + 4, y + 12 - (kTop + 39)}, 2, theme::accentLine);
  // TAGS.
  y += 18;
  fonts_.draw(c, Face::Mono, theme::kTiny, lx, y, "TAGS", st_.saveRow == SaveRow::Tags ? theme::accentLight : theme::text3);
  y += 3;
  x = lx;
  for (int i = 0; i <= static_cast<int>(st_.tags.size()); ++i) {
    const bool add = i == static_cast<int>(st_.tags.size());
    const bool tagTyping = add && typing && typing_ == Typing::Tag;
    const std::string t = add ? (tagTyping ? "#" + text_.withCaret() : tr("save.add_tag")) : "#" + st_.tags[static_cast<size_t>(i)] + " ×";
    const Face face = add && !tagTyping ? Face::Text : Face::MonoBold;
    const int w = fonts_.width(face, theme::kTiny + (add ? 1 : 0), t) + 6;
    if (x + w > lx + lw) break;
    const Rect b{x, y, w, 10};
    const bool sel = st_.saveRow == SaveRow::Tags && i == st_.tagSel;
    if (add && !sel) {
      for (int k = b.x; k < b.right(); k += 2) {
        c.blend(k, b.y, theme::line2);
        c.blend(k, b.bottom() - 1, theme::line2);
      }
    } else {
      c.strokeRound(b, 2, sel ? theme::accent : theme::line2);
    }
    fonts_.draw(c, face, theme::kTiny + (add ? 1 : 0), b.x + 3, b.y + 8, t, sel ? theme::text : theme::text2);
    x += w + 3;
  }
  // The facts (decided when saved).
  y += 18;
  if (synth_) {
    const og::PatchFacts f = og::patchFacts(synth_->patch());
    std::string s = modesText(f) + (f.voices > 1 ? " · POLY" : " · MONO");
    if (f.material) s += " · " + tr("patch.chip_material_need");
    if (f.imu) s += " · " + tr("patch.imu_used");
    if (f.camera) s += " · " + tr("patch.camera_used");
    // Under the tags, one line in the left column.
    fonts_.draw(c, Face::Text, theme::kTiny + 1, lx, std::min(y, kPagesR.y - 3),
                fitText(fonts_, Face::Text, theme::kTiny + 1, trf("save.auto", {s}), lw), theme::text3);
  }
  // The destination.
  const Rect d{213, kTop + 11, kScreenW - 213 - 8, 58};
  c.fillRound(d, 4, theme::surface);
  c.strokeRound(d, 4, theme::line2);
  fonts_.draw(c, Face::Text, theme::kTiny + 1, d.x + 5, d.y + 9, tr("save.dest"), theme::text3);
  Synth::SaveRequest r;
  r.name = st_.name;
  r.overwrite = st_.overwrite;
  const std::string file = synth_ ? std::filesystem::path(synth_->saveTarget(r)).filename().string() : "";
  static const char* const kFav[3] = {"save.fav_keep", "save.fav_on", "save.fav_off"};
  const std::string authorShown = typing && typing_ == Typing::Author ? text_.withCaret() : (st_.author.empty() ? "--" : st_.author);
  struct Line {
    const char* label;
    std::string value;
    SaveRow row;
    Color col;
  };
  const Line lines[4] = {{"MODE", tr(st_.overwrite ? "save.mode_over" : "save.mode_new"), SaveRow::Mode, theme::text},
                         {"FILE", file, SaveRow::kCount, theme::text},
                         {"AUTHOR", authorShown, SaveRow::Author, theme::text},
                         {"★", tr(kFav[st_.fav]), SaveRow::Fav, theme::arp}};
  for (int i = 0; i < 4; ++i) {
    const Rect rr{d.x + 2, d.y + 12 + i * 11, d.w - 4, 10};
    const bool sel = lines[i].row == st_.saveRow;
    if (sel) {
      c.fillRound(rr, 2, theme::accentBg);
      c.strokeRound(rr, 2, theme::accent);
    }
    fonts_.draw(c, Face::Mono, theme::kTiny, rr.x + 3, rr.y + 8, lines[i].label, sel ? theme::text : theme::text2);
    const int vw = rr.w - 6 - fonts_.width(Face::Mono, theme::kTiny, lines[i].label) - 6;
    const std::string v = fitText(fonts_, Face::Text, theme::kTiny + 1, lines[i].value, vw);
    fonts_.draw(c, Face::Text, theme::kTiny + 1, rr.right() - 3 - fonts_.width(Face::Text, theme::kTiny + 1, v), rr.y + 8, v,
                lines[i].col);
  }
  // The keys, wrapped into the three lines under the destination.
  const std::vector<std::string> hints = {fitText(fonts_, Face::Text, theme::kTiny + 1, tr("save.keys"), d.w),
                                          fitText(fonts_, Face::Text, theme::kTiny + 1, tr("save.rows_hint"), d.w),
                                          fitText(fonts_, Face::Text, theme::kTiny + 1, tr("save.type_hint"), d.w)};
  for (size_t k = 0; k < hints.size(); ++k)
    fonts_.draw(c, Face::Text, theme::kTiny + 1, d.x, d.bottom() + 11 + static_cast<int>(k) * 10, hints[k], theme::text3);
}

void PatchScreen::drawMenu(Canvas& c) {
  const int selIdx = selectedPatch();
  const bool hasSel = synth_ && selIdx >= 0;
  const bool isFactory = hasSel && synth_->library()[static_cast<size_t>(selIdx)].meta.factory;

  struct Item {
    const char* title;
    std::string desc;
    const char* icon;
    bool disabled;
    const char* badge;
  };
  const int histN = synth_ ? synth_->randomHistoryCount() : 0;
  const std::string histBadge = histN > 0 ? std::to_string(histN) : "";
  const Item items[5] = {
      {"NEW", tr("patch.menu_new"), "M12 5v14M5 12h14", false, ""},
      {"DUPLICATE", tr("patch.menu_dup"), "M8 8h12v12H8zM4 4h12v2M4 4v12h2", !hasSel, ""},
      {"DELETE", isFactory ? tr("patch.menu_del_factory") : tr("patch.menu_del"), "M5 12h14", !hasSel || isFactory,
       (hasSel && !isFactory) ? "DEL" : ""},
      {"RANDOM", tr("patch.menu_rand"), "M4 4h16v16H4zM9 9h.01M15 9h.01M12 12h.01M9 15h.01M15 15h.01", false, ""},
      {"PREV RAND", tr("patch.menu_prev_rand"), "M9 14L4 9l5-5M4 9h10.5a5.5 5.5 0 0 1 0 11H11", histN == 0,
       histBadge.c_str()},
  };

  c.fillRect(kBody, theme::bg, 0.45f);

  const int w = 236;
  const int rowH = 16;
  const int h = 10 + 5 * rowH + 13;
  const int x = std::min(kScreenW - w - 8, std::max(8, kSoftX[3] - w / 2));
  const int y = std::max(kHeaderH + 2, kSoftTop - h - 4);
  const Rect box{x, y, w, h};

  c.glow(box, 4, theme::accent, 3, 0.35f);
  c.fillRound(box, 4, theme::surface2);
  c.strokeRound(box, 4, theme::accent);

  for (int i = 0; i < 5; ++i) {
    const Rect r{box.x + 4, box.y + 4 + i * rowH, box.w - 8, rowH - 2};
    const bool isSel = (i == menuRow_);
    if (isSel) {
      c.fillRound(r, 2, theme::accentBg);
      c.strokeRound(r, 2, items[i].disabled ? theme::line2 : theme::accent);
    }
    const Color fg = items[i].disabled ? theme::text3 : (isSel ? theme::text : theme::text2);
    const Color iconCol = items[i].disabled ? theme::text3 : (isSel ? theme::accentLight : theme::text2);
    drawPathIcon(c, items[i].icon, r.x + 8, r.y + r.h / 2, 9, iconCol);
    fonts_.draw(c, Face::MonoBold, theme::kSmall, r.x + 17, r.y + 10, items[i].title, fg);
    const int descX = r.x + 74;
    const int badgeW = items[i].badge[0] ? fonts_.width(Face::Mono, theme::kTiny, items[i].badge) + 8 : 0;
    const std::string desc = fitText(fonts_, Face::Text, theme::kTiny + 1, items[i].desc, r.right() - descX - badgeW - 3);
    fonts_.draw(c, Face::Text, theme::kTiny + 1, descX, r.y + 10, desc, theme::text3);
    if (items[i].badge[0]) {
      const int bw = fonts_.width(Face::Mono, theme::kTiny, items[i].badge) + 4;
      const Rect br{r.right() - bw - 2, r.y + 2, bw, 10};
      c.strokeRound(br, 2, theme::line2);
      fonts_.draw(c, Face::Mono, theme::kTiny, br.x + 2, br.y + 8, items[i].badge, theme::text3);
    }
  }
  fonts_.draw(c, Face::Text, theme::kTiny + 1, box.x + 6, box.bottom() - 5,
              fitText(fonts_, Face::Text, theme::kTiny + 1, tr("patch.menu_keys"), box.w - 12), theme::text3);
}

void PatchScreen::drawConfirm(Canvas& c) {
  std::vector<std::pair<std::string, Color>> lines;
  if (confirm_ == Confirm::Load) {
    lines.push_back({tr("patch.unsaved_load"), theme::text});
    lines.push_back({tr("patch.confirm_load_keys"), theme::accentLight});
  } else if (confirm_ == Confirm::Overwrite) {
    Synth::SaveRequest r;
    r.name = st_.name;
    r.overwrite = st_.overwrite;
    const std::string fn = synth_ ? std::filesystem::path(synth_->saveTarget(r)).filename().string() : std::string();
    lines.push_back({trf("save.exists", {fn}), theme::text});
    lines.push_back({tr("save.confirm_keys"), theme::accentLight});
  } else if (confirm_ == Confirm::New) {
    lines.push_back({tr("patch.unsaved_new"), theme::text});
    lines.push_back({tr("patch.confirm_new_keys"), theme::accentLight});
  } else if (confirm_ == Confirm::Random) {
    lines.push_back({tr("patch.unsaved_rand"), theme::text});
    lines.push_back({tr("patch.confirm_rand_keys"), theme::accentLight});
  } else if (confirm_ == Confirm::UndoRandom) {
    lines.push_back({tr("patch.unsaved_undo"), theme::text});
    lines.push_back({tr("patch.confirm_undo_keys"), theme::accentLight});
  } else if (confirm_ == Confirm::Delete) {
    lines.push_back({trf("patch.delete_ask", {confirmName_}), theme::text});
    if (confirmLoaded_) lines.push_back({tr("patch.delete_loaded"), theme::arp});
    lines.push_back({tr("patch.confirm_delete_keys"), theme::accentLight});
  }
  const int w = 264;
  const int h = 10 + static_cast<int>(lines.size()) * 13;
  const Rect r{(kScreenW - w) / 2, kBody.y + (kBody.h - h) / 2, w, h};
  c.fillRect(kBody, theme::bg, 0.65f);
  c.glow(r, 4, theme::accent, 3, 0.45f);
  c.fillRound(r, 4, theme::surface2);
  c.strokeRound(r, 4, theme::accent);
  int y = r.y + 15;
  for (size_t i = 0; i < lines.size(); ++i) {
    const int px = i == 0 ? theme::kBody : (theme::kTiny + 1);
    fonts_.draw(c, Face::Text, px, r.x + 8, y, fitText(fonts_, Face::Text, px, lines[i].first, w - 16), lines[i].second);
    y += 13;
  }
}

void PatchScreen::draw(Canvas& c, double ms) {
  (void)ms;
  switch (st_.page) {
    case Page::List: drawList(c); break;
    case Page::Save: drawSave(c); break;
    case Page::Card: drawCard(c); break;
    case Page::Waves: drawWaves(c); break;
  }
  drawPages(c);
  if (!message_.empty()) {
    drawToast(c, fonts_, message_, theme::accent, kBody, kSoftTop - 5);
  }
  if (menuOpen_ && st_.page == Page::List) drawMenu(c);
  if (confirm_ != Confirm::None) drawConfirm(c);
  if (picker_ != Picker::None) drawPicker(c);
}


// --- CARD (v0.95.1, Patch_Card) ------------------------------------------------------

void PatchScreen::cardPreview() {
  // The card as og_card makes it (the text in the UI faces), from the last
  // exported sound or the patch's thumbnail; shrunk to 120 x 63 for the screen.
  previewDirty_ = false;
  if (!synth_) return;
  og::ImageData spectro = lastSpectro_;
  if (spectro.width == 0 && synth_->patchIndex() >= 0) {
    const og::ImageData* t = thumb(synth_->patchIndex());
    if (t) spectro = *t;
  }
  og::CardOptions opt;
  opt.caption = "C4  3.0 s";
  opt.text = &cardText_;
  const og::PatchMeta meta = synth_->meta();
  opt.meta = &meta;
  og::Patch p = synth_->patch();
  p.setName(synth_->patchName().c_str());
  if (!og::makePatchCard(p, spectro, opt, card_)) return;
  cardBytes_ = og::encodePatchCardPng(card_).size();
  previewW_ = 120;
  previewH_ = previewW_ * card_.height / card_.width;
  preview_.assign(static_cast<size_t>(previewW_ * previewH_ * 3), 0);
  for (int y = 0; y < previewH_; ++y)
    for (int x = 0; x < previewW_; ++x) {
      // A box average of the card's pixels under this one (every second one).
      const int x0 = x * card_.width / previewW_, x1 = (x + 1) * card_.width / previewW_;
      const int y0 = y * card_.height / previewH_, y1 = (y + 1) * card_.height / previewH_;
      int sum[3] = {0, 0, 0}, n = 0;
      for (int yy = y0; yy < y1; yy += 2)
        for (int xx = x0; xx < x1; xx += 2) {
          const uint8_t* s = &card_.rgb[(static_cast<size_t>(yy) * static_cast<size_t>(card_.width) + static_cast<size_t>(xx)) * 3];
          for (int k = 0; k < 3; ++k) sum[k] += s[k];
          ++n;
        }
      for (int k = 0; k < 3; ++k)
        preview_[(static_cast<size_t>(y) * static_cast<size_t>(previewW_) + static_cast<size_t>(x)) * 3 + static_cast<size_t>(k)] =
            static_cast<uint8_t>(n ? sum[k] / n : 0);
    }
}

void PatchScreen::cardExport(double ms) {
  // The sound (C4 3 s, as og_card) on a thread; the picture and the file on
  // this thread when it is done (the glyph cache is the UI's).
  if (!synth_ || cardWorker_.joinable()) return;
  cardPatch_ = synth_->patch();
  cardPatch_.setName(synth_->patchName().c_str());
  cardMeta_ = synth_->meta();
  cardStop_ = false;
  cardDone_ = false;
  cardOk_ = false;
  const std::string dir = synth_->resourceDir();
  cardWorker_ = std::thread([this, dir, confined = synth_->confined()] {
    og::FileResourceLoader loader(dir.empty() ? std::string(".") : dir, confined);
    cardOk_ = og::renderSpectrogramImage(cardPatch_, &loader, 3.0, 4.5, 0, cardSpectro_, &cardStop_, nullptr);
    cardDone_ = true;
  });
  say(tr("card.exporting"), ms);
  messageUntil_ = 1e300;
}

void PatchScreen::cardWork(double ms) {
  cardWorker_.join();
  og::clearWriteFault();
  if (!cardOk_) {
    std::fprintf(stderr, "save: the card's spectrogram could not be rendered\n");
    say(failedText("save.failed"), ms);
    return;
  }
  og::CardOptions opt;
  opt.caption = "C4  3.0 s";
  opt.text = &cardText_;
  opt.meta = &cardMeta_;
  og::PatchCard card;
  std::string err;
  const std::string folder = (synth_->resourceDir().empty() ? std::string(".") : synth_->resourceDir()) + "/Cards";
  std::error_code ec;
  std::filesystem::create_directories(folder, ec);
  const std::string path = folder + "/" + og::patchFileStem(cardPatch_.name.data()) + ".png";
  if (!og::makePatchCard(cardPatch_, cardSpectro_, opt, card, &err)) {
    std::fprintf(stderr, "save: %s\n", err.c_str());
    say(failedText("save.failed"), ms);
    return;
  }
  auto shared = std::make_shared<const og::PatchCard>(std::move(card));
  synth_->startSave(
      [path, shared](std::string& e) { return og::writePatchCard(path, *shared, &e); },
      [this, path, ms](bool ok, const std::string&) {
        const std::string text =
            ok ? trf("card.exported", {"Cards/" + std::filesystem::path(path).filename().string()}) : failedText("save.failed");
        if (ok) {
          lastSpectro_ = cardSpectro_;
          previewDirty_ = true;
        }
        say(text, std::max(ms, now_));
        synth_->noteSave(ok, text);
      },
      &saveOwner_);
}

void PatchScreen::cardImport(const std::string& path, double ms) {
  // v0.99.21: read and decode the card on a worker thread so large phone photos
  // do not freeze the UI thread while "Loading..." is shown.
  if (!synth_ || importWorker_.joinable()) return;
  importDone_ = false;
  importResult_.reset();
  importWorker_ = std::thread([this, path] {
    importResult_ = std::make_unique<og::CardReadResult>(og::readPatchCard(path));
    importDone_ = true;
  });
  say(tr("card.importing"), ms);
  messageUntil_ = 1e300;
}

void PatchScreen::importWork(double ms) {
  importWorker_.join();
  std::unique_ptr<og::CardReadResult> rp = std::move(importResult_);
  if (!rp) return;
  const og::CardReadResult& r = *rp;
  if (!r.ok) {
    cardProblem_ = r.newer ? tr("card.problem_newer") : !r.isCard ? tr("card.problem_notcard") : trf("card.problem_error", {r.error});
    say(cardProblem_, ms);
    return;
  }
  std::vector<std::string> warnings;
  if (!synth_->setPatchFromCard(r.patch, r.meta, &warnings)) return;
  cardProblem_.clear();
  lastSpectro_ = og::ImageData{};
  previewDirty_ = true;
  if (!r.resources.empty()) say(trf("card.import_material", {r.resources.front()}), ms);
  else say(trf("card.imported", {synth_->patchName()}), ms);
}

void PatchScreen::handleCard(const KeyAction& a, double ms) {
  (void)ms;
  if (a.type == KeyAction::Press && a.key == Key::Esc) st_.focus = Focus::Pages;
}

// --- The file picker -----------------------------------------------------------------

void PatchScreen::openPicker(Picker p, double ms) {
  if (!synth_) return;
  namespace fs = std::filesystem;
  const std::string base = synth_->resourceDir().empty() ? std::string(".") : synth_->resourceDir();
  pickFiles_.clear();
  std::error_code ec;
  // v0.98.8.4 (SPEC 19 #124 Q12): a user wave comes from Samples/ or Tables/
  // (the cycles SMP > TABLE's 1 WAVE makes); listed with their folder.
  const std::vector<std::string> folders = p == Picker::Card ? std::vector<std::string>{"Cards"} : std::vector<std::string>{"Samples", "Tables"};
  for (const std::string& sub : folders) {
    std::vector<std::string> names;
    for (const auto& e : fs::directory_iterator(base + "/" + sub, ec)) {
      std::string x = e.path().extension().string();
      for (char& ch : x) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
      const std::string name = e.path().filename().string();
      // v0.99.21: patch cards can also be photos (.jpg / .jpeg) read via QR.
      const bool okExt = p == Picker::Card ? (x == ".png" || x == ".jpg" || x == ".jpeg")
                                           : (x == ".wav" || (sub == "Samples" && og::isAiffExt(x)));
      if (e.is_regular_file(ec) && okExt && name[0] != '.') names.push_back(p == Picker::Card ? name : sub + "/" + name);
    }
    std::sort(names.begin(), names.end());
    pickFiles_.insert(pickFiles_.end(), names.begin(), names.end());
  }
  if (pickFiles_.empty()) {
    say(tr(p == Picker::Card ? "card.no_cards" : "waves.no_wav"), ms);
    return;
  }
  picker_ = p;
  pickRow_ = 0;
}

void PatchScreen::handlePicker(const KeyAction& a, double ms) {
  if (a.type == KeyAction::Release) return;
  const Arrow ar = arrowOf(a.key);
  const int n = static_cast<int>(pickFiles_.size());
  if (ar == Arrow::Up || ar == Arrow::Down) {
    pickRow_ = std::clamp(pickRow_ + (ar == Arrow::Up ? -1 : 1), 0, n - 1);
  } else if (a.type == KeyAction::Press && a.key == Key::Esc) {
    picker_ = Picker::None;
  } else if (a.type == KeyAction::Press && a.key == Key::Enter && n > 0) {
    const std::string file = pickFiles_[static_cast<size_t>(pickRow_)];
    const Picker p = picker_;
    picker_ = Picker::None;
    const std::string base = synth_->resourceDir().empty() ? std::string(".") : synth_->resourceDir();
    if (p == Picker::Card) cardImport(base + "/Cards/" + file, ms);
    else synth_->setWaveSlot(st_.wave, file);  // v0.98.8.4: "Samples/x.wav" / "Tables/y.wav"
  }
}

void PatchScreen::drawPicker(Canvas& c) {
  const Rect r{40, 26, kScreenW - 80, 100};
  c.fillRect(kBody, theme::bg, 0.55f);
  c.fillRound(r, 4, theme::surface2);
  c.strokeRound(r, 4, theme::accent);
  fonts_.draw(c, Face::Text, theme::kTiny + 1, r.x + 6, r.y + 10,
              tr(picker_ == Picker::Card ? "card.pick_title" : "waves.pick_wav"), theme::accentLight);
  const int shown = 8, n = static_cast<int>(pickFiles_.size());
  const int top = std::clamp(pickRow_ - shown + 1, 0, std::max(0, n - shown));
  for (int k = 0; k < shown && top + k < n; ++k) {
    const int i = top + k;
    const Rect rr{r.x + 4, r.y + 14 + k * 10, r.w - 8, 9};
    if (i == pickRow_) {
      c.fillRound(rr, 2, theme::accentBg);
      c.strokeRound(rr, 2, theme::accent);
    }
    fonts_.draw(c, Face::Mono, theme::kTiny, rr.x + 3, rr.y + 7,
                fitText(fonts_, Face::Mono, theme::kTiny, pickFiles_[static_cast<size_t>(i)], rr.w - 6), theme::text);
  }
}

void PatchScreen::drawCard(Canvas& c) {
  if (previewDirty_) cardPreview();
  // Left: the card, and what it is.
  const Rect pr{8, kTop + 1, previewW_ + 2, previewH_ + 2};
  c.strokeRound(pr, 3, theme::accent);
  for (int y = 0; y < previewH_; ++y)
    for (int x = 0; x < previewW_; ++x) {
      const uint8_t* s = &preview_[(static_cast<size_t>(y) * static_cast<size_t>(previewW_) + static_cast<size_t>(x)) * 3];
      c.blend(pr.x + 1 + x, pr.y + 1 + y, rgbColor(s[0], s[1], s[2]));
    }
  // v0.96: the card is shared as its PNG (the QR code is in it; SPEC 19 #84).
  const std::vector<std::string> desc = wrapText(fonts_, Face::Text, theme::kTiny + 1, tr("card.share_hint"), 122, 5);
  for (size_t k = 0; k < desc.size(); ++k)
    fonts_.draw(c, Face::Text, theme::kTiny + 1, 8, pr.bottom() + 9 + 9 * static_cast<int>(k), desc[k], theme::text3);
  // Right: the facts.
  const int rx = 134, rw = kScreenW - rx - 8;
  fonts_.draw(c, Face::Text, theme::kTiny + 1, rx, kTop + 7, fitText(fonts_, Face::Text, theme::kTiny + 1, tr("card.title"), rw),
              theme::accentLight);
  char size[48];
  std::snprintf(size, sizeof size, "%d × %d · %zu KB", card_.width, card_.height, (cardBytes_ + 512) / 1024);
  const std::string file = synth_ ? "Cards/" + og::patchFileStem(synth_->patchName()) + ".png" : "";
  const std::string files =
      card_.resources.empty() ? tr("card.files_none") : trf("card.files_need", {std::to_string(card_.resources.size())});
  struct Line {
    const char* label;
    std::string value;
    Color col;
  };
  const Line lines[5] = {{"FILE", file, theme::text},
                         {"SIZE", size, theme::text},
                         {"QR", tr(card_.qrVersion > 0 ? "card.qr_in" : "card.qr_out"), card_.qrVersion > 0 ? theme::chB : theme::arp},
                         {"FILES", files, theme::text},
                         {"FORMAT", "format " + std::to_string(og::kCardFormat), theme::text}};
  for (int i = 0; i < 5; ++i) {
    const Rect rr{rx, kTop + 10 + i * 10, rw, 9};
    if (i == 0) c.strokeRound(rr, 2, theme::accent);
    fonts_.draw(c, Face::Mono, theme::kTiny, rr.x + 3, rr.y + 7, lines[i].label, theme::text2);
    const int vw = rr.w - 8 - fonts_.width(Face::Mono, theme::kTiny, lines[i].label) - 6;
    const std::string v = fitText(fonts_, Face::Text, theme::kTiny + 1, lines[i].value, vw);
    fonts_.draw(c, Face::Text, theme::kTiny + 1, rr.right() - 3 - fonts_.width(Face::Text, theme::kTiny + 1, v), rr.y + 7, v,
                lines[i].col);
  }
  // The box: why the last card could not be read (v0.99.34: only then).
  if (cardProblem_.empty()) return;
  const Rect box{rx, kTop + 61, rw, 38};
  c.fillRound(box, 3, theme::accentBg2);
  c.strokeRound(box, 3, theme::accentLine);
  fonts_.draw(c, Face::Text, theme::kTiny + 1, box.x + 5, box.y + 9,
              fitText(fonts_, Face::Text, theme::kTiny + 1, tr("card.problem_title"), box.w - 10), theme::accentLight);
  const std::vector<std::string> lines2 = wrapText(fonts_, Face::Text, theme::kTiny + 1, cardProblem_, box.w - 10, 3);
  for (size_t k = 0; k < lines2.size(); ++k)
    fonts_.draw(c, Face::Text, theme::kTiny + 1, box.x + 5, box.y + 18 + 9 * static_cast<int>(k), lines2[k], theme::text2);
}

// --- WAVES (v0.95.1, Patch_Waves) ------------------------------------------------------

void PatchScreen::openWaves(int wave) {
  int w = wave - 1;
  if (w < 0 && synth_) {  // the first free one
    w = 0;
    for (int i = 0; i < og::config::kNumUserWaves; ++i)
      if (synth_->patch().waves[static_cast<size_t>(i)].empty()) {
        w = i;
        break;
      }
  }
  st_.wave = std::clamp(w, 0, og::config::kNumUserWaves - 1);
  st_.page = Page::Waves;
  st_.focus = Focus::List;
  st_.waveRows = false;
}

std::string PatchScreen::waveKind(const std::string& src) const {
  if (src.rfind("builtin:", 0) == 0) return tr("waves.kind_builtin");
  if (src.rfind("image:", 0) == 0) return tr("waves.kind_image");
  return "WAV";
}

std::string PatchScreen::waveName(const std::string& src) const {
  if (src.rfind("builtin:", 0) == 0) return src.substr(8);
  if (src.rfind("image:", 0) == 0) {
    const size_t q = src.find("row=");
    return "img" + std::to_string(std::atoi(src.c_str() + 6)) +
           (q != std::string::npos ? " r" + std::to_string(std::atoi(src.c_str() + q + 4) + 1) : "");
  }
  return std::filesystem::path(src).filename().string();
}

void PatchScreen::changeWaveRow(int dir, bool big) {
  if (!synth_) return;
  const std::string src = synth_->patch().waves[static_cast<size_t>(st_.wave)].source.data();
  if (st_.waveRow == 1 && src.rfind("image:", 0) == 0) {  // ROW 1..128
    const size_t q = src.find("row=");
    const int row = q != std::string::npos ? std::atoi(src.c_str() + q + 4) : 63;
    const int nr = std::clamp(row + dir * (big ? 10 : 1), 0, 127);
    synth_->setWaveSlot(st_.wave, src.substr(0, src.find('?')) + "?row=" + std::to_string(nr));
  } else if (st_.waveRow == 0 && src.rfind("builtin:", 0) == 0) {  // SOURCE: the built-in waves
    int cur = 0;
    for (int k = 0; k < og::kBuiltinWaveCount; ++k)
      if (src == std::string("builtin:") + og::builtinWaveName(k)) cur = k;
    synth_->setWaveSlot(st_.wave,
                        std::string("builtin:") + og::builtinWaveName((cur + dir + og::kBuiltinWaveCount) % og::kBuiltinWaveCount));
  }
}

void PatchScreen::handleWaves(const KeyAction& a, double ms) {
  (void)ms;
  const Arrow ar = arrowOf(a.key);
  const bool press = a.type == KeyAction::Press;
  if (st_.waveRows) {
    if (ar == Arrow::Up || ar == Arrow::Down) st_.waveRow = std::clamp(st_.waveRow + (ar == Arrow::Up ? -1 : 1), 0, 1);
    else if (ar == Arrow::Left || ar == Arrow::Right) changeWaveRow(ar == Arrow::Left ? -1 : 1, a.shift());
    else if (press && (a.key == Key::Esc || a.key == Key::Enter)) st_.waveRows = false;
    return;
  }
  const int col = st_.wave % 4, row = st_.wave / 4;
  if (ar == Arrow::Left) st_.wave = row * 4 + std::max(0, col - 1);
  else if (ar == Arrow::Right) st_.wave = row * 4 + std::min(3, col + 1);
  else if (ar == Arrow::Up || ar == Arrow::Down) st_.wave = (ar == Arrow::Up ? 0 : 4) + col;
  else if (press && a.key == Key::Enter) st_.waveRows = true;
  else if (press && a.key == Key::Esc) st_.focus = Focus::Pages;
  if (ar != Arrow::None) clearWave_ = -1;
}

void PatchScreen::drawWaves(Canvas& c) {
  if (!synth_) return;
  const og::Patch& p = synth_->patch();
  const og::PatchResources* res = synth_->resources();
  int used = 0;
  for (const auto& w : p.waves) used += w.empty() ? 0 : 1;
  fonts_.draw(c, Face::Text, theme::kTiny + 1, 8, kTop + 7,
              fitText(fonts_, Face::Text, theme::kTiny + 1, "USER WAVES · " + trf("waves.title", {std::to_string(used)}), 300),
              theme::accentLight);
  for (int i = 0; i < og::config::kNumUserWaves; ++i) {
    const Rect r{8 + (i % 4) * 51, kTop + 10 + (i / 4) * 45, 47, 41};
    const std::string src = p.waves[static_cast<size_t>(i)].source.data();
    const bool sel = i == st_.wave;
    char num[4];
    std::snprintf(num, sizeof num, "%d", i + 1);
    if (src.empty()) {
      for (int x = r.x; x < r.right(); x += 3) {
        c.blend(x, r.y, sel ? theme::accent : theme::line2);
        c.blend(x, r.bottom() - 1, sel ? theme::accent : theme::line2);
      }
      for (int y = r.y; y < r.bottom(); y += 3) {
        c.blend(r.x, y, sel ? theme::accent : theme::line2);
        c.blend(r.right() - 1, y, sel ? theme::accent : theme::line2);
      }
      fonts_.draw(c, Face::Mono, theme::kSmall, r.x + r.w / 2 - 2, r.y + 18, num, theme::text3);
      const std::string e = tr("waves.empty");
      fonts_.draw(c, Face::Text, theme::kTiny + 1, r.x + (r.w - fonts_.width(Face::Text, theme::kTiny + 1, e)) / 2, r.y + 31, e,
                  theme::text3);
      continue;
    }
    if (sel && !st_.waveRows) c.glow(r, 3, theme::accent, 2, 0.35f);
    c.fillRound(r, 3, sel ? theme::accentBg : theme::accentBg2);
    c.strokeRound(r, 3, sel ? theme::accent : theme::accentLine);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, r.x + 3, r.y + 8, num, theme::text);
    const std::string kind = waveKind(src);
    fonts_.draw(c, Face::Text, theme::kTiny, r.right() - 3 - fonts_.width(Face::Text, theme::kTiny, kind), r.y + 8, kind, theme::text3);
    // One cycle of the wave (as the engine has it: DC out, peak 1).
    const og::MipWave* mw = res ? res->waves[static_cast<size_t>(i)] : nullptr;
    const Rect g{r.x + 3, r.y + 12, r.w - 6, 18};
    if (mw) {
      float px = 0.0f, py = 0.0f;
      for (int x = 0; x <= g.w; ++x) {
        const float v = mw->read(0, static_cast<double>(x) / (g.w + 1));
        const float X = static_cast<float>(g.x + x), Y = static_cast<float>(g.y) + static_cast<float>(g.h) * 0.5f - v * static_cast<float>(g.h) * 0.45f;
        if (x > 0) c.line(px, py, X, Y, theme::accentLight, 1.0f, 1.2f);
        px = X;
        py = Y;
      }
    } else {
      fonts_.draw(c, Face::Text, theme::kTiny, g.x, g.y + 12, tr("waves.missing"), theme::text3);
    }
    fonts_.draw(c, Face::Mono, theme::kTiny, r.x + 3, r.bottom() - 3, fitText(fonts_, Face::Mono, theme::kTiny, waveName(src), r.w - 6),
                theme::text2);
  }
  // The selected wave.
  const Rect d{213, kTop + 10, kScreenW - 213 - 8, 86};
  c.fillRound(d, 4, theme::surface);
  c.strokeRound(d, 4, theme::line2);
  const std::string src = p.waves[static_cast<size_t>(st_.wave)].source.data();
  fonts_.draw(c, Face::MonoBold, theme::kSmall, d.x + 5, d.y + 10, "WAVE " + std::to_string(st_.wave + 1), theme::accentLight);
  const std::vector<std::string> uses = synth_->waveUses(st_.wave);
  std::string rowText = "--";
  if (src.rfind("image:", 0) == 0) {
    const size_t q = src.find("row=");
    rowText = std::to_string((q != std::string::npos ? std::atoi(src.c_str() + q + 4) : 63) + 1) + " / 128";
  }
  struct Line {
    const char* label;
    std::string value;
    Color col;
  };
  const Line lines[4] = {{"SOURCE", src.empty() ? "--" : waveName(src), theme::text},
                         {"ROW", rowText, theme::text},
                         {"NORMALIZE", "ON", theme::text3},
                         {"USED BY", std::to_string(uses.size()), theme::arp}};
  for (int i = 0; i < 4; ++i) {
    const Rect rr{d.x + 2, d.y + 14 + i * 10, d.w - 4, 9};
    const bool sel = st_.waveRows && i == st_.waveRow;
    if (sel) {
      c.fillRound(rr, 2, theme::accentBg);
      c.strokeRound(rr, 2, theme::accent);
    }
    fonts_.draw(c, Face::Mono, theme::kTiny, rr.x + 3, rr.y + 7, lines[i].label, i == 2 ? theme::text3 : theme::text2);
    const std::string v = fitText(fonts_, Face::Mono, theme::kTiny, lines[i].value, rr.w - 50);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, rr.right() - 3 - fonts_.width(Face::MonoBold, theme::kTiny, v), rr.y + 7, v,
                lines[i].col);
  }
  std::string useText = uses.empty() ? tr("waves.used_none") : "";
  for (size_t k = 0; k < uses.size(); ++k) useText += (k ? " · " : "") + uses[k];
  const std::vector<std::string> ul = wrapText(fonts_, Face::Text, theme::kTiny + 1, useText, d.w - 10, 2);
  for (size_t k = 0; k < ul.size(); ++k)
    fonts_.draw(c, Face::Text, theme::kTiny + 1, d.x + 5, d.y + 64 + 10 * static_cast<int>(k), ul[k], theme::text3);
}
}  // namespace og::ui
