// v0.99.37: what SET > INFO > LICENSE names (docs/third_party_licenses.md).
#include <string>
#include <vector>

#include "session.h"
#include "test.h"

using namespace og;

TEST(v09937, the_license_page_names_everything) {
  platform::Options o;
  o.patches = std::string(OG_SOURCE_DIR) + "/patches/factory";
  o.fonts = std::string(OG_SOURCE_DIR) + "/assets/fonts";
  o.lang = "en";
  o.audio = false;
  o.splash = 0;
  platform::Session s("test", o);
  REQUIRE(s.init(""));
  const std::vector<std::string> lines = s.app().setScreen().licenseLines();
  REQUIRE(lines.size() > 30);
  CHECK(lines[0] == "== ORIGENESIS ==");  // itself first
  std::string all;
  for (const std::string& l : lines) all += l + " ";
  for (const char* w : {"MIT License. Copyright (c) 2026 Tokagetchi", "stb_image", "nlohmann/json", "QR Code generator", "ZXing-C++", "UTF-8 decoder",
                        "miniaudio", "GCC runtime", "glibc", "libasound", "libdbus", "libjpeg-turbo", "libcamera", "OFL-JetBrainsMono.txt",
                        "OFL-SpaceGrotesk.txt", "OFL-NotoSansJP.txt", "OFL-NotoSansSC.txt", "OFL-NotoSansTC.txt"})
    if (all.find(w) == std::string::npos) ogtest::fail(__FILE__, __LINE__, std::string("not named: ") + w);
}
