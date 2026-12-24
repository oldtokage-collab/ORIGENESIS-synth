#include "smp.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <thread>

#include "disk_writer.h"
#include "i18n.h"
#include "patch_card.h"

namespace og::ui {

namespace {

constexpr int kColX = 7, kColW = 50, kColY = 21, kColH = 13, kColPitch = 14;
constexpr int kBodyX = 63, kBodyR = 312;
constexpr int kListRows = 7;
const char* const kPageNames[] = {"FILES", "REC", "EDIT", "TABLE", "MISSING"};  // v0.99.8: MISSING
const char* const kFolderChips[] = {"SAMPLES", "TAPES", "TABLES"};
const char* const kMicStarts[] = {"MANUAL", "THRESHOLD"};
const char* const kResStarts[] = {"MANUAL", "NOTE", "BARS"};
const int kBarChoices[] = {1, 2, 4, 8, 16};

float toDb(float x) { return x > 1e-6f ? 20.0f * std::log10(x) : -120.0f; }

std::string sizeText(uint64_t bytes) {
  char buf[32];
  const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
  if (mb >= 1024.0)
    std::snprintf(buf, sizeof buf, "%.1f GB", mb / 1024.0);
  else if (mb >= 10.0)
    std::snprintf(buf, sizeof buf, "%.0f MB", mb);
  else
    std::snprintf(buf, sizeof buf, "%.1f MB", mb);
  return buf;
}

std::string secondsText(double s) {
  char buf[24];
  std::snprintf(buf, sizeof buf, s < 10.0 ? "%.1fs" : "%.0fs", s);
  return buf;
}

}  // namespace

SmpScreen::SmpScreen(Fonts& fonts, Synth* synth)
    : fonts_(fonts), synth_(synth), preview_(synth ? &synth->engine() : nullptr) {
  if (!synth_) return;
  recorder_ = std::make_unique<og::Recorder>(synth_->engine());
  // v0.98.8.1: REC as it was left (settings.json "rec").
  const og::DeviceSettings& d = synth_->device();
  source_ = d.recSource;
  micStart_ = d.recMicStart;
  resStart_ = d.recResampleStart;
  threshDb_ = d.recThresholdDb;
  bars_ = d.recBars;
}

void SmpScreen::saveRec() {
  if (!synth_) return;
  og::DeviceSettings d = synth_->device();
  if (d.recSource == source_ && d.recMicStart == micStart_ && d.recResampleStart == resStart_ && d.recThresholdDb == threshDb_ &&
      d.recBars == bars_)
    return;
  d.recSource = source_;
  d.recMicStart = micStart_;
  d.recResampleStart = resStart_;
  d.recThresholdDb = threshDb_;
  d.recBars = bars_;
  synth_->setDevice(d);  // saves settings.json
}

SmpScreen::~SmpScreen() {
  if (recorder_) recorder_->cancel();
  useJob_.wait();
  loadJob_.wait();
  editJob_.wait();  // v0.98.8.5.1 (Gemini's review #14): EDIT's and TABLE's too
  trackJob_.wait();
  tableJob_.wait();
  findStop_->store(true);  // v0.99.8: a MISSING search ends at once
  findJob_.wait();
}

void SmpScreen::waitJobs() {
  lists_.wait();
  refreshFiles();
  useJob_.wait();
  loadJob_.wait();
  editJob_.wait();
  trackJob_.wait();
  tableJob_.wait();
  // v0.99.8: the search's result is kept for update() (wait() would join and drop it).
  while (!findJob_.finished()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  update(now_, shown_);
}

std::string SmpScreen::dataDir() const {
  if (!synth_ || synth_->resourceDir().empty()) return ".";
  return synth_->resourceDir();
}

std::string SmpScreen::takePath() const { return dataDir() + "/Samples/.rec_take.wav"; }

void SmpScreen::say(const std::string& m, double ms, double holdMs) {
  message_ = m;
  messageUntil_ = ms + holdMs;
}

std::vector<float> SmpScreen::peaksOf(const og::WavData& d, int columns) {
  std::vector<float> p(static_cast<size_t>(columns), 0.0f);
  if (d.samples.empty()) return p;
  const size_t n = d.samples[0].size();
  if (n == 0) return p;
  for (int x = 0; x < columns; ++x) {
    const size_t a = n * static_cast<size_t>(x) / static_cast<size_t>(columns);
    const size_t b = std::max(a + 1, n * static_cast<size_t>(x + 1) / static_cast<size_t>(columns));
    float m = 0.0f;
    for (const std::vector<float>& ch : d.samples)
      for (size_t i = a; i < b && i < ch.size(); ++i) m = std::max(m, std::fabs(ch[i]));
    p[static_cast<size_t>(x)] = std::min(1.0f, m);
  }
  return p;
}

// --- FILES ---------------------------------------------------------------------

void SmpScreen::refreshFiles() {
  // The selected file stays selected when the list is read again.
  std::string keep = selectRel_;
  if (keep.empty() && !firstRow_) {
    if (const og::MaterialFile* f = selected()) keep = f->rel;
    else if (const std::string* d = selectedDir()) keep = "dir:" + *d;
  }
  if (lists_.known(folder_) && !lists_.exists(folder_) && !lists_.sub(folder_).empty()) {
    lists_.setSub(folder_, "");  // v0.99.8: the folder is gone (moved, deleted): the top
    lists_.request(dataDir(), MaterialLists::bit(folder_));
  }
  files_ = lists_.list(folder_);
  dirs_ = lists_.folders(folder_);
  hasUp_ = !lists_.sub(folder_).empty();
  // v0.98.8.5.1: the files of a folder under Tapes/ stay together in every order.
  if (sort_ == 1)
    std::stable_sort(files_.begin(), files_.end(), [](const og::MaterialFile& a, const og::MaterialFile& b) {
      return a.folder != b.folder ? og::materialOrder(a, b) : a.mtime > b.mtime;
    });
  else if (sort_ == 2)
    std::stable_sort(files_.begin(), files_.end(), [](const og::MaterialFile& a, const og::MaterialFile& b) {
      return a.folder != b.folder ? og::materialOrder(a, b) : a.seconds() > b.seconds();
    });
  if (!keep.empty()) {
    for (size_t i = 0; i < files_.size(); ++i)
      if (files_[i].rel == keep) {
        fileRow_ = firstFileRow() + static_cast<int>(i);
        if (keep == selectRel_) selectRel_.clear();
        break;
      }
    for (size_t i = 0; i < dirs_.size(); ++i)
      if ("dir:" + dirs_[i] == keep) {
        fileRow_ = (hasUp_ ? 1 : 0) + static_cast<int>(i);
        if (keep == selectRel_) selectRel_.clear();
        break;
      }
  }
  if (firstRow_ && lists_.known(folder_)) {  // v0.99.9: the entered folder's first entry
    fileRow_ = hasUp_ && rowCount() > 1 ? 1 : 0;
    fileTop_ = 0;
    firstRow_ = false;
  }
  fileRow_ = std::clamp(fileRow_, 0, std::max(0, rowCount() - 1));
}

const std::string* SmpScreen::selectedDir() const {
  const int i = fileRow_ - (hasUp_ ? 1 : 0);
  if (i < 0 || i >= static_cast<int>(dirs_.size())) return nullptr;
  return &dirs_[static_cast<size_t>(i)];
}

void SmpScreen::enterFolder(const std::string& name) {
  const std::string cur = lists_.sub(folder_);
  const std::string s = cur.empty() ? name : cur + "/" + name;
  if (!og::materialSubOk(s)) return;
  lists_.setSub(folder_, s);
  fileRow_ = fileTop_ = 0;
  selectRel_.clear();
  firstRow_ = true;
  listDirty_ = true;
  refreshFiles();
}

void SmpScreen::goUp() {
  const std::string cur = lists_.sub(folder_);
  if (cur.empty()) return;  // the material folder itself: nothing above it
  const size_t slash = cur.rfind('/');
  lists_.setSub(folder_, slash == std::string::npos ? std::string() : cur.substr(0, slash));
  fileRow_ = fileTop_ = 0;
  firstRow_ = false;
  selectRel_ = "dir:" + (slash == std::string::npos ? cur : cur.substr(slash + 1));  // the folder come from
  listDirty_ = true;
  refreshFiles();
}

void SmpScreen::scanUse() {
  if (!synth_ || useJob_.running()) return;
  useDirty_ = false;
  const std::string dir = synth_->patchFolder(), data = dataDir();
  useJob_.start("use", [dir, data] { return og::scanMaterialUse(dir, data); });  // v0.98.8.5.1: and the tape sets
}

const og::MaterialFile* SmpScreen::selected() const {
  const int i = fileRow_ - firstFileRow();  // v0.99.8: after "up" and the folders
  if (i < 0 || i >= static_cast<int>(files_.size())) return nullptr;
  return &files_[static_cast<size_t>(i)];
}

std::vector<std::string> SmpScreen::usersOf(const std::string& rel) const {
  std::vector<std::string> out;
  const auto it = use_.users.find(rel);
  if (it != use_.users.end()) out = it->second;
  if (synth_) {  // the playing patch (maybe not saved yet)
    const std::vector<std::string> r = og::patchResources(synth_->patch());
    if (std::find(r.begin(), r.end(), rel) != r.end() &&
        std::find(out.begin(), out.end(), synth_->patchName()) == out.end())
      out.push_back(synth_->patchName() + (synth_->edited() ? " *" : ""));
  }
  return out;
}

void SmpScreen::startDelete() {
  if (saveBusy()) return;  // v0.99.29 (S1)
  const og::MaterialFile* f = selected();
  if (!f) return;
  if (!useReady_) {
    say(tr("smp.scanning"), now_);
    return;
  }
  if (use_.factory.count(f->rel)) {
    say(tr("smp.factory"), now_);
    return;
  }
  confirmDelete_ = true;
}

void SmpScreen::saveSaid(bool ok, const std::string& text, double holdMs) {
  say(text, now_, ok ? holdMs : 6000.0);
  if (synth_) synth_->noteSave(ok, text);
}

void SmpScreen::doDelete() {
  confirmDelete_ = false;
  if (saveBusy()) return;  // v0.99.29 (S1)
  const og::MaterialFile* f = selected();
  if (!f) return;
  const std::string rel = f->rel, name = f->name;
  if (playing(rel)) stopPreview();
  std::string err;
  og::clearWriteFault();
  if (!og::deleteMaterial(dataDir(), rel, &err)) {
    std::fprintf(stderr, "delete: %s\n", err.c_str());
    say(failedText("patch.delete_failed"), now_);
    return;
  }
  if (loadedRel_ == rel) {
    loaded_ = Loaded{};
    loadedRel_.clear();
  }
  say(trf("smp.deleted", {name}), now_);
  lists_.erase(rel);  // v0.98.11.2: gone from the list at once (the listing confirms it)
  refreshFiles();
  listDirty_ = useDirty_ = true;
}

void SmpScreen::startRename() {
  const og::MaterialFile* f = selected();
  if (!f || saveBusy()) return;
  if (!useReady_) {
    say(tr("smp.scanning"), now_);
    return;
  }
  if (use_.factory.count(f->rel)) {
    say(tr("smp.factory"), now_);
    return;
  }
  textFor_ = 1;
  text_.begin(std::filesystem::path(f->name).stem().string(), 24);
}

void SmpScreen::finishRename() {
  const og::MaterialFile* f = selected();
  if (!f) return;
  const std::string stem = text_.text();
  if (!og::validMaterialName(stem)) {
    say(tr("smp.name_bad"), now_);
    return;
  }
  const std::string rel = f->rel;
  const std::string ext = std::filesystem::path(f->name).extension().string();  // v0.99.9: .wav / .aif / .aiff kept
  if (playing(rel)) stopPreview();
  // v0.99.29 (S1): the file and every patch and tape set that names it are
  // written on the disk thread.
  struct Renamed {
    std::string rel, err;
    std::vector<std::string> rewritten;
  };
  auto res = std::make_shared<Renamed>();
  Synth::startSaveOn(
      synth_,
      [res, dir = dataDir(), rel, stem, use = use_](std::string& e) {
        const bool ok = og::renameMaterial(dir, rel, stem, use, res->rel, &res->rewritten, &res->err);
        e = res->err;
        return ok;
      },
      [this, res, rel, stem, ext](bool ok, const std::string& err) {
        if (!ok) {
          saveSaid(false, err == "exists"             ? trf("smp.exists", {stem + ext})
                          : err == "factory material" ? tr("smp.factory")
                          : err == "too long"         ? tr("smp.name_too_long")
                                                      : failedText("smp.rename_failed"));
          return;
        }
        const std::string& newRel = res->rel;
        if (synth_) synth_->renameSource(rel, newRel);
        if (ed_.rel == rel) ed_.rel = newRel;  // v0.98.8.5.1 (review #8): EDIT's REVERT / SAVE follow the new name
        if (loadedRel_ == rel) loadedRel_ = newRel;
        saveSaid(true, trf("smp.renamed", {stem + ext, std::to_string(res->rewritten.size())}));
        listDirty_ = useDirty_ = true;
        lists_.rename(rel, newRel);  // v0.98.11.2: the new name at once (the listing confirms it)
        selectRel_ = newRel;
        refreshFiles();
      },
      &saveOwner_);
}

// --- REC -----------------------------------------------------------------------

int SmpScreen::recRows() const { return source_ == 0 ? 5 : 4; }

void SmpScreen::changeRec(int dir, bool big) {
  const bool busy = recorder_ && recorder_->busy();
  if (busy && recRow_ <= 2) {
    say(tr("smp.rec_busy"), now_);
    return;
  }
  switch (recRow_) {
    case 0: source_ = std::clamp(source_ + dir, 0, 1); break;
    case 1:
      if (source_ == 0)
        micStart_ = std::clamp(micStart_ + dir, 0, 1);
      else
        resStart_ = std::clamp(resStart_ + dir, 0, 2);
      break;
    case 2:
      if (source_ == 0) {
        threshDb_ = std::clamp(threshDb_ + dir * (big ? 6 : 1), -60, -6);
      } else {
        int i = 0;
        while (i < 4 && kBarChoices[i] < bars_) ++i;
        bars_ = kBarChoices[std::clamp(i + dir, 0, 4)];
      }
      break;
    case 4:
      if (source_ == 0 && synth_) {  // MIC GAIN: SET > AUDIO's own setting
        synth_->stepMicGain(dir * (big ? 6 : 3));  // v0.98.11.9: the microphone in use
      }
      break;
    default: break;
  }
  recRow_ = std::clamp(recRow_, 0, recRows() - 1);
  saveRec();
}

void SmpScreen::startTake(double ms) {
  if (!recorder_ || takeSaving_ || takeDue_) return;
  if (takeView_) discardTake();
  if (source_ == 0 && mic_ < 0) {
    say(tr("smp.no_mic"), ms);
    return;
  }
  og::Recorder::Take t;
  t.path = takePath();
  std::error_code ec;
  std::filesystem::create_directories(dataDir() + "/Samples", ec);
  if (source_ == 0) {
    t.source = og::RecSource::Input;
    t.start = og::RecStart::Now;
    t.gateDb = micStart_ == 1 ? static_cast<float>(threshDb_) : -200.0f;
    t.maxSeconds = kMicMaxSeconds;
  } else {
    t.source = og::RecSource::Output;
    t.maxSeconds = kResampleMaxSeconds;
    if (resStart_ == 0) {
      t.start = og::RecStart::Now;
      t.gateDb = -60.0f;  // the silence before the first sound is not kept
      t.preRollMs = 10.0;
    } else if (resStart_ == 1) {
      t.start = og::RecStart::Note;
    } else {
      t.start = og::RecStart::Bar;
      t.bars = bars_;
      t.trimTail = false;  // exactly the bars (a loop)
    }
  }
  takeSource_ = source_;
  std::string err;
  if (!recorder_->start(t, &err)) say(err, ms);
}

void SmpScreen::takeFinished() {
  const og::Recorder& r = *recorder_;
  if (autoSaveTake_ && synth_ && synth_->saving()) {  // v0.99.29 (S1): after the save running now
    takeDue_ = true;
    return;
  }
  const bool autoSave = autoSaveTake_;
  autoSaveTake_ = false;
  if (r.state() == og::Recorder::State::Failed) {
    if (!r.error().empty()) std::fprintf(stderr, "save: take: %s\n", r.error().c_str());
    og::setWriteFault(r.fault());
    const std::string m = failedText("smp.take_failed");
    say(m, now_);
    if (autoSave) autoToast_ = m;
    recorder_->cancel();
    return;
  }
  if (r.frames() <= 0) {
    say(tr("smp.take_silent"), now_);
    if (autoSave) autoToast_ = tr("smp.take_silent");
    recorder_->cancel();
    return;
  }
  if (autoSave) {  // v0.98.9 (fn+Shift+Q): straight to Samples/REC_xxx.wav / RES_xxx.wav without reading into RAM
    const std::string name = og::nextMaterialName(dataDir(), og::MaterialFolder::Samples, takeSource_ == 0 ? "REC" : "RES");
    const std::string rel = "Samples/" + name + ".wav";
    takeSaving_ = true;  // v0.99.29 (S1)
    const bool begun = Synth::startSaveOn(
        synth_,
        [from = takePath(), to = (std::filesystem::path(dataDir()) / rel).string()](std::string& e) {
          return og::commitFile(from, to, &e);
        },
        [this, rel](bool ok, const std::string&) {
          takeSaving_ = false;
          const std::string failed = ok ? std::string() : failedText("smp.take_failed");
          if (ok) {
            recorder_->reset();
            listDirty_ = true;
          } else if (!keepFailedTake()) {
            recorder_->cancel();
          }
          autoToast_ = ok ? trf("smp.saved", {rel}) : failed;
          if (synth_) synth_->noteSave(ok, autoToast_);
        },
        &saveOwner_);
    if (!begun) {
      takeSaving_ = false;
      autoSaveTake_ = takeDue_ = true;
    }
    return;
  }
  std::string err;
  if (!showTake(&err)) {
    say(err, now_);
    recorder_->cancel();
    return;
  }
  if (r.limitReached())
    say(tr("smp.limit"), now_);
  else if (r.dropped() > 0)
    say(trf("smp.take_dropped", {std::to_string(static_cast<int>(r.dropped() / std::max(1, r.channels()) * 1000 / std::max(1, r.sampleRate())))}), now_);
}

// The take in its file: SMP > REC shows it (SAVE, EDIT, DISCARD).
bool SmpScreen::showTake(std::string* err) {
  auto d = std::make_shared<og::WavData>();
  if (!og::readWav(takePath(), *d, err)) return false;
  take_ = d;
  takePeaks_ = peaksOf(*d, 240);
  takeName_ = og::nextMaterialName(dataDir(), og::MaterialFolder::Samples, takeSource_ == 0 ? "REC" : "RES");
  takeView_ = true;
  return true;
}

// v0.99.29 (S1): a take of fn+Shift+Q that could not be saved is not thrown
// away: it waits in SMP > REC.
bool SmpScreen::keepFailedTake() { return showTake(nullptr); }

void SmpScreen::saveTake(bool thenEdit) {
  if (!takeView_ || takeSaving_ || saveBusy()) return;
  if (!og::validMaterialName(takeName_)) {
    say(tr("smp.name_bad"), now_);
    return;
  }
  const std::string rel = "Samples/" + takeName_ + ".wav";
  const std::string to = (std::filesystem::path(dataDir()) / rel).string();
  if (!og::materialNameClash(dataDir(), rel).empty()) {  // v0.98.8.5.1: in any letters' case (review #12)
    say(trf("smp.exists", {takeName_ + ".wav"}), now_);
    return;
  }
  if (playing("take")) stopPreview();
  // v0.99.29 (S1): the take stays on the screen until its file is in its place.
  takeSaving_ = true;
  const bool begun = Synth::startSaveOn(
      synth_, [from = takePath(), to](std::string& e) { return og::commitFile(from, to, &e); },
      [this, rel, thenEdit](bool ok, const std::string&) {
        takeSaving_ = false;
        if (!ok) {
          saveSaid(false, failedText("smp.take_failed"));
          return;
        }
        take_.reset();
        takePeaks_.clear();
        takeView_ = false;
        recorder_->reset();
        saveSaid(true, trf("smp.saved", {rel}));
        listDirty_ = true;
        if (returnPending_) {  // v0.98.8.1: back to the picker with it
          returnPending_ = false;
          returnRel_ = rel;
        }
        if (thenEdit) openEdit(rel, now_);
      },
      &saveOwner_);
  if (!begun) takeSaving_ = false;
}

void SmpScreen::openRecForPicker() {
  page_ = Rec;
  body_ = true;
  returnPending_ = true;
  autoSaveTake_ = false;
  returnRel_.clear();
}

void SmpScreen::shortcutRec(double ms) {
  now_ = ms;
  if (!recorder_) return;
  if (shortcutPending_) {  // pressed again before the microphone opened: no take
    shortcutPending_ = false;
    return;
  }
  if (takeSaving_ || takeDue_) return;  // v0.99.29 (S1): the last take is on its way (the App says so)
  if (recorder_->busy()) {
    // v0.98.9.1 (review G8): stopped by fn+Shift+Q, saved straight away
    // (whoever started it; stopped on SMP > REC, it waits there to be checked).
    autoSaveTake_ = true;
    recorder_->stop();
    return;
  }
  if (takeView_) {  // v0.98.9.1 (review N5): never drop a take not saved yet
    autoToast_ = tr("smp.take_pending");
    return;
  }
  if (synth_) {
    const og::DeviceSettings& d = synth_->device();
    source_ = d.recSource;
    micStart_ = d.recMicStart;
    resStart_ = d.recResampleStart;
    threshDb_ = d.recThresholdDb;
    bars_ = d.recBars;
  }
  if (source_ == 0 && mic_ < 0) {
    autoToast_ = tr("smp.no_mic");
    return;
  }
  if (source_ == 0 && mic_ == 0) {  // v0.98.9.1 (review G9): start once the microphone is open
    shortcutPending_ = true;
    shortcutSince_ = ms;
    return;
  }
  beginShortcutTake(ms);
}

void SmpScreen::beginShortcutTake(double ms) {
  autoSaveTake_ = true;
  startTake(ms);
  if (!recorder_->busy()) {
    autoSaveTake_ = false;
    if (!message_.empty()) autoToast_ = message_;
  }
}

bool SmpScreen::takeAutoToast(std::string& out) {
  if (autoToast_.empty()) return false;
  out = autoToast_;
  autoToast_.clear();
  return true;
}

void SmpScreen::discardTake() {
  if (takeSaving_) return;  // v0.99.29 (S1): its file is being moved
  if (playing("take")) stopPreview();
  take_.reset();
  takePeaks_.clear();
  takeView_ = false;
  if (recorder_) recorder_->cancel();  // deletes the file
}

// --- Preview -------------------------------------------------------------------

void SmpScreen::play(const std::shared_ptr<og::WavData>& d, const std::string& what) { preview_.play(d, what); }

void SmpScreen::stopPreview() { preview_.stop(); }

void SmpScreen::stopForFactoryReset() {
  stopPreview();
  if (recorder_ && recorder_->state() != og::Recorder::State::Idle) recorder_->cancel();
  lists_.wait();
  useJob_.wait();
  loadJob_.wait();
  files_.clear();
  loaded_ = Loaded{};
  loadedRel_.clear();
  listDirty_ = true;
  useDirty_ = true;
  useReady_ = false;
  confirmDelete_ = false;
  takeView_ = false;
}

void SmpScreen::reloadAfterReset() {
  listDirty_ = true;
  useDirty_ = true;
  useReady_ = false;
  if (synth_) {
    const og::DeviceSettings& d = synth_->device();
    source_ = d.recSource;
    micStart_ = d.recMicStart;
    resStart_ = d.recResampleStart;
    threshDb_ = d.recThresholdDb;
    bars_ = d.recBars;
  }
}

bool SmpScreen::playing(const std::string& what) const { return preview_.playing(what); }

void SmpScreen::space(double ms) {
  now_ = ms;
  if (page_ == Edit || page_ == Table) {  // v0.98.8.2: S..E as it is now (again: stop); v0.98.8.4: TABLE too
    if (!ed_.work || editJob_.running()) return;
    if (preview_.playing("work")) {
      preview_.stop();
      return;
    }
    const og::AudioData& w = *ed_.work;
    const size_t s0 = static_cast<size_t>(ed_.s);
    preview_.play(ed_.work, w.samples[0].data() + s0, w.samples.size() > 1 ? w.samples[1].data() + s0 : nullptr, ed_.e - ed_.s,
                  w.sampleRate, "work");
    return;
  }
  if (page_ == Rec && takeView_) {
    if (playing("take"))
      stopPreview();
    else
      play(take_, "take");
    return;
  }
  if (page_ != Files) return;
  const og::MaterialFile* f = selected();
  if (!f) return;
  if (playing(f->rel)) {
    stopPreview();
    return;
  }
  if (loadedRel_ != f->rel || !loaded_.data) {  // not loaded yet: now (the screen waits)
    loadJob_.wait();
    auto d = std::make_shared<og::WavData>();
    std::string err;
    const std::string path = dataDir() + "/" + f->rel;
    og::WavInfo info;
    const size_t hold = og::kMaterialHoldFloats / static_cast<size_t>(std::min(std::max(f->channels, 1), 2));
    const bool whole = static_cast<size_t>(f->frames) <= hold;  // v0.98.8.5.1: a long file's start (review #3)
    if (!(whole ? og::readWav(path, *d, &err) : og::readWavPart(path, *d, 0, hold, &err))) {
      say(err, ms);
      return;
    }
    loaded_.data = d;
    if (whole)
      loaded_.peaks = peaksOf(*d, 200);
    else
      og::readWavPeaks(path, 200, loaded_.peaks);
    loadedRel_ = f->rel;
  }
  play(loaded_.data, f->rel);
}

// --- Keys ----------------------------------------------------------------------

void SmpScreen::handle(const KeyAction& a, double ms) {
  now_ = ms;
  if (text_.active()) {
    const TextInput::State s = text_.handle(a);
    if (s == TextInput::State::Done) {
      if (textFor_ == 1)
        finishRename();
      else if (textFor_ == 2) {
        if (og::validMaterialName(text_.text()))
          takeName_ = text_.text();
        else
          say(tr("smp.name_bad"), ms);
      } else if (textFor_ == 3 || textFor_ == 4) {  // v0.98.8.4: TABLE's SAVE / 1 WAVE
        saveTableAs(text_.text(), textFor_ == 4);
      }
    }
    if (!text_.active()) textFor_ = 0;
    return;
  }
  if (a.type == KeyAction::Release) return;
  const bool press = a.type == KeyAction::Press;
  const Arrow ar = arrowOf(a.key);
  if (confirmDelete_) {
    if (press && a.key == Key::Enter) doDelete();
    else if (press) confirmDelete_ = false;
    return;
  }
  if (!body_) {
    if (ar == Arrow::Up || ar == Arrow::Down) {
      page_ = static_cast<Page>((static_cast<int>(page_) + (ar == Arrow::Up ? kPages - 1 : 1)) % kPages);  // v0.98.9.4
      if (page_ == Files) listDirty_ = true;
      if (page_ == Missing) mi_.dirty = true;
    } else if (press && (ar == Arrow::Right || a.key == Key::Enter) &&
               (page_ == Files || page_ == Rec || page_ == Edit || page_ == Table || page_ == Missing)) {
      body_ = true;
    }
    return;
  }
  if (press && a.key == Key::Esc) {
    body_ = false;
    return;
  }
  if (page_ == Files) {
    const int n = rowCount();
    if (ar == Arrow::Up || ar == Arrow::Down) {
      fileRow_ = std::clamp(fileRow_ + (ar == Arrow::Up ? -1 : 1) * (a.shift() ? kListRows : 1), 0, std::max(0, n - 1));
      selMovedMs_ = ms;
    } else if (press && ar == Arrow::Left) {  // v0.99.8: the folder above
      goUp();
    } else if (press && a.key == Key::Del) {
      startDelete();
    } else if (press && a.key == Key::Enter) {
      if (upSelected())
        goUp();
      else if (const std::string* d = selectedDir())
        enterFolder(*d);
      else
        space(ms);
    }
    return;
  }
  if (page_ == Edit) {  // v0.98.8.2
    handleEditKeys(a, ms);
    return;
  }
  if (page_ == Missing) {  // v0.99.8
    handleMissingKeys(a, ms);
    return;
  }
  if (page_ == Table) {  // v0.98.8.4
    handleTableKeys(a, ms);
    return;
  }
  if (page_ == Rec) {
    if (takeView_) {
      if (press && a.key == Key::Enter) saveTake(false);
      else if (press && a.key == Key::Del) discardTake();
      return;
    }
    if (ar == Arrow::Up || ar == Arrow::Down)
      recRow_ = std::clamp(recRow_ + (ar == Arrow::Up ? -1 : 1), 0, recRows() - 1);
    else if (ar == Arrow::Left || ar == Arrow::Right)
      changeRec(ar == Arrow::Left ? -1 : 1, a.shift());
    else if (press && a.key == Key::Enter)
      softKey(0, a, ms);
  }
}

void SmpScreen::softKey(int index, const KeyAction& a, double ms) {
  now_ = ms;
  if (a.type != KeyAction::Press || text_.active()) return;
  confirmDelete_ = false;
  if (page_ == Files) {
    switch (index) {
      case 0:
        folder_ = static_cast<og::MaterialFolder>((static_cast<int>(folder_) + 1) % og::kMaterialFolders);
        fileRow_ = fileTop_ = 0;
        refreshFiles();
        break;
      case 1:
        sort_ = (sort_ + 1) % 3;
        refreshFiles();
        say(tr(sort_ == 0 ? "smp.sort_name" : sort_ == 1 ? "smp.sort_new" : "smp.sort_long"), ms, 1500.0);
        break;
      case 2: startRename(); break;
      case 3: startDelete(); break;
      case 4:  // v0.98.8.2: EDIT
        if (const og::MaterialFile* f = selected()) openEdit(f->rel, ms);
        return;
      default: break;
    }
    body_ = true;
    return;
  }
  if (page_ == Table) {  // v0.98.8.4
    tableSoftKey(index, ms);
    body_ = true;
    return;
  }
  if (page_ == Missing) {  // v0.99.8
    missingSoftKey(index, ms);
    body_ = true;
    return;
  }
  if (page_ == Edit) {  // v0.98.8.2
    editSoftKey(index, ms);
    body_ = true;
    return;
  }
  if (page_ != Rec) return;
  if (takeView_) {
    switch (index) {
      case 0: saveTake(false); break;
      case 1: saveTake(true); break;  // v0.98.8.2: EDIT (saved first, as SAVE)
      case 2: discardTake(); break;
      case 3:
        textFor_ = 2;
        text_.begin(takeName_, 24);
        break;
      case 4: space(ms); break;
      default: break;
    }
    return;
  }
  const bool busy = recorder_ && recorder_->busy();
  switch (index) {
    case 0:
      autoSaveTake_ = false;  // v0.98.9.1 (review G8): started / stopped here, checked here
      if (busy)
        recorder_->stop();
      else
        startTake(ms);
      break;
    case 1:
      if (busy) {
        autoSaveTake_ = false;
        recorder_->stop();
      }
      break;
    case 2:
    case 3:
      if (busy) {
        say(tr("smp.rec_busy"), ms);
        break;
      }
      if (index == 2) {  // SOURCE: MIC <-> RESAMPLE
        source_ = 1 - source_;
        recRow_ = 0;
      } else {  // START: the next way to start
        if (source_ == 0)
          micStart_ = (micStart_ + 1) % 2;
        else
          resStart_ = (resStart_ + 1) % 3;
        recRow_ = 1;
      }
      break;
    case 4:
      if (source_ == 0) {
        recRow_ = 2;
      } else {
        if (busy) {
          say(tr("smp.rec_busy"), ms);
          break;
        }
        // v0.98.8.5.1 (Gemini's review #16): START becomes BARS first (the
        // LENGTH row was "--" while the bars changed unseen); then the bars.
        if (resStart_ != 2) {
          resStart_ = 2;
        } else {
          int i = 0;
          while (i < 4 && kBarChoices[i] < bars_) ++i;
          bars_ = kBarChoices[(i + 1) % 5];
        }
        recRow_ = 2;
      }
      break;
    default: break;
  }
  saveRec();
  body_ = true;
}

SoftKeys SmpScreen::softKeys() const {
  SoftKeys k;
  auto set = [&k](int i, const char* label, bool on = false) {
    k[static_cast<size_t>(i)].label = label;
    k[static_cast<size_t>(i)].on = on;
  };
  if (page_ == Files) {
    set(0, "FOLDER");
    set(1, "SORT");
    set(2, "NAME");
    set(3, "DEL", confirmDelete_);
    set(4, "EDIT");  // v0.98.8.2
  } else if (page_ == Edit) {
    return editSoftKeys();
  } else if (page_ == Table) {
    return tableSoftKeys();  // v0.98.8.4
  } else if (page_ == Missing) {  // v0.99.8
    const std::string* f = mi_.row < static_cast<int>(mi_.files.size()) ? &mi_.files[static_cast<size_t>(mi_.row)] : nullptr;
    const og::MaterialFound* fd = f ? foundFor(*f) : nullptr;
    set(0, "FIND", findJob_.running());
    if (fd && !fd->rels.empty()) set(1, "FIX", true);
    if (!mi_.batch.empty()) set(2, "ALL", true);
  } else if (page_ == Rec) {
    if (takeView_) {
      set(0, "SAVE", true);
      set(1, "EDIT");  // v0.98.8.2
      set(2, "DISCARD");
      set(3, "NAME");
      set(4, "LISTEN", playing("take"));
    } else {
      const bool busy = recorder_ && recorder_->busy();
      set(0, "REC", busy);
      set(1, "STOP");
      set(2, "SOURCE");
      set(3, "START");
      set(4, source_ == 0 ? "THRESH" : "BARS");
    }
  }
  return k;
}

// --- Frame ---------------------------------------------------------------------

bool SmpScreen::micWanted() const {
  if (recorder_ && recorder_->busy() && recorder_->take().source == og::RecSource::Input) return true;
  if (shortcutPending_) return true;  // v0.98.9.1: fn+Shift+Q waits for it
  return shown_ && page_ == Rec && source_ == 0 && !takeView_;
}

std::string SmpScreen::headerRec() const {
  if (!recorder_ || !recorder_->busy()) return "";
  if (recorder_->state() == og::Recorder::State::Waiting) return "● WAIT";
  char buf[24];
  std::snprintf(buf, sizeof buf, "● %.1fs", recorder_->seconds());
  return buf;
}

bool SmpScreen::saveDueTake() {
  if (!takeDue_ || (synth_ && synth_->saving())) return false;
  takeDue_ = false;
  takeFinished();
  return true;
}

bool SmpScreen::update(double ms, bool shown) {
  now_ = ms;
  saveDueTake();
  bool dirty = false;
  if (shown != shown_) {
    shown_ = shown;
    if (!shown) stopPreview();
    if (!shown) {  // v0.98.8.5.1 (review #3): the file read for FILES is let go off the tab
      loaded_ = Loaded{};
      loadedRel_.clear();
    }
    if (!shown) returnPending_ = false;  // left another way: no return
    if (shown) listDirty_ = true;
    dirty = true;
  }
  if (!message_.empty() && ms >= messageUntil_) {
    message_.clear();
    dirty = true;
  }
  if (shortcutPending_ && (mic_ != 0 || ms - shortcutSince_ >= 100.0)) {  // v0.98.9.1: the microphone is open
    shortcutPending_ = false;
    if (mic_ < 0)
      autoToast_ = tr("smp.no_mic");
    else if (recorder_ && !recorder_->busy())
      beginShortcutTake(ms);
  }
  // The take.
  if (recorder_) {
    if (recorder_->update()) dirty = true;
    const og::Recorder::State s = recorder_->state();
    if (s != lastState_) {
      if ((s == og::Recorder::State::Done || s == og::Recorder::State::Failed) && lastState_ != og::Recorder::State::Idle) {
        lastState_ = s;
        takeFinished();
      }
      lastState_ = recorder_->state();
      dirty = true;
    }
    if (recorder_->busy()) dirty = true;  // the seconds
  }
  // The preview: clips the engine is done with are freed.
  if (preview_.update()) dirty = true;
  if (preview_.playing() && shown) dirty = true;  // the play head
  if (synth_) {
    og::Engine& e = synth_->engine();
    // The meters while REC is on the screen.
    const bool meters = shown && page_ == Rec && !takeView_;
    e.setMeters(meters);
    if (meters) {
      float l = 0.0f, r = 0.0f, in = 0.0f;
      e.takePeaks(l, r, in);
      auto follow = [ms](float& lev, float& hold, double& until, float x) {
        const float db = std::max(-90.0f, toDb(x));
        lev = std::max(db, lev - 1.5f);  // about 45 dB a second at 30 fps
        if (db >= hold || ms >= until) {
          hold = db;
          until = ms + 1000.0;
        }
      };
      follow(levL_, holdL_, holdUntil_[0], l);
      follow(levR_, holdR_, holdUntil_[1], r);
      follow(levIn_, holdIn_, holdUntil_[2], in);
      dirty = true;
    }
  }
  if (updateEdit(ms) && shown && page_ == Edit) dirty = true;  // v0.98.8.2: a process done / its progress
  {  // v0.99.8: MISSING: a search done; the patch changed since listed
    og::MaterialFound fd;
    if (findJob_.take(fd)) {
      mi_.found[findJob_.key] = std::move(fd);
      mi_.cand = 0;
      dirty = true;
    }
    if (shown && page_ == Missing && (mi_.dirty || (synth_ && synth_->patchRevision() != mi_.rev))) {
      refreshMissing();
      dirty = true;
    }
    if (shown && page_ == Missing && findJob_.running()) dirty = true;
  }
  if (shown && page_ == Table && updateTable(ms)) dirty = true;  // v0.98.8.4: the track, the table
  if (!shown) return false;
  // FILES: the list, the usage scan, the selected file's waveform.
  if (page_ == Files) {
    // v0.98.11.2: listed on a thread of its own; the last list stays shown.
    if (listDirty_) {
      listDirty_ = false;
      lists_.request(dataDir());
    }
    if (lists_.update()) {
      refreshFiles();
      dirty = true;
    }
    if (useDirty_) scanUse();
    og::MaterialUse u;
    if (useJob_.take(u)) {
      use_ = std::move(u);
      useReady_ = true;
      dirty = true;
    }
    Loaded l;
    if (loadJob_.take(l)) {
      loaded_ = std::move(l);
      loadedRel_ = loadJob_.key;
      dirty = true;
    }
    const og::MaterialFile* f = selected();
    if (f && f->rel != loadedRel_ && !loadJob_.running() && ms - selMovedMs_ > 200.0) {
      if (!playing(loadedRel_)) loaded_ = Loaded{};  // one file kept in memory
      const std::string path = dataDir() + "/" + f->rel;
      loadJob_.start(f->rel, [path] {
        Loaded out;
        auto d = std::make_shared<og::WavData>();
        og::WavInfo info;
        if (!og::readWavInfo(path, info)) return out;
        // v0.98.8.5.1 (review #3): a long file is not read whole.
        const size_t hold = og::kMaterialHoldFloats / static_cast<size_t>(std::min(std::max(info.channels, 1), 2));
        if (static_cast<size_t>(info.frames) <= hold) {
          if (og::readWav(path, *d)) {
            out.peaks = peaksOf(*d, 200);
            out.data = d;
          }
        } else if (og::readWavPeaks(path, 200, out.peaks) && og::readWavPart(path, *d, 0, hold)) {
          out.data = d;
        }
        return out;
      });
    }
  }
  return dirty;
}

// --- Drawing -------------------------------------------------------------------

void SmpScreen::drawColumn(Canvas& c) {
  for (int i = 0; i < kPages; ++i) {
    const Rect b{kColX, kColY + i * kColPitch, kColW, kColH};
    const bool on = i == page_;
    if (on) {
      if (!body_) c.glow(b, 3, theme::accent, 2, 0.45f);
      c.fillRound(b, 3, theme::accent);
    }
    const bool later = false;  // (v0.98.8.4: every page is there)
    fonts_.draw(c, Face::Mono, theme::kSmall, b.x + 4, b.y + 9, kPageNames[i], on ? theme::bg : later ? theme::text3 : theme::text2);
  }
}

void SmpScreen::drawRow(Canvas& c, int x0, int x1, int y, const std::string& label, const std::string& value, bool sel,
                        bool dim, Color vc) {
  const Rect b{x0, y, x1 - x0, 10};
  if (sel) {
    c.fillRound(b, 2, theme::accentBg);
    c.strokeRound(b, 2, theme::accent);
  }
  fonts_.draw(c, Face::Mono, theme::kSmall, b.x + 4, y + 8, label, dim ? theme::text3 : sel ? theme::text : theme::text2);
  const std::string v = fitText(fonts_, Face::MonoBold, theme::kSmall, value, b.w - 12 - fonts_.width(Face::Mono, theme::kSmall, label));
  fonts_.draw(c, Face::MonoBold, theme::kSmall, b.right() - 4 - fonts_.width(Face::MonoBold, theme::kSmall, v), y + 8, v,
              dim ? theme::text3 : vc ? vc : theme::text);
}

void SmpScreen::drawWave(Canvas& c, const Rect& r, const std::vector<float>& peaks, Color col) {
  if (peaks.empty() || r.w <= 0) return;
  const int mid = r.y + r.h / 2;
  for (int x = 0; x < r.w; ++x) {
    const size_t i = std::min(peaks.size() - 1, peaks.size() * static_cast<size_t>(x) / static_cast<size_t>(r.w));
    const int h = static_cast<int>(peaks[i] * static_cast<float>(r.h / 2 - 1) + 0.5f);
    c.vline(r.x + x, mid - h, mid + h, col);
  }
}

void SmpScreen::draw(Canvas& c, double ms) {
  now_ = ms;
  drawColumn(c);
  if (page_ == Files) {
    drawFiles(c, ms);
  } else if (page_ == Rec) {
    if (takeView_)
      drawTake(c);
    else
      drawRec(c, ms);
  } else if (page_ == Edit) {
    drawEdit(c);  // v0.98.8.2
  } else if (page_ == Missing) {
    drawMissing(c, ms);  // v0.99.8
  } else {
    drawTable(c);  // v0.98.8.4
  }
  if (text_.active()) {  // the name being typed, over the page
    const Rect b{kBodyX + 10, 56, kBodyR - kBodyX - 20, 30};
    c.glow(b, 4, theme::accent, 3, 0.4f);
    c.fillRound(b, 4, theme::surface);
    c.strokeRound(b, 4, theme::accent);
    fonts_.draw(c, Face::Text, theme::kTiny, b.x + 6, b.y + 10, tr(textFor_ == 1 ? "smp.name_file" : textFor_ == 3 ? "smp.name_table" : textFor_ == 4 ? "smp.name_wave" : "smp.name_take"), theme::text3);
    std::string ext = ".wav";  // a take, a table: written as WAV
    if (textFor_ == 1)
      if (const og::MaterialFile* f = selected()) ext = std::filesystem::path(f->name).extension().string();  // v0.99.9
    fonts_.draw(c, Face::MonoBold, theme::kBody, b.x + 6, b.y + 24, text_.withCaret() + ext, theme::text);
  }
  if (confirmDelete_) {
    const og::MaterialFile* f = selected();
    if (f) {
      c.fillRect(kBody, theme::bg, 0.72f);
      const std::vector<std::string> users = usersOf(f->rel);
      std::vector<std::pair<std::string, Color>> lines;
      lines.push_back({trf("smp.delete_ask", {f->name}), theme::text});
      if (!users.empty()) {
        lines.push_back({trf("smp.delete_users", {std::to_string(users.size())}), theme::arp});
        for (size_t i = 0; i < users.size() && i < 3; ++i) lines.push_back({"   " + users[i], theme::text2});
        if (users.size() > 3) lines.push_back({"   … +" + std::to_string(users.size() - 3), theme::text3});
        lines.push_back({tr("smp.delete_warn"), theme::text3});
      } else {
        lines.push_back({tr("smp.delete_unused"), theme::text3});
      }
      lines.push_back({tr("smp.delete_keys"), theme::accentLight});
      const int h = 8 + static_cast<int>(lines.size()) * 11;
      const Rect r{30, std::max(20, 76 - h / 2), 260, h};
      c.glow(r, 4, theme::accent, 3, 0.45f);
      c.fillRound(r, 4, theme::surface);
      c.strokeRound(r, 4, theme::accent);
      int y = r.y + 12;
      for (const auto& l : lines) {
        fonts_.draw(c, Face::Text, theme::kSmall, r.x + 8, y, fitText(fonts_, Face::Text, theme::kSmall, l.first, r.w - 16), l.second);
        y += 11;
      }
    }
  }
  if (!message_.empty()) drawToast(c, fonts_, message_, theme::accent, kBody, kSoftTop - 5);
}

void SmpScreen::drawFiles(Canvas& c, double ms) {
  (void)ms;
  int x = kBodyX;
  for (int f = 0; f < og::kMaterialFolders; ++f) {
    const og::MaterialFolder mf = static_cast<og::MaterialFolder>(f);  // v0.98.11.2: "-" until listed
    const std::string t = std::string(kFolderChips[f]) + " " + (lists_.known(mf) ? std::to_string(lists_.list(mf).size()) : "-");
    const int w = fonts_.width(Face::MonoBold, theme::kTiny, t) + 8;
    const Rect r{x, 20, w, 10};
    if (static_cast<int>(folder_) == f) {
      c.fillRound(r, 2, theme::accent);
      fonts_.draw(c, Face::MonoBold, theme::kTiny, x + 4, 28, t, theme::bg);
    } else {
      c.strokeRound(r, 2, theme::line2);
      fonts_.draw(c, Face::MonoBold, theme::kTiny, x + 4, 28, t, theme::text3);
    }
    x += w + 3;
  }
  int freeW = 0;
  if (lists_.freeBytes() > 0) {
    const std::string fr = trf("smp.free", {sizeText(lists_.freeBytes())});
    freeW = fonts_.width(Face::Text, theme::kTiny, fr);
    fonts_.draw(c, Face::Text, theme::kTiny, kBodyR - freeW, 28, fr, theme::text3);
  }
  if (!lists_.sub(folder_).empty()) {  // v0.99.8: where the list is ("/ Drums / Kick"), its start shortened
    std::string path;
    for (char ch : lists_.sub(folder_)) path += ch == '/' ? std::string(" / ") : std::string(1, ch);
    fonts_.draw(c, Face::Mono, theme::kTiny, x + 1, 28, fitPath(fonts_, Face::Mono, theme::kTiny, "/ " + path, kBodyR - freeW - x - 6),
                theme::text2);
  }
  // The list.
  const int n = rowCount();
  if (fileRow_ < fileTop_) fileTop_ = fileRow_;
  if (fileRow_ >= fileTop_ + kListRows) fileTop_ = fileRow_ - kListRows + 1;
  if (files_.empty() && dirs_.empty())
    fonts_.draw(c, Face::Text, theme::kSmall, kBodyX + 4, hasUp_ ? 55 : 44, tr(lists_.known(folder_) ? "smp.no_files" : "smp.loading"),
                theme::text3);
  const std::string here = std::string(og::materialFolderName(folder_)) + "/" + (hasUp_ ? lists_.sub(folder_) + "/" : std::string());
  for (int i = 0; i < kListRows && fileTop_ + i < n; ++i) {
    const int row = fileTop_ + i;
    const int y = 33 + i * 11;
    const Rect b{kBodyX, y, 142, 10};
    const bool sel = row == fileRow_;
    if (sel) {
      c.fillRound(b, 2, theme::accentBg);
      c.strokeRound(b, 2, body_ ? theme::accent : theme::accentLine);
    }
    if (row < firstFileRow()) {  // v0.99.8: "up", a folder
      const Color fc = sel ? theme::accent : theme::text3;
      if (hasUp_ && row == 0) {
        fonts_.draw(c, Face::Text, theme::kTiny, b.x + 3, y + 8, "↑", fc);
        fonts_.draw(c, Face::Text, theme::kSmall, b.x + 13, y + 8, tr("picker.up"), sel ? theme::text : theme::text2);
        continue;
      }
      const std::string& d = dirs_[static_cast<size_t>(row - (hasUp_ ? 1 : 0))];
      c.fillRect({b.x + 3, y + 3, 3, 1}, fc);
      c.strokeRound({b.x + 3, y + 4, 7, 5}, 1, fc);
      fonts_.draw(c, Face::MonoBold, theme::kSmall, b.x + 13, y + 8, fitText(fonts_, Face::MonoBold, theme::kSmall, d + "/", 120),
                  sel ? theme::text : theme::text2);
      if (useReady_) {  // a file inside (any depth) used by a patch
        const std::string pre = here + d + "/";
        const auto it = use_.users.lower_bound(pre);
        if (it != use_.users.end() && it->first.compare(0, pre.size(), pre) == 0) c.fillRound({186, y + 3, 4, 4}, 2, theme::arp);
      }
      continue;
    }
    const og::MaterialFile& f = files_[static_cast<size_t>(row - firstFileRow())];
    const bool play = playing(f.rel);
    if (play) fonts_.draw(c, Face::Text, theme::kTiny, b.x + 2, y + 8, "▶", theme::accent);
    fonts_.draw(c, Face::Mono, theme::kSmall, b.x + (play ? 10 : 3), y + 8, fitPath(fonts_, Face::Mono, theme::kSmall, f.name, play ? 70 : 78),
                sel ? theme::text : theme::text2);
    const std::string len = f.readable ? secondsText(f.seconds()) : "?";
    fonts_.draw(c, Face::Mono, theme::kTiny, 172 - fonts_.width(Face::Mono, theme::kTiny, len), y + 8, len, theme::text3);
    if (f.readable)
      fonts_.draw(c, Face::MonoBold, theme::kTiny, 176, y + 8, f.channels > 1 ? "S" : "M", f.channels > 1 ? theme::chC : theme::text3);
    if (useReady_) {
      const auto it = use_.users.find(f.rel);
      const int used = it == use_.users.end() ? 0 : static_cast<int>(it->second.size());
      if (use_.factory.count(f.rel)) {  // a padlock: a factory patch's material
        c.strokeRound({200, y + 1, 4, 4}, 1, theme::text3);
        c.fillRect({199, y + 4, 6, 4}, theme::text3);
      }
      if (used > 0) {
        c.fillRound({186, y + 3, 4, 4}, 2, theme::arp);
        fonts_.draw(c, Face::Mono, theme::kTiny, 192, y + 8, std::to_string(used), theme::arp);
      } else {
        fonts_.draw(c, Face::Mono, theme::kTiny, 188, y + 8, "-", theme::line2);
      }
    }
  }
  if (n > kListRows) {  // a scroll bar
    const int h = 77 * kListRows / n, y = 33 + (77 - h) * fileTop_ / std::max(1, n - kListRows);
    c.fillRect({206, y, 1, h}, theme::text3);
  }
  fonts_.draw(c, Face::MonoBold, theme::kTiny, kBodyX, 120, "SPACE", theme::text2);
  fonts_.draw(c, Face::Text, theme::kTiny, kBodyX + 23, 120, tr("smp.listen"), theme::text3);
  c.fillRound({kBodyX, 125, 4, 4}, 2, theme::arp);
  fonts_.draw(c, Face::Text, theme::kTiny, kBodyX + 8, 130, tr("smp.used_legend"), theme::text3);
  // The selected file.
  const Rect p{209, 33, 103, 99};
  c.fillRound(p, 3, theme::accentBg2);
  c.strokeRound(p, 3, theme::accentLine);
  const og::MaterialFile* f = selected();
  if (!f) {
    if (n == 0) return;  // v0.99.8: a folder row, the "up" row
    const std::string* d = selectedDir();
    fonts_.draw(c, Face::MonoBold, theme::kSmall, p.x + 4, p.y + 12,
                fitText(fonts_, Face::MonoBold, theme::kSmall, d ? *d + "/" : tr("picker.up"), p.w - 8), theme::text);
    int y = p.y + 26;
    for (const std::string& l : wrapText(fonts_, Face::Text, theme::kTiny, tr(d ? "smp.folder_info" : "picker.up_info"), p.w - 8, 5)) {
      fonts_.draw(c, Face::Text, theme::kTiny, p.x + 4, y, l, theme::text3);
      y += 9;
    }
    return;
  }
  const Rect wv{p.x + 4, p.y + 4, p.w - 8, 26};
  if (loadedRel_ == f->rel && !loaded_.peaks.empty()) {
    drawWave(c, wv, loaded_.peaks, theme::accent);
    if (playing(f->rel) && f->frames > 0 && synth_) {
      const int64_t pos = preview_.position();
      c.vline(wv.x + static_cast<int>(wv.w * std::min<int64_t>(pos, f->frames) / f->frames), wv.y, wv.bottom(), theme::text);
    }
  } else {
    c.hline(wv.x, wv.right(), wv.y + wv.h / 2, theme::accentLine);
  }
  fonts_.draw(c, Face::MonoBold, theme::kSmall, p.x + 4, p.y + 40, fitPath(fonts_, Face::MonoBold, theme::kSmall, f->name, p.w - 8), theme::text);
  char buf[64];
  if (f->readable) {
    std::snprintf(buf, sizeof buf, "%.1f s · %s", f->seconds(), f->channels > 1 ? "STEREO" : "MONO");
    fonts_.draw(c, Face::Mono, theme::kTiny, p.x + 4, p.y + 50, buf, theme::text2);
    std::snprintf(buf, sizeof buf, "%.0fk · %dbit · %s", f->sampleRate / 1000.0, f->bits, sizeText(f->bytes).c_str());
    fonts_.draw(c, Face::Mono, theme::kTiny, p.x + 4, p.y + 59, fitText(fonts_, Face::Mono, theme::kTiny, buf, p.w - 8), theme::text3);
  } else {
    fonts_.draw(c, Face::Text, theme::kTiny, p.x + 4, p.y + 50, fitText(fonts_, Face::Text, theme::kTiny, tr("smp.unreadable"), p.w - 8), theme::accent);
  }
  if (!useReady_) {
    fonts_.draw(c, Face::Text, theme::kTiny, p.x + 4, p.y + 71, tr("smp.scanning"), theme::text3);
    return;
  }
  const std::vector<std::string> users = usersOf(f->rel);
  fonts_.draw(c, Face::Text, theme::kTiny, p.x + 4, p.y + 71, trf("smp.used_by", {std::to_string(users.size())}),
              users.empty() ? theme::text3 : theme::arp);
  for (size_t i = 0; i < users.size() && i < 2; ++i)
    fonts_.draw(c, Face::Text, theme::kTiny, p.x + 7, p.y + 81 + static_cast<int>(i) * 9,
                fitText(fonts_, Face::Text, theme::kTiny, users[i], p.w - 10), theme::text2);
  if (users.size() > 2) fonts_.draw(c, Face::Mono, theme::kTiny, p.x + 7, p.y + 99, "+" + std::to_string(users.size() - 2), theme::text3);
}

void SmpScreen::drawMeter(Canvas& c, const Rect& r, float db, float holdDb, bool threshold) {
  c.fillRound(r, 2, theme::surface2);
  auto xOf = [&r](float d) { return r.x + static_cast<int>((std::clamp(d, -60.0f, 0.0f) + 60.0f) / 60.0f * static_cast<float>(r.w)); };
  const int lx = xOf(db);
  for (int x = r.x + 1; x < lx; ++x) {
    const float d = static_cast<float>(x - r.x) * 60.0f / static_cast<float>(r.w) - 60.0f;
    c.vline(x, r.y + 1, r.bottom() - 2, d > -6.0f ? theme::accent : d > -18.0f ? theme::arp : theme::chB);
  }
  if (holdDb > -60.0f) c.vline(xOf(holdDb), r.y, r.bottom() - 1, theme::text);
  if (threshold) {
    const int tx = xOf(static_cast<float>(threshDb_));
    c.vline(tx, r.y - 3, r.bottom() + 1, theme::arp);
    c.line(static_cast<float>(tx) - 2.0f, static_cast<float>(r.y) - 5.0f, static_cast<float>(tx) + 2.0f, static_cast<float>(r.y) - 5.0f, theme::arp);
    c.line(static_cast<float>(tx) - 2.0f, static_cast<float>(r.y) - 5.0f, static_cast<float>(tx), static_cast<float>(r.y) - 2.0f, theme::arp);
    c.line(static_cast<float>(tx) + 2.0f, static_cast<float>(r.y) - 5.0f, static_cast<float>(tx), static_cast<float>(r.y) - 2.0f, theme::arp);
  }
}

void SmpScreen::drawRec(Canvas& c, double ms) {
  (void)ms;
  const int x0 = kBodyX, x1 = kBodyR;
  const bool busy = recorder_ && recorder_->busy();
  const int sel = body_ ? recRow_ : -1;
  char buf[48];
  if (source_ == 0) {
    drawRow(c, x0, x1, 20, "SOURCE", "MIC", sel == 0, busy);
    drawRow(c, x0, x1, 30, "START", kMicStarts[micStart_], sel == 1, busy);
    std::snprintf(buf, sizeof buf, "%d dB", threshDb_);
    drawRow(c, x0, x1, 40, "THRESHOLD", micStart_ == 1 ? buf : "--", sel == 2, micStart_ != 1 || busy);
    std::snprintf(buf, sizeof buf, "%.0f s · MONO", kMicMaxSeconds);
    drawRow(c, x0, x1, 50, "MAX LENGTH", buf, sel == 3, false, theme::text3);
    std::snprintf(buf, sizeof buf, "%d dB", synth_ ? synth_->micGainDb() : 36);
    drawRow(c, x0, x1, 60, "MIC GAIN", buf, sel == 4);
    drawMeter(c, {x0 + 4, 80, 241, 8}, levIn_, holdIn_, micStart_ == 1);
  } else {
    drawRow(c, x0, x1, 20, "SOURCE", "RESAMPLE · MASTER", sel == 0, busy);
    drawRow(c, x0, x1, 30, "START", kResStarts[resStart_], sel == 1, busy);
    double sec = 0.0;
    if (resStart_ == 2) {
      sec = bars_ * 4.0 * 60.0 / std::max(20.0, synth_ ? synth_->tempo() : 120.0);
      std::snprintf(buf, sizeof buf, "%d BAR%s · %.1f s", bars_, bars_ > 1 ? "S" : "", sec);
    } else {
      std::snprintf(buf, sizeof buf, "--");
    }
    // Longer than the limit (amber): the take stops at the limit.
    drawRow(c, x0, x1, 40, "LENGTH", buf, sel == 2, resStart_ != 2 || busy, sec > kResampleMaxSeconds ? theme::arp : 0);
    std::snprintf(buf, sizeof buf, "%.0f s · STEREO", kResampleMaxSeconds);
    drawRow(c, x0, x1, 50, "MAX LENGTH", buf, sel == 3, false, theme::text3);
    drawMeter(c, {x0 + 4, 66, 241, 4}, levL_, holdL_, false);
    drawMeter(c, {x0 + 4, 72, 241, 4}, levR_, holdR_, false);
  }
  {  // the meter's scale
    const char* lab[] = {"-60", "-40", "-20", "-6", "0"};
    const float dbs[] = {-60, -40, -20, -6, 0};
    const int my = source_ == 0 ? 96 : 84;
    for (int i = 0; i < 5; ++i) {
      const int x = x0 + 4 + static_cast<int>((dbs[i] + 60.0f) / 60.0f * 241.0f);
      const int w = fonts_.width(Face::Mono, theme::kTiny, lab[i]);
      fonts_.draw(c, Face::Mono, theme::kTiny, std::clamp(x - w / 2, x0 + 4, x0 + 245 - w), my, lab[i], theme::text3);
    }
  }
  // The state.
  const int sy = source_ == 0 ? 107 : 97;
  std::string state;
  Color col = theme::text3;
  if (busy) {
    const og::Recorder::State s = recorder_->state();
    if (s == og::Recorder::State::Waiting) {
      const og::Recorder::Take& t = recorder_->take();
      state = tr(t.source == og::RecSource::Input && t.gateDb > -200.0f ? "smp.wait_threshold"
                 : t.start == og::RecStart::Bar                          ? "smp.wait_bar"
                 : t.start == og::RecStart::Note                         ? "smp.wait_note"
                                                                         : "smp.wait");
      col = theme::arp;
    } else {
      state = tr(s == og::Recorder::State::Finishing ? "smp.finishing" : "smp.recording");
      col = theme::accent;
    }
    c.fillRound({x0 + 4, sy - 6, 5, 5}, 2, col);
    fonts_.draw(c, Face::Text, theme::kSmall, x0 + 13, sy, state, col);
    std::snprintf(buf, sizeof buf, "%.1f / %.0f s", recorder_->seconds(), recorder_->take().maxSeconds);
    fonts_.draw(c, Face::Mono, theme::kTiny, x1 - 4 - fonts_.width(Face::Mono, theme::kTiny, buf), sy, buf, theme::text2);
    if (recorder_->take().start == og::RecStart::Bar && recorder_->take().bars > 0 && s != og::Recorder::State::Waiting) {
      const double barSec = 4.0 * 60.0 / std::max(20.0, synth_ ? synth_->tempo() : 120.0);
      const int bar = std::min(recorder_->take().bars, static_cast<int>(recorder_->seconds() / barSec) + 1);
      std::snprintf(buf, sizeof buf, "%d / %d", bar, recorder_->take().bars);
      fonts_.draw(c, Face::MonoBold, theme::kTiny, x0 + 150, sy, buf, theme::accentLight);
    }
  } else {
    fonts_.draw(c, Face::Text, theme::kSmall, x0 + 4, sy, tr(source_ == 0 && mic_ < 0 ? "smp.no_mic" : "smp.ready"),
                source_ == 0 && mic_ < 0 ? theme::accent : theme::text3);
  }
  // The hint.
  const Rect h{x0 + 2, 113, 247, 19};
  if (source_ == 0 && !(volumeShown_ && headphones_)) {
    c.fillRound(h, 2, theme::surface);
    c.strokeRound(h, 2, theme::line2);
    fonts_.draw(c, Face::Text, theme::kTiny, h.x + 5, h.y + 8, tr("smp.hint_speaker1"), theme::text2);
    fonts_.draw(c, Face::Text, theme::kTiny, h.x + 5, h.y + 16, tr("smp.hint_speaker2"), theme::text2);
  } else if (source_ == 1) {
    fonts_.draw(c, Face::Text, theme::kTiny, x0 + 4, 112, tr("smp.hint_play_on"), theme::text3);
  }
}

void SmpScreen::drawTake(Canvas& c) {
  const int x0 = kBodyX, x1 = kBodyR;
  fonts_.draw(c, Face::Text, theme::kSmall, x0 + 2, 28, tr("smp.take_title"), theme::accentLight);
  const Rect w{x0 + 2, 32, 247, 44};
  c.fillRound(w, 3, theme::accentBg2);
  c.strokeRound(w, 3, theme::accentLine);
  const Rect in{w.x + 3, w.y + 2, w.w - 6, w.h - 4};
  drawWave(c, in, takePeaks_, theme::accent);
  if (playing("take") && take_ && !take_->samples.empty() && synth_) {
    const int64_t n = static_cast<int64_t>(take_->samples[0].size());
    const int64_t pos = std::min(n, preview_.position());
    if (n > 0) c.vline(in.x + static_cast<int>(in.w * pos / n), w.y + 1, w.bottom() - 2, theme::text);
  }
  char buf[64];
  float peak = 0.0f;
  for (float p : takePeaks_) peak = std::max(peak, p);
  const double sec = take_ && !take_->samples.empty() && take_->sampleRate > 0
                         ? static_cast<double>(take_->samples[0].size()) / take_->sampleRate
                         : 0.0;
  std::snprintf(buf, sizeof buf, "%.1f s · %s · PEAK %.1f dBFS", sec, take_ && take_->channels > 1 ? "STEREO" : "MONO",
                static_cast<double>(toDb(peak)));
  fonts_.draw(c, Face::Mono, theme::kTiny, x0 + 2, 86, buf, theme::text3);
  drawRow(c, x0, x1, 90, "NAME", takeName_, true);
  drawRow(c, x0, x1, 100, "SAVE TO", "Samples/", false);
  fonts_.draw(c, Face::MonoBold, theme::kTiny, x0 + 4, 122, "SPACE", theme::text2);
  fonts_.draw(c, Face::Text, theme::kTiny, x0 + 27, 122, tr("smp.listen"), theme::text3);
  fonts_.draw(c, Face::Text, theme::kTiny, x0 + 52, 122, tr("smp.take_next"), theme::text3);
}

// --- MISSING (v0.99.8) ---------------------------------------------------------

namespace {
std::string parentOf(const std::string& rel) {
  const size_t s = rel.rfind('/');
  return s == std::string::npos ? std::string() : rel.substr(0, s);
}
std::string nameOf(const std::string& rel) { return rel.substr(rel.rfind('/') + 1); }
}  // namespace

void SmpScreen::openMissing() {
  page_ = Missing;
  body_ = true;
  mi_.dirty = true;
}

void SmpScreen::refreshMissing() {
  mi_.dirty = false;
  if (!synth_) {
    mi_.files.clear();
    return;
  }
  mi_.rev = synth_->patchRevision();
  const std::string keep = mi_.row >= 0 && mi_.row < static_cast<int>(mi_.files.size()) ? mi_.files[static_cast<size_t>(mi_.row)] : "";
  mi_.files = synth_->missingFiles();
  mi_.row = 0;
  for (size_t i = 0; i < mi_.files.size(); ++i)
    if (mi_.files[i] == keep) mi_.row = static_cast<int>(i);
  // The offer stands while its files are still missing and their new places are there.
  auto stale = [this](const std::pair<std::string, std::string>& b) {
    return std::find(mi_.files.begin(), mi_.files.end(), b.first) == mi_.files.end() || !synth_->materialExists(b.second);
  };
  mi_.batch.erase(std::remove_if(mi_.batch.begin(), mi_.batch.end(), stale), mi_.batch.end());
}

const og::MaterialFound* SmpScreen::foundFor(const std::string& rel) const {
  const auto it = mi_.found.find(rel);
  return it == mi_.found.end() ? nullptr : &it->second;
}

void SmpScreen::startFind() {
  if (findJob_.running() || mi_.row < 0 || mi_.row >= static_cast<int>(mi_.files.size())) return;
  const std::string rel = mi_.files[static_cast<size_t>(mi_.row)];
  const std::string data = dataDir(), top = og::materialTopOf(rel), name = nameOf(rel);
  findStop_->store(false);
  auto stop = findStop_;
  findJob_.start(rel, [data, top, name, stop] { return og::findMaterialByName(data, top, name, stop.get()); });
}

void SmpScreen::fixMissing(const std::string& to) {
  if (!synth_ || mi_.row < 0 || mi_.row >= static_cast<int>(mi_.files.size())) return;
  const std::string rel = mi_.files[static_cast<size_t>(mi_.row)];
  if (synth_->relinkSources({{rel, to}}) == 0) {
    say(tr("missing.too_long"), now_, 3000.0);
    return;
  }
  // The other missing files of the same old folder, found under the same names in the new one.
  mi_.batch = synth_->sameFolderMoves(rel, to);
  if (mi_.batch.empty())
    say(trf("missing.fixed", {nameOf(to)}), now_, 3000.0);
  else
    say(trf("missing.fixed_more", {nameOf(to), std::to_string(mi_.batch.size())}), now_, 6000.0);
  refreshMissing();
}

void SmpScreen::applyBatch() {
  if (!synth_ || mi_.batch.empty()) return;
  const int n = synth_->relinkSources(mi_.batch);
  mi_.batch.clear();
  say(trf("missing.fixed_all", {std::to_string(n)}), now_, 3000.0);
  refreshMissing();
}

void SmpScreen::handleMissingKeys(const KeyAction& a, double ms) {
  const bool press = a.type == KeyAction::Press;
  const Arrow ar = arrowOf(a.key);
  const int n = static_cast<int>(mi_.files.size());
  if (ar == Arrow::Up || ar == Arrow::Down) {
    mi_.row = std::clamp(mi_.row + (ar == Arrow::Up ? -1 : 1), 0, std::max(0, n - 1));
    mi_.cand = 0;
    return;
  }
  if (n == 0 || mi_.row >= n) return;
  const og::MaterialFound* fd = foundFor(mi_.files[static_cast<size_t>(mi_.row)]);
  if (press && (ar == Arrow::Left || ar == Arrow::Right) && fd && !fd->rels.empty()) {
    const int c = static_cast<int>(fd->rels.size());
    mi_.cand = (mi_.cand + (ar == Arrow::Left ? c - 1 : 1)) % c;
  } else if (press && a.key == Key::Enter) {
    if (!mi_.batch.empty() && a.shift())
      applyBatch();
    else if (fd && !fd->rels.empty())
      fixMissing(fd->rels[static_cast<size_t>(std::clamp(mi_.cand, 0, static_cast<int>(fd->rels.size()) - 1))]);
    else if (!fd)
      startFind();
  }
  (void)ms;
}

void SmpScreen::missingSoftKey(int index, double ms) {
  (void)ms;
  if (mi_.row < 0 || mi_.row >= static_cast<int>(mi_.files.size())) return;
  const og::MaterialFound* fd = foundFor(mi_.files[static_cast<size_t>(mi_.row)]);
  if (index == 0) {
    mi_.found.erase(mi_.files[static_cast<size_t>(mi_.row)]);  // FIND: again (files may have come)
    startFind();
  } else if (index == 1 && fd && !fd->rels.empty()) {
    fixMissing(fd->rels[static_cast<size_t>(std::clamp(mi_.cand, 0, static_cast<int>(fd->rels.size()) - 1))]);
  } else if (index == 2) {
    applyBatch();
  }
}

void SmpScreen::drawMissing(Canvas& c, double ms) {
  (void)ms;
  const int n = static_cast<int>(mi_.files.size());
  fonts_.draw(c, Face::Text, theme::kSmall, kBodyX, 28,
              n == 0 ? tr("missing.none") : trf("missing.count", {std::to_string(n)}), n == 0 ? theme::text2 : theme::accent);
  if (n == 0) {
    int y = 46;
    for (const std::string& l : wrapText(fonts_, Face::Text, theme::kTiny, tr("missing.none_info"), kBodyR - kBodyX - 4, 4)) {
      fonts_.draw(c, Face::Text, theme::kTiny, kBodyX, y, l, theme::text3);
      y += 9;
    }
    return;
  }
  if (mi_.row < mi_.top) mi_.top = mi_.row;
  if (mi_.row >= mi_.top + kListRows) mi_.top = mi_.row - kListRows + 1;
  for (int i = 0; i < kListRows && mi_.top + i < n; ++i) {
    const int row = mi_.top + i;
    const std::string& f = mi_.files[static_cast<size_t>(row)];
    const int y = 33 + i * 11;
    const Rect b{kBodyX, y, 142, 10};
    const bool sel = row == mi_.row;
    if (sel) {
      c.fillRound(b, 2, theme::accentBg);
      c.strokeRound(b, 2, body_ ? theme::accent : theme::accentLine);
    }
    fonts_.draw(c, Face::Mono, theme::kSmall, b.x + 3, y + 8, fitPath(fonts_, Face::Mono, theme::kSmall, f, 120), sel ? theme::text : theme::text2);
    const og::MaterialFound* fd = foundFor(f);
    const bool busy = findJob_.running() && findJob_.key == f;
    const std::string mark = busy ? "…" : !fd ? "?" : std::to_string(fd->rels.size());
    fonts_.draw(c, Face::MonoBold, theme::kTiny, b.right() - 3 - fonts_.width(Face::MonoBold, theme::kTiny, mark), y + 8, mark,
                fd && !fd->rels.empty() ? theme::arp : theme::text3);
  }
  if (n > kListRows) {
    const int h = 77 * kListRows / n, y = 33 + (77 - h) * mi_.top / std::max(1, n - kListRows);
    c.fillRect({206, y, 1, h}, theme::text3);
  }
  // v0.99.8.1: two short lines inside the list's width (they ran under the
  // panel); "SAVE keeps it" is said by the fix's own message.
  const int hintW = 206 - kBodyX;
  const int enterW = fonts_.width(Face::MonoBold, theme::kTiny, "ENTER") + 4;
  fonts_.draw(c, Face::MonoBold, theme::kTiny, kBodyX, 120, "ENTER", theme::text2);
  fonts_.draw(c, Face::Text, theme::kTiny, kBodyX + enterW, 120, fitText(fonts_, Face::Text, theme::kTiny, tr("missing.keys"), hintW - enterW), theme::text3);
  const int shiftW = fonts_.width(Face::MonoBold, theme::kTiny, "SHIFT+ENTER") + 4;
  fonts_.draw(c, Face::MonoBold, theme::kTiny, kBodyX, 130, "SHIFT+ENTER", mi_.batch.empty() ? theme::text3 : theme::text2);
  fonts_.draw(c, Face::Text, theme::kTiny, kBodyX + shiftW, 130, fitText(fonts_, Face::Text, theme::kTiny, tr("missing.keys_all"), hintW - shiftW), theme::text3);
  // The selected one: its old place, then what was found.
  const Rect p{209, 33, 103, 99};
  c.fillRound(p, 3, theme::accentBg2);
  c.strokeRound(p, 3, theme::accentLine);
  if (mi_.row < 0 || mi_.row >= n) return;
  const std::string& f = mi_.files[static_cast<size_t>(mi_.row)];
  fonts_.draw(c, Face::MonoBold, theme::kSmall, p.x + 4, p.y + 10, fitText(fonts_, Face::MonoBold, theme::kSmall, nameOf(f), p.w - 8), theme::text);
  fonts_.draw(c, Face::Mono, theme::kTiny, p.x + 4, p.y + 19, fitPath(fonts_, Face::Mono, theme::kTiny, parentOf(f) + "/", p.w - 8), theme::text3);
  const og::MaterialFound* fd = foundFor(f);
  const bool busy = findJob_.running() && findJob_.key == f;
  int y = p.y + 32;
  if (busy || !fd || fd->rels.empty()) {
    const std::string t = busy ? tr("missing.searching") : !fd ? tr("missing.not_searched")
                                                       : trf(fd->partial ? "missing.none_found_partial" : "missing.none_found", {og::materialTopOf(f)});
    for (const std::string& l : wrapText(fonts_, Face::Text, theme::kTiny, t, p.w - 8, 6)) {
      fonts_.draw(c, Face::Text, theme::kTiny, p.x + 4, y, l, theme::text3);
      y += 9;
    }
    return;
  }
  fonts_.draw(c, Face::Text, theme::kTiny, p.x + 4, y, trf("missing.found", {std::to_string(fd->rels.size())}), theme::arp);
  y += 4;
  const int shown = std::min<int>(5, static_cast<int>(fd->rels.size()));
  const int first = std::clamp(mi_.cand - shown + 1, 0, std::max(0, static_cast<int>(fd->rels.size()) - shown));
  for (int i = 0; i < shown; ++i) {
    const int k = first + i;
    const Rect cb{p.x + 2, y + 2 + i * 11, p.w - 4, 10};
    if (k == mi_.cand) {
      c.fillRound(cb, 2, theme::accentBg);
      c.strokeRound(cb, 2, theme::arp);
    }
    // The folder it is in (the name is the same).
    fonts_.draw(c, Face::Mono, theme::kTiny, cb.x + 2, cb.y + 8,
                fitPath(fonts_, Face::Mono, theme::kTiny, parentOf(fd->rels[static_cast<size_t>(k)]) + "/", cb.w - 4),
                k == mi_.cand ? theme::text : theme::text2);
  }
  if (fd->partial)
    fonts_.draw(c, Face::Text, theme::kTiny, p.x + 4, p.bottom() - 3, tr("missing.partial"), theme::text3);
}

}  // namespace og::ui
