#include "offline_render.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace og {

bool renderOffline(const Patch& patch, const Score& score, const RenderOptions& opt,
                   RenderResult& out, std::string& error, const std::vector<Patch>& changes) {
  if (changes.size() != score.patchChanges.size()) {
    error = "patch change list does not match the score";
    return false;
  }
  if (opt.sampleRate < 8000.0 || opt.sampleRate > 192000.0) {
    error = "unsupported sample rate";
    return false;
  }
  if (opt.blockSize < 1 || opt.blockSize > 8192) {
    error = "block size must be 1..8192";
    return false;
  }
  auto engine = std::make_unique<Engine>();
  engine->setRingSamples16(!opt.ringFloat);  // v0.99.10
  engine->prepare(opt.sampleRate, opt.blockSize);
  if (!opt.input.empty()) engine->setLiveInput(true);  // v0.99.10
  if (!engine->setPatch(patch, opt.loader)) {
    error = "patch hand-over failed";
    return false;
  }
  engine->setPerformSettings(opt.perform);
  engine->setSpeakerOutput(opt.speaker);  // v0.98.3.1
  engine->setSpeakerEq(opt.speakerEq);
  engine->setSpeakerGainDb(opt.speakerGainDb);
  engine->setClickOutput(opt.click);  // v0.98.9.2
  engine->postEvent(Event::make(EventType::Tempo, static_cast<float>(score.tempo)));
  for (const auto& se : score.events) {
    if (se.event.type == EventType::LooperCmd || se.event.type == EventType::LooperSet) {
      engine->ensureLooper();  // allocate off the audio loop only when used
      break;
    }
  }

  const double sr = opt.sampleRate;
  const int64_t maxFrames = static_cast<int64_t>(std::floor(opt.maxLength * sr));
  const int64_t lastEvent = static_cast<int64_t>(std::llround(score.lastEventTime() * sr));
  int64_t endFrame;
  if (score.endTime >= 0.0) {
    endFrame = static_cast<int64_t>(std::llround(score.endTime * sr));
  } else {
    endFrame = lastEvent + static_cast<int64_t>(std::llround(opt.tail * sr));
  }
  endFrame = std::min(endFrame, maxFrames);
  const bool autoEnd = score.endTime < 0.0;
  // After the voices stop: limiter latency + 20 ms of silence.
  const int64_t settle = engine->latency() + static_cast<int64_t>(0.02 * sr);

  out.left.clear();
  out.right.clear();
  out.left.reserve(static_cast<size_t>(std::max<int64_t>(endFrame, 0)));
  out.right.reserve(static_cast<size_t>(std::max<int64_t>(endFrame, 0)));
  std::vector<float> l(static_cast<size_t>(opt.blockSize)), r(static_cast<size_t>(opt.blockSize));

  std::vector<float> inBuf;
  size_t next = 0;
  size_t nextPatch = 0;
  int64_t pos = 0;
  int64_t silentSince = -1;
  while (pos < endFrame) {
    int n = static_cast<int>(std::min<int64_t>(opt.blockSize, endFrame - pos));
    // Patch changes: applied at the start of the block that begins at
    // their time (blocks are shortened to land on it).
    while (nextPatch < changes.size()) {
      const int64_t f = static_cast<int64_t>(std::llround(score.patchChanges[nextPatch].time * sr));
      if (f > pos) {
        if (f < pos + n) n = static_cast<int>(f - pos);
        break;
      }
      if (score.patchChanges[nextPatch].morphMs > 0.0) {
        // v0.97.1.4: a patch morph (prepared here, handed over with its time).
        auto* pp = new PreparedPatch();
        preparePatch(changes[nextPatch], *pp, opt.loader, sr);
        pp->morphMs = static_cast<float>(score.patchChanges[nextPatch].morphMs);
        engine->setPrepared(pp);
      } else {
        engine->setPatch(changes[nextPatch], opt.loader);
      }
      ++nextPatch;
    }
    // Queue the events of this block; if the queue is full, shorten the
    // block so the rest goes into the next one.
    while (next < score.events.size()) {
      const int64_t f = static_cast<int64_t>(std::llround(score.events[next].time * sr));
      if (f >= pos + n) break;
      Event e = score.events[next].event;
      e.frame = static_cast<uint32_t>(std::max<int64_t>(0, f - pos));
      if (!engine->postEvent(e)) {
        n = std::max<int>(1, static_cast<int>(e.frame));
        break;
      }
      ++next;
    }
    const float* in = nullptr;
    if (static_cast<size_t>(pos + n) <= opt.input.size()) {
      in = opt.input.data() + pos;
    } else if (static_cast<size_t>(pos) < opt.input.size()) {
      // Last partial block of the input: pad with silence.
      inBuf.assign(static_cast<size_t>(n), 0.0f);
      std::copy(opt.input.begin() + pos, opt.input.end(), inBuf.begin());
      in = inBuf.data();
    }
    engine->process(l.data(), r.data(), n, in);
    // v0.98.8.6: sample levels a voice asked for are made at once (the device
    // makes them on a worker thread within a few frames).
    if (const PreparedPatch* cur = engine->currentPatch()) buildAskedLevels(*cur);
    out.left.insert(out.left.end(), l.begin(), l.begin() + n);
    out.right.insert(out.right.end(), r.begin(), r.begin() + n);
    pos += n;

    engine->collectGarbage();
    if (autoEnd && pos >= lastEvent && next >= score.events.size() &&
        nextPatch >= changes.size()) {
      if (engine->activeVoices() == 0 && !engine->patchChangePending() && !engine->performBusy()) {
        if (silentSince < 0) silentSince = pos;
        if (pos - silentSince >= settle) break;
      } else {
        silentSince = -1;
      }
    }
  }
  out.stats = engine->stats();
  out.stoppedAt = static_cast<double>(pos) / sr;
  out.truncated = pos >= maxFrames && engine->activeVoices() > 0;
  return true;
}

}  // namespace og
