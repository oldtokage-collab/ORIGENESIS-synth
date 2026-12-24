#include "modes/mode_render.h"

#include <algorithm>
#include <memory>
#include <vector>

#include "core/dsp_util.h"

namespace og {

bool renderModeNote(SynthMode mode, const float* params, const PatchResources& res, double pitch,
                    double seconds, double sampleRate, AudioData& out) {
  // The modes read the shared DSP tables (sine table, built-in waves); the
  // engine builds them when it starts, but an export may come first (v0.78).
  initDspTables();
  const ModeOps& ops = modeOps(mode);
  const int64_t frames = static_cast<int64_t>(seconds * sampleRate);
  if (frames <= 0) return false;
  auto st = std::make_unique<ModeVoiceState>();
  std::vector<float> work(ops.workFloats(sampleRate) + 1, 0.0f);
  st->work = work.data();
  st->workSize = ops.workFloats(sampleRate);
  static const float kOnes[16] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
  ModeShared shared;
  LiveInput live;
  live.size = 16;  // no ring: silence
  ModeContext ctx;
  ctx.sampleRate = sampleRate;
  ctx.note = static_cast<int>(pitch);
  ctx.pitch = pitch;
  ctx.params = params;
  ctx.env = kOnes;
  ctx.res = &res;
  ctx.seed = 0x5EEDu;
  ctx.live = &live;
  ctx.shared = &shared;
  ops.noteOn(*st, ctx);
  std::vector<float> l(static_cast<size_t>(frames)), r(static_cast<size_t>(frames));
  bool stereo = false;
  float bl[32], br[32];
  for (int64_t pos = 0; pos < frames; pos += 32) {
    const int n = static_cast<int>(std::min<int64_t>(32, frames - pos));
    ctx.time = pos;
    ops.control(*st, ctx);
    const bool s = ops.render(*st, res, bl, br, n);
    for (int i = 0; i < n; ++i) {
      l[static_cast<size_t>(pos + i)] = bl[i];
      r[static_cast<size_t>(pos + i)] = s ? br[i] : bl[i];
    }
    stereo = stereo || s;
  }
  out = AudioData{};
  out.sampleRate = sampleRate;
  out.channels = stereo ? 2 : 1;
  out.samples.push_back(std::move(l));
  if (stereo) out.samples.push_back(std::move(r));
  return true;
}

}  // namespace og
