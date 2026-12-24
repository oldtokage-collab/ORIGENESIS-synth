// v0.99.29 (audit S1, the author's rules for saving): a file saved from a
// screen is written beside its place, brought to the disk, and only then takes
// its place (then the folder). Meanwhile the screen says so and goes on, what
// would get in the way is refused on the device and on the Web, "saved" and
// the end of the * come after the file is there, a failure leaves the old file
// and the *, and the end of the program waits.
//
// The disk is slowed down, held and broken through setDiskSyncHook(). Only
// things the program had before are used here (keys, HTTP requests, files), so
// the same tests can be run against the code before the change.
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "camera.h"
#include "core/engine.h"
#include "core/patch.h"
#include "disk_writer.h"
#include "i18n.h"
#include "patch_json.h"
#include "patch_meta.h"
#include "recovery.h"
#include "response_json.h"
#include "sample_edit.h"
#include "session.h"
#include "synth.h"
#include "test.h"
#include "web_server.h"

namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;
using namespace og;
using og::ui::Key;
using og::ui::Synth;
using og::ui::Tab;
using Clock = std::chrono::steady_clock;

double msSince(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }
void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

std::string langDir() { return std::string(OG_SOURCE_DIR) + "/lang"; }

fs::path freshDir(const char* tag) {
  static int seq = 0;
  const fs::path p = fs::path(OG_TEST_TMP_DIR) / ("v09929_saving_" + std::string(tag) + "_" + std::to_string(++seq));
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

// The gain is what the tests edit: -99 when the file cannot be read.
float gainInFile(const fs::path& p) {
  Patch patch;
  PatchMeta m;
  return loadPatchFileWithMeta(p.string(), patch, m).ok ? patch.gainDb : -99.0f;
}

// A data folder with user patches of those names (gain 0).
fs::path dataFolder(const char* tag, const std::vector<std::string>& names) {
  const fs::path root = freshDir(tag);
  for (const char* d : {"Patches", "Samples", "Tapes", "Tables", "Images", "Cards"}) fs::create_directories(root / d);
  Engine e;
  e.prepare(48000.0, 256);
  Synth s(e);
  s.setSettingsDir(root.string());
  s.scanData(root.string());
  for (const std::string& n : names) {
    s.useInitPatch();
    s.setPatchGainDb(0.0f);
    Synth::SaveRequest r;
    r.name = n;
    std::string err;
    bool exists = false;
    s.savePatch(r, false, &err, &exists);
  }
  return root;
}

// The disk: files whose path holds `match` are held at their fsync until
// release(), delayed, or fail. Everything is noted, with what the final file
// held at that moment.
class Disk {
 public:
  struct Call {
    std::string path;
    bool folder = false;
    std::string target;  // what the watched file held
    std::thread::id thread;
  };
  explicit Disk(std::string match, fs::path watch = {}) : match_(std::move(match)), watch_(std::move(watch)) {
    setDiskSyncHook([this](const std::string& path, bool folder) { return onSync(path, folder); });
  }
  ~Disk() {
    release();
    delayMs = 0;
    waitForDiskWrites();
    setDiskSyncHook(nullptr);
  }
  void hold() {
    std::lock_guard<std::mutex> lk(mu_);
    held_ = true;
  }
  void release() {
    {
      std::lock_guard<std::mutex> lk(mu_);
      held_ = false;
    }
    cv_.notify_all();
  }
  int waiting() {
    std::lock_guard<std::mutex> lk(mu_);
    return waiting_;
  }
  std::vector<Call> calls() {
    std::lock_guard<std::mutex> lk(mu_);
    return calls_;
  }
  std::atomic<int> delayMs{0};
  std::atomic<bool> fail{false};
  std::atomic<int> failErrno{0};  // why it fails, as the system says it

 private:
  bool onSync(const std::string& path, bool folder) {
    const bool mine = !folder && path.find(match_) != std::string::npos;
    {
      std::unique_lock<std::mutex> lk(mu_);
      calls_.push_back({path, folder, watch_.empty() ? std::string() : readRaw(watch_), std::this_thread::get_id()});
      if (mine && held_) {
        ++waiting_;
        cv_.wait_for(lk, std::chrono::seconds(20), [this] { return !held_; });
        --waiting_;
      }
    }
    if (mine && delayMs.load() > 0) sleepMs(delayMs.load());
    if (!mine || !fail.load()) return true;
    errno = failErrno.load();
    return false;
  }
  std::string match_;
  fs::path watch_;
  std::mutex mu_;
  std::condition_variable cv_;
  bool held_ = false;
  int waiting_ = 0;
  std::vector<Call> calls_;
};

// The program without a window: frames on this thread, real time.
bool waitHeld(Disk& d) {
  for (int i = 0; i < 1000 && d.waiting() == 0; ++i) sleepMs(5);
  return d.waiting() > 0;
}

struct Rig {
  fs::path root;
  std::unique_ptr<platform::Session> s;
  Clock::time_point t0 = Clock::now();
  double worstFrame = 0.0;
  int frames = 0;
  bool ok = false;
  explicit Rig(const fs::path& data) : root(data) {
    platform::Options o;
    o.data = data.string();
    o.fonts = std::string(OG_SOURCE_DIR) + "/assets/fonts";
    o.shots = (data / "Screenshots").string();
    o.lang = "en";
    o.splash = 0;  // v0.99.36: the keys and the frames are the app's
    o.audio = false;
    s = std::make_unique<platform::Session>("test", o);
    ok = s->init("");
    ui::setLanguage(langDir(), "en");
    frame();
  }
  double now() const { return msSince(t0); }
  void frame() {
    const auto f0 = Clock::now();
    s->handleKeys(now());
    s->draw(now());
    worstFrame = std::max(worstFrame, msSince(f0));
    ++frames;
  }
  void run(double ms) {
    const auto f0 = Clock::now();
    while (msSince(f0) < ms) {
      frame();
      sleepMs(5);
    }
  }
  bool until(const std::function<bool()>& f, double maxMs = 15000.0) {
    const auto f0 = Clock::now();
    while (!f()) {
      if (msSince(f0) > maxMs) return false;
      frame();
      sleepMs(5);
    }
    return true;
  }
  void tap(Key k, int times = 1, const std::vector<Key>& mods = {}) {
    for (int i = 0; i < times; ++i) {
      for (Key m : mods) s->input().keyDown(m, now(), s->actions());
      s->input().keyDown(k, now(), s->actions());
      frame();
      s->input().keyUp(k, now(), s->actions());
      for (Key m : mods) s->input().keyUp(m, now(), s->actions());
      frame();
    }
  }
  bool toTab(Tab t) {
    for (int i = 0; i < 16 && s->app().tab() != t; ++i) tap(Key::Tab);
    return s->app().tab() == t;
  }
  Synth& synth() { return s->synth(); }
  fs::path patch(const char* file) const { return root / "Patches" / file; }
  // PATCH > SAVE and its SAVE key (into the loaded patch's own file).
  bool openSave() {
    if (!toTab(Tab::Patch)) return false;
    tap(Key::Esc);  // LIST SAVE CARD WAVES
    tap(Key::C);
    tap(Key::Enter);
    return s->app().patchScreen().state().page == ui::PatchScreen::Page::Save;
  }
  void pressSave() { tap(Key::K4); }
  bool says(const char* what) const { return s->app().toastText().find(what) != std::string::npos; }
};

}  // namespace

// --- The device: one save ---------------------------------------------------------

TEST(v09929_saving, a_slow_disk_the_file_changes_only_after_the_sync) {
  const fs::path root = dataFolder("slow", {"Alpha"});
  Rig r(root);
  REQUIRE(r.ok);
  r.synth().setPatchGainDb(3.0f);
  REQUIRE(r.openSave());
  const fs::path file = r.patch("alpha.json");
  const std::string old = readRaw(file);
  Disk disk("alpha.json", file);
  disk.delayMs = 3000;  // seconds, as a worn card
  r.worstFrame = 0.0;
  r.frames = 0;
  const auto t0 = Clock::now();
  r.pressSave();
  bool oldKept = true, starKept = true, said = true;
  while (msSince(t0) < 2500.0) {
    r.frame();
    sleepMs(5);
    oldKept = oldKept && readRaw(file) == old;
    starKept = starKept && r.synth().edited();
    if (msSince(t0) > 200.0) said = said && r.says("Saving");
  }
  CHECK(oldKept);                 // nothing took its place yet
  CHECK(starKept);                // still unsaved
  CHECK(said);                    // and the screen says what it is doing
  CHECK(r.worstFrame < 400.0);    // it never stood still
  CHECK(r.frames > 50);
  REQUIRE(r.until([&] { return !r.synth().edited(); }));
  CHECK(msSince(t0) >= 2900.0);
  CHECK_NEAR(gainInFile(file), 3.0, 1e-6);
  CHECK(r.says("alpha.json"));  // "saved" comes now
  CHECK(!r.says("Saving"));
  // Temporary file, then the replacement, then the folder.
  const std::string now = readRaw(file);
  bool fileSynced = false, folderSynced = false;
  for (const Disk::Call& c : disk.calls()) {
    if (!c.folder && fs::path(c.path) == fs::path(file.string() + ".tmp")) {
      CHECK(!folderSynced);
      CHECK(c.target == old);
      fileSynced = true;
    } else if (c.folder && fileSynced && fs::path(c.path).filename() == "Patches") {
      CHECK(c.target == now);
      folderSynced = true;
    }
  }
  CHECK(fileSynced);
  CHECK(folderSynced);
  CHECK(!fs::exists(file.string() + ".tmp"));
}

TEST(v09929_saving, a_failing_disk_keeps_the_old_file_and_the_star) {
  const fs::path root = dataFolder("fail", {"Alpha"});
  Rig r(root);
  REQUIRE(r.ok);
  r.synth().setPatchGainDb(3.0f);
  REQUIRE(r.openSave());
  const fs::path file = r.patch("alpha.json");
  const std::string old = readRaw(file);
  {
    Disk disk("alpha.json", file);
    disk.delayMs = 600;
    disk.fail = true;
    r.pressSave();
    r.run(1200.0);
    CHECK(readRaw(file) == old);
    CHECK(r.synth().edited());
    CHECK(r.synth().patchName() == "Alpha");
    CHECK(r.says("Could not save"));  // it is said
    CHECK(!fs::exists(file.string() + ".tmp"));
  }
  // The disk works again: SAVE as always.
  r.pressSave();
  REQUIRE(r.until([&] { return !r.synth().edited(); }));
  CHECK_NEAR(gainInFile(file), 3.0, 1e-6);
}

// What is said of a failure: a sentence in the language of the screen, with the
// reason when it is known. The program's own (English) text and where the file
// is are for the log.
std::string notPlain(const std::string& t, const fs::path& root) {
  if (t.empty()) return "nothing is said";
  for (const char* w : {"cannot", ".tmp", "/", "\\", "to the disk", "failed:", "rror 1", "errno"})
    if (t.find(w) != std::string::npos) return std::string("\"") + w + "\" in: " + t;
  if (t.find(root.filename().string()) != std::string::npos) return "the folder in: " + t;
  return "";
}
#define CHECK_PLAIN(text, root)                                   \
  do {                                                            \
    const std::string why_ = notPlain((text), (root));            \
    if (!why_.empty()) std::printf("    %s\n", why_.c_str());     \
    CHECK(why_.empty());                                          \
  } while (0)

TEST(v09929_saving, a_failure_is_said_in_plain_words_in_four_languages) {
  const fs::path root = dataFolder("words", {"Alpha"});
  Rig r(root);
  REQUIRE(r.ok);
  static ui::Fonts fonts;
  REQUIRE(fonts.load(std::string(OG_SOURCE_DIR) + "/assets/fonts"));
  r.synth().setPatchGainDb(3.0f);
  REQUIRE(r.openSave());
  Disk disk("alpha.json");
  disk.fail = true;
  const struct {
    const char *lang, *said, *kept, *full, *denied, *broken;
  } langs[] = {
      {"en", "Could not save", "original file is unchanged", "storage full", "write-protected", "storage error"},
      {"ja", "保存できませんでした", "元のファイルはそのままです", "空き容量不足", "書き込み禁止", "記録媒体のエラー"},
      {"zh-Hans", "保存失败", "原文件保持不变", "存储空间不足", "禁止写入", "存储介质出错"},
      {"zh-Hant", "儲存失敗", "原檔案維持不變", "儲存空間不足", "禁止寫入", "儲存媒體錯誤"},
  };
  for (const auto& l : langs) {
    REQUIRE(ui::setLanguage(langDir(), l.lang));
    const struct {
      int e;
      const char* why;
    } whys[] = {{0, ""}, {ENOSPC, l.full}, {EACCES, l.denied}, {EROFS, l.denied}, {EIO, l.broken}};
    for (const auto& w : whys) {
      disk.failErrno = w.e;
      r.pressSave();
      REQUIRE(r.until([&] { return !r.synth().saving(); }));
      r.frame();
      for (const std::string& t : {r.s->app().toastText(), r.s->app().patchScreen().message()}) {
        CHECK_PLAIN(t, root);
        const bool all = t.find(l.said) != std::string::npos && t.find(l.kept) != std::string::npos && t.find(w.why) != std::string::npos;
        if (!all) std::printf("    %s %d: %s\n", l.lang, w.e, t.c_str());
        CHECK(all);
        // It fits the message box: two lines, on the narrowest screen (a channel's).
        const std::vector<std::string> lines = ui::wrapText(fonts, ui::Face::Text, ui::theme::kBody, t, ui::kScreenW - 72 - 8 - 12, 0);
        if (lines.size() > 2) std::printf("    %s %d: %d lines\n", l.lang, w.e, static_cast<int>(lines.size()));
        CHECK(lines.size() <= 2);
      }
      CHECK(r.synth().edited());
    }
  }
  ui::setLanguage(langDir(), "en");
}

// The system's own errors, not the test's: a full disk (Linux) and a file that
// must not be written.
TEST(v09929_saving, the_reason_comes_from_the_system) {
  const fs::path root = dataFolder("reason", {"Alpha"});
  Rig r(root);
  REQUIRE(r.ok);
  r.synth().setPatchGainDb(3.0f);
  REQUIRE(r.openSave());
  const fs::path file = r.patch("alpha.json");
  const std::string old = readRaw(file);
  auto save = [&] {
    r.pressSave();
    r.until([&] { return !r.synth().saving(); });
    r.frame();
  };
#ifdef _WIN32
  fs::permissions(file, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write, fs::perm_options::remove);
  save();
  CHECK(r.says("write-protected"));
  CHECK_PLAIN(r.s->app().toastText(), root);
  fs::permissions(file, fs::perms::owner_write, fs::perm_options::add);
#else
#ifdef __linux__
  fs::create_symlink("/dev/full", file.string() + ".tmp");
  save();
  CHECK(r.says("storage full"));
  CHECK_PLAIN(r.s->app().toastText(), root);
  CHECK(!fs::exists(fs::symlink_status(file.string() + ".tmp")));
#endif
  if (geteuid() != 0) {
    fs::permissions(root / "Patches", fs::perms::owner_read | fs::perms::owner_exec);
    save();
    CHECK(r.says("write-protected"));
    CHECK_PLAIN(r.s->app().toastText(), root);
    fs::permissions(root / "Patches", fs::perms::owner_all);
  }
#endif
  CHECK(readRaw(file) == old);
  CHECK(r.synth().edited());
  save();
  CHECK(!r.synth().edited());
  CHECK_NEAR(gainInFile(file), 3.0, 1e-6);
}

TEST(v09929_saving, what_is_edited_meanwhile_stays_unsaved) {
  const fs::path root = dataFolder("edit", {"Alpha"});
  Rig r(root);
  REQUIRE(r.ok);
  r.synth().setPatchGainDb(3.0f);
  REQUIRE(r.openSave());
  const fs::path file = r.patch("alpha.json");
  Disk disk("alpha.json");
  disk.hold();
  r.pressSave();
  r.run(200.0);
  CHECK(r.synth().edited());
  CHECK_NEAR(gainInFile(file), 0.0, 1e-6);
  r.synth().setPatchGainDb(-6.0f);  // a knob turned while it is written
  r.run(50.0);
  disk.release();
  REQUIRE(r.until([&] { return gainInFile(file) == 3.0f; }));  // as it was at SAVE
  REQUIRE(r.until([&] { return !r.synth().saving(); }));
  r.run(200.0);
  CHECK(r.synth().edited());
  CHECK_NEAR(r.synth().patch().gainDb, -6.0, 1e-6);
  REQUIRE(r.openSave());
  r.pressSave();
  REQUIRE(r.until([&] { return !r.synth().edited(); }));
  CHECK_NEAR(gainInFile(file), -6.0, 1e-6);
}

TEST(v09929_saving, what_gets_in_the_way_is_refused_on_the_device) {
  const fs::path root = dataFolder("busy", {"Alpha", "Bravo", "Charlie"});
  Rig r(root);
  REQUIRE(r.ok);
  REQUIRE(r.synth().patchName() == "Alpha");
  // A CH RANDOM first, so there is something to undo.
  REQUIRE(r.synth().randomizeChannel(1, false, 5).ok);
  r.synth().setPatchGainDb(3.0f);
  r.run(100.0);
  REQUIRE(r.openSave());
  const std::string bravo = readRaw(r.patch("bravo.json"));
  Disk disk("alpha.json");
  disk.hold();
  r.pressSave();
  r.run(150.0);
  const std::string before = patchToJson(r.synth().patch());
  auto same = [&] {
    r.run(150.0);  // a load would have come through
    return patchToJson(r.synth().patch()) == before && r.synth().patchName() == "Alpha" && r.synth().patchCount() == 3 &&
           r.synth().randomHistoryCount() == 1;
  };
  // SAVE again, SAVE AS.
  r.pressSave();
  r.tap(Key::K5);
  CHECK(same());
  CHECK_EQ(disk.waiting(), 1);
  // The next patch from any screen (twice: the first press only warns).
  r.tap(Key::K0, 2, {Key::Ctrl});
  CHECK(same());
  // PATCH > LIST: ENTER on another patch, DEL, and every line of MENU.
  if (r.s->app().patchScreen().state().page == ui::PatchScreen::Page::Save) r.tap(Key::Esc);
  REQUIRE(r.s->app().patchScreen().state().page == ui::PatchScreen::Page::List);
  r.tap(Key::X);  // the second row
  r.tap(Key::Enter, 2);
  CHECK(same());
  r.tap(Key::Del);
  r.tap(Key::Enter);
  CHECK(same());
  if (r.s->app().patchScreen().confirming()) r.tap(Key::Esc);
  for (int row = 0; row < 5; ++row) {
    r.tap(Key::K7);
    r.tap(Key::X, row);
    r.tap(Key::Enter);
    if (r.s->app().patchScreen().confirming()) r.tap(Key::Enter);
    CHECK(same());
  }
  // CH > RANDOM and its UNDO.
  REQUIRE(r.toTab(Tab::A));
  r.tap(Key::F);  // up from SOURCE: AMP
  r.tap(Key::Enter);
  const auto rows = r.s->app().channelScreen().rows(0);
  const auto it = std::find_if(rows.begin(), rows.end(),
                               [](const ui::ChannelScreen::Row& x) { return x.kind == ui::ChannelScreen::Row::Random; });
  REQUIRE(it != rows.end());
  r.tap(Key::X, static_cast<int>(it - rows.begin()));
  r.tap(Key::Enter);  // SAME MODE
  CHECK(same());
  r.tap(Key::C, 2);  // UNDO
  r.tap(Key::Enter);
  if (r.s->app().channelScreen().questionOpen()) r.tap(Key::Enter);
  CHECK(same());
  CHECK(r.says("av"));  // "saving": the answer to the refused keys
  CHECK(r.synth().edited());
  disk.release();
  REQUIRE(r.until([&] { return !r.synth().edited(); }));
  CHECK_NEAR(gainInFile(r.patch("alpha.json")), 3.0, 1e-6);
  CHECK(readRaw(r.patch("bravo.json")) == bravo);
  CHECK(fs::exists(r.patch("charlie.json")));
  CHECK_EQ(static_cast<int>(std::distance(fs::directory_iterator(root / "Patches"), fs::directory_iterator{})), 3);
  // And everything works again.
  r.synth().waitLoad();
  REQUIRE(r.synth().requestPatch(1));
  REQUIRE(r.until([&] { return r.synth().patchName() == "Bravo"; }));
}

// --- The end of the program -----------------------------------------------------------

TEST(v09929_saving, holding_esc_ends_after_the_save) {
  const fs::path root = dataFolder("quit", {"Alpha"});
  Rig r(root);
  REQUIRE(r.ok);
  r.synth().setPatchGainDb(3.0f);
  REQUIRE(r.openSave());
  Disk disk("alpha.json");
  disk.hold();
  r.pressSave();
  r.s->input().keyDown(Key::Esc, r.now(), r.s->actions());
  r.run(ui::App::kQuitHoldMs + 700.0);
  CHECK(!r.s->quitRequested());  // it waits
  CHECK_NEAR(gainInFile(r.patch("alpha.json")), 0.0, 1e-6);
  disk.release();
  REQUIRE(r.until([&] { return r.s->quitRequested(); }));
  r.s->finish();
  CHECK_NEAR(gainInFile(r.patch("alpha.json")), 3.0, 1e-6);
  RecoveryInfo info;
  CHECK(!readRecovery(root.string(), info));  // it was saved: nothing to recover
}

TEST(v09929_saving, the_end_waits_and_a_failed_save_is_kept_for_recovery) {
  for (const bool fails : {false, true}) {
    const fs::path root = dataFolder(fails ? "end_fail" : "end", {"Alpha"});
    Rig r(root);
    REQUIRE(r.ok);
    r.synth().setPatchGainDb(3.0f);
    REQUIRE(r.openSave());
    Disk disk("alpha.json");
    disk.fail = fails;
    disk.delayMs = 1000;
    r.pressSave();
    r.s->finish();  // SIGTERM, the window closed
    CHECK_NEAR(gainInFile(r.patch("alpha.json")), fails ? 0.0 : 3.0, 1e-6);
    RecoveryInfo info;
    CHECK_EQ(readRecovery(root.string(), info), fails);
    CHECK_EQ(info.hasPatch, fails);
  }
}

// Ended in the middle of a save, before the replacement: the old file is
// there, whole. A child process of this test program is the one that dies.
namespace {

const char* const kChildVar = "OG_SAVING_CHILD";

std::string selfPath() {
#ifdef _WIN32
  wchar_t buf[1024];
  const DWORD n = GetModuleFileNameW(nullptr, buf, 1024);
  return fs::path(std::wstring(buf, n)).string();
#else
  std::error_code ec;
  return fs::read_symlink("/proc/self/exe", ec).string();
#endif
}

void setVar(const char* name, const std::string& value) {
#ifdef _WIN32
  _putenv_s(name, value.c_str());
#else
  if (value.empty()) unsetenv(name);
  else setenv(name, value.c_str(), 1);
#endif
}

}  // namespace

TEST(v09929_saving, zz_child_dies_while_saving) {
  const char* data = std::getenv(kChildVar);
  if (!data || !*data) return;  // only for the test below
  Rig r{fs::path(data)};
  REQUIRE(r.ok);
  r.synth().setPatchGainDb(3.0f);
  REQUIRE(r.openSave());
  setDiskSyncHook([](const std::string& path, bool folder) {
    if (!folder && path.find("alpha.json") != std::string::npos) {
      sleepMs(500);
      std::_Exit(9);  // the fsync has not come back
    }
    return true;
  });
  r.pressSave();
  r.run(5000.0);
  setDiskSyncHook(nullptr);
  CHECK(false);  // it should be gone by now
}

TEST(v09929_saving, stopped_before_the_replacement_the_old_file_is_there) {
  const fs::path root = dataFolder("dies", {"Alpha"});
  const std::string old = readRaw(root / "Patches/alpha.json");
  setVar(kChildVar, root.string());
  std::string cmd = "\"" + selfPath() + "\" v09929_saving.zz_child";
#ifdef _WIN32
  cmd = "\"" + cmd + "\"";  // cmd.exe takes the outer quotes away
#endif
  std::fflush(nullptr);
  const int rc = std::system(cmd.c_str());
  setVar(kChildVar, "");
  CHECK(rc != 0);
  CHECK(readRaw(root / "Patches/alpha.json") == old);
  // The next start has the old patch, and saving works.
  Rig r(root);
  REQUIRE(r.ok);
  CHECK(r.synth().patchName() == "Alpha");
  CHECK_EQ(r.synth().patchCount(), 1);
  r.synth().setPatchGainDb(4.0f);
  REQUIRE(r.openSave());
  r.pressSave();
  REQUIRE(r.until([&] { return !r.synth().edited(); }));
  CHECK_NEAR(gainInFile(root / "Patches/alpha.json"), 4.0, 1e-6);
}

// --- UNDO asks only when something was edited since RANDOM ------------------------------

TEST(v09929_saving, channel_undo_right_after_random_does_not_ask) {
  const fs::path root = dataFolder("undo_ch", {"Alpha"});
  Rig r(root);
  REQUIRE(r.ok);
  REQUIRE(r.toTab(Tab::A));
  r.tap(Key::F);
  r.tap(Key::Enter);
  const auto rows = r.s->app().channelScreen().rows(0);
  const auto it = std::find_if(rows.begin(), rows.end(),
                               [](const ui::ChannelScreen::Row& x) { return x.kind == ui::ChannelScreen::Row::Random; });
  REQUIRE(it != rows.end());
  r.tap(Key::X, static_cast<int>(it - rows.begin()));
  r.tap(Key::Enter);  // SAME MODE
  REQUIRE(r.synth().randomHistoryCount() == 1);
  r.tap(Key::C, 2);  // UNDO
  r.tap(Key::Enter);
  CHECK(!r.s->app().channelScreen().questionOpen());
  CHECK_EQ(r.synth().randomHistoryCount(), 0);
  CHECK(!r.synth().edited());
  // Twice RANDOM, an edit between them: the first undo loses nothing, the
  // second one would lose the edit.
  r.tap(Key::Z, 2);
  r.tap(Key::Enter);
  r.synth().setAmpParam(1, 0, 0.25f);
  r.tap(Key::Enter);
  REQUIRE(r.synth().randomHistoryCount() == 2);
  r.tap(Key::C, 2);
  r.tap(Key::Enter);
  CHECK(!r.s->app().channelScreen().questionOpen());
  CHECK_EQ(r.synth().randomHistoryCount(), 1);
  r.tap(Key::Enter);
  CHECK(r.s->app().channelScreen().questionOpen());
  CHECK_EQ(r.synth().randomHistoryCount(), 1);
  r.tap(Key::Enter);
  CHECK_EQ(r.synth().randomHistoryCount(), 0);
}

TEST(v09929_saving, patch_undo_asks_only_after_an_edit) {
  const fs::path root = dataFolder("undo_patch", {"Alpha"});
  Rig r(root);
  REQUIRE(r.ok);
  REQUIRE(r.toTab(Tab::Patch));
  auto menuUndo = [&] {
    r.tap(Key::K7);
    r.tap(Key::X, 4);
    r.tap(Key::Enter);
  };
  // CH RANDOM leaves the *; undone from PATCH: nothing was edited since.
  REQUIRE(r.synth().randomizeChannel(0, false, 7).ok);
  CHECK(r.synth().edited());
  menuUndo();
  CHECK(!r.s->app().patchScreen().confirming());
  CHECK_EQ(r.synth().randomHistoryCount(), 0);
  // Edited since: asked.
  r.synth().generateRandomPatch(8);
  r.synth().setPatchGainDb(-3.0f);
  menuUndo();
  CHECK(r.s->app().patchScreen().confirming());
  CHECK_EQ(r.synth().randomHistoryCount(), 1);
  r.tap(Key::Enter);
  CHECK(r.synth().patchName() == "Alpha");
}

// --- The camera's photos ------------------------------------------------------------------

// The other screens' saves go the same way: the file in its place after the
// sync, the screen and the keys alive, nothing else saved meanwhile.
TEST(v09929_saving, a_sample_edit_and_a_loop_are_saved_behind_the_screen) {
  const fs::path root = dataFolder("screens", {"Alpha"});
  AudioData a;
  a.channels = 1;
  a.sampleRate = 48000.0;
  a.samples = {std::vector<float>(4800, 0.25f)};
  REQUIRE(saveSampleWav((root / "Samples/kick.wav").string(), a));
  Rig r(root);
  REQUIRE(r.ok);
  std::vector<float> l(256), rr(256), in(256, 0.3f);
  auto wavs = [&] {
    int n = 0;
    for (const auto& e : fs::directory_iterator(root / "Samples"))
      if (e.path().extension() == ".wav") ++n;
    return n;
  };
  // SMP > EDIT: SAVE.
  REQUIRE(r.toTab(Tab::Smp));
  r.s->app().smpScreen().openEdit("Samples/kick.wav", r.now());
  r.run(100.0);
  {
    Disk disk("Samples");
    disk.hold();
    r.tap(Key::K8);
    REQUIRE(waitHeld(disk));
    const int f0 = r.frames;
    r.worstFrame = 0.0;
    r.run(500.0);
    CHECK(r.frames - f0 > 15);
    CHECK(r.worstFrame < 400.0);
    CHECK_EQ(wavs(), 1);
    CHECK(r.says("Saving"));
    r.tap(Key::K8);  // again: one save at a time
    CHECK(r.says("Still saving"));
    disk.release();
    REQUIRE(r.until([&] { return !r.synth().saving(); }));
    r.frame();
    CHECK_EQ(wavs(), 2);
    CHECK(r.says("kick"));
    CHECK(!r.says("Saving"));
  }
  {  // The disk is full: said so, and nothing is left behind.
    r.s->app().smpScreen().openEdit("Samples/kick.wav", r.now());
    r.run(100.0);
    Disk disk("Samples");
    disk.fail = true;
    disk.failErrno = ENOSPC;
    r.tap(Key::K8);
    REQUIRE(r.until([&] { return !r.synth().saving(); }));
    r.frame();
    CHECK_EQ(wavs(), 2);
    for (const std::string& t : {r.s->app().toastText(), r.s->app().smpScreen().message()}) {
      CHECK_PLAIN(t, root);
      CHECK(t.find("storage full") != std::string::npos);
    }
    for (const auto& e : fs::directory_iterator(root / "Samples")) CHECK(e.path().extension() != ".tmp");
  }
  // A loop recorded, then PERF > LOOP > SAVE.
  LooperSettings ls = r.synth().looperSettings();
  ls.source = LooperSource::Mic;
  ls.length = LooperLength::Free;
  ls.quantize = LooperQuantize::Off;
  r.synth().setLooperSettings(ls);
  auto play = [&](int blocks, bool mic) {
    for (int i = 0; i < blocks; ++i) r.s->engine().process(l.data(), rr.data(), 256, mic ? in.data() : nullptr);
    r.frame();
  };
  play(4, false);
  r.tap(Key::Q, 1, {Key::Fn});
  play(60, true);
  REQUIRE(r.synth().looperView().state == LooperState::Rec);
  r.tap(Key::Q, 1, {Key::Fn});
  play(12, false);
  REQUIRE(r.synth().looperView().state == LooperState::Play);
  REQUIRE(r.toTab(Tab::Perf));
  r.tap(Key::Esc);
  r.tap(Key::C, 5);
  r.tap(Key::Enter);
  r.tap(Key::K8);
  REQUIRE(r.s->app().perfScreen().textActive());
  {
    Disk disk("LOOP_001");
    disk.hold();
    r.tap(Key::Enter);
    REQUIRE(r.until([&] {
      play(1, false);
      return disk.waiting() > 0;
    }));
    CHECK(r.synth().loopUnsaved());
    CHECK(!fs::exists(root / "Samples/LOOP_001.wav"));
    r.run(400.0);
    CHECK(r.synth().loopUnsaved());
    disk.fail = true;
    disk.release();
    REQUIRE(r.until([&] { return !r.synth().saving(); }));
    r.frame();
    CHECK(r.synth().loopUnsaved());  // it was not saved: the mark stays
    CHECK_PLAIN(r.s->app().toastText(), root);
    CHECK_PLAIN(r.s->app().perfScreen().message(), root);
    CHECK(!fs::exists(root / "Samples/LOOP_001.wav"));
    CHECK_EQ(wavs(), 2);
  }
}

TEST(v09929_saving, a_photo_takes_its_place_after_the_sync) {
  const fs::path dir = freshDir("photo");
  fs::path pic;
  for (const auto& e : fs::directory_iterator(fs::path(OG_SOURCE_DIR) / "assets" / "images"))
    if (e.is_regular_file() && (pic.empty() || e.path() < pic)) pic = e.path();
  REQUIRE(!pic.empty());
  const fs::path target = dir / "CAM_001.jpg";
  Disk disk("CAM_001.jpg", target);
  ui::StillCamera cam(pic.string());
  cam.start();
  cam.shoot(target.string());
  ui::Camera::Shot shot;
  const auto t0 = Clock::now();
  while (!cam.takeShot(shot) && msSince(t0) < 5000.0) sleepMs(5);
  CHECK(shot.ok);
  CHECK(readRaw(target) == readRaw(pic));
  const auto calls = disk.calls();
  REQUIRE(calls.size() == 2);
  CHECK(!calls[0].folder);
  CHECK(calls[0].path == target.string() + ".tmp");
  CHECK(calls[0].target.empty());  // not there yet
  CHECK(calls[1].folder);
  CHECK(calls[1].target == readRaw(pic));
  // A disk that fails: no photo, and it is said.
  disk.fail = true;
  cam.shoot((dir / "CAM_001.jpg.2").string());
  while (!cam.takeShot(shot) && msSince(t0) < 10000.0) sleepMs(5);
  CHECK(!shot.ok);
  CHECK(!fs::exists(dir / "CAM_001.jpg.2"));
}

// --- The Web ------------------------------------------------------------------------------

namespace {

#ifdef _WIN32
using Sock = SOCKET;
void closeSock(Sock s) { closesocket(s); }
#else
using Sock = int;
void closeSock(Sock s) { close(s); }
#endif

struct Resp {
  int status = 0;
  std::string body;
  std::string cookie;
};

Resp call(int port, const std::string& method, const std::string& path, const std::string& body = "",
          const std::string& cookie = "", const std::string& saveId = "") {
  Resp r;
  Sock s = socket(AF_INET, SOCK_STREAM, 0);
  if (s == static_cast<Sock>(-1)) return r;
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<uint16_t>(port));
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
    closeSock(s);
    return r;
  }
  std::string req = method + " " + path + " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) +
                    "\r\nConnection: close\r\nX-OG-Web: 1\r\n";
  if (!cookie.empty()) req += "Cookie: " + cookie + "\r\n";
  if (!saveId.empty()) req += "X-OG-Save: " + saveId + "\r\n";
  if (method == "POST") req += "Content-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n";
  req += "\r\n" + body;
  size_t off = 0;
  while (off < req.size()) {
    const int n = send(s, req.data() + off, static_cast<int>(req.size() - off), 0);
    if (n <= 0) break;
    off += static_cast<size_t>(n);
  }
  std::string raw;
  char buf[8192];
  for (;;) {
    const int n = recv(s, buf, sizeof buf, 0);
    if (n <= 0) break;
    raw.append(buf, static_cast<size_t>(n));
  }
  closeSock(s);
  const size_t sep = raw.find("\r\n\r\n");
  if (sep == std::string::npos) return r;
  const std::string hdr = raw.substr(0, sep);
  r.body = raw.substr(sep + 4);
  const size_t sp = hdr.find(' ');
  if (sp != std::string::npos) r.status = std::atoi(hdr.c_str() + sp + 1);
  const size_t ck = hdr.find("Set-Cookie: ");
  if (ck != std::string::npos) r.cookie = hdr.substr(ck + 12, std::min(hdr.find(';', ck), hdr.find("\r\n", ck)) - (ck + 12));
  return r;
}

// The Web server with the device's frames on a thread of the test.
struct WebRig {
  fs::path root;
  Engine engine;
  std::unique_ptr<Synth> synth;
  platform::WebServer server;
  std::mutex ui;  // the synth belongs to who holds it
  std::atomic<bool> run{true};
  std::atomic<int> frames{0};
  std::thread thread;
  int port = 0;
  std::string cookie;
  WebRig(const char* tag, const std::vector<std::string>& names) : root(dataFolder(tag, names)) {
    engine.prepare(48000.0, 256);
    synth = std::make_unique<Synth>(engine);
    synth->setSettingsDir(root.string());
    synth->scanData(root.string());
    synth->selectPatch(0);
    synth->setBackgroundEdits(true);  // as the app
    platform::WebServerConfig cfg;
    cfg.paths.dataDir = root.string();
    cfg.paths.factoryDir = (fs::path(OG_SOURCE_DIR) / "patches" / "factory").string();
    cfg.paths.webDir = (fs::path(OG_SOURCE_DIR) / "assets" / "web").string();
    cfg.langDir = langDir();
    cfg.port = 0;
    cfg.bindAddr = "127.0.0.1";
    cfg.fixedPinForTest = "246810";
    std::string err;
    if (!server.start(cfg, &err)) return;
    port = server.boundPort();
    server.pumpUi(*synth, 100.0, 5, 0.0f, 0.0f);
    thread = std::thread([this] {
      double ms = 110.0;
      std::vector<float> l(256), r(256);
      while (run.load(std::memory_order_relaxed)) {
        {
          std::lock_guard<std::mutex> lk(ui);
          engine.process(l.data(), r.data(), 256);
          synth->pollLoad();
          server.pumpUi(*synth, ms, 5, 0.0f, 0.0f);
        }
        ++frames;
        ms += 10.0;
        sleepMs(5);
      }
    });
    cookie = call(port, "POST", "/api/auth/login", R"({"pin":"246810"})").cookie;
  }
  ~WebRig() {
    run.store(false);
    if (thread.joinable()) thread.join();
    server.stop();
  }
  std::future<Resp> later(const std::string& method, const std::string& path, const std::string& body, const std::string& id = "") {
    return std::async(std::launch::async, [this, method, path, body, id] { return call(port, method, path, body, cookie, id); });
  }
  Resp now(const std::string& method, const std::string& path, const std::string& body = "") {
    return call(port, method, path, body, cookie);
  }
  int patchFiles() const {
    return static_cast<int>(std::distance(fs::directory_iterator(root / "Patches"), fs::directory_iterator{}));
  }
  void edit(float gain) {
    std::lock_guard<std::mutex> lk(ui);
    synth->setPatchGainDb(gain);
  }
  template <class F>
  auto with(F f) {
    std::lock_guard<std::mutex> lk(ui);
    return f(*synth);
  }
};

bool pending(const std::future<Resp>& f, int ms) { return f.wait_for(std::chrono::milliseconds(ms)) != std::future_status::ready; }


}  // namespace

TEST(v09929_saving, the_web_answers_when_it_is_written_and_refuses_meanwhile) {
  WebRig w("web", {"Alpha", "Bravo", "Charlie"});
  REQUIRE(!w.cookie.empty());
  {
    std::ofstream f(w.root / "Images/pic.png", std::ios::binary);
    f << "x";
  }
  w.edit(3.0f);
  const std::string bravo = readRaw(w.root / "Patches/bravo.json");
  Disk disk("alpha.json");
  disk.hold();
  const std::string body = R"({"name":"Alpha","category":"PAD","tags":["one"],"author":"","overwrite":true,"file":"alpha.json"})";
  std::future<Resp> save = w.later("POST", "/api/patches/save", body);
  REQUIRE(waitHeld(disk));
  const int f0 = w.frames.load();
  CHECK(pending(save, 5000));                // longer than the 4 s after which a command counts as "busy"
  CHECK(w.frames.load() - f0 > 50);          // the device's frames went on
  CHECK_NEAR(gainInFile(w.root / "Patches/alpha.json"), 0.0, 1e-6);
  CHECK(w.with([](Synth& s) { return s.edited(); }));
  CHECK(RESPONSE_JSON(w.now("GET", "/api/state").body).value("saving", false));
  // Everything that would get in the way: refused, and said why.
  const struct {
    const char *method, *path, *body;
  } ops[] = {
      {"POST", "/api/patches/save", R"({"name":"Alpha","category":"PAD","tags":[],"author":"","overwrite":true,"file":"alpha.json"})"},
      {"POST", "/api/patches/save", R"({"name":"Other","category":"","tags":[],"author":"","overwrite":false})"},
      {"POST", "/api/patches/load", R"({"index":1,"file":"bravo.json","force":true})"},
      {"POST", "/api/patches/step", R"({"dir":1,"force":true})"},
      {"POST", "/api/patches/new", R"({"force":true})"},
      {"POST", "/api/patches/random", R"({"force":true})"},
      {"POST", "/api/patches/random_undo", R"({"force":true})"},
      {"POST", "/api/patches/1/duplicate", R"({"file":"bravo.json"})"},
      {"POST", "/api/patches/1/meta", R"({"name":"Renamed","category":"PAD","tags":[],"author":"","file":"bravo.json"})"},
      {"DELETE", "/api/patches/1?file=bravo.json", ""},
      {"POST", "/api/files/rename", R"({"path":"Images/pic.png","newName":"pic2"})"},
      {"DELETE", "/api/files?path=Images/pic.png", ""},
  };
  for (const auto& op : ops) {
    const Resp r = w.now(op.method, op.path, op.body);
    CHECK_EQ(r.status, 409);
    const json j = json::parse(r.body, nullptr, false);
    if (r.status != 409 || !j.is_object() || !j.value("saving", false)) std::printf("    %s %s: %d %s\n", op.method, op.path, r.status, r.body.c_str());
    CHECK(j.is_object() && j.value("saving", false));
  }
  CHECK(pending(save, 100));
  CHECK(readRaw(w.root / "Patches/bravo.json") == bravo);
  CHECK_EQ(w.patchFiles(), 4);  // three patches and the temporary file
  CHECK(fs::exists(w.root / "Images/pic.png"));
  CHECK(w.with([](Synth& s) { return s.patchName(); }) == "Alpha");
  // Playing on the edit: it stays unsaved.
  w.edit(-6.0f);
  disk.release();
  const Resp done = save.get();
  CHECK_EQ(done.status, 200);
  CHECK(RESPONSE_JSON(done.body).value("ok", false));
  CHECK_NEAR(gainInFile(w.root / "Patches/alpha.json"), 3.0, 1e-6);
  CHECK(w.with([](Synth& s) { return s.edited(); }));
  CHECK_EQ(w.patchFiles(), 3);
  CHECK_EQ(w.now("POST", "/api/patches/1/duplicate", R"({"file":"bravo.json"})").status, 200);
  CHECK_EQ(w.patchFiles(), 4);
}

TEST(v09929_saving, the_web_is_told_of_a_failure) {
  WebRig w("web_fail", {"Alpha"});
  REQUIRE(!w.cookie.empty());
  w.edit(3.0f);
  Disk disk("alpha.json");
  disk.fail = true;
  disk.hold();
  std::future<Resp> save =
      w.later("POST", "/api/patches/save", R"({"name":"Alpha","category":"","tags":[],"author":"","overwrite":true,"file":"alpha.json"})");
  REQUIRE(waitHeld(disk));
  const int f0 = w.frames.load();
  CHECK(pending(save, 400));
  CHECK(w.frames.load() > f0 + 5);
  disk.release();
  const Resp r = save.get();
  CHECK_EQ(r.status, 500);
  CHECK(!RESPONSE_JSON(r.body).value("ok", true));
  CHECK_NEAR(gainInFile(w.root / "Patches/alpha.json"), 0.0, 1e-6);
  CHECK(w.with([](Synth& s) { return s.edited(); }));
}

TEST(v09929_saving, the_web_is_told_why_and_never_where) {
  WebRig w("web_why", {"Alpha", "Bravo"});
  REQUIRE(!w.cookie.empty());
  AudioData a;
  a.channels = 1;
  a.sampleRate = 48000.0;
  a.samples = {std::vector<float>(48000, 0.0f)};
  for (size_t i = 0; i < a.samples[0].size(); ++i) a.samples[0][i] = 0.5f * static_cast<float>(std::sin(2.0 * 3.14159265 * 200.0 * static_cast<double>(i) / 48000.0));
  REQUIRE(saveSampleWav((w.root / "Samples/tone.wav").string(), a));
  w.edit(3.0f);
  Disk disk("");  // every file
  disk.fail = true;
  const struct {
    const char *path, *body, *what;
  } ops[] = {
      {"/api/patches/save", R"({"name":"Alpha","category":"","tags":[],"author":"","overwrite":true,"file":"alpha.json"})", "save"},
      {"/api/patches/save", R"({"name":"Charlie","category":"","tags":[],"author":"","overwrite":false})", "save"},
      {"/api/patches/1/duplicate", R"({"file":"bravo.json"})", "copy"},
      {"/api/patches/1/meta", R"({"name":"Bravo","category":"PAD","tags":[],"author":"","file":"bravo.json"})", "save"},
      {"/api/waves/sample_edit", R"({"action":"process","path":"Samples/tone.wav","name":"tone_b","kind":"normalize"})", "save"},
      {"/api/waves/table_maker", R"({"action":"save_table","path":"Samples/tone.wav","name":"tone_t","start":0,"end":1})", "save"},
  };
  const struct {
    int e;
    const char* reason;
  } whys[] = {{ENOSPC, "full"}, {EROFS, "denied"}, {EIO, "storage"}, {0, ""}};
  for (const auto& op : ops)
    for (const auto& y : whys) {
      disk.failErrno = y.e;
      const Resp r = w.now("POST", op.path, op.body);
      const json j = json::parse(r.body, nullptr, false);
      const bool good = r.status == 500 && j.is_object() && j.value("saveFailed", false) && j.value("reason", "?") == y.reason && j.value("what", "") == op.what;
      if (!good) std::printf("    %s: %d %s\n", op.path, r.status, r.body.c_str());
      CHECK(good);
      CHECK_PLAIN(j.is_object() ? j.value("error", "") : r.body, w.root);
    }
  CHECK_EQ(w.patchFiles(), 2);
  CHECK_EQ(static_cast<int>(std::distance(fs::directory_iterator(w.root / "Tables"), fs::directory_iterator{})), 0);
  // A name that is taken is not a failure of the disk: said as before.
  const Resp taken = w.now("POST", "/api/files/rename", R"({"path":"Samples/tone.wav","newName":"tone"})");
  CHECK(!RESPONSE_JSON(taken.body).contains("saveFailed"));
}

TEST(v09929_saving, a_save_asked_for_again_is_done_once) {
  // The page lost the connection and asks what became of its save, or sends
  // it again: the same save, never a second file.
  WebRig w("web_once", {"Alpha"});
  REQUIRE(!w.cookie.empty());
  w.edit(3.0f);
  Disk disk("bravo.json");
  disk.hold();
  const std::string body = R"({"name":"Bravo","category":"","tags":[],"author":"","overwrite":false})";
  std::future<Resp> first = w.later("POST", "/api/patches/save", body, "page1-7");
  REQUIRE(waitHeld(disk));
  const Resp ask = w.now("GET", "/api/save?id=page1-7");
  CHECK_EQ(ask.status, 200);
  CHECK(RESPONSE_JSON(ask.body).value("saving", false));
  std::future<Resp> again = w.later("POST", "/api/patches/save", body, "page1-7");
  CHECK(pending(again, 300));
  disk.release();
  const Resp a = first.get(), b = again.get();
  CHECK_EQ(a.status, 200);
  CHECK_EQ(b.status, 200);
  CHECK(a.body == b.body);
  CHECK_EQ(w.patchFiles(), 2);
  const Resp after = w.now("GET", "/api/save?id=page1-7");
  CHECK_EQ(after.status, 200);
  const json j = json::parse(after.body, nullptr, false);
  REQUIRE(j.is_object());
  CHECK(!j.value("saving", true));
  CHECK_EQ(j.value("status", 0), 200);
  CHECK(j.contains("result") && j["result"].is_object() && j["result"].value("ok", false));
  CHECK_EQ(w.now("GET", "/api/save?id=never").status, 404);
}

TEST(v09929_saving, a_save_on_the_device_is_respected_by_the_web) {
  WebRig w("web_dev", {"Alpha", "Bravo"});
  REQUIRE(!w.cookie.empty());
  Disk disk("Images");
  disk.hold();
  // A picture painted in the browser is being written (an HTTP thread) ...
  const Resp begin = w.now("POST", "/api/paint/begin", R"({"slot":1,"mode":"blank","cols":64})");
  REQUIRE(begin.status == 200);
  const uint64_t sid = RESPONSE_JSON(begin.body).value("session", uint64_t{0});
  std::future<Resp> commit = w.later("POST", "/api/paint/commit", "{\"session\":" + std::to_string(sid) + "}");
  REQUIRE(waitHeld(disk));
  // ... so the patch it goes into is not changed for another one.
  CHECK(w.with([](Synth& s) {
    std::string err;
    return !s.requestPatch(1, &err);
  }));
  const Resp load = w.now("POST", "/api/patches/load", R"({"index":1,"file":"bravo.json","force":true})");
  CHECK_EQ(load.status, 409);
  disk.release();
  CHECK_EQ(commit.get().status, 200);
  CHECK(w.with([](Synth& s) { return s.patchName(); }) == "Alpha");
  CHECK_EQ(w.now("POST", "/api/patches/load", R"({"index":1,"file":"bravo.json","force":true})").status, 200);
}

TEST(v09929_saving, the_web_undo_asks_only_after_an_edit) {
  WebRig w("web_undo", {"Alpha"});
  REQUIRE(!w.cookie.empty());
  w.with([](Synth& s) { return s.randomizeChannel(0, false, 9).ok; });
  CHECK_EQ(w.now("POST", "/api/patches/random_undo", "{}").status, 200);
  CHECK_EQ(w.with([](Synth& s) { return s.randomHistoryCount(); }), 0);
  w.with([](Synth& s) { return s.randomizeChannel(0, false, 10).ok; });
  w.edit(-3.0f);
  const Resp r = w.now("POST", "/api/patches/random_undo", "{}");
  CHECK_EQ(r.status, 409);
  CHECK(RESPONSE_JSON(r.body).value("unsaved", false));
}
