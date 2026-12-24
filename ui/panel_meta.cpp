#include "panel_meta.h"

#include <cstring>

#include "modes/mode.h"
#include "modes/vocoder.h"
#include "proc/proc.h"

namespace og::ui {

std::string fxParamLabel(const og::ParamDesc& d) {
  static const struct {
    const char* key;
    const char* label;
  } kOverrides[] = {
      {"time_ms", "TIME"},       {"pingpong", "PING-PONG"}, {"delay_ms", "DELAY"},
      {"predelay_ms", "PREDELAY"}, {"downsample", "DOWNSAMPLE"}, {"saturation", "SATURATE"},
      {"feedback", "FEEDBACK"},
  };
  for (const auto& e : kOverrides) {
    if (std::strcmp(e.key, d.key) == 0) return e.label;
  }
  return og::paramLabel(d);
}

const PanelSectionMeta& modePanelMeta(og::SynthMode m) {
  using Op = PanelVisibilityRule::Op;
  static const PanelSectionMeta kVa = {
      {"config", "main_wave", "main_pw", "mod_wave", "mod_ratio", "mod_level", "unison", "unison_detune"},
      {
          {"osc1", "OSC 1", {"config", "main_wave", "main_pw", "main_user", "sync", "drift"}},
          {"osc2", "OSC 2", {"mod_wave", "mod_ratio_mode", "mod_ratio", "mod_freq", "mod_detune", "mod_level", "mod_pw", "mod_user"}},
          {"unison", "UNISON", {"unison", "unison_detune", "unison_spread"}},
      },
      {
          {"main_user", "main_wave", Op::Eq, 6},
          {"mod_user", "mod_wave", Op::Eq, 6},
          {"mod_ratio", "mod_ratio_mode", Op::Eq, 0},
          {"mod_freq", "mod_ratio_mode", Op::Eq, 1},
      },
  };

  static const PanelSectionMeta kFm = {
      {"algorithm", "feedback", "morph", "op1_level", "op2_ratio", "op2_level", "op3_level", "pitch_env_depth"},
      {
          {"global", "GLOBAL", {"algorithm", "feedback", "morph", "pitch_env", "pitch_env_depth"}},
          {"op1", "OP 1", {"op1_ratio", "op1_level", "op1_morph", "op1_wave", "op1_fixed", "op1_freq", "op1_detune", "op1_vel", "op1_keyscale", "op1_env"}},
          {"op2", "OP 2", {"op2_ratio", "op2_level", "op2_morph", "op2_wave", "op2_fixed", "op2_freq", "op2_detune", "op2_vel", "op2_keyscale", "op2_env"}},
          {"op3", "OP 3", {"op3_ratio", "op3_level", "op3_morph", "op3_wave", "op3_fixed", "op3_freq", "op3_detune", "op3_vel", "op3_keyscale", "op3_env"}},
          {"op4", "OP 4", {"op4_ratio", "op4_level", "op4_morph", "op4_wave", "op4_fixed", "op4_freq", "op4_detune", "op4_vel", "op4_keyscale", "op4_env"}},
          {"op5", "OP 5", {"op5_ratio", "op5_level", "op5_morph", "op5_wave", "op5_fixed", "op5_freq", "op5_detune", "op5_vel", "op5_keyscale", "op5_env"}},
          {"op6", "OP 6", {"op6_ratio", "op6_level", "op6_morph", "op6_wave", "op6_fixed", "op6_freq", "op6_detune", "op6_vel", "op6_keyscale", "op6_env"}},
      },
      {
          {"op1_ratio", "op1_fixed", Op::Eq, 0}, {"op1_freq", "op1_fixed", Op::Eq, 1},
          {"op2_ratio", "op2_fixed", Op::Eq, 0}, {"op2_freq", "op2_fixed", Op::Eq, 1},
          {"op3_ratio", "op3_fixed", Op::Eq, 0}, {"op3_freq", "op3_fixed", Op::Eq, 1},
          {"op4_ratio", "op4_fixed", Op::Eq, 0}, {"op4_freq", "op4_fixed", Op::Eq, 1},
          {"op5_ratio", "op5_fixed", Op::Eq, 0}, {"op5_freq", "op5_fixed", Op::Eq, 1},
          {"op6_ratio", "op6_fixed", Op::Eq, 0}, {"op6_freq", "op6_fixed", Op::Eq, 1},
      },
  };

  static const PanelSectionMeta kWt = {
      {"table", "position"},
      {{"main", "WAVETABLE", {"table", "position"}}},
      {},
  };

  static const PanelSectionMeta kAdd = {
      {"partials", "shape_a", "shape_b", "morph", "tilt", "odd_even", "stretch", "random_phase"},
      {
          {"main", "MORPH", {"partials", "morph", "tilt", "odd_even", "stretch", "random_phase"}},
          {"spec_a", "SPEC A", {"shape_a", "odd_even_a", "tilt_a", "stretch_a"}},
          {"spec_b", "SPEC B", {"shape_b", "odd_even_b", "tilt_b", "stretch_b"}},
      },
      {},
  };

  static const PanelSectionMeta kGran = {
      {"source", "sample", "position", "speed", "size_ms", "density", "pitch", "freeze"},
      {
          {"main", "GRAIN", {"source", "sample", "position", "speed", "jitter", "size_ms", "density", "freeze"}},
          {"pitch", "PITCH & SPACE", {"pitch", "pitch_jitter", "key_track", "spread", "window", "reverse_prob"}},
      },
      {{"sample", "source", Op::Eq, 0}},
  };

  static const PanelSectionMeta kSamp = {
      {"group", "play_mode", "start", "end", "loop_start", "loop_end", "speed", "reverse"},
      {
          {"main", "PLAYBACK", {"group", "play_mode", "start", "end", "speed", "position", "reverse"}},
          {"loop", "LOOP", {"loop_start", "loop_end", "loop_xfade_ms"}},
      },
      {},
  };

  static const PanelSectionMeta kTape = {
      {"group", "wow", "flutter", "age", "tone", "hiss", "rewind", "key_var"},
      {
          {"char", "TAPE CHAR", {"group", "age", "wow", "flutter", "tone", "saturation", "hiss", "dropout"}},
          {"mech", "MECHANISM", {"tape_length", "start", "key_var", "motor", "attack_ms", "onset_ms", "release_mode", "speed", "position", "rewind"}},
      },
      {},
  };

  static const PanelSectionMeta kImg = {
      {"image", "rows", "mapping", "duration", "position", "spread", "gamma", "threshold"},
      {
          {"pitch", "PITCH & IMAGE", {"image", "rows", "mapping", "scale", "low_hz", "high_hz", "low_note", "base_key", "row_wave"}},
          {"time", "TIME & LOOP", {"duration", "sync", "beats", "time_mode", "start", "end", "loop", "position"}},
          {"tone", "IMAGE TONE", {"spread", "gamma", "threshold", "stereo", "level_curve", "db_range"}},
      },
      {},
  };

  static const PanelSectionMeta kVoice = {
      {"vowel", "shift", "breath", "tense", "jitter", "vib_rate", "vib_depth", "normalize"},
      {
          {"voice", "VOICE", {"vowel", "shift", "breath", "tense", "jitter", "normalize"}},
          {"vib", "VIBRATO & FORMANT", {"vib_rate", "vib_depth", "vib_delay", "f1_trim", "f2_trim", "f3_trim"}},
      },
      {},
  };

  static const PanelSectionMeta kVector = {
      {"x", "y", "spread", "path_rate", "a_wave", "b_wave", "c_wave", "d_wave"},
      {
          {"plane", "PLANE & PATH", {"x", "y", "mix_law", "spread", "path", "path_points", "path_loop", "path_rate", "path_sync"}},
          {"corner_a", "CORNER A", {"a_wave", "a_user", "a_shape", "a_tune", "a_fine", "a_level"}},
          {"corner_b", "CORNER B", {"b_wave", "b_user", "b_shape", "b_tune", "b_fine", "b_level"}},
          {"corner_c", "CORNER C", {"c_wave", "c_user", "c_shape", "c_tune", "c_fine", "c_level"}},
          {"corner_d", "CORNER D", {"d_wave", "d_user", "d_shape", "d_tune", "d_fine", "d_level"}},
          {"points", "PATH POINTS",
           {"p1_x", "p1_y", "p1_time_ms", "p1_beats", "p2_x", "p2_y", "p2_time_ms", "p2_beats",
            "p3_x", "p3_y", "p3_time_ms", "p3_beats", "p4_x", "p4_y", "p4_time_ms", "p4_beats",
            "p5_x", "p5_y", "p5_time_ms", "p5_beats", "p6_x", "p6_y", "p6_time_ms", "p6_beats",
            "p7_x", "p7_y", "p7_time_ms", "p7_beats", "p8_x", "p8_y", "p8_time_ms", "p8_beats"}},
      },
      {
          {"a_user", "a_wave", Op::Eq, 6},
          {"b_user", "b_wave", Op::Eq, 6},
          {"c_user", "c_wave", Op::Eq, 6},
          {"d_user", "d_wave", Op::Eq, 6},
      },
  };

  static const PanelSectionMeta kWest = {
      {"shape", "mod_ratio", "fm", "fold", "symmetry", "lpg_mode", "strike", "decay_ms"},
      {
          {"osc", "COMPLEX OSC", {"shape", "mod_wave", "mod_track", "mod_ratio", "mod_freq", "fm", "am", "tune", "fine"}},
          {"fold", "FOLDER & LPG", {"fold", "symmetry", "stages", "lpg_mode", "strike", "decay_ms", "open"}},
      },
      {
          {"mod_ratio", "mod_track", Op::Eq, 0},
          {"mod_freq", "mod_track", Op::Eq, 1},
      },
  };

  static const PanelSectionMeta kModal = {
      {"material", "structure", "exciter", "hardness", "decay_ms", "damp", "bright", "position"},
      {
          {"body", "RESONATOR", {"material", "structure", "decay_ms", "damp", "bright", "position", "modes", "space"}},
          {"exc", "EXCITER", {"exciter", "hardness", "bow_pressure", "exc_level"}},
      },
      {{"bow_pressure", "exciter", Op::Eq, 2}},
  };

  static const PanelSectionMeta kVocoder = {
      {"source", "bands", "formant", "tilt", "q", "wave", "unison", "freeze"},
      {
          {"mod", "MODULATOR", {"source", "sample", "input_gain", "gate", "gate_auto", "freeze"}},
          {"bands", "FILTER BANK", {"bands", "range_lo", "range_hi", "q", "attack_ms", "release_ms", "formant", "tilt", "unvoiced"}},
          {"car", "CARRIER", {"wave", "user_wave", "shape", "unison", "detune", "noise_mix"}},
      },
      {
          {"sample", "source", Op::Eq, og::vocoder::kSample},
          {"user_wave", "wave", Op::Eq, 4},
          {"detune", "unison", Op::Gte, 2},
      },
  };

  static const PanelSectionMeta kGrand = {
      {"bright", "hammer", "decay", "body"},
      {{"piano", "PIANO", {"bright", "hammer", "decay", "body", "motion", "noise", "width"}}},
      {},
  };

  switch (m) {
    case og::SynthMode::VA: return kVa;
    case og::SynthMode::FM: return kFm;
    case og::SynthMode::Wavetable: return kWt;
    case og::SynthMode::Additive: return kAdd;
    case og::SynthMode::Granular: return kGran;
    case og::SynthMode::Sampler: return kSamp;
    case og::SynthMode::Tape: return kTape;
    case og::SynthMode::ImageSynth: return kImg;
    case og::SynthMode::Voice: return kVoice;
    case og::SynthMode::Vector: return kVector;
    case og::SynthMode::West: return kWest;
    case og::SynthMode::Modal: return kModal;
    case og::SynthMode::Vocoder: return kVocoder;
    case og::SynthMode::Grand: return kGrand;
  }
  return kVa;
}

const PanelSectionMeta& procPanelMeta(og::ProcType t) {
  using Op = PanelVisibilityRule::Op;
  static const PanelSectionMeta kOff = {{}, {}, {}};
  static const PanelSectionMeta kFilter = {
      {"filter_type", "cutoff", "reso", "drive"},
      {{"filter", "FILTER", {"filter_type", "cutoff", "reso", "keytrack", "drive"}}},
      {},
  };
  static const PanelSectionMeta kComb = {
      {"freq", "feedback", "damping", "mix"},
      {{"comb", "COMB", {"freq", "keytrack", "feedback", "damping", "mix"}}},
      {},
  };
  static const PanelSectionMeta kFormant = {
      {"vowel", "shift", "reso", "mix"},
      {{"formant", "FORMANT", {"vowel", "shift", "reso", "mix"}}},
      {},
  };
  static const PanelSectionMeta kRing = {
      {"wave", "ratio", "freq", "mix"},
      {{"ring", "RING", {"wave", "user", "freq_mode", "ratio", "freq", "mix"}}},
      {
          {"user", "wave", Op::Eq, 4},
          {"ratio", "freq_mode", Op::Eq, 0},
          {"freq", "freq_mode", Op::Eq, 1},
      },
  };
  static const PanelSectionMeta kShaper = {
      {"drive", "bias", "mix", "wave"},
      {{"shaper", "SHAPER", {"wave", "drive", "bias", "mix"}}},
      {},
  };
  // v0.99.7: SOURCE first; with SOURCE CURVE the picture's and the time
  // axis' values are hidden (POSITION is SHIFT), with IMAGE the DEPTH.
  static const PanelSectionMeta kImgFlt = {
      {"source", "image", "depth", "mix"},
      {{"imgflt", "IMG FILTER", {"source", "image", "bands", "low_hz", "high_hz", "time_mode", "duration", "beats", "loop", "q", "gamma", "mix", "stereo", "position", "depth"}}},
      {
          {"image", "source", Op::Eq, 0},
          {"time_mode", "source", Op::Eq, 0},
          {"duration", "source", Op::Eq, 0},
          {"beats", "source", Op::Eq, 0},
          {"loop", "source", Op::Eq, 0},
          {"gamma", "source", Op::Eq, 0},
          {"stereo", "source", Op::Eq, 0},
          {"depth", "source", Op::Eq, 1},
      },
  };

  switch (t) {
    case og::ProcType::Off: return kOff;
    case og::ProcType::Filter: return kFilter;
    case og::ProcType::Comb: return kComb;
    case og::ProcType::Formant: return kFormant;
    case og::ProcType::Ring: return kRing;
    case og::ProcType::Shaper: return kShaper;
    case og::ProcType::ImageFilter: return kImgFlt;
  }
  return kOff;
}

// --- Shared PERF (ARP / GLITCH) ParamLayouts --------------------------------

namespace {

const char* const kArpPatternNames[og::kArpPatternCount] = {"UP", "DOWN", "UP/DN", "RANDOM", "ORDER", "STEP"};
const char* const kArpRateNames[og::kArpRateCount] = {"1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32"};
const char* const kLatchModeNames[og::kLatchModeCount] = {"ADD", "CHORD"};
const char* const kOctTrnNames[og::kOctTrnCount] = {"INPUT", "OUTPUT"};
const char* const kStepWrapNames[og::kChordWrapCount] = {"REST", "WRAP", "OCTAVE"};

const og::ParamDesc kArpParams[] = {
    og::labelled(og::pBool("on", 0.0f), "ARP"),
    og::labelled(og::pEnum("pattern", kArpPatternNames, og::kArpPatternCount, 0.0f), "PATTERN"),
    og::labelled(og::pEnum("rate", kArpRateNames, og::kArpRateCount, 3.0f), "RATE"),
    og::labelled(og::pInt("octave", 1.0f, 4.0f, 1.0f), "OCTAVE"),
    og::labelled(og::pInt("gate", 10.0f, 200.0f, 80.0f), "GATE", og::ParamUnit::None, 1.0f, 10.0f),
    og::labelled(og::pInt("swing", 0.0f, 100.0f, 50.0f), "SWING", og::ParamUnit::None, 1.0f, 10.0f),
    og::labelled(og::pBool("latch", 0.0f), "LATCH"),
    og::labelled(og::pEnum("latch_mode", kLatchModeNames, og::kLatchModeCount, 1.0f), "LATCH MODE"),
    og::labelled(og::pBool("clock_sync", 0.0f), "CLK SYNC"),
    og::labelled(og::pEnum("oct_trn", kOctTrnNames, og::kOctTrnCount, 0.0f), "OCT/TRN"),
    og::labelled(og::pBool("midi_out", 0.0f), "MIDI OUT"),
    og::labelled(og::pInt("step_length", 1.0f, 16.0f, 16.0f), "LENGTH"),
    og::labelled(og::pEnum("step_wrap", kStepWrapNames, og::kChordWrapCount, 2.0f), "WRAP"),
};
constexpr og::ArpParamId kArpIds[] = {
    og::ArpParamId::On,        og::ArpParamId::Pattern,   og::ArpParamId::Rate,       og::ArpParamId::Octave,
    og::ArpParamId::Gate,      og::ArpParamId::Swing,     og::ArpParamId::Latch,      og::ArpParamId::LatchMode,
    og::ArpParamId::ClockSync, og::ArpParamId::OctTrnP,   og::ArpParamId::MidiOut,    og::ArpParamId::StepLength,
    og::ArpParamId::StepWrap,
};
constexpr int kArpParamCount = static_cast<int>(sizeof kArpParams / sizeof kArpParams[0]);
const og::ParamLayout kArpLayout = {kArpParams, kArpParamCount, {-1, -1, -1, -1, -1, -1, -1, -1, -1}};

const char* const kGlitchBufferNames[og::kGlitchBufferCount] = {"OFF", "STUTTER", "REVERSE", "GATE", "RANDOM", "TAPE STOP"};
const char* const kGlitchRateNames[og::kGlitchRateCount] = {"1/8", "1/8T", "1/16", "1/16T", "1/32", "1/32T"};
const char* const kGlitchLenNames[og::kGlitchLengthCount] = {"1/32", "1/16", "1/8"};
const char* const kGlitchChaosNames[og::kGlitchChaosCount] = {"OFF", "RATIO", "TIMBRE", "WILD"};
const char* const kGlitchPosNames[og::kGlitchPositionCount] = {"POST", "PRE"};
const char* const kGlitchArpNames[og::kArpGlitchCount] = {"OFF", "RATCHET", "OCTAVE", "REVERSE", "REST", "RANDOM"};

const og::ParamDesc kGlitchParams[] = {
    og::labelled(og::pBool("on", 0.0f), "ALWAYS"),
    og::labelled(og::pEnum("buffer", kGlitchBufferNames, og::kGlitchBufferCount, 4.0f), "TYPE"),
    og::labelled(og::pInt("amount", 0.0f, 100.0f, 50.0f), "AMOUNT", og::ParamUnit::None, 1.0f, 10.0f),
    og::labelled(og::pEnum("rate", kGlitchRateNames, og::kGlitchRateCount, 2.0f), "RATE"),
    og::labelled(og::pEnum("length", kGlitchLenNames, og::kGlitchLengthCount, 1.0f), "LENGTH"),
    og::labelled(og::pEnum("chaos", kGlitchChaosNames, og::kGlitchChaosCount, 1.0f), "CHAOS"),
    og::labelled(og::pEnum("position", kGlitchPosNames, og::kGlitchPositionCount, 0.0f), "POSITION"),
    og::labelled(og::pInt("prob", 0.0f, 100.0f, 25.0f), "PROB", og::ParamUnit::None, 1.0f, 10.0f),
    og::labelled(og::pInt("hold_prob", 0.0f, 100.0f, 100.0f), "HOLD %", og::ParamUnit::None, 1.0f, 10.0f),
    og::labelled(og::pEnum("arp", kGlitchArpNames, og::kArpGlitchCount, 0.0f), "ARP GLITCH"),
};
constexpr og::GlitchParamId kGlitchIds[] = {
    og::GlitchParamId::On,     og::GlitchParamId::Buffer,   og::GlitchParamId::Amount, og::GlitchParamId::Rate,
    og::GlitchParamId::Length, og::GlitchParamId::Chaos,    og::GlitchParamId::Position, og::GlitchParamId::Prob,
    og::GlitchParamId::HoldProb, og::GlitchParamId::Arp,
};
constexpr int kGlitchParamCount = static_cast<int>(sizeof kGlitchParams / sizeof kGlitchParams[0]);
const og::ParamLayout kGlitchLayout = {kGlitchParams, kGlitchParamCount, {-1, -1, -1, -1, -1, -1, -1, -1, -1}};

}  // namespace

const og::ParamLayout& arpParamLayout() { return kArpLayout; }

og::ArpParamId arpParamIdAt(int index) {
  if (index < 0 || index >= kArpParamCount) return og::ArpParamId::On;
  return kArpIds[index];
}

float arpParamValue(const og::ArpSettings& arp, const og::StepPattern& step, int index) {
  if (index < 0 || index >= kArpParamCount) return 0.0f;
  switch (kArpIds[index]) {
    case og::ArpParamId::On: return arp.on ? 1.0f : 0.0f;
    case og::ArpParamId::Pattern: return static_cast<float>(arp.pattern);
    case og::ArpParamId::Rate: return static_cast<float>(arp.rate);
    case og::ArpParamId::Octave: return static_cast<float>(arp.octave);
    case og::ArpParamId::Gate: return static_cast<float>(arp.gate);
    case og::ArpParamId::Swing: return static_cast<float>(arp.swing);
    case og::ArpParamId::Latch: return arp.latch ? 1.0f : 0.0f;
    case og::ArpParamId::LatchMode: return static_cast<float>(arp.latchMode);
    case og::ArpParamId::ClockSync: return arp.clockSync ? 1.0f : 0.0f;
    case og::ArpParamId::OctTrnP: return static_cast<float>(arp.octTrn);
    case og::ArpParamId::MidiOut: return arp.midiOut ? 1.0f : 0.0f;
    case og::ArpParamId::StepLength: return static_cast<float>(step.length);
    case og::ArpParamId::StepWrap: return static_cast<float>(step.wrap);
  }
  return 0.0f;
}

const og::ParamLayout& glitchParamLayout() { return kGlitchLayout; }

og::GlitchParamId glitchParamIdAt(int index) {
  if (index < 0 || index >= kGlitchParamCount) return og::GlitchParamId::On;
  return kGlitchIds[index];
}

float glitchParamValue(const og::GlitchSettings& glitch, int index) {
  if (index < 0 || index >= kGlitchParamCount) return 0.0f;
  switch (kGlitchIds[index]) {
    case og::GlitchParamId::On: return glitch.on ? 1.0f : 0.0f;
    case og::GlitchParamId::Buffer: return static_cast<float>(glitch.buffer);
    case og::GlitchParamId::Amount: return static_cast<float>(glitch.amount);
    case og::GlitchParamId::Rate: return static_cast<float>(glitch.rate);
    case og::GlitchParamId::Length: return static_cast<float>(glitch.length);
    case og::GlitchParamId::Chaos: return static_cast<float>(glitch.chaos);
    case og::GlitchParamId::Position: return static_cast<float>(glitch.position);
    case og::GlitchParamId::Prob: return static_cast<float>(glitch.prob);
    case og::GlitchParamId::HoldProb: return static_cast<float>(glitch.holdProb);
    case og::GlitchParamId::Arp: return static_cast<float>(glitch.arp);
  }
  return 0.0f;
}

}  // namespace og::ui
