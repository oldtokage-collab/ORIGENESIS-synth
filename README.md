**English** | [日本語](README.ja.md) | [简体中文](README.zh-Hans.md) | [繁體中文](README.zh-Hant.md)

# ORIGENESIS

A synthesizer for the [M5Stack Cardputer Zero](https://docs.m5stack.com/en/CardputerZero).
You play it on the device's own keyboard; nothing else is needed.

| | | |
|---|---|---|
| ![A grand piano, with the strings moving](store/screenshots/01_grand_piano.png) | ![The PLAY screen with a step pattern](store/screenshots/02_play_step.png) | ![A picture played as sound](store/screenshots/03_image_synth.png) |
| Grand piano | Playing with a step pattern | A picture as sound |
| ![A wavetable](store/screenshots/04_wavetable.png) | ![The singing voice and its lyrics](store/screenshots/05_singing_voice.png) | ![The looper](store/screenshots/06_looper.png) |
| Wavetable | A voice that sings your lyrics | Looper |

## What it does

- **64 patches to start with:** pianos, organs, guitars, basses, strings,
  choirs, leads, pads, bells and percussion.
- **14 sound engines:** VA, FM, Wavetable, Additive, Vector, West Coast,
  Modal, Grand piano, Voice, Vocoder, Sampler, Tape, Granular and Image Synth.
  A patch layers up to three of them, or splits them across the keys.
- **It sings.** Type lyrics in English or in romaji; each key you press sings
  the next syllable.
- **Pictures become sound.** Image Synth plays a photo from the camera, a
  picture file or one you paint in the Web editor.
- **Sound shaping:** filters and other processors, envelopes you draw point by
  point, LFOs and a modulation matrix. Tilt the device to move the sound.
- **Performing:** an arpeggiator, step patterns, glitch effects, tape stop, 58
  scales and a looper with overdubs.
- **Effects:** drive, crush, chorus, tape, comb, delay and reverb, with a
  limiter at the end.
- **MIDI:** a USB MIDI keyboard, or M5Stack's Unit MIDI on the Grove port.
- **Web editor:** make sounds in the browser of a phone or a computer on the
  same network. It is off until you turn it on.
- **Patch cards:** a patch saved as a picture with a QR code, to give to others.
- **Four languages:** English, Japanese, Simplified and Traditional Chinese.

## Which device

| | |
|---|---|
| Cardputer Zero | everything |
| Cardputer Zero Lite | it has no camera and no tilt sensor: use picture files, and move the on-screen PAD with the keys |

ORIGENESIS runs on the system the device comes with (Debian 13, 64-bit).
Headphones are a good idea: the small speaker is mono and cannot play low notes.

## Install

**From the Store** (the easiest way): connect the device to a network and open
**Store** on the launcher's home screen. Search for **ORIGENESIS**, or enter its
share code **OGEN**, and install it. Later versions come the same way; your
patches, recordings and settings stay.

**From a file:** you can do this on the device itself. Connect it to a network,
open **CLI** (the terminal) on the launcher's home screen, and run these two
commands, one after the other:

```
curl -L -o /tmp/origenesis_1.0.0_arm64.deb https://github.com/oldtokage-collab/ORIGENESIS-synth/releases/download/v1.0.0/origenesis_1.0.0_arm64.deb
sudo apt install /tmp/origenesis_1.0.0_arm64.deb
```

You may be asked for the password of your user on the device. Nothing appears on
the screen while you type it. For another version, replace every `1.0.0` with its
number from the Releases page:
<https://github.com/oldtokage-collab/ORIGENESIS-synth/releases>

If ORIGENESIS is not on the launcher's home screen afterwards, restart the device.

To remove it: `sudo apt remove origenesis`. Your patches, recordings and
settings stay in the folder `ORIGENESIS` of your home folder; delete that folder
if you do not want them any more.

## Your first sound

1. Choose **ORIGENESIS** on the launcher's home screen. The PLAY screen comes up.
2. Press `A`: a C on the grand piano. `A` `D` `G` together are a C major chord.
   The row `A` ... `L` is the white keys, the row above it the black ones.
3. Hold `Space` to let the notes ring, like a piano's pedal.
4. `9` and `0` go to the previous and the next patch.
5. `fn` + `S` and `fn` + `D` turn the volume down and up.
6. `fn` + `H` shows what the keys do on the screen you are on.
7. To quit, hold `ESC` for about 2.5 seconds.

To change the language: `Shift` + `TAB` opens **SET**; choose **LANGUAGE**.

While ORIGENESIS runs it uses the sound card directly, so other apps are not
heard. They are again after you quit.

## Manual

- **Quick Start Guide**, start here: [English](docs/manual/QuickStart_en.md) · [日本語](docs/manual/QuickStart_ja.md) · [简体中文](docs/manual/QuickStart_zh-Hans.md) · [繁體中文](docs/manual/QuickStart_zh-Hant.md)
- **Reference Guide**, every screen and key: [English](docs/manual/Reference_en.md) · [日本語](docs/manual/Reference_ja.md) · [简体中文](docs/manual/Reference_zh-Hans.md) · [繁體中文](docs/manual/Reference_zh-Hant.md)

The same guides are on the [Releases](https://github.com/oldtokage-collab/ORIGENESIS-synth/releases) page as PDF files. There you also find
**ORIGENESIS Material Prep**, a Windows app that puts your own sounds and pictures into a form
ORIGENESIS can use ([how to use it](tools/material_prep/README.md)).

On the device, `fn` + `H` shows the keys of the screen you are on. There is also a list of the
[keys of every screen](docs/keys/en.md).

## Build

You need CMake 3.16 or later and a C++17 compiler.

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build
```

This builds the engine, the tools (for example `og_render`, which turns a patch
and a score into a WAV file) and the tests. With SDL3 there is also `og_sim`, the
same screens and sound on a PC.

- [Windows](docs/building_on_windows.md)
- [The PC simulator](docs/simulator.md)
- [The device](docs/device.md): cross-building on a PC and copying. Do not build
  on the device; it does not have enough memory.

How it works inside: [architecture](docs/architecture.md),
[patch format](docs/patch_format.md), [parameters](docs/parameters.md),
[patch cards](docs/patch_card.md), [adding a sound engine](docs/adding_a_mode.md).
What changed in each version is in the [changelog](CHANGELOG.md).

## License

ORIGENESIS is under the [MIT License](LICENSE), © 2026 Tokagetchi. The fonts and
libraries it uses have their own licenses:
[docs/third_party_licenses.md](docs/third_party_licenses.md).

ORIGENESIS is an independent project and is not made by M5Stack.

## Thanks

To the authors of the libraries ORIGENESIS is built with: nlohmann/json, stb, QR
Code generator, ZXing-C++, miniaudio and SDL; to the makers of the fonts
JetBrains Mono, Space Grotesk and Noto Sans; and to M5Stack for the Cardputer
Zero.
