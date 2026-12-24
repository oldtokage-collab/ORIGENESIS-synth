#include "web_server.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <thread>

#include "config.h"
#include "core/mode_order.h"
#include "disk_writer.h"
#include "file_util.h"
#include "material_path.h"
#include "patch_manage.h"
#include "patch_meta.h"
#include "thumbnail.h"
#include "web_json.h"

#ifndef _WIN32
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <unistd.h>
#endif

namespace og::platform {
namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;

constexpr const char* kSessionCookieName = "og_session";
constexpr const char* kUiCsp =
    "default-src 'self'; img-src 'self' blob: data:; style-src 'self' 'unsafe-inline'; object-src 'none'; base-uri 'self'; frame-ancestors 'none'; form-action 'self'";
constexpr const char* kSandboxCsp =
    "sandbox; default-src 'none'; img-src 'self'; media-src 'self'";

std::string lowerAscii(std::string s) {
  for (char& c : s) {
    if (static_cast<unsigned char>(c) < 0x80u) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return s;
}

bool isSafeSingleFilename(const std::string& name) {
  if (name.empty() || name.size() > 128 || name[0] == '.') return false;
  for (unsigned char c : name) {
    if (c < 0x20u || c == 0x7Fu || c == '/' || c == '\\' || c == ':') return false;
  }
  return name != "." && name != "..";
}

bool validSaveId(const std::string& id) {  // v0.99.29 (S1)
  if (id.empty() || id.size() > 64) return false;
  return std::all_of(id.begin(), id.end(), [](unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' || c == '_';
  });
}

std::string sanitizeDownloadFilename(const std::string& name) {
  std::string out;
  out.reserve(name.size());
  for (unsigned char c : name) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        c == '.' || c == '_' || c == '-') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('_');
    }
  }
  return out.empty() ? "patch.json" : out;
}

void detectNetworkIdentity(std::string& outIp, std::string& outHost, std::string& outMdnsHost) {
  outIp = "127.0.0.1";
  outHost = "ORIGENESIS Simulator";
  outMdnsHost.clear();
#ifndef _WIN32
  char hbuf[128]{};
  if (gethostname(hbuf, sizeof hbuf - 1) == 0 && hbuf[0] != '\0') {
    outHost = hbuf;
    std::string mdns = lowerAscii(outHost);
    if (mdns.size() < 6 || mdns.substr(mdns.size() - 6) != ".local") mdns += ".local";
    outMdnsHost = mdns;
  } else {
    outHost = "Cardputer Zero";
  }

  ifaddrs* ifa = nullptr;
  if (getifaddrs(&ifa) == 0 && ifa) {
    std::string wifiIp, otherIp;
    for (ifaddrs* p = ifa; p != nullptr; p = p->ifa_next) {
      if (!p->ifa_addr || p->ifa_addr->sa_family != AF_INET) continue;
      if ((p->ifa_flags & IFF_UP) == 0 || (p->ifa_flags & IFF_LOOPBACK) != 0) continue;
      const auto* sin = reinterpret_cast<const sockaddr_in*>(p->ifa_addr);
      char buf[INET_ADDRSTRLEN]{};
      if (!inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof buf)) continue;
      const std::string ip(buf);
      if (ip.rfind("169.254.", 0) == 0) continue;
      const std::string ifName = p->ifa_name ? p->ifa_name : "";
      if (ifName.rfind("wlan", 0) == 0 || ifName.rfind("wl", 0) == 0) {
        if (wifiIp.empty()) wifiIp = ip;
      } else if (otherIp.empty()) {
        otherIp = ip;
      }
    }
    freeifaddrs(ifa);
    if (!wifiIp.empty()) outIp = wifiIp;
    else if (!otherIp.empty()) outIp = otherIp;
  }
#endif
}

bool parsePathIndex(const std::string& path, const std::string& prefix, const std::string& suffix, int& outIdx) {
  if (path.size() <= prefix.size() + suffix.size()) return false;
  if (path.compare(0, prefix.size(), prefix) != 0) return false;
  if (!suffix.empty() && path.compare(path.size() - suffix.size(), suffix.size(), suffix) != 0) return false;
  const std::string mid = path.substr(prefix.size(), path.size() - prefix.size() - suffix.size());
  if (mid.empty() || mid.size() > 7) return false;
  for (char c : mid) {
    if (c < '0' || c > '9') return false;
  }
  outIdx = std::atoi(mid.c_str());
  return true;
}

uint64_t hashLibrarySig(const og::ui::Synth& synth) {
  // Fast signature to detect patch list / metadata / favorite changes without
  // re-reading files every frame.
  uint64_t h = 1469598103934665603ULL;
  auto mix = [&](uint64_t v) {
    h ^= v;
    h *= 1099511628211ULL;
  };
  const auto& lib = synth.library();
  mix(lib.size());
  for (size_t i = 0; i < lib.size(); ++i) {
    const auto& e = lib[i];
    mix(static_cast<uint64_t>(e.mtime));
    mix(e.meta.factory ? 1ULL : 0ULL);
    mix(synth.favorite(static_cast<int>(i)) ? 3ULL : 2ULL);
    for (char c : e.name) mix(static_cast<unsigned char>(c));
    for (char c : e.meta.category) mix(static_cast<unsigned char>(c));
    for (const auto& t : e.meta.tags) {
      for (char c : t) mix(static_cast<unsigned char>(c));
    }
    for (char c : e.meta.author) mix(static_cast<unsigned char>(c));
    for (char c : e.file) mix(static_cast<unsigned char>(c));
  }
  return h;
}

int64_t steadyNowSec() {
  return std::chrono::duration_cast<std::chrono::seconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

}  // namespace

WebServer::WebServer() = default;
WebServer::~WebServer() { stop(); }

bool WebServer::start(const WebServerConfig& cfg, std::string* error) {
  stop();
  cfg_ = cfg;
  stopping_.store(false, std::memory_order_release);
  {
    std::lock_guard<std::mutex> lk(uploadBudgetMu_);
    reservedUploadBytes_ = 0;
    activeUploads_ = 0;
  }
  limiter_.clear();
  sessions_.load(cfg_.paths.webSessionsFile());

  std::string lanIp, hostName, mdnsHost;
  detectNetworkIdentity(lanIp, hostName, mdnsHost);

  HttpLimits lim;
  lim.maxRequestLineBytes = 4096;
  lim.maxHeaderCount = 48;
  lim.maxHeaderTotalBytes = 8192;
  lim.maxBodyBytes = 1024 * 1024;
  lim.maxStreamBodyBytes = 64ULL * 1024 * 1024;
  lim.maxWorkers = 8;
  lim.workerWaitMs = 100;
  lim.maxSseClients = 4;
  lim.readTimeoutMs = 5000;
  lim.streamReadTimeoutMs = 15000;
  lim.writeTimeoutMs = 10000;
  lim.avoidAudioCpu = 3;
  lim.wifiKeepalive = cfg_.wifiKeepalive;
  lim.keepaliveIntervalMs = 500;

  // Populate PIN and allowed hosts before accepting the very first request.
  {
    std::lock_guard<std::mutex> lk(statusMu_);
    status_ = WebStatus{};
    status_.deviceName = hostName;
    status_.lanIp = lanIp;
    status_.pin = cfg_.fixedPinForTest.empty() ? og::generatePin6() : cfg_.fixedPinForTest;
    allowedHosts_.clear();
    allowedHosts_.push_back("localhost");
    allowedHosts_.push_back("127.0.0.1");
    allowedHosts_.push_back("[::1]");
    if (!lanIp.empty()) allowedHosts_.push_back(lanIp);
    if (!hostName.empty()) allowedHosts_.push_back(hostName);
    if (!mdnsHost.empty()) allowedHosts_.push_back(mdnsHost);
  }

  cleanupStalePartFiles();
  buildFactorySeedIndex();

  std::string bindErr;
  const bool ok = http_.start(
      cfg_.bindAddr, cfg_.port,
      [this](const HttpRequest& req, HttpResponse& resp) { handleRequest(req, resp); }, lim, &bindErr,
      [this](const HttpRequest& req, uint64_t contentLength, HttpBodyReader& reader, HttpResponse& resp) {
        return handleStreamRequest(req, contentLength, reader, resp);
      });

  {
    std::lock_guard<std::mutex> lk(statusMu_);
    if (!ok) {
      status_.running = false;
      status_.port = cfg_.port;
      status_.error = bindErr.empty() ? "cannot start web server" : bindErr;
      ++status_.version;
      if (error) *error = status_.error;
      return false;
    }
    const int port = http_.boundPort();
    status_.running = true;
    status_.port = port;
    status_.error.clear();
    const std::string hostForUrl = (lanIp == "127.0.0.1") ? "localhost" : lanIp;
    status_.lanUrl = "http://" + hostForUrl + ":" + std::to_string(port);
    status_.mdnsUrl = mdnsHost.empty() ? std::string() : ("http://" + mdnsHost + ":" + std::to_string(port));
    const auto slist = sessions_.list();
    status_.rememberedCount = static_cast<int>(slist.size());
    status_.latestClient = slist.empty() ? std::string() : slist.front().label;
    status_.activeClients = 0;
    ++status_.version;
  }
  return true;
}

void WebServer::stop() {
  // Unblock any worker waiting on UI command queue before joining HTTP threads.
  {
    std::lock_guard<std::mutex> lk(cmdMu_);
    stopping_.store(true, std::memory_order_release);
    while (!cmdQueue_.empty()) {
      auto c = cmdQueue_.front();
      cmdQueue_.pop_front();
      c->promise.set_value(CmdResult{503, "{\"ok\":false,\"error\":\"server stopping\"}"});
    }
  }
  // v0.99.29 (S1): nobody waits for a save any more (Session stops after it).
  for (auto& a : lateAnswers_) a.first->promise.set_value(std::move(a.second));
  lateAnswers_.clear();
  for (auto& c : savingCmds_) c->promise.set_value(CmdResult{503, "{\"ok\":false,\"saving\":true,\"error\":\"server stopping\"}"});
  savingCmds_.clear();
  {
    std::lock_guard<std::mutex> lk(saveIdMu_);
    saveIdCv_.notify_all();
  }
  http_.stop();
  cleanupStalePartFiles();
  buildFactorySeedIndex();
  {
    std::lock_guard<std::mutex> lk(listCacheMu_);
    for (auto& c : listCache_) {
      c.valid = false;
      c.items.clear();
      c.items.shrink_to_fit();
    }
  }
  {
    std::lock_guard<std::mutex> lk(useCacheMu_);
    useCache_ = og::MaterialUse{};
    useCacheLibVer_ = UINT64_MAX;
    useCacheFilesVer_ = UINT64_MAX;
  }
  {
    std::lock_guard<std::mutex> lk(peakCacheMu_);
    peakCache_.clear();
    peakCache_.shrink_to_fit();
    peakCacheSeq_ = 0;
  }
  {
    std::lock_guard<std::mutex> lk(paramEditMu_);
    pendingParamEdits_.clear();
    pendingPerfCommit_ = false;
  }
  {
    std::lock_guard<std::mutex> lk(panelMu_);
    panelSnap_.initialized = false;
    pendingSseDiffs_.clear();
    webEditSource_.clear();
    perfDirty_ = false;
    perfPatternDirty_ = false;
    perfSaveDueMs_ = -1.0;
  }
  {
    std::lock_guard<std::mutex> lk(statusMu_);
    status_.running = false;
    status_.activeClients = 0;
    ++status_.version;
  }
}

std::string WebServer::regeneratePin() {
  const std::string pin = og::generatePin6();
  limiter_.clear();
  {
    std::lock_guard<std::mutex> lk(statusMu_);
    status_.pin = pin;
    ++status_.version;
  }
  return pin;
}

int WebServer::revokeAllSessions() {
  const int n = sessions_.revokeAll();
  http_.closeAllSse();
  {
    std::lock_guard<std::mutex> lk(statusMu_);
    status_.rememberedCount = 0;
    status_.latestClient.clear();
    status_.activeClients = http_.sseClientCount();
    ++status_.version;
  }
  return n;
}

WebStatus WebServer::status() const {
  std::lock_guard<std::mutex> lk(statusMu_);
  WebStatus s = status_;
  s.activeClients = http_.sseClientCount();
  return s;
}

void WebServer::bumpStatusVersion() {
  std::lock_guard<std::mutex> lk(statusMu_);
  const auto slist = sessions_.list();
  status_.rememberedCount = static_cast<int>(slist.size());
  status_.latestClient = slist.empty() ? std::string() : slist.front().label;
  status_.activeClients = http_.sseClientCount();
  ++status_.version;
}

// --- Security checks --------------------------------------------------------

bool WebServer::checkHost(const HttpRequest& req, HttpResponse& resp) const {
  const std::string host = req.header("host");
  std::vector<std::string> allowed;
  {
    std::lock_guard<std::mutex> lk(statusMu_);
    allowed = allowedHosts_;
  }
  if (!og::isAllowedHostHeader(host, allowed)) {
    resp.status = 403;
    resp.body = "{\"ok\":false,\"error\":\"forbidden host\"}";
    return false;
  }
  return true;
}

bool WebServer::checkAuth(const HttpRequest& req, HttpResponse& resp, og::WebSessionInfo* outInfo) {
  const std::string tok = req.cookie(kSessionCookieName);
  if (tok.empty() || !sessions_.authenticate(tok, 0, outInfo)) {
    resp.status = 401;
    resp.body = "{\"ok\":false,\"error\":\"authentication required\"}";
    return false;
  }
  return true;
}

bool WebServer::checkCsrf(const HttpRequest& req, HttpResponse& resp) const {
  if (req.header("x-og-web") != "1") {
    resp.status = 403;
    resp.body = "{\"ok\":false,\"error\":\"missing CSRF header\"}";
    return false;
  }
  const std::string origin = req.header("origin");
  if (!origin.empty()) {
    // Require http:// scheme and validate host against allowedHosts_.
    if (origin.size() <= 7 || lowerAscii(origin.substr(0, 7)) != "http://") {
      resp.status = 403;
      resp.body = "{\"ok\":false,\"error\":\"invalid origin\"}";
      return false;
    }
    std::string hostPart = origin.substr(7);
    const size_t slash = hostPart.find('/');
    if (slash != std::string::npos) hostPart = hostPart.substr(0, slash);
    std::vector<std::string> allowed;
    {
      std::lock_guard<std::mutex> lk(statusMu_);
      allowed = allowedHosts_;
    }
    if (!og::isAllowedHostHeader(hostPart, allowed)) {
      resp.status = 403;
      resp.body = "{\"ok\":false,\"error\":\"invalid origin\"}";
      return false;
    }
  }
  return true;
}

// --- Request Router ---------------------------------------------------------

void WebServer::handleRequest(const HttpRequest& req, HttpResponse& resp) {
  try {
  if (!checkHost(req, resp)) return;

  const std::string& p = req.path;
  const std::string& m = req.method;

  // Public static assets, fonts, language files, and auth endpoints.
  if (m == "GET" || m == "HEAD") {
    if (p == "/" || p == "/index.html" || p == "/style.css" || p == "/theme.js" || p == "/app.js" || p == "/panel.js" ||
        p == "/waves.js" || p == "/env.js" || p == "/paint.js" || p == "/keys.js" || p == "/curve.js") {
      handleStatic(req, resp);
      return;
    }
    if (p.rfind("/fonts/", 0) == 0) {
      handleFont(req, resp);
      return;
    }
    if (p.rfind("/lang/", 0) == 0) {
      handleLang(req, resp);
      return;
    }
    if (p == "/favicon.ico") {
      resp.status = 204;
      resp.body.clear();
      resp.setHeader("Cache-Control", "public, max-age=86400");
      return;
    }
    if (p == "/api/hello") {
      handleHello(req, resp);
      return;
    }
  }

  if (m == "POST" && p == "/api/auth/login") {
    if (!checkCsrf(req, resp)) return;
    handleLogin(req, resp);
    return;
  }

  // Everything below requires an authenticated browser session.
  og::WebSessionInfo sessionInfo;
  if (!checkAuth(req, resp, &sessionInfo)) return;

  if (m == "POST" && p == "/api/auth/logout") {
    if (!checkCsrf(req, resp)) return;
    handleLogout(req, resp);
    return;
  }

  if (m == "GET" && p == "/api/events") {
    resp.upgradeToSse = true;
    resp.sseInitialEvent = "state";
    {
      std::lock_guard<std::mutex> lk(snapMu_);
      resp.sseInitialData = buildStateJsonLocked();
    }
    return;
  }

  if (m == "GET" && p == "/api/state") {
    handleGetState(resp);
    return;
  }

  if (m == "GET" && p == "/api/patches") {
    handleGetPatches(resp);
    return;
  }

  if (m == "GET" && p == "/api/save") {  // v0.99.29 (S1)
    handleGetSave(req, sessionInfo.id, resp);
    return;
  }

  int idx = -1;
  if ((m == "GET" || m == "HEAD") && parsePathIndex(p, "/api/patches/", "/thumb.png", idx)) {
    handlePatchThumb(idx, resp);
    return;
  }
  if ((m == "GET" || m == "HEAD") && parsePathIndex(p, "/api/patches/", "/download", idx)) {
    handlePatchDownload(idx, req.queryParam("file"), resp);
    return;
  }

  // FILES read-only endpoints (GET / HEAD)
  if (m == "GET" && p == "/api/files") {
    handleGetFiles(req, resp);
    return;
  }
  if ((m == "GET" || m == "HEAD") && p == "/api/files/download") {
    handleFileDownload(req, resp);
    return;
  }
  if (m == "GET" && p == "/api/files/peaks") {
    handleFilePeaks(req, resp);
    return;
  }
  if (m == "GET" && p == "/api/missing") {  // v0.99.8
    handleGetMissing(resp);
    return;
  }

  // PANEL read-only endpoints (GET)
  if (m == "GET" && p == "/api/panel/schema") {
    handleGetPanelSchema(resp);
    return;
  }
  if (m == "GET" && p == "/api/panel/state") {
    handleGetPanelState(resp);
    return;
  }
  if (m == "GET" && p == "/api/panel/viz") {
    handleGetPanelViz(resp);
    return;
  }
  if ((m == "GET" || m == "HEAD") && p == "/api/panel/image") {
    handleGetPanelImage(req, resp);
    return;
  }

  // WAVES read-only endpoint (GET)
  if (m == "GET" && p == "/api/waves/state") {
    handleGetWavesState(req, resp);
    return;
  }

  // ENV read-only endpoint (GET, v0.99.3)
  if (m == "GET" && p == "/api/env/state") {
    handleGetEnvState(req, resp);
    return;
  }

  // Image Filter CURVE read-only endpoint (GET, v0.99.7)
  if (m == "GET" && p == "/api/curve/state") {
    handleGetCurveState(req, resp);
    return;
  }

  // PAINT read-only endpoints (GET, v0.99.4)
  if (m == "GET" && p == "/api/paint/state") {
    handleGetPaintState(req, resp);
    return;
  }
  if ((m == "GET" || m == "HEAD") && p == "/api/paint/developed") {
    handleGetPaintDeveloped(req, resp);
    return;
  }

  // Mutating endpoints require CSRF header + JSON body validation.
  if (m == "POST" || m == "DELETE") {
    if (!checkCsrf(req, resp)) return;
    if (closing_.load(std::memory_order_acquire)) {  // v0.99.29 (S1)
      resp.status = 503;
      resp.body = "{\"ok\":false,\"error\":\"the program is ending\"}";
      return;
    }
    const std::string saveId = req.header("x-og-save");
    if (saveId.empty()) {
      handleChange(req, resp);
      return;
    }
    // v0.99.29 (S1): a save with a name: done once, however often it is asked for.
    if (!validSaveId(saveId)) {
      resp.status = 400;
      resp.body = "{\"ok\":false,\"error\":\"invalid save id\"}";
      return;
    }
    bool made = false;
    const std::shared_ptr<SaveAnswer> ans = saveAnswer(sessionInfo.id + " " + saveId, true, made);
    if (!made) {
      std::unique_lock<std::mutex> lk(saveIdMu_);
      saveIdCv_.wait(lk, [&] { return ans->over || stopping_.load(std::memory_order_acquire); });
      resp.status = ans->over ? ans->status : 503;
      resp.body = ans->over ? ans->body : std::string("{\"ok\":false,\"error\":\"server stopping\"}");
      return;
    }
    struct Tell {  // whatever way the request ends
      WebServer& w;
      SaveAnswer& a;
      HttpResponse& r;
      ~Tell() {
        std::lock_guard<std::mutex> lk(w.saveIdMu_);
        if (std::uncaught_exceptions() > 0) {
          a.status = 500;
          a.body = "{\"ok\":false,\"error\":\"internal error\"}";
        } else {
          a.status = r.status;
          a.body = r.body;
        }
        a.over = true;
        w.saveIdCv_.notify_all();
      }
    } tell{*this, *ans, resp};
    handleChange(req, resp);
    return;
  }

  resp.status = 404;
  resp.body = "{\"ok\":false,\"error\":\"not found\"}";
  } catch (const json::exception&) {
    resp = HttpResponse{};
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"invalid request\"}";
  } catch (const std::exception&) {
    resp = HttpResponse{};
    resp.status = 500;
    resp.body = "{\"ok\":false,\"error\":\"internal error\"}";
  } catch (...) {
    resp = HttpResponse{};
    resp.status = 500;
    resp.body = "{\"ok\":false,\"error\":\"internal error\"}";
  }
}

// The requests that change something (authenticated, CSRF checked).
void WebServer::handleChange(const HttpRequest& req, HttpResponse& resp) {
  const std::string& p = req.path;
  const std::string& m = req.method;
  int idx = -1;

  auto parseBody = [&](json& out) -> bool {
    if (req.body.empty()) {
      out = json::object();
      return true;
    }
    std::string err;
    if (!parseRequestJsonObject(req.body, out, err)) {
      resp.status = 400;
      resp.body = jsonDumpSafe(json{{"ok", false}, {"error", err}});
      return false;
    }
    return true;
  };

  if (m == "POST" && p == "/api/patches/load") {
    json j;
    if (!parseBody(j)) return;
    auto cmd = std::make_shared<PendingCmd>();
    cmd->kind = CmdKind::LoadPatch;
    cmd->index = jsonInt(j, "index", -1);
    cmd->file = jsonStr(j, "file");
    cmd->flag1 = jsonBool(j, "force", false);
    const CmdResult r = dispatchToUi(cmd);
    resp.status = r.httpStatus;
    resp.body = r.jsonBody;
    return;
  }
  if (m == "POST" && p == "/api/patches/step") {
    json j;
    if (!parseBody(j)) return;
    auto cmd = std::make_shared<PendingCmd>();
    cmd->kind = CmdKind::StepPatch;
    cmd->dir = jsonInt(j, "dir", 1) >= 0 ? 1 : -1;
    cmd->flag1 = jsonBool(j, "force", false);
    const CmdResult r = dispatchToUi(cmd);
    resp.status = r.httpStatus;
    resp.body = r.jsonBody;
    return;
  }
  if (m == "POST" && p == "/api/patches/new") {
    json j;
    if (!parseBody(j)) return;
    auto cmd = std::make_shared<PendingCmd>();
    cmd->kind = CmdKind::NewPatch;
    cmd->flag1 = jsonBool(j, "force", false);
    const CmdResult r = dispatchToUi(cmd);
    resp.status = r.httpStatus;
    resp.body = r.jsonBody;
    return;
  }
  if (m == "POST" && p == "/api/patches/random") {
    json j;
    if (!parseBody(j)) return;
    auto cmd = std::make_shared<PendingCmd>();
    cmd->kind = CmdKind::RandomPatch;
    cmd->flag1 = jsonBool(j, "force", false);
    const CmdResult r = dispatchToUi(cmd);
    resp.status = r.httpStatus;
    resp.body = r.jsonBody;
    return;
  }
  if (m == "POST" && p == "/api/patches/random_undo") {
    json j;
    if (!parseBody(j)) return;
    auto cmd = std::make_shared<PendingCmd>();
    cmd->kind = CmdKind::UndoRandomPatch;
    cmd->flag1 = jsonBool(j, "force", false);
    const CmdResult r = dispatchToUi(cmd);
    resp.status = r.httpStatus;
    resp.body = r.jsonBody;
    return;
  }
  if (m == "POST" && p == "/api/patches/save") {
    json j;
    if (!parseBody(j)) return;
    auto cmd = std::make_shared<PendingCmd>();
    cmd->kind = CmdKind::SavePatch;
    cmd->file = jsonStr(j, "file");
    cmd->name = jsonStr(j, "name");
    cmd->category = jsonStr(j, "category");
    cmd->author = jsonStr(j, "author");
    cmd->flag1 = jsonBool(j, "overwrite", false);
    cmd->flag2 = jsonBool(j, "replace", false);
    cmd->favMode = jsonInt(j, "favorite", 0);
    if (j.contains("tags") && j["tags"].is_array()) {
      if (j["tags"].size() > static_cast<size_t>(og::kMaxTags)) {
        resp.status = 400;
        resp.body = "{\"ok\":false,\"error\":\"too many tags (max 8)\"}";
        return;
      }
      for (const auto& t : j["tags"]) {
        if (t.is_string()) cmd->tags.push_back(t.get<std::string>());
      }
    }
    const CmdResult r = dispatchToUi(cmd);
    resp.status = r.httpStatus;
    resp.body = r.jsonBody;
    return;
  }
  if (m == "POST" && p == "/api/patches/audition/stop") {
    auto cmd = std::make_shared<PendingCmd>();
    cmd->kind = CmdKind::StopAudition;
    const CmdResult r = dispatchToUi(cmd);
    resp.status = r.httpStatus;
    resp.body = r.jsonBody;
    return;
  }
  // v0.99.29 (R4): what would be lost on the wrong patch needs its name.
  auto needFile = [&](const std::string& file) -> bool {
    if (!file.empty()) return true;
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"the patch's file name is needed (file)\"}";
    return false;
  };
  if (m == "POST" && parsePathIndex(p, "/api/patches/", "/duplicate", idx)) {
    json j;
    if (!parseBody(j)) return;
    auto cmd = std::make_shared<PendingCmd>();
    cmd->kind = CmdKind::DuplicatePatch;
    cmd->index = idx;
    cmd->file = jsonStr(j, "file");
    const CmdResult r = dispatchToUi(cmd);
    resp.status = r.httpStatus;
    resp.body = r.jsonBody;
    return;
  }
  if (m == "DELETE" && parsePathIndex(p, "/api/patches/", "", idx)) {
    auto cmd = std::make_shared<PendingCmd>();
    cmd->kind = CmdKind::DeletePatch;
    cmd->index = idx;
    cmd->file = req.queryParam("file");
    if (!needFile(cmd->file)) return;
    const CmdResult r = dispatchToUi(cmd);
    resp.status = r.httpStatus;
    resp.body = r.jsonBody;
    return;
  }
  if (m == "POST" && parsePathIndex(p, "/api/patches/", "/meta", idx)) {
    json j;
    if (!parseBody(j)) return;
    auto cmd = std::make_shared<PendingCmd>();
    cmd->kind = CmdKind::UpdateMeta;
    cmd->index = idx;
    cmd->file = jsonStr(j, "file");
    if (!needFile(cmd->file)) return;
    cmd->name = jsonStr(j, "name");
    cmd->category = jsonStr(j, "category");
    cmd->author = jsonStr(j, "author");
    if (j.contains("tags") && j["tags"].is_array()) {
      if (j["tags"].size() > static_cast<size_t>(og::kMaxTags)) {
        resp.status = 400;
        resp.body = "{\"ok\":false,\"error\":\"too many tags (max 8)\"}";
        return;
      }
      for (const auto& t : j["tags"]) {
        if (t.is_string()) cmd->tags.push_back(t.get<std::string>());
      }
    }
    const CmdResult r = dispatchToUi(cmd);
    resp.status = r.httpStatus;
    resp.body = r.jsonBody;
    return;
  }
  if (m == "POST" && parsePathIndex(p, "/api/patches/", "/favorite", idx)) {
    json j;
    if (!parseBody(j)) return;
    auto cmd = std::make_shared<PendingCmd>();
    cmd->kind = CmdKind::SetFavorite;
    cmd->index = idx;
    cmd->file = jsonStr(j, "file");
    cmd->flag1 = jsonBool(j, "favorite", false);
    const CmdResult r = dispatchToUi(cmd);
    resp.status = r.httpStatus;
    resp.body = r.jsonBody;
    return;
  }
  if (m == "POST" && parsePathIndex(p, "/api/patches/", "/audition", idx)) {
    json j;
    if (!parseBody(j)) return;
    auto cmd = std::make_shared<PendingCmd>();
    cmd->kind = CmdKind::AuditionPatch;
    cmd->index = idx;
    cmd->file = jsonStr(j, "file");
    const CmdResult r = dispatchToUi(cmd);
    resp.status = r.httpStatus;
    resp.body = r.jsonBody;
    return;
  }

  // FILES mutating endpoints
  if (m == "POST" && p == "/api/files/rename") {
    handleFileRename(req, resp);
    return;
  }
  if (m == "DELETE" && p == "/api/files") {
    handleFileDelete(req, resp);
    return;
  }
  if (m == "POST" && p == "/api/files/restore") {
    handleFileRestore(req, resp);
    return;
  }
  if (m == "POST" && p == "/api/files/move") {  // v0.99.8
    handleFileMove(req, resp);
    return;
  }
  if (m == "POST" && p == "/api/files/mkdir") {
    handleFolderMake(req, resp);
    return;
  }
  if (m == "POST" && p == "/api/files/rmdir") {
    handleFolderRemove(req, resp);
    return;
  }
  if (m == "POST" && p == "/api/missing/find") {
    handleMissingFind(req, resp);
    return;
  }
  if (m == "POST" && p == "/api/missing/relink") {
    handleMissingRelink(req, resp);
    return;
  }
  if (m == "POST" && p == "/api/cards/import") {
    handleCardImport(req, resp);
    return;
  }

  // PANEL mutating endpoints
  if (m == "POST" && p == "/api/panel/batch") {
    handlePostPanelBatch(req, resp);
    return;
  }
  if (m == "POST" && p == "/api/panel/structure") {
    handlePostPanelStructure(req, resp);
    return;
  }
  if (m == "POST" && p == "/api/panel/live") {
    handlePostPanelLive(req, resp);
    return;
  }

  // WAVES mutating endpoints (v0.99.2)
  if (m == "POST" && p == "/api/waves/slot") {
    handlePostWavesSlot(req, resp);
    return;
  }
  if (m == "POST" && p == "/api/waves/table_maker") {
    handlePostWavesTableMaker(req, resp);
    return;
  }
  if (m == "POST" && p == "/api/waves/sample_edit") {
    handlePostWavesSampleEdit(req, resp);
    return;
  }

  // PC keyboard playing (v0.99.6)
  if (m == "POST" && p == "/api/keys") {
    handlePostKeys(req, resp);
    return;
  }

  // ENV mutating endpoint (v0.99.3)
  if (m == "POST" && p == "/api/env/edit") {
    handlePostEnvEdit(req, resp);
    return;
  }

  // Image Filter CURVE mutating endpoint (v0.99.7)
  if (m == "POST" && p == "/api/curve/edit") {
    handlePostCurveEdit(req, resp);
    return;
  }

  // PAINT mutating endpoints (v0.99.4)
  if (m == "POST" && p == "/api/paint/begin") {
    handlePostPaintBegin(req, resp);
    return;
  }
  if (m == "POST" && p == "/api/paint/stroke") {
    handlePostPaintStroke(req, resp);
    return;
  }
  if (m == "POST" && p == "/api/paint/commit") {
    handlePostPaintCommit(req, resp);
    return;
  }
  if (m == "POST" && p == "/api/paint/develop") {
    handlePostPaintDevelop(req, resp);
    return;
  }
  if (m == "POST" && p == "/api/paint/preset") {
    handlePostPaintPreset(req, resp);
    return;
  }
  if (m == "POST" && p == "/api/paint/end") {
    handlePostPaintEnd(req, resp);
    return;
  }

  resp.status = 404;
  resp.body = "{\"ok\":false,\"error\":\"not found\"}";
}

// --- Saving (v0.99.29, S1) --------------------------------------------------

std::shared_ptr<WebServer::SaveAnswer> WebServer::saveAnswer(const std::string& key, bool make, bool& made) {
  made = false;
  std::lock_guard<std::mutex> lk(saveIdMu_);
  for (const auto& a : saveAnswers_)
    if (a->key == key) return a;
  if (!make) return nullptr;
  // The last few: a page asks about the save it just made.
  for (auto it = saveAnswers_.begin(); it != saveAnswers_.end() && saveAnswers_.size() >= 16;)
    it = (*it)->over ? saveAnswers_.erase(it) : it + 1;
  auto a = std::make_shared<SaveAnswer>();
  a->key = key;
  saveAnswers_.push_back(a);
  made = true;
  return a;
}

// GET /api/save?id=: {saving:true}, or {saving:false, status, result} with the
// answer the save got; 404: no such save came here (or it is long ago).
void WebServer::handleGetSave(const HttpRequest& req, const std::string& session, HttpResponse& resp) {
  resp.setHeader("Cache-Control", "no-store");
  const std::string id = req.queryParam("id");
  bool made = false;
  const std::shared_ptr<SaveAnswer> a = validSaveId(id) ? saveAnswer(session + " " + id, false, made) : nullptr;
  if (!a) {
    resp.status = 404;
    resp.body = "{\"ok\":false,\"error\":\"no such save\"}";
    return;
  }
  std::lock_guard<std::mutex> lk(saveIdMu_);
  resp.status = 200;
  if (!a->over) {
    resp.body = "{\"saving\":true}";
    return;
  }
  json result = json::parse(a->body, nullptr, false);
  if (result.is_discarded()) result = json::object();
  resp.body = jsonDumpSafe(json{{"saving", false}, {"status", a->status}, {"result", std::move(result)}});
}

bool WebServer::getsInTheWay(CmdKind k) {
  switch (k) {
    case CmdKind::LoadPatch:
    case CmdKind::StepPatch:
    case CmdKind::NewPatch:
    case CmdKind::SavePatch:
    case CmdKind::DuplicatePatch:
    case CmdKind::DeletePatch:
    case CmdKind::UpdateMeta:
    case CmdKind::RenameFile:
    case CmdKind::RestorePatch:
    case CmdKind::ImportCard:
    case CmdKind::MoveMaterial:
    case CmdKind::RandomPatch:
    case CmdKind::UndoRandomPatch:
      return true;
    default:
      return false;
  }
}

WebServer::CmdResult WebServer::savingResult() {
  return CmdResult{409, "{\"ok\":false,\"saving\":true,\"error\":\"a file is being saved\"}"};
}

void WebServer::refuseSaving(HttpResponse& resp) {
  const CmdResult r = savingResult();
  resp.status = r.httpStatus;
  resp.body = r.jsonBody;
}

std::string WebServer::saveFailedBody(const char* what) {
  return json{{"ok", false},
              {"saveFailed", true},
              {"what", what},
              {"reason", og::writeFaultName(og::writeFault())},
              {"error", "not written"}}
      .dump();
}

void WebServer::saveFailed(HttpResponse& resp, const char* what, const std::string& err, int status) {
  std::fprintf(stderr, "web: %s: %s\n", what, err.c_str());
  resp.status = status;
  resp.body = saveFailedBody(what);
}

WebServer::CmdResult WebServer::saveLater(PendingCmd& cmd) {
  CmdResult r;
  r.later = true;
  // (Without background edits the save is over already.)
  const std::shared_ptr<PendingCmd> c = cmd.shared_from_this();
  if (std::none_of(lateAnswers_.begin(), lateAnswers_.end(), [&](const auto& a) { return a.first == c; }))
    savingCmds_.push_back(c);
  return r;
}

void WebServer::answerLater(const std::shared_ptr<PendingCmd>& cmd, CmdResult r) {
  savingCmds_.erase(std::remove(savingCmds_.begin(), savingCmds_.end(), cmd), savingCmds_.end());
  lateAnswers_.emplace_back(cmd, std::move(r));
}

bool WebServer::sendLateAnswers() {
  if (lateAnswers_.empty()) return false;
  for (auto& a : lateAnswers_) a.first->promise.set_value(std::move(a.second));
  lateAnswers_.clear();
  return true;
}

void WebServer::letAnswersGo(int ms) const {
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  while (http_.activeWorkers() > 0 && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(5));
}

// --- Static / Font / Lang / Auth Handlers -----------------------------------

void WebServer::handleStatic(const HttpRequest& req, HttpResponse& resp) const {
  if (cfg_.paths.webDir.empty()) {
    resp.status = 500;
    resp.body = "{\"ok\":false,\"error\":\"web assets directory not found\"}";
    return;
  }
  const std::string file = (req.path == "/" || req.path == "/index.html") ? "index.html"
                           : (req.path == "/style.css")                   ? "style.css"
                           : (req.path == "/theme.js")                    ? "theme.js"
                           : (req.path == "/panel.js")                    ? "panel.js"
                           : (req.path == "/waves.js")                    ? "waves.js"
                           : (req.path == "/env.js")                      ? "env.js"
                           : (req.path == "/paint.js")                    ? "paint.js"
                           : (req.path == "/keys.js")                     ? "keys.js"
                           : (req.path == "/curve.js")                    ? "curve.js"
                                                                          : "app.js";
  const std::string full = og::joinPath(cfg_.paths.webDir, file);
  std::error_code ec;
  if (!fs::is_regular_file(full, ec)) {
    resp.status = 404;
    resp.body = "{\"ok\":false,\"error\":\"asset missing\"}";
    return;
  }
  resp.status = 200;
  if (file == "index.html") {
    // v0.99.8.1: the page names its files with the stamp ("/app.js?v=..."),
    // so a page of a new version never mixes in files kept from an old one;
    // the page itself is never kept (a restored tab asks for it again).
    std::string html;
    if (!og::readTextFile(full, html)) {
      resp.status = 500;
      resp.body = "{\"ok\":false,\"error\":\"asset unreadable\"}";
      return;
    }
    const std::string stamp = assetStamp();
    const std::string mark = "__OG_ASSETS__";
    for (size_t at = html.find(mark); at != std::string::npos; at = html.find(mark, at + stamp.size()))
      html.replace(at, mark.size(), stamp);
    resp.body = std::move(html);
    resp.contentType = "text/html; charset=utf-8";
    resp.setHeader("Content-Security-Policy", kUiCsp);
    resp.setHeader("X-Frame-Options", "DENY");
    resp.setHeader("Referrer-Policy", "no-referrer");
    resp.setHeader("Cache-Control", "no-store");
    return;
  }
  resp.filePath = full;
  if (file == "style.css") {
    resp.contentType = "text/css; charset=utf-8";
  } else {
    resp.contentType = "application/javascript; charset=utf-8";
  }
  resp.setHeader("Cache-Control", "no-cache");
}

std::string WebServer::assetStamp() const {
  // FNV-1a over the version and each file's name, size and time of change.
  uint64_t h = 1469598103934665603ULL;
  auto mix = [&h](const std::string& s) {
    for (unsigned char c : s) {
      h ^= c;
      h *= 1099511628211ULL;
    }
    h ^= 0xFFu;
    h *= 1099511628211ULL;
  };
  mix(og::config::kVersion);
  auto addFile = [&](const std::string& path) {
    std::error_code ec;
    const uint64_t size = fs::file_size(path, ec);
    if (ec) return;
    const auto t = fs::last_write_time(path, ec);
    if (ec) return;
    mix(path);
    mix(std::to_string(size));
    mix(std::to_string(static_cast<long long>(t.time_since_epoch().count())));
  };
  if (!cfg_.paths.webDir.empty())
    for (const char* f : {"index.html", "style.css", "theme.js", "app.js", "panel.js", "waves.js", "env.js", "paint.js", "keys.js", "curve.js"})
      addFile(og::joinPath(cfg_.paths.webDir, f));
  for (const std::string& dir : {cfg_.langDir, cfg_.paths.factoryDir.empty() ? std::string() : og::joinPath(cfg_.paths.factoryDir, "Lang")})
    if (!dir.empty())
      for (const char* f : {"en.json", "ja.json", "zh-Hans.json", "zh-Hant.json"}) addFile(og::joinPath(dir, f));
  char buf[32];
  std::snprintf(buf, sizeof buf, "%012llx", static_cast<unsigned long long>(h & 0xFFFFFFFFFFFFULL));
  return std::string(og::config::kVersion) + "-" + buf;
}

void WebServer::handleFont(const HttpRequest& req, HttpResponse& resp) const {
  const std::string name = req.path.substr(7);  // after "/fonts/"
  if (cfg_.fontDir.empty() || !isSafeSingleFilename(name)) {
    resp.status = 404;
    resp.body = "{\"ok\":false,\"error\":\"font not found\"}";
    return;
  }
  // Serve only lightweight Latin display/mono TTF fonts; CJK text uses OS fonts
  // to avoid 4-8 MB OTF transfers saturating Wi-Fi workers on Cardputer Zero.
  const bool isLatinTtf = (name == "JetBrainsMono-Regular.ttf" || name == "JetBrainsMono-Bold.ttf" ||
                           name == "SpaceGrotesk-Medium.ttf" || name == "SpaceGrotesk-Bold.ttf");
  if (!isLatinTtf) {
    resp.status = 404;
    resp.body = "{\"ok\":false,\"error\":\"font not served\"}";
    return;
  }
  const std::string full = og::joinPath(cfg_.fontDir, name);
  std::error_code ec;
  if (!fs::is_regular_file(full, ec)) {
    resp.status = 404;
    resp.body = "{\"ok\":false,\"error\":\"font not found\"}";
    return;
  }
  resp.status = 200;
  resp.filePath = full;
  resp.contentType = "font/ttf";
  resp.setHeader("Cache-Control", "public, max-age=86400");
}

void WebServer::handleLang(const HttpRequest& req, HttpResponse& resp) const {
  const std::string name = req.path.substr(6);  // after "/lang/"
  if (!isSafeSingleFilename(name) || name.size() <= 5 || name.substr(name.size() - 5) != ".json") {
    resp.status = 404;
    resp.body = "{\"ok\":false,\"error\":\"language file not found\"}";
    return;
  }
  std::error_code ec;
  const std::string userPath = cfg_.langDir.empty() ? std::string() : og::joinPath(cfg_.langDir, name);
  const std::string factoryLangDir =
      cfg_.paths.factoryDir.empty() ? std::string() : og::joinPath(cfg_.paths.factoryDir, "Lang");
  const std::string factoryPath = factoryLangDir.empty() ? std::string() : og::joinPath(factoryLangDir, name);
  const bool hasUser = !userPath.empty() && !og::isLink(fs::path(userPath)) &&
                       fs::is_regular_file(userPath, ec) &&
                       og::insideReal(fs::path(cfg_.langDir), fs::path(userPath));
  ec.clear();
  const bool hasFactory = !factoryPath.empty() && !og::isLink(fs::path(factoryPath)) &&
                          fs::is_regular_file(factoryPath, ec) &&
                          og::insideReal(fs::path(factoryLangDir), fs::path(factoryPath));
  if (!hasUser && !hasFactory) {
    resp.status = 404;
    resp.body = "{\"ok\":false,\"error\":\"language file not found\"}";
    return;
  }
  // store-deb (STORE_PLAN 3.3): the program's own language file (the factory
  // copy) wins, as on the device (ui::setProgramLangDir); the data folder's
  // Lang/ only adds languages. A user file older than the program can no
  // longer hide new sentences, so no merging is needed.
  resp.status = 200;
  resp.filePath = hasFactory ? factoryPath : userPath;
  resp.contentType = "application/json; charset=utf-8";
  resp.setHeader("Cache-Control", "no-cache");
}

void WebServer::handleHello(const HttpRequest& req, HttpResponse& resp) {
  og::WebSessionInfo sinfo;
  const std::string tok = req.cookie(kSessionCookieName);
  const bool authed = !tok.empty() && sessions_.authenticate(tok, 0, &sinfo);
  WebStatus st = status();
  std::string deviceLang = "en";
  std::string deviceTheme = "glow";
  {
    std::lock_guard<std::mutex> lk(snapMu_);
    deviceLang = snap_.language;
    deviceTheme = snap_.uiTheme;
  }
  json j = {
      {"ok", true},
      {"device", st.deviceName},
      {"version", og::config::kVersion},
      {"assets", assetStamp()},  // v0.99.8.1: the page compares it with the one it was given
      {"authenticated", authed},
      {"sessionLabel", authed ? sinfo.label : ""},
      {"deviceLanguage", deviceLang},
      {"deviceTheme", deviceTheme},
      {"lanUrl", st.lanUrl},
      {"mdnsUrl", st.mdnsUrl},
      {"capabilities", {{"patches", true}, {"files", true}, {"panel", true}, {"waves", true}, {"env", true}, {"paint", true}}},
  };
  resp.status = 200;
  resp.body = j.dump();
  resp.setHeader("Cache-Control", "no-store");
}

void WebServer::handleLogin(const HttpRequest& req, HttpResponse& resp) {
  const int64_t steadySec = steadyNowSec();
  const auto res = limiter_.reserve(req.remoteIp, steadySec);
  if (!res.allowed) {
    resp.status = 429;
    resp.setHeader("Retry-After", std::to_string(res.retryAfterSec));
    json j = {{"ok", false}, {"error", "too many failed attempts"}, {"retryAfter", res.retryAfterSec}};
    resp.body = jsonDumpSafe(j);
    return;
  }

  if (req.body.size() > 1024) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"request body too large\"}";
    return;
  }

  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  std::string givenPin = jsonStr(j, "pin");
  // Allow user to type spaces or hyphens between PIN digits ("482 915").
  givenPin.erase(std::remove_if(givenPin.begin(), givenPin.end(), [](char c) { return c == ' ' || c == '-'; }),
                 givenPin.end());

  std::string expectedPin;
  {
    std::lock_guard<std::mutex> lk(statusMu_);
    expectedPin = status_.pin;
  }
  if (givenPin.size() != 6 || !og::constantTimeEqual(givenPin, expectedPin)) {
    resp.status = 401;
    resp.body = "{\"ok\":false,\"error\":\"invalid PIN\"}";
    return;
  }

  limiter_.refund(req.remoteIp, res.token);
  const std::string label = og::summarizeUserAgent(req.header("user-agent"));
  const int64_t wallNowSec = static_cast<int64_t>(std::time(nullptr));
  const std::string rawToken = sessions_.create(label, wallNowSec);
  bumpStatusVersion();

  resp.status = 200;
  resp.setHeader("Set-Cookie",
                 std::string(kSessionCookieName) + "=" + rawToken +
                     "; HttpOnly; SameSite=Strict; Path=/; Max-Age=" +
                     std::to_string(og::WebSessionStore::kSessionMaxAgeSec));
  resp.setHeader("Cache-Control", "no-store");
  resp.body = jsonDumpSafe(json{{"ok", true}, {"label", label}});
}

void WebServer::handleLogout(const HttpRequest& req, HttpResponse& resp) {
  const std::string tok = req.cookie(kSessionCookieName);
  og::WebSessionInfo info;
  if (!tok.empty() && sessions_.authenticate(tok, 0, &info)) {
    sessions_.revoke(info.id);
    bumpStatusVersion();
  }
  resp.status = 200;
  resp.setHeader("Set-Cookie", std::string(kSessionCookieName) + "=; HttpOnly; SameSite=Strict; Path=/; Max-Age=0");
  resp.body = "{\"ok\":true}";
}

// --- Read-Only Patch & State Handlers ---------------------------------------

void WebServer::handleGetState(HttpResponse& resp) const {
  std::lock_guard<std::mutex> lk(snapMu_);
  resp.status = 200;
  resp.body = buildStateJsonLocked();
  resp.setHeader("Cache-Control", "no-store");
}

void WebServer::handleGetPatches(HttpResponse& resp) const {
  std::lock_guard<std::mutex> lk(snapMu_);
  resp.status = 200;
  resp.body = buildPatchesJsonLocked();
  resp.setHeader("Cache-Control", "no-store");
}

void WebServer::handlePatchThumb(int idx, HttpResponse& resp) const {
  std::string patchFile;
  {
    std::lock_guard<std::mutex> lk(snapMu_);
    if (idx < 0 || idx >= static_cast<int>(snap_.patches.size())) {
      resp.status = 404;
      resp.body = "{\"ok\":false,\"error\":\"patch not found\"}";
      return;
    }
    patchFile = snap_.patches[static_cast<size_t>(idx)].file;
  }
  const std::string thumb = og::thumbnailPath(cfg_.paths.dataDir, patchFile);
  std::error_code ec;
  if (!fs::is_regular_file(thumb, ec)) {
    resp.status = 404;
    resp.body = "{\"ok\":false,\"error\":\"thumbnail not ready\"}";
    return;
  }
  resp.status = 200;
  resp.filePath = thumb;
  resp.contentType = "image/png";
  resp.setHeader("Content-Security-Policy", kSandboxCsp);
  resp.setHeader("Cache-Control", "private, max-age=3600");
}

void WebServer::handlePatchDownload(int idx, const std::string& file, HttpResponse& resp) const {
  std::string fileName;
  {
    std::lock_guard<std::mutex> lk(snapMu_);
    if (!file.empty()) {  // v0.99.29 (R4): the page's number may be old, the name is not
      const auto it = std::find_if(snap_.patches.begin(), snap_.patches.end(),
                                   [&](const PatchSnap& s) { return s.fileName == file; });
      idx = it == snap_.patches.end() ? -1 : static_cast<int>(it - snap_.patches.begin());
    }
    if (idx < 0 || idx >= static_cast<int>(snap_.patches.size())) {
      resp.status = 404;
      resp.body = "{\"ok\":false,\"error\":\"patch not found\"}";
      return;
    }
    fileName = snap_.patches[static_cast<size_t>(idx)].fileName;
  }
  const og::WebPathResult chk = og::validateWebPath(cfg_.paths, "Patches/" + fileName, og::WebAccess::Read);
  if (!chk.ok) {
    resp.status = 403;
    resp.body = "{\"ok\":false,\"error\":\"invalid patch path\"}";
    return;
  }
  resp.status = 200;
  resp.filePath = chk.fullPath;
  resp.contentType = "application/json; charset=utf-8";
  resp.setHeader("Content-Disposition", "attachment; filename=\"" + sanitizeDownloadFilename(fileName) + "\"");
  resp.setHeader("Content-Security-Policy", kSandboxCsp);
  resp.setHeader("Cache-Control", "no-store");
}

// --- UI Thread Command Bridge -----------------------------------------------

WebServer::CmdResult WebServer::dispatchToUi(std::shared_ptr<PendingCmd> cmd) {
  auto fut = cmd->promise.get_future();
  {
    std::lock_guard<std::mutex> lk(cmdMu_);
    if (stopping_.load(std::memory_order_acquire) || !http_.running()) {
      return CmdResult{503, "{\"ok\":false,\"error\":\"server stopped\"}"};
    }
    if (cmdQueue_.size() >= 16) return CmdResult{503, "{\"ok\":false,\"error\":\"command queue full\"}"};
    cmdQueue_.push_back(cmd);
  }
  wakeUi();  // v0.99.9.2: run it in this frame, not the next
  if (fut.wait_for(std::chrono::seconds(4)) != std::future_status::ready) {
    // v0.99.29 (R3): not begun yet: it never will be. Begun: its true answer.
    int st = PendingCmd::Queued;
    if (cmd->state.compare_exchange_strong(st, PendingCmd::Abandoned)) {
      std::lock_guard<std::mutex> lk(cmdMu_);
      cmdQueue_.erase(std::remove(cmdQueue_.begin(), cmdQueue_.end(), cmd), cmdQueue_.end());
      return CmdResult{503, "{\"ok\":false,\"error\":\"device busy\"}"};
    }
  }
  return fut.get();
}

// v0.99.29 (R4): a page's list can be older than the device's, and the same
// number then means another patch. True: `file` was given and it is not the
// patch at `index`.
bool WebServer::stalePatch(const PendingCmd& cmd, const og::ui::Synth& synth, CmdResult& r) {
  if (cmd.file.empty()) return false;
  const bool save = cmd.kind == CmdKind::SavePatch;
  if (save && !cmd.flag1) return false;  // SAVE AS: a new file
  const int i = save ? synth.patchIndex() : cmd.index;
  const auto& lib = synth.library();
  if (i >= 0 && i < static_cast<int>(lib.size()) &&
      fs::path(lib[static_cast<size_t>(i)].file).filename().string() == cmd.file)
    return false;
  r.httpStatus = 409;
  r.jsonBody = "{\"ok\":false,\"stale\":true,\"error\":\"the patch list has changed\"}";
  return true;
}

WebServer::CmdResult WebServer::executeOnUi(PendingCmd& cmd, og::ui::Synth& synth, double ms) {
  CmdResult r;
  if (getsInTheWay(cmd.kind) && synth.saving()) return savingResult();  // v0.99.29 (S1)
  if (stalePatch(cmd, synth, r)) return r;
  switch (cmd.kind) {
    case CmdKind::LoadPatch: {
      if (cmd.index < 0 || cmd.index >= synth.patchCount()) {
        r.httpStatus = 404;
        r.jsonBody = "{\"ok\":false,\"error\":\"patch not found\"}";
        return r;
      }
      if (synth.edited() && !cmd.flag1) {
        r.httpStatus = 409;
        r.jsonBody = "{\"ok\":false,\"unsaved\":true,\"error\":\"unsaved edits\"}";
        return r;
      }
      std::string err;
      if (!synth.requestPatch(cmd.index, &err)) {
        r.httpStatus = 500;
        r.jsonBody = json{{"ok", false}, {"error", err.empty() ? "cannot load patch" : err}}.dump();
        return r;
      }
      r.mutatedState = true;
      r.jsonBody = json{{"ok", true}, {"index", cmd.index}, {"loading", synth.loading()}}.dump();
      return r;
    }

    case CmdKind::StepPatch: {
      const int n = synth.patchCount();
      if (n <= 0) {
        r.httpStatus = 404;
        r.jsonBody = "{\"ok\":false,\"error\":\"no patches\"}";
        return r;
      }
      if (synth.edited() && !cmd.flag1) {
        r.httpStatus = 409;
        r.jsonBody = "{\"ok\":false,\"unsaved\":true,\"error\":\"unsaved edits\"}";
        return r;
      }
      const int cur = synth.pendingIndex();
      int next = 0;
      if (cur < 0) next = cmd.dir < 0 ? (n - 1) : 0;
      else next = (cur + cmd.dir + n) % n;
      std::string err;
      if (!synth.requestPatch(next, &err)) {
        r.httpStatus = 500;
        r.jsonBody = json{{"ok", false}, {"error", err}}.dump();
        return r;
      }
      r.mutatedState = true;
      r.jsonBody = json{{"ok", true}, {"index", next}}.dump();
      return r;
    }

    case CmdKind::NewPatch: {
      if (synth.edited() && !cmd.flag1) {
        r.httpStatus = 409;
        r.jsonBody = "{\"ok\":false,\"unsaved\":true,\"error\":\"unsaved edits\"}";
        return r;
      }
      synth.newPatch();
      r.mutatedState = true;
      r.jsonBody = "{\"ok\":true,\"name\":\"INIT\"}";
      return r;
    }

    case CmdKind::RandomPatch: {
      if (synth.edited() && !cmd.flag1) {
        r.httpStatus = 409;
        r.jsonBody = "{\"ok\":false,\"unsaved\":true,\"error\":\"unsaved edits\"}";
        return r;
      }
      synth.generateRandomPatch();
      r.mutatedState = true;
      r.jsonBody = jsonDumpSafe(json{
          {"ok", true},
          {"name", synth.patchName()},
          {"randomHistory", synth.randomHistoryCount()},
      });
      return r;
    }

    case CmdKind::UndoRandomPatch: {
      if (synth.undoRandomLosesEdits() && !cmd.flag1) {  // v0.99.29 (R2): asks only when edits would be lost
        r.httpStatus = 409;
        r.jsonBody = "{\"ok\":false,\"unsaved\":true,\"error\":\"unsaved edits\"}";
        return r;
      }
      if (!synth.undoRandomPatch()) {
        r.httpStatus = 400;
        r.jsonBody = "{\"ok\":false,\"error\":\"no previous random patch\"}";
        return r;
      }
      r.mutatedState = true;
      r.jsonBody = jsonDumpSafe(json{
          {"ok", true},
          {"name", synth.patchName()},
          {"randomHistory", synth.randomHistoryCount()},
      });
      return r;
    }

    case CmdKind::SavePatch: {
      std::string cleanName = cmd.name;
      while (!cleanName.empty() && (cleanName.front() == ' ' || cleanName.front() == '\t')) cleanName.erase(cleanName.begin());
      while (!cleanName.empty() && (cleanName.back() == ' ' || cleanName.back() == '\t')) cleanName.pop_back();
      if (cleanName.empty()) {
        r.httpStatus = 400;
        r.jsonBody = "{\"ok\":false,\"error\":\"patch name cannot be empty\"}";
        return r;
      }
      if (!cmd.category.empty() && og::patchCategoryIndex(cmd.category) < 0) {
        r.httpStatus = 400;
        r.jsonBody = "{\"ok\":false,\"error\":\"invalid category\"}";
        return r;
      }
      std::vector<std::string> cleanTags;
      for (const std::string& t : cmd.tags) {
        if (cleanTags.size() >= static_cast<size_t>(og::kMaxTags)) break;
        if (!og::validTag(t)) {
          r.httpStatus = 400;
          r.jsonBody = "{\"ok\":false,\"error\":\"invalid tag (a-z, 0-9, '-' up to 16 chars)\"}";
          return r;
        }
        if (std::find(cleanTags.begin(), cleanTags.end(), t) == cleanTags.end()) cleanTags.push_back(t);
      }

      const bool wantOverwrite = cmd.flag1;
      if (wantOverwrite && (synth.patchIndex() < 0 || synth.meta().factory)) {
        r.httpStatus = 403;
        r.jsonBody = json{{"ok", false},
                          {"factory", synth.meta().factory},
                          {"error", synth.meta().factory ? "factory patch cannot be overwritten" : "unsaved patch must use Save As"}}
                         .dump();
        return r;
      }

      // Check factory seed protection for Save As targets too.
      og::ui::Synth::SaveRequest sr;
      sr.name = cleanName;
      sr.category = cmd.category;
      sr.tags = cleanTags;
      sr.author = cmd.author;
      sr.overwrite = wantOverwrite;
      sr.favorite = cmd.favMode;

      // For Save As with non-ASCII names (whose stem falls back to "patch"),
      // if target collides and !replace, write directly to a unique file path
      // ("patch_2.json", ...) instead of failing or overwriting another patch.
      const std::string targetPath = synth.saveTarget(sr);
      const std::string targetRel = "Patches/" + fs::path(targetPath).filename().string();
      if (!wantOverwrite && og::isFactorySeedPath(cfg_.paths, targetRel)) {
        r.httpStatus = 403;
        r.jsonBody = "{\"ok\":false,\"factory\":true,\"error\":\"cannot overwrite factory patch file\"}";
        return r;
      }

      const bool unique = !wantOverwrite && !cmd.flag2 && og::patchFileStem(cleanName) == "patch";
      bool exists = false;
      const std::shared_ptr<PendingCmd> self = cmd.shared_from_this();
      // v0.99.29 (S1): written by the disk thread, answered when it is there.
      const bool begun = synth.startSavePatch(
          sr, cmd.flag2, unique,
          [this, self, &synth](bool ok, const std::string&) {
            CmdResult a;
            if (ok) {
              a.mutatedLibrary = a.mutatedState = true;
              a.jsonBody = jsonDumpSafe(json{{"ok", true}, {"index", synth.patchIndex()}, {"name", synth.patchName()}, {"edited", synth.edited()}});
            } else {
              a.httpStatus = 500;
              a.jsonBody = saveFailedBody("save");
            }
            answerLater(self, std::move(a));
          },
          &saveOwner_, &exists);
      if (begun) return saveLater(cmd);
      if (!exists) return savingResult();
      r.httpStatus = 409;
      r.jsonBody = json{{"ok", false}, {"exists", true}, {"file", fs::path(targetPath).filename().string()},
                        {"error", "patch file already exists"}}
                       .dump();
      return r;
    }

    case CmdKind::DuplicatePatch: {
      if (cmd.index < 0 || cmd.index >= synth.patchCount()) {
        r.httpStatus = 404;
        r.jsonBody = "{\"ok\":false,\"error\":\"invalid patch index\"}";
        return r;
      }
      // app/patch_manage::duplicatePatchFile() on the disk thread (v0.99.29, S1).
      const std::shared_ptr<PendingCmd> self = cmd.shared_from_this();
      const bool begun = synth.startDuplicatePatch(
          cmd.index,
          [this, self, &synth](bool ok, int newIdx, const std::string& newName, const std::string&) {
            CmdResult a;
            if (ok) {
              a.mutatedLibrary = true;
              const auto& lib = synth.library();
              a.jsonBody = jsonDumpSafe(json{{"ok", true}, {"index", newIdx}, {"name", newName},
                                             {"file", newIdx >= 0 && newIdx < static_cast<int>(lib.size())
                                                          ? fs::path(lib[static_cast<size_t>(newIdx)].file).filename().string()
                                                          : std::string()}});
            } else {
              a.httpStatus = 500;
              a.jsonBody = saveFailedBody("copy");
            }
            answerLater(self, std::move(a));
          },
          &saveOwner_);
      return begun ? saveLater(cmd) : savingResult();
    }

    case CmdKind::DeletePatch: {
      // Reuses the exact app/patch_manage::deletePatchFile() via Synth::deletePatch().
      bool isFactory = false;
      std::string err;
      og::clearWriteFault();
      if (!synth.deletePatch(cmd.index, &isFactory, &err)) {
        r.httpStatus = isFactory ? 403 : ((cmd.index < 0 || cmd.index >= synth.patchCount()) ? 404 : 500);
        if (r.httpStatus == 500) {
          std::fprintf(stderr, "web: delete: %s\n", err.c_str());
          r.jsonBody = saveFailedBody("delete");
          return r;
        }
        r.jsonBody = json{{"ok", false}, {"factory", isFactory}, {"error", err.empty() ? "delete failed" : err}}.dump();
        return r;
      }
      r.mutatedLibrary = true;
      r.mutatedState = true;
      markFilesMutated("Trash", false);
      r.jsonBody = json{{"ok", true}, {"currentIndex", synth.patchIndex()}, {"edited", synth.edited()}}.dump();
      return r;
    }

    case CmdKind::UpdateMeta: {
      if (cmd.index < 0 || cmd.index >= synth.patchCount()) {
        r.httpStatus = 404;
        r.jsonBody = "{\"ok\":false,\"error\":\"patch not found\"}";
        return r;
      }
      const auto& lib = synth.library();
      const std::string targetFile = lib[static_cast<size_t>(cmd.index)].file;
      const std::string rel = "Patches/" + fs::path(targetFile).filename().string();
      if (lib[static_cast<size_t>(cmd.index)].meta.factory || og::isFactorySeedPath(cfg_.paths, rel)) {
        r.httpStatus = 403;
        r.jsonBody = "{\"ok\":false,\"factory\":true,\"error\":\"factory patch cannot be modified\"}";
        return r;
      }

      // v0.99.29 (S1): written by the disk thread; the patch loaded gets its name
      // and meta without being loaded again.
      const std::shared_ptr<PendingCmd> self = cmd.shared_from_this();
      auto ur = std::make_shared<og::UpdatePatchMetaResult>();
      const bool begun = synth.startSave(
          [ur, targetFile, name = cmd.name, category = cmd.category, tags = cmd.tags, author = cmd.author](std::string& err) {
            *ur = og::updatePatchMetadataFile(targetFile, name, category, tags, author);
            err = ur->error;
            return ur->ok;
          },
          [this, self, ur, targetFile, &synth](bool ok, const std::string& err) {
            CmdResult a;
            if (ok) {
              const std::string name(ur->patch.name.data());
              const bool loaded = targetFile == synth.patchFile();
              synth.patchMetaWritten(targetFile, ur->meta, name);
              synth.rescanLibrary({targetFile});
              a.mutatedLibrary = true;
              a.mutatedState = loaded;
              a.jsonBody = jsonDumpSafe(json{{"ok", true}, {"name", name}, {"category", ur->meta.category},
                                             {"tags", ur->meta.tags}, {"author", ur->meta.author}});
            } else {
              const bool disk = og::writeFault() != og::WriteFault::None;  // else what was asked for is not allowed
              a.httpStatus = ur->isFactory ? 403 : (disk ? 500 : 400);
              a.jsonBody = disk ? saveFailedBody("save") : jsonDumpSafe(json{{"ok", false}, {"factory", ur->isFactory}, {"error", err}});
            }
            answerLater(self, std::move(a));
          },
          &saveOwner_);
      return begun ? saveLater(cmd) : savingResult();
    }

    case CmdKind::SetFavorite: {
      if (cmd.index < 0 || cmd.index >= synth.patchCount()) {
        r.httpStatus = 404;
        r.jsonBody = "{\"ok\":false,\"error\":\"patch not found\"}";
        return r;
      }
      synth.setFavorite(cmd.index, cmd.flag1);
      r.mutatedLibrary = true;
      r.jsonBody = json{{"ok", true}, {"index", cmd.index}, {"favorite", synth.favorite(cmd.index)}}.dump();
      return r;
    }

    case CmdKind::AuditionPatch: {
      if (cmd.index < 0 || cmd.index >= synth.patchCount()) {
        r.httpStatus = 404;
        r.jsonBody = "{\"ok\":false,\"error\":\"patch not found\"}";
        return r;
      }
      synth.auditionPatch(cmd.index);
      webAuditionActive_ = true;
      webAuditionIndex_ = cmd.index;
      // Start the 1.8 s auto-stop timer only once the patch finishes preparing
      // and begins sounding on the audio thread.
      auditionStopAtMs_ = -1.0;
      r.mutatedState = true;
      const char* stStr = synth.auditionPlaying() ? "playing" : synth.auditionLoading() ? "loading" : "idle";
      r.jsonBody = json{{"ok", true}, {"index", cmd.index}, {"status", stStr}}.dump();
      return r;
    }

    case CmdKind::StopAudition: {
      synth.endAudition();
      webAuditionActive_ = false;
      webAuditionIndex_ = -1;
      auditionStopAtMs_ = -1.0;
      r.mutatedState = true;
      r.jsonBody = "{\"ok\":true}";
      return r;
    }

    case CmdKind::RenameFile:
    case CmdKind::RestorePatch:
    case CmdKind::ImportCard:
    case CmdKind::MoveMaterial:        // v0.99.8
    case CmdKind::MissingCommand:  // v0.99.8
      return executeFileUiCommand(cmd, synth);

    case CmdKind::PanelStructure:
      return executePanelStructureCommand(cmd, synth, ms);

    case CmdKind::WaveCommand:
      return executeWaveCommand(cmd, synth, ms);

    case CmdKind::EnvCommand:
      return executeEnvCommand(cmd, synth);

    case CmdKind::PaintCommand:
      return executePaintCommand(cmd, synth);

    case CmdKind::KeysCommand:
      return executeKeysCommand(cmd, synth, ms);

    case CmdKind::CurveCommand:
      return executeCurveCommand(cmd, synth);
  }
  r.httpStatus = 400;
  r.jsonBody = "{\"ok\":false,\"error\":\"unknown command\"}";
  return r;
}

bool WebServer::pumpUi(og::ui::Synth& synth, double ms, int cpuPercent, float peakL, float peakR) {
  if (!http_.running()) return false;

  bool anyMutated = false;
  if (auditionStopAtMs_ > 0.0 && ms >= auditionStopAtMs_) {
    auditionStopAtMs_ = -1.0;
    webAuditionActive_ = false;
    webAuditionIndex_ = -1;
    if (synth.auditioning()) {
      synth.endAudition();
      anyMutated = true;
    }
  }

  bool anyLibMutated = false;
  std::deque<std::shared_ptr<PendingCmd>> batch;
  {
    std::lock_guard<std::mutex> lk(cmdMu_);
    batch.swap(cmdQueue_);
  }
  for (auto& cmd : batch) {
    int st = PendingCmd::Queued;
    if (!cmd->state.compare_exchange_strong(st, PendingCmd::Running)) continue;  // v0.99.29 (R3): answered "busy"
    CmdResult res;
    try {
      res = executeOnUi(*cmd, synth, ms);
    } catch (const std::exception& ex) {
      std::fprintf(stderr, "og_zero: web ui command error: %s\n", ex.what());
      res = CmdResult{500, "{\"ok\":false,\"error\":\"internal server error\"}"};
    } catch (...) {
      std::fprintf(stderr, "og_zero: web ui command error: unknown exception\n");
      res = CmdResult{500, "{\"ok\":false,\"error\":\"internal server error\"}"};
    }
    if (res.later) continue;  // v0.99.29 (S1): answered when its file is on the disk
    if (res.mutatedState) anyMutated = true;
    if (res.mutatedLibrary) anyLibMutated = true;
    cmd->promise.set_value(std::move(res));
  }
  for (const auto& a : lateAnswers_) {
    if (a.second.mutatedState) anyMutated = true;
    if (a.second.mutatedLibrary) anyLibMutated = true;
  }

  try {
    if (drainPanelEdits(synth, ms)) anyMutated = true;
    pumpWebKeys(synth, ms);
    refreshSnapshot(synth, ms, cpuPercent, peakL, peakR, anyMutated || anyLibMutated);
    pumpPanelLive(synth, ms);
    pumpPaint(synth);
  } catch (const std::exception& ex) {
    std::fprintf(stderr, "og_zero: web ui pump error: %s\n", ex.what());
  } catch (...) {
    std::fprintf(stderr, "og_zero: web ui pump error: unknown exception\n");
  }
  sendLateAnswers();
  return anyMutated || anyLibMutated;
}

void WebServer::refreshState(og::ui::Synth& synth, double ms, int cpuPercent, float peakL, float peakR) {
  if (!http_.running()) return;
  try {
    refreshSnapshot(synth, ms, cpuPercent, peakL, peakR, false);
  } catch (const std::exception& ex) {
    std::fprintf(stderr, "og_zero: web refresh error: %s\n", ex.what());
  } catch (...) {
    std::fprintf(stderr, "og_zero: web refresh error: unknown exception\n");
  }
}

void WebServer::refreshSnapshot(og::ui::Synth& synth, double ms, int cpuPercent, float peakL, float peakR,
                                bool forceBroadcast) {
  const auto aState = synth.auditionState();
  const int aIdx = synth.auditionTargetIndex();
  if (webAuditionActive_) {
    if (aState == og::ui::Synth::AuditionState::Playing) {
      if (auditionStopAtMs_ < 0.0 || aIdx != webAuditionIndex_) {
        webAuditionIndex_ = aIdx;
        auditionStopAtMs_ = ms + 1800.0;
      }
    } else if (aState == og::ui::Synth::AuditionState::Loading) {
      auditionStopAtMs_ = -1.0;
    } else {
      webAuditionActive_ = false;
      webAuditionIndex_ = -1;
      auditionStopAtMs_ = -1.0;
    }
  }
  const char* aStateStr = aState == og::ui::Synth::AuditionState::Playing   ? "playing"
                          : aState == og::ui::Synth::AuditionState::Loading ? "loading"
                                                                            : "idle";
  const uint32_t aErrSeq = synth.auditionErrorSeq();
  const std::string& aErr = synth.auditionError();

  const uint64_t libSig = hashLibrarySig(synth);
  const bool libChanged = !snapInitialized_ || libSig != lastUiLibSig_;
  bool stateChanged = forceBroadcast || libChanged;

  std::string stateEvent;
  std::string libEvent;
  {
    std::lock_guard<std::mutex> lk(snapMu_);
    const std::string curTheme = og::uiThemeName(synth.device().uiTheme);
    if (snap_.patchIndex != synth.patchIndex() || snap_.patchName != synth.patchName() ||
        snap_.edited != synth.edited() || snap_.loading != synth.loading() || snap_.saving != synth.saving() ||
        snap_.auditionState != aStateStr || snap_.auditionIndex != aIdx || snap_.auditionErrorSeq != aErrSeq ||
        std::fabs(snap_.tempo - synth.tempo()) > 0.05 || snap_.language != synth.language() ||
        snap_.uiTheme != curTheme || snap_.randomHistory != synth.randomHistoryCount() ||
        snap_.voices != synth.shownVoices() || snap_.maxVoices != synth.voiceCount()) {
      stateChanged = true;
    }

    {  // v0.99.8: counted again only when the patch or the files changed (it looks at the disk)
      const uint64_t fv = filesVersion_.load(std::memory_order_relaxed);
      if (!synth.loading() && (synth.patchRevision() != missingPatchRev_ || fv != missingFilesVer_)) {
        missingPatchRev_ = synth.patchRevision();
        missingFilesVer_ = fv;
        const int n = static_cast<int>(synth.missingFiles().size());
        if (n != snap_.missing) stateChanged = true;
        snap_.missing = n;
      }
    }
    snap_.patchIndex = synth.patchIndex();
    snap_.patchName = synth.patchName();
    snap_.patchFile = synth.patchFile().empty() ? std::string() : fs::path(synth.patchFile()).filename().string();
    snap_.edited = synth.edited();
    snap_.factory = synth.meta().factory;
    snap_.loading = synth.loading();
    snap_.saving = synth.saving();
    snap_.auditionState = aStateStr;
    snap_.auditionIndex = aIdx;
    snap_.auditionError = aErr;
    snap_.auditionErrorSeq = aErrSeq;
    snap_.tempo = synth.tempo();
    snap_.voices = synth.shownVoices();
    snap_.maxVoices = synth.voiceCount();
    snap_.stepPos = synth.arp() ? synth.engine().display().stepPosition() : -1;
    snap_.randomHistory = synth.randomHistoryCount();
    snap_.cpuPercent = cpuPercent;
    snap_.peakL = peakL;
    snap_.peakR = peakR;
    snap_.language = synth.language();
    snap_.uiTheme = curTheme;
    snap_.author = synth.author();
    snap_.patchAuthor = synth.meta().author;
    snap_.category = synth.meta().category;
    snap_.tags = synth.meta().tags;
    snap_.favorite = (snap_.patchIndex >= 0 && synth.favorite(snap_.patchIndex));

    if (libChanged) {
      lastUiLibSig_ = libSig;
      ++snap_.libraryVersion;
      const auto& lib = synth.library();
      snap_.patches.clear();
      snap_.patches.reserve(lib.size());
      std::error_code ec;
      anyThumbMissing_ = false;
      for (size_t i = 0; i < lib.size(); ++i) {
        const auto& e = lib[i];
        PatchSnap ps;
        ps.index = static_cast<int>(i);
        ps.key = synth.patchKey(ps.index);
        ps.file = e.file;
        ps.fileName = fs::path(e.file).filename().string();
        ps.name = e.name;
        ps.category = e.meta.category;
        ps.tags = e.meta.tags;
        ps.author = e.meta.author;
        ps.appVersion = e.meta.appVersion;
        ps.factory = e.meta.factory;
        ps.favorite = synth.favorite(ps.index);
        for (int c = 0; c < 3; ++c) {
          ps.enabled[c] = e.facts.enabled[c];
          ps.modes[c] = og::ui::modeShortName(e.facts.modes[c]);
        }
        ps.voices = e.facts.voices;
        ps.material = e.facts.material;
        ps.imu = e.facts.imu;
        ps.camera = e.facts.camera;
        ps.mtime = e.mtime;
        const std::string thumb = og::thumbnailPath(cfg_.paths.dataDir, e.file);
        ps.hasThumb = fs::is_regular_file(thumb, ec);
        if (!ps.hasThumb) anyThumbMissing_ = true;
        snap_.patches.push_back(std::move(ps));
      }
      lastThumbScanMs_ = ms;
      libEvent = json{{"libraryVersion", snap_.libraryVersion}, {"count", snap_.patches.size()}}.dump();
    } else if (anyThumbMissing_ && (ms - lastThumbScanMs_ >= 1000.0)) {
      // Poll for newly rendered background thumbnails once per second ONLY while
      // at least one patch is still missing its cached thumbnail.
      lastThumbScanMs_ = ms;
      std::error_code ec;
      bool anyFound = false;
      bool stillMissing = false;
      for (PatchSnap& ps : snap_.patches) {
        if (ps.hasThumb) continue;
        const std::string thumb = og::thumbnailPath(cfg_.paths.dataDir, ps.file);
        if (fs::is_regular_file(thumb, ec)) {
          ps.hasThumb = true;
          anyFound = true;
        } else {
          stillMissing = true;
        }
      }
      anyThumbMissing_ = stillMissing;
      if (anyFound) {
        ++snap_.libraryVersion;
        stateChanged = true;
        libEvent = json{{"libraryVersion", snap_.libraryVersion}, {"count", snap_.patches.size()}}.dump();
      }
    }

    snapInitialized_ = true;
    const bool meterDue = (ms - lastMeterBroadcastMs_ >= 120.0) && http_.sseClientCount() > 0;
    if (stateChanged || meterDue) {
      lastMeterBroadcastMs_ = ms;
      stateEvent = buildStateJsonLocked();
    }
  }

  if (!libEvent.empty()) http_.broadcastSse("library", libEvent);
  if (!stateEvent.empty()) http_.broadcastSse("state", stateEvent);
  syncPanelSnapshot(synth, ms, false);
}

std::string WebServer::buildStateJsonLocked() const {
  json j = {
      {"patchIndex", snap_.patchIndex},
      {"patchName", snap_.patchName},
      {"patchFile", snap_.patchFile},
      {"missing", snap_.missing},
      {"edited", snap_.edited},
      {"factory", snap_.factory},
      {"favorite", snap_.favorite},
      {"loading", snap_.loading},
      {"saving", snap_.saving},
      {"auditionState", snap_.auditionState},
      {"auditionIndex", snap_.auditionIndex},
      {"auditionError", snap_.auditionError},
      {"auditionErrorSeq", snap_.auditionErrorSeq},
      {"tempo", snap_.tempo},
      {"voices", snap_.voices},
      {"maxVoices", snap_.maxVoices},
      {"cpuPercent", snap_.cpuPercent},
      {"peakL", snap_.peakL},
      {"peakR", snap_.peakR},
      {"language", snap_.language},
      {"theme", snap_.uiTheme},
      {"author", snap_.author},
      {"patchAuthor", snap_.patchAuthor},
      {"category", snap_.category},
      {"tags", snap_.tags},
      {"libraryVersion", snap_.libraryVersion},
      {"filesVersion", filesVersion_.load(std::memory_order_relaxed)},
      {"panelRev", snap_.panelRev},
      {"stepPos", snap_.stepPos},
      {"randomHistory", snap_.randomHistory},
  };
  return jsonDumpSafe(j);
}

std::string WebServer::buildPatchesJsonLocked() const {
  json arr = json::array();
  for (const PatchSnap& p : snap_.patches) {
    json modes = json::array();
    json en = json::array();
    for (int c = 0; c < 3; ++c) {
      en.push_back(p.enabled[c]);
      modes.push_back(p.modes[c]);
    }
    arr.push_back({
        {"index", p.index},
        {"key", p.key},
        {"file", p.fileName},
        {"name", p.name},
        {"category", p.category},
        {"tags", p.tags},
        {"author", p.author},
        {"appVersion", p.appVersion},
        {"factory", p.factory},
        {"favorite", p.favorite},
        {"enabled", en},
        {"modes", modes},
        {"voices", p.voices},
        {"material", p.material},
        {"imu", p.imu},
        {"camera", p.camera},
        {"mtime", p.mtime},
        {"hasThumb", p.hasThumb},
    });
  }
  json cats = json::array();
  for (int i = 0; i < og::kPatchCategoryCount; ++i) cats.push_back(og::kPatchCategories[i]);
  json modeOrder = json::array();  // the names of patches[].modes in the order the filter shows them
  for (const og::SynthMode m : og::kModeOrder) modeOrder.push_back(og::ui::modeShortName(m));
  json root = {
      {"ok", true},
      {"libraryVersion", snap_.libraryVersion},
      {"currentIndex", snap_.patchIndex},
      {"edited", snap_.edited},
      {"categories", cats},
      {"modeOrder", modeOrder},
      {"patches", arr},
  };
  return jsonDumpSafe(root);
}

}  // namespace og::platform
