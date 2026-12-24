# ORIGENESIS Reference Guide

This book explains every screen and every key of ORIGENESIS. New to it? Begin with the [Quick Start Guide](QuickStart_en.md).

## Contents

1. [The basics](#1-the-basics)
2. [The PLAY screen](#2-the-play-screen)
3. [Channels A, B and C](#3-channels-a-b-and-c)
4. [Ways to make sound (14 modes)](#4-ways-to-make-sound-14-modes)
   - [4.1 VA](#41-va-analog-style-synth) [4.2 FM](#42-fm-waves-shaking-waves) [4.3 WAVETABLE](#43-wavetable-gliding-through-waveforms) [4.4 ADDITIVE](#44-additive-stacking-harmonics) [4.5 VECTOR](#45-vector-four-sounds-on-a-square) [4.6 WEST](#46-west-folding-waves) [4.7 MODAL](#47-modal-struck-plucked-bowed) [4.8 GRAND](#48-grand-grand-piano) [4.9 VOICE](#49-voice-a-singing-voice) [4.10 VOCODER](#410-vocoder-a-talking-robot) [4.11 SAMPLER](#411-sampler-playing-recordings) [4.12 TAPE](#412-tape-the-tape-keyboard) [4.13 GRANULAR](#413-granular-sound-in-grains) [4.14 IMAGE SYNTH](#414-image-synth-pictures-into-sound)
5. [SLOT (shaping the sound)](#5-slot-shaping-the-sound)
6. [MOD (making the sound move)](#6-mod-making-the-sound-move)
7. [PERF (performing)](#7-perf-performing)
8. [FX (the finishing touches)](#8-fx-the-finishing-touches)
9. [Pictures (IMG)](#9-pictures-img)
10. [Samples (SMP)](#10-samples-smp)
11. [Patches (PATCH)](#11-patches-patch)
12. [Bringing in your own material](#12-bringing-in-your-own-material)
13. [The Web Editor](#13-the-web-editor)
14. [MIDI](#14-midi)
15. [Settings (SET)](#15-settings-set)
16. [The factory patches](#16-the-factory-patches)
17. [Troubleshooting and known limits](#17-troubleshooting-and-known-limits)
- [Appendix A. All the keys](#appendix-a-all-the-keys)
- [Appendix B. Words explained](#appendix-b-words-explained)

### How this book writes things

| Written like this | It means |
|---|---|
| `A` | a key on the device |
| `Shift` + `A` | hold `Shift` and press `A` |
| **ARP** | words you see on the screen |
| SET → INFO | open the SET tab, then choose INFO inside it |

---

## 1. The basics

### 1.1 How a screen is laid out

Every screen has three parts: top, middle and bottom.

![The screen of channel A](images/en/ch_source.png)

| Where | What you see |
|---|---|
| The top | the 11 **tabs**, which are the names of the screens. To their right: how busy the processor is (%), the tempo, the volume and the battery |
| The middle | the screen itself. Many screens have a list of items on the left and a list of values on the right |
| The bottom | five **buttons**. From left to right, press them with the keys `4` `5` `6` `7` `8` |

| Tab | What it is for | Chapter |
|---|---|---|
| **PLAY** | playing | [2](#2-the-play-screen) |
| **A** **B** **C** | building the three layers of a sound, one at a time | [3](#3-channels-a-b-and-c), [4](#4-ways-to-make-sound-14-modes), [5](#5-slot-shaping-the-sound) |
| **MOD** | moving the sound with time or tilt | [6](#6-mod-making-the-sound-move) |
| **PERF** | ARP, STEP, GLITCH, scales and chords, tape stop, looper | [7](#7-perf-performing) |
| **FX** | the effects at the very end | [8](#8-fx-the-finishing-touches) |
| **IMG** | bringing in pictures and adjusting their light and colour | [9](#9-pictures-img) |
| **SMP** | recording, editing recordings, tidying up files | [10](#10-samples-smp) |
| **PATCH** | choosing patches, saving them, turning them into cards | [11](#11-patches-patch) |
| **SET** | settings | [15](#15-settings-set) |

### 1.2 Keys on every screen but PLAY

![The keys on every screen but PLAY](images/en/keys_edit.png)

| Keys | What they do |
|---|---|
| `TAB` / `Shift` + `TAB` | next / previous tab. Past the last one you come out at the other end |
| `F` `X` `Z` `C` | up, down, left, right (arrows). Up and down choose an item, left and right change its value |
| `Shift` + `Z` / `C` | change the value in big steps |
| `4` to `8` | the five buttons at the bottom of the screen |
| `Enter` (marked **↵OK**) | confirm; go in |
| `ESC` | go back one step. Keep holding it and the quit screen appears |
| `DEL` | put the chosen value back to its default (on some screens it deletes things) |
| `Space` (marked **⎵**) | listen |

**Going in and coming out**: most screens have a list of items on the left and a list of values on the right. You start in the left list. Choose an item with `F` / `X`, then press `C` or `Enter` to go into the right list. `ESC` takes you back to the left. If a value refuses to change, you are most likely still in the left list.

**The buttons are shortcuts**: press `4` to `8` and the value with that name is chosen at once, with no need to walk up and down the list.

**The big knob**: while you change a value, a large knob and its number appear on the screen. They go away after about a second and a half. To keep them away for good, turn **BIG KNOB** off in SET → DISPLAY.

### 1.3 Listening while you change things

On the A, B and C screens there are three ways to hear what you are doing.

| Way | How |
|---|---|
| Listen | While you hold `Space`, the last note or chord you played on the PLAY screen sounds (C4 if you have not played yet). `Shift` + `Space` keeps it sounding; `Space` again stops it |
| Play a little | Hold `Ctrl` and press `A` to `L` and so on. Let go, and the keys go back to editing |
| Play on | Press `Ctrl` once: `KEYS` appears at the top of the screen and the keys become a piano keyboard. Press `Ctrl` again to go back |

While `KEYS` is showing, the arrows are `F` `X` `Z` `C` with `fn` held.

### 1.4 Typing text

Where you enter a name or lyrics, the keys simply type.

| Keys | What they do |
|---|---|
| Letter keys | small letters; capitals with `Shift` held |
| Number keys | numbers; with `Shift` held, signs such as `!` `@` `#` |
| `sym` held | the signs printed in blue on the keys. For example `sym` + `N` types `/`, and `sym` + `E` types `_` |
| `fn` + `Z` / `C` | move the cursor (the place where you type) left / right |
| `DEL` | delete one character |
| `Enter` | confirm |
| `ESC` | give up and keep the old text |

You can type letters, numbers and signs. For names in Japanese and other scripts, use the [Web Editor](#13-the-web-editor).

### 1.5 The path of the sound

![The path of the sound](images/en/flow.png)

1. **Channels**: one sound is made of up to three layers, A, B and C. One alone is fine.
2. **SOURCE**: where the sound begins. There are 14 ways to make it, called **modes**.
3. **SLOT 1 → SLOT 2**: where the sound is shaped: made darker, made to ring, distorted and so on.
4. **AMP**: how loud it is, and how it starts and fades.
5. **FX**: after the three layers are mixed, reverb and other effects are added.
6. **LIMIT**: turns the sound down by itself when it gets too loud.

**MOD** moves the knobs along this path, with time or with tilt.

### 1.6 What is saved where

| What | What is in it | How it is kept |
|---|---|---|
| **The patch** | A, B and C, MOD, FX, scale and chords, picture settings, lyrics | save it in PATCH |
| **The device's settings** | the values of the ARP, STEP, GLITCH, TAPE and LOOP pages, the volume, everything in SET | kept automatically |

The ARP pattern and the tempo carry on when you change patches. Only the scale and chords (KEY in PERF) change with the patch.

---

## 2. The PLAY screen

This is the screen for playing, and the first one you see after starting. Wherever you are, a few presses of `TAB` or `Shift` + `TAB` bring you back here.

### 2.1 What you see

![Finding your way around the PLAY screen](images/en/play_map.png)

| No. | What you see |
|---|---|
| 1 | **The name of the patch**. A patch is one sound with all of its settings. A `*` after the name means there are unsaved changes |
| 2 | **The tempo**, the speed of the music in beats per minute |
| 3 | **VOICE**: notes sounding now / notes that can sound at once. **CPU**: how busy the sound engine is. Close to 100%, the sound may break up |
| 4 | **The volume** (0–100). The picture shows where the sound comes out: the built-in speaker, or headphones. When it is muted you see `MUTE` |
| 5 | **The battery**. It turns red at 15% and below |
| 6 | **The sound display**, with four views ([2.4](#24-the-sound-display-4)) |
| 7 | **The notes you can reach**. `OCT 4 · C4–D#5` means that the `A` key plays C4 and the `P` key D#5 |
| 8 | **Channels A / B / C**, the three layers of sound one patch can hold. The dot on the left brightens with the sound. The word is the way the sound is made (its mode), and at the right end is its main value. A channel that is not in use shows `--` |
| 9 | **The voice boxes**: one box for each note that is sounding |
| 10 | **ARP, and the notes you hold**. With ARP off and three or more notes held, the name of the chord appears at the right end (`C` in this picture) |
| 11 | **The PAD**: where the tilt is now ([2.6](#26-tilt-and-the-pad)) |
| 12 | **What tilting changes**, and whether GLITCH and portamento (**PORTA**) are on |
| 13 | **The buttons**. From left to right they belong to the keys `4` to `8` |

When there is something to tell you, the top line turns into a message for a moment.

These appear only while they are in use.

| Shown | Meaning |
|---|---|
| Yellow text next to 7 | scale lock (such as `C Major·MAP`) or one-finger chords (such as `CHD DIA3`) is on. When you have transposed, `TRN` and the number of semitones |
| A strip `TAPE` under the sound display | the tape stop is at work |
| A strip `REC`, `LOOP` and so on under the sound display | the looper is running |

![Recording with the looper](images/en/play_loop.png)

### 2.2 The keyboard

![Which key plays which note](images/en/keys.png)

The keys sit exactly as they do on the device. `Space` is the key marked **⎵** at the lower right, `Enter` the one marked **↵OK** at the right edge.

| Keys | Notes (at `OCT 4`) |
|---|---|
| `A` `S` `D` `F` `G` `H` `J` `K` `L` | C4 D4 E4 F4 G4 A4 B4 C5 D5 |
| `W` `E` `T` `Y` `U` `O` `P` | C#4 D#4 F#4 G#4 A#4 C#5 D#5 |

`Q`, `R` and `I` have no note.

### 2.3 Keys for playing

| Keys | What they do |
|---|---|
| `N` / `M` | octave down / up (1–7). Both together: back to 4 |
| `V` / `B` | a semitone down / up (−12 to +12). Both together: back to 0 |
| `Z` / `X` | bend the pitch down / up while held. How far is set by **BEND RANGE** in SET → KEYBOARD |
| `C` | **portamento** on / off. The pitch glides from one note to the next |
| `Space` | while held, notes ring on after you let go, like a piano's pedal |
| `1` `2` `3` | mute / unmute channel A / B / C. A muted channel's dot becomes hollow |
| `9` / `0` | previous / next patch |
| `Shift` + `Enter` | tap the tempo: press it 2 to 4 times on the beat. After a pause of 2 seconds the count starts again |
| `DEL` | stop every sound |

**With unsaved changes**, the first press of `9` / `0` does not switch; the top of the screen warns you instead. Press the same key again within 2 seconds and the changes are dropped and the patch switches.

![The warning about unsaved changes](images/en/play_unsaved.png)

### 2.4 The sound display (`4`)

Each press of `4` moves on to the next view.

| View | What it shows | What it is good for |
|---|---|---|
| **SCOPE** | the shape of the sound wave | seeing how sounds differ |
| **STEREO** | left and right. Thin and upright means the middle, broad means a wide sound | checking the width |
| **SPECTRUM** | how much there is of each pitch. Low sounds on the left, high sounds on the right | finding out why a sound is dull or harsh |
| **SPECTROGRAM** | SPECTRUM over time. High sounds at the top, low sounds at the bottom, now at the right edge | watching the sound change |

| STEREO | SPECTRUM | SPECTROGRAM |
|---|---|---|
| ![STEREO](images/en/play_stereo.png) | ![SPECTRUM](images/en/play_spectrum.png) | ![SPECTROGRAM](images/en/play_spectrogram.png) |

- `AUTO ×2.4` at the upper right tells you how much a quiet sound has been enlarged to make it easy to see (SCOPE and STEREO). The loudness does not change.
- With patches that make sound from pictures (such as 62 Image Synth Ruins), you may recognize the picture in SPECTROGRAM.
- When there is no sound you see `- silent -`.

**All channels at once**: in SCOPE, press `Shift` + `4` to lay the channels over each other in their own colours: A is red, B is green, C is blue. Press it again to go back.

![The channels over each other, in their own colours](images/en/play_overlay.png)

### 2.5 ARP, LATCH, HOLD and GLITCH (`5` to `8`)

| Key | Name | What it does |
|---|---|---|
| `5` | **ARP** | The arpeggiator. It takes the chord you hold and plays its notes one by one, over and over, in time with the tempo |
| `6` | **LATCH** | The chord stays when you take your hands off. Let go of everything and play again, and the new chord takes over |
| `7` | **HOLD** | The same as keeping `Space` held. Whatever you play piles up |
| `8` | **GLITCH** | Breaks up the sound on purpose while you hold it |

Keys `5` to `7` switch on and off with each press.

![Playing with the ARP](images/en/play_arp.png)

With ARP on, the frame on the right shows the pattern (in the picture `UP`, from the lowest note up) and the length of the steps (`1/16`, sixteenth notes). With LATCH on as well, the `ARP` mark becomes `ARP·L`.

**Good to know**

- Turning ARP on or off stops every sound and switches HOLD off. **Switch ARP first**, then play.
- The pattern and speed of the ARP are set on the **PERF** screen ([chapter 7](#7-perf-performing)).
- **GLITCH KEY** in SET → KEYBOARD can make GLITCH switch on and off with each press.

### 2.6 Tilt and the PAD

You can change the sound as you play, by tilting the device or with the PAD. What changes is up to each patch.

![Moving the PAD](images/en/pad.png)

- `X → …` is what moving left and right changes, `Y → …` what moving up and down changes. The `A` `B` `C` at the end tells you which channel.
- `—` means that nothing changes in this patch.

#### A device without a tilt sensor

The square has a **dotted** outline, with the words `PAD` and `ALT`. You move it with keys.

| Keys | What they do |
|---|---|
| `alt` + `F` / `X` | up / down |
| `alt` + `Z` / `C` | left / right |
| `Shift` held as well | five times the distance |

The dot stays where you leave it. To make it return to the middle, change **PAD RETURN** in SET → IMU/PAD.

#### A device with a tilt sensor

The square has a **solid** outline, and the dot moves as you tilt.

| Keys | What they do |
|---|---|
| `fn` + `G` / `fn` + `V` | use left–right tilt (X) / forward–back tilt (Y), or not |
| `fn` + `Shift` + `G` / `fn` + `Shift` + `V` | freeze left–right / forward–back where it is, or let it go. While it is frozen you see a padlock |
| Hold `fn` + `G` for 1 second | take the way you are holding it now as "level" |

The first two also work on the PAD of a device without a tilt sensor.

### 2.7 Keys that work everywhere

These work the same on every screen, not only on PLAY.

| Keys | What they do |
|---|---|
| `TAB` / `Shift` + `TAB` | next / previous tab |
| `fn` + `S` / `fn` + `D` | volume down / up |
| `fn` + `A` | mute / unmute |
| `fn` + `1` to `7` | take the FX (the effects at the end) out one by one, or put them back. In order: DRIVE, CRUSH, CHORUS, TAPE, M.COMB, DELAY, REVERB. The screen tells you the result, as in `DELAY OFF`. `ON (MIX 0)` means the effect is back, but you cannot hear it because its MIX is 0 |
| `fn` + `T` | while held, the sound sinks and stops like a tape being stopped |
| `fn` + `Q` | start recording with the looper, which records your playing and repeats it so that you can add more. While it plays: start / stop adding a layer ([7.6](#76-loop-the-looper)) |
| `fn` + `W` | take back the looper's last step. Hold for 1 second to clear everything |
| `fn` + `E` | stop / play the looper |
| `fn` + `K` | scale lock on / off |
| `fn` + `L` | one-finger chords on / off |
| `fn` + `J` | keep a picture of the screen |
| `fn` + `H` | **help**: shows the keys that work on this screen ([2.8](#28-help-fn--h)) |
| Hold `ESC` | quit ORIGENESIS (let go early to stay) |

**Playing on other screens**: press `Ctrl` once, and `KEYS` appears at the top of the screen and the letter keys become a piano keyboard. Press it again to go back. Use it when you want to hear the sound while you turn its knobs.

### 2.8 Help (`fn` + `H`)

On any screen, `fn` + `H` opens the help for that screen on top of it.

![Help for the PLAY screen](images/en/help.png)

| Page | What is in it |
|---|---|
| **Keys of this screen** | the keys that work here and, below them, what the buttons `4` to `8` change |
| **How to read it** / **About this screen** | how to read the picture, or how to use the screen. For STEP, GRAND, VOICE, VOCODER, GRANULAR, REC, LOOP and AMP |
| **On every screen** | keys that always work |
| **Hold fn and press** | keys that go together with `fn` |

`TAB` turns to the next page. To close the help, press `ESC`, or `fn` + `H` again.

The sound goes on while the help is open. The piano keys, `Space`, the octave, the volume and the key that stops every sound still work; the others do not. The help does not open while you are typing text or while a screen is asking you to confirm something.

---

## 3. Channels A, B and C

A **channel** is one of the three layers of sound that a patch can hold. The three tabs A, B and C all work the same way.

### 3.1 The four pages

The list on the left has four pages.

| Page | What you do there |
|---|---|
| **SOURCE** | make the sound itself; choose the mode ([chapter 4](#4-ways-to-make-sound-14-modes)) |
| **SLOT 1** **SLOT 2** | shape the sound ([chapter 5](#5-slot-shaping-the-sound)) |
| **AMP** | loudness, how the sound starts and fades, which keys play it ([3.4](#34-the-amp-page)) |

- Choose a page with `F` / `X` and go in with `C` or `Enter`. `ESC` takes you back to the left.
- On the SLOT pages, the lower left shows how things are connected now, for example `VA → FILTER → OFF → AMP`.

![A SLOT page](images/en/ch_slot.png)

**MAX VOICES** is how many notes can sound at once with the present settings. The heavier the way of making sound, the fewer. When you see something like `7 of 8` in orange, the patch asks for 8 notes, but there is only time to compute 7. The number it asks for is **VOICES** on the AMP page ([3.8](#38-voices-mono-and-gain-the-whole-patch)).

### 3.2 Using a channel, or not

A channel that is not in use has its **MODE** set to **OFF**.

![A channel that is not in use](images/en/ch_off.png)

There are four things you can do here.

| What | Keys |
|---|---|
| Choose a mode | go in with `Enter` and change MODE with `C` |
| Copy another channel | `4` / `5` (**FROM A**, **FROM B** and so on) |
| Make something at random | `6` (**RANDOM**) |
| Stop using it | set MODE back to **OFF** |

The modes come in this order.

OFF → VA → FM → WT → ADD → VECTOR → WEST → MODAL → GRAND → VOICE → VOCODER → SAMP → TAPE → GRAN → IMG

If you change the mode and change it back, the knobs of the earlier mode keep their values as long as you stay on this screen.

### 3.3 Muting while you play

`1` `2` `3` mute and unmute A, B and C. They work on every screen, except while you are typing text. It is a handy way to find out which layer makes which part of the sound.

### 3.4 The AMP page

![The AMP page](images/en/ch_amp.png)

The picture on the left is how the loudness changes. The left edge is the moment you press a key, the line marked `SUS` is where it stays while you hold the key, and the right end is where it has faded away.

| Row | What it does | Default |
|---|---|---|
| **LEVEL** | the volume of this channel | 80 % |
| **PAN** | left and right: −1.00 is left, +1.00 is right | 0.00 |
| **VEL SENS** | how much the volume follows how hard you play. At 0 % it is always the same | 50 % |
| **AMP PAN** | an extra left–right position for each note. It normally stays at 0 and is moved from MOD | 0.00 |
| **TRANSPOSE** | shifts the pitch in semitones (−48 to +48). 12 is one octave | +0 st |
| **FINE** | shifts the pitch in fine steps (−100 to +100). 100 is a semitone | +0 ct |
| **KEY TRACK** | when OFF, every key plays the same pitch (good for drums) | ON |
| **FIX NOTE** | the pitch used when KEY TRACK is OFF |  |
| **KEY LO** / **KEY HI** | the range of keys that sound (lowest / highest) | all |
| **K.FADE L** / **K.FADE H** | how wide the fade is at the ends of that range | 0 st |
| **VEL LO** / **VEL HI** | the range of playing strength that sounds (1–127) | all |
| **V.FADE L** / **V.FADE H** | how wide the fade is at the ends of that range | 0 |
| **ALL ATTACK** / **DECAY** / **SUSTAIN** / **RELEASE** | stretch or shorten the shape of the sound, for **the whole patch** at once ([6.1](#61-env-multi-point-envelopes)) | x1.00 |
| **RANDOM** | change this channel at random ([3.6](#36-random)) |  |
| **COPY TO** | copy this channel to another ([3.7](#37-copying-a-channel)) |  |
| **VOICES** / **MONO** / **GAIN** | the three rows under the **PATCH** heading. They belong to the whole patch ([3.8](#38-voices-mono-and-gain-the-whole-patch)) | 8 / LEGATO / 0.0 dB |

> **Strength (velocity)** is how hard you play a key. The keys of the device cannot feel it, so every note has the same strength. Settings that depend on strength come alive with a MIDI keyboard that can.

| Button | What it does |
|---|---|
| `4` **LEVEL** / `5` **PAN** | go to that row |
| `6` **SPLIT** | each press goes on to the next of **KEY LO** → **VEL LO** → **KEY TRACK**. The picture turns into a map of keys and strength |
| `7` **ADSR** | go to the **ALL ATTACK** row |
| `8` **ENV** | open the screen where you edit the shape of the sound (ENV in MOD) |

### 3.5 Splitting and layering the keyboard

At first all three channels play over the whole keyboard, layered. Set a range with **KEY LO** and **KEY HI**, and you can have a bass for the left hand and a lead for the right.

![The ranges of the keyboard](images/en/ch_split.png)

For example, A below C4 and B from C4 up:

1. Open **A**, go into the AMP page and press `6` (SPLIT).
2. Move to **KEY HI** with `X` and press `Enter`. "Press a key to set note" appears.
3. Play B3 on the keyboard. The value becomes `B3`. You can also set it with `Z` / `C`.
4. Open **B** and set **KEY LO** to `C4` in the same way.

For a smooth border, let the ranges overlap a little and add some **K.FADE**. To split by how hard you play, use **VEL LO** / **VEL HI** and **V.FADE** in the same way.

**55 3-Way Studio Split** is an example split in three.

### 3.6 RANDOM

You find it towards the bottom of the AMP list.

![The RANDOM row](images/en/ch_random.png)

| Choice | What it does |
|---|---|
| **SAME MODE** | keeps the mode and changes the knobs of this channel |
| **ANY MODE** | chooses the mode again as well |
| **UNDO PATCH** | goes back to before the random change. It takes back **the whole patch**, up to 8 changes |

Choose with `Z` / `C` and run it with `Enter`. To make a whole patch at random, use MENU in PATCH ([11.3](#113-menu)).

### 3.7 Copying a channel

In the **COPY TO** row, choose where to copy to with `Z` / `C` and press `Enter`. If that channel is already in use, you are asked whether to overwrite it. The rows of MOD that move this channel are copied too.

- To thicken a sound, copy it, then set **FINE** to about +7 on one channel and −7 on the other.
- To add a layer one octave higher, set **TRANSPOSE** of the copy to +12.

### 3.8 VOICES, MONO and GAIN (the whole patch)

At the very bottom of the AMP list, under the heading **PATCH**, there are three more rows. These do not belong to the channel but to **the whole patch**: change them in A, B or C, and it is the same value.

![PATCH at the bottom of the AMP page](images/en/ch_patch.png)

| Row | What it does |
|---|---|
| **VOICES** | how many notes you want at once (1–16). At 1 it becomes an instrument that plays one note at a time, good for basses and leads |
| **MONO** | what happens between notes when VOICES is 1. **LEGATO**: play the next key with the last one still held, and only the pitch changes, without a break. **RETRIGGER**: every note starts afresh |
| **GAIN** | the volume of the whole patch (−60 to +12 dB). Use it to match other patches |

The picture shows two numbers. **VOICES** is what you asked for, **MAX VOICES** what can really sound. With a heavy patch it is lower than you asked, and the reason is shown. Patches that use GRAND play up to 8 notes.

`DEL` puts the default back.

---

## 4. Ways to make sound (14 modes)

You choose one with **MODE** in a channel. They are listed here in the order you find them on the screen.

| Mode | On the screen | In a few words | Patches to listen to |
|---|---|---|---|
| [VA](#41-va-analog-style-synth) | VA | an analog-style synthesizer. If in doubt, take this one | 37, 42 |
| [FM](#42-fm-waves-shaking-waves) | FM | waves shaking waves. Bells, electric pianos | 03, 56 |
| [WAVETABLE](#43-wavetable-gliding-through-waveforms) | WT | glides through many waveforms | 43 |
| [ADDITIVE](#44-additive-stacking-harmonics) | ADD | piles up pure tones. Organs, clear sounds | 09, 46 |
| [VECTOR](#45-vector-four-sounds-on-a-square) | VECTOR | mixes four sounds on a flat square | 44, 57 |
| [WEST](#46-west-folding-waves) | WEST | folds a wave to make it complex. Struck wood and metal | 15, 40 |
| [MODAL](#47-modal-struck-plucked-bowed) | MODAL | the ring of things that are struck, plucked or bowed | 45, 58 |
| [GRAND](#48-grand-grand-piano) | GRAND | a grand piano | 01 |
| [VOICE](#49-voice-a-singing-voice) | VOICE | a singing voice | 33, 32 |
| [VOCODER](#410-vocoder-a-talking-robot) | VOCODER | a talking robot | 34, 35 |
| [SAMPLER](#411-sampler-playing-recordings) | SAMP | plays recordings on the keyboard | 14 (B) |
| [TAPE](#412-tape-the-tape-keyboard) | TAPE | a tape keyboard | 31 |
| [GRANULAR](#413-granular-sound-in-grains) | GRAN | breaks sound into grains and scatters them like a cloud | 63 |
| [IMAGE SYNTH](#414-image-synth-pictures-into-sound) | IMG | turns pictures into sound | 62 |

**The same in every mode**

- Go into the list on the right with `C` or `Enter`, choose a row with `F` / `X`, and change the value with `Z` / `C`. `DEL` puts the default back.
- The five buttons at the bottom are shortcuts to the rows you need most.
- The picture shows the sound as it is now. While you play, it is drawn with the values that MOD and the like have moved.
- Choose **VECTOR, WEST, MODAL or VOCODER**, and settings for moving them by tilt (or PAD) are added to the **MATRIX** in **MOD** by themselves. Change to another mode and they go away again (any that you have changed yourself stay).

---

## 4.1 VA (analog-style synth)

Two **oscillators** (the parts that make waves), **MAIN** and **MOD**, make the sound. Pick a wave, then carve it with FILTER in a SLOT: that is the basic way to work.

![The VA screen](images/en/ch_source.png)

The left frame is MAIN, the right one MOD. The buttons at the top choose how the two combine.

| CONFIG (`4`) | How they combine |
|---|---|
| **SINGLE** | MAIN alone |
| **DOUBLE** | both mixed. Layer them slightly out of tune, and the sound gets thicker |
| **FM** | MOD shakes MAIN. The sound turns metallic |
| **RING** | the two are multiplied. A clouded sound, like a bell |

| Knob | What it does | Default |
|---|---|---|
| **OSC1 WAVE** / **OSC2 WAVE** | the shape of the wave (see the table below) | SAW |
| **OSC1 USER WAVE** / **OSC2 USER WAVE** | appears when the wave is USER: the number of your own waveform ([11.6](#116-waves-a-shelf-for-waveforms-you-draw)) | -- |
| **OSC1 SHAPE** / **OSC2 SHAPE** | bends the wave. At 50 % it has its normal shape. For PULSE it changes the width | 50 % |
| **OSC2 TUNE** | **RATIO** follows the note you play. **FIXED** stays at one pitch | RATIO |
| **OSC2 RATIO** | how many times higher than MAIN. 2.00 is one octave up | x1.00 |
| **OSC2 FREQ** | the pitch for FIXED | 440 Hz |
| **OSC2 DETUNE** | shifts the pitch slightly (100 is a semitone) | +0 ct |
| **OSC2 LEVEL** | how loud MOD is. In FM, how deeply it shakes | 50 % |
| **UNI** (`7` **UNISON**) | how many copies of the same note are layered (1–7). More is thicker, and heavier to compute | 1 |
| **DET** | how far the copies are out of tune | +15 ct |
| **SPR** | how far the copies spread left and right | 50 % |
| **SYNC** (`8`) | restarts the wave of MAIN in step with MOD. A sharp, shouting sound | OFF |
| **DRIFT** | a slight unsteadiness, like that of old machines | 0 % |

| Wave | What it sounds like |
|---|---|
| **SAW** | bright, with an edge. Strings, brass, leads |
| **PULSE** | hollow. Move SHAPE and it swirls |
| **TRIANGLE** | round and soft |
| **SINE** | the plainest of all. Good for supporting the low end |
| **NOISE WHITE** / **NOISE PINK** | noise like wind or sea spray. PINK is lower and softer |
| **USER** | a waveform you have drawn yourself |

**Settings to try**

| Sound | Settings |
|---|---|
| A fat synth | SAW, UNI 5, DET +18, SPR 60 % |
| An old game console | SINGLE, PULSE, SHAPE 25 % |
| A swirling pad | set PULSE, and move SHAPE slowly with an LFO in MOD |
| A shouting lead | turn SYNC ON and move OSC2 RATIO with an LFO or an envelope |

---

## 4.2 FM (waves shaking waves)

Here you combine six **operators** (OP, small wave generators). When one wave shakes another very fast, bright tones appear that were not there before. FM is at its best with bells and electric pianos.

![The FM screen](images/en/mode_fm.png)

The diagram on the left is the **algorithm**, the way the operators are connected. The brightly filled boxes are **carriers**: the OPs you hear. The boxes on top of them are **modulators**: they shake the OP below and change its tone.

- Raise the **LEVEL of a carrier** and the sound gets **louder**.
- Raise the **LEVEL of a modulator** and the sound gets **brighter**.
- When the **RATIO** values (how many times the pitch) are whole numbers, the sound is clear. In-between numbers such as 1.41 or 3.50 make it bell-like.

| Button | What it does |
|---|---|
| `4` **ALGO** | go to the row for the connections. Choose one of 16 with `Z` / `C` |
| `5` `6` **◀ OP** / **OP ▶** | move through the OP rows |
| `7` **WAVE** | open the page of the chosen OP |
| `8` **ENV** | go to the screen where you edit how the chosen OP starts and fades |

### The page of an operator

Press `Enter` in the row of an OP to open its page. `ESC` or `8` (**LIST**) takes you back.

![The page of an operator](images/en/mode_fm_op.png)

| Knob | What it does | Default |
|---|---|---|
| **MORPH** | the shape of the wave. From 0 % to 100 % the eight shapes shown below it melt into one another | 0 % (SIN) |
| **USER WAVE** | use your own waveform | -- |
| **RATIO** | how many times higher than the note you play (0.0625–32) | x1.00 |
| **FIXED** / **FREQ** | with FIXED ON, it sounds at the pitch of FREQ whatever key you play | OFF |
| **DETUNE** | shifts the pitch slightly, so that the sound beats | +0 ct |
| **LEVEL** | how strong it is (0–2) | OP1 1.00, the others 0 |
| **VELOCITY** | how much LEVEL rises when you play hard | 0 % |
| **KEY SCALE** | raises (+) or lowers (−) LEVEL towards the high keys | 0 % |
| **ENV** | the number of the envelope that changes the level of this OP | -- |

### Knobs for the whole sound

| Knob | What it does | Default |
|---|---|---|
| **FEEDBACK** | one OP shakes itself, which makes the sound rough and noisy. `FB→OP6` under the diagram tells you which OP it is | 0 % |
| **MRPH** | shifts MORPH of all the OPs together | 0 % |
| **P.ENV** / **P.DEP** | an envelope that changes the pitch, and how deeply (−48 to +48 semitones) | -- |

The name of an algorithm shows the connections. `4>3>2>1` is a single chain; in `1+2+3+4` you hear all four (good for organs); `2>1+4>3+6>5` is three pairs (good for electric pianos).

**Settings to try**

| Sound | Settings |
|---|---|
| A bell | `2>1+4>3+6>5`, OP2 with RATIO 3.50 and LEVEL 0.6. Give OP1 an envelope with a long fade |
| An electric piano | OP2 with RATIO 14 and LEVEL 0.2; raise its VELOCITY |
| An organ | `1+2+3+4`, RATIO 1, 2, 3 and 4; set the mix with LEVEL |

---

## 4.3 WAVETABLE (gliding through waveforms)

A **table** is like a flip book: up to 64 waveforms in a row, each a little different from the last. Move the place that sounds (**POSITION**), and the tone changes smoothly.

![The WAVETABLE screen](images/en/mode_wavetable.png)

The picture shows the row of waveforms at an angle. The white line is the one sounding now.

| Knob | What it does | Default |
|---|---|---|
| **TABLE** (`4`) | the table slot (1–4). `Enter` opens a screen for choosing a table | 1 |
| **POSITION** (`5`) | which waveform of the table sounds | 0 % |
| **POS MOD** (`8`) | what moves POSITION by itself | LFO 1 |
| **MOD AMT** (`7`) | how far it moves. At 0 it stays still | +0.00 |

**POS MOD** and **MOD AMT** are a shortcut to the MATRIX in MOD. Set an amount here, and a row appears in the MATRIX.

`6` (**IMAGE**) works only when the table is made from a picture, and opens the screen for developing that picture.

**Choosing a table**

Press `Enter` in the `TABLE` row to choose from these three kinds.

| Kind | What is in it |
|---|---|
| Built-in | `basic` (the basic waves), `pwm` (pulse waves of different widths), `harmonics` (more and more harmonics), `formant` (a vowel-like colour) |
| WAV files in the `Tables` folder | the common kind, with 2048 samples to a waveform. You can also make one from your own recording ([10.5](#105-table-making-a-wavetable-from-a-recording)) |
| `image:1` to `image:4` | every line of a picture becomes one waveform ([chapter 9](#9-pictures-img)) |

**A setting to try**: set MOD AMT to +0.40 and RATE of LFO 1 in MOD to 0.1 Hz, and the tone goes there and back over 10 seconds.

---

## 4.4 ADDITIVE (stacking harmonics)

Every sound is made of **sine waves** (the plainest wave there is) at different pitches. The lowest is the fundamental, and the ones above it are called **harmonics**. ADDITIVE makes sound by lining up these harmonics directly.

![The ADDITIVE screen](images/en/mode_additive.png)

Each bar is one harmonic: low ones on the left, high ones on the right.

The idea of this mode is to prepare two sets of harmonics (**A** and **B**) and travel between them with **MORPH**.

| Knob | What it does | Default |
|---|---|---|
| **PARTIALS** | the number of harmonics (8–64). With few of them the sound is round and light to compute | 32 |
| **SHAPE A** (`4`) / **SHAPE B** (`5`) | the shape the set starts from: SAW, SQUARE, TRIANGLE or SINE | SAW / SQUARE |
| **ODD EVEN A** / **B** | − keeps only the even harmonics, + only the odd ones | 0.00 |
| **TILT A** / **B** | − weakens the high harmonics (rounder), + strengthens them (brighter) | 0.00 / −0.50 |
| **STRETCH A** / **B** | widens / narrows the gaps between the harmonics. Bells, or the strings of a piano | 0.00 |
| **MORPH** (`6`) | A at 0 %, B at 100 % | 0 % |
| **TILT** (`7`) / **ODD/EVEN** / **STRETCH** (`8`) | added to both A and B | 0.00 |
| **RND PH** | when ON, the waves line up differently with every note. When OFF, every note starts the same | ON |
| **MORPH MOD** / **MOD AMT** | what moves MORPH by itself, and how far | LFO 1 / +0.00 |

**Settings to try**

| Sound | Settings |
|---|---|
| A clear organ | PARTIALS 8, SHAPE A at SINE, brightness set with TILT |
| A glass bell | STRETCH at +0.10, TILT −0.30, an AMP shape with a long fade |
| A pad that brightens and darkens | A at SAW with TILT −0.50, B at SAW with TILT +0.25, and MORPH moved by an LFO |

---

## 4.5 VECTOR (four sounds on a square)

Four different waves sit at the four corners of a square. The closer the dot is to a corner, the louder you hear that corner. Move the dot, and the tone travels.

![The VECTOR screen](images/en/mode_vector.png)

Upper left is **A**, upper right **B**, lower left **C** and lower right **D**. The % at the corners is the present mix.

| How to move the dot | What to do |
|---|---|
| By hand | the knobs **X** (left–right) and **Y** (up–down) |
| By tilt or PAD | set up by itself when you choose VECTOR |
| Along a path | **PATH** |

| Knob | What it does | Default |
|---|---|---|
| **X** / **Y** | where the dot is (−1 to +1) | 0.00 |
| **MIX LAW** | how the corners are mixed. **POWER** keeps the volume up in the middle. **LINEAR** simply adds them | POWER |
| **SPREAD** | puts the four corners slightly out of tune, for a thicker sound | +0 ct |
| **PATH** | the dot follows a set path by itself | OFF |
| **POINTS** / **LOOP** / **RATE** | points on the path (2–8) / repeat / how fast it goes (×0.25 to ×4) | 4 / ON / x1.00 |
| **PATH SYNC** | when ON, times are counted in beats of the tempo | OFF |
| **CORNER** (`4`) | the corner that the next six change. Each press: A → B → C → D | A |
| **WAVE** (`5`) / **USER WAVE** / **SHAPE** | the wave of the corner. The same 7 kinds as in VA ([4.1](#41-va-analog-style-synth)) | SAW, PULSE, TRIANGLE, SINE |
| **TUNE** (`6`) / **FINE** / **LEVEL** | the corner's pitch (±24 semitones) / fine pitch / level | 0 / 0 / 100 % |

### Drawing a path

Press `7` (**PATH**): the frame turns yellow and you can move the points.

![Drawing a path](images/en/mode_vector_path.png)

| Keys | What they do |
|---|---|
| `4` `5` | previous / next point |
| `6` `7` | add / remove a point |
| `F` `X` `Z` `C` | move the point |
| `Shift` + `Z` / `C` | change the time it takes to reach the next point |
| `8` **LOOP** | repeat on / off |
| `ESC` | finish |

Drawing a path does not start it. Turn **PATH** in the list ON.

---

## 4.6 WEST (folding waves)

VA carves sound away; this mode does the opposite and **folds** a simple wave until it is complex. At the end the sound passes a **gate** that opens and quickly closes, so the mode is good at a "pong" like plucked wood.

![The WEST screen](images/en/mode_west.png)

Upper left is the folding curve, upper right the folded wave (white), lower left the wave that does the shaking, and lower right how the gate closes.

| Knob | What it does | Default |
|---|---|---|
| **SHAPE** | the wave to begin with: 0 is a sine, 0.5 a triangle, 1 a sawtooth | 0.00 |
| **TUNE** / **FINE** | pitch (±24 semitones) / fine pitch | 0 |
| **MOD WAVE** | the wave that does the shaking: SINE, TRI, SAW or SQUARE | SINE |
| **TRACK** | **RATIO** follows the note you play. **FIXED** keeps one speed | RATIO |
| **RATIO** / **FREQ** | the pitch of the shaking wave. One of the two appears, depending on TRACK | x2.00 / 2.0 Hz |
| **FM** (`6`) | how deeply the pitch is shaken | 0.00 |
| **AM** | how deeply the loudness is shaken. The folding moves along with it | 0.00 |
| **FOLD** (`4`) | how strongly the wave is folded. More makes it brighter and more complex | 0.35 |
| **SYMMETRY** (`5`) | folds the upper and the lower half differently | 0.00 |
| **STAGES** | how many times it can fold at most (1–6). With few, it turns into a square-edged distortion part of the way up | 4 |
| **LPG MODE** (`7`) | what drops when the gate closes: **VCA** the loudness, **LPF** the brightness, **BOTH** both | BOTH |
| **STRIKE** (`8`) | how hard a note knocks the gate open | 0.50 |
| **DECAY** | how long the gate takes to close | 400 ms |
| **OPEN** | how far the gate always stays open. At 0 the sound fades even while you hold the key | 0.50 |

**Settings to try**

| Sound | Settings |
|---|---|
| Plucked wood | FOLD 0.25, STRIKE 0.90, DECAY 250 ms, OPEN 0 |
| A long growl | OPEN 1.00, STRIKE 0, and FOLD moved slowly by an LFO |
| Struck metal | FM 0.40, RATIO x3.50, OPEN 0 |

---

## 4.7 MODAL (struck, plucked, bowed)

This mode computes how bells, wooden bars, glasses and drum skins ring. You choose what is played (**MATERIAL**) and how (**EXCITER**).

![The MODAL screen](images/en/mode_modal.png)

Each upright line is one part of the ringing. The lines light up when you play.

| Knob | What it does | Default |
|---|---|---|
| **MATERIAL** (`4`) | what is ringing (see the table below). Each press moves on to the next | BELL |
| **STRUCTURE** | the gaps between the parts. 0.50 is true to the material; lower draws them together, higher spreads them out | 0.50 |
| **EXCITER** (`5`) | **MALLET** strikes. **NOISE** strikes with a scrape. **BOW** bows, and goes on for as long as you hold the key. Each press moves on to the next | MALLET |
| **HARDNESS** | how hard the thing that strikes is. Higher makes the start sharper and brighter | 0.60 |
| **BOW PRESSURE** | appears with BOW: how hard the bow is pressed | 0.40 |
| **DECAY** (`8`) | how long it rings (50 ms to 20 seconds) | 3.00 s |
| **DAMP** | makes the high parts fade sooner | 0.30 |
| **BRIGHT** (`7`) | how strong the high parts are | 0.60 |
| **POSITION** (`6`) | where the ringing is picked up, from the edge (0) to the centre (1). It changes how full the core of the sound is | 0.30 |
| **MODES** | how many parts are computed (8, 16, 24 or 32). More is richer, and heavier | 16 |
| **SPACE** | spreads the parts left and right | 0.30 |
| **EXC LEVEL** | how hard it is struck or bowed | 0.80 |

| MATERIAL | Short form on the screen | What it sounds like |
|---|---|---|
| **STRING** | STR | a string: guitar, harp |
| **BAR** | BAR | a bar: xylophone, glockenspiel |
| **PLATE** | PLT | a plate: struck sheet metal |
| **BELL** | BEL | a church bell |
| **GLASS** | GLS | a wine glass |
| **DRUM** | DRM | the skin of a drum |
| **TUBE** | TUB | a tube |
| **PIANO** | PNO | the strings of a piano |

**Settings to try**

| Sound | Settings |
|---|---|
| A marimba | BAR, MALLET, HARDNESS 0.40, DECAY 800 ms, DAMP 0.50 |
| A rubbed glass | GLASS, BOW, DECAY 6 s, BRIGHT 0.40 |
| A small drum | DRUM, NOISE, DECAY 300 ms |

**Good to know**: how the sound fades after you let go of the key is decided by the shape in **AMP**. To let it ring on, make the last stretch of the AMP envelope longer ([6.1](#61-env-multi-point-envelopes)).

---

## 4.8 GRAND (grand piano)

This mode makes the sound of a grand piano. It uses no recordings. It computes, as you play, how the hammer strikes the strings and how their vibration travels into the soundboard (the large plate under the strings that makes them ring out).

To play right away, choose **01 Concert Grand Piano**.

### What you see

Open **A** with `TAB` to see it.

![The GRAND screen](images/en/grand.png)

The picture in the middle is the piano seen from above. When you play, the strings of that key tremble and light spreads across the soundboard. The harder you play, the brighter it gets.

| Where | What you see |
|---|---|
| Upper left of the picture | the names of the notes that are sounding. With none, `GRAND PIANO` |
| Upper right of the picture | notes that are sounding / 8 |
| Below the picture | what the chosen knob does |
| The list on the right | the mode, and the values of the seven knobs |

### Changing a value

1. Keys `4` to `8` choose BRIGHT, HAMMER, DECAY, BODY and MOTION directly. NOISE and WIDTH come after them: go on with `X` (down).
2. `Z` lowers the value and `C` raises it. With `Shift` held it moves in steps ten times as large.

![Changing HAMMER](images/en/grand_knob.png)

To listen while you change things, press `Ctrl` once to get the piano keyboard, play, and press `Ctrl` again to go back to the knobs.

### The seven knobs

They all run from 0.00 to 1.00 and start in the middle, at 0.50.

| Knob | Lower ← → higher | Takes effect |
|---|---|---|
| **BRIGHT** (brightness) | a muffled sound ← → a sparkling sound | at once |
| **HAMMER** (how hard the hammer is) | a soft, round start ← → a hard, clear start | from the next note |
| **DECAY** (how long it rings) | fades soon ← → rings on. About 2.8 times as long at 1.00, about a third at 0.00 | at once |
| **BODY** (the ring of the case) | lean ← → a rich low resonance | at once |
| **MOTION** (slow beating) | a steady sound ← → the strings drift slightly apart and the sound slowly wavers | from the next note |
| **NOISE** (the sound of the action) | none at 0.00 ← → more of the soft knock of keys and hammers | from the next note |
| **WIDTH** (how wide it is) | gathers in the middle ← → spreads left and right | at once |

You can hear what WIDTH does on headphones. The device has only one speaker, so nothing spreads there.

**BRIGHT and HAMMER**: both have to do with brightness. BRIGHT changes the colour of the whole sound, even while it rings. HAMMER changes how hard the first moment is. Set the feel with HAMMER first, then balance the whole with BRIGHT, and you will get there quickly.

### Settings to try

These start from the piano of patch 01. Knobs that are not mentioned stay at 0.50.

| Sound | Settings |
|---|---|
| A piano played quietly at night | BRIGHT 0.25, HAMMER 0.20, NOISE 0.65 |
| A hard piano that cuts through | BRIGHT 0.70, HAMMER 0.80, DECAY 0.40 |
| An old piano, a little out of tune | MOTION 0.90, BODY 0.35, NOISE 0.75 |

### Good to know

- **Up to 8 notes sound at once.** Play a ninth, and the quietest of them fades smoothly to make room. With `Space` (the pedal) held all the time, you reach 8 notes quickly.
- **A note stops when you let go of the key, as on a real piano.** While `Space` is held or HOLD is on, it goes on ringing after you let go.
- **The range** is that of a piano, A0 to C8. Keys beyond it play the outermost note with its pitch shifted.
- **The keys of the device cannot feel how hard you play.** To shape the tone with your touch, connect a MIDI keyboard that can.
- **To move it by tilt or PAD**, choose one of the seven knobs as a destination in the **MATRIX** of **MOD**. Patch 01 starts with nothing assigned.

### Using GRAND in your own patch

1. Choose **NEW** in the MENU of **PATCH** to make an empty patch.
2. Open **A** and press `C` to go to **MODE** at the top (`Enter` works too).
3. Keep pressing `C` until you reach `GRAND`.
4. If **SLOT 1** says `FILTER`, the sound may be muffled. For the piano alone, set SLOT 1 to `OFF`.

When you choose GRAND, **AMP** (how the loudness changes) switches to a shape for the piano by itself. Change to another mode and the earlier shape comes back.

### Making a slightly different piano (RANDOM)

In the list on the left of **A**, choose **AMP** and press `Enter`, then go down the right list almost to the bottom, where you find **RANDOM**. Leave it at **SAME MODE** and press `Enter`: only the seven knobs change, and only a little. Play it. If you do not like it, move to **UNDO PATCH** with `C` and press `Enter` to go back.

![RANDOM near the bottom of the AMP page](images/en/grand_random.png)

GRAND is never picked by a random patch (MENU in PATCH) or by **ANY MODE**.

---

## 4.9 VOICE (a singing voice)

Give it lyrics, and it sings one syllable each time you play a key. There are no recordings: it computes the sound of the throat and the shape of the mouth to make a voice.

![The VOICE screen](images/en/lyrics.png)

| Where | What you see |
|---|---|
| The frame at the top | the number of syllables, what happens at the end (LOOP / STOP), the romaji (Japanese in Latin letters), and one box for each syllable. The box being sung lights up |
| Middle left | a side view of the mouth, with the tongue as it is now |
| Lower left | a map of the vowels. The white dot is the voice now |
| On the right | the knobs |

| Knob | What it does | Default |
|---|---|---|
| **VOWEL** (`5`) | the vowel sung when there are **no** lyrics. 0 is "a" (as in "father"), 1 "i" ("ee"), 2 "u" ("oo"), 3 "e" ("eh"), 4 "o" ("oh"), and they melt into one another in between | 0.00 |
| **SHIFT** (`6`) | how big, or how old, the voice seems. Higher is a child, lower a grown man | +0 st |
| **BREATH** (`7`) | how much breath there is. Higher is a whisper | 5 % |
| **TENSE** | how tight the throat is. Higher is a strained voice | 50 % |
| **JITTER** | a fine shake in the voice, which makes it human | 10 % |
| **V.RATE** / **V.DEP** / **V.DEL** | how fast the vibrato (a wavering pitch) is / how deep / how long before it begins | 5.5 Hz / +0 ct / 300 ms |
| **OPEN** / **TONGUE** / **TONE** | small corrections to how open the mouth is / how far forward the tongue is / how bright the voice is | 0 |
| **NORM** | evens out the loudness of the vowels | 100 % |
| **END** | when the lyrics run out, **LOOP** goes back to the start, **STOP** stays on the last syllable | LOOP |

`8` (**RESET**) goes back to the start of the lyrics.

### Entering lyrics

Press `4` (**LYRICS**) for a screen where you can type.

| Key | In ROMAJI | In ENGLISH |
|---|---|---|
| `TAB` | switch to English | switch to romaji |
| `Enter` | done: the new lyrics start with the next note | turn it into romaji (not final yet) |
| `ESC` | cancel (just after turning English into romaji: back to the English) | cancel |
| `fn` + `DEL` | bring back the earlier lyrics; again, and the new ones return |  |

**Writing romaji**

- Put a space after each syllable to be sure. Example: `ko n ni chi wa`
- For the small "tsu" (a short stop), double the consonant that follows. Example: `ki tte`
- A long vowel is `-`. But holding the key longer sounds more natural than writing it.
- Some sounds need their own spelling: `thi` is "ti" as in "tea", `dhi` is "di" as in "deal", `twu` is "tu" as in "two", and `fa` is "fa" as in "father".

**English** is turned into the nearest sounds of Japanese. Names and rare words may be read wrongly. Correct the romaji after pressing `Enter`.

There is room for 64 syllables (the number of boxes) and 383 characters. A word that does not fit is crossed out. Only the romaji is kept in the patch.

### Good to know

- In a chord pressed at nearly the same moment, every note sings the same syllable. You can change what counts as "the same moment" with [CHORD WINDOW](#152-keyboard) in SET.
- Hold a key and play the next (legato), and the consonants get shorter and the syllables run together smoothly.
- For a thicker voice, copy the channel and its lyrics with [COPY TO](#37-copying-a-channel), then change SHIFT and FINE a little.

---

## 4.10 VOCODER (a talking robot)

This mode takes the shape of the mouth from **speech** (from the microphone, for example) and puts it on **the notes you play**. Hold a chord and talk into the microphone, and the chord talks.

![The VOCODER screen](images/en/mode_vocoder.png)

The green bars are the shape of the speech, the red bars the shape of the sound that comes out. The upper right shows where the speech comes from.

### Where the speech comes from (SOURCE, `4`)

| SOURCE | What it uses |
|---|---|
| **MIC** | the microphone: the one in the device, one on the headphone jack, or a USB microphone ([15.4](#154-audio)) |
| **SAMPLE** | a recorded file. Press `Enter` in the **SAMPLE** row to choose it |
| **CH A** / **CH B** / **CH C** | the sound of another channel. Choose a VOICE channel and you have a singing robot without a microphone |

> **Wear headphones** when you use the microphone. If it picks up the speaker, it may start to howl. About 5 cm from your mouth is a good distance.

If you use another channel and do not want to hear it by itself, set the **LEVEL** of that channel to 0. The vocoder still hears it.

### Knobs

| Knob | What it does | Default |
|---|---|---|
| **INPUT GAIN** | how loud the speech is (−12 to +24 dB) | +0.0 dB |
| **GATE** / **AUTO GATE** | the level below which noise is cut off. With AUTO GATE ON it is set by itself, to suit how quiet the room is | 0.55 / ON |
| **BANDS** (`5`) | how finely the shape is copied (8, 12, 16 or 20). Few bands sound like a machine; many make the words easier to understand | 16 |
| **RANGE LO** / **RANGE HI** | the range of pitches that is copied | 120 Hz / 8 kHz |
| **Q** | how sharp the bands are. Higher sounds metallic | 0.50 |
| **ATTACK** / **RELEASE** | how fast the shape follows / how fast it fades. A long RELEASE leaves a trail | 5 ms / 80 ms |
| **FORMANT** (`6`) | makes the mouth bigger or smaller. The pitch does not change | +0 st |
| **TILT** | + is brighter, − is darker | 0.00 |
| **UNVOICED** | adds the hiss of sounds like "s" and "t", so that the words are easier to understand | 0.40 |
| **WAVE** (`7`) / **USER WAVE** / **SHAPE** | the wave the keys play. SAW is the easiest to understand | SAW |
| **UNISON** / **DETUNE** | how many copies are layered (1–4) / how far they are out of tune | 1 / +12 ct |
| **NOISE MIX** | mixes in noise: a whispering robot | 0.00 |
| **FREEZE** (`8`) | keeps the mouth as it is now. You can go on playing with the keys alone | OFF |

FREEZE is not saved in the patch.

**Starting with the microphone**

1. Plug in headphones and choose **35 Live Mic Robot**.
2. Hold a chord and talk into the microphone.
3. If your voice is too quiet, raise **INPUT GAIN**. If the words are hard to understand, set **BANDS** to 20 and **UNVOICED** to 0.60.

---

## 4.11 SAMPLER (playing recordings)

This mode plays recorded files at the pitch of the keys. On the screen it is called **SAMP**.

![The SAMPLER screen](images/en/mode_sampler.png)

At the top are the keyboard and the **zones** (a zone is the range of keys that one file takes care of), below them the shape of the sound. `S` and `E` are the start and the end of the part that plays.

### Adding files

1. Press `4` (**ZONES**) to open the list of zones.
2. Press `4` (**ADD**) to open the screen for choosing a file.

![The screen for choosing a file](images/en/picker.png)

3. Choose with `F` / `X`. `Space` lets you listen.
4. Confirm with `Enter`. Mark files with `Shift` + `Enter` first and you can add several at once.

`4` (**FOLDER**) changes the place, `7` (**REC**) takes you to the recording screen. When the pitch of the recording can be found, its original pitch (**ROOT**) is set by itself. When it cannot, it becomes C4, so please correct it by hand.

![The list of zones](images/en/sampler_zones.png)

| Button (in the list) | What it does |
|---|---|
| `4` **ADD** | add a file |
| `5` **DEL** | remove the zone (press twice). The file stays |
| `6` **FILE** | put another file into the chosen zone |
| `7` **SPLIT** | with two or more zones, divide the keyboard among them by their original pitches |
| `8` **PITCH** | find the pitch of the recording and set ROOT again |

Press `Enter` in the list to get to the details of that zone.

| Zone value | What it does |
|---|---|
| **ROOT** | the key that plays the recording at its own pitch |
| **FINE** | fine tuning |
| **LO KEY** / **HI KEY** | the range of keys it takes care of |
| **LO VEL** / **HI VEL** | the range of playing strength it takes care of |
| **GAIN** | the volume of the zone (−48 to +24 dB) |

### Knobs

| Knob | What it does | Default |
|---|---|---|
| **GROUP** | which group of zones to use (1–4). The groups are shared by the whole patch | 1 |
| **MODE** | **ONESHOT** plays it once. **LOOP** repeats a range. **PINGPONG** goes back and forth | ONESHOT |
| **START** (`6`) / **END** (`7`) | the part that plays | 0 % / 100 % |
| **LOOP S** (`5`) / **LOOP E** | the part that repeats | 25 % / 75 % |
| **X-FADE** | how long the blend is that smooths the join of the loop | 10 ms |
| **REVERSE** | play it backwards | OFF |
| **SPEED** | the speed. The pitch changes with it | x1.00 |
| **POSITION** | shifts the place where it starts | 0.00 |

If the file has a loop range written in it, that range is used by itself.

---

## 4.12 TAPE (the tape keyboard)

This is the old kind of keyboard instrument that had a strip of tape for every key. The tape runs only while you hold the key, and when it reaches the end it **stops**. Wavering, dullness and hiss are all part of the charm.

![The TAPE screen](images/en/mode_tape.png)

Above you see the reels, below a strip for each key you hold, showing how far its tape has run.

| Knob | What it does | Default |
|---|---|---|
| **GROUP** (`4` **TAPESET**) | which set of tapes to use. `4` opens a screen for choosing it | 1 |
| **LENGTH** | how long the tape is, in seconds. At 0 it runs to the end of the recording | 8.0 |
| **START** | where it starts | 0.00 |
| **KEY VAR** | how much pitch, volume and dullness differ from key to key, as in an old machine | 30 % |
| **WOW** (`6`) / **FLUTTER** | slow wavering / fast wavering | 30 % |
| **TONE** (`7`) | the brightness | 60 % |
| **SAT** | the warm distortion of a tape recorded too loud | 30 % |
| **HISS** | hiss | 10 % |
| **AGE** (`5`) | more wavering, dropouts and dullness all at once | 20 % |
| **MOTOR** | how much the motor slows down when you hold many keys | 50 % |
| **ATTACK** / **ONSET** | how soft the start is / the delay between pressing the key and hearing the sound | 15 ms / 6 ms |
| **RELEASE** (`8`) | when you let go, **STOP** ends at once. **ENVELOPE** fades with the shape in AMP | STOP |
| **SPEED** | how fast it turns. The pitch changes too | x1.00 |
| **POSITION** | shifts the place being read | 0.00 |
| **DROPOUT** | how often the sound drops out for a moment | 0 % |
| **REWIND** | how fast the tape winds back to the beginning after you let go. **INSTANT** is at once. Slower, and a note played again soon starts part of the way in | INSTANT |

### Choosing and making tape sets

Press `4` (**TAPESET**): on the left are the four sets "In this patch", on the right the "Saved tape sets".

![Choosing a tape set](images/en/tape_sets.png)

| Button | What it does |
|---|---|
| `4` **EDIT** | open the list of tapes in the chosen set |
| `5` **NEW** | make an empty set |
| `6` **MOVE** | change the order of the sets |
| `7` **CLEAR** / **DEL** | on the left, empty the set. On the right, delete a saved set (press twice in both cases) |
| `8` **LOAD** | on the left, play that set. On the right, copy the set into the patch |

![The list of tapes](images/en/tape_list.png)

| Button (in the list) | What it does |
|---|---|
| `4` **ADD** / `5` **DEL** | add / remove a tape |
| `6` **MOVE** | change the order |
| `7` **AUTO** | line up all the files that have a note name in their names |
| `8` **SAVE** | give this set a name and keep it as a tape set |

In the list, `Z` / `C` change **ROOT** (the original pitch).

**Making the most of AUTO**: give the files, recorded one note each, names like `C4.wav`, `flute_C#4.wav`, `Db3.wav` or `flute_060.wav` (the number is the MIDI note number; 60 is C4) and put them in the `Tapes` folder. One folder for each instrument makes them easy to find. If a name and the real pitch are an octave apart, you are asked whether to correct it. The volume is evened out for you too.

---

## 4.13 GRANULAR (sound in grains)

This mode chops a recording into very short **grains** and scatters lots of them. You can stop time or let it creep, and the pitch does not change.

![The GRANULAR screen](images/en/mode_granular.png)

Each white dot on the wave is a grain that is sounding. The upright line is the place being read.

| Knob | What it does | Default |
|---|---|---|
| **SOURCE** (`4`) | **SAMPLE** is a recorded file. **LIVE** is what the microphone has just heard | SAMPLE |
| **SAMPLE** | the file to use. `Enter` opens a screen for choosing it | 1 |
| **POSITION** (`5`) | the place being read | 30 % |
| **SPEED** | how fast that place moves. 1.00x is normal, 0 stands still, minus goes backwards | 1.00x |
| **JITTER** | how much the place wanders. Higher turns the sound into mist | 10 % |
| **SIZE** (`6` **GRAIN**) | the length of a grain (5–500 ms). Short is gritty, long is smooth | 80 ms |
| **DENSITY** | how many grains are scattered each second (1–200) | 30 |
| **PITCH** (`7`) | the pitch (±24 semitones) | +0 st |
| **P.JIT** | how much the pitch differs from grain to grain. At 12 they scatter widely | +0 st |
| **KEY TRACK** | when OFF, every key plays the same pitch | ON |
| **SPREAD** | scatters the grains left and right | 50 % |
| **WINDOW** | the shape of a grain. **HANN** is smooth, **TUKEY** keeps a firm core, **TRIANGLE** is in between | HANN |
| **REVERSE** | how many of the grains play backwards | 0 % |
| **FREEZE** (`8`) | stops the place being read | OFF |

**Settings to try**

| Sound | Settings |
|---|---|
| Time standing still | SPEED 0.00x, JITTER 5 %, SIZE 200 ms, DENSITY 40 |
| A glittering cloud | SIZE 60 ms, P.JIT 12, SPREAD 100 %, and plenty of REVERB in FX |
| Scattered grains | SIZE 20 ms, DENSITY 8, JITTER 80 % |

When you use **LIVE**, wear headphones. The last few seconds of the microphone are there to use.

---

## 4.14 IMAGE SYNTH (pictures into sound)

This mode plays a picture by reading it from left to right. Height is pitch and brightness is loudness. On the screen it is called **IMG**.

![The IMAGE SYNTH screen](images/en/mode_image.png)

The white upright line is the place being read now. The part between the yellow lines is what plays.

| In the picture | In the sound |
|---|---|
| Left to right | time |
| Bottom to top | pitch (higher at the top) |
| Brightness | loudness |
| Red and green | red parts on the left, green parts on the right (when STEREO is RGB) |

Put the picture into a slot on the **IMG** tab first ([chapter 9](#9-pictures-img)).

| Knob | What it does | Default |
|---|---|---|
| **IMAGE** (`4`) | the image slot to use (1–4) | 1 |
| **ROWS** (`5`) | how many lines the height is divided into (32, 64, 96 or 128). More is finer, and heavier | 64 |
| **MAP** (`6`) | how height becomes pitch. **CONTINUOUS** glides, **SEMITONE** goes in semitones, **SCALE** uses only the notes of a scale | CONTINUOUS |
| **SCALE** | the scale used for SCALE ([7.4](#74-key-scales-and-chords)) | MAJOR |
| **LOW** / **HIGH** | the pitch of the bottom / top edge in CONTINUOUS | 55 Hz / 7.04 kHz |
| **LOW NOTE** | the lowest note in SEMITONE and SCALE | 36 (C2) |
| **BASE** | the key that plays the picture at its own pitch | 60 (C4) |
| **DURATION** (`7` **TIME**) | seconds from the left edge to the right edge (0.1–60) | 4 |
| **SYNC** / **BEATS** | follow the tempo / how many beats it takes to read | OFF / 8 |
| **TIME** | **FIXED**: the range always takes as long as DURATION. **BY WIDTH**: crop the picture at the left or right and it takes that much less time | BY WIDTH (when newly chosen) |
| **START** / **END** / **LOOP** | the range to read / repeat | 0 % / 100 % / ON |
| **POSITION** | shifts the place being read | 0.00 |
| **SPREAD** | makes the spread of pitches narrower / wider | 1.00 |
| **GAMMA** | higher makes the dark parts quieter and the sound cleaner | 2.00 |
| **THRESHOLD** | parts darker than this stay silent | 0.02 |
| **STEREO** | **RGB** or **MONO** | RGB |
| **ROW WAVE** | the wave of each line. `--` is a sine. You can use your own waveforms too | -- |
| **CURVE** (`8`) / **DB RANGE** | how brightness becomes loudness. **DB** is good for pictures of sound (such as an image from SPECTROGRAM) | GAMMA / 90 |

**Tips**

- All-white and bright photos tend to turn into a rush of noise. Raise GAMMA, or make the picture darker by developing it ([9.2](#92-developing-a-picture)), and separate tones come out.
- Pictures with many horizontal lines give long tones; with many vertical lines they give a rhythm like percussion.
- This is a heavy mode: only about 2 to 4 notes sound at once. For more notes, set ROWS to 32.
- On the PLAY screen, press `4` until you reach **SPECTROGRAM**, and the picture appears again.

---

## 5. SLOT (shaping the sound)

Here you shape the sound that SOURCE has made. Each channel has two slots, and the sound passes through them in the order **SLOT 1 → SLOT 2**.

![A SLOT page](images/en/slot_filter.png)

| Button | What it does |
|---|---|
| `4` **TYPE** | next kind; with `Shift` held, the previous one |
| `5` `6` `7` | the knobs you need most, different for each kind |
| `8` **SWAP** | swap SLOT 1 and SLOT 2 |

There are seven kinds. At first a slot is **OFF** (the sound passes straight through).

| Kind | In a few words |
|---|---|
| **FILTER** | cuts away high or low sounds. The one you will use most |
| **COMB** | very short echoes that add the ring of a pipe or a string |
| **FORMANT** | gives the sound the mouth shapes of the vowels "a, i, u, e, o" |
| **RING** | multiplies the sound with another wave and makes it metallic |
| **SHAPER** | bends the wave and distorts it |
| **IMG FLT** | cuts at each pitch, following a picture or a line |

The order matters. SHAPER → FILTER, for example, distorts first and then softens, so it sounds round; with FILTER → SHAPER the distortion stays right in front. Swap them with `8` and compare.

In the picture, the grey line is the shape set by the knobs; the red line is the shape now, moved by MOD and the like.

### 5.1 FILTER

This cuts sound away on one side of the **cutoff**, a dividing pitch.

| Knob | What it does | Default |
|---|---|---|
| **TYPE** | the way it cuts (see the table below) | LP24 |
| **CUTOFF** | the dividing pitch, 20 Hz to 20 kHz | 2.00 kHz |
| **RESO** | lifts the sound at the cutoff. Turn it up for a squelchy "meow" | 20 % |
| **KEY TRACK** | raises CUTOFF for higher keys. At 100 % it moves exactly as far as the pitch | 0 % |
| **DRIVE** | pushes the sound in harder before cutting, which makes it fatter | 0 % |
| **ENV** | moves CUTOFF with every note. `Z` / `C` set how far, `Enter` the number of the envelope to use ([6.1](#61-env-multi-point-envelopes)) | +0.00 |
| **VELOCITY** | moves CUTOFF further the harder you play | +0.00 |

| TYPE | What stays | What it is good for |
|---|---|---|
| **LP12** **LP24** | the low sounds | making a sound round. 24 cuts more steeply |
| **HP12** **HP24** | the high sounds | clearing out the low end |
| **BP12** **BP24** | the middle | a sound like a telephone or a radio |
| **NOTCH12** **NOTCH24** | everything **but** the middle | slow swirls, when you move it gently |
| **LADDER24** | the low sounds | the character of old analog synths. Turn RESO up and it sings out loud |

To begin with, put LP24 on a pulse or a sawtooth wave, CUTOFF somewhere from 500 Hz to 2 kHz and ENV at about +0.30: there is your classic synth sound.

### 5.2 COMB

![COMB](images/en/slot_comb.png)

This delays the sound by a tiny amount and adds it to itself. The delay is so short that you hear no echo, but a ringing colour.

| Knob | What it does | Default |
|---|---|---|
| **FREQ** | the pitch at which it rings | 262 Hz |
| **KEY TRACK** | at 100 % it rings at the pitch you play | 100 % |
| **FEEDBACK** | how long it rings. + is like a string; − is like a pipe and sounds an octave lower. The closer to ±0.99, the longer it lasts | 0.70 |
| **DAMPING** | makes the high part of the ringing fade sooner | 20 % |
| **MIX** | the balance with the original sound | 50 % |

### 5.3 FORMANT

![FORMANT](images/en/slot_formant.png)

This imitates the inside of a human mouth and gives the sound the colour of a vowel.

| Knob | What it does | Default |
|---|---|---|
| **VOWEL** | from 0 % to 100 % it glides through "a" → "e" → "i" → "o" → "u" | 0 % |
| **SHIFT** | the size of the mouth. Higher is a child or a small creature, lower a big body | +0 st |
| **RESO** | how strong the vowel colour is | 50 % |
| **MIX** | the balance with the original sound | 100 % |

Move VOWEL with an LFO ([6.2](#62-lfo)), and the sound seems to talk: "wow-wow".

### 5.4 RING

![RING](images/en/slot_ring.png)

This multiplies the sound with another wave. The result is clouded, like a bell or a machine.

| Knob | What it does | Default |
|---|---|---|
| **WAVE** | the shape of the other wave: SINE, TRIANGLE, SAW, SQUARE or USER (a waveform you have drawn) | SINE |
| **USER** | the number of the waveform when WAVE is USER (1–8) | -- |
| **FREQ MODE** | **RATIO** moves with the note you play. **FIXED** always stays at one pitch | RATIO |
| **RATIO** | how many times the note you play. Whole numbers sound clear, in-between numbers clouded | x1.50 |
| **FREQ** | the pitch for FIXED | 440 Hz |
| **MIX** | the balance with the original sound | 100 % |

With FIXED and FREQ at about 5 Hz, the volume trembles quickly (tremolo).

### 5.5 SHAPER

![SHAPER](images/en/slot_shaper.png)

This bends the wave along a curve. The left picture is the curve, the right one the wave after bending.

| Knob | What it does | Default |
|---|---|---|
| **WAVE** | the curve. `--` presses the wave down smoothly. 1 to 8 are your own waveforms ([11.6](#116-waves-a-shelf-for-waveforms-you-draw)) | -- |
| **DRIVE** | how hard the sound is pushed in. More means more distortion | 30 % |
| **BIAS** | shifts the wave up or down. The two halves are distorted differently, which gives a warm colour | 0.00 |
| **MIX** | the balance with the original sound | 100 % |

### 5.6 IMG FLT

This splits the sound into as many as 64 bands of pitch and lets the brightness of a picture decide how loud each band is. Left to right in the picture is time, so the tone changes as time goes by.

![IMG FLT (picture)](images/en/slot_image.png)

| Knob | What it does | Default |
|---|---|---|
| **SOURCE** | **IMAGE** (a picture) or **CURVE** (a line you draw yourself) | IMAGE |
| **IMAGE** | the image slot to use (1–4, [chapter 9](#9-pictures-img)) | 1 |
| **BANDS** | the number of bands (16–64). More is finer | 48 |
| **LOW** / **HIGH** | the pitch of the bottom / top edge of the picture | 80 Hz / 12 kHz |
| **TIME MODE** | **RESET**: from the beginning when you start to play. **FREE**: runs on without stopping. **SYNC**: follows the tempo | RESET |
| **DURATION** | seconds from one edge of the picture to the other | 4 |
| **BEATS** | the number of beats for SYNC | 8 |
| **LOOP** | start over on reaching the edge | ON |
| **Q** | how sharp the bands are. Higher leaves gaps in the sound | 50 % |
| **GAMMA** | higher makes the dark parts quieter still | 1.00 |
| **STEREO** | **RGB**: the red of the picture on the left, the green on the right. **MONO**: both sides the same | RGB |
| **POSITION** | shifts the place being read | 0.00 |
| **MIX** | the balance with the original sound | 100 % |

IMG FLT does not work on each note separately, but on the whole channel after its notes are mixed.

#### Drawing the line yourself (CURVE)

![IMG FLT (line)](images/en/slot_curve.png)

Set **SOURCE** to **CURVE** and you get a line: left to right is pitch, up and down is loudness (−24 to +12 dB). Move its points to cut the sound into any shape you like.

1. Press `6` (**EDIT**).
2. Add a point with `4` (**+ PT**), and choose the point to move with `Z` / `C`.
3. Move the point up and down with `F` / `X`, and left and right with `Shift` + `Z` / `C`.
4. Finish with `8` (**ESC**).

There can be 2 to 16 points. The two ends (20 Hz and 20 kHz) cannot be deleted. Press `6` (**FLAT**) twice to make the line straight again. **DEPTH** is how strongly the line works: 0 is flat, 1.00 is the line as drawn, 2.00 is double.

---

## 6. MOD (making the sound move)

Here you let the knobs move by themselves: with time, with a wobble, with tilt, or with how hard you play. There are three pages.

| Page | What it is for |
|---|---|
| **ENV** | drawing a "shape" (an envelope) that runs once when you play |
| **LFO** | making a slow wobble that repeats |
| **MATRIX** | the table that says "what" moves "which knob", and "how far" |

The three names are at the lower right. Choose with `Z` / `C` and go in with `Enter`. `ESC` brings you back here.

### 6.1 ENV (multi-point envelopes)

An **envelope** is the way a value moves from the moment you press a key until the sound has died away after you let go. In ORIGENESIS you can draw any shape you like with up to 64 points.

![The ENV page](images/en/mod_env.png)

The left edge of the picture is the moment you press the key. The dotted line `SUS` (the sustain point) is where it waits while you hold the key; let go and it moves on.

| Kind | What it is used for |
|---|---|
| **AMP A** / **AMP B** / **AMP C** | the loudness of A, B and C. Always in use |
| **ENV 1** to **ENV 16** | shapes for you to use freely. You choose them in the MATRIX, in an OP of FM, or under ENV in FILTER |

**The easiest way to begin** is with a template.

1. Go in, and in the top row, **ENVELOPE**, choose the envelope to edit with `Z` / `C`.
2. Each press of `4` (**TEMPL**) brings another shape. `Shift` + `4` goes back to the previous one.

| Template | Shape | What it is good for |
|---|---|---|
| **ADSR** | rises, drops a little, holds, fades | anything |
| **PERC** | sounds at once and dies away | percussion, plucked sounds |
| **SWELL** | grows slowly | pads |
| **GATE** | the same loudness for as long as you hold the key | organs |
| **RANDOM** | a haphazard shape | sound effects |
| **CONSTANT** | the same value all the time |  |

**Editing the points**

Choose a point with `5` / `6` (**◀ PT** / **PT ▶**) and change its values in the list on the right. `7` (**+ PT**) adds a point, `8` (**− PT**) deletes one. A new point goes halfway between the chosen point and the next. Add one at the last point and the shape grows longer. The first point cannot be deleted.

| Row | What it does |
|---|---|
| **TIME** | the time from the previous point to this one |
| **VALUE** | how high this point is |
| **CURVE** / **SLOPE** | how the line bends. With **SLOPE** you set the bend in the row below. **STEP** makes a stair. **QUAD** is a smooth curve |
| **GROUP** | which of A, D, S and R below stretches or shortens this point |
| **VEL TIME** / **VEL LEVEL** | when you play hard: shortens the time / changes the height |
| **SUSTAIN** | the point where it waits while you hold the key. When OFF, it runs to the end without waiting |
| **LOOP** | repeats what lies between **LOOP S** and **LOOP E**: **HELD** while you hold the key, **ALWAYS** all the time |
| **UNIT** | the unit of time: **MS** is milliseconds, **BEATS** is beats of the tempo |
| **A** / **D** / **S** / **R** | stretch or shorten all at once: the start / the drop / the held level / the fade. They work on **every envelope of the patch** |

The last four are the same as **ALL ATTACK** and so on in the AMP page. When you want the whole patch to rise a little more slowly, this is quicker than editing points.

### 6.2 LFO

An **LFO** makes a slow wobble. On the pitch it is vibrato, on the volume tremolo, on the CUTOFF of a FILTER "wow-wow". There are four of them.

![The LFO page](images/en/mod_lfo.png)

| Row | What it does | Default |
|---|---|---|
| (the top row) | which LFO to edit. `Z` / `C` for LFO 1–4 | LFO 1 |
| **WAVE** (`4`) | the shape of the wobble: SINE, TRI, SAW, SQUARE, S&H (random steps), SMOOTH (random but smooth) or USER (your own waveform) | SINE |
| **RATE** (`5`) | the speed, 0.01 to 50 Hz. At 1 Hz it goes there and back once a second | 2.0 Hz |
| **SYNC** (`6`) / **BEATS** | follow the tempo / how many beats there and back takes (1/16 to 64) | OFF |
| **PHASE** (`7`) | where in the wobble it starts | 0 % |
| **RESTART** | starts the wobble afresh with every note | OFF |
| **FADE IN** (`8`) | how long the wobble takes to grow after you play (0 to 10 seconds) | 0 ms |
| **POLY** | when ON, every note wobbles on its own. When OFF, they all wobble together | OFF |

An LFO on its own moves nothing. Connect it to something in the **MATRIX**.

### 6.3 MATRIX

![The MATRIX page](images/en/mod_matrix.png)

Each row is one connection, and there are 16 rows. Read from left to right, one says: "**LFO 1** moves **POSITION of A** by **+0.44**".

| Column | Meaning |
|---|---|
| **SOURCE** (`4` **SRC**) | what does the moving |
| **DESTINATION** (`5` **DEST**) | the knob that gets moved |
| **AMOUNT** (`6` **AMT**) | how far it is moved, −1.00 to +1.00. Minus is the other way round |
| **VIA** (`7`) | lets a second thing control the amount. For example, the wobble of an LFO works only when you push up MOD WH (the modulation wheel) |

- `Enter` goes to the next column, and `Z` / `C` choose. `Shift` + `Z` / `C` moves 8 at a time through the destinations, and by 0.1 for the amount.
- As soon as a row has both a source and a destination, the amount becomes +0.50 by itself. Adjust it from there.
- `8` (**CLEAR**) clears the row.

**Example: adding vibrato**

1. In an empty row, set SRC to **LFO 1** and DEST to **PITCH**.
2. Set AMT to about **+0.01** (at +1.00, PITCH moves by as much as 2 octaves).
3. On the LFO page, set the RATE of LFO 1 to 5.5 Hz.

#### What does the moving (SOURCE)

| Name | What it is |
|---|---|
| **ENV 1** to **ENV 16** | envelopes |
| **LFO 1** to **LFO 4** | wobbles |
| **VELO** | how hard you play |
| **NOTE** | how high you play: higher keys give more |
| **RANDOM** | a random value that changes with every note |
| **AFTER** | aftertouch (pressing a key further down; from a MIDI keyboard) |
| **MOD WH** | the modulation wheel (from a MIDI keyboard) |
| **BEND** | pitch bend |
| **CC** | a MIDI knob. Choose its number with `Shift` + `Z` / `C` |
| **SUSTAIN** | the pedal, or `Space` |
| **TILT X** / **TILT Y** | left–right / forward–back tilt. On a device without the sensor, the position of the PAD point |
| **SHAKE** | how hard you shake the device (with a tilt sensor) |
| **CAM BRT** / **CAM HUE** / **CAM MOV** | the brightness / colour / movement the camera sees (with a camera) |
| **MIC** | how loud the microphone is |

On a device without the sensor or the camera, rows that use them move nothing, but the patch still sounds.

#### What gets moved (DESTINATION)

| Group | What is in it |
|---|---|
| **PITCH** | the pitch of everything |
| **LEVEL**, **PAN**, **PITCH** and **FINE** of **A** / **B** / **C** | the volume, left–right position and pitch of each channel |
| The knobs of the mode | up to 9 for each channel, depending on the mode |
| The knobs of **S1** / **S2** | the 4 main knobs of SLOT 1 / 2 |
| **LEVEL** / **PAN** | the volume / left–right position of the whole patch |
| **GLITCH** | how likely GLITCH is to strike |
| The knobs of the FX | up to 4 for each effect |
| **LFO1 RATE** to **LFO4 RATE** | the speed of the LFOs |

The knobs of the FX can be moved only by things shared by all notes (an LFO with POLY OFF, tilt, wheels, CC, microphone, camera and so on). Things that belong to a single note, such as ENV and VELO, cannot be connected to them.

**A shortcut**: choose a knob on the A, B, C or FX screen and press `fn` + `R` to connect it to left–right tilt (TILT X), or `fn` + `Y` for forward–back tilt (TILT Y). It works for the PAD as well.

---

## 7. PERF (performing)

Six tools that help you perform. Their names are at the lower right. Choose with `Z` / `C`, go in with `Enter`, come back with `ESC`.

| Page | What it does | Key for using it at once |
|---|---|---|
| **ARP** | plays the notes of a chord one by one, over and over | `5` on PLAY |
| **STEP** | a row of squares decides which note sounds in which rhythm | (used together with ARP) |
| **GLITCH** | breaks up the sound on purpose | `8` on PLAY |
| **KEY** | no wrong notes, and chords with one finger | `fn` + `K`, `fn` + `L` |
| **TAPE** | the sound sinks and stops, like a tape being stopped | `fn` + `T` |
| **LOOP** | records your playing and repeats it while you add more | `fn` + `Q` / `W` / `E` |

Only **KEY** is saved with the patch. The others are settings of the device and stay as they are when you change patches.

### 7.1 ARP

![The ARP page](images/en/perf_arp.png)

The picture shows the order in which the notes of your chord will sound. Switch it on and off with `5` on the PLAY screen.

| Row | What it does |
|---|---|
| **PATTERN** (`4`) | the order: **UP** (from low to high), **DOWN** (from high to low), **UPDOWN** (up, then down), **RANDOM**, **ORDER** (as you pressed them), **STEP** (the pattern you make in the next section) |
| **TEMPO** | the speed (40–300). You can also press `Enter` on the beat to set it |
| **RATE** (`5`) | how fast the notes follow: 1/4, 1/8, 1/16 or 1/32. `T` is for triplets |
| **OCTAVE** (`6`) | how many octaves it covers (1–4) |
| **GATE** (`7`) | how long each note is (10–200 %). Short is crisp; over 100 % the notes overlap |
| **SWING** | shifts the off-beats for a bouncing feel (−50 to +50) |
| **LATCH** (`8`) | goes on after you let go |
| **GLITCH** | upsets the pattern now and then: **RATCHET** (repeats quickly), **OCTAVE** (jumps), **REVERSE** (turns back), **REST** (skips), **RANDOM**. How often is set on the GLITCH page |
| **LATCH MODE** | what happens when you play on during LATCH. **ADD** adds to the chord (press the same key again to take the note out). **CHORD** changes to the new chord |
| **CLK SYNC** | follow the tempo of other equipment ([14.4](#144-keeping-the-same-tempo)) |
| **OCT/TRN** | when you shift the pitch with `N` `M` `V` `B`: **INPUT** changes it from the next chord you hold, **OUTPUT** changes the pattern that is playing at once |
| **MIDI OUT** | send the pattern to other equipment ([14.3](#143-playing-other-instruments)) |

### 7.2 STEP

Up to 16 squares set the rhythm and the order of the notes. **OCTAVE** and **GATE** of the ARP page are not used by STEP (each square has its own).

![The STEP page](images/en/step_preset.png)

In the picture, the top row shows which squares are ON, the middle the pitch, and the bottom the strength.

> A STEP pattern sounds only when **PATTERN** in ARP is **STEP** and ARP is ON.

When you load a preset, **PATTERN** changes to **STEP** by itself. To make your own pattern, set it to **STEP** on the ARP page first. In neither case does ARP switch ON or OFF.

![The ARP page with PATTERN at STEP](images/en/step_pattern.png)

| Row | What it does |
|---|---|
| **STEP** | choose the square to edit (also with `4` / `5`) |
| **ON** | whether this square sounds or rests (also with `6`, or with `Enter` in the list on the right) |
| **NOTE** | which note of the chord. 1 is the lowest. **REST** is a rest |
| **OCT** | octaves up or down (±2) |
| **VEL** | strength |
| **GATE** | length |
| **TIE** | joins it to the next square to make one long note |
| **PROB** | how likely it is to sound. At 50 %, about 1 time in 2 |
| **PRST** | a preset (a ready-made pattern). Choose with `Z` / `C` and load it with `Enter` |
| **SLOT** | where your own pattern is kept (STEP 1–8). Changes are kept automatically |
| **LENGTH** | how many squares are used (1–16) |
| **WRAP** | when the number is higher than the notes you hold: **REST** is silent, **WRAP** starts counting again from 1, **OCTAVE** does the same but 1 octave higher |

`7` (**RAND**) makes a random pattern, `8` (**CLEAR**, press twice) clears everything. If you load a preset over a pattern of your own, you are asked first whether to replace it; press again to do so. To keep yours, change **SLOT** first.

**The presets**

| Group | Names (number of squares) |
|---|---|
| Basslines | Octave Pump (16), Acid Slide (16), Synco Funk (16), Sub Pulse (8) |
| Arpeggios | Classic Up (8), Rolling Wave (16), Synthwave 16 (16), Shimmer Cascade (16) |
| Chords (chord rhythms) | House Chords (16), Trance Gate (16), Offbeat Skank (8), Broken Beat (16) |
| Poly / ambient (odd meters, quiet music) | Poly 5 (5), Poly 7 (7), Euclid 12 (12), Drift Ambient (16) |

### 7.3 GLITCH

![The GLITCH page](images/en/perf_glitch.png)

Breaks up the sound while you hold `8` on PLAY.

| Row | What it does | Default |
|---|---|---|
| **TYPE** (`4`) | the way it breaks up: **STUTTER** (repeats one spot), **REVERSE** (plays backwards), **GATE** (chops), **TAPE STOP** (almost stops), **RANDOM** (mixes STUTTER, REVERSE and GATE), **OFF** | RANDOM |
| **AMOUNT** (`5`) | how strong | 50 % |
| **RATE** | how often it decides whether to strike | 1/16 |
| **LENGTH** | how long each one lasts | 1/16 |
| **CHAOS** (`6`) | throws the knobs of the sound off for a moment. **RATIO**: the pitch ratio; **TIMBRE**: the tone as well; **WILD**: even the kind of wave | RATIO |
| **POSITION** (`7`) | **POST** is after the reverb (the reverb breaks up too). **PRE** is before the echo (the reverb stays whole) | POST |
| **PROB** | how likely it is to strike when ALWAYS is on | 25 % |
| **HOLD %** | how likely it is to strike while you hold `8` | 100 % |
| **ALWAYS** (`8`) | it can strike at any time, without pressing a key | OFF |
| **KEY** | makes `8` on PLAY work as **HOLD** (while held) or **TOGGLE** (on and off with each press) | HOLD |

"Values that jump", below the picture, lists the knobs that CHAOS throws off. Some modes, such as GRAND, are not moved by CHAOS.

### 7.4 KEY (scales and chords)

![The KEY page](images/en/perf_key.png)

#### Scale lock (SCALE LOCK)

`fn` + `K` turns it on and off from any screen.

| SCALE LOCK (`4`) | What it does |
|---|---|
| **OFF** | a normal keyboard |
| **SNAP** | a note outside the scale is moved to the nearest note in it |
| **MAP** | only the notes of the scale are laid out on the keys, in order. Whatever you press fits |

| Row | What it does |
|---|---|
| **ROWS** | for MAP, what the upper row (`Q` to `P`) plays. **CONTINUE** goes on from the lower row, **OCTAVE** is the lower row 1 octave higher |
| **ROOT** (`5`) | the note the scale starts from (C to B) |
| **CATEGORY** / **SCALE** (`6`) | the kind of scale (see the table below) |

The picture shows which note each key plays now. The orange keys are the ROOT.

| CATEGORY | SCALE |
|---|---|
| Chromatic | Chromatic (all 12 notes) |
| Classical | Major, Natural Minor, Dorian, Phrygian, Lydian, Mixolydian, Locrian, Harmonic Minor, Melodic Minor, Harmonic Major, Neapolitan Major, Lydian Augmented, Lydian Dominant |
| Symmetrical | Whole Tone, Diminished (W-H), Diminished (H-W), Augmented, Messiaen Mode 3, Messiaen Mode 6 |
| Pentatonic | Major Pentatonic, Minor Pentatonic, Blues, Egyptian (Sus), Major b6 Pent., Pentatonic b5, Major Blues |
| Japan | Hirajoshi, In Sen, Iwato, Kumoi, Yo Scale, Ryukyu (Okinawa), In |
| China | Shang Mode, Jue Mode, Zhi Mode |
| India | Bhairav, Todi, Ahir Bhairav, Marva, Purvi, Charukeshi |
| Middle East | Hijaz, Double Harmonic, Nikriz, Persian |
| Europe | Hungarian Minor, Neapolitan Minor, Romanian Minor, Hungarian Major, Spanish 8-Tone, Enigmatic |
| Jazz | Altered (Super Locrian), Bebop Dominant, Bebop Major |
| Other | Prometheus |
| Indonesia | Pelog (approx.) |

If in doubt, take **Major** for bright music, **Natural Minor** for dark music, **Minor Pentatonic** when anything you play should fit, and **Ryukyu** for the sound of Okinawa.

#### One-finger chords (CHORD)

`fn` + `L` turns it on and off from any screen. One key plays a whole chord.

| CHORD (`7`) | What it does |
|---|---|
| **OFF** | 1 key, 1 note |
| **DIATONIC** | chords that belong to the present scale. Whatever key you play, it suits the music |
| **FIXED** | every key plays the kind of chord chosen in **TYPE** |
| **MEMORY** | a chord you have taught it yourself |

| Row | What it does |
|---|---|
| **NOTES** | the number of notes for DIATONIC: 3 (TRIAD), 4 (7TH) or 5 (9TH) |
| **TYPE** | the kind of chord for FIXED: MAJ, MIN, 7, MAJ7, MIN7, SUS2, SUS4, POWER, ADD9, DIM or AUG |
| **VOICING** | how the notes are spread. **CLOSE** keeps them together; **OPEN**, **DROP2** and **SPREAD** spread them out |
| **V.LEAD** | moves to the next chord by the nearest notes, for a smooth connection |
| **STRUM** / **STRUM DIR** | plays the notes one after another like a guitar: the time between them (0–100 ms) / the direction |

**Teaching it a chord**: press `8` (**LEARN**), play 2 to 8 notes and let go of them all. That chord goes into **MEMORY**. `ESC` cancels.

When a chord has more notes than can sound at once, the top notes are left out.

**Worth trying**: set **DIATONIC**, turn ARP ON, and one finger plays the accompaniment.

### 7.5 TAPE (tape stop)

![The TAPE page](images/en/perf_tape.png)

While you hold `fn` + `T`, every sound slows down, sinks and stops, like a tape or a record being stopped. Let go and it comes back.

| Row | What it does | Default |
|---|---|---|
| **MODE** (`4`) | **STOP** stops slowly, **BRAKE** suddenly. **SPINBACK** first turns back, like a record spun by hand, and then stops | STOP |
| **STOP TIME** (`5`) | how long it takes to stop (50–4000 ms). BRAKE takes 1/4 of this | 1.00 s |
| **START TIME** (`6`) | how long it takes to come back. At 0 it is back at once | 500 ms |
| **CURVE** (`7`) | how the stop bends | 0 % |
| **KEY** | makes `fn` + `T` work as **HOLD** or **TOGGLE** | HOLD |
| **TILT** | stop by tilting the device, or with the PAD. Choose the direction | OFF |

You can also try it with `8` (**TAPE**).

### 7.6 LOOP (the looper)

Records your playing and repeats it, while you add more on top.

![The LOOP page](images/en/perf_loop.png)

**Keys that work on every screen**

| Keys | What they do |
|---|---|
| `fn` + `Q` | start recording. While it plays: add a new layer. Press again to stop adding |
| `fn` + `E` | stop / play. Press it during a recording and that recording is thrown away |
| `fn` + `W` | take away the last layer. Again: bring it back. Hold for 1 second to clear everything |

**Step by step**

1. Press `fn` + `Q`. Nothing is recorded yet: it begins when you begin to play (if ARP is running, at the next bar).
2. When the length you have set is reached (2 bars to begin with), it changes to playing by itself.
3. Press `fn` + `Q` again and play another layer on top. `fn` + `Q` also stops adding.
4. If you like it, press `8` (**SAVE**) on the LOOP page. It is kept as a WAV in the `Samples` folder.

| Row | What it does | Default |
|---|---|---|
| **SOURCE** | what is recorded: **SYNTH**, **MIC** or **SYNTH+MIC** | SYNTH |
| **LENGTH** | 1, 2, 4 or 8 bars, or **FREE** (you decide when it ends) | 2 BARS |
| **TEMPO** | the speed. The same as the tempo of the device |  |
| **QUANTIZE** | puts the start and the end on the **BEAT** or the **BAR** | BEAT |
| **COUNT-IN** | counts 1 bar before recording | OFF |
| **CLICK** / **CLICK LEVEL** | a metronome. **REC** clicks only while recording, **ON** always / how loud it is | OFF / 50 % |
| **FEEDBACK** | how much of the earlier layers is kept each time you add one. At 80 % they fade little by little | 100 % |
| **LEVEL** / **MUTE** | the volume of the loop / silence it | 100 % / OFF |
| **MIC GAIN** | how loud the microphone is |  |

Press `fn` + `Q` during the first recording, and it goes straight on to adding layers when the recording is done (the screen shows `REC→DUB`). When LENGTH is **FREE**, the recording ends where you press `fn` + `Q` again.

A loop can be up to 30 seconds long. A loop you have not saved is gone when you quit ORIGENESIS. COUNT-IN does not work while ARP is ON or while you follow the tempo of other equipment.

---

## 8. FX (the finishing touches)

These effects are added to everything, after the three channels are mixed.

![The FX screen](images/en/fx_pads.png)

Choose with `F` `X` `Z` `C` and go in with `Enter`. The bright ones are working now. `F1` to `F7` at their upper right means that `fn` + `1` to `7` takes them out.

| Button | What it does |
|---|---|
| `4` **BYPASS** | take the chosen effect out for now / put it back |
| `5` **EDIT** | go in (the same as `Enter`) |
| `6` **DRY** | takes all the effects out while you hold it, so that you can compare with the plain sound |

**An effect with MIX at 0 % does nothing.** To use it, turn MIX up first. BYPASS is only for the moment and is not saved in the patch.

### 8.1 The order of the effects

DRIVE → CRUSH → CHORUS → TAPE → M.COMB → DELAY → REVERB → LIMIT

You cannot change the order. GLITCH comes before DELAY or after REVERB, depending on its setting.

### 8.2 The seven effects

![Inside an effect](images/en/fx_unit.png)

| Effect | In a few words | Knobs |
|---|---|---|
| **DRIVE** | distorts: fatter and rougher | **DRIVE** strength / **TONE** brightness |
| **CRUSH** | a coarse sound, like an old game console | **BITS** steps of loudness (fewer is coarser) / **DOWNSAMPLE** steps of time (more is coarser) |
| **CHORUS** | layers slightly shifted copies for width | **RATE** speed of the wobble / **DEPTH** depth / **DELAY** how far they are shifted |
| **TAPE** | as if recorded on an old tape | **WOW** slow wavering / **FLUTTER** fast wavering / **TONE** brightness / **SATURATION** distortion / **HISS** noise / **AGE** how old it is |
| **M.COMB** | many resonances at once, like a cave of metal | **COUNT** number of resonances / **FREQ** pitch / **SPREAD** how far the pitches spread / **FEEDBACK** length / **DAMPING** how fast the highs fade |
| **DELAY** | echoes | **TIME** the gap between them / **SYNC** follow the tempo / **FEEDBACK** how many times they repeat / **PINGPONG** left and right in turn / **TONE** brightness |
| **REVERB** | the reverb of a room or a hall | **SIZE** size / **DAMPING** how fast the highs fade / **PREDELAY** time before the reverb begins / **WIDTH** width from left to right |

They all have **MIX** (how much of the effect you hear) and **STATE** (ON / BYPASS). Turn **SYNC** of DELAY ON, and TIME becomes a note length (`1/8`, `1/8T` = triplet, `1/8D` = dotted).

**Starting points**

| What you want | Settings |
|---|---|
| A natural space | SIZE 60 % and MIX 20–30 % in REVERB |
| A sound far away | SIZE 85 %, PREDELAY 0 ms and MIX 50 % in REVERB |
| Echoes that fit the music | SYNC ON, TIME 1/8D, FEEDBACK 0.40 and MIX 25 % in DELAY |

### 8.3 LIMIT (keeping the sound clean)

![The LIMIT screen](images/en/fx_limit.png)

This turns the sound down by itself when it is too loud. It is always at work and cannot be taken out. It leaves the shape of the wave alone and lowers only the volume, so the sound is not distorted.

| Shown | Meaning |
|---|---|
| **GR NOW** | how much it is turning down now |
| **PEAK 3 s** | the loudest moment of the last 3 seconds |
| **HOLD PEAK** | the loudest moment so far. `4` (**RESET**) clears it |

If GR keeps moving beyond −3 dB, the sound is too loud. Lower the **LEVEL** of the channels and it clears up.

---

## 9. Pictures (IMG)

In ORIGENESIS, pictures can be raw material for sound. On the IMG screen you load a picture and adjust its light and its crop, much as in a photo app. This adjusting is called **developing**.

Pictures are used in these places.

| Where | What the picture does |
|---|---|
| [IMAGE SYNTH](#414-image-synth-pictures-into-sound) | it is read from left to right, and its bright parts sound |
| [IMG FLT](#5-slot-shaping-the-sound) (SLOT) | it lets through only the sounds where it is bright |
| [WAVES](#116-waves-a-shelf-for-waveforms-you-draw) | one line of it is used as the shape of a wave |

You do not need a camera: the supplied pictures, or ones you bring in yourself, work just as well.

### 9.1 Image slots

![The IMG screen](images/en/img_list.png)

One patch holds up to 4 pictures (**image:1** to **image:4**). Choose a slot with the arrow keys. On the right you see where it is used (**USED BY**).

| Button | What it does |
|---|---|
| `4` **CAMERA** | take a photo. **Appears only on devices with a camera** |
| `5` **FILE** | choose a picture from the `Images` folder. `Enter` on an empty slot does the same |
| `6` **COPY** | copy into a free slot, for when you want the same photo developed in another way |
| `7` **DEVELOP** | develop it. `Enter` on a slot with a picture does the same |
| `8` **CLEAR** | empty the slot (press twice). The file is not deleted |

![Choosing a picture](images/en/img_files.png)

You can use PNG, JPEG and BMP. [Bringing in your own material](#12-bringing-in-your-own-material) tells you how to get them in.

### 9.2 Developing a picture

![The developing screen](images/en/img_basic.png)

The original file does not change. The settings are saved in the patch, and you hear the result at once.

| Keys | What they do |
|---|---|
| `4` / `5` | previous / next panel |
| `F` / `X` | choose a row |
| `Z` / `C` | change the value; with `Shift`, in steps 10 times as large |
| `DEL` | put that row back to its default |
| `6` **BEFORE** | while you hold it, you see the picture as it was |
| `7` **PRESET** | choose ready-made settings |
| `8` **RESET** | put this panel back to its defaults (press twice) |
| `ESC` | to the names of the panels. Again: to the screen with the slots |

#### Tips for good sound

IMAGE SYNTH and IMG FLT look at **brightness**. Black is silent.

| What you want | How to develop |
|---|---|
| Too much sound, just a rush of noise | lower **EXPOSURE**, raise **CONTRAST**, lower **BLACKS** |
| Too little sound, or too quiet | raise **EXPOSURE** or **SHADOWS** |
| Less fine rustling | raise **BLUR** in **CROP** |
| Lines with a clear pitch | raise **SHARPEN** in **DETAIL** and try **DIRECTION** at **VERT** or **HORIZ** |
| Play it backwards | **FLIP H** in **CROP** |
| Swap high and low | **FLIP V** in **CROP** |
| Use only the part you like | **LEFT**, **RIGHT**, **TOP** and **BOTTOM** in **CROP** |

#### BASIC (light and colour)

| Row | What it does |
|---|---|
| **TEMP** / **TINT** | makes the colours warmer or cooler / greener or more magenta |
| **EXPOSURE** | the brightness of the whole picture (−5 to +5) |
| **CONTRAST** | the difference between light and dark |
| **HIGHLIGHT** / **SHADOWS** | the brightness of the light parts only / the dark parts only |
| **WHITES** / **BLACKS** | the very brightest / the very darkest parts |
| **TEXTURE** / **CLARITY** | fine patterns / how crisp shapes are |
| **DEHAZE** | clears away haze |
| **VIBRANCE** / **SATURATION** | how vivid the colours are: only the dull ones / all of them |

#### CURVE (the brightness curve)

![The CURVE panel](images/en/img_curve.png)

Left to right is the brightness before, up and down the brightness after. Raise the line and the picture gets brighter.

Choose a point with `4` / `5`, add one with `6` (**+ PT**), delete one with `7` (**− PT**) (up to 16). Move it up and down with `F` / `X`, left and right with `Z` / `C`. `DEL` puts it back on the straight line.

> On this panel, `4` / `5` choose points. To go to another panel, press `ESC` and then choose with `Z` / `C`.

#### DETAIL (fine detail)

![The DETAIL panel](images/en/img_detail.png)

| Row | What it does |
|---|---|
| **SHARPEN** | how strongly outlines are sharpened |
| **RADIUS** / **DETAIL** / **MASKING** | how thick the outlines are / how much it works on fine detail / how far it is limited to outlines |
| **DIRECTION** | **BOTH** works in both directions, **HORIZ** only across, **VERT** only up and down |
| **NOISE LUMA** / **NOISE COLOR** | reduces graininess in brightness / in colour |

#### FX (dark edges and film grain)

![The FX panel](images/en/img_fx.png)

| Row | What it does |
|---|---|
| **VIGNETTE** | darkens or brightens the four corners |
| **MIDPOINT** / **FEATHER** | where it begins / how soft the border is |
| **GRAIN** / **GRAIN SIZE** / **ROUGHNESS** | how strong the film-like grain is / how large / how rough |

#### CROP (cropping, flipping, blurring)

![The CROP panel](images/en/img_crop.png)

| Row | What it does |
|---|---|
| **LEFT** / **RIGHT** / **TOP** / **BOTTOM** | how much is cut off on each of the four sides |
| **FLIP H** / **FLIP V** | flip left and right / top and bottom |
| **BLUR** / **BLUR DIR** | how strong the blur is / its direction |

#### Presets

`7` (**PRESET**) opens a list. There are 6 to begin with: Monochrome, High Contrast, Low Key, High Key, Soft and Gritty Film. Choosing one replaces all the developing settings. The top row saves your present settings as a preset of your own.

### 9.3 The camera (only on devices that have one)

1. Choose a slot and press `4` (**CAMERA**).
2. Watch the screen and take the photo with `4` (**SHOOT**) or `Enter`. `5` (**TIMER**) takes it after 3 seconds.
3. Look at the photo, then choose one of these.

| Button | What it does |
|---|---|
| `4` **USE** | put it into the slot |
| `5` **DEVELOP** | put it into the slot and go straight on to developing |
| `6` **RETAKE** | throw it away and take another |

Photos are kept in the `Camera` folder inside `Images`, with names like `CAM_001.jpg`.

The brightness, colour and movement the camera sees can move knobs too. Use [CAM BRT, CAM HUE and CAM MOV](#63-matrix) in the MATRIX.

---

## 10. Samples (SMP)

This screen is for files of recorded sound. The list on the left has five pages. Choose with `F` / `X`, go in with `Enter`, come back with `ESC`.

| Page | What it does |
|---|---|
| **FILES** | listen to files, rename them, delete them |
| **REC** | record |
| **EDIT** | eight kinds of editing: trim, even out the volume and so on |
| **TABLE** | make a table for WAVETABLE from a recording |
| **MISSING** | find material that is missing, and put it right |

### 10.1 FILES

![The FILES page](images/en/smp_files.png)

| Keys | What they do |
|---|---|
| `F` / `X` | choose a file; with `Shift`, a page at a time |
| `Space` / `Enter` | listen / stop. On a folder, `Enter` opens it |
| `Z` | up to the folder above |
| `4` **FOLDER** | change the place: Samples → Tapes → Tables |
| `5` **SORT** | the order: by name → newest first → longest first |
| `6` **NAME** | rename the file. The name inside patches that use it is corrected too |
| `7` **DEL** | delete it (you are asked first). **This cannot be undone** |
| `8` **EDIT** | open it on the EDIT page |

A yellow ● with a number tells you how many patches use the file. A padlock marks files that came with ORIGENESIS; they cannot be renamed or deleted.

### 10.2 REC (recording)

![The REC page](images/en/smp_rec.png)

1. Choose what to record with **SOURCE** (`6`). **MIC** is the microphone, **RESAMPLE** the very sound that ORIGENESIS is making.
2. Choose how it begins with **START** (`7`).
3. Start with `4` (**REC**) or `Enter`, stop with `5` (**STOP**).
4. Listen to the result with `Space` and save it with `Enter`. If you do not want it, press `DEL`.

| START | How it begins |
|---|---|
| **MANUAL** | as soon as you press REC |
| **THRESHOLD** (with MIC) | when the sound gets louder than **THRESHOLD**, so there is no silence at the start |
| **NOTE** (with RESAMPLE) | when you begin to play |
| **BARS** (with RESAMPLE) | from the next bar, for the number of bars you set (1, 2, 4, 8 or 16) |

A recording can be up to 60 seconds long from the microphone and 30 seconds with RESAMPLE. It is named by itself, like `REC_001` or `RES_001`; `7` (**NAME**) changes the name.

- For recording with the microphone we recommend headphones, or the sound of the speaker gets into it.
- You can play while you record. It goes on even if you move to PLAY.
- If you record again without saving, the earlier recording is gone.

**A shortcut**: press `fn` + `Shift` + `Q` on any screen to start recording. Press it again to stop, and the recording is saved by itself. What is recorded, and how, is as you have set it on this page.

You can play your recordings with [SAMPLER](#411-sampler-playing-recordings) and [GRANULAR](#413-granular-sound-in-grains).

### 10.3 EDIT (editing)

Choose a file in FILES and press `8` (**EDIT**). It opens sounds of up to 60 seconds in mono and 30 seconds in stereo.

![The EDIT page](images/en/smp_edit.png)

The green line is the start (S), the white line the end (E). Editing works on what lies between them. `4` (**S / E**) chooses which one to move, `5` (**ZOOM**) shows it larger.

| PROCESS | What it does |
|---|---|
| **TRIM** | keeps only S to E |
| **NORMALIZE** | brings the loudest moment to a set level |
| **FADE** | lets the start grow and the end fade |
| **REVERSE** | plays it backwards |
| **GAIN** | changes the volume (±24 dB) |
| **PITCH** | changes the pitch (±24 semitones). The length changes too |
| **STRETCH** | changes the length but not the pitch (0.25 to 4 times) |
| **CRUSH** | makes the sound coarse |

**Step by step**

1. In the **PROCESS** row, choose the kind of editing with `Z` / `C`, and set how much in the rows below.
2. Listen to the edited sound with `6` (**LISTEN**). `Space` plays S to E as it is now.
3. If you like it, press `7` (**APPLY**). You can go on with other kinds of editing.
4. Save with `8` (**SAVE**).

It becomes a **new file** with a name like `name_e1.wav`; the original does not change. Press `DEL` twice to drop all the editing and read the original file again.

### 10.4 Making a clean loop

If you want to hold a sound for a long time in SAMPLER, it is easier to work with once you have cut the silence at the start with **TRIM** and evened out the level with **NORMALIZE** in EDIT. Where it repeats is set on the SAMPLER screen.

### 10.5 TABLE (making a wavetable from a recording)

From a recording of a voice or an instrument you can make a table to play in [WAVETABLE](#43-wavetable-gliding-through-waveforms). Open the sound in EDIT first.

![The TABLE page](images/en/smp_table.png)

| Row | What it does |
|---|---|
| **PITCH** (`5`) | the pitch of the recording. **AUTO** finds it for you. If that does not work, choose the name of the note |
| **FRAMES** (`4`) | how many waves go into the table. The more, the finer the changes |
| **RANGE** | the part that is used. Set it with S and E in EDIT |
| **CYCLES** | how many cycles are averaged into one wave. The more, the less noise |
| **ALIGN** | **PHASE** lines up the starts of the waves. You can normally leave it as it is |

Listen with `6` (**LISTEN**) and save with `7` (**SAVE**). It goes into `Tables` under a name like `name_wt`, and you can choose it with **TABLE** in WAVETABLE.

`8` (**1 WAVE**) saves a wave of a single cycle. You can choose it with **WAV** in [WAVES](#116-waves-a-shelf-for-waveforms-you-draw).

It does not work well with sounds that have no clear pitch, such as drums and noise.

### 10.6 MISSING (files that cannot be found)

![The MISSING page](images/en/smp_missing.png)

When a sound or picture that a patch uses has gone, or has been moved, it is listed here.

1. `4` (**FIND**) or `Enter` looks for files of the same name.
2. When one is found, put it right with `5` (**FIX**) or `Enter`. If there is more than one, choose with `Z` / `C`.
3. If other files were moved to the same folder, `6` (**ALL**) puts them all right at once.
4. Then save the patch.

If you are told that files were not found when you load a patch, look at this page first.

---

## 11. Patches (PATCH)

Here you choose, find and save sounds. Along the bottom are four pages: **LIST**, **SAVE**, **CARD** and **WAVES**. `ESC` takes you to their names; choose with `Z` / `C` and go in with `Enter`.

### 11.1 LIST

![The PATCH list](images/en/patch_list.png)

Choose with `F` / `X` and load with `Enter`. While you hold `Space`, you can listen without loading. With `Shift` + `Space` it goes on after you let go; `Space` again stops it.

| Keys | What they do |
|---|---|
| `Z` | to the categories on the left. ★ shows only your favorites |
| `4` **FILTER** | to the filters (see below) |
| `5` **SORT** | by name → newest first → by category |
| `6` **★ FAV** | make it a favorite, or not |
| `7` **MENU** | new, duplicate, delete, random |
| `8` **LOAD** | load it (the same as `Enter`) |
| `DEL` | delete a patch of your own (you are asked first) |

While you look through the list, the patch you are playing stays as it is. If it has unsaved changes, you are asked before another one is loaded.

### 11.2 Finding a patch

**By typing**: just type. It searches names and tags. `F` `Z` `X` `C` are arrows, so for a word that begins with one of them, press `/` (`sym` + `N`) first. While you search, `F` and `X` type letters too: move through the list with `fn` + `F` / `X`. `ESC` ends the search.

![Searching](images/en/patch_search.png)

**By filter**: `4` (**FILTER**) takes you to the filters along the top. Each press of `Enter` changes one, `Shift` + `Enter` goes back.

| Filter | What it lets through |
|---|---|
| **MODE** | the way the sound is made (VA, FM, GRAND …) |
| **POLY** | plays chords / one note at a time |
| **FILES** | uses recordings or pictures / does not |
| **IMU** | uses tilt or the camera |
| **#TAG** | a tag |

If the filters leave nothing, change them back, or set the category to **ALL**.

### 11.3 MENU

![MENU](images/en/patch_menu.png)

| Row | What it does |
|---|---|
| **NEW** | start from an empty patch |
| **DUPLICATE** | copy the chosen patch |
| **DELETE** | delete the chosen patch. The ones that came with ORIGENESIS cannot be deleted |
| **RANDOM** | make a new sound at random. It gets a name like `Rand Pluck #01`, which is also the name it is saved under |
| **PREV RAND** | go back to the random patch before, up to 8 times. It also takes you back to the patch you had before the first random one |

A deleted patch only moves to the `Trash` folder. You can get it back in FILES in the Web Editor.

### 11.4 SAVE

Go to the **SAVE** page, give the patch a name and press `4` (**SAVE**).

![The screen for saving](images/en/save_name.png)

| Row | What it does |
|---|---|
| **NAME** (`8`) | the name, up to 24 characters. `Enter` starts typing, `Enter` confirms |
| **CATEGORY** (`6`) | the kind it is listed under |
| **TAGS** (`7`) | words for searching, up to 8. Each has up to 16 characters: small letters, numbers and `-`. `DEL` deletes one |
| **MODE** | **Overwrite** or **New file** |
| **AUTHOR** | the name of the person who made it. You can set it once and for all in SET |
| **★** | a favorite |

`4` (**SAVE**) saves, `5` (**SAVE AS**) saves under another name. If there is already a patch of that name, you are asked whether to overwrite it: `Enter` overwrites, `ESC` cancels. The patches that came with ORIGENESIS cannot be overwritten; they are saved as a new file by themselves.

With unsaved changes, a `*` appears next to the name on the PLAY screen.

### 11.5 CARD (patch cards)

You can turn a sound into a picture (PNG) and give it to someone. The picture holds the data of the sound and a QR code.

![The CARD page](images/en/card_screen.png)

**Exporting**: load the patch you want to give away and press `4` (**EXPORT**) on the CARD page. The picture goes into the `Cards` folder.

**Importing**: put the picture you have been given into the `Cards` folder, then press `5` (**IMPORT**) and choose it. Loading it does not save it. If you like it, save it on the **SAVE** page.

| Shown | Meaning |
|---|---|
| **QR** says "Fits" | it can also be read from a photo of the QR code on a screen |
| **QR** says "Too large" | there is too much data for a QR code. Share the PNG file itself |
| **FILES** | how many recordings or pictures it needs besides. **They are not in the card** |

- The sure way is to send the PNG file itself. If a social network makes a new picture out of it, the data inside is gone and only the QR code is left.
- A patch whose FILES say "None" sounds the same from the card alone.
- Only when a card cannot be read, a red frame at the lower right tells you why and what to do.
- A card made with a newer version may not open in an older one. In that case, update ORIGENESIS.

### 11.6 WAVES (a shelf for waveforms you draw)

![The WAVES page](images/en/waves.png)

One patch can keep up to 8 waveforms of your own. You can use them as a wave in VA (**USER**), as **USER** in an LFO, in WAVETABLE, as the curve of SHAPER and so on.

| Button | What it does |
|---|---|
| `4` **WAV** | from a WAV in `Samples` or `Tables`. The first 2048 samples become one wave |
| `5` **IMAGE** | makes a wave from the brightness of one line across a picture of this patch |
| `6` **BUILT-IN** | waves that come with ORIGENESIS: sine, triangle, saw, square, pulse25, soft_clip, fold, organ, bright and vocal |
| `8` **CLEAR** | empty it (press twice) |

`Space` plays the chosen wave. Press `Enter` to go into the list on the right, where you can change **ROW** (which line of the picture).

To draw a wave with a finger or the mouse, use **WAVES** in the [Web Editor](#13-the-web-editor).

> The patches that came with ORIGENESIS use no waveforms of this kind, so all the places are empty at first.

---

## 12. Bringing in your own material

How to use your own recordings and pictures.

### 12.1 Folders

The data of ORIGENESIS is kept in these folders.

| Folder | What goes in | Used by |
|---|---|---|
| `Samples` | recordings (WAV, AIFF) | SAMPLER, GRANULAR, VOCODER, WAVES |
| `Tapes` | recordings for a tape keyboard, one for each note (WAV, AIFF) | TAPE |
| `Tables` | wavetables (WAV only) | WAVETABLE |
| `Images` | pictures (PNG, JPEG, BMP) | IMG |
| `Cards` | patch cards (PNG and others) | PATCH → CARD |
| `Patches` | patches | PATCH |
| `Trash` | deleted patches |  |
| `Backup` | what was put aside when resetting |  |

You can make folders of your own inside them to keep things tidy.

### 12.2 Getting files in

The easiest way is **FILES** in the [Web Editor](#13-the-web-editor): choose files in the browser of a computer or phone and send them.

If you are used to moving files over SSH, you can also copy them straight into the data folder of the device (`ORIGENESIS` in the home folder).

### 12.3 Formats you can use

| Kind | You can use | You cannot use |
|---|---|---|
| Sound | WAV, AIFF (`.wav`, `.aif`, `.aiff`); 8, 16, 24 or 32 bits, or 32-bit float; 8–192 kHz | MP3, FLAC, OGG, AAC, compressed WAV |
| Wavetables | WAV | AIFF |
| Pictures | PNG, JPEG, BMP | HEIC, WebP, GIF |

- Turn MP3 and the like into WAV with audio software on a computer first.
- Of sounds with 3 or more channels, only the first 2 are used.
- If the photos from your phone are HEIC, turn them into JPEG first.

### 12.4 Names and sizes

| Rule | Value |
|---|---|
| Names given on the device | letters, numbers, `_` and `-`, up to 24 characters |
| Folder and name together | up to 127 bytes. A Japanese character takes 3 bytes, so that is about 40 of them |
| Folders inside folders | up to 4 deep |
| Size when sending from the Web Editor | up to 64 MB for a sound, 16 MB for a picture or card |
| Length that EDIT can open | up to 60 seconds in mono, 30 seconds in stereo |
| Limits for one patch | 48 recordings, 4 wavetables, 4 pictures, 8 waveforms of your own |

Files that were given Japanese names on a computer work too.

### 12.5 An app that prepares your material

Commercial sample packs often have very long names, or folders many levels deep. **ORIGENESIS Material Prep**, an app for Windows that tidies up material, makes a copy in a form that ORIGENESIS can use. The original files do not change. You can download the app from the Releases page on GitHub: [https://github.com/oldtokage-collab/ORIGENESIS-synth/releases](https://github.com/oldtokage-collab/ORIGENESIS-synth/releases)

It starts in English. To change that, use **Language / 言語 / 语言 / 語言** at the upper right. The app remembers your choice.

1. Choose the **Material folder** and the **Output folder**. It does not matter if there are files in the output folder already. Nothing is overwritten.
2. Choose where the **audio files** go. Normally that is **Samples**. Pictures always go to **Images**.
3. Press **Preview**. The old and the new names appear side by side in a table. Nothing has been written yet.
4. If you want to change a name, double-click its row and edit it.
5. Press **Export**.
6. Put the **contents** of the new `Samples` or `Images` folder into the folder of the same name on the device. You can use [FILES](#136-files) in the Web Editor for this too.

If the name of the top folder is too long, a shorter one is suggested. If it suits you, press **Use this name**.

**What the app puts right**

| Problem | What it does |
|---|---|
| A name is too long | shortens the middle and keeps the beginning and the end |
| A name has characters that cannot be used | puts `_` in their place |
| Folders are too deep | joins the lower folders into one |
| Two names are the same | adds a number, like `_2` or `_3` |
| AIFF going into `Tables` | converts it to WAV |

**If the output folder already has a folder of the same name**, you choose one of three: **Write under another name**, **Add only what is missing**, or **Cancel**.

MP3, FLAC and damaged files cannot be converted and are skipped. The reason is in the **Reason** column of the table. To keep the table as a file, tick **Also save the list (CSV) in the output folder**.

> When you start the app, "Windows protected your PC" may appear. If you got the app from the Releases page on GitHub, press **More info** and then **Run anyway**.

### 12.6 Naming recordings for TAPE

TAPE lines files up on the keys by the note name at the end of the file name. Examples: `flute_C4.wav`, `flute_G4.wav`. More about this in [4.12 TAPE](#412-tape-the-tape-keyboard).

---

## 13. The Web Editor

From the browser of a computer or phone on the same Wi-Fi, you can shape sounds on a big screen. How to open it, and how to stay safe, is in "[The Web Editor](QuickStart_en.md#12-the-web-editor)" of the Quick Start Guide.

The sound always comes **from the device**. What you change in the browser reaches the device at once.

### 13.1 What you see

![The screen on a computer](images/en/web_pc.png)
The top row has the things you always need.

![The top row](images/en/web_top.png)

| Where | What it does |
|---|---|
| **◀** / **▶** and the name | switch patches. Press the name for a list |
| **SAVE** | save |
| **+ NEW** | start from an empty patch |
| **RAND** and the arrow to its right | make a sound at random / go back one step (also to the patch from before you began) |
| **♩120** | the tempo. Press it to type a number or to tap along with the beat (TAP) |
| **VOICE** / **CPU** | notes sounding now / how busy the device is |
| The two menus on the right | the colours of the screen, and the language. They apply only to this browser |

On a phone, the keyboard button to the right of the name brings up piano keys at the bottom. NEW and RAND are in **PATCHES**.

There are six tabs.

| Tab | What you can do |
|---|---|
| **PANEL** (**KNOBS** on a phone) | change the sound with knobs |
| **WAVES** | draw waveforms, make wavetables, edit recordings |
| **ENV** | draw the shape of a sound (its envelope) |
| **PAINT** | paint a picture and hear it, develop pictures |
| **FILES** | move recordings, pictures and cards in and out |
| **PATCHES** | find patches and tidy them up |

### 13.2 PANEL

From top to bottom come the three channels, the connections, the performing tools and the FX.

![A channel's card](images/en/web_channel.png)

**Turning the knobs**

| What you do | What happens |
|---|---|
| Drag up or down | the value changes |
| With `Shift` held (on a phone, with **FINE** ON) | it changes in fine steps |
| Double-click (double-tap) | back to the default |
| Click the number | type the number yourself |

You see only the knobs you need most. Press **…** at the upper right for all the knobs of that card.

Press the letter of a channel (**A**) to use that channel, or not. **MUTE** silences it for the moment. **RAND** and **COPY** are the same as [RANDOM](#36-random) and [COPY TO](#37-copying-a-channel) on the device.

![SLOT and AMP](images/en/web_slots.png)

The ⇄ between SLOT 1 and SLOT 2 swaps them.

**KEY / VEL SPLIT**

![The SPLIT card](images/en/web_split.png)

This is the range in which each channel sounds. Drag the ends of a strip to change it. **KEY** is the range of keys, **VEL** the range of playing strength. **2-WAY C4** splits the keyboard in 2 at C4, **3-WAY XF** in 3 with blended borders. **ALL** goes back to the full range.

**MOD**

![The MOD card](images/en/web_mod.png)

These are the [MATRIX](#63-matrix) and the [LFO](#62-lfo). **+ ROUTE** adds a connection. Drag a bar to change its amount. **VOICES** is how many notes can sound at once, **MONO** is what happens between notes when VOICES is 1, and **GAIN** is the volume of the whole patch. These three are the same as [VOICES, MONO and GAIN](#38-voices-mono-and-gain-the-whole-patch) on the device.

**PERF** and **FX**

![The PERF card](images/en/web_perf.png)

They are the same as the six pages of [PERF](#7-perf-performing). ARP and the others that are settings of the device are saved as soon as you change them.

![The FX card](images/en/web_fx.png)

The circle at the upper right of a card takes the effect out or puts it back. **DRY** takes all the effects out; press it again to bring them back.

**The lyrics of VOICE** go into the card of the channel. Type them in English and press **TO ROMAJI**, and you can correct how they are read. More about this in [4.9 VOICE](#49-voice-a-singing-voice).

### 13.3 WAVES

![The WAVES tab](images/en/web_waves.png)

The three buttons at the top choose what you want to do.

| Button | What it does |
|---|---|
| **USER WAVES 1–8** | draw waveforms |
| **TABLE / WAVE MAKER** | make a wavetable, or a wave of a single cycle, from a recording. The same as [TABLE](#105-table-making-a-wavetable-from-a-recording) on the device |
| **SAMPLE EDIT** | edit recordings. The same as [EDIT](#103-edit-editing) on the device |

**Drawing a wave**

1. Choose where to draw from the 8 places at the top.
2. Trace over the big picture with **Pen**. **Line** draws straight lines.
3. **PLAY C4** lets you hear it from the device.

| Tool | What it does |
|---|---|
| **Smooth** | rounds off corners. The sound gets softer |
| **Join Ends** | brings the left and right ends to the same height, for less noise at the join |
| **Flip H** / **Flip V** | turns it left to right / upside down |
| **Normalize** | makes it fill the full height |
| **DC** | puts a wave that sits too high or too low back in the middle |
| The **harmonics** bars | drag the bars up and down to build a wave from the strength of its harmonics |
| **Save WAV** | keep it as a file |

If you have nothing yet, it is easiest to choose a **Built-in** wave, press **Apply**, and change it from there.

### 13.4 ENV

![The ENV tab](images/en/web_env.png)

This is the same as [ENV](#61-env-multi-point-envelopes) on the device, but you draw it by hand.

| What you do | What happens |
|---|---|
| Drag a point | it moves |
| Drag the small mark in the middle of a line | the line bends |
| Double-click (double-tap) on a line | a new point |
| Right-click (long-press) a point | the point is deleted |
| **HOLD C4** | plays on the device for as long as you hold it |

**TEMPLATES** at the bottom are the TEMPL of the device.

### 13.5 PAINT

![The PAINT tab](images/en/web_paint.png)

Paint a picture, and the device plays it at once. Height is pitch (higher at the top), left to right is time, brightness is loudness.

**Painting**

| Tool | What it does |
|---|---|
| **Pen** / **Line** | draw lines. A horizontal line is a held note; a line rising to the right is a rising sound |
| **Gradient** | a band that fades out, or in |
| **Noise** | a grainy area, which sounds like wind |
| **Blur** / **Eraser** | blur / erase |
| **Dot** | fill squares of a grid, for making rhythms |

- You set **Size**, **Brightness (level)**, **Strength** and **Softness** on the right.
- Turn **Snap to pitch** ON and your lines line up with the notes.
- **Colour (left / right)**: you hear red on the left and green on the right.
- **New picture** starts from a completely black picture.

Press **Save** to keep your painting as a file. If you have painted on a photo, we suggest saving it under another name so that the original photo stays.

Press **DEVELOP** to do the same as in [developing](#92-developing-a-picture) on the device.

### 13.6 FILES

![The FILES tab](images/en/web_files.png)

This moves files in and out of the device. The buttons at the top choose the folder.

| What you want | How |
|---|---|
| Put files into the device | press **+ Choose Files**, or drag files into the frame |
| Get files out | choose the file and press **Download** |
| Listen | **Play in Browser** (only then does the sound come from the browser) |
| Rename | **Rename**. The name inside patches that use the file is corrected too |
| Use a patch card | put it into **CARDS**. That is all: the device loads it |
| Bring back a deleted patch | choose it in **TRASH** and press **Restore to PATCHES** |

Formats and sizes are listed in [Bringing in your own material](#12-bringing-in-your-own-material). From SCREENSHOTS and BACKUP you can only take files out.

### 13.7 PATCHES

![The PATCHES tab](images/en/web_patches.png)

As in the [list](#111-list) on the device, you can search, filter, load and add a ★. Besides names and tags, it also searches the name of the person who made a patch. You can search in Japanese and other scripts too.

On the right you can change the name, category, author and tags. Press **Save Metadata** to keep the changes. **Download JSON** takes the patch out as a single file.

Patches that came with ORIGENESIS cannot be changed. Make a copy with **Duplicate** first.

### 13.8 Playing from the browser

On a computer, play with the keys at the bottom of the screen or with the computer's keyboard, laid out as on the device (`A` is C4). `N` / `M` change the octave and `Space` holds notes. On a phone, play the keys with your fingers.

The notes travel over Wi-Fi, so they arrive a little late. For performing we recommend the keys of the device or a MIDI keyboard.

---

## 14. MIDI

**MIDI** is a standard for connecting electronic instruments. You can play ORIGENESIS from a MIDI keyboard, or play other instruments from ORIGENESIS.

The settings are in **MIDI** under **SET**.

![The MIDI page](images/en/set_midi.png)

### 14.1 Making the connection

| Connection | What you need | What to do |
|---|---|---|
| **A USB MIDI keyboard** | plug it straight into the USB-A port of the device | just plug it in and play. `MIDI` appears in the top row |
| **A computer or phone (USB)** | a cable from the charging port of the device (USB-C) to the computer | set the USB switch of the device to **Slave**. While it is there, the USB-A port of the device does not work. **Needs extra setup** (see below) |
| **Equipment with DIN sockets (round, 5 pins)** | the **Unit MIDI** by M5Stack, plugged into the Grove port of the device | turn **GROVE DIN** ON |
| **Bluetooth** | a music app on a phone or tablet | turn it ON on the **BLE** screen ([14.5](#145-bluetooth-ble)). **Needs extra setup** (see below) |

**A USB MIDI keyboard and the Unit MIDI work as they are.** Connecting to a computer or phone over USB, and MIDI over Bluetooth, need extra setup on the device. That setup is not part of the v1.0 package (the file you install). Instructions will follow on GitHub.

Set the switch on the side of the Unit MIDI to **BYPASS** for playing ORIGENESIS, or to **SEPARATE** for playing other equipment.

| Row | What it does |
|---|---|
| **IN PORT** | the equipment to listen to. **ALL** is everything (normally leave it there) |
| **CHANNEL** | the channel to listen to. **OMNI** is all of them |
| **CLOCK IN** | the equipment that gives the tempo ([14.4](#144-keeping-the-same-tempo)) |
| **PC MODE** / **PC MORPH** | what to do with the signal that changes sounds (program change) / how long the change from the earlier sound takes |
| **GROVE DIN** | use the Unit MIDI |

When **PC MODE** is **FOLDER**, the number of the signal chooses a patch by its place in the list. With **TABLE**, only the patches you have set for each number in LEARN below are chosen.

**What it understands**: notes, strength, pitch bend, aftertouch (for the whole keyboard), knobs (CC), pedal (CC 64), program change, clock. Aftertouch for single notes (polyphonic) is not used.

### 14.2 Assigning knobs and buttons (LEARN)

The knobs of a MIDI keyboard can turn the knobs of ORIGENESIS.

1. On the A, B, C or FX screen or the like, move the knob you want to control once.
2. Go to **MIDI** in **SET** and press `4` (**LEARN**).
3. Within 10 seconds, turn the knob on the MIDI keyboard.

A row is added below. There can be up to 16. `Z` / `C` change what it controls, `5` (**CLEAR**) deletes it.

Besides knobs, a row can also control one of these "buttons".

| What it controls | What it does |
|---|---|
| **PATCH +** / **PATCH −** / **LOAD PATCH** | next / previous patch / a patch of your choice |
| **ARP**, **LATCH**, **HOLD**, **GLITCH**, **PORTA** | switch them ON / OFF |
| **MUTE A** / **B** / **C** | mute a channel |
| **A** / **B** / **C FREEZE** | **FREEZE** of that channel ON / OFF. [VOCODER](#410-vocoder-a-talking-robot) keeps the mouth as it is now, [GRANULAR](#413-granular-sound-in-grains) stops the place being read |
| **TAPE STOP** | the tape stop |
| **LOOP REC/DUB**, **STOP**, **UNDO**, **CLEAR**, **MUTE**, **CLICK** | the looper |
| **LYRICS RESET** | back to the start of the lyrics |
| **PAD X** / **PAD Y** | in place of tilting |
| **KEY LOCK**, **ROOT**, **SCALE**, **CHORD**, **TYPE** | scale and chords |
| **PANIC** | stop every sound |

On a row for a button, `Enter` changes between **TOGGLE** (on and off with each press) and **MOMENTARY** (only while held). On a row for **LOAD PATCH**, `Enter` lets you choose the patch.

What you set with LEARN is kept in the device, not in the patch. For something that differs from patch to patch, choose **CC** as a source in the MATRIX.

### 14.3 Playing other instruments

Press `7` (**OUT**) for the settings of what is sent.

| Row | What it does |
|---|---|
| **OUT PORT** | where to send it: OFF, ALL or one piece of equipment |
| **OUT CHANNEL** | the channel to send on |
| **OUT NOTES** | **ARP** sends only the pattern of ARP. **ARP + KEYS** also sends the notes you play on the device |
| **OUT PROGRAM** | the number of the sound on the connected instrument (1–128) |
| **CLOCK OUT** | send the tempo |

To send the pattern of ARP, also turn **MIDI OUT** ON on the **ARP** page of **PERF**.

### 14.4 Keeping the same tempo

**Following other equipment**

1. In SET → MIDI, choose the equipment that sends the tempo with **CLOCK IN**.
2. Turn **CLK SYNC** ON in PERF → ARP.

**Leading other equipment**: turn **CLOCK OUT** ON on the OUT screen. When ARP or the looper starts, the other side starts too.

### 14.5 Bluetooth (BLE)

![The BLE screen](images/en/set_ble.png)

Press `8` (**BLE**) and turn **BLE MIDI** ON. Then connect from the "Bluetooth MIDI" setting inside your music app, not from the list of Bluetooth devices of the phone.

- **This is experimental.** The connection may drop after a few minutes, or a few tens of minutes. You can connect again straight away. When it matters, use a cable.
- The device needs extra setup, which is not part of the v1.0 package ([14.1](#141-making-the-connection)). If it is missing, the screen tells you.
- While it is ON, devices nearby can connect. Turn it OFF when you are not using it.
- **BLE LATENCY** sets the delay. **STABLE** is steady, **LOW** has less delay. It takes effect the next time you connect.

---

## 15. Settings (SET)

The list on the left has eight pages. Choose with `F` / `X`, go in with `Enter` or `C`, come back with `ESC`. These settings stay the same when you change patches. Every change is saved at once.

### 15.1 MIDI

See [chapter 14](#14-midi).

### 15.2 KEYBOARD

![The KEYBOARD page](images/en/set_keyboard.png)

| Row | What it does | Default |
|---|---|---|
| **APPLY TO MIDI IN** | makes [scale lock and one-finger chords](#74-key-scales-and-chords) work for a MIDI keyboard too | OFF |
| **CHORD WINDOW** | for the lyrics of VOICE: notes pressed within this time of each other count as one chord, and sing the same syllable (0–150 ms) | 60 ms |
| **BEND RANGE** | how far pitch bend goes | ±2 semitones |
| **PORTAMENTO** | how long the pitch takes to glide from one note to the next | 100 ms |
| **PORTA MODE** | **ALWAYS** always glides. **LEGATO** glides only when you play the next key with the last one still held | ALWAYS |
| **GLITCH KEY** | makes `8` on PLAY work as **HOLD** (while held) or **TOGGLE** (on and off with each press) | HOLD |

### 15.3 IMU/PAD (tilt)

![The IMU/PAD page](images/en/set_pad.png)

**IMU** is the tilt sensor. A device without the sensor uses **PAD** (`alt` + arrows) by itself. Rows in dark letters work only with the sensor.

| Row | What it does | Default |
|---|---|---|
| **SOURCE** | tilt (IMU) or PAD | IMU (PAD without a sensor) |
| **PAD RETURN** | when you let go of the keys, the dot of the PAD stays (**HOLD**) or goes back to the middle (**CENTER**) | HOLD |
| **SENS** | how strongly it works | ×1.0 |
| **DEAD ZONE** | how large the still area in the middle is. Raise it if the sound shakes with your hands | 5 % |
| **CURVE** | **EXP** gives finer control near the middle | LINEAR |
| **SMOOTH** | how smooth the movement is | MID |
| **INVERT X** / **Y** | turn the direction round | OFF |
| **SHAKE** / **SHAKE LEVEL** | what shaking the device does (GLITCH / TAPE) / how hard you have to shake (1–5; 5 is the hardest) | OFF / 3 |
| **CALIBRATE** | take the way you are holding it now as the middle |  |
| **RESET** | put the middle back to where the device is level |  |

### 15.4 AUDIO

![The AUDIO page](images/en/set_audio.png)

| Row | What it does | Default |
|---|---|---|
| **BUFFER** | how much sound is made at a time (64–512). Smaller means less delay, but the sound breaks up more easily. It takes effect **the next time you start** | 256 |
| **MIC** | **AUTO** uses the microphone of your headphones if there is one. **BUILT-IN** is the microphone of the device | AUTO |
| **MIC GAIN** | how loud the microphone is (0–42 dB). Kept separately for the microphone of the headphones and the one in the device | 36 dB (headphones 42 dB) |
| **VOLUME DISPLAY** | how the volume is shown: 0–100 or dB | 0-100 |
| **SPEAKER EQ** | for easier listening on the speaker of the device: cuts the low sounds it cannot play and lifts the higher ones. Headphones are not affected | OFF |
| **CLOCK HOLD** | keeps the device running fast while sound is playing, so that it breaks up less | ON |

If the sound crackles or breaks up, try BUFFER at 512.

### 15.5 LANGUAGE

![The LANGUAGE page](images/en/language.png)

This chooses the language of the screens. There are four: English, 日本語 (Japanese), 简体中文 (Simplified Chinese) and 繁體中文 (Traditional Chinese).

In **AUTHOR** you can enter your own name (up to 24 characters). It goes into the patches and cards you save from now on, as the person who made them. People you give a card to can see it.

### 15.6 DISPLAY

![The DISPLAY page](images/en/set_display.png)

| Row | What it does | Default |
|---|---|---|
| **THEME** | the colours of the screen: **GLOW**, **OFF-WHITE**, **CUD** (colours chosen for people who see colours differently), **HIGH CONTRAST** | GLOW |
| **SCREEN OFF** | how long without a key press before the screen goes dark. The sound goes on | 1m (1 minute) |
| **BIG KNOB** | show a large knob while you change a value | ON |
| **LIZARD** | a small bit of fun appears on the screen when you have not touched a key for a while. You can turn it ON / OFF | ON |

When SCREEN OFF has made the screen dark, any key brings it back. `fn` + `U` / `I` change the brightness.

### 15.7 CAMERA

![The CAMERA page](images/en/set_camera.png)

These settings are for devices with a camera, when what the camera sees moves the sound.

| Row | What it does |
|---|---|
| **CAMERA MOD** | **AUTO** runs the camera only for patches that use it. **OFF** does not use it (you can still take photos) |
| **STATUS** | what it is doing now |
| **CAM BRT** / **HUE** / **MOV** | the brightness / colour / movement now |

A device without a camera says "No camera". Nothing else depends on it.

### 15.8 INFO

![The INFO page](images/en/set_info.png)
Here you see the version number, how busy the device is, the battery, and what is connected.

| Button | What it does |
|---|---|
| `4` **LICENSE** | the licenses of ORIGENESIS and of the software and fonts it uses |
| `5` **WEB** | the [Web Editor](#13-the-web-editor) |
| `8` **RESET** | resetting (see below) |

**The WEB screen**

| Button | What it does |
|---|---|
| **ON/OFF** | use the Web Editor, or not |
| **NEW PIN** | make a new PIN |
| **REVOKE** | forget every browser it remembers |
| **BACK** | back to INFO |

### 15.9 Resetting

![The RESET screen](images/en/set_reset.png)

| Row | What goes back | What stays |
|---|---|---|
| **RESET SETTINGS** | the volume, MIDI, keyboard, screen, PERF and other settings | patches, recordings, photos, ★, AUTHOR, language |
| **FACTORY RESET** | the settings, and the patches and material that came with ORIGENESIS | your own patches, recordings and photos are **not deleted** but moved to the `Backup` folder |

Both ask you twice: the first time press `Enter`, the second time `Y`. `ESC` cancels. During FACTORY RESET the sound stops. Do not switch the device off.

You can get back what was moved from **BACKUP** in **FILES** of the Web Editor.

---

## 16. The factory patches

These are the 64 patches that come with ORIGENESIS, sorted by category. The numbers are those in the list on the device.

- **Left–right** / **Forward–back** is what changes when you tilt the device, or move the dot with the PAD (`alt` + arrows). On a device without a tilt sensor, use the PAD. The patches play perfectly well without either.
- **(mono)** means that the patch plays one note at a time. Good for basses and melodies.
- "Play hard" is about playing on a MIDI keyboard that can feel your touch. The keys of the device always have the same strength.
- The patches that came with ORIGENESIS are never overwritten. Change them as you like, and save the result under another name.


### KEYS (pianos and electric pianos)

| No. and name | Mode | Left–right | Forward–back | How to play it |
|---|---|---|---|---|
| **01 Concert Grand Piano** | GRAND | — | — | Begin with this one. Hold `Space` while you play and the notes ring on. On a MIDI keyboard, play soft and hard |
| **02 Upright Felt Piano** | FM + MODAL | WOW of TAPE in FX | CUTOFF of A | For quiet music. Slowly, and rather softly |
| **03 FM Electric Piano** | FM | speed of the wobble (LFO 1) | OP4 LVL | A bright electric piano. Hold a chord to hear the wobble |
| **04 Velvet Tine EP** | FM | speed of the wobble (LFO 1) | DRIVE of SHAPER | A round electric piano. Play hard and it gets fatter |
| **05 Reed Electric Piano** | VA + FM | speed of the wobble (LFO 1) | SHIFT of FORMANT in A | A slightly distorted electric piano. For low chords |
| **06 Clavi Funk** | VA + MODAL | FEEDBACK of COMB in A | CUTOFF of A | Short notes that drive the rhythm |
| **52 Split Bass & EP** | FM | speed of the wobble (LFO 1) | OP4 LVL of B | A bass up to B3, an electric piano from C4 |
| **55 3-Way Studio Split** | VA + FM | CUTOFF of C | DRIVE of SHAPER in B | A bass on the left, an electric piano in the middle, a melody on the right |

### ORGAN (organs)

| No. and name | Mode | Left–right | Forward–back | How to play it |
|---|---|---|---|---|
| **07 Overdrive Rock Organ** | FM + VA | DRIVE of DRIVE | SHIFT of IMG FLT in A | Hold a chord and move forward and back |
| **08 Jazz Drawbar Organ** | FM + VA | OP4 LVL of A | CUTOFF of A | Longish chords. The modulation wheel changes the speed of the wobble |
| **09 Cathedral Pipe Organ** | ADDITIVE + VA | volume of C | volume of B | Pile up chords from low notes. Forward–back is how much low sound, left–right how much high sound |
| **10 Vintage Combo Organ** | VA + ADDITIVE | shape of the wave in A (OSC1 SHAPE) | SHIFT of FORMANT in A | A small organ from the old days. For short phrases |

### PLUCK (guitars and plucked sounds)

| No. and name | Mode | Left–right | Forward–back | How to play it |
|---|---|---|---|---|
| **11 Steel Acoustic Gtr** | MODAL + VA | SHIFT of IMG FLT in A | brightness of A (BRIGHT) | Play a chord from the bottom note up, and it sounds like a guitar |
| **12 Nylon Classical Gtr** | MODAL + WEST | — | SHIFT of IMG FLT in A | One note at a time, slowly |
| **13 Crunch Rock Guitar** | MODAL + VA | SHIFT of IMG FLT in A | DRIVE of DRIVE | Chords of 2 notes suit it (a low note and the fifth above it) |
| **14 Harp & Koto Pluck** | MODAL + SAMPLER | pitch | MIX of REVERB | Let the notes run one after another. Left–right makes the pitch waver |
| **15 West Wood Pong** | WEST | MOD RATIO | SYMMETRY | Short notes with gaps. Good with ARP too |

### BASS (basses)

| No. and name | Mode | Left–right | Forward–back | How to play it |
|---|---|---|---|---|
| **16 Finger Electric Bass** | MODAL + FM (mono) | where A is struck (POSITION) | DRIVE of SHAPER in A | Go down an octave with `N` |
| **17 Slap Funk Bass** | MODAL + FM + WEST (mono) | CUTOFF of A | folding of C (FOLD) | Play hard and a slap is added |
| **18 Upright Wood Bass** | MODAL + VA (mono) | SHIFT of IMG FLT in A | MIX of REVERB | The low end of slow music |
| **19 VA Acid Bass** | VA (mono) | CUTOFF | MIX of DELAY | Play the next key with the last one held, and the notes run together. Good with ARP too |
| **20 Deep Reese Sub** | VA (mono) | CUTOFF of A | DRIVE of DRIVE | Hold one long note to hear it swirl |
| **21 West Coast LPG Bass** | WEST (mono) | MOD RATIO | SYMMETRY | Play short notes and change them with left–right |
| **22 Rubber Vowel Bass** | VA (mono) | CUTOFF | DRIVE of DRIVE | One note at a time. A bass like a voice |

### STRINGS (strings)

| No. and name | Mode | Left–right | Forward–back | How to play it |
|---|---|---|---|---|
| **23 Symphonic Strings** | VA + MODAL | DEPTH of CHORUS | SHIFT of IMG FLT in A | Hold long chords |
| **24 Solo Bowed Cello** | MODAL + VA | strength of the bow in A (BOW) | where A is struck (POSITION) | One long note. Left–right is the strength of the bow |
| **25 Pizzicato Strings** | MODAL + VA | how long A rings (DECAY) | MIX of REVERB | Play short notes |
| **26 Vintage Ensemble Strings** | VA | CUTOFF of A | WOW of TAPE in FX | Long chords, rather high |
| **54 Xfade Strings Brass** | VA + MODAL | DEPTH of CHORUS | — | Strings low down, brass high up. They blend over a wide border |

### WIND (wind instruments)

| No. and name | Mode | Left–right | Forward–back | How to play it |
|---|---|---|---|---|
| **27 Analog Poly Brass** | VA | DEPTH of CHORUS | how far OSC2 of A is out of tune (DETUNE) | Chords, short and strong |
| **28 Solo Brass Horn** | FM + WEST (mono) | CUTOFF of A | pitch | A single melody. Let the pitch waver a little with forward–back |
| **29 Woodwind Clarinet** | MODAL + VA | brightness of A (BRIGHT) | SHIFT of IMG FLT in A | Slowly, in the middle range |
| **30 Breath Synth Flute** | VA + MODAL | CUTOFF of C | speed of the wobble (LFO 1) | A single melody, with breath in the sound |
| **31 Vintage Tape Flute** | TAPE | how old it is (AGE) | fast wavering (FLUTTER) | The tape is 8 seconds long. Hold a note too long and it stops |

### VOICE (voices)

| No. and name | Mode | Left–right | Forward–back | How to play it |
|---|---|---|---|---|
| **32 Synth Angel Choir** | VOICE + VA | VOWEL of FORMANT in B | breath of A (BREATH) | Hold long chords |
| **33 Singing Origenesis** | VOICE | size of the voice (SHIFT) | MIX of DELAY | Each note moves the lyrics on by 1 syllable |
| **34 Robot Talk Vocoder** | VOCODER + VOICE | size of the voice of A (FORMANT) | brightness of A (TILT) | No microphone needed. Each note moves the words on |
| **35 Live Mic Robot** | VOCODER | size of the voice (FORMANT) | brightness (TILT) | **Talk into the microphone while you play.** We recommend headphones |
| **36 Formant Talk Lead** | VA + WEST (mono) | VOWEL of FORMANT in A | SHIFT of FORMANT in A | One note at a time, joined together. Left–right changes the vowel |

### LEAD (melodies)

| No. and name | Mode | Left–right | Forward–back | How to play it |
|---|---|---|---|---|
| **37 Classic Saw Lead** | VA (mono) | CUTOFF of A | RESO of A | The basic lead. Play the next key with the last one held |
| **38 Retro Chip Lead** | VA + FM (mono) | BITS of CRUSH | shape of the wave in A (OSC1 SHAPE) | Like a video game. Left–right is how coarse it is |
| **39 Screaming Sync Lead** | VA (mono) | pitch of OSC2 in A (RATIO) | DRIVE of DRIVE | Move far left and right and it screams |
| **40 West Tilt Metal** | WEST (mono) | FM | folding (FOLD) | Move far forward and back and it turns to metal |
| **41 Ghost Choir Lead** | VA (mono) | VOWEL of FORMANT | CUTOFF | Slowly, rather high |

### PAD (long, held chords)

| No. and name | Mode | Left–right | Forward–back | How to play it |
|---|---|---|---|---|
| **42 VA Warm Pad** | VA | CUTOFF of A | volume of B | Just hold a long chord, and it sounds complete |
| **43 Wavetable Motion** | WAVETABLE | place in the table of A (POSITION) | place in the table of B (POSITION) | Hold it and it changes little by little |
| **44 Vector Tilt Pad** | VECTOR | X | Y | The showpiece for the PAD. Move the dot all around |
| **45 Modal Glass Bow** | MODAL | where it is struck (POSITION) | brightness (BRIGHT) | Like rubbing a glass. Hold it long |
| **46 Shimmer Comb Pad** | VA + ADDITIVE | brightness of B (TILT) | FREQ of M.COMB | Long chords, rather high |
| **51 Image Filter Rhythm** | VA | volume of B | — | A rhythm made with a picture. Hold a chord and wait |
| **53 Xfade Pad to Bells** | VA + FM | CUTOFF of A | OP2 LVL of B | A pad low down, bells high up. They blend at the border |

### TEXTURE (sounds like landscapes)

| No. and name | Mode | Left–right | Forward–back | How to play it |
|---|---|---|---|---|
| **47 Nebula Bloom** | WAVETABLE + ADDITIVE + MODAL | SHIFT of IMG FLT in A | mix of the harmonics in B (MORPH) | Hold one chord for 10 seconds or more |
| **48 Crystal Shards Env** | ADDITIVE + VECTOR + FM | PATH RATE of B | — | The shape moves with the tempo. Hold and wait |
| **49 Living Formant Cave** | WAVETABLE + VA + MODAL | VOWEL of FORMANT in B | — | Hold 1 low note for a long time |
| **50 Curve Rhythm Pulse** | VA + WAVETABLE + ADDITIVE | SHIFT of IMG FLT in A | — | Just hold it, and there is a rhythm in time with the tempo |
| **62 Image Synth Ruins** | IMAGE SYNTH | place from left to right (POSITION) | SPREAD | Hold one note, and it reads across the photo in 6 seconds |
| **63 Granular VoiceCloud** | GRANULAR | place in the recording (POSITION) | how much the pitch of the grains differs (P.JIT) | A cloud of voice grains. Speak into the microphone and the density changes |

### BELL (bells and mallets)

| No. and name | Mode | Left–right | Forward–back | How to play it |
|---|---|---|---|---|
| **56 FM Glass Bells** | FM | OP4 LVL | OP6 LVL | Glittering bells. Leave gaps |
| **57 Vector Path Bells** | VECTOR | X | Y | The sound goes on moving after you strike it |
| **58 Warm Wood Marimba** | MODAL + WEST | where A is struck (POSITION) | DAMP of A | A marimba. Play short notes in a row |

### DRUM (rhythm)

| No. and name | Mode | Left–right | Forward–back | How to play it |
|---|---|---|---|---|
| **59 Split Synth DrumKit** | FM + VA | CUTOFF of C | DRIVE of DRIVE | Low drums up to E3, the middle from F3 to B3, high sounds from C4 |
| **60 Split Afro Perc Kit** | MODAL | where A is struck (POSITION) | brightness of C (BRIGHT) | Different percussion up to B3, from C4 to B4, and from C5 |
| **61 Step Glitch Groove** | WEST + FM + VA | TONE of DELAY | CUTOFF of C | Hold a key and the rhythm plays |

### DRONE (sounds that go on)

| No. and name | Mode | Left–right | Forward–back | How to play it |
|---|---|---|---|---|
| **64 Camera Light Drone** | MODAL + WAVETABLE | CUTOFF of B, brightness of A (BRIGHT) | MIX of M.COMB | Hold one note. With a camera, it changes with the brightness, colour and movement in view. It plays without one too |

---

## 17. Troubleshooting and known limits

Look at "[If something goes wrong](QuickStart_en.md#13-if-something-goes-wrong)" in the Quick Start Guide first. This chapter has what is not there.
[Help](#28-help-fn--h), `fn` + `H`, also tells you what the keys do.

### 17.1 Sound

| Problem | What to look at |
|---|---|
| **The sound crackles or breaks up** | Too many notes at once, or a heavy patch. Set **BUFFER** in SET → AUDIO to 512 and start again. Turn LATCH and HOLD off. Take out heavy FX such as TAPE and M.COMB |
| **Some notes of a chord are missing** | More notes than can sound at once. You see the number at **MAX VOICES** on the screen of a channel; it is lower for heavy patches. Set channels and SLOTs you do not use to OFF, and it rises. GRAND plays up to 8 notes |
| **Only 1 note at a time** | The patch is made that way (many basses and leads are). To change the number, use [VOICES](#38-voices-mono-and-gain-the-whole-patch) at the very bottom of the AMP page |
| **You added a channel but cannot hear it** | Look at **LEVEL** of that channel, whether it is muted (`1` to `3`), and the range it plays in ([SPLIT](#35-splitting-and-layering-the-keyboard)) |
| **A knob changes nothing** | Some knobs do nothing while another is at 0 (for example, the speed of an LFO matters only when the MATRIX connects it to something). Rows in dark letters are not used with the present settings |
| **An effect changes nothing** | **MIX** is at 0 %, or the effect is on BYPASS |
| **The sound fades little by little, or shrinks back when you turn it up** | **LIMIT** is at work. Lower **LEVEL** of the channels |
| **ARP does not play** | Is `5` on PLAY ON? With **CLK SYNC** ON, it moves only while a tempo arrives from the other equipment |
| **A STEP pattern does not play** | Is ARP ON? Is **PATTERN** in ARP set to **STEP**? |
| **No wrong notes, and keys play unexpected ones** | [Scale lock](#74-key-scales-and-chords) is ON. Turn it off with `fn` + `K` |

### 17.2 Recording and pictures

| Problem | What to look at |
|---|---|
| **"files not found" appears when you load a patch** | look for them in [MISSING](#106-missing-files-that-cannot-be-found) in SMP |
| **Your own file is not in the list** | the format, and how deep the folder is ([Bringing in your own material](#12-bringing-in-your-own-material)). MP3 and HEIC cannot be used |
| **The microphone picks up nothing** | raise **MIC GAIN** in SET → AUDIO. If your headphones have no microphone, set **MIC** to **BUILT-IN** |
| **VOCODER howls** | the sound of the speaker gets back into the microphone. Use headphones |
| **IMAGE SYNTH gives only a rush of noise** | the picture is too bright. Lower **EXPOSURE** when [developing](#92-developing-a-picture) it |

### 17.3 MIDI

| Problem | What to look at |
|---|---|
| **A MIDI keyboard makes no sound** | Is `MIDI` in the top row? In SET → MIDI, is **IN PORT** at ALL and **CHANNEL** at OMNI? Is the USB switch of the device set to **Slave** by mistake? |
| **Turning a knob changes nothing** | assign it with [LEARN](#142-assigning-knobs-and-buttons-learn) |
| **Bluetooth drops out** | It is experimental. Connect again, or use a cable |

### 17.4 Please be aware

- A loop is not kept until you SAVE it. When you quit ORIGENESIS it is gone.
- A file you delete in SMP cannot be brought back. Patches stay in `Trash`.
- A patch card does not hold the recordings and pictures themselves.
- While ORIGENESIS is running, other apps make no sound. When you quit, they do again.
- On a device without a camera, the camera items do not appear, or their values stay at 0.

---

## Appendix A. All the keys

For where the keys are, see the figures in [1.2](#12-keys-on-every-screen-but-play) and [chapter 2](#2-the-play-screen).
On the device, `fn` + `H` shows the keys of the present screen ([2.8](#28-help-fn--h)).

### On every screen

| Keys | What they do |
|---|---|
| `TAB` / `Shift` + `TAB` | next / previous tab |
| `fn` + `H` | help |
| `fn` + `S` / `D` / `A` | volume down / up / mute |
| `fn` + `U` / `I` | screen darker / brighter |
| `fn` + `1` to `7` | take an effect out / put it back |
| `fn` + `Q` / `W` / `E` | looper: record / take back one step (hold for 1 second to clear everything) / stop and play |
| `fn` + `Shift` + `Q` | record into a file (start / stop) |
| `fn` + `T` | tape stop while held (TAPE in PERF can make it switch on and off with each press) |
| `fn` + `K` / `L` | scale lock / one-finger chords |
| `fn` + `G` / `V` | use left–right / forward–back of tilt or PAD, or not |
| `fn` + `Shift` + `G` / `V` | freeze left–right / forward–back where it is, or let it go |
| Hold `fn` + `G` for 1 second | take the way you are holding it now as the middle of the tilt |
| `fn` + `R` / `Y` | connect the chosen knob to left–right / forward–back of tilt or PAD |
| `fn` + `J` | keep a picture of the screen |
| `alt` + `F` / `X` / `Z` / `C` | move the dot of the PAD (with `Shift`, 5 times as far) |
| Hold `ESC` for 2.5 seconds | quit (let go early to stay) |

### On the PLAY screen

| Keys | What they do |
|---|---|
| `A` to `L` / `W` `E` `T` `Y` `U` `O` `P` | white keys / black keys |
| `Space` | hold notes |
| `N` / `M` | octave down / up |
| `V` / `B` | a semitone down / up |
| `C` | portamento ON / OFF |
| `Z` / `X` | bend the pitch down / up while held |
| `1` / `2` / `3` | mute / unmute channel A / B / C |
| `4` | change the sound display |
| `5` / `6` / `7` / `8` | ARP / LATCH / HOLD / GLITCH |
| `9` / `0` | previous / next patch |
| `Shift` + `Enter` | tap the tempo |
| `DEL` | stop every sound |

### On every screen but PLAY

| Keys | What they do |
|---|---|
| `F` / `X` / `Z` / `C` | up / down / left / right |
| `Shift` + `Z` / `C` | change the value in big steps |
| `4` to `8` | the five buttons at the bottom of the screen |
| `Enter` (↵OK) | confirm, go in |
| `ESC` | back |
| `DEL` | back to the default, or delete |
| `Space` / `Shift` + `Space` | hear the sound while held / keep it sounding |
| `1` / `2` / `3` | mute / unmute channel A / B / C (except where you type text) |

### Playing on a screen other than PLAY

Hold `Ctrl` for these. If you press `Ctrl` just once so that `KEYS` shows, they work without `Ctrl` until you press it again.

| Keys | What they do |
|---|---|
| `Ctrl` + `A` to `L` / `W` to `P` | white keys / black keys |
| `Ctrl` + `Space` | hold notes |
| `Ctrl` + `N` / `M`, `V` / `B` | octave, semitone down / up |
| `Ctrl` + `Z` / `X` | pitch bend |
| `Ctrl` + `C` | portamento ON / OFF |
| `Ctrl` + `9` / `0` | previous / next patch |
| `Ctrl` + `Enter` | tap the tempo |
| `Ctrl` + `DEL` | stop every sound |
| `fn` + `F` / `X` / `Z` / `C` | the arrows while `KEYS` is showing |

---

## Appendix B. Words explained

| Word | Meaning | More |
|---|---|---|
| **Aftertouch** | pressing a key further down after you have played it | [6.3](#63-matrix) |
| **ARP (arpeggiator)** | plays the notes of the chord you hold one after another | [7.1](#71-arp) |
| **Card** | a picture with a patch inside | [11.5](#115-card-patch-cards) |
| **CC** | the MIDI signal that carries the movement of knobs and pedals | [14.2](#142-assigning-knobs-and-buttons-learn) |
| **Channel** | a layer of sound. You can put three of them, A, B and C, on top of each other | [chapter 3](#3-channels-a-b-and-c) |
| **CUTOFF** | the pitch at which FILTER begins to cut | [chapter 5](#5-slot-shaping-the-sound) |
| **Developing** | adjusting the light and the crop of a picture | [9.2](#92-developing-a-picture) |
| **Envelope** | how a sound moves from pressing a key until it has died away after you let go | [6.1](#61-env-multi-point-envelopes) |
| **Filter** | cuts away high or low sounds to change the brightness | [chapter 5](#5-slot-shaping-the-sound) |
| **FX** | effects added to everything at the end, such as reverb and echo | [chapter 8](#8-fx-the-finishing-touches) |
| **Harmonics** | the parts of a note at whole multiples of its pitch. Their mix gives a sound its tone | [chapter 4](#4-ways-to-make-sound-14-modes) |
| **LFO** | a slow wobble that repeats | [6.2](#62-lfo) |
| **Limiter** | turns the sound down by itself when it is too loud | [8.3](#83-limit-keeping-the-sound-clean) |
| **Looper** | records your playing and repeats it while you add more | [7.6](#76-loop-the-looper) |
| **MATRIX** | the table of what moves which knob | [6.3](#63-matrix) |
| **MIDI** | a standard for connecting electronic instruments | [chapter 14](#14-midi) |
| **Mode** | a way of making sound. There are 14 | [chapter 4](#4-ways-to-make-sound-14-modes) |
| **Mono / stereo** | one path for the sound / two paths, left and right |  |
| **Octave** | the distance from one note to the next of the same name (C to the next C): 12 semitones |  |
| **Oscillator (OSC)** | the part that makes the wave a sound begins with | [chapter 4](#4-ways-to-make-sound-14-modes) |
| **PAD** | a dot you move with keys, in place of tilting | [chapter 2](#2-the-play-screen) |
| **Patch** | one sound with all of its settings | [chapter 11](#11-patches-patch) |
| **Pitch bend** | moving the pitch of a sounding note smoothly up and down | [chapter 2](#2-the-play-screen) |
| **Portamento** | the pitch gliding from one note to the next | [15.2](#152-keyboard) |
| **RESO (resonance)** | how much the sound at the CUTOFF is lifted, which gives it character | [chapter 5](#5-slot-shaping-the-sound) |
| **Sample** | a file of recorded sound | [chapter 10](#10-samples-smp) |
| **SLOT** | a place inside a channel where the sound is shaped. There are two | [chapter 5](#5-slot-shaping-the-sound) |
| **Tempo (BPM)** | the speed of the music: beats in 1 minute | [7.1](#71-arp) |
| **Velocity** | how hard you play |  |
| **Voice** | one of the notes that can sound at once | [chapter 3](#3-channels-a-b-and-c) |
