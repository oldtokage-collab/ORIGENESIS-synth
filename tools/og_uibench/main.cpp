// og_uibench: time to draw each UI screen (UI_SPEC 16.1: the UI load is
// measured and reported like og_bench). Every screen is drawn in full
// (`force`), so the numbers are the worst case: a screen that did not
// change is not drawn at all. The PLAY views with sound include taking the
// capture from the engine and its analysis (FFT); the engine itself runs
// between the frames and is not timed (it is og_bench's).
//
//   og_uibench [--frames N] [--repeats R] [--fonts DIR] [--assets DIR] [--out FILE.md]
//
// The cases of the other modes load their patches (and samples / images) from
// the assets folder (default: `assets`, run from the repository).
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "app.h"
#include "config.h"
#include "core/engine.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "shot.h"
#include "synth.h"

namespace {

using og::ui::Key;

struct Case {
  const char* name;
  std::vector<Key> keys;  // pressed and released from a fresh app
  bool sound = false;     // engine on, A D G held, then `keys`
  const char* patches = nullptr;  // patch folder under --assets (with sound)
  int patch = 0;
  bool step = false;  // v0.97: a value changed (→ / ←) before every frame (IMG: the develop runs)
};

struct Bench {
  og::ui::App* app = nullptr;
  og::Engine* engine = nullptr;
  og::ui::Input in;
  std::vector<og::ui::KeyAction> acts;
  std::vector<float> l = std::vector<float>(256), r = std::vector<float>(256);
  double ms = 0.0;
  void audio(double dt) {
    if (!engine) return;
    for (int f = static_cast<int>(dt * 48.0); f > 0; f -= 256) engine->process(l.data(), r.data(), std::min(f, 256));
  }
  void key(Key k, bool down, bool up) {
    acts.clear();
    if (down) in.keyDown(k, ms, acts);
    if (up) in.keyUp(k, ms + 5.0, acts);
    for (const auto& a : acts) app->handle(a, ms);
    audio(50.0);
    ms += 50.0;
  }
  void tapOnly(Key k) {  // the key alone (timed with the frame), no audio
    acts.clear();
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (const auto& a : acts) app->handle(a, ms);
  }
};

}  // namespace

int main(int argc, char** argv) {
  int frames = 300, repeats = 5;
  std::string fontsDir, outPath, assets = "assets";
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if (a == "--frames") frames = std::max(1, std::atoi(next().c_str()));
    else if (a == "--repeats") repeats = std::max(1, std::atoi(next().c_str()));
    else if (a == "--fonts") fontsDir = next();
    else if (a == "--assets") assets = next();
    else if (a == "--out") outPath = next();
    else {
      std::fprintf(stderr, "usage: og_uibench [--frames N] [--repeats R] [--fonts DIR] [--assets DIR] [--out FILE.md]\n");
      return 2;
    }
  }
  og::ui::Fonts fonts;
  std::string err;
  if (!fonts.load(og::ui::findFontDir(fontsDir, argv[0]), &err)) {
    std::fprintf(stderr, "og_uibench: %s\n", err.c_str());
    return 1;
  }
  const std::vector<Case> cases = {
      {"PLAY, silent", {}, false},
      {"PLAY Scope, 3 notes", {}, true},
      {"PLAY Scope, A B C overlay", {}, true},  // Shift + VIEW below
      {"PLAY Stereo, 3 notes", {Key::K4}, true},
      {"PLAY Spectrum (FFT 2048), 3 notes", {Key::K4, Key::K4}, true},
      {"PLAY Spectrogram (FFT 8192, v0.98.3.1), 3 notes", {Key::K4, Key::K4, Key::K4}, true},
      {"CH A page column", {Key::Tab}, false},
      {"CH A SOURCE VA (waveform, rows)", {Key::Tab, Key::C, Key::X}, false},
      {"CH A SOURCE FM (algorithm, rows)", {Key::Tab, Key::C, Key::C, Key::X}, false},
      {"CH A FM operator page", {Key::Tab, Key::C, Key::C, Key::K7}, false},
      {"CH A SOURCE WT (frames), 3 notes", {Key::Tab, Key::C, Key::C, Key::C, Key::X}, true},
      {"CH A SOURCE ADD (partials), 3 notes", {Key::Tab, Key::C, Key::C, Key::C, Key::C, Key::X}, true},
      {"CH A SOURCE GRAN (sample, grains), 3 notes", {Key::Tab, Key::C}, true, "patches/v0.3", 5},
      {"CH A SOURCE SAMP (sample, loop), 3 notes", {Key::Tab, Key::C}, true, "patches/v0.3", 1},
      {"CH A SOURCE IMG (picture), 3 notes", {Key::Tab, Key::C}, true, "patches/v0.4", 5},
      {"CH A SOURCE VECTOR (plane, path), 3 notes", {Key::Tab, Key::C}, true, "patches/v0.96.1", 4},
      {"CH A SOURCE WEST (fold curve, gate), 3 notes", {Key::Tab, Key::C}, true, "patches/v0.96.2", 6},
      {"CH A SOURCE MODAL (resonances), 3 notes", {Key::Tab, Key::C}, true, "patches/v0.96.3", 6},
      {"CH A SOURCE VOCODER (bands), 3 notes", {Key::Tab, Key::C}, true, "patches/v0.96.4", 0},
      {"CH A SOURCE GRAND (strings, soundboard), 3 notes", {Key::Tab, Key::C}, true, "patches/grand", 0},
      {"CH A VOICE (lyrics, vowels, table), 3 notes", {Key::Tab, Key::C}, true, "patches/v0.80", 2},
      {"CH A VOICE lyrics entry", {Key::Tab, Key::C, Key::K4}, true, "patches/v0.80", 2},
      {"CH A SLOT 1 FILTER (response, live), 3 notes", {Key::Tab, Key::X, Key::C, Key::K4}, true},
      {"CH A SLOT 1 COMB (response), 3 notes", {Key::Tab, Key::X, Key::C, Key::K4, Key::K4}, true},
      {"CH A SLOT 1 SHAPER (curve, sine), 3 notes", {Key::Tab, Key::X, Key::C, Key::K4, Key::K4, Key::K4, Key::K4, Key::K4},
       true},
      {"CH A SLOT 1 IMG FLT (picture), 3 notes", {Key::Tab, Key::X, Key::C}, true, "patches/v0.4", 7},
      {"CH A AMP (envelope, rows), 3 notes", {Key::Tab, Key::X, Key::X, Key::X, Key::C}, true},
      {"MOD ENV (envelope, POINT, ADSR), 3 notes", {Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Enter}, true},
      {"MOD LFO (wave, rows), 3 notes", {Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::C, Key::Enter}, true},
      {"MOD MATRIX (16 slots), 3 notes", {Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::C, Key::C, Key::Enter}, true,
       "../patches/factory", 1},
      {"MOD ENV, the page buttons focused", {Key::Tab, Key::Tab, Key::Tab, Key::Tab}, false},
      {"PERF ARP (roll, rows), ARP on, 3 notes", {Key::K5, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab}, true},
      {"PERF STEP (16 steps, rows), 3 notes", {Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::C}, true},
      {"PERF GLITCH (output, Chaos pool), 3 notes", {Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::C, Key::C}, true},
      {"FX pads, 3 notes", {Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab}, true},
      {"FX DELAY (echoes, rows), 3 notes", {Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::X, Key::C, Key::Enter},
       true},
      {"FX LIMITER (GR history, meters), 3 notes",
       {Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::X, Key::C, Key::C, Key::C, Key::Enter}, true},
      {"PATCH LIST (thumbnail, rows), 3 notes",
       {Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::X, Key::X, Key::X}, true, "patches/v0.3", 0},
      {"PATCH SAVE (name, categories, destination)",
       {Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Esc, Key::C, Key::Enter}, false},
      {"PATCH CARD (preview, facts)",
       {Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Esc, Key::C, Key::C, Key::Enter}, false},
      {"PATCH WAVES (8 frames, panel)",
       {Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Esc, Key::C, Key::C, Key::C, Key::Enter,
        Key::K6, Key::C, Key::K6, Key::K6, Key::C, Key::K6, Key::K6, Key::K6},
       false},
      // v0.97: IMG with the landscape (1024 x 683; the develop at 1024 columns).
      {"IMG catalog (pictures, details), 3 notes", {Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab}, true,
       "patches/v0.4", 5},
      {"IMG BASIC (picture, histogram, rows), 3 notes",
       {Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Enter, Key::X, Key::X, Key::C, Key::C}, true,
       "patches/v0.4", 5},
      {"IMG BASIC, EXPOSURE changed every frame (develop + draw)",
       {Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Enter, Key::X, Key::X}, true, "patches/v0.4", 5, true},
      {"IMG BASIC, CLARITY changed every frame (develop + draw)",
       {Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Enter, Key::X, Key::X, Key::X, Key::X, Key::X, Key::X,
        Key::X, Key::X, Key::X},
       true, "patches/v0.4", 5, true},
      {"IMG CURVE (histogram, curve), 3 notes",
       {Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Enter, Key::K5, Key::K6}, true, "patches/v0.4", 5},
      {"IMG CROP (whole picture, frame), 3 notes",
       {Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Enter, Key::K4, Key::C, Key::C}, true, "patches/v0.4", 5},
      {"SET page open", {Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab, Key::Tab,
                         Key::Enter},
       false},
  };
  std::ostringstream md;
  md << "# og_uibench results\n\n"
     << "- " << og::config::kProductName << " v" << OG_VERSION_STRING << "\n"
     << "- Full redraw of the 320 x 170 canvas (header, body, soft keys), " << frames << " frames per run, best of "
     << repeats << "\n"
     << "- PLAY with sound: the init patch with three notes held; each frame takes a new capture from the\n"
     << "  engine (FFT for Spectrum / Spectrogram). The engine runs between frames, untimed (og_bench)\n"
     << "- CH screens with sound: the graph follows the sounding voice (ModeDisplay). WT / ADD: the init\n"
     << "  patch switched to the mode; GRAN / SAMP / IMG / VOICE: patches from assets/patches\n"
     << "- Budget at 30 fps: 33.3 ms per frame; the column shows the share of that budget on this PC\n"
     << "  (the device is expected to be several times slower: to be measured on it, UI_SPEC 18)\n\n"
     << "| screen | us / frame | share of 33.3 ms |\n|---|---|---|\n";
  for (size_t ci = 0; ci < cases.size(); ++ci) {
    const Case& cs = cases[ci];
    std::unique_ptr<og::Engine> engine;
    std::unique_ptr<og::ui::Synth> synth;
    if (cs.sound) {
      engine = std::make_unique<og::Engine>();
      engine->prepare(48000.0);
      synth = std::make_unique<og::ui::Synth>(*engine);
      if (!cs.patches) {
        synth->useInitPatch();
      } else if (synth->scanPatches(assets + "/" + cs.patches) <= cs.patch || !synth->selectPatch(cs.patch)) {
        std::fprintf(stderr, "og_uibench: no patch %d in %s/%s (--assets)\n", cs.patch, assets.c_str(), cs.patches);
        return 1;
      }
    }
    og::ui::App app(fonts, synth.get());
    Bench b;
    b.app = &app;
    b.engine = engine.get();
    if (cs.sound) {
      for (Key k : {Key::A, Key::D, Key::G}) b.key(k, true, false);
      if (std::string(cs.name).find("overlay") != std::string::npos) {
        b.in.keyDown(Key::Shift, b.ms, b.acts);
        b.key(Key::K4, true, true);
        b.in.keyUp(Key::Shift, b.ms, b.acts);
      }
    }
    for (Key k : cs.keys) b.key(k, true, true);
    og::ui::Canvas c;
    for (int w = 0; w < 30; ++w) {  // warm up: glyph cache, first captures
      b.audio(1000.0 / 30.0);
      b.ms += 1000.0 / 30.0;
      app.draw(c, b.ms, true);
    }
    double best = 1e30;
    for (int rep = 0; rep < repeats; ++rep) {
      double total = 0.0;
      for (int f = 0; f < frames; ++f) {
        b.audio(1000.0 / 30.0);
        b.ms += 1000.0 / 30.0;
        const auto t0 = std::chrono::steady_clock::now();
        if (cs.step) b.tapOnly(f % 2 ? Key::Z : Key::C);
        app.draw(c, b.ms, true);
        total += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
      }
      best = std::min(best, total / frames);
    }
    char buf[160];
    std::snprintf(buf, sizeof buf, "| %s | %.0f | %.2f %% |\n", cs.name, best, 100.0 * best / 33333.3);
    md << buf;
  }
  md << "\nGlyphs in the cache after the run: " << fonts.cachedGlyphs() << "\n";
  std::printf("%s", md.str().c_str());
  if (!outPath.empty()) {
    std::ofstream f(outPath);
    f << md.str();
    if (!f) {
      std::fprintf(stderr, "og_uibench: cannot write %s\n", outPath.c_str());
      return 1;
    }
  }
  return 0;
}
