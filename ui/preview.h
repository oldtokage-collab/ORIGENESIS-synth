// v0.98.8.1: playing a material file once through the engine (the file
// preview of SMP > FILES, the take, the "choose material" picker). The
// samples stay alive until the engine says it is done with them
// (Engine::previewDone). UI thread.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "core/engine.h"
#include "wav.h"

namespace og::ui {

class FilePreview {
 public:
  explicit FilePreview(og::Engine* engine) : e_(engine) {}
  ~FilePreview() { stop(); }
  FilePreview(const FilePreview&) = delete;
  FilePreview& operator=(const FilePreview&) = delete;

  // Plays `d` from the start (what played before stops); `what` names it.
  void play(const std::shared_ptr<og::WavData>& d, const std::string& what);
  // v0.98.8.2: any samples kept alive by `owner` (EDIT plays S..E of its
  // sound without a copy); `right` null: mono; `rate`: the samples' rate.
  void play(std::shared_ptr<const void> owner, const float* left, const float* right, int64_t frames, double rate,
            const std::string& what);
  void stop();
  bool playing(const std::string& what) const { return id_ != 0 && what_ == what; }
  bool playing() const { return id_ != 0; }
  const std::string& what() const { return what_; }
  // The position in the file's frames (0 .. its length).
  int64_t position() const { return e_ ? e_->previewPosition() : 0; }
  // Once per frame: frees the clips the engine is done with; true when the
  // one playing ended.
  bool update();

 private:
  struct Clip {
    std::shared_ptr<const void> data;
    uint32_t id = 0;
  };
  og::Engine* e_;
  std::vector<Clip> clips_;
  uint32_t next_ = 0, id_ = 0;
  std::string what_;
  bool stopAgain_ = false;  // v0.98.8.5.1 (review #5): the stop did not reach the engine (its queue was full)
};

}  // namespace og::ui
