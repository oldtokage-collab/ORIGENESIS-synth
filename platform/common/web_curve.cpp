// ORIGENESIS Web Editor: the Image Filter CURVE (v0.99.7, devdocs/v0.99.7/CURVE_PLAN.md 6):
// - GET  /api/curve/state?ch=0..2&slot=0..1 : the slot's SOURCE / SHIFT / DEPTH, its bands and its curve
// - POST /api/curve/edit                    : {"action":"set","ch","slot","curve":[[x, db], ...]}
//                                             {"action":"note","note","on","vel"} (play while drawing)
// A "set" reaches the engine as CurveSet events (Synth::setSlotCurve): the
// sounding notes go on, the patch is not prepared again. Out-of-range values
// and more than 16 points are refused (400), not clamped.
#include "web_server.h"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <string>

#include "proc/curve_shape.h"
#include "proc/proc.h"
#include "web_json.h"

namespace og::platform {
namespace {

using json = nlohmann::json;

double round4(double v) { return std::isfinite(v) ? std::round(v * 10000.0) / 10000.0 : 0.0; }

json curveJson(const og::SlotCurve& c) {
  json a = json::array();
  for (int i = 0; i < c.numPoints; ++i)
    a.push_back({round4(c.points[static_cast<size_t>(i)].x), round4(c.points[static_cast<size_t>(i)].db)});
  return a;
}

json slotCurveState(const og::Patch& p, int ch, int slot) {
  const og::ProcSlotPatch& sp = p.channels[static_cast<size_t>(ch)].slots[static_cast<size_t>(slot)];
  json j = {{"ok", true}, {"ch", ch}, {"slot", slot}, {"imageFilter", sp.type == og::ProcType::ImageFilter}};
  if (sp.type != og::ProcType::ImageFilter) return j;
  const og::ParamLayout& lay = *og::procOps(sp.type).layout;
  auto prm = [&](const char* k) { return round4(sp.params[static_cast<size_t>(lay.find(k))]); };
  j["source"] = og::isCurveSource(sp) ? "curve" : "image";
  j["shift"] = prm("position");
  j["depth"] = prm("depth");
  j["bands"] = static_cast<int>(prm("bands"));
  j["lowHz"] = prm("low_hz");
  j["highHz"] = prm("high_hz");
  j["curve"] = curveJson(sp.curve);
  j["limits"] = {{"points", og::kCurveMaxPoints}, {"minDb", og::kCurveMinDb}, {"maxDb", og::kCurveMaxDb},
                 {"minGap", og::kCurveMinGap}, {"shiftOctaves", og::kCurveShiftOctaves}};
  return j;
}

// The curve of a request, checked: 2..16 points of [x 0..1, db -24..12],
// x increasing. Returns "" or what is wrong.
std::string parseCurve(const json& a, og::SlotCurve& out) {
  if (!a.is_array()) return "curve must be an array of [x, db]";
  if (a.size() < 2 || a.size() > static_cast<size_t>(og::kCurveMaxPoints)) return "curve needs 2..16 points";
  og::SlotCurve c;
  c.numPoints = static_cast<int>(a.size());
  for (size_t i = 0; i < a.size(); ++i) {
    const json& q = a[i];
    if (!q.is_array() || q.size() != 2 || !q[0].is_number() || !q[1].is_number()) return "a point is not [x, db]";
    const double x = q[0].get<double>(), db = q[1].get<double>();
    if (!std::isfinite(x) || x < 0.0 || x > 1.0) return "x out of range (0..1)";
    if (!std::isfinite(db) || db < og::kCurveMinDb || db > og::kCurveMaxDb) return "db out of range (-24..12)";
    if (i > 0 && x <= c.points[i - 1].x) return "x must increase";
    c.points[i].x = static_cast<float>(x);
    c.points[i].db = static_cast<float>(db);
  }
  og::sanitizeCurve(c);  // ends to 0 / 1, the minimum gap, 0.1 dB steps
  out = c;
  return "";
}

}  // namespace

void WebServer::handleGetCurveState(const HttpRequest& req, HttpResponse& resp) const {
  const int ch = std::clamp(std::atoi(req.queryParam("ch").c_str()), 0, og::config::kNumChannels - 1);
  const int slot = std::clamp(std::atoi(req.queryParam("slot").c_str()), 0, og::config::kNumProcSlots - 1);
  auto p = std::make_unique<og::Patch>();
  bool ready = false;
  {
    std::lock_guard<std::mutex> lk(panelMu_);
    if (panelSnap_.initialized) {
      *p = panelSnap_.patch;
      ready = true;
    }
  }
  if (!ready) {
    resp.status = 503;
    resp.body = "{\"ok\":false,\"error\":\"state not ready\"}";
    return;
  }
  resp.status = 200;
  resp.setHeader("Cache-Control", "no-store");
  resp.body = slotCurveState(*p, ch, slot).dump();
}

void WebServer::handlePostCurveEdit(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  auto cmd = std::make_shared<PendingCmd>();
  cmd->kind = CmdKind::CurveCommand;
  cmd->name = jsonStr(j, "action");
  if (cmd->name == "set") {
    const int ch = jsonInt(j, "ch", -1), slot = jsonInt(j, "slot", -1);
    if (ch < 0 || ch >= og::config::kNumChannels || slot < 0 || slot >= og::config::kNumProcSlots) {
      resp.status = 400;
      resp.body = "{\"ok\":false,\"error\":\"invalid ch / slot\"}";
      return;
    }
    const std::string err = j.contains("curve") ? parseCurve(j["curve"], cmd->slotCurve) : "missing curve";
    if (!err.empty()) {
      resp.status = 400;
      resp.body = jsonDumpSafe(json{{"ok", false}, {"error", err}});
      return;
    }
    cmd->ch = ch;
    cmd->slot = slot;
  } else if (cmd->name == "note") {
    cmd->flag1 = jsonBool(j, "on", false);
    cmd->valInt = std::clamp(jsonInt(j, "note", 60), 0, 127);
    cmd->valFloat = std::clamp(jsonFloat(j, "vel", 0.85f), 0.01f, 1.0f);
  } else {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"unknown curve action\"}";
    return;
  }
  const CmdResult r = dispatchToUi(cmd);
  resp.status = r.httpStatus;
  resp.body = r.jsonBody;
}

WebServer::CmdResult WebServer::executeCurveCommand(PendingCmd& cmd, og::ui::Synth& synth) {
  CmdResult r;
  if (cmd.name == "note") {
    if (cmd.flag1)
      synth.noteOn(cmd.valInt, cmd.valFloat);
    else
      synth.noteOff(cmd.valInt);
    r.jsonBody = json{{"ok", true}, {"note", cmd.valInt}, {"on", cmd.flag1}}.dump();
    return r;
  }
  const og::ProcSlotPatch& sp = synth.patch().channels[static_cast<size_t>(cmd.ch)].slots[static_cast<size_t>(cmd.slot)];
  if (sp.type != og::ProcType::ImageFilter) {
    r.httpStatus = 409;
    r.jsonBody = "{\"ok\":false,\"error\":\"the slot is not an Image Filter\"}";
    return r;
  }
  synth.setSlotCurve(cmd.ch, cmd.slot, cmd.slotCurve);
  r.mutatedState = true;
  r.jsonBody = slotCurveState(synth.patch(), cmd.ch, cmd.slot).dump();
  return r;
}

}  // namespace og::platform
