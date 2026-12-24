// v0.98.8.2 (UI_SPEC 11.5, SPEC 8.2, SPEC 19 #126): SMP > EDIT. The sound
// of a file in memory, the S / E marks and the zoom, the eight processes on
// S..E computed on a worker thread (LISTEN plays the result, APPLY takes it
// as the new sound; they pile up), SAVE writes a new file next to the
// original (non-destructive), DEL twice reads the original again.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "i18n.h"
#include "smp.h"

namespace og::ui {

namespace {

constexpr int kX0 = 63, kX1 = 312;
constexpr Rect kWave{65, 29, 247, 46};
const char* const kKindNames[] = {"TRIM", "NORMALIZE", "FADE", "REVERSE", "GAIN", "PITCH", "STRETCH", "CRUSH"};
const char* const kKindShort[] = {"TRIM", "NORM", "FADE", "REV", "GAIN", "PITCH", "STRCH", "CRUSH"};
constexpr int kKinds = static_cast<int>(og::EditKind::kCount);

int paramCount(int kind) {
  switch (static_cast<og::EditKind>(kind)) {
    case og::EditKind::Trim:
    case og::EditKind::Reverse: return 0;
    case og::EditKind::Fade:
    case og::EditKind::Crush: return 2;
    default: return 1;
  }
}

std::string stemOf(const std::string& rel) { return std::filesystem::path(rel).stem().string(); }

// "REC_005_e2" -> "REC_005": the new files of an edit are named after the first.
std::string baseStem(std::string stem) {
  const size_t u = stem.rfind("_e");
  if (u != std::string::npos && u + 2 < stem.size() && stem.find_first_not_of("0123456789", u + 2) == std::string::npos)
    stem.resize(u);
  return stem;
}


std::string secText(double s) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "%.2f", s);
  return buf;
}

}  // namespace

// The name EDIT's SAVE gives (v0.98.8.6.1: declared in smp.h for the tests).
std::string nextEditRel(const std::string& dataDir, const std::string& rel) {
  const std::string folder = rel.substr(0, rel.rfind('/') + 1);  // v0.98.8.6.1 (review #3): Tapes/<folder>/ too
  const std::string base = baseStem(stemOf(rel));
  std::error_code ec;
  for (int k = 1; k < 1000; ++k) {
    const std::string r = folder + base + "_e" + std::to_string(k) + ".wav";
    (void)ec;
    if (og::materialNameClash(dataDir, r).empty()) return r;  // v0.98.8.5.1: in any letters' case
  }
  return folder + base + "_e999.wav";
}

int64_t SmpScreen::viewLength() const {
  const int64_t n = ed_.work ? static_cast<int64_t>(ed_.work->frames()) : 0;
  return std::max<int64_t>(1, n >> ed_.zoom);
}

int SmpScreen::editRows() const { return 1 + paramCount(ed_.kind); }

std::string SmpScreen::editKey() const {
  const og::EditParams& p = ed_.params;
  char buf[160];
  std::snprintf(buf, sizeof buf, "%u|%d|%lld|%lld|%g|%g|%g|%g|%g|%g|%d|%d", ed_.version, ed_.kind, static_cast<long long>(ed_.s),
                static_cast<long long>(ed_.e), p.peakDb, p.fadeInMs, p.fadeOutMs, p.gainDb, p.semitones, p.factor, p.bits, p.down);
  return buf;
}

void SmpScreen::openEdit(const std::string& rel, double ms) {
  now_ = ms;
  if (editJob_.running()) return;
  preview_.stop();
  if (!preview_.playing()) {  // one file in memory: FILES' waveform goes
    loaded_ = Loaded{};
    loadedRel_.clear();
  }
  og::WavInfo info;
  const std::string path = dataDir() + "/" + rel;
  if (!og::readWavInfo(path, info)) {
    say(tr("smp.unreadable"), ms);
    return;
  }
  if (static_cast<size_t>(info.frames) * static_cast<size_t>(std::clamp(info.channels, 1, 2)) > kEditMaxFloats) {  // two are read
    say(tr("smp.edit_too_long"), ms);
    return;
  }
  og::WavData d;
  if (!og::readWav(path, d) || d.samples.empty()) {
    say(tr("smp.unreadable"), ms);
    return;
  }
  auto a = std::make_shared<og::AudioData>();
  a->channels = static_cast<int>(d.samples.size());
  a->sampleRate = d.sampleRate;
  a->samples = std::move(d.samples);
  const og::EditParams keep = ed_.params;
  const int kind = ed_.kind;
  ed_ = EditState{};
  tb_.mono.reset();  // v0.98.8.5: TABLE's one-channel sound of the file before (made again for this one)
  tb_.monoMade = false;
  ed_.params = keep;  // the values chosen last stay
  ed_.kind = kind;
  ed_.rel = rel;
  ed_.work = a;
  // v0.98.8.5.1: never the number of a sound opened before (TABLE told a file
  // of the same length from the one before by this number and S / E only).
  ed_.version = ++editVersions_;
  ed_.e = static_cast<int64_t>(a->frames());
  page_ = Edit;
  body_ = true;
}

void SmpScreen::editChange(int dir, bool big) {
  og::EditParams& p = ed_.params;
  if (ed_.row == 0) {
    ed_.kind = (ed_.kind + dir + kKinds) % kKinds;
    return;
  }
  const bool second = ed_.row == 2;
  switch (static_cast<og::EditKind>(ed_.kind)) {
    case og::EditKind::Normalize: p.peakDb = std::clamp(p.peakDb + dir * (big ? 3.0 : 0.5), -24.0, 0.0); break;
    case og::EditKind::Fade:
      (second ? p.fadeOutMs : p.fadeInMs) = std::clamp((second ? p.fadeOutMs : p.fadeInMs) + dir * (big ? 100.0 : 10.0), 0.0, 5000.0);
      break;
    case og::EditKind::Gain: p.gainDb = std::clamp(p.gainDb + dir * (big ? 6.0 : 0.5), -24.0, 24.0); break;
    case og::EditKind::Pitch: p.semitones = std::clamp(p.semitones + dir * (big ? 12.0 : 1.0), -24.0, 24.0); break;
    case og::EditKind::Stretch: p.factor = std::clamp(std::round((p.factor + dir * (big ? 0.25 : 0.05)) * 100.0) / 100.0, 0.25, 4.0); break;
    case og::EditKind::Crush:
      if (second)
        p.down = std::clamp(p.down + dir * (big ? 4 : 1), 1, 32);
      else
        p.bits = std::clamp(p.bits + dir * (big ? 4 : 1), 1, 16);
      break;
    default: break;
  }
}

void SmpScreen::runEdit(int then, double ms) {
  if (!ed_.work || editJob_.running()) return;
  if (ed_.e - ed_.s < 2) {
    say(tr("smp.edit_empty"), ms);
    return;
  }
  const std::string key = editKey();
  if (ed_.result && ed_.resultKey == key) {  // computed already
    editThen_ = then;
    editResult(ed_.result, ms);
    return;
  }
  const og::EditKind kind = static_cast<og::EditKind>(ed_.kind);
  const size_t len = og::editLength(static_cast<size_t>(ed_.e - ed_.s), kind, ed_.params);
  if (len * ed_.work->samples.size() > kEditMaxFloats) {
    say(tr("smp.edit_too_long"), ms);
    return;
  }
  preview_.stop();
  ed_.result.reset();  // the old result goes before the new one is made (memory)
  editThen_ = then;
  editProgress_->store(0.0f);
  editCancel_->store(false);
  ed_.jobStartMs = ms;
  auto work = ed_.work;
  const og::EditParams p = ed_.params;
  const size_t s = static_cast<size_t>(ed_.s), e = static_cast<size_t>(ed_.e);
  auto progress = editProgress_;
  auto cancel = editCancel_;
  editJob_.start(key, [work, kind, p, s, e, progress, cancel] {
    og::AudioData r = og::editSample(*work, kind, p, s, e, [progress, cancel](double f) {
      progress->store(static_cast<float>(f));
      return !cancel->load();
    });
    if (cancel->load() || r.samples.empty()) return std::shared_ptr<og::AudioData>();
    return std::make_shared<og::AudioData>(std::move(r));
  });
}

void SmpScreen::editResult(const std::shared_ptr<og::AudioData>& r, double ms) {
  const int then = editThen_;
  editThen_ = 0;
  if (!r) {
    say(tr("smp.edit_cancelled"), ms);
    return;
  }
  ed_.result = r;
  if (then == 1) {
    const og::AudioData& a = *r;
    if (a.frames() >= 2)
      preview_.play(r, a.samples[0].data(), a.samples.size() > 1 ? a.samples[1].data() : nullptr, static_cast<int64_t>(a.frames()),
                    a.sampleRate, "result");
  } else if (then == 2) {
    applyResult(ms);
  }
}

void SmpScreen::applyResult(double ms) {
  if (!ed_.result) return;
  preview_.stop();
  ed_.work = ed_.result;
  ed_.result.reset();
  ed_.resultKey.clear();
  ed_.version = ++editVersions_;
  ed_.applied.push_back(kKindShort[ed_.kind]);
  ed_.s = 0;
  ed_.e = static_cast<int64_t>(ed_.work->frames());
  ed_.zoom = 0;
  ed_.viewStart = 0;
  ed_.marker = -1;
  say(trf("smp.edit_applied", {kKindNames[ed_.kind]}), ms, 1500.0);
}

void SmpScreen::saveEdit(double ms) {
  if (!ed_.work || ed_.work->frames() == 0) return;
  if (saveBusy()) return;  // v0.99.29 (S1)
  now_ = ms;
  const std::string rel = nextEditRel(dataDir(), ed_.rel);
  const uint64_t version = ed_.version;
  Synth::startSaveOn(
      synth_, [work = ed_.work, path = dataDir() + "/" + rel](std::string& e) { return og::saveSampleWav(path, *work, &e); },
      [this, rel, version](bool ok, const std::string&) {
        if (!ok) {
          saveSaid(false, failedText("save.failed"));
          return;
        }
        if (ed_.work && ed_.version == version) {  // still what was saved (nothing applied meanwhile)
          ed_.rel = rel;  // REVERT reads this one now
          ed_.applied.clear();
        }
        listDirty_ = true;
        useDirty_ = true;
        saveSaid(true, trf("smp.saved", {rel}));
      },
      &saveOwner_);
}

void SmpScreen::handleEditKeys(const KeyAction& a, double ms) {
  const bool press = a.type == KeyAction::Press;
  if (editJob_.running()) return;  // only CANCEL while a process runs
  if (!ed_.work) {
    if (press && a.key == Key::Esc) body_ = false;
    return;
  }
  const Arrow ar = arrowOf(a.key);
  if (a.key != Key::Del) ed_.revertAsk = false;
  if (press && a.key == Key::Esc) {
    if (ed_.marker >= 0)
      ed_.marker = -1;
    else
      body_ = false;
  } else if (ar == Arrow::Up || ar == Arrow::Down) {
    ed_.marker = -1;
    ed_.row = std::clamp(ed_.row + (ar == Arrow::Up ? -1 : 1), 0, editRows() - 1);
  } else if (ar == Arrow::Left || ar == Arrow::Right) {
    const int dir = ar == Arrow::Left ? -1 : 1;
    if (ed_.marker >= 0) {
      const int64_t n = static_cast<int64_t>(ed_.work->frames());
      const int64_t step = std::max<int64_t>(1, viewLength() / 200) * (a.shift() ? 10 : 1);
      if (ed_.marker == 0)
        ed_.s = std::clamp<int64_t>(ed_.s + dir * step, 0, ed_.e - 1);
      else
        ed_.e = std::clamp<int64_t>(ed_.e + dir * step, ed_.s + 1, n);
      const int64_t m = ed_.marker == 0 ? ed_.s : ed_.e, len = viewLength();  // keep the mark in view
      if (m < ed_.viewStart) ed_.viewStart = m;
      if (m > ed_.viewStart + len) ed_.viewStart = m - len;
      ed_.viewStart = std::clamp<int64_t>(ed_.viewStart, 0, std::max<int64_t>(0, n - len));
    } else {
      editChange(dir, a.shift());
      ed_.row = std::clamp(ed_.row, 0, editRows() - 1);
    }
  } else if (press && a.key == Key::Enter) {
    runEdit(1, ms);  // LISTEN
  } else if (press && a.key == Key::Del) {
    if (!ed_.revertAsk) {
      ed_.revertAsk = true;
      say(tr("smp.edit_revert_ask"), ms);
    } else {
      const std::string rel = ed_.rel;
      std::error_code ec;
      if (!std::filesystem::exists(std::filesystem::path(dataDir()) / rel, ec)) {
        ed_.revertAsk = false;
        say(tr("smp.edit_gone"), ms);  // v0.98.8.5.1 (review #8): deleted in FILES; the sound here stays
        return;
      }
      openEdit(rel, ms);
      say(tr("smp.edit_reverted"), ms);
    }
  }
}

void SmpScreen::editSoftKey(int index, double ms) {
  if (editJob_.running()) {
    if (index == 4) editCancel_->store(true);
    return;
  }
  if (!ed_.work) return;
  ed_.revertAsk = false;
  switch (index) {
    case 0: ed_.marker = ed_.marker == 0 ? 1 : 0; break;  // S, E, S ...
    case 1: {  // ZOOM x1 .. x16, round the mark in use (S at first)
      const int64_t n = static_cast<int64_t>(ed_.work->frames());
      ed_.zoom = (ed_.zoom + 1) % 5;
      const int64_t centre = ed_.marker == 1 ? ed_.e : ed_.s;
      ed_.viewStart = std::clamp<int64_t>(centre - viewLength() / 2, 0, std::max<int64_t>(0, n - viewLength()));
      break;
    }
    case 2:
      if (preview_.playing("result"))
        preview_.stop();
      else
        runEdit(1, ms);
      break;
    case 3: runEdit(2, ms); break;
    case 4: saveEdit(ms); break;
    default: break;
  }
}

SoftKeys SmpScreen::editSoftKeys() const {
  SoftKeys k{};
  auto set = [&k](int i, const char* label, bool on = false) {
    k[static_cast<size_t>(i)].label = label;
    k[static_cast<size_t>(i)].on = on;
  };
  if (editJob_.running()) {
    set(4, "CANCEL", true);
    return k;
  }
  if (!ed_.work) return k;
  set(0, ed_.marker == 1 ? "E" : ed_.marker == 0 ? "S" : "S / E", ed_.marker >= 0);
  set(1, "ZOOM");
  set(2, "LISTEN", preview_.playing("result"));
  set(3, "APPLY");
  set(4, "SAVE");
  return k;
}

bool SmpScreen::updateEdit(double ms) {
  std::shared_ptr<og::AudioData> r;
  if (editJob_.take(r)) {
    if (editJob_.key == editKey()) ed_.resultKey = editJob_.key;
    editResult(r, ms);
    return true;
  }
  return editJob_.running();  // the progress
}

void SmpScreen::drawEdit(Canvas& c) {
  if (!ed_.work) {
    const Rect b{kX0, 22, kX1 - kX0, 30};
    c.fillRound(b, 3, theme::surface);
    fonts_.draw(c, Face::Text, theme::kSmall, b.x + 6, b.y + 13, tr("smp.edit_none"), theme::text2);
    fonts_.draw(c, Face::Text, theme::kTiny, b.x + 6, b.y + 24, tr("smp.edit_none2"), theme::text3);
    return;
  }
  const og::AudioData& w = *ed_.work;
  const int64_t n = static_cast<int64_t>(w.frames());
  const double rate = w.sampleRate > 0 ? w.sampleRate : 48000.0;
  char buf[96];
  std::snprintf(buf, sizeof buf, "%s · %.1f s · %s", std::filesystem::path(ed_.rel).filename().string().c_str(), n / rate,
                w.samples.size() > 1 ? "STEREO" : "MONO");
  fonts_.draw(c, Face::Mono, theme::kTiny, kX0 + 2, 26, fitText(fonts_, Face::Mono, theme::kTiny, buf, 160), theme::text2);
  const int64_t len = viewLength(), v0 = ed_.viewStart, v1 = std::min(n, v0 + len);
  std::snprintf(buf, sizeof buf, "x%d  %s - %s s", 1 << ed_.zoom, secText(v0 / rate).c_str(), secText(v1 / rate).c_str());
  fonts_.draw(c, Face::Mono, theme::kTiny, kX1 - 2 - fonts_.width(Face::Mono, theme::kTiny, buf), 26, buf, theme::text3);
  // The waveform of the view (cached per version, zoom and place).
  c.fillRound(kWave, 3, theme::accentBg2);
  c.strokeRound(kWave, 3, theme::accentLine);
  const Rect in{kWave.x + 2, kWave.y + 2, kWave.w - 4, kWave.h - 4};
  const std::string pk = std::to_string(ed_.version) + "|" + std::to_string(v0) + "|" + std::to_string(v1);
  if (pk != ed_.peaksKey) {
    ed_.peaksKey = pk;
    ed_.peaks.assign(static_cast<size_t>(in.w), 0.0f);
    for (int x = 0; x < in.w; ++x) {
      const int64_t a = v0 + (v1 - v0) * x / in.w, b = std::max(a + 1, v0 + (v1 - v0) * (x + 1) / in.w);
      float m = 0.0f;
      for (const std::vector<float>& ch : w.samples)
        for (int64_t i = a; i < b && i < n; ++i) m = std::max(m, std::fabs(ch[static_cast<size_t>(i)]));
      ed_.peaks[static_cast<size_t>(x)] = std::min(1.0f, m);
    }
  }
  const int mid = in.y + in.h / 2;
  auto xOf = [&](int64_t f) { return in.x + static_cast<int>((f - v0) * in.w / std::max<int64_t>(1, v1 - v0)); };
  for (int x = 0; x < in.w; ++x) {
    const int h = static_cast<int>(ed_.peaks[static_cast<size_t>(x)] * static_cast<float>(in.h / 2 - 1) + 0.5f);
    c.vline(in.x + x, mid - h, mid + h, theme::accent);
  }
  const int sx = std::clamp(xOf(ed_.s), in.x, in.right()), ex = std::clamp(xOf(ed_.e), in.x, in.right());
  if (sx > in.x) c.fillRect({in.x, in.y, sx - in.x, in.h}, theme::bg, 0.65f);
  if (ex < in.right()) c.fillRect({ex, in.y, in.right() - ex, in.h}, theme::bg, 0.65f);
  if (ed_.s >= v0 && ed_.s <= v1) {
    c.vline(sx, kWave.y + 1, kWave.bottom() - 2, theme::chB);
    if (ed_.marker == 0) c.vline(sx + 1, kWave.y + 1, kWave.bottom() - 2, theme::chB);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, sx + 2, kWave.y + 9, "S", theme::chB);
  }
  if (ed_.e >= v0 && ed_.e <= v1) {
    c.vline(ex, kWave.y + 1, kWave.bottom() - 2, theme::text);
    if (ed_.marker == 1) c.vline(ex - 1, kWave.y + 1, kWave.bottom() - 2, theme::text);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, ex - 6, kWave.y + 9, "E", theme::text);
  }
  if (preview_.playing("work")) {
    const int64_t at = ed_.s + preview_.position();
    if (at >= v0 && at <= v1) c.vline(xOf(at), kWave.y + 1, kWave.bottom() - 2, theme::text);
  }
  // Where the view is.
  c.fillRect({kWave.x, 77, kWave.w, 2}, theme::line);
  c.fillRect({kWave.x + static_cast<int>(kWave.w * v0 / std::max<int64_t>(1, n)), 77,
              std::max(2, static_cast<int>(kWave.w * (v1 - v0) / std::max<int64_t>(1, n))), 2},
             theme::text3);
  // The process and its values.
  const int sel = body_ && ed_.marker < 0 ? ed_.row : -1;
  drawRow(c, kX0, 204, 82, "PROCESS", std::string("< ") + kKindNames[ed_.kind] + " >", sel == 0, false, theme::accentLight);
  const og::EditParams& p = ed_.params;
  int y = 92;
  auto value = [&](const char* label, const char* fmt, double v, int row) {
    std::snprintf(buf, sizeof buf, fmt, v);
    drawRow(c, kX0, 204, y, label, buf, sel == row);
    y += 10;
  };
  switch (static_cast<og::EditKind>(ed_.kind)) {
    case og::EditKind::Normalize: value("PEAK", "%.1f dB", p.peakDb, 1); break;
    case og::EditKind::Fade:
      value("FADE IN", "%.0f ms", p.fadeInMs, 1);
      value("FADE OUT", "%.0f ms", p.fadeOutMs, 2);
      break;
    case og::EditKind::Gain: value("GAIN", "%+.1f dB", p.gainDb, 1); break;
    case og::EditKind::Pitch: value("PITCH", "%+.0f st", p.semitones, 1); break;
    case og::EditKind::Stretch: value("FACTOR", "x%.2f", p.factor, 1); break;
    case og::EditKind::Crush:
      value("BITS", "%.0f", p.bits, 1);
      value("DOWN", "x%.0f", p.down, 2);
      break;
    default: break;
  }
  std::snprintf(buf, sizeof buf, "S-E %s-%s s", secText(ed_.s / rate).c_str(), secText(ed_.e / rate).c_str());
  drawRow(c, kX0, 204, y, "RANGE", buf, false, false, ed_.marker >= 0 ? theme::chB : 0);
  // What was applied, and the file SAVE makes.
  const Rect r{208, 82, 104, 30};
  c.fillRound(r, 2, theme::surface);
  std::string done;
  for (const std::string& s : ed_.applied) done += (done.empty() ? "" : " → ") + s;
  fonts_.draw(c, Face::Text, theme::kTiny, r.x + 4, r.y + 9,
              fitText(fonts_, Face::Text, theme::kTiny, done.empty() ? tr("smp.edit_nothing") : trf("smp.edit_done", {done}), r.w - 8),
              done.empty() ? theme::text3 : theme::arp);
  fonts_.draw(c, Face::Text, theme::kTiny, r.x + 4, r.y + 18, tr("smp.edit_save_to"), theme::text3);
  fonts_.draw(c, Face::MonoBold, theme::kTiny, r.x + 4, r.y + 27,
              fitText(fonts_, Face::MonoBold, theme::kTiny, std::filesystem::path(nextEditRel(dataDir(), ed_.rel)).filename().string(), r.w - 8),
              theme::text);
  // The eight processes.
  int x = kX0 + 1;
  for (int i = 0; i < kKinds; ++i) {
    const bool on = i == ed_.kind;
    const int wv = fonts_.width(Face::Mono, theme::kTiny, kKindShort[i]) + 4;
    if (on) c.fillRound({x, 124, wv, 9}, 2, theme::accent);
    fonts_.draw(c, on ? Face::MonoBold : Face::Mono, theme::kTiny, x + 2, 131, kKindShort[i], on ? theme::bg : theme::text3);
    x += wv + 2;
  }
  // A process running (the mockup 07): its progress, the sound goes on.
  if (editJob_.running() && now_ - ed_.jobStartMs > 150.0) {
    const Rect b{86, 50, 200, 40};
    c.glow(b, 4, theme::accent, 3, 0.4f);
    c.fillRound(b, 4, theme::surface);
    c.strokeRound(b, 4, theme::accent);
    fonts_.draw(c, Face::Text, theme::kSmall, b.x + 8, b.y + 13, trf("smp.edit_running", {kKindNames[ed_.kind]}), theme::text);
    const int pct = static_cast<int>(std::lround(std::clamp(editProgress_->load(), 0.0f, 1.0f) * 100.0f));
    std::snprintf(buf, sizeof buf, "%d %%", pct);
    fonts_.draw(c, Face::MonoBold, theme::kSmall, b.right() - 8 - fonts_.width(Face::MonoBold, theme::kSmall, buf), b.y + 13, buf,
                theme::accentLight);
    c.fillRound({b.x + 8, b.y + 19, b.w - 16, 5}, 2, theme::surface2);
    c.fillRound({b.x + 8, b.y + 19, (b.w - 16) * pct / 100, 5}, 2, theme::accent);
    fonts_.draw(c, Face::Text, theme::kTiny, b.x + 8, b.y + 34, tr("smp.edit_background"), theme::text3);
  }
}

}  // namespace og::ui
