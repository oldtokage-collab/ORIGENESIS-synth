# The simulator (og_sim)

`og_sim` runs ORIGENESIS in a PC window: the same engine, the same screens
(320 x 170) and the same Web Editor as on the device. Only `platform/sdl`
differs (the window, the PC keys, the mouse, the PC's sound and MIDI); the
command line, the start-up and the frame are shared with the device in
`platform/common` ([device.md](device.md)).

What every key does on every screen is not repeated here: **fn + H** (Caps
Lock + H) shows it on the screen itself, and the same lists are in
[keys/en.md](keys/en.md) (also `ja`, `zh-Hans`, `zh-Hant`), written by the
program from its own table.

## Building

`og_sim` needs SDL3. Without it the rest of the project builds as before and
CMake prints `og_sim: SDL3 not found`.

- **Windows (MinGW):** download `SDL3-devel-<version>-mingw.zip` from the
  official SDL releases (github.com/libsdl-org/SDL/releases) and copy the
  contents of its `x86_64-w64-mingw32` folder (`bin`, `include`, `lib`,
  `share`) into `third_party/SDL3/`. That folder is not in the repository
  (used now: SDL 3.4.20). The build copies `SDL3.dll` next to `og_sim.exe`.
  More: [building_on_windows.md](building_on_windows.md).
- **Linux:** install the SDL3 development package of the distribution.

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
build/platform/og_sim
```

## The data folder

The patches, their material and the settings are in a folder laid out like the
device's `ORIGENESIS/`: `build/data/`, with `Patches/`, `Samples/`, `Tapes/`,
`Images/`, `Tables/`, `Lang/`, `Cards/`, `Patterns/`, `Cache/` and
`settings.json`. Every build copies the factory patches, the material of
`assets/` and the languages there (the `og_data` target); files added there
stay. What is changed or saved in the simulator is written there, as on the
device. `--data DIR` takes another folder.
A `.json` file added to `Lang/` adds a language.

## Options

| option | meaning |
|---|---|
| `--scale 1\|2\|3` | window size (default 3) |
| `--data DIR` | the data folder (default `build/data`) |
| `--patches DIR` | instead of a data folder: the patches of DIR, the material relative to DIR; the settings are not saved |
| `--factory DIR` | the program's own copy of the factory files |
| `--fonts DIR` | the fonts (default `assets/fonts`) |
| `--shots DIR` | where screenshots go (default `screenshots/`) |
| `--lang en\|ja\|zh-Hans\|zh-Hant` | the language (default: `settings.json`, else English) |
| `--no-audio` | no sound: the screens and the Web Editor only |
| `--period FRAMES` | the audio callback's size, instead of SET > AUDIO |
| `--splash`, `--no-splash` | the start screen shown or not (default: shown, but not with `--script`) |
| `--script "..."` | keys pressed by the program (below) |
| `--web-port PORT` | the Web Editor's port, instead of SET > WEB |
| `--log-keys` | print every key as it comes in |
| `--log-midi` | print every MIDI message, but the clock: a MIDI monitor (`B0 07 40  ch 1  CC 7 = 64`) |
| `--glitch hold\|toggle` | the GLITCH key, instead of PERF > GLITCH > KEY |
| `--keys piano\|scale`, `--scale-name NAME`, `--root 0..11` | the first patch's scale lock, scale and root (PERF > KEY), not saved |
| `--chord-window MS` | the chord window, saved |
| `--reset-settings` | back up `settings.json`, write the defaults and end |

## The keys on a PC

Keys are read by position (scancode), so the table holds for any PC layout.

| Cardputer Zero | PC |
|---|---|
| 1 .. 0, Q .. P, A .. L, Z .. M | the same keys |
| DEL | Backspace, Delete |
| ENTER, SPACE, TAB, ESC | Enter, Space, Tab, Esc |
| shift | Shift (left or right) |
| ctrl | left Ctrl |
| alt | left Alt |
| **fn** | **Caps Lock** or **right Alt** |
| **sym** | **right Ctrl** or **;** |
| TALK | Insert |
| fn + F / Z / X / C (the printed arrows) | the arrow keys |
| the tilt | the PAD: left Alt + F / Z / X / C (Shift: larger steps), or the mouse with a button held (its place in the window is X / Y) |

With a Japanese keyboard, Caps Lock is the 英数 key. The PC's input method is
not used: keys are buttons, never characters.

Only on the PC:

| PC | action |
|---|---|
| F11 | window size 1x / 2x / 3x |
| F12 | screenshot (as fn + J) |
| F9 / F10 | battery -5 % / +5 % (a pretended value) |
| F8 | charging on / off (pretended) |

## What differs from the device

- No tilt sensor and no camera: the PAD stands in for the tilt, and IMG
  shows no camera key.
- Sound: the PC's default output through miniaudio.
- The CPU load in the header is the PC's. How many voices the device can play
  is measured there ([benchmarks.md](benchmarks.md)); MAX VOICES is the
  device's number here too.
- MIDI (Windows): the ports of the system, chosen in SET > MIDI > IN PORT. No
  Grove DIN, no BLE-MIDI.
- Volume keys, the headphone socket, the backlight: the device's.

## The Web Editor

SET > WEB > WEB EDITOR switches it on; the page is then at
`http://localhost:8910` (or the port in SET), with the PIN shown on the
screen. `og_sim --no-audio` is enough to work on its pages.

## Keys pressed by the program

`--script "..."` lets og_sim (and og_zero on the device) press keys by itself,
for checks that have to be the same every time:

```
build/platform/og_sim --no-audio --lang en --shots shots --script "tab*8 sym+n 7 7 7 fn+z*3 1 2 3 shot quit"
```

Words, separated by spaces: a key name (`1` .. `0`, `q` .. `m`, `del`,
`enter`, `space`, `esc`, `tab`, `fn`, `sym`, `shift`, `ctrl`, `alt`),
`mod+key` (the key with the modifier held; several: `fn+shift+z`), `key*N`
(N times), `key~MS` (held that long), `shot` (a screenshot to `--shots`),
`wait:MS`, `quit`. The keys go through the same input code as real ones: the
first 0.5 s after the start, then one about every 150 ms.

## Screenshots

fn + J (or F12) writes `og_<date>_<time>_<n>_1x.png` and `_3x.png` into the
screenshot folder. Without a window, `og_uishot` draws screens after a key
sequence:

```
build/tools/og_uishot --out DIR NAME=KEYS ...
build/tools/og_uishot --out shots mod=tab,tab,tab,tab,x set=shift+tab
```

KEYS is a comma-separated list of key names with optional modifiers
(`shift+tab`, `fn+j`); `down:7` / `up:7` only press / release a key,
`wait:300` lets 300 ms pass. `--lang`, `--theme glow|offwhite|cud|hc`,
`--data DIR` and `--patches DIR` choose what is drawn, `--sound` runs the
engine too; `--battery`, `--cpu`, `--imu`, `--volume`, `--tape` and
`--disk-free` pretend a state of the device.

`og_uibench` times a full redraw of each screen
([ui_benchmarks.md](ui_benchmarks.md)). A screen that did not change is not
drawn again.
