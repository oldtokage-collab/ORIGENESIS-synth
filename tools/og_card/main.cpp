// og_card: patch <-> patch card (SPEC 11.3). A card is a PNG with the
// spectrogram of the patch's sound, its name and modes, an "ORIGENESIS" iTXt
// chunk (the full patch) and a QR code (the compact patch).
//
//   og_card --patch P.json --out card.png [options]   write a card
//   og_card --read card.png|card.jpg [--out P.json]  read a card (chunk, then QR)
//   og_card --dump-defaults                          defaults snapshot of the code
//   og_card --update-defaults [app/card_defaults.inc]  add new defaults to the
//                                                    current card format (append only)
//
// Sound of the card's spectrogram: one note (default C4 for 3 s) or a score.
//   --note <C4|60>  --seconds <s>  --velocity <1..127>  --score <S.txt|S.mid>
// Other options: --data <dir> (resources), --settings, --sr, --max-length,
//   --no-qr (chunk only), --time (print the times of the steps), --check (read
//   the card back as written, without the chunk, as JPEG, enlarged, and in
//   photo-like ways: tools/common/card_check.h; exit code 4 when one near the
//   card as written fails).
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

#include "config.h"
#include "core/prepared_patch.h"
#include "core/spectrogram.h"
#include "file_util.h"
#include "midi_file.h"
#include "offline_render.h"
#include "card_check.h"
#include "card_text.h"
#include "gfx/font.h"
#include "patch_card.h"
#include "patch_meta.h"
#include "shot.h"
#include "patch_json.h"
#include "resource_loader.h"
#include "score.h"
#include "settings.h"

namespace {

void usage() {
  std::fprintf(stderr,
               "%s og_card %s\n"
               "usage: og_card --patch P.json --out card.png [--note C4] [--seconds 3] [--velocity 100]\n"
               "               [--score S.txt|S.mid] [--data dir] [--settings file] [--sr hz]\n"
               "               [--max-length s] [--no-qr] [--time] [--check]\n"
               "       og_card --read card.png|card.jpg [--out P.json]\n"
               "       og_card --dump-defaults | --update-defaults [app/card_defaults.inc]\n",
               og::config::kProductName, og::config::kVersion);
}

double msSince(std::chrono::steady_clock::time_point t0) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

// Append-only update of the current card format's snapshot in
// app/card_defaults.inc (SPEC 11.3): adds new modes / parameters, refuses
// when a stored default differs from the code (that needs a new card format).
int updateDefaults(const std::string& path) {
  std::string text, err;
  if (!og::readTextFile(path, text, &err)) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 1;
  }
  const std::string head = "const char kCardDefaults" + std::to_string(og::kCardFormat) + "[] = R\"OGDEF(";
  const size_t a = text.find(head);
  const size_t b = a == std::string::npos ? a : text.find(")OGDEF\"", a);
  if (b == std::string::npos) {
    std::fprintf(stderr, "%s: no snapshot of card format %d\n", path.c_str(), og::kCardFormat);
    return 1;
  }
  const size_t from = a + head.size();
  std::vector<std::string> added, changed;
  const std::string merged = og::appendCardDefaults(text.substr(from, b - from), added, changed);
  if (!changed.empty()) {
    std::fprintf(stderr, "card format %d: these stored defaults differ from the code; a changed default needs a new "
                         "card format (SPEC 11.3), nothing written:\n", og::kCardFormat);
    for (const std::string& c : changed) std::fprintf(stderr, "  %s\n", c.c_str());
    return 1;
  }
  if (added.empty()) {
    std::printf("card format %d: the snapshot already has every default\n", og::kCardFormat);
    return 0;
  }
  text.replace(from, b - from, "\n" + merged);
  if (!og::writeFileAtomic(path, text, &err)) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 1;
  }
  std::printf("card format %d: added %zu defaults to %s\n", og::kCardFormat, added.size(), path.c_str());
  for (const std::string& s : added) std::printf("  %s\n", s.c_str());
  return 0;
}

#ifdef _WIN32
// Read Unicode command-line arguments and convert to UTF-8 so non-ASCII
// paths (e.g. Japanese filenames on CP932 Windows) match std::filesystem::path.
std::vector<std::string> utf8CommandLineArgs(int argc, char** argv) {
  int wargc = 0;
  LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
  if (!wargv || wargc <= 0) {
    std::vector<std::string> out;
    out.reserve(static_cast<size_t>(argc));
    for (int i = 0; i < argc; ++i) out.emplace_back(argv[i]);
    return out;
  }
  std::vector<std::string> out;
  out.reserve(static_cast<size_t>(wargc));
  for (int i = 0; i < wargc; ++i) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, nullptr, 0, nullptr, nullptr);
    if (n > 1) {
      std::string s(static_cast<size_t>(n - 1), '\0');
      WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, s.data(), n, nullptr, nullptr);
      out.push_back(std::move(s));
    } else {
      out.emplace_back();
    }
  }
  LocalFree(wargv);
  return out;
}
#endif

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  const std::vector<std::string> args = utf8CommandLineArgs(argc, argv);
#else
  std::vector<std::string> args;
  args.reserve(static_cast<size_t>(argc));
  for (int i = 0; i < argc; ++i) args.emplace_back(argv[i]);
#endif
  std::string patchPath, outPath, readPath, scorePath, dataDir, settingsPath, noteText = "C4";
  double seconds = 3.0;
  int velocity = 100;
  bool qr = true, timing = false, check = false;
  og::RenderOptions opt;
  for (size_t i = 1; i < args.size(); ++i) {
    const std::string& a = args[i];
    auto value = [&](const char* name) -> std::string {
      if (i + 1 >= args.size()) {
        std::fprintf(stderr, "missing value for %s\n", name);
        std::exit(2);
      }
      return args[++i];
    };
    if (a == "--patch") patchPath = value("--patch");
    else if (a == "--out") outPath = value("--out");
    else if (a == "--read") readPath = value("--read");
    else if (a == "--score") scorePath = value("--score");
    else if (a == "--note") noteText = value("--note");
    else if (a == "--seconds") seconds = std::atof(value("--seconds").c_str());
    else if (a == "--velocity") velocity = std::atoi(value("--velocity").c_str());
    else if (a == "--data") dataDir = value("--data");
    else if (a == "--settings") settingsPath = value("--settings");
    else if (a == "--sr") opt.sampleRate = std::atof(value("--sr").c_str());
    else if (a == "--max-length") opt.maxLength = std::atof(value("--max-length").c_str());
    else if (a == "--no-qr") qr = false;
    else if (a == "--time") timing = true;
    else if (a == "--check") check = true;
    else if (a == "--dump-defaults") {
      std::fputs(og::currentCardDefaults().c_str(), stdout);
      return 0;
    } else if (a == "--update-defaults") {
      return updateDefaults(i + 1 < args.size() && !args[i + 1].empty() && args[i + 1][0] != '-' ? args[i + 1] : "app/card_defaults.inc");
    } else if (a == "--help" || a == "-h") {
      usage();
      return 0;
    } else {
      std::fprintf(stderr, "unknown option %s\n", a.c_str());
      usage();
      return 2;
    }
  }
  std::string err;

  if (!readPath.empty()) {
    const auto t0 = std::chrono::steady_clock::now();
    const og::CardReadResult r = og::readPatchCard(readPath);
    const double ms = msSince(t0);
    for (const std::string& w : r.warnings) std::fprintf(stderr, "warning: %s\n", w.c_str());
    if (!r.ok) {
      std::fprintf(stderr, "%s: %s\n", readPath.c_str(), r.error.c_str());
      return r.isCard ? 1 : 3;
    }
    std::printf("%s: patch card format %d, read from the %s\n", readPath.c_str(), r.format,
                r.source == og::CardSource::Chunk ? "iTXt chunk" : "QR code");
    std::printf("  name: %s\n", r.patch.name.data());
    if (r.resources.empty()) {
      std::printf("  needs no material\n");
    } else {
      std::printf("  needs material:\n");
      for (const std::string& s : r.resources) std::printf("    %s\n", s.c_str());
    }
    if (timing) std::printf("  read time: %.1f ms\n", ms);
    if (!outPath.empty() && !og::savePatchFile(outPath, r.patch, &err)) {
      std::fprintf(stderr, "%s\n", err.c_str());
      return 1;
    }
    return 0;
  }

  if (patchPath.empty() || outPath.empty()) {
    usage();
    return 2;
  }
  og::Patch patch;
  og::PatchMeta meta;  // v0.95.1: category, tags and author go into the card
  const og::PatchIoResult pr = og::loadPatchFileWithMeta(patchPath, patch, meta);
  if (!pr.ok) {
    std::fprintf(stderr, "patch %s: %s\n", patchPath.c_str(), pr.error.c_str());
    return 1;
  }
  for (const std::string& w : pr.warnings) std::fprintf(stderr, "patch warning: %s\n", w.c_str());

  // The sound: one note or a score.
  og::Score score;
  std::string caption;
  if (!scorePath.empty()) {
    if (og::isMidiFilePath(scorePath)) {
      if (!og::loadMidiFile(scorePath, score, err)) {
        std::fprintf(stderr, "midi %s: %s\n", scorePath.c_str(), err.c_str());
        return 1;
      }
    } else {
      std::string text;
      if (!og::readTextFile(scorePath, text, &err) || !og::parseScore(text, score, err)) {
        std::fprintf(stderr, "score %s: %s\n", scorePath.c_str(), err.c_str());
        return 1;
      }
    }
    if (!score.patchChanges.empty()) {
      std::fprintf(stderr, "og_card does not support patch changes in the score\n");
      return 2;
    }
    caption = og::fileName(scorePath);
  } else {
    int note = 60;
    if (!og::parseNoteName(noteText, note) || !(seconds > 0.0) || velocity < 1 || velocity > 127) {
      std::fprintf(stderr, "--note must be a note name or 0..127, --seconds > 0, --velocity 1..127\n");
      return 2;
    }
    char text[96];
    std::snprintf(text, sizeof text, "0 note %d %d %.3f\n", note, velocity, seconds);
    if (!og::parseScore(text, score, err)) {
      std::fprintf(stderr, "%s\n", err.c_str());
      return 1;
    }
    char cap[64];
    std::snprintf(cap, sizeof cap, "%s  %.1f s", noteText.c_str(), seconds);
    caption = cap;
  }
  if (!settingsPath.empty()) {
    og::Settings st;
    const og::SettingsIoResult r = og::loadSettingsFile(settingsPath, st);
    if (!r.ok) {
      std::fprintf(stderr, "settings %s: %s\n", settingsPath.c_str(), r.error.c_str());
      return 1;
    }
    opt.perform = st.perform;
  }
  if (dataDir.empty()) {
    dataDir = og::parentPath(patchPath);
    if (dataDir.empty()) dataDir = ".";
  }
  og::FileResourceLoader loader(dataDir);
  opt.loader = &loader;
  {
    auto pp = std::make_unique<og::PreparedPatch>();
    og::preparePatch(patch, *pp, &loader, opt.sampleRate);
    for (const std::string& w : pp->warnings) std::fprintf(stderr, "resource error: %s\n", w.c_str());
    if (!pp->warnings.empty()) {
      std::fprintf(stderr, "the card's sound needs the material (--data)\n");
      return 1;
    }
  }
  auto t0 = std::chrono::steady_clock::now();
  og::RenderResult rr;
  if (!og::renderOffline(patch, score, opt, rr, err)) {
    std::fprintf(stderr, "render failed: %s\n", err.c_str());
    return 1;
  }
  const double renderMs = msSince(t0);
  t0 = std::chrono::steady_clock::now();
  og::SpectrogramSettings ss;
  ss.pitch.rows = 128;
  ss.pitch.lowHz = 50.0f;
  ss.pitch.highHz = 10000.0f;
  ss.colsPerSecond = 64.0f;
  og::Spectrogram sp;
  if (!og::analyzeSpectrogram(rr.left.data(), rr.right.data(), rr.left.size(), opt.sampleRate, ss, sp, &err)) {
    std::fprintf(stderr, "spectrogram: %s\n", err.c_str());
    return 1;
  }
  const double spectroMs = msSince(t0);
  t0 = std::chrono::steady_clock::now();
  og::CardOptions co;
  co.qr = qr;
  co.caption = caption;
  co.meta = &meta;
  // v0.95.1: the text in the UI's TrueType faces (Japanese / Chinese names
  // as they are); the 5 x 7 dot font when the fonts are not found.
  og::ui::Fonts fonts;
  std::unique_ptr<og::ui::FontCardText> ttf;
  if (fonts.load(og::ui::findFontDir("", args.empty() ? "" : args[0]))) ttf = std::make_unique<og::ui::FontCardText>(fonts);
  else std::fprintf(stderr, "og_card: fonts not found, the dot font draws the text\n");
  co.text = ttf.get();
  og::PatchCard card;
  if (!og::makePatchCard(patch, sp.image, co, card, &err) || !og::writePatchCard(outPath, card, &err)) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 1;
  }
  const double cardMs = msSince(t0);
  std::printf("%s -> %s (%d x %d)\n", og::fileName(patchPath).c_str(), outPath.c_str(), card.width, card.height);
  std::printf("  name drawn as \"%s\"\n", card.displayName.c_str());
  std::printf("  chunk: card JSON %zu bytes; QR: compact JSON %zu bytes -> %zu bytes", card.chunkText.size(),
              card.compactBytes, card.qrPayload.empty() ? 0 : card.qrPayload.size());
  if (card.qrVersion > 0) {
    std::printf(", version %d (%d x %d modules, %d px each)\n", card.qrVersion, 17 + 4 * card.qrVersion,
                17 + 4 * card.qrVersion, card.qrModuleSize);
  } else {
    std::printf(qr ? ", too large for one QR code: chunk only\n" : ", off (--no-qr)\n");
  }
  if (!card.resources.empty()) {
    std::printf("  needs material:");
    for (const std::string& s : card.resources) std::printf(" %s", s.c_str());
    std::printf("\n");
  }
  if (timing) {
    std::printf("  time: render %.1f ms, spectrogram %.1f ms, card (picture, QR, PNG) %.1f ms\n", renderMs, spectroMs,
                cardMs);
  }
  if (check) {
    // v0.99.20: read the card back from pictures made from it (card_check.h).
    // "check:" are the ones near the card as written (and the two shrinks of
    // before, for check_patch.py), "photo:" the photo-like ones; the exit
    // code is 4 when a required one fails.
    const std::vector<og::CardPictureCheck> rows = og::checkCardPictures(card, patch);
    bool requiredOk = true;
    std::string checkLine, photoLine;
    int photoOk = 0, photoN = 0;
    for (const og::CardPictureCheck& c : rows) {
      const std::string item = c.name + (c.ok ? " ok" : " FAILED");
      const bool oldShrink = c.name == "75 % size (JPEG 75)" || c.name == "50 % size (JPEG 75)";
      if (c.required || oldShrink) checkLine += (checkLine.empty() ? "" : ", ") + item;
      if (!c.required) {
        photoLine += (photoLine.empty() ? "" : ", ") + item;
        ++photoN;
        photoOk += c.ok ? 1 : 0;
      }
      if (c.required && !c.ok) requiredOk = false;
    }
    std::printf("  check: %s\n", checkLine.c_str());
    std::printf("  photo: %d/%d: %s\n", photoOk, photoN, photoLine.c_str());
    if (!requiredOk) return 4;
  }
  return 0;
}
