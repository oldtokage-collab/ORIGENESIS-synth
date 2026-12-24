// v0.99.29 (audit S1): saved files are on the disk before they take their
// place, and the settings are written in batches on the disk thread. The disk
// is watched (and slowed down) through setDiskSyncHook(). What the screens save
// is in test_v09929_saving.cpp.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "core/engine.h"
#include "core/patch.h"
#include "disk_writer.h"
#include "file_util.h"
#include "patch_json.h"
#include "patch_meta.h"
#include "sample_edit.h"
#include "settings.h"
#include "synth.h"
#include "test.h"
#include "wav.h"

namespace {

namespace fs = std::filesystem;
using namespace og;
using og::ui::Synth;
using Clock = std::chrono::steady_clock;

double msSince(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

fs::path freshDir(const char* tag) {
  static int seq = 0;
  const fs::path p = fs::path(OG_TEST_TMP_DIR) / ("v09929_disk_" + std::string(tag) + "_" + std::to_string(++seq));
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p, ec);
  return p;
}

std::string readRaw(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

void writeRaw(const fs::path& p, const std::string& text) {
  std::ofstream f(p, std::ios::binary);
  f << text;
}

// Watches every fsync; `delayMs` makes the disk slow, `failFiles` broken.
struct Disk {
  struct Call {
    std::string path;
    bool folder = false;
    std::string target;  // what the watched file held at that moment
  };
  std::mutex mu;
  std::vector<Call> calls;
  std::atomic<int> delayMs{0};
  std::atomic<bool> failFiles{false};
  fs::path watch;
  Disk() {
    setDiskSyncHook([this](const std::string& path, bool folder) {
      Call c{path, folder, watch.empty() ? std::string() : readRaw(watch)};
      {
        std::lock_guard<std::mutex> lk(mu);
        calls.push_back(std::move(c));
      }
      if (const int d = delayMs.load(); d > 0) std::this_thread::sleep_for(std::chrono::milliseconds(d));
      return folder || !failFiles.load();
    });
  }
  ~Disk() {
    delayMs = 0;
    waitForDiskWrites();
    setDiskSyncHook(nullptr);
  }
  int count(const std::string& part, bool folder) {
    std::lock_guard<std::mutex> lk(mu);
    return static_cast<int>(std::count_if(calls.begin(), calls.end(), [&](const Call& c) {
      return c.folder == folder && c.path.find(part) != std::string::npos;
    }));
  }
};

}  // namespace

TEST(v09929_disk, a_file_is_on_the_disk_before_it_takes_its_place) {
  const fs::path dir = freshDir("order");
  const fs::path file = dir / "a.json";
  writeRaw(file, "old");
  Disk disk;
  disk.watch = file;
  std::string err;
  REQUIRE(writeFileAtomic(file.string(), "new", &err));
  REQUIRE(disk.calls.size() == 2);
  CHECK(!disk.calls[0].folder);
  CHECK(disk.calls[0].path == file.string() + ".tmp");
  CHECK(disk.calls[0].target == "old");  // not renamed yet
  CHECK(disk.calls[1].folder);
  CHECK(fs::path(disk.calls[1].path) == dir);
  CHECK(disk.calls[1].target == "new");
  CHECK(!fs::exists(file.string() + ".tmp"));
}

TEST(v09929_disk, a_disk_error_leaves_the_old_file) {
  const fs::path dir = freshDir("error");
  const fs::path file = dir / "a.json";
  writeRaw(file, "old");
  Disk disk;
  disk.failFiles = true;
  std::string err;
  CHECK(!writeFileAtomic(file.string(), "new", &err));
  CHECK(!err.empty());
  CHECK(readRaw(file) == "old");
  CHECK(!fs::exists(file.string() + ".tmp"));
  // The caller's own temporary file (a recorded take) is still there.
  writeRaw(dir / "take.wav", "take");
  CHECK(!commitFile((dir / "take.wav").string(), (dir / "REC_001.wav").string()));
  CHECK(readRaw(dir / "take.wav") == "take");
  CHECK(!fs::exists(dir / "REC_001.wav"));
}

TEST(v09929_disk, patches_and_samples_are_synced_too) {
  const fs::path dir = freshDir("kinds");
  Disk disk;
  Patch p = makeInitPatch();
  PatchMeta m;
  REQUIRE(savePatchFileWithMeta((dir / "p.json").string(), p, m));
  AudioData a;
  a.channels = 1;
  a.sampleRate = 48000.0;
  a.samples = {std::vector<float>(480, 0.1f)};
  REQUIRE(saveSampleWav((dir / "s.wav").string(), a));
  CHECK_EQ(disk.count("p.json", false), 1);
  CHECK_EQ(disk.count("s.wav", false), 1);
  CHECK_EQ(disk.count(dir.string(), true), 2);
}

TEST(v09929_disk, a_slow_disk_does_not_change_the_order) {
  const fs::path dir = freshDir("slow");
  const fs::path file = dir / "a.json";
  writeRaw(file, "old");
  Disk disk;
  disk.delayMs = 700;
  std::future<bool> saved = std::async(std::launch::async, [&] { return writeFileAtomic(file.string(), "new"); });
  while (disk.count("a.json", false) == 0) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  CHECK(readRaw(file) == "old");  // the fsync is not over: still the old file
  CHECK(saved.get());
  CHECK(readRaw(file) == "new");
  CHECK_EQ(disk.count("a.json", false), 1);
  CHECK_EQ(disk.count(dir.string(), true), 1);  // and the folder is synced before it says so
}

TEST(v09929_disk, one_save_at_a_time) {
  CHECK(!saveRunning());
  {
    const SaveTurn turn;
    REQUIRE(static_cast<bool>(turn));
    CHECK(saveRunning());
    const SaveTurn second;
    CHECK(!second);
    CHECK(!beginSave());
  }
  CHECK(!saveRunning());
  CHECK_NEAR(saveRunningMs(), 0.0, 1e-9);
  REQUIRE(beginSave());
  endSave();
}

TEST(v09929_disk, work_on_the_disk_thread_keeps_its_order) {
  const fs::path dir = freshDir("work");
  const std::string file = (dir / "a.json").string();
  writeFileInBackground(file, "1");
  std::string seen;
  runOnDiskThread([&] { seen = readRaw(file); });
  waitForDiskWrites();
  CHECK(seen == "1");
}

TEST(v09929_disk, background_writes_are_joined_and_can_be_read_back) {
  const fs::path dir = freshDir("bg");
  const std::string file = (dir / "s.json").string();
  Disk disk;
  disk.delayMs = 800;
  const auto t0 = Clock::now();
  for (int i = 1; i <= 50; ++i) writeFileInBackground(file, "v" + std::to_string(i));
  CHECK(msSince(t0) < 500.0);
  std::string pending;
  REQUIRE(pendingWrite(file, pending));
  CHECK(pending == "v50");
  waitForDiskWrites();
  CHECK(readRaw(file) == "v50");
  CHECK(!pendingWrite(file, pending));
  CHECK(disk.count("s.json", false) <= 2);  // the one begun and the last
}

TEST(v09929_disk, turning_a_knob_does_not_wait_for_a_slow_disk) {
  const fs::path dir = freshDir("knob");
  Engine e;
  e.prepare(48000.0, 256);
  Synth s(e);
  s.setSettingsDir(dir.string());
  s.setBackgroundEdits(true);
  Disk disk;
  disk.delayMs = 1000;
  double worst = 0.0;
  const auto t0 = Clock::now();
  int i = 0;
  while (msSince(t0) < 4500.0) {  // longer than the latest moment of a batch (3 s)
    const auto f0 = Clock::now();
    s.setTempo(60.0 + (i++ % 200));
    s.setStepField(0, ArpStepField::Vel, static_cast<float>(1 + i % 100));
    s.pollLoad();
    worst = std::max(worst, msSince(f0));
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
  }
  CHECK(worst < 700.0);
  const int n = disk.count("settings.json", false);
  CHECK(n >= 1);  // written on the way, not only at the end
  CHECK(n <= 2);
  s.setTempo(123.0);
  s.flushSaves();
  Settings got;
  REQUIRE(loadSettingsFile((dir / "settings.json").string(), got).ok);
  CHECK_NEAR(got.tempo, 123.0, 1e-9);
}

TEST(v09929_disk, a_slot_still_on_its_way_to_the_disk_reads_right) {
  const fs::path dir = freshDir("slot");
  Engine e;
  e.prepare(48000.0, 256);
  Synth s(e);
  s.setSettingsDir(dir.string());
  s.setBackgroundEdits(true);
  Disk disk;
  disk.delayMs = 800;
  s.setStepField(0, ArpStepField::Vel, 77.0f);
  s.loadPatternSlot(1);
  const auto t0 = Clock::now();
  s.loadPatternSlot(0);
  CHECK(msSince(t0) < 500.0);
  CHECK_EQ(s.stepPattern().steps[0].vel, 77);
  s.flushSaves();
  StepPattern p;
  REQUIRE(loadPatternFile((dir / patternSlotPath(0)).string(), p).ok);
  CHECK_EQ(p.steps[0].vel, 77);
}

TEST(v09929_disk, the_last_change_is_written_at_the_end) {
  const fs::path dir = freshDir("end");
  Engine e;
  e.prepare(48000.0, 256);
  {
    Synth s(e);
    s.setSettingsDir(dir.string());
    s.setBackgroundEdits(true);
    s.setTempo(87.0);
    s.setStepField(3, ArpStepField::Vel, 55.0f);
  }
  Settings got;
  REQUIRE(loadSettingsFile((dir / "settings.json").string(), got).ok);
  CHECK_NEAR(got.tempo, 87.0, 1e-9);
  StepPattern p;
  REQUIRE(loadPatternFile((dir / patternSlotPath(0)).string(), p).ok);
  CHECK_EQ(p.steps[3].vel, 55);
}

TEST(v09929_disk, nothing_is_written_into_a_factory_reset) {
  const fs::path dir = freshDir("reset");
  Engine e;
  e.prepare(48000.0, 256);
  Synth s(e);
  s.setSettingsDir(dir.string());
  s.setBackgroundEdits(true);
  s.setTempo(90.0);
  s.stopForFactoryReset();
  waitForDiskWrites();  // as the reset's worker does: what waited is on the disk (for the backup)
  Settings got;
  REQUIRE(loadSettingsFile((dir / "settings.json").string(), got).ok);
  CHECK_NEAR(got.tempo, 90.0, 1e-9);
  fs::remove(dir / "settings.json");
  s.setTempo(91.0);
  for (int i = 0; i < 25; ++i) {
    s.pollLoad();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  CHECK(!fs::exists(dir / "settings.json"));
  // It failed: the settings of this run are saved as before.
  s.resumeSaves();
  s.flushSaves();
  REQUIRE(loadSettingsFile((dir / "settings.json").string(), got).ok);
  CHECK_NEAR(got.tempo, 91.0, 1e-9);
  // It succeeded: what was changed before does not come over the new file.
  s.stopForFactoryReset();
  s.setTempo(92.0);
  Settings fresh;
  fresh.tempo = 120.0;
  s.reloadAfterFactoryReset(fresh);
  s.flushSaves();
  REQUIRE(loadSettingsFile((dir / "settings.json").string(), got).ok);
  CHECK_NEAR(got.tempo, 91.0, 1e-9);  // not 92
  CHECK_NEAR(s.tempo(), 120.0, 1e-9);
}

#ifdef _WIN32
// Windows only: another program (a virus scanner, an indexer) has a file open
// for a moment. That is neither a failed save nor an unreadable file.
namespace {

struct Held {
  HANDLE h = INVALID_HANDLE_VALUE;
  std::thread t;
  Held(const fs::path& p, int ms) {
    h = CreateFileW(p.wstring().c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    t = std::thread([this, ms] {
      std::this_thread::sleep_for(std::chrono::milliseconds(ms));
      CloseHandle(h);
    });
  }
  ~Held() { t.join(); }
};

}  // namespace

TEST(v09929_disk, a_file_held_for_a_moment_is_still_replaced) {
  const fs::path file = freshDir("held") / "a.json";
  writeRaw(file, "old");
  {
    Held held(file, 60);
    REQUIRE(held.h != INVALID_HANDLE_VALUE);
    std::string err;
    writeRaw(file.string() + ".tmp", "new");
    CHECK(replaceFile(file.string() + ".tmp", file.string(), &err));
  }
  CHECK(readRaw(file) == "new");
  {
    writeRaw(file.string() + ".take", "newer");  // the new file itself is looked at by a scanner
    Held held(file.string() + ".take", 60);
    CHECK(commitFile(file.string() + ".take", file.string()));
  }
  CHECK(readRaw(file) == "newer");
}

TEST(v09929_disk, settings_held_for_a_moment_are_read) {
  const fs::path dir = freshDir("held_settings");
  Settings st;
  st.tempo = 133.0;
  REQUIRE(saveSettingsFile((dir / "settings.json").string(), st));
  Engine e;
  e.prepare(48000.0, 256);
  Synth s(e);
  {
    Held held(dir / "settings.json", 60);
    REQUIRE(held.h != INVALID_HANDLE_VALUE);
    s.setSettingsDir(dir.string());
  }
  CHECK(s.settingsProtected().empty());
  CHECK_NEAR(s.tempo(), 133.0, 1e-9);
  s.setTempo(134.0);
  Settings got;
  REQUIRE(loadSettingsFile((dir / "settings.json").string(), got).ok);
  CHECK_NEAR(got.tempo, 134.0, 1e-9);
}
#endif
