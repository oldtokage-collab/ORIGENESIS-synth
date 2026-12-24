// Text names of the performance settings (settings.json, pattern files,
// og_render scores). Names are what files store; enum numbers are accepted
// too.
#pragma once

#include <string>

#include "perform/perform_types.h"

namespace og {

struct PerformKey {
  const char* key;        // e.g. "pattern"
  int id;                 // ArpParamId or GlitchParamId
  const char* const* names;  // enum names, nullptr = number / on-off
  int nameCount;
  bool boolean;
};

// Keys of the ARP settings (incl. "length" / "wrap" of the STEP pattern) and
// of the GLITCH settings, in a stable order.
int arpKeys(const PerformKey** out);
int glitchKeys(const PerformKey** out);
const PerformKey* findArpKey(const std::string& key);
const PerformKey* findGlitchKey(const std::string& key);

// Parse a value for a key: an enum name, "on" / "off" / "true" / "false"
// for booleans, or a number. Returns false if the value is not valid.
bool parsePerformValue(const PerformKey& k, const std::string& text, float& out);
// Current value of a key as text (enum name, "on"/"off" or a number).
std::string arpValueText(const ArpSettings& s, const StepPattern& p, const PerformKey& k);
std::string glitchValueText(const GlitchSettings& s, const PerformKey& k);
float arpValue(const ArpSettings& s, const StepPattern& p, ArpParamId id);
float glitchValue(const GlitchSettings& s, GlitchParamId id);

}  // namespace og
