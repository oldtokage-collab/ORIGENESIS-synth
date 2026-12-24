// The PATCH tab (UI_SPEC 12; v0.95, the mockups Patch_List / Patch_Save).
// - LIST: the categories (with counts, ★ in amber) on the left; the search
//   field, the filter chips and the patches (name, modes, the A / B / C dots,
//   ★) in the middle; the selected patch's spectrogram thumbnail, facts and
//   tags on the right. A letter key (not F / Z / X / C, the arrows) or "/"
//   starts the search. SPACE plays the selected patch while held, ENTER loads
//   it (asking first when the playing patch has unsaved edits).
// - SAVE: NAME, CATEGORY, TAGS, the destination (overwrite / new file, the
//   file name, AUTHOR, ★). The facts are found when saved.
// - CARD (v0.95.1, Patch_Card): the card as og_card makes it (its text in
//   the UI faces), what it holds; EXPORT (made on a thread: the sound, then
//   the picture), IMPORT (a card of Cards/ becomes the playing patch, `*`),
//   the note that the card is shared as its PNG (v0.96: no QR on the screen).
// - WAVES (v0.95.1, Patch_Waves): the patch's 8 user waves; WAV, IMAGE,
//   BUILT-IN set the selected one, CLEAR (twice) empties it; SPACE plays it.
// The LIST / SAVE / CARD / WAVES buttons sit at the bottom left; ESC goes up
// to them. Thumbnails of patches without one are made while nothing sounds.
#pragma once

#include <array>
#include <atomic>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "card_text.h"
#include "core/resources.h"
#include "patch_card.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "input/text_input.h"
#include "synth.h"
#include "widgets.h"

namespace og::ui {

class PatchScreen {
 public:
  PatchScreen(Fonts& fonts, Synth* synth);
  ~PatchScreen();
  PatchScreen(const PatchScreen&) = delete;
  PatchScreen& operator=(const PatchScreen&) = delete;

  void handle(const KeyAction& a, double ms);
  void softKey(int index, const KeyAction& a, double ms);
  SoftKeys softKeys() const;
  void draw(Canvas& c, double ms);
  bool update(double ms);  // true when something changed on the screen
  // v0.96.6: the patch asked for finished loading in the background.
  void loadDone(const std::string& warning, double ms);
  bool textActive() const { return text_.active(); }
  void spaceDown();  // SPACE: the selected patch sounds while held
  void spaceUp();
  void leave();      // v0.99.0.2: cancel any held SPACE / debounced audition when leaving tab
  // v0.95.1: from a USER WAVE row (1..8; 0: the first free wave).
  void openWaves(int wave);

  enum class Page : uint8_t { List, Save, Card, Waves };
  enum class Focus : uint8_t { Categories, List, Chips, Pages };
  enum class SaveRow : uint8_t { Name, Category, Tags, Mode, Author, Fav, kCount };
  enum class Sort : uint8_t { Name, Newest, Category };
  enum class Chip : uint8_t { Mode, Poly, Material, Sensor, Tag, Fav, kCount };
  struct Filters {
    int mode = -1;      // SynthMode, -1 any
    int poly = 0;       // 0 any, 1 POLY, 2 MONO
    int material = 0;   // 0 any, 1 none needed, 2 needs material
    int sensor = 0;     // 0 any, 1 IMU, 2 camera
    std::string tag;    // "" any
    bool favOnly = false;
  };
  struct State {
    Page page = Page::List;
    Focus focus = Focus::List;
    int category = 0;   // 0 ALL, 1 ★, 2.. kPatchCategories
    int row = 0;        // in the visible list
    int chip = 0;
    Sort sort = Sort::Name;
    Filters filters;
    std::string query;  // the search
    // SAVE
    SaveRow saveRow = SaveRow::Name;
    std::string name, author;
    int saveCategory = -1;
    std::vector<std::string> tags;
    int tagSel = 0;     // tags.size() = "+ add"
    bool overwrite = false;
    int fav = 0;        // 0 keep, 1 on, 2 off
    // WAVES (v0.95.1)
    int wave = 0;        // 0..7
    bool waveRows = false;  // the right panel has the keys
    int waveRow = 0;     // 0 SOURCE, 1 ROW
  };
  const State& state() const { return st_; }
  const std::string& message() const { return message_; }
  bool confirming() const { return confirm_ != Confirm::None; }
  bool menuOpen() const { return menuOpen_; }
  bool picking() const { return picker_ != Picker::None; }
  bool exporting() const { return cardWorker_.joinable(); }
  bool importing() const { return importWorker_.joinable(); }
  // v0.98.13: stops background thumbnail/card workers and drops cached thumbs
  // before/after a factory reset.
  void resetForFactoryReset();
  const og::PatchCard& card() const { return card_; }  // the CARD page's picture and facts
  const std::string& cardProblem() const { return cardProblem_; }
  // The library indices shown, in order (filters, search, sort).
  std::vector<int> visible() const;
  int selectedPatch() const;  // library index, -1 none

 private:
  enum class Confirm : uint8_t { None, Load, Overwrite, New, Delete, Random, UndoRandom };
  enum class Picker : uint8_t { None, Card, Wav };
  void handleCard(const KeyAction& a, double ms);
  void handleWaves(const KeyAction& a, double ms);
  void handlePicker(const KeyAction& a, double ms);
  void openPicker(Picker p, double ms);
  void cardPreview();
  void cardExport(double ms);
  void cardWork(double ms);
  void cardImport(const std::string& path, double ms);
  void importWork(double ms);
  void drawCard(Canvas& c);
  void drawWaves(Canvas& c);
  void drawPicker(Canvas& c);
  void changeWaveRow(int dir, bool big);
  std::string waveKind(const std::string& src) const;
  std::string waveName(const std::string& src) const;
  enum class Typing : uint8_t { None, Search, Name, Author, Tag };
  void handleList(const KeyAction& a, double ms);
  void handleSave(const KeyAction& a, double ms);
  void handleText(const KeyAction& a);
  void openPage(Page p);
  void startSave();
  void load(bool force, double ms);
  void save(bool asNew, bool replace, double ms);
  void startNew(double ms);
  void doNew(double ms);
  void startRandom(double ms);
  void startUndoRandom(double ms);  // v0.99.29 (R2)
  void doRandom(double ms);
  void doUndoRandom(double ms);
  void doDuplicate(double ms);
  void duplicated(int index, const std::string& name, double ms);
  void showSaved();  // the list, on the loaded patch
  void startDelete(double ms);
  void doDelete(double ms);
  void handleMenu(const KeyAction& a, double ms);
  void cycleChip(int dir);
  void say(const std::string& text, double ms);
  int categoryCount(int cat) const;
  bool inCategory(const Synth::PatchEntry& e, int cat, int index) const;
  void drawList(Canvas& c);
  void drawMenu(Canvas& c);
  void drawSave(Canvas& c);
  void drawPages(Canvas& c);
  void drawPanel(Canvas& c, const Rect& r, int index);
  void drawThumb(Canvas& c, const Rect& r, int index);
  void drawConfirm(Canvas& c);
  std::string chipText(int chip, bool& on) const;
  std::string modesText(const og::PatchFacts& f) const;
  // Thumbnails: loaded PNGs, and the one being made (a thread, while silent).
  const og::ImageData* thumb(int index);
  void thumbWork();

  Fonts& fonts_;
  Synth* synth_;
  State st_;
  TextInput text_;
  Typing typing_ = Typing::None;
  Confirm confirm_ = Confirm::None;
  bool menuOpen_ = false;
  int menuRow_ = 0;  // 0 NEW, 1 DUPLICATE, 2 DELETE, 3 RANDOM, 4 PREV RANDOM
  int confirmTarget_ = -1;
  std::string confirmName_;
  bool confirmLoaded_ = false;
  std::string message_;
  double messageUntil_ = 0.0;
  int top_ = 0, catTop_ = 0;
  std::map<std::string, og::ImageData> thumbs_;
  std::map<std::string, bool> thumbFailed_;
  std::thread worker_;
  std::atomic<bool> stop_{false}, done_{false};
  std::string jobFile_;
  uint64_t lastShown_ = 0;
  // CARD (v0.95.1)
  FontCardText cardText_;
  og::PatchCard card_;
  std::vector<uint8_t> preview_;  // the card shrunk for the screen (RGB8)
  int previewW_ = 0, previewH_ = 0;
  size_t cardBytes_ = 0;
  bool previewDirty_ = true;
  std::string cardProblem_;
  std::thread cardWorker_;
  std::atomic<bool> cardStop_{false}, cardDone_{false};
  bool cardOk_ = false;
  std::thread importWorker_;
  std::atomic<bool> importDone_{false};
  std::unique_ptr<og::CardReadResult> importResult_;
  og::Patch cardPatch_;
  og::PatchMeta cardMeta_;
  og::ImageData cardSpectro_, lastSpectro_;
  // The file picker (IMPORT: Cards/*.png, WAV: Samples/*.wav).
  Picker picker_ = Picker::None;
  std::vector<std::string> pickFiles_;
  int pickRow_ = 0;
  // WAVES: CLEAR waits for its second press.
  int clearWave_ = -1;
  double clearUntil_ = 0.0;
  // v0.99.0.2: SPACE held while moving up/down in PATCH > LIST switches audition
  // after a 150 ms debounce so fast scrolling does not churn loads.
  bool spaceHeld_ = false;
  int auditionDebouncePatch_ = -1;
  double auditionDebounceAt_ = 0.0;
  uint32_t auditionErrorSeq_ = 0;
  double now_ = 0.0;     // the time of the last update()
  SaveOwner saveOwner_;  // v0.99.29 (S1)
  static constexpr double kAuditionSwitchDebounceMs = 150.0;
};

}  // namespace og::ui
