#include "env_graph.h"

#include <algorithm>
#include <cstdio>
#include <vector>

#include "mod/envelope.h"

namespace og::ui {

void envelopeLayout(const og::EnvelopeDef& env, const og::MasterAdsr& adsr, double tempo, float* timeMs, float* level) {
  float total = 0.0f;
  for (int i = 0; i < std::max(1, env.numPoints); ++i) {
    if (i > 0) total += og::envPointTimeMs(env, i, 1.0f, tempo, adsr);
    timeMs[i] = total;
    level[i] = og::envPointLevel(env, i, 1.0f, adsr);
  }
}

void drawEnvelopeGraph(Canvas& c, Fonts& fonts, const EnvGraph& g, const Rect& r) {
  if (!g.env || !g.adsr) return;
  const og::EnvelopeDef& env = *g.env;
  const theme::Accent& ac = g.accent;
  const int n = std::max(1, env.numPoints);
  float t[og::config::kMaxEnvPoints], lv[og::config::kMaxEnvPoints];
  envelopeLayout(env, *g.adsr, g.tempo, t, lv);
  const float total = t[n - 1];
  const Rect w{r.x + 4, r.y + 10, r.w - 8, r.h - 13};
  const float span = std::max(total, 1.0f);
  const float lo = env.bipolar ? -1.0f : 0.0f;
  auto xOf = [&](float ms) { return static_cast<float>(w.x) + ms / span * static_cast<float>(w.w - 1); };
  auto yOf = [&](float l) {
    return static_cast<float>(w.bottom() - 1) - (std::clamp(l, lo, 1.0f) - lo) / (1.0f - lo) * static_cast<float>(w.h - 1);
  };
  c.hline(w.x, w.right() - 1, static_cast<int>(yOf(0.0f)), ac.line);
  if (env.loopMode != og::LoopMode::Off && env.loopEnd > env.loopStart && env.loopEnd < n) {
    const int x0 = static_cast<int>(xOf(t[env.loopStart])), x1 = static_cast<int>(xOf(t[env.loopEnd]));
    c.fillRect({x0, w.y, std::max(1, x1 - x0), w.h}, theme::arp, 0.08f);
    for (int y = w.y; y < w.bottom(); y += 3) {  // the mockup: dashed orange edges, "LOOP"
      c.blend(x0, y, theme::arp);
      c.blend(x1, y, theme::arp);
    }
    fonts.draw(c, Face::Mono, theme::kTiny, x0 + 2, w.y + 7, "LOOP", theme::arp);
  }
  if (env.sustainPoint >= 0 && env.sustainPoint < n) {
    const int x = static_cast<int>(xOf(t[env.sustainPoint]));
    for (int y = w.y; y < w.bottom(); y += 3) c.blend(x, y, theme::chC);  // blue, "SUS"
    fonts.draw(c, Face::Mono, theme::kTiny, x + 2, w.bottom() - 2, "SUS", theme::chC);
  }
  // The curve, segment by segment (Slope / Quadratic / Step as the runner).
  float px = xOf(0.0f), py = yOf(lv[0]);
  for (int i = 1; i < n; ++i) {
    const og::EnvPoint& pt = env.points[static_cast<size_t>(i)];
    const float a = lv[i - 1], b = lv[i];
    const float x0 = xOf(t[i - 1]), x1 = xOf(t[i]);
    const int steps = std::max(1, static_cast<int>(x1 - x0));
    for (int k = 1; k <= steps; ++k) {
      const float u = static_cast<float>(k) / static_cast<float>(steps);
      float shape;
      if (pt.curve == og::CurveType::Step) shape = 1.0f;
      else if (pt.curve == og::CurveType::Quadratic) shape = 1.0f - (1.0f - u) * (1.0f - u);
      else shape = og::envCurve(u, pt.slope);
      const float x = x0 + (x1 - x0) * u, y = yOf(a + (b - a) * shape);
      c.line(px, py, x, y, ac.light, 0.22f, 3.0f);
      c.line(px, py, x, y, ac.light);
      px = x;
      py = y;
    }
  }
  for (int i = 0; i < n; ++i) {
    const int x = static_cast<int>(xOf(t[i])), y = static_cast<int>(yOf(lv[i]));
    if (i == g.selected) {
      c.glow({x - 2, y - 2, 5, 5}, 1, ac.main, 2, 0.5f);
      c.strokeRound({x - 3, y - 3, 7, 7}, 1, theme::text);
    }
    c.fillRect({x - 1, y - 1, 3, 3}, ac.main);
  }
  if (g.liveSegment >= 0) {
    const int s = std::clamp(g.liveSegment, 0, n - 1);
    const float ms = g.liveSustain || s == 0 ? t[s] : t[s - 1] + (t[s] - t[s - 1]) * g.liveFraction;
    const Rect pt{static_cast<int>(xOf(ms)) - 2, static_cast<int>(yOf(g.liveValue)) - 2, 5, 5};
    c.glow(pt, 2, theme::highlight, 2, 0.5f);
    c.fillRound(pt, 2, theme::highlight);
  }
  char buf[80];
  const char* title = g.title ? g.title : "ENV";
  if (total >= 1000.0f)
    std::snprintf(buf, sizeof buf, "%s  %d PTS  %.2f s", title, n, static_cast<double>(total) / 1000.0);
  else
    std::snprintf(buf, sizeof buf, "%s  %d PTS  %.0f ms", title, n, static_cast<double>(total));
  fonts.draw(c, Face::MonoBold, theme::kTiny, r.x + 4, r.y + 8, buf, theme::text3);
}

}  // namespace og::ui
