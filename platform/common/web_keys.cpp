// ORIGENESIS Web Editor: playing from the PC's keyboard (v0.99.6, SPEC 13).
// - POST /api/keys {"events":[{"k":"a","d":true}, ...], "allOff":false}
//   -> {"ok":true, "held":[60], + the state below}
//   The browser sends the device's own keys of PLAY (the piano rows, N / M
//   octave, V / B transpose, Z / X bend and Space sustain while held, the soft
//   keys 5 ARP / 6 LATCH / 7 HOLD / 8 GLITCH) in the order they were pressed;
//   the page's ARP / LATCH / HOLD / GLITCH buttons send the soft keys too.
//   Each request goes through the UI-thread command queue like every other
//   Web edit; the notes reach the engine through Synth::noteOn / noteOff (the
//   engine's lock-free event queue), so the audio thread never waits for the Web.
// - The note of a key comes from the device's KeyRouter (same layout, same
//   octave / transpose / scale lock as the device's keyboard), so pressing N
//   on the PC moves the device's octave too.
// - Safety: a key's release ends what its press started (even after an
//   octave change); "allOff" ends every Web note, bend, sustain and GLITCH
//   held (the page lost focus or was hidden); and keys held with no request
//   for kKeysTimeoutMs are released in pumpUi (the browser sends an empty
//   request every second while a key is held, so only a lost connection lets
//   that happen).
// - SSE "keys" {"octave","transpose","map","arp","latch","hold","glitch",
//   "glitchToggle","sounding"}: sent when the device's playing state changes, whoever
//   changed it (v0.99.6 review: the page used to ask every 3 s).
//   "sounding": the notes the engine holds on now (the keys, MIDI, Space
//   sustain, HOLD, LATCH; with the ARP on, its chord), as the device's PLAY
//   names them (DisplayTap::noteSounding), so the page can show the keys that
//   ring on after they were let go, whichever keys played them.
#include "web_server.h"

#include <algorithm>
#include <nlohmann/json.hpp>
#include <string>

#include "core/engine.h"
#include "key_router.h"
#include "web_json.h"

namespace og::platform {
namespace {

using json = nlohmann::json;
using og::ui::Key;

// The keys of the device by their lowercase letter or digit ("a" .. "z", "5" .. "8").
Key keyOfLetter(const std::string& s) {
  if (s.size() != 1) return Key::None;
  switch (s[0]) {
    case 'q': return Key::Q;
    case 'w': return Key::W;
    case 'e': return Key::E;
    case 'r': return Key::R;
    case 't': return Key::T;
    case 'y': return Key::Y;
    case 'u': return Key::U;
    case 'i': return Key::I;
    case 'o': return Key::O;
    case 'p': return Key::P;
    case 'a': return Key::A;
    case 's': return Key::S;
    case 'd': return Key::D;
    case 'f': return Key::F;
    case 'g': return Key::G;
    case 'h': return Key::H;
    case 'j': return Key::J;
    case 'k': return Key::K;
    case 'l': return Key::L;
    case 'v': return Key::V;
    case 'b': return Key::B;
    case 'n': return Key::N;
    case 'm': return Key::M;
    case 'z': return Key::Z;
    case 'x': return Key::X;
    case '5': return Key::K5;
    case '6': return Key::K6;
    case '7': return Key::K7;
    case '8': return Key::K8;
    default: return Key::None;
  }
}

Key keyOfName(const std::string& s) { return s == "space" ? Key::Space : keyOfLetter(s); }

bool isPitchKey(Key k) { return k == Key::N || k == Key::M || k == Key::V || k == Key::B; }
// Held for as long as the key is down, as on PLAY (UI_SPEC 5.1).
bool isHoldKey(Key k) { return k == Key::Z || k == Key::X || k == Key::Space; }
// The soft keys of PLAY: 5 ARP, 6 LATCH, 7 HOLD, 8 GLITCH.
bool isSoftKey(Key k) { return k == Key::K5 || k == Key::K6 || k == Key::K7 || k == Key::K8; }

json soundingNotes(og::ui::Synth& synth) {
  json out = json::array();
  const og::DisplayTap& tap = synth.engine().display();
  for (int n = 0; n < 128; ++n)
    if (tap.noteSounding(n)) out.push_back(n);
  return out;
}

// The 128 notes sounding as 4 words (for the change check).
std::array<uint32_t, 4> soundingBits(og::ui::Synth& synth) {
  std::array<uint32_t, 4> b{};
  const og::DisplayTap& tap = synth.engine().display();
  for (int n = 0; n < 128; ++n)
    if (tap.noteSounding(n)) b[static_cast<size_t>(n >> 5)] |= 1u << (n & 31);
  return b;
}

constexpr const char* kPlayLetters[] = {"q", "w", "e", "r", "t", "y", "u", "i", "o", "p",
                                        "a", "s", "d", "f", "g", "h", "j", "k", "l"};

}  // namespace

void WebServer::handlePostKeys(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  auto cmd = std::make_shared<PendingCmd>();
  cmd->kind = CmdKind::KeysCommand;
  cmd->flag1 = jsonBool(j, "allOff", false);
  if (j.contains("events") && j["events"].is_array()) {
    for (const auto& e : j["events"]) {
      if (!e.is_object()) continue;
      const bool down = jsonBool(e, "d", false);
      if (e.contains("k") && e["k"].is_string()) {
        const Key k = keyOfName(e["k"].get<std::string>());
        if (k == Key::None) continue;
        cmd->keyEvents.push_back({static_cast<uint8_t>(k), -1, down});
      } else if (e.contains("n") && e["n"].is_number_integer()) {
        const int note = e["n"].get<int>();
        if (note < 0 || note > 127) continue;
        cmd->keyEvents.push_back({0, static_cast<int8_t>(note), down});
      } else {
        continue;
      }
      if (cmd->keyEvents.size() >= 64) break;  // a burst larger than this is not a person playing
    }
  }
  const CmdResult r = dispatchToUi(cmd);
  resp.status = r.httpStatus;
  resp.body = r.jsonBody;
}

// The end of what a held key (not a note) started.
void WebServer::webKeyRelease(og::ui::Synth& synth, Key k) {
  const size_t i = static_cast<size_t>(k);
  if (i >= webPitchHeld_.size() || !webPitchHeld_[i]) return;
  webPitchHeld_[i] = false;
  if (isPitchKey(k)) {
    if (keyRouter_) keyRouter_->pitchKey(k, false);
  } else if (k == Key::Space) {
    synth.setSustain(false);
  } else if (k == Key::Z || k == Key::X) {
    // The other bend key still held bends its way again.
    const Key other = k == Key::Z ? Key::X : Key::Z;
    synth.setBend(webPitchHeld_[static_cast<size_t>(other)] ? (other == Key::Z ? -1.0f : 1.0f) : 0.0f);
  } else if (k == Key::K8 && !synth.device().glitchToggle) {
    synth.setGlitchHeld(false);  // GLITCH while pressed (SET > KEYBOARD)
  }
}

void WebServer::releaseWebKeys(og::ui::Synth& synth) {
  for (size_t i = 0; i < webKeyNote_.size(); ++i) {
    if (webKeyNote_[i] >= 0) synth.noteOff(webKeyNote_[i]);
    webKeyNote_[i] = -1;
    webKeyRelease(synth, static_cast<Key>(i));
  }
  for (int n = 0; n < 128; ++n) {
    if (webDirectNoteHeld_[static_cast<size_t>(n)]) {
      synth.noteOff(n);
      webDirectNoteHeld_[static_cast<size_t>(n)] = false;
    }
  }
  webKeysHeld_ = false;
}

std::string WebServer::keysStateJson(og::ui::Synth& synth) const {
  // The note of every playing key now (octave, transpose, the patch's scale
  // lock), so the page can name its keys; -1: the key plays nothing.
  json map = json::object();
  for (const char* c : kPlayLetters) map[c] = keyRouter_ ? keyRouter_->noteFor(keyOfLetter(c)) : -1;
  return json{{"octave", keyRouter_ ? keyRouter_->octave() : 4},
              {"transpose", keyRouter_ ? keyRouter_->transpose() : 0},
              {"map", std::move(map)},
              {"arp", synth.arp()},
              {"latch", synth.latch()},
              {"hold", synth.hold()},
              {"glitch", synth.glitchHeld()},
              {"glitchToggle", synth.device().glitchToggle},
              {"sounding", soundingNotes(synth)}}
      .dump();
}

WebServer::CmdResult WebServer::executeKeysCommand(PendingCmd& cmd, og::ui::Synth& synth, double ms) {
  CmdResult r;
  webKeysLastMs_ = ms;
  if (cmd.flag1) releaseWebKeys(synth);
  for (const auto& ev : cmd.keyEvents) {
    if (ev.note >= 0) {
      const size_t ni = static_cast<size_t>(ev.note);
      if (!ev.down) {
        if (webDirectNoteHeld_[ni]) {
          webDirectNoteHeld_[ni] = false;
          synth.noteOff(ev.note);
        }
      } else if (!webDirectNoteHeld_[ni]) {
        webDirectNoteHeld_[ni] = true;
        synth.noteOn(ev.note, og::ui::KeyRouter::kVelocity, -1.0, og::kNoteFromKeys,
                     keyRouter_ ? keyRouter_->transpose() : 0);
      }
      continue;
    }
    const uint8_t code = ev.key;
    const bool down = ev.down;
    const Key k = static_cast<Key>(code);
    const size_t i = static_cast<size_t>(code);
    if (i >= webKeyNote_.size()) continue;
    if (isPitchKey(k) || isHoldKey(k) || isSoftKey(k)) {
      if (down == webPitchHeld_[i]) continue;  // a repeat, or a release of a key it never pressed
      if (!down) {
        webKeyRelease(synth, k);
        continue;
      }
      webPitchHeld_[i] = true;
      switch (k) {
        // N / M octave, V / B transpose: the device's own (the pair together resets).
        case Key::N:
        case Key::M:
        case Key::V:
        case Key::B:
          if (keyRouter_) keyRouter_->pitchKey(k, true);
          break;
        case Key::Z: synth.setBend(-1.0f); break;  // as the device's PLAY: full bend while held
        case Key::X: synth.setBend(1.0f); break;
        case Key::Space: synth.setSustain(true); break;
        case Key::K5: synth.setArp(!synth.arp()); break;
        case Key::K6: synth.setLatch(!synth.latch()); break;
        case Key::K7: synth.setHold(!synth.hold()); break;
        case Key::K8:
          // GLITCH: on / off, or while pressed, as SET > KEYBOARD says.
          synth.setGlitchHeld(synth.device().glitchToggle ? !synth.glitchHeld() : true);
          break;
        default: break;
      }
      continue;
    }
    if (!down) {
      if (webKeyNote_[i] >= 0) synth.noteOff(webKeyNote_[i]);
      webKeyNote_[i] = -1;
      continue;
    }
    if (webKeyNote_[i] >= 0) continue;  // held already (a key repeat): never retrigger
    const int n = keyRouter_ ? keyRouter_->noteFor(k) : -1;
    if (n < 0) continue;
    synth.noteOn(n, og::ui::KeyRouter::kVelocity, -1.0, og::kNoteFromKeys, keyRouter_ ? keyRouter_->transpose() : 0);
    webKeyNote_[i] = static_cast<int8_t>(n);
  }
  webKeysHeld_ = false;
  json held = json::array();
  for (size_t i = 0; i < webKeyNote_.size(); ++i) {
    if (webKeyNote_[i] >= 0) held.push_back(webKeyNote_[i]);
    if (webKeyNote_[i] >= 0 || webPitchHeld_[i]) webKeysHeld_ = true;
  }
  for (int n = 0; n < 128; ++n) {
    if (webDirectNoteHeld_[static_cast<size_t>(n)]) {
      held.push_back(n);
      webKeysHeld_ = true;
    }
  }
  json out = json::parse(keysStateJson(synth));
  out["ok"] = true;
  out["held"] = std::move(held);
  r.jsonBody = out.dump();
  return r;
}

void WebServer::pumpWebKeys(og::ui::Synth& synth, double ms) {
  // A browser that went away while holding keys (Wi-Fi lost, tab killed)
  // sends nothing more: end its notes instead of letting them ring on.
  if (webKeysHeld_ && ms - webKeysLastMs_ > kKeysTimeoutMs) releaseWebKeys(synth);

  // The playing state changed (N / M on the device, a patch with another
  // scale lock, ARP on the device ...): tell the pages at once.
  if (http_.sseClientCount() <= 0) {
    keysStateSigSet_ = false;  // a page that connects asks for it (POST /api/keys)
    return;
  }
  std::array<int64_t, 32> sig{};
  size_t n = 0;
  for (const char* c : kPlayLetters) sig[n++] = keyRouter_ ? keyRouter_->noteFor(keyOfLetter(c)) : -1;
  sig[n++] = keyRouter_ ? keyRouter_->octave() : 4;
  sig[n++] = keyRouter_ ? keyRouter_->transpose() : 0;
  sig[n++] = synth.arp();
  sig[n++] = synth.latch();
  sig[n++] = synth.hold();
  sig[n++] = synth.glitchHeld();
  sig[n++] = synth.device().glitchToggle;
  for (const uint32_t w : soundingBits(synth)) sig[n++] = w;
  if (keysStateSigSet_ && sig == keysStateSig_) return;
  keysStateSig_ = sig;
  keysStateSigSet_ = true;
  keysStateSent_ = keysStateJson(synth);
  http_.broadcastSse("keys", keysStateSent_);
}

}  // namespace og::platform
