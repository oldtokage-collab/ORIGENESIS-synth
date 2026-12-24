// Shared parameter metadata and grouping for the device UI and Web Editor PANEL
// (v0.99.1, SPEC 13). Keeps labels, ranges, defaults, primary knob selection,
// group layout, and conditional visibility aligned with one source of truth.
#pragma once

#include <string>
#include <vector>

#include "core/params.h"
#include "core/types.h"
#include "perform/perform_types.h"

namespace og::ui {

// Screen label for a master FX parameter (reused by both FxScreen and Web PANEL).
std::string fxParamLabel(const og::ParamDesc& d);

// Conditional visibility rule matching ChannelScreen::rows() (ui/channel.cpp).
struct PanelVisibilityRule {
  enum class Op : uint8_t { Eq, Neq, Gte, Lt };
  const char* paramKey = "";
  const char* depKey = "";
  Op op = Op::Eq;
  int value = 0;
};

struct PanelGroupDef {
  const char* id = "";
  const char* label = "";
  std::vector<const char*> keys;
};

struct PanelSectionMeta {
  std::vector<const char*> primary;          // up to 8 (mode) or 4 (slot) keys for compact PC card
  std::vector<PanelGroupDef> groups;         // grouped parameter keys for expand modal & mobile KNOBS
  std::vector<PanelVisibilityRule> rules;    // conditional visibility rules
};

const PanelSectionMeta& modePanelMeta(og::SynthMode m);
const PanelSectionMeta& procPanelMeta(og::ProcType t);

// Shared ParamLayout descriptors for PERF > ARP and PERF > GLITCH (aligned with
// engine/perform/perform_types.h and ui/perf.cpp).
const og::ParamLayout& arpParamLayout();
og::ArpParamId arpParamIdAt(int index);
float arpParamValue(const og::ArpSettings& arp, const og::StepPattern& step, int index);

const og::ParamLayout& glitchParamLayout();
og::GlitchParamId glitchParamIdAt(int index);
float glitchParamValue(const og::GlitchSettings& glitch, int index);

}  // namespace og::ui
