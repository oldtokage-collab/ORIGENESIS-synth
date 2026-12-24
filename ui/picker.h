// v0.98.8.1 (UI_SPEC 7.7, SPEC 19 #125): "choose material", the picker the
// CH screens open over themselves (the mockup 09_picker): folder chips, the
// list, the selected file's waveform and its pitch (the ROOT it would get),
// SPACE to listen, ENTER to take it, Shift + ENTER to mark several (when
// the caller allows), REC to record one first (SMP > REC, back here after
// SAVE), ESC to cancel. v0.99.8: the folders inside SAMPLES / TAPES /
// TABLES: ENTER opens one (Shift + ENTER: and marks its files), the "up"
// row, UP or DEL goes back (never above the material folder).
#pragma once

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "job.h"
#include "material.h"
#include "material_lists.h"
#include "pitch.h"
#include "preview.h"
#include "synth.h"
#include "widgets.h"

namespace og::ui {

class MaterialPicker {
 public:
  // Sample: SAMPLES, TAPES, TABLES (files). Table (Wavetable): BUILT-IN,
  // TABLES, IMAGE (the patch's image slots).
  enum class Kind : uint8_t { Sample, Table };
  enum class Result : uint8_t { None, Chosen, Cancelled, Record };

  MaterialPicker(Fonts& fonts, Synth* synth);
  ~MaterialPicker();

  // `title`: "A SAMP · ZONE 4"; `current`: the source in use now (selected
  // when it is listed); `multi`: Shift + ENTER marks several.
  void open(Kind kind, const std::string& title, const std::string& current, bool multi, Color color);
  void close();
  bool isOpen() const { return open_; }
  Kind kind() const { return kind_; }

  Result handle(const KeyAction& a, double ms);
  Result softKey(int index, const KeyAction& a, double ms);
  SoftKeys softKeys() const;
  void space(double ms);
  bool update(double ms);
  void draw(Canvas& c, double ms);

  // After Chosen: the sources (the marked ones in the list's order, else the
  // selected one).
  std::vector<std::string> chosen() const;
  // The pitch of a file (detected when it was selected; else now).
  og::PitchResult pitchOf(const std::string& source);
  // Shows the list again (a file was recorded) with `source` selected.
  void reopen(const std::string& source);

  // Tests.
  int row() const { return row_; }
  std::string folderShown() const { return sub(); }  // v0.99.8
  bool isFolderRow(int i) const { return items_[static_cast<size_t>(i)].dir; }
  bool isUpRow(int i) const { return items_[static_cast<size_t>(i)].up; }
  const std::string& name(int i) const { return items_[static_cast<size_t>(i)].name; }
  void setRow(int i) { row_ = i; }
  int count() const { return static_cast<int>(items_.size()); }
  const std::string& source(int i) const { return items_[static_cast<size_t>(i)].source; }
  bool pitchKnown(const std::string& s) const { return pitches_.count(s) != 0; }  // v0.98.8.6.1
  void waitJobs();

 private:
  struct Item {
    std::string source, name, info;
    bool file = false;
    double seconds = 0.0;
    int channels = 0;
    // v0.99.8: a folder row (ENTER opens it; `name` the folder's), the
    // "up" row (inside a folder only), a file too long for a patch.
    bool dir = false, up = false, tooLong = false;
    bool unreadable = false;  // v0.99.9: a file no reader takes (a compressed AIFF-C, a broken file)
  };
  struct Loaded {
    std::shared_ptr<og::WavData> data;
    std::vector<float> peaks;
    og::PitchResult pitch;
    bool pitched = false;
  };
  // v0.98.8.6.1 (Gemini's review #2): a file for the list's preview, at most
  // what EDIT opens (a long file's start; its waveform read a little at a
  // time). No pitch (that is a job of its own). Any thread.
  static Loaded readForPreview(const std::string& path);
  void fill();       // asks for the folder's listing, shows what is held
  void fillItems();  // v0.98.11.2: items_ from the lists held (no file read)
  void applyLists();
  bool filesShown(og::MaterialFolder* folder) const;
  void forget();  // v0.98.8.5.1: what was read before (pitches, the file) is dropped
  int folderCount() const { return 3; }
  const char* folderName(int f) const;
  std::string dataDir() const;
  // v0.99.8: the folder inside the material folder shown (lists_.sub()).
  std::string sub() const;
  void openSub(const std::string& sub, const std::string& select);  // shows `sub`, `select` selected when listed
  void enterFolder(const std::string& name, bool markAll);
  void goUp();
  void showFolder(int f);  // chip `f`, at the folder last opened there
  Result take(bool shift, double ms);  // ENTER / SELECT on the selected row

  Fonts& fonts_;
  Synth* synth_;
  bool open_ = false;
  Kind kind_ = Kind::Sample;
  std::string title_, current_;
  bool multi_ = false;
  Color color_ = theme::accent;
  int folder_ = 0, row_ = 0, top_ = 0;
  std::vector<Item> items_;
  MaterialLists lists_;       // v0.98.11.2: listed on a thread of its own
  std::string selectSource_;  // selected when the listing shows it
  std::set<std::string> marked_;
  std::string lastSub_[og::kMaterialFolders];  // v0.99.8: the folder last opened in each (while running)
  bool markAllPending_ = false;                // v0.99.8: Shift + ENTER on a folder: mark its files when listed
  std::string message_;
  double messageUntil_ = -1.0;
  BackgroundJob<Loaded> loadJob_;
  Loaded loaded_;
  std::string loadedSource_;
  double movedMs_ = 0.0;
  std::map<std::string, og::PitchResult> pitches_;
  FilePreview preview_;
};

}  // namespace og::ui
