// ORIGENESIS Web Editor server and UI-thread bridge (v0.99.0, SPEC 13, 19).
// - Runs strictly when Web Editor is ON (nullptr / 0 memory / 0 threads when OFF).
// - Never touches Engine or Synth directly from HTTP worker threads: all mutating
//   operations go through a command queue drained on the UI thread in pumpUi(),
//   reusing the exact same Synth / app/patch_manage / app/paths functions as the
//   device UI.
// - Provides PIN auth (6-digit CSPRNG, IP sliding-window rate limit), HttpOnly +
//   SameSite=Strict Cookie sessions, Host header validation, SSE live updates,
//   static asset/font/lang streaming from disk, and full PATCHES API.
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "http_server.h"
#include "input/keys.h"
#include "material.h"
#include "paint_image.h"
#include "patch_card.h"
#include "paths.h"
#include "synth.h"
#include "web_security.h"

namespace og::ui {
class KeyRouter;
}

namespace og::platform {

struct WebServerConfig {
  og::AppPaths paths;
  std::string fontDir;
  std::string langDir;
  std::string bindAddr = "0.0.0.0";
  int port = 8910;
  bool wifiKeepalive = false;
  std::string fixedPinForTest;  // empty in production -> CSPRNG 6-digit PIN
  uint64_t reserveFreeBytes = 32ULL * 1024 * 1024;  // minimum free disk space left after uploads (32 MiB)
  int liveTimeoutMs = 5000;  // auto-expire /api/panel/live subscriptions if no keepalive arrives (ms)
  int paintIdleEndMs = 180000;  // v0.99.4: a PAINT session unused this long is ended (its copies released)
  // v0.99.9.2: called (on an HTTP thread) when something waits for the UI
  // thread's pumpUi: the program wakes its frame wait so the command does not
  // wait for the next frame (up to 33 ms). Empty: no wake (the tests).
  std::function<void()> uiWake;
};

struct WebStatus {
  bool running = false;
  int port = 0;
  std::string lanIp;
  std::string lanUrl;        // "http://192.168.1.20:8910" or "http://localhost:8910"
  std::string mdnsUrl;       // "http://cardputerzero.local:8910" (empty when none)
  std::string deviceName;    // "CardputerZERO" or "ORIGENESIS Simulator"
  std::string pin;           // 6 digits, e.g. "482915"
  std::string error;         // non-empty when start() failed (e.g. port in use)
  int rememberedCount = 0;
  int activeClients = 0;     // active SSE connections
  std::string latestClient;  // most recently seen browser label
  uint32_t version = 0;      // increments whenever any status field changes
};

class WebServer {
 public:
  WebServer();
  ~WebServer();
  WebServer(const WebServer&) = delete;
  WebServer& operator=(const WebServer&) = delete;

  bool start(const WebServerConfig& cfg, std::string* error = nullptr);
  void stop();
  // v0.99.29 (S1): the program is about to end: requests that would change
  // something are answered 503 from now on; those running get their answers.
  void beginClosing() { closing_.store(true, std::memory_order_release); }
  // Before stop(): the answers just given leave (at most `ms`).
  void letAnswersGo(int ms) const;

  bool running() const { return http_.running(); }
  int boundPort() const { return http_.boundPort(); }

  // Called once per UI frame from Session on the UI thread. Drains queued Web
  // commands against `synth` and refreshes the read-only state/library snapshot
  // (pushing SSE events when state or meters change). Returns true if any patch
  // or library change occurred.
  bool pumpUi(og::ui::Synth& synth, double ms, int cpuPercent, float peakL, float peakR);
  // Refreshes snapshot and pushes SSE immediately after Synth::pollLoad() so
  // async audition state transitions reach browsers on the same UI frame.
  void refreshState(og::ui::Synth& synth, double ms, int cpuPercent, float peakL, float peakR);
  // Returns true once whenever a Web file operation (upload/rename/delete)
  // changed materials on disk, so Session can mark the device SMP screen dirty.
  bool takeFilesDirty() { return filesDirtyForDevice_.exchange(false, std::memory_order_acq_rel); }

  // Device UI actions (called from UI thread).
  std::string regeneratePin();
  int revokeAllSessions();
  WebStatus status() const;
  int liveSubscriberCount() const;

  // v0.99.6: playing from the PC's keyboard. The device's KeyRouter gives the
  // notes (layout, octave, transpose, scale lock); set before the first pumpUi.
  void setKeyRouter(og::ui::KeyRouter* r) { keyRouter_ = r; }
  // Ends every note the Web started (UI thread; before stop()).
  void releaseWebKeys(og::ui::Synth& synth);

 private:
  enum class CmdKind {
    LoadPatch,
    StepPatch,
    NewPatch,
    SavePatch,
    DuplicatePatch,
    DeletePatch,
    UpdateMeta,
    SetFavorite,
    AuditionPatch,
    StopAudition,
    RenameFile,
    RestorePatch,
    ImportCard,
    PanelStructure,
    WaveCommand,
    EnvCommand,
    PaintCommand,  // v0.99.4
    KeysCommand,   // v0.99.6
    CurveCommand,  // v0.99.7
    MoveMaterial,  // v0.99.8 (not MoveFile: a Windows macro)
    MissingCommand,  // v0.99.8: "list" / "relink"
    RandomPatch,     // v0.99.28: POST /api/patches/random
    UndoRandomPatch, // v0.99.28: POST /api/patches/random_undo
  };

  struct CmdResult {
    int httpStatus = 200;
    std::string jsonBody;
    bool mutatedLibrary = false;
    bool mutatedState = false;
    bool later = false;  // v0.99.29 (S1): a save was started; answerLater() has the result
  };

  struct PendingCmd : std::enable_shared_from_this<PendingCmd> {
    // v0.99.29 (R3): the UI thread takes a waiting command (Running) or the
    // HTTP thread gives it up (Abandoned): what was answered as "busy" is
    // never run afterwards.
    enum State : int { Queued, Running, Abandoned };
    std::atomic<int> state{Queued};
    CmdKind kind = CmdKind::LoadPatch;
    int index = -1;
    std::string file;  // v0.99.29 (R4): the patch meant (its file's name); "" not given
    int dir = 0;
    bool flag1 = false;  // force / overwrite / favorite
    bool flag2 = false;  // replace
    int favMode = 0;
    std::string name, category, author;
    std::string path, newName;
    std::vector<std::string> tags;
    og::CardReadResult cardResult;
    int ch = 0, slot = 0, valInt = 0;  // PanelStructure
    int val2 = 0, val3 = 0, val4 = 0, val5 = 0;
    float valFloat = 0.0f;
    float valFloat2 = 0.0f;
    std::string textVal;
    std::vector<std::string> paths;
    std::shared_ptr<og::MipWave> waveObj;
    og::EnvelopeDef envVal;
    // v0.99.4 PAINT: painted grids (undeveloped / developed) and develop edits.
    std::shared_ptr<const og::ImageGrid> imgSrc, imgDev;
    og::DevelopSettings devVal;
    std::vector<std::array<float, 3>> devEdits;  // panel, row, value
    std::vector<std::array<float, 2>> curvePts;
    bool hasCurve = false;
    struct WebKeyEv {  // v0.99.6 / v0.99.27: device key OR direct MIDI note (0..127)
      uint8_t key = 0;
      int8_t note = -1;
      bool down = false;
    };
    std::vector<WebKeyEv> keyEvents;                  // v0.99.6 / v0.99.27
    og::SlotCurve slotCurve;                          // v0.99.7: the Image Filter CURVE
    std::promise<CmdResult> promise;
  };

  struct PatchSnap {
    int index = 0;
    std::string key;
    std::string file;      // full path on disk
    std::string fileName;  // basename
    std::string name;
    std::string category;
    std::vector<std::string> tags;
    std::string author;
    std::string appVersion;
    bool factory = false;
    bool favorite = false;
    bool enabled[3] = {false, false, false};
    std::string modes[3];
    int voices = 1;
    bool material = false;
    bool imu = false;
    bool camera = false;
    long long mtime = 0;
    bool hasThumb = false;
  };

  struct StateSnap {
    int patchIndex = -1;
    std::string patchName;
    std::string patchFile;
    int missing = 0;  // v0.99.8: material the patch names that cannot be read
    bool edited = false;
    bool factory = false;
    bool favorite = false;
    bool loading = false;
    bool saving = false;  // v0.99.29 (S1): a file is being saved (by the device or a browser)
    std::string auditionState = "idle";  // "idle" | "loading" | "playing"
    int auditionIndex = -1;
    std::string auditionError;
    uint32_t auditionErrorSeq = 0;
    double tempo = 120.0;
    int voices = 0;
    int maxVoices = 16;
    int cpuPercent = -1;
    float peakL = 0.0f;
    float peakR = 0.0f;
    std::string language = "en";
    std::string uiTheme = "glow";  // v0.99.25: SET > DISPLAY THEME
    std::string author;
    std::string patchAuthor;
    std::string category;
    std::vector<std::string> tags;
    uint64_t libraryVersion = 0;
    uint64_t panelRev = 0;
    int stepPos = -1;
    int randomHistory = 0;  // v0.99.28: undoable random patch count (0..8)
    std::vector<PatchSnap> patches;
  };

  // Coalesced real-time parameter edit queued from POST /api/panel/batch (web_panel.cpp).
  enum class PanelEditType : uint8_t {
    ModeParam = 0,
    SlotParam = 1,
    AmpParam = 2,
    FxParam = 3,
    LfoField = 4,
    MatrixAmt = 5,
    ChanMute = 6,
    FxBypass = 7,
    FxDry = 8,
    ArpParam = 9,
    GlitchParam = 10,
    StepField = 11,
    Tempo = 12,
    KeyField = 13,
    TapeField = 14,
    LoopField = 15,
    PatchCommon = 16,
    EnvField = 17,
    ChanSplit = 18,
  };

  struct PanelEdit {
    PanelEditType type = PanelEditType::ModeParam;
    uint8_t a = 0;  // ch / unit / slot / step
    uint8_t b = 0;  // proc slot
    uint8_t i = 0;  // param index / field
    float value = 0.0f;
    std::string clientId;
    uint64_t seq = 0;
  };

  static constexpr uint64_t panelEditKey(PanelEditType t, uint8_t a, uint8_t b, uint8_t i) {
    return (static_cast<uint64_t>(t) << 24) | (static_cast<uint64_t>(a) << 16) |
           (static_cast<uint64_t>(b) << 8) | static_cast<uint64_t>(i);
  }

  struct PanelSnap {
    bool initialized = false;
    uint64_t panelRev = 0;
    uint64_t synthPatchRev = 0;
    int patchIndex = -1;
    std::string patchName;
    bool edited = false;
    double tempo = 120.0;
    og::Patch patch;
    std::array<bool, 3> muted{};
    std::array<bool, og::kFxCount> fxBypass{};
    bool dry = false;
    og::ArpSettings arp;
    og::StepPattern step;
    int stepSlot = 0;
    og::GlitchSettings glitch;
    og::TapeStopSettings tapeStop;
    bool tapeHeld = false;
    og::LooperSettings looper;
    int maxVoices = og::config::kMaxVoices;
    int effectiveVoices = 1;
    std::array<std::string, og::config::kNumModSlots> matrixSrc;
    std::array<std::string, og::config::kNumModSlots> matrixDst;
    std::array<std::string, og::config::kNumModSlots> matrixVia;
  };

  void handleRequest(const HttpRequest& req, HttpResponse& resp);
  bool handleStreamRequest(const HttpRequest& req, uint64_t contentLength, HttpBodyReader& reader, HttpResponse& resp);
  bool checkHost(const HttpRequest& req, HttpResponse& resp) const;
  bool checkAuth(const HttpRequest& req, HttpResponse& resp, og::WebSessionInfo* outInfo = nullptr);
  bool checkCsrf(const HttpRequest& req, HttpResponse& resp) const;

  void handleStatic(const HttpRequest& req, HttpResponse& resp) const;
  // v0.99.8.1: the version and the screen files (JS, CSS, HTML, languages) as
  // one short stamp: index.html loads every file with "?v=<stamp>" and the
  // page compares it with /api/hello's to see that the device was updated.
  std::string assetStamp() const;
  void handleFont(const HttpRequest& req, HttpResponse& resp) const;
  void handleLang(const HttpRequest& req, HttpResponse& resp) const;
  void handleHello(const HttpRequest& req, HttpResponse& resp);
  void handleLogin(const HttpRequest& req, HttpResponse& resp);
  void handleLogout(const HttpRequest& req, HttpResponse& resp);
  void handleGetState(HttpResponse& resp) const;
  void handleGetPatches(HttpResponse& resp) const;
  void handlePatchThumb(int idx, HttpResponse& resp) const;
  void handlePatchDownload(int idx, const std::string& file, HttpResponse& resp) const;

  // FILES endpoints (implemented in web_files.cpp)
  void handleGetFiles(const HttpRequest& req, HttpResponse& resp);
  void handleFileDownload(const HttpRequest& req, HttpResponse& resp) const;
  void handleFilePeaks(const HttpRequest& req, HttpResponse& resp) const;
  void handleFileRename(const HttpRequest& req, HttpResponse& resp);
  void handleFileDelete(const HttpRequest& req, HttpResponse& resp);
  void handleFileRestore(const HttpRequest& req, HttpResponse& resp);
  void handleCardImport(const HttpRequest& req, HttpResponse& resp);
  // v0.99.8: folders of Samples/ / Tapes/ / Tables/, moving a material file,
  // and the playing patch's missing material (implemented in web_files.cpp).
  void handleFileMove(const HttpRequest& req, HttpResponse& resp);
  void handleFolderMake(const HttpRequest& req, HttpResponse& resp);
  void handleFolderRemove(const HttpRequest& req, HttpResponse& resp);
  void handleGetMissing(HttpResponse& resp);
  void handleMissingFind(const HttpRequest& req, HttpResponse& resp);
  void handleMissingRelink(const HttpRequest& req, HttpResponse& resp);
  og::MaterialDir getCachedMaterialDir(og::MaterialFolder folder, const std::string& sub, bool forceRefresh = false);
  CmdResult executeFileUiCommand(PendingCmd& cmd, og::ui::Synth& synth);
  void cleanupStalePartFiles() const;
  void buildFactorySeedIndex();
  bool isFactorySeedFast(const std::string& normalizedRel) const;
  void markFilesMutated(const std::string& folder, bool markDeviceSmp = true);
  og::MaterialUse getCachedMaterialUse();
  std::vector<og::MaterialFile> getCachedMaterialList(og::MaterialFolder folder, bool forceRefresh = false);

  // PANEL endpoints & SSE diff sync (implemented in web_panel.cpp)
  void handleGetPanelSchema(HttpResponse& resp) const;
  void handleGetPanelState(HttpResponse& resp) const;
  void handleGetPanelViz(HttpResponse& resp) const;
  void handleGetPanelImage(const HttpRequest& req, HttpResponse& resp) const;
  void handlePostPanelBatch(const HttpRequest& req, HttpResponse& resp);
  void handlePostPanelStructure(const HttpRequest& req, HttpResponse& resp);
  void handlePostPanelLive(const HttpRequest& req, HttpResponse& resp);
  CmdResult executePanelStructureCommand(PendingCmd& cmd, og::ui::Synth& synth, double ms);

  // WAVES endpoints (implemented in web_waves.cpp, v0.99.2)
  void handleGetWavesState(const HttpRequest& req, HttpResponse& resp);
  void handlePostWavesSlot(const HttpRequest& req, HttpResponse& resp);
  void handlePostWavesTableMaker(const HttpRequest& req, HttpResponse& resp);
  void handlePostWavesSampleEdit(const HttpRequest& req, HttpResponse& resp);
  CmdResult executeWaveCommand(PendingCmd& cmd, og::ui::Synth& synth, double ms);

  // ENV endpoints (implemented in web_env.cpp, v0.99.3)
  void handleGetEnvState(const HttpRequest& req, HttpResponse& resp) const;
  void handlePostEnvEdit(const HttpRequest& req, HttpResponse& resp);
  CmdResult executeEnvCommand(PendingCmd& cmd, og::ui::Synth& synth);

  // Image Filter CURVE endpoints (implemented in web_curve.cpp, v0.99.7)
  void handleGetCurveState(const HttpRequest& req, HttpResponse& resp) const;
  void handlePostCurveEdit(const HttpRequest& req, HttpResponse& resp);
  CmdResult executeCurveCommand(PendingCmd& cmd, og::ui::Synth& synth);

  // PAINT endpoints (implemented in web_paint.cpp, v0.99.4)
  void handleGetPaintState(const HttpRequest& req, HttpResponse& resp);
  void handleGetPaintDeveloped(const HttpRequest& req, HttpResponse& resp);
  void handlePostPaintBegin(const HttpRequest& req, HttpResponse& resp);
  void handlePostPaintStroke(const HttpRequest& req, HttpResponse& resp);
  void handlePostPaintCommit(const HttpRequest& req, HttpResponse& resp);
  void handlePostPaintDevelop(const HttpRequest& req, HttpResponse& resp);
  void handlePostPaintPreset(const HttpRequest& req, HttpResponse& resp);
  void handlePostPaintEnd(const HttpRequest& req, HttpResponse& resp);
  CmdResult executePaintCommand(PendingCmd& cmd, og::ui::Synth& synth);

  // PC keyboard playing (web_keys.cpp, v0.99.6)
  void handlePostKeys(const HttpRequest& req, HttpResponse& resp);
  CmdResult executeKeysCommand(PendingCmd& cmd, og::ui::Synth& synth, double ms);
  void pumpWebKeys(og::ui::Synth& synth, double ms);
  void pumpPaint(og::ui::Synth& synth);
  bool drainPanelEdits(og::ui::Synth& synth, double ms);
  void syncPanelSnapshot(og::ui::Synth& synth, double ms, bool forceFull);
  void pumpPanelLive(og::ui::Synth& synth, double ms);
  std::string buildPanelStateJsonLocked() const;
  void refreshImageGridSnaps(const og::ui::Synth& synth, const og::PatchResources* res, uint64_t resRev,
                             bool& anyChanged);
  std::string buildPanelVizJson(og::ui::Synth& synth, uint64_t rev);

  CmdResult dispatchToUi(std::shared_ptr<PendingCmd> cmd);
  // v0.99.9.2: cfg_.uiWake, when set.
  void wakeUi() const {
    if (cfg_.uiWake) cfg_.uiWake();
  }
  CmdResult executeOnUi(PendingCmd& cmd, og::ui::Synth& synth, double ms);
  // v0.99.29 (S1): one file is saved at a time. A command that would get in the
  // way of the save running is refused (409, "saving"); one that saves is
  // answered when its file is on the disk: executeOnUi() returns saveLater()
  // and the save's `done` calls answerLater().
  static bool getsInTheWay(CmdKind k);
  static CmdResult savingResult();
  static void refuseSaving(HttpResponse& resp);
  // v0.99.29: something could not be written (og::writeFault() of this thread:
  // why). The page says it in its own language from `what` ("save", "copy",
  // "delete", "rename", "move", "restore", "mkdir") and the reason; `err`, the
  // program's text with the file's place, goes to the log only.
  static std::string saveFailedBody(const char* what);
  static void saveFailed(HttpResponse& resp, const char* what, const std::string& err, int status = 500);
  CmdResult saveLater(PendingCmd& cmd);
  void answerLater(const std::shared_ptr<PendingCmd>& cmd, CmdResult r);
  bool sendLateAnswers();  // after the snapshot has what they tell
  // The save's name ("X-OG-Save"), given by the page: asked again, after a lost
  // connection, it gets the same answer instead of a second save, and GET
  // /api/save?id= tells how it went.
  struct SaveAnswer {
    std::string key;
    bool over = false;
    int status = 0;
    std::string body;
  };
  std::shared_ptr<SaveAnswer> saveAnswer(const std::string& key, bool make, bool& made);
  void handleGetSave(const HttpRequest& req, const std::string& session, HttpResponse& resp);
  void handleChange(const HttpRequest& req, HttpResponse& resp);
  static bool stalePatch(const PendingCmd& cmd, const og::ui::Synth& synth, CmdResult& r);

  std::string buildStateJsonLocked() const;
  std::string buildPatchesJsonLocked() const;
  void refreshSnapshot(og::ui::Synth& synth, double ms, int cpuPercent, float peakL, float peakR, bool forceBroadcast);
  void bumpStatusVersion();

  WebServerConfig cfg_;
  HttpServer http_;
  og::AttemptLimiter limiter_{5, 300, 256};
  og::WebSessionStore sessions_;

  mutable std::mutex statusMu_;
  WebStatus status_;
  std::vector<std::string> allowedHosts_;

  mutable std::mutex snapMu_;
  StateSnap snap_;
  bool snapInitialized_ = false;
  bool anyThumbMissing_ = false;
  uint64_t lastUiLibSig_ = 0;
  double lastThumbScanMs_ = -1e9;
  double lastMeterBroadcastMs_ = -1e9;
  double auditionStopAtMs_ = -1.0;
  bool webAuditionActive_ = false;
  int webAuditionIndex_ = -1;

  std::mutex cmdMu_;
  std::deque<std::shared_ptr<PendingCmd>> cmdQueue_;
  std::atomic<bool> stopping_{false};
  std::atomic<bool> closing_{false};
  // v0.99.29 (S1), UI thread only: commands whose save is running, and answers
  // to be sent with the next snapshot.
  og::ui::SaveOwner saveOwner_;
  std::vector<std::shared_ptr<PendingCmd>> savingCmds_;
  std::vector<std::pair<std::shared_ptr<PendingCmd>, CmdResult>> lateAnswers_;
  std::mutex saveIdMu_;
  std::condition_variable saveIdCv_;
  std::deque<std::shared_ptr<SaveAnswer>> saveAnswers_;

  // v0.99.6 PC keyboard playing (UI thread only): the note each key started
  // (-1 none), the other keys held (N / M / V / B, Z / X bend, Space sustain,
  // 8 GLITCH while pressed), and when the browser last sent keys.
  static constexpr double kKeysTimeoutMs = 3000.0;
  og::ui::KeyRouter* keyRouter_ = nullptr;
  std::array<int8_t, static_cast<size_t>(og::ui::Key::kCount)> webKeyNote_ = [] {
    std::array<int8_t, static_cast<size_t>(og::ui::Key::kCount)> a{};
    a.fill(-1);
    return a;
  }();
  std::array<bool, static_cast<size_t>(og::ui::Key::kCount)> webPitchHeld_{};
  std::array<bool, 128> webDirectNoteHeld_{};  // v0.99.27: direct MIDI notes (mouse/touch 3-oct/2-oct)
  bool webKeysHeld_ = false;
  double webKeysLastMs_ = 0.0;
  // The device's playing state as last sent on the SSE "keys" event (octave,
  // transpose, the keys' notes, ARP / LATCH / HOLD / GLITCH): sent again when
  // it changes, whoever changed it (the device's keys, MIDI Learn, the Web).
  std::string keysStateSent_;
  std::array<int64_t, 32> keysStateSig_{};
  bool keysStateSigSet_ = false;
  void webKeyRelease(og::ui::Synth& synth, og::ui::Key k);
  std::string keysStateJson(og::ui::Synth& synth) const;

  // FILES state, caches, and device SMP notification (web_files.cpp)
  static constexpr int kMaxConcurrentUploads = 2;
  std::mutex uploadBudgetMu_;
  uint64_t reservedUploadBytes_ = 0;
  int activeUploads_ = 0;
  std::atomic<uint64_t> filesVersion_{1};
  std::atomic<uint64_t> uploadSeq_{1};
  std::atomic<bool> filesDirtyForDevice_{false};

  mutable std::mutex useCacheMu_;
  og::MaterialUse useCache_;
  uint64_t useCacheLibVer_ = UINT64_MAX;
  uint64_t useCacheFilesVer_ = UINT64_MAX;

  struct MaterialListCache {
    uint64_t filesVer = 0;
    std::chrono::steady_clock::time_point fetchedAt{};
    bool valid = false;
    std::vector<og::MaterialFile> items;
  };
  struct PeakCacheEntry {
    std::string key;
    std::string jsonBody;
    uint64_t seq = 0;
  };
  mutable std::mutex peakCacheMu_;
  mutable std::vector<PeakCacheEntry> peakCache_;
  mutable uint64_t peakCacheSeq_ = 0;
  mutable std::mutex listCacheMu_;
  std::array<MaterialListCache, og::kMaterialFolders> listCache_{};
  struct MaterialDirCache {  // v0.99.8: one folder ("Samples/Drums")
    uint64_t filesVer = 0;
    std::chrono::steady_clock::time_point fetchedAt{};
    og::MaterialDir dir;
  };
  std::map<std::string, MaterialDirCache> dirCache_;  // at most 8 folders
  uint64_t missingPatchRev_ = UINT64_MAX;  // v0.99.8: snap_.missing was counted for this patch
  uint64_t missingFilesVer_ = UINT64_MAX;  // ... and these files
  std::unordered_set<std::string> factorySeedSet_;

  // PANEL state, coalescing edit queue, and SSE diff throttling (web_panel.cpp)
  mutable std::mutex panelMu_;
  PanelSnap panelSnap_;
  mutable std::string cachedSchemaJson_;
  std::string cachedVizJson_;
  uint64_t vizRev_ = 0;

  struct ImgGridSnap {
    uint64_t rev = 0;
    int w = 0;
    int h = 0;
    float aspect = 0.0f;
    std::vector<uint8_t> rgb;
  };
  std::array<ImgGridSnap, og::kNumImageSlots> imgGridSnaps_{};
  uint64_t imgSnapRevSeq_ = 0;
  uint64_t lastImgSnapResRev_ = ~uint64_t{0};
  std::array<uint64_t, og::kNumImageSlots> lastImgSnapPxRev_ = {~uint64_t{0}, ~uint64_t{0}, ~uint64_t{0}, ~uint64_t{0}};

  struct ImgPngCache {
    uint64_t rev = 0;
    std::vector<uint8_t> png;
    double encodeMs = 0.0;
  };
  mutable std::mutex imgPngMu_;
  mutable std::array<ImgPngCache, og::kNumImageSlots> imgPngCaches_{};

  std::mutex paramEditMu_;
  std::unordered_map<uint64_t, PanelEdit> pendingParamEdits_;
  bool pendingPerfCommit_ = false;

  // UI-thread-only tracking for PERF debounced persistence, SSE diffing, and viz cache.
  bool perfDirty_ = false;
  bool perfPatternDirty_ = false;
  double perfSaveDueMs_ = -1.0;
  std::unordered_map<uint64_t, std::pair<std::string, uint64_t>> webEditSource_;
  std::map<uint64_t, PanelEdit> pendingSseDiffs_;
  double lastParamSseMs_ = -1e9;
  uint64_t lastVizResourcesRev_ = ~uint64_t{0};  // v0.99.9.1: Synth::resourcesRevision() of the viz
  bool vizDirty_ = true;
  double lastVizSseMs_ = -1e9;
  std::unordered_map<const og::SampleData*, std::vector<int>> sampleVizPeakCache_;

  // PAINT (web_paint.cpp, v0.99.4): one painting session (one canvas) at a
  // time. The canvas (8-bit), its decoded-image twin and the last grid made
  // from it live here; strokes are applied under paintMu_ on the HTTP worker.
  struct PaintSession {
    bool active = false;
    uint64_t id = 0;
    int slot = -1;
    og::PaintLayout layout;
    std::vector<uint8_t> rgb8;
    og::ImageData img;
    std::shared_ptr<og::ImageGrid> grid;  // undeveloped, from `img`
    std::string source;  // what the slot names now ("" = empty, or the file written)
    std::string target;  // the paint file it is saved to ("" = a new name)
    uint64_t rev = 0, savedRev = 0;
    std::chrono::steady_clock::time_point used;  // begin / stroke / commit / develop
  };
  std::mutex paintMu_;
  PaintSession paint_;
  og::ImageDeveloper paintDeveloper_;
  std::atomic<uint64_t> paintSessionSeq_{1};
  // The session ended last and why ("left", "idle", "slot"): a stroke of it
  // is answered 409 with this reason, so the browser begins again quietly.
  uint64_t paintEndedId_ = 0;
  std::string paintEndedWhy_;
  // Set when a session ended: the UI thread returns free heap to the OS once.
  std::atomic<bool> paintTrimWanted_{false};
  // Commits in flight: the session already names the written file while the
  // UI thread has not yet pointed the slot at it (not a slot change).
  std::atomic<int> paintCommitting_{0};
  void endPaintLocked(const char* why);  // paintMu_ held
  std::string paintStaleBodyLocked(uint64_t sid) const;  // paintMu_ held
  // UI thread: what the last "paint" SSE event said.
  bool paintLastPending_ = false;
  uint64_t paintLastResRev_ = ~uint64_t{0};
  std::array<const og::ImageGrid*, og::kNumImageSlots> paintLastGrid_{};
  std::array<uint64_t, og::kNumImageSlots> paintGridSerial_{};
  std::array<uint64_t, og::kNumImageSlots> paintLastPixels_{};
  double paintLastEventMs_ = -1e9;
  // The image slots' develop settings and seeds as the UI thread has them now
  // (copied every pump and after a develop edit): strokes and commits develop
  // with these, never with an older snapshot.
  struct PaintDevelopNow {
    og::DevelopSettings develop;
    uint32_t seed = 1;
  };
  std::mutex paintDevMu_;
  std::array<PaintDevelopNow, og::kNumImageSlots> paintDevNow_{};
  void refreshPaintDevelop(const og::ui::Synth& synth);
  PaintDevelopNow paintDevelopNow(int slot);

  // 15 Hz PANEL/KNOBS live animation subscriptions (auto-expire after liveTimeoutMs).
  mutable std::mutex liveMu_;
  std::unordered_map<std::string, std::chrono::steady_clock::time_point> liveClients_;
  double lastLiveSseMs_ = -1e9;
  uint64_t lastLiveHash_ = 0;
  bool lastLiveHadMotion_ = false;
};

}  // namespace og::platform
