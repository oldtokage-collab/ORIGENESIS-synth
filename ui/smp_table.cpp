// v0.98.8.4 (UI_SPEC 11.5, SPEC 6.3, SPEC 19 #129): SMP > TABLE. A
// Wavetable table from the sound open in EDIT (its S..E), cut at its pitch
// (app/table_maker): the pitch track over the waveform, the places the
// frames are cut, the frames made (on a worker thread, 300 ms after a
// change); LISTEN plays the table as a C4 sweeping its POSITION 0 -> 1;
// SAVE writes Tables/<name>.wav (CH > WT > TABLE chooses it); 1 WAVE writes
// one cycle at S as a user wave (PATCH > WAVES > WAV lists Tables/).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "i18n.h"
#include "smp.h"

namespace og::ui {

namespace {

constexpr int kX0 = 63, kX1 = 312;
constexpr Rect kWave{65, 29, 247, 36};
const int kFrameChoices[] = {1, 4, 8, 16, 32, 64};

std::vector<float> monoOf(const og::AudioData& a) {
  std::vector<float> m = a.samples.empty() ? std::vector<float>{} : a.samples[0];
  for (size_t c = 1; c < a.samples.size(); ++c)
    for (size_t i = 0; i < m.size() && i < a.samples[c].size(); ++i) m[i] += a.samples[c][i];
  if (a.samples.size() > 1)
    for (float& x : m) x /= static_cast<float>(a.samples.size());
  return m;
}

double noteHz(int note) { return 440.0 * std::pow(2.0, (note - 69) / 12.0); }

}  // namespace

std::string SmpScreen::tableKey() const {
  char buf[128];
  std::snprintf(buf, sizeof buf, "%u|%lld|%lld|%d|%d|%d|%d", ed_.version, static_cast<long long>(ed_.s), static_cast<long long>(ed_.e),
                tb_.params.frames, tb_.params.cycles, tb_.params.align ? 1 : 0, tb_.pitchNote);
  return buf;
}

void SmpScreen::tableChange(int dir, bool big) {
  og::TableMakeParams& p = tb_.params;
  switch (tb_.row) {
    case 0: {  // PITCH: AUTO <-> a note (from the one found)
      if (tb_.pitchNote < 0) {
        const int found = tb_.result.ok ? static_cast<int>(std::lround(69.0 + 12.0 * std::log2(tb_.result.hz / 440.0))) : 60;
        tb_.pitchNote = std::clamp(found + (dir > 0 ? 0 : 0), 24, 96);
      } else {
        tb_.pitchNote += dir * (big ? 12 : 1);
        if (tb_.pitchNote < 24 || tb_.pitchNote > 96) tb_.pitchNote = -1;  // past the ends: AUTO
      }
      break;
    }
    case 1: p.frames = std::clamp(p.frames + dir * (big ? 8 : 1), 1, og::kTableMaxFrames); break;
    case 3: p.cycles = std::clamp(p.cycles + dir, 1, 4); break;
    case 4: p.align = !p.align; break;
    default: break;  // RANGE: S / E on EDIT
  }
}

void SmpScreen::handleTableKeys(const KeyAction& a, double ms) {
  const bool press = a.type == KeyAction::Press;
  const Arrow ar = arrowOf(a.key);
  if (!ed_.work) {
    if (press && a.key == Key::Esc) body_ = false;
    return;
  }
  if (press && a.key == Key::Esc) {
    body_ = false;
  } else if (ar == Arrow::Up || ar == Arrow::Down) {
    tb_.row = std::clamp(tb_.row + (ar == Arrow::Up ? -1 : 1), 0, 4);
  } else if (ar == Arrow::Left || ar == Arrow::Right) {
    tableChange(ar == Arrow::Left ? -1 : 1, a.shift());
    tb_.changedMs = ms;
  } else if (press && a.key == Key::Enter) {
    listenTable(ms);
  }
}

void SmpScreen::tableSoftKey(int index, double ms) {
  if (!ed_.work) return;
  switch (index) {
    case 0: {  // FRAMES: 1, 4, 8, 16, 32, 64
      int i = 0;
      while (i < 5 && kFrameChoices[i] < tb_.params.frames) ++i;
      tb_.params.frames = kFrameChoices[(i + (kFrameChoices[i] == tb_.params.frames ? 1 : 0)) % 6];
      tb_.row = 1;
      tb_.changedMs = ms;
      break;
    }
    case 1:  // PITCH
      tb_.row = 0;
      tb_.pitchNote = tb_.pitchNote < 0 && tb_.result.ok ? static_cast<int>(std::lround(69.0 + 12.0 * std::log2(tb_.result.hz / 440.0)))
                                                          : -1;
      tb_.changedMs = ms;
      break;
    case 2: listenTable(ms); break;
    case 3:  // SAVE
      if (!tb_.result.ok || tb_.resultKey != tableKey()) {
        say(tr(tableJob_.running() ? "smp.table_making" : tb_.result.error == "unpitched" ? "smp.table_unpitched" : "smp.table_making"), ms);
        break;
      }
      textFor_ = 3;
      text_.begin(std::filesystem::path(ed_.rel).stem().string() + "_wt", 24);
      break;
    case 4: {  // 1 WAVE: one cycle at S
      og::TableMakeParams p = tb_.params;
      p.hz = tb_.pitchNote >= 0 ? noteHz(tb_.pitchNote) : 0.0;
      // v0.98.8.5: the shared one-channel sound (a quarter of a second is read)
      const std::vector<float>& m = tb_.mono ? *tb_.mono : ed_.work->samples[0];
      // v0.98.8.5.1 (review #7): the cycle at S (from S to the sound's end, not E)
      tb_.wave = og::makeSingleWave(m, ed_.work->sampleRate, static_cast<size_t>(ed_.s), m.size(), p);
      if (!tb_.wave.ok) {
        say(tr(tb_.wave.error == "unpitched" ? "smp.table_unpitched" : "smp.table_short"), ms);
        break;
      }
      textFor_ = 4;
      text_.begin(std::filesystem::path(ed_.rel).stem().string() + "_wave", 24);
      break;
    }
    default: break;
  }
}

SoftKeys SmpScreen::tableSoftKeys() const {
  SoftKeys k{};
  if (!ed_.work) return k;
  auto set = [&k](int i, const char* label, bool on = false) {
    k[static_cast<size_t>(i)].label = label;
    k[static_cast<size_t>(i)].on = on;
  };
  set(0, "FRAMES");
  set(1, "PITCH", tb_.pitchNote >= 0);
  set(2, "LISTEN", preview_.playing("table"));
  set(3, "SAVE");
  set(4, "1 WAVE");
  return k;
}

void SmpScreen::saveTableAs(const std::string& name, bool wave) {
  if (saveBusy()) return;  // v0.99.29 (S1)
  if (!og::validMaterialName(name)) {
    say(tr("smp.name_bad"), now_);
    return;
  }
  const std::string rel = "Tables/" + name + ".wav";
  const std::filesystem::path path = std::filesystem::path(dataDir()) / rel;
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  if (!og::materialNameClash(dataDir(), rel).empty()) {  // v0.98.8.5.1: in any letters' case (review #12)
    say(trf("smp.exists", {name + ".wav"}), now_);
    return;
  }
  auto table = std::make_shared<const og::TableMakeResult>(wave ? tb_.wave : tb_.result);
  Synth::startSaveOn(
      synth_, [table, to = path.string()](std::string& e) { return og::saveTable(to, *table, &e); },
      [this, rel, wave, count = tb_.result.count](bool ok, const std::string&) {
        if (!ok) {
          saveSaid(false, failedText("save.failed"));
          return;
        }
        listDirty_ = useDirty_ = true;
        saveSaid(true, wave ? trf("smp.wave_saved", {rel}) : trf("smp.table_saved", {rel, std::to_string(count)}), 4000.0);
      },
      &saveOwner_);
}

void SmpScreen::listenTable(double ms) {
  if (preview_.playing("table")) {
    preview_.stop();
    return;
  }
  if (!tb_.result.ok || tb_.resultKey != tableKey()) {
    say(tr(tb_.result.error == "unpitched" && !tableJob_.running() ? "smp.table_unpitched" : "smp.table_making"), ms);
    return;
  }
  // C4 for 2.5 s, the POSITION 0 -> 1 (frames and samples read linearly).
  const og::TableMakeResult& t = tb_.result;
  auto a = std::make_shared<og::AudioData>();
  a->channels = 1;
  a->sampleRate = 48000.0;
  a->samples.assign(1, std::vector<float>(static_cast<size_t>(2.5 * 48000.0)));
  std::vector<float>& out = a->samples[0];
  const double inc = 261.63 / 48000.0 * og::kTableFrameSize;
  double ph = 0.0;
  const size_t n = out.size(), fade = 960;
  for (size_t i = 0; i < n; ++i) {
    const double pos = static_cast<double>(i) / static_cast<double>(n - 1) * (t.count - 1);
    const int f0 = std::min(static_cast<int>(pos), t.count - 1), f1 = std::min(f0 + 1, t.count - 1);
    const double ff = pos - f0;
    const int s0 = static_cast<int>(ph), s1 = (s0 + 1) % og::kTableFrameSize;
    const double sf = ph - s0;
    auto at = [&](int f, int s) { return static_cast<double>(t.frames[static_cast<size_t>(f) * og::kTableFrameSize + static_cast<size_t>(s)]); };
    const double v0 = at(f0, s0) + (at(f0, s1) - at(f0, s0)) * sf, v1 = at(f1, s0) + (at(f1, s1) - at(f1, s0)) * sf;
    double v = (v0 + (v1 - v0) * ff) * 0.5;
    if (i < fade) v *= static_cast<double>(i) / fade;
    if (n - i < fade) v *= static_cast<double>(n - i) / fade;
    out[i] = static_cast<float>(v);
    ph += inc;
    if (ph >= og::kTableFrameSize) ph -= og::kTableFrameSize;
  }
  preview_.play(a, a->samples[0].data(), nullptr, static_cast<int64_t>(n), 48000.0, "table");
}

bool SmpScreen::updateTable(double ms) {
  bool dirty = false;
  if (!ed_.work) return false;
  if (!tb_.monoMade || tb_.monoVersion != ed_.version) {  // v0.98.8.5: once per sound
    tb_.monoMade = true;
    tb_.monoVersion = ed_.version;
    if (ed_.work->samples.size() == 1)
      tb_.mono = std::shared_ptr<const std::vector<float>>(ed_.work, &ed_.work->samples[0]);
    else
      tb_.mono = std::make_shared<const std::vector<float>>(monoOf(*ed_.work));
  }
  // The pitch track for the view (S..E of the sound).
  const std::string trackKey = std::to_string(ed_.version) + "|" + std::to_string(ed_.s) + "|" + std::to_string(ed_.e);
  std::vector<og::PitchFrame> tr;
  if (trackJob_.take(tr)) {
    tb_.track = std::move(tr);
    tb_.trackKey = trackJob_.key;
    dirty = true;
  }
  if (tb_.trackKey != trackKey && !trackJob_.running()) {
    auto mono = tb_.mono;
    const double rate = ed_.work->sampleRate;
    const size_t s = static_cast<size_t>(ed_.s), e = static_cast<size_t>(ed_.e);
    trackJob_.start(trackKey, [mono, rate, s, e] { return og::pitchTrack(*mono, rate, s, e, 512); });
  }
  // The table, 300 ms after the last change.
  og::TableMakeResult r;
  if (tableJob_.take(r)) {
    tb_.result = std::move(r);
    tb_.resultKey = tableJob_.key;
    dirty = true;
  }
  const std::string key = tableKey();
  // v0.98.8.5: AUTO waits for the view's pitch track of the same S..E and uses it.
  const bool trackReady = tb_.trackKey == trackKey && !trackJob_.running();
  if (tb_.resultKey != key && !tableJob_.running() && ms - tb_.changedMs > 300.0 && (tb_.pitchNote >= 0 || trackReady)) {
    auto mono = tb_.mono;
    const double rate = ed_.work->sampleRate;
    og::TableMakeParams p = tb_.params;
    p.hz = tb_.pitchNote >= 0 ? noteHz(tb_.pitchNote) : 0.0;
    const size_t s = static_cast<size_t>(ed_.s), e = static_cast<size_t>(ed_.e);
    auto track = std::make_shared<const std::vector<og::PitchFrame>>(tb_.track);
    tableJob_.start(key, [mono, rate, p, s, e, track] { return og::makeTable(*mono, rate, s, e, p, p.hz > 0.0 ? nullptr : track.get()); });
  }
  return dirty || tableJob_.running() || trackJob_.running();
}

void SmpScreen::drawTable(Canvas& c) {
  if (!ed_.work) {
    const Rect b{kX0, 22, kX1 - kX0, 30};
    c.fillRound(b, 3, theme::surface);
    fonts_.draw(c, Face::Text, theme::kSmall, b.x + 6, b.y + 13, tr("smp.table_none"), theme::text2);
    fonts_.draw(c, Face::Text, theme::kTiny, b.x + 6, b.y + 24, tr("smp.table_none2"), theme::text3);
    return;
  }
  const og::AudioData& w = *ed_.work;
  const int64_t n = static_cast<int64_t>(w.frames());
  const double rate = w.sampleRate > 0 ? w.sampleRate : 48000.0;
  const int tw = fonts_.draw(c, Face::Mono, theme::kTiny, kX0 + 2, 26,
                             fitText(fonts_, Face::Mono, theme::kTiny, std::filesystem::path(ed_.rel).filename().string(), 110), theme::text2);
  fonts_.draw(c, Face::Text, theme::kTiny, kX0 + 8 + tw, 26, tr("smp.table_to"), theme::text3);
  // The whole sound, S..E lit, the pitch over it, the frames' places.
  c.fillRound(kWave, 3, theme::accentBg2);
  c.strokeRound(kWave, 3, theme::accentLine);
  const Rect in{kWave.x + 2, kWave.y + 2, kWave.w - 4, kWave.h - 4};
  const int mid = in.y + in.h / 2;
  auto xOf = [&](double f) { return in.x + static_cast<int>(f * in.w / std::max<int64_t>(1, n)); };
  for (int x = 0; x < in.w; ++x) {
    const int64_t a = n * x / in.w, b = std::max(a + 1, n * (x + 1) / in.w);
    float m = 0.0f;
    for (const std::vector<float>& ch : w.samples)
      for (int64_t i = a; i < b && i < n; i += 4) m = std::max(m, std::fabs(ch[static_cast<size_t>(i)]));
    const int h = static_cast<int>(std::min(1.0f, m) * static_cast<float>(in.h / 2 - 1) + 0.5f);
    const bool inside = a >= ed_.s && a < ed_.e;
    c.vline(in.x + x, mid - h, mid + h, inside ? theme::accent : theme::accentLine);
  }
  float lx = -1.0f, ly = 0.0f;
  for (const og::PitchFrame& f : tb_.track) {  // 50 .. 1000 Hz, low at the bottom
    if (f.period <= 0.0) {
      lx = -1.0f;
      continue;
    }
    const double hz = rate / f.period;
    const float x = static_cast<float>(xOf(static_cast<double>(f.at) + 512.0));
    const float y = static_cast<float>(in.bottom() - 3) -
                    static_cast<float>((std::log2(hz / 50.0) / std::log2(20.0)) * (in.h - 6));
    if (lx >= 0.0f && x - lx < 6.0f) c.line(lx, ly, x, y, theme::arp);
    lx = x;
    ly = y;
  }
  if (tb_.resultKey == tableKey())
    for (size_t pl : tb_.result.places) c.vline(xOf(static_cast<double>(pl)), kWave.bottom() - 6, kWave.bottom() - 2, theme::text);
  c.vline(xOf(static_cast<double>(ed_.s)), kWave.y + 1, kWave.bottom() - 2, theme::chB);
  c.vline(xOf(static_cast<double>(ed_.e)), kWave.y + 1, kWave.bottom() - 2, theme::text);
  fonts_.draw(c, Face::MonoBold, theme::kTiny, in.x + 4, kWave.y + 9, "PITCH", theme::arp);
  // The rows.
  char buf[64];
  const int sel = body_ ? tb_.row : -1;
  if (tb_.pitchNote >= 0) {
    std::snprintf(buf, sizeof buf, "%s %.0f Hz", noteName(tb_.pitchNote).c_str(), noteHz(tb_.pitchNote));
  } else if (tb_.result.ok && tb_.resultKey == tableKey()) {
    const int note = static_cast<int>(std::lround(69.0 + 12.0 * std::log2(tb_.result.hz / 440.0)));
    std::snprintf(buf, sizeof buf, "AUTO %.0f Hz %s", tb_.result.hz, noteName(note).c_str());
  } else {
    std::snprintf(buf, sizeof buf, "AUTO …");
  }
  drawRow(c, kX0, 206, 68, "PITCH", buf, sel == 0, false, tb_.pitchNote >= 0 ? theme::arp : 0);
  drawRow(c, kX0, 206, 78, "FRAMES", std::to_string(tb_.params.frames), sel == 1);
  std::snprintf(buf, sizeof buf, "S-E %.2f-%.2f s", ed_.s / rate, ed_.e / rate);
  drawRow(c, kX0, 206, 88, "RANGE", buf, sel == 2, sel == 2);
  std::snprintf(buf, sizeof buf, tb_.params.cycles > 1 ? "%d (AVERAGE)" : "%d", tb_.params.cycles);
  drawRow(c, kX0, 206, 98, "CYCLES", buf, sel == 3);
  drawRow(c, kX0, 206, 108, "ALIGN", tb_.params.align ? "PHASE" : "OFF", sel == 4);
  fonts_.draw(c, Face::Text, theme::kTiny, kX0 + 4, 127,
              tr(sel == 2 ? "smp.table_range_hint" : "smp.table_hint"), theme::text3);
  // The frames made: a stack (up to 8 of them), the first one in front, bright.
  const Rect p{210, 68, 102, 64};
  c.fillRound(p, 3, theme::surface);
  c.strokeRound(p, 3, theme::line2);
  if (tableJob_.running() || tb_.resultKey != tableKey()) {
    fonts_.draw(c, Face::Text, theme::kTiny, p.x + 6, p.y + 34, tr("smp.table_making"), theme::text3);
  } else if (!tb_.result.ok) {
    int y = p.y + 14;
    for (const std::string& l : wrapText(fonts_, Face::Text, theme::kTiny, tr(tb_.result.error == "unpitched" ? "smp.table_unpitched" : "smp.table_short"),
                                         p.w - 10, 5)) {
      fonts_.draw(c, Face::Text, theme::kTiny, p.x + 5, y, l, theme::accent);
      y += 10;
    }
  } else {
    const og::TableMakeResult& t = tb_.result;
    const int shown = std::min(8, t.count);
    for (int k = shown - 1; k >= 0; --k) {
      const int f = shown == 1 ? 0 : k * (t.count - 1) / (shown - 1);
      const float ox = p.x + 6 + k * 3.0f, oy = p.y + 46 - k * 4.5f;
      const Color col = k == 0 ? theme::text : theme::accent;
      float px = 0.0f, py = 0.0f;
      for (int i = 0; i <= 60; ++i) {
        const float v = t.frames[static_cast<size_t>(f) * og::kTableFrameSize + static_cast<size_t>(i * (og::kTableFrameSize - 1) / 60)];
        const float x = ox + i * 64.0f / 60.0f, y = oy - v * 9.0f;
        if (i) c.line(px, py, x, y, col, k == 0 ? 1.0f : 0.55f);
        px = x;
        py = y;
      }
    }
    std::snprintf(buf, sizeof buf, "%d FRAMES", t.count);
    fonts_.draw(c, Face::Mono, theme::kTiny, p.x + 4, p.bottom() - 3, buf, theme::text3);
  }
}

}  // namespace og::ui
