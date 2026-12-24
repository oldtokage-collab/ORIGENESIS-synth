// store-deb (SPEC 16, 17; STORE_PLAN 2, 3): the Store package's layout
// (/usr/share/APPLaunch/bin/og_zero + share/origenesis/{factory,web,fonts}),
// the first start that fills the data folder from the factory copy
// (.factory_version), updates that add only new factory files, and the
// program's languages read from its own copy.
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "config.h"
#include "file_util.h"
#include "first_run.h"
#include "gfx/font.h"
#include "i18n.h"
#include "paths.h"
#include "session.h"
#include "shot.h"
#include "synth.h"
#include "test.h"

using namespace og;

// CHECK_EQ prints numbers only; strings are shown as they are.
#define CHECK_STR(a, b)                                                                          \
  do {                                                                                           \
    const std::string og_sa_ = (a);                                                              \
    const std::string og_sb_ = (b);                                                              \
    if (og_sa_ != og_sb_)                                                                        \
      ogtest::fail(__FILE__, __LINE__, std::string("CHECK_STR(" #a ", " #b "): ") + og_sa_ + " vs " + og_sb_); \
  } while (0)

namespace {

namespace fs = std::filesystem;

void writeRaw(const fs::path& p, const std::string& data) {
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  std::ofstream f(p, std::ios::binary);
  CHECK(static_cast<bool>(f));
  f.write(data.data(), static_cast<std::streamsize>(data.size()));
}

std::string readRaw(const fs::path& p) {
  std::string out;
  if (!readTextFile(p.string(), out)) return "<missing>";
  return out;
}

fs::path freshDir(const char* name) {
  const fs::path root = fs::path(OG_TEST_TMP_DIR) / name;
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root, ec);
  return root;
}

// The Store tree under `root`: APPLaunch/bin/og_zero (a stand-in) and
// APPLaunch/share/origenesis/factory with all six folders.
struct StoreTree {
  fs::path bin, share, factory, data;
  std::string program() const { return (bin / "og_zero").string(); }
};

StoreTree makeStoreTree(const fs::path& root) {
  StoreTree t;
  t.bin = root / "usr/share/APPLaunch/bin";
  t.share = root / "usr/share/APPLaunch/share/origenesis";
  t.factory = t.share / "factory";
  t.data = root / "home/ORIGENESIS";
  writeRaw(t.bin / "og_zero", "stand-in");
  writeRaw(t.factory / "Patches/01_A.json", "{\"factory\":\"A\"}");
  writeRaw(t.factory / "Samples/s.wav", "sample-s");
  writeRaw(t.factory / "Tapes/Set/t1.wav", "tape-1");
  writeRaw(t.factory / "Images/i.png", "image-i");
  writeRaw(t.factory / "Tables/x.wav", "table-x");
  writeRaw(t.factory / "Lang/en.json", "{\"language\":\"English\",\"strings\":{}}");
  return t;
}

AppPaths storePaths(const StoreTree& t) { return resolveAppPaths(t.data.string(), t.program()); }

}  // namespace

TEST(store, paths_packaged_only_in_store_layout) {
  const fs::path root = freshDir("store_paths");
  const StoreTree t = makeStoreTree(root);
  const AppPaths p = storePaths(t);
  CHECK(p.packaged);
  CHECK(fs::equivalent(p.factoryDir, t.factory));
  CHECK_STR(p.factoryVersionFile(), joinPath(t.data.string(), ".factory_version"));
  // The developer's layout (~/ORIGENESIS/bin/factory) is not the Store's.
  const fs::path dev = root / "dev/ORIGENESIS";
  fs::create_directories(dev / "bin");
  fs::copy(t.factory, dev / "bin/factory", fs::copy_options::recursive);
  const AppPaths d = resolveAppPaths(dev.string(), (dev / "bin/og_zero").string());
  CHECK(isValidFactoryDir(d.factoryDir));
  CHECK(!d.packaged);
  // An explicit --factory is not either.
  CHECK(!resolveAppPaths(t.data.string(), t.program(), t.factory.string()).packaged);
}

TEST(store, fonts_found_in_share_origenesis) {
  const fs::path root = freshDir("store_fonts");
  const StoreTree t = makeStoreTree(root);
  writeRaw(t.share / "fonts" / ui::faceFile(ui::Face::Mono), "font");
  CHECK(fs::equivalent(ui::findFontDir("", t.program()), t.share / "fonts"));
  CHECK_STR(ui::findFontDir("/given", t.program()), std::string("/given"));
}

TEST(store, seed_first_start_copies_missing_files_only) {
  const fs::path root = freshDir("store_seed_first");
  const StoreTree t = makeStoreTree(root);
  writeRaw(t.data / "og_zero.log", "launch.sh: start\n");  // the wrapper made the folder already
  writeRaw(t.data / "Samples/s.wav", "the user's own s.wav");
  const AppPaths p = storePaths(t);

  const FactorySeedResult r = seedFactoryData(p, "1.0");
  CHECK(r.ok());
  CHECK(r.checked);
  CHECK(r.firstRun);
  CHECK_EQ(r.copied, 4);  // s.wav was there: kept
  CHECK_STR(readRaw(t.data / "Samples/s.wav"), std::string("the user's own s.wav"));
  CHECK_STR(readRaw(t.data / "Patches/01_A.json"), std::string("{\"factory\":\"A\"}"));
  CHECK_STR(readRaw(t.data / "Tapes/Set/t1.wav"), std::string("tape-1"));
  CHECK(fs::exists(t.data / "Images/i.png"));
  CHECK(fs::exists(t.data / "Tables/x.wav"));
  CHECK(!fs::exists(t.data / "Lang"));  // the program reads its own languages
  CHECK(!fs::exists(t.data / "bin"));
  const std::string ver = readRaw(t.data / ".factory_version");
  CHECK(ver.rfind("1.0\n", 0) == 0);
  CHECK(ver.find("Samples/s.wav\n") != std::string::npos);
  CHECK(ver.find("Tapes/Set/t1.wav\n") != std::string::npos);
  // No temporary files are left.
  for (const auto& e : fs::recursive_directory_iterator(t.data)) CHECK(e.path().extension() != ".tmp");

  // The next start: nothing to do.
  const FactorySeedResult again = seedFactoryData(p, "1.0");
  CHECK(!again.checked);
  CHECK_EQ(again.copied, 0);
}

TEST(store, seed_update_adds_only_new_factory_files) {
  const fs::path root = freshDir("store_seed_update");
  const StoreTree t = makeStoreTree(root);
  const AppPaths p = storePaths(t);
  CHECK(seedFactoryData(p, "1.0").ok());
  // The user edits one factory patch and deletes a factory sample.
  writeRaw(t.data / "Patches/01_A.json", "{\"edited\":true}");
  fs::remove(t.data / "Samples/s.wav");
  // The new version brings one more patch.
  writeRaw(t.factory / "Patches/02_B.json", "{\"factory\":\"B\"}");

  const FactorySeedResult r = seedFactoryData(p, "1.1");
  CHECK(r.ok());
  CHECK(r.checked);
  CHECK(!r.firstRun);
  CHECK_STR(r.previousVersion, std::string("1.0"));
  CHECK_EQ(r.copied, 1);
  REQUIRE(r.added.size() == 1u);
  CHECK_STR(r.added[0], std::string("Patches/02_B.json"));
  CHECK_STR(readRaw(t.data / "Patches/01_A.json"), std::string("{\"edited\":true}"));
  CHECK(!fs::exists(t.data / "Samples/s.wav"));  // deleted on purpose: stays deleted
  CHECK(readRaw(t.data / ".factory_version").rfind("1.1\n", 0) == 0);

  // A rebuilt package with the same version but a new file: added too.
  writeRaw(t.factory / "Tables/y.wav", "table-y");
  const FactorySeedResult same = seedFactoryData(p, "1.1");
  CHECK(same.checked);
  CHECK_EQ(same.copied, 1);
  CHECK_STR(readRaw(t.data / "Tables/y.wav"), std::string("table-y"));
}

TEST(store, seed_without_space_copies_nothing_and_retries) {
  const fs::path root = freshDir("store_seed_space");
  const StoreTree t = makeStoreTree(root);
  const AppPaths p = storePaths(t);
  const FactorySeedResult r = seedFactoryData(p, "1.0", 1024 * 1024);  // 1 MiB free
  CHECK(r.noSpace);
  CHECK(!r.ok());
  CHECK_EQ(r.copied, 0);
  CHECK(r.neededBytes > kFactorySafetyMarginBytes);
  CHECK(!fs::exists(t.data / "Patches/01_A.json"));
  CHECK(!fs::exists(t.data / ".factory_version"));
  // Space again at the next start: all of it.
  const FactorySeedResult ok = seedFactoryData(p, "1.0", 1LL << 40);
  CHECK(ok.ok());
  CHECK(ok.firstRun);
  CHECK_EQ(ok.copied, 5);
}

TEST(store, seed_after_power_cut_finishes) {
  const fs::path root = freshDir("store_seed_cut");
  const StoreTree t = makeStoreTree(root);
  const AppPaths p = storePaths(t);
  // As a power cut during the first start leaves it: two files done, one
  // half-written temporary file, no .factory_version.
  writeRaw(t.data / "Patches/01_A.json", "{\"factory\":\"A\"}");
  writeRaw(t.data / "Images/i.png", "image-i");
  writeRaw(t.data / "Samples/s.wav.tmp", "sam");
  const FactorySeedResult r = seedFactoryData(p, "1.0");
  CHECK(r.ok());
  CHECK(r.firstRun);
  CHECK_EQ(r.copied, 3);
  CHECK_STR(readRaw(t.data / "Samples/s.wav"), std::string("sample-s"));
  CHECK(!fs::exists(t.data / "Samples/s.wav.tmp"));
  CHECK(fs::exists(t.data / ".factory_version"));
}

TEST(store, seed_needs_a_valid_factory_copy) {
  const fs::path root = freshDir("store_seed_invalid");
  AppPaths p;
  p.dataDir = (root / "data").string();
  p.factoryDir = (root / "nothing").string();
  const FactorySeedResult r = seedFactoryData(p, "1.0");
  CHECK(!r.checked);
  CHECK(r.ok());
  CHECK(!fs::exists(root / "data"));
}

TEST(store, languages_of_the_program_win) {
  const fs::path root = freshDir("store_lang");
  const fs::path prog = root / "factory/Lang";
  const fs::path data = root / "data";
  writeRaw(prog / "en.json", "{\"language\":\"English\",\"strings\":{\"t.k\":\"new\",\"t.only_new\":\"N\"}}");
  writeRaw(prog / "ja.json", "{\"language\":\"JA\",\"font\":\"jp\",\"strings\":{\"t.k\":\"shin\"}}");
  // Left over from an older program, and a language the user added.
  writeRaw(data / "Lang/en.json", "{\"language\":\"English\",\"strings\":{\"t.k\":\"old\"}}");
  writeRaw(data / "Lang/xx.json", "{\"language\":\"Extra\",\"strings\":{\"t.k\":\"extra\"}}");

  ui::setProgramLangDir(prog.string());
  CHECK_STR(ui::programLangDir(), prog.string());
  const std::string dir = ui::findLangDir(data.string());
  CHECK(fs::path(dir).lexically_normal() == (data / "Lang").lexically_normal());
  CHECK(ui::setLanguage(dir, "en"));
  CHECK_STR(ui::tr("t.k"), std::string("new"));
  CHECK_STR(ui::tr("t.only_new"), std::string("N"));  // not shown as its id
  CHECK(ui::setLanguage(dir, "ja"));
  CHECK_STR(ui::tr("t.k"), std::string("shin"));
  CHECK(ui::setLanguage(dir, "xx"));
  CHECK_STR(ui::languageCode(), std::string("xx"));
  CHECK_STR(ui::tr("t.k"), std::string("extra"));
  const std::vector<ui::LanguageInfo> langs = ui::listLanguages(dir);
  REQUIRE(langs.size() == 3u);
  CHECK_STR(langs[0].code, std::string("en"));
  CHECK_STR(langs[1].code, std::string("ja"));
  CHECK_STR(langs[2].code, std::string("xx"));
  // A data folder without Lang/ at all (the Store's first start).
  const fs::path bare = root / "bare";
  fs::create_directories(bare);
  CHECK(ui::setLanguage(ui::findLangDir(bare.string()), "ja"));
  CHECK_STR(ui::tr("t.k"), std::string("shin"));

  ui::setProgramLangDir("");
  CHECK(ui::setLanguage(ui::findLangDir(""), "en"));
}

TEST(store, session_first_start_from_store_layout) {
  const fs::path root = freshDir("store_session");
  StoreTree t;
  t.bin = root / "usr/share/APPLaunch/bin";
  t.share = root / "usr/share/APPLaunch/share/origenesis";
  t.factory = t.share / "factory";
  t.data = root / "home/ORIGENESIS";
  writeRaw(t.bin / "og_zero", "stand-in");
  const fs::path src(OG_SOURCE_DIR);
  fs::create_directories(t.factory);
  fs::copy(src / "patches/factory", t.factory / "Patches", fs::copy_options::recursive);
  fs::copy(src / "assets/samples", t.factory / "Samples", fs::copy_options::recursive);
  fs::copy(src / "assets/images", t.factory / "Images", fs::copy_options::recursive);
  fs::copy(src / "assets/tables", t.factory / "Tables", fs::copy_options::recursive);
  fs::create_directories(t.factory / "Tapes");  // 13 MB: not needed here
  fs::copy(src / "lang", t.factory / "Lang", fs::copy_options::recursive);

  platform::Options o;
  o.data = t.data.string();
  o.fonts = (src / "assets/fonts").string();
  o.lang = "ja";
  o.splash = 0;  // v0.99.36: the keys and the frames are the app's
  o.audio = false;
  {
    platform::Session s("test", o);
    REQUIRE(s.init(t.program().c_str()));
    CHECK(s.synth().patchCount() >= 19);
    CHECK(fs::exists(t.data / ".factory_version"));
    CHECK(fs::exists(t.data / "Patches/01_Concert_Grand_Piano.json"));
    CHECK(!fs::exists(t.data / "Lang"));
    CHECK(fs::equivalent(ui::programLangDir(), t.factory / "Lang"));
    CHECK_STR(ui::languageCode(), std::string("ja"));
    CHECK(ui::tr("seed.first") != std::string("seed.first"));
  }
  ui::setProgramLangDir("");
  CHECK(ui::setLanguage(ui::findLangDir(""), "en"));
}
