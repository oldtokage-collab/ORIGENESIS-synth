#include "core/prepared_patch.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "core/dsp_util.h"
#include "modes/mode_render.h"
#include "proc/proc.h"

namespace og {
namespace {

uint32_t envRefs(const ParamLayout& l, const float* params) {
  uint32_t m = 0;
  for (int i = 0; i < l.count; ++i) {
    if (l.params[i].kind != ParamKind::EnvRef) continue;
    const int e = static_cast<int>(params[i]);
    if (e >= 1 && e <= 16) m |= 1u << (e - 1);
  }
  return m;
}

std::string imageRefError(int ref) {
  return "image slot " + std::to_string(ref) + " is empty or did not load";
}

// One row of a (developed) image slot as a single-cycle wave, like
// FileResourceLoader::loadWave() does for "<image file>?row=N".
std::vector<float> waveFromGridRow(const ImageGrid& g, int row) {
  ImageData one;
  one.width = g.cols();
  one.height = 1;
  one.channels = 1;
  one.pixels.resize(static_cast<size_t>(g.cols()));
  for (int x = 0; x < g.cols(); ++x) one.pixels[static_cast<size_t>(x)] = g.at(ImageGrid::Luma, row, x);
  return tableFromImage(one, 1, true, TableNormalize::Row);
}

// "imagesynth:<image file or image:N>?key=value&..." -> the image played by Image Synth
// at its base key (SPEC 6.8 export). Keys: any Image Synth parameter (enum
// values by name or number), "seconds" (length, default: the duration) and
// "normalize" (1 = peak at -1 dBFS, default; 0 = as rendered).
bool renderImageSynthSample(const std::string& spec, ResourceLoader* loader, const PatchResources& patchRes,
                            double sampleRate, AudioData& audio, std::string& err) {
  std::string path = spec, query;
  const size_t q = spec.find('?');
  if (q != std::string::npos) {
    path = spec.substr(0, q);
    query = spec.substr(q + 1);
  }
  ImageGrid grid;
  const ImageGrid* image = &grid;
  int ref = 0;
  if (parseImageRef(path, ref)) {
    // v0.76: a developed image slot of the patch.
    image = patchRes.images[static_cast<size_t>(ref - 1)];
    if (!image) {
      err = imageRefError(ref);
      return false;
    }
  } else {
    if (!loader) {
      err = "no resource loader";
      return false;
    }
    ImageData img;
    if (!loader->loadImage(path, img, err)) return false;
    grid.build(img);
  }
  PatchResources res = patchRes;  // shared waves stay usable as row waves
  res.images[0] = image;
  const ParamLayout& layout = *modeOps(SynthMode::ImageSynth).layout;
  std::array<float, kMaxModeParams> params{};
  layout.defaults(params.data(), kMaxModeParams);
  params[static_cast<size_t>(layout.find("image"))] = 1.0f;
  double seconds = -1.0;
  bool normalize = true;
  size_t pos = 0;
  while (pos < query.size()) {
    size_t amp = query.find('&', pos);
    if (amp == std::string::npos) amp = query.size();
    const std::string kv = query.substr(pos, amp - pos);
    pos = amp + 1;
    const size_t eq = kv.find('=');
    if (eq == std::string::npos) continue;
    const std::string key = kv.substr(0, eq), val = kv.substr(eq + 1);
    if (key == "seconds") {
      seconds = std::atof(val.c_str());
      continue;
    }
    if (key == "normalize") {
      normalize = std::atoi(val.c_str()) != 0;
      continue;
    }
    const int i = layout.find(key.c_str());
    if (i < 0) {
      err = "unknown image synth parameter '" + key + "'";
      return false;
    }
    float v = 0.0f;
    if (!layout.enumFromName(i, val.c_str(), v)) v = static_cast<float>(std::atof(val.c_str()));
    params[static_cast<size_t>(i)] = layout.clampValue(i, v);
  }
  if (seconds <= 0.0) {
    const bool sync = params[static_cast<size_t>(layout.find("sync"))] >= 0.5f;
    seconds = sync ? params[static_cast<size_t>(layout.find("beats"))] * 0.5  // at 120 BPM
                   : params[static_cast<size_t>(layout.find("duration"))];
  }
  seconds = std::clamp(seconds, 0.05, 60.0);
  const double base = params[static_cast<size_t>(layout.find("base_key"))];
  if (!renderModeNote(SynthMode::ImageSynth, params.data(), res, base, seconds, sampleRate, audio)) {
    err = "render failed";
    return false;
  }
  if (normalize) {
    float peak = 0.0f;
    for (const auto& ch : audio.samples)
      for (float v : ch) peak = std::max(peak, std::fabs(v));
    if (peak > 1e-9f) {
      const float g = 0.891f / peak;
      for (auto& ch : audio.samples)
        for (float& v : ch) v *= g;
    }
  }
  return true;
}

}  // namespace

int sampleLevelsFor(const Patch& p, int slot) {
  const SampleSlot& z = p.samples[static_cast<size_t>(slot)];
  // The zone's highest key above its root, and room for the pitch bend and a
  // vibrato (2 semitones).
  double up = static_cast<double>(z.highKey) - z.root - z.fine / 100.0 + 2.0;
  for (const ChannelPatch& c : p.channels) {
    if (!c.enabled) continue;
    if (c.mode == SynthMode::Granular && std::lround(c.param("source")) == 0 &&
        std::lround(c.param("sample")) == slot + 1)
      return SampleData::kLevels;  // grains are pitched anywhere
    if ((c.mode == SynthMode::Sampler || c.mode == SynthMode::Tape) && std::lround(c.param("group")) == z.group) {
      double extra = std::max(0, c.transpose) + std::max(0.0f, c.fine) / 100.0;
      if (c.mode == SynthMode::Sampler) extra += 12.0 * std::log2(std::max(1.0f, c.param("speed")));
      up = std::max(up, static_cast<double>(z.highKey) - z.root - z.fine / 100.0 + 2.0 + extra);
    }
  }
  return sampleLevelFor(std::exp2(up / 12.0)) + 1;
}

void touchResources(const PatchResources& res) {
  for (const MipWave* w : res.waves)
    if (w) w->touch();
  for (const SampleZone& z : res.samples)
    if (z.data) z.data->touch();  // zones sharing a sample read it again: cheap, it is in memory then
  for (const WavetableData* t : res.tables)
    if (t) t->touch();
  for (const ImageGrid* g : res.images)
    if (g) g->touch();
}

void resourceRanges(const PatchResources& res, std::vector<std::pair<const void*, size_t>>& out) {
  auto add = [&out](const float* p, size_t n) {
    if (p && n) out.emplace_back(p, n * sizeof(float));
  };
  for (const MipWave* w : res.waves)
    if (w) w->eachBuffer(add);
  auto addBytes = [&out](const void* p, size_t bytes) {
    if (p && bytes) out.emplace_back(p, bytes);
  };
  for (const SampleZone& z : res.samples)
    if (z.data) z.data->eachBuffer(addBytes);  // a sample shared by zones counts once per zone
  for (const WavetableData* t : res.tables)
    if (t) t->eachBuffer(add);
  for (const ImageGrid* g : res.images)
    if (g) g->eachBuffer(add);
}

void resourceHeaders(const PatchResources& res, std::vector<std::pair<const void*, size_t>>& out) {
  for (const MipWave* w : res.waves)
    if (w) out.emplace_back(w, sizeof(MipWave));
  auto add = [&out](const void* p, size_t bytes) {
    if (p && bytes) out.emplace_back(p, bytes);
  };
  for (const SampleZone& z : res.samples)
    if (z.data) z.data->eachHeader(add);
  for (const WavetableData* t : res.tables)
    if (t) out.emplace_back(t, sizeof(WavetableData));
  for (const ImageGrid* g : res.images)
    if (g) out.emplace_back(g, sizeof(ImageGrid));
}

bool parseImageRef(const std::string& source, int& slot) {
  if (source.size() != 7 || source.rfind("image:", 0) != 0) return false;
  const int n = source[6] - '0';
  if (n < 1 || n > kNumImageSlots) return false;
  slot = n;
  return true;
}

bool buildAskedLevels(const PreparedPatch& p) {
  bool any = false;
  for (const auto& s : p.ownedSamples)
    if (s && s->missingAsked()) any = s->buildAsked() || any;
  return any;
}

ResourceReuse resourceReuseFrom(const PreparedPatch& p, double sampleRate) {
  ResourceReuse r;
  r.patch = p.patch;
  r.sampleRate = sampleRate;
  r.waves = p.ownedWaves;
  r.samples = p.ownedSamples;
  r.tables = p.ownedTables;
  r.images = p.ownedImages;
  r.sourceImages = p.sourceImages;
  r.imageFileSize = p.imageFileSize;
  return r;
}

void preparePatch(const Patch& in, PreparedPatch& out, ResourceLoader* loader, double sampleRate,
                  const ResourceReuse* reuse, const std::atomic<bool>* cancel) {
  auto cancelled = [cancel] { return cancel && cancel->load(std::memory_order_relaxed); };
  out.patch = in;
  sanitize(out.patch);
  out.plan.build(out.patch.matrix);
  out.gain = dbToGain(out.patch.gainDb);
  out.usedEnvMask = out.plan.usedEnvMask;
  out.usedLfoMask = out.plan.usedLfoMask;
  out.modFx = false;
  out.lfoRateMask = 0;
  for (int k = 0; k < out.plan.numActive; ++k) {
    const ModDest d = out.patch.matrix[out.plan.active[static_cast<size_t>(k)]].dest;
    int unit = 0, target = 0;
    if (modDestFxTarget(d, unit, target)) out.modFx = true;
    const int lr = modDestLfoRate(d);
    if (lr >= 0) out.lfoRateMask |= 1u << lr;
  }
  // v0.99.10: every slot aiming at an FX unit, whatever its amount (a live
  // edit of the amount does not prepare the patch again).
  out.fxModUnits = 0;
  for (const ModSlot& s : out.patch.matrix) {
    int unit = 0, target = 0;
    if (modDestFxTarget(s.dest, unit, target) && unit >= 0 && unit < kFxCount) out.fxModUnits |= 1u << unit;
  }
  out.fxUnits = fxUnitsOf(out.patch, out.fxModUnits);
  for (int c = 0; c < config::kNumChannels; ++c) {
    const ChannelPatch& ch = out.patch.channels[c];
    out.channelOn[c] = ch.enabled;
    if (!ch.enabled) continue;
    out.usedEnvMask |= envRefs(*modeOps(ch.mode).layout, ch.params.data());
    for (const ProcSlotPatch& s : ch.slots) {
      out.usedEnvMask |= envRefs(*procOps(s.type).layout, s.params.data());
    }
  }

  out.warnings.clear();

  // v0.98.3.1: material taken over from an earlier preparation (see
  // ResourceReuse) when its sample rate is the same.
  if (reuse && reuse->sampleRate != sampleRate) reuse = nullptr;
  auto sameText = [](const auto& a, const auto& b) { return std::strcmp(a.data(), b.data()) == 0; };

  // Images, developed (v0.76, SPEC 11.1). First: shared waves, samples and
  // tables may use a developed image ("image:N"). An image whose develop
  // settings change nothing is used as loaded (bit-identical to v0.75).
  ImageDeveloper developer;
  for (int i = 0; i < kNumImageSlots; ++i) {
    if (cancelled()) return;
    out.ownedImages[i].reset();
    out.sourceImages[i].reset();
    out.res.images[i] = nullptr;
    out.imageFileSize[i] = {0, 0};
    const ImageSlot& im = out.patch.images[i];
    if (im.empty()) continue;
    const std::string src(im.source.data());
    const uint32_t seed = developSeed(out.patch.seed, i);
    // The undeveloped grid: an earlier preparation's (same file), else the file's.
    std::shared_ptr<const ImageGrid> base;
    bool reused = false;
    if (reuse && sameText(reuse->patch.images[i].source, im.source)) {
      const ImageSlot& old = reuse->patch.images[i];
      base = isIdentity(old.develop) ? reuse->images[i] : reuse->sourceImages[i];
      if (base && old.develop == im.develop && (isIdentity(im.develop) || developSeed(reuse->patch.seed, i) == seed)) {
        out.ownedImages[i] = reuse->images[i];  // developed the same way: taken as it is
        out.sourceImages[i] = reuse->sourceImages[i];
        reused = true;
      }
      if (base) out.imageFileSize[i] = reuse->imageFileSize[i];
    }
    if (!base) {
      std::string err = "no resource loader";
      std::shared_ptr<const ImageData> img = loader ? loader->loadImageShared(src, err) : nullptr;
      if (!img || img->width <= 0) {
        out.warnings.push_back("image " + std::to_string(i + 1) + ": '" + src + "': " + err);
        continue;
      }
      auto g = std::make_shared<ImageGrid>();
      g->build(*img);
      base = std::move(g);
      out.imageFileSize[i] = {img->fileWidth > 0 ? img->fileWidth : img->width,
                              img->fileHeight > 0 ? img->fileHeight : img->height};
    }
    if (!reused) {
      if (isIdentity(im.develop)) {
        out.ownedImages[i] = base;
      } else {
        auto developed = std::make_shared<ImageGrid>();
        developer.run(*base, im.develop, seed, *developed);
        out.sourceImages[i] = base;
        out.ownedImages[i] = std::move(developed);
      }
    }
    out.res.images[i] = out.ownedImages[i].get();
  }
  // An image slot that is the earlier preparation's own (waves, samples and
  // tables made from "image:N" may then be taken over too).
  auto imageSame = [&](int ref) {
    return reuse && ref >= 1 && ref <= kNumImageSlots &&
           out.ownedImages[static_cast<size_t>(ref - 1)] == reuse->images[static_cast<size_t>(ref - 1)];
  };
  bool allImagesSame = reuse != nullptr;
  for (int k = 1; k <= kNumImageSlots; ++k) allImagesSame = allImagesSame && imageSame(k);

  // Shared wave tables.
  for (int i = 0; i < config::kNumUserWaves; ++i) {
    if (cancelled()) return;
    out.ownedWaves[i].reset();
    out.res.waves[i] = nullptr;
    const WaveSlot& w = out.patch.waves[i];
    if (w.empty()) continue;
    const std::string src(w.source.data());
    if (src.rfind("builtin:", 0) == 0) {
      const MipWave* b = findBuiltinWave(src.substr(8));
      if (b) {
        out.res.waves[i] = b;
      } else {
        out.warnings.push_back("wave " + std::to_string(i + 1) + ": unknown built-in '" + src + "'");
      }
      continue;
    }
    std::vector<float> cycle;
    std::string err = "no resource loader";
    int ref = 0;
    const size_t q = src.find('?');
    const bool fromImage = parseImageRef(src.substr(0, q), ref);
    if (reuse && reuse->waves[i] && sameText(reuse->patch.waves[i].source, w.source) && (!fromImage || imageSame(ref))) {
      out.ownedWaves[i] = reuse->waves[i];
      out.res.waves[i] = out.ownedWaves[i].get();
      continue;
    }
    if (fromImage) {
      // "image:N?row=R": row R (0..127, default: the middle) of a developed image slot.
      const ImageGrid* g = out.res.images[static_cast<size_t>(ref - 1)];
      if (g) {
        int row = ImageGrid::kRows / 2;
        const size_t r = src.find("row=");
        if (q != std::string::npos && r != std::string::npos) row = std::atoi(src.c_str() + r + 4);
        cycle = waveFromGridRow(*g, std::clamp(row, 0, ImageGrid::kRows - 1));
      } else {
        err = imageRefError(ref);
      }
    } else if (loader) {
      if (!loader->loadWave(src, cycle, err)) cycle.clear();
    }
    if (cycle.size() == static_cast<size_t>(kWaveSize)) {
      auto mw = std::make_shared<MipWave>();
      mw->build(cycle.data());
      out.res.waves[i] = mw.get();
      out.ownedWaves[i] = std::move(mw);
    } else {
      out.warnings.push_back("wave " + std::to_string(i + 1) + ": '" + src + "': " + err);
    }
  }

  // Sample zones.
  for (int i = 0; i < kNumSampleSlots; ++i) {
    if (cancelled()) return;
    out.ownedSamples[i].reset();
    out.res.samples[i] = SampleZone{};
    const SampleSlot& z = out.patch.samples[i];
    if (z.empty()) continue;
    const std::string src(z.source.data());
    std::shared_ptr<const SampleData> data;
    if (reuse && reuse->samples[i] && sameText(reuse->patch.samples[i].source, z.source) &&
        (src.rfind("imagesynth:", 0) != 0 || allImagesSame))
      data = reuse->samples[i];
    AudioData audio;
    std::string err = "no resource loader";
    bool ok = data != nullptr;  // taken over: nothing to load
    if (data) {
      // (the zone's own values are set below)
    } else if (src.rfind("builtin:", 0) == 0) {
      ok = builtinSample(src.substr(8), audio);
      err = "unknown built-in sample";
    } else if (src.rfind("imagesynth:", 0) == 0) {
      ok = renderImageSynthSample(src.substr(11), loader, out.res, sampleRate, audio, err);
    } else if (loader) {
      ok = loader->loadAudio(src, audio, err);
    }
    if (!ok || (!data && audio.frames() == 0)) {
      out.warnings.push_back("sample " + std::to_string(i + 1) + ": '" + src + "': " + err);
      continue;
    }
    const int levels = sampleLevelsFor(out.patch, i);  // v0.98.8.6: only the levels the patch can reach
    if (cancelled()) return;
    if (!data) {
      auto sd = std::make_shared<SampleData>();
      sd->build(audio, sampleRate, levels, cancel);
      if (cancelled()) return;
      data = std::move(sd);
    } else {
      data->ensureLevels(levels, cancel);  // taken over: add what the new zone reaches
      if (cancelled()) return;
    }
    SampleZone& zone = out.res.samples[i];
    zone.data = data.get();
    zone.root = z.root;
    zone.lowKey = z.lowKey;
    zone.highKey = z.highKey;
    zone.lowVel = z.lowVel;
    zone.highVel = z.highVel;
    zone.group = z.group;
    zone.fine = z.fine;
    zone.gain = dbToGain(z.gainDb);
    out.ownedSamples[i] = std::move(data);
  }

  // Multi-frame wave tables.
  for (int i = 0; i < kNumTableSlots; ++i) {
    if (cancelled()) return;
    out.ownedTables[i].reset();
    out.res.tables[i] = nullptr;
    const TableSlot& t = out.patch.tables[i];
    if (t.empty()) continue;
    const std::string src(t.source.data());
    std::vector<float> frames;
    std::string err = "no resource loader";
    int ref = 0;
    if (reuse && reuse->tables[i]) {
      const TableSlot& o = reuse->patch.tables[i];
      int r = 0;
      if (sameText(o.source, t.source) && o.rows == t.rows && o.dcRemove == t.dcRemove && o.normalize == t.normalize &&
          (!parseImageRef(src, r) || imageSame(r))) {
        out.ownedTables[i] = reuse->tables[i];
        out.res.tables[i] = out.ownedTables[i].get();
        continue;
      }
    }
    if (src.rfind("builtin:", 0) == 0) {
      if (!builtinTable(src.substr(8), frames)) err = "unknown built-in table";
    } else if (parseImageRef(src, ref)) {
      // v0.76: a developed image slot (its brightness plane, kRows rows).
      const ImageGrid* g = out.res.images[static_cast<size_t>(ref - 1)];
      if (g) {
        frames = tableFromImage(g->toImage(), t.rows, t.dcRemove, t.normalize);
      } else {
        err = imageRefError(ref);
      }
    } else if (loader) {
      std::string ext;
      const size_t dot = src.find_last_of('.');
      if (dot != std::string::npos) ext = src.substr(dot + 1);
      for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      if (ext == "wav") {
        AudioData a;
        if (loader->loadAudio(src, a, err)) frames = tableFromAudio(a, t.normalize);
      } else {
        std::shared_ptr<const ImageData> img = loader->loadImageShared(src, err);
        if (img) frames = tableFromImage(*img, t.rows, t.dcRemove, t.normalize);
      }
    }
    if (frames.size() < static_cast<size_t>(kWaveSize)) {
      out.warnings.push_back("table " + std::to_string(i + 1) + ": '" + src + "': " + err);
      continue;
    }
    auto wt = std::make_shared<WavetableData>();
    wt->build(frames.data(), static_cast<int>(frames.size() / kWaveSize));
    out.res.tables[i] = wt.get();
    out.ownedTables[i] = std::move(wt);
  }

  // Voice count from the summed channel costs, now that the resources are
  // known (mono samples cost less, SPEC 19 decision 16).
  out.voiceCount = effectiveVoiceCount(out.patch, sampleRate, &out.res);
}

}  // namespace og

namespace og {

uint32_t fxUnitsOf(const Patch& p, uint32_t modUnits) {
  uint32_t m = modUnits;
  for (int u = 0; u < kFxCount; ++u)
    if (p.fx.units[static_cast<size_t>(u)].params[static_cast<size_t>(fxMixIndex(static_cast<FxType>(u)))] > 0.0f) m |= 1u << u;
  return m;
}

}  // namespace og
