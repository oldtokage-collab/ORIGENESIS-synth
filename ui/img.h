// The IMG tab (UI_SPEC 11; v0.97, the mockups Img_Catalog / Img_Basic /
// Img_Curve and README_img.md): the image slots of the patch as a catalog
// and the develop module (SPEC 11.1).
// - Catalog: image:1..4 in frames (the developed picture, the file name,
//   FILE / CAMERA, the develop versions A, B ... = the slots holding the same
//   file, SPEC 19 #96), the selected slot's details on the right with USED BY
//   (where the patch uses it). Soft keys CAMERA (machines with a camera only),
//   FILE (a picture from Images/), COPY (the same file and develop into the
//   next free slot: a new version), DEVELOP (Enter), CLEAR (twice).
// - Develop: the picture on the left (developed; its histogram top right;
//   BEFORE held: the left half undeveloped), a panel on the right: BASIC,
//   CURVE, DETAIL, FX, CROP (the tabs on top). ESC goes up to the tabs
//   (←→ choose, Enter goes in) and from there back to the catalog; ◀ PANEL /
//   PANEL ▶ step the panel. ↑↓ choose a row, ←→ change it (Shift: big
//   steps), DEL resets it; RESET (twice) resets the panel; PRESET lists the
//   develop presets (Enter applies one; the first entry saves the current
//   settings as a new one). CURVE: ◀ PT / PT ▶ choose a point, ←→ its input,
//   ↑↓ its output, + PT / − PT add and remove points, DEL puts it back on
//   the diagonal.
// - Camera (v0.98.10.1, machines with a camera; SPEC 11, 19 #139): CAMERA
//   opens the finder (the live preview, 4:3, on the left; the name the photo
//   will get, its size, the self-timer and what the camera sees on the
//   right). SHOOT or ENTER takes the photo (TIMER: 3 s later) as
//   Images/Camera/CAM_001.jpg, CAM_002.jpg ...; then USE (ENTER) puts it in
//   the selected slot, DEVELOP puts it there and opens the develop module,
//   RETAKE (ESC) deletes it and goes back to the finder. ESC in the finder,
//   or leaving the tab, closes the camera (its program ends: no memory or
//   thread is left).
// The develop runs while the sound plays: the picture at once (this thread),
// the sound through Synth::setImageDevelop() (prepared on a worker thread).
// Works without an engine on a local patch (tests, tools).
#pragma once

#include <array>
#include <string>
#include <vector>

#include "camera.h"
#include "core/develop.h"
#include "core/patch.h"
#include "core/resources.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "input/text_input.h"
#include "synth.h"
#include "widgets.h"

namespace og::ui {

class ImgScreen {
 public:
  ImgScreen(Fonts& fonts, Synth* synth);

  void handle(const KeyAction& a, double ms);
  // Press / Repeat, and Release (BEFORE is on while its key is held).
  void softKey(int index, const KeyAction& a, double ms);
  SoftKeys softKeys() const;
  void draw(Canvas& c, double ms);
  bool update(double ms);  // true when the screen needs drawing
  bool textActive() const { return text_.active(); }  // naming a preset

  enum class View : uint8_t { Catalog, Develop, Camera, Shot };
  enum class Panel : uint8_t { Basic, Curve, Detail, Fx, Crop, kCount };
  static constexpr int kPanels = static_cast<int>(Panel::kCount);
  enum class Overlay : uint8_t { None, Files, Presets };
  struct State {
    int slot = 0;  // 0..3
    View view = View::Catalog;
    int panel = 0;
    bool tabs = false;  // the focus is on the panel tabs (ESC from a panel)
    std::array<int, kPanels> row{}, top{};
    int point = 0;  // CURVE: the selected point
    bool before = false;
    Overlay overlay = Overlay::None;
    int listRow = 0, listTop = 0;
    int clearArmed = -1;  // CLEAR pressed once on this slot
    bool resetArmed = false;
  };
  const State& state() const { return st_; }
  const std::string& message() const { return message_; }
  const og::Patch& patch() const;

  // From the CH screens (the image row of Image Synth / IMG FLT, WT's IMAGE):
  // the develop module of slot `slot` (0..3).
  void openDevelop(int slot);

  // Rows of a panel (BASIC 13, DETAIL 7, FX 6, CROP 8; CURVE 0).
  static int rowCount(Panel p);
  static std::string rowLabel(Panel p, int row);
  static std::string rowValue(Panel p, int row, const og::DevelopSettings& d);
  // Changes `d` by one step of row `row` (`big`: Shift); false at the end of its range.
  static bool stepRow(Panel p, int row, int dir, bool big, og::DevelopSettings& d);
  static void resetRow(Panel p, int row, og::DevelopSettings& d);
  // v0.99.4 (Web PAINT): a row as a number for sliders: its kind (0 bipolar,
  // 1 from 0, 2 DIRECTION 0..2, 3 FLIP 0 / 1), range, steps and default.
  struct RowInfo {
    int kind = 0;
    float lo = 0.0f, hi = 0.0f, step = 1.0f, big = 10.0f, def = 0.0f;
    int decimals = 0;
  };
  static RowInfo rowInfo(Panel p, int row);
  static float rowGet(Panel p, int row, const og::DevelopSettings& d);
  // Sets row `row` to `v` (clamped to its range and step; CROP keeps 1 % of
  // each pair of sides, like stepRow()). False if nothing changed.
  static bool rowSet(Panel p, int row, float v, og::DevelopSettings& d);
  // The version letter of a slot: slots holding the same file are A, B ... in
  // slot order (SPEC 19 #96); `count` = how many hold it.
  static char versionOf(const og::Patch& p, int slot, int* count = nullptr);
  // Where the patch uses image slot `slot` (0..3): "A IMAGE SYNTH",
  // "B SLOT 1 IMG FLT", "WAVE 3 (row 64)", "TABLE 2".
  static std::vector<std::string> usedBy(const og::Patch& p, int slot);
  // The preset whose settings equal `d` ("" if none; SPEC 19 #96).
  std::string presetName(const og::DevelopSettings& d);
  // v0.98.10.1: the machine's camera (none: the simulator, the Lite model;
  // UI_SPEC 13). Not owned; App owns start / stop and frame smoothing (v0.98.10.2).
  void setCamera(Camera* c) { camera_ = c; }
  bool cameraAvailable() const { return camera_ && camera_->present(); }
  // True while the finder is open or a photo is being saved (App keeps the camera running).
  bool cameraWanted() const { return st_.view == View::Camera || st_.view == View::Shot || shot_.saving; }
  // New smoothed preview frame and statistics from App (finder redraws at most kFinderFps).
  void feedCamera(const CameraFrame& frame, const CameraStats& stats, float hue, double ms);
  // The IMG tab is left: the finder closes (a photo already saved stays).
  void leave();
  // The finder / the photo just taken (tests, og_uishot).
  static constexpr double kTimerMs = 3000.0;
  const std::string& shotPath() const { return shot_.rel; }
  bool shotSaved() const { return shot_.saved; }
  const CameraStats& cameraStats() const { return camStats_; }

 private:
  struct Pic {
    std::string source;  // the file it was read from ("" = empty slot)
    uint64_t pixelsRev = 0;  // v0.99.4: Synth::imagePixelsRevision() when read
    bool ok = false;
    int width = 0, height = 0;  // the file's own size
    og::ImageGrid src;          // undeveloped (the sound's resolution)
    og::ImageGrid dev;          // developed with `devFor`
    og::DevelopSettings devFor;
    uint32_t seedFor = 0;
    bool devValid = false;
    og::ImageGrid uncropped;    // CROP: developed without the crop
    og::DevelopSettings uncroppedFor;
    bool uncroppedValid = false;
    std::array<float, 64> hist{};  // of `dev`, 0..1 (the highest bin = 1)
  };
  struct Preset {
    std::string name;
    og::DevelopSettings settings;
  };
  const og::DevelopSettings& develop() const { return patch().images[static_cast<size_t>(st_.slot)].develop; }
  void setDevelop(const og::DevelopSettings& d);
  void setSlot(int slot, const og::ImageSlot& s);
  Pic& pic(int slot);  // read / developed as needed
  void refreshPic(int slot);
  void scanFiles();
  void scanPresets();
  void handleCatalog(const KeyAction& a, Arrow ar);
  void handleDevelop(const KeyAction& a, Arrow ar);
  void handleCurve(const KeyAction& a, Arrow ar);
  void handleOverlay(const KeyAction& a, Arrow ar);
  void stepPanel(int dir);
  void copySlot();
  void clearSlot();
  void addPoint();
  void deletePoint();
  void savePreset(const std::string& name);
  SaveOwner saveOwner_;  // v0.99.29 (S1)
  void keepRowVisible();

  void drawCatalog(Canvas& c);
  // v0.98.10.1: the camera.
  void openCamera();
  void closeCamera();
  void pressShoot();  // SHOOT / ENTER: now, or start (or stop) the timer
  void shootNow();
  void retake();
  void useShot(bool develop);
  void handleCamera(const KeyAction& a);
  void drawCamera(Canvas& c, double ms);
  static void drawFrame(Canvas& c, const CameraFrame& f, const Rect& r);
  std::string cameraDir() const;
  void drawDevelop(Canvas& c);
  void drawTabs(Canvas& c);
  void drawPicture(Canvas& c, const Rect& box);
  void drawRows(Canvas& c);
  void drawCurve(Canvas& c);
  void drawOverlay(Canvas& c);
  void drawHistogram(Canvas& c, const Rect& r, const Pic& p, float alpha);
  // The grid's columns u0..u1 and rows v0..v1 (fractions) into `r`.
  static void drawGrid(Canvas& c, const og::ImageGrid& g, const Rect& r, float u0, float u1, float v0, float v1);

  Fonts& fonts_;
  Synth* synth_;
  og::Patch local_;  // without an engine
  State st_;
  std::string message_;
  std::array<Pic, og::kNumImageSlots> pics_;
  og::ImageDeveloper developer_;
  std::vector<std::string> files_;   // FILE: pictures of Images/
  std::vector<Preset> presets_;      // PRESET: built-in, then DevelopPresets/
  TextInput text_;
  bool dirty_ = true;
  // v0.98.10.1: the camera.
  Camera* camera_ = nullptr;
  CameraFrame camFrame_;
  CameraStats camStats_;
  float camHue_ = 0.0f;       // the last hue (kept while the picture is grey)
  bool timerOn_ = false;      // TIMER: shoot 3 s after SHOOT
  double timerEnd_ = -1.0;    // when the timer shoots (-1: not counting)
  double nowMs_ = 0.0;
  std::string nextName_;      // the name the next photo gets (CAM_004.jpg)
  Camera::State camShown_ = Camera::State::Off;
  double camDrawnMs_ = -1e9;  // the last preview frame taken (at most kFinderFps)
  static constexpr double kFinderFps = 15.0;
  struct ShotState {
    std::string rel, abs;     // Images/Camera/CAM_001.jpg, its full path
    bool saving = false, saved = false;
    bool discard = false;     // RETAKE while it was still saving: delete it when it is there
    int width = 0, height = 0;
    long bytes = 0;
  } shot_;
  CameraFrame shotFrame_;     // the preview frame shown while the photo is saved
};

}  // namespace og::ui
