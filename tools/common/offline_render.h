// Offline rendering: patch + score -> stereo float buffers.
#pragma once

#include <string>
#include <vector>

#include "core/engine.h"
#include "core/patch.h"
#include "score.h"

namespace og {

struct RenderOptions {
  double sampleRate = 48000.0;
  int blockSize = 128;       // frames per process() call
  double tail = 3.0;         // max seconds rendered after the last event
  double maxLength = 10.0;   // hard cap (SPEC 17: one file <= 10 s)
  PerformSettings perform;   // bend range / portamento (settings, not patch)
  ResourceLoader* loader = nullptr;  // samples / tables / images (nullptr = built-ins only)
  std::vector<float> input;  // live (microphone) input, mono at sampleRate; may be empty
  // v0.98.3.1: the device's speaker path (Engine::setSpeakerOutput): mono,
  // the speaker gain, the SPEAKER EQ, its own limiter.
  bool speaker = false;
  bool speakerEq = false;
  float speakerGainDb = static_cast<float>(config::kSpeakerGainDb);
  // v0.98.9.2: include the looper's monitor-only metronome click (--click).
  bool click = false;
  // v0.99.10: GLITCH / Tape Stop / live input recordings in float (the form
  // before v0.99.10) instead of 16-bit (--ring-float; to compare).
  bool ringFloat = false;
};

struct RenderResult {
  std::vector<float> left, right;
  EngineStats stats;
  bool truncated = false;     // stopped by maxLength while still sounding
  double stoppedAt = 0.0;     // seconds
};

// Renders until the score's end time, or until every voice has finished
// after the last event (plus the limiter latency), limited by tail and
// maxLength.
// `changes[i]` is the patch for score.patchChanges[i] (same order).
bool renderOffline(const Patch& patch, const Score& score, const RenderOptions& opt,
                   RenderResult& out, std::string& error,
                   const std::vector<Patch>& changes = {});

}  // namespace og
