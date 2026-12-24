// ORIGENESIS Web Editor WAVES tab backend (v0.99.2, SPEC 6.3, 7.4, 8.2, 13):
// - GET  /api/waves/state       : 8 user wave slots (thumbnails, USED BY, sources) +
//                                 selected slot 2048-sample cycle & 64 harmonics/phases
// - POST /api/waves/slot        : draw/edit 2048 samples or 64 harmonics (atomic WAV save
//                                 to Tables/web_wave_N.wav + instant engine reload),
//                                 assign builtin / image:N?row=R / WAV / clear,
//                                 save as custom Tables/<name>.wav, PLAY C4 audition
// - POST /api/waves/table_maker : SMP > TABLE preview (waveform + pitch track + cut places +
//                                 frame previews), save multi-frame table, extract 1 WAVE
// - POST /api/waves/sample_edit : SMP > EDIT inspect + non-destructive Trim / Normalize /
//                                 Fade / Reverse / Gain / Pitch / Stretch / Crush
// Heavy DSP and file I/O run strictly on the HTTP worker thread; only lightweight
// Synth state mutations run on the UI thread via dispatchToUi().
#include "web_server.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "config.h"
#include "core/wavetable.h"
#include "disk_writer.h"
#include "material.h"
#include "paths.h"
#include "pitch.h"
#include "sample_edit.h"
#include "smp.h"
#include "table_maker.h"
#include "viz_data.h"
#include "wav.h"
#include "web_json.h"
#include "web_security.h"

namespace og::platform {
namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;

double round4(double v) {
  if (!std::isfinite(v)) return 0.0;
  return std::round(v * 10000.0) / 10000.0;
}

std::string waveKindOf(const std::string& src) {
  if (src.empty()) return "empty";
  if (src.rfind("builtin:", 0) == 0) return "builtin";
  if (src.rfind("image:", 0) == 0) return "image";
  return "wav";
}

std::string waveLabelOf(const std::string& src) {
  if (src.empty()) return "";
  if (src.rfind("builtin:", 0) == 0) return src.substr(8);
  if (src.rfind("image:", 0) == 0) {
    const size_t q = src.find("row=");
    const int slot = std::atoi(src.c_str() + 6);
    if (q != std::string::npos) {
      return "IMG " + std::to_string(slot) + " R" + std::to_string(std::atoi(src.c_str() + q + 4) + 1);
    }
    return "IMG " + std::to_string(slot);
  }
  return fs::path(src).filename().string();
}

bool loadAudioCapped(const std::string& fullPath, og::AudioData& out, std::string& err) {
  og::WavInfo info;
  if (!og::readWavInfo(fullPath, info, &err)) {
    if (err.empty()) err = "unreadable WAV / AIFF file";
    return false;
  }
  const int ch = std::clamp(info.channels, 1, 2);
  if (info.frames <= 0) {
    err = "empty audio file";
    return false;
  }
  if (static_cast<size_t>(info.frames) * static_cast<size_t>(ch) > og::kMaterialHoldFloats) {
    err = "audio file too long for editor (max 60s mono / 30s stereo)";
    return false;
  }
  og::WavData w;
  if (!og::readWav(fullPath, w, &err) || w.samples.empty()) {
    if (err.empty()) err = "failed to decode WAV / AIFF";
    return false;
  }
  out.channels = std::min(static_cast<int>(w.samples.size()), 2);
  out.sampleRate = w.sampleRate;
  out.samples = std::move(w.samples);
  if (static_cast<int>(out.samples.size()) > out.channels) out.samples.resize(static_cast<size_t>(out.channels));
  return out.frames() > 0;
}

std::vector<float> toMonoVec(const og::AudioData& a) {
  if (a.samples.empty()) return {};
  if (a.samples.size() == 1) return a.samples[0];
  std::vector<float> m = a.samples[0];
  for (size_t c = 1; c < a.samples.size(); ++c) {
    const size_t n = std::min(m.size(), a.samples[c].size());
    for (size_t i = 0; i < n; ++i) m[i] += a.samples[c][i];
  }
  const float inv = 1.0f / static_cast<float>(a.samples.size());
  for (float& x : m) x *= inv;
  return m;
}

json computeMinMaxOverview(const og::AudioData& a, int bins) {
  json arr = json::array();
  const size_t n = a.frames();
  if (n == 0 || bins <= 0 || a.samples.empty()) return arr;
  const std::vector<float>& ch0 = a.samples[0];
  for (int x = 0; x < bins; ++x) {
    const size_t i0 = (n * static_cast<size_t>(x)) / static_cast<size_t>(bins);
    const size_t i1 = std::max(i0 + 1, (n * static_cast<size_t>(x + 1)) / static_cast<size_t>(bins));
    const size_t step = std::max<size_t>(1, (i1 - i0) / 128);
    float lo = 0.0f, hi = 0.0f;
    for (size_t i = i0; i < i1 && i < n; i += step) {
      const float v = ch0[i];
      if (v < lo) lo = v;
      if (v > hi) hi = v;
    }
    arr.push_back({round4(lo), round4(hi)});
  }
  return arr;
}

bool writeCycleWavAtomic(const std::string& fullPath, const std::vector<float>& cycle, std::string& err) {
  static std::atomic<uint64_t> tmpSeq{1};
  std::error_code ec;
  fs::create_directories(fs::path(fullPath).parent_path(), ec);
  const std::string tmp = fullPath + ".tmp." + std::to_string(tmpSeq.fetch_add(1, std::memory_order_relaxed));
  const bool ok = og::writeWavMono(tmp, cycle, 48000, og::WavFormat::Pcm24, &err);
  return og::commitWavFile(tmp, fullPath, ok, &err);
}

double midiNoteHz(int note) {
  return 440.0 * std::pow(2.0, (note - 69) / 12.0);
}

}  // namespace

void WebServer::handleGetWavesState(const HttpRequest& req, HttpResponse& resp) {
  int selSlot = 0;
  const std::string qSlot = req.queryParam("slot");
  if (!qSlot.empty()) selSlot = std::clamp(std::atoi(qSlot.c_str()), 0, og::config::kNumUserWaves - 1);
  auto cmd = std::make_shared<PendingCmd>();
  cmd->kind = CmdKind::WaveCommand;
  cmd->name = "get_state";
  cmd->slot = selSlot;
  const CmdResult r = dispatchToUi(cmd);
  resp.status = r.httpStatus;
  resp.body = r.jsonBody;
  resp.setHeader("Cache-Control", "no-store");
}

void WebServer::handlePostWavesSlot(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  const std::string action = jsonStr(j, "action");
  const int slot = jsonInt(j, "slot", -1);

  if (action == "stop_audition") {
    auto cmd = std::make_shared<PendingCmd>();
    cmd->kind = CmdKind::StopAudition;
    const CmdResult r = dispatchToUi(cmd);
    resp.status = r.httpStatus;
    resp.body = r.jsonBody;
    return;
  }

  if (slot < 0 || slot >= og::config::kNumUserWaves) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"invalid wave slot (0..7)\"}";
    return;
  }

  if (action == "audition") {
    auto cmd = std::make_shared<PendingCmd>();
    cmd->kind = CmdKind::WaveCommand;
    cmd->name = "audition";
    cmd->slot = slot;
    const CmdResult r = dispatchToUi(cmd);
    resp.status = r.httpStatus;
    resp.body = r.jsonBody;
    return;
  }

  if (action == "assign") {
    std::string src = jsonStr(j, "source");
    if (!src.empty()) {
      if (src.rfind("builtin:", 0) == 0) {
        if (!og::findBuiltinWave(src.substr(8))) {
          resp.status = 400;
          resp.body = "{\"ok\":false,\"error\":\"unknown built-in wave\"}";
          return;
        }
      } else if (src.rfind("image:", 0) == 0) {
        const int imgIdx = std::atoi(src.c_str() + 6);
        if (imgIdx < 1 || imgIdx > og::kNumImageSlots) {
          resp.status = 400;
          resp.body = "{\"ok\":false,\"error\":\"invalid image slot\"}";
          return;
        }
        int row = 63;
        const size_t q = src.find("row=");
        if (q != std::string::npos) row = std::clamp(std::atoi(src.c_str() + q + 4), 0, 127);
        src = "image:" + std::to_string(imgIdx) + "?row=" + std::to_string(row);
      } else {
        const og::WebPathResult ck = og::validateWebPath(cfg_.paths, src, og::WebAccess::Read, true);
        if (!ck.ok) {
          resp.status = 400;
          resp.body = json{{"ok", false}, {"error", ck.error.empty() ? "invalid wave path" : ck.error}}.dump();
          return;
        }
        src = ck.normalizedRel;
      }
    }
    auto cmd = std::make_shared<PendingCmd>();
    cmd->kind = CmdKind::WaveCommand;
    cmd->name = "assign";
    cmd->slot = slot;
    cmd->path = src;
    const CmdResult r = dispatchToUi(cmd);
    resp.status = r.httpStatus;
    resp.body = r.jsonBody;
    return;
  }

  if (action == "set_samples" || action == "save_as") {
    std::vector<float> cycle(static_cast<size_t>(og::kWaveSize), 0.0f);
    if (j.contains("harmonics") && j["harmonics"].is_array()) {
      std::array<float, og::ui::kWaveHarmonicsCount> mags{};
      std::array<float, og::ui::kWaveHarmonicsCount> phases{};
      const bool hasPh = j.contains("phases") && j["phases"].is_array();
      const auto& hm = j["harmonics"];
      const size_t n = std::min(hm.size(), mags.size());
      for (size_t i = 0; i < n; ++i) {
        float v = 0.0f;
        if (jsonToFloat(hm[i], v)) mags[i] = std::clamp(v, 0.0f, 1.0f);
      }
      if (hasPh) {
        constexpr float kTwoPi = 6.2831853071795864769f;
        const auto& ph = j["phases"];
        const size_t np = std::min(ph.size(), phases.size());
        for (size_t i = 0; i < np; ++i) {
          float v = 0.0f;
          if (jsonToFloat(ph[i], v)) {
            v = std::fmod(v, kTwoPi);
            phases[i] = std::isfinite(v) ? v : 0.0f;
          }
        }
      }
      og::ui::waveSynthesizeFromHarmonics(mags.data(), hasPh ? phases.data() : nullptr, cycle.data());
    } else if (j.contains("samples") && j["samples"].is_array() && !j["samples"].empty()) {
      const auto& sa = j["samples"];
      const size_t srcN = sa.size();
      if (srcN == static_cast<size_t>(og::kWaveSize)) {
        for (size_t i = 0; i < srcN; ++i) {
          float v = 0.0f;
          cycle[i] = jsonToFloat(sa[i], v) ? std::clamp(v, -1.0f, 1.0f) : 0.0f;
        }
      } else {
        // Linearly resample incoming points to 2048 samples.
        for (int i = 0; i < og::kWaveSize; ++i) {
          const double pos = static_cast<double>(i) * static_cast<double>(srcN) / static_cast<double>(og::kWaveSize);
          const size_t i0 = static_cast<size_t>(pos) % srcN;
          const size_t i1 = (i0 + 1) % srcN;
          const double f = pos - std::floor(pos);
          double v0 = 0.0, v1 = 0.0;
          jsonToDouble(sa[i0], v0);
          jsonToDouble(sa[i1], v1);
          const float vf = static_cast<float>(v0 + (v1 - v0) * f);
          cycle[static_cast<size_t>(i)] = std::isfinite(vf) ? std::clamp(vf, -1.0f, 1.0f) : 0.0f;
        }
      }
    } else {
      resp.status = 400;
      resp.body = "{\"ok\":false,\"error\":\"missing samples or harmonics\"}";
      return;
    }

    // Optional in-place 1-cycle transform using shared viz_data helper.
    const std::string op = jsonStr(j, "op");
    if (op == "smooth") og::ui::waveTransformCycle(cycle.data(), og::ui::WaveTransformOp::Smooth);
    else if (op == "flip_x") og::ui::waveTransformCycle(cycle.data(), og::ui::WaveTransformOp::FlipX);
    else if (op == "flip_y") og::ui::waveTransformCycle(cycle.data(), og::ui::WaveTransformOp::FlipY);
    else if (op == "normalize") og::ui::waveTransformCycle(cycle.data(), og::ui::WaveTransformOp::Normalize);
    else if (op == "dc") og::ui::waveTransformCycle(cycle.data(), og::ui::WaveTransformOp::RemoveDc);
    else if (op == "seamless") og::ui::waveTransformCycle(cycle.data(), og::ui::WaveTransformOp::Seamless);

    const float edgeGap = og::ui::waveEdgeGap(cycle.data());
    const bool commit = (action == "save_as") ? true : jsonBool(j, "commit", true);
    const bool forceOverwrite = jsonBool(j, "forceOverwrite", false);

    // Pre-build MipWave on HTTP worker thread (never blocks audio or UI thread).
    auto mw = std::make_shared<og::MipWave>();
    mw->build(cycle.data());

    // Resolve target relative path (for set_samples, keep current writable Tables/ user file if any).
    std::string curSrc;
    std::string curPatchName;
    std::string curPatchFile;
    {
      std::lock_guard<std::mutex> plk(panelMu_);
      if (panelSnap_.initialized) {
        curSrc = panelSnap_.patch.waves[static_cast<size_t>(slot)].source.data();
      }
    }
    {
      std::lock_guard<std::mutex> slk(snapMu_);
      curPatchName = snap_.patchName;
      curPatchFile = snap_.patchFile;
    }

    std::string rel;
    if (action == "save_as") {
      const std::string rawName = jsonStr(j, "name");
      if (!og::validFileStem(rawName)) {
        resp.status = 400;
        resp.body = "{\"ok\":false,\"error\":\"invalid wave file name\"}";
        return;
      }
      rel = "Tables/" + rawName + ".wav";
    } else if (curSrc.rfind("Tables/", 0) == 0 && !isFactorySeedFast(curSrc)) {
      rel = curSrc;
    } else {
      rel = "Tables/web_wave_" + std::to_string(slot + 1) + ".wav";
    }

    std::array<float, og::ui::kWaveHarmonicsCount> mags{};
    std::array<float, og::ui::kWaveHarmonicsCount> phases{};
    og::ui::waveAnalyzeHarmonics(cycle.data(), mags.data(), phases.data());

    // Memory-only live update during dragging (commit == false): ZERO disk writes!
    if (!commit) {
      auto cmd = std::make_shared<PendingCmd>();
      cmd->kind = CmdKind::WaveCommand;
      cmd->name = "assign_memory";
      cmd->slot = slot;
      cmd->path = rel;
      cmd->waveObj = mw;
      const CmdResult r = dispatchToUi(cmd);
      if (r.httpStatus != 200) {
        resp.status = r.httpStatus;
        resp.body = r.jsonBody;
        return;
      }
      json out = json::parse(r.jsonBody, nullptr, false, true);
      if (!out.is_object()) out = json{{"ok", true}};
      out["committed"] = false;
      out["edgeGap"] = round4(edgeGap);
      resp.status = 200;
      resp.body = out.dump();
      return;
    }

    // Validate write path and check whether OTHER saved patches share this WAV.
    const og::WebPathResult ck = og::validateWebPath(cfg_.paths, rel, og::WebAccess::Write, true);
    if (!ck.ok && !ck.factoryProtected) {
      resp.status = 400;
      resp.body = json{{"ok", false}, {"error", ck.error.empty() ? "invalid wave path" : ck.error}}.dump();
      return;
    }
    rel = ck.normalizedRel.empty() ? rel : ck.normalizedRel;

    const og::MaterialUse use = getCachedMaterialUse();
    std::vector<std::string> otherPatches;
    const auto uit = use.users.find(rel);
    if (uit != use.users.end()) {
      for (const std::string& pn : uit->second) {
        if (!curPatchName.empty() && pn == curPatchName) continue;
        otherPatches.push_back(pn);
      }
    }
    const bool usedByFactory = ck.factoryProtected || use.factory.count(rel) > 0;
    if ((!otherPatches.empty() || usedByFactory) && !forceOverwrite) {
      // Keep the drawn wave sounding in RAM while asking the user Overwrite vs Save As.
      auto memCmd = std::make_shared<PendingCmd>();
      memCmd->kind = CmdKind::WaveCommand;
      memCmd->name = "assign_memory";
      memCmd->slot = slot;
      memCmd->path = rel;
      memCmd->waveObj = mw;
      dispatchToUi(memCmd);

      // Suggest a non-clashing new filename under Tables/.
      const std::string stem = fs::path(rel).stem().string();
      std::string suggested = stem + "_2";
      for (int k = 2; k < 1000; ++k) {
        const std::string cand = stem + "_" + std::to_string(k);
        if (og::materialNameClash(cfg_.paths.dataDir, "Tables/" + cand + ".wav").empty()) {
          suggested = cand;
          break;
        }
      }
      resp.status = 409;
      resp.body = json{
          {"ok", false},
          {"shared", true},
          {"factory", usedByFactory},
          {"path", rel},
          {"usedByPatches", otherPatches},
          {"suggestedName", suggested},
          {"edgeGap", round4(edgeGap)},
      }
                      .dump();
      return;
    }
    if (usedByFactory) {
      resp.status = 403;
      resp.body = "{\"ok\":false,\"error\":\"factory file cannot be overwritten; save with a new name\"}";
      return;
    }

    const og::SaveTurn turn;  // v0.99.29 (S1)
    if (!turn) {
      refuseSaving(resp);
      return;
    }
    std::string err;
    if (!writeCycleWavAtomic(ck.fullPath, cycle, err)) {
      saveFailed(resp, "save", err);
      return;
    }

    markFilesMutated("Tables", true);

    auto cmd = std::make_shared<PendingCmd>();
    cmd->kind = CmdKind::WaveCommand;
    cmd->name = "assign_memory";
    cmd->slot = slot;
    cmd->path = rel;
    cmd->waveObj = mw;
    const CmdResult r = dispatchToUi(cmd);
    if (r.httpStatus != 200) {
      resp.status = r.httpStatus;
      resp.body = r.jsonBody;
      return;
    }

    json out = json::parse(r.jsonBody, nullptr, false, true);
    if (!out.is_object()) out = json{{"ok", true}};
    json jSamp = json::array();
    for (int i = 0; i < og::kWaveSize; ++i) jSamp.push_back(round4(cycle[static_cast<size_t>(i)]));
    json jMag = json::array(), jPh = json::array();
    for (int i = 0; i < og::ui::kWaveHarmonicsCount; ++i) {
      jMag.push_back(round4(mags[static_cast<size_t>(i)]));
      jPh.push_back(round4(phases[static_cast<size_t>(i)]));
    }
    out["committed"] = true;
    out["edgeGap"] = round4(edgeGap);
    out["samples"] = std::move(jSamp);
    out["harmonics"] = std::move(jMag);
    out["phases"] = std::move(jPh);
    resp.status = 200;
    resp.body = out.dump();
    return;
  }

  resp.status = 400;
  resp.body = "{\"ok\":false,\"error\":\"unknown wave slot action\"}";
}

void WebServer::handlePostWavesTableMaker(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  const std::string action = jsonStr(j, "action", "preview");
  const std::string relPath = jsonStr(j, "path");
  const og::WebPathResult ck = og::validateWebPath(cfg_.paths, relPath, og::WebAccess::Read);
  if (!ck.ok) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", ck.error.empty() ? "invalid source path" : ck.error}});
    return;
  }

  og::AudioData audio;
  std::string err;
  if (!loadAudioCapped(ck.fullPath, audio, err)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", err}});
    return;
  }

  const std::vector<float> mono = toMonoVec(audio);
  const size_t total = mono.size();
  const double sFrac = std::clamp(jsonDouble(j, "startFrac", 0.0), 0.0, 0.99);
  const double eFrac = std::clamp(jsonDouble(j, "endFrac", 1.0), sFrac + 0.01, 1.0);
  const size_t sFrame = std::min(total > 0 ? total - 1 : 0, static_cast<size_t>(std::llround(sFrac * static_cast<double>(total))));
  const size_t eFrame = std::max(sFrame + 1, std::min(total, static_cast<size_t>(std::llround(eFrac * static_cast<double>(total)))));

  og::TableMakeParams p;
  p.frames = std::clamp(jsonInt(j, "frames", 16), 1, og::kTableMaxFrames);
  p.cycles = std::clamp(jsonInt(j, "cycles", 2), 1, 4);
  p.align = jsonBool(j, "align", true);
  const int pitchNote = jsonInt(j, "pitchNote", -1);
  if (pitchNote >= 24 && pitchNote <= 96) p.hz = midiNoteHz(pitchNote);

  if (action == "save_wave") {
    const og::TableMakeResult w = og::makeSingleWave(mono, audio.sampleRate, sFrame, total, p);
    if (!w.ok) {
      resp.status = 400;
      resp.body = jsonDumpSafe(json{{"ok", false}, {"error", w.error.empty() ? "cannot extract single cycle" : w.error}});
      return;
    }
    std::string rawName = jsonStr(j, "name");
    if (rawName.empty()) rawName = fs::path(ck.normalizedRel).stem().string() + "_wave";
    if (!og::validFileStem(rawName)) {
      resp.status = 400;
      resp.body = "{\"ok\":false,\"error\":\"invalid output name\"}";
      return;
    }
    const std::string outRel = "Tables/" + rawName + ".wav";
    const og::WebPathResult outCk = og::validateWebPath(cfg_.paths, outRel, og::WebAccess::Write, true);
    if (!outCk.ok) {
      resp.status = outCk.factoryProtected ? 403 : 400;
      resp.body = jsonDumpSafe(json{{"ok", false}, {"error", outCk.error}});
      return;
    }
    std::error_code ec;
    fs::create_directories(fs::path(outCk.fullPath).parent_path(), ec);
    const og::SaveTurn turn;  // v0.99.29 (S1)
    if (!turn) {
      refuseSaving(resp);
      return;
    }
    if (!og::saveTable(outCk.fullPath, w, &err)) {
      saveFailed(resp, "save", err);
      return;
    }
    markFilesMutated("Tables", true);

    const int assignSlot = jsonInt(j, "assignWaveSlot", -1);
    if (assignSlot >= 0 && assignSlot < og::config::kNumUserWaves) {
      auto cmd = std::make_shared<PendingCmd>();
      cmd->kind = CmdKind::WaveCommand;
      cmd->name = "assign_reload";
      cmd->slot = assignSlot;
      cmd->path = outCk.normalizedRel;
      dispatchToUi(cmd);
    }
    resp.status = 200;
    resp.body = jsonDumpSafe(json{{"ok", true}, {"path", outCk.normalizedRel}, {"hz", round4(w.hz)}, {"assignedSlot", assignSlot}});
    return;
  }

  const std::vector<og::PitchFrame> track = og::pitchTrack(mono, audio.sampleRate, sFrame, eFrame, 512);
  const og::TableMakeResult tr = og::makeTable(mono, audio.sampleRate, sFrame, eFrame, p, p.hz > 0.0 ? nullptr : &track);

  if (action == "save_table") {
    if (!tr.ok) {
      resp.status = 400;
      resp.body = jsonDumpSafe(json{{"ok", false}, {"error", tr.error.empty() ? "cannot build table" : tr.error}});
      return;
    }
    std::string rawName = jsonStr(j, "name");
    if (rawName.empty()) rawName = fs::path(ck.normalizedRel).stem().string() + "_wt";
    if (!og::validFileStem(rawName)) {
      resp.status = 400;
      resp.body = "{\"ok\":false,\"error\":\"invalid output name\"}";
      return;
    }
    const std::string outRel = "Tables/" + rawName + ".wav";
    const og::WebPathResult outCk = og::validateWebPath(cfg_.paths, outRel, og::WebAccess::Write, true);
    if (!outCk.ok) {
      resp.status = outCk.factoryProtected ? 403 : 400;
      resp.body = jsonDumpSafe(json{{"ok", false}, {"error", outCk.error}});
      return;
    }
    std::error_code ec;
    fs::create_directories(fs::path(outCk.fullPath).parent_path(), ec);
    const og::SaveTurn turn;  // v0.99.29 (S1)
    if (!turn) {
      refuseSaving(resp);
      return;
    }
    if (!og::saveTable(outCk.fullPath, tr, &err)) {
      saveFailed(resp, "save", err);
      return;
    }
    markFilesMutated("Tables", true);

    const int assignTblSlot = jsonInt(j, "assignTableSlot", -1);
    if (assignTblSlot >= 0 && assignTblSlot < og::kNumTableSlots) {
      auto cmd = std::make_shared<PendingCmd>();
      cmd->kind = CmdKind::PanelStructure;
      cmd->name = "assign_material";
      cmd->textVal = "table";
      cmd->ch = -1;
      cmd->slot = assignTblSlot;
      cmd->path = outCk.normalizedRel;
      dispatchToUi(cmd);
    }
    resp.status = 200;
    resp.body = json{
        {"ok", true},
        {"path", outCk.normalizedRel},
        {"frames", tr.count},
        {"hz", round4(tr.hz)},
        {"assignedTableSlot", assignTblSlot},
    }
                    .dump();
    return;
  }

  // action == "preview"
  json places = json::array();
  for (size_t pos : tr.places) {
    places.push_back(round4(total > 0 ? static_cast<double>(pos) / static_cast<double>(total) : 0.0));
  }
  json pTrack = json::array();
  const size_t trackStep = std::max<size_t>(1, track.size() / 96);
  for (size_t i = 0; i < track.size(); i += trackStep) {
    if (track[i].loud && track[i].period > 0.0 && audio.sampleRate > 0.0) {
      const double hz = audio.sampleRate / track[i].period;
      if (hz > 20.0 && hz < 4000.0) {
        const double frac = total > 0 ? static_cast<double>(track[i].at) / static_cast<double>(total) : 0.0;
        pTrack.push_back(json::array({round4(frac), round4(hz)}));
      }
    }
  }
  // Up to 16 evenly spaced frame previews (96 pts each) for stacked 3D table visualization.
  json previews = json::array();
  if (tr.ok && tr.count > 0) {
    const int showN = std::min(tr.count, 16);
    for (int k = 0; k < showN; ++k) {
      const int fi = showN > 1 ? (k * (tr.count - 1)) / (showN - 1) : 0;
      const float* fp = tr.frames.data() + static_cast<size_t>(fi) * og::kTableFrameSize;
      json row = json::array();
      constexpr int kPts = 96;
      for (int i = 0; i < kPts; ++i) {
        const int si = (i * og::kTableFrameSize) / kPts;
        row.push_back(round4(fp[si]));
      }
      previews.push_back(std::move(row));
    }
  }
  const int detectedNote = tr.hz > 10.0 ? std::clamp(static_cast<int>(std::lround(69.0 + 12.0 * std::log2(tr.hz / 440.0))), 0, 127) : -1;
  const std::string suggestedStem = fs::path(ck.normalizedRel).stem().string();
  resp.status = 200;
  resp.body = json{
      {"ok", true},
      {"path", ck.normalizedRel},
      {"durationSec", round4(audio.sampleRate > 0 ? static_cast<double>(total) / audio.sampleRate : 0.0)},
      {"sampleRate", audio.sampleRate},
      {"channels", audio.channels},
      {"overview", computeMinMaxOverview(audio, 240)},
      {"tableOk", tr.ok},
      {"tableError", tr.error},
      {"frames", tr.count},
      {"hz", round4(tr.hz)},
      {"detectedNote", detectedNote},
      {"places", std::move(places)},
      {"pitchTrack", std::move(pTrack)},
      {"framePreviews", std::move(previews)},
      {"suggestedTableName", suggestedStem + "_wt"},
      {"suggestedWaveName", suggestedStem + "_wave"},
  }
                  .dump();
}

void WebServer::handlePostWavesSampleEdit(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  const std::string action = jsonStr(j, "action", "inspect");
  const std::string relPath = jsonStr(j, "path");
  const og::WebPathResult ck = og::validateWebPath(cfg_.paths, relPath, og::WebAccess::Read);
  if (!ck.ok) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", ck.error.empty() ? "invalid sample path" : ck.error}});
    return;
  }

  og::AudioData audio;
  std::string err;
  if (!loadAudioCapped(ck.fullPath, audio, err)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", err}});
    return;
  }

  if (action == "inspect") {
    const std::string nextRel = og::ui::nextEditRel(cfg_.paths.dataDir, ck.normalizedRel);
    resp.status = 200;
    resp.body = jsonDumpSafe(json{
        {"ok", true},
        {"path", ck.normalizedRel},
        {"frames", audio.frames()},
        {"sampleRate", audio.sampleRate},
        {"channels", audio.channels},
        {"durationSec", round4(audio.sampleRate > 0 ? static_cast<double>(audio.frames()) / audio.sampleRate : 0.0)},
        {"overview", computeMinMaxOverview(audio, 280)},
        {"suggestedPath", nextRel},
        {"suggestedName", fs::path(nextRel).stem().string()},
    });
    return;
  }

  if (action == "process") {
    const std::string kindStr = jsonStr(j, "kind", "trim");
    og::EditKind kind = og::EditKind::Trim;
    if (kindStr == "trim") kind = og::EditKind::Trim;
    else if (kindStr == "normalize") kind = og::EditKind::Normalize;
    else if (kindStr == "fade") kind = og::EditKind::Fade;
    else if (kindStr == "reverse") kind = og::EditKind::Reverse;
    else if (kindStr == "gain") kind = og::EditKind::Gain;
    else if (kindStr == "pitch") kind = og::EditKind::Pitch;
    else if (kindStr == "stretch") kind = og::EditKind::Stretch;
    else if (kindStr == "crush") kind = og::EditKind::Crush;
    else {
      resp.status = 400;
      resp.body = "{\"ok\":false,\"error\":\"unknown edit process\"}";
      return;
    }

    const size_t total = audio.frames();
    const double sFrac = std::clamp(jsonDouble(j, "startFrac", 0.0), 0.0, 0.99);
    const double eFrac = std::clamp(jsonDouble(j, "endFrac", 1.0), sFrac + 0.005, 1.0);
    const size_t sFrame = std::min(total > 0 ? total - 1 : 0, static_cast<size_t>(std::llround(sFrac * static_cast<double>(total))));
    const size_t eFrame = std::max(sFrame + 1, std::min(total, static_cast<size_t>(std::llround(eFrac * static_cast<double>(total)))));

    og::EditParams ep;
    ep.peakDb = std::clamp(jsonDouble(j, "peakDb", -1.0), -24.0, 0.0);
    ep.fadeInMs = std::clamp(jsonDouble(j, "fadeInMs", 10.0), 0.0, 5000.0);
    ep.fadeOutMs = std::clamp(jsonDouble(j, "fadeOutMs", 50.0), 0.0, 5000.0);
    ep.gainDb = std::clamp(jsonDouble(j, "gainDb", 0.0), -24.0, 24.0);
    ep.semitones = std::clamp(jsonDouble(j, "semitones", 0.0), -24.0, 24.0);
    ep.factor = std::clamp(jsonDouble(j, "factor", 1.0), 0.25, 4.0);
    ep.bits = std::clamp(jsonInt(j, "bits", 8), 2, 16);
    ep.down = std::clamp(jsonInt(j, "down", 1), 1, 32);

    const size_t outEst = og::editLength(eFrame - sFrame, kind, ep);
    if (outEst * static_cast<size_t>(std::max(1, audio.channels)) > og::kMaterialHoldFloats * 2) {
      resp.status = 400;
      resp.body = "{\"ok\":false,\"error\":\"resulting sample exceeds maximum length\"}";
      return;
    }

    const og::AudioData outAudio = og::editSample(audio, kind, ep, sFrame, eFrame);
    if (outAudio.frames() == 0) {
      resp.status = 500;
      resp.body = "{\"ok\":false,\"error\":\"sample edit produced empty audio\"}";
      return;
    }

    // Non-destructive save next to the original (or user-supplied name in the same folder).
    std::string outRel;
    const std::string customName = jsonStr(j, "name");
    if (!customName.empty()) {
      if (!og::validFileStem(customName)) {
        resp.status = 400;
        resp.body = "{\"ok\":false,\"error\":\"invalid output file name\"}";
        return;
      }
      const size_t slash = ck.normalizedRel.rfind('/');
      const std::string folderPrefix = slash != std::string::npos ? ck.normalizedRel.substr(0, slash + 1) : "Samples/";
      outRel = folderPrefix + customName + ".wav";
    } else {
      outRel = og::ui::nextEditRel(cfg_.paths.dataDir, ck.normalizedRel);
    }

    const og::WebPathResult outCk = og::validateWebPath(cfg_.paths, outRel, og::WebAccess::Write, true);
    if (!outCk.ok) {
      resp.status = outCk.factoryProtected ? 403 : 400;
      resp.body = json{{"ok", false}, {"error", outCk.error.empty() ? "cannot write target path" : outCk.error}}.dump();
      return;
    }
    if (outCk.normalizedRel == ck.normalizedRel) {
      resp.status = 409;
      resp.body = "{\"ok\":false,\"error\":\"sample edits are non-destructive; choose a new file name\"}";
      return;
    }

    std::error_code ec;
    fs::create_directories(fs::path(outCk.fullPath).parent_path(), ec);
    const og::SaveTurn turn;  // v0.99.29 (S1)
    if (!turn) {
      refuseSaving(resp);
      return;
    }
    if (!og::saveSampleWav(outCk.fullPath, outAudio, &err)) {
      saveFailed(resp, "save", err);
      return;
    }
    markFilesMutated(outCk.folder, true);

    resp.status = 200;
    resp.body = json{
        {"ok", true},
        {"path", outCk.normalizedRel},
        {"frames", outAudio.frames()},
        {"sampleRate", outAudio.sampleRate},
        {"channels", outAudio.channels},
        {"durationSec", round4(outAudio.sampleRate > 0 ? static_cast<double>(outAudio.frames()) / outAudio.sampleRate : 0.0)},
        {"overview", computeMinMaxOverview(outAudio, 280)},
    }
                    .dump();
    return;
  }

  resp.status = 400;
  resp.body = "{\"ok\":false,\"error\":\"unknown sample edit action\"}";
}

WebServer::CmdResult WebServer::executeWaveCommand(PendingCmd& cmd, og::ui::Synth& synth, double /*ms*/) {
  CmdResult r;
  const int slot = std::clamp(cmd.slot, 0, og::config::kNumUserWaves - 1);

  if (cmd.name == "audition") {
    const og::Patch& p = synth.patch();
    if (p.waves[static_cast<size_t>(slot)].empty()) {
      r.httpStatus = 400;
      r.jsonBody = "{\"ok\":false,\"error\":\"wave slot is empty\"}";
      return r;
    }
    synth.auditionWave(slot);
    webAuditionActive_ = true;
    webAuditionIndex_ = 1000 + slot;
    auditionStopAtMs_ = -1.0;
    r.mutatedState = true;
    const char* stStr = synth.auditionPlaying() ? "playing" : synth.auditionLoading() ? "loading" : "idle";
    r.jsonBody = json{{"ok", true}, {"slot", slot}, {"status", stStr}}.dump();
    return r;
  }

  if (cmd.name == "assign" || cmd.name == "assign_reload" || cmd.name == "assign_memory") {
    if (cmd.name == "assign_memory" && cmd.waveObj) {
      synth.setWaveSlotMemory(slot, cmd.path, cmd.waveObj);
    } else {
      const bool forceReload = (cmd.name == "assign_reload");
      synth.setWaveSlot(slot, cmd.path, forceReload);
    }
    r.mutatedState = true;
    const std::vector<std::string> uses = synth.waveUses(slot);
    r.jsonBody = json{
        {"ok", true},
        {"slot", slot},
        {"source", cmd.path},
        {"kind", waveKindOf(cmd.path)},
        {"label", waveLabelOf(cmd.path)},
        {"uses", uses},
    }
                     .dump();
    return r;
  }

  if (cmd.name == "get_state") {
    const og::Patch& p = synth.patch();
    const og::PatchResources* res = synth.resources();
    json slots = json::array();
    for (int i = 0; i < og::config::kNumUserWaves; ++i) {
      const std::string src(p.waves[static_cast<size_t>(i)].source.data());
      const og::MipWave* mw = res ? res->waves[static_cast<size_t>(i)] : nullptr;
      std::array<float, 128> thumb{};
      if (mw && !mw->empty()) og::ui::sampleWavePreview(mw, 128, thumb.data());
      json jThumb = json::array();
      if (mw && !mw->empty()) {
        for (float v : thumb) jThumb.push_back(round4(v));
      }
      slots.push_back({
          {"slot", i},
          {"source", src},
          {"kind", waveKindOf(src)},
          {"label", waveLabelOf(src)},
          {"uses", synth.waveUses(i)},
          {"loaded", mw != nullptr && !mw->empty()},
          {"thumb", std::move(jThumb)},
      });
    }

    // Selected slot full 2048-sample cycle + 64 harmonics/phases
    std::array<float, og::kWaveSize> fullCycle{};
    const og::MipWave* selMw = res ? res->waves[static_cast<size_t>(slot)] : nullptr;
    const bool hasSel = (selMw != nullptr && !selMw->empty());
    if (hasSel) {
      const float* raw = selMw->raw();
      std::copy(raw, raw + og::kWaveSize, fullCycle.begin());
    }
    std::array<float, og::ui::kWaveHarmonicsCount> mags{};
    std::array<float, og::ui::kWaveHarmonicsCount> phases{};
    if (hasSel) og::ui::waveAnalyzeHarmonics(fullCycle.data(), mags.data(), phases.data());

    json jSamp = json::array();
    if (hasSel) {
      for (float v : fullCycle) jSamp.push_back(round4(v));
    }
    json jMag = json::array(), jPh = json::array();
    for (int i = 0; i < og::ui::kWaveHarmonicsCount; ++i) {
      jMag.push_back(round4(mags[static_cast<size_t>(i)]));
      jPh.push_back(round4(phases[static_cast<size_t>(i)]));
    }

    json builtins = json::array();
    for (int i = 0; i < og::kBuiltinWaveCount; ++i) builtins.push_back(og::builtinWaveName(i));

    json images = json::array();
    for (int i = 0; i < og::kNumImageSlots; ++i) {
      images.push_back({
          {"slot", i + 1},
          {"source", std::string(p.images[static_cast<size_t>(i)].source.data())},
          {"loaded", res != nullptr && res->images[static_cast<size_t>(i)] != nullptr},
      });
    }

    const int audTarget = synth.auditionTargetIndex();
    const int audWaveSlot = (synth.auditioning() && audTarget >= 1000 && audTarget < 1000 + og::config::kNumUserWaves)
                                ? (audTarget - 1000)
                                : -1;

    r.jsonBody = json{
        {"ok", true},
        {"selectedSlot", slot},
        {"slots", std::move(slots)},
        {"samples", std::move(jSamp)},
        {"harmonics", std::move(jMag)},
        {"phases", std::move(jPh)},
        {"edgeGap", hasSel ? round4(og::ui::waveEdgeGap(fullCycle.data())) : 0.0},
        {"builtins", std::move(builtins)},
        {"images", std::move(images)},
        {"auditionSlot", audWaveSlot},
    }
                     .dump();
    return r;
  }

  r.httpStatus = 400;
  r.jsonBody = "{\"ok\":false,\"error\":\"unknown wave command\"}";
  return r;
}

}  // namespace og::platform
