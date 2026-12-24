# Third-party software and fonts

What ORIGENESIS is built with and what it uses, and under which licenses.
ORIGENESIS itself is under the MIT License (`LICENSE`).

The full license texts are next to the files named here. The Store package
carries them in `/usr/share/doc/origenesis/`, and the fonts' next to the
fonts. On the device, SET > INFO > LICENSE shows a short list and the text of
the fonts' license.

## In the programs for the Cardputer Zero (og_zero, og_camera)

| library | version | use | license |
|---|---|---|---|
| [stb_image](https://github.com/nothings/stb) (Sean Barrett) | 2.30 | reading pictures | public domain or MIT (end of `third_party/stb/stb_image.h`) |
| [stb_image_write](https://github.com/nothings/stb) (Sean Barrett) | 1.16 | writing PNG | public domain or MIT (end of the header) |
| [stb_truetype](https://github.com/nothings/stb) (Sean Barrett) | 1.26 | drawing text | public domain or MIT (end of the header) |
| [nlohmann/json](https://github.com/nlohmann/json) (Niels Lohmann) | 3.11.3 | patches, settings, the Web editor | MIT (`scripts/store/licenses/nlohmann.LICENSE`) |
| [QR Code generator](https://github.com/nayuki/QR-Code-generator) (Project Nayuki) | 1.8.0 | the QR code of patch cards and of the Web editor's address | MIT (`third_party/qrcodegen/LICENSE`) |
| [ZXing-C++](https://github.com/zxing-cpp/zxing-cpp), the QR reader only | 3.2.2 | reading patch cards | Apache-2.0 (`third_party/zxing-cpp/LICENSE`) |
| UTF-8 decoder (Bjoern Hoehrmann), inside ZXing-C++ (`Utf.cpp`) | | text of a QR code | MIT ([text](http://bjoern.hoehrmann.de/utf-8/decoder/dfa/)) |
| [miniaudio](https://github.com/mackron/miniaudio) (David Reid) | 0.11.26 | sound output of the simulator; in og_zero only with `--audio ma` | public domain or MIT-0 (`third_party/miniaudio/LICENSE`) |
| libstdc++ and libgcc (GCC) | 13 | the C++ runtime, linked into og_zero | GPL-3.0 with the GCC Runtime Library Exception |

`third_party/zxing-cpp` holds only the files the QR reader needs; its
`Version.h` was generated from ZXing-C++'s template with every other format off.
Two of its files are changed, each with a note at the place: `src/ZXConfig.h`
(built with MinGW, its variables are not `thread_local`: their clean-up at the
end of a thread broke the heap there) and `src/LocalGrid.cpp` (one lambda
captures by reference, which the first change needs). On the device nothing
behaves differently.

## Libraries of the system, used but not included

These are shared libraries of the device's Debian 13. The programs load them;
neither the repository nor the Store package contains them.

| library | Debian package | use | license |
|---|---|---|---|
| GNU C Library | `libc6` | everything | LGPL-2.1-or-later |
| ALSA library | `libasound2t64` | sound, MIDI | LGPL-2.1-or-later |
| D-Bus library | `libdbus-1-3` | Bluetooth MIDI (BlueZ) | AFL-2.1 or GPL-2.0-or-later |
| libjpeg-turbo | `libjpeg62-turbo` | reading large JPEG pictures at a reduced size | IJG and BSD-3-Clause |
| libcamera | `libcamera0.8` | the camera (og_camera only) | LGPL-2.1-or-later |
| libstdc++ and libgcc | `libstdc++6`, `libgcc-s1` | og_camera only | GPL-3.0 with the GCC Runtime Library Exception |

## Fonts (`assets/fonts`, SIL Open Font License 1.1)

Used on the screen, on patch cards and by the Web editor.

| font | version | files | license text |
|---|---|---|---|
| [JetBrains Mono](https://github.com/JetBrains/JetBrainsMono) (The JetBrains Mono Project Authors) | 2.304 | `JetBrainsMono-Regular.ttf`, `JetBrainsMono-Bold.ttf` | `OFL-JetBrainsMono.txt` |
| [Space Grotesk](https://github.com/floriankarsten/space-grotesk) (The Space Grotesk Project Authors) | 2.000 | `SpaceGrotesk-Medium.ttf`, `SpaceGrotesk-Bold.ttf` | `OFL-SpaceGrotesk.txt` |
| [Noto Sans JP](https://github.com/notofonts/noto-cjk) (Adobe) | 2.004 | `NotoSansJP-Regular.otf` | `OFL-NotoSansJP.txt` |
| Noto Sans SC (Adobe) | 2.004 | `NotoSansSC-Regular.otf` | `OFL-NotoSansSC.txt` |
| Noto Sans TC (Adobe) | 2.004 | `NotoSansTC-Regular.otf` | `OFL-NotoSansTC.txt` |

The Noto files are the language subsets of noto-cjk (`Sans/SubsetOTF`). All
fonts are included unchanged. Under the OFL they may be bundled with software;
they may not be sold on their own.

The lettering of the ORIGENESIS logo is drawn for ORIGENESIS and is no font.

## The simulator (og_sim, on a PC)

| library | version | license |
|---|---|---|
| [SDL](https://github.com/libsdl-org/SDL) | 3.4.20 | zlib. Not in the repository ([simulator.md](simulator.md)) |

A Windows build with MinGW-w64 also links GCC's runtime (as above) and the
MinGW-w64 runtime with winpthreads (MIT and BSD style licenses) into the
programs.

## ORIGENESIS Material Prep (`tools/material_prep`, on a PC)

The source needs nothing but Python and its standard library. The `.exe` is
made with PyInstaller and therefore contains:

| | license |
|---|---|
| [Python](https://www.python.org/) and the libraries that come with it | PSF License Version 2 and the licenses in Python's documentation |
| [Tcl/Tk](https://www.tcl-lang.org/) | Tcl/Tk license (BSD style) |
| the start program of [PyInstaller](https://pyinstaller.org/) | GPL-2.0-or-later with an exception that allows any program to be bundled |

## Nothing from others

- **The Web editor** (`assets/web`) uses no library, no framework and nothing
  loaded from the internet: only its own files and the fonts above.
- **Sounds:** every sample, tape and table in `assets/` was made with
  ORIGENESIS (`scripts/make_assets_v0.3.sh`, `make_assets_v0.4.sh`,
  `make_tapes_v0.96.5.sh`, `make_tapes_v0.96.7.sh`). GRAND's tables are
  computed from a physical model (`tools/grand_proto`), without recordings.
- **Pictures:** `landscape.png` is a photo by the author; the others in
  `assets/images` are drawn by the same scripts.
- **English lyrics** are read by ORIGENESIS's own rules and word table
  (`app/lyrics_en.cpp`), without a pronouncing dictionary.
