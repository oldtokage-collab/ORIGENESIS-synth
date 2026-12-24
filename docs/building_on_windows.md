# Building and rendering on Windows

How to build ORIGENESIS on a Windows PC, run the tests and render WAV files
with `og_render`. Checked with v0.75 on Windows 10 (x86_64).

## Toolchain

| tool | version checked | notes |
|---|---|---|
| [WinLibs](https://winlibs.com/) MinGW-w64 GCC | 16.2.0 (UCRT, POSIX threads, SEH) | `C:\winlibs\mingw64\bin` on `PATH` |
| CMake | 4.4.3 (3.16 or later) | bundled with WinLibs |
| Ninja | 1.13.2 | bundled with WinLibs |
| Git | 2.55 | only for the repository |

Why MinGW-w64 GCC: it is the same compiler family as the CardputerZero
target (GCC, aarch64), so the `-Wall -Wextra` settings and the warnings are
the same; SDL2 ships MinGW development packages and miniaudio / WinMM need no
extra libraries, which covers the phase B simulator (SDL2 screen, PC audio,
MIDI).

With MinGW the programs are linked statically (`-static`, since v0.74): they
need no DLL from the compiler, run from PowerShell, cmd or Git Bash, and can
be copied to another PC.

When no Visual Studio is installed, CMake picks the Ninja generator by
itself; `-G Ninja` below makes that explicit.

## Build and test

In PowerShell (or cmd, or Git Bash), from the repository folder:

```
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build
```

The programs are written to `build\tools\`: `og_render.exe`,
`og_bench.exe`, `og_params.exe`, `og_sample.exe`. Rebuild after pulling new
code with `cmake --build build -j` (the configure step is needed only once).

## Rendering with og_render

```
build\tools\og_render.exe --patch <patch.json> --score <score.txt|song.mid> --out <out.wav> [options]
```

Paths may use `/` or `\` (`.\patches\factory\...` from Tab completion works),
relative or absolute (`C:\Users\me\Music\song.mid`).

Examples (PowerShell, repository folder):

```
# Factory patch + text score
build\tools\og_render.exe --patch patches\factory\03_FM_Electric_Piano.json --score assets\scores\v0.7\03_FM_Electric_Piano.txt --out out\epiano.wav

# Factory patch + standard MIDI file (format 0 or 1), up to 60 seconds
build\tools\og_render.exe --patch patches\factory\03_FM_Electric_Piano.json --score C:\Users\me\Music\song.mid --out out\song.wav --max-length 60

# Same, with a check report appended to a Markdown file
build\tools\og_render.exe --patch patches\factory\42_VA_Warm_Pad.json --score song.mid --out out\pad.wav --max-length 60 --report out\report.md --note "first try"
```

The folder of `--out` must exist (`mkdir out`).

Useful options:

| option | default | meaning |
|---|---|---|
| `--max-length <s>` | 10 | Hard cap of the render length. **Raise it for songs longer than 10 s.** |
| `--tail <s>` | 3 | Seconds rendered after the last event at most (release, echoes). |
| `--bits 16\|24\|32` | 16 | WAV format (32 = float). |
| `--sr <Hz>` | 48000 | Sample rate (44100 also works). |
| `--data <dir>` | folder of the patch | Folder for the samples / tapes / tables / images named in the patch. |
| `--settings <file>` | | settings.json: pitch-bend range, portamento, ARP, GLITCH. |
| `--report <file.md>` | | Appends peak, RMS, DC, NaN/Inf, clicks, limiter and voice counts. |
| `--quiet` | | No console summary. |

Exit codes: 0 = done; 1 = an input could not be read (patch, score, a
resource named in a patch, settings) and **no WAV was written**; 2 = wrong
options; 3 = a failed check (a peak above 0 dBFS or a NaN / Inf sample; the
WAV is written anyway).

The text score format and the MIDI file support are described in
[score_format.md](score_format.md); the patch format in
[patch_format.md](patch_format.md).

### Factory patches that use samples or pictures

`31_Vintage_Tape_Flute`, `51_Image_Filter_Rhythm`, `62_Image_Synth_Ruins` and
`63_Granular_VoiceCloud` name their
material with the device folders (`Samples/`, `Tapes/`, `Images/`). The files
are in `assets/samples`, `assets/tapes` and `assets/images`, and Windows does
not distinguish upper and lower case in folder names, so `--data assets` is
enough:

```
build\tools\og_render.exe --patch patches\factory\31_Vintage_Tape_Flute.json --score song.mid --out out\flute.wav --data assets --max-length 60
```

Without `--data`, og_render looks next to the patch (`patches\factory\Samples\...`),
prints a `resource error` for each missing file and stops with exit code 1.

(On Linux, where case matters, use a folder with `Samples`, `Tapes` and
`Images` links to the `assets/` folders, as `scripts/render_v0.7.sh` does.)

## Notes

- Renders are not always bit-identical to the Linux renders in `renders/`:
  the C runtime's math functions (sin, tan, exp, pow) differ in the last
  bits. The measured differences are at most a few LSB of a 16-bit file
  (largest seen: 90 LSB, about -51 dBFS, in the Image Filter factory patch);
  FM, Sampler and Tape renders were identical.
- The `scripts/*.sh` render scripts are bash scripts for Linux; they are not
  adapted to Windows yet.
