// og_zero --frame-log FILE (v0.99.38): the first 30 s of frames, one line
// each: when the frame began and what took its time. Kept in memory, written
// when the program ends, so that the card does not disturb what is measured.
#pragma once

#include <cstdio>
#include <string>
#include <vector>

#include "session.h"

namespace og::zero {

class FrameLog {
 public:
  struct Frame {
    double at = 0.0;  // ms from the program's start
    double before = 0.0, draw = 0.0, send = 0.0, after = 0.0;  // ms
    platform::Session::FrameParts parts;
  };
  // Keep the frames, and the marks (ms from the program's start).
  void open(const std::string& path) {
    path_ = path;
    frames_.reserve(kMax);
  }
  bool taking() const { return !path_.empty() && frames_.size() < kMax; }
  void frame(const Frame& f) {
    if (taking()) frames_.push_back(f);
  }
  void mark(const std::string& what, double ms) {
    char b[160];
    std::snprintf(b, sizeof b, "# %9.1f %s\n", ms, what.c_str());
    if (!path_.empty()) marks_ += b;
  }
  bool write() const {
    if (path_.empty()) return true;
    std::FILE* f = std::fopen(path_.c_str(), "w");
    if (!f) return false;
    std::fputs(marks_.c_str(), f);
    std::fputs("# ms: at (from the program's start), logo (the start screen's own time in s, -1: none), before the draw (keys,\n"
               "# MIDI, sockets), web, app (the app's screen), wait (for the logo's tables), art (the start screen), send, after\n"
               "n at logo before web app wait art send after\n", f);
    for (size_t i = 0; i < frames_.size(); ++i) {
      const Frame& r = frames_[i];
      std::fprintf(f, "%zu %.1f %.3f %.1f %.1f %.1f %.1f %.1f %.1f %.1f\n", i, r.at, r.parts.logoSec, r.before, r.parts.web, r.parts.app,
                   r.parts.wait, r.parts.art, r.send, r.after);
    }
    return std::fclose(f) == 0;
  }

 private:
  static constexpr size_t kMax = 900;
  std::string path_, marks_;
  std::vector<Frame> frames_;
};

}  // namespace og::zero
