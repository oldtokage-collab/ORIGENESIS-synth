// ORIGENESIS simulator (UI_SPEC 16.2): the device screen in a PC window
// (320 x 170 shown 3x, or 1x / 2x), the PC keyboard mapped to the device's
// physical keys (docs/simulator.md), screenshots.
//
// v0.88: the engine plays through miniaudio (PLAY screen); the factory
// patches are switched with 9 / 0. v0.91.1: they come from a data folder laid
// out like the device's ORIGENESIS/ (default build/data, --data DIR); --patches
// DIR plays the patches of DIR with their resources next to them.
// v0.98.0: the command line, the start-up and the frame are shared with the
// device (platform/common/session.h); here are the window, the PC keys, the
// mouse PAD and the MIDI ports.
//
// PC-only keys: F11 window size 1x / 2x / 3x, F12 screenshot (as fn + J),
// F9 / F10 battery -5 / +5 %, F8 charging on / off.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <string>
#include <vector>

#include "audio_ma.h"
#include "config.h"
#include "keymap.h"
#include "midi_in.h"
#include "session.h"

static int run(int argc, char** argv) {
  og::platform::Options opt;
  int scale = 3;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--scale") {
      scale = i + 1 < argc ? std::atoi(argv[++i]) : 3;
      if (scale < 1 || scale > 3) scale = 3;
    } else if (!og::platform::parseSharedOption(argc, argv, i, opt)) {
      std::fprintf(stderr, "usage: og_sim [--scale 1|2|3]\n%s", og::platform::kSharedUsage);
      return 2;
    }
  }
  if (opt.resetSettings) {
    return og::platform::runResetSettingsCli("og_sim", opt, argc > 0 ? argv[0] : "");
  }

  og::platform::Session session("og_sim", opt);
  if (!session.init(argc > 0 ? argv[0] : "")) return 1;

  if (!SDL_Init(SDL_INIT_VIDEO)) {
    std::fprintf(stderr, "og_sim: SDL_Init: %s\n", SDL_GetError());
    return 1;
  }
  const std::string title = std::string(og::config::kProductName) + " simulator";
  SDL_Window* win = SDL_CreateWindow(title.c_str(), og::ui::kScreenW * scale, og::ui::kScreenH * scale, 0);
  SDL_Renderer* ren = win ? SDL_CreateRenderer(win, nullptr) : nullptr;
  SDL_Texture* tex = ren ? SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING,
                                             og::ui::kScreenW, og::ui::kScreenH)
                         : nullptr;
  if (!tex) {
    std::fprintf(stderr, "og_sim: SDL: %s\n", SDL_GetError());
    SDL_Quit();
    return 1;
  }
  SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
  SDL_StopTextInput(win);  // keys are buttons, never characters (UI_SPEC 5.1)

  og::platform::MiniaudioDriver audio;
  session.startAudio(&audio);

  og::ui::App& app = session.app();
  og::ui::Input& input = session.input();
  std::vector<og::ui::KeyAction>& actions = session.actions();
  og::ui::HeaderStatus& status = session.status();
  // v0.97.1: MIDI in (winmm on Windows). A message wakes the loop at once.
  // v0.98.6: every port, through the shared MidiInput (SET picks ALL or one).
  const Uint32 midiEvent = SDL_RegisterEvents(1);
  og::sim::WinmmMidi midi([midiEvent] {
    SDL_Event e{};
    e.type = midiEvent;
    SDL_PushEvent(&e);
  });
  {
    std::string why;
    if (!midi.open(session.midiInput(), why)) std::printf("og_sim: MIDI in: %s\n", why.c_str());
  }
  // v0.99.9.2: a Web command wakes the frame wait too (SDL_PushEvent is thread-safe).
  session.setWebWake([midiEvent] {
    SDL_Event e{};
    e.type = midiEvent;
    SDL_PushEvent(&e);
  });
  bool synthFn = false;  // fn held because of a PC arrow key
  int arrowsHeld = 0;

  const auto t0 = std::chrono::steady_clock::now();
  auto nowMs = [&] {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  };

  bool running = true, present = true;
  // v0.96.7 --log-keys: times from the start (SDL's clock and the frame clock).
  const double logT0 = static_cast<double>(SDL_GetTicksNS()) * 1e-6, logT0ms = nowMs();
  while (running) {
    const double ms = nowMs();
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
      switch (ev.type) {
        case SDL_EVENT_QUIT: running = false; break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
          input.releaseAll(ms, actions);
          synthFn = false;
          arrowsHeld = 0;
          break;
        case SDL_EVENT_WINDOW_EXPOSED: present = true; break;
        // v0.96.1: the PAD with the mouse: while a button is held, the
        // position in the window (the centre = 0, 0; up = +Y).
        case SDL_EVENT_MOUSE_BUTTON_UP: app.padReleased(); break;  // v0.97.1: PAD RETURN
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_MOTION: {
          float mx = 0.0f, my = 0.0f;
          if (!(SDL_GetMouseState(&mx, &my) & SDL_BUTTON_MASK(SDL_BUTTON_LEFT))) break;
          int ww = 1, wh = 1;
          SDL_GetWindowSize(win, &ww, &wh);
          app.setPad(mx / static_cast<float>(ww) * 2.0f - 1.0f, 1.0f - my / static_cast<float>(wh) * 2.0f);
          break;
        }
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
          const bool down = ev.type == SDL_EVENT_KEY_DOWN;
          const SDL_Scancode sc = ev.key.scancode;
          if (opt.logKeys && down && !ev.key.repeat)  // v0.96.7: SDL's time of the press, the frame handling it
            session.logKeyPress(static_cast<int>(sc), static_cast<double>(ev.key.timestamp) * 1e-6 - logT0, ms - logT0ms);
          if (down && !ev.key.repeat) {  // PC-only keys
            if (sc == SDL_SCANCODE_F11) {
              scale = scale % 3 + 1;
              SDL_SetWindowSize(win, og::ui::kScreenW * scale, og::ui::kScreenH * scale);
              present = true;
              break;
            }
            if (sc == SDL_SCANCODE_F12) {
              session.screenshot();
              break;
            }
            if (sc == SDL_SCANCODE_F9 || sc == SDL_SCANCODE_F10) {
              status.battery = std::clamp(status.battery + (sc == SDL_SCANCODE_F9 ? -5 : 5), 0, 100);
              break;
            }
            if (sc == SDL_SCANCODE_F8) {
              status.charging = !status.charging;
              break;
            }
          }
          const og::ui::Key arrow = og::sim::arrowKeyFor(sc);
          if (arrow != og::ui::Key::None) {
            if (down && !ev.key.repeat) {
              if (!input.held(og::ui::Key::Fn)) {
                session.keyEvent(og::ui::Key::Fn, true, ms);
                synthFn = true;
              }
              ++arrowsHeld;
              session.keyEvent(arrow, true, ms);
            } else if (!down) {
              session.keyEvent(arrow, false, ms);
              if (--arrowsHeld <= 0) {
                arrowsHeld = 0;
                if (synthFn) session.keyEvent(og::ui::Key::Fn, false, ms);
                synthFn = false;
              }
            }
            break;
          }
          if (sc == SDL_SCANCODE_SLASH) {  // v0.95: "/" is sym + N on the device
            if (down && !ev.key.repeat) {
              session.keyEvent(og::ui::Key::Sym, true, ms);
              session.keyEvent(og::ui::Key::N, true, ms);
            } else if (!down) {
              session.keyEvent(og::ui::Key::N, false, ms);
              session.keyEvent(og::ui::Key::Sym, false, ms);
            }
            break;
          }
          const og::ui::Key k = og::sim::keyFor(sc);
          if (k == og::ui::Key::None) break;
          // v0.96.8: the key's own time (SDL's, on the frame clock): a chord
          // whose keys fall into two frames still sings one syllable.
          const double keyMs = std::min(
              ms, nowMs() - static_cast<double>(SDL_GetTicksNS() - ev.key.timestamp) * 1e-6);
          if (down)
            session.keyEvent(k, true, keyMs);  // the OS repeat is ignored by Input
          else
            session.keyEvent(k, false, keyMs);
          break;
        }
        default: break;
      }
    }
    session.handleKeys(ms);
    if (session.quitRequested()) running = false;  // v0.98.0.1: --script "quit"
    // v0.97.1: MIDI in (v0.98.6: the ports come and go in the transport).
    midi.read(session.midiInput(), ms);
    session.pumpMidi(ms);

    if (session.draw(ms)) {
      void* pixels = nullptr;
      int pitch = 0;
      if (SDL_LockTexture(tex, nullptr, &pixels, &pitch)) {
        const auto& src = session.canvas().pixels();
        for (int y = 0; y < og::ui::kScreenH; ++y) {
          auto* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(pixels) + y * pitch);
          for (int x = 0; x < og::ui::kScreenW; ++x) row[x] = src[static_cast<size_t>(y * og::ui::kScreenW + x)];
        }
        SDL_UnlockTexture(tex);
      }
      present = true;
    }
    if (present) {
      SDL_RenderClear(ren);
      SDL_RenderTexture(ren, tex, nullptr, nullptr);
      SDL_RenderPresent(ren);
      present = false;
    }
    // About 30 frames per second (UI_SPEC 16.1).
    const double spent = nowMs() - ms;
    // v0.97.1: waits for an event (a MIDI message wakes it at once).
    if (spent < 33.0) SDL_WaitEventTimeout(nullptr, static_cast<Sint32>(33.0 - spent));
  }

  session.finish();  // v0.98.11.6: unsaved things kept for recovery
  session.stopAudio();
  SDL_DestroyTexture(tex);
  SDL_DestroyRenderer(ren);
  SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}

// v0.99.29 (R7): the last catch: the reason goes to the log, and what is open
// (display, sound, keyboard) is closed on the way out.
int main(int argc, char** argv) {
  try {
    return run(argc, argv);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "og_sim: stopped: %s\n", e.what());
  } catch (...) {
    std::fprintf(stderr, "og_sim: stopped: unknown error\n");
  }
  return 1;
}
