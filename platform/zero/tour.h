// Measurements on the device (v0.98.0): the frame times collected by the
// main loop, and a "tour" that drives the program by itself (og_zero --tour):
// every tab and view for a few seconds, then every patch of the folder in
// order with a chord held, and writes a Markdown report: frames per second
// and CPU per screen; memory, the worst process() call and load time per patch.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "session.h"

namespace og::zero {

// What the main loop adds up between two take() calls.
struct PerfSnapshot {
  double seconds = 0.0;
  double loopsPerSec = 0.0;     // frames of the loop
  double drawsPerSec = 0.0;     // frames the app drew again
  double presentsPerSec = 0.0;  // frames sent to the panel
  double gapMaxMs = 0.0;        // v0.99.29: the longest time from one frame of the loop to the next (a stutter)
  double drawMeanMs = 0.0, drawMaxMs = 0.0;
  double presentMeanMs = 0.0, presentMaxMs = 0.0;
  double dirtyPercent = 0.0;    // mean share of the screen sent per present
  double uiCpuPercent = 0.0;    // the UI thread, of one core
  double processCpuPercent = 0.0;  // every thread of the program, of one core
};

class Perf {
 public:
  Perf();
  void frame(bool drew, double drawMs, bool presented, double presentMs, int dirtyPixels);
  PerfSnapshot take();

 private:
  int loops_ = 0, draws_ = 0, presents_ = 0;
  double drawSum_ = 0.0, drawMax_ = 0.0, presentSum_ = 0.0, presentMax_ = 0.0, dirty_ = 0.0;
  double wall0_ = 0.0, cpu0_ = 0.0, proc0_ = 0.0;
  double frameAt_ = 0.0, gapMax_ = 0.0;
};

class Tour {
 public:
  // `screenSeconds`: how long every screen is measured.
  Tour(platform::Session& session, Perf& perf, const std::string& displayName, bool partialUpdates, double screenSeconds,
       bool screens = true, bool patches = true);
  // Once per frame, before the keys are handled. False when the tour is over.
  bool step(double ms);
  // The Markdown report (complete after the last step).
  std::string report() const;

 private:
  struct Step {
    std::function<void()> run;     // once, when the step is reached
    double waitMs = 0.0;           // then at least this long
    std::function<bool()> until;   // then until this is true (60 s at most)
  };
  void build(double screenSeconds, bool screens, bool patches);

  platform::Session& s_;
  Perf& perf_;
  std::vector<Step> steps_;
  size_t at_ = 0;
  bool ran_ = false;
  double stepStart_ = 0.0, now_ = 0.0;
  std::string head_, screens_, patches_, tail_;
  // per-patch scratch
  double loadStart_ = 0.0;
  platform::BlockTimes steady_, noteOn_, switch_;
  double rss_ = 0.0;
  std::string patchName_;
  double peakRss_ = 0.0, worstBlockUs_ = 0.0;
  std::string worstBlockAt_;
  uint32_t lateBlocks_ = 0;
  // v0.98.1: underruns and the peak, per segment, per patch row, in all.
  uint32_t xrunsSeen_ = 0, segXruns_ = 0, rowXruns_ = 0;
  float segPeak_ = 0.0f, rowPeak_ = 0.0f, peakAll_ = 0.0f;
};

}  // namespace og::zero
