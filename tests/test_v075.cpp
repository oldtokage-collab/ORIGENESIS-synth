// v0.75: saving over an existing file (writeFileAtomic replaced the file on
// POSIX only; on Windows the second save of a file failed).
#include <cstdio>
#include <cstring>
#include <string>

#include "core/patch.h"
#include "file_util.h"
#include "patch_json.h"
#include "settings.h"
#include "test.h"

using namespace og;

namespace {

std::string tmpPath(const char* name) {
  return std::string(OG_TEST_TMP_DIR) + "/" + name;
}

}  // namespace

TEST(save, write_file_atomic_twice) {
  const std::string path = tmpPath("save_twice.txt");
  std::string err, text;
  REQUIRE(writeFileAtomic(path, "first", &err));
  REQUIRE(writeFileAtomic(path, "second, longer", &err));
  CHECK(err.empty());
  REQUIRE(readTextFile(path, text));
  CHECK(text == "second, longer");
  REQUIRE(writeFileAtomic(path, "3", &err));  // shorter: no leftover bytes
  REQUIRE(readTextFile(path, text));
  CHECK(text == "3");
  CHECK(!readTextFile(path + ".tmp", text));  // temp file is gone
  // The file is left in place, so the next run starts with it existing.
}

TEST(save, patch_settings_and_pattern_twice) {
  std::string err;
  const std::string patchPath = tmpPath("save_twice_patch.json");
  Patch p;
  std::strcpy(p.name.data(), "First");
  REQUIRE(savePatchFile(patchPath, p, &err));
  std::strcpy(p.name.data(), "Second");
  REQUIRE(savePatchFile(patchPath, p, &err));
  Patch q;
  REQUIRE(loadPatchFile(patchPath, q).ok);
  CHECK(std::string(q.name.data()) == "Second");

  const std::string settingsPath = tmpPath("save_twice_settings.json");
  Settings s;
  s.tempo = 90.0;
  REQUIRE(saveSettingsFile(settingsPath, s, &err));
  s.tempo = 133.0;
  REQUIRE(saveSettingsFile(settingsPath, s, &err));
  Settings t;
  REQUIRE(loadSettingsFile(settingsPath, t).ok);
  CHECK_NEAR(t.tempo, 133.0, 1e-9);

  const std::string patternPath = tmpPath("save_twice_pattern.json");
  StepPattern a;
  a.length = 5;
  REQUIRE(savePatternFile(patternPath, a, &err));
  a.length = 11;
  REQUIRE(savePatternFile(patternPath, a, &err));
  StepPattern b;
  REQUIRE(loadPatternFile(patternPath, b).ok);
  CHECK_EQ(b.length, 11);
}

TEST(save, failed_replace_keeps_the_old_file) {
  // The target is a folder: the replace fails, the error says so and the
  // temp file is removed.
  std::string err;
  CHECK(!writeFileAtomic(OG_TEST_TMP_DIR, "data", &err));
  CHECK(!err.empty());
  std::string text;
  CHECK(!readTextFile(std::string(OG_TEST_TMP_DIR) + ".tmp", text));
}
