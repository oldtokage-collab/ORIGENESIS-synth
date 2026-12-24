// ORIGENESIS Web Editor ENV Tab backend (v0.99.3, SPEC 7.1, 13, 19 #158):
// - GET  /api/env/state?id=0..18  : all 19 envelopes summary + uses + full selected envelope & device-matched layout
// - POST /api/env/edit            : structural edits (set / add_point / delete_point / template / unit / bipolar / sustain / loop)
// - Continuous point/slope/velocity drags travel via POST /api/panel/batch (t:"ef") -> Synth::setEnvField() lock-free!
#include "web_server.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "core/amp_params.h"
#include "core/mod_edit.h"
#include "env_graph.h"
#include "mod.h"
#include "mod/envelope.h"
#include "modes/mode.h"
#include "proc/proc.h"
#include "viz_data.h"
#include "web_json.h"

namespace og::platform {
namespace {

using json = nlohmann::json;

double round4(double v) {
  return std::isfinite(v) ? std::round(v * 10000.0) / 10000.0 : 0.0;
}

std::string envDisplayName(int id) {
  if (id >= og::kAmpEnvId && id < og::kEnvIdCount) {
    return std::string("AMP ") + static_cast<char>('A' + (id - og::kAmpEnvId));
  }
  return "ENV " + std::to_string(id + 1);
}

std::vector<std::string> collectEnvUses(const og::Patch& p, int id) {
  std::vector<std::string> out;
  auto pushUnique = [&](const std::string& s) {
    if (!s.empty() && std::find(out.begin(), out.end(), s) == out.end()) out.push_back(s);
  };
  if (id >= og::kAmpEnvId && id < og::kEnvIdCount) {
    const int ch = id - og::kAmpEnvId;
    if (p.channels[static_cast<size_t>(ch)].enabled) {
      pushUnique(std::string("CH ") + static_cast<char>('A' + ch));
    }
    return out;
  }
  if (id < 0 || id >= og::config::kNumFreeEnvelopes) return out;

  for (const og::ModSlot& m : p.matrix) {
    if (m.dest == og::ModDest::None) continue;
    const bool asSrc = (og::modSourceEnvIndex(m.source) == id);
    const bool asVia = (og::modSourceEnvIndex(m.via) == id);
    if (!asSrc && !asVia) continue;
    const std::string dst = og::ui::modDestLabel(p, m.dest);
    if (asSrc) pushUnique(dst);
    if (asVia) pushUnique(dst + " (VIA)");
  }

  const int ref = id + 1;
  for (int ch = 0; ch < og::config::kNumChannels; ++ch) {
    const og::ChannelPatch& cp = p.channels[static_cast<size_t>(ch)];
    if (!cp.enabled) continue;
    const std::string letter(1, static_cast<char>('A' + ch));
    const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
    for (int i = 0; i < lay.count; ++i) {
      if (lay.params[i].kind == og::ParamKind::EnvRef &&
          static_cast<int>(std::lround(cp.params[static_cast<size_t>(i)])) == ref) {
        pushUnique(letter + " " + og::paramLabel(lay.params[i]));
      }
    }
    for (int s = 0; s < og::config::kNumProcSlots; ++s) {
      const og::ProcSlotPatch& sp = cp.slots[static_cast<size_t>(s)];
      if (sp.type == og::ProcType::Off) continue;
      const og::ParamLayout& sl = *og::procOps(sp.type).layout;
      for (int i = 0; i < sl.count; ++i) {
        if (sl.params[i].kind == og::ParamKind::EnvRef &&
            static_cast<int>(std::lround(sp.params[static_cast<size_t>(i)])) == ref) {
          pushUnique(letter + " S" + std::to_string(s + 1) + " " + og::paramLabel(sl.params[i]));
        }
      }
    }
  }
  return out;
}

json serializeEnvLayout(const og::EnvelopeDef& env, const og::MasterAdsr& adsr, double tempo, int curveSteps) {
  const int n = std::clamp(env.numPoints, 1, og::config::kMaxEnvPoints);
  std::array<float, og::config::kMaxEnvPoints> tMs{};
  std::array<float, og::config::kMaxEnvPoints> lv{};
  og::ui::envelopeLayout(env, adsr, tempo, tMs.data(), lv.data());

  og::ui::EnvVizData vz;
  og::ui::sampleEnvelopeCurve(env, adsr, tempo, curveSteps, vz);

  json jTime = json::array(), jLvl = json::array();
  for (int i = 0; i < n; ++i) {
    jTime.push_back(round4(tMs[static_cast<size_t>(i)]));
    jLvl.push_back(round4(lv[static_cast<size_t>(i)]));
  }
  json jCx = json::array(), jCy = json::array();
  for (size_t i = 0; i < vz.curveX.size(); ++i) {
    jCx.push_back(round4(vz.curveX[i]));
    jCy.push_back(round4(vz.curveY[i]));
  }
  return {
      {"timeMs", std::move(jTime)},
      {"level", std::move(jLvl)},
      {"totalMs", round4(vz.totalMs)},
      {"sustainX", round4(vz.sustainX)},
      {"loopStartX", round4(vz.loopStartX)},
      {"loopEndX", round4(vz.loopEndX)},
      {"curveX", std::move(jCx)},
      {"curveY", std::move(jCy)},
      {"bipolar", vz.bipolar},
  };
}

json serializeEnvSelected(const og::Patch& p, double tempo, int id) {
  const og::EnvelopeDef* ep = og::envelopeById(p, id);
  og::EnvelopeDef fallback;
  const og::EnvelopeDef& env = ep ? *ep : fallback;
  const int n = std::clamp(env.numPoints, 1, og::config::kMaxEnvPoints);

  json pts = json::array();
  for (int i = 0; i < n; ++i) {
    const og::EnvPoint& pt = env.points[static_cast<size_t>(i)];
    pts.push_back({
        {"time", round4(pt.time)},
        {"level", round4(pt.level)},
        {"curve", static_cast<int>(pt.curve)},
        {"slope", round4(pt.slope)},
        {"group", static_cast<int>(pt.group)},
        {"velTime", round4(pt.velTime)},
        {"velLevel", round4(pt.velLevel)},
    });
  }

  const std::vector<std::string> uses = collectEnvUses(p, id);
  return {
      {"id", id},
      {"name", envDisplayName(id)},
      {"isAmp", id >= og::kAmpEnvId},
      {"enabled", id >= og::kAmpEnvId ? p.channels[static_cast<size_t>(id - og::kAmpEnvId)].enabled : true},
      {"numPoints", n},
      {"sustainPoint", env.sustainPoint},
      {"loopMode", static_cast<int>(env.loopMode)},
      {"loopStart", env.loopStart},
      {"loopEnd", env.loopEnd},
      {"unit", env.unit == og::TimeUnit::Beats ? "beats" : "ms"},
      {"bipolar", env.bipolar},
      {"points", std::move(pts)},
      {"uses", uses},
      {"used", !uses.empty()},
      {"layout", serializeEnvLayout(env, p.masterAdsr, tempo, 220)},
  };
}

bool parseEnvelopeFromJson(const json& j, bool isAmp, og::EnvelopeDef& out) {
  if (!j.is_object() || !j.contains("points") || !j["points"].is_array() || j["points"].empty()) return false;
  og::EnvelopeDef e;
  const auto& pts = j["points"];
  const int n = std::clamp(static_cast<int>(pts.size()), 1, og::config::kMaxEnvPoints);
  e.numPoints = n;
  e.sustainPoint = jsonInt(j, "sustainPoint", -1);
  e.loopMode = static_cast<og::LoopMode>(std::clamp(jsonInt(j, "loopMode", 0), 0, 2));
  e.loopStart = jsonInt(j, "loopStart", 0);
  e.loopEnd = jsonInt(j, "loopEnd", 0);
  const std::string unitStr = jsonStr(j, "unit", "ms");
  e.unit = (unitStr == "beats") ? og::TimeUnit::Beats : og::TimeUnit::Milliseconds;
  e.bipolar = isAmp ? false : jsonBool(j, "bipolar", false);

  for (int i = 0; i < n; ++i) {
    const auto& pj = pts[static_cast<size_t>(i)];
    if (!pj.is_object()) continue;
    og::EnvPoint pt;
    pt.time = jsonFloat(pj, "time", 0.0f);
    pt.level = jsonFloat(pj, "level", 0.0f);
    pt.curve = static_cast<og::CurveType>(std::clamp(jsonInt(pj, "curve", 0), 0, og::kCurveTypeCount - 1));
    pt.slope = jsonFloat(pj, "slope", 0.0f);
    pt.group = static_cast<og::AdsrGroup>(std::clamp(jsonInt(pj, "group", 0), 0, og::kAdsrGroupCount - 1));
    pt.velTime = jsonFloat(pj, "velTime", 0.0f);
    pt.velLevel = jsonFloat(pj, "velLevel", 0.0f);
    e.points[static_cast<size_t>(i)] = pt;
  }
  og::sanitize(e);
  out = e;
  return true;
}

// Mirrors ui/mod.cpp::makeTemplate() 1:1.
bool makeDeviceTemplate(const std::string& name, bool bipolar, og::EnvelopeDef& out) {
  if (name == "adsr") {
    out = og::envAdsr(5.0f, 300.0f, 0.7f, 300.0f);
    return true;
  }
  if (name == "perc") {
    out = og::envPercussive(2.0f, 400.0f);
    return true;
  }
  if (name == "swell") {
    out = og::envSwell(800.0f, 800.0f);
    return true;
  }
  if (name == "gate") {
    out = og::envGatePattern(0xB6B6u, 16, 0.25f);
    return true;
  }
  if (name == "random") {
    out = og::envRandomSteps(8, 0.25f, 0x5EEDu, bipolar);
    return true;
  }
  if (name == "constant") {
    out = og::envConstant(1.0f);
    return true;
  }
  return false;
}

float masterTimeScaleForGroup(og::AdsrGroup g, const og::MasterAdsr& adsr) {
  switch (g) {
    case og::AdsrGroup::Attack: return adsr.attack;
    case og::AdsrGroup::Decay:
    case og::AdsrGroup::Sustain: return adsr.decay;
    case og::AdsrGroup::Release: return adsr.release;
    case og::AdsrGroup::None: break;
  }
  return 1.0f;
}

}  // namespace

void WebServer::handleGetEnvState(const HttpRequest& req, HttpResponse& resp) const {
  int selId = og::kAmpEnvId;  // Default: AMP A
  const std::string idStr = req.queryParam("id");
  if (!idStr.empty()) selId = std::clamp(std::atoi(idStr.c_str()), 0, og::kEnvIdCount - 1);

  auto p = std::make_unique<og::Patch>();
  double tempo = 120.0;
  bool ready = false;
  {
    std::lock_guard<std::mutex> lk(panelMu_);
    if (panelSnap_.initialized) {
      *p = panelSnap_.patch;
      tempo = panelSnap_.tempo;
      ready = true;
    }
  }
  if (!ready) {
    resp.status = 503;
    resp.body = "{\"ok\":false,\"error\":\"state not ready\"}";
    return;
  }

  // Order matches device MOD > ENV list: AMP A, AMP B, AMP C, then ENV 1..16.
  static constexpr std::array<int, og::kEnvIdCount> kOrder = {
      16, 17, 18, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
  json envs = json::array();
  for (int id : kOrder) {
    const og::EnvelopeDef* ep = og::envelopeById(*p, id);
    if (!ep) continue;
    const std::vector<std::string> uses = collectEnvUses(*p, id);
    og::ui::EnvVizData vz;
    og::ui::sampleEnvelopeCurve(*ep, p->masterAdsr, tempo, 48, vz);
    json cx = json::array(), cy = json::array();
    for (size_t i = 0; i < vz.curveX.size(); ++i) {
      cx.push_back(round4(vz.curveX[i]));
      cy.push_back(round4(vz.curveY[i]));
    }
    envs.push_back({
        {"id", id},
        {"name", envDisplayName(id)},
        {"isAmp", id >= og::kAmpEnvId},
        {"enabled", id >= og::kAmpEnvId ? p->channels[static_cast<size_t>(id - og::kAmpEnvId)].enabled : true},
        {"numPoints", ep->numPoints},
        {"bipolar", ep->bipolar},
        {"unit", ep->unit == og::TimeUnit::Beats ? "beats" : "ms"},
        {"loopMode", static_cast<int>(ep->loopMode)},
        {"sustainPoint", ep->sustainPoint},
        {"used", !uses.empty()},
        {"uses", uses},
        {"totalMs", round4(vz.totalMs)},
        {"cx", std::move(cx)},
        {"cy", std::move(cy)},
    });
  }

  json root = {
      {"ok", true},
      {"selectedId", selId},
      {"tempo", round4(tempo)},
      {"masterAdsr",
       {
           {"attack", round4(p->masterAdsr.attack)},
           {"decay", round4(p->masterAdsr.decay)},
           {"sustain", round4(p->masterAdsr.sustain)},
           {"release", round4(p->masterAdsr.release)},
       }},
      {"templates", json::array({"adsr", "perc", "swell", "gate", "random", "constant"})},
      {"envelopes", std::move(envs)},
      {"selected", serializeEnvSelected(*p, tempo, selId)},
  };
  resp.status = 200;
  resp.setHeader("Cache-Control", "no-store");
  resp.body = root.dump();
}

void WebServer::handlePostEnvEdit(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  const std::string action = jsonStr(j, "action");
  const int id = jsonInt(j, "id", -1);
  if (id < 0 || id >= og::kEnvIdCount) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"invalid envelope id (0..18)\"}";
    return;
  }

  auto cmd = std::make_shared<PendingCmd>();
  cmd->kind = CmdKind::EnvCommand;
  cmd->name = action;
  cmd->slot = id;

  if (action == "set") {
    if (!j.contains("envelope") || !parseEnvelopeFromJson(j["envelope"], id >= og::kAmpEnvId, cmd->envVal)) {
      resp.status = 400;
      resp.body = "{\"ok\":false,\"error\":\"invalid envelope object\"}";
      return;
    }
  } else if (action == "add_point") {
    cmd->valInt = jsonInt(j, "after", -1);
    cmd->flag1 = j.contains("timeMs") && j["timeMs"].is_number();
    if (cmd->flag1) {
      const float tm = jsonFloat(j, "timeMs", 0.0f);
      const float lv = jsonFloat(j, "level", 0.5f);
      cmd->valFloat = std::max(0.0f, tm);
      cmd->valFloat2 = std::clamp(lv, -1.0f, 1.0f);
    }
  } else if (action == "delete_point") {
    cmd->valInt = jsonInt(j, "point", -1);
  } else if (action == "template") {
    cmd->textVal = jsonStr(j, "template");
    if (cmd->textVal.empty()) {
      resp.status = 400;
      resp.body = "{\"ok\":false,\"error\":\"missing template name\"}";
      return;
    }
  } else if (action == "unit") {
    const std::string u = jsonStr(j, "unit");
    if (u != "ms" && u != "beats") {
      resp.status = 400;
      resp.body = "{\"ok\":false,\"error\":\"unit must be ms or beats\"}";
      return;
    }
    cmd->flag1 = (u == "beats");
  } else if (action == "bipolar") {
    cmd->flag1 = jsonBool(j, "bipolar", false);
  } else if (action == "sustain") {
    cmd->valInt = jsonInt(j, "sustainPoint", -1);
  } else if (action == "loop") {
    cmd->valInt = jsonInt(j, "loopMode", 0);
    cmd->val2 = jsonInt(j, "loopStart", 0);
    cmd->val3 = jsonInt(j, "loopEnd", 1);
  } else if (action == "note") {
    cmd->flag1 = jsonBool(j, "on", false);
    cmd->valInt = std::clamp(jsonInt(j, "note", 60), 0, 127);
    cmd->valFloat = std::clamp(jsonFloat(j, "vel", 0.85f), 0.01f, 1.0f);
  } else {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"unknown env action\"}";
    return;
  }

  const CmdResult r = dispatchToUi(cmd);
  resp.status = r.httpStatus;
  resp.body = r.jsonBody;
}

WebServer::CmdResult WebServer::executeEnvCommand(PendingCmd& cmd, og::ui::Synth& synth) {
  CmdResult r;
  if (cmd.name == "note") {
    const int note = std::clamp(cmd.valInt, 0, 127);
    if (cmd.flag1) {
      synth.noteOn(note, std::clamp(cmd.valFloat, 0.01f, 1.0f));
    } else {
      synth.noteOff(note);
    }
    r.jsonBody = json{{"ok", true}, {"note", note}, {"on", cmd.flag1}}.dump();
    return r;
  }
  const int id = std::clamp(cmd.slot, 0, og::kEnvIdCount - 1);
  const og::Patch& curPatch = synth.patch();
  const og::EnvelopeDef* curPtr = og::envelopeById(curPatch, id);
  if (!curPtr) {
    r.httpStatus = 400;
    r.jsonBody = "{\"ok\":false,\"error\":\"invalid envelope id\"}";
    return r;
  }
  og::EnvelopeDef e = *curPtr;
  int selectedPoint = -1;

  if (cmd.name == "set") {
    e = cmd.envVal;
    if (id >= og::kAmpEnvId) e.bipolar = false;
    og::sanitize(e);
    synth.setEnvelope(id, e);
  } else if (cmd.name == "add_point") {
    if (e.numPoints >= og::config::kMaxEnvPoints) {
      r.httpStatus = 400;
      r.jsonBody = "{\"ok\":false,\"error\":\"max 64 points reached\"}";
      return r;
    }
    const double tempo = synth.tempo();
    const og::MasterAdsr& adsr = curPatch.masterAdsr;
    if (cmd.flag1) {
      // Explicit canvas double-click/double-tap insertion at (timeMs, level).
      std::array<float, og::config::kMaxEnvPoints> tMs{};
      std::array<float, og::config::kMaxEnvPoints> lv{};
      og::ui::envelopeLayout(e, adsr, tempo, tMs.data(), lv.data());
      const float targetMs = std::max(0.0f, cmd.valFloat);
      const float lo = e.bipolar ? -1.0f : 0.0f;
      const float targetLv = std::clamp(cmd.valFloat2, lo, 1.0f);

      int s = e.numPoints - 1;
      for (int i = 0; i < e.numPoints - 1; ++i) {
        if (targetMs <= tMs[static_cast<size_t>(i + 1)]) {
          s = i;
          break;
        }
      }
      og::EnvPoint np = e.points[static_cast<size_t>(s)];
      np.level = targetLv;
      np.slope = 0.0f;
      const double bpm = tempo > 1.0 ? tempo : 120.0;
      auto msToRaw = [&](float deltaMs, og::AdsrGroup grp) -> float {
        const float sc = std::max(0.01f, masterTimeScaleForGroup(grp, adsr));
        float rawMs = deltaMs / sc;
        if (e.unit == og::TimeUnit::Beats) {
          return std::clamp(static_cast<float>(rawMs * bpm / 60000.0), 0.0f, og::kEnvMaxTimeBeats);
        }
        return std::clamp(rawMs, 0.0f, og::kEnvMaxTimeMs);
      };
      if (s + 1 < e.numPoints) {
        og::EnvPoint& next = e.points[static_cast<size_t>(s + 1)];
        const float segMs = std::max(0.0f, tMs[static_cast<size_t>(s + 1)] - tMs[static_cast<size_t>(s)]);
        const float frac = (segMs > 1e-4f) ? std::clamp((targetMs - tMs[static_cast<size_t>(s)]) / segMs, 0.02f, 0.98f) : 0.5f;
        np.group = next.group;
        np.curve = next.curve;
        np.time = next.time * frac;
        next.time = std::max(0.0f, next.time - np.time);
      } else {
        const float deltaMs = std::max(20.0f, targetMs - tMs[static_cast<size_t>(s)]);
        np.time = msToRaw(deltaMs, np.group);
        np.curve = og::CurveType::Slope;
      }
      for (int i = e.numPoints; i > s + 1; --i) e.points[static_cast<size_t>(i)] = e.points[static_cast<size_t>(i - 1)];
      e.points[static_cast<size_t>(s + 1)] = np;
      ++e.numPoints;
      if (e.sustainPoint > s) ++e.sustainPoint;
      if (e.loopStart > s) ++e.loopStart;
      if (e.loopEnd > s) ++e.loopEnd;
      selectedPoint = s + 1;
    } else {
      // Exact mirror of ui/mod.cpp::ModScreen::addPoint().
      const int s = std::clamp(cmd.valInt >= 0 ? cmd.valInt : (e.numPoints - 1), 0, e.numPoints - 1);
      og::EnvPoint np = e.points[static_cast<size_t>(s)];
      np.group = e.points[static_cast<size_t>(s)].group;
      if (s + 1 < e.numPoints) {
        og::EnvPoint& next = e.points[static_cast<size_t>(s + 1)];
        np.time = next.time * 0.5f;
        np.level = 0.5f * (e.points[static_cast<size_t>(s)].level + next.level);
        np.curve = next.curve;
        np.slope = 0.0f;
        next.time -= np.time;
      } else {
        np.time = e.unit == og::TimeUnit::Beats ? 0.5f : 200.0f;
        np.curve = og::CurveType::Slope;
        np.slope = 0.0f;
      }
      for (int i = e.numPoints; i > s + 1; --i) e.points[static_cast<size_t>(i)] = e.points[static_cast<size_t>(i - 1)];
      e.points[static_cast<size_t>(s + 1)] = np;
      ++e.numPoints;
      if (e.sustainPoint > s) ++e.sustainPoint;
      if (e.loopStart > s) ++e.loopStart;
      if (e.loopEnd > s) ++e.loopEnd;
      selectedPoint = s + 1;
    }
    synth.setEnvelope(id, e);
  } else if (cmd.name == "delete_point") {
    const int s = cmd.valInt;
    if (s <= 0 || s >= e.numPoints || e.numPoints <= 2) {
      r.httpStatus = 400;
      r.jsonBody = "{\"ok\":false,\"error\":\"cannot delete point 0 or leave fewer than 2 points\"}";
      return r;
    }
    if (s + 1 < e.numPoints) e.points[static_cast<size_t>(s + 1)].time += e.points[static_cast<size_t>(s)].time;
    for (int i = s; i < e.numPoints - 1; ++i) e.points[static_cast<size_t>(i)] = e.points[static_cast<size_t>(i + 1)];
    e.points[static_cast<size_t>(e.numPoints - 1)] = og::EnvPoint{};
    --e.numPoints;
    if (e.sustainPoint == s) e.sustainPoint = -1;
    else if (e.sustainPoint > s) --e.sustainPoint;
    if (e.loopStart >= s && e.loopStart > 0) --e.loopStart;
    if (e.loopEnd >= s) --e.loopEnd;
    if (e.loopEnd <= e.loopStart) e.loopMode = og::LoopMode::Off;
    selectedPoint = s - 1;
    synth.setEnvelope(id, e);
  } else if (cmd.name == "template") {
    og::EnvelopeDef tmpl;
    if (!makeDeviceTemplate(cmd.textVal, id >= og::kAmpEnvId ? false : e.bipolar, tmpl)) {
      r.httpStatus = 400;
      r.jsonBody = "{\"ok\":false,\"error\":\"unknown template\"}";
      return r;
    }
    if (id >= og::kAmpEnvId) tmpl.bipolar = false;
    synth.setEnvelope(id, tmpl);
    selectedPoint = 0;
  } else if (cmd.name == "unit") {
    const bool wantBeats = cmd.flag1;
    const bool curBeats = (e.unit == og::TimeUnit::Beats);
    if (wantBeats != curBeats) {
      const double tempo = synth.tempo() > 1.0 ? synth.tempo() : 120.0;
      for (int i = 1; i < e.numPoints; ++i) {
        og::EnvPoint& q = e.points[static_cast<size_t>(i)];
        q.time = wantBeats ? static_cast<float>(q.time * tempo / 60000.0)
                           : static_cast<float>(q.time * 60000.0 / tempo);
      }
      e.unit = wantBeats ? og::TimeUnit::Beats : og::TimeUnit::Milliseconds;
      synth.setEnvelope(id, e);
    }
  } else if (cmd.name == "bipolar") {
    if (id < og::kAmpEnvId) {
      e.bipolar = cmd.flag1;
      synth.setEnvelope(id, e);
    }
  } else if (cmd.name == "sustain") {
    e.sustainPoint = std::clamp(cmd.valInt, -1, e.numPoints - 1);
    synth.setEnvelope(id, e);
  } else if (cmd.name == "loop") {
    const int mode = std::clamp(cmd.valInt, 0, 2);
    e.loopMode = static_cast<og::LoopMode>(mode);
    if (e.loopMode != og::LoopMode::Off && e.numPoints >= 2) {
      e.loopStart = std::clamp(cmd.val2, 0, e.numPoints - 2);
      e.loopEnd = std::clamp(cmd.val3, e.loopStart + 1, e.numPoints - 1);
    } else {
      e.loopMode = og::LoopMode::Off;
    }
    synth.setEnvelope(id, e);
  }

  r.mutatedState = true;
  json out = {
      {"ok", true},
      {"selected", serializeEnvSelected(synth.patch(), synth.tempo(), id)},
  };
  if (selectedPoint >= 0) out["selectedPoint"] = selectedPoint;
  r.jsonBody = out.dump();
  return r;
}

}  // namespace og::platform
