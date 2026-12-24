#include "material_lists.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

namespace og::ui {

namespace {
std::atomic<bool> gInline{false};
std::atomic<int64_t> gFree{-1};
}

void MaterialLists::setInline(bool on) { gInline.store(on); }
void MaterialLists::setFreeBytesForTest(int64_t bytes) { gFree.store(bytes); }

MaterialLists::Listing MaterialLists::make(const std::string& dataDir, unsigned mask,
                                           const std::array<std::string, og::kMaterialFolders>& subs) {
  const auto t0 = std::chrono::steady_clock::now();
  Listing l;
  l.mask = mask;
  l.subs = subs;
  for (int f = 0; f < og::kMaterialFolders; ++f) {
    const og::MaterialFolder folder = static_cast<og::MaterialFolder>(f);
    if (!(mask & bit(folder))) continue;
    og::MaterialListStats st;
    og::MaterialDir d = og::listMaterialDir(dataDir, folder, subs[static_cast<size_t>(f)], &st);
    l.lists[static_cast<size_t>(f)] = std::move(d.files);
    l.folders[static_cast<size_t>(f)] = std::move(d.folders);
    l.exists[static_cast<size_t>(f)] = d.ok;
    l.headers += st.headersRead;
    l.files += st.files;
    l.indexRead = l.indexRead || st.indexRead;
  }
  const int64_t given = gFree.load();
  l.freeBytes = given >= 0 ? static_cast<uint64_t>(given) : og::freeSpace(dataDir);
  l.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  return l;
}

void MaterialLists::request(const std::string& dataDir, unsigned mask) {
  if (dataDir != dataDir_) {  // another data folder: nothing listed before holds
    job_.wait();  // its result is dropped
    known_ = 0;
    pending_ = 0;
    for (auto& l : lists_) l.clear();
    for (auto& l : folders_) l.clear();
    dataDir_ = dataDir;
  }
  pending_ |= mask & kAll;
  if (!job_.running()) start();
}

void MaterialLists::start() {
  const unsigned mask = pending_;
  pending_ = 0;
  if (!mask) return;
  if (gInline.load()) {
    inline_ = make(dataDir_, mask, sub_);
    inlineDone_ = true;
    return;
  }
  const std::string dir = dataDir_;
  job_.start("list", [dir, mask, subs = sub_] { return make(dir, mask, subs); });
}

void MaterialLists::apply(Listing& l) {
  for (int f = 0; f < og::kMaterialFolders; ++f) {
    const size_t i = static_cast<size_t>(f);
    if (!(l.mask & (1u << f))) continue;
    if (l.subs[i] != sub_[i]) {  // v0.99.8: another folder was opened meanwhile: list that one
      pending_ |= 1u << f;
      continue;
    }
    lists_[i] = std::move(l.lists[i]);
    folders_[i] = std::move(l.folders[i]);
    exists_[i] = l.exists[i];
    listedSub_[i] = l.subs[i];
    known_ |= 1u << f;
  }
  free_ = l.freeBytes;
  lastMs_ = l.ms;
  lastHeaders_ = l.headers;
  lastFiles_ = l.files;
  if (!gInline.load()) {  // one line in the device's log (og_zero.log)
    std::printf("material: listed %d files in %.0f ms (%d headers read%s)\n", l.files, l.ms, l.headers,
                l.indexRead ? ", index file read" : "");
    std::fflush(stdout);
  }
}

bool MaterialLists::update() {
  bool changed = false;
  if (inlineDone_) {
    inlineDone_ = false;
    apply(inline_);
    inline_ = Listing{};
    changed = true;
  }
  Listing l;
  if (job_.take(l)) {
    apply(l);
    changed = true;
  }
  if (!job_.running() && pending_) start();
  if (inlineDone_) changed = update() || changed;
  return changed;
}

void MaterialLists::wait() {
  // Not job_.wait(): a joined job's result can no longer be taken.
  while (busy() || inlineDone_) {
    while (job_.running() && !job_.finished()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    update();
  }
}

void MaterialLists::setSub(og::MaterialFolder f, const std::string& sub) {
  const size_t i = static_cast<size_t>(f);
  if (sub_[i] == sub) return;
  sub_[i] = sub;
  lists_[i].clear();  // another folder's files: not shown as this one's
  folders_[i].clear();
  exists_[i] = true;
}

void MaterialLists::erase(const std::string& rel) {
  for (auto& l : lists_)
    l.erase(std::remove_if(l.begin(), l.end(), [&](const og::MaterialFile& m) { return m.rel == rel; }), l.end());
}

void MaterialLists::rename(const std::string& rel, const std::string& newRel) {
  for (auto& l : lists_) {
    bool hit = false;
    for (og::MaterialFile& m : l) {
      if (m.rel != rel) continue;
      const size_t slash = newRel.rfind('/');  // v0.99.8: the file's own name (its folder is the listing's)
      m.rel = newRel;
      m.name = slash == std::string::npos ? newRel : newRel.substr(slash + 1);
      hit = true;
    }
    if (hit) std::sort(l.begin(), l.end(), og::materialOrder);
  }
}

}  // namespace og::ui
