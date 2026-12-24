#include "preview.h"

#include <algorithm>

namespace og::ui {

namespace {
uint32_t nextId = 0;  // one counter for every FilePreview: the engine has one clip
}

void FilePreview::play(const std::shared_ptr<og::WavData>& d, const std::string& what) {
  if (!d || d->samples.empty()) return;
  play(d, d->samples[0].data(), d->samples.size() > 1 ? d->samples[1].data() : nullptr,
       static_cast<int64_t>(d->samples[0].size()), d->sampleRate, what);
}

void FilePreview::play(std::shared_ptr<const void> owner, const float* left, const float* right, int64_t frames, double rate,
                       const std::string& what) {
  if (!e_ || !left || frames < 2) return;
  og::PreviewClip c;
  c.left = left;
  c.right = right;
  c.frames = frames;
  c.step = rate > 0.0 ? rate / e_->sampleRate() : 1.0;
  c.id = ++nextId;
  if (!e_->setPreview(c)) return;
  clips_.push_back(Clip{std::move(owner), c.id});
  id_ = c.id;
  what_ = what;
}

void FilePreview::stop() {
  if (!e_ || id_ == 0) return;
  og::PreviewClip c;
  c.id = ++nextId;
  stopAgain_ = !e_->setPreview(c);  // sent again by update() (the clip's samples are kept meanwhile)
  id_ = 0;
  what_.clear();
}

bool FilePreview::update() {
  if (!e_) return false;
  if (stopAgain_) {
    og::PreviewClip c;
    c.id = ++nextId;
    stopAgain_ = !e_->setPreview(c);
  }
  const uint32_t done = e_->previewDone();
  bool ended = false;
  if (id_ != 0 && static_cast<int32_t>(done - id_) >= 0) {
    id_ = 0;
    what_.clear();
    ended = true;
  }
  const uint32_t now = e_->previewPlaying();
  clips_.erase(std::remove_if(clips_.begin(), clips_.end(),
                              [done, now](const Clip& c) { return static_cast<int32_t>(done - c.id) >= 0 && c.id != now; }),
               clips_.end());
  return ended;
}

}  // namespace og::ui
