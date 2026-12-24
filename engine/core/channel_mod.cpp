#include "core/channel_mod.h"

namespace og {

void gatherChannelMods(const ModDestValues& mod, std::array<ChannelMod, config::kNumChannels>& out) {
  for (ChannelMod& m : out) m = ChannelMod{};
  for (int d = 1; d < kModDestCount; ++d) {
    const float x = mod.v[static_cast<size_t>(d)];
    if (x == 0.0f) continue;
    const ModDestInfo& info = modDestInfo(static_cast<ModDest>(d));
    const int c0 = info.channel < 0 ? 0 : info.channel;
    const int c1 = info.channel < 0 ? config::kNumChannels - 1 : info.channel;
    for (int c = c0; c <= c1 && c < config::kNumChannels; ++c) {
      ChannelMod& m = out[static_cast<size_t>(c)];
      switch (info.param) {
        case ChannelParam::Level: m.level += x * info.scale; break;
        case ChannelParam::Pan: m.pan += x * info.scale; break;
        case ChannelParam::Pitch: m.pitch += x * info.scale; break;
        case ChannelParam::Fine: m.pitch += x * info.scale / 100.0f; break;
        case ChannelParam::ModeTarget:
          if (info.target >= 0 && info.target < kModeTargets) m.mode[static_cast<size_t>(info.target)] += x;
          break;
        case ChannelParam::Slot1Target:
          if (info.target >= 0 && info.target < kProcTargets) m.slot[0][static_cast<size_t>(info.target)] += x;
          break;
        case ChannelParam::Slot2Target:
          if (info.target >= 0 && info.target < kProcTargets) m.slot[1][static_cast<size_t>(info.target)] += x;
          break;
        case ChannelParam::None: break;
      }
    }
  }
}

}  // namespace og
