// og_render: patch JSON + score -> WAV, with an optional Markdown report row.
//
//   og_render --patch P.json --score S.txt / S.mid --out O.wav [options]
//
// Options:
//   --sr <hz>          sample rate (default 48000)
//   --block <frames>   process() block size (default 128)
//   --bits <16|24|32>  WAV sample format (32 = float, default 16)
//   --settings <file>  settings.json (pitch-bend range, portamento, tempo)
//   --data <dir>       data folder for samples / tables / images (default:
//                      the folder of the patch file); a resource that does
//                      not load stops the render (exit code 1, no WAV)
//   --input <file.wav> live (microphone) input for Granular "live" source
//   --ring-float       v0.99.10: GLITCH / Tape Stop / live input recordings in
//                      float (as before v0.99.10) instead of 16-bit
//   --tail <sec>       max seconds after the last event (default 3)
//   --max-length <sec> hard cap (default 10)
//   --report <file.md> append a row to a Markdown report (creates header)
//   --note <text>      text for the report's "notes" column
//   --quiet            no summary on stdout
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

#include "analysis.h"
#include "config.h"
#include "file_util.h"
#include "modes/mode.h"
#include "offline_render.h"
#include "patch_json.h"
#include "resource_loader.h"
#include "score.h"
#include "midi_file.h"
#include "settings.h"
#include "wav.h"

namespace {

void usage() {
  std::fprintf(stderr,
               "%s og_render %s\n"
               "usage: og_render --patch P.json --score S.txt|S.mid --out O.wav\n"
               "       [--sr 48000] [--block 128] [--bits 16] [--tail 3] [--max-length 10]\n"
               "       [--settings settings.json] [--data dir] [--input in.wav] [--ring-float]\n"
               "       [--report report.md] [--note text] [--quiet] [--click]\n"
               "       [--speaker | --speaker-eq] [--speaker-gain dB]   (the device's speaker path)\n",
               og::config::kProductName, og::config::kVersion);
}

bool fileExists(const std::string& p) {
  std::ifstream f(p);
  return static_cast<bool>(f);
}

}  // namespace

int main(int argc, char** argv) {
  std::string patchPath, scorePath, outPath, reportPath, note, settingsPath, dataDir, inputPath;
  og::RenderOptions opt;
  int bits = 16;
  bool quiet = false;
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
    else if (a == "--out") outPath = value("--out");
    else if (a == "--sr") opt.sampleRate = std::atof(value("--sr").c_str());
    else if (a == "--block") opt.blockSize = std::atoi(value("--block").c_str());
    else if (a == "--bits") bits = std::atoi(value("--bits").c_str());
    else if (a == "--tail") opt.tail = std::atof(value("--tail").c_str());
    else if (a == "--max-length") opt.maxLength = std::atof(value("--max-length").c_str());
    else if (a == "--report") reportPath = value("--report");
    else if (a == "--note") note = value("--note");
    else if (a == "--settings") settingsPath = value("--settings");
    else if (a == "--data") dataDir = value("--data");
    else if (a == "--input") inputPath = value("--input");
    else if (a == "--ring-float") opt.ringFloat = true;  // v0.99.10
    else if (a == "--quiet") quiet = true;
    else if (a == "--click") opt.click = true;  // v0.98.9.2
    else if (a == "--speaker") opt.speaker = true;  // v0.98.3.1
    else if (a == "--speaker-eq") opt.speaker = opt.speakerEq = true;
    else if (a == "--speaker-gain") opt.speakerGainDb = static_cast<float>(std::atof(value("--speaker-gain").c_str()));
    else if (a == "--help" || a == "-h") {
      usage();
      return 0;
    } else {
      std::fprintf(stderr, "unknown option %s\n", a.c_str());
      usage();
      return 2;
    }
  }
  if (patchPath.empty() || scorePath.empty() || outPath.empty()) {
    usage();
    return 2;
  }
  og::WavFormat fmt;
  if (bits == 16) fmt = og::WavFormat::Pcm16;
  else if (bits == 24) fmt = og::WavFormat::Pcm24;
  else if (bits == 32) fmt = og::WavFormat::Float32;
  else {
    std::fprintf(stderr, "--bits must be 16, 24 or 32\n");
    return 2;
  }

  og::Patch patch;
  const og::PatchIoResult pr = og::loadPatchFile(patchPath, patch);
  if (!pr.ok) {
    std::fprintf(stderr, "patch %s: %s\n", patchPath.c_str(), pr.error.c_str());
    return 1;
  }
  for (const std::string& w : pr.warnings) {
    std::fprintf(stderr, "patch warning: %s\n", w.c_str());
  }

  std::string scoreText, err;
  og::Score score;
  if (og::isMidiFilePath(scorePath)) {
    // Standard MIDI file (format 0 / 1), all tracks merged.
    if (!og::loadMidiFile(scorePath, score, err)) {
      std::fprintf(stderr, "midi %s: %s\n", scorePath.c_str(), err.c_str());
      return 1;
    }
  } else {
    if (!og::readTextFile(scorePath, scoreText, &err)) {
      std::fprintf(stderr, "%s\n", err.c_str());
      return 1;
    }
    if (!og::parseScore(scoreText, score, err)) {
      std::fprintf(stderr, "score %s: %s\n", scorePath.c_str(), err.c_str());
      return 1;
    }
  }

  if (!settingsPath.empty()) {
    og::Settings st;
    const og::SettingsIoResult sr = og::loadSettingsFile(settingsPath, st);
    if (!sr.ok) {
      std::fprintf(stderr, "settings %s: %s\n", settingsPath.c_str(), sr.error.c_str());
      return 1;
    }
    opt.perform = st.perform;
  }

  // Patch changes in the score (paths relative to the score file).
  std::vector<og::Patch> changes;
  std::vector<std::string> changePaths;
  const std::string scoreDir = og::parentPath(scorePath);
  for (const og::ScorePatchChange& pc : score.patchChanges) {
    const std::string path = og::joinPath(scoreDir, pc.path);
    og::Patch q;
    const og::PatchIoResult r = og::loadPatchFile(path, q);
    if (!r.ok) {
      std::fprintf(stderr, "patch %s: %s\n", path.c_str(), r.error.c_str());
      return 1;
    }
    for (const std::string& w : r.warnings) std::fprintf(stderr, "patch warning: %s\n", w.c_str());
    changes.push_back(q);
    changePaths.push_back(path);
  }

  // Lyrics at the head of the score replace those of every patch (v0.80).
  if (score.hasLyrics || score.lyricsEnd >= 0) {
    auto apply = [&score](og::Patch& p) {
      if (score.hasLyrics) p.lyrics.setText(score.lyrics.c_str());
      if (score.lyricsEnd >= 0) p.lyrics.end = static_cast<og::LyricsEnd>(score.lyricsEnd);
      og::updateLyrics(p.lyrics);
    };
    apply(patch);
    for (og::Patch& q : changes) apply(q);
  }

  // Resources: relative to --data, or to the folder of the patch file.
  if (dataDir.empty()) {
    dataDir = og::parentPath(patchPath);
    if (dataDir.empty()) dataDir = ".";
  }
  og::FileResourceLoader loader(dataDir);
  opt.loader = &loader;
  if (!inputPath.empty()) {
    og::AudioData in;
    if (!og::loadAudioFile(inputPath, in, err)) {
      std::fprintf(stderr, "input %s: %s\n", inputPath.c_str(), err.c_str());
      return 1;
    }
    std::vector<float> mono(in.frames(), 0.0f);
    for (int c = 0; c < in.channels; ++c) {
      for (size_t i = 0; i < mono.size(); ++i) mono[i] += in.samples[static_cast<size_t>(c)][i] / in.channels;
    }
    opt.input = og::resample(mono, in.sampleRate, opt.sampleRate);
  }
  og::VoiceEstimate voiceEst;
  {
    // Every resource the patches name must load (v0.74): a missing sample or
    // picture would otherwise give a silent or different WAV without failing.
    // The engine prepares the patches again for the render.
    int missing = 0;
    auto probe = [&](const og::Patch& p, const std::string& path, bool recordEst) {
      og::PreparedPatch pp;
      og::preparePatch(p, pp, &loader, opt.sampleRate);
      if (recordEst) voiceEst = og::estimateVoices(p, opt.sampleRate, &pp.res);
      for (const std::string& w : pp.warnings) {
        std::fprintf(stderr, "resource error: %s: %s\n", og::fileName(path).c_str(), w.c_str());
        ++missing;
      }
    };
    probe(patch, patchPath, true);
    for (size_t i = 0; i < changes.size(); ++i) probe(changes[i], changePaths[i], false);
    if (missing > 0) {
      std::fprintf(stderr,
                   "%d resource(s) not loaded from the data folder '%s'; no WAV written.\n"
                   "Set the folder that holds Samples/, Tapes/, Images/, Tables/ with --data.\n",
                   missing, dataDir.c_str());
      return 1;
    }
  }

  og::RenderResult rr;
  if (!og::renderOffline(patch, score, opt, rr, err, changes)) {
    std::fprintf(stderr, "render failed: %s\n", err.c_str());
    return 1;
  }
  if (!og::writeWavStereo(outPath, rr.left, rr.right, static_cast<int>(opt.sampleRate), fmt,
                          &err)) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 1;
  }

  const og::AudioReport ar = og::analyzeAudio(rr.left, rr.right, opt.sampleRate);
  const float grDb = rr.stats.minLimiterGain < 1.0f
                         ? -20.0f * std::log10(rr.stats.minLimiterGain)
                         : 0.0f;
  std::string clickList;
  for (double t : ar.clickTimes) {
    char b[32];
    std::snprintf(b, sizeof b, "%s%.3f", clickList.empty() ? "" : ", ", t);
    clickList += b;
  }
  bool placeholder = false;
  for (const og::ChannelPatch& ch : patch.channels) {
    if (ch.enabled && !og::modeOps(ch.mode).implemented) placeholder = true;
  }

  if (!quiet) {
    std::printf("%s -> %s\n", og::fileName(patchPath).c_str(), outPath.c_str());
    std::printf("  length %.2f s%s, peak %.2f dBFS, RMS %.2f dBFS, DC %.2e / %.2e\n",
                ar.seconds, rr.truncated ? " (truncated)" : "", ar.peakDb(), ar.rmsDb(),
                ar.dcLeft, ar.dcRight);
    std::printf("  NaN/Inf %llu, clicks %d%s%s%s, limiter GR %.2f dB, peak voices %d, steals %u\n",
                static_cast<unsigned long long>(ar.nonFinite), ar.clicks,
                clickList.empty() ? "" : " (at ", clickList.c_str(),
                clickList.empty() ? "" : " s)", grDb, rr.stats.peakVoices, rr.stats.steals);
    // v0.98.3.1: how long each limiter worked (samples reduced by more than 1 dB).
    const double frames = std::max(1.0, static_cast<double>(rr.left.size()));
    std::printf("  limiter > 1 dB %.1f %% of the time", 100.0 * static_cast<double>(rr.stats.limiterReducedSamples) / frames);
    if (opt.speaker) {
      const float sg = rr.stats.minSpeakerGain < 1.0f ? -20.0f * std::log10(rr.stats.minSpeakerGain) : 0.0f;
      std::printf("; speaker path%s %+.1f dB: its limiter GR %.2f dB, > 1 dB %.1f %% of the time", opt.speakerEq ? " (EQ)" : "",
                  static_cast<double>(opt.speakerGainDb), static_cast<double>(sg),
                  100.0 * static_cast<double>(rr.stats.speakerReducedSamples) / frames);
    }
    std::printf("\n");
    std::printf("  estimateVoices: %d (fit %d, steady %d, onset %d, %.0f ns/voice)\n",
                voiceEst.voices, voiceEst.fit, voiceEst.fitSteady, voiceEst.fitOnset,
                static_cast<double>(voiceEst.voiceNs));
    if (placeholder) std::printf("  note: a channel uses a mode that is not implemented yet (placeholder sine)\n");
  }

  if (!reportPath.empty()) {
    const bool header = !fileExists(reportPath);
    std::ofstream rep(reportPath, std::ios::app);
    if (!rep) {
      std::fprintf(stderr, "cannot write %s\n", reportPath.c_str());
      return 1;
    }
    if (header) {
      rep << "| file | length (s) | peak (dBFS) | RMS (dBFS) | DC L / R | NaN/Inf | clicks "
             "| limiter GR (dB) | peak voices | steals | notes |\n"
             "|---|---|---|---|---|---|---|---|---|---|---|\n";
    }
    char row[1024];
    std::snprintf(row, sizeof row,
                  "| %s | %.2f%s | %.2f | %.2f | %.1e / %.1e | %llu | %d%s%s%s | %.2f | %d | %u | %s |\n",
                  og::fileName(outPath).c_str(), ar.seconds, rr.truncated ? " (cut)" : "",
                  ar.peakDb(), ar.rmsDb(), ar.dcLeft, ar.dcRight,
                  static_cast<unsigned long long>(ar.nonFinite), ar.clicks,
                  clickList.empty() ? "" : " (", clickList.c_str(), clickList.empty() ? "" : " s)",
                  grDb, rr.stats.peakVoices, rr.stats.steals, note.c_str());
    rep << row;
  }

  // Exit code 3 flags a failed check (peak above 0 dBFS or NaN / Inf).
  if (ar.nonFinite > 0 || ar.peak > 1.0f) return 3;
  return 0;
}
