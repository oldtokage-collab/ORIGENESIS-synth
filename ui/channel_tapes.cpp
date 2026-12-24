// v0.98.8.3 (UI_SPEC 7.8, SPEC 6.7, SPEC 19 #127): the Tape's tape sets.
// TAPESET opens the chooser (the mockup 12_tapeset_choose): this patch's
// groups 1 .. 4 and the sets saved in Tapes/ (LOAD copies one into the
// channel's group: the patch holds its own copy, #124 Q8). EDIT opens the
// tape set's list (the zone list of channel_zones.cpp, the mockup
// 11_tapeset_edit): ADD, DEL, MOVE, AUTO (a folder of WAVs by the notes in
// their names), SAVE (Tapes/<name>.json).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>

#include "channel.h"
#include "core/params.h"
#include "i18n.h"
#include "material.h"
#include "modes/mode.h"
#include "modes/vocoder.h"

namespace og::ui {

namespace {

Color channelColor(int ch) { return ch == 0 ? theme::chA : ch == 1 ? theme::chB : theme::chC; }
const og::ParamLayout& layoutOf(const og::ChannelPatch& cp) { return *og::modeOps(cp.mode).layout; }
int findParam(const og::ChannelPatch& cp, const char* key) { return layoutOf(cp).find(key); }

}  // namespace

bool ChannelScreen::isTape(int ch) const {
  const og::ChannelPatch& cp = channel(ch);
  return cp.enabled && cp.mode == og::SynthMode::Tape;
}

void ChannelScreen::setGroupName(int group, const std::string& name) {
  if (synth_)
    synth_->setGroupName(group, name);
  else
    local_.setGroupName(group, name.c_str());
}

void ChannelScreen::splitTapes(int ch) {
  const std::vector<int> z = zones(ch);
  if (z.empty()) return;
  std::vector<og::TapeEntry> t;
  for (int i : z) {
    og::TapeEntry e;
    e.root = patch().samples[static_cast<size_t>(i)].root;
    t.push_back(e);
  }
  og::splitTapeRanges(t);
  std::vector<std::pair<int, og::SampleSlot>> out;
  for (size_t k = 0; k < z.size(); ++k) {
    og::SampleSlot s = patch().samples[static_cast<size_t>(z[k])];
    s.lowKey = static_cast<uint8_t>(t[k].low);
    s.highKey = static_cast<uint8_t>(t[k].high);
    out.push_back({z[k], s});
  }
  setSamples(out);
}

bool ChannelScreen::slotRead(int slot, int exceptCh) const {
  for (int c = 0; c < og::config::kNumChannels; ++c) {
    if (c == exceptCh) continue;
    const og::ChannelPatch& o = patch().channels[static_cast<size_t>(c)];
    if (!o.enabled || std::lround(o.param("sample")) != slot + 1) continue;
    if (o.mode == og::SynthMode::Granular && std::lround(o.param("source")) == 0) return true;
    // v0.98.8.5.1 (Gemini's review #2): the Vocoder's SAMPLE source plays the slot too.
    if (o.mode == og::SynthMode::Vocoder && std::lround(o.param("source")) == og::vocoder::kSample) return true;
  }
  return false;
}

std::vector<int> ChannelScreen::idleGroups(int except) const {
  std::vector<int> out;
  for (int k = 0; k < og::kNumSampleGroups; ++k) {
    if (k == except) continue;
    bool played = false;
    for (int c = 0; c < og::config::kNumChannels; ++c) {
      const og::ChannelPatch& o = patch().channels[static_cast<size_t>(c)];
      if (o.enabled && (o.mode == og::SynthMode::Sampler || o.mode == og::SynthMode::Tape) && std::lround(o.param("group")) == k)
        played = true;
    }
    int n = 0;
    for (int i = 0; i < og::kNumSampleSlots; ++i) {
      const og::SampleSlot& s = patch().samples[static_cast<size_t>(i)];
      if (!s.empty() && s.group == k && !slotRead(i)) ++n;
    }
    if (!played && n > 0) out.push_back(k);
  }
  return out;
}

bool ChannelScreen::replaceGroup(int ch, const std::vector<og::TapeEntry>& tapes, const std::string& name, bool reclaim) {
  const og::Patch& p = patch();
  const int g = std::clamp(static_cast<int>(std::lround(channel(ch).param("group"))), 0, og::kNumSampleGroups - 1);
  std::vector<bool> freeSlot(og::kNumSampleSlots);
  int room = 0;
  for (int i = 0; i < og::kNumSampleSlots; ++i) {
    const og::SampleSlot& s = p.samples[static_cast<size_t>(i)];
    freeSlot[static_cast<size_t>(i)] = s.empty() || s.group == g;  // the group's own slots are reused
    room += freeSlot[static_cast<size_t>(i)] ? 1 : 0;
  }
  if (static_cast<int>(tapes.size()) > room) {
    // v0.98.8.3.1 (SPEC 19 #128): the groups no channel plays, as many as needed.
    std::vector<int> take;
    int extra = 0;
    for (int k : idleGroups(g)) {
      if (room + extra >= static_cast<int>(tapes.size())) break;
      take.push_back(k);
      for (int i = 0; i < og::kNumSampleSlots; ++i) {
        const og::SampleSlot& s = p.samples[static_cast<size_t>(i)];
        if (!s.empty() && s.group == k && !slotRead(i)) ++extra;
      }
    }
    if (room + extra < static_cast<int>(tapes.size())) {
      message_ = trf("ch.tapes_no_room", {std::to_string(tapes.size()), std::to_string(room + extra)});
      return false;
    }
    if (!reclaim) {  // ask first
      std::string groups;
      for (int k : take) {
        int n = 0;
        for (int i = 0; i < og::kNumSampleSlots; ++i) {  // v0.98.8.5.1: as many as are freed
          const og::SampleSlot& s = p.samples[static_cast<size_t>(i)];
          n += !s.empty() && s.group == k && !slotRead(i) ? 1 : 0;
        }
        const std::string nm = p.groupName(k);
        groups += (groups.empty() ? "" : " · ") +
                  trf(nm.empty() ? "ch.idle_group" : "ch.idle_group_named", {std::to_string(k + 1), std::to_string(n), nm});
      }
      pending_ = PendingReplace{true, ch, tapes, name, trf("ch.idle_ask", {groups})};
      return false;
    }
    for (int k : take) {  // freed: their slots, their names
      for (int i = 0; i < og::kNumSampleSlots; ++i) {
        const og::SampleSlot& s = p.samples[static_cast<size_t>(i)];
        if (!s.empty() && s.group == k && !slotRead(i)) freeSlot[static_cast<size_t>(i)] = true;
      }
      setGroupName(k, "");
    }
  }
  std::vector<std::pair<int, og::SampleSlot>> out;
  size_t next = 0;
  for (int i = 0; i < og::kNumSampleSlots; ++i) {
    if (!freeSlot[static_cast<size_t>(i)]) continue;
    og::SampleSlot s;  // emptied unless a tape goes here
    if (next < tapes.size()) {
      const og::TapeEntry& t = tapes[next++];
      s.set(t.source.c_str());
      s.root = static_cast<uint8_t>(std::clamp(t.root, 0, 127));
      s.lowKey = static_cast<uint8_t>(std::clamp(t.low, 0, 127));
      s.highKey = static_cast<uint8_t>(std::clamp(t.high, t.low, 127));
      s.fine = t.fine;
      s.gainDb = t.gainDb;
      s.group = static_cast<uint8_t>(g);
    }
    out.push_back({i, s});
  }
  setGroupName(g, name);  // v0.98.8.5: before the slots: one hand-over, not one thrown away
  setSamples(out);
  zoneSel_[static_cast<size_t>(ch)] = 0;
  // Files the set names that are not here.
  int missing = 0;
  std::error_code ec;
  for (const og::TapeEntry& t : tapes)
    if (!std::filesystem::exists(std::filesystem::path(dataDir()) / t.source, ec)) ++missing;
  message_ = missing > 0 ? trf("ch.tapes_missing", {std::to_string(missing)})
                         : trf("ch.tapes_loaded", {name.empty() ? std::string("--") : name, std::to_string(tapes.size()), std::to_string(g + 1)});
  return true;
}

// --- v0.98.8.3.1: SPACE in the lists ------------------------------------------

void ChannelScreen::previewList(int ch) {
  // The zone / tape list: the file of the one selected; AUTO: the folder's
  // tape nearest C4. Again: stop.
  if (!setPreview_) setPreview_ = std::make_unique<FilePreview>(synth_ ? &synth_->engine() : nullptr);
  if (setPreview_->playing()) {
    setPreview_->stop();
    return;
  }
  const State& s = st_[static_cast<size_t>(ch)];
  std::string source;
  if (s.autoList && !autoFolders_.empty()) {
    const og::TapeFolder& f = autoFolders_[static_cast<size_t>(std::clamp(s.autoRow, 0, static_cast<int>(autoFolders_.size()) - 1))];
    const og::TapeEntry* best = &f.tapes[0];
    for (const og::TapeEntry& t : f.tapes)
      if (std::abs(t.root - 60) < std::abs(best->root - 60)) best = &t;
    source = best->source;
  } else if (s.zoneList) {
    const int i = zone(ch);
    if (i >= 0) source = og::sourceFile(patch().samples[static_cast<size_t>(i)].source.data());
  }
  if (source.empty()) return;
  auto d = std::make_shared<og::WavData>();
  if (og::readWavPart(dataDir() + "/" + source, *d, 0, og::kMaterialHoldFloats / 2))  // v0.98.8.5.1: at most 30 s
    setPreview_->play(d, source);
  else
    message_ = tr("smp.unreadable");
}

// --- The chooser (TAPESET) -------------------------------------------------------

void ChannelScreen::previewTapeSet(int ch) {
  // SPACE: the tape nearest C4 of the set / group selected (again: stop).
  if (!setPreview_) setPreview_ = std::make_unique<FilePreview>(synth_ ? &synth_->engine() : nullptr);
  if (setPreview_->playing()) {
    setPreview_->stop();
    return;
  }
  const State& s = st_[static_cast<size_t>(ch)];
  std::vector<og::TapeEntry> tapes;
  if (s.chooserCol == 0) {
    for (const og::SampleSlot& sl : patch().samples)
      if (!sl.empty() && sl.group == s.chooserRow[0]) tapes.push_back({sl.source.data(), sl.root, 0, 127, 0.0f, 0.0f});
  } else if (!tapeSets_.empty()) {
    og::TapeSet set;
    if (og::loadTapeSet(dataDir(), tapeSets_[static_cast<size_t>(std::clamp(s.chooserRow[1], 0, static_cast<int>(tapeSets_.size()) - 1))].rel, set))
      tapes = set.tapes;
  }
  if (tapes.empty()) return;
  const og::TapeEntry* best = &tapes[0];
  for (const og::TapeEntry& t : tapes)
    if (std::abs(t.root - 60) < std::abs(best->root - 60)) best = &t;
  auto d = std::make_shared<og::WavData>();
  if (og::readWavPart(dataDir() + "/" + og::sourceFile(best->source), *d, 0, og::kMaterialHoldFloats / 2))  // v0.98.8.5.1
    setPreview_->play(d, best->source);
}

void ChannelScreen::openTapeChooser(int ch) {
  State& s = st_[static_cast<size_t>(ch)];
  tapeSets_ = og::listTapeSets(dataDir());
  s.tapeChooser = true;
  s.focus = Focus::Body;
  s.chooserCol = 0;
  s.chooserRow[0] = std::clamp(static_cast<int>(std::lround(channel(ch).param("group"))), 0, og::kNumSampleGroups - 1);
  s.chooserRow[1] = std::clamp(s.chooserRow[1], 0, std::max(0, static_cast<int>(tapeSets_.size()) - 1));
  s.setDel = -1;
}

void ChannelScreen::handleTapeChooser(int ch, const KeyAction& a) {
  State& s = st_[static_cast<size_t>(ch)];
  const bool press = a.type == KeyAction::Press;
  const Arrow ar = arrowOf(a.key);
  const int n = s.chooserCol == 0 ? og::kNumSampleGroups : static_cast<int>(tapeSets_.size());
  int& row = s.chooserRow[static_cast<size_t>(s.chooserCol)];
  if (a.key != Key::Del) s.setDel = s.groupClear = -1;
  if (press && a.key == Key::Esc) {
    if (s.groupMove) {
      s.groupMove = false;
      return;
    }
    s.tapeChooser = false;
    if (setPreview_) setPreview_->stop();
  } else if (ar == Arrow::Up || ar == Arrow::Down) {
    if (setPreview_) setPreview_->stop();
    const int to = std::clamp(row + (ar == Arrow::Up ? -1 : 1), 0, std::max(0, n - 1));
    if (s.groupMove && s.chooserCol == 0 && to != row) swapGroups(row, to);  // v0.98.11.3
    row = to;
  } else if (press && (ar == Arrow::Left || ar == Arrow::Right)) {
    s.chooserCol = ar == Arrow::Left ? 0 : 1;
    s.groupMove = false;
  } else if (press && a.key == Key::Enter) {
    if (s.groupMove) {
      s.groupMove = false;
      return;
    }
    tapeChooserKey(ch, 4);
  } else if (press && a.key == Key::Del) {
    tapeChooserKey(ch, 3);  // DEL (right) / CLEAR (left)
  }
}

void ChannelScreen::tapeChooserKey(int ch, int index) {
  State& s = st_[static_cast<size_t>(ch)];
  const og::ChannelPatch& cp = channel(ch);
  const int groupIdx = findParam(cp, "group");
  if (index != 3) s.setDel = s.groupClear = -1;
  if (index != 2) s.groupMove = false;
  switch (index) {
    case 2:  // v0.98.11.3: MOVE (left column): ↑↓ move the group
      if (s.chooserCol != 0) break;
      s.groupMove = !s.groupMove;
      if (s.groupMove) message_ = tr("ch.group_move_hint");
      break;
    case 0:  // EDIT: the list of the group chosen (left) or the channel's
      if (s.chooserCol == 0) setParam(ch, groupIdx, static_cast<float>(s.chooserRow[0]));
      s.tapeChooser = false;
      openZoneList(ch);
      break;
    case 1: {  // NEW: an empty group for this channel
      int g = -1;
      for (int k = 0; k < og::kNumSampleGroups && g < 0; ++k) {
        bool used = false;
        for (const og::SampleSlot& sl : patch().samples) used = used || (!sl.empty() && sl.group == k);
        if (!used) g = k;
      }
      if (g < 0) {
        message_ = tr("ch.groups_full");
        break;
      }
      setParam(ch, groupIdx, static_cast<float>(g));
      setGroupName(g, "");
      s.tapeChooser = false;
      openZoneList(ch);
      break;
    }
    case 3: {  // DEL: a saved set's file (press twice); left column: CLEAR
      if (s.chooserCol == 0) {
        clearGroup(ch, s.chooserRow[0]);
        break;
      }
      if (tapeSets_.empty()) break;
      const int r = std::clamp(s.chooserRow[1], 0, static_cast<int>(tapeSets_.size()) - 1);
      if (s.setDel != r) {
        s.setDel = r;
        message_ = trf("ch.set_del_ask", {tapeSets_[static_cast<size_t>(r)].name});
        break;
      }
      s.setDel = -1;
      if (synth_ && synth_->refuseWhileSaving()) break;  // v0.99.29 (S1)
      std::string err;
      og::clearWriteFault();
      if (og::deleteMaterial(dataDir(), tapeSets_[static_cast<size_t>(r)].rel, &err)) {
        message_ = trf("ch.set_deleted", {tapeSets_[static_cast<size_t>(r)].name});
        tapeSets_ = og::listTapeSets(dataDir());
        s.chooserRow[1] = std::clamp(r, 0, std::max(0, static_cast<int>(tapeSets_.size()) - 1));
      } else {
        std::fprintf(stderr, "delete: %s\n", err.c_str());
        message_ = failedText("patch.delete_failed");
      }
      break;
    }
    case 4:  // LOAD / ENTER
      if (setPreview_) setPreview_->stop();
      if (s.chooserCol == 0) {  // play this patch's group
        setParam(ch, groupIdx, static_cast<float>(s.chooserRow[0]));
        s.tapeChooser = false;
      } else if (!tapeSets_.empty()) {  // a saved set into the channel's group
        const og::TapeSetFile& f = tapeSets_[static_cast<size_t>(std::clamp(s.chooserRow[1], 0, static_cast<int>(tapeSets_.size()) - 1))];
        og::TapeSet set;
        std::string err;
        if (!og::loadTapeSet(dataDir(), f.rel, set, &err)) {
          message_ = err;
          break;
        }
        if (replaceGroup(ch, set.tapes, f.name)) s.tapeChooser = false;
      }
      break;
    default: break;
  }
}

// v0.98.11.3: the channels (on) that play `group`: "A·C". Sampler and Tape
// by their GROUP; Granular and Vocoder with SOURCE sample by their SAMPLE
// slot, when that slot is one of the group's (CLEAR silences them too).
std::string ChannelScreen::groupUsers(int group) const {
  std::string out;
  for (int c = 0; c < og::config::kNumChannels; ++c) {
    const og::ChannelPatch& o = patch().channels[static_cast<size_t>(c)];
    if (!o.enabled) continue;
    bool uses = false;
    if (o.mode == og::SynthMode::Sampler || o.mode == og::SynthMode::Tape) {
      uses = std::lround(o.param("group")) == group;
    } else if ((o.mode == og::SynthMode::Granular && std::lround(o.param("source")) == 0) ||
               (o.mode == og::SynthMode::Vocoder && std::lround(o.param("source")) == 1)) {  // "sample"
      const long i = std::lround(o.param("sample")) - 1;
      if (i >= 0 && i < og::kNumSampleSlots) {
        const og::SampleSlot& sl = patch().samples[static_cast<size_t>(i)];
        uses = !sl.empty() && sl.group == group;
      }
    }
    if (uses) {
      if (!out.empty()) out += "·";
      out += static_cast<char>('A' + c);
    }
  }
  return out;
}

// v0.98.11.3: groups a and b change places: their tapes, their names and the
// GROUP of every channel that has one, in one change (the sound stays).
void ChannelScreen::swapGroups(int a, int b) {
  std::vector<std::pair<int, og::SampleSlot>> slots;
  for (int i = 0; i < og::kNumSampleSlots; ++i) {
    og::SampleSlot sl = patch().samples[static_cast<size_t>(i)];
    if (sl.empty() || (sl.group != a && sl.group != b)) continue;
    sl.group = static_cast<uint8_t>(sl.group == a ? b : a);
    slots.push_back({i, sl});
  }
  std::vector<std::pair<int, std::pair<int, float>>> params;
  for (int c = 0; c < og::config::kNumChannels; ++c) {
    const og::ChannelPatch& o = patch().channels[static_cast<size_t>(c)];
    const int gi = findParam(o, "group");
    if (gi < 0) continue;
    const long g = std::lround(o.param("group"));
    if (g == a || g == b) params.push_back({c, {gi, static_cast<float>(g == a ? b : a)}});
  }
  const std::string na = patch().groupName(a), nb = patch().groupName(b);
  setSamples(slots, params);
  setGroupName(a, nb);
  setGroupName(b, na);
}

// v0.98.11.3: CLEAR empties a group of this patch (the tape files stay). When
// a channel plays it, the first press asks and says what becomes of it.
void ChannelScreen::clearGroup(int ch, int group) {
  State& s = st_[static_cast<size_t>(ch)];
  std::vector<std::pair<int, og::SampleSlot>> slots;
  for (int i = 0; i < og::kNumSampleSlots; ++i) {
    const og::SampleSlot& sl = patch().samples[static_cast<size_t>(i)];
    if (!sl.empty() && sl.group == group) slots.push_back({i, og::SampleSlot{}});
  }
  if (slots.empty() && patch().groupName(group).empty()) {
    s.groupClear = -1;
    message_ = trf("ch.group_empty", {std::to_string(group + 1)});
    return;
  }
  const std::string users = groupUsers(group);
  if (!users.empty() && s.groupClear != group) {
    s.groupClear = group;
    message_ = trf("ch.group_clear_ask", {std::to_string(group + 1), users});
    return;
  }
  s.groupClear = -1;
  if (setPreview_) setPreview_->stop();
  setSamples(slots);
  setGroupName(group, "");
  message_ = users.empty() ? trf("ch.group_cleared", {std::to_string(group + 1)})
                           : trf("ch.group_cleared_silent", {std::to_string(group + 1), users});
}

void ChannelScreen::drawTapeChooser(Canvas& c, int ch) {
  const State& s = st_[static_cast<size_t>(ch)];
  const Color col = channelColor(ch);
  const theme::Accent ac = theme::accentFor(col);
  const og::Patch& p = patch();
  c.fillRect(kBody, theme::bg, 0.75f);
  const Rect r{20, 20, 292, 112};
  c.glow(r, 4, col, 3, 0.4f);
  c.fillRound(r, 4, theme::surface);
  c.strokeRound(r, 4, col);
  const int tw = fonts_.draw(c, Face::Text, theme::kSmall, r.x + 6, r.y + 10, tr("ch.tapeset_title"), theme::text);
  const char letter[] = {static_cast<char>('A' + ch), '\0'};
  fonts_.draw(c, Face::Mono, theme::kTiny, r.x + 12 + tw, r.y + 10, std::string("· ") + letter + " TAPE", theme::text3);
  if (s.groupMove) fonts_.draw(c, Face::MonoBold, theme::kTiny, r.x + 210, r.y + 10, "MOVE ↑↓", col);  // v0.98.11.3
  fonts_.draw(c, Face::Text, theme::kTiny, r.x + 6, r.y + 22, tr("ch.tapeset_patch"), s.chooserCol == 0 ? ac.light : theme::text3);
  fonts_.draw(c, Face::Text, theme::kTiny, r.x + 146, r.y + 22, tr("ch.tapeset_saved"), s.chooserCol == 1 ? ac.light : theme::text3);
  const int cur = static_cast<int>(std::lround(channel(ch).param("group")));
  char buf[48];
  for (int g = 0; g < og::kNumSampleGroups; ++g) {
    int n = 0;
    for (const og::SampleSlot& sl : p.samples) n += !sl.empty() && sl.group == g ? 1 : 0;
    const int y = r.y + 25 + g * 10;
    const Rect b{r.x + 4, y, 134, 10};
    const bool sel = s.chooserCol == 0 && s.chooserRow[0] == g;
    if (sel) {
      c.fillRound(b, 2, ac.bg);
      c.strokeRound(b, 2, s.groupClear == g ? theme::accent : col);
    } else if (g == cur) {
      c.fillRound(b, 2, theme::surface2);
    }
    const std::string name = p.groupName(g);
    std::snprintf(buf, sizeof buf, "%d  %s", g + 1, n == 0 ? "--" : name.empty() ? tr("ch.tapeset_noname").c_str() : name.c_str());
    fonts_.draw(c, Face::Mono, theme::kSmall, b.x + 4, y + 8, fitText(fonts_, Face::Mono, theme::kSmall, buf, 96), n ? theme::text : theme::text3);
    if (n) fonts_.draw(c, Face::Mono, theme::kTiny, b.x + 104, y + 8, std::to_string(n), theme::text3);
    if (g == cur) fonts_.draw(c, Face::Text, theme::kTiny, b.x + 122, y + 8, "◀", col);
  }
  if (tapeSets_.empty()) fonts_.draw(c, Face::Text, theme::kTiny, r.x + 146, r.y + 33, tr("ch.tapeset_none"), theme::text3);
  const int top = std::max(0, std::min(s.chooserRow[1] - 3, static_cast<int>(tapeSets_.size()) - 4));
  for (int k = 0; k < 4 && top + k < static_cast<int>(tapeSets_.size()); ++k) {
    const og::TapeSetFile& f = tapeSets_[static_cast<size_t>(top + k)];
    const int y = r.y + 25 + k * 10;
    const Rect b{r.x + 142, y, 146, 10};
    if (s.chooserCol == 1 && s.chooserRow[1] == top + k) {
      c.fillRound(b, 2, ac.bg);
      c.strokeRound(b, 2, s.setDel == top + k ? theme::accent : col);
    }
    fonts_.draw(c, Face::Mono, theme::kSmall, b.x + 4, y + 8, fitText(fonts_, Face::Mono, theme::kSmall, f.name, 112), theme::text2);
    const std::string cnt = std::to_string(f.count);
    fonts_.draw(c, Face::Mono, theme::kTiny, b.right() - 4 - fonts_.width(Face::Mono, theme::kTiny, cnt), y + 8, cnt, theme::text3);
  }
  // What ENTER does.
  const Rect nb{r.x + 4, r.y + 70, r.w - 8, 28};
  c.fillRound(nb, 2, theme::bg);
  std::string l1, l2, l3;
  if (s.chooserCol == 0) {
    l1 = trf("ch.tapeset_play", {std::to_string(s.chooserRow[0] + 1)});
    l2 = tr(s.groupMove ? "ch.group_move_hint" : "ch.tapeset_edit_hint");
    const std::string users = groupUsers(s.chooserRow[0]);  // v0.98.11.3
    int n = 0;
    for (const og::SampleSlot& sl : p.samples) n += !sl.empty() && sl.group == s.chooserRow[0] ? 1 : 0;
    if (!users.empty()) l3 = trf(n > 0 ? "ch.group_users" : "ch.group_users_empty", {std::to_string(s.chooserRow[0] + 1), users});
  } else if (!tapeSets_.empty()) {
    const og::TapeSetFile& f = tapeSets_[static_cast<size_t>(std::clamp(s.chooserRow[1], 0, static_cast<int>(tapeSets_.size()) - 1))];
    l1 = trf("ch.tapeset_copy", {f.name, std::to_string(f.count), std::to_string(cur + 1)});
    l2 = tr("ch.tapeset_copy2");
    int n = 0;
    for (const og::SampleSlot& sl : p.samples) n += !sl.empty() && sl.group == cur ? 1 : 0;
    if (n > 0) l3 = trf("ch.tapeset_replace", {std::to_string(cur + 1), p.groupName(cur).empty() ? std::to_string(n) : p.groupName(cur)});
  }
  fonts_.draw(c, Face::Text, theme::kTiny, nb.x + 4, nb.y + 9, fitText(fonts_, Face::Text, theme::kTiny, l1, nb.w - 8), theme::text2);
  fonts_.draw(c, Face::Text, theme::kTiny, nb.x + 4, nb.y + 18, fitText(fonts_, Face::Text, theme::kTiny, l2, nb.w - 8), theme::text3);
  if (!l3.empty()) fonts_.draw(c, Face::Text, theme::kTiny, nb.x + 4, nb.y + 27, fitText(fonts_, Face::Text, theme::kTiny, l3, nb.w - 8), theme::arp);
  int hx = r.x + 6;
  const int hy = r.bottom() - 4;
  hx += fonts_.draw(c, Face::MonoBold, theme::kTiny, hx, hy, "SPACE", theme::text2) + 3;
  hx += fonts_.draw(c, Face::Text, theme::kTiny, hx, hy, tr("smp.listen"), theme::text3) + 8;
  hx += fonts_.draw(c, Face::MonoBold, theme::kTiny, hx, hy, "←→", theme::text2) + 3;
  hx += fonts_.draw(c, Face::Text, theme::kTiny, hx, hy, tr("ch.tapeset_cols"), theme::text3) + 8;
  hx += fonts_.draw(c, Face::MonoBold, theme::kTiny, hx, hy, "ENTER", theme::text2) + 3;
  fonts_.draw(c, Face::Text, theme::kTiny, hx, hy, tr(s.chooserCol == 0 ? "ch.tapeset_enter_play" : "ch.tapeset_enter_load"), theme::text3);
}

// --- AUTO --------------------------------------------------------------------------

void ChannelScreen::openAutoList(int ch) {
  State& s = st_[static_cast<size_t>(ch)];
  autoFolders_ = og::autoTapeFolders(dataDir());
  if (autoFolders_.empty()) {
    message_ = tr("ch.auto_none");
    return;
  }
  s.autoList = true;
  s.autoRow = std::clamp(s.autoRow, 0, static_cast<int>(autoFolders_.size()) - 1);
}

void ChannelScreen::handleAutoList(int ch, const KeyAction& a) {
  State& s = st_[static_cast<size_t>(ch)];
  const bool press = a.type == KeyAction::Press;
  const Arrow ar = arrowOf(a.key);
  if (press && a.key == Key::Esc) {
    s.autoList = false;
  } else if (ar == Arrow::Up || ar == Arrow::Down) {
    s.autoRow = std::clamp(s.autoRow + (ar == Arrow::Up ? -1 : 1), 0, std::max(0, static_cast<int>(autoFolders_.size()) - 1));
  } else if (press && a.key == Key::Enter && !autoFolders_.empty()) {
    startAuto(ch, autoFolders_[static_cast<size_t>(s.autoRow)]);
  }
}

void ChannelScreen::startAuto(int ch, const og::TapeFolder& f) {
  dropAuto();
  octave_.ch = ch;
  octave_.folder = f;
  octave_.shift = 0;
  octave_.levelDb = 0.0f;
  octave_.checking = true;
  octave_.stop = std::make_shared<std::atomic<bool>>(false);
  const std::string dir = dataDir();
  octave_.job = std::async(std::launch::async, [dir, tapes = f.tapes, stop = octave_.stop] {
    og::OctaveCheck r = og::checkTapeOctaves(dir, tapes, 5, stop.get());
    r.levelDb = og::autoTapeLevel(dir, tapes, 12, stop.get()).gainDb;  // v0.98.11.8
    return r;
  });
}

void ChannelScreen::finishAuto(int ch, og::TapeFolder f, int shift) {
  if (shift != 0) og::shiftTapeRoots(f.tapes, shift);
  const float gain = octave_.levelDb;  // v0.98.11.8: AUTO's level, the same for every tape
  for (og::TapeEntry& t : f.tapes) t.gainDb = gain;
  if (replaceGroup(ch, f.tapes, f.name)) {
    st_[static_cast<size_t>(ch)].autoList = false;
    message_ = shift != 0 ? trf("ch.auto_done_fixed", {std::to_string(f.tapes.size()), f.label, (shift > 0 ? "+" : "") + std::to_string(shift)})
                          : trf("ch.auto_done", {std::to_string(f.tapes.size()), f.label});
    if (gain != 0.0f) {
      char buf[16];
      std::snprintf(buf, sizeof buf, "%+.1f", static_cast<double>(gain));
      message_ += trf("ch.auto_level", {buf});
    }
  }
}

void ChannelScreen::drawAutoList(Canvas& c, int ch) {
  const State& s = st_[static_cast<size_t>(ch)];
  const Color col = channelColor(ch);
  const theme::Accent ac = theme::accentFor(col);
  c.fillRect(kBody, theme::bg, 0.75f);
  const Rect r{20, 20, 292, 112};
  c.glow(r, 4, col, 3, 0.4f);
  c.fillRound(r, 4, theme::surface);
  c.strokeRound(r, 4, col);
  fonts_.draw(c, Face::Text, theme::kSmall, r.x + 6, r.y + 10, tr("ch.auto_title"), theme::text);
  const int n = static_cast<int>(autoFolders_.size());
  const int top = std::max(0, std::min(s.autoRow - 3, n - 6));
  for (int k = 0; k < 6 && top + k < n; ++k) {
    const og::TapeFolder& f = autoFolders_[static_cast<size_t>(top + k)];
    const int y = r.y + 15 + k * 10;
    const Rect b{r.x + 4, y, r.w - 8, 10};
    if (top + k == s.autoRow) {
      c.fillRound(b, 2, ac.bg);
      c.strokeRound(b, 2, col);
    }
    fonts_.draw(c, Face::Mono, theme::kSmall, b.x + 4, y + 8, fitText(fonts_, Face::Mono, theme::kSmall, f.label, 170), theme::text2);
    char buf[48];
    std::snprintf(buf, sizeof buf, "%d  %s-%s", static_cast<int>(f.tapes.size()), noteName(f.tapes.front().root).c_str(),
                  noteName(f.tapes.back().root).c_str());
    fonts_.draw(c, Face::Mono, theme::kTiny, b.right() - 4 - fonts_.width(Face::Mono, theme::kTiny, buf), y + 8, buf, theme::text3);
  }
  const int cur = static_cast<int>(std::lround(channel(ch).param("group")));
  fonts_.draw(c, Face::Text, theme::kTiny, r.x + 6, r.y + 85, tr("ch.auto_hint"), theme::text3);
  fonts_.draw(c, Face::Text, theme::kTiny, r.x + 6, r.y + 95, trf("ch.auto_replace", {std::to_string(cur + 1)}), theme::arp);
  int hx = r.x + 6;
  hx += fonts_.draw(c, Face::MonoBold, theme::kTiny, hx, r.bottom() - 4, "ENTER", theme::text2) + 3;
  fonts_.draw(c, Face::Text, theme::kTiny, hx, r.bottom() - 4, tr("ch.auto_enter"), theme::text3);
}

// --- The tape set's list --------------------------------------------------------

void ChannelScreen::handleTapeList(int ch, const KeyAction& a) {
  State& s = st_[static_cast<size_t>(ch)];
  const bool press = a.type == KeyAction::Press;
  const Arrow ar = arrowOf(a.key);
  const std::vector<int> z = zones(ch);
  const int n = static_cast<int>(z.size());
  int& sel = zoneSel_[static_cast<size_t>(ch)];
  sel = std::clamp(sel, 0, std::max(0, n - 1));
  if (a.key != Key::Del) s.zoneDel = -1;
  if (press && a.key == Key::Esc) {
    if (s.tapeMove) {
      s.tapeMove = false;
      return;
    }
    s.zoneList = false;
    jumpTo(ch, findParam(channel(ch), "group"));
  } else if (ar == Arrow::Up || ar == Arrow::Down) {
    const int to = std::clamp(sel + (ar == Arrow::Up ? -1 : 1), 0, std::max(0, n - 1));
    if (s.tapeMove && to != sel) {  // MOVE: the tape changes places with its neighbour
      const og::SampleSlot a1 = patch().samples[static_cast<size_t>(z[static_cast<size_t>(sel)])];
      const og::SampleSlot b1 = patch().samples[static_cast<size_t>(z[static_cast<size_t>(to)])];
      setSamples({{z[static_cast<size_t>(sel)], b1}, {z[static_cast<size_t>(to)], a1}});
    }
    sel = to;
  } else if (ar == Arrow::Left || ar == Arrow::Right) {  // the tape's ROOT (the ranges follow)
    if (n == 0) return;
    og::SampleSlot t = patch().samples[static_cast<size_t>(z[static_cast<size_t>(sel)])];
    t.root = static_cast<uint8_t>(std::clamp(t.root + (ar == Arrow::Left ? -1 : 1) * (a.shift() ? 12 : 1), 0, 127));
    setSamples({{z[static_cast<size_t>(sel)], t}});
    splitTapes(ch);
  } else if (press && a.key == Key::Enter) {
    s.tapeMove = !s.tapeMove;
  } else if (press && a.key == Key::Del) {
    tapeListKey(ch, 1);
  }
}

void ChannelScreen::tapeListKey(int ch, int index) {
  State& s = st_[static_cast<size_t>(ch)];
  if (index != 1) s.zoneDel = -1;
  if (index != 2) s.tapeMove = false;
  const int slot = zone(ch);
  switch (index) {
    case 0: openPicker(ch, Pick::AddZones); break;
    case 1:
      if (slot < 0) break;
      if (s.zoneDel != slot) {
        s.zoneDel = slot;
        message_ = trf("ch.tape_del_ask", {std::to_string(zoneSel_[static_cast<size_t>(ch)] + 1)});
      } else {
        s.zoneDel = -1;
        setSamples({{slot, og::SampleSlot{}}});
        splitTapes(ch);
        zoneSel_[static_cast<size_t>(ch)] = std::max(0, zoneSel_[static_cast<size_t>(ch)] - 1);
        message_ = tr("ch.tape_deleted");
      }
      break;
    case 2:
      s.tapeMove = !s.tapeMove && slot >= 0;
      if (s.tapeMove) message_ = tr("ch.tape_move_hint");
      break;
    case 3: openAutoList(ch); break;
    case 4: {
      if (zones(ch).empty()) {
        message_ = tr("ch.group_empty");
        break;
      }
      const int g = static_cast<int>(std::lround(channel(ch).param("group")));
      std::string def = patch().groupName(g);
      if (def.empty()) def = "tapeset_" + std::to_string(g + 1);
      nameEntry_ = true;
      overwriteAsk_.clear();
      text_.begin(def, 24);
      break;
    }
    default: break;
  }
}

void ChannelScreen::handleSetName(int ch, const KeyAction& a) {
  const TextInput::State st = text_.handle(a);
  if (st == TextInput::State::Cancelled) {
    nameEntry_ = false;
    return;
  }
  if (st != TextInput::State::Done) return;
  nameEntry_ = false;
  const std::string name = text_.text();
  if (!og::validMaterialName(name)) {
    message_ = tr("smp.name_bad");
    return;
  }
  const int g = static_cast<int>(std::lround(channel(ch).param("group")));
  const std::string clash = og::materialNameClash(dataDir(), og::tapeSetRel(name));
  if (!clash.empty() && clash != og::tapeSetRel(name)) {  // v0.98.8.5.1 (review #12): only the letters' case differs
    message_ = trf("smp.exists", {std::filesystem::path(clash).filename().string()});
    return;
  }
  if (name != patch().groupName(g) && !clash.empty()) {
    overwriteAsk_ = name;  // ENTER replaces it, another key keeps it
    return;
  }
  saveTapeSetAs(ch, name);
}

void ChannelScreen::saveTapeSetAs(int ch, const std::string& name) {
  if (synth_ && synth_->refuseWhileSaving()) return;  // v0.99.29 (S1)
  const int g = static_cast<int>(std::lround(channel(ch).param("group")));
  og::TapeSet set;
  set.name = name;
  for (int i : zones(ch)) {
    const og::SampleSlot& sl = patch().samples[static_cast<size_t>(i)];
    og::TapeEntry t;
    t.source = sl.source.data();
    t.root = sl.root;
    t.low = sl.lowKey;
    t.high = sl.highKey;
    t.fine = sl.fine;
    t.gainDb = sl.gainDb;
    set.tapes.push_back(t);
  }
  auto rel = std::make_shared<std::string>();
  Synth::startSaveOn(
      synth_, [set, rel, dir = dataDir()](std::string& e) { return og::saveTapeSet(dir, set, rel.get(), &e); },
      [this, g, name, rel, n = set.tapes.size(), before = patch().groupName(g)](bool ok, const std::string&) {
        if (ok && patch().groupName(g) == before) setGroupName(g, name);
        message_ = ok ? trf("ch.set_saved", {*rel, std::to_string(n)}) : failedText("save.failed");
        if (synth_) synth_->noteSave(ok, message_);
      },
      &saveOwner_);
}

}  // namespace og::ui
