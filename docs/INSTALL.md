# Installing ORIGENESIS on the Cardputer Zero

ORIGENESIS runs on an M5Stack Cardputer Zero as delivered (Debian 13 with
M5's launcher). Copying the program is all it needs to play; `install.sh`
adds the few system settings that keep it steady and puts it in M5's
launcher. `uninstall.sh` takes all of them away again.

## 1. Copy the program

ORIGENESIS lives in one folder in your home folder, `~/ORIGENESIS/`:

| Folder | What |
|---|---|
| `~/ORIGENESIS/bin/` | the program (`og_zero`), its scripts, fonts, and read-only factory seed (`bin/factory/`) |
| `~/ORIGENESIS/Patches/`, `Samples/`, `Tapes/`, `Images/`, `Tables/`, `Lang/` | the factory data, and everything you make |
| `~/ORIGENESIS/Backup/` | automatic backups created by Reset Settings (`settings_*.json`) and Factory Reset (`reset_*/`) |

Deleted user patches are moved to `~/ORIGENESIS/Trash/Patches/` (never overwriting an existing file there; duplicates get `_2`, `_3`, ...). To restore a deleted patch, move its `.json` file back into `~/ORIGENESIS/Patches/` from a PC (or using the Web editor from v0.99).

Copy both from the release (or build them from the source: `docs/device.md`,
`scripts/zero/deploy.sh --data`). From a PC:

```
scp -r ORIGENESIS user@cardputer:~/
ssh user@cardputer chmod +x ORIGENESIS/bin/*.sh ORIGENESIS/bin/og_zero ORIGENESIS/bin/og_camera ORIGENESIS/bin/origenesis-governor
```

It already plays from here (from a terminal: `~/ORIGENESIS/bin/run.sh`).

## 2. Install

On the device (over SSH, as your own user, not root):

```
~/ORIGENESIS/bin/install.sh
```

It first lists what it will change and how to undo each item, and asks. It
needs `sudo` for these files (all of them ORIGENESIS's own; nothing else on
the system is edited):

| File | Why |
|---|---|
| `/usr/local/lib/origenesis/origenesis-governor`, `/etc/systemd/system/origenesis-perf.service` | The CPU governor `performance` while ORIGENESIS runs, the one before put back when it ends (also after a crash). With `ondemand` the CPU drops to 600 MHz when the load is light, and a block of sound can come late. The unit never starts at boot. |
| `/etc/polkit-1/rules.d/50-origenesis.rules` | Lets your user start and stop that one unit without a password (nothing else). |
| `/etc/systemd/system/user@UID.service.d/30-origenesis.conf` | Lets your programs lock 64 MiB of memory and use real-time priority 20. ORIGENESIS locks its code and the synth engine's own memory (about 31 MiB with the looper; never the samples, tapes or pictures), so a nearly full memory cannot push them out to swap and make the sound stutter. **Takes effect after a reboot.** |
| `/usr/share/APPLaunch/applications/origenesis.desktop` and its icon | ORIGENESIS on the launcher's home screen. |

What it installed is recorded in `~/.local/state/origenesis/installed.list`.
Running it again changes nothing. Then reboot once:

```
sudo reboot
```

Check with `~/ORIGENESIS/bin/install.sh --status` (the memory lock shows
67108864 bytes after the reboot).

Options: `--dry-run` only lists, `--yes` does not ask.

## 3. Play

- **Start:** choose **ORIGENESIS** on the launcher's home screen.
- **Quit:** keep holding **ESC** (after a second a bar shows how long; let go
  to go on playing). The launcher's home screen comes back.
- From SSH (for checks): `ssh -t user@cardputer ORIGENESIS/bin/run.sh`
  (quit the same way, or Ctrl+C).
- **Reset settings from SSH** (if `settings.json` is damaged or prevents starting):
  `~/ORIGENESIS/bin/run.sh --reset-settings` backs up the previous file to
  `~/ORIGENESIS/Backup/`, writes clean defaults, and exits (OS settings are untouched).

While ORIGENESIS plays it has the sound card to itself (PipeWire keeps
running and lets go of the card; other apps' sounds are not heard meanwhile)
and sets the screen's brightness; all of it is put back when it ends, however
it ends, and the launcher's home screen comes back at once.

The program writes what it did at its start to `~/ORIGENESIS/og_zero.log`
(for example `memory locked: 20.3 of 64.0 MB` and `cpu governor: performance`);
the log of the start before is kept as `~/ORIGENESIS/og_zero.prev.log` (for
example its `recovery: kept ...` line when it ended).

## 4. Uninstall

```
~/ORIGENESIS/bin/uninstall.sh
```

It lists the files it will remove, asks, removes them and puts the governor
back. Then it asks whether to delete your data (patches, samples, tapes,
images, loops, settings) and the program; the answer `N` (the default)
keeps them. With `--yes` it never deletes them (`--delete-data`,
`--delete-program` to do that). The memory lock limit goes back after the
next reboot.

## Camera

The camera of the standard model (IMX219; from v0.98.10.1) is used through
libcamera, which is on the device as delivered: no package to add. The
program `og_camera` (in `~/ORIGENESIS/bin/`, with `og_camera_vc4.yaml`)
runs only while the camera's finder is open (IMG > CAMERA). Photos are
saved to `~/ORIGENESIS/Images/Camera/` (`CAM_001.jpg`, ...). On the Lite
model (no camera) the camera's keys do not show, and everything that uses
pictures works from picture files instead.
