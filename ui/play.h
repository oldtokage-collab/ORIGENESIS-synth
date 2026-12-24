// The PLAY screen (UI_SPEC 5.2, 6; v0.88): the instrument. The keyboard,
// the performance keys and soft keys, the sound shown live (Scope, Stereo,
// Spectrum, Spectrogram), the channel strip and the playing state.
//
// Works without an engine (Synth == nullptr: the soft keys only switch
// their state on screen) so the frame can be drawn in tests and tools.
#pragma once

#include <array>
#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "key_router.h"
#include "synth.h"
#include "widgets.h"

namespace og::ui {

// Keyboard settings (SET > KEYBOARD, UI_SPEC 14). v0.98.4: the scale layout,
// scale and key went to the patch (PERF > KEY: the scale lock's MAP).
struct KeyboardSettings {
  bool glitchToggle = false;  // GLITCH soft key: false = while pressed (SPEC 10.3), true = on / off
  bool tapeToggle = false;    // v0.98.5: fn+T: false = while held, true = on / off
};

class PlayScreen {
 public:
  PlayScreen(Fonts& fonts, Synth* synth);

  void setKeyboard(const KeyboardSettings& k);
  // v0.98.5: the Tape Stop's key (fn+T, PERF > TAPE's TAPE, a MIDI switch):
  // down / up, as KeyboardSettings::tapeToggle says (HOLD or TOGGLE).
  void tapeKey(bool down);
  const KeyboardSettings& keyboard() const { return kb_; }

  // Keys while PLAY is shown (presses and repeats).
  void handle(const KeyAction& a, double ms);
  // Key releases, whatever screen is shown: notes, bend, sustain and the
  // GLITCH key always end (UI_SPEC 4: changing screens never stops the
  // sound, and never leaves a stuck note either).
  void release(const KeyAction& a);
  // Soft keys 4 .. 8 (index 0 .. 4), press and release.
  void softKey(int index, const KeyAction& a);
  // Mute of channel 0..2 (keys 1 / 2 / 3, on every screen, UI_SPEC 5.3).
  void toggleMute(int channel);
  // v0.97.1.3: patch `index` of the folder, prepared in the background; with
  // unsaved edits the first ask (from `source`: 9 = -1, 0 = +1, a LOAD PATCH
  // row = 100 + row) only warns, the same ask again within 2 s switches.
  // False when it only warned (or the file could not be read).
  bool switchPatch(int index, int source, double ms, float morphMs = 0.0f);
  // v0.99.23: step to the previous (-1) or next (+1) patch (PLAY 9 / 0 and global Ctrl+9 / 0).
  bool switchPatchStep(int dir, double ms);
  // v0.99.23: PLAY actions shared with global Ctrl shortcuts.
  void togglePorta(double ms);
  void panic();
  bool tapTempo(double ms);  // true once >= 2 taps updated the tempo
  void clearNotice();
  SoftKeys softKeys() const;

  // Called every UI frame while PLAY is shown: asks the engine for the next
  // capture, takes the finished one, moves the meters. True if the screen
  // must be drawn again.
  bool update(double ms);
  // v0.94.2: the ARP box's notes in lines of `width` px, at most `maxLines`
  // (UI_SPEC 6.1; public for the tests).
  std::vector<std::string> noteRows(const std::vector<int>& notes, int width, int maxLines);
  // v0.98.8.5: the chord's name of the notes sounding ("CM7", "Am", "C/E" with
  // another bass), "" under 3 pitch classes or when not recognised (public for the tests).
  static std::string chordOf(const std::vector<int>& notes);
  void draw(Canvas& c, double ms);

  // State for the tests and the header.
  int view() const { return view_; }
  bool overlay() const { return overlay_; }
  bool arp() const;
  bool latch() const;
  bool hold() const;
  bool glitch() const;
  bool porta() const;
  bool portaLegato() const;
  bool muted(int c) const;
  // v0.99.16: header notice text when portamento is toggled (C key or MIDI Learn).
  static std::string portaNoticeText(bool on, bool legato, float timeMs);
  int octave() const { return router_.octave(); }
  int transpose() const { return router_.transpose(); }
  // v0.98.2: the keys that make sound, for the thread that reads the keys.
  KeyRouter& router() { return router_; }
  // The note a key plays now (-1: not a note key in this layout).
  int noteFor(Key k) const;
  int lowestNote() const;
  int highestNote() const;
  double tempo() const;

  // v0.89.1, the edit screens' keyboard mode (UI_SPEC 5.3): a note key plays
  // as on PLAY (false if `k` is not a note key); N / M move the octave.
  // keyMs: when the key went down (v0.96.8); routedNote: the note the KeyRouter already sent (v0.98.2).
  bool pressNoteKey(Key k, double keyMs = -1.0, int routedNote = -1);
  // v0.96: N / M octave, V / B transpose, a pair together resets (PLAY and the
  // edit screens' keyboard mode). True when `k` is one of them.
  bool pitchKey(Key k);
  // The notes of the last chord played (UI_SPEC 5.3: Space plays them on
  // the edit screens); empty before the first note.
  const std::vector<int>& lastChord() const { return lastChord_; }
  int lastTranspose() const { return lastTranspose_; }  // v0.98.4: the transpose in lastChord()
  // v0.98.4: the notes of the keys held now (PERF > KEY LEARN).
  void heldNotes(std::vector<int>& out) const;
  // The IMU (the device, later) or the PAD (UI_SPEC 13): position -1 .. 1.
  void setImu(bool present, float x = 0.0f, float y = 0.0f) {
    imu_ = present;
    imuX_ = x;
    imuY_ = y;
  }
  // v0.98.7: the tilt's switches shown on the square and its two lines, per
  // axis (v0.98.7.1; 0 = X, 1 = Y): OFF, HOLD, and the calibration press
  // (fn+G held: 0 .. 1, -1 = none).
  void setTiltState(int axis, bool off, bool hold) {
    tiltOff_[static_cast<size_t>(axis & 1)] = off;
    tiltHold_[static_cast<size_t>(axis & 1)] = hold;
  }
  void setCalibrate(float calibrate) { tiltCal_ = calibrate; }
  // v0.98.7.2: the IMU's centre was calibrated (a ring at the cross's middle).
  void setCalibrated(bool on) { calibrated_ = on; }

  // v0.95: the header notice while a patch switch waits for its second press.
  std::string notice(double ms) const;
  // v0.96.6: a patch asked for here finished loading (warning: a resource missing).
  void loadDone(const std::string& warning, double ms);
 private:
  void startNote(Key k, double keyMs = -1.0, int routedNote = -1);
  void message(const std::string& text, double ms);
  void takeCapture();
  void drawView(Canvas& c, const Rect& p);
  void drawScope(Canvas& c, const Rect& p);
  void drawStereo(Canvas& c, const Rect& p);
  void drawSpectrum(Canvas& c, const Rect& p);
  void drawSpectrogram(Canvas& c, const Rect& p);
  void drawRight(Canvas& c);
  std::string channelValue(int ch) const;
  std::string imuTarget(int axis) const;
  // Magnitudes in dB of the capture's mix, one per spectrum column.
  void spectrumColumns(int count, float fLo, float fHi, std::vector<float>& out);

  Fonts& fonts_;
  Synth* synth_;
  KeyboardSettings kb_;
  // v0.98.2: the octave (C4 = 60 on the A key), the transpose (V / B) and
  // the note mapping live in the router (the key thread uses them too).
  KeyRouter router_;
  int view_ = 0;       // 0 Scope, 1 Stereo, 2 Spectrum, 3 Spectrogram
  bool overlay_ = false;  // Shift + VIEW: channels in their colours
  // Soft key state without an engine.
  bool arpLocal_ = false, latchLocal_ = false, holdLocal_ = false, glitchLocal_ = false, portaLocal_ = false;
  std::string portaNotice_;
  double portaNoticeUntil_ = 0.0;
  std::array<bool, 3> muteLocal_{};
  std::array<int, static_cast<size_t>(Key::kCount)> keyNote_{};  // note sent per key, -1 none
  std::array<double, 4> taps_{};
  int tapCount_ = 0;
  std::string message_;
  int switchDir_ = 0;          // 9 (-1) / 0 (+1) pressed once with unsaved edits (v0.97.1.3: or a LOAD PATCH row, 100 + row)
  double switchUntil_ = 0.0;
  double messageUntil_ = 0.0;

  // Sound for the screen.
  static constexpr int kCapture = 2048;
  std::vector<float> capL_, capR_;
  std::array<std::vector<float>, 3> capCh_;
  int capN_ = 0;
  bool capSilent_ = true;
  float capPeak_ = 0.0f;
  bool fresh_ = false;     // a new capture since the last draw
  std::array<float, 3> meter_{};  // channel peaks with decay (linear)
  std::vector<float> persist_;    // Stereo: point persistence
  std::vector<float> sgram_;      // Spectrogram: brightness, columns scroll left
  int sgramW_ = 0, sgramH_ = 0;
  int sgramLive_ = 0;             // columns with sound still on screen
  // v0.98.3.1: the spectrogram analyses the newest kSgramFft frames of the
  // output (DisplayTap's history: 5.9 Hz a bin at 48 kHz), a column per UI
  // frame; with an Image Synth channel its rows' range is the height.
  static constexpr int kSgramFft = 8192;
  std::vector<float> sgramIn_;
  std::vector<double> sgramRe_, sgramIm_, sgramWin_;
  double sgramWinSum_ = 0.0;
  uint64_t sgramEnd_ = 0;         // the history end of the last column
  float sgramLo_ = 30.0f, sgramHi_ = 20000.0f;  // the height's range (Hz)
  bool sgramImage_ = false;       // ... an Image Synth channel's rows
  float sgramTranspose_ = 1.0f;   // its played key / base key
  bool sgramStep();               // a new column; true if one was added
  void sgramRange();
  double lastUpdate_ = 0.0;
  float shownGain_ = 1.0f;        // Scope / Stereo scale of the last drawing
  std::vector<int> lastChord_;
  int lastTranspose_ = 0;
  bool imu_ = false;
  float imuX_ = 0.0f, imuY_ = 0.0f;
  std::array<bool, 2> tiltOff_{}, tiltHold_{};  // v0.98.7; per axis v0.98.7.1
  float tiltCal_ = -1.0f;
  bool calibrated_ = false;  // v0.98.7.2
  int lastVoices_ = -1;           // redraw when the sounding voices,
  uint64_t lastNotes_ = 0;        // the held notes
  int lastStep_ = -2;             // or the STEP position change
  uint64_t lastOverlayHash_ = 0;  // v0.98.9: Tape Stop & Looper bars on the view
};

}  // namespace og::ui
