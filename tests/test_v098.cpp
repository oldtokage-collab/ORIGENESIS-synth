// v0.98.0: the code the simulator and the device share (platform/common) and
// the pure parts of the device code (platform/zero): the changed rectangle of
// the screen and RGB565, the key matrix of the Cardputer Zero read by
// MSC_SCAN, the shared command line, the engine without sound, the session.
#include <algorithm>
#include <chrono>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "audio_driver.h"
#include "core/engine.h"
#include "keymap.h"
#include "null_audio.h"
#include "screen_diff.h"
#include "session.h"
#include "test.h"

using namespace og;
using og::platform::ScreenRect;
using og::ui::Key;

TEST(platform, diff_finds_the_changed_rectangle) {
  const int w = 32, h = 10;
  std::vector<uint32_t> cur(static_cast<size_t>(w) * h, 0x101010u), prev = cur;
  CHECK(platform::diffAndStore(cur.data(), prev.data(), w, h).empty());

  cur[static_cast<size_t>(3 * w + 5)] = 0xFFFFFFu;  // one pixel
  ScreenRect r = platform::diffAndStore(cur.data(), prev.data(), w, h);
  CHECK_EQ(r.x0, 5);
  CHECK_EQ(r.x1, 6);
  CHECK_EQ(r.y0, 3);
  CHECK_EQ(r.y1, 4);
  CHECK_EQ(r.area(), 1);
  CHECK(prev == cur);  // brought up to date: nothing changed now
  CHECK(platform::diffAndStore(cur.data(), prev.data(), w, h).empty());

  cur[static_cast<size_t>(1 * w + 20)] = 1;  // two pixels: their bounding box
  cur[static_cast<size_t>(8 * w + 2)] = 2;
  r = platform::diffAndStore(cur.data(), prev.data(), w, h);
  CHECK_EQ(r.x0, 2);
  CHECK_EQ(r.x1, 21);
  CHECK_EQ(r.y0, 1);
  CHECK_EQ(r.y1, 9);

  cur[0] = 7;  // the corners
  cur[static_cast<size_t>(w * h - 1)] = 7;
  r = platform::diffAndStore(cur.data(), prev.data(), w, h);
  CHECK_EQ(r.width(), w);
  CHECK_EQ(r.height(), h);
}

TEST(platform, rgb565_colours_and_only_the_rectangle_is_written) {
  CHECK_EQ(platform::rgb565(0xFF0000u), 0xF800);
  CHECK_EQ(platform::rgb565(0x00FF00u), 0x07E0);
  CHECK_EQ(platform::rgb565(0x0000FFu), 0x001F);
  CHECK_EQ(platform::rgb565(0xFFFFFFu), 0xFFFF);
  CHECK_EQ(platform::rgb565(0x000000u), 0x0000);
  CHECK_EQ(platform::rgb565(0x080408u), 0x0821);  // the lowest bits kept of each colour

  const int w = 8, h = 4, stride = 20;  // rows longer than the picture, like a real buffer
  std::vector<uint32_t> src(static_cast<size_t>(w) * h, 0xFF0000u);
  std::vector<uint8_t> dst(static_cast<size_t>(stride) * h, 0xAA);
  const ScreenRect r{2, 1, 5, 3};
  platform::toRgb565(src.data(), w, r, dst.data(), stride);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < stride / 2; ++x) {
      uint16_t v;
      std::memcpy(&v, &dst[static_cast<size_t>(y * stride + x * 2)], 2);
      const bool in = x >= r.x0 && x < r.x1 && y >= r.y0 && y < r.y1;
      CHECK_EQ(v, in ? 0xF800 : 0xAAAA);
    }
  }
}

TEST(platform, zero_key_matrix) {
  // Measured on the device (MSC_SCAN = row * 16 + column).
  CHECK(zero::keyForScan(64) == Key::Esc);
  CHECK(zero::keyForScan(73) == Key::Tab);
  CHECK(zero::keyForScan(68) == Key::K1);
  CHECK(zero::keyForScan(0) == Key::K2);
  CHECK(zero::keyForScan(8) == Key::K0);
  CHECK(zero::keyForScan(9) == Key::Del);
  CHECK(zero::keyForScan(16) == Key::Q);
  CHECK(zero::keyForScan(25) == Key::P);
  CHECK(zero::keyForScan(32) == Key::A);
  CHECK(zero::keyForScan(35) == Key::F);
  CHECK(zero::keyForScan(41) == Key::Enter);
  CHECK(zero::keyForScan(48) == Key::Ctrl);
  CHECK(zero::keyForScan(49) == Key::Alt);
  CHECK(zero::keyForScan(50) == Key::Z);
  CHECK(zero::keyForScan(57) == Key::Space);
  CHECK(zero::keyForScan(65) == Key::Shift);
  CHECK(zero::keyForScan(66) == Key::Fn);
  CHECK(zero::keyForScan(67) == Key::Sym);
  // No key there.
  CHECK(zero::keyForScan(69) == Key::None);
  CHECK(zero::keyForScan(10) == Key::None);   // column 10 of row 0
  CHECK(zero::keyForScan(80) == Key::None);   // row 5
  CHECK(zero::keyForScan(-1) == Key::None);
  // Every key of the device once; TALK is not on it.
  int keys = 0;
  for (int k = 1; k < static_cast<int>(Key::kCount); ++k) {
    const int scan = zero::scanForKey(static_cast<Key>(k));
    if (static_cast<Key>(k) == Key::Talk) {
      CHECK_EQ(scan, -1);
      continue;
    }
    CHECK(scan >= 0);
    CHECK(zero::keyForScan(scan) == static_cast<Key>(k));
    ++keys;
  }
  CHECK_EQ(keys, 46);
}

TEST(platform, zero_keys_are_read_by_position_not_by_code) {
  zero::ScanDecoder d;
  zero::ScanDecoder::Result r;
  // F with fn held: the kernel sends KEY_UP (103), the position is still F's.
  CHECK(!d.feed(zero::kEvMsc, zero::kMscScan, 35, r));
  CHECK(d.feed(zero::kEvKey, 103, 1, r));
  CHECK(r.key == Key::F);
  CHECK(r.down);
  CHECK(!d.feed(zero::kEvSyn, 0, 0, r));
  CHECK(!d.feed(zero::kEvMsc, zero::kMscScan, 35, r));
  CHECK(d.feed(zero::kEvKey, 33, 0, r));  // released after fn: the plain code
  CHECK(r.key == Key::F);
  CHECK(!r.down);
  // A repeat is not a transition (the app repeats by itself).
  d.feed(zero::kEvMsc, zero::kMscScan, 32, r);
  CHECK(!d.feed(zero::kEvKey, 30, 2, r));
  // A key event without its position (never seen on the device) is dropped,
  // and a position is used once.
  d.feed(zero::kEvSyn, 0, 0, r);
  CHECK(!d.feed(zero::kEvKey, 30, 1, r));
  d.feed(zero::kEvMsc, zero::kMscScan, 32, r);
  CHECK(d.feed(zero::kEvKey, 30, 1, r));
  CHECK(!d.feed(zero::kEvKey, 30, 0, r));
  // The modifiers are keys like the others.
  d.feed(zero::kEvMsc, zero::kMscScan, 66, r);
  CHECK(d.feed(zero::kEvKey, 389, 1, r));
  CHECK(r.key == Key::Fn);
}

TEST(platform, block_meter) {
  platform::BlockMeter m;
  m.add(100.0, 1000.0);
  m.add(300.0, 1000.0);
  m.add(1500.0, 1000.0);  // longer than its period
  platform::BlockTimes t = m.take();
  CHECK_EQ(t.blocks, 3u);
  CHECK_EQ(t.late, 1u);
  CHECK_NEAR(t.maxUs, 1500.0, 0.01);
  CHECK_NEAR(t.meanUs, (100.0 + 300.0 + 1500.0) / 3.0, 0.01);
  t = m.take();  // cleared
  CHECK_EQ(t.blocks, 0u);
  CHECK_NEAR(t.maxUs, 0.0, 1e-9);
}

TEST(platform, shared_options) {
  const char* args[] = {"prog", "--period", "128", "--no-audio", "--lang", "ja", "--own", "--keys", "scale"};
  char** argv = const_cast<char**>(args);
  const int argc = 9;
  platform::Options o;
  int i = 1;
  CHECK(platform::parseSharedOption(argc, argv, i, o));
  CHECK_EQ(i, 2);  // left on the value
  CHECK_EQ(o.period, 128);
  CHECK(o.periodGiven);
  i = 3;
  CHECK(platform::parseSharedOption(argc, argv, i, o));
  CHECK(!o.audio);
  i = 4;
  CHECK(platform::parseSharedOption(argc, argv, i, o));
  CHECK(o.lang == "ja");
  i = 6;
  CHECK(!platform::parseSharedOption(argc, argv, i, o));  // the platform's own
  CHECK_EQ(i, 6);
  i = 7;
  CHECK(platform::parseSharedOption(argc, argv, i, o));
  CHECK_EQ(o.keyMap, 1);  // v0.98.4: the first patch's scale lock MAP
}

TEST(platform, null_audio_runs_the_engine_against_the_clock) {
  og::Engine e;
  e.prepare(48000.0);
  platform::NullAudio a;
  CHECK_EQ(a.mic(), -1);
  const auto t0 = std::chrono::steady_clock::now();
  REQUIRE(a.start(e, 48000, 256, nullptr));
  // v0.98.10.1: wait for 3 blocks (at most 2 s) instead of a fixed 120 ms:
  // under `ctest -j 8` the thread can start late (one run failed once).
  uint32_t blocks = 0;
  double maxUs = 0.0;
  for (int i = 0; i < 100 && blocks < 3u; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const platform::BlockTimes t = a.takeBlockTimes();
    blocks += t.blocks;
    maxUs = std::max(maxUs, t.maxUs);
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(60));
  a.stop();
  const platform::BlockTimes t = a.takeBlockTimes();
  blocks += t.blocks;
  maxUs = std::max(maxUs, t.maxUs);
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  CHECK(blocks >= 3u);  // it ran
  // At the clock's pace (5.33 ms a period), not as fast as it can: at most
  // the periods that passed, the 4 it may catch up and some slack.
  CHECK(blocks <= static_cast<uint32_t>(ms / 5.33) + 8u);
  CHECK(maxUs > 0.0);
  a.stop();  // twice is fine
}

TEST(platform, session_frame) {
  platform::Options o;
  o.patches = std::string(OG_SOURCE_DIR) + "/patches/factory";  // no settings.json is touched
  o.fonts = std::string(OG_SOURCE_DIR) + "/assets/fonts";
  o.lang = "en";
  o.splash = 0;  // v0.99.36: the keys and the frames are the app's
  platform::Session s("test", o);
  REQUIRE(s.init(""));
  CHECK(s.synth().patchCount() >= 64);
  platform::NullAudio audio;
  s.startAudio(&audio);
  CHECK(s.audioOn());
  CHECK(s.draw(0.0));   // the first frame draws
  CHECK(s.app().tab() == og::ui::Tab::Play);
  // TAB from the platform's key events: the next tab.
  s.input().keyDown(Key::Tab, 10.0, s.actions());
  s.input().keyUp(Key::Tab, 40.0, s.actions());
  s.handleKeys(50.0);
  CHECK(s.actions().empty());
  CHECK(s.app().tab() == og::ui::Tab::A);
  CHECK(s.draw(50.0));
  CHECK(s.app().status().cpuPercent >= 0);  // an audio driver runs: the header shows a load
  CHECK_EQ(s.app().status().mic, -1);       // and it has no microphone
  s.stopAudio();
  CHECK(!s.audioOn());
  // --no-audio: no driver is started.
  o.audio = false;
  platform::Session quiet("test", o);
  REQUIRE(quiet.init(""));
  quiet.startAudio(&audio);
  CHECK(!quiet.audioOn());
  quiet.draw(0.0);
  CHECK_EQ(quiet.app().status().cpuPercent, -1);
}
