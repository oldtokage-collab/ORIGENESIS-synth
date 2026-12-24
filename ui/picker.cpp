#include "picker.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "i18n.h"

namespace og::ui {

namespace {

constexpr Rect kBox{20, 20, 292, 112};
constexpr int kRows = 7;
const char* const kBuiltinTables[] = {"basic", "pwm", "harmonics", "formant", "sine", "pluck", "noise"};

std::vector<float> peaksOf(const og::WavData& d, int columns) {
  std::vector<float> p(static_cast<size_t>(columns), 0.0f);
  if (d.samples.empty() || d.samples[0].empty()) return p;
  const size_t n = d.samples[0].size();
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

og::PitchResult pitchOfData(const og::WavData& d) {
  // v0.98.8.5.1 (review #3): no copy of the whole sound (only the part looked at, stereo)
  return og::detectPitchMixed(d.samples, d.sampleRate);
}

}  // namespace

MaterialPicker::MaterialPicker(Fonts& fonts, Synth* synth)
    : fonts_(fonts), synth_(synth), preview_(synth ? &synth->engine() : nullptr) {}

MaterialPicker::~MaterialPicker() { loadJob_.wait(); }

std::string MaterialPicker::dataDir() const {
  return synth_ && !synth_->resourceDir().empty() ? synth_->resourceDir() : std::string(".");
}

const char* MaterialPicker::folderName(int f) const {
  static const char* const kSample[] = {"SAMPLES", "TAPES", "TABLES"};
  static const char* const kTable[] = {"BUILT-IN", "TABLES", "IMAGE"};
  const int i = f < 0 ? 0 : f > 2 ? 2 : f;  // not std::clamp: GCC 13 warns (maybe-uninitialized) on aarch64
  return (kind_ == Kind::Sample ? kSample : kTable)[i];
}

void MaterialPicker::open(Kind kind, const std::string& title, const std::string& current, bool multi, Color color) {
  open_ = true;
  kind_ = kind;
  title_ = title;
  current_ = current;
  multi_ = multi;
  color_ = color;
  marked_.clear();
  message_.clear();
  forget();  // v0.98.8.5.1 (Gemini's review #11)
  // The folder of the source in use, else the first.
  folder_ = 0;
  if (kind == Kind::Sample) {
    folder_ = current.rfind("Tapes/", 0) == 0 ? 1 : current.rfind("Tables/", 0) == 0 ? 2 : 0;
  } else {
    folder_ = current.rfind("Tables/", 0) == 0 ? 1 : current.rfind("image:", 0) == 0 ? 2 : 0;
  }
  markAllPending_ = false;
  og::MaterialFolder mf{};
  if (filesShown(&mf)) {  // v0.99.8: the folder of the source in use, else the one last opened there
    const std::string top = std::string(og::materialFolderName(mf)) + "/";
    const std::string cs = og::materialSubOf(current);
    const std::string want = current.rfind(top, 0) == 0 && og::materialSubOk(cs) ? cs : lastSub_[static_cast<int>(mf)];
    lists_.setSub(mf, want);
    lastSub_[static_cast<int>(mf)] = want;
  }
  selectSource_ = current;  // v0.98.11.2: selected again when the listing arrives
  fill();
  row_ = 0;
  for (size_t i = 0; i < items_.size(); ++i)
    if (items_[i].source == current) row_ = static_cast<int>(i);
  top_ = std::max(0, row_ - kRows / 2);
  movedMs_ = -1e9;
}

void MaterialPicker::reopen(const std::string& source) {
  open_ = true;
  forget();  // v0.98.8.5.1: the take just saved may have a name read before
  folder_ = source.rfind("Tapes/", 0) == 0 ? 1 : source.rfind("Tables/", 0) == 0 && kind_ == Kind::Sample ? 2 : folder_;
  if (kind_ == Kind::Sample && source.rfind("Samples/", 0) == 0) folder_ = 0;
  og::MaterialFolder mf{};
  if (filesShown(&mf) && source.rfind(std::string(og::materialFolderName(mf)) + "/", 0) == 0) {  // v0.99.8: its folder
    const std::string cs = og::materialSubOf(source);
    if (og::materialSubOk(cs)) {
      lists_.setSub(mf, cs);
      lastSub_[static_cast<int>(mf)] = cs;
    }
  }
  selectSource_ = source;
  fill();
  for (size_t i = 0; i < items_.size(); ++i)
    if (items_[i].source == source) row_ = static_cast<int>(i);
  top_ = std::max(0, row_ - kRows / 2);
  movedMs_ = -1e9;
}

void MaterialPicker::close() {
  open_ = false;
  preview_.stop();
  loaded_ = Loaded{};  // v0.98.8.5.1: the file read is let go (the preview keeps its own until the engine is done)
  loadedSource_.clear();
}

void MaterialPicker::forget() {
  // A file of a name read before may be another sound now (deleted and
  // recorded again, renamed): its pitch, waveform and samples are read again.
  pitches_.clear();
  loaded_ = Loaded{};
  loadedSource_.clear();
}

bool MaterialPicker::filesShown(og::MaterialFolder* folder) const {
  const bool files = kind_ == Kind::Sample || folder_ == 1;
  if (files && folder)
    *folder = kind_ == Kind::Sample ? static_cast<og::MaterialFolder>(folder_) : og::MaterialFolder::Tables;
  return files;
}

std::string MaterialPicker::sub() const {
  og::MaterialFolder f{};
  return filesShown(&f) ? lists_.sub(f) : std::string();
}

void MaterialPicker::openSub(const std::string& s, const std::string& select) {
  og::MaterialFolder f{};
  if (!filesShown(&f)) return;
  lists_.setSub(f, s);
  lastSub_[static_cast<int>(f)] = s;
  row_ = top_ = 0;
  selectSource_ = select;
  fill();
}

void MaterialPicker::enterFolder(const std::string& name, bool markAll) {
  const std::string s = sub().empty() ? name : sub() + "/" + name;
  if (!og::materialSubOk(s)) return;  // never listed deeper than kMaterialMaxDepth
  markAllPending_ = markAll;
  openSub(s, "first:");  // v0.99.9: its first folder or file selected (not the up row)
}

void MaterialPicker::goUp() {
  const std::string s = sub();
  if (s.empty()) return;  // the material folder itself: nothing above it
  const size_t slash = s.rfind('/');
  markAllPending_ = false;
  openSub(slash == std::string::npos ? std::string() : s.substr(0, slash),
          "dir:" + (slash == std::string::npos ? s : s.substr(slash + 1)));  // the folder come from stays selected
}

void MaterialPicker::showFolder(int f) {
  folder_ = f;
  row_ = top_ = 0;
  selectSource_.clear();
  markAllPending_ = false;
  og::MaterialFolder mf{};
  if (filesShown(&mf)) lists_.setSub(mf, lastSub_[static_cast<int>(mf)]);
  fill();
}

void MaterialPicker::fill() {
  og::MaterialFolder f{};
  if (filesShown(&f)) lists_.request(dataDir(), MaterialLists::bit(f));  // v0.98.11.2: on a thread of its own
  if (lists_.update() || selectSource_ == "first:")  // v0.99.9: a folder entered whose listing is known already
    applyLists();
  else
    fillItems();
}

void MaterialPicker::fillItems() {
  items_.clear();
  og::MaterialFolder f{};
  if (filesShown(&f)) {
    // v0.99.8: "up" (inside a folder only), the folders, then the files.
    if (!lists_.sub(f).empty()) {
      Item up;
      up.source = "..";
      up.name = tr("picker.up");
      up.up = true;
      items_.push_back(up);
    }
    for (const std::string& d : lists_.folders(f)) {
      Item it;
      it.source = "dir:" + d;
      it.name = d;
      it.dir = true;
      items_.push_back(it);
    }
    for (const og::MaterialFile& m : lists_.list(f)) {
      Item it;
      it.source = m.rel;
      it.name = m.name;
      it.file = true;
      it.tooLong = m.tooLong;
      it.unreadable = !m.readable;
      it.seconds = m.seconds();
      it.channels = m.channels;
      if (kind_ == Kind::Table && m.frames > 0) {  // a table: its frames of 2048
        char buf[32];
        std::snprintf(buf, sizeof buf, "%lld frames", static_cast<long long>(std::clamp<int64_t>(m.frames / 2048, 1, 64)));
        it.info = buf;
      }
      items_.push_back(it);
    }
  } else if (folder_ == 0) {  // built-in tables
    for (const char* n : kBuiltinTables) items_.push_back(Item{std::string("builtin:") + n, n, "", false, 0.0, 0});
  } else if (synth_) {  // the patch's image slots
    for (int i = 0; i < og::kNumImageSlots; ++i) {
      const og::ImageSlot& im = synth_->patch().images[static_cast<size_t>(i)];
      if (im.empty()) continue;
      Item it;
      it.source = "image:" + std::to_string(i + 1);
      it.name = it.source + "  " + std::filesystem::path(im.source.data()).filename().string();
      items_.push_back(it);
    }
  }
  row_ = std::clamp(row_, 0, std::max(0, static_cast<int>(items_.size()) - 1));
}

std::vector<std::string> MaterialPicker::chosen() const {
  // v0.99.8: the marked ones of every folder (by path: a folder's files together, by name).
  std::vector<std::string> out(marked_.begin(), marked_.end());
  if (out.empty() && row_ >= 0 && row_ < static_cast<int>(items_.size())) {
    const Item& it = items_[static_cast<size_t>(row_)];
    if (!it.dir && !it.up && !it.tooLong && !it.unreadable) out.push_back(it.source);
  }
  return out;
}

og::PitchResult MaterialPicker::pitchOf(const std::string& source) {
  const auto it = pitches_.find(source);
  if (it != pitches_.end()) return it->second;
  const og::PitchResult r = og::detectPitchOfFile(dataDir() + "/" + source);
  pitches_[source] = r;
  return r;
}

void MaterialPicker::applyLists() {
  // v0.98.11.2: the listing arrived: the row's file (or the one asked for) stays selected.
  std::string keep = selectSource_;
  if (keep.empty() && row_ >= 0 && row_ < static_cast<int>(items_.size())) keep = items_[static_cast<size_t>(row_)].source;
  og::MaterialFolder f{};
  if (filesShown(&f) && lists_.known(f) && !lists_.exists(f) && !lists_.sub(f).empty()) {
    openSub("", "");  // v0.99.8: the folder is gone (moved, deleted): the top
    return;
  }
  fillItems();
  if (markAllPending_ && filesShown(&f) && lists_.known(f)) {  // v0.99.8: Shift + ENTER on the folder
    markAllPending_ = false;
    int n = 0;
    for (const Item& it : items_)
      if (it.file && !it.tooLong && !it.unreadable) {
        marked_.insert(it.source);
        if (n == 0) keep = it.source;  // the first one selected: ENTER adds them (not the up row)
        ++n;
      }
    message_ = trf("picker.marked_folder", {std::to_string(n)});
    messageUntil_ = movedMs_ + 2500.0;
  }
  if (selectSource_ == "first:") {  // v0.99.9: a folder just entered
    if (!filesShown(&f) || !lists_.known(f)) return;  // its listing is still coming
    if (keep == "first:")  // (Shift + ENTER chose its first file already)
      keep = items_.size() > 1 && items_[0].up ? items_[1].source : items_.empty() ? std::string() : items_[0].source;
    selectSource_ = keep;
  }
  for (size_t i = 0; i < items_.size(); ++i)
    if (items_[i].source == keep) {
      row_ = static_cast<int>(i);
      if (keep == selectSource_) {
        selectSource_.clear();
        top_ = std::max(0, row_ - kRows / 2);
      }
      break;
    }
}

void MaterialPicker::waitJobs() {
  lists_.wait();
  applyLists();
  loadJob_.wait();
  update(movedMs_ + 1e6);
}

MaterialPicker::Result MaterialPicker::handle(const KeyAction& a, double ms) {
  if (!open_ || a.type == KeyAction::Release) return Result::None;
  const bool press = a.type == KeyAction::Press;
  const Arrow ar = arrowOf(a.key);
  const int n = static_cast<int>(items_.size());
  if (ar == Arrow::Up || ar == Arrow::Down) {
    row_ = std::clamp(row_ + (ar == Arrow::Up ? -1 : 1) * (a.shift() ? kRows : 1), 0, std::max(0, n - 1));
    movedMs_ = ms;
  } else if (press && (ar == Arrow::Left || ar == Arrow::Right)) {
    showFolder((folder_ + (ar == Arrow::Left ? folderCount() - 1 : 1)) % folderCount());
    movedMs_ = ms;
  } else if (press && a.key == Key::Enter && n > 0) {
    return take(a.shift(), ms);
  } else if (press && a.key == Key::Del && !sub().empty()) {  // v0.99.8: up
    goUp();
    movedMs_ = ms;
  } else if (press && a.key == Key::Esc) {
    close();
    return Result::Cancelled;
  }
  return Result::None;
}

MaterialPicker::Result MaterialPicker::softKey(int index, const KeyAction& a, double ms) {
  if (!open_ || a.type != KeyAction::Press) return Result::None;
  if (index == 0) {
    showFolder((folder_ + 1) % folderCount());
    movedMs_ = ms;
  } else if (index == 1 && !sub().empty()) {  // v0.99.8: UP
    goUp();
    movedMs_ = ms;
  } else if (index == 3 && kind_ == Kind::Sample) {
    preview_.stop();
    open_ = false;  // reopen() brings it back after the take
    return Result::Record;
  } else if (index == 4 && !items_.empty()) {
    return take(false, ms);
  }
  return Result::None;
}

MaterialPicker::Result MaterialPicker::take(bool shift, double ms) {
  const int n = static_cast<int>(items_.size());
  if (row_ < 0 || row_ >= n) return Result::None;
  const Item& it = items_[static_cast<size_t>(row_)];
  movedMs_ = ms;
  if (it.up) {  // v0.99.8
    goUp();
    return Result::None;
  }
  if (it.dir) {
    enterFolder(it.name, multi_ && shift);
    return Result::None;
  }
  if (it.tooLong) {  // v0.99.8: a patch cannot hold its path
    message_ = tr("picker.too_long");
    messageUntil_ = ms + 3000.0;
    return Result::None;
  }
  if (it.unreadable) {  // v0.99.9
    message_ = tr("picker.unreadable");
    messageUntil_ = ms + 3000.0;
    return Result::None;
  }
  if (multi_ && shift) {
    if (!marked_.erase(it.source)) marked_.insert(it.source);
    if (row_ + 1 < n) ++row_;
    return Result::None;
  }
  preview_.stop();
  open_ = false;
  return Result::Chosen;
}

SoftKeys MaterialPicker::softKeys() const {
  SoftKeys k{};
  auto key = [this](const char* label, bool on = false) { return SoftKey{label, Icon::None, on, color_}; };
  k[0] = key("FOLDER");
  if (!sub().empty()) k[1] = key("UP");  // v0.99.8: inside a folder only
  if (kind_ == Kind::Sample) k[3] = key("REC");
  k[4] = key("SELECT", true);
  return k;
}

void MaterialPicker::space(double ms) {
  (void)ms;
  if (!open_ || row_ < 0 || row_ >= static_cast<int>(items_.size())) return;
  const Item& it = items_[static_cast<size_t>(row_)];
  if (!it.file) return;
  if (preview_.playing(it.source)) {
    preview_.stop();
    return;
  }
  if (loadedSource_ != it.source || !loaded_.data) {
    // v0.98.8.6.1 (review #2): the job's file if it is this one; else read
    // here, as the job does (at most what EDIT opens). The pitch follows from
    // update(), on a worker thread, from what was read.
    loadJob_.wait();
    Loaded l;
    if (loadJob_.take(l) && l.pitched) pitches_[loadJob_.key] = l.pitch;
    if (loadJob_.key != it.source || !l.data) l = readForPreview(dataDir() + "/" + it.source);
    if (!l.data) return;
    loaded_ = std::move(l);
    loadedSource_ = it.source;
  }
  preview_.play(loaded_.data, it.source);
}

MaterialPicker::Loaded MaterialPicker::readForPreview(const std::string& path) {
  Loaded out;
  auto d = std::make_shared<og::WavData>();
  og::WavInfo info;
  if (!og::readWavInfo(path, info)) return out;
  // v0.98.8.5.1 (review #3): a long file's start, the waveform of the whole read a little at a time
  const size_t hold = og::kMaterialHoldFloats / static_cast<size_t>(std::min(std::max(info.channels, 1), 2));
  const bool whole = static_cast<size_t>(info.frames) <= hold;
  if (!(whole ? og::readWav(path, *d) : og::readWavPart(path, *d, 0, hold))) return out;
  if (whole)
    out.peaks = peaksOf(*d, 200);
  else
    og::readWavPeaks(path, 200, out.peaks);
  out.data = d;
  return out;
}

bool MaterialPicker::update(double ms) {
  bool dirty = false;
  if (preview_.update()) dirty = true;
  if (preview_.playing()) dirty = true;
  if (!message_.empty() && ms >= messageUntil_) {
    message_.clear();
    dirty = true;
  }
  if (!open_) return dirty;
  if (lists_.update()) {
    applyLists();
    dirty = true;
  }
  Loaded l;
  if (loadJob_.take(l)) {
    loaded_ = std::move(l);
    loadedSource_ = loadJob_.key;
    if (loaded_.pitched) pitches_[loadedSource_] = loaded_.pitch;
    dirty = true;
  }
  if (row_ >= 0 && row_ < static_cast<int>(items_.size())) {
    const Item& it = items_[static_cast<size_t>(row_)];
    if (it.file && it.source != loadedSource_ && !loadJob_.running() && ms - movedMs_ > 200.0) {
      if (!preview_.playing()) loaded_ = Loaded{};  // one file in memory
      const std::string path = dataDir() + "/" + it.source;
      const bool pitch = kind_ == Kind::Sample;
      loadJob_.start(it.source, [path, pitch] {
        Loaded out = readForPreview(path);
        if (pitch && out.data) {
          out.pitch = pitchOfData(*out.data);
          out.pitched = true;
        }
        return out;
      });
    } else if (it.file && it.source == loadedSource_ && loaded_.data && kind_ == Kind::Sample && !pitches_.count(it.source) &&
               !loadJob_.running()) {
      // v0.98.8.6.1 (review #2): read by SPACE, its pitch not yet known: from
      // what is in memory (not read again).
      loadJob_.start(it.source, [data = loaded_.data, peaks = loaded_.peaks] {
        Loaded out;
        out.data = data;
        out.peaks = peaks;
        out.pitch = pitchOfData(*data);
        out.pitched = true;
        return out;
      });
    }
  }
  return dirty;
}

void MaterialPicker::draw(Canvas& c, double ms) {
  (void)ms;
  if (!open_) return;
  const theme::Accent ac = theme::accentFor(color_);
  c.fillRect(kBody, theme::bg, 0.75f);
  const Rect r = kBox;
  c.glow(r, 4, color_, 3, 0.4f);
  c.fillRound(r, 4, theme::surface);
  c.strokeRound(r, 4, color_);
  const int tw = fonts_.draw(c, Face::Text, theme::kSmall, r.x + 6, r.y + 10, tr("picker.title"), theme::text);
  fonts_.draw(c, Face::Mono, theme::kTiny, r.x + 12 + tw, r.y + 10, fitText(fonts_, Face::Mono, theme::kTiny, "· " + title_, r.w - 20 - tw),
              theme::text3);
  int x = r.x + 6;
  for (int f = 0; f < folderCount(); ++f) {
    const char* t = folderName(f);
    const int w = fonts_.width(Face::MonoBold, theme::kTiny, t) + 8;
    const Rect cr{x, r.y + 14, w, 10};
    if (f == folder_) {
      c.fillRound(cr, 2, color_);
      fonts_.draw(c, Face::MonoBold, theme::kTiny, x + 4, r.y + 22, t, theme::bg);
    } else {
      c.strokeRound(cr, 2, theme::line2);
      fonts_.draw(c, Face::MonoBold, theme::kTiny, x + 4, r.y + 22, t, theme::text3);
    }
    x += w + 3;
  }
  if (!sub().empty()) {  // v0.99.8: where the list is ("/ Drums / Kick"), its start shortened
    std::string path;
    for (char ch : sub()) path += ch == '/' ? std::string(" / ") : std::string(1, ch);
    fonts_.draw(c, Face::Mono, theme::kTiny, x + 2, r.y + 22, fitPath(fonts_, Face::Mono, theme::kTiny, "/ " + path, r.right() - x - 8),
                theme::text2);
  }
  // The list.
  const int n = static_cast<int>(items_.size());
  if (row_ < top_) top_ = row_;
  if (row_ >= top_ + kRows) top_ = row_ - kRows + 1;
  og::MaterialFolder lf{};
  const bool loading = filesShown(&lf) && !lists_.known(lf);  // v0.98.11.2
  if (n == 0) fonts_.draw(c, Face::Text, theme::kSmall, r.x + 8, r.y + 40, tr(loading ? "picker.loading" : "picker.empty"), theme::text3);
  for (int i = 0; i < kRows && top_ + i < n; ++i) {
    const Item& it = items_[static_cast<size_t>(top_ + i)];
    const int y = r.y + 27 + i * 10;
    const Rect b{r.x + 4, y, 150, 10};
    const bool sel = top_ + i == row_;
    if (sel) {
      c.fillRound(b, 2, ac.bg);
      c.strokeRound(b, 2, color_);
    }
    int nx = b.x + 3;
    if (marked_.count(it.source)) {
      c.fillRound({b.x + 2, y + 3, 4, 4}, 2, color_);
      nx += 6;
    } else if (preview_.playing(it.source)) {
      fonts_.draw(c, Face::Text, theme::kTiny, b.x + 2, y + 8, "▶", color_);
      nx += 6;
    }
    if (it.dir || it.up) {  // v0.99.8: a folder (a small folder shape), "up" (an arrow)
      const Color fc = sel ? color_ : theme::text3;
      if (it.dir) {
        c.fillRect({nx, y + 3, 3, 1}, fc);
        c.strokeRound({nx, y + 4, 7, 5}, 1, fc);
      } else {
        fonts_.draw(c, Face::Text, theme::kTiny, nx, y + 8, "↑", fc);
      }
      const og::MaterialFolder lf2 = kind_ == Kind::Sample ? static_cast<og::MaterialFolder>(folder_) : og::MaterialFolder::Tables;
      const std::string inside = std::string(og::materialFolderName(lf2)) + "/" + (sub().empty() ? "" : sub() + "/") + it.name + "/";
      const Color dc = it.dir && current_.rfind(inside, 0) == 0 ? ac.light : sel ? theme::text : theme::text2;  // the source in use is inside
      fonts_.draw(c, it.dir ? Face::MonoBold : Face::Text, theme::kSmall, nx + 10, y + 8,
                  fitText(fonts_, it.dir ? Face::MonoBold : Face::Text, theme::kSmall, it.dir ? it.name + "/" : it.name, 130 - (nx - b.x)), dc);
      continue;
    }
    const Color nc = it.source == current_ ? ac.light : (it.tooLong || it.unreadable) ? theme::text3 : sel ? theme::text : theme::text2;
    fonts_.draw(c, Face::Mono, theme::kSmall, nx, y + 8, fitPath(fonts_, Face::Mono, theme::kSmall, it.name, it.file ? 100 - (nx - b.x - 3) : 140), nc);
    if (it.file && it.unreadable) {  // v0.99.9: no length to show (as SMP > FILES)
      fonts_.draw(c, Face::Mono, theme::kTiny, b.x + 135 - fonts_.width(Face::Mono, theme::kTiny, "?"), y + 8, "?", theme::text3);
    } else if (it.file) {
      char buf[16];
      std::snprintf(buf, sizeof buf, it.seconds < 10.0 ? "%.1fs" : "%.0fs", it.seconds);
      fonts_.draw(c, Face::Mono, theme::kTiny, b.x + 135 - fonts_.width(Face::Mono, theme::kTiny, buf), y + 8, buf, theme::text3);
      fonts_.draw(c, Face::MonoBold, theme::kTiny, b.x + 139, y + 8, it.channels > 1 ? "S" : "M", it.channels > 1 ? theme::chC : theme::text3);
    }
  }
  if (n > kRows) {
    const int h = 70 * kRows / n, y = r.y + 27 + (70 - h) * top_ / std::max(1, n - kRows);
    c.fillRect({r.x + 155, y, 1, h}, theme::text3);
  }
  // The selected one.
  const Rect pv{r.x + 160, r.y + 27, 126, 50};
  c.fillRound(pv, 3, ac.bg2);
  c.strokeRound(pv, 3, ac.line);
  if (row_ >= 0 && row_ < n) {
    const Item& it = items_[static_cast<size_t>(row_)];
    if (it.file && loadedSource_ == it.source && !loaded_.peaks.empty()) {
      const Rect w{pv.x + 3, pv.y + 3, pv.w - 6, pv.h - 6};
      const int mid = w.y + w.h / 2;
      for (int k = 0; k < w.w; ++k) {
        const size_t i = loaded_.peaks.size() * static_cast<size_t>(k) / static_cast<size_t>(w.w);
        const int h = static_cast<int>(loaded_.peaks[i] * static_cast<float>(w.h / 2 - 1) + 0.5f);
        c.vline(w.x + k, mid - h, mid + h, color_);
      }
      if (preview_.playing(it.source) && loaded_.data && !loaded_.data->samples.empty()) {
        const int64_t len = static_cast<int64_t>(loaded_.data->samples[0].size());
        if (len > 0) c.vline(w.x + static_cast<int>(w.w * std::min(len, preview_.position()) / len), w.y, w.bottom(), theme::text);
      }
    } else if (!it.file) {
      const std::string d = it.dir  ? tr(multi_ ? "picker.folder_info_multi" : "picker.folder_info")  // v0.99.8
                            : it.up ? tr("picker.up_info")
                                    : tr(it.source.rfind("image:", 0) == 0 ? "picker.image_info" : "picker.builtin_info");
      int y = pv.y + 12;
      for (const std::string& l : wrapText(fonts_, Face::Text, theme::kTiny, d, pv.w - 8, 4)) {
        fonts_.draw(c, Face::Text, theme::kTiny, pv.x + 4, y, l, theme::text3);
        y += 9;
      }
    }
    char buf[64];
    if (it.file && !it.unreadable) {
      std::snprintf(buf, sizeof buf, "%.1f s · %s", it.seconds, it.channels > 1 ? "STEREO" : "MONO");
      fonts_.draw(c, Face::Mono, theme::kTiny, pv.x, pv.bottom() + 9, it.info.empty() ? std::string(buf) : it.info, theme::text2);
    }
    if (it.file && (it.tooLong || it.unreadable)) {  // v0.99.8, v0.99.9
      fonts_.draw(c, Face::Text, theme::kTiny, pv.x, pv.bottom() + 19,
                  fitText(fonts_, Face::Text, theme::kTiny, tr(it.tooLong ? "picker.too_long_short" : "picker.unreadable"), pv.w), theme::accent);
    } else if (kind_ == Kind::Sample && it.file) {
      const auto p = pitches_.find(it.source);
      std::string t;
      if (p == pitches_.end())
        t = tr("picker.pitch_wait");
      else if (p->second.ok) {
        std::snprintf(buf, sizeof buf, "%.0f Hz", p->second.hz);
        t = trf("picker.pitch", {noteName(p->second.note), buf});
      } else {
        t = tr("picker.pitch_none");
      }
      fonts_.draw(c, Face::Text, theme::kTiny, pv.x, pv.bottom() + 19, fitText(fonts_, Face::Text, theme::kTiny, t, pv.w), theme::text3);
    }
  }
  int hx = r.x + 160;
  const int hy = r.bottom() - 4;
  hx += fonts_.draw(c, Face::MonoBold, theme::kTiny, hx, hy, "SPACE", theme::text2) + 3;
  hx += fonts_.draw(c, Face::Text, theme::kTiny, hx, hy, tr("smp.listen"), theme::text3) + 6;
  hx += fonts_.draw(c, Face::MonoBold, theme::kTiny, hx, hy, "ENTER", theme::text2) + 3;
  fonts_.draw(c, Face::Text, theme::kTiny, hx, hy, tr("picker.take"), theme::text3);
  if (multi_) {
    const std::string m = marked_.empty() ? tr("picker.mark_hint") : trf("picker.marked", {std::to_string(marked_.size())});
    fonts_.draw(c, Face::Text, theme::kTiny, r.x + 6, hy, fitText(fonts_, Face::Text, theme::kTiny, m, 150), marked_.empty() ? theme::text3 : color_);
  }
  if (!message_.empty()) drawToast(c, fonts_, message_, color_, kBody, kSoftTop - 5);
}

}  // namespace og::ui
