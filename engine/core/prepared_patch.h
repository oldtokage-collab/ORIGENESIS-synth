// A patch plus the data derived from it, built off the audio thread and
// handed to the engine by pointer (SPEC 4.3). Resources (shared wave tables;
// samples and images from v0.3) are resolved here and owned by this object,
// so they are freed off the audio thread together with the patch.
#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "config.h"
#include "core/patch.h"
#include "core/resources.h"
#include "core/wavetable.h"
#include "mod/mod_matrix.h"
#include "modes/mode.h"

namespace og {

// Loads resources that are not built in (files, images). Implemented by the
// app layer; may allocate and do I/O (never called on the audio thread).
class ResourceLoader {
 public:
  virtual ~ResourceLoader() = default;
  // Load one single-cycle table (kWaveSize samples) for a wave slot source
  // such as "Tables/x.wav". Return false and set `error` on failure.
  virtual bool loadWave(const std::string& source, std::vector<float>& cycle, std::string& error) {
    (void)source;
    (void)cycle;
    error = "wave files are not supported by this loader";
    return false;
  }
  // Decode an audio file (any rate, mono / stereo).
  virtual bool loadAudio(const std::string& source, AudioData& out, std::string& error) {
    (void)source;
    (void)out;
    error = "audio files are not supported by this loader";
    return false;
  }
  // Decode an image file (PNG / JPEG ...).
  virtual bool loadImage(const std::string& source, ImageData& out, std::string& error) {
    (void)source;
    (void)out;
    error = "images are not supported by this loader";
    return false;
  }
  // v0.98.3.1: the same, shared and never changed afterwards (a loader that
  // keeps images hands out its own copy without copying it). Null on failure.
  virtual std::shared_ptr<const ImageData> loadImageShared(const std::string& source, std::string& error) {
    auto img = std::make_shared<ImageData>();
    if (!loadImage(source, *img, error)) return nullptr;
    return img;
  }
};

struct PreparedPatch;

// v0.98.3.1: the material of a prepared patch that a new preparation of an
// edited patch may take over instead of loading and building it again (an
// envelope, a parameter or a slot that does not change it). Made on the app
// thread from the patch the engine plays (shares its material, which never
// changes); the preparation may then run on another thread.
struct ResourceReuse {
  Patch patch;  // the patch the material below was made from (its slots and seed)
  double sampleRate = 0.0;
  std::array<std::shared_ptr<const MipWave>, config::kNumUserWaves> waves;
  std::array<std::shared_ptr<const SampleData>, kNumSampleSlots> samples;
  std::array<std::shared_ptr<const WavetableData>, kNumTableSlots> tables;
  std::array<std::shared_ptr<const ImageGrid>, kNumImageSlots> images;
  std::array<std::shared_ptr<const ImageGrid>, kNumImageSlots> sourceImages;
  std::array<std::pair<int, int>, kNumImageSlots> imageFileSize{};
};
ResourceReuse resourceReuseFrom(const PreparedPatch& p, double sampleRate);

struct PreparedPatch {
  Patch patch;
  ModMatrixPlan plan;
  int voiceCount = 1;   // effective voice count (patch, mode limits, MAX_VOICES)
  float gain = 1.0f;    // linear patch gain
  std::array<bool, config::kNumChannels> channelOn{};  // enabled channels
  uint32_t usedEnvMask = 0;  // free envelopes needed (matrix + mode / slot EnvRef params)
  uint32_t usedLfoMask = 0;  // LFOs needed by the matrix
  bool modFx = false;          // v0.7: the matrix drives master FX targets
  // v0.99.10 (the pins of the FX lines): bit u = master FX unit u (FxType).
  uint32_t fxModUnits = 0;     // a matrix slot (any amount) drives one of its parameters
  uint32_t fxUnits = 0;        // fxUnitsOf(patch, fxModUnits) as prepared
  uint32_t lfoRateMask = 0;    // v0.7: LFOs whose rate the matrix drives
  PatchResources res;
  // v0.97.1.4 (SPEC 19 #101): handed over as a patch morph over this many ms
  // (0: the usual fade and swap). Set by the app before setPrepared().
  float morphMs = 0.0f;
  // The material (v0.98.3.1: shared with later preparations of the same
  // patch, ResourceReuse; it never changes once built).
  std::array<std::shared_ptr<const MipWave>, config::kNumUserWaves> ownedWaves;
  std::array<std::shared_ptr<const SampleData>, kNumSampleSlots> ownedSamples;  // v0.3
  std::array<std::shared_ptr<const WavetableData>, kNumTableSlots> ownedTables; // v0.3
  std::array<std::shared_ptr<const ImageGrid>, kNumImageSlots> ownedImages;     // v0.4 (developed, v0.76)
  // v0.76: the undeveloped image of a slot whose develop settings change it,
  // kept so the slot can be developed again without reloading the file.
  std::array<std::shared_ptr<const ImageGrid>, kNumImageSlots> sourceImages;
  // v0.98.3.1: the size of each image slot's file (0: empty / not loaded).
  std::array<std::pair<int, int>, kNumImageSlots> imageFileSize{};
  std::vector<std::string> warnings;
};

// "image:1".."image:4" (v0.76): a wave, table or Image Synth export source
// that uses the developed image of that slot. Sets `slot` (1..4).
bool parseImageRef(const std::string& source, int& slot);

// v0.98.2.1 (SPEC 19 #110): reads every page of the material a patch uses
// (samples, tables, images, waves), on the app thread just before the patch
// goes to the audio thread (Engine::setPrepared): what was pushed out to
// swap while it was prepared comes back here, not in the audio thread.
void touchResources(const PatchResources& res);
// v0.98.8.6 (SPEC 19 #132): the sample levels slot `slot` of `p` needs when
// it is prepared (1..SampleData::kLevels): those its zone reaches above the
// root (with room for the bend and the channels' transpose / SPEED), all of
// them for a Granular source. Higher ones are made when a voice asks.
int sampleLevelsFor(const Patch& p, int slot);
// Off the audio thread: makes the sample levels the voices asked for (allocates).
// True if any was made.
bool buildAskedLevels(const PreparedPatch& p);
// v0.98.2.1 (og_zero --block-log): the memory of that material, as ranges
// (start, bytes).
void resourceRanges(const PatchResources& res, std::vector<std::pair<const void*, size_t>>& out);
// v0.99.5 (pinning): the objects that hold that material (a wave, a sample and
// its levels, a table, a picture), not their buffers. The audio thread reads
// them too; they are made where the patch is prepared (that thread's malloc
// arena, not the main heap).
void resourceHeaders(const PatchResources& res, std::vector<std::pair<const void*, size_t>>& out);

// Sanitizes a copy of `in` and fills `out`; samples are converted to
// `sampleRate`. App thread only (allocates, may do I/O through `loader`).
// `reuse` (optional, v0.98.3.1): material of an earlier preparation, taken
// over for every slot whose definition (and whatever it depends on) is the
// same; the result is identical to a preparation from the files.
void preparePatch(const Patch& in, PreparedPatch& out, ResourceLoader* loader = nullptr,
                  double sampleRate = config::kDefaultSampleRate, const ResourceReuse* reuse = nullptr,
                  const std::atomic<bool>* cancel = nullptr);

// v0.99.10: the master FX units `p` can hear: at mix > 0, or in `modUnits`
// (driven by its matrix). Real-time safe.
uint32_t fxUnitsOf(const Patch& p, uint32_t modUnits);

}  // namespace og
