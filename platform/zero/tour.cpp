#include "tour.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>

#include "config.h"
#include "system.h"

namespace og::zero {

namespace {

std::string fmt(const char* f, ...) {
  char buf[512];
  va_list ap;
  va_start(ap, f);
  std::vsnprintf(buf, sizeof buf, f, ap);
  va_end(ap);
  return buf;
}

const int kChord[] = {48, 55, 60, 64};
const char* const kViews[] = {"Scope", "Stereo", "Spectrum", "Spectrogram"};

}  // namespace

Perf::Perf() { take(); }

void Perf::frame(bool drew, double drawMs, bool presented, double presentMs, int dirtyPixels) {
  ++loops_;
  const double now = monotonicSeconds();
  if (frameAt_ > 0.0) gapMax_ = std::max(gapMax_, 1000.0 * (now - frameAt_));
  frameAt_ = now;
  if (drew) {
    ++draws_;
    drawSum_ += drawMs;
    drawMax_ = std::max(drawMax_, drawMs);
  }
  if (presented) {
    ++presents_;
    presentSum_ += presentMs;
    presentMax_ = std::max(presentMax_, presentMs);
    dirty_ += dirtyPixels;
  }
}

PerfSnapshot Perf::take() {
  PerfSnapshot p;
  const double wall = monotonicSeconds(), cpu = threadCpuSeconds(), proc = processCpuSeconds();
  p.seconds = wall - wall0_;
  if (p.seconds > 0.0) {
    p.loopsPerSec = loops_ / p.seconds;
    p.drawsPerSec = draws_ / p.seconds;
    p.presentsPerSec = presents_ / p.seconds;
    p.uiCpuPercent = 100.0 * (cpu - cpu0_) / p.seconds;
    p.processCpuPercent = 100.0 * (proc - proc0_) / p.seconds;
  }
  p.drawMeanMs = draws_ ? drawSum_ / draws_ : 0.0;
  p.drawMaxMs = drawMax_;
  p.presentMeanMs = presents_ ? presentSum_ / presents_ : 0.0;
  p.presentMaxMs = presentMax_;
  p.dirtyPercent = presents_ ? 100.0 * dirty_ / presents_ / (og::ui::kScreenW * og::ui::kScreenH) : 0.0;
  p.gapMaxMs = gapMax_;
  gapMax_ = 0.0;
  loops_ = draws_ = presents_ = 0;
  drawSum_ = drawMax_ = presentSum_ = presentMax_ = dirty_ = 0.0;
  wall0_ = wall;
  cpu0_ = cpu;
  proc0_ = proc;
  return p;
}

Tour::Tour(platform::Session& session, Perf& perf, const std::string& displayName, bool partialUpdates, double screenSeconds,
           bool screens, bool patches)
    : s_(session), perf_(perf) {
  const double periodMs = 1000.0 * s_.period() / s_.options().sampleRate;
  head_ = fmt("# og_zero --tour\n\n- %s v%s\n- display: %s, %s\n- audio: %s, %d Hz, period %d frames (%.2f ms)\n- %d patches\n",
              og::config::kProductName, og::config::kVersion, displayName.c_str(),
              partialUpdates ? "only the changed rectangle is sent" : "the whole screen is sent every time",
              s_.audio() ? s_.audio()->describe().c_str() : "off", s_.options().sampleRate, s_.period(), periodMs, s_.synth().patchCount());
  screens_ =
      "\n## Screens\n\nA chord of 4 notes is held. \"sent / s\" is the frame rate seen on the panel; a screen that does\n"
      "not change is not drawn again, so a low number there is not a slow screen. \"could do\" is\n"
      "1000 / (draw + send): the rate this screen reaches when every frame changes.\n\n"
      "| screen | drawn / s | sent / s | draw ms (mean / max) | send ms (mean / max) | part of the screen sent | could do / s | UI thread | program |\n"
      "|---|---|---|---|---|---|---|---|---|\n";
  patches_ = fmt("\n## Patches\n\nEvery patch of the folder in order (key 0), a chord of 4 notes held. Block = one process() call of\n"
                 "%d frames (%.0f us of time). \"note on\": the 0.3 s after the chord starts. \"switch\": from the key press\n"
                 "to 0.5 s after the next patch plays, the chord still held. \"late\": calls longer than their period.\n"
                 "\"xruns\": times the output ran dry (v0.98.1; note on + steady / switch). \"peak\": the largest sample the\n"
                 "engine handed over during note on + steady (0 dBFS = full scale).\n\n"
                 "| patch | steady block us (mean / max) | of the period (mean / max) | note on max us | switch to the next: load ms | switch max us | late | xruns | peak dBFS | RSS MB |\n"
                 "|---|---|---|---|---|---|---|---|---|---|\n",
                 s_.period(), periodMs * 1000.0);
  build(screenSeconds, screens, patches);
  if (!screens) screens_.clear();
  if (!patches) patches_.clear();
}

void Tour::build(double screenSeconds, bool screens, bool patches) {
  using og::ui::Key;
  auto run = [&](std::function<void()> f) { steps_.push_back({std::move(f), 0.0, nullptr}); };
  auto wait = [&](double ms) { steps_.push_back({nullptr, ms, nullptr}); };
  auto tap = [&](Key k) {
    run([this, k] { s_.input().keyDown(k, now_, s_.actions()); });
    wait(70.0);
    run([this, k] { s_.input().keyUp(k, now_, s_.actions()); });
    wait(70.0);
  };
  auto chordOn = [this] {
    for (int n : kChord) s_.synth().noteOn(n, 0.8f);
  };
  auto chordOff = [this] {
    for (int n : kChord) s_.synth().noteOff(n);
  };
  auto takeAudio = [this](const char* where) {
    platform::BlockTimes t;
    if (s_.audio()) t = s_.audio()->takeBlockTimes();
    lateBlocks_ += t.late;
    if (s_.audio()) {  // v0.98.1
      const uint32_t x = s_.audio()->xruns();
      segXruns_ = x - xrunsSeen_;
      xrunsSeen_ = x;
      segPeak_ = s_.audio()->takePeak();
      peakAll_ = std::max(peakAll_, segPeak_);
    }
    if (t.maxUs > worstBlockUs_) {
      worstBlockUs_ = t.maxUs;
      worstBlockAt_ = patchName_ + ", " + where;
    }
    return t;
  };
  // `name` is read when the measurement ends (the tab may not be the one planned).
  auto measure = [&](std::function<std::string()> name) {
    wait(400.0);
    run([this] { perf_.take(); });
    wait(screenSeconds * 1000.0);
    run([this, name] {
      const PerfSnapshot p = perf_.take();
      const double per = p.drawMeanMs + p.presentMeanMs;
      screens_ += fmt("| %s | %.1f | %.1f | %.1f / %.1f | %.1f / %.1f | %.0f %% | %.0f | %.0f %% | %.0f %% |\n", name().c_str(),
                      p.drawsPerSec, p.presentsPerSec, p.drawMeanMs, p.drawMaxMs, p.presentMeanMs, p.presentMaxMs,
                      p.dirtyPercent, per > 0.0 ? 1000.0 / per : 0.0, p.uiCpuPercent, p.processCpuPercent);
    });
  };

  // --- every screen ---
  if (screens) {
  run(chordOn);
  for (int v = 0; v < 4; ++v) {
    measure([this] { return std::string("PLAY, view ") + kViews[std::clamp(s_.app().play().view, 0, 3)]; });
    tap(Key::K4);  // VIEW
  }
  for (int t = 1; t < og::ui::kTabCount; ++t) {
    tap(Key::Tab);
    measure([this] { return std::string(og::ui::tabLabel(s_.app().tab())) + " (list)"; });
    tap(Key::Enter);
    measure([this] { return std::string(og::ui::tabLabel(s_.app().tab())) + " (after Enter)"; });
    tap(Key::Esc);
  }
  tap(Key::Tab);  // back to PLAY
  run(chordOff);
  wait(600.0);
  }

  // --- every patch ---
  const int count = patches ? s_.synth().patchCount() : 0;
  for (int i = 0; i < count; ++i) {
    run([this, takeAudio, chordOn] {
      patchName_ = s_.synth().patchName();
      takeAudio("rest");
      chordOn();
    });
    wait(300.0);
    run([this, takeAudio] {
      noteOn_ = takeAudio("note on");
      rowXruns_ = segXruns_;
      rowPeak_ = segPeak_;
    });
    wait(2500.0);
    run([this, takeAudio] {
      steady_ = takeAudio("steady");
      rowXruns_ += segXruns_;
      rowPeak_ = std::max(rowPeak_, segPeak_);
      rss_ = readMemory().rssMb;
      loadStart_ = now_;
    });
    if (count > 1) {
      const int from = i;
      tap(Key::K0);  // the next patch, the chord still held
      steps_.push_back({nullptr, 100.0, [this, from] { return !s_.synth().loading() && s_.synth().patchIndex() != from; }});
    }
    run([this] { loadStart_ = now_ - loadStart_ - 240.0; });  // minus the key tap and the settle time
    wait(500.0);
    run([this, takeAudio, chordOff] {
      switch_ = takeAudio("switch");
      chordOff();
      const double periodUs = 1e6 * s_.period() / s_.options().sampleRate;
      const Memory m = readMemory();
      peakRss_ = m.peakMb;
      const double peakDb = rowPeak_ > 0.0f ? 20.0 * std::log10(static_cast<double>(rowPeak_)) : -999.0;
      patches_ += fmt("| %s | %.0f / %.0f | %.0f %% / %.0f %% | %.0f | %.0f | %.0f | %u | %u / %u | %.1f | %.1f |\n", patchName_.c_str(),
                      steady_.meanUs, steady_.maxUs, 100.0 * steady_.meanUs / periodUs, 100.0 * steady_.maxUs / periodUs, noteOn_.maxUs,
                      std::max(0.0, loadStart_), switch_.maxUs, steady_.late + noteOn_.late + switch_.late, rowXruns_, segXruns_, peakDb, rss_);
    });
    wait(500.0);
  }
  run([this] {
    const double periodUs = 1e6 * s_.period() / s_.options().sampleRate;
    const Memory m = readMemory();
    tail_ = fmt("\n## Totals\n\n- Memory: RSS %.1f MB at the end, %.1f MB at its highest.\n"
                "- Worst process() call of the whole tour: %.0f us = %.0f %% of the period (%s).\n"
                "- Calls longer than their period: %u.\n- Output underruns (xruns) of the whole tour: %u.\n"
                "- Highest sample of the whole tour: %.1f dBFS.\n- CPU temperature at the end: %.1f C, clock %d MHz.\n- Ended on the tab %s.\n",
                m.rssMb, m.peakMb, worstBlockUs_, 100.0 * worstBlockUs_ / periodUs, worstBlockAt_.c_str(), lateBlocks_,
                s_.audio() ? s_.audio()->xruns() : 0u, peakAll_ > 0.0f ? 20.0 * std::log10(static_cast<double>(peakAll_)) : -999.0,
                cpuTemperature(), cpuMHz(), og::ui::tabLabel(s_.app().tab()));
  });
}

bool Tour::step(double ms) {
  now_ = ms;
  while (at_ < steps_.size()) {
    Step& st = steps_[at_];
    if (!ran_) {
      if (st.run) st.run();
      ran_ = true;
      stepStart_ = ms;
    }
    if (ms - stepStart_ < st.waitMs) return true;
    if (st.until && !st.until() && ms - stepStart_ < st.waitMs + 60000.0) return true;
    ++at_;
    ran_ = false;
  }
  return false;
}

std::string Tour::report() const { return head_ + screens_ + patches_ + tail_; }

}  // namespace og::zero
