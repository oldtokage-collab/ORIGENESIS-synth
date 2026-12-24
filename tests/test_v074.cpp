// v0.74: path helpers ('/' and '\' separators, drive letters) and resource
// paths resolved against the data folder.
#include <string>

#include "core/patch.h"
#include "core/prepared_patch.h"
#include "file_util.h"
#include "patch_json.h"
#include "resource_loader.h"
#include "test.h"

using namespace og;

TEST(paths, absolute_paths) {
  CHECK(isAbsolutePath("/home/og/x.wav"));
  CHECK(isAbsolutePath("\\Samples\\x.wav"));
  CHECK(isAbsolutePath("\\\\server\\share\\x.wav"));
  CHECK(isAbsolutePath("C:/Users/og/x.wav"));
  CHECK(isAbsolutePath("c:\\Users\\og\\x.wav"));
  CHECK(isAbsolutePath("D:x.wav"));
  CHECK(!isAbsolutePath(""));
  CHECK(!isAbsolutePath("Samples/x.wav"));
  CHECK(!isAbsolutePath("..\\samples\\x.wav"));
  CHECK(!isAbsolutePath("./x.wav"));
  CHECK(!isAbsolutePath("1:x.wav"));
}

TEST(paths, parent_and_file_name) {
  CHECK(parentPath("assets/patches/v0.3/a.json") == "assets/patches/v0.3");
  CHECK(parentPath(".\\assets\\patches\\v0.3\\a.json") == ".\\assets\\patches\\v0.3");
  CHECK(parentPath("C:\\og/patches\\a.json") == "C:\\og/patches");
  CHECK(parentPath("/a.json") == "/");
  CHECK(parentPath("a.json") == "");
  CHECK(fileName("assets\\patches/a.json") == "a.json");
  CHECK(fileName("C:\\out\\b.wav") == "b.wav");
  CHECK(fileName("b.wav") == "b.wav");
}

TEST(paths, join) {
  CHECK(joinPath("assets", "Samples/x.wav") == "assets/Samples/x.wav");
  CHECK(joinPath("assets/", "Samples/x.wav") == "assets/Samples/x.wav");
  CHECK(joinPath(".\\assets\\patches", "../x.json") == ".\\assets\\patches/../x.json");
  CHECK(joinPath("C:\\data\\", "x.wav") == "C:\\data\\x.wav");
  CHECK(joinPath("", "x.wav") == "x.wav");
  CHECK(joinPath("assets", "C:/abs/x.wav") == "C:/abs/x.wav");
  CHECK(joinPath("assets", "/abs/x.wav") == "/abs/x.wav");
}

TEST(paths, resource_loader_resolve) {
  FileResourceLoader dataDir("data");
  CHECK(dataDir.resolve("Samples/x.wav") == "data/Samples/x.wav");
  CHECK(dataDir.resolve("file:Samples/x.wav") == "data/Samples/x.wav");
  CHECK(dataDir.resolve("D:\\og\\x.wav") == "D:\\og\\x.wav");
  CHECK(dataDir.resolve("file:/tmp/x.wav") == "/tmp/x.wav");
  FileResourceLoader winDir("C:\\og\\data\\");
  CHECK(winDir.resolve("Images/a.png") == "C:\\og\\data\\Images/a.png");
}

TEST(paths, patch_folder_with_either_separator) {
  // The data folder taken from a patch path with '\' separators (the og_render
  // default when --data is not given) finds the patch's samples. Only on
  // Windows does the OS accept '\' itself; elsewhere the same folder with '/'.
  const std::string patchFile = std::string(OG_SOURCE_DIR) + "/assets/patches/v0.3/01_sampler_epiano_multi.json";
  Patch p;
  const PatchIoResult r = loadPatchFile(patchFile, p);
  REQUIRE(r.ok);
#ifdef _WIN32
  std::string winPath = patchFile;
  for (char& c : winPath) {
    if (c == '/') c = '\\';
  }
  FileResourceLoader loader(parentPath(winPath));
#else
  FileResourceLoader loader(parentPath(patchFile));
#endif
  PreparedPatch pp;
  preparePatch(p, pp, &loader, 48000.0);
  CHECK(pp.warnings.empty());

  FileResourceLoader wrong(std::string(OG_SOURCE_DIR));
  PreparedPatch missing;
  preparePatch(p, missing, &wrong, 48000.0);
  CHECK(!missing.warnings.empty());
}
