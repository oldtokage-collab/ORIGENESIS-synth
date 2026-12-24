// v0.76: image develop (SPEC 11.1): blue plane, develop pipeline, identity
// (bit-identical sound), patch JSON, "image:N" sources, presets, PNG output.
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "alloc_guard.h"
#include "core/develop.h"
#include "core/prepared_patch.h"
#include "develop_presets.h"
#include "image_write.h"
#include "offline_render.h"
#include "patch_json.h"
#include "resource_loader.h"
#include "score.h"
#include "test.h"

using namespace og;

namespace {

ImageData makeImage(int w, int h, int channels, const std::function<void(int, int, float*)>& px) {
  ImageData img;
  img.width = w;
  img.height = h;
  img.channels = channels;
  img.pixels.resize(static_cast<size_t>(w) * h * channels);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) px(x, y, &img.pixels[(static_cast<size_t>(y) * w + x) * channels]);
  return img;
}

// A colour test picture: gradients in every channel.
ImageData colourImage() {
  return makeImage(200, 128, 3, [](int x, int y, float* p) {
    p[0] = static_cast<float>(x) / 199.0f;
    p[1] = static_cast<float>(y) / 127.0f;
    p[2] = 0.5f + 0.4f * std::sin(0.1f * x + 0.05f * y);
  });
}

ImageGrid grid(const ImageData& img) {
  ImageGrid g;
  g.build(img);
  return g;
}

double meanPlane(const ImageGrid& g, int plane) {
  double s = 0.0;
  for (int y = 0; y < ImageGrid::kRows; ++y)
    for (int x = 0; x < g.cols(); ++x) s += g.at(plane, y, x);
  return s / (static_cast<double>(g.cols()) * ImageGrid::kRows);
}

ImageGrid develop(const ImageGrid& src, const DevelopSettings& d, uint32_t seed = 1) {
  ImageGrid out;
  ImageDeveloper dev;
  dev.run(src, d, seed, out);
  return out;
}

// Loads images from memory by name.
struct MemoryLoader : ResourceLoader {
  bool loadImage(const std::string& source, ImageData& out, std::string& error) override {
    if (source == "colour") {
      out = colourImage();
      return true;
    }
    error = "no image " + source;
    return false;
  }
};

Patch imageSynthPatch() {
  Patch p = makeInitPatch();
  p.channels[0].setMode(SynthMode::ImageSynth);
  p.channels[0].setParam("image", 1);
  p.channels[0].setParam("duration", 1.0f);
  p.images[0].set("Images/landscape.png");
  return p;
}

bool renderPatch(const Patch& p, RenderResult& rr) {
  Score score;
  std::string err;
  if (!parseScore("0 note C4,G4 100 1.2\n1.6 end\n", score, err)) return false;
  FileResourceLoader loader(std::string(OG_SOURCE_DIR) + "/assets");
  RenderOptions opt;
  opt.loader = &loader;
  return renderOffline(p, score, opt, rr, err);
}

}  // namespace

TEST(develop, blue_plane_and_unchanged_planes) {
  const ImageData img = colourImage();
  const ImageGrid g = grid(img);
  // 200 columns, 128 rows: one pixel per grid cell.
  CHECK_NEAR(g.at(ImageGrid::Red, 10, 50), img.channel(50, 10, 0), 1e-6);
  CHECK_NEAR(g.at(ImageGrid::Green, 10, 50), img.channel(50, 10, 1), 1e-6);
  CHECK_NEAR(g.at(ImageGrid::Blue, 10, 50), img.channel(50, 10, 2), 1e-6);
  CHECK_NEAR(g.at(ImageGrid::Luma, 10, 50), img.luma(50, 10), 1e-6);
  // Grey images: blue = red = green = grey.
  const ImageGrid gg = grid(makeImage(64, 64, 1, [](int x, int, float* p) { p[0] = x / 63.0f; }));
  CHECK(!gg.color());
  CHECK(gg.at(ImageGrid::Blue, 5, 20) == gg.at(ImageGrid::Red, 5, 20));
  // buildFromRgb() recomputes the brightness with the same weights.
  ImageGrid r;
  std::vector<float> R(ImageGrid::kRows * 3, 0.2f), G(ImageGrid::kRows * 3, 0.4f), B(ImageGrid::kRows * 3, 0.9f);
  r.buildFromRgb(3, true, R.data(), G.data(), B.data());
  CHECK_NEAR(r.at(ImageGrid::Luma, 7, 1), 0.299 * 0.2 + 0.587 * 0.4 + 0.114 * 0.9, 1e-6);
  const ImageData back = r.toImage();
  CHECK(back.width == 3 && back.height == ImageGrid::kRows && back.channels == 1);
}

TEST(develop, identity_settings) {
  DevelopSettings d;
  CHECK(isIdentity(d));
  d.sharpenRadius = 2.0f;  // no effect without an amount
  d.grainSize = 80.0f;
  d.vignetteMidpoint = 10.0f;
  CHECK(isIdentity(d));
  d.curvePoints = 3;
  d.curve[1] = {128.0f, 128.0f};
  d.curve[2] = {255.0f, 255.0f};
  CHECK(isIdentity(d));  // points on the diagonal
  d.curve[1] = {128.0f, 140.0f};
  CHECK(!isIdentity(d));
  DevelopSettings e;
  e.flipHorizontal = true;
  CHECK(!isIdentity(e));
}

TEST(develop, identity_is_bit_identical_sound) {
  // Develop settings that change nothing: same samples as no settings at all.
  const Patch plain = imageSynthPatch();
  Patch noop = plain;
  noop.images[0].develop.sharpenRadius = 2.5f;
  noop.images[0].develop.grainRoughness = 10.0f;
  noop.images[0].develop.blurDirection = DevelopDirection::Vertical;
  RenderResult a, b;
  REQUIRE(renderPatch(plain, a));
  REQUIRE(renderPatch(noop, b));
  REQUIRE(a.left.size() == b.left.size());
  CHECK(a.left == b.left);
  CHECK(a.right == b.right);
  // ... and a real setting changes it.
  Patch dev = plain;
  dev.images[0].develop.exposure = 1.0f;
  RenderResult c;
  REQUIRE(renderPatch(dev, c));
  CHECK(c.left != a.left);
  // The undeveloped image is kept only when the develop changes it.
  FileResourceLoader loader(std::string(OG_SOURCE_DIR) + "/assets");
  PreparedPatch pp;
  preparePatch(noop, pp, &loader);
  CHECK(pp.res.images[0] != nullptr && !pp.sourceImages[0]);
  preparePatch(dev, pp, &loader);
  CHECK(pp.res.images[0] != nullptr && pp.sourceImages[0] != nullptr);
  CHECK(pp.warnings.empty());
}

TEST(develop, basic_tone_controls) {
  const ImageGrid src = grid(colourImage());
  const double l0 = meanPlane(src, ImageGrid::Luma);
  DevelopSettings d;
  d.exposure = 1.0f;
  CHECK(meanPlane(develop(src, d), ImageGrid::Luma) > l0 + 0.05);
  d.exposure = -1.0f;
  CHECK(meanPlane(develop(src, d), ImageGrid::Luma) < l0 - 0.05);
  // Blacks -100: dark values are cut to 0 (a gate).
  const ImageGrid dark = grid(makeImage(64, 128, 1, [](int, int, float* p) { p[0] = 0.08f; }));
  d = DevelopSettings{};
  d.blacks = -100.0f;
  CHECK(develop(dark, d).at(ImageGrid::Luma, 10, 10) == 0.0f);
  // Whites -100: the ceiling comes down.
  const ImageGrid white = grid(makeImage(64, 128, 1, [](int, int, float* p) { p[0] = 1.0f; }));
  d = DevelopSettings{};
  d.whites = -100.0f;
  CHECK(develop(white, d).at(ImageGrid::Luma, 10, 10) < 0.85f);
  // Contrast + spreads bright and dark apart.
  d = DevelopSettings{};
  d.contrast = 100.0f;
  const ImageGrid c = develop(src, d);
  CHECK(c.at(ImageGrid::Luma, 120, 190) > src.at(ImageGrid::Luma, 120, 190));
  CHECK(c.at(ImageGrid::Luma, 2, 2) <= src.at(ImageGrid::Luma, 2, 2));
}

TEST(develop, colour_controls) {
  const ImageGrid src = grid(colourImage());
  DevelopSettings d;
  d.saturation = -100.0f;  // mono: R = G = B
  const ImageGrid m = develop(src, d);
  for (int x = 0; x < m.cols(); x += 17) {
    CHECK_NEAR(m.at(ImageGrid::Red, 40, x), m.at(ImageGrid::Green, 40, x), 1e-5);
    CHECK_NEAR(m.at(ImageGrid::Red, 40, x), m.at(ImageGrid::Blue, 40, x), 1e-5);
  }
  // Temperature +: more red (left), less blue.
  const ImageGrid grey = grid(makeImage(64, 128, 3, [](int, int, float* p) { p[0] = p[1] = p[2] = 0.5f; }));
  d = DevelopSettings{};
  d.temp = 60.0f;
  const ImageGrid warm = develop(grey, d);
  CHECK(warm.at(ImageGrid::Red, 5, 5) > 0.55f);
  CHECK(warm.at(ImageGrid::Blue, 5, 5) < 0.45f);
  CHECK_NEAR(warm.at(ImageGrid::Luma, 5, 5), 0.5f, 0.05f);  // brightness about the same
  // Tint +: magenta (less green = right).
  d = DevelopSettings{};
  d.tint = 60.0f;
  CHECK(develop(grey, d).at(ImageGrid::Green, 5, 5) < 0.45f);
  // A grey image becomes a colour image only through the white balance.
  const ImageGrid g1 = grid(makeImage(64, 128, 1, [](int x, int, float* p) { p[0] = x / 63.0f; }));
  d = DevelopSettings{};
  d.contrast = 40.0f;
  CHECK(!develop(g1, d).color());
  d.temp = 30.0f;
  CHECK(develop(g1, d).color());
}

TEST(develop, crop_flip_and_curve) {
  const ImageGrid src = grid(colourImage());
  DevelopSettings d;
  d.flipHorizontal = true;
  ImageGrid f = develop(src, d);
  REQUIRE(f.cols() == src.cols());
  CHECK(f.at(ImageGrid::Red, 30, 0) == src.at(ImageGrid::Red, 30, src.cols() - 1));
  d = DevelopSettings{};
  d.flipVertical = true;
  f = develop(src, d);
  CHECK(f.at(ImageGrid::Green, 0, 12) == src.at(ImageGrid::Green, ImageGrid::kRows - 1, 12));
  d = DevelopSettings{};
  d.cropLeft = 50.0f;
  f = develop(src, d);
  CHECK(f.cols() == src.cols() / 2);
  CHECK_NEAR(f.at(ImageGrid::Red, 10, 0), src.at(ImageGrid::Red, 10, src.cols() / 2), 0.01);
  d.cropRight = 70.0f;  // overlapping: one column remains
  CHECK(develop(src, d).cols() == 1);
  // Inverted curve.
  d = DevelopSettings{};
  d.curvePoints = 2;
  d.curve[0] = {0.0f, 255.0f};
  d.curve[1] = {255.0f, 0.0f};
  f = develop(src, d);
  CHECK_NEAR(f.at(ImageGrid::Red, 10, 40), 1.0f - src.at(ImageGrid::Red, 10, 40), 2e-3);
}

TEST(develop, detail_effects_and_grain) {
  // Columns that differ only horizontally: a vertical-only sharpen or blur
  // leaves them alone, a horizontal one changes them.
  const ImageGrid bars = grid(makeImage(64, 128, 1, [](int x, int, float* p) { p[0] = (x / 4) % 2 ? 0.8f : 0.2f; }));
  DevelopSettings d;
  d.sharpenAmount = 150.0f;
  d.sharpenDirection = DevelopDirection::Vertical;
  ImageGrid s = develop(bars, d);
  CHECK_NEAR(s.at(ImageGrid::Luma, 50, 3), bars.at(ImageGrid::Luma, 50, 3), 1e-5);
  d.sharpenDirection = DevelopDirection::Horizontal;
  s = develop(bars, d);
  CHECK(std::fabs(s.at(ImageGrid::Luma, 50, 3) - bars.at(ImageGrid::Luma, 50, 3)) > 0.02f);
  d = DevelopSettings{};
  d.blur = 50.0f;
  d.blurDirection = DevelopDirection::Vertical;
  CHECK_NEAR(develop(bars, d).at(ImageGrid::Luma, 50, 3), bars.at(ImageGrid::Luma, 50, 3), 1e-5);
  d.blurDirection = DevelopDirection::Horizontal;
  CHECK(develop(bars, d).at(ImageGrid::Luma, 50, 3) > 0.25f);
  // Vignette -: darker corners, centre untouched.
  const ImageGrid flat = grid(makeImage(64, 128, 1, [](int, int, float* p) { p[0] = 0.6f; }));
  d = DevelopSettings{};
  d.vignetteAmount = -100.0f;
  const ImageGrid v = develop(flat, d);
  CHECK(v.at(ImageGrid::Luma, 0, 0) < 0.2f);
  CHECK_NEAR(v.at(ImageGrid::Luma, 64, 32), 0.6f, 1e-4);
  // Grain: repeatable with the same seed, different with another.
  d = DevelopSettings{};
  d.grainAmount = 80.0f;
  const ImageGrid g1 = develop(flat, d, 7), g2 = develop(flat, d, 7), g3 = develop(flat, d, 8);
  bool same = true, differ = false;
  for (int x = 0; x < 64; ++x) {
    same = same && g1.at(ImageGrid::Luma, 20, x) == g2.at(ImageGrid::Luma, 20, x);
    differ = differ || g1.at(ImageGrid::Luma, 20, x) != g3.at(ImageGrid::Luma, 20, x);
  }
  CHECK(same);
  CHECK(differ);
  CHECK(developSeed(1, 0) != developSeed(1, 1));
  // Noise reduction smooths a noisy flat area.
  const ImageGrid noisy = grid(makeImage(64, 128, 3, [](int x, int y, float* p) {
    const float n = ((x * 7 + y * 13) % 5) * 0.04f;
    p[0] = 0.4f + n;
    p[1] = 0.4f + ((x * 3 + y * 5) % 7) * 0.03f;
    p[2] = 0.4f;
  }));
  d = DevelopSettings{};
  d.noiseLuminance = 100.0f;
  d.noiseColor = 100.0f;
  const ImageGrid nr = develop(noisy, d);
  auto spread = [](const ImageGrid& g, int plane) {
    float lo = 1.0f, hi = 0.0f;
    for (int x = 4; x < 60; ++x) {
      lo = std::min(lo, g.at(plane, 60, x));
      hi = std::max(hi, g.at(plane, 60, x));
    }
    return hi - lo;
  };
  CHECK(spread(nr, ImageGrid::Luma) < spread(noisy, ImageGrid::Luma));
  CHECK(spread(nr, ImageGrid::Green) < spread(noisy, ImageGrid::Green));
}

TEST(develop, every_item_stays_in_range) {
  const ImageGrid src = grid(colourImage());
  DevelopSettings d;
  d.temp = -100.0f;
  d.tint = 100.0f;
  d.exposure = 5.0f;
  d.contrast = 100.0f;
  d.highlights = -100.0f;
  d.shadows = 100.0f;
  d.whites = 100.0f;
  d.blacks = -100.0f;
  d.texture = 100.0f;
  d.clarity = -100.0f;
  d.dehaze = 100.0f;
  d.vibrance = 100.0f;
  d.saturation = 100.0f;
  d.sharpenAmount = 150.0f;
  d.sharpenMasking = 50.0f;
  d.noiseLuminance = 50.0f;
  d.noiseColor = 50.0f;
  d.vignetteAmount = 100.0f;
  d.grainAmount = 100.0f;
  d.blur = 100.0f;
  d.cropTop = 10.0f;
  const ImageGrid out = develop(src, d);
  bool ok = true;
  for (int p = 0; p < ImageGrid::kPlanes; ++p)
    for (int y = 0; y < ImageGrid::kRows; ++y)
      for (int x = 0; x < out.cols(); ++x) {
        const float v = out.at(p, y, x);
        ok = ok && std::isfinite(v) && v >= 0.0f && v <= 1.0f;
      }
  CHECK(ok);
}

TEST(develop, repeated_runs_do_not_allocate) {
  // Future modulation (SPEC 11.1): developing again with the same image size
  // reuses the buffers.
  const ImageGrid src = grid(colourImage());
  DevelopSettings d;
  d.exposure = 0.5f;
  d.clarity = 40.0f;
  d.noiseColor = 30.0f;
  d.sharpenAmount = 60.0f;
  d.sharpenMasking = 20.0f;
  d.blur = 10.0f;
  d.grainAmount = 20.0f;
  ImageDeveloper dev;
  ImageGrid out;
  dev.run(src, d, 3, out);
  d.exposure = -0.5f;  // values change, sizes do not
  ogtest::AllocGuard guard;
  dev.run(src, d, 3, out);
  CHECK(guard.count() == 0);
}

TEST(develop, sanitize_ranges_and_curve) {
  DevelopSettings d;
  d.exposure = 9.0f;
  d.temp = -300.0f;
  d.sharpenRadius = 0.0f;
  d.cropLeft = 150.0f;
  d.sharpenDirection = static_cast<DevelopDirection>(9);
  d.curvePoints = 4;
  d.curve[0] = {255.0f, 255.0f};
  d.curve[1] = {0.0f, 10.0f};
  d.curve[2] = {100.0f, 90.0f};
  d.curve[3] = {100.0f, 120.0f};  // same x as the previous point: the later wins
  sanitize(d);
  CHECK(d.exposure == 5.0f && d.temp == -100.0f && d.sharpenRadius == 0.5f && d.cropLeft == 100.0f);
  CHECK(d.sharpenDirection == DevelopDirection::Both);
  CHECK(d.curvePoints == 3);
  CHECK(d.curve[0].x == 0.0f && d.curve[1].x == 100.0f && d.curve[1].y == 120.0f && d.curve[2].x == 255.0f);
  d.curvePoints = 1;
  sanitize(d);
  CHECK(d.curvePoints == 2 && toneCurveIsIdentity(d));
}

TEST(develop, patch_json) {
  Patch p = imageSynthPatch();
  DevelopSettings& d = p.images[0].develop;
  d.exposure = 1.25f;
  d.clarity = -30.0f;
  d.flipHorizontal = true;
  d.sharpenDirection = DevelopDirection::Horizontal;
  d.curvePoints = 3;
  d.curve[1] = {128.0f, 150.0f};
  d.curve[2] = {255.0f, 255.0f};
  const std::string text = patchToJson(p);
  CHECK(text.find("\"format\": 3") != std::string::npos);
  CHECK(text.find("\"develop\"") != std::string::npos);
  CHECK(text.find("\"temp\"") == std::string::npos);  // defaults are not written
  Patch q;
  const PatchIoResult r = patchFromJson(text, q);
  REQUIRE(r.ok);
  CHECK(r.warnings.empty());
  CHECK(q.images[0].develop == d);
  CHECK(patchToJson(q) == text);
  // Format 2 (a plain file name) reads as the defaults.
  Patch old;
  REQUIRE(patchFromJson(R"({"format": 2, "images": ["Images/a.png"]})", old).ok);
  CHECK(std::string(old.images[0].source.data()) == "Images/a.png");
  CHECK(old.images[0].develop == DevelopSettings{});
  // Names for directions, warnings for bad values.
  Patch n;
  const PatchIoResult rn = patchFromJson(
      R"({"format": 3, "images": [{"source": "x.png", "develop": {"blur": 20, "blur_direction": "vertical",
      "tone_curve": [[0, 0], [10]]}}]})", n);
  REQUIRE(rn.ok);
  CHECK(n.images[0].develop.blurDirection == DevelopDirection::Vertical);
  CHECK(n.images[0].develop.blur == 20.0f);
  CHECK(!rn.warnings.empty());  // the bad curve point and the too-short curve
  // developFromJson applies onto the current settings.
  DevelopSettings e;
  e.contrast = 10.0f;
  REQUIRE(developFromJson(R"({"exposure": -2})", e).ok);
  CHECK(e.contrast == 10.0f && e.exposure == -2.0f);
  CHECK(developToJson(DevelopSettings{}) == "{}");
  CHECK(isDevelopKey("tone_curve") && isDevelopKey("grain_size") && !isDevelopKey("gain"));
}

TEST(develop, image_slot_references) {
  Patch p = makeInitPatch();
  p.images[0].set("colour");
  p.images[0].develop.flipHorizontal = true;
  p.waves[0].set("image:1?row=20");
  p.waves[1].set("image:1");
  p.tables[0].set("image:1");
  p.tables[0].rows = 8;
  p.samples[0].set("imagesynth:image:1?seconds=0.3");
  p.waves[2].set("image:3");  // empty slot
  MemoryLoader loader;
  PreparedPatch pp;
  preparePatch(p, pp, &loader);
  CHECK(pp.res.waves[0] != nullptr && pp.res.waves[1] != nullptr);
  CHECK(pp.res.tables[0] != nullptr && pp.res.tables[0]->frameCount() == 8);
  CHECK(pp.res.samples[0].data != nullptr);
  CHECK(pp.res.waves[2] == nullptr);
  REQUIRE(pp.warnings.size() == 1);
  CHECK(pp.warnings[0].find("image slot 3") != std::string::npos);
  int slot = 0;
  CHECK(parseImageRef("image:4", slot) && slot == 4);
  CHECK(!parseImageRef("image:5", slot) && !parseImageRef("image:1?row=2", slot) && !parseImageRef("images/a", slot));
  // The table follows the develop: flipped picture, different first frame.
  Patch plain = p;
  plain.images[0].develop = DevelopSettings{};
  PreparedPatch pq;
  preparePatch(plain, pq, &loader);
  CHECK(pq.res.tables[0] != nullptr);
  bool differ = false;
  for (int i = 0; i < 64 && !differ; ++i)
    differ = pp.res.tables[0]->frame(0, 0)[i] != pq.res.tables[0]->frame(0, 0)[i];
  CHECK(differ);
}

TEST(develop, presets) {
  const auto& b = builtinDevelopPresets();
  CHECK(b.size() == 6);
  DevelopSettings d;
  CHECK(findBuiltinDevelopPreset("monochrome", d) && d.saturation == -100.0f);
  CHECK(findBuiltinDevelopPreset("Gritty Film", d) && d.grainAmount > 0.0f && !toneCurveIsIdentity(d));
  CHECK(!findBuiltinDevelopPreset("nope", d));
  CHECK(developPresetPath("Dusk") == "DevelopPresets/Dusk.json");
  for (const DevelopPreset& p : b) CHECK(!isIdentity(p.settings));
  const std::string path = std::string(OG_TEST_TMP_DIR) + "/preset_dusk.json";
  DevelopSettings s;
  s.exposure = -0.5f;
  s.temp = 25.0f;
  REQUIRE(saveDevelopPreset(path, "Dusk", s));
  REQUIRE(saveDevelopPreset(path, "Dusk", s));  // over an existing file
  std::string name;
  DevelopSettings back;
  back.blur = 50.0f;  // replaced: a preset sets every value
  REQUIRE(loadDevelopPreset(path, name, back).ok);
  CHECK(name == "Dusk");
  CHECK(back == s);
}

TEST(develop, png_output) {
  const ImageGrid g = grid(colourImage());
  const std::string path = std::string(OG_TEST_TMP_DIR) + "/develop_out.png";
  std::string err;
  REQUIRE(saveImageGridPng(path, g, &err));
  ImageData back;
  REQUIRE(loadImageFile(path, back, err));
  CHECK(back.width == g.cols() && back.height == ImageGrid::kRows && back.channels == 3);
  CHECK_NEAR(back.channel(33, 70, 0), g.at(ImageGrid::Red, 70, 33), 1.0 / 255.0);
  CHECK_NEAR(back.channel(33, 70, 2), g.at(ImageGrid::Blue, 70, 33), 1.0 / 255.0);
}
