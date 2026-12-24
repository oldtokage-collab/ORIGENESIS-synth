#include "synth.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <list>
#include <mutex>

#if defined(__linux__)
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <unistd.h>
#endif

#include "core/amp_params.h"
#include "core/event.h"
#include "core/mod_edit.h"
#include "fx/fx_params.h"
#include "i18n.h"
#include "material.h"
#include "material_path.h"
#include "patch_card.h"
#include "file_util.h"
#include "modes/grand.h"
#include "modes/mode.h"
#include "core/random_patch.h"
#include "disk_writer.h"
#include "perform/step_presets.h"
#include "patch_json.h"
#include "patch_manage.h"
#include "paths.h"
#include "proc/proc.h"
#include "reset.h"
#include "resource_loader.h"
#include "settings.h"
#include "wav.h"

namespace og::ui {

namespace {

// v0.97: decoded pictures kept between preparations, so a develop change
// (IMG) or switching back to a patch does not decode the files again. Keyed
// by the resolved file and its time. Shared by the UI thread (IMG) and the
// load / develop worker (never the audio thread). v0.98.3.1: the pictures are
// handed out shared, never copied (a copy of a camera photo was 97 MB), and
// the cache holds at most kKeepBytes (the newest picture always).
class CachedLoader : public og::ResourceLoader {
 public:
  CachedLoader(const std::string& dir, bool confined) : base_(dir, confined) {}
  bool loadWave(const std::string& source, std::vector<float>& cycle, std::string& error) override {
    return base_.loadWave(source, cycle, error);
  }
  bool loadAudio(const std::string& source, og::AudioData& out, std::string& error) override {
    return base_.loadAudio(source, out, error);
  }
  bool loadImage(const std::string& source, og::ImageData& out, std::string& error) override {
    std::shared_ptr<const og::ImageData> img = loadImageShared(source, error);
    if (!img) return false;
    out = *img;
    return true;
  }
  std::shared_ptr<const og::ImageData> loadImageShared(const std::string& source, std::string& error) override {
    namespace fs = std::filesystem;
    const std::string path = base_.resolve(source);
    std::error_code ec;
    const auto time = fs::last_write_time(path, ec);
    const long long stamp = ec ? 0 : static_cast<long long>(time.time_since_epoch().count());
    const std::string key = path + "|" + std::to_string(stamp);
    {
      std::lock_guard<std::mutex> lock(mutex());
      for (auto it = list().begin(); it != list().end(); ++it)
        if (it->first == key) {
          list().splice(list().begin(), list(), it);  // the newest first
          return list().front().second;
        }
    }
    auto img = std::make_shared<og::ImageData>();
    if (!base_.loadImage(source, *img, error)) return nullptr;
    std::shared_ptr<const og::ImageData> shared = std::move(img);
    std::lock_guard<std::mutex> lock(mutex());
    list().emplace_front(key, shared);
    size_t bytes = 0;
    for (auto it = list().begin(); it != list().end();) {
      bytes += it->second->pixels.size() * sizeof(float);
      if (it != list().begin() && bytes > kKeepBytes) {
        it = list().erase(it);
      } else {
        ++it;
      }
    }
    return shared;
  }
  static void clearCache() {
    std::lock_guard<std::mutex> lock(mutex());
    list().clear();
  }

 private:
  static constexpr size_t kKeepBytes = 24u << 20;  // about two shrunk photos (1024 x 768 RGB: 9.4 MB)
  static std::mutex& mutex() {
    static std::mutex m;
    return m;
  }
  static std::list<std::pair<std::string, std::shared_ptr<const og::ImageData>>>& list() {
    static std::list<std::pair<std::string, std::shared_ptr<const og::ImageData>>> l;
    return l;
  }
  og::FileResourceLoader base_;
};

// Keep the single background patch/audition load worker at normal SCHED_OTHER
// priority and off the dedicated audio core (core 3 on Cardputer Zero).
void configureLoadWorkerThread(int avoidCpu) {
#if defined(__linux__)
  if (avoidCpu >= 0) {
    const long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
    if (ncpu > 1) {
      cpu_set_t set;
      CPU_ZERO(&set);
      for (long c = 0; c < ncpu && c < CPU_SETSIZE; ++c) {
        if (c != avoidCpu) CPU_SET(static_cast<int>(c), &set);
      }
      pthread_setaffinity_np(pthread_self(), sizeof set, &set);
    }
  }
  sched_param sp{};
  sp.sched_priority = 0;
  pthread_setschedparam(pthread_self(), SCHED_OTHER, &sp);
  (void)setpriority(PRIO_PROCESS, 0, 5);
#else
  (void)avoidCpu;
#endif
}

}  // namespace

std::shared_ptr<const og::ImageData> Synth::loadImage(const std::string& source, std::string* error) const {
  CachedLoader loader(dir_.empty() ? std::string(".") : dir_, confined_);
  std::string e;
  std::shared_ptr<const og::ImageData> img = loader.loadImageShared(source, e);
  if (error) *error = e;
  return img;
}

std::shared_ptr<const og::ImageGrid> Synth::preparedImage(const std::string& source, bool undeveloped) const {
  // v0.99.4: a slot painted in memory under that name first.
  for (int i = 0; i < og::kNumImageSlots; ++i) {
    const LiveImage* li = liveImage(i);
    if (li && source == patch_.images[static_cast<size_t>(i)].source.data())
      return undeveloped ? li->source : li->developed;
  }
  // The playing patch's own grid of that file (no decoding), if it has one.
  if (!shown_) return nullptr;
  for (int i = 0; i < og::kNumImageSlots; ++i) {
    const og::ImageSlot& im = shown_->patch.images[static_cast<size_t>(i)];
    if (im.empty() || source != im.source.data()) continue;
    if (!undeveloped) return shown_->ownedImages[static_cast<size_t>(i)];
    if (og::isIdentity(im.develop)) return shown_->ownedImages[static_cast<size_t>(i)];
    if (shown_->sourceImages[static_cast<size_t>(i)]) return shown_->sourceImages[static_cast<size_t>(i)];
  }
  return nullptr;
}

std::pair<int, int> Synth::preparedImageSize(const std::string& source) const {
  for (int i = 0; i < og::kNumImageSlots; ++i) {
    const LiveImage* li = liveImage(i);
    if (li && source == patch_.images[static_cast<size_t>(i)].source.data()) return li->fileSize;
  }
  if (!shown_) return {0, 0};
  for (int i = 0; i < og::kNumImageSlots; ++i) {
    const og::ImageSlot& im = shown_->patch.images[static_cast<size_t>(i)];
    if (!im.empty() && source == im.source.data() && shown_->ownedImages[static_cast<size_t>(i)])
      return shown_->imageFileSize[static_cast<size_t>(i)];
  }
  return {0, 0};
}

const char* modeShortName(og::SynthMode m) {
  static const char* const kNames[] = {"VA", "FM", "WT", "ADD", "GRAN", "SAMP", "TAPE", "IMG", "VOICE", "VEC", "WEST", "MODAL", "VOCODER", "GRAND"};
  const int i = static_cast<int>(m);
  return og::isValidSynthMode(i) ? kNames[i] : "?";
}

const char* procShortName(og::ProcType t) {
  static const char* const kNames[] = {"OFF", "FILTER", "COMB", "FORMANT", "RING", "SHAPER", "IMG FLT"};
  const int i = static_cast<int>(t);
  return og::isValidProcType(i) ? kNames[i] : "?";
}

const char* arpPatternName(og::ArpPattern p) {
  static const char* const kNames[] = {"UP", "DOWN", "UP/DN", "RANDOM", "ORDER", "STEP"};
  const int i = static_cast<int>(p);
  return og::isValidArpPattern(i) ? kNames[i] : "?";
}

const char* arpRateName(og::ArpRate r) {
  static const char* const kNames[] = {"1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32"};
  const int i = static_cast<int>(r);
  return og::isValidArpRate(i) ? kNames[i] : "?";
}

std::string noteName(int note) {
  static const char* const kNames[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  note = std::clamp(note, 0, 127);
  return std::string(kNames[note % 12]) + std::to_string(note / 12 - 1);
}

namespace {
const char* const kSavingError = "a file is being saved";
}  // namespace

Synth::Synth(og::Engine& engine) : e_(engine) {
  // The LATCH soft key replaces the chord with the next one (SPEC 19 #69),
  // also for the ARP's latch.
  arp_.latchMode = og::LatchMode::Chord;
  patch_ = og::makeInitPatch();
  ampMemory_ = {};
  name_ = "INIT";
}

void Synth::post(const og::Event& ev) { e_.postEvent(ev); }

int Synth::scanPatches(const std::string& dir, const std::string& resourceDir) {
  namespace fs = std::filesystem;
  const std::string loaded = patchFile();
  // v0.99.30 (S10): a file with the same path, time and size as before is not
  // read again (a hundred patches take the UI thread 0.2 s on the device).
  const std::vector<PatchEntry> before = std::move(library_);  // sorted by path
  files_.clear();
  library_.clear();
  patchFolder_ = dir;
  dir_ = resourceDir.empty() ? dir : resourceDir;
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator(dir, ec)) {
    if (entry.is_regular_file(ec) && entry.path().extension() == ".json") files_.push_back(entry.path().string());
  }
  std::sort(files_.begin(), files_.end());
  for (const std::string& f : files_) {
    PatchEntry e;
    e.file = f;
    // Asked before the file is read: written to meanwhile, it is read again next time.
    e.stamp = PatchEntry::Stamp{fs::last_write_time(f, ec), fs::file_size(f, ec), true};
    if (ec) e.stamp.known = false;
    const auto old = std::lower_bound(before.begin(), before.end(), f, [](const PatchEntry& a, const std::string& b) { return a.file < b; });
    if (e.stamp.known && old != before.end() && old->file == f && old->stamp == e.stamp) {
      library_.push_back(*old);
      continue;
    }
    readEntry(e);
    library_.push_back(std::move(e));
  }
  // v0.99.29 (R1): the loaded patch keeps its file, not its number.
  if (index_ >= 0) {
    const auto it = std::find(files_.begin(), files_.end(), loaded);
    index_ = it == files_.end() ? -1 : static_cast<int>(it - files_.begin());
  }
  return patchCount();
}

int Synth::findPatchFile(const std::string& path) const {
  // The same name in the same folder first; other ways to write a path (and
  // each of them asks the disk) only when it is not there.
  namespace fs = std::filesystem;
  if (path.empty()) return -1;
  for (size_t i = 0; i < files_.size(); ++i)
    if (files_[i] == path) return static_cast<int>(i);
  std::error_code ec;
  const fs::path name = fs::path(path).filename();
  for (size_t i = 0; i < files_.size(); ++i)
    if (fs::path(files_[i]).filename() == name && fs::equivalent(files_[i], path, ec)) return static_cast<int>(i);
  for (size_t i = 0; i < files_.size(); ++i)
    if (fs::equivalent(files_[i], path, ec)) return static_cast<int>(i);
  return -1;
}

void Synth::forgetPatchFile(const std::string& path) {
  const auto name = std::filesystem::path(path).filename();
  for (PatchEntry& e : library_)
    if (std::filesystem::path(e.file).filename() == name) e.stamp = PatchEntry::Stamp{};
}

void Synth::handedOver() {
  ++shownSerial_;
  handWaiting_ = e_.patchWaiting();
  handEdits_ = editSerial_;
}

void Synth::serviceHandOver() {
  // v0.99.30 (S6): a patch had to wait for the audio thread. Edits made
  // meanwhile went to the patches before it: hand over the patch as it is now.
  if (!handWaiting_ || e_.patchWaiting()) return;
  handWaiting_ = false;
  if (handEdits_ != editSerial_ && !auditioning()) startEditOrPrepare();
}

void Synth::readEntry(PatchEntry& e) {
  // v0.95: the name, meta and facts the PATCH list shows.
  namespace fs = std::filesystem;
  og::Patch p;
  if (og::loadPatchFileWithMeta(e.file, p, e.meta).ok) e.facts = og::patchFacts(p);
  else e.stamp.known = false;  // tried again each time
  e.name = p.name.data();
  if (e.name.empty()) e.name = fs::path(e.file).stem().string();
  std::error_code ec;
  const auto t = fs::last_write_time(e.file, ec);
  if (!ec) e.mtime = og::fileTimeToUnix(t);  // v0.99.8.1: Unix seconds
}

void Synth::useInitPatch() {
  abortAuditionNoRestore();
  dropLoad();
  randomHistory_.clear();  // v0.99.29 (R2)
  patch_ = og::makeInitPatch();
  ampMemory_ = {};
  name_ = "INIT";
  index_ = -1;
  edited_ = editedSinceRandom_ = false;
  meta_ = og::PatchMeta{};
  if (e_.setPatch(patch_, nullptr, nullptr, &shown_)) handedOver();
  voices_ = estimate();
  ++patchRev_;
}

// v0.99.29 (R10): `reuse` is made before patch_ is replaced: a wave drawn or a
// picture painted in memory belongs to the file name patch_ had until then.
void Synth::applyPreparedPatchNow(const std::shared_ptr<og::ResourceReuse>& reuse) {
  CachedLoader loader(dir_.empty() ? std::string(".") : dir_, confined_);
  const auto t0 = std::chrono::steady_clock::now();
  auto* p = new og::PreparedPatch();
  og::preparePatch(patch_, *p, &loader, e_.sampleRate(), reuse.get());
  countPrep(true, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
  if (e_.setPrepared(p, &shown_)) handedOver();
  voices_ = estimate();
}

void Synth::pushRandomHistory() {
  RandomSnapshot snap;
  snap.patch = patch_;
  snap.meta = meta_;
  snap.name = name_;
  snap.file = patchFile();
  snap.edited = edited_;
  snap.editedSinceRandom = editedSinceRandom_;
  if (static_cast<int>(randomHistory_.size()) >= kRandomHistoryMax) {
    randomHistory_.erase(randomHistory_.begin());
  }
  randomHistory_.push_back(std::move(snap));
}

uint32_t Synth::nextRandomSeed(uint32_t requested) {
  if (requested != 0) return requested;
  const auto nowUs = static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
  uint32_t s = static_cast<uint32_t>(nowUs ^ (nowUs >> 21)) ^ (randomSeedState_ * 1664525u + 1013904223u);
  if (s == 0) s = 0x5A17D391u;
  randomSeedState_ = s;
  return s;
}

bool Synth::loadTransientPatch(const og::Patch& p, const og::PatchMeta& meta) {
  if (refuseWhileSaving()) return false;
  abortAuditionNoRestore();
  dropLoad();
  pushRandomHistory();  // v0.99.29 (S4): PREV RAND brings the patch back, with its unsaved edits
  const std::shared_ptr<og::ResourceReuse> reuse = reuseOfShown();
  patch_ = p;
  ampMemory_ = {};
  meta_ = meta;
  meta_.factory = false;
  meta_.id.clear();
  name_ = patch_.name[0] ? std::string(patch_.name.data()) : std::string("INIT");
  index_ = -1;
  edited_ = editedSinceRandom_ = false;
  applyPreparedPatchNow(reuse);
  ++patchRev_;
  return true;
}

og::RandomPatchResult Synth::generateRandomPatch(uint32_t seed) {
  if (refuseWhileSaving()) {
    og::RandomPatchResult none;
    none.activeChannels = 0;
    return none;
  }
  abortAuditionNoRestore();
  dropLoad();
  pushRandomHistory();
  const uint32_t s = nextRandomSeed(seed);
  ++randomSerial_;
  if (randomSerial_ > 99) randomSerial_ = 1;
  og::RandomPatchResult res = og::makeRandomPatch(s, randomSerial_);
  const std::shared_ptr<og::ResourceReuse> reuse = reuseOfShown();
  patch_ = res.patch;
  ampMemory_ = {};
  meta_ = og::PatchMeta{};
  name_ = patch_.name[0] ? std::string(patch_.name.data()) : std::string("Rand");
  index_ = -1;
  edited_ = editedSinceRandom_ = false;
  modeMemory_ = {};
  slotMemory_ = {};
  applyPreparedPatchNow(reuse);
  ++patchRev_;
  return res;
}

og::RandomChannelResult Synth::randomizeChannel(int channel, bool keepMode, uint32_t seed) {
  og::RandomChannelResult res;
  if (channel < 0 || channel >= og::config::kNumChannels || refuseWhileSaving()) return res;
  abortAuditionNoRestore();
  pushRandomHistory();
  const uint32_t s = nextRandomSeed(seed);
  res = og::randomizeChannel(patch_, channel, keepMode, s);
  if (!res.ok) {
    if (!randomHistory_.empty()) randomHistory_.pop_back();
    return res;
  }
  modeMemory_[static_cast<size_t>(channel)] = {};
  slotMemory_[static_cast<size_t>(channel)] = {};
  if (res.mode != og::SynthMode::Grand) ampMemory_[static_cast<size_t>(channel)] = {};
  handOver();
  editedSinceRandom_ = false;  // the * is RANDOM's own: undo brings all of it back
  return res;
}

bool Synth::undoRandomPatch() {
  if (randomHistory_.empty() || refuseWhileSaving()) return false;
  abortAuditionNoRestore();
  dropLoad();
  RandomSnapshot snap = std::move(randomHistory_.back());
  randomHistory_.pop_back();
  const std::shared_ptr<og::ResourceReuse> reuse = reuseOfShown();
  patch_ = snap.patch;
  ampMemory_ = {};
  meta_ = std::move(snap.meta);
  name_ = std::move(snap.name);
  edited_ = snap.edited;
  editedSinceRandom_ = snap.editedSinceRandom;
  // v0.99.29 (R1): its file is looked for again: the same file with the same
  // patch in it. Gone (deleted, replaced): a new patch, SAVE asks for a name.
  index_ = -1;
  if (!snap.file.empty()) {
    for (size_t i = 0; i < files_.size() && index_ < 0; ++i)
      if (files_[i] == snap.file && library_[i].meta.id == meta_.id) index_ = static_cast<int>(i);
    if (index_ < 0) {
      meta_.id.clear();
      meta_.factory = false;
      edited_ = editedSinceRandom_ = true;
    }
  }
  modeMemory_ = {};
  slotMemory_ = {};
  applyPreparedPatchNow(reuse);
  ++patchRev_;
  return true;
}

void Synth::patchFileChanged(const std::string& file, const og::PatchMeta* meta, const std::string& name) {
  for (RandomSnapshot& s : randomHistory_) {
    if (file.empty() || s.file != file) continue;
    if (meta) {
      s.meta = *meta;
      s.name = name;
      s.patch.setName(name.c_str());
    } else {
      s.edited = s.editedSinceRandom = true;
    }
  }
}

void Synth::patchMetaWritten(const std::string& file, const og::PatchMeta& meta, const std::string& name) {
  patchFileChanged(file, &meta, name);
  if (file.empty() || file != patchFile()) return;
  // With edits not saved yet the loaded patch keeps its own name until SAVE,
  // as before; its file is the same patch either way (the id).
  meta_.id = meta.id;
  if (edited_) return;
  meta_ = meta;
  name_ = name;
  patch_.setName(name.c_str());
  ++patchRev_;
}

bool Synth::loadStepPreset(int index) {
  setStepPattern(og::stepPreset(index));
  if (arp_.pattern == og::ArpPattern::Step) return false;
  setArpField(og::ArpParamId::Pattern, static_cast<float>(og::ArpPattern::Step));
  return true;
}

void Synth::randomizeStep(uint32_t seed) {
  og::StepPattern p = step_;
  uint32_t rng = seed | 1u;
  og::randomizeStepPattern(p, rng);
  setStepPattern(p);
  lastRandomStep_ = step_;
  hasRandomStep_ = true;
}

bool Synth::stepPatternIsOwn(bool forRandom) const {
  if (og::isEmptyStepPattern(step_) || og::isStepPreset(step_)) return false;
  return !(forRandom && hasRandomStep_ && og::samePattern(step_, lastRandomStep_));
}

Synth::~Synth() {
  if (save_) {  // it is on the disk before the program goes on; nobody is told
    std::unique_lock<std::mutex> lk(save_->mu);
    save_->cv.wait(lk, [this] { return save_->over; });
    lk.unlock();
    save_.reset();
    og::endSave();
  }
  stopWorker();
  if (settingsDirty_ || patternDirty_) flushSaves();
}

void Synth::ensureWorker() {
  if (workerThread_.joinable()) return;
  workerStop_ = false;
  workerThread_ = std::thread([this] { workerLoop(); });
}

void Synth::stopWorker() {
  std::unique_ptr<WorkerResult> leftover;
  {
    std::lock_guard<std::mutex> lk(workerMu_);
    workerStop_ = true;
    pendingReq_.reset();
    leftover = std::move(readyRes_);
    workerCancel_.store(true, std::memory_order_release);
  }
  workerCv_.notify_one();
  if (workerThread_.joinable()) workerThread_.join();
  if (leftover && leftover->prepared) delete leftover->prepared;
  std::lock_guard<std::mutex> lk(workerMu_);
  if (readyRes_ && readyRes_->prepared) delete readyRes_->prepared;
  readyRes_.reset();
}

void Synth::submitWorker(std::unique_ptr<WorkerRequest> req, bool cancelRunning) {
  e_.collectGarbage();
  ensureWorker();
  std::unique_ptr<WorkerResult> drop;
  {
    std::lock_guard<std::mutex> lk(workerMu_);
    pendingReq_ = std::move(req);
    drop = std::move(readyRes_);
    if (cancelRunning) workerCancel_.store(true, std::memory_order_release);
  }
  workerCv_.notify_one();
  if (drop && drop->prepared) delete drop->prepared;
}

void Synth::cancelWorker() {
  std::unique_ptr<WorkerResult> drop;
  {
    std::lock_guard<std::mutex> lk(workerMu_);
    pendingReq_.reset();
    drop = std::move(readyRes_);
    workerCancel_.store(true, std::memory_order_release);
  }
  if (drop && drop->prepared) delete drop->prepared;
}

bool Synth::workerActive() const {
  std::lock_guard<std::mutex> lk(workerMu_);
  return workerBusy_ || pendingReq_ != nullptr || readyRes_ != nullptr;
}

void Synth::workerLoop() {
  configureLoadWorkerThread(workerAvoidCpu_);
  for (;;) {
    std::unique_ptr<WorkerRequest> req;
    std::unique_ptr<WorkerResult> dropOld;
    {
      std::unique_lock<std::mutex> lk(workerMu_);
      workerCv_.wait(lk, [this] { return workerStop_ || pendingReq_ != nullptr; });
      if (workerStop_) break;
      req = std::move(pendingReq_);
      dropOld = std::move(readyRes_);
      workerBusy_ = true;
      workerCancel_.store(false, std::memory_order_release);
    }
    if (dropOld && dropOld->prepared) delete dropOld->prepared;
    dropOld.reset();

    auto res = std::make_unique<WorkerResult>();
    res->kind = req->kind;
    res->id = req->id;
    res->index = req->index;
    res->meta = req->meta;
    res->name = req->name;
    res->morphMs = req->morphMs;
    res->editSerial = req->editSerial;

    if (req->kind == WorkerKind::AuditionPatch) {
      const og::PatchIoResult io = og::loadPatchFile(req->filePath, req->patch);
      if (!io.ok) {
        res->ok = false;
        res->error = io.error.empty() ? "cannot read patch file" : io.error;
      }
    }

    if (res->ok && !workerCancel_.load(std::memory_order_acquire)) {
      const auto t0 = std::chrono::steady_clock::now();
      CachedLoader loader(req->dir, req->confined);
      auto* p = new og::PreparedPatch();
      og::preparePatch(req->patch, *p, &loader, e_.sampleRate(), req->reuse.get(), &workerCancel_);
      res->prepMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      if (workerCancel_.load(std::memory_order_acquire)) {
        delete p;
        res->cancelled = true;
      } else {
        // Touch resource pages here on the background worker so the UI and
        // audio threads do not fault on them later.
        og::touchResources(p->res);
        res->prepared = p;
        res->patch = std::move(req->patch);
      }
    } else if (workerCancel_.load(std::memory_order_acquire)) {
      res->cancelled = true;
    }

    // Release reuse shared_ptrs before publishing so no extra material lingers.
    req.reset();

    std::unique_ptr<WorkerResult> toDelete;
    {
      std::lock_guard<std::mutex> lk(workerMu_);
      workerBusy_ = false;
      const bool superseded = workerStop_ || pendingReq_ != nullptr || workerCancel_.load(std::memory_order_acquire);
      if (res->cancelled || superseded) {
        toDelete = std::move(res);
      } else {
        toDelete = std::move(readyRes_);
        readyRes_ = std::move(res);
      }
    }
    if (toDelete && toDelete->prepared) delete toDelete->prepared;
  }
}

void Synth::abortAuditionNoRestore() {
  if (auditionAudioSwapped_) noteOff(60);
  auditionState_ = AuditionState::Idle;
  auditionTarget_ = -1;
  auditionAudioSwapped_ = false;
  auditionReqId_ = 0;
  restoreReqId_ = 0;
}

void Synth::recordAuditionError(const std::string& err) {
  auditionError_ = err.empty() ? "cannot read patch file" : err;
  ++auditionErrorSeq_;
}

std::unique_ptr<Synth::WorkerRequest> Synth::readPatchRequest(int i, std::string* error) const {
  if (files_.empty()) {
    if (error) *error = "no patches";
    return nullptr;
  }
  const int n = patchCount();
  auto req = std::make_unique<WorkerRequest>();
  req->kind = WorkerKind::PatchLoad;
  req->index = ((i % n) + n) % n;
  const std::string& file = files_[static_cast<size_t>(req->index)];
  const og::PatchIoResult r = og::loadPatchFileWithMeta(file, req->patch, req->meta);
  if (!r.ok) {
    if (error) *error = r.error;
    return nullptr;
  }
  req->dir = dir_.empty() ? std::string(".") : dir_;
  req->confined = confined_;
  req->name = req->patch.name.data();
  if (req->name.empty()) req->name = std::filesystem::path(file).stem().string();
  return req;
}

const og::PatchResources* Synth::resources() const {
  if (!shown_) return nullptr;
  if (uiResFor_ != shownSerial_) {
    uiRes_ = shown_->res;
    if (uiLiveWavesFor_ == shownSerial_) {
      for (int i = 0; i < og::config::kNumUserWaves; ++i) {
        if (uiLiveWaves_[static_cast<size_t>(i)]) {
          uiRes_.waves[static_cast<size_t>(i)] = uiLiveWaves_[static_cast<size_t>(i)].get();
        }
      }
    }
    for (int i = 0; i < og::kNumImageSlots; ++i) {
      const LiveImage* li = liveImage(i);
      if (li) uiRes_.images[static_cast<size_t>(i)] = li->developed.get();
    }
    uiResFor_ = shownSerial_;
    ++resourcesRev_;
  }
  return &uiRes_;
}

uint64_t Synth::resourcesRevision() const {
  resources();  // brings uiRes_ (and the revision) up to date
  return resourcesRev_;
}

const Synth::LiveImage* Synth::liveImage(int i) const {
  if (i < 0 || i >= og::kNumImageSlots || !shown_ || uiLiveImagesFor_ != shownSerial_) return nullptr;
  const LiveImage& li = uiLiveImages_[static_cast<size_t>(i)];
  return li.developed ? &li : nullptr;
}

std::shared_ptr<const og::ImageGrid> Synth::slotImage(int i, bool undeveloped) const {
  if (i < 0 || i >= og::kNumImageSlots) return nullptr;
  if (const LiveImage* li = liveImage(i)) return undeveloped ? li->source : li->developed;
  if (!shown_) return nullptr;
  const og::ImageSlot& im = shown_->patch.images[static_cast<size_t>(i)];
  if (im.empty()) return nullptr;
  if (!undeveloped || og::isIdentity(im.develop)) return shown_->ownedImages[static_cast<size_t>(i)];
  return shown_->sourceImages[static_cast<size_t>(i)];
}

std::pair<int, int> Synth::slotImageFileSize(int i) const {
  if (i < 0 || i >= og::kNumImageSlots) return {0, 0};
  if (const LiveImage* li = liveImage(i)) return li->fileSize;
  if (!shown_ || !shown_->ownedImages[static_cast<size_t>(i)]) return {0, 0};
  return shown_->imageFileSize[static_cast<size_t>(i)];
}

void Synth::applyLiveWavesToReuse(og::ResourceReuse& reuse) const {
  if (uiLiveWavesFor_ != shownSerial_) return;
  for (int i = 0; i < og::config::kNumUserWaves; ++i) {
    if (uiLiveWaves_[static_cast<size_t>(i)]) {
      reuse.patch.waves[static_cast<size_t>(i)] = patch_.waves[static_cast<size_t>(i)];
      reuse.waves[static_cast<size_t>(i)] = uiLiveWaves_[static_cast<size_t>(i)];
    }
  }
}

void Synth::applyLiveImagesToReuse(og::ResourceReuse& reuse) const {
  // v0.99.4: the painted grids replace the slots' material, under the name
  // the slot has now; whatever was made from those slots is made again.
  for (int i = 0; i < og::kNumImageSlots; ++i) {
    const LiveImage* li = liveImage(i);
    if (!li) continue;
    og::ImageSlot& rs = reuse.patch.images[static_cast<size_t>(i)];
    rs.source = patch_.images[static_cast<size_t>(i)].source;
    rs.develop = li->devFor;
    if (og::isIdentity(li->devFor)) {
      reuse.images[static_cast<size_t>(i)] = li->source;
      reuse.sourceImages[static_cast<size_t>(i)].reset();
    } else {
      reuse.images[static_cast<size_t>(i)] = li->developed;
      reuse.sourceImages[static_cast<size_t>(i)] = li->source;
    }
    reuse.imageFileSize[static_cast<size_t>(i)] = li->fileSize;
    const std::string ref = "image:" + std::to_string(i + 1);
    for (int k = 0; k < og::config::kNumUserWaves; ++k)
      if (std::string(reuse.patch.waves[static_cast<size_t>(k)].source.data()).rfind(ref, 0) == 0)
        reuse.waves[static_cast<size_t>(k)].reset();
    for (int k = 0; k < og::kNumTableSlots; ++k)
      if (ref == reuse.patch.tables[static_cast<size_t>(k)].source.data()) reuse.tables[static_cast<size_t>(k)].reset();
    for (int k = 0; k < og::kNumSampleSlots; ++k)
      if (std::string(reuse.patch.samples[static_cast<size_t>(k)].source.data()).rfind("imagesynth:", 0) == 0)
        reuse.samples[static_cast<size_t>(k)].reset();
  }
}

std::shared_ptr<og::ResourceReuse> Synth::reuseOfShown() const {
  if (!shown_) return nullptr;
  auto reuse = std::make_shared<og::ResourceReuse>(og::resourceReuseFrom(*shown_, e_.sampleRate()));
  applyLiveWavesToReuse(*reuse);
  applyLiveImagesToReuse(*reuse);
  return reuse;
}

std::string Synth::applyLoadedPatch(WorkerResult& res) {
  randomHistory_.clear();  // v0.99.29 (R2): undo does not reach behind another patch
  patch_ = res.patch;
  ampMemory_ = {};
  index_ = res.index;
  meta_ = res.meta;
  edited_ = editedSinceRandom_ = false;  // a patch just loaded
  name_ = res.name;
  const std::string warning = res.prepared->warnings.empty() ? std::string() : res.prepared->warnings.front();
  res.prepared->morphMs = res.morphMs;  // v0.97.1.4: a morph instead of the fade
  if (e_.setPrepared(res.prepared, &shown_)) handedOver();
  res.prepared = nullptr;
  voices_ = estimate();
  ++patchRev_;
  return warning;
}

void Synth::dropLoad() {
  patchLoadReqId_ = 0;
  patchLoadIndex_ = -1;
  editReqId_ = 0;
  cancelWorker();
}

bool Synth::selectPatch(int i, std::string* error, bool keepHistory) {
  if (refuseWhileSaving()) {
    if (error) *error = kSavingError;
    return false;
  }
  std::unique_ptr<WorkerRequest> req = readPatchRequest(i, error);
  if (!req) return false;
  abortAuditionNoRestore();
  dropLoad();
  // Prepared here, on the calling thread (tools, tests, start-up).
  const auto t0 = std::chrono::steady_clock::now();
  CachedLoader loader(req->dir, req->confined);
  auto* p = new og::PreparedPatch();
  og::preparePatch(req->patch, *p, &loader, e_.sampleRate(), nullptr);
  const double prepMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  countPrep(false, prepMs);  // v0.98.3.1
  WorkerResult res;
  res.index = req->index;
  res.patch = std::move(req->patch);
  res.meta = std::move(req->meta);
  res.name = std::move(req->name);
  res.prepared = p;
  std::vector<RandomSnapshot> history;
  if (keepHistory) history = std::move(randomHistory_);
  const std::string warning = applyLoadedPatch(res);
  randomHistory_ = std::move(history);
  if (error) *error = warning;
  return true;
}

bool Synth::requestPatch(int i, std::string* error, float morphMs) {
  if (error) error->clear();
  if (refuseWhileSaving()) {
    if (error) *error = kSavingError;
    return false;
  }
  std::unique_ptr<WorkerRequest> req = readPatchRequest(i, error);
  if (!req) return false;
  abortAuditionNoRestore();
  editReqId_ = 0;
  req->id = ++nextReqId_;
  req->morphMs = std::max(0.0f, morphMs);
  patchLoadReqId_ = req->id;
  patchLoadIndex_ = req->index;
  submitWorker(std::move(req), true);
  return true;
}

int Synth::pendingIndex() const {
  if (patchLoadReqId_ != 0 && patchLoadIndex_ >= 0) return patchLoadIndex_;
  return index_;
}

std::string Synth::waitLoad() {
  std::string w;
  while (patchLoadReqId_ != 0 || editReqId_ != 0 || auditionReqId_ != 0 || restoreReqId_ != 0 || workerActive()) {
    if (!pollLoad(&w)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return w;
}

void Synth::serviceLevels() {
  // v0.98.8.6 (SPEC 19 #132): sample levels a voice asked for (a zone played
  // higher than prepare foresaw) are made on a worker thread; until then the
  // voice reads the highest level made.
  if (levelJob_.valid()) {
    if (levelJob_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    levelJob_.get();
  }
  if (!shown_) return;
  std::vector<std::shared_ptr<const og::SampleData>> asked;
  for (const auto& s : shown_->ownedSamples)
    if (s && s->missingAsked()) asked.push_back(s);
  if (asked.empty()) return;
  levelJob_ = std::async(std::launch::async, [asked = std::move(asked)] {
    for (const auto& s : asked) s->buildAsked();
  });
}

bool Synth::pollLoad(std::string* warning) {
  // v0.99.0.2: retire old PreparedPatches on every UI frame regardless of
  // active tab (previously only PlayScreen::update() called collect()).
  e_.collectGarbage();
  serviceHandOver();
  serviceLevels();
  serviceSaves();
  serviceSave();

  std::unique_ptr<WorkerResult> res;
  {
    std::lock_guard<std::mutex> lk(workerMu_);
    // v0.99.29 (S1): a patch asked for before SAVE comes after it.
    if (readyRes_ && readyRes_->kind == WorkerKind::PatchLoad && saving()) return false;
    res = std::move(readyRes_);
  }
  if (!res) return false;

  if (res->cancelled) {
    delete res->prepared;
    res->prepared = nullptr;
    return false;
  }

  switch (res->kind) {
    case WorkerKind::PatchLoad: {
      if (res->id != patchLoadReqId_) {
        delete res->prepared;
        return false;
      }
      patchLoadReqId_ = 0;
      patchLoadIndex_ = -1;
      countPrep(false, res->prepMs);
      if (!res->ok || !res->prepared) {
        delete res->prepared;
        if (warning) *warning = res->error.empty() ? "cannot read the patch file" : res->error;
        return false;
      }
      const std::string w = applyLoadedPatch(*res);
      if (warning) *warning = w;
      return true;
    }

    case WorkerKind::Edit: {
      if (res->id != editReqId_) {
        delete res->prepared;
        return false;
      }
      editReqId_ = 0;
      countPrep(true, res->prepMs);
      if (!res->prepared) return false;
      if (res->editSerial != editSerial_) {
        // v0.98.8.5: keep the material just loaded for the next edit pass.
        auto reuse = std::make_shared<og::ResourceReuse>(og::resourceReuseFrom(*res->prepared, e_.sampleRate()));
        applyLiveWavesToReuse(*reuse);
        applyLiveImagesToReuse(*reuse);
        delete res->prepared;
        res->prepared = nullptr;
        startEditJob(std::move(reuse));
        return false;
      }
      if (e_.setPrepared(res->prepared, &shown_)) handedOver();
      res->prepared = nullptr;
      voices_ = estimate();
      return false;
    }

    case WorkerKind::AuditionPatch:
    case WorkerKind::AuditionWave: {
      if (res->id != auditionReqId_ || auditionState_ != AuditionState::Loading) {
        delete res->prepared;
        return false;
      }
      auditionReqId_ = 0;
      if (!res->ok || !res->prepared) {
        delete res->prepared;
        recordAuditionError(res->error);
        auditionState_ = AuditionState::Idle;
        auditionTarget_ = -1;
        if (auditionAudioSwapped_) {
          // Return to the main patch asynchronously since a previous audition
          // patch was still sitting on the engine.
          auto restore = std::make_unique<WorkerRequest>();
          restore->kind = WorkerKind::AuditionRestore;
          restore->id = ++nextReqId_;
          restore->patch = patch_;
          restore->dir = dir_.empty() ? std::string(".") : dir_;
          restore->confined = confined_;
          restoreReqId_ = restore->id;
          submitWorker(std::move(restore), false);
        }
        return false;
      }
      if (e_.setPrepared(res->prepared, &shown_)) handedOver();
      res->prepared = nullptr;
      auditionAudioSwapped_ = true;
      auditionState_ = AuditionState::Playing;
      noteOn(60, 0.8f);
      return false;
    }

    case WorkerKind::AuditionRestore: {
      if (res->id != restoreReqId_ || auditionState_ != AuditionState::Idle || !auditionAudioSwapped_) {
        delete res->prepared;
        return false;
      }
      restoreReqId_ = 0;
      if (res->prepared) {
        if (e_.setPrepared(res->prepared, &shown_)) handedOver();
        res->prepared = nullptr;
      }
      auditionAudioSwapped_ = false;
      return false;
    }
  }
  delete res->prepared;
  return false;
}

void Synth::noteOn(int note, float velocity, double keyMs, uint8_t source, int transpose) {
  og::Event ev = og::Event::noteOn(note, velocity);
  ev.data = source;
  ev.transpose = static_cast<int8_t>(std::clamp(transpose, -48, 48));
  if (keyMs >= 0.0) ev.keyTime = static_cast<uint32_t>(static_cast<uint64_t>(std::llround(keyMs)) % 0xFFFFFFFFull) + 1u;
  post(ev);
}

void Synth::setChordWindow(float ms) {
  perform_.chordWindowMs = std::isfinite(ms) ? std::clamp(ms, 0.0f, 150.0f) : 60.0f;
  e_.setPerformSettings(perform_);
  saveSettings();
}

void Synth::noteOff(int note) {
  og::Event ev;
  ev.type = og::EventType::NoteOff;
  ev.note = static_cast<uint8_t>(note & 127);
  post(ev);
}

void Synth::allSoundOff() {
  og::Event ev;
  ev.type = og::EventType::AllSoundOff;
  post(ev);
  hold_ = false;  // the engine clears the hold state with every voice
  tapeHeld_ = false;  // v0.98.5: and the Tape Stop goes back to the live output
}

void Synth::setSustain(bool down) {
  og::Event ev;
  ev.type = og::EventType::Sustain;
  ev.value = down ? 1.0f : 0.0f;
  post(ev);
}

void Synth::setHold(bool on) {
  hold_ = on;
  og::Event ev;
  ev.type = og::EventType::NoteHold;
  ev.value = on ? 1.0f : 0.0f;
  post(ev);
}

void Synth::setKeySettings(const og::KeySettings& k, bool edit) {
  og::KeySettings s = k;
  og::sanitize(s);
  const og::KeySettings old = patch_.key;
  if (s == old) return;
  patch_.key = s;
  if (edit) markEdited();  // a change of the patch (`*`), also from PLAY (fn+K / fn+L)
  // To the playing patch, field by field (the keys down keep what they play).
  auto send = [this](og::KeyField f, float v, int index = 0) {
    og::Event ev;
    ev.type = og::EventType::KeySet;
    ev.data = static_cast<uint8_t>(f);
    ev.note = static_cast<uint8_t>(index);
    ev.value = v;
    post(ev);
  };
  using F = og::KeyField;
  if (s.lock != old.lock) send(F::Lock, static_cast<float>(s.lock));
  if (s.rows != old.rows) send(F::Rows, static_cast<float>(s.rows));
  if (s.root != old.root) send(F::Root, static_cast<float>(s.root));
  if (s.scale != old.scale) send(F::Scale, static_cast<float>(s.scale));
  if (s.chord != old.chord) send(F::Chord, static_cast<float>(s.chord));
  if (s.notes != old.notes) send(F::Notes, static_cast<float>(s.notes));
  if (s.type != old.type) send(F::Type, static_cast<float>(s.type));
  if (s.voicing != old.voicing) send(F::Voicing, static_cast<float>(s.voicing));
  if (s.voiceLeading != old.voiceLeading) send(F::VoiceLeading, s.voiceLeading ? 1.0f : 0.0f);
  if (s.strumMs != old.strumMs) send(F::StrumMs, static_cast<float>(s.strumMs));
  if (s.strumDir != old.strumDir) send(F::StrumDir, static_cast<float>(s.strumDir));
  if (s.memoryCount != old.memoryCount || s.memory != old.memory) {
    for (int i = 0; i < s.memoryCount; ++i) send(F::Memory, static_cast<float>(s.memory[static_cast<size_t>(i)]), i);
    send(F::MemoryCount, static_cast<float>(s.memoryCount));
  }
}

void Synth::setKeyMidiIn(bool on) {
  perform_.keyMidiIn = on;
  e_.setPerformSettings(perform_);
  saveSettings();
}

void Synth::setLatch(bool on, bool persist) {
  arp_.latch = on;
  e_.setArpSettings(arp_);
  if (persist) saveSettings();
}

void Synth::setArp(bool on, bool persist) {
  arp_.on = on;
  e_.setArpSettings(arp_);
  if (persist) saveSettings();
  hold_ = false;  // switching the ARP clears the hold state (Engine::applyArpSettings)
}

void Synth::setGlitchHeld(bool on) {
  glitchHeld_ = on;
  og::Event ev;
  ev.type = og::EventType::GlitchHold;
  ev.value = on ? 1.0f : 0.0f;
  post(ev);
}

void Synth::setBend(float v) {
  og::Event ev;
  ev.type = og::EventType::PitchBend;
  ev.value = std::clamp(v, -1.0f, 1.0f);
  post(ev);
}

void Synth::setPortamento(bool on, bool persist) {
  perform_.portaMode = !on ? og::PortaMode::Off : device_.portaLegato ? og::PortaMode::LegatoOnly : og::PortaMode::Always;
  e_.setPerformSettings(perform_);
  if (persist) saveSettings();
}

void Synth::setMute(int channel, bool muted) {
  if (channel < 0 || channel >= 3) return;
  muted_[static_cast<size_t>(channel)] = muted;
  og::Event ev;
  ev.type = og::EventType::ChannelMute;
  ev.data = static_cast<uint8_t>(channel);
  ev.value = muted ? 1.0f : 0.0f;
  post(ev);
}

void Synth::setFxBypass(int fx, bool bypassed) {
  if (!og::isValidFxType(fx)) return;
  bypass_[static_cast<size_t>(fx)] = bypassed;
  og::Event ev;
  ev.type = og::EventType::FxBypass;
  ev.data = static_cast<uint8_t>(fx);
  ev.value = bypassed ? 1.0f : 0.0f;
  post(ev);
}

void Synth::setTempo(double bpm, bool persist) {
  tempo_ = std::clamp(bpm, 20.0, 400.0);
  post(og::Event::make(og::EventType::Tempo, static_cast<float>(tempo_)));
  if (persist) saveSettings();
}


// --- Editing (v0.89) ---------------------------------------------------------

float Synth::param(int channel, int index) const {
  if (channel < 0 || channel > 2 || index < 0 || index >= og::kMaxModeParams) return 0.0f;
  return patch_.channels[static_cast<size_t>(channel)].params[static_cast<size_t>(index)];
}

int Synth::estimate() {
  const og::VoiceEstimate e = og::estimateVoices(patch_, e_.sampleRate(), nullptr);
  fit_ = std::clamp(e.fit, 1, og::config::kMaxVoices);
  return e.voices;
}

void Synth::handOver() {
  markEdited();  // only edits hand the patch over (UI_SPEC 12.2: the * mark)
  if (backgroundEdits_) {
    // v0.98.3.1: prepared on the worker (as a develop change is); a job still
    // running starts again from the newest patch when it ends.
    startEditJob();
    voices_ = estimate();
    return;
  }
  CachedLoader loader(dir_.empty() ? std::string(".") : dir_, confined_);
  const std::shared_ptr<og::ResourceReuse> reuse = reuseOfShown();
  const auto t0 = std::chrono::steady_clock::now();
  auto* p = new og::PreparedPatch();
  og::preparePatch(patch_, *p, &loader, e_.sampleRate(), reuse.get());
  countPrep(true, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
  if (e_.setPrepared(p, &shown_)) handedOver();
  voices_ = estimate();
}

void Synth::updateVoiceLimit() {
  // Without the resources a Sampler / Tape counts as stereo: the estimate is
  // never lower than the engine's.
  const int v = estimate();
  if (v == voices_) return;
  if (v == 1 && voices_ > 1) {
    // v0.99.35: with one voice the engine follows the keys held (its mono stack), and the notes
    // started before would never hear their keys let go. They are let go here, HOLD stays on.
    post(og::Event::make(og::EventType::AllNotesOff, 0.0f));
    if (hold_) setHold(true);
  }
  voices_ = v;
  post(og::Event::make(og::EventType::VoiceLimit, static_cast<float>(v)));
}

og::ModDest Synth::modeParamDest(const og::Patch& p, int channel, int index) {
  if (channel < 0 || channel > 2) return og::ModDest::None;
  const og::ChannelPatch& cp = p.channels[static_cast<size_t>(channel)];
  const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
  for (int k = 0; k < og::kModeTargets; ++k)
    if (lay.target(k, cp.params.data()) == index)
      return og::modDestForModeTarget(channel, k);
  return og::ModDest::None;
}

og::ModDest Synth::slotParamDest(const og::Patch& p, int channel, int slot, int index) {
  if (channel < 0 || channel > 2 || slot < 0 || slot >= og::config::kNumProcSlots) return og::ModDest::None;
  const og::ParamLayout& lay = *og::procOps(p.channels[static_cast<size_t>(channel)].slots[static_cast<size_t>(slot)].type).layout;
  for (int k = 0; k < 4; ++k)
    if (lay.targets[static_cast<size_t>(k)] == index)
      return static_cast<og::ModDest>(static_cast<int>(og::ModDest::ASlot1P1) + channel * 16 + slot * 4 + k);
  return og::ModDest::None;
}

og::ModDest Synth::ampParamDest(int channel, int index) {
  if (channel < 0 || channel > 2 || index < 0 || index >= og::ampLayout().count) return og::ModDest::None;
  const std::string key = og::ampLayout().params[index].key;
  const int k = key == "level" ? 0 : key == "pan" ? 1 : key == "transpose" ? 2 : key == "fine" ? 3 : -1;
  return k < 0 ? og::ModDest::None : static_cast<og::ModDest>(static_cast<int>(og::ModDest::ChALevel) + channel * 4 + k);
}

void Synth::setParam(int channel, int index, float value) {
  if (channel < 0 || channel > 2) return;
  og::ChannelPatch& cp = patch_.channels[static_cast<size_t>(channel)];
  const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
  if (index < 0 || index >= lay.count) return;
  {  // v0.97.1: LEARN's first guess
    const og::ModDest d = modeParamDest(patch_, channel, index);
    if (d != og::ModDest::None) lastDest_ = d;
  }
  const og::ParamDesc& d = lay.params[index];
  const float v = lay.clampValue(index, value);
  if (cp.params[static_cast<size_t>(index)] == v) return;
  cp.params[static_cast<size_t>(index)] = v;
  if (d.kind == og::ParamKind::EnvRef || d.kind == og::ParamKind::WaveRef) {
    handOver();  // resources / envelopes in use change: prepared again
    return;
  }
  og::Event ev;
  markEdited();
  ev.type = og::EventType::ParamSet;
  ev.data = og::paramSetTarget(channel, -1);
  ev.note = static_cast<uint8_t>(index);
  ev.value = v;
  post(ev);
  updateVoiceLimit();
}

// GRAND chosen (`in`) or left. An amp made for another mode would cut the piano's tail when the
// key is let go (its release) and lower it while it is held (its decay), and the piano's own would
// let every other mode sound for 30 s. LEVEL, PAN, the slots and the routes stay as they are.
void Synth::swapPianoAmp(int channel, bool in) {
  og::AmpPatch& amp = patch_.channels[static_cast<size_t>(channel)].amp;
  AmpMemories& mem = ampMemory_[static_cast<size_t>(channel)];
  if (in) {
    mem.others.keep(amp);
    if (mem.piano.set) {
      mem.piano.give(amp);
    } else {
      amp.env = og::grand::pianoAmpEnv();
      amp.velSens = og::grand::kPianoAmpVelSens;
    }
    return;
  }
  mem.piano.keep(amp);
  if (mem.others.set) {
    mem.others.give(amp);
  } else if (og::grand::isPianoAmpEnv(amp.env)) {  // a patch loaded with GRAND: what a new channel has
    const og::AmpPatch fresh;
    amp.env = fresh.env;
    amp.velSens = fresh.velSens;
  }
}

void Synth::setChannelMode(int channel, bool enabled, og::SynthMode mode) {
  if (channel < 0 || channel > 2) return;
  og::ChannelPatch& cp = patch_.channels[static_cast<size_t>(channel)];
  if (cp.enabled == enabled && (!enabled || cp.mode == mode)) return;
  ModeMemory& old = modeMemory_[static_cast<size_t>(channel)][static_cast<size_t>(cp.mode)];
  old.set = true;
  old.params = cp.params;
  const og::SynthMode was = cp.mode;
  if (enabled && cp.mode != mode) {
    cp.setMode(mode);
    // v0.98.8.6.1 (SPEC 19 #133): a new Image Synth plays BY WIDTH (a crop
    // plays shorter); the parameter's default stays FIXED for older patches.
    if (mode == og::SynthMode::ImageSynth) cp.setParam("time_mode", 1.0f);
    const ModeMemory& m = modeMemory_[static_cast<size_t>(channel)][static_cast<size_t>(mode)];
    if (m.set) cp.params = m.params;
    if (was == og::SynthMode::Grand || mode == og::SynthMode::Grand) swapPianoAmp(channel, mode == og::SynthMode::Grand);
  }
  cp.enabled = enabled;
  handOver();
}


// --- Slots and AMP (v0.91, UI_SPEC 7.5 / 7.6) ---------------------------------

void Synth::setSlotType(int channel, int slot, og::ProcType type) {
  if (channel < 0 || channel > 2 || slot < 0 || slot >= og::config::kNumProcSlots) return;
  og::ProcSlotPatch& sp = patch_.channels[static_cast<size_t>(channel)].slots[static_cast<size_t>(slot)];
  if (sp.type == type) return;
  auto& mem = slotMemory_[static_cast<size_t>(channel)][static_cast<size_t>(slot)];
  mem[static_cast<size_t>(sp.type)] = {true, sp.params};
  sp.setType(type);
  if (mem[static_cast<size_t>(type)].set) sp.params = mem[static_cast<size_t>(type)].params;
  handOver();
}

void Synth::setSlotParam(int channel, int slot, int index, float value) {
  if (channel < 0 || channel > 2 || slot < 0 || slot >= og::config::kNumProcSlots) return;
  og::ProcSlotPatch& sp = patch_.channels[static_cast<size_t>(channel)].slots[static_cast<size_t>(slot)];
  const og::ParamLayout& lay = *og::procOps(sp.type).layout;
  if (index < 0 || index >= lay.count) return;
  {  // v0.97.1: LEARN's first guess
    const og::ModDest ld = slotParamDest(patch_, channel, slot, index);
    if (ld != og::ModDest::None) lastDest_ = ld;
  }
  const og::ParamDesc& d = lay.params[index];
  const float v = lay.clampValue(index, value);
  if (sp.params[static_cast<size_t>(index)] == v) return;
  sp.params[static_cast<size_t>(index)] = v;
  if (d.kind == og::ParamKind::EnvRef || d.kind == og::ParamKind::WaveRef) {
    handOver();  // a table or envelope in use changes: prepared again
    return;
  }
  og::Event ev;
  markEdited();
  ev.type = og::EventType::ParamSet;
  ev.data = og::paramSetTarget(channel, slot);
  ev.note = static_cast<uint8_t>(index);
  ev.value = v;
  post(ev);
  updateVoiceLimit();  // e.g. the Image Filter's bands
}

void Synth::setSlotCurve(int channel, int slot, const og::SlotCurve& curve) {
  if (channel < 0 || channel > 2 || slot < 0 || slot >= og::config::kNumProcSlots) return;
  og::SlotCurve c = curve;
  og::sanitizeCurve(c);
  og::SlotCurve& cur = patch_.channels[static_cast<size_t>(channel)].slots[static_cast<size_t>(slot)].curve;
  if (cur == c) return;
  markEdited();
  auto send = [&](int point, og::CurveField f, float v) {
    og::Event ev;
    ev.type = og::EventType::CurveSet;
    ev.data = og::paramSetTarget(channel, slot);
    ev.note = og::curveSetNote(point, f);
    ev.value = v;
    post(ev);
  };
  // The points first, then the count: the engine never reads a point it has not got.
  for (int i = 0; i < c.numPoints; ++i) {
    const og::EqPoint& p = c.points[static_cast<size_t>(i)];
    const og::EqPoint& q = cur.points[static_cast<size_t>(i)];
    if (i >= cur.numPoints || p.x != q.x) send(i, og::CurveField::X, p.x);
    if (i >= cur.numPoints || p.db != q.db) send(i, og::CurveField::Db, p.db);
  }
  if (c.numPoints != cur.numPoints) send(0, og::CurveField::Count, static_cast<float>(c.numPoints));
  cur = c;
}

void Synth::swapSlots(int channel) {
  if (channel < 0 || channel > 2) return;
  og::ChannelPatch& cp = patch_.channels[static_cast<size_t>(channel)];
  std::swap(cp.slots[0], cp.slots[1]);
  std::swap(slotMemory_[static_cast<size_t>(channel)][0], slotMemory_[static_cast<size_t>(channel)][1]);
  handOver();
}

og::ChannelCopyResult Synth::copyChannel(int srcChannel, int dstChannel) {
  const og::ChannelCopyResult res = og::copyChannel(patch_, srcChannel, dstChannel);
  if (!res.copied) return res;
  modeMemory_[static_cast<size_t>(dstChannel)] = modeMemory_[static_cast<size_t>(srcChannel)];
  slotMemory_[static_cast<size_t>(dstChannel)] = slotMemory_[static_cast<size_t>(srcChannel)];
  ampMemory_[static_cast<size_t>(dstChannel)] = ampMemory_[static_cast<size_t>(srcChannel)];
  handOver();
  return res;
}

// --- MOD (v0.92, UI_SPEC 8) ------------------------------------------------------

void Synth::setEnvField(int envId, int point, og::EnvField field, float value) {
  og::EnvelopeDef* env = og::envelopeById(patch_, envId);
  if (!env || !og::setEnvField(*env, point, field, value)) return;
  og::Event ev;
  markEdited();
  ev.type = og::EventType::EnvSet;
  ev.data = og::envSetData(envId, field);
  ev.note = static_cast<uint8_t>(point);
  ev.value = og::envField(*env, point, field);
  post(ev);
}

void Synth::setEnvelope(int envId, const og::EnvelopeDef& env) {
  og::EnvelopeDef* e = og::envelopeById(patch_, envId);
  if (!e) return;
  *e = env;
  if (envId >= og::kAmpEnvId) e->bipolar = false;  // amplitude is unipolar
  og::sanitize(*e);
  handOver();
}

void Synth::setLfoField(int lfo, og::LfoField field, float value) {
  if (lfo < 0 || lfo >= og::config::kNumLfos) return;
  if (field == og::LfoField::Rate) lastDest_ = static_cast<og::ModDest>(static_cast<int>(og::ModDest::Lfo1Rate) + lfo);
  og::LfoPatch& l = patch_.lfos[static_cast<size_t>(lfo)];
  og::setLfoField(l, field, value);
  og::Event ev;
  markEdited();
  ev.type = og::EventType::LfoSet;
  ev.data = static_cast<uint8_t>(lfo);
  ev.note = static_cast<uint8_t>(field);
  ev.value = og::lfoField(l, field);
  post(ev);
}

void Synth::setMatrixSlot(int slot, const og::ModSlot& m) {
  if (slot < 0 || slot >= og::config::kNumModSlots) return;
  og::ModSlot& cur = patch_.matrix[static_cast<size_t>(slot)];
  auto active = [](const og::ModSlot& s) {
    return s.source != og::ModSource::None && s.dest != og::ModDest::None && s.amount != 0.0f;
  };
  const bool onlyAmount = cur.source == m.source && cur.dest == m.dest && cur.via == m.via &&
                          cur.sourceCc == m.sourceCc && cur.viaCc == m.viaCc;
  const bool live = onlyAmount && active(cur) && active(m);  // the matrix plan stays the same
  cur = m;
  cur.amount = std::clamp(cur.amount, -1.0f, 1.0f);
  if (!live) {
    handOver();
    return;
  }
  og::Event ev;
  markEdited();
  ev.type = og::EventType::MatrixSet;
  ev.data = static_cast<uint8_t>(slot);
  ev.value = cur.amount;
  post(ev);
}

void Synth::setSampleSlot(int i, const og::SampleSlot& s) {
  if (i < 0 || i >= og::kNumSampleSlots) return;
  patch_.samples[static_cast<size_t>(i)] = s;
  handOver();
}

void Synth::setSampleSlots(const std::vector<std::pair<int, og::SampleSlot>>& slots,
                           const std::vector<std::pair<int, std::pair<int, float>>>& params) {
  for (const auto& s : slots)
    if (s.first >= 0 && s.first < og::kNumSampleSlots) patch_.samples[static_cast<size_t>(s.first)] = s.second;
  for (const auto& p : params) {  // channel, (parameter, value)
    if (p.first < 0 || p.first >= og::config::kNumChannels) continue;
    og::ChannelPatch& cp = patch_.channels[static_cast<size_t>(p.first)];
    const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
    if (p.second.first >= 0 && p.second.first < lay.count)
      cp.params[static_cast<size_t>(p.second.first)] = lay.clampValue(p.second.first, p.second.second);
  }
  handOver();
}

void Synth::setTableSlot(int i, const og::TableSlot& t, int channel, int tableParam, float value) {
  if (i < 0 || i >= og::kNumTableSlots) return;
  patch_.tables[static_cast<size_t>(i)] = t;
  if (channel >= 0 && channel < og::config::kNumChannels && tableParam >= 0) {
    og::ChannelPatch& cp = patch_.channels[static_cast<size_t>(channel)];
    const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
    if (tableParam < lay.count) cp.params[static_cast<size_t>(tableParam)] = lay.clampValue(tableParam, value);
  }
  handOver();
}

void Synth::setGroupName(int group, const std::string& name) {
  if (patch_.groupName(group) == name) return;
  patch_.setGroupName(group, name.c_str());
  markEdited();
}

void Synth::renameSource(const std::string& from, const std::string& to) {
  bool changed = false;
  auto fix = [&](std::array<char, og::kWaveSourceMax>& src) {
    std::string s = src.data();
    if (!og::renameSource(s, from, to) || s.size() >= src.size()) return;
    std::fill(src.begin(), src.end(), '\0');
    std::copy(s.begin(), s.end(), src.begin());
    changed = true;
  };
  for (og::SampleSlot& z : patch_.samples) fix(z.source);
  for (og::TableSlot& t : patch_.tables) fix(t.source);
  for (og::WaveSlot& w : patch_.waves) fix(w.source);
  for (og::ImageSlot& im : patch_.images) fix(im.source);
  if (!changed) return;
  const bool was = edited_;
  handOver();
  edited_ = was;
}

bool Synth::materialExists(const std::string& rel) const {
  const std::string base = dir_.empty() ? std::string(".") : dir_;
  const std::string path = confined_ ? og::confinedMaterialPath(base, rel) : og::joinPath(base, rel);
  std::error_code ec;
  return !path.empty() && std::filesystem::is_regular_file(path, ec);
}

bool Synth::applyFileLoop(int channel, const std::string& rel) {
  if (channel < 0 || channel >= og::config::kNumChannels) return false;
  const og::ChannelPatch& cp = patch_.channels[static_cast<size_t>(channel)];
  if (!cp.enabled || cp.mode != og::SynthMode::Sampler) return false;
  const int group = std::clamp(static_cast<int>(std::lround(cp.param("group"))), 0, og::kNumSampleGroups - 1);
  int zones = 0;
  for (const og::SampleSlot& s : patch_.samples)
    if (!s.empty() && s.group == group) ++zones;
  if (zones != 1) return false;
  const std::string base = dir_.empty() ? std::string(".") : dir_;
  const std::string path = confined_ ? og::confinedMaterialPath(base, rel) : og::joinPath(base, rel);
  og::WavInfo info;
  if (path.empty() || !og::readWavInfo(path, info) || info.loop.mode == 0 || info.frames <= 0) return false;
  const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
  const int mode = lay.find("play_mode"), ls = lay.find("loop_start"), le = lay.find("loop_end");
  if (mode < 0 || ls < 0 || le < 0) return false;
  const double n = static_cast<double>(info.frames);
  setParam(channel, mode, info.loop.mode == 2 ? 2.0f : 1.0f);  // loop / pingpong
  setParam(channel, ls, static_cast<float>(static_cast<double>(info.loop.start) / n));
  setParam(channel, le, static_cast<float>(static_cast<double>(info.loop.end) / n));
  return true;
}

std::vector<std::string> Synth::missingFiles() const {
  std::vector<std::string> out;
  for (const std::string& r : og::patchResources(patch_)) {
    const std::string f = r.rfind("file:", 0) == 0 ? r.substr(5) : r;
    if (!f.empty() && !materialExists(f)) out.push_back(r);
  }
  return out;
}

int Synth::relinkSources(const std::vector<std::pair<std::string, std::string>>& pairs) {
  int n = 0;
  for (const auto& pr : pairs) {
    bool changed = false;
    auto fix = [&](std::array<char, og::kWaveSourceMax>& src) {
      std::string s = src.data();
      if (!og::renameSource(s, pr.first, pr.second) || s.size() >= src.size()) return;
      std::fill(src.begin(), src.end(), '\0');
      std::copy(s.begin(), s.end(), src.begin());
      changed = true;
    };
    for (og::SampleSlot& z : patch_.samples) fix(z.source);
    for (og::TableSlot& t : patch_.tables) fix(t.source);
    for (og::WaveSlot& w : patch_.waves) fix(w.source);
    for (og::ImageSlot& im : patch_.images) fix(im.source);
    if (changed) ++n;
  }
  if (n > 0) handOver();  // edited (*): SAVE keeps the new places
  return n;
}

std::vector<std::pair<std::string, std::string>> Synth::sameFolderMoves(const std::string& from, const std::string& to) const {
  auto parent = [](const std::string& r) {
    const size_t s = r.rfind('/');
    return s == std::string::npos ? std::string() : r.substr(0, s);
  };
  std::vector<std::pair<std::string, std::string>> out;
  const std::string oldDir = parent(from), newDir = parent(to);
  for (const std::string& m : missingFiles()) {
    if (m == from || parent(m) != oldDir) continue;
    const std::string cand = (newDir.empty() ? std::string() : newDir + "/") + m.substr(m.rfind('/') + 1);
    if (cand.size() < static_cast<size_t>(og::kWaveSourceMax) && materialExists(cand)) out.emplace_back(m, cand);
  }
  return out;
}

void Synth::setAmpParam(int channel, int index, float value) {
  if (!og::setAmpParam(patch_, channel, index, value)) return;
  {  // v0.97.1: LEARN's first guess
    const og::ModDest ld = ampParamDest(channel, index);
    if (ld != og::ModDest::None) lastDest_ = ld;
  }
  og::Event ev;
  markEdited();
  ev.type = og::EventType::AmpSet;
  ev.data = static_cast<uint8_t>(channel);
  ev.note = static_cast<uint8_t>(index);
  ev.value = og::ampParam(patch_, channel, index);
  post(ev);
}

void Synth::setSplitParam(int channel, int index, float value) {
  if (!og::setSplitParam(patch_, channel, index, value)) return;
  markEdited();
  og::Event ev;
  ev.type = og::EventType::ChanSplitSet;
  ev.data = static_cast<uint8_t>(channel);
  ev.note = static_cast<uint8_t>(index);
  ev.value = og::splitParam(patch_, channel, index);
  post(ev);
}

void Synth::setPatchVoices(int voices) {
  const int v = std::clamp(voices, 1, og::config::kMaxVoices);
  if (patch_.voice.voices == v) return;
  patch_.voice.voices = v;
  markEdited();
  updateVoiceLimit();
}

void Synth::setPatchMonoMode(og::MonoMode mode) {
  if (patch_.voice.monoMode == mode) return;
  patch_.voice.monoMode = mode;
  markEdited();
  post(og::Event::make(og::EventType::MonoModeSet, static_cast<float>(mode)));
}

void Synth::setPatchGainDb(float db) {
  const float g = std::clamp(std::isfinite(db) ? db : 0.0f, -60.0f, 12.0f);
  if (std::fabs(patch_.gainDb - g) < 1e-4f) return;
  patch_.gainDb = g;
  markEdited();
  post(og::Event::make(og::EventType::PatchGain, g));
}


// --- Lyrics (v0.90, UI_SPEC 7.3) ------------------------------------------------

void Synth::sendLyrics() {
  markEdited();
  e_.setLyrics(patch_.lyrics);
}

void Synth::setLyricsText(const std::string& text, std::vector<std::string>* errors) {
  std::array<og::Syllable, og::kMaxSyllables> tmp{};
  std::vector<std::string> errs;
  og::parseLyrics(text.c_str(), tmp, &errs);
  if (errors) *errors = errs;
  patch_.lyrics.setText(text.c_str());
  og::updateLyrics(patch_.lyrics);
  sendLyrics();
}

void Synth::setLyricsLoop(bool loop) {
  patch_.lyrics.end = loop ? og::LyricsEnd::Loop : og::LyricsEnd::Stop;
  sendLyrics();
}

void Synth::lyricsReset() {
  og::Event ev;
  ev.type = og::EventType::LyricsReset;
  post(ev);
}


// --- PERF and FX (v0.94, UI_SPEC 9, 10) ------------------------------------------------

void Synth::setSettingsDir(const std::string& dir) {
  if (settingsDirty_ || patternDirty_) flushSaves();  // into the folder they belong to
  settingsDir_ = dir;
  corruptSettingsBackup_.clear();
  settingsProtected_.clear();
  og::Settings s;
  s.arp = arp_;
  s.tapeStop = tapeStop_;
  s.looper = looper_;
  s.glitch = glitch_;
  std::error_code ec;
  if (!dir.empty() && (std::filesystem::exists(dir + "/settings.json", ec) || ec)) {
    og::Settings loaded;
    const og::SettingsIoResult io = og::loadSettingsFile(dir + "/settings.json", loaded);
    if (io.ok) {
      s = loaded;
      // v0.94.2: the slot files were 0..7; renamed once to 1..8 (the settings
      // are written again below with the new format, SPEC 19 #80).
      if (loaded.format < 3) og::migratePatternSlotFiles(dir);
    } else if (io.unreadable) {
      // v0.99.29 (S3): a disk or permission error says nothing about what is
      // in the file: it stays, and this run has the defaults.
      s = og::makeFreshSettings(defaultBuffer_, defaultPeriods_);
      settingsProtected_ = io.error.empty() ? "cannot read settings.json" : io.error;
      std::fprintf(stderr, "settings: %s: the defaults for now, nothing is saved\n", settingsProtected_.c_str());
    } else {
      // v0.98.13 (SPEC 16): back up the unreadable settings.json and start with
      // clean platform defaults instead of silently ignoring or overwriting it.
      const og::CorruptSettingsRecovery rec = og::recoverCorruptSettings(dir, defaultBuffer_, defaultPeriods_);
      s = rec.fresh;
      corruptSettingsBackup_ = rec.backupRel;
      if (!rec.backedUp) {  // v0.99.29 (S3)
        settingsProtected_ = "cannot back up settings.json: " + rec.error;
        std::fprintf(stderr, "settings: %s: the defaults for now, nothing is saved\n", settingsProtected_.c_str());
      }
    }
  }
  applySettingsSnapshot(s, true);
}

void Synth::applySettingsSnapshot(const og::Settings& s, bool loadPattern) {
  arp_ = s.arp;
  glitch_ = s.glitch;
  tempo_ = s.tempo;
  tapeStop_ = s.tapeStop;  // v0.98.5
  looper_ = s.looper;      // v0.98.9
  looper_.mute = false;
  favorites_ = s.favorites;
  language_ = s.language;
  author_ = s.author;
  device_ = s.device;  // v0.97.1
  og::sanitize(device_);
  e_.setSpeakerEq(device_.speakerEq);  // v0.98.3.1 (only the device's speaker path uses it)
  midiOutBits_ = -1;
  postMidiOut();  // v0.98.6.1
  perform_ = s.perform;  // v0.97.1.1: bend range, portamento, chord window
  e_.setPerformSettings(perform_);
  e_.setArpSettings(arp_);
  e_.setTapeStopSettings(tapeStop_);
  e_.setLooperSettings(looper_);
  e_.setGlitchSettings(glitch_);
  post(og::Event::make(og::EventType::Tempo, static_cast<float>(tempo_)));
  if (loadPattern) {
    loadPatternSlot(s.patternSlot);
  } else {
    patternSlot_ = std::clamp(s.patternSlot, 0, og::kPatternSlots - 1);
    step_ = s.pattern;
    e_.setStepPattern(step_);
  }
  ++settingsRev_;
}

void Synth::stopForFactoryReset() {
  abortAuditionNoRestore();
  dropLoad();
  allSoundOff();
  setArp(false);
  setHold(false);
  setLatch(false);
  setPortamento(false, false);
  setGlitchHeld(false);
  setTapeHeld(false);
  if (e_.looperAllocated()) looperCommand(og::LooperCommand::Clear);
  // v0.99.29 (S1): what waits goes into the backup (the reset's own thread
  // waits for the disk thread first); nothing is written while the files are
  // replaced (until settingsReplaced() / resumeSaves()).
  holdSaves();
}

void Synth::reloadAfterFactoryReset(const og::Settings& s) {
  abortAuditionNoRestore();
  dropLoad();
  settingsReplaced();
  CachedLoader::clearCache();
  applySettingsSnapshot(s, false);
  edited_ = editedSinceRandom_ = false;
  index_ = -1;
  savedLoopSerial_ = e_.looperView().serial;
  const std::string root = !dir_.empty() ? dir_ : settingsDir_;
  const int found = !root.empty() ? scanData(root) : 0;
  if (found > 0) {
    selectPatch(0);
  } else {
    useInitPatch();
  }
}

// --- Saving the settings (v0.99.29, S1) ----------------------------------------

namespace {
constexpr auto kSaveQuiet = std::chrono::milliseconds(1000);   // after the last change
constexpr auto kSaveLatest = std::chrono::milliseconds(3000);  // after the first one
}  // namespace

bool Synth::deferSave(bool& dirty) {
  if (!backgroundEdits_ && !savesHeld_) return false;
  dirtyLast_ = SaveClock::now();
  if (!settingsDirty_ && !patternDirty_) dirtyFirst_ = dirtyLast_;
  dirty = true;
  return true;
}

void Synth::serviceSaves() {
  if (savesHeld_ || (!settingsDirty_ && !patternDirty_)) return;
  const auto now = SaveClock::now();
  if (now - dirtyLast_ < kSaveQuiet && now - dirtyFirst_ < kSaveLatest) return;
  if (settingsDirty_) writeSettings();
  if (patternDirty_) writePattern();
}

void Synth::queueSaves() {
  if (savesHeld_) return;
  if (settingsDirty_) writeSettings();
  if (patternDirty_) writePattern();
}

void Synth::flushSaves() {
  queueSaves();
  og::waitForDiskWrites();
}

void Synth::holdSaves() {
  queueSaves();
  savesHeld_ = true;
}

// --- Saving a file (v0.99.29, S1) ----------------------------------------------

bool Synth::saving() const { return og::saveRunning(); }
double Synth::savingMs() const { return og::saveRunningMs(); }

bool Synth::refuseWhileSaving() {
  if (!og::saveRunning()) return false;
  ++savesRefused_;
  return true;
}

bool Synth::startSave(SaveWork work, SaveDone done, const SaveOwner* owner) {
  if (!og::beginSave()) {
    ++savesRefused_;
    return false;
  }
  if (!backgroundEdits_) {
    std::string err;
    const bool ok = work(err);
    og::endSave();
    if (!ok) std::fprintf(stderr, "save: %s\n", err.c_str());
    if (done) done(ok, err);
    return true;
  }
  auto job = std::make_shared<SaveJob>();
  job->done = std::move(done);
  if (owner) {
    job->owned = true;
    job->owner = owner->token();
  }
  save_ = job;
  og::runOnDiskThread([job, work = std::move(work)] {
    std::string err;
    bool ok = false;
    try {
      ok = work(err);
    } catch (const std::exception& e) {
      err = e.what();
    } catch (...) {
      err = "cannot save";
    }
    if (!ok && err.empty()) err = "cannot save";
    std::lock_guard<std::mutex> lk(job->mu);
    job->ok = ok;
    job->fault = og::writeFault();
    job->error = std::move(err);
    job->over = true;
    job->cv.notify_all();
  });
  return true;
}

void Synth::serviceSave() {
  if (!save_) return;
  {
    std::lock_guard<std::mutex> lk(save_->mu);
    if (!save_->over) return;
  }
  const std::shared_ptr<SaveJob> job = std::move(save_);
  save_.reset();
  og::endSave();
  if (!job->ok) std::fprintf(stderr, "save: %s\n", job->error.c_str());
  og::setWriteFault(job->ok ? og::WriteFault::None : job->fault);
  if (job->done && (!job->owned || !job->owner.expired())) job->done(job->ok, job->error);
}

std::string failedText(const char* id) {
  const char* why = "";
  switch (og::writeFault()) {
    case og::WriteFault::Full: why = "save.why_full"; break;
    case og::WriteFault::Denied: why = "save.why_denied"; break;
    case og::WriteFault::Storage: why = "save.why_storage"; break;
    case og::WriteFault::None:
    case og::WriteFault::Other: break;
  }
  return trf(id, {*why ? tr(why) : std::string()});
}

void Synth::finishSave() {
  while (save_) {
    {
      std::unique_lock<std::mutex> lk(save_->mu);
      save_->cv.wait(lk, [this] { return save_->over; });
    }
    serviceSave();
  }
}

void Synth::resumeSaves() { savesHeld_ = false; }

void Synth::settingsReplaced() {
  settingsDirty_ = patternDirty_ = false;
  savesHeld_ = false;
  settingsProtected_.clear();
}

void Synth::saveSettings() {
  if (settingsDir_.empty() || !settingsProtected_.empty()) return;
  if (!deferSave(settingsDirty_)) writeSettings();
}

void Synth::savePattern() {
  if (settingsDir_.empty()) return;
  if (!deferSave(patternDirty_)) writePattern();
}

void Synth::writeSettings() {
  settingsDirty_ = false;
  og::Settings s;
  s.perform = perform_;
  s.tempo = tempo_;
  s.arp = arp_;
  s.pattern = step_;
  s.patternSlot = patternSlot_;
  s.glitch = glitch_;
  s.favorites = favorites_;
  s.tapeStop = tapeStop_;
  s.looper = looper_;
  s.language = language_;
  s.author = author_;
  s.device = device_;
  const std::string path = settingsDir_ + "/settings.json";
  std::string err;
  if (backgroundEdits_)
    og::writeFileInBackground(path, og::settingsToJson(s));
  else if (!og::saveSettingsFile(path, s, &err))
    std::fprintf(stderr, "settings: %s\n", err.c_str());
}

void Synth::writePattern() {
  patternDirty_ = false;
  const std::string path = settingsDir_ + "/" + og::patternSlotPath(patternSlot_);
  std::error_code ec;
  std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
  std::string err;
  if (backgroundEdits_)
    og::writeFileInBackground(path, og::patternToJson(step_));
  else if (!og::savePatternFile(path, step_, &err))
    std::fprintf(stderr, "settings: %s\n", err.c_str());
}

void Synth::setArpField(og::ArpParamId id, float value, bool persist) {
  og::applyArpParam(arp_, step_, id, value);
  e_.setArpSettings(arp_);
  if (id == og::ArpParamId::StepLength || id == og::ArpParamId::StepWrap) {
    e_.setStepPattern(step_);
    if (persist) savePattern();
  }
  if (persist) saveSettings();
}

void Synth::setGlitchField(og::GlitchParamId id, float value, bool persist) {
  if (id == og::GlitchParamId::Prob) lastDest_ = og::ModDest::GlitchProb;
  og::applyGlitchParam(glitch_, id, value);
  e_.setGlitchSettings(glitch_);
  if (persist) saveSettings();
}

void Synth::setTapeStopSettings(const og::TapeStopSettings& s, bool persist) {
  tapeStop_ = s;
  e_.setTapeStopSettings(tapeStop_);
  if (persist) saveSettings();
}

void Synth::setLooperSettings(const og::LooperSettings& s, bool persist) {
  const bool changed = s.source != looper_.source || s.length != looper_.length ||
                       s.quantize != looper_.quantize || s.feedback != looper_.feedback ||
                       s.level != looper_.level || s.click != looper_.click ||
                       s.clickLevel != looper_.clickLevel || s.countIn != looper_.countIn;
  looper_ = s;
  e_.setLooperSettings(looper_);
  if (persist && changed) saveSettings();
}

void Synth::looperCommand(og::LooperCommand cmd, std::string* reducedNotice) {
  if (cmd == og::LooperCommand::Trigger && e_.looperView().state == og::LooperState::Empty &&
      looper_.length != og::LooperLength::Free) {
    const double ext = e_.display().clockTempo();
    const double bpm = ext > 0.0 ? ext : tempo_;
    const int wanted = og::looperBarsOf(looper_.length);
    const int fit = og::fitLooperBars(wanted, bpm, og::kLooperMaxSeconds);
    if (fit < wanted) {
      const std::string from = og::looperLengthName(looper_.length);
      looper_.length = og::looperLengthForBars(fit);
      setLooperSettings(looper_);
      if (reducedNotice) *reducedNotice = trf("loop.bars_reduced", {from, og::looperLengthName(looper_.length)});
    }
  }
  e_.looperCommand(cmd);
}

bool Synth::takeLooperReduced(std::string& notice) {
  const og::LooperView v = e_.looperView();
  const bool rec = v.state == og::LooperState::Rec;
  bool fired = false;
  if (rec && !loopRecSeen_ && looper_.length != og::LooperLength::Free) {
    const int wanted = og::looperBarsOf(looper_.length);
    if (v.bars > 0 && v.bars < wanted) {
      const std::string from = og::looperLengthName(looper_.length);
      looper_.length = og::looperLengthForBars(v.bars);
      setLooperSettings(looper_);
      notice = trf("loop.bars_reduced", {from, og::looperLengthName(looper_.length)});
      fired = true;
    }
  }
  loopRecSeen_ = rec;
  return fired;
}

bool Synth::loopUnsaved() const {
  const og::LooperView v = e_.looperView();
  return v.state != og::LooperState::Empty && v.serial != 0 && v.serial != savedLoopSerial_;
}

void Synth::setTapeHeld(bool on) {
  tapeHeld_ = on;
  post(og::Event::make(og::EventType::TapeStop, on ? 1.0f : 0.0f));
}

void Synth::setTapeTilt(float amount) {
  amount = std::round(std::clamp(amount, 0.0f, 1.0f) * 500.0f) / 500.0f;
  if (amount == tapeTilt_) return;
  tapeTilt_ = amount;
  post(og::Event::make(og::EventType::TapeTilt, amount));
}

Synth::TapeView Synth::tapeView() const {
  if (tapeShot_) return tapeShotView_;
  TapeView v;
  switch (e_.tapePhase()) {
    case og::TapeStop::Phase::Stopping: v.phase = TapeView::Stopping; break;
    case og::TapeStop::Phase::Stopped: v.phase = TapeView::Stopped; break;
    case og::TapeStop::Phase::Starting:
    case og::TapeStop::Phase::Return: v.phase = TapeView::Starting; break;
    case og::TapeStop::Phase::Tilt: v.phase = TapeView::Tilt; break;  // v0.98.7
    default: v.phase = TapeView::Idle; break;
  }
  v.speed = e_.tapeSpeed();
  v.progress = e_.tapeProgress();
  return v;
}

void Synth::setStepField(int step, og::ArpStepField field, float value, bool persist, bool send) {
  if (step < 0 || step >= og::kStepCount) return;
  og::applyArpStep(step_, step, field, value);
  if (send) sendStepPattern();
  if (persist) savePattern();
}

void Synth::flushPerfSettings(bool includePattern) {
  saveSettings();
  if (includePattern) savePattern();
}

void Synth::setStepPattern(const og::StepPattern& p) {
  step_ = p;
  og::sanitize(step_);
  e_.setStepPattern(step_);
  savePattern();
}

void Synth::loadPatternSlot(int slot) {
  if (patternDirty_ && !savesHeld_) writePattern();  // v0.99.29 (S1): the edit belongs to the slot left
  patternSlot_ = std::clamp(slot, 0, og::kPatternSlots - 1);
  og::StepPattern p;  // a slot without a file: the default pattern
  if (!settingsDir_.empty()) {
    const std::string path = settingsDir_ + "/" + og::patternSlotPath(patternSlot_);
    std::string text;
    if (og::pendingWrite(path, text))  // on its way to the disk
      og::patternFromJson(text, p);
    else
      og::loadPatternFile(path, p);
  }
  step_ = p;
  og::sanitize(step_);
  e_.setStepPattern(step_);
  saveSettings();
}

void Synth::setFxParam(int unit, int index, float value) {
  if (!og::isValidFxType(unit)) return;
  const og::ParamLayout& lay = og::fxLayout(static_cast<og::FxType>(unit));
  if (index < 0 || index >= lay.count) return;
  for (int k = 0; k < 4; ++k)  // v0.97.1: LEARN's first guess
    if (lay.targets[static_cast<size_t>(k)] == index && unit < 7)
      lastDest_ = static_cast<og::ModDest>(static_cast<int>(og::ModDest::FxDriveP1) + unit * 4 + k);
  float& slot = patch_.fx.units[static_cast<size_t>(unit)].params[static_cast<size_t>(index)];
  const float v = lay.clampValue(index, value);
  if (slot == v) return;
  slot = v;
  og::Event ev;
  markEdited();
  ev.type = og::EventType::FxSet;
  ev.data = static_cast<uint8_t>(unit);
  ev.note = static_cast<uint8_t>(index);
  ev.value = v;
  post(ev);
}

void Synth::setDry(bool on) {
  // DRY (v0.94): while held every FX but the limiter is bypassed; on release
  // each comes back as it was.
  if (on == dry_) return;
  dry_ = on;
  for (int fx = 0; fx < og::kFxCount; ++fx) {
    if (on) dryKept_[static_cast<size_t>(fx)] = bypass_[static_cast<size_t>(fx)];
    const bool b = on ? true : dryKept_[static_cast<size_t>(fx)];
    og::Event ev;
    ev.type = og::EventType::FxBypass;
    ev.data = static_cast<uint8_t>(fx);
    ev.value = b ? 1.0f : 0.0f;
    post(ev);
    bypass_[static_cast<size_t>(fx)] = b;
  }
}

}  // namespace og::ui

namespace og::ui {

// --- PATCH (v0.95, UI_SPEC 12) ---------------------------------------------------

std::string Synth::patchFile() const {
  return index_ >= 0 && index_ < patchCount() ? files_[static_cast<size_t>(index_)] : std::string();
}

std::string Synth::favoriteKey(int i) const {
  if (i < 0 || i >= static_cast<int>(library_.size())) return "";
  const PatchEntry& e = library_[static_cast<size_t>(i)];
  return e.meta.id.empty() ? "file:" + std::filesystem::path(e.file).filename().string() : e.meta.id;
}

int Synth::findPatch(const std::string& key) const {
  if (key.empty()) return -1;
  for (int i = 0; i < static_cast<int>(library_.size()); ++i)
    if (favoriteKey(i) == key) return i;
  return -1;
}

bool Synth::favorite(int i) const {
  const std::string k = favoriteKey(i);
  return !k.empty() && std::find(favorites_.begin(), favorites_.end(), k) != favorites_.end();
}

void Synth::setFavorite(int i, bool on) {
  const std::string k = favoriteKey(i);
  if (k.empty() || favorite(i) == on) return;
  if (on) favorites_.push_back(k);
  else favorites_.erase(std::remove(favorites_.begin(), favorites_.end(), k), favorites_.end());
  saveSettings();
}

void Synth::setAuthor(const std::string& a) {
  if (a == author_) return;
  author_ = a;
  saveSettings();
}

std::string Synth::saveTarget(const SaveRequest& r) const {
  if (r.overwrite && index_ >= 0 && !meta_.factory) return patchFile();
  const std::string folder = patchFolder_.empty() ? std::string(".") : patchFolder_;
  return folder + "/" + og::patchFileStem(r.name) + ".json";
}

// What a save writes and where, from the patch as it is now.
bool Synth::savePlan(const SaveRequest& r, bool replace, bool unique, std::string& path, og::PatchMeta& m,
                     std::shared_ptr<og::Patch>& p, bool* exists) const {
  namespace fs = std::filesystem;
  if (exists) *exists = false;
  const bool over = r.overwrite && index_ >= 0 && !meta_.factory;
  path = saveTarget(r);
  std::error_code ec;
  if (!over && !replace && fs::exists(path, ec)) {
    if (!unique) {
      if (exists) *exists = true;
      return false;
    }
    path = og::nextUniquePatchPath(patchFolder_.empty() ? std::string(".") : patchFolder_, r.name);
  }
  m = og::PatchMeta{};
  m.id = over && !meta_.id.empty() ? meta_.id : og::newPatchId();
  m.category = r.category;
  m.tags = r.tags;
  m.author = r.author;
  m.appVersion = og::config::kVersion;
  p = std::make_shared<og::Patch>(patch_);
  p->setName(r.name.c_str());
  return true;
}

// The file is there: the folder again (a new file is sorted in), the saved
// patch is the one loaded; edits made since `serial` are not in it.
bool Synth::patchSaved(const std::string& path, const SaveRequest& r, const og::PatchMeta& m, uint64_t serial) {
  patchFileChanged(path);
  const bool fav = r.favorite == 1 || (r.favorite == 0 && index_ >= 0 && favorite(index_));
  rescanLibrary({path});
  patch_.setName(r.name.c_str());
  name_ = r.name;
  meta_ = m;
  edited_ = editedSinceRandom_ = editSerial_ != serial;
  index_ = findPatchFile(path);
  if (index_ >= 0) setFavorite(index_, fav);
  setAuthor(r.author);  // the next patch saved starts with it
  ++patchRev_;
  return true;
}

bool Synth::savePatch(const SaveRequest& r, bool replace, std::string* error, bool* exists) {
  std::string path;
  og::PatchMeta m;
  std::shared_ptr<og::Patch> p;
  if (!savePlan(r, replace, false, path, m, p, exists)) return false;
  if (!og::savePatchFileWithMeta(path, *p, m, error)) return false;
  return patchSaved(path, r, m, editSerial_);
}

bool Synth::startSavePatch(const SaveRequest& r, bool replace, bool unique, SaveDone done, const SaveOwner* owner,
                           bool* exists) {
  if (exists) *exists = false;
  if (refuseWhileSaving()) return false;
  std::string path;
  og::PatchMeta m;
  std::shared_ptr<og::Patch> p;
  if (!savePlan(r, replace, unique, path, m, p, exists)) return false;
  // The library follows the file whether or not the screen is still there;
  // only the message is the screen's.
  std::weak_ptr<const int> token;
  if (owner) token = owner->token();
  const bool owned = owner != nullptr;
  return startSave([path, p, m](std::string& err) { return og::savePatchFileWithMeta(path, *p, m, &err); },
                   [this, path, r, m, serial = editSerial_, done = std::move(done), token, owned](bool ok, const std::string& err) {
                     if (ok) patchSaved(path, r, m, serial);
                     if (done && (!owned || !token.expired())) done(ok, err);
                   });
}

bool Synth::newPatch() {
  if (refuseWhileSaving()) return false;
  abortAuditionNoRestore();
  dropLoad();
  randomHistory_.clear();  // v0.99.29 (R2)
  patch_ = og::loadInitPatch(dir_);
  ampMemory_ = {};
  name_ = "INIT";
  index_ = -1;
  edited_ = editedSinceRandom_ = false;
  meta_ = og::PatchMeta{};
  if (e_.setPatch(patch_, nullptr, nullptr, &shown_)) handedOver();
  voices_ = estimate();
  ++patchRev_;
  return true;
}

bool Synth::duplicatePatch(int i, int* newIndex, std::string* newName, std::string* error) {
  // Both parts here, on the calling thread (tools, tests).
  if (i < 0 || i >= patchCount()) {
    if (error) *error = "invalid patch index";
    return false;
  }
  const std::string folder = patchFolder_.empty() ? std::string(".") : patchFolder_;
  const og::DuplicatePatchResult res = og::duplicatePatchFile(dir_, folder, files_[static_cast<size_t>(i)]);
  if (!res.ok) {
    if (error) *error = res.error;
    return false;
  }
  rescanLibrary({res.file});
  if (newIndex) *newIndex = findPatchFile(res.file);
  if (newName) *newName = res.name;
  return true;
}

bool Synth::startDuplicatePatch(int i, DuplicateDone done, const SaveOwner* owner) {
  if (refuseWhileSaving()) return false;
  if (i < 0 || i >= patchCount()) {
    if (done) done(false, -1, "", "invalid patch index");
    return true;
  }
  auto res = std::make_shared<og::DuplicatePatchResult>();
  const std::string folder = patchFolder_.empty() ? std::string(".") : patchFolder_;
  std::weak_ptr<const int> token;
  if (owner) token = owner->token();
  const bool owned = owner != nullptr;
  return startSave(
      [res, data = dir_, folder, src = files_[static_cast<size_t>(i)]](std::string& err) {
        *res = og::duplicatePatchFile(data, folder, src);
        err = res->error;
        return res->ok;
      },
      [this, res, done = std::move(done), token, owned](bool ok, const std::string& err) {
        if (ok) rescanLibrary({res->file});
        if (done && (!owned || !token.expired())) done(ok, ok ? findPatchFile(res->file) : -1, res->name, err);
      });
}

bool Synth::deletePatch(int i, bool* isFactory, std::string* error) {
  namespace fs = std::filesystem;
  if (isFactory) *isFactory = false;
  if (i < 0 || i >= patchCount()) {
    if (error) *error = "invalid patch index";
    return false;
  }
  if (refuseWhileSaving()) {
    if (error) *error = kSavingError;
    return false;
  }
  if (auditioning()) endAudition();

  const std::string targetPath = files_[static_cast<size_t>(i)];
  const bool deletingCurrent = (i == index_);
  const std::string currentFile = deletingCurrent ? std::string() : patchFile();
  const bool dropJob = patchLoadReqId_ != 0 && patchLoadIndex_ == i;
  const std::string loadFile =
      (!dropJob && patchLoadReqId_ != 0 && patchLoadIndex_ >= 0 && patchLoadIndex_ < patchCount())
          ? files_[static_cast<size_t>(patchLoadIndex_)]
          : std::string();
  if (dropJob) dropLoad();

  og::Settings favSettings;
  favSettings.favorites = favorites_;
  const og::DeletePatchResult res = og::deletePatchFile(dir_, targetPath, &favSettings);
  if (!res.ok) {
    if (isFactory) *isFactory = res.isFactory;
    if (error) *error = res.error;
    return false;
  }
  if (res.favoriteRemoved) {
    favorites_ = favSettings.favorites;
    saveSettings();
  }

  const std::string folder = patchFolder_.empty() ? std::string(".") : patchFolder_;
  scanPatches(folder, dir_);

  if (deletingCurrent) {
    // Keep the loaded patch playing without interruption; mark unsaved (*).
    // (Not an edit of the sound: UNDO of a RANDOM still loses nothing.)
    const bool since = editedSinceRandom_;
    index_ = -1;
    meta_.id.clear();
    meta_.factory = false;
    markEdited();
    editedSinceRandom_ = since;
  } else if (!currentFile.empty()) {
    index_ = findPatchFile(currentFile);
  }
  if (!loadFile.empty() && patchLoadReqId_ != 0) {
    const int ji = findPatchFile(loadFile);
    if (ji >= 0) patchLoadIndex_ = ji;
    else dropLoad();
  }
  return true;
}

void Synth::rescanLibrary(const std::vector<std::string>& written) {
  for (const std::string& f : written) forgetPatchFile(f);
  const std::string folder = patchFolder_.empty() ? std::string(".") : patchFolder_;
  const std::string currentFile = patchFile();
  const std::string loadFile =
      (patchLoadReqId_ != 0 && patchLoadIndex_ >= 0 && patchLoadIndex_ < patchCount())
          ? files_[static_cast<size_t>(patchLoadIndex_)]
          : std::string();
  const std::string audFile =
      (auditionTarget_ >= 0 && auditionTarget_ < patchCount())
          ? files_[static_cast<size_t>(auditionTarget_)]
          : std::string();

  scanPatches(folder, dir_);
  if (!currentFile.empty()) index_ = findPatchFile(currentFile);
  if (!loadFile.empty() && patchLoadReqId_ != 0) {
    const int ji = findPatchFile(loadFile);
    if (ji >= 0) patchLoadIndex_ = ji;
    else dropLoad();
  }
  if (!audFile.empty() && auditionTarget_ >= 0 && auditionTarget_ < 1000) {
    const int ai = findPatchFile(audFile);
    if (ai >= 0) auditionTarget_ = ai;
  }
}

void Synth::auditionPatch(int i) {
  if (i < 0 || i >= patchCount()) {
    recordAuditionError("invalid patch index");
    return;
  }
  // Supersede any in-flight patch load or restore so at most one worker load runs.
  patchLoadReqId_ = 0;
  patchLoadIndex_ = -1;
  editReqId_ = 0;
  restoreReqId_ = 0;
  if (auditionAudioSwapped_) noteOff(60);

  auto req = std::make_unique<WorkerRequest>();
  req->kind = WorkerKind::AuditionPatch;
  req->id = ++nextReqId_;
  req->index = i;
  req->filePath = files_[static_cast<size_t>(i)];
  req->dir = dir_.empty() ? std::string(".") : dir_;
  req->confined = confined_;
  // Reuse current sounding resources when auditioning the already-loaded
  // unmodified patch (zero extra RAM, instant start).
  if (!auditionAudioSwapped_ && i == index_ && !edited_) req->reuse = reuseOfShown();

  auditionReqId_ = req->id;
  auditionTarget_ = i;
  auditionState_ = AuditionState::Loading;
  submitWorker(std::move(req), true);
}

void Synth::pauseAuditionForSwitch() {
  if (auditionAudioSwapped_) noteOff(60);
  if (auditionReqId_ != 0) {
    auditionReqId_ = 0;
    cancelWorker();
  }
  if (auditionState_ == AuditionState::Playing) auditionState_ = AuditionState::Loading;
}

void Synth::endAudition() {
  if (auditionState_ == AuditionState::Idle && !auditionAudioSwapped_) return;
  const bool wasSwapped = auditionAudioSwapped_;
  auditionState_ = AuditionState::Idle;
  auditionTarget_ = -1;
  auditionReqId_ = 0;

  if (!wasSwapped) {
    // Still loading: cancel the in-flight audition without touching the main patch.
    cancelWorker();
    return;
  }

  noteOff(60);
  // Restore the playing patch (with its edits) asynchronously on the same
  // single worker so the UI thread never blocks on heavy samples/images.
  auto req = std::make_unique<WorkerRequest>();
  req->kind = WorkerKind::AuditionRestore;
  req->id = ++nextReqId_;
  req->patch = patch_;
  req->dir = dir_.empty() ? std::string(".") : dir_;
  req->confined = confined_;
  req->reuse = reuseOfShown();
  restoreReqId_ = req->id;
  submitWorker(std::move(req), true);
}

}  // namespace og::ui

namespace og::ui {

// --- WAVES and CARD (v0.95.1, UI_SPEC 12.3, 12.4) ----------------------------------

void Synth::setImageSlot(int i, const og::ImageSlot& s) {
  if (i < 0 || i >= og::kNumImageSlots) return;
  dropLiveImage(i);
  ++imagePixelsRev_[static_cast<size_t>(i)];
  patch_.images[static_cast<size_t>(i)] = s;
  og::sanitize(patch_.images[static_cast<size_t>(i)].develop);
  handOver();
}

void Synth::setImageDevelop(int i, const og::DevelopSettings& d) {
  if (i < 0 || i >= og::kNumImageSlots) return;
  og::DevelopSettings v = d;
  og::sanitize(v);
  if (patch_.images[static_cast<size_t>(i)].develop == v) return;
  patch_.images[static_cast<size_t>(i)].develop = v;
  markEdited();
  startEditJob();
}

void Synth::dropLiveImage(int i) {
  if (i < 0 || i >= og::kNumImageSlots) return;
  if (uiLiveImages_[static_cast<size_t>(i)].developed) {
    uiLiveImages_[static_cast<size_t>(i)] = LiveImage{};
    uiResFor_ = 0;
  }
}

void Synth::setImageSlotMemory(int i, std::shared_ptr<const og::ImageGrid> source,
                               std::shared_ptr<const og::ImageGrid> developed, const og::DevelopSettings& devFor,
                               std::pair<int, int> fileSize) {
  if (i < 0 || i >= og::kNumImageSlots || !source || source->empty()) return;
  if (!developed) developed = source;
  if (uiLiveImagesFor_ != shownSerial_) {
    uiLiveImages_.fill(LiveImage{});
    uiLiveImagesFor_ = shownSerial_;
  }
  LiveImage& li = uiLiveImages_[static_cast<size_t>(i)];
  li.source = std::move(source);
  li.developed = developed;
  li.devFor = devFor;
  og::sanitize(li.devFor);
  li.fileSize = fileSize;
  uiResFor_ = 0;
  ++imagePixelsRev_[static_cast<size_t>(i)];
  markEdited();  // a preparation started before this paint is stale
  if (shown_) {
    e_.setImage(i, std::move(developed));
    // Developed with settings older than the patch's (a develop edit crossed
    // the stroke): the preparation develops the painted grid again.
    og::DevelopSettings now = patch_.images[static_cast<size_t>(i)].develop;
    og::sanitize(now);
    if (!(now == li.devFor)) startEditOrPrepare();
    return;
  }
  // No patch handed over yet (tests): prepare one that has the grid.
  startEditOrPrepare();
}

void Synth::commitImageSlot(int i, const std::string& source) {
  if (i < 0 || i >= og::kNumImageSlots) return;
  patch_.images[static_cast<size_t>(i)].set(source.c_str());
  ++imagePixelsRev_[static_cast<size_t>(i)];
  markEdited();
  // v0.99.6: the painted grid already sounds (setImageSlotMemory handed it to
  // the engine live): only the slot's name changes, as with a user wave
  // (setWaveSlotMemory). Preparing the patch again would end every sounding
  // note at the engine's patch swap (notes played from the PC's keyboard
  // stopped at the end of each stroke). The next preparation takes the grid
  // over under the new name (applyLiveImagesToReuse). Prepared again only
  // when something is made from the slot (a wave, a table, an Image Synth
  // sample: made again from the picture) or the grid was developed with
  // other settings than the slot's.
  const LiveImage* li = liveImage(i);
  if (li) {
    og::DevelopSettings now = patch_.images[static_cast<size_t>(i)].develop;
    og::sanitize(now);
    if (now == li->devFor && !imageSlotFeedsOthers(i)) return;
  }
  startEditOrPrepare();
}

bool Synth::imageSlotFeedsOthers(int i) const {
  // As applyLiveImagesToReuse: what is made from image slot i.
  const std::string ref = "image:" + std::to_string(i + 1);
  for (int k = 0; k < og::config::kNumUserWaves; ++k)
    if (std::string(patch_.waves[static_cast<size_t>(k)].source.data()).rfind(ref, 0) == 0) return true;
  for (int k = 0; k < og::kNumTableSlots; ++k)
    if (ref == patch_.tables[static_cast<size_t>(k)].source.data()) return true;
  for (int k = 0; k < og::kNumSampleSlots; ++k)
    if (std::string(patch_.samples[static_cast<size_t>(k)].source.data()).rfind("imagesynth:", 0) == 0) return true;
  return false;
}

void Synth::startEditOrPrepare() {
  if (backgroundEdits_) {
    startEditJob();
    return;
  }
  CachedLoader loader(dir_.empty() ? std::string(".") : dir_, confined_);
  const std::shared_ptr<og::ResourceReuse> reuse = reuseOfShown();
  const auto t0 = std::chrono::steady_clock::now();
  auto* p = new og::PreparedPatch();
  og::preparePatch(patch_, *p, &loader, e_.sampleRate(), reuse.get());
  countPrep(true, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
  if (e_.setPrepared(p, &shown_)) handedOver();
  voices_ = estimate();
}

bool Synth::preparingSlowly(double ms) const {
  return editReqId_ != 0 &&
         std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - editStarted_).count() > ms;
}

void Synth::startEditJob(std::shared_ptr<og::ResourceReuse> reuse) {
  // One job at a time: a running edit job sees the new serial when it
  // ends and starts again (keeping what it loaded); a patch being loaded
  // replaces the edits anyway.
  if (editReqId_ != 0 || patchLoadReqId_ != 0) return;
  auto req = std::make_unique<WorkerRequest>();
  req->kind = WorkerKind::Edit;
  req->id = ++nextReqId_;
  req->editSerial = editSerial_;
  req->index = index_;
  req->patch = patch_;
  req->meta = meta_;
  req->name = name_;
  req->dir = dir_.empty() ? std::string(".") : dir_;
  req->confined = confined_;
  req->reuse = reuse ? std::move(reuse) : reuseOfShown();
  editReqId_ = req->id;
  editStarted_ = std::chrono::steady_clock::now();
  submitWorker(std::move(req), false);
}

void Synth::setWaveSlot(int i, const std::string& source, bool forceReload) {
  if (i < 0 || i >= og::config::kNumUserWaves) return;
  if (uiLiveWavesFor_ == shownSerial_) {
    uiLiveWaves_[static_cast<size_t>(i)].reset();
    uiResFor_ = 0;
  }
  patch_.waves[static_cast<size_t>(i)].set(source.c_str());
  if (!forceReload) {
    handOver();
    return;
  }
  markEdited();
  std::shared_ptr<og::ResourceReuse> reuse = reuseOfShown();
  if (reuse) reuse->waves[static_cast<size_t>(i)].reset();
  if (backgroundEdits_) {
    startEditJob(std::move(reuse));
    voices_ = estimate();
    return;
  }
  CachedLoader loader(dir_.empty() ? std::string(".") : dir_, confined_);
  const auto t0 = std::chrono::steady_clock::now();
  auto* p = new og::PreparedPatch();
  og::preparePatch(patch_, *p, &loader, e_.sampleRate(), reuse.get());
  countPrep(true, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
  if (e_.setPrepared(p, &shown_)) handedOver();
  voices_ = estimate();
}

void Synth::setWaveSlotMemory(int i, const std::string& source, std::shared_ptr<og::MipWave> wave) {
  if (i < 0 || i >= og::config::kNumUserWaves || !wave) return;
  patch_.waves[static_cast<size_t>(i)].set(source.c_str());
  markEdited();
  if (shown_) {
    // UI thread owns uiLiveWaves_ / uiRes_ (never mutates *shown_), and hands
    // the pre-built MipWave to the audio thread lock-free via Engine::setWave()
    // so held notes & PLAY C4 keep sounding with zero fade/dropout.
    if (uiLiveWavesFor_ != shownSerial_) {
      uiLiveWaves_.fill(nullptr);
      uiLiveWavesFor_ = shownSerial_;
    }
    uiLiveWaves_[static_cast<size_t>(i)] = wave;
    uiResFor_ = 0;
    e_.setWave(i, std::move(wave));
    voices_ = estimate();
    return;
  }
  auto reuse = std::make_shared<og::ResourceReuse>();
  reuse->patch = patch_;
  reuse->sampleRate = e_.sampleRate();
  reuse->patch.waves[static_cast<size_t>(i)].set(source.c_str());
  reuse->waves[static_cast<size_t>(i)] = std::move(wave);
  if (backgroundEdits_) {
    startEditJob(std::move(reuse));
    voices_ = estimate();
    return;
  }
  CachedLoader loader(dir_.empty() ? std::string(".") : dir_, confined_);
  const auto t0 = std::chrono::steady_clock::now();
  auto* p = new og::PreparedPatch();
  og::preparePatch(patch_, *p, &loader, e_.sampleRate(), reuse.get());
  countPrep(true, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
  if (e_.setPrepared(p, &shown_)) handedOver();
  voices_ = estimate();
}

std::vector<std::string> Synth::waveUses(int i) const {
  std::vector<std::string> out;
  const int ref = i + 1;
  for (int ch = 0; ch < 3; ++ch) {
    const og::ChannelPatch& cp = patch_.channels[static_cast<size_t>(ch)];
    if (!cp.enabled) continue;
    const std::string letter(1, static_cast<char>('A' + ch));
    const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
    auto value = [&](const char* key) {
      const int k = lay.find(key);
      return k >= 0 ? static_cast<int>(std::lround(cp.params[static_cast<size_t>(k)])) : -1;
    };
    for (int k = 0; k < lay.count; ++k) {
      if (lay.params[k].kind != og::ParamKind::WaveRef || std::lround(cp.params[static_cast<size_t>(k)]) != ref) continue;
      const std::string key = lay.params[k].key;
      std::string what;
      if (key == "main_user") {
        if (value("main_wave") != lay.params[lay.find("main_wave")].nameCount - 1) continue;  // not USER
        what = "OSC1";
      } else if (key == "mod_user") {
        if (value("mod_wave") != lay.params[lay.find("mod_wave")].nameCount - 1) continue;
        what = "OSC2";
      } else if (key.size() > 7 && key.rfind("op", 0) == 0 && key.find("_wave") != std::string::npos) {
        what = "OP" + key.substr(2, key.find('_') - 2);
      } else if (key == "row_wave") {
        what = "ROWS";
      } else {
        what = og::paramLabel(lay.params[k]);
      }
      out.push_back(letter + " " + what);
    }
    for (int s = 0; s < og::config::kNumProcSlots; ++s) {
      const og::ProcSlotPatch& sp = cp.slots[static_cast<size_t>(s)];
      const og::ParamLayout& pl = *og::procOps(sp.type).layout;
      for (int k = 0; k < pl.count; ++k)
        if (pl.params[k].kind == og::ParamKind::WaveRef && std::lround(sp.params[static_cast<size_t>(k)]) == ref)
          out.push_back(letter + " S" + std::to_string(s + 1) + " " + procShortName(sp.type));
    }
  }
  for (int l = 0; l < og::config::kNumLfos; ++l) {
    const og::LfoPatch& lp = patch_.lfos[static_cast<size_t>(l)];
    if (lp.wave == og::LfoWave::User && lp.userWave == ref) out.push_back("LFO " + std::to_string(l + 1));
  }
  return out;
}

void Synth::auditionWave(int i) {
  if (i < 0 || i >= og::config::kNumUserWaves || patch_.waves[static_cast<size_t>(i)].empty()) return;
  // A plain VA voice on this wave (the patch's waves and pictures come along:
  // "image:N" waves need the developed picture).
  patchLoadReqId_ = 0;
  patchLoadIndex_ = -1;
  editReqId_ = 0;
  restoreReqId_ = 0;
  if (auditionAudioSwapped_) noteOff(60);

  og::Patch p = og::makeInitPatch();
  p.waves = patch_.waves;
  p.images = patch_.images;
  og::ChannelPatch& cp = p.channels[0];
  const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
  const int w = lay.find("main_wave"), u = lay.find("main_user");
  if (w >= 0) cp.params[static_cast<size_t>(w)] = static_cast<float>(lay.params[w].nameCount - 1);  // USER
  if (u >= 0) cp.params[static_cast<size_t>(u)] = static_cast<float>(i + 1);

  auto req = std::make_unique<WorkerRequest>();
  req->kind = WorkerKind::AuditionWave;
  req->id = ++nextReqId_;
  req->index = 1000 + i;
  req->patch = std::move(p);
  req->dir = dir_.empty() ? std::string(".") : dir_;
  req->confined = confined_;
  req->reuse = reuseOfShown();
  auditionReqId_ = req->id;
  auditionTarget_ = 1000 + i;
  auditionState_ = AuditionState::Loading;
  submitWorker(std::move(req), true);
}

bool Synth::setPatchFromCard(const og::Patch& p, const og::PatchMeta& meta, std::vector<std::string>* warnings) {
  if (refuseWhileSaving()) return false;
  abortAuditionNoRestore();
  dropLoad();
  randomHistory_.clear();  // v0.99.29 (R2)
  patch_ = p;
  ampMemory_ = {};
  meta_ = meta;
  meta_.id.clear();  // a card never brings the id (SPEC 19 #70)
  meta_.factory = false;
  index_ = -1;
  name_ = patch_.name.data();
  CachedLoader loader(dir_.empty() ? std::string(".") : dir_, confined_);
  if (e_.setPatch(patch_, &loader, warnings, &shown_)) handedOver();
  voices_ = estimate();
  markEdited();  // not saved yet
  return true;
}

bool Synth::setPatchRecovered(const og::Patch& p, const og::PatchMeta& meta, const std::string& sourceFile, bool factory) {
  abortAuditionNoRestore();
  dropLoad();
  randomHistory_.clear();  // v0.99.29 (R2)
  int found = -1;
  if (!sourceFile.empty() && !factory) {
    for (int i = 0; i < static_cast<int>(files_.size()) && found < 0; ++i)
      if (std::filesystem::path(files_[static_cast<size_t>(i)]).filename().string() == sourceFile &&
          !(i < static_cast<int>(library_.size()) && library_[static_cast<size_t>(i)].meta.factory))
        found = i;
  }
  patch_ = p;
  ampMemory_ = {};
  meta_ = meta;
  if (found < 0) {  // a new patch: SAVE asks for a name
    meta_.id.clear();
    meta_.factory = false;
  }
  index_ = found;
  name_ = patch_.name.data();
  CachedLoader loader(dir_.empty() ? std::string(".") : dir_, confined_);
  if (e_.setPatch(patch_, &loader, nullptr, &shown_)) handedOver();
  voices_ = estimate();
  markEdited();
  return found >= 0;
}

// --- SET and MIDI (v0.97.1, UI_SPEC 14) -------------------------------------------

void Synth::setDevice(const og::DeviceSettings& d) {
  og::DeviceSettings v = d;
  og::sanitize(v);
  const bool legato = v.portaLegato != device_.portaLegato;
  device_ = v;
  if (legato && portamento()) setPortamento(true, false);  // the mode PORTA switches on (saved below)
  e_.setSpeakerEq(device_.speakerEq);  // v0.98.3.1
  postMidiOut();
  saveSettings();
}

void Synth::postMidiOut() {
  // v0.98.6.1: what the engine puts in its MIDI out queue (the ARP's notes
  // follow PERF > ARP MIDI OUT); nothing while SET's OUT PORT is OFF.
  const int bits = (device_.outOn && device_.outKeys ? 1 : 0) | (device_.outOn && device_.clockOut ? 2 : 0);
  if (bits == midiOutBits_) return;
  midiOutBits_ = bits;
  post(og::Event::make(og::EventType::MidiOutSet, 0.0f, 0, bits));
}

void Synth::setLanguageCode(const std::string& code) {
  language_ = code;
  saveSettings();
}

void Synth::setBendRange(float semitones) {
  perform_.bendRange = std::clamp(std::isfinite(semitones) ? semitones : 2.0f, 0.0f, 24.0f);
  e_.setPerformSettings(perform_);
  saveSettings();
}

void Synth::setPortaTime(float ms) {
  perform_.portaTimeMs = std::clamp(std::isfinite(ms) ? ms : 100.0f, 0.0f, 2000.0f);
  e_.setPerformSettings(perform_);
  saveSettings();
}

void Synth::setClockIn(bool on) {
  arp_.clockSync = on;
  e_.setArpSettings(arp_);
  saveSettings();
}

void Synth::midiControl(int cc, int value) {
  og::Event ev;
  ev.type = og::EventType::ControlChange;
  ev.data = static_cast<uint8_t>(std::clamp(cc, 0, 127));
  ev.value = static_cast<float>(std::clamp(value, 0, 127)) / 127.0f;
  post(ev);
}

void Synth::midiPitchBend(float v) { post(og::Event::make(og::EventType::PitchBend, std::clamp(v, -1.0f, 1.0f))); }

void Synth::midiAftertouch(float v) { post(og::Event::make(og::EventType::Aftertouch, std::clamp(v, 0.0f, 1.0f))); }

void Synth::midiRealtime(uint8_t status) {
  og::Event ev;
  switch (status) {
    case 0xF8: ev.type = og::EventType::MidiClock; break;
    case 0xFA: ev.type = og::EventType::MidiStart; break;
    case 0xFB: ev.type = og::EventType::MidiContinue; break;
    case 0xFC: ev.type = og::EventType::MidiStop; break;
    default: return;
  }
  post(ev);
}

void Synth::panic() {
  og::Event ev;
  ev.type = og::EventType::AllSoundOff;
  post(ev);
  tapeHeld_ = false;  // v0.98.5 (the engine cancels the Tape Stop)
}

void Synth::setFreeze(int channel, bool on) {
  og::ChannelPatch& cp = patch_.channels[static_cast<size_t>(std::clamp(channel, 0, 2))];
  if (!cp.enabled) return;
  const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
  const int k = lay.find("freeze");
  if (k >= 0) setParam(channel, k, on ? 1.0f : 0.0f);  // the same path as the FREEZE soft key
}

bool Synth::destRef(og::ModDest d, DestRef& r) const {
  const int v = static_cast<int>(d);
  r = DestRef{};
  if (v >= static_cast<int>(og::ModDest::ChALevel) && v <= static_cast<int>(og::ModDest::ChCFine)) {
    const int i = v - static_cast<int>(og::ModDest::ChALevel);
    static const char* const kKeys[4] = {"level", "pan", "transpose", "fine"};
    r.kind = 2;
    r.channel = i / 4;
    r.index = og::ampLayout().find(kKeys[i % 4]);
  } else if (v >= static_cast<int>(og::ModDest::AMode1) && v <= static_cast<int>(og::ModDest::CSlot2P4)) {
    const int i = v - static_cast<int>(og::ModDest::AMode1);
    r.channel = i / 16;
    const og::ChannelPatch& cp = patch_.channels[static_cast<size_t>(r.channel)];
    if (!cp.enabled) return false;
    const int j = i % 16;
    if (j < 8) {
      r.kind = 0;
      r.index = og::modeOps(cp.mode).layout->target(j, cp.params.data());
    } else {
      r.kind = 1;
      r.slot = (j - 8) / 4;
      const og::ProcSlotPatch& sp = cp.slots[static_cast<size_t>(r.slot)];
      r.index = og::procOps(sp.type).layout->targets[static_cast<size_t>((j - 8) % 4)];
    }
  } else if (v >= static_cast<int>(og::ModDest::AMode9) && v <= static_cast<int>(og::ModDest::CMode9)) {
    r.channel = v - static_cast<int>(og::ModDest::AMode9);
    const og::ChannelPatch& cp = patch_.channels[static_cast<size_t>(r.channel)];
    if (!cp.enabled) return false;
    r.kind = 0;
    r.index = og::modeOps(cp.mode).layout->target(8, cp.params.data());
  } else if (d == og::ModDest::GlitchProb) {
    r.kind = 5;
    r.index = 0;
  } else if (v >= static_cast<int>(og::ModDest::FxDriveP1) && v <= static_cast<int>(og::ModDest::FxReverbP4)) {
    const int i = v - static_cast<int>(og::ModDest::FxDriveP1);
    r.kind = 3;
    r.slot = i / 4;
    r.index = og::fxLayout(static_cast<og::FxType>(r.slot)).targets[static_cast<size_t>(i % 4)];
  } else if (v >= static_cast<int>(og::ModDest::Lfo1Rate) && v <= static_cast<int>(og::ModDest::Lfo4Rate)) {
    r.kind = 4;
    r.slot = v - static_cast<int>(og::ModDest::Lfo1Rate);
    r.index = static_cast<int>(og::LfoField::Rate);
  }
  return r.kind >= 0 && r.index >= 0;
}

namespace {

const og::ParamDesc* refDesc(const og::Patch& p, int kind, int channel, int slot, int index) {
  switch (kind) {
    case 0: return &og::modeOps(p.channels[static_cast<size_t>(channel)].mode).layout->params[index];
    case 1: return &og::procOps(p.channels[static_cast<size_t>(channel)].slots[static_cast<size_t>(slot)].type).layout->params[index];
    case 2: return &og::ampLayout().params[index];
    case 3: return &og::fxLayout(static_cast<og::FxType>(slot)).params[index];
    case 4: return &og::lfoLayout().params[index];
    default: return nullptr;
  }
}

// 0..1 over a parameter's range (logarithmic for log parameters with a positive range).
float fromNorm(const og::ParamDesc& d, float n) {
  n = std::clamp(n, 0.0f, 1.0f);
  if (d.scale == og::ParamScale::Log && d.min > 0.0f && d.max > d.min) return d.min * std::pow(d.max / d.min, n);
  return d.min + (d.max - d.min) * n;
}
float toNorm(const og::ParamDesc& d, float v) {
  if (d.max <= d.min) return 0.0f;
  if (d.scale == og::ParamScale::Log && d.min > 0.0f) return std::clamp(std::log(std::max(v, d.min) / d.min) / std::log(d.max / d.min), 0.0f, 1.0f);
  return std::clamp((v - d.min) / (d.max - d.min), 0.0f, 1.0f);
}

}  // namespace

bool Synth::setByDest(og::ModDest d, float norm) {
  DestRef r;
  if (!destRef(d, r)) return false;
  const og::ModDest keep = lastDest_;  // a CC is not an edit on the screens
  if (r.kind == 5) {
    setGlitchField(og::GlitchParamId::Prob, std::round(std::clamp(norm, 0.0f, 1.0f) * 100.0f));
  } else {
    const og::ParamDesc* pd = refDesc(patch_, r.kind, r.channel, r.slot, r.index);
    if (!pd) return false;
    const float v = fromNorm(*pd, norm);
    switch (r.kind) {
      case 0: setParam(r.channel, r.index, v); break;
      case 1: setSlotParam(r.channel, r.slot, r.index, v); break;
      case 2: setAmpParam(r.channel, r.index, v); break;
      case 3: setFxParam(r.slot, r.index, v); break;
      case 4: setLfoField(r.slot, og::LfoField::Rate, v); break;
      default: break;
    }
  }
  lastDest_ = keep;
  return true;
}

float Synth::destValue(og::ModDest d) const {
  DestRef r;
  if (!destRef(d, r)) return -1.0f;
  if (r.kind == 5) return static_cast<float>(glitch_.prob) / 100.0f;
  const og::ParamDesc* pd = refDesc(patch_, r.kind, r.channel, r.slot, r.index);
  if (!pd) return -1.0f;
  float v = 0.0f;
  switch (r.kind) {
    case 0: v = patch_.channels[static_cast<size_t>(r.channel)].params[static_cast<size_t>(r.index)]; break;
    case 1: v = patch_.channels[static_cast<size_t>(r.channel)].slots[static_cast<size_t>(r.slot)].params[static_cast<size_t>(r.index)]; break;
    case 2: v = og::ampParam(patch_, r.channel, r.index); break;
    case 3: v = patch_.fx.units[static_cast<size_t>(r.slot)].params[static_cast<size_t>(r.index)]; break;
    case 4: v = og::lfoField(patch_.lfos[static_cast<size_t>(r.slot)], og::LfoField::Rate); break;
    default: break;
  }
  return toNorm(*pd, v);
}

}  // namespace og::ui
