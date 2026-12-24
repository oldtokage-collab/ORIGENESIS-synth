# The device: M5Stack Cardputer Zero (v0.98.1)

`og_zero` is ORIGENESIS on the device: the screens on the panel, the
device's keys (v0.98.0) and the sound through ALSA (v0.98.1). The screens are
the same code as in the simulator; what the two programs share is
`platform/common/`, what is the device's own is `platform/zero/`.

## The device

| | |
|---|---|
| Board | Raspberry Pi Compute Module 0 (4 x Cortex-A53, 1.0 GHz), 352 MB of memory visible |
| System | Debian 13 (trixie), kernel 6.18 (PREEMPT), glibc 2.41 |
| Panel | ST7789V on SPI (60 MHz), 320 x 170, RGB565; DRM device `/dev/dri/cardputer-zero-internal`, fbdev `/dev/fb0` |
| Keyboard | TCA8418, 5 rows x 10 columns, 46 keys; `/dev/input/by-path/platform-3f804000.i2c-event` |
| Sound | ES8389, `hw:CARD=ES8389Audio,DEV=0`, used at 48 kHz, S32_LE; a speaker (on the left output only) and a 3.5 mm headphone socket; a microphone (the left input). PipeWire holds it unless stopped |
| Others | BMI270 + BMM150 (IIO), IMX219 camera (libcamera), bq27220 battery |

M5's launcher (`APPLaunch`, a user service) draws on the same panel and reads
the same keys. From SSH it is stopped while `og_zero` runs (`run.sh`); started
from the launcher, og_zero is its child and grabs the keys (v0.98.3, below).

## Build (on the PC) and copy

Building on the device is not practical (the whole tree needs more memory
than it has: `-j2` exhausts the swap). The programs are cross-built on the PC
and copied.

Needs, on Linux (on Windows: inside WSL): `g++-aarch64-linux-gnu`, `cmake`,
`ninja-build`. The cross compiler's glibc must not be newer than the device's
2.41, so use a distribution that is older (Ubuntu 24.04: glibc 2.39).
libstdc++ and libgcc are linked into the programs; `scripts/zero/build.sh`
checks the newest glibc symbol each program needs and fails when the device
does not have it (v0.98.1: `GLIBC_2.38`; the programs need only `libc.so.6`,
`libm.so.6`, the loader, and og_zero `libasound.so.2`, which the device has).

ALSA (v0.98.1): og_zero is built against the device's own ALSA headers and
library. `deploy.sh` copies them from the device once into
`~/og-build/sysroot-zero` (WSL's home on Windows; CMake: `OG_ALSA_ROOT`), so
nothing has to be installed for it on either side.

```
# the device's address: user@address, in the environment or in scripts/zero/host.local (not in Git)
export OG_ZERO_HOST=user@device

scripts/zero/deploy.sh --data     # build, copy programs, fonts and the factory data
scripts/zero/deploy.sh            # build and copy the programs and the languages (lang/, every time since v0.99.6)
```

On Windows run it from Git Bash; the build runs in the WSL distribution
`OG_WSL_DISTRO` (default `Ubuntu-24.04`). On the device:

```
~/ORIGENESIS/                 the data folder (SPEC 16): Patches/ Samples/ Tapes/ Images/ Tables/ Lang/ settings.json ...
~/ORIGENESIS/bin/             og_zero, og_bench, og_render, run.sh, latency.py, latency_onset.py
~/ORIGENESIS/bin/assets/fonts the fonts
```

**Factory patches with new numbers.** The grand piano became 01: 01 .. 56 of
v0.99.19 .. v0.99.31 are 02 .. 57 and 57 Modal Tilt Bell is no longer in the
set. A data folder that has the old set keeps the old files: `deploy.sh`
without `--data` does not touch `Patches/`, and `--data` (or the Store build's
first start after an update, `app/first_run.*`) adds the 57 new names beside
them, so 56 patches would be there twice with the same ID. Before that, with
ORIGENESIS closed, on the device:

```
python3 renumber_factory.py ~/ORIGENESIS ~/ORIGENESIS/bin/factory --extra extra           # only prints
python3 renumber_factory.py ~/ORIGENESIS ~/ORIGENESIS/bin/factory --extra extra --apply
```

(`scripts/zero/renumber_factory.py`, and `extra` a copy of
`assets/patches/extra/`.) It touches only files that are still the factory's
own, byte for byte but for the number, and moves the old ones to
`Backup/renumber_<date>/` (`--undo` with that folder puts them back); patches made, saved or edited by the user stay as
they are. Factory Reset puts the new set in place too.

The whole cross-build takes about 2 minutes on a 2-core laptop (the device
needed 45 minutes for two of the tools). The cross-built engine is as fast on
the device as one built there (og_bench, 13 modes: within 3 %, MODAL 21 %
faster, VECTOR 9 % slower).

## Run

From M5's launcher (v0.98.3): choose **ORIGENESIS** on the home screen and
press Enter or OK. **Keep holding ESC** (2.5 s) to end it; the
launcher's home screen comes back. Needs the launcher entry (below, once).

From SSH (for development):

```
ssh -t user@device ORIGENESIS/bin/run.sh [options]
```

Both start `og_zero --data ~/ORIGENESIS` as a transient user service
(`systemd-run --user`, unit `og_zero.service`) and use
`og_session.sh`: `begin` remembers the backlight, the codec's mixer controls
and whether the launcher runs; v0.98.11.4: PipeWire keeps running (as for
M5's own apps) and `begin` only asks it to let go of the card now
(`pactl suspend-sink … 1`); og_zero then opens the card itself. v0.98.11.5:
the launcher keeps a sound stream open for about 10 s after each of its
sounds (measured), and PipeWire holds the card meanwhile, so when the card is
still held `begin` loads a silent sink (`module-null-sink`, `og_hold`) and
moves the streams playing on the card's sink there: the card is let go in
about 0.35 s, the streams live on, nothing is stopped or restarted. `end`
unloads `og_hold` (the streams go back to the speaker); the next `begin`
removes one left behind. og_zero waits 2 s more and then tries again every
second without waiting, with "The sound device is in use" in the header,
until it opens. `end` puts the rest back. `OG_PIPEWIRE=stop` stops PipeWire
as up to v0.98.11.3 (for comparisons).
`end` is the service's `ExecStopPost`, so it runs however og_zero ends (its
own end, a crash, `kill -9`). og_zero puts back the mixer controls itself
when it ends normally; after a crash or a kill `end` writes back the values
read before the start.

- `run.sh` (SSH) also stops the launcher and starts it again; og_zero's
  output comes to the terminal.
- `launch.sh` (the launcher entry's Exec): the launcher runs it as its child
  and waits, so the launcher keeps running (stopping it would end its
  children); meanwhile it neither reads the keys nor draws, and its home
  screen comes back at once when launch.sh returns. (Up to v0.98.11.3
  PipeWire was stopped; the launcher lost its sound stream for good and
  `end` restarted it, showing its start screen.) og_zero's output goes to
  `~/ORIGENESIS/og_zero.log`; the start before keeps its log as
  `og_zero.prev.log` (v0.98.11.6, one only).
- Both pass `--exit-with <their pid>`: when the start script is killed (even
  with SIGKILL) og_zero ends within half a second and the service puts
  everything back. (v0.99.29: a file being saved is brought to the card
  first; systemd waits up to 30 s for that. Ctrl+C three times ends it at once.)
- **Why a user service:** a user service may use real-time priority on the
  device as delivered (SCHED_FIFO up to 20); an SSH shell may not
  (`ulimit -r` is 0). The audio thread runs at SCHED_FIFO 20 on core 3.
- **PipeWire and the card (v0.98.11.4):** while og_zero holds the card, a
  PipeWire client that plays only fails ("Device or resource busy"), and
  PipeWire opens the card again once og_zero has let go (measured). The
  card's profile is never set to "off" (WirePlumber would save it: the card
  off after the next boot). `suspend-sink 0` is not sent at the end: it
  opens the card and keeps it open (measured); a client that plays wakes the
  sink by itself. PipeWire's processes stay in memory (about 12 MB less
  available to og_zero, `devdocs/device/v0.98.11.4/`). With `--audio null`
  or `--no-audio` PipeWire is left alone.

Ending it (checked with v0.98.3):

- **ESC held** for 2.5 s: after one second a bar shows how long to go on, let
  go before the end and nothing happens. Not while typing (ESC ends the
  typing). Unsaved edits of the patch and an unsaved loop are kept and offered
  back at the next start. The settings are saved.
- Ctrl+C in the terminal that started `run.sh` (with `ssh -t`), the terminal
  closed, the connection lost.
- From another session: `ssh user@device "systemctl --user stop og_zero"`
  (or `pkill -TERM -x og_zero`).
- og_zero ending by itself (an error, a crash), the start script killed.
- The launcher's own ESC held for 3 s (it ends the app's process group) does
  not reach the launcher while og_zero runs: og_zero grabs the keys.

Only one og_zero runs at a time; a second start ends (exit code 3). If
nothing was put back (a power cut does it too: a reboot puts it all back):

```
systemctl --user stop og_zero
ORIGENESIS/bin/og_session.sh end
```

Start-up time (v0.98.3, from the launcher's start of `launch.sh`): about
0.75 s until og_zero runs (stopping PipeWire, `systemd-run`), the first
picture at 0.7 - 0.9 s of og_zero, the sound and the keys ready at 1.0 - 1.1 s:
**1.7 - 2.1 s** in all (5 starts). Most of og_zero's part is reading the fonts
(18 MB of CJK fonts). v0.99.36: from there the start screen (the logo, 5 s)
covers PLAY; any key ends it at once. `--no-splash` leaves it out.

### install.sh / uninstall.sh (v0.98.10)

`~/ORIGENESIS/bin/install.sh` puts the launcher entry below, the governor
unit and its polkit rule, and the memory lock / real-time limits of the
user's services in place, and `uninstall.sh` takes them away (docs/INSTALL.md;
the commands and what they change: `devdocs/device/SYSTEM_CHANGES.md` §6).
`install.sh --status` shows what is installed and the limits in force.
`og_session.sh` starts `origenesis-perf.service` (governor `performance`)
before og_zero and stops it after, when it is installed; `OG_GOVERNOR=keep`
leaves the governor alone (for comparisons: `scripts/agent/mem.sh run ...
--keep-governor`, `scripts/agent/bench.sh --governor-performance`).

With the 64 MiB limit og_zero locks, after its code, the engine's own memory
(`Engine::memoryRanges()`: 11.9 MB at the start, + 11.0 MB when the looper is
first used; never the material) and writes it to its log:
`memory locked: X of Y MB (..., engine N MB)` and `looper memory: +N MB
locked`. With the 8 MB of a device as delivered it locks what it did before.

### The launcher entry (once, by the author: sudo)

From v0.98.10 `install.sh` does this. M5's launcher (`APPLaunch.service`, a user service) lists the
`*.desktop` files of `/usr/share/APPLaunch/applications/` (only there) with
their `Name`, `Exec` (absolute) and `Icon` (a PNG, a path under
`/usr/share/APPLaunch`; its own apps use 100 x 100). Both folders belong to
root. `deploy.sh` puts the entry (its `Exec` this device's
`~/ORIGENESIS/bin/launch.sh`) and the icon next to the programs:

```
sudo install -m 644 ~/ORIGENESIS/bin/origenesis.desktop /usr/share/APPLaunch/applications/origenesis.desktop
sudo install -m 644 ~/ORIGENESIS/bin/origenesis_100.png /usr/share/APPLaunch/share/images/origenesis_100.png
systemctl --user restart APPLaunch
```

Undo:

```
sudo rm /usr/share/APPLaunch/applications/origenesis.desktop /usr/share/APPLaunch/share/images/origenesis_100.png
systemctl --user restart APPLaunch
```

The icon is made by `og_icon` (tools/og_icon) into
`assets/launcher/origenesis_100.png` (the logo's zero, drawn by `store/icon/make_icons.py`).

### Options

Options of `og_zero` (plus the simulator's: `--data`, `--lang`, `--period`,
`--log-keys`, ... see docs/simulator.md):

| option | |
|---|---|
| `--display auto\|drm\|fb` | the panel through DRM (default; fbdev when DRM does not open) or fbdev |
| `--display-path DEV` | the DRM card or fb device |
| `--full-frames` | send the whole screen every time (default: only the rectangle that changed) |
| `--kbd PATH`, `--no-keys` | the keyboard's event device; no keyboard |
| `--brightness N` | backlight in percent while it runs (default 80; -1: leave it) |
| `--fps N` | frames a second (default 30) |
| `--log-keys` | every key event: MSC_SCAN, row / column, key code, the key it is read as |
| `--perf` | one line of measurements a second (frames, the longest gap between two (v0.99.29), the audio blocks, underruns, memory, temperature, clock) |
| `--audio alsa\|ma\|null` | the sound: ALSA directly (default), miniaudio's ALSA backend (the first stage of v0.98.1, a spare), none (the engine runs against the clock) |
| `--period N`, `--periods N` | frames per audio period (shared option) and periods in the output buffer, 2 .. 4; default from `settings.json`, 128 x 3 on a fresh data folder |
| `--rt-priority N`, `--audio-cpu N` | the audio thread's SCHED_FIFO priority (default 20, 0: none) and core (default 3, -1: any) |
| `--mic-record S` | keeps the microphone's first S seconds and the key presses' times (`~/ORIGENESIS/mic_record.wav / .txt`), for `latency.py` |
| `--no-mlock` | leaves the program's memory unlocked (v0.98.1.1; to compare) |
| `--block-log FILE` | (v0.98.2) every `process()` call over 75 % of its period or with a major page fault: its time, the audio thread's CPU time in it, page faults, context switches (involuntary = preempted), the voices, what happened in it (note on, patch swap, morph, ARP); and once a second the clock, the memory left, swapping and the interrupts on the audio core. A summary at the end ("computed" / "held up" / "faulted"). Then the spread of all calls (median, 99 %, 99.9 %, worst, in steps of 32 us), by the voices sounding and by the notes started, and the engine's counters. v0.98.2.1: a `mem` line every second, og_zero's memory in swap and how much of the engine's memory and of the patch's material is out of memory |
| `--frame-log FILE` | (v0.99.38) the first 30 s of frames, written when og_zero ends: when each began, where the start screen was, and what took the time (the Web Editor, the app's screen, the start screen, the panel) |
| `--hold-clock on\|heavy\|off` | goes before SET > AUDIO CLOCK HOLD (ON by default, takes effect at once), to measure. Keeps the CPU at 1000 MHz under the `ondemand` governor of a device as delivered, without any right or setting: while there is sound and 5 s after it (`heavy`: only while `process()` takes over half its period), a thread of the lowest priority (`SCHED_IDLE`, never on the audio core) keeps one core counted as busy, 92 % of every 8 ms, resting in `WFE`. Not in silence, not at 75 C or more (again below 70 C), not under `performance`. System monitors show that core as in use |
| `--no-key-thread` | (v0.98.2) reads the keys between frames on the UI thread, as up to v0.98.1 (to compare the key-to-sound time) |
| `--no-midi` | (v0.98.6) no MIDI input (to compare) |
| `--no-imu` | (v0.98.7) no IMU: the PAD only (SET > IMU/PAD) |
| `--imu-log` | (v0.98.7) prints the tilt every 0.2 s (degrees, the shake, the values the sources get, the gyroscope's sign): to check the directions |
| `--midi-through` | (v0.98.6) also takes the kernel's loopback port Midi Through (14:0), so a test can play og_zero with `aseqsend -p 14:0 90 3C 64` or `aplaymidi -p 14:0 file.mid` |
| `--mic-limit DB` | the speaker's limit while a patch listens to the microphone (v0.98.1.2; default -12, to measure where howling starts) |
| `--tour [--tour-seconds S] [--tour-part all\|screens\|patches] [--report FILE]` | drives itself through every tab and every patch and writes a report |
| `--display-test` | how fast the panel takes whole and partial updates |
| `--script "..."` | keys pressed by the program (also in og_sim): `tab*8 sym+n 7 fn+z*3 shot wait:500 quit`; words: a key name, `mod+key`, `key*N`, `key~MS` (held MS ms, v0.98.3), `shot`, `wait:MS`, `quit` |
| `--exit-with PID` | (v0.98.3) ends when that process has gone (the start scripts pass their own) |

## Display

- **DRM (the default).** A dumb buffer (RGB565) on the panel's DRM device,
  shown with SETCRTC; `DIRTYFB` sends a rectangle and returns when the panel
  has it. Plain ioctls on the kernel headers, no libdrm. The program is the
  DRM master of that device while it runs; when it ends the kernel shows its
  fbdev picture again.
- **fbdev (the fallback).** `/dev/fb0`, mapped; the changed rows are written.
  This is what M5's own apps (LVGL) use. The kernel sends to the panel later,
  at its own pace.
- **Only what changed is sent.** Every frame is compared with the one shown
  (`platform/common/screen_diff`); the bounding rectangle of the difference is
  converted to RGB565 and sent.

`og_zero --display-test`, 5 s per row, every pixel of the area changing:

| display | area | updates on the panel / s | ms per update |
|---|---|---|---|
| DRM | whole screen 320 x 170 (108,800 bytes) | 39 | 25.2 |
| DRM | band 320 x 40 | 159 | 6.2 |
| DRM | scope area 208 x 96 | 103 | 9.6 |
| DRM | small 64 x 24 | 1191 | 0.8 |
| fbdev | whole screen, written 192 times a second | 18 | (0.9 to write) |
| fbdev | whole screen, written 29 times a second | 16 | |
| fbdev | band / small area, written 29 times a second | 15 - 16 | |

fbdev refreshes the panel 15 to 19 times a second whatever is written, so it
cannot show 30 frames a second. DRM can (39 whole screens a second), and with
only the changed rectangle a frame of the PLAY screen takes 5 - 8 ms to send.

## Keys

The keyboard is read through evdev, grabbed (the desktop and the launcher do
not see the keys), with event times on the monotonic clock.

M5's kernel driver has three key tables and switches them while fn or sym is
active, so the key **code** of a key depends on the layer (F is `KEY_F`,
`KEY_UP` with fn). Every key event comes with `MSC_SCAN` = row x 16 + column,
the key's position in the matrix, which does not change. The device is read
by that position only (`platform/zero/keymap.cpp`, UI_SPEC 5.1):

```
row 0:  2 3 4 5 6 7 8 9 0 DEL
row 1:  Q W E R T Y U I O P
row 2:  A S D F G H J K L ENTER
row 3:  ctrl alt Z X C V B N M SPACE
row 4:  ESC shift fn sym 1 . . . . TAB
```

Measured on the device with the keys pressed by hand:

- All 46 keys arrive with their position, with fn held too.
- There is no TALK key (the key sticker shows one; `Key::Talk` stays without
  a key).
- While sym is active, F, Z, X and C send nothing at all (their entry in the
  driver's sym table is empty). sym is not used by the screens except "/"
  (sym + N), which arrives.
- The driver keeps fn, sym and shift "one shot": pressed and let go alone,
  the release is reported only when the next key is released (same
  timestamp). The program takes the driver's presses and releases as the
  modifier state, so a tapped modifier applies to the next key, as in the
  device's other apps. Held modifiers work as usual.
- About 9 keys at once arrive. Whether some combinations ghost is not settled
  (the keys are small; the test was not conclusive).

## Sound (v0.98.1)

- **ALSA directly** (`platform/zero/audio_alsa.cpp`): S32_LE (24 bits on
  top), 48 kHz, blocking `snd_pcm_writei` on a thread of its own at
  SCHED_FIFO 20 on core 3. Every underrun is counted (`--perf`, the tour, the
  last line when og_zero ends). `--audio ma` plays through miniaudio's ALSA
  backend instead (it picks S16_LE; no underrun count).
- **Buffer:** 128 frames x 3 periods (8 ms) on a fresh data folder; SET >
  AUDIO > BUFFER and `settings.json` (`audio.buffer`, `audio.periods`) change
  it. Measured with the tour (19 patches, 4 notes each):

  | buffer | underruns | worst block |
  |---|---|---|
  | 256 x 2 (10.7 ms) | 1 | 8.8 ms (once) |
  | 128 x 3 (8.0 ms) | 0 | 3.2 ms (10 Image Synth Ruins) |
  | 128 x 2 (5.3 ms) | 5 | 3.1 ms |
  | 64 x 3 (4.0 ms) | 1450 | 4.6 ms |

  Ten minutes of 18 Vocoder Robot Choir (4 notes) at 128 x 3: no underrun,
  blocks 0.8 ms on average and 1.1 ms at worst of 2.7 ms, 50 - 52 C, no
  throttling (the `ondemand` governor keeps the clock at 700 MHz most of the
  time).
- **Speaker and headphones:** the speaker hangs on the left output alone, so
  while no headphones are in both channels carry (L + R) / 2. v0.98.3.1 (SPEC 19
  #112): this is the engine's speaker path, after the output limiter: (L + R)
  / 2, SET > AUDIO SPEAKER EQ (off by default: 24 dB / octave below 200 Hz,
  +3 dB at 2.5 kHz), +3 dB, then a second limiter like the output's (the
  speaker's sound is 1.5 ms later). The screen, the meters and resampling
  keep the stereo output. With headphones
  in, the kernel switches the speaker off; og_zero follows the socket
  (`ES8389-Audio Headphones`, `SW_HEADPHONE_INSERT`). There is no setting:
  the headphones when they are in, the speaker otherwise.
- **Volume** (UI_SPEC 5.2): og_zero owns it, the codec's DAC volume: fn + S
  down, fn + D up (2 dB a press, repeating), fn + A mute. The speaker
  (default -6 dB) and the headphones (default -13 dB; v0.98.11.8, were -13 / -20) are remembered apart
  (`audio.volume_speaker`, `audio.volume_headphones`); the header shows the
  volume for 1.5 s. The samples themselves are not scaled.
- **Microphone:** the same card's capture side, open only while the patch
  listens to it (GRAN LIVE INPUT, VOCODER MIC); its own thread at SCHED_FIFO
  19, 2.7 - 10.7 ms of delay. v0.98.1.2: the built-in microphone read across
  its two wires (`PGAL Select = DifferentialL`), or the headset's (`Line 2P`,
  as the kernel chooses) while headphones are in; SET > AUDIO > MIC: BUILT-IN
  keeps the built-in one (the socket tells headphones, not whether they carry
  a microphone). Either is on the left capture channel. SET > AUDIO > MIC
  GAIN is the codec's PGA, 0 - 42 dB in 3 dB steps, 36 dB by default (M5's
  saved value is 24 dB, too quiet: a voice at 30 cm came in at -52 dBFS).
  While a patch listens to the microphone and no headphones are in, the
  speaker is held at -18 dB at most (howling; v0.98.11.9, was -12) and the header says so;
  `--mic-limit DB` changes that limit to measure where howling starts.
  v0.98.11.9: the headset's microphone has a gain of its own
  (`audio.mic_gain_headset`, default 42 dB; the built-in one's stays `audio.mic_gain`, 36 dB). The
  limit is 6 dB below where howling started with the device held in the hand
  (-6 dB, v0.98.1.3). Through the speaker the vocoder is hard to hear over
  one's own voice; headphones are recommended.
- **Memory (v0.98.1.1):** with 352 MB and the desktop running, loading a big
  patch (09 Tape Flute) pushed out pages the audio thread needed, and it
  waited for the microSD (15 - 20 ms blocks). og_zero now locks what the
  audio thread runs through within the 8 MB a process may lock: its own
  code and data, the code of libc, libm and libasound (7.4 MB), and the audio
  threads' stacks. Samples are read in pieces and dropped from the page
  cache once read.
- **Key to sound:** the buffer gives 5.3 - 8.0 ms and the next block up to
  2.7 ms. Up to v0.98.1 a key that arrived while the UI thread drew or sent a
  frame waited for it (up to about 25 ms on PLAY). v0.98.2: the keys have
  their own thread (SCHED_FIFO 10), which sends the keys that make sound
  (the keyboard, N / M / V / B, on PLAY Z / X / Space) to the engine at once
  through the engine's second event queue (`ui/key_router`), and hands every
  key on to the UI thread through a lock-free queue. After a key it did not
  take (TAB, a soft key, a modifier held) it waits until the app has handled
  it. `run.sh --mic-record 25` and
  `python3 ORIGENESIS/bin/latency.py ~/ORIGENESIS/mic_record` measure it with
  the device's own microphone (the speaker on: no headphones; tap a note key
  firmly about once a second).

## Measurements (v0.98.0)

Device as delivered (desktop session and PipeWire running), governor
`ondemand`, the engine thread at normal priority, period 256 frames
(5.33 ms), `og_zero --tour` with a chord of 4 notes held.

**Screens** (DRM, changed rectangle only): every screen that moves is shown
at 30 frames a second.

| screen | sent / s | draw ms | send ms (mean / max) | part of the screen sent | could do / s | UI thread |
|---|---|---|---|---|---|---|
| PLAY, Scope | 30.4 | 4.9 | 7.6 / 12.7 | 28 % | 80 | 23 % |
| PLAY, Stereo | 30.5 | 6.4 | 6.5 / 11.4 | 22 % | 78 | 28 % |
| PLAY, Spectrum | 27.8 (30.3 drawn) | 8.6 | 5.4 / 10.3 | 18 % | 71 | 33 % |
| PLAY, Spectrogram | 30.4 | 8.4 | 5.7 / 13.3 | 18 % | 71 | 33 % |
| FX | 27.9 (29.7 drawn) | 9.7 | 0.6 / 0.8 | < 1 % | 97 | 31 % |
| CH A / MOD / PERF (the list, and after Enter) | 7 - 11 | 7.1 - 9.2 | 0.6 - 0.7 | < 1 % | 101 - 130 | 8 - 9 % |
| PATCH, after Enter | 6.9 | 14.6 (max 16.9) | 1.0 / 10.3 | 2 % | 64 | 19 % |

v0.98.3.1: PLAY's spectrogram analyses 8192 frames instead of 1024 (SPEC 19 #112).
`og_uibench` on the device (best of 3 runs of 120 frames, the init patch, 3 notes):
the Spectrogram frame 6.4 - 6.5 ms before, 8.9 ms after (+2.4 ms; 27 % of a 30 fps frame).
With an Image Synth patch playing (a camera photo, 32 rows), `og_zero --perf`
drew it at 30 frames a second, 7 - 10.5 ms a frame.

"could do" = 1000 / (draw + send): the rate the screen reaches when every
frame changes; the lowest is 64 a second (PATCH after Enter). A screen that does
not change is not drawn again, so "sent" is low on the lists by design. With
`--full-frames` the PLAY screen still shows 30.6 a second but each frame
takes 25.5 ms to send (could do 31 - 33; MOD and PATCH would fall to 28 - 29
if they changed every frame). Through fbdev the program writes 30 a second
and the panel shows about 15.

**Memory.** 35 MB resident with the factory patches loaded one after the
other; 67 MB while 09 Tape Flute (36 MB of tape) plays; 83 MB at its highest
(while that patch loads next to the one playing).

**The engine** (`process()` calls of 256 frames, the engine against the
clock, UI running):

| patch | steady, mean / worst of the period | note on, worst | late calls |
|---|---|---|---|
| 02 VA Acid Bass (lightest) | 7 % / 9 % | 10 % | 0 |
| most patches | 16 - 37 % / 19 - 46 % | up to 48 % | 0 |
| 10 Image Synth Ruins | 78 % / 91 % | 117 % | 22 |

Loading the next patch takes under 0.1 s (0.25 - 0.85 s with samples or
wavetables to prepare; 4.6 s for 09 Tape Flute), on a worker thread while the
old patch plays on. og_bench's "Worst process() call" on the device (no UI,
blocks of 128 and 256) agrees: 10 Image Synth Ruins needs 82 % of a 128-frame
period on average (worst 129 %); one hand-over of 09 Tape Flute took 25.8 ms
in one call (once in two runs; to be looked at with the sound, v0.98.1).

The voice limit of a patch still comes from the provisional PC x 12 estimate;
the device measured 3.5 to 12.3 times the development PC's time (mean 8.1,
og_bench). Replacing the estimate with the device's own numbers is v0.98.2.

## Measurements (v0.98.2)

Device as delivered (desktop running), 128 x 3 frames, the audio thread
SCHED_FIFO 20 on core 3. The voice estimate's coefficients are now the
device's own (`og_bench --calibrate` on the device, governor
`performance`); see [benchmarks.md](benchmarks.md).

- **Recommended voices** (each mode's defaults, SPEC 5.5): Image Synth 3,
  VOICE 11, the others 16. Played on the device, every call stays under its
  period with `performance` (the largest: VOICE's note on, 79 %); with
  `ondemand` one WEST call reached 117 %.
- **Tour:** no underrun from the load any more (`performance` and
  `ondemand`). 10 Image Synth Ruins (ROWS 64, 3 voices): 65 % of the period
  on average, 83 % at most, 87 % when the chord starts (`ondemand`).
- **Memory:** 59 - 78 MB available without og_zero, down to 26 MB during a
  tour. The remaining long calls are the audio thread waiting for memory:
  a patch's material pushed out to swap before it is used (major faults
  when it starts), and pages touched for the first time (the thread sleeps
  while the kernel finds a page). Interrupts are not the cause (no
  involuntary context switch in any long call). `--block-log` shows them.
- **Keys:** from the key event to the note handed to the engine, at most
  0.1 ms (before: up to 14.4 ms while a frame was drawn or sent). v0.98.2.1,
  measured with the device's own microphone
  (`scripts/zero/latency_onset.py`): key event to sound 8 - 16 ms, median
  12 ms; before, a key that waited for a frame sounded that much later
  (16 - 24 ms). For a patch that rings on, use `latency_onset.py`
  (`latency.py` needs the last note to have died away).

### Memory (v0.98.2.1)

`--block-log` writes a `mem` line every second: og_zero's memory in swap,
and how much of the engine's own memory and of the playing patch's material
is out of memory. Reading a patch's material before it is handed to the
audio thread (`touchResources()`) did not reduce the major faults when the
device was short of memory (80 MB taken by another program): what comes
back from swap when a patch is swapped in is not its material, and pages in
use are pushed out again while memory is that short. Locking the memory or
freeing some (stopping the desktop) is for the install-time settings
(v0.98.10: the engine's own memory is locked once `install.sh` has raised
the limit, above).

## Screen and battery (v0.98.3)

- **SET > DISPLAY SCREEN OFF** (OFF / 30s / 1m / 5m, default 1m): with no key
  for that long the backlight goes off; the sound goes on (the screens are
  still drawn, not sent). The next key brings it back and does nothing else
  (its press and release never reach the KeyRouter). Not with
  `--brightness -1` or `--tour`.
- **Battery** (bq27220, read every 5 s): at 15 % or less, not charging, a
  notice in the header (once, again after charging); at 5 % or less the
  settings are saved (the volume keys' last presses; everything else is
  saved as it changes) and a notice says so.
- The settings are saved when og_zero ends, however it was asked to.

## MIDI (v0.98.6)

- **Connect:** the USB switch on the left side to **Host** (right / down;
  Slave cuts the internal hub off: no USB-A, no Ethernet), then the
  keyboard into USB-A, directly. A class-compliant USB MIDI device needs no
  driver (`snd-usb-audio`); the Roland PCR-800 shows three ports, `PCR MIDI
  1` .. `3`, and is powered by the device (300 mA). It can be plugged in or
  pulled out while og_zero runs: a notice says so, and a port that goes
  lets go of the notes it held (their release still sounds).
- **What og_zero does:** an ALSA sequencer client `ORIGENESIS` with one
  input port, connected to every readable MIDI port (not Midi Through) and
  to the system's announce port (ports that come and go). It works while
  PipeWire is stopped and needs only the `audio` group. A thread of its own
  (SCHED_FIFO 10) reads it and sends notes, bend, pressure, CCs and the
  clock to the engine at once; program changes and MIDI Learn are the
  app's. SET > MIDI IN PORT: ALL (default) or one port. The header shows
  `MIDI` while a port is there (lit while receiving; the clock does not
  count: the PCR-800 sends one all the time on `PCR MIDI 2`).
- **Check:** `aconnect -l` lists `ORIGENESIS:MIDI in` with `Connected
  From:` the keyboard's ports; `run.sh --log-midi` prints every message
  and `midi: + PCR MIDI 1 (PCR)` / `midi: - ...` as ports come and go.
- **Latency:** `run.sh --mic-record 25`, play notes firmly on the MIDI
  keyboard, `python3 ORIGENESIS/bin/latency.py ~/ORIGENESIS/mic_record`:
  MIDI notes are the keys numbered 1000 + the note; their event time is when
  the MIDI thread read them. Measured (2026-11-21, the Roland PCR-800): MIDI
  in to sound, median 15.3 ms (13.9 - 16.2); the device's A key, event to
  sound, median 14.0 ms (`latency_onset.py`, 8 - 15) after the keyboard
  chip's own 25 ms. Played from MIDI, the sound comes about 25 ms sooner.
- **MIDI out (v0.98.6.1):** SET > MIDI, the OUT soft key: OUT PORT (OFF /
  ALL / a port), OUT CHANNEL, OUT NOTES (ARP, or ARP + KEYS: the device's
  keys too while the ARP is off), OUT PROGRAM (a GM program sent to the
  port), CLOCK OUT (24 per quarter note; START when the ARP or the looper
  starts, STOP when both have stopped, v0.98.9), GROVE DIN. The ARP's notes go out while PERF > ARP > MIDI
  OUT is on. `aconnect -l` shows `ORIGENESIS:MIDI out`; with
  `--midi-through`, `aseqdump -p 14:0` shows what is sent to Midi Through.
- **CLOCK IN** (v0.98.6.1) is the port the clock is taken from: OFF
  (default), ALL or one port (the PCR-800 sends a clock all the time on
  `PCR MIDI 2`). The ARP follows it with PERF > ARP CLK SYNC.
- **DIN on the Grove port (v0.98.6.1)**, the M5Stack Unit MIDI: plug it
  into the Grove port (right side) with its cable, its switch on BYPASS
  (its DIN IN plays ORIGENESIS; what is sent plays its GM sound module,
  heard from its 3.5 mm jack) or SEPARATE (what is sent also goes out of
  its DIN OUT; nothing comes in). SET > MIDI > OUT > GROVE DIN ON switches
  the Grove port's 5 V on (`/sys/class/leds/grove_5v_out`, the `gpio`
  group) and opens `/dev/ttyS0` at 31250 bps (the `dialout` group); OFF, or
  og_zero ending, closes it and puts the 5 V back. The port `DIN (Grove)`
  is there while it is on (the unit can not be detected).
- **USB MIDI device (v0.98.6.2):** with the USB switch on **Slave** (left /
  up) and **USB-C2** (the charging socket) to a PC or a phone, the device is a
  class-compliant USB MIDI device "ORIGENESIS" (no driver; Windows lists it
  under "Sound, video and game controllers", iOS apps see a MIDI device). In
  og_zero its port is `USB (PC)`, both ways; SET > MIDI shows `USB (PC)
  connected / waiting`. On Slave the internal hub is cut off (no USB-A, no
  USB-C1, no Ethernet; Wi-Fi stays); the battery charges from USB-C2. M5's
  ADB (Settings > Developer) uses the same USB controller: while it is on,
  the MIDI device is not made.
  - Install once (the author, sudo; the files come with `deploy.sh`):

        sudo install -o root -g root -m 755 ~/ORIGENESIS/bin/origenesis-usb-midi /usr/local/sbin/
        sudo install -o root -g root -m 644 ~/ORIGENESIS/bin/origenesis-usb-midi.service /etc/systemd/system/
        sudo systemctl daemon-reload
        sudo systemctl enable --now origenesis-usb-midi

    `systemctl status origenesis-usb-midi` shows `bound to 3f980000.usb`;
    `/usr/local/sbin/origenesis-usb-midi status` the controller's state
    (`not attached`, `configured` while a host uses it).
  - Undo:

        sudo systemctl disable --now origenesis-usb-midi
        sudo rm /etc/systemd/system/origenesis-usb-midi.service /usr/local/sbin/origenesis-usb-midi
        sudo systemctl daemon-reload

- **BLE-MIDI (v0.98.6.3, reworked in v0.98.6.3.1; experimental):** SET >
  MIDI, the BLE soft key (the fifth): BLE MIDI OFF (default) / ON
  (`settings.json` `midi.ble`) and BLE LATENCY STABLE (15 ms, default) / LOW
  (7.5 ms; `midi.ble_latency`). While on, og_zero registers with BlueZ over
  the system D-Bus (no sudo): the BLE-MIDI service at fixed handles
  (0x0200 - 0x0203), **not encrypted** (no pairing: anyone nearby can connect
  while it is on, and the MIDI data is not encrypted), and an advertisement
  "ORIGENESIS" while nothing is connected (20 - 30 ms for 30 s, then
  152.5 - 211 ms). One device at a time; its port is `BLE`, both ways; a
  notice when it connects and when it goes. While connected, Active Sensing
  (FE) goes out when nothing else did for 250 ms. A restarted bluetoothd is
  noticed and everything is registered again.
  - **Experimental:** the link may drop after a few minutes to tens of
    minutes (the chip misses a link-layer update: "Instant Passed"; longest
    seen 43 min); connecting again takes a few seconds. For a steady link,
    use USB (the gadget, v0.98.6.2).
  - **Install (only for those who use BLE-MIDI; the author, sudo, once):**

        sudo sh ~/ORIGENESIS/bin/origenesis-ble-setup install

    It (1) starts bluetoothd without its MIDI plugin (a drop-in,
    `/etc/systemd/system/bluetooth.service.d/origenesis-no-midi-plugin.conf`;
    the plugin reads a phone's own MIDI service, asks for stronger pairing
    and drops it after 30 s), (2) sets `ReverseServiceDiscovery = false` in
    `/etc/bluetooth/main.conf` (else BlueZ reads the phone's battery level
    and asks it to pair), (3) installs `origenesis-ble-conn`
    (`/usr/local/sbin`, a root service): 4 s after a phone connects it asks
    for 15 ms with `hcitool lecup` (the phone asks for 7.5 ms, which lasted
    less), unless BLE LATENCY is LOW (og_zero writes `low` / `stable` to
    `$XDG_RUNTIME_DIR/origenesis-ble-latency`; the service reads it only as
    a regular file owned by og_zero's user and runs nothing from it).
    `origenesis-ble-setup status` shows what is set; without it SET shows a
    warning. Undo: `sudo sh ~/ORIGENESIS/bin/origenesis-ble-setup remove`.
    Either restarts bluetoothd (links that are up drop).
  - From an iPhone: GarageBand > Settings (the gear) > Advanced > Bluetooth
    MIDI Devices: "ORIGENESIS" (iOS's own Settings > Bluetooth does not list
    BLE-MIDI devices).
  - og_zero's log: `BLE-MIDI service registered (handles 0x0200-0x0203)`,
    `waiting (advertising)`, `connected: <name or address>`, `sending` /
    `receiving (MTU n)`, `disconnected`, `latency LOW / STABLE`;
    `journalctl -u origenesis-ble-conn`: `handle 64: asked for 15 ms`.
  - The cross build needs the device's libdbus: `deploy.sh` copies
    `usr/include/dbus-1.0`, `usr/lib/aarch64-linux-gnu/dbus-1.0/include` and
    `libdbus-1.so.3` into `~/og-build/sysroot-zero` once (libdbus's own
    libraries, libsystemd and the rest, are left to the device).
- **Bluetooth headphones: not supported** (v1.0; use wired earphones). While
  og_zero runs, PipeWire cannot reach the card, so headphones connected
  through it go silent. The stock system also runs bluez-alsa next to PipeWire; both take
  the headphones' audio, nothing is heard, and the Bluetooth chip may stop
  answering (`hci0: command ... tx timeout`) until the device is fully
  powered off (`devdocs/device/M5_BT_AUDIO_REPORT_DRAFT.md`).
- The research on the other ways in (the USB gadget in Slave, BLE-MIDI) is
  in `devdocs/device/v0.98.6/MIDI.md`; the BLE-MIDI tests in
  `devdocs/device/v0.98.6.3/BLE_MIDI.md`.

## Camera (v0.98.10.1)

The IMX219 of the standard model, through libcamera (on the device as
delivered). `og_camera` (platform/zero/og_camera.cpp) is a program of its
own next to og_zero: libcamera's C++ interface passes standard-library types
and og_zero links its C++ runtime statically, so og_camera (C++20, libcamera
0.8) uses the device's shared one. The cross build needs libcamera's headers
and libraries in `~/og-build/sysroot-zero`: `deploy.sh` copies the device's
`libcamera.so.0.8` / `libcamera-base.so.0.8` and unpacks
`~/og-build/debs/libcamera-dev_*_arm64.deb` (fetched once on the device with
`apt-get download libcamera-dev`, not installed). `build.sh` checks
og_camera's libstdc++ symbols against the device's (GLIBCXX 3.4.33).

- At its start og_zero runs `og_camera --probe` on a thread of its own and
  logs `camera: imx219 (og_camera)` (or `camera: none (...)`); IMG > CAMERA
  shows when it has found one. `--no-camera` behaves as a machine without.
- While the finder is open og_camera streams 160 x 120 (YUYV from the ISP,
  converted to RGB) into shared memory (`platform/common/camera_shm.h`) and
  takes `shoot <path>` / `quit` on stdin; a photo is 1640 x 1232 JPEG
  (stb_image_write, quality 90). It avoids the audio thread's core and runs
  at nice 5. og_zero logs `og_camera started (pid N) at T` (T on the
  `--block-log` clock) and `stopped`.
- Orientation: the device tree gives the sensor a mounting rotation of 180
  (`properties::Rotation`); libcamera's default compensation (both sensor
  flips on) gives an upside-down picture on this device, so og_camera asks
  for that rotation back (flips off). `og_camera --rotate 180` turns it.
- Measured: og_camera 9 - 11 % of a core, Pss 8 MB alone / 15 MB with
  og_zero, start 0.02 - 0.5 s, a photo saved in 0.5 s; og_zero's UI thread
  19.7 % with the finder open (the finder redraws at most 15 times a second;
  4.4 % with the IMG catalog).
- The camera's buffers come from CMA (64 MB, `cma-64` of the vc4-kms
  overlay): about 20 MB (11 MB with `--camera-lean`). The first opening in
  a session makes the kernel move og_zero's pages out of CMA, and the audio
  thread can wait up to ~8 ms on them (an underrun now and then). The
  options `--camera-lean` (og_camera --lean: 2 raw buffers via
  `og_camera_vc4.yaml`, the photo's buffer in YUV420) and `--camera-warmup`
  (start the camera once before the sound) did not remove it
  (`devdocs/device/v0.98.10.1/REPORT.md`); open with the author.

- **Modulation sources (v0.98.10.2):** `App` shares one `og_camera`
  lifecycle between `IMG > CAMERA` and the modulation sources (`CAM BRT`,
  `CAM HUE`, `CAM MOV`). `og_camera` runs only while the finder is open or
  while the active patch uses a camera source and `SET > CAMERA` is `AUTO`
  (stays on during screen-off; header shows green `CAM`). Values are smoothed
  over ~0.1 s (hue as a unit vector, keeping the last hue on grey frames) and
  fed to `Engine::setExternal()` from the UI thread without redrawing other
  screens. `CameraProcess` waits non-blockingly for a stopping `og_camera`
  PID to exit before spawning the next one so rapid toggles never hit
  libcamera `in use`. Measured on PLAY: UI thread 3 - 5 % with camera
  modulation vs 1 - 3 % without (+2 - 3 %); 0 underruns and 0 KB engine
  swap-out under 0 MB and 80 MB pressure (`devdocs/device/v0.98.10.2/REPORT.md`).

## Not there yet

Reading patch QR codes with the camera (v0.99).
