// Shared parts of every screen (UI_SPEC 2.3, 3): the header with the tab row
// and the status on the right, the five soft keys, and their icons.
#pragma once

#include <array>
#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "gfx/font.h"
#include "gfx/theme.h"

namespace og::ui {

// v0.98.8: SMP (the material: FILES, REC, EDIT, TABLE) between IMG and PATCH.
enum class Tab : uint8_t { Play, A, B, C, Mod, Perf, Fx, Img, Smp, Patch, Set, kCount };
inline constexpr int kTabCount = static_cast<int>(Tab::kCount);
const char* tabLabel(Tab t);
// The colour that marks a tab (A / B / C: their channel colour, else the red).
Color tabColor(Tab t);

// Screen layout (1x pixels, UI_SPEC 3).
inline constexpr int kHeaderH = 16;   // header, then a `line` at y = 16
inline constexpr int kSoftTop = 135;  // `line` above the soft keys
inline constexpr Rect kBody{0, kHeaderH + 1, kScreenW, kSoftTop - kHeaderH - 1};

// v0.98.2 (UI_SPEC 3.1): the output's volume, always shown left of the
// battery on a platform that owns the volume (the device).
struct VolumeStatus {
  bool shown = false;       // the platform has a volume of its own
  bool inDb = false;        // v0.98.2.1: SET > AUDIO VOLUME DISPLAY dB (else 0..100)
  bool headphones = false;  // the output: headphones, else the speaker
  bool muted = false;
  int db = 0;               // the volume that sounds (the limit while limited)
  bool limited = false;     // the speaker held down (a microphone patch, no headphones)
  bool operator!=(const VolumeStatus& o) const {
    return shown != o.shown || inDb != o.inDb || headphones != o.headphones || muted != o.muted || db != o.db ||
           limited != o.limited;
  }
};

struct HeaderStatus {
  int cpuPercent = -1;  // < 0: not shown
  VolumeStatus volume;  // v0.98.2
  double bpm = 120.0;
  int battery = 80;     // percent
  bool charging = false;
  int mic = 0;  // v0.96.4: -1 = no microphone, 0 = closed, 1 = open (the VOCODER chip)
  bool textEntry = false;  // "TYPING" (UI_SPEC 5.4, the sentence header.typing)
  // v0.89.1: the PLAY header (UI_SPEC 6.1) and the edit screens' states (5.3).
  std::string patchName;
  int voices = 0, maxVoices = 0;  // sounding / the patch's limit (0: not shown)
  bool audition = false;          // "▶ AUDITION"
  bool loading = false;           // "… LOAD" (edit tabs' header while loading / audition-loading)
  bool keysMode = false;          // "KEYS"
  int transpose = 0;              // v0.96: "TRN +3" next to KEYS (when it fits)
  bool edited = false;            // v0.93: the patch edited since loaded ("*", UI_SPEC 12.2)
  std::string notice;             // v0.95: a PLAY header notice (the unsaved patch switch)
  bool noticeWarn = false;        // v0.98.11.9: in amber (the looper's "earphones recommended")
  bool tape = false;              // v0.98.5: "TAPE 0.42×" while the Tape Stop works
  float tapeSpeed = 1.0f;
  int midi = 0;                   // v0.98.6: 0 no MIDI input, 1 a port there ("MIDI"), 2 receiving (lit)
  std::string rec;                // v0.98.8: a take running ("● 4.1s", "● WAIT"), both headers
  uint8_t loopState = 0;          // v0.98.9: og::LooperState (0 = Empty: not shown)
  bool loopMuted = false;
  std::string loopBar;            // "2/4", "2.4s" (edit tabs' header)
  uint8_t cam = 0;                // v0.98.10.2: 0 off, 1 starting, 2 live ("CAM")
};

enum class Icon : uint8_t { None, View, Arp, Latch, Hold, Glitch, Back, Enter, Up, Down };

struct SoftKey {
  std::string label;     // empty: the position is left blank
  Icon icon = Icon::None;
  bool on = false;       // selected / on: framed in `color`, with glow
  Color color = theme::accent;
  const char* path = nullptr;  // v0.94: an icon of its own (else the one of the label, icons.h)
  bool disabled = false;       // v0.98.9.1: drawn dim (the key says why when pressed)
};
using SoftKeys = std::array<SoftKey, 5>;  // keys 4 .. 8

// Centres of the soft keys (UI_SPEC 3.2).
inline constexpr std::array<int, 5> kSoftX{49, 105, 161, 217, 273};

void drawHeader(Canvas& c, Fonts& f, Tab current, const HeaderStatus& st);
// v0.98.2.1 (UI_SPEC 3.1 / 14): a volume as the user reads it. The device's
// volume runs from kVolumeDisplayMinDb to 0 dB in steps of 2 dB
// (platform/zero/sound_levels.h); 0..100 is proportional to the dB, so that
// every press of a volume key moves the number by the same amount (3 or 4)
// as it changes the sound by the same ratio: 100 = 0 dB, 0 = -60 dB (the
// quietest, not the mute). `unit`: "78" / "-13 dB" (else "78" / "-13").
inline constexpr int kVolumeDisplayMinDb = -60;
int volumeLevel(int db);
std::string volumeText(int db, bool inDb, bool unit);

// v0.98.2: the volume (VolumeStatus) drawn right to left from rx on the
// header's text line `base`; returns its left edge.
int drawVolume(Canvas& c, Fonts& f, int rx, int base, const VolumeStatus& v);
// `s` cut with "…" to fit `maxW` pixels.
std::string fitText(Fonts& f, Face face, int px, const std::string& s, int maxW);
// v0.98.8.5.1: "folder/file" cut in the folder first ("MK2…/MK2Flute-C4.wav"),
// so the file's name (its note) stays; then as fitText.
std::string fitPath(Fonts& f, Face face, int px, const std::string& s, int maxW);
// v0.95: `s` in lines of `maxW` pixels (broken at spaces, or between any
// characters for CJK text); more than `maxLines` lines: the last one cut with "…".
std::vector<std::string> wrapText(Fonts& f, Face face, int px, const std::string& s, int maxW, int maxLines);
// v0.99.34: a short text in a small box (the help's soft keys): lines of about
// the same length, broken between the words of a Japanese phrase where that is
// possible ("条件で / 絞り込む", not "条件で絞り込 / む"). At most `maxLines`; a text that
// needs more is given as wrapText gives it.
std::vector<std::string> wrapEven(Fonts& f, Face face, int px, const std::string& s, int maxW, int maxLines);
// v0.95: a message box (one or two lines, wrapped) centred in `area`, its
// bottom on `bottom`.
void drawToast(Canvas& c, Fonts& f, const std::string& text, Color border, const Rect& area, int bottom);
// The logo "0RIGENESIS" (slashed zero, letters spaced out) from (x, base);
// returns its width. v0.93: no longer in the PLAY header; for the start
// screen and SET > INFO (v0.97).
int drawLogo(Canvas& c, Fonts& f, int x, int base, int px, Color col);
// `flash`: index 0..4 of a key pressed just now (brighter frame), -1 none.
void drawSoftKeys(Canvas& c, Fonts& f, const SoftKeys& keys, int flash);
// An icon drawn in an 11 x 11 box centred on (cx, cy).
void drawIcon(Canvas& c, Icon icon, int cx, int cy, Color col);

}  // namespace og::ui
