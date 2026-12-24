#include "tapeset.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <functional>
#include <map>
#include <type_traits>
#include <nlohmann/json.hpp>

#include "file_util.h"
#include "material.h"
#include "material_path.h"
#include "core/patch.h"
#include "pitch.h"
#include "wav.h"

namespace og {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// The note of a token: "c4", "c#4", "db3", "cs2", "bb-1"; -1 none.
int noteOfToken(const std::string& t) {
  if (t.size() < 2) return -1;
  static const int kPc[] = {9, 11, 0, 2, 4, 5, 7};  // a .. g
  const char l = t[0];
  if (l < 'a' || l > 'g') return -1;
  int pc = kPc[l - 'a'];
  size_t i = 1;
  if (t[i] == '#' || t[i] == 's') {
    ++pc;
    ++i;
  } else if (t[i] == 'b' && i + 1 < t.size() && (std::isdigit(static_cast<unsigned char>(t[i + 1])) || t[i + 1] == '-')) {
    --pc;
    ++i;
  }
  if (i >= t.size()) return -1;
  const std::string oct = t.substr(i);
  if (oct != "-1" && (oct.size() != 1 || !std::isdigit(static_cast<unsigned char>(oct[0])))) return -1;
  const int note = 12 * (std::stoi(oct) + 1) + pc;
  return note >= 0 && note <= 127 ? note : -1;
}

// The stem without its note at the end ("flute_043" -> "flute_"), or "" when none.
bool splitNote(const std::string& stem, std::string& prefix, int& note) {
  const std::string s = lower(stem);
  size_t cut = s.find_last_of("_- ");
  const std::string tok = cut == std::string::npos ? s : s.substr(cut + 1);
  prefix = cut == std::string::npos ? std::string() : stem.substr(0, cut + 1);
  note = noteOfToken(tok);
  if (note < 0 && cut != std::string::npos && s[cut] == '-') {  // octave -1: "Bb-1", "flute_c-1"
    const size_t cut2 = cut == 0 ? std::string::npos : s.find_last_of("_ ", cut - 1);
    const int n = noteOfToken(cut2 == std::string::npos ? s : s.substr(cut2 + 1));
    if (n >= 0) {
      note = n;
      prefix = cut2 == std::string::npos ? std::string() : stem.substr(0, cut2 + 1);
      return true;
    }
  }
  if (note < 0 && !tok.empty() && tok.size() <= 3 && tok.find_first_not_of("0123456789") == std::string::npos) {
    const int n = std::stoi(tok);
    note = n >= 21 && n <= 108 ? n : -1;  // the piano's range: "REC_001" is not note 1
  }
  return note >= 0;
}

}  // namespace

std::string tapeSetRel(const std::string& name) { return "Tapes/" + name + ".json"; }

std::string tapeSetToJson(const TapeSet& s) {
  json tapes = json::array();
  for (const TapeEntry& t : s.tapes)
    tapes.push_back({{"source", t.source}, {"root", t.root}, {"low", t.low}, {"high", t.high}, {"fine", t.fine}, {"gain_db", t.gainDb}});
  json j;
  j["format"] = kTapeSetFormat;
  j["name"] = s.name;
  j["tapes"] = tapes;
  return j.dump(2) + "\n";
}

bool tapeSetFromJson(const std::string& text, TapeSet& out, std::string* error) {
  out = TapeSet{};
  json j = json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object() || !j.contains("tapes") || !j["tapes"].is_array()) {
    if (error) *error = "not a tape set";
    return false;
  }
  if (j.contains("format") && j["format"].is_number_integer() && j["format"].get<int>() > kTapeSetFormat) {
    if (error) *error = "newer format";
    return false;
  }
  if (j.contains("name") && j["name"].is_string()) out.name = j["name"].get<std::string>();
  for (const json& t : j["tapes"]) {
    if (!t.is_object() || !t.contains("source") || !t["source"].is_string()) continue;
    TapeEntry e;
    e.source = t["source"].get<std::string>();
    auto num = [&t](const char* k, auto& v) {
      if (t.contains(k) && t[k].is_number()) v = t[k].get<std::remove_reference_t<decltype(v)>>();
    };
    num("root", e.root);
    num("low", e.low);
    num("high", e.high);
    num("fine", e.fine);
    num("gain_db", e.gainDb);
    e.root = std::clamp(e.root, 0, 127);
    e.low = std::clamp(e.low, 0, 127);
    e.high = std::clamp(e.high, e.low, 127);
    out.tapes.push_back(e);
  }
  return true;
}

bool saveTapeSet(const std::string& dataDir, const TapeSet& s, std::string* rel, std::string* error) {
  if (!validMaterialName(s.name)) {
    if (error) *error = "invalid name";
    return false;
  }
  std::error_code ec;
  fs::create_directories(fs::path(dataDir) / "Tapes", ec);
  const std::string r = tapeSetRel(s.name);
  if (!writeFileAtomic((fs::path(dataDir) / r).string(), tapeSetToJson(s), error)) return false;
  if (rel) *rel = r;
  return true;
}

bool loadTapeSet(const std::string& dataDir, const std::string& rel, TapeSet& out, std::string* error) {
  std::string text;
  if (!readTextFile((fs::path(dataDir) / rel).string(), text, error)) return false;
  return tapeSetFromJson(text, out, error);
}

std::vector<TapeSetFile> listTapeSets(const std::string& dataDir) {
  std::vector<TapeSetFile> out;
  std::error_code ec;
  const fs::path dir = fs::path(dataDir) / "Tapes";
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    if (lower(it->path().extension().string()) != ".json" || it->path().filename().string()[0] == '.') continue;
    TapeSet s;
    const std::string rel = "Tapes/" + it->path().filename().string();
    if (!loadTapeSet(dataDir, rel, s)) continue;
    out.push_back({rel, it->path().stem().string(), static_cast<int>(s.tapes.size())});
  }
  std::sort(out.begin(), out.end(), [](const TapeSetFile& a, const TapeSetFile& b) { return lower(a.name) < lower(b.name); });
  return out;
}

int noteFromName(const std::string& stem) {
  std::string prefix;
  int note = -1;
  return splitNote(stem, prefix, note) ? note : -1;
}

void splitTapeRanges(std::vector<TapeEntry>& tapes) {
  std::vector<int> roots;
  for (const TapeEntry& t : tapes) roots.push_back(t.root);
  std::sort(roots.begin(), roots.end());
  roots.erase(std::unique(roots.begin(), roots.end()), roots.end());
  for (TapeEntry& t : tapes) {
    const size_t k = static_cast<size_t>(std::lower_bound(roots.begin(), roots.end(), t.root) - roots.begin());
    t.low = k == 0 ? 0 : (roots[k - 1] + roots[k]) / 2 + 1;
    t.high = k + 1 == roots.size() ? 127 : (roots[k] + roots[k + 1]) / 2;
  }
}

OctaveCheck checkTapeOctaves(const std::string& dataDir, const std::vector<TapeEntry>& tapes, int count,
                             const std::atomic<bool>* stop) {
  OctaveCheck r;
  if (tapes.empty() || count <= 0) return r;
  // Only the tapes whose name an octave up or down is still found by the
  // pitch detection (50 .. 1000 Hz): roots G#2 .. B4 (104 .. 494 Hz). A tape
  // named F5 that sounds F6 (1397 Hz) is read an octave low and would look
  // right. In root order, `count` of them spread from the lowest to the highest.
  std::vector<size_t> order;
  for (size_t i = 0; i < tapes.size(); ++i)
    if (tapes[i].root >= kOctaveCheckLow && tapes[i].root <= kOctaveCheckHigh) order.push_back(i);
  if (order.size() < 2) return r;  // too few to tell
  std::stable_sort(order.begin(), order.end(), [&tapes](size_t a, size_t b) { return tapes[a].root < tapes[b].root; });
  const size_t n = std::min(order.size(), static_cast<size_t>(count));
  std::vector<size_t> pick;
  for (size_t j = 0; j < n; ++j) {
    const size_t k = n == 1 ? 0 : j * (order.size() - 1) / (n - 1);
    if (pick.empty() || pick.back() != order[k]) pick.push_back(order[k]);
  }
  int octaves = 0;
  bool same = true;
  for (size_t idx : pick) {
    if (stop && stop->load()) return OctaveCheck{};
    const TapeEntry& t = tapes[idx];
    ++r.checked;
    const PitchResult p = detectPitchOfFile((fs::path(dataDir) / t.source).string());
    if (!p.ok || !(p.hz > 0.0)) continue;
    const double off = 69.0 + 12.0 * std::log2(p.hz / 440.0) - (t.root + t.fine / 100.0);
    const int k = static_cast<int>(std::lround(off / 12.0));
    if (std::fabs(off - 12.0 * k) > 1.0) same = false;  // not a whole octave: the names are not simply shifted
    if (r.pitched > 0 && k != octaves) same = false;
    octaves = k;
    ++r.pitched;
  }
  if (same && r.pitched >= 2 && octaves != 0) r.shift = 12 * octaves;
  return r;
}

float tapeLevelGain(float levelDb, float peakDb) {
  if (!(levelDb > -100.0f)) return 0.0f;
  float g = std::clamp(kTapeLevelTargetDb - levelDb, kTapeLevelMaxCutDb, kTapeLevelMaxRaiseDb);
  if (g > 0.0f) g = std::max(0.0f, std::min(g, kTapeLevelPeakDb - peakDb));
  g = std::round(g * 2.0f) * 0.5f;
  return std::fabs(g) < 1.0f ? 0.0f : g;
}

bool measureTapeSamples(const std::vector<std::vector<float>>& samples, int sampleRate, float& levelDb, float& peakDb) {
  if (samples.empty() || samples[0].empty() || sampleRate <= 0) return false;
  const size_t frames = samples[0].size();
  const size_t win = std::max<size_t>(1, static_cast<size_t>(sampleRate) / 20);  // 50 ms
  const size_t levelEnd = static_cast<size_t>(kTapeLevelSeconds * sampleRate);
  std::vector<double> pw;
  double peak = 0.0;
  for (size_t a = 0; a < frames; a += win) {
    const size_t b = std::min(frames, a + win);
    double s = 0.0;
    for (const std::vector<float>& ch : samples) {
      for (size_t i = a; i < b && i < ch.size(); ++i) {
        s += static_cast<double>(ch[i]) * ch[i];
        peak = std::max(peak, static_cast<double>(std::fabs(ch[i])));
      }
    }
    if (a < levelEnd) pw.push_back(s / static_cast<double>((b - a) * samples.size()));
  }
  if (pw.empty()) return false;
  const double top = *std::max_element(pw.begin(), pw.end());
  if (!(top > 1e-12)) return false;
  double sum = 0.0;
  int n = 0;
  for (double p : pw)
    if (p >= top * 0.01) {  // within 20 dB of the loudest window
      sum += p;
      ++n;
    }
  levelDb = static_cast<float>(10.0 * std::log10(sum / n));
  peakDb = static_cast<float>(20.0 * std::log10(std::max(peak, 1e-12)));
  return true;
}

TapeLevel autoTapeLevel(const std::string& dataDir, const std::vector<TapeEntry>& tapes, int count,
                        const std::atomic<bool>* stop) {
  TapeLevel r;
  if (tapes.empty() || count <= 0) return r;
  std::vector<size_t> order(tapes.size());
  for (size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::stable_sort(order.begin(), order.end(), [&tapes](size_t a, size_t b) { return tapes[a].root < tapes[b].root; });
  const size_t n = std::min(order.size(), static_cast<size_t>(count));
  std::vector<float> levels;
  float peak = -240.0f;
  size_t last = order.size();
  for (size_t j = 0; j < n; ++j) {
    const size_t k = n == 1 ? 0 : j * (order.size() - 1) / (n - 1);
    if (k == last) continue;
    last = k;
    if (stop && stop->load()) return TapeLevel{};
    WavData d;
    if (!readWavPart((fs::path(dataDir) / tapes[order[k]].source).string(), d, 0, 4 * 48000, nullptr)) continue;
    float lv = 0.0f, pk = 0.0f;
    if (!measureTapeSamples(d.samples, d.sampleRate, lv, pk)) continue;
    levels.push_back(lv);
    peak = std::max(peak, pk);
  }
  r.measured = static_cast<int>(levels.size());
  if (levels.empty()) return r;
  std::sort(levels.begin(), levels.end());
  const size_t m = levels.size();
  r.levelDb = m % 2 ? levels[m / 2] : 0.5f * (levels[m / 2 - 1] + levels[m / 2]);
  r.peakDb = peak;
  r.gainDb = tapeLevelGain(r.levelDb, r.peakDb);
  return r;
}

void shiftTapeRoots(std::vector<TapeEntry>& tapes, int shift) {
  for (TapeEntry& t : tapes) t.root = std::clamp(t.root + shift, 0, 127);
  splitTapeRanges(tapes);
}

std::vector<TapeFolder> autoTapeFolders(const std::string& dataDir) {
  std::map<std::string, TapeFolder> groups;  // by label
  std::error_code ec;
  auto scan = [&groups](const fs::path& dir, const std::string& relDir, bool whole) {
    std::error_code e2;
    for (fs::directory_iterator it(dir, e2), end; !e2 && it != end; it.increment(e2)) {
      const fs::path& p = it->path();
      std::error_code e3;
      if (!it->is_regular_file(e3) || !isAudioExt(lower(p.extension().string())) || p.filename().string()[0] == '.') continue;
      std::string prefix;
      int note = -1;
      if (!splitNote(p.stem().string(), prefix, note)) continue;
      // v0.98.8.3.1: in a folder any name ending with a note counts
      // ("Tapes/MK2 Flute/MK2Flute-C4.wav"): the folder is the set.
      const std::string label = whole ? relDir + "/" : relDir + "/" + prefix + "*";
      TapeFolder& f = groups[label];
      f.label = label;
      if (f.name.empty()) {
        std::string n = whole ? fs::path(relDir).filename().string() : prefix;
        while (!n.empty() && (n.back() == '_' || n.back() == '-' || n.back() == ' ')) n.pop_back();
        for (char& ch : n)  // a name SAVE takes ("MK2 Flute" -> "MK2_Flute")
          if (!(std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '-')) ch = '_';
        if (n.size() > 24) n.resize(24);
        f.name = n.empty() ? "tapes" : n;
      }
      TapeEntry t;
      t.source = relDir + "/" + p.filename().string();
      if (t.source.size() >= static_cast<size_t>(kWaveSourceMax)) continue;  // v0.99.8: a patch cannot hold it
      t.root = note;
      f.tapes.push_back(t);
    }
  };
  const fs::path top = fs::path(dataDir) / "Tapes";
  scan(top, "Tapes", false);
  // v0.99.8: every folder kMaterialMaxDepth deep is a set of its own (Tapes/Maker/Flute/);
  // hidden folders are left out, and a link only when its real place stays in Tapes/.
  std::function<void(const fs::path&, const std::string&, int)> walk = [&](const fs::path& dir, const std::string& relDir, int depth) {
    std::error_code e2;
    for (fs::directory_iterator it(dir, e2), end; !e2 && it != end; it.increment(e2)) {
      std::error_code e3;
      const std::string name = it->path().filename().string();
      if (name.empty() || name[0] == '.' || !it->is_directory(e3)) continue;
      if (isLink(*it) && !insideReal(top, it->path())) continue;
      const std::string rel = relDir + "/" + name;
      scan(it->path(), rel, true);
      if (depth + 1 < kMaterialMaxDepth) walk(it->path(), rel, depth + 1);
    }
  };
  walk(top, "Tapes", 0);
  (void)ec;
  std::vector<TapeFolder> out;
  for (auto& [label, f] : groups) {
    if (f.tapes.size() < 2) continue;
    std::sort(f.tapes.begin(), f.tapes.end(), [](const TapeEntry& a, const TapeEntry& b) { return a.root < b.root; });
    splitTapeRanges(f.tapes);
    out.push_back(f);
  }
  return out;
}

}  // namespace og
