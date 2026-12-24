#include "material.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

#include "core/patch.h"
#include "core/prepared_patch.h"
#include "file_util.h"
#include "material_path.h"
#include "tapeset.h"
#include "patch_card.h"
#include "patch_meta.h"
#include "wav.h"

namespace og {

namespace fs = std::filesystem;

const char* materialFolderName(MaterialFolder f) {
  switch (f) {
    case MaterialFolder::Tapes: return "Tapes";
    case MaterialFolder::Tables: return "Tables";
    default: return "Samples";
  }
}

namespace {

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// v0.98.11.2: the index of what a listing read: a file's size and time when
// its header was read, and the header. v0.99.8: one index per folder listed
// ("Samples/Drums" -> Cache/material/<hash>.tsv, keyed by file name), so a
// folder opened reads and writes only its own; at most kKeepDirs folders in
// memory (the others are read again from their files). One data folder at a
// time (the one last listed); listings take turns.
struct IndexEntry {
  uint64_t bytes = 0;
  long long mtimeNs = 0;
  bool readable = false;
  int64_t frames = 0;
  int sampleRate = 0, channels = 0, bits = 0;
};
constexpr const char* kIndexHead = "ORIGENESIS material index 2";
constexpr size_t kKeepDirs = 16;

struct DirIndex {
  std::unordered_map<std::string, IndexEntry> entries;  // file name -> entry
  uint64_t used = 0;
};

struct MaterialIndex {
  std::mutex m;
  std::string dataDir;
  std::map<std::string, DirIndex> dirs;  // "Samples/Drums" -> its index
  uint64_t clock = 0;
};
MaterialIndex& theIndex() {
  static MaterialIndex index;
  return index;
}

std::string hashHex(const std::string& s) {
  uint64_t h = 1469598103934665603ull;  // FNV-1a
  for (unsigned char c : s) {
    h ^= c;
    h *= 1099511628211ull;
  }
  char buf[24];
  std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(h));
  return buf;
}

// name \t bytes \t mtime (ns) \t readable \t frames \t rate \t channels \t bits,
// after the head line and "dir \t <the folder>". False when there is no index
// file of this version for this folder.
bool readIndex(const std::string& path, const std::string& dirRel, std::unordered_map<std::string, IndexEntry>& out) {
  std::string text;
  if (!readTextFile(path, text)) return false;
  size_t at = 0;
  int head = 0;
  while (at < text.size()) {
    size_t nl = text.find('\n', at);
    if (nl == std::string::npos) nl = text.size();
    const std::string line = text.substr(at, nl - at);
    at = nl + 1;
    if (head == 0) {
      if (line != kIndexHead) return false;  // another version's: read nothing
      head = 1;
      continue;
    }
    if (head == 1) {
      if (line != "dir\t" + dirRel) return false;  // another folder's (the same hash)
      head = 2;
      continue;
    }
    const size_t tab = line.find('\t');
    if (tab == std::string::npos || tab == 0) continue;
    IndexEntry e;
    unsigned long long bytes = 0;
    long long ns = 0, frames = 0;
    int readable = 0;
    if (std::sscanf(line.c_str() + tab + 1, "%llu\t%lld\t%d\t%lld\t%d\t%d\t%d", &bytes, &ns, &readable, &frames, &e.sampleRate,
                    &e.channels, &e.bits) != 7)
      continue;
    e.bytes = bytes;
    e.mtimeNs = ns;
    e.readable = readable != 0;
    e.frames = frames;
    out[line.substr(0, tab)] = e;
  }
  return head == 2;
}

void writeIndex(const std::string& path, const std::string& dirRel, const std::unordered_map<std::string, IndexEntry>& entries) {
  std::vector<const std::pair<const std::string, IndexEntry>*> sorted;
  sorted.reserve(entries.size());
  for (const auto& kv : entries) sorted.push_back(&kv);
  std::sort(sorted.begin(), sorted.end(), [](const auto* a, const auto* b) { return a->first < b->first; });
  std::string text = std::string(kIndexHead) + "\ndir\t" + dirRel + "\n";
  char buf[160];
  for (const auto* kv : sorted) {
    const IndexEntry& e = kv->second;
    std::snprintf(buf, sizeof buf, "\t%llu\t%lld\t%d\t%lld\t%d\t%d\t%d\n", static_cast<unsigned long long>(e.bytes), e.mtimeNs,
                  e.readable ? 1 : 0, static_cast<long long>(e.frames), e.sampleRate, e.channels, e.bits);
    text += kv->first;
    text += buf;
  }
  std::error_code ec;
  fs::create_directories(fs::path(path).parent_path(), ec);
  writeCacheFile(path, text);  // a failed write only costs the headers read again next time
}

// The index of `dirRel` (read from its file the first time), the lock held.
DirIndex& dirIndex(MaterialIndex& index, const std::string& dataDir, const std::string& dirRel, MaterialListStats& st) {
  if (index.dataDir != dataDir) {
    index.dirs.clear();
    index.dataDir = dataDir;
    std::error_code ec;  // v0.99.8: the one index of v0.98.11.2 - v0.99.7 is no longer used
    fs::remove(fs::path(dataDir) / "Cache" / "material_index.tsv", ec);
  }
  auto found = index.dirs.find(dirRel);
  if (found == index.dirs.end()) {
    if (index.dirs.size() >= kKeepDirs) {  // the folder used longest ago is let go (its file stays)
      auto oldest = index.dirs.begin();
      for (auto it = index.dirs.begin(); it != index.dirs.end(); ++it)
        if (it->second.used < oldest->second.used) oldest = it;
      index.dirs.erase(oldest);
    }
    found = index.dirs.emplace(dirRel, DirIndex{}).first;
    st.indexRead = readIndex(materialIndexPath(dataDir, dirRel), dirRel, found->second.entries) || st.indexRead;
  }
  found->second.used = ++index.clock;
  return found->second;
}

int depthOf(const std::string& sub) {
  if (sub.empty()) return 0;
  return 1 + static_cast<int>(std::count(sub.begin(), sub.end(), '/'));
}

}  // namespace

std::string materialIndexPath(const std::string& dataDir, const std::string& dirRel) {
  return (fs::path(dataDir) / "Cache" / "material" / (hashHex(dirRel) + ".tsv")).string();
}

void forgetMaterialIndex() {
  MaterialIndex& index = theIndex();
  std::lock_guard<std::mutex> lock(index.m);
  index.dataDir.clear();
  index.dirs.clear();
}

bool materialSubOk(const std::string& sub) {
  if (sub.empty()) return true;
  std::vector<std::string> segs;
  return cleanRelPath(sub, &segs) && static_cast<int>(segs.size()) <= kMaterialMaxDepth;
}

std::string materialSubOf(const std::string& rel, MaterialFolder* folder) {
  const size_t first = rel.find('/');
  const size_t last = rel.rfind('/');
  if (first == std::string::npos) return "";
  const std::string top = rel.substr(0, first);
  if (folder) {
    *folder = top == "Tapes" ? MaterialFolder::Tapes : top == "Tables" ? MaterialFolder::Tables : MaterialFolder::Samples;
  }
  return last == first ? std::string() : rel.substr(first + 1, last - first - 1);
}

MaterialDir listMaterialDir(const std::string& dataDir, MaterialFolder folder, const std::string& sub, MaterialListStats* stats) {
  MaterialDir out;
  out.sub = sub;
  MaterialListStats st;
  const std::string top = materialFolderName(folder);
  const std::string dirRel = sub.empty() ? top : top + "/" + sub;
  const fs::path root = fs::path(dataDir) / top;
  fs::path dir = root;
  if (!sub.empty()) dir /= fs::path(sub);
  std::error_code ec;
  // v0.99.8: only a clean folder no deeper than kMaterialMaxDepth whose real
  // place is inside the material folder (links leading out are refused).
  if (!materialSubOk(sub) || !fs::is_directory(dir, ec) || !insideReal(root, dir, true)) {
    if (stats) *stats = st;
    return out;
  }
  out.ok = true;
  const bool deeper = depthOf(sub) < kMaterialMaxDepth;
  MaterialIndex& index = theIndex();
  std::lock_guard<std::mutex> lock(index.m);
  DirIndex& di = dirIndex(index, dataDir, dirRel, st);
  bool changed = false;
  std::unordered_set<std::string> seen;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    const fs::path& p = it->path();
    const std::string name = p.filename().string();
    if (name.empty() || name[0] == '.') continue;
    std::error_code fe;
    // A link is followed only when its real place stays inside the folder.
    if (isLink(*it) && !insideReal(root, p)) continue;  // isLink: Windows junctions too
    fe.clear();
    if (it->is_directory(fe)) {
      if (deeper) out.folders.push_back(name);
      continue;
    }
    // v0.99.9: AIFF too in Samples and Tapes (Tables keep their WAV frames).
    const std::string ext = lower(p.extension().string());
    if (!(ext == ".wav" || (folder != MaterialFolder::Tables && isAiffExt(ext))) || !it->is_regular_file(fe)) continue;
    MaterialFile m;
    m.folder = sub;
    m.name = name;
    m.rel = dirRel + "/" + name;
    m.tooLong = m.rel.size() >= static_cast<size_t>(kWaveSourceMax);
    m.bytes = static_cast<uint64_t>(it->file_size(fe));
    long long ns = 0;
    const auto t = it->last_write_time(fe);
    if (!fe) {
      m.mtime = fileTimeToUnix(t);  // v0.99.8.1: Unix seconds (was the file clock's own count: "1822")
      ns = std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count();
    }
    // A name the index file cannot hold (a tab or a line break) is read every time.
    const bool keep = name.find_first_of("\t\r\n") == std::string::npos;
    auto found = keep ? di.entries.find(name) : di.entries.end();
    if (found == di.entries.end() || found->second.bytes != m.bytes || found->second.mtimeNs != ns) {
      IndexEntry ie;
      ie.bytes = m.bytes;
      ie.mtimeNs = ns;
      WavInfo info;
      if (readWavInfo(p.string(), info)) {
        ie.readable = true;
        ie.frames = info.frames;
        ie.sampleRate = info.sampleRate;
        ie.channels = info.channels;
        ie.bits = info.bits;
      }
      ++st.headersRead;
      if (keep) {
        found = di.entries.insert_or_assign(name, ie).first;
        changed = true;
      } else {
        m.readable = ie.readable;
        m.frames = ie.frames;
        m.sampleRate = ie.sampleRate;
        m.channels = ie.channels;
        m.bits = ie.bits;
      }
    }
    if (keep) {
      const IndexEntry& ie = found->second;
      m.readable = ie.readable;
      m.frames = ie.frames;
      m.sampleRate = ie.sampleRate;
      m.channels = ie.channels;
      m.bits = ie.bits;
      seen.insert(name);
    }
    out.files.push_back(std::move(m));
  }
  // The folder's files gone since are forgotten (only this folder's).
  for (auto it = di.entries.begin(); it != di.entries.end();) {
    if (!seen.count(it->first)) {
      it = di.entries.erase(it);
      changed = true;
    } else {
      ++it;
    }
  }
  if (changed) writeIndex(materialIndexPath(dataDir, dirRel), dirRel, di.entries);
  std::sort(out.files.begin(), out.files.end(), materialOrder);
  std::sort(out.folders.begin(), out.folders.end(), [](const std::string& a, const std::string& b) {
    const std::string la = lower(a), lb = lower(b);
    return la != lb ? la < lb : a < b;
  });
  st.files = static_cast<int>(out.files.size());
  if (stats) *stats = st;
  return out;
}

std::vector<MaterialFile> listMaterial(const std::string& dataDir, MaterialFolder folder, MaterialListStats* stats) {
  MaterialListStats total, st;
  MaterialDir d = listMaterialDir(dataDir, folder, "", &st);
  total = st;
  std::vector<MaterialFile> out = std::move(d.files);
  if (folder == MaterialFolder::Tapes) {  // v0.98.8.5.1: the folders one level down, as "folder/name"
    for (const std::string& f : d.folders) {
      MaterialDir s = listMaterialDir(dataDir, folder, f, &st);
      total.headersRead += st.headersRead;
      total.indexRead = total.indexRead || st.indexRead;
      for (MaterialFile& m : s.files) {
        m.name = f + "/" + m.name;
        out.push_back(std::move(m));
      }
    }
  }
  std::sort(out.begin(), out.end(), materialOrder);
  total.files = static_cast<int>(out.size());
  if (stats) *stats = total;
  return out;
}

bool materialOrder(const MaterialFile& a, const MaterialFile& b) {
  // The folder's own files first, then each folder's together (by name).
  if (a.folder != b.folder) return a.folder.empty() || (!b.folder.empty() && lower(a.folder) < lower(b.folder));
  return lower(a.name) < lower(b.name);
}

std::string sourceFile(const std::string& source) {
  std::string s = source;
  if (s.rfind("imagesynth:", 0) == 0) s = s.substr(11);
  s = s.substr(0, s.find('?'));
  int slot = 0;
  if (s.empty() || s.rfind("builtin:", 0) == 0 || parseImageRef(s, slot)) return "";
  return s;
}

bool renameSource(std::string& source, const std::string& from, const std::string& to) {
  if (sourceFile(source) != from) return false;
  const size_t at = source.find(from);
  if (at == std::string::npos) return false;
  source.replace(at, from.size(), to);
  return true;
}

MaterialUse scanMaterialUse(const std::string& patchDir, const std::string& dataDir) {
  MaterialUse use;
  std::error_code ec;
  if (!dataDir.empty()) {  // v0.98.8.5.1: the saved tape sets
    for (const TapeSetFile& f : listTapeSets(dataDir)) {
      TapeSet set;
      if (!loadTapeSet(dataDir, f.rel, set)) continue;
      std::set<std::string> named;
      for (const TapeEntry& t : set.tapes) named.insert(sourceFile(t.source));
      for (const std::string& r : named) {
        if (r.empty()) continue;
        use.users[r].push_back("TAPESET " + set.name);
        use.sets[r].push_back(f.rel);
      }
    }
  }
  if (!fs::is_directory(patchDir, ec)) return use;
  std::vector<fs::path> files;
  for (fs::directory_iterator it(patchDir, ec), end; !ec && it != end; it.increment(ec))
    if (lower(it->path().extension().string()) == ".json") files.push_back(it->path());
  std::sort(files.begin(), files.end());
  for (const fs::path& f : files) {
    Patch p;
    PatchMeta meta;
    if (!loadPatchFileWithMeta(f.string(), p, meta).ok) continue;
    ++use.patches;
    std::string name = p.name.data();
    if (name.empty()) name = f.stem().string();
    for (const std::string& r : patchResources(p)) {
      use.users[r].push_back(name);
      if (meta.factory)
        use.factory.insert(r);
      else
        use.files[r].push_back(f.string());
    }
  }
  return use;
}

std::string materialNameClash(const std::string& dataDir, const std::string& rel, const std::string& except) {
  const size_t slash = rel.rfind('/');
  const std::string folder = slash == std::string::npos ? std::string() : rel.substr(0, slash + 1);
  const std::string want = lower(slash == std::string::npos ? rel : rel.substr(slash + 1));
  std::error_code ec;
  const fs::path dir = fs::path(dataDir) / folder;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = it->path().filename().string();
    if (lower(name) == want && lower(folder + name) != lower(except)) return folder + name;
  }
  return "";
}

bool validMaterialName(const std::string& stem) {
  if (stem.empty() || stem.size() > 24) return false;
  for (char c : stem)
    if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-')) return false;
  return true;
}

bool validFileName(const std::string& name) {
  return validPathSegment(name, static_cast<size_t>(kWaveSourceMax - 1));
}

bool validFileStem(const std::string& stem) {
  return validPathSegment(stem, static_cast<size_t>(kWaveSourceMax - 1));
}

std::string nextMaterialName(const std::string& dataDir, MaterialFolder folder, const std::string& prefix) {
  int top = 0;
  const std::string head = lower(prefix) + "_";
  std::error_code ec;
  const fs::path dir = fs::path(dataDir) / materialFolderName(folder);
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string stem = lower(it->path().stem().string());
    if (stem.rfind(head, 0) != 0) continue;
    const std::string num = stem.substr(head.size());
    if (num.empty() || num.find_first_not_of("0123456789") != std::string::npos) continue;
    top = std::max(top, std::atoi(num.c_str()));
  }
  char buf[64];
  std::snprintf(buf, sizeof buf, "%s_%03d", prefix.c_str(), top + 1);
  return buf;
}

bool renameMaterial(const std::string& dataDir, const std::string& rel, const std::string& newStem, const MaterialUse& use,
                    std::string& newRel, std::vector<std::string>* rewritten, std::string* error) {
  if (!validFileStem(newStem)) {
    if (error) *error = "invalid name";
    return false;
  }
  if (use.factory.count(rel)) {
    if (error) *error = "factory material";
    return false;
  }
  const size_t slash = rel.rfind('/');  // v0.98.8.5.1 (review #15): Tapes/<folder>/x.wav stays in its folder
  // v0.99.9: the file keeps its own extension (.wav, .aif, .aiff).
  const size_t dot = rel.find_last_of('.');
  const std::string ext = dot != std::string::npos && (slash == std::string::npos || dot > slash) ? rel.substr(dot) : std::string(".wav");
  if (!validFileName(newStem + ext)) {
    if (error) *error = "invalid name";
    return false;
  }
  newRel = (slash == std::string::npos ? std::string() : rel.substr(0, slash + 1)) + newStem + ext;
  if (newRel == rel) return true;
  if (newRel.size() >= static_cast<size_t>(kWaveSourceMax)) {
    if (error) *error = "too long";
    return false;
  }
  // v0.98.8.5.1 (review #12): another file of the name in any case is taken;
  // the file's own name in other letters' case may be given (on Windows too).
  if (!materialNameClash(dataDir, newRel, rel).empty()) {
    if (error) *error = "exists";
    return false;
  }
  return relinkMaterial(dataDir, rel, newRel, use, rewritten, error);
}

bool moveMaterial(const std::string& dataDir, const std::string& rel, const std::string& toSub, const MaterialUse& use,
                  std::string& newRel, std::vector<std::string>* rewritten, std::string* error) {
  auto fail = [&](const char* why) {
    if (error) *error = why;
    return false;
  };
  std::vector<std::string> segs;
  if (!cleanRelPath(rel, &segs) || segs.size() < 2) return fail("invalid path");
  if (!validFileName(segs.back())) return fail("invalid name");
  if (use.factory.count(rel)) return fail("factory material");
  const fs::path root = fs::path(dataDir) / segs[0];
  if (!insideReal(root, fs::path(dataDir) / rel)) return fail("invalid path");
  if (!materialSubOk(toSub)) return fail("invalid folder");
  if (!toSub.empty()) {
    std::vector<std::string> subSegs;
    if (!cleanRelPath(toSub, &subSegs)) return fail("invalid folder");
    for (const std::string& seg : subSegs) {
      if (!validFolderName(seg)) return fail("invalid folder");
    }
  }
  const fs::path dir = toSub.empty() ? root : root / fs::path(toSub);
  std::error_code ec;
  if (!fs::is_directory(dir, ec) || !insideReal(root, dir, true)) return fail("no such folder");
  newRel = segs[0] + "/" + (toSub.empty() ? std::string() : toSub + "/") + segs.back();
  if (newRel == rel) return true;
  if (newRel.size() >= static_cast<size_t>(kWaveSourceMax)) return fail("too long");
  if (!materialNameClash(dataDir, newRel).empty()) return fail("exists");
  return relinkMaterial(dataDir, rel, newRel, use, rewritten, error);
}

bool relinkMaterial(const std::string& dataDir, const std::string& rel, const std::string& newRel, const MaterialUse& use,
                    std::vector<std::string>* rewritten, std::string* error) {
  const fs::path from = fs::path(dataDir) / rel, to = fs::path(dataDir) / newRel;
  std::error_code ec;
  // v0.98.8.5.1 (review #8): every reference is checked to fit before the file
  // is renamed (a reference too long was skipped after it, and broke).
  const auto it = use.files.find(rel);
  const auto st = use.sets.find(rel);
  {
    auto fits = [&](const std::string& src) {
      std::string s = src;
      return !renameSource(s, rel, newRel) || s.size() < kWaveSourceMax;
    };
    bool ok = true;
    if (it != use.files.end())
      for (const std::string& file : it->second) {
        Patch p;
        PatchMeta meta;
        if (!loadPatchFileWithMeta(file, p, meta).ok || meta.factory) continue;
        for (const SampleSlot& z : p.samples) ok = ok && fits(z.source.data());
        for (const TableSlot& t : p.tables) ok = ok && fits(t.source.data());
        for (const WaveSlot& w : p.waves) ok = ok && fits(w.source.data());
        for (const ImageSlot& im : p.images) ok = ok && fits(im.source.data());
      }
    if (st != use.sets.end())
      for (const std::string& setRel : st->second) {
        TapeSet set;
        if (!loadTapeSet(dataDir, setRel, set)) continue;
        for (const TapeEntry& t : set.tapes) ok = ok && fits(t.source);
      }
    if (!ok) {
      if (error) *error = "too long";
      return false;
    }
  }
  fs::rename(from, to, ec);
  if (ec) {
    noteWriteFault(ec);
    if (error) *error = ec.message();
    return false;
  }
  if (st != use.sets.end())  // v0.98.8.5.1: the saved tape sets too
    for (const std::string& setRel : st->second) {
      TapeSet set;
      if (!loadTapeSet(dataDir, setRel, set)) continue;
      bool changed = false;
      for (TapeEntry& t : set.tapes) changed = renameSource(t.source, rel, newRel) || changed;
      // written back to its own file (its name inside may differ from the file's)
      if (changed && writeFileAtomic((fs::path(dataDir) / setRel).string(), tapeSetToJson(set)) && rewritten) rewritten->push_back(setRel);
    }
  if (it == use.files.end()) return true;
  for (const std::string& file : it->second) {
    Patch p;
    PatchMeta meta;
    if (!loadPatchFileWithMeta(file, p, meta).ok || meta.factory) continue;
    bool changed = false;
    auto fix = [&](std::array<char, kWaveSourceMax>& src) {
      std::string s = src.data();
      if (!renameSource(s, rel, newRel) || s.size() >= src.size()) return;
      std::fill(src.begin(), src.end(), '\0');
      std::copy(s.begin(), s.end(), src.begin());
      changed = true;
    };
    for (SampleSlot& z : p.samples) fix(z.source);
    for (TableSlot& t : p.tables) fix(t.source);
    for (WaveSlot& w : p.waves) fix(w.source);
    for (ImageSlot& im : p.images) fix(im.source);
    if (changed && savePatchFileWithMeta(file, p, meta) && rewritten) rewritten->push_back(file);
  }
  return true;
}

bool validFolderName(const std::string& name) {
  return validPathSegment(name, static_cast<size_t>(kWaveSourceMax - 1));
}

bool makeMaterialFolder(const std::string& dataDir, MaterialFolder folder, const std::string& sub, const std::string& name,
                        std::string* newSub, std::string* error) {
  auto fail = [&](const char* why) {
    if (error) *error = why;
    return false;
  };
  if (!validFolderName(name)) return fail("invalid name");
  if (!materialSubOk(sub)) return fail("invalid folder");
  const std::string s = sub.empty() ? name : sub + "/" + name;
  if (!materialSubOk(s)) return fail("too deep");
  const std::string top = materialFolderName(folder);
  // A file in it must still fit a patch ("<top>/<s>/" and a name of 8 bytes).
  if (top.size() + 1 + s.size() + 1 + 8 >= static_cast<size_t>(kWaveSourceMax)) return fail("too long");
  const fs::path root = fs::path(dataDir) / top;
  std::error_code ec;
  fs::create_directories(root, ec);
  const fs::path parent = sub.empty() ? root : root / fs::path(sub);
  if (!fs::is_directory(parent, ec) || !insideReal(root, parent, true)) return fail("no such folder");
  if (!materialNameClash(dataDir, top + "/" + s).empty()) return fail("exists");
  if (!fs::create_directory(parent / name, ec) || ec) {
    if (ec) noteWriteFault(ec);
    if (error) *error = ec ? ec.message() : "exists";
    return false;
  }
  if (newSub) *newSub = s;
  return true;
}

bool removeMaterialFolder(const std::string& dataDir, MaterialFolder folder, const std::string& sub, std::string* error) {
  auto fail = [&](const char* why) {
    if (error) *error = why;
    return false;
  };
  if (sub.empty() || !materialSubOk(sub)) return fail("invalid folder");
  const fs::path root = fs::path(dataDir) / materialFolderName(folder);
  const fs::path dir = root / fs::path(sub);
  std::error_code ec;
  if (isLink(dir) || !fs::is_directory(dir, ec) || !insideReal(root, dir)) return fail("no such folder");
  std::vector<fs::path> hidden;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string n = it->path().filename().string();
    std::error_code fe;
    if (n.empty() || n[0] != '.' || !it->is_regular_file(fe) || isLink(*it)) return fail("not empty");
    hidden.push_back(it->path());
  }
  for (const fs::path& h : hidden) fs::remove(h, ec);
  if (!fs::remove(dir, ec) || ec) {
    if (ec) noteWriteFault(ec);
    if (error) *error = ec ? ec.message() : "not empty";
    return false;
  }
  return true;
}

MaterialFolder materialFolderOf(const std::string& rel) {
  if (rel.rfind("Tapes/", 0) == 0) return MaterialFolder::Tapes;
  if (rel.rfind("Tables/", 0) == 0) return MaterialFolder::Tables;
  return MaterialFolder::Samples;
}

std::string materialTopOf(const std::string& rel) {
  const std::string top = rel.substr(0, rel.find('/'));
  return rel.find('/') != std::string::npos && isMaterialTop(top) ? top : std::string("Samples");
}

MaterialFound findMaterialByName(const std::string& dataDir, const std::string& top, const std::string& name,
                                 const std::atomic<bool>* stop, int maxEntries, double maxMs) {
  MaterialFound out;
  const auto t0 = std::chrono::steady_clock::now();
  const std::string want = lower(name);
  // v0.99.9: a sound found under its other audio name too ("kick.wav" saved
  // again as "kick.aif"), after the files of the same name.
  std::string wantStem;
  {
    const size_t dot = want.find_last_of('.');
    if (dot != std::string::npos && isAudioExt(want.substr(dot)) && top != "Tables") wantStem = want.substr(0, dot);
  }
  std::vector<std::string> alike;
  // Breadth first: the nearer folders first; a folder's entries only (no file is opened).
  std::vector<std::pair<fs::path, std::string>> level{{fs::path(dataDir) / top, top}};
  for (int depth = 0; depth <= kMaterialMaxDepth && !level.empty() && !out.partial; ++depth) {
    std::vector<std::pair<fs::path, std::string>> next;
    for (const auto& d : level) {
      std::error_code ec;
      for (fs::directory_iterator it(d.first, ec), end; !ec && it != end; it.increment(ec)) {
        if (++out.entries > maxEntries || (stop && stop->load()) ||
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() > maxMs) {
          out.partial = true;
          break;
        }
        const std::string n = it->path().filename().string();
        if (n.empty() || n[0] == '.') continue;
        std::error_code fe;
        if (isLink(*it)) continue;  // links: never followed here (no loops)
        if (it->is_directory(fe)) {
          if (depth < kMaterialMaxDepth) next.emplace_back(it->path(), d.second + "/" + n);
        } else if (lower(n) == want && it->is_regular_file(fe)) {
          out.rels.push_back(d.second + "/" + n);
        } else if (!wantStem.empty()) {
          const std::string ln = lower(n);
          const size_t dot = ln.find_last_of('.');
          if (dot != std::string::npos && ln.compare(0, dot, wantStem) == 0 && dot == wantStem.size() && isAudioExt(ln.substr(dot)) &&
              it->is_regular_file(fe))
            alike.push_back(d.second + "/" + n);
        }
      }
      if (out.partial) break;
    }
    level = std::move(next);
  }
  std::sort(out.rels.begin(), out.rels.end());
  std::sort(alike.begin(), alike.end());
  out.rels.insert(out.rels.end(), alike.begin(), alike.end());
  out.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  return out;
}

bool deleteMaterial(const std::string& dataDir, const std::string& rel, std::string* error) {
  std::error_code ec;
  if (!fs::remove(fs::path(dataDir) / rel, ec) || ec) {
    if (ec) noteWriteFault(ec);
    if (error) *error = ec ? ec.message() : "not found";
    return false;
  }
  return true;
}

uint64_t freeSpace(const std::string& dir) {
  std::error_code ec;
  const fs::space_info s = fs::space(dir, ec);
  return ec ? 0 : static_cast<uint64_t>(s.available);
}

}  // namespace og
