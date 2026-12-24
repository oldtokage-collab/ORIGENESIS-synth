// v0.99.19: the 64 factory patches of v1.0 (patches/factory/; 01 is the grand piano). Their names,
// marks, material files and patch cards; the 19 of v0.98 stay in
// tests/fixtures/factory_v0.98/ for the older tests.
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "core/patch.h"
#include "patch_card.h"
#include "patch_meta.h"
#include "test.h"

using namespace og;

namespace {

namespace fs = std::filesystem;

std::vector<fs::path> factoryFiles() {
  std::vector<fs::path> out;
  for (const auto& e : fs::directory_iterator(std::string(OG_SOURCE_DIR) + "/patches/factory"))
    if (e.is_regular_file() && e.path().extension() == ".json") out.push_back(e.path());
  std::sort(out.begin(), out.end());
  return out;
}

// "14 Harp & Koto Pluck" -> "14_Harp_Koto_Pluck", "55 3-Way Studio Split" -> "55_3Way_Studio_Split".
std::string fileStem(const std::string& name) {
  std::string out;
  for (char c : name) {
    if (std::isalnum(static_cast<unsigned char>(c))) {
      out += c;
    } else if (c == ' ' && !out.empty() && out.back() != '_') {
      out += '_';
    }
  }
  return out;
}

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::vector<std::string> words(const std::string& s) {
  std::vector<std::string> out(1);
  for (char c : lower(s)) {
    if (std::isalnum(static_cast<unsigned char>(c))) {
      out.back() += c;
    } else if (!out.back().empty()) {
      out.emplace_back();
    }
  }
  if (out.back().empty()) out.pop_back();
  return out;
}

ImageData smallSpectrogram() {
  ImageData img;
  img.width = 64;
  img.height = 128;
  img.channels = 3;
  img.pixels.assign(64 * 128 * 3, 0.0f);
  for (int y = 0; y < 128; y += 9)
    for (int x = 0; x < 64; ++x) img.pixels[(static_cast<size_t>(y) * 64 + x) * 3] = 0.8f;
  return img;
}

}  // namespace

TEST(factory_v1, sixty_four_numbered_patches) {
  const std::vector<fs::path> files = factoryFiles();
  REQUIRE(files.size() == 64u);
  std::set<std::string> ids;
  for (size_t i = 0; i < files.size(); ++i) {
    Patch p;
    PatchMeta m;
    REQUIRE(loadPatchFileWithMeta(files[i].string(), p, m).ok);
    const std::string name(p.name.data());
    char number[8];
    std::snprintf(number, sizeof number, "%02d ", static_cast<int>(i + 1));
    if (name.rfind(number, 0) != 0) std::printf("  %s: %s\n", files[i].filename().string().c_str(), name.c_str());
    CHECK(name.rfind(number, 0) == 0);                       // 01 .. 64, none missing
    CHECK(files[i].stem().string() == fileStem(name));       // the file is named after the patch
    CHECK(!m.id.empty() && m.factory && m.author == "ORIGENESIS");
    CHECK(patchCategoryIndex(m.category) >= 0);
    ids.insert(m.id);
  }
  CHECK(ids.size() == 64u);
}

// Finished patches outside the set (assets/patches/extra/): no number, and an ID no factory patch has.
TEST(factory_v1, extra_patches_are_apart) {
  std::set<std::string> ids, names;
  for (const fs::path& f : factoryFiles()) {
    Patch p;
    PatchMeta m;
    REQUIRE(loadPatchFileWithMeta(f.string(), p, m).ok);
    ids.insert(m.id);
    names.insert(std::string(p.name.data()).substr(3));
  }
  int extra = 0;
  for (const auto& e : fs::directory_iterator(std::string(OG_SOURCE_DIR) + "/assets/patches/extra")) {
    if (e.path().extension() != ".json") continue;
    Patch p;
    PatchMeta m;
    REQUIRE(loadPatchFileWithMeta(e.path().string(), p, m).ok);
    const std::string name(p.name.data());
    CHECK(!name.empty() && !std::isdigit(static_cast<unsigned char>(name[0])));
    CHECK(e.path().stem().string() == fileStem(name));
    CHECK(!m.id.empty() && ids.count(m.id) == 0u && names.count(name) == 0u);
    ++extra;
  }
  CHECK_EQ(extra, 1);  // Modal Tilt Bell
}

TEST(factory_v1, no_product_or_company_names) {
  // Instruments are named by what they are, not by a product (v0.99.19); tags too.
  const std::set<std::string> banned = {"rhodes", "wurlitzer", "wurli", "mellotron", "b3", "hammond", "buchla",
                                        "solina", "clavinet", "moog", "minimoog", "purple", "prophet", "juno",
                                        "jupiter", "dx7", "oberheim", "korg", "roland", "yamaha", "tb303", "farfisa",
                                        "vox", "leslie", "fender", "hohner"};
  for (const fs::path& f : factoryFiles()) {
    Patch p;
    PatchMeta m;
    REQUIRE(loadPatchFileWithMeta(f.string(), p, m).ok);
    std::vector<std::string> all = words(p.name.data());
    for (const std::string& t : m.tags) {
      const std::vector<std::string> w = words(t);
      all.insert(all.end(), w.begin(), w.end());
    }
    for (const std::string& w : all) {
      if (banned.count(w)) std::printf("  %s: %s\n", f.filename().string().c_str(), w.c_str());
      CHECK(banned.count(w) == 0u);
    }
  }
}

TEST(factory_v1, material_files_are_shipped) {
  const std::string root = std::string(OG_SOURCE_DIR) + "/assets/";
  int checked = 0;
  for (const fs::path& f : factoryFiles()) {
    Patch p;
    REQUIRE(loadPatchFile(f.string(), p).ok);
    for (const std::string& r : patchResources(p)) {
      const size_t slash = r.find('/');
      if (slash == std::string::npos) continue;  // builtin:...
      const std::string dir = lower(r.substr(0, slash));
      const bool known = dir == "samples" || dir == "tapes" || dir == "images" || dir == "tables";
      CHECK(known);
      if (!known) continue;
      const bool there = fs::is_regular_file(root + dir + r.substr(slash));
      if (!there) std::printf("  %s: %s missing\n", f.filename().string().c_str(), r.c_str());
      CHECK(there);
      ++checked;
    }
  }
  CHECK(checked >= 9);  // 31's tapes, 51's and 62's pictures, 63's voice
}

TEST(factory_v1, every_card_fits_qr_version_23) {
  for (const fs::path& f : factoryFiles()) {
    Patch p;
    PatchMeta m;
    REQUIRE(loadPatchFileWithMeta(f.string(), p, m).ok);
    CardOptions opt;
    opt.caption = "C4  3.0 s";
    opt.meta = &m;
    PatchCard card;
    REQUIRE(makePatchCard(p, smallSpectrogram(), opt, card));
    if (card.qrVersion < 1 || card.qrVersion > 23)
      std::printf("  %s: QR v%d\n", f.filename().string().c_str(), card.qrVersion);
    CHECK(card.qrVersion >= 1 && card.qrVersion <= 23);
  }
}
