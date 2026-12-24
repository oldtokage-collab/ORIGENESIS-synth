// v0.98.3.1: large photos shrunk as they are read, the material of a patch
// taken over when it is prepared again after an edit, the engine's speaker
// path ((L + R) / 2, gain, SPEAKER EQ, its own limiter), the output history
// for PLAY's spectrogram, SET > AUDIO SPEAKER EQ in settings.json.
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <stb/stb_image_write.h>

#include "core/develop.h"
#include "core/engine.h"
#include "core/prepared_patch.h"
#include "image_write.h"
#include "jpeg_decode.h"
#include "resource_loader.h"
#include "settings.h"
#include "synth.h"
#include "test.h"

using namespace og;

namespace {

std::string tmpPath(const char* name) { return std::string(OG_TEST_TMP_DIR) + "/" + name; }

// A w x h RGB picture: red = x / w, green = y / h, blue = 0.5.
ImageData gradient(int w, int h) {
  ImageData img;
  img.width = w;
  img.height = h;
  img.channels = 3;
  img.pixels.resize(static_cast<size_t>(w) * h * 3);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      float* p = &img.pixels[(static_cast<size_t>(y) * w + x) * 3];
      p[0] = static_cast<float>(x) / w;
      p[1] = static_cast<float>(y) / h;
      p[2] = 0.5f;
    }
  return img;
}

Patch imagePatch(const char* file) {
  Patch p = makeInitPatch();
  p.channels[0].setMode(SynthMode::ImageSynth);
  p.channels[0].setParam("image", 1);
  p.channels[0].setParam("duration", 1.0f);
  p.images[0].set(file);
  return p;
}

bool sameGrid(const ImageGrid& a, const ImageGrid& b) {
  if (a.cols() != b.cols() || a.color() != b.color()) return false;
  for (int pl = 0; pl < ImageGrid::kPlanes; ++pl)
    for (int r = 0; r < ImageGrid::kRows; ++r)
      for (int c = 0; c < a.cols(); ++c)
        if (a.at(pl, r, c) != b.at(pl, r, c)) return false;
  return true;
}

}  // namespace

TEST(loader, large_picture_shrunk_as_read) {
  // 2100 x 700: wider than 1024, shrunk to 1024 x 341 (the aspect kept), the
  // file's size remembered, each pixel the average of what it covers.
  REQUIRE(saveImagePng(tmpPath("v09831_wide.png"), gradient(2100, 700)));
  ImageData img;
  std::string err;
  REQUIRE(loadImageFile(tmpPath("v09831_wide.png"), img, err));
  CHECK_EQ(img.width, 1024);
  CHECK_EQ(img.height, 341);
  CHECK_EQ(img.fileWidth, 2100);
  CHECK_EQ(img.fileHeight, 700);
  CHECK_EQ(img.channels, 3);
  CHECK_NEAR(img.channel(512, 170, 0), 0.5f, 0.01f);  // the middle: half red
  CHECK_NEAR(img.channel(512, 170, 1), 0.5f, 0.01f);
  CHECK_NEAR(img.channel(0, 0, 2), 0.5f, 0.01f);
  // A picture within 1024 x 1024 is read as it is (the factory photo: bit for bit).
  REQUIRE(saveImagePng(tmpPath("v09831_small.png"), gradient(800, 600)));
  ImageData small;
  REQUIRE(loadImageFile(tmpPath("v09831_small.png"), small, err));
  CHECK_EQ(small.width, 800);
  CHECK_EQ(small.height, 600);
  CHECK_EQ(small.fileWidth, 800);
  // Tall: the height is the limit.
  REQUIRE(saveImagePng(tmpPath("v09831_tall.png"), gradient(300, 3000)));
  ImageData tall;
  REQUIRE(loadImageFile(tmpPath("v09831_tall.png"), tall, err));
  CHECK_EQ(tall.height, 1024);
  CHECK_EQ(tall.width, 102);
}

namespace {

std::vector<uint8_t> encodeJpegWithExifOrient(const std::vector<uint8_t>& rgb, int w, int h, int orient, bool bigEndian) {
  std::vector<uint8_t> jpg;
  auto writeFn = [](void* ctx, void* data, int size) {
    auto* v = static_cast<std::vector<uint8_t>*>(ctx);
    const auto* p = static_cast<const uint8_t*>(data);
    v->insert(v->end(), p, p + size);
  };
  stbi_write_jpg_to_func(writeFn, &jpg, w, h, 3, rgb.data(), 95);
  if (jpg.size() < 2 || jpg[0] != 0xFF || jpg[1] != 0xD8) return {};

  std::vector<uint8_t> tiff;
  auto put16 = [&](uint16_t v) {
    if (bigEndian) {
      tiff.push_back(static_cast<uint8_t>(v >> 8));
      tiff.push_back(static_cast<uint8_t>(v & 0xFF));
    } else {
      tiff.push_back(static_cast<uint8_t>(v & 0xFF));
      tiff.push_back(static_cast<uint8_t>(v >> 8));
    }
  };
  auto put32 = [&](uint32_t v) {
    if (bigEndian) {
      tiff.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
      tiff.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
      tiff.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
      tiff.push_back(static_cast<uint8_t>(v & 0xFF));
    } else {
      tiff.push_back(static_cast<uint8_t>(v & 0xFF));
      tiff.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
      tiff.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
      tiff.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    }
  };
  tiff.push_back(bigEndian ? 'M' : 'I');
  tiff.push_back(bigEndian ? 'M' : 'I');
  put16(42);
  put32(8);   // IFD0 offset
  put16(1);   // 1 entry
  put16(0x0112);  // Orientation
  put16(3);       // SHORT
  put32(1);       // count
  put16(static_cast<uint16_t>(orient));
  put16(0);
  put32(0);   // next IFD

  std::vector<uint8_t> app1;
  const uint16_t segLen = static_cast<uint16_t>(2 + 6 + tiff.size());
  app1.push_back(0xFF);
  app1.push_back(0xE1);
  app1.push_back(static_cast<uint8_t>(segLen >> 8));
  app1.push_back(static_cast<uint8_t>(segLen & 0xFF));
  const char hdr[6] = {'E', 'x', 'i', 'f', '\0', '\0'};
  app1.insert(app1.end(), hdr, hdr + 6);
  app1.insert(app1.end(), tiff.begin(), tiff.end());

  std::vector<uint8_t> out;
  out.reserve(jpg.size() + app1.size());
  out.insert(out.end(), jpg.begin(), jpg.begin() + 2);
  out.insert(out.end(), app1.begin(), app1.end());
  out.insert(out.end(), jpg.begin() + 2, jpg.end());
  return out;
}

// Build a canonical upright portrait (uw x uh) with 4 distinct quadrant colors:
// TL=Red, TR=Green, BL=Blue, BR=Yellow, then store it in the raw pixel layout
// corresponding to EXIF Orientation `orient` (1..8).
void makeRawForExifOrient(int uw, int uh, int orient, std::vector<uint8_t>& raw, int& rw, int& rh) {
  rw = (orient >= 5) ? uh : uw;
  rh = (orient >= 5) ? uw : uh;
  raw.assign(static_cast<size_t>(rw) * rh * 3, 0);
  for (int uy = 0; uy < uh; ++uy) {
    for (int ux = 0; ux < uw; ++ux) {
      const bool right = ux >= uw / 2;
      const bool bottom = uy >= uh / 2;
      const uint8_t r = (!bottom && !right) || (bottom && right) ? 255 : 0;
      const uint8_t g = (!bottom && right) || (bottom && right) ? 255 : 0;
      const uint8_t b = (bottom && !right) ? 255 : 0;
      // Inverse of EXIF 2.32 raw->upright mapping:
      int rx = ux, ry = uy;
      switch (orient) {
        case 1: rx = ux;           ry = uy; break;
        case 2: rx = uw - 1 - ux;  ry = uy; break;
        case 3: rx = uw - 1 - ux;  ry = uh - 1 - uy; break;
        case 4: rx = ux;           ry = uh - 1 - uy; break;
        case 5: rx = uy;           ry = ux; break;
        case 6: rx = uy;           ry = uw - 1 - ux; break;
        case 7: rx = uh - 1 - uy;  ry = uw - 1 - ux; break;
        case 8: rx = uh - 1 - uy;  ry = ux; break;
        default: break;
      }
      uint8_t* dst = &raw[(static_cast<size_t>(ry) * rw + rx) * 3];
      dst[0] = r;
      dst[1] = g;
      dst[2] = b;
    }
  }
}

void checkQuadrants(const ImageData& img) {
  const int xL = img.width / 4;
  const int xR = img.width * 3 / 4;
  const int yT = img.height / 4;
  const int yB = img.height * 3 / 4;
  // TL = Red
  CHECK(img.channel(xL, yT, 0) > 0.85f && img.channel(xL, yT, 1) < 0.15f && img.channel(xL, yT, 2) < 0.15f);
  // TR = Green
  CHECK(img.channel(xR, yT, 0) < 0.15f && img.channel(xR, yT, 1) > 0.85f && img.channel(xR, yT, 2) < 0.15f);
  // BL = Blue
  CHECK(img.channel(xL, yB, 0) < 0.15f && img.channel(xL, yB, 1) < 0.15f && img.channel(xL, yB, 2) > 0.85f);
  // BR = Yellow
  CHECK(img.channel(xR, yB, 0) > 0.85f && img.channel(xR, yB, 1) > 0.85f && img.channel(xR, yB, 2) < 0.15f);
}

}  // namespace

TEST(loader, exif_orientation_1_through_8) {
  // v0.99.22: all 8 EXIF Orientation values (little-endian for odd, big-endian
  // for even) must decode to the same upright portrait in both loadImageFile
  // and ImageGrid (used by IMG screen and Image Synth).
  constexpr int kUprightW = 48, kUprightH = 64;
  for (int orient = 1; orient <= 8; ++orient) {
    std::vector<uint8_t> raw;
    int rw = 0, rh = 0;
    makeRawForExifOrient(kUprightW, kUprightH, orient, raw, rw, rh);
    const std::vector<uint8_t> jpg = encodeJpegWithExifOrient(raw, rw, rh, orient, (orient % 2) == 0);
    REQUIRE(!jpg.empty());
    CHECK_EQ(readJpegExifOrientationFromMemory(jpg.data(), jpg.size()), orient);

    const std::string path = tmpPath(("v09922_exif_o" + std::to_string(orient) + ".jpg").c_str());
    {
      std::ofstream out(path, std::ios::binary);
      REQUIRE(out.good());
      out.write(reinterpret_cast<const char*>(jpg.data()), static_cast<std::streamsize>(jpg.size()));
    }
    CHECK_EQ(readJpegExifOrientationFromFile(path), orient);

    ImageData loaded;
    std::string err;
    REQUIRE(loadImageFile(path, loaded, err));
    CHECK_EQ(loaded.width, kUprightW);
    CHECK_EQ(loaded.height, kUprightH);
    CHECK_EQ(loaded.fileWidth, kUprightW);
    CHECK_EQ(loaded.fileHeight, kUprightH);
    checkQuadrants(loaded);

    // ImageGrid used by IMG screen & Image Synth must also have upright aspect & colors.
    ImageGrid grid;
    grid.build(loaded);
    CHECK_EQ(grid.cols(), kUprightW);
    CHECK_NEAR(grid.aspect(), static_cast<float>(kUprightW) / kUprightH, 0.01f);
    CHECK(grid.at(ImageGrid::Red, 24, kUprightW / 4) > 0.85f);
    CHECK(grid.at(ImageGrid::Green, 24, kUprightW * 3 / 4) > 0.85f);
    CHECK(grid.at(ImageGrid::Blue, 96, kUprightW / 4) > 0.85f);
    CHECK(grid.at(ImageGrid::Red, 96, kUprightW * 3 / 4) > 0.85f);
    CHECK(grid.at(ImageGrid::Green, 96, kUprightW * 3 / 4) > 0.85f);
  }

  // Oversized portrait JPEG (> kImageLoadMax): raw 1600x1200 + Orientation 6 ->
  // upright file size 1200x1600, loaded 768x1024 with upright quadrants.
  {
    std::vector<uint8_t> raw;
    int rw = 0, rh = 0;
    makeRawForExifOrient(1200, 1600, 6, raw, rw, rh);
    CHECK_EQ(rw, 1600);
    CHECK_EQ(rh, 1200);
    const std::vector<uint8_t> jpg = encodeJpegWithExifOrient(raw, rw, rh, 6, false);
    const std::string path = tmpPath("v09922_exif_large_o6.jpg");
    {
      std::ofstream out(path, std::ios::binary);
      REQUIRE(out.good());
      out.write(reinterpret_cast<const char*>(jpg.data()), static_cast<std::streamsize>(jpg.size()));
    }
    ImageData loaded;
    std::string err;
    REQUIRE(loadImageFile(path, loaded, err));
    CHECK_EQ(loaded.width, 768);
    CHECK_EQ(loaded.height, 1024);
    CHECK_EQ(loaded.fileWidth, 1200);
    CHECK_EQ(loaded.fileHeight, 1600);
    checkQuadrants(loaded);
  }

  // Malformed / truncated EXIF APP1 payloads must safely return 1.
  const uint8_t bad1[] = {'E', 'x', 'i', 'f', 0, 0, 'I', 'I', 42, 0};
  CHECK_EQ(parseExifOrientationFromApp1(bad1, sizeof bad1), 1);
  const uint8_t bad2[] = {0xFF, 0xD8, 0xFF, 0xE1, 0x00, 0x10, 'E', 'x', 'i', 'f', 0, 0, 'X', 'X'};
  CHECK_EQ(readJpegExifOrientationFromMemory(bad2, sizeof bad2), 1);
}

TEST(image, prepared_again_takes_the_material_over) {
  FileResourceLoader loader(std::string(OG_SOURCE_DIR) + "/assets");
  Patch p = imagePatch("Images/landscape.png");
  PreparedPatch first;
  preparePatch(p, first, &loader);
  REQUIRE(first.res.images[0] != nullptr);
  CHECK_EQ(first.imageFileSize[0].first, 1024);
  CHECK_EQ(first.imageFileSize[0].second, 683);
  const ResourceReuse reuse = resourceReuseFrom(first, config::kDefaultSampleRate);

  // An envelope edit: the picture is the same object, not built again.
  Patch env = p;
  env.channels[0].amp.env.points[1].time = 50.0f;
  PreparedPatch second;
  preparePatch(env, second, nullptr, config::kDefaultSampleRate, &reuse);  // no loader: nothing may be read
  CHECK(second.res.images[0] == first.res.images[0]);
  CHECK(second.warnings.empty());
  CHECK_EQ(second.imageFileSize[0].first, 1024);

  // A develop change: the undeveloped grid is taken over and developed; the
  // result equals a preparation from the file.
  Patch dev = p;
  dev.images[0].develop.exposure = 1.0f;
  PreparedPatch third, fresh;
  preparePatch(dev, third, nullptr, config::kDefaultSampleRate, &reuse);
  preparePatch(dev, fresh, &loader);
  REQUIRE(third.res.images[0] != nullptr && fresh.res.images[0] != nullptr);
  CHECK(third.sourceImages[0].get() == first.res.images[0]);
  CHECK(sameGrid(*third.res.images[0], *fresh.res.images[0]));

  // Another file: read (a missing one only warns).
  Patch other = p;
  other.images[0].set("Images/stripes.png");
  PreparedPatch fourth;
  preparePatch(other, fourth, &loader, config::kDefaultSampleRate, &reuse);
  REQUIRE(fourth.res.images[0] != nullptr);
  CHECK(fourth.res.images[0] != first.res.images[0]);
  // Another sample rate: nothing is taken over.
  PreparedPatch fifth;
  preparePatch(env, fifth, &loader, 44100.0, &reuse);
  CHECK(fifth.res.images[0] != first.res.images[0]);
}

TEST(engine, speaker_path_mono_gain_and_limit) {
  Engine e;
  e.prepare(48000.0, 256);
  Patch p = makeInitPatch();  // a VA saw
  REQUIRE(e.setPatch(p));
  std::vector<float> l(256), r(256);
  e.process(l.data(), r.data(), 256);
  e.postEvent(Event::noteOn(60, 1.0f));
  // Headphones (the default): stereo as before.
  for (int i = 0; i < 40; ++i) e.process(l.data(), r.data(), 256);
  float peakOff = 0.0f;
  for (float v : l) peakOff = std::max(peakOff, std::fabs(v));
  REQUIRE(peakOff > 0.01f);
  // The speaker: both outputs the same, louder by the speaker gain, never
  // above the limiter's ceiling.
  e.setSpeakerOutput(true);
  float peakOn = 0.0f;
  bool same = true;
  for (int i = 0; i < 40; ++i) {
    e.process(l.data(), r.data(), 256);
    for (int k = 0; k < 256; ++k) {
      same = same && l[static_cast<size_t>(k)] == r[static_cast<size_t>(k)];
      peakOn = std::max(peakOn, std::fabs(l[static_cast<size_t>(k)]));
    }
  }
  CHECK(same);
  CHECK(peakOn > peakOff * 1.2f);
  CHECK(peakOn <= std::pow(10.0f, static_cast<float>(config::kLimiterCeilingDb) / 20.0f) + 1e-6f);
  // A large gain: the limiter holds the ceiling (gain only).
  e.setSpeakerGainDb(30.0f);
  float peakHot = 0.0f;
  for (int i = 0; i < 80; ++i) {
    e.process(l.data(), r.data(), 256);
    for (float v : l) peakHot = std::max(peakHot, std::fabs(v));
  }
  CHECK(peakHot <= std::pow(10.0f, static_cast<float>(config::kLimiterCeilingDb) / 20.0f) + 1e-6f);
  CHECK(e.stats().minSpeakerGain < 0.5f);
  CHECK(e.stats().speakerReducedSamples > 0u);
}

TEST(engine, speaker_eq_cuts_the_low_end) {
  // C1 (32.7 Hz, a saw's fundamental): mostly removed with SPEAKER EQ on.
  auto level = [](bool eq) {
    Engine e;
    e.prepare(48000.0, 256);
    Patch p = makeInitPatch();
    p.channels[0].setParam("main_wave", 0);
    if (!e.setPatch(p)) return -1.0;
    e.setSpeakerOutput(true);
    e.setSpeakerEq(eq);
    std::vector<float> l(256), r(256);
    e.process(l.data(), r.data(), 256);
    e.postEvent(Event::noteOn(24, 1.0f));
    double sum = 0.0;
    int n = 0;
    for (int i = 0; i < 100; ++i) {
      e.process(l.data(), r.data(), 256);
      if (i < 40) continue;
      for (float v : l) {
        sum += static_cast<double>(v) * v;
        ++n;
      }
    }
    return std::sqrt(sum / n);
  };
  const double off = level(false), on = level(true);
  REQUIRE(off > 1e-3 && on >= 0.0);
  CHECK(on < off * 0.5);
}

TEST(engine, output_history_for_the_spectrogram) {
  Engine e;
  e.prepare(48000.0, 128);
  REQUIRE(e.setPatch(makeInitPatch()));
  std::vector<float> l(128), r(128);
  e.postEvent(Event::noteOn(69, 1.0f));
  DisplayTap& tap = e.display();
  tap.takeOutputPeak();  // the UI reads: the history is written
  std::vector<float> lastL, lastR;
  for (int i = 0; i < 100; ++i) {
    e.process(l.data(), r.data(), 128);
    if (i % 20 == 0) tap.takeOutputPeak();
    lastL = l;
    lastR = r;
  }
  const uint64_t end = tap.historyEnd();
  CHECK(end >= 12800u - 128u);
  std::vector<float> h(128);
  REQUIRE(tap.history(h.data(), 128, end));
  for (int k = 0; k < 128; ++k)
    CHECK_NEAR(h[static_cast<size_t>(k)], 0.5f * (lastL[static_cast<size_t>(k)] + lastR[static_cast<size_t>(k)]), 1e-6f);
  // Asked for more than it keeps, or for frames already overwritten: no.
  CHECK(!tap.history(h.data(), 128, end - DisplayTap::kHistory));
}

TEST(settings, speaker_eq) {
  DeviceSettings d;
  CHECK(!d.speakerEq);  // off until the author has compared both
  Settings s;
  s.device.speakerEq = true;
  Settings back;
  CHECK(settingsFromJson(settingsToJson(s), back).ok);
  CHECK(back.device.speakerEq);
}

TEST(settings, clock_hold) {
  DeviceSettings d;
  CHECK(d.clockHold);  // on: decided after the battery measurement (2026-12-24)
  Settings s;
  s.device.clockHold = false;
  Settings back;
  CHECK(settingsFromJson(settingsToJson(s), back).ok);
  CHECK(!back.device.clockHold);
  CHECK(!(back.device == d));
  // A settings.json from before it has the default.
  Settings old;
  CHECK(settingsFromJson("{\"audio\":{\"buffer\":128}}", old).ok);
  CHECK(old.device.clockHold);
}

TEST(ui, envelope_edit_prepared_on_the_worker_keeps_the_picture) {
  // The app prepares edits on the worker (v0.98.3.1): an amp envelope
  // template does not read or build the picture again, the patch the engine
  // gets has the new envelope and the same picture.
  namespace fs = std::filesystem;
  const std::string d = std::string(OG_TEST_TMP_DIR) + "/v09831_worker";
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d + "/Patches", ec);
  fs::create_directories(d + "/Images", ec);
  fs::copy_file(std::string(OG_SOURCE_DIR) + "/tests/fixtures/factory_v0.98/10_ImageSynth_Ruins.json", d + "/Patches/10.json");
  fs::copy_file(std::string(OG_SOURCE_DIR) + "/assets/images/landscape.png", d + "/Images/landscape.png");
  Engine e;
  e.prepare(48000.0);
  ui::Synth s(e);
  s.setBackgroundEdits(true);
  REQUIRE(s.scanData(d) > 0);
  REQUIRE(s.selectPatch(0));
  std::vector<float> l(128), r(128);
  for (int i = 0; i < 40; ++i) e.process(l.data(), r.data(), 128);
  REQUIRE(e.currentPatch() && e.currentPatch()->res.images[0]);
  const ImageGrid* before = e.currentPatch()->res.images[0];
  REQUIRE(s.preparedImage("Images/landscape.png", true).get() == before);
  CHECK_EQ(s.preparedImageSize("Images/landscape.png").first, 1024);
  EnvelopeDef env = s.patch().channels[0].amp.env;
  env.points[1].time = 33.0f;
  s.setEnvelope(kAmpEnvId, env);  // channel A's AMP envelope
  s.waitLoad();
  for (int i = 0; i < 400; ++i) e.process(l.data(), r.data(), 128);  // past the patch-change fade
  REQUIRE(e.currentPatch() != nullptr);
  CHECK_NEAR(e.currentPatch()->patch.channels[0].amp.env.points[1].time, 33.0f, 1e-4);
  CHECK(e.currentPatch()->res.images[0] == before);
}
