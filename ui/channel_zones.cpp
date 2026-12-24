// v0.98.8.1 (UI_SPEC 7.7, SPEC 19 #125): the Sampler's zone list (ZONES:
// ADD, DEL, FILE, SPLIT, PITCH; the mockup 10_sampler_zones) and the
// "choose material" picker for the zones, a Granular's SAMPLE and a WT's
// TABLE: which slot a choice goes to.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "channel.h"
#include "core/params.h"
#include "i18n.h"
#include "material.h"
#include "modes/mode.h"
#include "pitch.h"
#include "tapeset.h"

namespace og::ui {

namespace {

Color channelColor(int ch) { return ch == 0 ? theme::chA : ch == 1 ? theme::chB : theme::chC; }
const og::ParamLayout& layoutOf(const og::ChannelPatch& cp) { return *og::modeOps(cp.mode).layout; }
int findParam(const og::ChannelPatch& cp, const char* key) { return layoutOf(cp).find(key); }
const char kChannelLetter[] = {'A', 'B', 'C'};

std::string stemOf(const std::string& source) { return std::filesystem::path(og::sourceFile(source)).stem().string(); }

bool usesGroup(const og::ChannelPatch& cp) {
  return cp.enabled && (cp.mode == og::SynthMode::Sampler || cp.mode == og::SynthMode::Tape);
}

std::string pitchText(const og::PitchResult& r) {
  char buf[48];
  std::snprintf(buf, sizeof buf, "%s · FINE %+.0f ct (%.0f Hz)", noteName(r.note).c_str(), static_cast<double>(-r.cents), r.hz);
  return buf;
}

}  // namespace

ChannelScreen::~ChannelScreen() = default;

std::string ChannelScreen::dataDir() const {
  return synth_ && !synth_->resourceDir().empty() ? synth_->resourceDir() : std::string(".");
}

void ChannelScreen::setSamples(const std::vector<std::pair<int, og::SampleSlot>>& slots,
                               const std::vector<std::pair<int, std::pair<int, float>>>& params) {
  if (synth_) {
    synth_->setSampleSlots(slots, params);
    return;
  }
  for (const auto& s : slots) local_.samples[static_cast<size_t>(s.first)] = s.second;
  for (const auto& p : params) {
    og::ChannelPatch& cp = local_.channels[static_cast<size_t>(p.first)];
    cp.params[static_cast<size_t>(p.second.first)] = layoutOf(cp).clampValue(p.second.first, p.second.second);
  }
}

// --- The picker ----------------------------------------------------------------

void ChannelScreen::openPicker(int ch, Pick what) {
  if (!picker_) picker_ = std::make_unique<MaterialPicker>(fonts_, synth_);
  pick_ = what;
  pickCh_ = ch;
  const og::Patch& p = patch();
  const og::ChannelPatch& cp = channel(ch);
  const std::string letter(1, kChannelLetter[std::clamp(ch, 0, 2)]);
  std::string title, current;
  MaterialPicker::Kind kind = MaterialPicker::Kind::Sample;
  bool multi = false;
  switch (what) {
    case Pick::AddZones:
      title = letter + " SAMP · ADD";
      multi = true;
      break;
    case Pick::ZoneFile: {
      const int i = zone(ch);
      if (i < 0) return;
      title = letter + " SAMP · ZONE " + std::to_string(std::clamp(zoneSel_[static_cast<size_t>(ch)], 0, 99) + 1);
      current = p.samples[static_cast<size_t>(i)].source.data();
      break;
    }
    case Pick::Granular: {
      const int n = static_cast<int>(std::lround(cp.param("sample")));
      title = letter + (cp.mode == og::SynthMode::Vocoder ? " VOC · SAMPLE " : " GRAN · SAMPLE ") + std::to_string(n);
      if (n >= 1 && n <= og::kNumSampleSlots) current = p.samples[static_cast<size_t>(n - 1)].source.data();
      break;
    }
    case Pick::Table: {
      const int t = static_cast<int>(std::lround(cp.param("table")));
      title = letter + " WT · TABLE " + std::to_string(t);
      if (t >= 1 && t <= og::kNumTableSlots) current = p.tables[static_cast<size_t>(t - 1)].source.data();
      kind = MaterialPicker::Kind::Table;
      break;
    }
    case Pick::None: return;
  }
  picker_->open(kind, title, current, multi, channelColor(ch));
}

void ChannelScreen::pickerResult(MaterialPicker::Result r) {
  if (r == MaterialPicker::Result::Chosen) {
    picked(pickCh_);
    pick_ = Pick::None;
  } else if (r == MaterialPicker::Result::Record) {
    recJump_ = true;  // pick_ stays: the take comes back to pickerTake()
  } else if (r == MaterialPicker::Result::Cancelled) {
    pick_ = Pick::None;
  }
}

void ChannelScreen::pickerTake(const std::string& source) {
  if (!picker_ || pick_ == Pick::None) return;
  picker_->reopen(source);
}

void ChannelScreen::space(int ch, double ms) {
  if (pickerOpen()) {
    picker_->space(ms);
    return;
  }
  if (ch < 0 || ch > 2) return;
  const State& s = st_[static_cast<size_t>(ch)];
  if (s.tapeChooser)
    previewTapeSet(ch);  // v0.98.8.3
  else if (s.autoList || (s.zoneList && s.page == 0))
    previewList(ch);  // v0.98.8.3.1
}

bool ChannelScreen::pickRow(int ch, const Row& r) {
  const og::ChannelPatch& cp = channel(ch);
  if (r.kind != Row::Param || !cp.enabled) return false;
  if ((cp.mode == og::SynthMode::Granular || cp.mode == og::SynthMode::Vocoder) && r.index == findParam(cp, "sample")) {
    openPicker(ch, Pick::Granular);  // v0.98.8.6.1 (review #6): the Vocoder's SAMPLE (SOURCE SAMPLE) too
    return true;
  }
  if (cp.mode == og::SynthMode::Wavetable && r.index == findParam(cp, "table")) {
    openPicker(ch, Pick::Table);
    return true;
  }
  return false;
}

void ChannelScreen::picked(int ch) {
  const std::vector<std::string> src = picker_->chosen();
  if (src.empty()) return;
  const og::Patch& p = patch();
  const og::ChannelPatch& cp = channel(ch);
  std::vector<bool> used(og::kNumSampleSlots, false);
  for (int i = 0; i < og::kNumSampleSlots; ++i) used[static_cast<size_t>(i)] = !p.samples[static_cast<size_t>(i)].empty();
  auto freeSlot = [&used]() {
    for (int i = 0; i < og::kNumSampleSlots; ++i)
      if (!used[static_cast<size_t>(i)]) {
        used[static_cast<size_t>(i)] = true;
        return i;
      }
    return -1;
  };
  switch (pick_) {
    case Pick::AddZones: {
      const int g = static_cast<int>(std::lround(cp.param("group")));
      std::vector<std::pair<int, og::SampleSlot>> add;
      og::PitchResult last;
      for (const std::string& s : src) {
        const int i = freeSlot();
        if (i < 0) {
          message_ = trf("ch.slots_full", {std::to_string(og::kNumSampleSlots)});
          break;
        }
        og::SampleSlot z;
        z.set(s.c_str());
        z.group = static_cast<uint8_t>(std::clamp(g, 0, og::kNumSampleGroups - 1));
        const int named = isTape(ch) ? og::noteFromName(std::filesystem::path(s).stem().string()) : -1;
        if (named >= 0) {  // v0.98.8.3: a tape named after its note ("C4.wav", "flute_043")
          last = og::PitchResult{};
          last.ok = true;
          last.note = named;
          z.root = static_cast<uint8_t>(named);
        } else {
          last = picker_->pitchOf(s);
          z.root = static_cast<uint8_t>(last.ok ? last.note : 60);
          z.fine = last.ok ? std::clamp(-last.cents, -100.0f, 100.0f) : 0.0f;
        }
        add.push_back({i, z});  // the whole keyboard: the nearest root plays (several: SPLIT below)
      }
      if (add.empty()) return;
      setSamples(add);
      // v0.99.9: one file with its own loop (an AIFF's) sets the loop.
      const bool fileLoop = add.size() == 1 && !isTape(ch) && synth_ && synth_->applyFileLoop(ch, src[0]);
      if (isTape(ch)) {  // v0.98.8.3: a tape set is always split by its roots
        splitTapes(ch);
        if (add.size() > 1) message_ = trf("ch.zones_added", {std::to_string(add.size())});
        else if (message_.empty()) message_ = trf("ch.zone_root", {noteName(add.back().second.root)});
      } else if (add.size() > 1) {
        splitZones(ch);
        message_ = trf("ch.zones_added", {std::to_string(add.size())});
      } else if (message_.empty()) {
        message_ = last.ok ? trf("ch.zone_root", {pitchText(last)}) : tr("ch.zone_root_none");
        if (fileLoop) message_ += "  " + tr("ch.file_loop");
      }
      const std::vector<int> z = zones(ch);
      for (size_t k = 0; k < z.size(); ++k)
        if (z[k] == add.back().first) zoneSel_[static_cast<size_t>(ch)] = static_cast<int>(k);
      break;
    }
    case Pick::ZoneFile: {
      const int i = zone(ch);
      if (i < 0) return;
      og::SampleSlot z = p.samples[static_cast<size_t>(i)];
      z.set(src[0].c_str());
      setSamples({{i, z}});
      message_ = trf("ch.zone_file", {stemOf(src[0])});
      if (synth_ && synth_->applyFileLoop(ch, src[0])) message_ += "  " + tr("ch.file_loop");  // v0.99.9
      break;
    }
    case Pick::Granular: {
      const int idx = findParam(cp, "sample");
      const int n = static_cast<int>(std::lround(cp.param("sample")));
      int slot = std::clamp(n, 1, og::kNumSampleSlots) - 1;
      // Another channel plays this slot (a Sampler / Tape group, another
      // Granular): the choice goes to a free slot, so their sound stays.
      bool shared = false;
      std::array<bool, og::kNumSampleGroups> groupUsed{};
      for (int c = 0; c < og::config::kNumChannels; ++c) {
        const og::ChannelPatch& o = p.channels[static_cast<size_t>(c)];
        if (usesGroup(o)) {
          const int g = std::clamp(static_cast<int>(std::lround(o.param("group"))), 0, og::kNumSampleGroups - 1);
          groupUsed[static_cast<size_t>(g)] = true;
          if (!p.samples[static_cast<size_t>(slot)].empty() && p.samples[static_cast<size_t>(slot)].group == g) shared = true;
        }
      }
      if (slotRead(slot, ch)) shared = true;  // another Granular / a Vocoder (v0.98.8.5.1) plays it
      if (shared) {
        slot = freeSlot();
        if (slot < 0) {
          message_ = trf("ch.slots_full", {std::to_string(og::kNumSampleSlots)});
          return;
        }
      }
      og::SampleSlot z;
      z.set(src[0].c_str());
      const og::PitchResult pr = picker_->pitchOf(src[0]);
      z.root = static_cast<uint8_t>(pr.ok ? pr.note : 60);
      int g = 0;  // a group no Sampler / Tape plays (the slot never joins their zones)
      while (g < og::kNumSampleGroups - 1 && groupUsed[static_cast<size_t>(g)]) ++g;
      z.group = static_cast<uint8_t>(g);
      std::vector<std::pair<int, std::pair<int, float>>> params{{ch, {idx, static_cast<float>(slot + 1)}}};
      const int srcParam = findParam(cp, "source");
      if (srcParam >= 0) params.push_back({ch, {srcParam, 0.0f}});  // SOURCE SAMPLE
      setSamples({{slot, z}}, params);
      message_ = trf("ch.gran_sample", {std::to_string(slot + 1), stemOf(src[0])});
      break;
    }
    case Pick::Table: {
      const int idx = findParam(cp, "table");
      const int t = static_cast<int>(std::lround(cp.param("table")));
      int slot = std::clamp(t, 1, og::kNumTableSlots) - 1;
      bool shared = false;
      for (int c = 0; c < og::config::kNumChannels; ++c) {
        const og::ChannelPatch& o = p.channels[static_cast<size_t>(c)];
        if (c != ch && o.enabled && o.mode == og::SynthMode::Wavetable && std::lround(o.param("table")) == slot + 1) shared = true;
      }
      if (shared) {
        slot = -1;
        for (int i = 0; i < og::kNumTableSlots && slot < 0; ++i)
          if (p.tables[static_cast<size_t>(i)].empty()) slot = i;
        if (slot < 0) {
          message_ = tr("ch.tables_full");
          return;
        }
      }
      og::TableSlot ts = shared ? og::TableSlot{} : p.tables[static_cast<size_t>(slot)];
      ts.set(src[0].c_str());
      if (synth_) {
        synth_->setTableSlot(slot, ts, ch, idx, static_cast<float>(slot + 1));
      } else {
        local_.tables[static_cast<size_t>(slot)] = ts;
        local_.channels[static_cast<size_t>(ch)].params[static_cast<size_t>(idx)] = static_cast<float>(slot + 1);
      }
      const std::string name = src[0].rfind("builtin:", 0) == 0 ? src[0].substr(8) : src[0].rfind("image:", 0) == 0 ? src[0] : stemOf(src[0]);
      message_ = trf("ch.wt_table", {std::to_string(slot + 1), name});
      break;
    }
    case Pick::None: break;
  }
}

// --- The zone list -------------------------------------------------------------

void ChannelScreen::openZoneList(int ch) {
  State& s = st_[static_cast<size_t>(ch)];
  s.zoneList = true;
  s.focus = Focus::Body;
  s.zoneDel = -1;
  const int n = static_cast<int>(zones(ch).size());
  zoneSel_[static_cast<size_t>(ch)] = std::clamp(zoneSel_[static_cast<size_t>(ch)], 0, std::max(0, n - 1));
}

void ChannelScreen::handleZoneList(int ch, const KeyAction& a) {
  State& s = st_[static_cast<size_t>(ch)];
  const bool press = a.type == KeyAction::Press;
  const Arrow ar = arrowOf(a.key);
  const int n = static_cast<int>(zones(ch).size());
  int& sel = zoneSel_[static_cast<size_t>(ch)];
  if (press && a.key == Key::Esc) {
    s.zoneList = false;
    jumpTo(ch, ZoneSelect, Row::Zone);
  } else if (ar == Arrow::Up || ar == Arrow::Down) {
    sel = std::clamp(sel + (ar == Arrow::Up ? -1 : 1), 0, std::max(0, n - 1));
    s.zoneDel = -1;
  } else if (press && a.key == Key::Enter && n > 0) {
    s.zoneList = false;  // the zone's rows (ROOT, KEYS, VEL, FINE, GAIN)
    jumpTo(ch, ZoneRoot, Row::Zone);
  } else if (press && a.key == Key::Del) {
    zoneListKey(ch, 1);
  }
}

void ChannelScreen::zoneListKey(int ch, int index) {
  State& s = st_[static_cast<size_t>(ch)];
  const int slot = zone(ch);
  if (index != 1) s.zoneDel = -1;
  switch (index) {
    case 0: openPicker(ch, Pick::AddZones); break;
    case 1:
      if (slot < 0) break;
      if (s.zoneDel != slot) {
        s.zoneDel = slot;
        message_ = trf("ch.zone_del_ask", {std::to_string(zoneSel_[static_cast<size_t>(ch)] + 1)});
      } else {
        s.zoneDel = -1;
        setSamples({{slot, og::SampleSlot{}}});
        zoneSel_[static_cast<size_t>(ch)] = std::max(0, zoneSel_[static_cast<size_t>(ch)] - 1);
        message_ = tr("ch.zone_deleted");
      }
      break;
    case 2:
      if (slot >= 0)
        openPicker(ch, Pick::ZoneFile);
      else
        message_ = tr("ch.group_empty");
      break;
    case 3: splitZones(ch); break;
    case 4: pitchZone(ch); break;
    default: break;
  }
}

void ChannelScreen::splitZones(int ch) {
  const std::vector<int> z = zones(ch);
  if (z.size() < 2) {
    message_ = tr("ch.split_one");
    return;
  }
  const og::Patch& p = patch();
  std::vector<int> roots;
  for (int i : z) roots.push_back(p.samples[static_cast<size_t>(i)].root);
  std::sort(roots.begin(), roots.end());
  roots.erase(std::unique(roots.begin(), roots.end()), roots.end());
  std::vector<std::pair<int, og::SampleSlot>> out;
  for (int i : z) {
    og::SampleSlot s = p.samples[static_cast<size_t>(i)];
    const size_t k = static_cast<size_t>(std::lower_bound(roots.begin(), roots.end(), static_cast<int>(s.root)) - roots.begin());
    s.lowKey = static_cast<uint8_t>(k == 0 ? 0 : (roots[k - 1] + roots[k]) / 2 + 1);
    s.highKey = static_cast<uint8_t>(k + 1 == roots.size() ? 127 : (roots[k] + roots[k + 1]) / 2);
    out.push_back({i, s});
  }
  setSamples(out);
  message_ = trf("ch.split_done", {std::to_string(z.size())});
}

void ChannelScreen::pitchZone(int ch) {
  const int i = zone(ch);
  if (i < 0) {
    message_ = tr("ch.group_empty");
    return;
  }
  og::SampleSlot z = patch().samples[static_cast<size_t>(i)];
  const std::string file = og::sourceFile(z.source.data());
  const og::PitchResult r = file.empty() ? og::PitchResult{} : og::detectPitchOfFile(dataDir() + "/" + file);
  if (!r.ok) {
    message_ = tr("ch.pitch_none");
    return;
  }
  z.root = static_cast<uint8_t>(r.note);
  z.fine = std::clamp(-r.cents, -100.0f, 100.0f);
  setSamples({{i, z}});
  message_ = trf("ch.zone_root", {pitchText(r)});
}

void ChannelScreen::drawZoneList(Canvas& c, int ch) {
  const Color col = channelColor(ch);
  const theme::Accent ac = theme::accentFor(col);
  const og::Patch& p = patch();
  State& s = st_[static_cast<size_t>(ch)];
  const std::vector<int> z = zones(ch);
  const int g = static_cast<int>(std::lround(channel(ch).param("group")));
  int used = 0;
  for (const og::SampleSlot& sl : p.samples) used += sl.empty() ? 0 : 1;
  const int x0 = 68, x1 = 312;
  const bool tape = isTape(ch);  // v0.98.8.3: the tape set's list (the mockup 11)
  char buf[64];
  std::snprintf(buf, sizeof buf, "TAPE SET %d", g + 1);
  const int tw = fonts_.draw(c, Face::MonoBold, theme::kSmall, x0 + 2, 27, tape ? std::string(buf) : std::string("ZONES"), col);
  if (tape) {
    const std::string name = p.groupName(g);
    std::snprintf(buf, sizeof buf, "· %s · %d tapes", name.empty() ? "--" : name.c_str(), static_cast<int>(z.size()));
    fonts_.draw(c, Face::Mono, theme::kTiny, x0 + 8 + tw, 27, fitText(fonts_, Face::Mono, theme::kTiny, buf, 110), theme::text3);
    std::error_code fe;
    if (!name.empty() && std::filesystem::exists(std::filesystem::path(dataDir()) / og::tapeSetRel(name), fe)) {
      const std::string rel = og::tapeSetRel(name);
      fonts_.draw(c, Face::Mono, theme::kTiny, x1 - 2 - fonts_.width(Face::Mono, theme::kTiny, rel), 27, fitText(fonts_, Face::Mono, theme::kTiny, rel, 100), theme::text3);
    }
  } else {
    std::snprintf(buf, sizeof buf, "· GROUP %d · %d / %d SLOTS", g + 1, used, og::kNumSampleSlots);
    fonts_.draw(c, Face::Mono, theme::kTiny, x0 + 8 + tw, 27, buf, theme::text3);
  }
  // The keyboard: every zone's range, the selected one lit.
  const Rect kb{x0 + 2, 31, 242, 9};
  c.fillRound(kb, 2, theme::surface);
  const int sel = std::clamp(zoneSel_[static_cast<size_t>(ch)], 0, std::max(0, static_cast<int>(z.size()) - 1));
  auto span = [&kb](int lo, int hi, int& a, int& b) {
    a = kb.x + 1 + lo * (kb.w - 2) / 128;
    b = kb.x + 1 + (hi + 1) * (kb.w - 2) / 128;
  };
  for (size_t k = 0; k < z.size(); ++k) {
    if (static_cast<int>(k) == sel) continue;
    const og::SampleSlot& sl = p.samples[static_cast<size_t>(z[k])];
    int a = 0, b = 0;
    span(sl.lowKey, sl.highKey, a, b);
    c.fillRect({a, kb.y + 2, std::max(1, b - a - 1), kb.h - 4}, ac.line);
    c.fillRect({kb.x + 1 + sl.root * (kb.w - 2) / 128, kb.y + 2, 1, kb.h - 4}, theme::text3);
  }
  if (!z.empty()) {
    const og::SampleSlot& sl = p.samples[static_cast<size_t>(z[static_cast<size_t>(sel)])];
    int a = 0, b = 0;
    span(sl.lowKey, sl.highKey, a, b);
    c.fillRect({a, kb.y + 1, std::max(1, b - a), kb.h - 2}, col, 0.45f);
    c.strokeRound({a, kb.y, std::max(2, b - a), kb.h}, 1, col);
    c.fillRect({kb.x + 1 + sl.root * (kb.w - 2) / 128, kb.y + 1, 1, kb.h - 2}, theme::text);
  }
  for (int o = 0; o <= 10; ++o) c.vline(kb.x + 1 + o * 12 * (kb.w - 2) / 128, kb.bottom(), kb.bottom() + 1, theme::line2);
  // The table.
  fonts_.draw(c, Face::Mono, theme::kTiny, x0 + 4, 52, "#", theme::text3);
  fonts_.draw(c, Face::Mono, theme::kTiny, x0 + 14, 52, "FILE", theme::text3);
  fonts_.draw(c, Face::Mono, theme::kTiny, x0 + 124, 52, "ROOT", theme::text3);
  fonts_.draw(c, Face::Mono, theme::kTiny, x0 + 156, 52, "KEYS", theme::text3);
  if (!tape) fonts_.draw(c, Face::Mono, theme::kTiny, x0 + 210, 52, "VEL", theme::text3);
  if (tape && s.tapeMove) fonts_.draw(c, Face::MonoBold, theme::kTiny, x0 + 210, 52, "MOVE ↑↓", col);
  const int kShown = tape ? 6 : 5;
  int top = std::clamp(s.zoneTop, 0, std::max(0, static_cast<int>(z.size()) - kShown));
  if (sel < top) top = sel;
  if (sel >= top + kShown) top = sel - kShown + 1;
  s.zoneTop = top;
  if (z.empty()) fonts_.draw(c, Face::Text, theme::kSmall, x0 + 4, 66, tr("ch.zones_empty"), theme::text3);
  const std::string dir = dataDir();
  for (int k = 0; k < kShown && top + k < static_cast<int>(z.size()); ++k) {
    const int slot = z[static_cast<size_t>(top + k)];
    const og::SampleSlot& sl = p.samples[static_cast<size_t>(slot)];
    const int y = 54 + k * 10;
    const bool on = top + k == sel;
    const Rect b{x0, y, x1 - x0, 10};
    if (on) {
      c.fillRound(b, 2, ac.bg);
      c.strokeRound(b, 2, s.zoneDel == slot ? theme::accent : col);
    }
    const std::string file = og::sourceFile(sl.source.data());
    std::error_code ec;
    const bool missing = !file.empty() && !std::filesystem::exists(std::filesystem::path(dir) / file, ec);
    const std::string name = std::filesystem::path(sl.source.data()).filename().string() + (missing ? " ?" : "");
    const bool playingIt = setPreview_ && setPreview_->playing(file);  // v0.98.8.3.1: SPACE
    if (playingIt)  // in place of the number
      fonts_.draw(c, Face::Text, theme::kTiny, x0 + 3, y + 8, "▶", col);
    else
      fonts_.draw(c, Face::Mono, theme::kTiny, x0 + 4, y + 8, std::to_string(top + k + 1), theme::text3);
    fonts_.draw(c, Face::Mono, theme::kSmall, x0 + 14, y + 8, fitText(fonts_, Face::Mono, theme::kSmall, name, 106),
                missing ? theme::accent : on ? theme::text : theme::text2);
    fonts_.draw(c, Face::MonoBold, theme::kSmall, x0 + 124, y + 8, noteName(sl.root), theme::text);
    std::snprintf(buf, sizeof buf, "%s-%s", noteName(sl.lowKey).c_str(), noteName(sl.highKey).c_str());
    fonts_.draw(c, Face::Mono, theme::kTiny, x0 + 156, y + 8, buf, theme::text2);
    if (!tape) {
      std::snprintf(buf, sizeof buf, "%d-%d", sl.lowVel, sl.highVel);
      fonts_.draw(c, Face::Mono, theme::kTiny, x0 + 210, y + 8, buf, theme::text2);
    } else if (on && s.tapeMove) {
      fonts_.draw(c, Face::MonoBold, theme::kSmall, x0 + 222, y + 8, "↑↓", col);
    }
  }
  if (static_cast<int>(z.size()) > kShown) {
    std::snprintf(buf, sizeof buf, "%d-%d / %d", top + 1, std::min(static_cast<int>(z.size()), top + kShown), static_cast<int>(z.size()));
    fonts_.draw(c, Face::Mono, theme::kTiny, x0 + 4, tape ? 124 : 112, buf, theme::text3);
  }
  if (tape) {
    fonts_.draw(c, Face::Text, theme::kTiny, x0 + 64, 124, tr("ch.tapes_help"), theme::text3);
  } else {
    fonts_.draw(c, Face::Text, theme::kTiny, x0 + 4, 116, tr("ch.zones_help1"), theme::text3);
    fonts_.draw(c, Face::Text, theme::kTiny, x0 + 4, 126, tr("ch.zones_help2"), theme::text3);
  }
}

}  // namespace og::ui
