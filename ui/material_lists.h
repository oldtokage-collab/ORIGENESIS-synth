// v0.98.11.2: the material lists of the data folder (Samples/, Tapes/,
// Tables/) made on a thread of their own, so that opening SMP or the
// "choose material" picker never waits for the card (1818 tapes: 3.3 s on
// the UI thread before). v0.99.8: one folder of each material folder (the one
// opened, sub()), never the folders below it. What was listed last stays shown until the new
// listing arrives. og::listMaterial() reads a WAV header only for a file new
// or changed since its index (Cache/material_index.tsv) saw it.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "job.h"
#include "material.h"

namespace og::ui {

class MaterialLists {
 public:
  static constexpr unsigned kAll = (1u << og::kMaterialFolders) - 1;
  static unsigned bit(og::MaterialFolder f) { return 1u << static_cast<unsigned>(f); }

  ~MaterialLists() { job_.wait(); }

  // A new listing of the folders of `mask` (one running: another follows it).
  void request(const std::string& dataDir, unsigned mask = kAll);
  // Takes a finished listing (starts the one asked for meanwhile); true when
  // the lists changed.
  bool update();
  bool busy() const { return job_.running() || pending_ != 0; }
  // A listing of `f` (of its folder sub(f)) has arrived (else the list is
  // not known yet: "loading").
  bool known(og::MaterialFolder f) const {
    return (known_ & bit(f)) != 0 && listedSub_[static_cast<size_t>(f)] == sub_[static_cast<size_t>(f)];
  }
  const std::vector<og::MaterialFile>& list(og::MaterialFolder f) const { return lists_[static_cast<size_t>(f)]; }
  // v0.99.8: the folder of `f` listed ("" its top, "Drums/Kick"); another
  // folder drops what was held of `f` until its listing arrives (request()).
  void setSub(og::MaterialFolder f, const std::string& sub);
  const std::string& sub(og::MaterialFolder f) const { return sub_[static_cast<size_t>(f)]; }
  // The folders directly inside sub(f), by name.
  const std::vector<std::string>& folders(og::MaterialFolder f) const { return folders_[static_cast<size_t>(f)]; }
  // The last listing found sub(f) (false: gone, or not one that may be opened).
  bool exists(og::MaterialFolder f) const { return exists_[static_cast<size_t>(f)]; }
  uint64_t freeBytes() const { return free_; }
  void wait();

  // The screen's own changes, shown before the next listing confirms them.
  void erase(const std::string& rel);
  void rename(const std::string& rel, const std::string& newRel);

  // The last listing: its time (ms), the headers it read, the files.
  double lastMs() const { return lastMs_; }
  int lastHeaders() const { return lastHeaders_; }
  int lastFiles() const { return lastFiles_; }

  // Tests and tools: request() lists at once on the calling thread.
  static void setInline(bool on);
  // Tools: the free space the listings say (-1: the disk's own).
  static void setFreeBytesForTest(int64_t bytes);

 private:
  struct Listing {
    unsigned mask = 0;
    std::array<std::vector<og::MaterialFile>, og::kMaterialFolders> lists;
    std::array<std::string, og::kMaterialFolders> subs;                    // v0.99.8
    std::array<std::vector<std::string>, og::kMaterialFolders> folders;    // v0.99.8
    std::array<bool, og::kMaterialFolders> exists{};                       // v0.99.8
    uint64_t freeBytes = 0;
    double ms = 0.0;
    int headers = 0, files = 0;
    bool indexRead = false;
  };
  static Listing make(const std::string& dataDir, unsigned mask, const std::array<std::string, og::kMaterialFolders>& subs);
  void start();
  void apply(Listing& l);

  BackgroundJob<Listing> job_;
  std::string dataDir_;
  unsigned pending_ = 0;  // folders asked for while a listing runs
  unsigned known_ = 0;
  std::array<std::vector<og::MaterialFile>, og::kMaterialFolders> lists_;
  std::array<std::string, og::kMaterialFolders> sub_, listedSub_;
  std::array<std::vector<std::string>, og::kMaterialFolders> folders_;
  std::array<bool, og::kMaterialFolders> exists_{true, true, true};
  uint64_t free_ = 0;
  bool inlineDone_ = false;
  Listing inline_;
  double lastMs_ = 0.0;
  int lastHeaders_ = 0, lastFiles_ = 0;
};

}  // namespace og::ui
