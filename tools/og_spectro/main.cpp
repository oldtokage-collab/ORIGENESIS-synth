// og_spectro: sound -> spectrogram picture that Image Synth plays back
// (SPEC 11.2). The sound is a patch played from a score (the final output,
// after the master FX and the limiter: what resampling records) or a WAV.
//
//   og_spectro --patch P.json --score S.txt|S.mid --out picture.png [options]
//   og_spectro --input sound.wav --out picture.png [options]
//   og_spectro --combine a.png b.png ... [--mode add|max|screen] --out sum.png
//
// Picture options (same meaning as the Image Synth parameters):
//   --rows 32|64|96|128   --mapping continuous|semitone|scale   --scale <name|number>
//   --low-hz <hz>   --high-hz <hz>   --low-note <0..127>
//   --db-range <30..120>  brightness 0 = this many dB below the loudest cell (default 90)
//   --cols-per-second <n> (default 50) or --cols <n> (at most 1024)
//   --fft <n>             analysis size (power of two; default about 85 ms)
// Other options:
//   --write-patch <json>  an Image Synth patch that plays the picture back
//                         (same settings, duration = the sound, level restored)
//   --curve db|gamma      level curve of that patch (default db; gamma = the
//                         usual photo curve, for comparison)
//   --image-source <name> image name written into that patch (default: the
//                         file name of --out, i.e. data folder = its folder)
//   --wav <file>          also write the analysed sound
//   --data, --settings, --sr, --tail, --max-length: as og_render
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "config.h"
#include "core/prepared_patch.h"
#include "core/spectrogram.h"
#include "file_util.h"
#include "image_write.h"
#include "midi_file.h"
#include "modes/mode.h"
#include "offline_render.h"
#include "patch_json.h"
#include "resource_loader.h"
#include "score.h"
#include "settings.h"
#include "wav.h"

namespace {

void usage() {
  std::fprintf(stderr,
               "%s og_spectro %s\n"
               "usage: og_spectro (--patch P.json --score S.txt|S.mid | --input sound.wav) --out picture.png\n"
               "       [--rows 32|64|96|128] [--mapping continuous|semitone|scale] [--scale name]\n"
               "       [--low-hz hz] [--high-hz hz] [--low-note n] [--db-range dB]\n"
               "       [--cols-per-second n | --cols n] [--fft n] [--write-patch replay.json]\n"
               "       [--curve db|gamma] [--image-source name] [--wav sound.wav]\n"
               "       [--data dir] [--settings file] [--sr hz] [--tail s] [--max-length s]\n"
               "       og_spectro --combine a.png b.png ... [--mode add|max|screen] --out sum.png\n",
               og::config::kProductName, og::config::kVersion);
}

}  // namespace

int main(int argc, char** argv) {
  std::string patchPath, scorePath, inputPath, outPath, writePatch, imageSource, wavPath, dataDir, settingsPath;
  std::string curve = "db", combineMode = "add";
  std::vector<std::string> combine;
  std::vector<std::pair<std::string, std::string>> pitchOpts;  // Image Synth parameter, value
  og::SpectrogramSettings ss;
  og::RenderOptions opt;
  bool combining = false;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto value = [&](const char* name) -> std::string {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "missing value for %s\n", name);
        std::exit(2);
      }
      return argv[++i];
    };
    if (a == "--patch") patchPath = value("--patch");
    else if (a == "--score") scorePath = value("--score");
    else if (a == "--input") inputPath = value("--input");
    else if (a == "--out") outPath = value("--out");
    else if (a == "--rows") pitchOpts.push_back({"rows", value("--rows")});
    else if (a == "--mapping") pitchOpts.push_back({"mapping", value("--mapping")});
    else if (a == "--scale") pitchOpts.push_back({"scale", value("--scale")});
    else if (a == "--low-hz") pitchOpts.push_back({"low_hz", value("--low-hz")});
    else if (a == "--high-hz") pitchOpts.push_back({"high_hz", value("--high-hz")});
    else if (a == "--low-note") pitchOpts.push_back({"low_note", value("--low-note")});
    else if (a == "--db-range") ss.dbRange = static_cast<float>(std::atof(value("--db-range").c_str()));
    else if (a == "--cols-per-second") ss.colsPerSecond = static_cast<float>(std::atof(value("--cols-per-second").c_str()));
    else if (a == "--cols") ss.cols = std::atoi(value("--cols").c_str());
    else if (a == "--fft") ss.fftSize = std::atoi(value("--fft").c_str());
    else if (a == "--write-patch") writePatch = value("--write-patch");
    else if (a == "--curve") curve = value("--curve");
    else if (a == "--image-source") imageSource = value("--image-source");
    else if (a == "--wav") wavPath = value("--wav");
    else if (a == "--data") dataDir = value("--data");
    else if (a == "--settings") settingsPath = value("--settings");
    else if (a == "--sr") opt.sampleRate = std::atof(value("--sr").c_str());
    else if (a == "--tail") opt.tail = std::atof(value("--tail").c_str());
    else if (a == "--max-length") opt.maxLength = std::atof(value("--max-length").c_str());
    else if (a == "--mode") combineMode = value("--mode");
    else if (a == "--combine") {
      combining = true;
      while (i + 1 < argc && argv[i + 1][0] != '-') combine.push_back(argv[++i]);
    } else if (a == "--help" || a == "-h") {
      usage();
      return 0;
    } else {
      std::fprintf(stderr, "unknown option %s\n", a.c_str());
      usage();
      return 2;
    }
  }
  if (outPath.empty()) {
    usage();
    return 2;
  }
  std::string err;

  // --combine: picture arithmetic (no sound).
  if (combining) {
    og::ImageCombine mode = og::ImageCombine::Add;
    if (combineMode == "max") mode = og::ImageCombine::Max;
    else if (combineMode == "screen") mode = og::ImageCombine::Screen;
    else if (combineMode != "add") {
      std::fprintf(stderr, "--mode must be add, max or screen\n");
      return 2;
    }
    if (combine.size() < 2) {
      std::fprintf(stderr, "--combine needs at least two pictures\n");
      return 2;
    }
    std::vector<og::ImageData> imgs(combine.size());
    for (size_t k = 0; k < combine.size(); ++k) {
      if (!og::loadImageFile(combine[k], imgs[k], err)) {
        std::fprintf(stderr, "%s: %s\n", combine[k].c_str(), err.c_str());
        return 1;
      }
    }
    og::ImageData sum;
    if (!og::combineImages(imgs, mode, sum, &err) || !og::saveImagePng(outPath, sum, &err)) {
      std::fprintf(stderr, "%s\n", err.c_str());
      return 1;
    }
    std::printf("%zu pictures (%s) -> %s, %d x %d\n", combine.size(), combineMode.c_str(), outPath.c_str(), sum.width,
                sum.height);
    return 0;
  }

  // Image Synth settings: defaults plus the options; the analysis uses the
  // same values, so the picture's rows are the rows Image Synth plays.
  og::ChannelPatch synth;
  synth.setMode(og::SynthMode::ImageSynth);
  const og::ParamLayout& layout = *og::modeOps(og::SynthMode::ImageSynth).layout;
  for (const auto& [key, text] : pitchOpts) {
    const int pi = layout.find(key.c_str());
    float v = 0.0f;
    if (!layout.enumFromName(pi, text.c_str(), v)) v = static_cast<float>(std::atof(text.c_str()));
    if (key == "rows" && !layout.enumFromName(pi, text.c_str(), v)) {
      std::fprintf(stderr, "--rows must be 32, 64, 96 or 128\n");
      return 2;
    }
    synth.setParam(key.c_str(), v);
  }
  auto param = [&](const char* key) { return synth.params[static_cast<size_t>(layout.find(key))]; };
  ss.pitch.rows = og::kImageSynthRowCounts[std::clamp(static_cast<int>(param("rows")), 0, 3)];
  ss.pitch.mapping = static_cast<int>(param("mapping"));
  ss.pitch.scale = static_cast<int>(param("scale"));
  ss.pitch.lowHz = param("low_hz");
  ss.pitch.highHz = param("high_hz");
  ss.pitch.lowNote = param("low_note");
  ss.pitch.spread = 1.0f;

  // The sound.
  std::vector<float> left, right;
  double sr = opt.sampleRate;
  if (!inputPath.empty()) {
    og::AudioData in;
    if (!og::loadAudioFile(inputPath, in, err)) {
      std::fprintf(stderr, "input %s: %s\n", inputPath.c_str(), err.c_str());
      return 1;
    }
    sr = in.sampleRate;
    left = in.samples[0];
    right = in.channels > 1 ? in.samples[1] : in.samples[0];
  } else {
    if (patchPath.empty() || scorePath.empty()) {
      usage();
      return 2;
    }
    og::Patch patch;
    const og::PatchIoResult pr = og::loadPatchFile(patchPath, patch);
    if (!pr.ok) {
      std::fprintf(stderr, "patch %s: %s\n", patchPath.c_str(), pr.error.c_str());
      return 1;
    }
    og::Score score;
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
      std::fprintf(stderr, "og_spectro does not support patch changes in the score\n");
      return 2;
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
      if (!pp->warnings.empty()) return 1;
    }
    og::RenderResult rr;
    if (!og::renderOffline(patch, score, opt, rr, err)) {
      std::fprintf(stderr, "render failed: %s\n", err.c_str());
      return 1;
    }
    left = std::move(rr.left);
    right = std::move(rr.right);
  }
  if (!wavPath.empty() &&
      !og::writeWavStereo(wavPath, left, right, static_cast<int>(sr), og::WavFormat::Pcm16, &err)) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 1;
  }

  og::Spectrogram sp;
  if (!og::analyzeSpectrogram(left.data(), right.data(), left.size(), sr, ss, sp, &err) ||
      !og::saveImagePng(outPath, sp.image, &err)) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 1;
  }
  const float gainDb = og::spectrogramReplayGainDb(sp, ss.pitch.rows);
  std::printf("%s: %.2f s, %d columns x %d rows -> 128 pixel rows, peak %.1f dBFS per row, range %.0f dB\n",
              outPath.c_str(), sp.seconds, sp.cols, ss.pitch.rows,
              sp.peak > 0.0f ? 20.0 * std::log10(sp.peak) : -240.0, ss.dbRange);

  if (!writePatch.empty()) {
    og::Patch p = og::makeInitPatch();
    p.setName("Spectrogram replay");
    p.voice.voices = 1;
    og::ChannelPatch& ch = p.channels[0];
    ch = og::ChannelPatch{};
    ch.enabled = true;
    ch.mode = og::SynthMode::ImageSynth;
    ch.params = synth.params;
    ch.setParam("image", 1.0f);
    ch.setParam("base_key", 60.0f);
    ch.setParam("duration", static_cast<float>(std::min(sp.seconds, 60.0)));
    ch.setParam("loop", 0.0f);
    ch.setParam("stereo", 1.0f);
    ch.setParam("level_curve", curve == "gamma" ? 0.0f : 1.0f);
    ch.setParam("db_range", ss.dbRange);
    ch.level = 1.0f;  // spectrogramReplayGainDb() assumes level 1
    ch.amp.velSens = 0.0f;
    ch.amp.env = og::envAdsr(2.0f, 10.0f, 1.0f, 60.0f);
    for (int c = 1; c < og::config::kNumChannels; ++c) p.channels[c].enabled = false;
    if (gainDb > 12.0f || gainDb < -60.0f) {
      std::fprintf(stderr, "note: replay gain %.1f dB is outside the patch range (-60..12), clamped\n", gainDb);
    }
    p.gainDb = std::clamp(gainDb, -60.0f, 12.0f);
    p.images[0].set(imageSource.empty() ? og::fileName(outPath).c_str() : imageSource.c_str());
    if (!og::savePatchFile(writePatch, p, &err)) {
      std::fprintf(stderr, "%s\n", err.c_str());
      return 1;
    }
    std::printf("replay patch %s: %s curve, duration %.2f s, gain %.1f dB, play note 60 (C4) for the duration\n",
                writePatch.c_str(), curve == "gamma" ? "gamma" : "db", sp.seconds, p.gainDb);
  }
  return 0;
}
