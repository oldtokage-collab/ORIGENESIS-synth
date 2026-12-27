# ORIGENESIS Quick Start Guide

**ORIGENESIS** is a synthesizer – an instrument that makes its sound electronically – for the palm-sized **Cardputer Zero**. The keys of the device are your piano keys. You need nothing else.

This guide is for people who have never touched a synthesizer. Work through it from the top, and you will have played, changed a sound, made it sing, saved it and shared it.

## Contents

1. [Before you start](#1-before-you-start)
2. [Installing](#2-installing)
3. [Starting and quitting](#3-starting-and-quitting)
4. [Your first notes](#4-your-first-notes)
5. [Patches to try first](#5-patches-to-try-first)
6. [Moving the sound with the PAD](#6-moving-the-sound-with-the-pad)
7. [Random sounds, and the way back](#7-random-sounds-and-the-way-back)
8. [STEP presets](#8-step-presets)
9. [Making it sing in English](#9-making-it-sing-in-english)
10. [Saving a sound](#10-saving-a-sound)
11. [Patch cards](#11-patch-cards)
12. [The Web Editor](#12-the-web-editor)
13. [If something goes wrong](#13-if-something-goes-wrong)
14. [What to try next](#14-what-to-try-next)

---

## 1. Before you start

| You need | Notes |
|---|---|
| A **Cardputer Zero** | with ORIGENESIS installed ([chapter 2](#2-installing)) |
| **Headphones** (recommended) | The built-in speaker is small: it has no deep bass and no stereo. Plug headphones in, and the sound moves to them by itself |

These are nice to have, but nothing depends on them:

- **A tilt sensor** lets you change the sound by tilting the device. If yours has none, a few keys do the same job ([chapter 6](#6-moving-the-sound-with-the-pad)).
- **A camera** can feed the features that turn pictures into sound. Without one, picture files work just as well.
- **A MIDI keyboard**, if you would rather play on full-size keys. The [Reference Guide](Reference_en.md#141-making-the-connection) explains how to connect one.

---

## 2. Installing

There are three ways to install ORIGENESIS, and you need only one of them. If it is on your device already, go on to [chapter 3](#3-starting-and-quitting).

### From the store (the easiest way)

1. Make sure the device is connected to a network. [Chapter 12](#12-the-web-editor) shows how to join a Wi-Fi network.
2. Open **Store** on the home screen of the device. Wait until it has loaded its list (`Updating Catalog…` and so on).
3. Choose **share** at the bottom of the screen, type the share code `OGEN` and press `Enter`. The ORIGENESIS page opens. You can also find **ORIGENESIS** with **search**.
4. Choose **install**. A **Safety warning** appears with **No** selected. To go on, select **Yes** and press `Enter`.
5. You may be asked for the password of your user on the device (`Enter your password to continue.`). Type it and press `Enter`.
6. `Installing…` takes about a minute. Do not close the Store while it says `Keep Store open`.
7. When you see `Installed. Exit Store to test.`, leave the Store. If **ORIGENESIS** is on the home screen, you are done. If it is not, restart the device.

> The **Safety warning** is a question the Store asks before it installs. It does not mean that something is wrong with ORIGENESIS; it says that the Store cannot verify that the app is safe. Before you decide, you can check the author's name (**Tokagetchi**) and the published source code ([https://github.com/oldtokage-collab/ORIGENESIS-synth](https://github.com/oldtokage-collab/ORIGENESIS-synth)).

When a new version comes out, you can update from the same page in the Store. Your patches, recordings and settings stay.

### On the device itself

The device is all you need. You type two **commands** (instructions in text form).

1. Make sure the device is connected to a network. [Chapter 12](#12-the-web-editor) shows how to join a Wi-Fi network.
2. On the home screen, choose **CLI** with the arrow keys (`fn` + `F` `X` `Z` `C`) and press `Enter`. CLI is the app for typing commands (a terminal).
3. Type this line and press `Enter`. It downloads the ORIGENESIS file from GitHub.

`curl -L -o /tmp/origenesis_1.0.0_arm64.deb https://github.com/oldtokage-collab/ORIGENESIS-synth/releases/download/v1.0.0/origenesis_1.0.0_arm64.deb`

4. When it has finished and you can type again, type this line and press `Enter`. It installs ORIGENESIS.

`sudo apt install /tmp/origenesis_1.0.0_arm64.deb`

5. Hold `ESC` to go back to the home screen. If **ORIGENESIS** is there, you are done. If it is not, restart the device.

- **You may be asked for a password.** Type the password of your user on the device and press `Enter`. **Nothing appears on the screen while you type, but the letters do go in.**
- Each command is a single line. Even if it is broken into several lines in this guide, do not press `Enter` in the middle.
- Type capitals, small letters and spaces exactly as shown. Press `Shift` first for a capital letter, and `sym` first for the symbol printed in blue on a key.
- If you are asked whether to go on (you see `Y/n`), type `Y` and press `Enter`.
- `1.0.0` is the version number. The Releases page on GitHub shows whether there is a newer one. To install that, put its number in place of every `1.0.0` in the commands. [https://github.com/oldtokage-collab/ORIGENESIS-synth/releases](https://github.com/oldtokage-collab/ORIGENESIS-synth/releases)

> [M5Stack's own guide](https://docs.m5stack.com/en/compute/cardputerzero/usage) also explains how to use CLI.

### From a computer

This is for you if you would rather type the commands on a computer. It uses **SSH**, a way to control the device from another machine. You can turn SSH on in the setup that runs when the device starts for the first time. For more, see M5Stack's own guide above.

1. Connect the device and the computer to the same network.
2. On the computer, download `origenesis_1.0.0_arm64.deb` from the Releases page above.
3. Open a terminal on the computer (PowerShell on Windows) in the folder with the downloaded file, and run these two commands, one after the other. Replace `USER` with your user name on the device, and `DEVICE` with the address of the device. The app **IP Panel** on the device shows the address.

`scp origenesis_1.0.0_arm64.deb USER@DEVICE:/tmp/`

`ssh -t USER@DEVICE sudo apt install /tmp/origenesis_1.0.0_arm64.deb`

The password you are asked for is the one of the device. Here too, nothing appears while you type.

### Removing it

Run `sudo apt remove origenesis` in **CLI**. Your patches, recordings and settings stay in the `ORIGENESIS` folder of your home folder. If you do not want them any more, delete that folder too.

---

## 3. Starting and quitting

### Starting

Choose **ORIGENESIS** on the home screen of the device. The logo appears for about five seconds and gives way to the **PLAY screen**, the one you perform on and the one you will see most.

In a hurry? Press any key to skip the logo. That key does nothing else.

![The PLAY screen](images/en/play.png)

### Getting around

![The keys on every screen but PLAY](images/en/keys_edit.png)

**Arrows.** On every screen except PLAY, `F` is up, `X` is down, `Z` is left and `C` is right. You will use them all the time. The keys `4` to `8` press the five buttons along the bottom of the screen.

**Tabs.** The names across the top – `PLAY` `A` `B` … `SET` – are the tabs. `TAB` moves one to the right, `Shift` + `TAB` one to the left. Past the last tab you come back to the first.

### Lost? Press `fn` + `H`

Hold `fn` and press `H` on any screen to open its **help**: the keys that work there, and what the five buttons at the bottom do.

![Help for the PLAY screen](images/en/help.png)

`TAB` turns the page. `ESC`, or `fn` + `H` again, closes it. You can keep playing while the help is open.

### Volume

| Keys | What they do |
|---|---|
| `fn` + `S` | quieter |
| `fn` + `D` | louder |
| `fn` + `A` | mute / unmute |

The volume is shown at the top right, from 0 to 100. Headphones and speaker each remember their own.

### Another language

The screens can also speak Japanese, Simplified Chinese and Traditional Chinese. Press `Shift` + `TAB` once to open **SET**, press `X` four times to reach **LANGUAGE**, then `Enter`. Choose with `F` and `X`, and press `Enter` again.

`Enter` is the key at the right edge marked **↵OK**.

### Quitting

**Hold** `ESC`. After about a second a bar appears; when it is full, ORIGENESIS closes. Let go earlier and nothing happens.

![Quitting](images/en/quit.png)

Quit with an unsaved sound and the device keeps it for you. Next time it asks whether you want it back: `Enter` restores it, `ESC` throws it away.

---

## 4. Your first notes

On the PLAY screen, press `A`. That is a C on a grand piano.

Now press `A`, `D` and `G` together: C, E and G, a C major chord.

![Which key plays which note](images/en/keys.png)

The keys are laid out like a small piano:

- the **white keys** are the row from `A` to `L`
- the **black keys** are `W` `E` `T` `Y` `U` `O` `P`, in the row above

### Keys to use while you play

| Keys | What they do |
|---|---|
| `N` / `M` | one octave (from one C to the next) down / up. Both together: back to the middle |
| `Space` | the key marked **⎵** at the lower right. While you hold it, notes ring on after you let go, like a piano's pedal |
| `Z` / `X` | bend the pitch down / up while held, like pushing a guitar string |
| `V` / `B` | a semitone (the smallest step) down / up. Both together: back to normal |
| `DEL` | stop every sound |

### What you see

| Where | What |
|---|---|
| The big name at the top left | the sound you are playing |
| The large frame on the left | the shape of the sound. Press `4` to go through four different views |
| `OCT 4 · C4–D#5` at the lower left | the notes your keys reach right now |
| The five buttons at the bottom | keys `4` to `8`: the view, ARP, LATCH, HOLD and GLITCH |

`C4` is the C near the middle of a piano.

"[The PLAY screen](Reference_en.md#2-the-play-screen)" in the Reference Guide explains the rest.

---

## 5. Patches to try first

A **patch** is one sound with all of its settings. ORIGENESIS comes with 64 of them.

### Choosing a patch

- **On the PLAY screen**, press `9` for the previous patch and `0` for the next.
- **From the list**, press `Shift` + `TAB` twice to open **PATCH**. Move with `F` and `X`, load with `Enter`. Hold `Space` to hear a patch before you load it.

![The PATCH list](images/en/patch_list.png)

### Nine to begin with

| Patch | What it is | Try this |
|---|---|---|
| **01 Concert Grand Piano** | a grand piano | Hold `Space` and play `A` `D` `G` `K` one after another |
| **04 Velvet Tine EP** | a soft electric piano | Slow chords |
| **14 Harp & Koto Pluck** | plucked strings, like a harp or a koto | Sweep from `A` to `L` |
| **33 Singing Origenesis** | a singing voice. Each note sings the next syllable of "o-ri-je-ne-shi-su" | One note at a time, a little long ([chapter 9](#9-making-it-sing-in-english)) |
| **38 Retro Chip Lead** | an old game console | A quick tune, one note at a time |
| **44 Vector Tilt Pad** | a wide sound that slowly changes | Hold a chord and move the PAD ([chapter 6](#6-moving-the-sound-with-the-pad)) |
| **55 3-Way Studio Split** | bass at the bottom, keys in the middle, a lead (a sound for melodies) at the top | Press `N` twice to go down. `A` to `J` are the bass, `K` and `L` the keys |
| **59 Split Synth DrumKit** | drums | Press `N` once. `A` to `D` are the bass drum, `F` to `J` the snare, `K` and `L` the hi-hat |
| **62 Image Synth Ruins** | a photo of a landscape, played as sound | Hold one note. Press `4` three times to watch the picture go by |

Two patches want something extra:

- **35 Live Mic Robot** speaks when you talk into the microphone and play. Use headphones, or the microphone will pick up the speaker.
- **64 Camera Light Drone** also follows the light the camera sees. Without a camera you will read "This patch uses the camera (no camera here)", but you can still play it.

---

## 6. Moving the sound with the PAD

Many patches can change while you play. You tilt the device to do it – or, if yours has no tilt sensor, you use the **PAD**, the small square on the screen.

Choose **44 Vector Tilt Pad** and try it.

![Moving the PAD](images/en/pad.png)

The dotted square at the lower right is the PAD; the white dot is where you are. (The first time you choose a patch like this, the screen tells you the keys as well.)

1. Play a chord with `A` `D` `G` and keep `Space` held. Or press `7`, HOLD, and the notes go on without you.
2. Hold `alt` and press `F` (up), `Z` (left), `X` (down) or `C` (right). The dot moves, and so does the sound.
3. Add `Shift` for bigger steps.

`X → …` and `Y → …` next to the PAD name what left–right and up–down change. `—` means nothing: patch 01, the piano, is one of those.

### If your device has a tilt sensor

The square is drawn with a solid line, and the dot moves as you tilt.

| Keys | What they do |
|---|---|
| `fn` + `G` | left–right tilt on / off |
| `fn` + `V` | forward–back tilt on / off |
| Hold `fn` + `G` for one second | take the way you hold it now as "level" |
| `fn` + `Shift` + `G`, `fn` + `Shift` + `V` | freeze left–right or forward–back where it is / let it go |

---

## 7. Random sounds, and the way back

The quickest way to meet a sound you did not expect.

1. Press `Shift` + `TAB` twice to open **PATCH**.
2. Press `7`, **MENU**.
3. Press `X` three times to reach **RANDOM**, then `Enter`.

![RANDOM in the MENU](images/en/patch_random.png)

You have a new sound, with a name like `Rand Pluck #01`. Go back to PLAY (`TAB` twice) and play it.

### Going back

Liked the last one better? Choose **PREV RAND** in the same MENU. It goes back up to eight steps, and all the way to the patch you had before the first random one.

When you find a keeper, [save it](#10-saving-a-sound). A random sound is not in the list until you do.

---

## 8. STEP presets

The **ARP** (arpeggiator) takes the chord you hold and plays its notes one by one, over and over. **STEP** is one way it can do so: a row of 16 squares decides which note plays when. Sixteen ready-made patterns, the presets, are waiting for you.

1. On the PLAY screen, press `5` to turn **ARP** on.
2. Press `TAB` five times to open **PERF**.
3. Press `ESC`, move to **STEP** with `C`, and press `Enter`.
4. Press `X` eight times to reach **PRST** in the list on the right.
5. Choose a preset with `Z` and `C`, and load it with `Enter`.

![A preset has been loaded](images/en/step_preset.png)

The first time, a line at the bottom says "PATTERN is now STEP": the ARP has changed over to your preset.

6. Press `Shift` + `TAB` five times to go back to PLAY, and hold `A` `D` `G`.

![STEP at work](images/en/step_play.png)

If you hear the whole chord at once, the ARP from step 1 is off.

Press `6`, **LATCH**, and the pattern keeps going when you let go.

### Good pairs to start with

| Preset | Patch |
|---|---|
| **Acid Slide** | 19 VA Acid Bass (go down with `N`) |
| **Synthwave 16** | 37 Classic Saw Lead |
| **Trance Gate** | 42 VA Warm Pad |
| **Shimmer Cascade** | 56 FM Glass Bells |

- **To change the speed**, stay on PLAY, hold `Shift` and tap `Enter` three or four times to the beat.
- **To play normally again**, press `5` on PLAY to turn the ARP off.
- **To give the ARP its plain order back**, open the **ARP** page in **PERF**, press `4` for **PATTERN** and choose **UP** or another.

Turning the ARP on or off stops every note that is sounding, so switch first and then play.

---

## 9. Making it sing in English

ORIGENESIS can sing. Choose **33 Singing Origenesis**: each time you press a key, the lyrics move on by one syllable.

Now give it words of your own.

1. With patch 33 chosen, press `TAB` once to open **A**. The little boxes at the top are the lyrics.

![Channel A of patch 33](images/en/lyrics.png)

2. Press `4`, **LYRICS**.
3. Press `TAB` to switch to **ENGLISH**.
4. Type some English, for example `sing with me`

![English lyrics typed in](images/en/lyrics_english.png)

Under each word you see how it will be sung.

5. Press `Enter`. The words turn into syllables, written in Japanese-style romaji. If one sounds wrong, correct it here.

![The words turned into syllables](images/en/lyrics_reading.png)

6. Press `Enter` again to accept. The boxes now hold your lyrics.

![The new lyrics are in](images/en/lyrics_done.png)

7. Press `Shift` + `TAB` to go back to PLAY, and play.

### Tips for a better singer

- One box is one key press. `sing with me` makes six, so the line comes round again on the seventh.
- For a long note, hold the key longer. Do not write it.
- To start again from the first word, press `8`, **RESET**, on the **A** screen.
- There is room for 64 boxes.
- The voice knows the sounds of Japanese, so English comes out with a Japanese accent.
- To write Japanese lyrics, stay in **ROMAJI**, for example `sa ku ra`

Lyrics belong to the patch. Save the patch, as the next chapter shows, to keep them. Only the syllables are kept, not the English you typed.

---

## 10. Saving a sound

Change a sound and a `*` appears next to its name on the PLAY screen: "not saved yet".

1. Press `Shift` + `TAB` twice to open **PATCH**.
2. Press `ESC`, move to **SAVE** with `C`, and press `Enter`.
3. Press `8`, **NAME**. If there is an old name in the way, remove it with `DEL`.
4. Type a name of up to 24 characters and press `Enter`.
5. Press `4`, **SAVE**.

![Saving under a new name](images/en/save_name.png)

"Saved to …" means it worked. You will find your patch towards the end of the PATCH list.

- The 64 patches that came with ORIGENESIS are never overwritten. Change one and save it, and you always get a new patch.
- With a patch of your own you can choose. To keep the old one as well, press `5`, **SAVE AS**.

### Leaving without saving

![The warning about unsaved changes](images/en/play_unsaved.png)

If you move on to another patch, you will see this. Press the same key again within two seconds to drop your changes. To keep them, press nothing, and save first.

---

## 11. Patch cards

A **patch card** is a sound turned into a picture (a PNG file). The data of the sound is inside the picture, so a friend who gets the card can play the very same sound on their ORIGENESIS.

![A patch card](images/en/card.png)

The pattern on the left is drawn from the sound itself. Every patch has its own.

### Making a card

1. Open **PATCH**, press `ESC`, press `C` twice to reach **CARD**, then `Enter`.
2. Press `4`, **EXPORT**.

![A card has been made](images/en/card_screen.png)

The picture goes into a folder called `Cards`. The easiest way to fetch it is **FILES** in the Web Editor, which comes in the next chapter.

### When you share one

- Send the **original file**, untouched. A picture that was made smaller or photographed may no longer be readable.
- A card does not contain recordings or pictures. The **FILES** line on the screen tells you how many the patch needs; send those along.

### When you get one

- **With the Web Editor**, put the picture into **Cards** in **FILES**. The device loads it right away.
- **On the device**, put the picture into the `Cards` folder, then press `5`, **IMPORT**, on the CARD page and choose it.

A card you load is not saved yet. If you like it, save it as in [chapter 10](#10-saving-a-sound).

---

## 12. The Web Editor

Shape your sounds on a big screen: the browser of any computer or phone on the same Wi-Fi will do. There is no app to install.

### Connecting the device to Wi-Fi (once)

Skip this if you already did it when you first switched the device on.

1. Quit ORIGENESIS to get back to the home screen ([chapter 3](#3-starting-and-quitting)).
2. Choose **Settings** with the arrow keys and press `Enter`.
3. Open **Wi-Fi** and turn **Enable** on.
4. Open **Networks**, choose yours from the list and press `Enter`.
5. Type the password and press `Enter`. Press `Shift` before a letter for a capital, and `sym` before a key for the sign printed on it in blue. `alt` shows what you have typed.

Your network is not in the list? The device only uses **2.4 GHz** Wi-Fi. A network that is 5 GHz only will not appear.

> Your screen may look a little different, depending on the software of the device. See [M5Stack's own guide](https://docs.m5stack.com/en/compute/cardputerzero/usage) for more.

### Opening the Web Editor

1. Start ORIGENESIS and open **SET** with `Shift` + `TAB`.
2. Press `X` seven times to reach **INFO**.
3. Press `5`, **WEB**.
4. Press `Enter` to turn **WEB EDITOR** on.

![Where you turn the Web Editor on](images/en/web_off.png)

Now you see an address, a six-digit **PIN** and a QR code.

5. On a phone, point the camera at the QR code. On a computer, type the address into the browser.
6. Enter the PIN from the device and press **Connect**.

![Entering the PIN](images/en/web_login.png)

That browser will not be asked again for 30 days.

### What you can do there

**On a computer** you see all three channels – the layers of a sound – at a glance. The computer's keyboard plays notes too, laid out as on the device.

![The Web Editor on a computer](images/en/web_pc.png)

The top row has the name of the patch and buttons such as SAVE.

![The top row](images/en/web_top.png)

Below it are three cards, one for each channel. Drag a knob up or down to turn it. Double-click it to go back to its starting value.

![A channel's card, enlarged](images/en/web_channel.png)

**On a phone** the knobs are larger. The keyboard button at the top right brings up piano keys.

![The Web Editor on a phone](images/en/web_phone.png)

| Tab | What it is for |
|---|---|
| **PANEL** (**KNOBS** on a phone) | changing the sound with knobs |
| **WAVES** | drawing a waveform with a finger or the mouse |
| **ENV** | drawing how a note begins, holds and fades |
| **PAINT** | painting a picture and hearing it |
| **FILES** | moving recordings, pictures and patch cards in and out |
| **PATCHES** | choosing and tidying up patches |

At the top, **SAVE** saves, **RAND** makes a random sound and the arrow next to it goes back. (On a phone, RAND and the arrow are in **PATCHES**.)

The sound comes **from the device**. Notes you play in the browser travel over Wi-Fi, so they arrive a little late.

### Staying safe

- Use it on a **Wi-Fi network you trust**, such as the one at home.
- Do not show the PIN to others. Watch out for it when you post a picture of the screen.
- Turn **WEB EDITOR** off when you are done.
- **REVOKE**, on the same screen, makes the device forget every browser that has signed in.

---

## 13. If something goes wrong

Not sure which key to press? Try `fn` + `H` first. It opens the help for the screen you are on.

### No sound

Check these in order.

1. Does it say `MUTE` at the top right? → `fn` + `A` brings the sound back.
2. Is the volume low? → Turn it up with `fn` + `D`.
3. Are headphones plugged in? → The speaker is silent while they are.
4. Is the circle to the left of `A`, `B` or `C` hollow? → That channel is muted. Press `1`, `2` or `3`.
5. Are you on the PLAY screen? → Elsewhere, `A` and the other letters are not piano keys. Go back with `TAB`.
6. Still nothing? → Load the patch again with `0` and then `9`.

### A note will not stop

`DEL` stops everything. If it comes back, see whether `5` (ARP), `6` (LATCH) or `7` (HOLD) is lit.

### Everything is too low or too high

Press `N` and `M` together to go back to the middle. If you are off by a semitone or so, press `V` and `B` together.

### The screen went dark

After a minute without a key press the screen switches off to save the battery. The sound goes on. Press any key to wake it; that first press makes no sound.

You can change the time under **SCREEN OFF** in **SET**, **DISPLAY**.

### Tilting does nothing

- A dotted PAD means that your device has no tilt sensor. Use the keys in [chapter 6](#6-moving-the-sound-with-the-pad).
- With a solid PAD, see whether tilt is on: `fn` + `G` and `fn` + `V`.
- A patch that says `X → —` does not use tilt at all.

### I lost my sound to RANDOM, or by changing patches

A sound from before RANDOM comes back with **PREV RAND** in the MENU of **PATCH**. A patch you deleted stays in the trash for a while: get it back in **FILES** in the Web Editor.

### The Web Editor does not open

- Are the device and your computer or phone on the same Wi-Fi? ([Chapter 12](#12-the-web-editor) shows how to connect the device.)
- Is **WEB** on, under **SET**, **INFO**?
- After several wrong PINs you have to wait. The screen tells you how many seconds.

---

## 14. What to try next

| If you want to … | Press |
|---|---|
| record yourself and play on top (the looper) | `fn` + `Q`, then play. After two bars it starts to repeat. `fn` + `Q` again records another layer, `fn` + `E` stops and starts, `fn` + `W` takes one layer back |
| slow the sound down like a stopping tape | `fn` + `T` |
| break the sound up on purpose | hold `8` (GLITCH) |
| play chords with one finger | `fn` + `L`, on / off |
| never hit a wrong note | `fn` + `K`, on / off |
| keep a picture of the screen | `fn` + `J` |
| play chords on a patch that sounds one note at a time | raise **VOICES**, the number of notes at once, at the very end of the **AMP** page in **A** |

The [Reference Guide](Reference_en.md) has the details of everything here, and much more.
